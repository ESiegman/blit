#include "timinglog.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <map>
#include <optional>
#include <unordered_map>

#include "strutil.hpp"
#include "wave.hpp"

namespace blit {

namespace {

using V = TimingViolation;

bool digit(char c) { return c >= '0' && c <= '9'; }
bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }
std::string_view trim(std::string_view s) { return str_trim(s, kIsSpace); }
std::string lower(std::string_view s) {
    std::string out(s);
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

// The checks, by their names in Verilog. `clock_first`: the clock is its
// first event (the data its second). `one`: a check of one signal.
// `before`, `after`: which rule a check of two breaks, by which side of the
// clock the data changed on.
struct Check {
    std::string_view name;
    V::Kind kind;
    bool clock_first = false, one = false;
    V::Kind before = V::kSetup, after = V::kSetup;
    bool both() const { return before != after; }
};
constexpr Check kChecks[] = {
    {"setuphold", V::kSetupHold, true, false, V::kSetup, V::kHold},
    {"recrem", V::kRecRem, false, false, V::kRecovery, V::kRemoval},
    {"setup", V::kSetup},
    {"hold", V::kHold, true},
    {"recovery", V::kRecovery},
    {"removal", V::kRemoval},
    {"width", V::kWidth, false, true},
    {"period", V::kPeriod, false, true},
    {"skew", V::kSkew, true},
    {"timeskew", V::kSkew, true},
    {"fullskew", V::kSkew, true},
    {"nochange", V::kNoChange, true},
};
const Check* check_named(std::string_view name) {
    for (const Check& c : kChecks)
        if (c.name == name) return &c;
    return nullptr;
}

// What is said beside a check, on its line or one near it: the words before
// the instance's path or the time, and what ends the path.
struct Says {
    std::string_view words;
    bool scope;                             // (else the time)
    std::array<std::string_view, 3> ends{};  // (besides the line's end)
};
constexpr Says kSays[] = {
    {"iming violation in scope ", true, {" at time "}},  // the Vivado simulator
    {"iming violation in ", true, {" (diff. "}},         // VCS, CVC
    {"Instance: ", true, {" File: ", " Line: "}},        // Questa, ModelSim
    {"Scope: ", true, {" File: ", " Time: "}},           // Xcelium
    {" at time ", false},
    {"Time: ", false},
    {"WARN** now ", false},  // CVC
};

// An instance's path with dots: '/' and ':' separate too, and an escaped
// name (\q[3] , or VHDL's \q[3]\) loses its backslashes.
std::string dotted(std::string_view s) {
    std::string out;
    s = trim(s);
    while (!s.empty() && (s.front() == '/' || s.front() == ':')) s.remove_prefix(1);
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\') {
            while (++i < s.size() && s[i] != ' ' && s[i] != '\\') out += s[i];
            continue;
        }
        if (s[i] == ' ') continue;
        out += s[i] == '/' || s[i] == ':' ? '.' : s[i];
    }
    while (out.ends_with('.')) out.pop_back();
    // (The Vivado simulator's path goes on to the check itself: TChk150_6254.)
    if (const size_t dot = out.rfind('.'); dot != std::string::npos && out.compare(dot + 1, 4, "TChk") == 0) out.resize(dot);
    return out;
}

// The arguments between a check's brackets, split at the commas outside any
// bracket of their own; false if they do not end on this line.
bool arguments(std::string_view s, std::vector<std::string_view>* out) {
    int depth = 0;
    size_t from = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '(' || c == '[' || c == '{') ++depth;
        else if ((c == ')' || c == ']' || c == '}') && depth > 0) --depth;
        else if (depth == 0 && (c == ',' || c == ')')) {
            out->push_back(trim(s.substr(from, i - from)));
            from = i + 1;
            if (c == ')') return true;
        }
    }
    return false;
}

// "posedge CK &&& (EN == 1):100 NS", "(posedge clk):31190", "D": the port, and when it changed.
void event(std::string_view s, std::string* port, LogTime* at) {
    int depth = 0;
    for (size_t i = s.size(); i-- > 0;) {
        if (s[i] == ')' || s[i] == ']') ++depth;
        else if (s[i] == '(' || s[i] == '[') --depth;
        else if (s[i] == ':' && depth == 0) {
            if (log_time(trim(s.substr(i + 1)), at)) s = trim(s.substr(0, i));
            break;
        }
    }
    if (s.starts_with('(') && s.ends_with(')')) s = trim(s.substr(1, s.size() - 2));
    if (const size_t cond = s.find("&&&"); cond != std::string_view::npos) s = trim(s.substr(0, cond));
    for (const std::string_view edge : {"posedge", "negedge", "edge"})
        if (s.starts_with(edge) && s.size() > edge.size() && !word_char(s[edge.size()])) {
            s = trim(s.substr(edge.size()));
            if (s.starts_with('[')) s = trim(s.substr(std::min(s.find(']'), s.size() - 1) + 1));  // (edge [01, 0x] CK)
            break;
        }
    *port = dotted(s);
}

// "limit: 1000", "100 ps", "1.0 : 1 NS" (an expression and what it comes to), "(100:120:140)" (none, a delay's three).
void limit(std::string_view s, LogTime* out) {
    if (const size_t c = s.rfind(':'); c != std::string_view::npos && !s.ends_with(')')) s = trim(s.substr(c + 1));
    log_time(s, out);
}

bool earlier(const LogTime& a, const LogTime& b) {
    const auto real = [](const LogTime& t) { return static_cast<long double>(t.digits) * t.mult * std::pow(10.0L, t.exp - static_cast<int>(t.frac)); };
    return real(a) < real(b);
}

// A check written out somewhere on a line: `$setuphold<hold>(...)`, or CVC's `hold(of setuphold)(...)`.
bool check_on(std::string_view line, TimingViolation* v) {
    for (size_t i = 0; i < line.size(); ++i) {
        const bool dollar = line[i] == '$';
        if (!dollar && (!std::isalpha(static_cast<unsigned char>(line[i])) || (i && (word_char(line[i - 1]) || line[i - 1] == '$')))) continue;
        size_t j = i + dollar, e = j;
        while (e < line.size() && word_char(line[e])) ++e;
        const Check* c = check_named(line.substr(j, e - j));
        if (!c) continue;
        const Check* part = nullptr;  // (which of the two it is, where the simulator says)
        if (dollar && e < line.size() && line[e] == '<') {
            const size_t end = line.find('>', e);
            if (end == std::string_view::npos) continue;
            part = check_named(line.substr(e + 1, end - e - 1));
            e = end + 1;
        } else if (!dollar) {
            if (!line.substr(e).starts_with("(of ")) continue;
            const size_t end = line.find(')', e);
            if (end == std::string_view::npos) continue;
            part = c, c = check_named(line.substr(e + 4, end - e - 4));
            if (!c) continue;
            e = end + 1;
        }
        while (e < line.size() && line[e] == ' ') ++e;
        std::vector<std::string_view> args;
        if (e >= line.size() || line[e] != '(' || !arguments(line.substr(e + 1), &args) || args.size() < 2) continue;
        std::string port[2];
        LogTime when[2];
        event(args[0], &port[0], &when[0]);
        v->kind = part ? part->kind : c->kind;
        if (c->one) {
            // ($width(posedge CK:5, 10); CVC writes the edge that ended it too, and Questa and VCS its time after a colon.)
            v->data = port[0], v->data_at = when[0];
            size_t at = 1;
            if (args.size() > 2 || args[1].find("edge") != std::string_view::npos) event(args[1], &port[1], &v->clock_at), at = 2;
            if (at < args.size()) limit(args[at], &v->limit);
            if (port[0].empty()) continue;
            return true;
        }
        if (args.size() < 3) continue;
        event(args[1], &port[1], &when[1]);
        if (port[0].empty() || port[1].empty()) continue;
        // (CVC has the events of a check's setup half the other way round: by its own name, then.)
        const bool clock_first = (part && !dollar ? part : c)->clock_first;
        v->clock = port[clock_first ? 0 : 1], v->clock_at = when[clock_first ? 0 : 1];
        v->data = port[clock_first ? 1 : 0], v->data_at = when[clock_first ? 1 : 0];
        if (c->both() && !part && v->clock_at.given && v->data_at.given) v->kind = earlier(v->data_at, v->clock_at) ? c->before : c->after;
        // (A check of two has two limits: before the clock, then after it.)
        const bool second = c->both() && dollar && args.size() > 3 && v->kind == c->after;
        limit(args[2], &v->limit);
        if (args[2].starts_with("limits:")) limit(args[2].substr(7), &v->limit);  // (VCS: "limits: (100,50)")
        if (const std::string_view both = args[2]; c->both() && both.ends_with(')') && both.find('(') != std::string_view::npos) {
            const size_t open = both.find('('), comma = both.find(',', open);
            if (comma != std::string_view::npos) {
                v->limit = {};
                log_time(trim(v->kind == c->after ? both.substr(comma + 1) : both.substr(open + 1)), &v->limit);
            }
        }
        if (second) v->limit = {}, limit(args[3], &v->limit);
        if (v->limit.digits == 0) v->limit = {};
        return true;
    }
    return false;
}

// VITAL's report: false if the line has none.
constexpr std::pair<std::string_view, V::Kind> kVital[] = {
    {"SETUP", V::kSetup}, {"HOLD", V::kHold}, {"RECOVERY", V::kRecovery}, {"REMOVAL", V::kRemoval}, {"PULSE WIDTH", V::kWidth}, {"PERIOD", V::kPeriod},
};
bool vital_on(std::string_view line, TimingViolation* v) {
    const size_t said = line.find(" VIOLATION ON ");
    if (said == std::string_view::npos) return false;
    // "path: SETUP HIGH", "*/DFFEAS HOLD High"
    std::string_view head = trim(line.substr(0, said));
    for (const std::string_view level : {"HIGH", "LOW", "High", "Low"})
        if (head.ends_with(level)) head = trim(head.substr(0, head.size() - level.size()));
    bool known = false;
    for (const auto& [name, kind] : kVital)
        if (head.ends_with(name)) {
            v->kind = kind, known = true;
            head = trim(head.substr(0, head.size() - name.size()));
            break;
        }
    if (!known) return false;
    if (const size_t sp = head.rfind(' '); sp != std::string_view::npos) head = head.substr(sp + 1);
    if (head.find('*') == std::string_view::npos && !head.empty() && head.find(')') == std::string_view::npos) v->scope = dotted(head);
    std::string_view rest = line.substr(said + 14);
    rest = rest.substr(0, rest.find(';'));
    constexpr std::string_view kTo = " WITH RESPECT TO ";
    const size_t to = rest.find(kTo);
    v->data = dotted(rest.substr(0, to));
    if (to != std::string_view::npos) v->clock = dotted(rest.substr(to + kTo.size()));
    return !v->data.empty();
}
// ... and what the same line, or the next, says of it.
void vital_more(std::string_view line, TimingViolation* v) {
    const auto take = [&](std::string_view word, LogTime* out) {
        const size_t at = line.find(word);
        if (at == std::string_view::npos || out->given) return;
        std::string_view s = line.substr(at + word.size());
        while (!s.empty() && (s.front() == ' ' || s.front() == ':' || s.front() == '=')) s.remove_prefix(1);
        log_time(s, out);
    };
    take("Expected", &v->limit);
    take("At :", &v->at);
}

void said_beside(std::string_view line, TimingViolation* v) {
    for (const Says& s : kSays) {
        if (s.scope ? !v->scope.empty() : v->at.given) continue;
        const size_t at = line.find(s.words);
        if (at == std::string_view::npos) continue;
        std::string_view rest = line.substr(at + s.words.size());
        if (!s.scope) {
            log_time(trim(rest), &v->at);
            continue;
        }
        size_t end = rest.size();
        for (const std::string_view e : s.ends)
            if (!e.empty()) end = std::min(end, rest.find(e));
        v->scope = dotted(rest.substr(0, end));
    }
    // The model's place: "cells.v", 5579: / cells.v(1658): / "FDRE.v" Line 110: / File: ./cell.v, line = 456
    if (!v->file.empty()) return;
    for (const std::string_view ext : {".v", ".sv", ".vhd", ".vhdl", ".vp"}) {
        for (size_t at = line.find(ext); at != std::string_view::npos; at = line.find(ext, at + 1)) {
            size_t e = at + ext.size();
            if (e < line.size() && word_char(line[e])) continue;
            size_t b = at;
            while (b > 0 && line[b - 1] != '"' && line[b - 1] != ' ' && line[b - 1] != '*') --b;
            while (e < line.size() && !digit(line[e]) && e < at + ext.size() + 12) ++e;
            if (e >= line.size() || !digit(line[e])) continue;
            v->file = std::string(line.substr(b, at + ext.size() - b));
            v->line = 0;
            for (; e < line.size() && digit(line[e]) && v->line < 100'000'000; ++e) v->line = v->line * 10 + static_cast<u32>(line[e] - '0');
            return;
        }
    }
}

// The register a cell is named for, by the names synthesis tools give: its
// path and bit ("tb.q_reg[3]", "tb.out_reg_4_", "tb.q[3]~reg0": tb.q's 3).
std::string register_of(std::string s, i32* bit) {
    *bit = -1;
    if (const size_t tilde = s.rfind('~'); tilde != std::string::npos) s.resize(tilde);
    const auto number = [&](char open, char close) {
        if (!s.ends_with(close) || s.size() < 3) return;
        size_t b = s.size() - 1;
        while (b > 0 && digit(s[b - 1])) --b;
        if (b == 0 || b == s.size() - 1 || s[b - 1] != open || s.size() - b > 7) return;
        *bit = std::stoi(s.substr(b, s.size() - 1 - b));
        s.resize(b - 1);
    };
    number('[', ']');
    if (*bit < 0) number('_', '_');
    if (s.ends_with("_reg")) s.resize(s.size() - 4);
    else if (*bit < 0) return {};
    return s;
}

}  // namespace

std::string LogTime::text() const {
    std::string s = std::to_string(digits);
    if (frac) {
        while (s.size() <= frac) s.insert(0, 1, '0');
        s.insert(s.size() - frac, 1, '.');
        while (s.ends_with('0')) s.pop_back();
        if (s.ends_with('.')) s.pop_back();
    }
    constexpr std::pair<int, std::string_view> kNames[] = {{0, "s"}, {-3, "ms"}, {-6, "us"}, {-9, "ns"}, {-12, "ps"}, {-15, "fs"}};
    if (unit)
        for (const auto& [e, name] : kNames)
            if (e == exp) s += " " + std::string(name);
    return s;
}

size_t log_time(std::string_view s, LogTime* out) {
    LogTime t;
    size_t i = 0;
    for (; i < s.size() && (digit(s[i]) || (s[i] == '.' && !t.frac)); ++i) {
        if (s[i] == '.') {
            if (i == 0 || i + 1 >= s.size() || !digit(s[i + 1])) break;
            size_t e = i + 1;
            while (e < s.size() && digit(s[e])) ++e;
            t.frac = static_cast<u32>(e - i - 1);
            continue;
        }
        if (t.digits > (~0ull - 9) / 10) return 0;
        t.digits = t.digits * 10 + static_cast<u64>(s[i] - '0');
    }
    if (i == 0) return 0;
    size_t u = i;
    while (u < s.size() && s[u] == ' ') ++u;
    size_t e = u;
    while (e < s.size() && std::isalpha(static_cast<unsigned char>(s[e]))) ++e;
    const std::string name = lower(s.substr(u, e - u));
    constexpr std::pair<std::string_view, int> kUnits[] = {{"s", 0}, {"sec", 0}, {"ms", -3}, {"us", -6}, {"ns", -9}, {"ps", -12}, {"fs", -15}};
    for (const auto& [n, x] : kUnits)
        if (name == n) t.unit = true, t.exp = x, i = e;
    t.given = true;
    *out = t;
    return i;
}

std::string_view timing_kind_name(TimingViolation::Kind k) {
    switch (k) {
        case V::kSetup: return "setup";
        case V::kHold: return "hold";
        case V::kSetupHold: return "setup or hold";
        case V::kRecovery: return "recovery";
        case V::kRemoval: return "removal";
        case V::kRecRem: return "recovery or removal";
        case V::kWidth: return "pulse width";
        case V::kPeriod: return "period";
        case V::kSkew: return "skew";
        case V::kNoChange: return "no-change";
    }
    return "";
}

std::vector<TimingViolation> timing_violations(std::string_view log) {
    std::vector<std::string_view> lines;
    for (size_t at = 0; at < log.size();) {
        const size_t nl = std::min(log.find('\n', at), log.size());
        std::string_view l = log.substr(at, nl - at);
        if (l.ends_with('\r')) l.remove_suffix(1);
        lines.push_back(l);
        at = nl + 1;
    }
    // A line that is the start of a report: what is before it is another's.
    const auto starts = [&](size_t i) {
        TimingViolation v;
        return lines[i].find("iming violation") != std::string_view::npos || lines[i].find("** Error") != std::string_view::npos || lines[i].find("** Warning") != std::string_view::npos ||
               check_on(lines[i], &v) || vital_on(lines[i], &v);
    };
    std::vector<TimingViolation> out;
    for (size_t i = 0; i < lines.size(); ++i) {
        // (Most lines have neither: told cheaply.)
        const std::string_view l = lines[i];
        const bool may = l.find("(of ") != std::string_view::npos || l.find('$') != std::string_view::npos, vital = l.find(" VIOLATION ON ") != std::string_view::npos;
        if (!may && !vital) continue;
        TimingViolation v;
        if (vital ? !vital_on(l, &v) : !check_on(l, &v)) continue;
        said_beside(l, &v);
        if (vital) vital_more(l, &v);
        // The heading above it, and what is said below it, up to the next report.
        // (The heading only where this line is not a report's first.)
        const bool own = l.find("iming violation") != std::string_view::npos || l.find("** ") != std::string_view::npos;
        if (!own && i > 0 && lines[i - 1].find("iming violation") != std::string_view::npos) said_beside(lines[i - 1], &v);
        for (size_t k = i + 1; k < lines.size() && k <= i + 4 && !trim(lines[k]).empty() && !starts(k); ++k) {
            said_beside(lines[k], &v);
            if (vital) vital_more(lines[k], &v);
        }
        // (A log that is a list of anything else with a check written in it, a
        // cell library's source say: a violation has a time.)
        if (!v.at.given && !v.data_at.given && !v.clock_at.given) continue;
        out.push_back(std::move(v));
        if (out.size() >= 1'000'000) break;
    }
    return out;
}

std::vector<TimingMark> timing_marks(const Wave& w, const std::vector<TimingViolation>& all, size_t* missed) {
    *missed = 0;
    // Every signal by its path, in lower case (VHDL's simulators say names as
    // they like), without an escape's backslash.
    std::unordered_map<std::string, u32> named;
    if (!all.empty()) {
        named.reserve(w.vars.size());
        for (u32 v = 0; v < w.vars.size(); ++v) {
            std::string p = lower(w.path(v));
            std::erase(p, '\\'), std::erase(p, ' ');
            named.try_emplace(std::move(p), v);
        }
    }
    const auto find = [&](const std::string& path) -> i64 {
        const auto it = named.find(lower(path));
        return it == named.end() ? -1 : static_cast<i64>(it->second);
    };
    const auto in_dump = [&](const LogTime& t, u64* at) { return t.given && w.time_of(t.digits, t.frac, t.unit, t.mult, t.exp, at); };
    std::vector<TimingMark> out;
    for (const TimingViolation& v : all) {
        TimingMark m;
        m.kind = v.kind;
        u64 data = 0, clock = 0, at = 0, need = 0;
        const bool has_data = in_dump(v.data_at, &data), has_clock = in_dump(v.clock_at, &clock), has_at = in_dump(v.at, &at), has_need = in_dump(v.limit, &need);
        if (has_data && has_clock) m.from = std::min(data, clock), m.to = std::max(data, clock);
        else if (has_at || has_data || has_clock) {
            // (Only when it was broken: the stretch it asks for before that.)
            m.to = has_at ? at : has_data ? data : clock;
            m.from = has_need && need <= m.to ? m.to - need : m.to;
        } else {
            ++*missed;
            continue;
        }
        if (m.to < w.start || m.from > w.end) {
            ++*missed;
            continue;
        }
        const std::string port = v.scope.empty() ? v.data : v.scope + "." + v.data;
        const i64 clock_var = v.clock.empty() ? -1 : find(v.scope.empty() ? v.clock : v.scope + "." + v.clock);
        // (Said only as one of two: the clock's own edge breaks the first, the data's change after it the second.)
        if ((m.kind == V::kSetupHold || m.kind == V::kRecRem) && clock_var >= 0 && has_at) {
            const Lane& c = w.lanes[w.vars[static_cast<size_t>(clock_var)].lane];
            const u64 i = c.at(at);
            const bool edge = i != ~0ull && c.time(i) == at;
            m.kind = m.kind == V::kSetupHold ? (edge ? V::kSetup : V::kHold) : (edge ? V::kRecovery : V::kRemoval);
        }
        if (const i64 var = find(port); var >= 0) m.on.push_back({static_cast<u32>(var), -1});
        // (A bit of a bus: "d[3]".)
        i32 bit = -1;
        const auto bit_of = [&](const std::string& path, i32 b) {
            const i64 var = find(path);
            if (var < 0) return;
            const WaveVar& of = w.vars[static_cast<size_t>(var)];
            if (b < 0) return m.on.push_back({static_cast<u32>(var), -1});
            const i32 low = !of.ranged ? b : of.msb >= of.lsb ? b - of.lsb : of.lsb - b;
            if (low >= 0 && low < static_cast<i32>(of.width)) m.on.push_back({static_cast<u32>(var), of.width == 1 ? -1 : low});
        };
        if (m.on.empty() && port.ends_with(']'))
            if (const std::string of = register_of(port, &bit); !of.empty()) bit_of(of, bit);
        if (const std::string of = register_of(v.scope, &bit); !of.empty()) bit_of(of, bit);
        m.text = std::string(timing_kind_name(m.kind)) + " " + port;
        const std::string needs = v.limit.given ? ", needs " + (has_need && !v.limit.unit && !w.samples ? w.time_text(need) : v.limit.text()) : std::string();
        if (has_data && has_clock) {
            const std::string by = w.samples ? std::to_string(m.to - m.from) : w.time_text(m.to - m.from);
            if (m.kind == V::kWidth) m.text += ": a pulse of " + by + needs;
            else if (m.kind == V::kPeriod) m.text += ": a period of " + by + needs;
            else m.text += data == clock ? ": at the edge of " + v.clock + needs : ": " + by + (data < clock ? " before " : " after ") + v.clock + needs;
        } else {
            if (!v.clock.empty()) m.text += " by " + v.clock;
            m.text += needs;
        }
        out.push_back(std::move(m));
    }
    std::ranges::stable_sort(out, {}, &TimingMark::from);
    return out;
}

std::vector<std::pair<u64, std::string>> timing_row(const std::vector<TimingMark>& marks) {
    std::vector<std::pair<u64, std::string>> out;
    for (size_t i = 0; i < marks.size();) {
        // The violations whose stretches touch, one box (each at least a unit of time long).
        u64 end = std::max(marks[i].to, marks[i].from + 1);
        size_t j = i + 1;
        std::map<std::string_view, u32> kinds{{timing_kind_name(marks[i].kind), 1}};
        for (; j < marks.size() && marks[j].from < end; ++j) {
            end = std::max({end, marks[j].to, marks[j].from + 1});
            ++kinds[timing_kind_name(marks[j].kind)];
        }
        std::string text = marks[i].text;
        if (j - i > 1) {
            text.clear();
            for (const auto& [kind, n] : kinds) text += (text.empty() ? "" : ", ") + std::to_string(n) + " " + std::string(kind);
            text += ": " + marks[i].text;
        }
        if (!out.empty() && out.back().first == marks[i].from) out.pop_back();
        out.emplace_back(marks[i].from, std::move(text));
        out.emplace_back(end, std::string());
        i = j;
    }
    return out;
}

}  // namespace blit
