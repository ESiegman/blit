#include "timingcheck.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <optional>

#include "json.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr double kNone = std::numeric_limits<double>::infinity();
constexpr double kSlack = 1e-9;  // (cells: times worked out in floating point)

// WaveDrom's JSON as JSON: keys quoted, single-quoted strings double, comments and trailing commas gone.
std::string strict_json(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 64);
    auto ident = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$'; };
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') {
            while (i < s.size() && s[i] != '\n') ++i;
            continue;
        }
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '*') {
            const size_t e = s.find("*/", i + 2);
            i = e == std::string_view::npos ? s.size() : e + 2;
            continue;
        }
        if (c == '"' || c == '\'') {
            out += '"';
            for (++i; i < s.size() && s[i] != c; ++i) {
                if (s[i] == '\\' && i + 1 < s.size()) {
                    if (s[i + 1] == '\'') out += '\'';
                    else out += s.substr(i, 2);
                    ++i;
                    continue;
                }
                if (s[i] == '"') out += "\\\"";
                else if (s[i] == '\n') out += "\\n";
                else out += s[i];
            }
            out += '"';
            ++i;
            continue;
        }
        if (c == ',') {  // (a comma before a closing bracket: gone)
            size_t j = i + 1;
            for (;;) {  // (past spaces and comments)
                while (j < s.size() && std::isspace(static_cast<unsigned char>(s[j]))) ++j;
                if (s.substr(j).starts_with("//")) j = std::min(s.find('\n', j), s.size());
                else if (s.substr(j).starts_with("/*")) j = s.find("*/", j) == std::string_view::npos ? s.size() : s.find("*/", j) + 2;
                else break;
            }
            if (j < s.size() && (s[j] == '}' || s[j] == ']')) {
                ++i;
                continue;
            }
        }
        if (ident(c) && !(std::isdigit(static_cast<unsigned char>(c)) || c == '-')) {  // a bare word: a key (quoted), or true, false, null
            size_t e = i;
            while (e < s.size() && ident(s[e])) ++e;
            const std::string_view w = s.substr(i, e - i);
            size_t j = e;
            while (j < s.size() && (s[j] == ' ' || s[j] == '\t')) ++j;
            if (j < s.size() && s[j] == ':') out += "\"" + std::string(w) + "\"";
            else out += w;
            i = e;
            continue;
        }
        out += c;
        ++i;
    }
    return out;
}

// The rows of signal's list: an object a signal (or a gap, {}); a list a group, its name first.
void rows_of(const json::Value& e, u32 depth, std::vector<TimingRow>* out) {
    if (e.is_array()) {
        size_t k = 0;
        u32 in = depth;
        if (e.size() && e.at(0).is_string()) {
            k = 1;
            if (!e.at(0).str().empty()) {
                TimingRow h;
                h.heading = true, h.depth = depth, h.name = std::string(e.at(0).str());
                out->push_back(std::move(h));
            }
            in = depth + 1;
        }
        for (; k < e.size(); ++k) rows_of(e.at(k), in, out);
        return;
    }
    if (!e.is_object()) return;
    TimingRow r;
    r.depth = depth;
    r.name = std::string(e["name"].str());
    r.wave = std::string(e["wave"].str());
    r.node = std::string(e["node"].str());
    if (const json::Value d = e["data"]; d.is_array()) {
        for (const json::Value& v : d) r.data.push_back(v.is_number() ? std::to_string(static_cast<long long>(v.number())) : std::string(v.str()));
    } else if (d.is_string()) {
        const std::string_view t = d.str();
        for (size_t a = 0; a < t.size();) {
            while (a < t.size() && t[a] == ' ') ++a;
            size_t b = a;
            while (b < t.size() && t[b] != ' ') ++b;
            if (b > a) r.data.emplace_back(t.substr(a, b - a));
            a = b;
        }
    }
    r.period = std::max(0.1, e["period"].number(1));
    r.phase = e["phase"].number(0);
    out->push_back(std::move(r));
}

std::string text_of(const json::Value& v) {
    if (v.is_string()) return std::string(v.str());
    if (v.is_object()) return std::string(v["text"].str());
    if (v.is_array()) {  // (WaveDrom's tspan lists: their strings, run together)
        std::string s;
        for (const json::Value& x : v)
            if (x.is_string()) s += x.str();
            else if (x.is_array() || x.is_object()) s += text_of(x);
        return s;
    }
    return {};
}

// ---------------------------------------------------------------- the waves as levels

// A stretch of a wave: what it is from `from` on (until the next).
struct Level {
    double from = 0;
    char is = 0;  // '0', '1', 'z', 'x', '=' (a value)
};

std::vector<Level> levels_of(const TimingRow& r) {
    std::vector<Level> out;
    auto put = [&](double t, char c) {
        if (!out.empty() && out.back().is == c && c != '=') return;
        out.push_back({t, c});
    };
    char clock = 0;
    for (size_t i = 0; i < r.wave.size(); ++i) {
        char c = r.wave[i];
        const double t = static_cast<double>(i) * r.period - r.phase;
        if (c == '.' || c == '|') {
            if (!clock) continue;
            c = clock;
        }
        clock = 0;
        switch (c) {
            case 'p': case 'P': clock = c, put(t, '1'), put(t + r.period / 2, '0'); break;
            case 'n': case 'N': clock = c, put(t, '0'), put(t + r.period / 2, '1'); break;
            case '0': case 'l': case 'L': case 'd': put(t, '0'); break;
            case '1': case 'h': case 'H': case 'u': put(t, '1'); break;
            case 'z': put(t, 'z'); break;
            case '=': case '2': case '3': case '4': case '5': case '6': case '7': case '8': case '9': put(t, '='); break;
            default: put(t, 'x'); break;
        }
    }
    return out;
}

double end_of(const TimingRow& r) { return static_cast<double>(r.wave.size()) * r.period - r.phase; }

enum Turn : u8 { kRise, kFall, kChange };

// When a signal turns so. (A clock drawn from its first cell on rises, or
// falls, there; any other wave's start is no edge.)
std::vector<double> turns(const TimingRow& r, u8 turn) {
    std::vector<double> out;
    const std::vector<Level> ls = levels_of(r);
    const char first = r.wave.empty() ? ' ' : r.wave[0];
    if (!ls.empty() && (((first == 'p' || first == 'P') && turn != kFall) || ((first == 'n' || first == 'N') && turn != kRise))) out.push_back(ls[0].from);
    for (size_t k = 1; k < ls.size(); ++k)
        if (turn == kChange || (turn == kRise && ls[k].is == '1' && ls[k - 1].is == '0') || (turn == kFall && ls[k].is == '0' && ls[k - 1].is == '1')) out.push_back(ls[k].from);
    std::erase_if(out, [](double t) { return t < -kSlack; });  // (moved out of the drawing by its phase)
    return out;
}

// ---------------------------------------------------------------- what a constraint says

// "10ns", "2.5 us": in seconds, or (no unit) cells.
struct Length {
    double value = 0;
    bool seconds = false;
};
std::optional<Length> length_of(std::string_view s) {
    const std::string t(str_trim(s));
    char* end = nullptr;
    Length l;
    l.value = std::strtod(t.c_str(), &end);
    if (end == t.c_str() || !std::isfinite(l.value)) return std::nullopt;
    const std::string unit(str_trim(std::string_view(end)));
    if (unit.empty() || unit == "cells" || unit == "cell") return l;
    static constexpr std::pair<std::string_view, double> kUnits[] = {{"fs", 1e-15}, {"ps", 1e-12}, {"ns", 1e-9}, {"us", 1e-6}, {"\xC2\xB5s", 1e-6}, {"\xCE\xBCs", 1e-6}, {"ms", 1e-3}, {"s", 1}};
    for (const auto& [name, k] : kUnits)
        if (unit == name) return Length{l.value * k, true};
    return std::nullopt;
}

struct Limits {
    double least = -kNone, most = kNone;
    bool over = false, under = false;  // (more than, less than: not equal to it)
    bool holds(double v) const { return (over ? v > least + kSlack : v >= least - kSlack) && (under ? v < most - kSlack : v <= most + kSlack); }
};

// "a sum of words LIMIT": the limit taken off the end of `rule`. False: why in `err`.
bool limits_read(std::string* rule, double cell, Limits* out, std::string* err) {
    auto cells = [&](std::string_view s, double* v) {
        const std::optional<Length> l = length_of(s);
        if (!l) return *err = "'" + std::string(str_trim(s)) + "' is not a length (5ns, or 2 for cells)", false;
        if (l->seconds && cell <= 0) return *err = "how long a cell is, is not said (config: { cell: '10ns' })", false;
        *v = l->seconds ? l->value / cell : l->value;
        return true;
    };
    std::string s = *rule;
    for (const auto& [from, to] : {std::pair<std::string_view, std::string_view>{"\xE2\x89\xA5", ">="}, {"\xE2\x89\xA4", "<="}})
        for (size_t k; (k = s.find(from)) != std::string::npos;) s.replace(k, from.size(), to);
    size_t at = s.find_first_of("<>=");
    if (at == std::string::npos) {  // a range: the last words, "2ns..5ns"
        const size_t dots = s.find("..");
        if (dots == std::string::npos) return *err = "no limit (>= 5ns, <= 5ns, or 2ns..5ns)", false;
        size_t from = s.find_last_not_of(' ', dots - (dots ? 1 : 0));  // (back over "2 ns" to the number's start)
        while (from != std::string::npos && from > 0 && s[from] != ' ') --from;
        if (from != std::string::npos && !std::isdigit(static_cast<unsigned char>(s[from + 1]))) {
            from = s.find_last_not_of(' ', from);
            while (from != std::string::npos && from > 0 && s[from] != ' ') --from;
        }
        if (from == std::string::npos) return *err = "no limit (>= 5ns, <= 5ns, or 2ns..5ns)", false;
        if (!cells(std::string_view(s).substr(from, dots - from), &out->least) || !cells(std::string_view(s).substr(dots + 2), &out->most)) return false;
        *rule = std::string(str_trim(std::string_view(s).substr(0, from)));
        return true;
    }
    *rule = std::string(str_trim(std::string_view(s).substr(0, at)));
    while (at < s.size()) {
        const char c = s[at];
        const bool eq = at + 1 < s.size() && s[at + 1] == '=';
        const size_t from = at + (eq ? 2 : 1), next = std::min(s.find_first_of("<>=", from), s.size());
        double v = 0;
        if (!cells(std::string_view(s).substr(from, next - from), &v)) return false;
        if (c == '>' || c == '=') out->least = v, out->over = c == '>' && !eq;
        if (c == '<' || c == '=') out->most = v, out->under = c == '<' && !eq;
        at = next;
    }
    return true;
}

std::string limits_text(const Limits& l, double cell) {
    const bool least = l.least > -kNone, most = l.most < kNone;
    if (least && most && std::abs(l.least - l.most) < kSlack) return "= " + timing_text(l.least, cell);
    std::string s = least ? (l.over ? "> " : "\xE2\x89\xA5 ") + timing_text(l.least, cell) : std::string();
    if (most) s += (s.empty() ? "" : ", ") + std::string(l.under ? "< " : "\xE2\x89\xA4 ") + timing_text(l.most, cell);
    return s;
}

std::string unquoted(std::string_view s) {
    s = str_trim(s);
    if (s.size() >= 2 && (s.front() == '"' || s.front() == '`') && s.back() == s.front()) s = s.substr(1, s.size() - 2);
    return std::string(s);
}

int row_named(const WaveDiagram& d, const std::string& name) {
    for (size_t k = 0; k < d.rows.size(); ++k)
        if (!d.rows[k].heading && d.rows[k].name == name) return static_cast<int>(k);
    return -1;
}

// "clk rise", "d change", or a named point: its times.
struct Moment {
    int row = -1;
    std::vector<double> at;
    bool point = false;
    std::string key;
};
bool moment_read(const WaveDiagram& d, std::string_view s, Moment* out, std::string* err) {
    s = str_trim(s);
    const size_t sp = s.rfind(' ');
    const std::string last = str_lower(sp == std::string_view::npos ? std::string_view() : s.substr(sp + 1));
    const int turn = last == "rise" || last == "rises" || last == "rising" ? kRise : last == "fall" || last == "falls" || last == "falling" ? kFall : last == "change" || last == "changes" ? kChange : -1;
    if (turn >= 0) {
        const std::string name = unquoted(s.substr(0, sp));
        out->row = row_named(d, name);
        if (out->row < 0) return *err = "no signal " + name, false;
        out->at = turns(d.rows[static_cast<size_t>(out->row)], static_cast<u8>(turn));
        out->key = name + std::to_string(turn);
        return true;
    }
    if (s.size() == 1)
        for (const WaveNode& n : d.nodes)
            if (n.name == s[0]) {
                out->row = n.row, out->at = {n.at}, out->point = true, out->key = std::string(s);
                return true;
            }
    if (s.size() == 1) return *err = "no point " + std::string(s) + " (a signal's node: '..a')", false;
    return *err = "'" + std::string(s) + "' is not an edge (clk rise, cs fall, d change) or a point", false;
}

void check_one(const WaveDiagram& d, TimingCheck* c) {
    std::string rule = c->rule;
    Limits lim;
    if (!limits_read(&rule, d.cell, &lim, &c->error)) return;
    c->limit = limits_text(lim, d.cell);
    // Where time is left out, in the waves it measures.
    std::vector<double> gaps;
    auto gaps_of = [&](int row) {
        const TimingRow& r = d.rows[static_cast<size_t>(row)];
        for (size_t i = 0; i < r.wave.size(); ++i)
            if (r.wave[i] == '|') gaps.push_back((static_cast<double>(i) + 1) * r.period - r.phase);
    };
    // (`open`: it goes on past the diagram's start or end, so it is at least this long)
    auto add = [&](double from, double to, bool open = false) {
        TimingMeasure m{from, to, TimingMeasure::kMet};
        open = open || std::ranges::any_of(gaps, [&](double g) { return g > std::min(from, to) && g < std::max(from, to) + kSlack; });
        if (!lim.holds(m.took())) m.state = TimingMeasure::kBroken;
        if (open) m.state = m.took() > lim.most + kSlack ? TimingMeasure::kBroken : lim.most < kNone || !lim.holds(m.took()) ? TimingMeasure::kUnsure : TimingMeasure::kMet;
        c->at.push_back(m);
    };
    const std::string low = str_lower(rule);
    const bool setup = low.starts_with("setup "), hold = low.starts_with("hold ");
    if (setup || hold) {
        const std::string word = setup ? " before " : " after ";
        const size_t k = low.find(word), from = setup ? 6 : 5;
        if (k == std::string::npos) {
            c->error = setup ? "setup reads 'setup DATA before CLOCK rise'" : "hold reads 'hold DATA after CLOCK rise'";
            return;
        }
        const std::string data = k > from ? unquoted(std::string_view(rule).substr(from, k - from)) : std::string();
        c->row = row_named(d, data);
        if (c->row < 0) return void(c->error = "no signal " + data);
        Moment edge;
        if (!moment_read(d, std::string_view(rule).substr(k + word.size()), &edge, &c->error)) return;
        gaps_of(c->row), gaps_of(edge.row);
        const TimingRow& r = d.rows[static_cast<size_t>(c->row)];
        const std::vector<Level> ls = levels_of(r);
        for (const double t : edge.at) {
            // (what the edge finds: the level just before it)
            size_t n = 0;
            while (n < ls.size() && ls[n].from < t - kSlack) ++n;
            if (!n || ls[n - 1].is == 'x' || ls[n - 1].is == 'z' || t > end_of(r) + kSlack) continue;
            if (setup) {
                add(ls[n - 1].from, t, n == 1);
            } else if (n < ls.size()) {
                add(t, ls[n].from);
            } else if (end_of(r) > t) {
                add(t, end_of(r), true);
            }
        }
        return;
    }
    if (const size_t to = low.rfind(" to "); to != std::string::npos) {
        Moment a, b;
        if (!moment_read(d, std::string_view(rule).substr(0, to), &a, &c->error) || !moment_read(d, std::string_view(rule).substr(to + 4), &b, &c->error)) return;
        c->row = b.row;
        gaps_of(a.row), gaps_of(b.row);
        if (a.point && b.point) return add(a.at[0], b.at[0]);
        const bool same = a.key == b.key;  // (a clock's period: the next one, not itself)
        for (size_t k = 0; k < a.at.size(); ++k) {
            const auto next = std::ranges::find_if(b.at, [&](double t) { return same ? t > a.at[k] + kSlack : t >= a.at[k] - kSlack; });
            if (next == b.at.end()) break;
            if (!same && k + 1 < a.at.size() && a.at[k + 1] <= *next + kSlack) continue;
            add(a.at[k], *next);
        }
        return;
    }
    const size_t sp = low.rfind(' ');
    const std::string level = sp == std::string::npos ? std::string() : low.substr(sp + 1);
    if (level != "low" && level != "high") {
        c->error = "not a rule blit reads (setup D before CLK rise, hold D after CLK rise, A rise to B fall, CS low)";
        return;
    }
    const std::string name = unquoted(std::string_view(rule).substr(0, sp));
    c->row = row_named(d, name);
    if (c->row < 0) return void(c->error = "no signal " + name);
    gaps_of(c->row);
    const TimingRow& r = d.rows[static_cast<size_t>(c->row)];
    const std::vector<Level> ls = levels_of(r);
    for (size_t k = 0; k < ls.size(); ++k)
        if (ls[k].is == (level == "low" ? '0' : '1')) add(ls[k].from, k + 1 < ls.size() ? ls[k + 1].from : end_of(r), k == 0 || k + 1 == ls.size());
}

u32 line_at(std::string_view s, size_t at) { return static_cast<u32>(std::ranges::count(s.substr(0, std::min(at, s.size())), '\n')) + 1; }

}  // namespace

bool TimingCheck::broken() const {
    return !error.empty() || std::ranges::any_of(at, [](const TimingMeasure& m) { return m.state == TimingMeasure::kBroken; });
}

bool wavedrom_read(std::string_view src, WaveDiagram* out, std::string* err) {
    *out = {};
    json::Doc doc;
    if (!doc.parse(strict_json(src)) || !doc.root().is_object()) {
        *err = "not WaveJSON: its JSON does not read";
        return false;
    }
    const json::Value root = doc.root();
    if (!root["signal"].is_array()) {
        *err = "no signal list";
        return false;
    }
    for (const json::Value& e : root["signal"]) rows_of(e, 0, &out->rows);
    out->head = text_of(root["head"]["text"]), out->foot = text_of(root["foot"]["text"]);
    out->hscale = std::clamp(root["config"]["hscale"].number(1), 0.2, 10.0);
    bool bad_cell = false;
    if (const json::Value c = root["config"]["cell"]; c.exists()) {
        const std::optional<Length> l = length_of(c.str());
        if (l && l->seconds && l->value > 0) out->cell = l->value;
        else bad_cell = true;
    }
    for (size_t k = 0; k < out->rows.size(); ++k) {
        const TimingRow& r = out->rows[k];
        for (size_t i = 0; i < r.node.size(); ++i)
            if (std::isalpha(static_cast<unsigned char>(r.node[i]))) out->nodes.push_back({r.node[i], static_cast<int>(k), static_cast<double>(i) * r.period - r.phase});
    }
    auto node = [&](char c) -> const WaveNode* {
        for (const WaveNode& n : out->nodes)
            if (n.name == c) return &n;
        return nullptr;
    };
    if (root["edge"].is_array())
        for (const json::Value& e : root["edge"]) {  // 'a~>b text': its two points, the line between them, its words
            const std::string_view s = str_trim(e.str());
            const size_t sp = std::min(s.find(' '), s.size());
            const std::string_view way = s.substr(0, sp);
            if (way.size() < 3) continue;
            const WaveNode *a = node(way.front()), *b = node(way.back());
            if (a && b) out->arrows.push_back({a->at, b->at, a->row, b->row, std::string(way.substr(1, way.size() - 2)), std::string(str_trim(s.substr(sp)))});
        }
    size_t from = src.find("constraints");
    if (from == std::string_view::npos) from = 0;
    for (const json::Value& v : root["constraints"].is_array() ? root["constraints"] : json::Value()) {
        const std::string s(str_trim(v.str()));
        TimingCheck c;
        const size_t colon = s.find(':');
        c.name = std::string(str_trim(std::string_view(s).substr(0, colon == std::string::npos ? 0 : colon)));
        c.rule = std::string(str_trim(std::string_view(s).substr(colon == std::string::npos ? 0 : colon + 1)));
        if (c.name.empty()) c.name = "constraint " + std::to_string(out->checks.size() + 1);
        if (const size_t at = src.find(v.str(), from); !s.empty() && at != std::string_view::npos) from = at + 1;
        c.line = line_at(src, from);
        if (s.empty()) c.error = "a constraint is a string: 'tSU: setup d before clk rise >= 3ns'";
        else if (bad_cell) c.error = "config's cell is not a length (cell: '10ns')";
        else check_one(*out, &c);
        out->checks.push_back(std::move(c));
    }
    return true;
}

std::string timing_text(double cells, double cell) {
    char b[48];
    if (cell <= 0) {
        std::snprintf(b, sizeof b, "%.4g %s", cells, std::abs(cells - 1) < kSlack ? "cell" : "cells");
        return b;
    }
    const double s = cells * cell, size = std::abs(s);
    static constexpr std::pair<const char*, double> kUnits[] = {{"s", 1}, {"ms", 1e-3}, {"\xC2\xB5s", 1e-6}, {"ns", 1e-9}, {"ps", 1e-12}, {"fs", 1e-15}};
    if (size < 1e-18) return "0 ns";
    for (const auto& [name, k] : kUnits)
        if (size >= k * (1 - 1e-9) || k <= 1e-15) {
            std::snprintf(b, sizeof b, "%.4g %s", s / k, name);
            return b;
        }
    return {};
}

std::vector<std::string> timing_broken(const WaveDiagram& d) {
    std::vector<std::string> out;
    for (const TimingCheck& c : d.checks) {
        if (!c.error.empty()) out.push_back(c.name + ": " + c.error);
        for (const TimingMeasure& m : c.at)
            if (m.state == TimingMeasure::kBroken) out.push_back(c.name + ": " + timing_text(m.took(), d.cell) + " at " + timing_text(std::min(m.from, m.to), d.cell) + ", needs " + c.limit);
    }
    return out;
}

std::string timing_summary(const WaveDiagram& d) {
    if (d.checks.empty()) return "No constraints (constraints: ['tSU: setup d before clk rise >= 1'])";
    size_t broken = 0, none = 0, unsure = 0;
    for (const TimingCheck& c : d.checks) {
        if (c.broken()) ++broken;
        else if (c.at.empty()) ++none;
        else if (std::ranges::any_of(c.at, [](const TimingMeasure& m) { return m.state == TimingMeasure::kUnsure; })) ++unsure;
    }
    const size_t n = d.checks.size(), held = n - broken - none - unsure;
    std::string s = held == n ? (n == 1 ? std::string("The constraint holds") : "All " + std::to_string(n) + " constraints hold") : std::to_string(held) + " of " + std::to_string(n) + (n == 1 ? " constraint holds" : " constraints hold");
    if (broken) s += " \xC2\xB7 " + std::to_string(broken) + " broken";
    if (unsure) s += " \xC2\xB7 " + std::to_string(unsure) + " not sure";
    if (none) s += " \xC2\xB7 " + std::to_string(none) + " with nothing to measure";
    return s;
}

DiagramPage timing_page(const std::string& name, std::string_view source, const std::string& file, u32 first_line) {
    DiagramPage page;
    page.title = "Timing: " + name;
    page.heading = name;
    WaveDiagram d;
    std::string err;
    DiagramPart part;
    part.source = std::string(source);
    if (wavedrom_read(source, &d, &err)) {
        part.about = page.said = timing_summary(d);
        auto esc = [](std::string_view s) {
            std::string out;
            for (const char c : s) {
                if (c == '|' || c == '*' || c == '_' || c == '[' || c == ']' || c == '<' || c == '`' || c == '\\') out += '\\';
                out += c;
            }
            return out;
        };
        const std::string leaf = file.substr(file.find_last_of('/') + 1);
        if (!d.checks.empty()) page.details = "# " + esc(name) + "\n\n" + part.about + "\n\n| Constraint | Rule | Measured | At | |\n|---|---|---|---|---|\n";
        for (const TimingCheck& c : d.checks) {
            const u32 line = c.line + first_line - 1;
            const std::string where = file.empty() ? std::string() : " [" + esc(leaf) + ":" + std::to_string(line) + "](" + file + "#L" + std::to_string(line) + ")";
            const std::string head = "| " + esc(c.name) + " | " + esc(c.rule) + " | ";
            std::string said = c.name + ": " + c.rule;
            if (!c.error.empty()) page.details += head + " |  | " + esc(c.error) + where + " |\n", said += " \xC2\xB7 " + c.error;
            else if (c.at.empty()) page.details += head + " |  | nothing to measure" + where + " |\n", said += " \xC2\xB7 nothing to measure";
            size_t broken = 0;
            for (const TimingMeasure& m : c.at) {
                broken += m.state == TimingMeasure::kBroken;
                page.details += head + timing_text(m.took(), d.cell) + " | " + timing_text(std::min(m.from, m.to), d.cell) + " | " + (m.state == TimingMeasure::kMet ? "holds" : m.state == TimingMeasure::kBroken ? "broken" : "not sure (time is left out)") + where + " |\n";
            }
            if (!c.at.empty()) said += " \xC2\xB7 measured " + std::to_string(c.at.size()) + (c.at.size() == 1 ? " time" : " times") + (broken ? ", broken " + std::to_string(broken) : "");
            page.nodes.push_back({0, "constraint " + c.name, said, file, line, -1});
        }
    }
    page.diagrams.push_back(std::move(part));
    return page;
}

}  // namespace blit
