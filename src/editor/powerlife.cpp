// Sleeps, wakes and a battery's life from a current (powerlife.hpp).
#include "powerlife.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>

#include "json.hpp"
#include "regex.hpp"
#include "timebus.hpp"

namespace blit {

const char* const kPowerConfigExample = R"({
  "states": { "Standby": "2 uA", "Stop": "20 uA" },
  "log": {
    "names": { "4": "RTC alarm" }
  },
  "wakes": { "D1": "Button" },
  "battery": { "mAh": 230, "usable": 85, "self_discharge": 1 },
  "use": { "RTC alarm": "every 15 min", "Button": "20 a day" }
}
)";

namespace {

constexpr double kYearHours = 8766;  // (365.25 days)
constexpr double kEarly = 0.05;      // seconds a line's time may be before what it is about (the clocks' own error)

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

std::string_view trimmed(std::string_view s, std::string_view of = " \t\r\n") {
    const size_t a = s.find_first_not_of(of);
    if (a == std::string_view::npos) return {};
    return s.substr(a, s.find_last_not_of(of) - a + 1);
}

std::string fixed(double v, int places) {
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", places, v);
    return b;
}

// Three figures or so, whatever the size.
std::string figures(double v) {
    const double a = std::fabs(v);
    return fixed(v, a >= 99.95 ? 0 : a >= 9.995 ? 1 : 2);
}

std::string current_words(double ua) {
    const double a = std::fabs(ua) * 1.0005;  // (999.9 is 1.00 of the next)
    if (a >= 1e6) return figures(ua / 1e6) + " A";
    if (a >= 1e3) return figures(ua / 1e3) + " mA";
    if (a >= 1 || a == 0) return figures(ua) + " \xC2\xB5" "A";
    return figures(ua * 1e3) + " nA";
}

std::string charge_words(double uc) {
    const double a = std::fabs(uc) * 1.0005;
    if (a >= 1e6) return figures(uc / 1e6) + " C";
    if (a >= 1e3) return figures(uc / 1e3) + " mC";
    return figures(uc) + " \xC2\xB5" "C";
}

std::string span_words(double s) {
    if (s >= 7200) return figures(s / 3600) + " h";
    if (s >= 120) return figures(s / 60) + " min";
    if (s >= 0.9995) return figures(s) + " s";
    if (s >= 0.9995e-3) return figures(s * 1e3) + " ms";
    return figures(s * 1e6) + " \xC2\xB5s";
}

std::string life_words(double hours) {
    if (!std::isfinite(hours)) return "for ever";
    if (hours < 48) return figures(hours) + " hours";
    const double days = hours / 24;
    if (days < 730) return figures(days) + " days";
    return fixed(hours / kYearHours, 1) + " years";
}

std::string percent(double part, double all) { return fixed(all > 0 ? 100 * part / all : 0, 1) + "%"; }

// A number as it was given: "85", "3.7".
std::string given(double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}

// A name in a table's cell.
std::string cell(std::string_view s) {
    std::string out;
    for (const char c : s) {
        if (c == '|' || c == '`' || c == '*' || c == '_' || c == '<' || c == '\\' || c == '[') out += '\\';
        out += c;
    }
    return out;
}

// A regular expression as most programs write one, as Vim's \v has it
// (regex.hpp: no pattern of a project's takes for ever here).
std::string very_magic(std::string_view p) {
    std::string out = "\\v\\c";
    for (size_t i = 0; i < p.size(); ++i) {
        const char c = p[i];
        const std::string_view rest = p.substr(i);
        if (rest.starts_with("(?:")) {
            out += "%(", i += 2;
        } else if (rest.starts_with("\\b")) {
            out += "%(<|>)", ++i;
        } else if (c == '\\' && i + 1 < p.size()) {
            out += c, out += p[++i];
        } else if (c == '[') {
            // (A class: \w and the like in it, which Vim's has not, written out.)
            size_t e = i + 1;
            if (e < p.size() && p[e] == '^') ++e;
            if (e < p.size() && p[e] == ']') ++e;
            while (e < p.size() && p[e] != ']') e += p[e] == '\\' ? 2 : 1;
            for (size_t k = i; k <= std::min(e, p.size() - 1); ++k) {
                const std::string_view at = p.substr(k);
                if (at.starts_with("\\w")) out += "0-9A-Za-z_", ++k;
                else if (at.starts_with("\\d")) out += "0-9", ++k;
                else if (at.starts_with("\\s")) out += " \\t", ++k;
                else if (at[0] == '\\' && at.size() > 1) out += at.substr(0, 2), ++k;
                else out += at[0];
            }
            i = e;
        } else if (c == '*' || c == '+' || c == '?' || c == '{') {
            const size_t e = c == '{' ? p.find('}', i) : i;
            if (e == std::string_view::npos) {
                out += "\\{";
                continue;
            }
            const bool lazy = e + 1 < p.size() && p[e + 1] == '?';
            const std::string_view times = c == '{' ? p.substr(i + 1, e - i - 1) : c == '*' ? "" : c == '+' ? "1," : "0,1";
            if (lazy) out += "{-" + std::string(times) + "}";
            else out += p.substr(i, e - i + 1);
            i = e + lazy;
        } else {
            if (c == '=' || c == '@' || c == '%' || c == '<' || c == '>' || c == '&' || c == '~') out += '\\';
            out += c;
        }
    }
    return out;
}

using Pattern = std::shared_ptr<const VimRegex>;

bool compiled(const std::string& pattern, Pattern* out, std::string* why) {
    std::string no;
    *out = VimRegex::compile(very_magic(pattern), {}, &no);
    if (!*out) *why = "not a regular expression: " + pattern;
    return *out != nullptr;
}

// Whether it is in a line, and what its first group took (the whole, where it has none).
bool found_in(const Pattern& p, const std::string& text, std::string* first) {
    RegexMatch m;
    if (!p->search(text, 0, text.size(), &m)) return false;
    const u64* const g = m.group[1][0] == RegexMatch::kUnset ? m.group[0] : m.group[1];
    *first = text.substr(g[0], g[1] - g[0]);
    return true;
}

// ---------------------------------------------------------------- when it slept

// The microamps between a current's two levels: 0 where it has only one.
// Its values' logarithms, in bins that count as the logarithm of how long
// each was held, so that a day asleep doesn't hide a millisecond awake,
// split where the two sides are furthest apart (Otsu's method).
double level_between(const PowerTrace& t) {
    constexpr double kLeast = 1e-3;  // (a nanoamp: a meter's noise goes below 0)
    constexpr int kPer = 16, kBins = 10 * kPer;
    std::array<double, kBins> held{};
    double least = 0, was = t.start;
    for (size_t i = 0; i < t.at.size(); ++i) {
        const double dt = t.at[i] - was;
        was = t.at[i];
        if (dt <= 0) continue;
        if (least <= 0 || dt < least) least = dt;
        const double v = std::max(kLeast, static_cast<double>(t.ua[i]));
        held[static_cast<size_t>(std::clamp(static_cast<int>(std::log10(v / kLeast) * kPer), 0, kBins - 1))] += dt;
    }
    double all = 0, sum = 0;
    for (size_t i = 0; i < held.size(); ++i) {
        held[i] = held[i] > 0 ? std::log1p(held[i] / least) : 0;
        all += held[i], sum += held[i] * static_cast<double>(i);
    }
    if (all <= 0) return 0;
    double best = 0, low = 0, low_sum = 0, low_mean = 0, high_mean = 0;
    for (size_t i = 0; i + 1 < held.size(); ++i) {
        low += held[i], low_sum += held[i] * static_cast<double>(i);
        if (low <= 0 || all - low <= 0) continue;
        const double a = low_sum / low, b = (sum - low_sum) / (all - low);
        const double apart = low * (all - low) * (b - a) * (b - a);
        if (apart > best * (1 + 1e-12)) best = apart, low_mean = a, high_mean = b;
    }
    // (Less than four times apart: one level, and its noise.)
    if (high_mean - low_mean < kPer * 0.6) return 0;
    return kLeast * std::pow(10, ((low_mean + high_mean) / 2 + 0.5) / kPer);
}

const PowerTrace::Input* input_of(const PowerTrace& t, std::string_view name, const std::array<std::string, 8>& names) {
    for (const PowerTrace::Input& in : t.inputs)
        if (lower(in.name) == lower(name)) return &in;
    for (size_t k = 0; k < names.size(); ++k)
        if (!names[k].empty() && names[k] == name)
            for (const PowerTrace::Input& in : t.inputs)
                if (in.name == "D" + std::to_string(k)) return &in;
    return nullptr;
}

struct Span {
    double from, to;
    bool asleep;
};

// The spans of a level that changes at `changes`, those shorter than
// `shortest` made part of what is around them.
std::vector<Span> spans_of(const std::vector<std::pair<double, bool>>& changes, double start, double end, double shortest) {
    std::vector<Span> out;
    for (size_t i = 0; i < changes.size(); ++i) {
        const double from = i ? std::max(start, changes[i].first) : start, to = i + 1 < changes.size() ? std::min(end, changes[i + 1].first) : end;
        if (to <= from) continue;
        if (!out.empty() && out.back().asleep == changes[i].second) {
            out.back().to = to;
            continue;
        }
        // (Too short, with the same on both sides: a regulator's pulse, a dip between two peaks. At an end there is no telling.)
        if (!out.empty() && to - from < shortest && to < end) {
            out.back().to = to;
            continue;
        }
        out.push_back({from, to, changes[i].second});
    }
    return out;
}

// ---------------------------------------------------------------- what the log said

struct Said {
    double at = 0;
    bool sleep = false;
    std::string what;
};

std::string plain(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size() && out.size() < 400; ++i) {
        if (s[i] == '\x1b') {  // (a colour, as ESC [ ... m)
            if (i + 1 < s.size() && s[i + 1] == '[')
                for (i += 2; i < s.size() && !(s[i] >= '@' && s[i] <= '~');) ++i;
            continue;
        }
        out += static_cast<unsigned char>(s[i]) < ' ' ? ' ' : s[i];
    }
    return out;
}

// What woke it, as the project names it: its text's own name, or its number's bits'.
std::string cause_of(const std::string& said, const PowerConfig& c) {
    std::string s(trimmed(said, " \t\r\n.,;:!\"'()[]"));
    if (lower(s).starts_with("the ")) s.erase(0, 4);
    std::optional<u64> n;
    {
        const bool hex = s.starts_with("0x") || s.starts_with("0X");
        u64 v = 0;
        const char* const end = s.data() + s.size();
        const auto r = std::from_chars(s.data() + (hex ? 2 : 0), end, v, hex ? 16 : 10);
        if (r.ec == std::errc() && r.ptr == end) n = v;
    }
    for (const auto& [text, name] : c.names) {
        if (lower(text) == lower(s)) return name;
        if (!n) continue;
        const bool hex = text.starts_with("0x") || text.starts_with("0X");
        u64 v = 0;
        const char* const end = text.data() + text.size();
        const auto r = std::from_chars(text.data() + (hex ? 2 : 0), end, v, hex ? 16 : 10);
        if (r.ec == std::errc() && r.ptr == end && v == *n) return name;
    }
    std::string bits;
    if (n)
        for (const auto& [mask, name] : c.bits)
            if ((*n & mask) == mask && mask) bits += (bits.empty() ? "" : " + ") + name;
    if (!bits.empty()) return bits;
    size_t most = std::min<size_t>(60, s.size());
    while (most > 0 && most < s.size() && (static_cast<unsigned char>(s[most]) & 0xC0) == 0x80) --most;  // (no character cut in two)
    return s.substr(0, most);
}

// (The words firmware usually says it in: "Entering Stop 2 mode", "Going to
// deep sleep"; "Wakeup cause: 4", "Woken by the button", "Wake up from timer".)
constexpr const char* kSleepWords = R"(\b(?:enter(?:ing|s)?|go(?:ing|es)?(?: back)? (?:in)?to)\s+(?:the\s+)?((?:[\w-]+ ){0,2}?(?:\w*sleep|stop|standby|hibernat\w*|suspend|shutdown|low[ -]power)(?: ?\d+)?)\b)";
constexpr const char* kWakeWords[] = {
    R"(\bwak\w*[ _-]?(?:up)?[ _-](?:cause|reason|source)s?\b\s*(?:is|was|[:=])?\s*(\S.*))",
    R"(\b(?:wake|woke|waking|woken|awoken)[ _-]?(?:up)?\s+(?:caused |triggered )?(?:by|due to|because of)\s*:?\s*(?:the |an? )?(\S.*))",
    R"(\b(?:wake|woke|waking|woken|awoken)[ _-]?(?:up)?\s+from\s*:?\s*(?:the |an? )?(\S.*))",
};

std::vector<Said> said_in(const std::vector<PowerLogLine>& log, i64 origin, const PowerConfig& c, std::string* why) {
    std::vector<Said> out;
    Pattern sleep, usual_sleep;
    std::vector<Pattern> wakes;
    if (!compiled(kSleepWords, &usual_sleep, why)) return out;
    if (!compiled(c.sleep_line.empty() ? kSleepWords : c.sleep_line, &sleep, why)) return out;
    if (!c.wake_line.empty()) {
        if (!compiled(c.wake_line, &wakes.emplace_back(), why)) return out;
    } else {
        for (const char* w : kWakeWords)
            if (!compiled(w, &wakes.emplace_back(), why)) return out;
    }
    for (const PowerLogLine& l : log) {
        const std::string text = plain(l.text);
        const double at = static_cast<double>(l.unix_ns - origin) * 1e-9;
        std::string what, none;
        bool done = false;
        for (const Pattern& w : wakes) {
            if (!found_in(w, text, &what)) continue;
            // ("Wakeup from deep sleep" says where from, not why.)
            if (c.wake_line.empty() && &w == &wakes.back() && found_in(usual_sleep, "go to " + what, &none)) continue;
            out.push_back({at, false, cause_of(what, c)});
            done = true;
            break;
        }
        if (!done && found_in(sleep, text, &what)) out.push_back({at, true, std::string(trimmed(what))});
    }
    return out;
}

// The state's name as .blit/power.json has it, where it is one of its ("stop 2 mode" is its "Stop 2").
std::string state_named(const std::string& said, const PowerConfig& c) {
    auto bare = [](std::string_view s) {
        std::string out;
        for (const char ch : lower(s))
            if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) out += ch;
        if (out.ends_with("mode")) out.resize(out.size() - 4);
        return out;
    };
    for (const auto& [name, ua] : c.states)
        if (bare(name) == bare(said)) return name;
    std::string s = said;
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}

}  // namespace

// ---------------------------------------------------------------- .blit/power.json

bool power_rate_parse(std::string_view text, double* per_second) {
    const std::string s = lower(trimmed(text));
    if (s == "never") return *per_second = 0, true;
    auto seconds_in = [](std::string_view unit) -> double {
        unit = trimmed(unit);
        if (unit.ends_with('s') && unit.size() > 1) unit.remove_suffix(1);
        return unit == "second" || unit == "s" ? 1 : unit == "minute" || unit == "min" ? 60 : unit == "hour" || unit == "h" ? 3600 : unit == "day" ? 86400 : unit == "week" ? 604800 : unit == "month" ? 86400 * 365.25 / 12 : unit == "year" ? 86400 * 365.25 : 0;
    };
    auto leading = [](std::string_view* v, double* n) {
        const auto r = std::from_chars(v->data(), v->data() + v->size(), *n);
        if (r.ec != std::errc()) return false;
        v->remove_prefix(static_cast<size_t>(r.ptr - v->data()));
        return std::isfinite(*n) && *n >= 0;
    };
    if (s.starts_with("every ")) {
        std::string_view v = trimmed(std::string_view(s).substr(6));
        double n = 1;
        if (!v.empty() && v[0] >= '0' && v[0] <= '9' && !leading(&v, &n)) return false;
        v = trimmed(v);
        const double unit = v == "ms" ? 1e-3 : seconds_in(v);
        if (unit <= 0 || n <= 0) return false;
        return *per_second = 1 / (n * unit), true;
    }
    std::string_view v = s;
    double n = 0;
    if (v.starts_with("once ")) n = 1, v.remove_prefix(5);
    else if (v.starts_with("twice ")) n = 2, v.remove_prefix(6);
    else if (!leading(&v, &n)) return false;
    v = trimmed(v);
    if (v.starts_with("times ")) v = trimmed(v.substr(6));
    if (v.starts_with("a ")) v.remove_prefix(2);
    else if (v.starts_with("an ")) v.remove_prefix(3);
    else if (v.starts_with("per ")) v.remove_prefix(4);
    else if (v.starts_with("/")) v.remove_prefix(1);
    else return false;
    const double unit = seconds_in(v);
    if (unit <= 0) return false;
    return *per_second = n / unit, true;
}

bool power_config_read(const std::string& text, PowerConfig* out, std::string* why) {
    *out = {};
    if (trimmed(text).empty()) return true;
    json::Doc doc;
    if (!doc.parse(text) || !doc.root().is_object()) return *why = "is not JSON (" + doc.error_where() + ")", false;
    std::string bad;
    auto wrong = [&](const std::string& what) {
        if (bad.empty()) bad = what;
    };
    auto current = [&](json::Value v, const std::string& what) {
        double ua = 0;
        if (!v.is_string() || !current_parse(v.str(), &ua) || ua <= 0) wrong(what + " is a current, as \"20 uA\"");
        return ua;
    };
    auto positive = [&](json::Value v, const std::string& what, double most) {
        const double n = v.is_number() ? v.number() : -1;
        if (n < 0 || n > most) wrong(what + (most < 1e9 ? " is a number from 0 to " + fixed(most, 0) : std::string(" is a number")));
        return std::max(0.0, n);
    };
    auto span = [&](json::Value v, const std::string& what) {
        i64 ns = 0;
        if (!v.is_string() || !duration_parse(v.str(), &ns) || ns < 0) wrong(what + " is a length of time, as \"1 ms\"");
        return static_cast<double>(ns) * 1e-9;
    };
    auto words = [&](json::Value v, const std::string& what) {
        if (!v.is_string()) wrong(what + " is text");
        return std::string(v.is_string() ? v.str() : std::string_view());
    };
    for (const json::Value v : doc.root()) {
        const std::string key(v.key());
        if ((key == "sleep" || key == "states" || key == "log" || key == "wakes" || key == "battery" || key == "use") && !v.is_object()) {
            wrong("\"" + key + "\" is an object");
        } else if (key == "signal") {
            out->signal = words(v, "\"signal\"");
        } else if (key == "volts") {
            out->volts = positive(v, "\"volts\"", 1000);
        } else if (key == "sleep") {
            for (const json::Value m : v) {
                const std::string k(m.key()), what = "\"sleep\"'s \"" + k + "\"";
                if (k == "below") out->sleep_below = current(m, what);
                else if (k == "input") out->sleep_input = words(m, what);
                else if (k == "shortest") out->shortest = span(m, what);
                else wrong("\"sleep\" has no \"" + k + "\" (below, input, shortest)");
            }
        } else if (key == "states") {
            for (const json::Value m : v) out->states.emplace_back(std::string(m.key()), current(m, "The state \"" + std::string(m.key()) + "\""));
            std::ranges::stable_sort(out->states, {}, &std::pair<std::string, double>::second);
        } else if (key == "log") {
            for (const json::Value m : v) {
                const std::string k(m.key()), what = "\"log\"'s \"" + k + "\"";
                if (k == "sleep") out->sleep_line = words(m, what);
                else if (k == "wake") out->wake_line = words(m, what);
                else if (k == "file") out->log_file = words(m, what);
                else if (k == "late") out->log_late = span(m, what);
                else if ((k == "names" || k == "bits") && m.is_object()) {
                    for (const json::Value n : m) {
                        const std::string from(n.key()), to = words(n, what + " \"" + from + "\"");
                        if (k == "names") {
                            out->names.emplace_back(from, to);
                            continue;
                        }
                        const bool hex = from.starts_with("0x") || from.starts_with("0X");
                        u64 mask = 0;
                        const auto r = std::from_chars(from.data() + (hex ? 2 : 0), from.data() + from.size(), mask, hex ? 16 : 10);
                        if (r.ec != std::errc() || r.ptr != from.data() + from.size() || !mask) wrong(what + " has \"" + from + "\": a mask is wanted, as \"0x4\"");
                        out->bits.emplace_back(mask, to);
                    }
                } else {
                    wrong("\"log\" has no \"" + k + "\" (sleep, wake, names, bits, file, late)");
                }
            }
        } else if (key == "wakes") {
            for (const json::Value m : v) out->wakes.emplace_back(std::string(m.key()), words(m, "\"wakes\"' \"" + std::string(m.key()) + "\""));
        } else if (key == "battery") {
            PowerBattery& b = out->battery;
            for (const json::Value m : v) {
                const std::string k(m.key()), what = "\"battery\"'s \"" + k + "\"";
                if (k == "mAh") b.mah = positive(m, what, 1e12);
                else if (k == "usable") b.usable = positive(m, what, 100);
                else if (k == "self_discharge") b.self_discharge = positive(m, what, 100);
                else if (k == "volts") b.volts = positive(m, what, 1000);
                else if (k == "efficiency") b.efficiency = positive(m, what, 100);
                else wrong("\"battery\" has no \"" + k + "\" (mAh, usable, self_discharge, volts, efficiency)");
            }
            if (b.mah <= 0) wrong("\"battery\" needs its \"mAh\"");
            if (b.efficiency <= 0) wrong("\"battery\"'s \"efficiency\" is more than 0");
        } else if (key == "use") {
            for (const json::Value m : v) {
                double rate = 0;
                if (!m.is_string() || !power_rate_parse(m.str(), &rate)) wrong("\"use\"'s \"" + std::string(m.key()) + "\" is how often, as \"every 15 min\", \"20 a day\" or \"never\"");
                out->use.emplace_back(std::string(m.key()), rate);
            }
        } else {
            wrong("there is no \"" + key + "\" (signal, volts, sleep, states, log, wakes, battery, use)");
        }
    }
    Pattern re;
    if (!out->sleep_line.empty() && !compiled(out->sleep_line, &re, why)) return *why = "\"log\"'s \"sleep\" is " + *why, false;
    if (!out->wake_line.empty() && !compiled(out->wake_line, &re, why)) return *why = "\"log\"'s \"wake\" is " + *why, false;
    if (bad.empty()) return true;
    *why = bad;
    return false;
}

std::vector<PowerLogLine> power_log_read(std::string_view text) {
    std::vector<PowerLogLine> out;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        if (i64 ns = 0; wall_time_read(&l, &ns)) out.push_back({ns, std::string(l)});
    }
    return out;
}

// ---------------------------------------------------------------- the report

double battery_hours(const PowerBattery& b, double battery_ua) {
    if (b.mah <= 0) return 0;
    return battery_ua > 0 ? b.mah * 1000 * b.usable / 100 / battery_ua : INFINITY;
}

namespace {

// What each cause costs, how often it comes, and so the battery's average.
void work_out_life(PowerReport& r, const PowerConfig& c) {
    double asleep_s = 0, asleep_uc = 0;
    for (const PowerSleep& s : r.sleeps) asleep_s += s.seconds, asleep_uc += s.uc;
    const double floor = asleep_s > 0 ? asleep_uc / asleep_s : 0;
    r.board_ua = r.mean();
    if (!c.use.empty()) {
        std::vector<double> rates;
        double awake = 0;
        bool any = false;
        for (const PowerWake& w : r.wakes) {
            double rate = w.times / r.seconds;
            for (const auto& [name, often] : c.use)
                if (name == "*") rate = often;
            for (const auto& [name, often] : c.use)
                if (lower(name) == lower(w.cause)) rate = often, any = true;
            rates.push_back(rate);
            awake += rate * w.each_seconds();
        }
        for (const auto& [name, often] : c.use) {
            any |= name == "*" && !r.wakes.empty();
            if (name != "*" && often > 0 && std::ranges::none_of(r.wakes, [&](const PowerWake& w) { return lower(w.cause) == lower(name); }))
                r.notes.emplace_back(-1, "\"" + name + "\" is in \"use\", but it woke nothing in this recording, so what it costs is not known and is left out: record one.");
        }
        if (!r.slept) {
            r.notes.emplace_back(-1, "\"use\" is not followed: nothing was asleep, so there is no current for the time between wakes.");
        } else if (awake > 1) {
            r.notes.emplace_back(-1, "\"use\" is not followed: it asks for " + fixed(awake * 100, 0) + "% of the time awake.");
        } else if (any) {
            r.by_use = true;
            const double rest = floor * (1 - awake);
            r.board_ua = rest;
            for (size_t i = 0; i < r.wakes.size(); ++i) r.board_ua += rates[i] * r.wakes[i].each_uc();
            r.drains.push_back({"Asleep", rest, r.board_ua - rest});
            for (size_t i = 0; i < r.wakes.size(); ++i) {
                const PowerWake& w = r.wakes[i];
                const double ua = rates[i] * w.each_uc();
                r.drains.push_back({w.cause, ua, r.board_ua - ua + rates[i] * w.each_seconds() * floor});  // (asleep in its stead)
            }
        }
    }
    if (!r.by_use) {
        if (asleep_s > 0) r.drains.push_back({"Asleep", asleep_uc / r.seconds, r.board_ua - asleep_uc / r.seconds});
        for (const PowerWake& w : r.wakes) r.drains.push_back({w.cause, w.uc / r.seconds, r.board_ua - (w.uc - w.seconds * floor) / r.seconds});
        if (r.held_seconds > 0) r.drains.push_back({r.slept ? "Awake as the recording began" : "Awake", r.held_uc / r.seconds, r.board_ua - (r.held_uc - r.held_seconds * floor) / r.seconds});
    }
    // Through a switching regulator, the battery gives the board's power and what is lost.
    const PowerBattery& b = c.battery;
    double by = 1;
    if (b.volts > 0 && r.volts > 0) by = r.volts / b.volts / (b.efficiency / 100);
    else if (b.volts > 0) r.notes.emplace_back(-1, "The battery's voltage is not used: neither the recording nor .blit/power.json (\"volts\") says the board's.");
    else if (b.efficiency < 100) r.notes.emplace_back(-1, "The regulator's efficiency is not used: it needs the battery's \"volts\" too.");
    const double own = b.mah * 1000 * b.self_discharge / 100 / kYearHours;
    r.battery_ua = r.board_ua * by + own;
    for (PowerDrain& d : r.drains) d.ua *= by, d.without_ua = d.without_ua * by + own;
    if (own > 0) r.drains.push_back({"The battery's self-discharge", own, r.battery_ua - own});
    std::ranges::stable_sort(r.drains, std::greater<>(), &PowerDrain::ua);
    r.hours = battery_hours(b, r.battery_ua);
}

}  // namespace

PowerReport power_report(const PowerTrace& t, const PowerConfig& c, const std::array<std::string, 8>& names, const std::vector<PowerLogLine>& log) {
    PowerReport r;
    r.seconds = t.seconds();
    if (!(r.seconds > 0)) return r.why = "nothing is recorded yet", r;
    r.uc = t.charge(t.start, t.end());
    r.volts = t.volts > 0 ? t.volts : c.volts;
    r.log_placed = t.timed, r.log_lines = log.size();

    // Asleep and awake.
    std::vector<std::pair<double, bool>> changes;
    if (!c.sleep_input.empty()) {
        const bool low = c.sleep_input.starts_with('!');
        const std::string name = c.sleep_input.substr(low ? 1 : 0);
        const PowerTrace::Input* in = input_of(t, name, names);
        if (!in) return r.why = "the recording has no input \"" + name + "\" (\"sleep\"'s \"input\" in .blit/power.json)", r;
        r.input = c.sleep_input;
        for (const auto& [at, on] : in->edges) changes.emplace_back(at, on != low);
        if (changes.empty()) changes.emplace_back(t.start, low);
    } else {
        r.threshold = c.sleep_below > 0 ? c.sleep_below : level_between(t);
        double was = t.start;
        for (size_t i = 0; i < t.at.size(); ++i) {
            const double v = static_cast<double>(t.ua[i]);
            // (Falling, a little lower: a level at the threshold doesn't flicker.)
            const bool asleep = v < r.threshold * (!changes.empty() && !changes.back().second && c.sleep_below <= 0 ? 0.8 : 1);
            if (changes.empty() || changes.back().second != asleep) changes.emplace_back(was, asleep);
            was = t.at[i];
        }
    }
    for (const Span& s : spans_of(changes, t.start, t.end(), c.shortest)) {
        PowerPeriod p{s.from, s.to, s.asleep, s.asleep ? "Asleep" : "Awake", {}, t.charge(s.from, s.to)};
        r.slept |= s.asleep;
        r.periods.push_back(std::move(p));
    }

    // What the board said, beside it: each line with the period it is about.
    std::vector<u8> named(r.periods.size(), 0);
    if (t.timed) {
        std::string why;
        const std::vector<Said> said = said_in(log, t.unix_ns, c, &why);
        if (!why.empty()) r.notes.emplace_back(-1, "The log is not read: " + why + ".");
        for (const Said& s : said) {
            if (s.at < t.start - kEarly || s.at > t.end() + c.log_late) continue;
            // A sleep's line is written just before it, and comes a little after
            // it was written: the sleep that begins nearest to it. A waking's is
            // written while awake: the last waking before it.
            size_t best = r.periods.size();
            double off = 0;
            for (size_t i = 0; i < r.periods.size(); ++i) {
                const PowerPeriod& p = r.periods[i];
                if (p.asleep != s.sleep || p.from <= t.start) continue;
                if (s.sleep) {
                    const double d = std::fabs(p.from - s.at);
                    if (d <= c.log_late && (best == r.periods.size() || d < off)) best = i, off = d;
                } else if (p.from <= s.at + kEarly && s.at <= p.to + c.log_late) {
                    best = i;
                }
            }
            if (best == r.periods.size()) {
                if (s.sleep && s.at + c.log_late < t.end()) {
                    const PowerPeriod* in = nullptr;
                    for (const PowerPeriod& p : r.periods)
                        if (p.from <= s.at && s.at < p.to) in = &p;
                    if (in && !in->asleep)
                        r.notes.emplace_back(s.at, "The board said it was going to sleep" + (s.what.empty() ? std::string() : " (" + state_named(s.what, c) + ")") + ", but its current stayed at " + current_words(t.charge(s.at, in->to) / (in->to - s.at)) + " for " + span_words(in->to - s.at) + ".");
                }
                continue;
            }
            if (named[best] || s.what.empty()) continue;  // (the first line is the one)
            named[best] = 1;
            if (s.sleep) r.periods[best].state = state_named(s.what, c);
            else r.periods[best].woke = s.what;
        }
    }
    // An input that wakes it: its last rise around the waking.
    for (size_t i = 0; i < r.periods.size(); ++i) {
        PowerPeriod& p = r.periods[i];
        if (p.asleep) {
            if (named[i] || c.states.empty()) continue;
            const double mean = p.mean();
            p.state = "Asleep (over " + c.states.back().first + ")";
            for (const auto& [name, most] : c.states)
                if (mean <= most) {
                    p.state = name;
                    break;
                }
            continue;
        }
        if (!p.woke.empty() || p.from <= t.start) continue;
        double nearest = -1;
        for (const auto& [input, name] : c.wakes) {
            const bool low = input.starts_with('!');
            const PowerTrace::Input* in = input_of(t, std::string_view(input).substr(low ? 1 : 0), names);
            if (!in) continue;
            for (const auto& [at, on] : in->edges)
                if (at > t.start && on != low && at >= p.from - 0.01 && at <= p.from + 0.001 && at > nearest) nearest = at, p.woke = name;
        }
    }
    for (const auto& [input, name] : c.wakes)
        if (!input_of(t, std::string_view(input).substr(input.starts_with('!') ? 1 : 0), names)) r.notes.emplace_back(-1, "The recording has no input \"" + input + "\" (\"wakes\" in .blit/power.json).");

    // Together, by state and by cause.
    for (const PowerPeriod& p : r.periods) {
        if (p.asleep) {
            auto s = std::ranges::find(r.sleeps, p.state, &PowerSleep::state);
            if (s == r.sleeps.end()) r.sleeps.push_back({.state = p.state}), s = r.sleeps.end() - 1;
            ++s->times, s->seconds += p.seconds(), s->uc += p.uc;
            continue;
        }
        if (p.from <= t.start) {
            r.held_seconds += p.seconds(), r.held_uc += p.uc;
            continue;
        }
        const std::string cause = p.woke.empty() ? "Not said" : p.woke;
        auto w = std::ranges::find(r.wakes, cause, &PowerWake::cause);
        if (w == r.wakes.end()) r.wakes.push_back({.cause = cause}), w = r.wakes.end() - 1;
        ++w->times, w->seconds += p.seconds(), w->uc += p.uc, w->longest = std::max(w->longest, p.seconds());
        if (p.to < t.end()) ++w->whole, w->whole_seconds += p.seconds(), w->whole_uc += p.uc;
    }
    for (PowerWake& w : r.wakes)
        if (!w.whole) w.whole = w.times, w.whole_seconds = w.seconds, w.whole_uc = w.uc;
    std::ranges::stable_sort(r.sleeps, std::greater<>(), &PowerSleep::seconds);
    std::ranges::stable_sort(r.wakes, std::greater<>(), &PowerWake::uc);

    // A state that draws more than it should.
    for (const auto& [name, most] : c.states) {
        u32 over = 0, all = 0;
        const PowerPeriod* worst = nullptr;
        for (const PowerPeriod& p : r.periods) {
            if (!p.asleep || p.state != name) continue;
            ++all;
            if (p.mean() <= most) continue;
            ++over;
            if (!worst || p.mean() > worst->mean()) worst = &p;
        }
        if (over) r.notes.emplace_back(worst->from, name + " drew more than its " + current_words(most) + " in " + std::to_string(over) + " of " + std::to_string(all) + (all == 1 ? " time" : " times") + ", " + current_words(worst->mean()) + " at most.");
    }
    std::ranges::stable_sort(r.notes, {}, &std::pair<double, std::string>::first);
    work_out_life(r, c);
    return r;
}

std::string power_markdown(const PowerReport& r, const PowerConfig& c, const std::string& what) {
    std::string md = "# Sleep, wakes and battery life\n\n" + what + "\n\n";
    if (!r.why.empty()) return md + "Nothing to show: " + r.why + ".\n";
    const PowerBattery& b = c.battery;
    if (b.mah > 0) {
        md += "**A " + given(b.mah) + " mAh battery lasts " + life_words(r.hours) + "**" + (r.by_use ? ", used as `.blit/power.json` says" : ", used as it was in this recording") + ".\n\n";
        md += given(b.mah) + " mAh" + (b.usable < 100 ? " \xC3\x97 " + given(b.usable) + "% usable" : std::string()) + " \xC3\xB7 " + current_words(r.battery_ua) + " = " + fixed(r.hours, r.hours < 100 ? 2 : 0) + " hours.";
        if (b.volts > 0 && r.volts > 0)
            md += " The board's " + current_words(r.board_ua) + " at " + fixed(r.volts, 2) + " V is " + current_words(r.board_ua * r.volts / b.volts / (b.efficiency / 100)) + " from a " + fixed(b.volts, 2) + " V battery at " + given(b.efficiency) + "% efficiency.";
        if (r.hours > 10 * kYearHours && b.self_discharge <= 0) md += " A cell runs down by itself in such a time: give its `\"self_discharge\"`, in percent a year.";
        md += "\n\n";
    } else {
        md += "No battery is given. At this average:\n\n| Battery | Lasts |\n|---|---:|\n";
        for (const auto& [name, mah] : {std::pair<const char*, double>{"CR2032 (225 mAh)", 225}, {"AAA alkaline (1,000 mAh)", 1000}, {"AA alkaline (2,500 mAh)", 2500}, {"18650 (3,000 mAh)", 3000}})
            md += std::string("| ") + name + " | " + life_words(battery_hours({.mah = mah}, r.battery_ua)) + " |\n";
        md += "\nThese are whole capacities. Give your own as `\"battery\": { \"mAh\": 230 }` in `.blit/power.json`.\n\n";
    }
    md += "The recording is " + span_words(r.seconds) + " at " + current_words(r.mean()) + " on average, " + charge_words(r.uc) + " in all.";
    if (r.by_use) md += " Used as `.blit/power.json` says, the average is " + current_words(r.board_ua) + ".";
    md += "\n\n## What drains it\n\n| Drain | Average | Share |" + std::string(b.mah > 0 ? " Life without it |" : "") + "\n|---|---:|---:|" + (b.mah > 0 ? "---:|" : "") + "\n";
    for (const PowerDrain& d : r.drains) {
        md += "| " + cell(d.what) + " | " + current_words(d.ua) + " | " + percent(d.ua, r.battery_ua) + " |";
        if (b.mah > 0) md += " " + (d.without_ua > r.battery_ua * 1e-9 ? life_words(battery_hours(b, d.without_ua)) : std::string("-")) + " |";
        md += "\n";
    }

    if (!r.notes.empty()) {
        md += "\n## Look at these\n\n";
        for (const auto& [at, text] : r.notes) md += "- " + (at >= 0 ? "At " + fixed(at, 3) + " s: " : std::string()) + cell(text) + "\n";
    }

    md += "\n## Asleep\n\n";
    if (!r.slept) {
        md += r.input.empty() ? (r.threshold > 0 ? "It never slept: its current was never below " + current_words(r.threshold) + ".\n"
                                                 : std::string("One level of current was found, so nothing here is a sleep. If it was asleep all along, say below what it is, as `\"sleep\": { \"below\": \"20 uA\" }` in `.blit/power.json`.\n"))
                              : "It never slept, by the input " + r.input + ".\n";
    } else {
        md += r.input.empty() ? "Asleep is below " + current_words(r.threshold) + (c.sleep_below > 0 ? ".\n\n" : ", found between its two levels.\n\n") : "Asleep is by the input " + r.input + ".\n\n";
        md += "| State | Times | Time | Of the recording | Mean current | Charge |\n|---|---:|---:|---:|---:|---:|\n";
        for (const PowerSleep& s : r.sleeps)
            md += "| " + cell(s.state) + " | " + std::to_string(s.times) + " | " + span_words(s.seconds) + " | " + percent(s.seconds, r.seconds) + " | " + current_words(s.uc / s.seconds) + " | " + charge_words(s.uc) + " |\n";
    }

    md += "\n## What woke it\n\n";
    if (r.wakes.empty()) {
        md += "It did not wake in this recording.\n";
    } else {
        md += "| Woken by | Wakes | Awake each time | Longest | Charge each time | Mean current | Charge |\n|---|---:|---:|---:|---:|---:|---:|\n";
        for (const PowerWake& w : r.wakes)
            md += "| " + cell(w.cause) + " | " + std::to_string(w.times) + " | " + span_words(w.each_seconds()) + " | " + span_words(w.longest) + " | " + charge_words(w.each_uc()) + " | " + current_words(w.uc / w.seconds) + " | " + charge_words(w.uc) + " |\n";
        const bool unsaid = std::ranges::any_of(r.wakes, [](const PowerWake& w) { return w.cause == "Not said"; });
        if (unsaid && !r.log_placed) md += "\nThis recording doesn't say when it was made, so a log can't be read beside it. Open its waves, put its cursor on a moment you know in the log, and use \"Align this tab's time with the shared cursor\"; then ask again.\n";
        else if (unsaid && !r.log_lines) md += "\nNothing the board said was at hand. Have the firmware print what woke it (\"Wakeup cause: RTC\") with its serial or RTT monitor open as you record, or wire what wakes it to an input and name it in `\"wakes\"`.\n";
        else if (unsaid) md += "\nSome wakings have no line in the log that says why. `\"log\"` in `.blit/power.json` can say what yours look like.\n";
    }

    constexpr size_t kMost = 200;
    md += "\n## Each sleep and waking\n\n| From | State | For | Mean current | Woken by |\n|---:|---|---:|---:|---|\n";
    for (size_t i = 0; i < std::min(kMost, r.periods.size()); ++i) {
        const PowerPeriod& p = r.periods[i];
        md += "| " + fixed(std::max(0.0, p.from), 3) + " s | " + cell(p.state) + " | " + span_words(p.seconds()) + " | " + current_words(p.mean()) + " | " + cell(p.woke) + " |\n";
    }
    if (r.periods.size() > kMost) md += "\nThe first " + std::to_string(kMost) + " of " + std::to_string(r.periods.size()) + "; the waves have them all.\n";
    return md;
}

std::string power_vcd(const PowerReport& r, const PowerTrace& t) {
    // (Microseconds from the first sample's own start, so that no time is below 0.)
    auto us = [&](double s) { return std::max<i64>(0, std::llround((s - t.start) * 1e6)); };
    std::string out = "$version blit plot $end\n";
    if (t.timed) out += "$comment unix_ns=" + std::to_string(t.unix_ns + std::llround(t.start * 1e9)) + " $end\n";
    if (r.volts > 0) out += "$comment mv=" + std::to_string(std::lround(r.volts * 1000)) + " $end\n";
    out += "$timescale 1us $end\n$scope module power $end\n$var string 1 s state $end\n$var string 1 w woken_by $end\n$var real 64 a current_uA $end\n";
    auto id = [](size_t i) { return "i" + std::to_string(i); };
    for (size_t i = 0; i < t.inputs.size(); ++i) {
        std::string name = t.inputs[i].name;
        std::ranges::replace(name, ' ', '_');
        out += "$var wire 1 " + id(i) + " " + name + " $end\n";
    }
    out += "$upscope $end\n$enddefinitions $end\n";
    // (A value's text is one word: its spaces ones that don't end it.)
    auto word = [](const std::string& s) {
        std::string w;
        for (const char c : s) {
            if (c == ' ') w += "\xC2\xA0";
            else w += c;
        }
        return w;
    };
    std::vector<std::pair<i64, std::string>> marks;
    for (const PowerPeriod& p : r.periods) marks.emplace_back(us(p.from), "s" + word(p.state) + " s\ns" + word(p.asleep ? "" : p.woke.empty() ? (p.from <= t.start ? "" : "not said") : p.woke) + " w\n");
    for (size_t i = 0; i < t.inputs.size(); ++i)
        for (const auto& [at, on] : t.inputs[i].edges) marks.emplace_back(us(at), (on ? "1" : "0") + id(i) + "\n");
    std::ranges::stable_sort(marks, {}, &std::pair<i64, std::string>::first);
    size_t m = 0;
    i64 now = -1;
    auto time = [&](i64 at) {
        if (at == now) return;
        now = at;
        out += "#" + std::to_string(at) + "\n";
    };
    // (Each sample at its start: what it is from then on.)
    double was = t.start;
    char b[48];
    for (size_t i = 0; i < t.at.size(); ++i) {
        const i64 at = us(was);
        was = t.at[i];
        for (; m < marks.size() && marks[m].first <= at; ++m) time(std::max(now, marks[m].first)), out += marks[m].second;
        if (at <= now && i && at < now) continue;
        time(at);
        std::snprintf(b, sizeof b, "r%.7g a\n", static_cast<double>(t.ua[i]));
        out += b;
    }
    for (; m < marks.size(); ++m) time(std::max(now, marks[m].first)), out += marks[m].second;
    const i64 end = us(t.end());
    if (end > now) time(end);
    return out;
}

}  // namespace blit
