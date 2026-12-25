// An oscilloscope's traces read and written as a dump (scopetrace.hpp).
#include "scopetrace.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>

#include "amount.hpp"
#include "strutil.hpp"
#include "timebus.hpp"

namespace blit {

namespace {

constexpr u64 kMostSamples = 1u << 30;  // (a record longer than that is a misread answer)

i64 wall_ns() { return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }

std::string last_word(std::string_view s) {
    s = str_trim(s);
    const size_t sp = s.find_last_of(" \t");
    return std::string(sp == std::string_view::npos ? s : s.substr(sp + 1));
}

std::string row_name(std::string_view label, const std::string& channel) {
    std::string out;
    bool letters = false;
    for (const char c : str_trim(label, " \t\r\n\"")) {
        letters |= std::isalpha(static_cast<unsigned char>(c)) != 0;
        out += std::isalnum(static_cast<unsigned char>(c)) || static_cast<u8>(c) >= 0x80 ? c : '_';
    }
    return letters ? out : "CH" + channel;  // (Keysight's label is the channel's number until it is given one)
}

struct Capture {
    InstrumentTalk talk;
    const ScopeAsk& want;
    const std::atomic<bool>& stop;
    InstrumentVars was;
    std::string* why;

    const InstrumentDesc& desc() const { return talk.desc(); }

    bool running(bool* on) {
        const std::string* q = desc().query("state");
        std::string got;
        if (!talk.ask(*q, &got, why)) return false;
        const auto f = desc().formulas.find("running");
        if (f == desc().formulas.end()) return *on = str_lower(got).find(str_lower(desc().stopped)) == std::string::npos, true;
        double x = 0, v = 0;
        if (!instrument_number(got, &x)) return *why = "it answered " + *q + " with \"" + got + "\"", false;
        if (!instrument_formula(f->second, {{"x", x}}, &v, why)) return false;
        return *on = v != 0, true;
    }

    // Until it has stopped: when it had, between the two times. `for_ms` 0: as long as it takes.
    bool until_stopped(int for_ms, bool armed, i64* before, i64* after) {
        const i64 began = wall_ns();
        bool ran = false;
        *before = began;
        for (;;) {
            bool on = false;
            const i64 asked = wall_ns();
            if (!running(&on)) return false;
            // (Just armed, it may not say yet that it runs: it is given half a second.)
            if (!on && (ran || !armed || asked - began > 500'000'000)) return *after = wall_ns(), true;
            ran |= on;
            if (on) *before = asked;
            if (for_ms && asked - began > static_cast<i64>(for_ms) * 1'000'000) return *why = "it did not stop", false;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }

    bool channel(const std::string& ch, ScopeChannel* out) {
        InstrumentVars vars = was;
        vars.emplace_back("ch", ch);
        out->name = "CH" + ch;
        if (const std::string* q = desc().query("label")) {
            std::string label;
            if (!talk.ask(instrument_fill(*q, vars), &label, why)) return false;
            out->name = row_name(label, ch);
        }
        if (!talk.did("setup", vars, why)) return false;
        std::vector<std::pair<std::string_view, double>> names;
        // (A query more than one number is of is asked once.)
        const auto look = [&](const auto& values) {
            std::vector<std::pair<std::string, std::string>> asked;
            for (const auto& [name, q] : values) {
                const std::string cmd = instrument_fill(q.ask, vars);
                auto it = std::ranges::find(asked, cmd, &std::pair<std::string, std::string>::first);
                if (it == asked.end()) {
                    std::string got;
                    if (!talk.ask(cmd, &got, why)) return false;
                    it = asked.insert(asked.end(), {cmd, std::move(got)});
                }
                std::string_view text = it->second;
                if (q.field >= 0) {
                    const std::vector<std::string_view> f = str_split(text, ',');
                    text = static_cast<size_t>(q.field) < f.size() ? f[static_cast<size_t>(q.field)] : std::string_view();
                }
                double v = 0;
                if (!instrument_number(text, &v)) return *why = "it answered " + cmd + " with \"" + it->second.substr(0, 80) + "\"", false;
                names.emplace_back(name, v);
            }
            return true;
        };
        if (!look(desc().values)) return false;
        u64 count = 0;
        if (const auto f = desc().formulas.find("count"); f != desc().formulas.end()) {
            double n = 0;
            if (!instrument_formula(f->second, names, &n, why)) return false;
            if (!(n >= 1)) return *why = out->name + " has no samples (has it triggered yet?)", false;
            if (n > static_cast<double>(kMostSamples)) return *why = "it says it has " + instrument_number_text(n) + " samples", false;
            count = static_cast<u64>(n);
        }
        const u64 chunk = desc().chunk ? desc().chunk : std::max<u64>(count, 1);
        const size_t wide = static_cast<size_t>(desc().bytes);
        std::string bytes;
        for (u64 first = 0; first == 0 || first < count; first += chunk) {
            InstrumentVars part = vars;
            part.emplace_back("first", std::to_string(first + 1));
            part.emplace_back("last", std::to_string(std::min(first + chunk, count)));
            part.emplace_back("count", std::to_string(count));
            std::string some;
            if (!talk.did("part", part, why) || (first == 0 && !look(desc().scale)) || !talk.block(instrument_fill(*desc().query("read"), part), &some, why)) return false;
            const size_t due = static_cast<size_t>(std::min(chunk, count - std::min(first, count))) * wide;
            if (some.empty() || (count && desc().chunk && some.size() < due && first + chunk < count)) return *why = "it sent " + std::to_string(some.size() / wide) + " samples of " + out->name + " where " + std::to_string(due / wide) + " were asked for", false;
            bytes += some;
        }
        const u64 n = bytes.size() / wide;
        if (!n) return *why = out->name + " has no samples (has it triggered yet?)", false;
        // The volts of every code, worked out once each.
        std::vector<float> volts(size_t{1} << (8 * wide));
        names.emplace_back("x", 0.0);
        for (size_t code = 0; code < volts.size(); ++code) {
            const i64 half = static_cast<i64>(volts.size() / 2), c = static_cast<i64>(code);
            names.back().second = static_cast<double>(desc().is_signed && c >= half ? c - 2 * half : c);
            double v = 0;
            if (!instrument_formula(desc().formulas.find("to_volts")->second, names, &v, why)) return false;
            volts[code] = static_cast<float>(v);
        }
        names.back() = {"i", 0.0};
        double from = 0, to = 0;
        const std::string& seconds = desc().formulas.find("to_seconds")->second;
        if (!instrument_formula(seconds, names, &from, why)) return false;
        names.back().second = static_cast<double>(std::max<u64>(n - 1, 1));
        if (!instrument_formula(seconds, names, &to, why)) return false;
        out->t0 = from, out->dt = (to - from) / names.back().second;
        if (!(out->dt > 0) || !std::isfinite(out->t0)) return *why = "the time between its samples is not one", false;
        const u8* const b = reinterpret_cast<const u8*>(bytes.data());
        scope_thin(n, want.most, [&](u64 i) { return volts[wide == 1 ? b[i] : desc().big_endian ? size_t{b[2 * i]} << 8 | b[2 * i + 1] : size_t{b[2 * i + 1]} << 8 | b[2 * i]]; }, out);
        return true;
    }

    bool all(ScopeTrace* out) {
        if (!talk.did("begin", was, why) || !(known = running(&was_on))) return false;
        std::vector<std::string> channels = want.channels;
        for (const std::string& c : channels)
            if (std::ranges::find(desc().channels, c) == desc().channels.end()) return *why = desc().name + " has no channel " + c, false;
        for (const std::string& c : desc().channels) {
            if (!want.channels.empty()) break;
            double on = 0;
            // (One the scope has not, of a make with more: it says nothing, or an error.)
            std::string no;
            if (!talk.number("shown", {{"ch", c}}, &on, &no)) {
                if (channels.empty() || stop.load()) return *why = no, false;
                break;
            }
            if (on != 0) channels.push_back(c);
        }
        if (channels.empty()) return *why = "no channel is on", false;
        i64 before = 0, after = 0;
        if (want.single) {
            if (!talk.did("single", was, why)) return false;
            if (!until_stopped(0, true, &before, &after)) return false;
            taken = true;
        } else if (was_on) {
            if (!talk.did("stop", was, why) || !until_stopped(3000, false, &before, &after)) return false;
        }
        for (const std::string& c : channels) {
            if (!channel(c, &out->channels.emplace_back())) return false;
            for (size_t i = 0; i + 1 < out->channels.size(); ++i)
                if (out->channels[i].name == out->channels.back().name) out->channels.back().name += "_" + c;
        }
        if (want.single || was_on) {
            // (It had stopped by `after`, once it had all of its last trace: its trigger was that much earlier.)
            const ScopeChannel& c = out->channels.front();
            out->placed = true;
            out->trigger_unix_ns = before / 2 + after / 2 - std::llround(std::max(0.0, c.t0 + c.dt * static_cast<double>(c.samples)) * 1e9);
            out->within_ns = (after - before) / 2 + 1;
        }
        return true;
    }

    // As it was found (whatever went wrong, and though it is to stop); a
    // single trace taken stays on its screen.
    void put_back(ScpiLink& link, const std::shared_ptr<const HwGate>& gate) {
        InstrumentTalk back(link, desc(), gate);
        std::string no;
        (void)(back.did("end", was, &no) && (taken || !known || back.did(was_on ? "run" : "stop", was, &no)));
    }
    bool known = false, was_on = false, taken = false;  // (whether it ran, once it has said)
};

}  // namespace

bool scope_ask_read(std::string_view text, ScopeAsk* out, std::string* why) {
    *out = ScopeAsk();
    for (const std::string_view w : str_split(str_trim(text), ' ')) {
        if (w.empty()) continue;
        if (out->address.empty()) out->address = w;
        else if (w == "single") out->single = true;
        else if (w.starts_with("points=")) {
            const double n = std::atof(std::string(w.substr(7)).c_str());
            if (!(n >= 100 && n <= 20e6)) return *why = "points= is how many samples to keep of each channel: 100 to 20000000", false;
            out->most = static_cast<u64>(n);
        } else {
            for (std::string_view c : str_split(w, ',')) {
                if (str_lower(c).starts_with("ch")) c.remove_prefix(2);
                if (c.empty() || c.find_first_not_of("0123456789") != std::string_view::npos) return *why = "\"" + std::string(w) + "\" is not \"single\", channels (1,3) or points=N", false;
                out->channels.emplace_back(c);
            }
        }
    }
    if (out->address.empty()) return *why = "no address", false;
    return true;
}

void scope_thin(u64 n, u64 most, const std::function<float(u64)>& value, ScopeChannel* out) {
    out->samples = n, out->of = 1;
    out->at.clear(), out->volts.clear();
    const auto keep = [&](u64 i, float v) { out->at.push_back(i), out->volts.push_back(v); };
    if (n <= most) {
        out->at.reserve(n), out->volts.reserve(n);
        for (u64 i = 0; i < n; ++i) keep(i, value(i));
        return;
    }
    const u64 runs = std::max<u64>(most / 2, 1);
    out->of = (n + runs / 2) / runs;
    for (u64 r = 0; r < runs; ++r) {
        const u64 from = n * r / runs, to = n * (r + 1) / runs;
        u64 low = from, high = from;
        float lowest = value(from), highest = lowest;
        for (u64 i = from + 1; i < to; ++i) {
            const float v = value(i);
            if (v < lowest) low = i, lowest = v;
            if (v > highest) high = i, highest = v;
        }
        keep(std::min(low, high), low < high ? lowest : highest);
        if (low != high) keep(std::max(low, high), low < high ? highest : lowest);
    }
}

bool scope_capture(ScpiLink& link, const InstrumentDesc& desc, const std::string& idn, const ScopeAsk& ask, const std::shared_ptr<const HwGate>& gate, const std::atomic<bool>& stop,
                   ScopeTrace* out, std::string* why) {
    Capture c{InstrumentTalk(link, desc, gate, &stop), ask, stop, {}, why};
    out->model = instrument_model(idn);
    out->channels.clear();
    for (const auto& [name, query] : desc.was) {
        std::string got;
        if (!c.talk.ask(query, &got, why)) return false;
        c.was.emplace_back(name, last_word(got));
    }
    const bool ok = c.all(out);
    c.put_back(link, gate);
    return ok;
}

std::string scope_vcd(const ScopeTrace& t) {
    double first = 0, dt = 1;
    bool any = false;
    for (const ScopeChannel& c : t.channels) {
        first = any ? std::min(first, c.t0) : c.t0;
        dt = any ? std::min(dt, c.dt) : c.dt;
        any = true;
    }
    // (A unit well under a sample, so that no sample is moved by more than a thousandth of one.)
    const char* unit = dt >= 1e-6 ? "1ns" : dt >= 1e-9 ? "1ps" : "1fs";
    const double per = dt >= 1e-6 ? 1e9 : dt >= 1e-9 ? 1e12 : 1e15;
    std::string out = "$version blit plot $end\n$comment " + t.model;
    if (t.placed) out += ", its first sample at unix_ns=" + std::to_string(t.trigger_unix_ns + std::llround(first * 1e9));
    out += " $end\n$timescale " + std::string(unit) + " $end\n$scope module scope $end\n";
    std::vector<char> ids;
    for (size_t i = 0; i < t.channels.size(); ++i) {
        ids.push_back(static_cast<char>('"' + i));
        out += "$var real 64 " + std::string(1, ids.back()) + " " + t.channels[i].name + " $end\n";
    }
    out += "$var wire 1 ! trigger $end\n$upscope $end\n$enddefinitions $end\n";
    const u64 trigger = first < 0 ? static_cast<u64>(std::llround(-first * per)) : 0;
    std::vector<size_t> next(t.channels.size());
    std::vector<float> last(t.channels.size());
    const auto time_of = [&](size_t c) {
        const ScopeChannel& s = t.channels[c];
        return next[c] < s.at.size() ? static_cast<u64>(std::llround((s.t0 - first + static_cast<double>(s.at[next[c]]) * s.dt) * per)) : ~u64{0};
    };
    char b[64];
    bool triggered = false;
    u64 written = ~u64{0}, end = 0;
    const auto at = [&](u64 when) {
        if (when != written) out += "#" + std::to_string(when) + "\n";
        written = when;
    };
    at(0);
    out += trigger ? "0!\n" : "1!\n";
    triggered = trigger == 0;
    for (;;) {
        u64 now = ~u64{0};
        for (size_t c = 0; c < next.size(); ++c) now = std::min(now, time_of(c));
        if (now == ~u64{0}) break;
        if (!triggered && now >= trigger) at(trigger), out += "1!\n", triggered = true;
        for (size_t c = 0; c < next.size(); ++c) {
            if (time_of(c) != now) continue;
            const float v = t.channels[c].volts[next[c]];
            if (next[c]++ && v == last[c]) continue;
            last[c] = v;
            at(now);
            std::snprintf(b, sizeof b, "r%.6g %c\n", static_cast<double>(v), ids[c]);
            out += b;
        }
        end = now;
    }
    at(end);  // (to its last sample, though nothing changed there)
    return out;
}

std::string scope_words(const ScopeTrace& t) {
    std::string out;
    for (size_t i = 0; i < t.channels.size(); ++i) out += (i == 0 ? "" : i + 1 == t.channels.size() ? " and " : ", ") + t.channels[i].name;
    if (t.channels.empty()) return out;
    const ScopeChannel& c = t.channels.front();
    out += ", " + std::to_string(c.samples) + " samples" + (t.channels.size() > 1 ? " each, " : ", ") + moment_text(std::llround(c.dt * 1e9)) + " apart";
    if (c.dt < 1e-9) out = out.substr(0, out.rfind(", ") + 2) + instrument_number_text(c.dt * 1e12) + " ps apart";
    if (c.of > 1) out += " (the lowest and highest of every " + std::to_string(c.of) + " kept)";
    return out;
}

}  // namespace blit
