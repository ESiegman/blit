// The time-axis bus (timebus.hpp): clocks mapped and fitted, counters
// unwrapped, the shared cursor and its sources, and its report.
#include "timebus.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "u128.hpp"

namespace blit {

namespace {

// A double as an i64, rounded, held inside what an i64 can take.
i64 round_i64(double x) {
    if (!std::isfinite(x)) return 0;
    if (x >= 9.2e18) return static_cast<i64>(9'200'000'000'000'000'000ll);
    if (x <= -9.2e18) return -static_cast<i64>(9'200'000'000'000'000'000ll);
    return std::llround(x);
}

// One least-squares pass (x and y about the first pair, then about their
// means: Unix ns are too large for a double to sum).
TimeMap fit_once(std::span<const TimePair> p) {
    TimeMap m;
    if (p.empty()) return m;
    m.known = true;
    const i64 x0 = p[0].local, y0 = p[0].bus;
    double mx = 0, my = 0;
    for (const TimePair& q : p) mx += static_cast<double>(q.local - x0), my += static_cast<double>(q.bus - y0);
    const double n = static_cast<double>(p.size());
    mx /= n, my /= n;
    double sxx = 0, sxy = 0;
    for (const TimePair& q : p) {
        const double dx = static_cast<double>(q.local - x0) - mx, dy = static_cast<double>(q.bus - y0) - my;
        sxx += dx * dx, sxy += dx * dy;
    }
    const double slope = sxx > 0 ? sxy / sxx : 1;
    m.drift = std::isfinite(slope) && slope > 0 ? slope - 1 : 0;
    // bus = y0 + my + slope * (local - x0 - mx) = local + offset + drift * local
    m.offset = (y0 - x0) + round_i64(my - mx - m.drift * (static_cast<double>(x0) + mx));
    return m;
}

const char* kind_name(TimeBus::Kind k) {
    switch (k) {
        case TimeBus::Kind::kWave: return "waves";
        case TimeBus::Kind::kTrace: return "trace";
        case TimeBus::Kind::kLog: return "log";
        case TimeBus::Kind::kClock: return "device's clock";
        case TimeBus::Kind::kOther: break;
    }
    return "other";
}

std::string trimmed(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.remove_suffix(1);
    return std::string(s);
}

bool all_digits(std::string_view s) {
    return !s.empty() && std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; });
}

// Digits as a u64 (false past u64's range).
bool digits_u64(std::string_view s, u64* out) {
    if (!all_digits(s) || s.size() > 20) return false;
    u64 v = 0;
    for (const char c : s) {
        const u64 d = static_cast<u64>(c - '0');
        if (v > (~0ull - d) / 10) return false;
        v = v * 10 + d;
    }
    *out = v;
    return true;
}

// "SS" or "SS.fff" as ns.
bool seconds_ns(std::string_view s, u64* ns) {
    const size_t dot = s.find('.');
    u64 whole = 0, frac = 0;
    if (!digits_u64(s.substr(0, dot), &whole) || whole > 18'000'000'000ull) return false;
    if (dot != std::string_view::npos) {
        const std::string_view f = s.substr(dot + 1);
        if (!all_digits(f)) return false;
        for (size_t i = 0; i < 9; ++i) frac = frac * 10 + (i < f.size() ? static_cast<u64>(f[i] - '0') : 0);
    }
    *ns = whole * 1'000'000'000ull + frac;
    return true;
}

std::string fixed_trimmed(double v, int places) {
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", places, v);
    std::string s = b;
    if (s.find('.') != std::string::npos) {
        while (s.back() == '0') s.pop_back();
        if (s.back() == '.') s.pop_back();
    }
    return s;
}

// Days since 1970-01-01 as a date (H. Hinnant's civil_from_days).
void civil(i64 z, i64* y, unsigned* m, unsigned* d) {
    z += 719468;
    const i64 era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp < 10 ? mp + 3 : mp - 9;
    *y = static_cast<i64>(yoe) + era * 400 + (*m <= 2 ? 1 : 0);
}

std::string cell(std::string s) {
    std::string out;
    for (const char c : s) {
        if (c == '|') out += '\\';
        out += c == '\n' ? ' ' : c;
    }
    return out;
}

}  // namespace

// ---------------------------------------------------------------- maps and fits

i64 TimeMap::to_bus(i64 local) const { return offset + local + round_i64(static_cast<double>(local) * drift); }

i64 TimeMap::to_local(i64 bus) const {
    const i64 d = bus - offset;
    if (!(1 + drift > 0)) return d;
    return d - round_i64(static_cast<double>(d) * drift / (1 + drift));
}

TimeMap time_fit(std::span<const TimePair> pairs) {
    TimeMap m = fit_once(pairs);
    if (pairs.size() < 4) return m;
    // (The pair farthest from the line left out while it is more than five
    // times the median distance, and a microsecond: a tenth of them at
    // most, and eight.)
    std::vector<TimePair> kept(pairs.begin(), pairs.end());
    std::vector<i64> off, sorted;
    for (size_t round = 0; round < std::min<size_t>(8, pairs.size() / 10 + 1) && kept.size() > 3; ++round) {
        off.clear();
        for (const TimePair& p : kept) off.push_back(std::llabs(p.bus - m.to_bus(p.local)));
        sorted = off;
        std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 2), sorted.end());
        const i64 median = sorted[sorted.size() / 2];
        const size_t worst = static_cast<size_t>(std::ranges::max_element(off) - off.begin());
        if (off[worst] <= std::max<i64>(1000, median >= 1'000'000'000'000'000'000ll ? median : median * 5)) break;
        kept.erase(kept.begin() + static_cast<std::ptrdiff_t>(worst));
        m = fit_once(kept);
    }
    return m;
}

// ---------------------------------------------------------------- counters

u64 CounterUnwrap::span(u32 bits) { return bits == 0 || bits >= 64 ? 0 : 1ull << bits; }

u64 CounterUnwrap::next(u64 raw) {
    if (!started) {
        started = true;
        last = value = bits && bits < 64 ? raw & (span(bits) - 1) : raw;
        return value;
    }
    auto back = [&](u64 by) { value -= std::min(value, by); };
    if (bits == 0) {  // (its width not known yet)
        if (raw >= last) {
            value += raw - last;
        } else {
            u32 w = 8;
            while (w < 32 && last >= span(w)) w += 8;
            const u64 s = last < span(32) ? span(w) : 0;
            if (s && last >= s / 2 && last - raw > s / 2) {
                bits = w, ++wraps;
                value += s - last + raw;
            } else {
                back(last - raw);
            }
        }
        last = raw;
        return value;
    }
    if (bits >= 64) {
        if (raw >= last) value += raw - last;
        else back(last - raw);
        last = raw;
        return value;
    }
    const u64 s = span(bits), mask = s - 1;
    raw &= mask;
    const u64 d = (raw - last) & mask;
    if (d >= s / 2) {
        back(s - d);
        if (raw > last) --wraps;
    } else {
        value += d;
        if (raw < last) ++wraps;
    }
    last = raw;
    return value;
}

u64 ticks_to_ns(u64 ticks, u64 hz) {
    if (!hz) return 0;
    const u128 ns = static_cast<u128>(ticks) * static_cast<u128>(1'000'000'000ull) / static_cast<u128>(hz);
    return ns > static_cast<u128>(~0ull) ? ~0ull : static_cast<u64>(ns);
}

void ClockTrack::reset() {
    unwrap = {};
    pairs.clear();
    fit = {};
    ++gen;
}

void ClockTrack::add(u64 raw, i64 host_ns, u64 ns_per) {
    const CounterUnwrap before = unwrap;
    ns_per = std::max<u64>(ns_per, 1);
    TimePair p{static_cast<i64>(unwrap.next(raw) * ns_per), host_ns};
    // (A reset of the device: far off the fit, once there is enough to fit
    // well, two seconds of eight readings or more.)
    if (pairs.size() >= 8 && host_ns - pairs.front().bus >= 2'000'000'000ll) {
        if (!fit.known || ++since >= 32) fit = time_fit(pairs), since = 0;
        if (std::llabs(fit.to_bus(p.local) - host_ns) > 250'000'000ll) {
            fit = {};
            const u32 bits = before.bits;
            unwrap = {};
            unwrap.bits = bits;
            pairs.clear();
            ++resets;
            p.local = static_cast<i64>(unwrap.next(raw) * ns_per);
        }
    }
    pairs.push_back(p);
    if (pairs.size() > kMost) {
        std::vector<TimePair> thin;
        thin.reserve(pairs.size() / 2 + 1);
        for (size_t i = 0; i < pairs.size(); i += 2) thin.push_back(pairs[i]);
        if (thin.back().local != pairs.back().local) thin.push_back(pairs.back());
        pairs = std::move(thin);
    }
    ++gen;
}

// ---------------------------------------------------------------- text

bool target_time_parse(std::string_view text, u64* value, bool* seconds) {
    const std::string s = trimmed(text);
    if (s.empty()) return false;
    if (all_digits(s)) {
        *seconds = false;
        return digits_u64(s, value);
    }
    const size_t c1 = s.find(':');
    if (c1 == std::string::npos) {
        if (!seconds_ns(s, value)) return false;
        *seconds = true;
        return true;
    }
    // H:MM:SS.fff or MM:SS.fff
    std::vector<std::string_view> parts;
    std::string_view rest = s;
    for (size_t at; (at = rest.find(':')) != std::string_view::npos; rest.remove_prefix(at + 1)) parts.push_back(rest.substr(0, at));
    parts.push_back(rest);
    if (parts.size() > 3) return false;
    u64 ns = 0;
    if (!seconds_ns(parts.back(), &ns)) return false;
    u64 mult = 60;
    for (size_t i = parts.size() - 1; i-- > 0;) {
        u64 v = 0;
        if (!digits_u64(parts[i], &v) || v > 1'000'000) return false;
        ns += v * mult * 1'000'000'000ull;
        mult *= 60;
    }
    *value = ns;
    *seconds = true;
    return true;
}

void clock_track_add(ClockTrack& track, std::string_view target_ts, i64 host_ns) {
    u64 v = 0;
    bool seconds = false;
    if (!target_time_parse(target_ts, &v, &seconds)) return;
    if (seconds && v % 1000 == 0) track.add(v / 1000, host_ns, 1000);
    else track.add(v, host_ns);
}

bool vcd_time_origin(std::string_view head, i64* unix_ns) {
    const size_t defs = head.find("$enddefinitions");
    if (defs != std::string_view::npos) head = head.substr(0, defs);
    for (size_t at = 0; (at = head.find("$comment", at)) != std::string_view::npos;) {
        at += 8;
        const size_t end = head.find("$end", at);
        const std::string_view body = head.substr(at, end == std::string_view::npos ? std::string_view::npos : end - at);
        if (const size_t k = body.find("unix_ns="); k != std::string_view::npos) {
            size_t e = k + 8;
            while (e < body.size() && body[e] >= '0' && body[e] <= '9') ++e;
            u64 v = 0;
            if (digits_u64(body.substr(k + 8, e - k - 8), &v) && v <= 9'000'000'000'000'000'000ull) {
                *unix_ns = static_cast<i64>(v);
                return true;
            }
        }
        if (end == std::string_view::npos) break;
        at = end;
    }
    return false;
}

bool duration_parse(std::string_view text, i64* ns) {
    std::string s = trimmed(text);
    bool neg = false;
    if (!s.empty() && (s[0] == '-' || s[0] == '+')) neg = s[0] == '-', s.erase(0, 1);
    size_t i = 0;
    while (i < s.size() && ((s[i] >= '0' && s[i] <= '9') || s[i] == '.')) ++i;
    const std::string num = s.substr(0, i);
    if (num.empty() || num == "." || std::ranges::count(num, '.') > 1) return false;
    std::string unit = trimmed(std::string_view(s).substr(i));
    double mult = 1;
    if (unit.empty() || unit == "ns") mult = 1;
    else if (unit == "us" || unit == "\xC2\xB5s" || unit == "\xCE\xBCs") mult = 1e3;
    else if (unit == "ms") mult = 1e6;
    else if (unit == "s") mult = 1e9;
    else if (unit == "min") mult = 60e9;
    else if (unit == "h") mult = 3600e9;
    else return false;
    const double v = std::strtod(num.c_str(), nullptr) * mult;
    if (!std::isfinite(v) || v > 9e18) return false;
    *ns = (neg ? -1 : 1) * std::llround(v);
    return true;
}

std::string time_span_text(i64 ns) {
    const std::string sign = ns < 0 ? "-" : "";
    const double a = std::fabs(static_cast<double>(ns));
    if (a < 1e3) return sign + std::to_string(std::llabs(ns)) + " ns";
    if (a < 1e6) return sign + fixed_trimmed(a / 1e3, 3) + " \xC2\xB5s";
    if (a < 1e9) return sign + fixed_trimmed(a / 1e6, 3) + " ms";
    return sign + fixed_trimmed(a / 1e9, 3) + " s";
}

std::string bus_time_text(i64 ns) {
    if (ns < 100'000'000'000'000'000ll) return time_span_text(ns);
    const i64 day_ns = 86'400'000'000'000ll;
    const i64 days = ns / day_ns, in_day = ns % day_ns;
    i64 y = 0;
    unsigned m = 0, d = 0;
    civil(days, &y, &m, &d);
    const i64 secs = in_day / 1'000'000'000ll, frac = in_day % 1'000'000'000ll;
    char b[80];
    std::snprintf(b, sizeof b, "%04lld-%02u-%02u %02lld:%02lld:%02lld.%09lld UTC", static_cast<long long>(y), m, d, static_cast<long long>(secs / 3600),
                  static_cast<long long>(secs / 60 % 60), static_cast<long long>(secs % 60), static_cast<long long>(frac));
    return b;
}

// ---------------------------------------------------------------- the bus

TimeBus::Source& TimeBus::join(u64 id, std::string name, Kind kind, TimeMap map) {
    if (Source* s = find(id)) {
        s->name = std::move(name);
        s->kind = kind;
        // (A clock it learned since, a dump's wall clock read later: taken, unless lined up by hand.)
        if (s->pairs.empty() && (map.known != s->base.known || map.offset != s->base.offset)) {
            s->base = s->map = map;
            s->linked = s->linked || map.known;
        }
        return *s;
    }
    Source s;
    s.id = id;
    s.name = std::move(name);
    s.kind = kind;
    s.base = s.map = map;
    s.linked = map.known;
    s.seen = gen_;
    sources_.push_back(std::move(s));
    return sources_.back();
}

void TimeBus::leave(u64 id) {
    std::erase_if(sources_, [&](const Source& s) { return s.id == id; });
}

TimeBus::Source* TimeBus::find(u64 id) {
    for (Source& s : sources_)
        if (s.id == id) return &s;
    return nullptr;
}

const TimeBus::Source* TimeBus::find(u64 id) const {
    for (const Source& s : sources_)
        if (s.id == id) return &s;
    return nullptr;
}

bool TimeBus::set_cursor(u64 from, i64 local) {
    Source* s = find(from);
    if (!s || !s->linked) return false;
    cursor_ = s->map.to_bus(local);
    ++gen_;
    from_ = from;
    s->seen = gen_;
    s->last = local, s->has_last = true;
    return true;
}

void TimeBus::set_bus_cursor(i64 bus) {
    cursor_ = bus;
    ++gen_;
    from_ = 0;
}

bool TimeBus::observe(u64 id, i64 local) {
    Source* s = find(id);
    if (!s) return false;
    if (!s->has_last) {
        s->last = local, s->has_last = true;
        return false;
    }
    if (s->last == local) return false;
    if (!set_cursor(id, local)) s->last = local;
    return true;
}

std::optional<i64> TimeBus::follow(u64 id) {
    Source* s = find(id);
    if (!s || !s->linked || !has_cursor() || s->seen == gen_) return std::nullopt;
    s->seen = gen_;
    if (from_ == id) return std::nullopt;
    return s->map.to_local(cursor_);
}

void TimeBus::shown(u64 id, i64 local) {
    if (Source* s = find(id)) s->last = local, s->has_last = true;
}

void TimeBus::link(u64 id, bool on) {
    Source* s = find(id);
    if (!s) return;
    s->linked = on;
    if (on) s->seen = 0;  // (to the cursor at the next follow)
}

bool TimeBus::align(u64 id, i64 local, std::string* why) {
    Source* s = find(id);
    if (!s) return *why = "This tab shows no time the bus knows", false;
    if (!has_cursor()) return *why = "There is no shared cursor yet: move the cursor in a tab whose time is known (a log, a PPK2 recording) first", false;
    if (from_ == id) return *why = "The shared cursor was last moved here: move it in the tab to line this one up with first", false;
    if (s->heard) s->pairs.clear(), s->heard = false;
    std::erase_if(s->pairs, [&](const TimePair& p) { return p.local == local; });
    s->pairs.push_back({local, cursor_});
    if (s->pairs.size() > 64) s->pairs.erase(s->pairs.begin());
    s->map = time_fit(s->pairs);
    s->linked = true;
    s->seen = gen_;
    s->last = local, s->has_last = true;
    return true;
}

void TimeBus::calibrate(u64 id, std::vector<TimePair> pairs) {
    Source* s = find(id);
    if (!s) return;
    s->pairs = std::move(pairs);
    s->heard = true;
    s->map = s->pairs.empty() ? s->base : time_fit(s->pairs);
}

void TimeBus::nudge(u64 id, i64 by) {
    Source* s = find(id);
    if (!s) return;
    s->map.offset += by;
    for (TimePair& p : s->pairs) p.bus += by;  // (kept through a fit again)
    if (s->pairs.empty()) s->base.offset += by;
}

void TimeBus::clear(u64 id) {
    Source* s = find(id);
    if (!s) return;
    s->pairs.clear();
    s->heard = false;
    s->map = s->base;
    s->linked = s->base.known;
}

std::string TimeBus::report() const {
    std::string out = "# The time bus\n\nOne time cursor shared by the tabs that show time: moving it in one linked tab moves the others there.\n\n";
    const Source* from = find(from_);
    if (!has_cursor()) {
        out += "There is no shared cursor yet: move the cursor in a tab that shows time.\n\n";
    } else {
        out += "**The shared cursor:** " + bus_time_text(cursor_);
        if (from) out += ", moved there in " + from->name;
        out += " (" + std::to_string(gen_) + (gen_ == 1 ? " move" : " moves") + ").\n\n";
    }
    if (sources_.empty()) return out + "No tab that shows time is open.\n";
    out += "| Tab | What | Linked | Its clock | Offset | Drift | Pairs | The cursor in its time |\n|---|---|---|---|---|---|---|---|\n";
    for (const Source& s : sources_) {
        std::string clock;
        if (!s.pairs.empty()) clock = s.heard ? "fitted to the host's, as heard" : "lined up by hand";
        else if (s.map.known) clock = "wall clock";
        else clock = "its own, not lined up";
        const std::string offset = !s.map.known && !s.linked ? "\xE2\x80\x94"
                                   : std::llabs(s.map.offset) >= 100'000'000'000'000'000ll ? "0 at " + bus_time_text(s.map.offset)
                                                                                           : time_span_text(s.map.offset);
        std::string drift = "\xE2\x80\x94";
        if (s.map.known && s.pairs.size() >= 2) {
            if (std::fabs(s.map.drift) >= 0.01) {
                drift = fixed_trimmed(1 + s.map.drift, 6) + " ns a tick";
            } else {
                char b[48];
                std::snprintf(b, sizeof b, "%+.3f ppm", s.map.drift_ppm());
                drift = b;
            }
        } else if (s.map.known) {
            drift = "0";
        }
        std::string there = "\xE2\x80\x94";
        if (has_cursor() && (s.linked || s.map.known)) {
            const i64 l = s.map.to_local(cursor_);
            there = s.kind == Kind::kLog ? bus_time_text(l) : time_span_text(l);
        }
        out += "| " + cell(s.name) + " | " + kind_name(s.kind) + " | " + (s.linked ? "yes" : "no") + " | " + clock + " | " + offset + " | " + drift + " | " +
               std::to_string(s.pairs.size()) + " | " + there + " |\n";
    }
    out += "\nCommands: **Align this tab's time with the shared cursor** (twice, at two places, and its drift is fitted), **Link this tab's time cursor (on or off)**, "
           "**Shift this tab's time by…**, **Clear this tab's time alignment**.\n";
    return out;
}

}  // namespace blit
