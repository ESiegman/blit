// A board's current read from a VCD or a CSV (powertrace.hpp).
#include "powertrace.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <ctime>
#include <map>

#include "timebus.hpp"

namespace blit {

namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && static_cast<unsigned char>(s.front()) <= ' ') s.remove_prefix(1);
    while (!s.empty() && static_cast<unsigned char>(s.back()) <= ' ') s.remove_suffix(1);
    return s;
}

bool number(std::string_view s, double* out) {
    s = trimmed(s);
    if (s.starts_with('+')) s.remove_prefix(1);
    const auto r = std::from_chars(s.data(), s.data() + s.size(), *out);
    return r.ec == std::errc() && r.ptr == s.data() + s.size() && std::isfinite(*out);
}

// Microamps in one of a unit; 0: not a unit of current.
double current_unit(std::string_view unit) {
    std::string u = lower(trimmed(unit));
    for (const std::string_view micro : {"\xC2\xB5", "\xCE\xBC", "\xB5"})  // (µ, μ, and Latin-1's µ)
        if (u.starts_with(micro)) u = "u" + u.substr(micro.size());
    if (u == "a" || u == "amp" || u == "amps") return 1e6;
    if (u == "ma") return 1e3;
    if (u == "ua") return 1;
    if (u == "na") return 1e-3;
    return 0;
}

// Seconds in one of a unit; 0: not a unit of time.
double time_unit(std::string_view unit) {
    std::string u = lower(trimmed(unit));
    if (u == "\xC2\xB5s" || u == "\xCE\xBCs" || u == "\xB5s") u = "us";
    if (u == "s" || u == "sec" || u == "seconds") return 1;
    if (u == "ms") return 1e-3;
    if (u == "us") return 1e-6;
    if (u == "ns") return 1e-9;
    return 0;
}

// The unit a name ends with: "Current (uA)", "I[mA]", "current_uA" ("": none).
std::string_view unit_of(std::string_view name) {
    name = trimmed(name);
    if (name.empty()) return {};
    const char close = name.back(), open = close == ')' ? '(' : close == ']' ? '[' : 0;
    if (open) {
        const size_t at = name.rfind(open);
        return at == std::string_view::npos ? std::string_view() : name.substr(at + 1, name.size() - at - 2);
    }
    const size_t at = name.find_last_of("_ ");
    return at == std::string_view::npos ? std::string_view() : name.substr(at + 1);
}

// How sure a name is of being a current: 2 it says so, 1 only its unit does.
int says_current(std::string_view name) {
    const std::string n = lower(name);
    if (n.find("curr") != std::string::npos || n == "amps" || n.starts_with("amps ") || n == "i") return 2;
    return current_unit(unit_of(name)) > 0 ? 1 : 0;
}

bool says_volts(std::string_view name) { return lower(name).find("volt") != std::string::npos; }

double volts_unit(std::string_view name) {
    const std::string u = lower(unit_of(name));
    return u == "mv" ? 1e-3 : 1;
}

// Which of the currents: the one named, the only one. None and no reason where there are several.
bool choose(const std::vector<std::string>& found, const std::string& want, std::vector<std::string>* others, size_t* which, std::string* why) {
    if (found.empty()) return *why = "there is no current in it (a signal or a column named for one: current_uA, \"Current (mA)\")", false;
    for (size_t i = 0; i < found.size(); ++i)
        if (found[i] == want) return *which = i, true;
    if (found.size() == 1) return *which = 0, true;
    *others = found;
    why->clear();
    return false;
}

bool finish(PowerTrace* out, std::string* why) {
    if (out->at.size() < 2) return *why = "it has fewer than two readings of the current", false;
    out->start = out->at[0] - (out->at[1] - out->at[0]);
    return true;
}

struct VcdVar {
    std::string id, name, scope;
    bool real = false, bit = false;
    std::string full() const { return scope.empty() ? name : scope + "." + name; }
};

struct VcdHead {
    std::vector<VcdVar> vars;
    double unit = 1e-9;
    size_t body = 0;  // where the values begin (0: the header does not end)
    double mv = 0;
};

VcdHead vcd_head(std::string_view text) {
    VcdHead h;
    std::vector<std::string> scopes;
    size_t at = 0;
    auto word = [&]() -> std::string_view {
        while (at < text.size() && static_cast<unsigned char>(text[at]) <= ' ') ++at;
        const size_t from = at;
        while (at < text.size() && static_cast<unsigned char>(text[at]) > ' ') ++at;
        return text.substr(from, at - from);
    };
    for (std::string_view w = word(); !w.empty(); w = word()) {
        if (w[0] != '$') continue;
        std::vector<std::string_view> in;
        for (std::string_view x = word(); !x.empty() && x != "$end"; x = word()) in.push_back(x);
        if (w == "$enddefinitions") {
            h.body = at;
            break;
        }
        if (w == "$timescale") {
            std::string t;
            for (const auto x : in) t += x;
            size_t n = 0;
            while (n < t.size() && std::isdigit(static_cast<unsigned char>(t[n]))) ++n;
            double by = 1;
            number(std::string_view(t).substr(0, n), &by);
            const std::string_view u = std::string_view(t).substr(n);
            h.unit = by * (u == "ps" ? 1e-12 : u == "fs" ? 1e-15 : time_unit(u) > 0 ? time_unit(u) : 1e-9);
        } else if (w == "$scope" && in.size() >= 2) {
            scopes.emplace_back(in[1]);
        } else if (w == "$upscope") {
            if (!scopes.empty()) scopes.pop_back();
        } else if (w == "$comment") {
            for (const auto x : in)
                if (x.starts_with("mv=")) number(x.substr(3), &h.mv);
        } else if (w == "$var" && in.size() >= 4) {
            VcdVar v;
            v.real = in[0] == "real" || in[0] == "realtime";
            v.bit = !v.real && in[0] != "string" && in[1] == "1";
            v.id = in[2], v.name = in[3];
            for (const std::string& s : scopes) v.scope += (v.scope.empty() ? "" : ".") + s;
            h.vars.push_back(std::move(v));
        }
    }
    return h;
}

std::vector<const VcdVar*> vcd_currents(const VcdHead& h) {
    std::vector<const VcdVar*> out;
    for (const int sure : {2, 1}) {
        for (const VcdVar& v : h.vars)
            if (v.real && says_current(v.name) == sure) out.push_back(&v);
        if (!out.empty()) break;
    }
    return out;
}

bool read_vcd(std::string_view text, const std::string& want, PowerTrace* out, std::vector<std::string>* others, std::string* why) {
    const VcdHead h = vcd_head(text);
    if (!h.body) return *why = "its header does not end: nothing is recorded yet", false;
    const std::vector<const VcdVar*> currents = vcd_currents(h);
    std::vector<std::string> names;
    for (const VcdVar* v : currents) names.push_back(v->full());
    size_t which = 0;
    if (!choose(names, want, others, &which, why)) return false;
    const VcdVar& current = *currents[which];
    out->name = names[which];
    const double unit = current_unit(unit_of(current.name));
    const double scale = unit > 0 ? unit : 1e6;  // (an instrument's own readings are amps)
    const VcdVar* volts = nullptr;
    std::map<std::string, size_t, std::less<>> bits;
    for (const VcdVar& v : h.vars) {
        if (v.real && !volts && v.scope == current.scope && says_volts(v.name)) volts = &v;
        if (v.bit) bits.emplace(v.id, out->inputs.size()), out->inputs.push_back({v.name, {}});
    }
    out->volts = h.mv / 1000;
    out->timed = vcd_time_origin(text.substr(0, h.body), &out->unix_ns);
    double t = 0, volt_sum = 0, volt_n = 0;
    size_t at = h.body;
    auto word = [&]() -> std::string_view {
        while (at < text.size() && static_cast<unsigned char>(text[at]) <= ' ') ++at;
        const size_t from = at;
        while (at < text.size() && static_cast<unsigned char>(text[at]) > ' ') ++at;
        if (at == text.size()) return {};  // (cut short: it is being written)
        return text.substr(from, at - from);
    };
    for (std::string_view w = word(); !w.empty(); w = word()) {
        const char c = w[0];
        if (c == '#') {
            double n = 0;
            if (number(w.substr(1), &n)) t = n * h.unit;
        } else if (c == 'r' || c == 'R') {
            const std::string_view id = word();
            double v = 0;
            if (id.empty() || !number(w.substr(1), &v)) continue;
            if (id == current.id) {
                if (!out->at.empty() && t <= out->at.back()) continue;
                out->at.push_back(t), out->ua.push_back(static_cast<float>(v * scale));
            } else if (volts && id == volts->id) {
                volt_sum += v * volts_unit(volts->name), ++volt_n;
            }
        } else if (c == '0' || c == '1') {
            const auto it = bits.find(w.substr(1));
            if (it == bits.end()) continue;
            auto& edges = out->inputs[it->second].edges;
            if (edges.empty() || edges.back().second != (c == '1')) edges.emplace_back(t, c == '1');
        } else if (c == 'b' || c == 'B' || c == 's' || c == 'S') {
            word();
        }
    }
    if (out->volts <= 0 && volt_n > 0) out->volts = volt_sum / volt_n;
    return finish(out, why);
}

// A CSV's line cut at `sep` (a quoted cell may have one in it).
void cells(std::string_view line, char sep, std::vector<std::string_view>* out) {
    out->clear();
    size_t from = 0;
    bool quoted = false;
    for (size_t i = 0; i <= line.size(); ++i) {
        if (i < line.size() && line[i] == '"') quoted = !quoted;
        if (i < line.size() && (quoted || line[i] != sep)) continue;
        std::string_view c = trimmed(line.substr(from, i - from));
        if (c.size() >= 2 && c.front() == '"' && c.back() == '"') c = trimmed(c.substr(1, c.size() - 2));
        out->push_back(c);
        from = i + 1;
    }
}

bool time_name(std::string_view name) {
    const std::string n = lower(name);
    return n.find("time") != std::string::npos || n == "t" || n.starts_with("t (") || n.starts_with("t(") || n.starts_with("t[") || (time_unit(n) > 0 && n != "s");
}

// "D3", "IN1", "GPI 2": a logic input's column.
bool input_name(std::string_view name) {
    std::string n = lower(name);
    std::erase(n, ' ');
    size_t digits = n.size();
    while (digits > 0 && std::isdigit(static_cast<unsigned char>(n[digits - 1]))) --digits;
    if (digits == n.size()) return false;
    const std::string_view word = std::string_view(n).substr(0, digits);
    return word == "d" || word == "in" || word == "gpi" || word == "gpio" || word == "di" || word == "logic" || word == "digital";
}

bool read_csv(std::string_view text, const std::string& want, PowerTrace* out, std::vector<std::string>* others, std::string* why) {
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    size_t at = 0;
    auto line = [&](std::string_view* l) {
        if (at >= text.size()) return false;
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        *l = trimmed(text.substr(at, nl - at));
        at = nl + 1;
        return true;
    };
    // The headings: the first line that names a time and a current (what is
    // before it is about the recording).
    std::vector<std::string> heads;
    std::vector<size_t> currents;
    size_t time_col = 0;
    char sep = ',';
    std::vector<std::string_view> row;
    std::string_view l;
    for (int tries = 0; tries < 100 && currents.empty() && line(&l);) {
        while (l.starts_with('#')) l = trimmed(l.substr(1));  // (some comment theirs out)
        if (l.empty()) continue;
        ++tries;
        for (const char s : {';', '\t', ','}) {
            cells(l, s, &row);
            if (row.size() < 2) continue;
            size_t t = 0;
            while (t < row.size() && !time_name(row[t])) ++t;
            if (t == row.size()) continue;
            for (const int sure : {2, 1}) {
                for (size_t i = 0; i < row.size(); ++i)
                    if (i != t && says_current(row[i]) == sure) currents.push_back(i);
                if (!currents.empty()) break;
            }
            if (currents.empty()) continue;
            sep = s, time_col = t;
            heads.assign(row.begin(), row.end());
            break;
        }
    }
    if (currents.empty()) return *why = "no line of it names a time and a current (\"Timestamp(ms),Current(uA)\")", false;
    std::vector<std::string> names;
    for (const size_t c : currents) names.push_back(heads[c]);
    size_t which = 0;
    if (!choose(names, want, others, &which, why)) return false;
    const size_t col = currents[which];
    out->name = names[which];
    const double unit = current_unit(unit_of(heads[col])), scale = unit > 0 ? unit : 1e6;
    const double tick = time_unit(unit_of(heads[time_col])) > 0 ? time_unit(unit_of(heads[time_col])) : time_unit(heads[time_col]) > 0 ? time_unit(heads[time_col]) : 1;
    size_t volts_col = heads.size(), packed = heads.size();
    std::vector<std::pair<size_t, size_t>> bits;  // a column, and the input it is
    for (size_t i = 0; i < heads.size(); ++i) {
        if (volts_col == heads.size() && says_volts(heads[i])) volts_col = i;
        if (input_name(heads[i]) && i != time_col && i != col) bits.emplace_back(i, out->inputs.size()), out->inputs.push_back({heads[i], {}});
        if (heads[i] == "D0-D7") packed = i;  // (eight in a cell, D0 first)
    }
    if (bits.empty() && packed < heads.size())
        for (int k = 0; k < 8; ++k) out->inputs.push_back({"D" + std::to_string(k), {}});
    double volt_sum = 0, volt_n = 0;
    std::string comma;
    auto value = [&](std::string_view s, double* v) {
        if (sep != ',' && s.find(',') != std::string_view::npos) {  // (a decimal comma)
            comma = s;
            std::ranges::replace(comma, ',', '.');
            s = comma;
        }
        return number(s, v);
    };
    auto edge = [&](size_t input, double t, bool on) {
        auto& edges = out->inputs[input].edges;
        if (edges.empty() || edges.back().second != on) edges.emplace_back(t, on);
    };
    i64 first = 0;
    double before = 0;
    while (line(&l)) {
        if (l.empty() || l[0] == '#') continue;
        cells(l, sep, &row);
        if (row.size() <= std::max(time_col, col)) continue;
        double t = 0, v = 0;
        if (!value(row[col], &v)) continue;
        if (std::string_view c = row[time_col]; value(c, &t)) {
            if (out->at.empty() && t * tick > 1e9) {  // (seconds since 1970)
                before = t;
                out->timed = true, out->unix_ns = static_cast<i64>(std::llround(t * tick * 1e6)) * 1000;
            }
            t = (t - before) * tick;
        } else if (i64 ns = 0; wall_time_read(&c, &ns)) {
            if (out->at.empty()) first = ns, out->timed = true, out->unix_ns = ns;
            t = static_cast<double>(ns - first) * 1e-9;
        } else {
            continue;
        }
        if (!out->at.empty() && t <= out->at.back()) continue;
        out->at.push_back(t), out->ua.push_back(static_cast<float>(v * scale));
        if (volts_col < row.size() && value(row[volts_col], &v)) volt_sum += v * volts_unit(heads[volts_col]), ++volt_n;
        // (A row's inputs are over the same time as its current: from the row before it.)
        const double from = out->at.size() > 1 ? out->at[out->at.size() - 2] : t;
        for (const auto& [c, input] : bits)
            if (c < row.size() && !row[c].empty()) edge(input, from, row[c] != "0" && lower(row[c]) != "low" && lower(row[c]) != "false" && row[c] != "-");
        if (bits.empty() && packed < row.size())
            for (size_t k = 0; k < std::min<size_t>(8, row[packed].size()); ++k) edge(k, from, row[packed][k] == '1');
    }
    if (volt_n > 0) out->volts = volt_sum / volt_n;
    if (!finish(out, why)) return false;
    for (PowerTrace::Input& in : out->inputs)
        if (!in.edges.empty()) in.edges.front().first = std::min(in.edges.front().first, out->start);
    return true;
}

}  // namespace

double PowerTrace::charge(double from, double to) const {
    from = std::max(from, start), to = std::min(to, end());
    if (!(to > from)) return 0;
    size_t i = static_cast<size_t>(std::ranges::upper_bound(at, from) - at.begin());
    double sum = 0, was = from;
    for (; i < at.size() && was < to; ++i) {
        const double till = std::min(at[i], to);
        sum += static_cast<double>(ua[i]) * (till - was);
        was = till;
    }
    return sum;
}

bool power_trace_read(std::string_view text, const std::string& want, PowerTrace* out, std::vector<std::string>* others, std::string* why) {
    *out = {};
    others->clear();
    const std::string_view head = text.substr(0, 1u << 20);
    // (A VCD's header is keywords; a CSV has none of them.)
    if (head.find("$timescale") != std::string_view::npos || head.find("$var") != std::string_view::npos) return read_vcd(text, want, out, others, why);
    if (trimmed(head).empty()) return *why = "nothing is recorded yet", false;
    return read_csv(text, want, out, others, why);
}

bool power_trace_vcd(std::string_view head) {
    return head.find("$var") != std::string_view::npos && !vcd_currents(vcd_head(head)).empty();
}

bool current_parse(std::string_view text, double* ua) {
    text = trimmed(text);
    size_t n = 0;
    while (n < text.size() && (std::isdigit(static_cast<unsigned char>(text[n])) || text[n] == '.')) ++n;
    double v = 0;
    const double unit = current_unit(text.substr(n));
    if (unit <= 0 || !number(text.substr(0, n), &v)) return false;
    *ua = v * unit;
    return true;
}

bool wall_time_read(std::string_view* line, i64* unix_ns) {
    std::string_view l = *line;
    const bool bracket = l.starts_with('[');
    if (bracket) l.remove_prefix(1);
    // "2026-12-23 14:02:03"
    if (l.size() < 19) return false;
    int part[6];
    constexpr std::string_view kShape = "dddd-dd-dd dd:dd:dd";
    for (size_t i = 0, k = 0, n = 0; i < kShape.size(); ++i) {
        if (kShape[i] == 'd') {
            if (!std::isdigit(static_cast<unsigned char>(l[i]))) return false;
            n = n * 10 + static_cast<size_t>(l[i] - '0');
            if (i + 1 == kShape.size() || kShape[i + 1] != 'd') part[k++] = static_cast<int>(n), n = 0;
        } else if (l[i] != kShape[i] && !(i == 10 && l[i] == 'T')) {
            return false;
        }
    }
    l.remove_prefix(19);
    i64 frac = 0;
    if (!l.empty() && (l[0] == '.' || l[0] == ',') && l.size() > 1 && std::isdigit(static_cast<unsigned char>(l[1]))) {
        l.remove_prefix(1);
        i64 place = 100'000'000;
        for (; !l.empty() && std::isdigit(static_cast<unsigned char>(l[0])); l.remove_prefix(1)) frac += (l[0] - '0') * place, place /= 10;
    }
    std::tm t{};
    t.tm_year = part[0] - 1900, t.tm_mon = part[1] - 1, t.tm_mday = part[2], t.tm_hour = part[3], t.tm_min = part[4], t.tm_sec = part[5];
    t.tm_isdst = -1;
    i64 s = 0;
    if (l.starts_with('Z')) {
        s = ::timegm(&t);
        l.remove_prefix(1);
    } else if (l.size() >= 6 && (l[0] == '+' || l[0] == '-') && std::isdigit(static_cast<unsigned char>(l[1])) && std::isdigit(static_cast<unsigned char>(l[2])) && l[3] == ':' &&
               std::isdigit(static_cast<unsigned char>(l[4])) && std::isdigit(static_cast<unsigned char>(l[5]))) {
        const int off = ((l[1] - '0') * 10 + (l[2] - '0')) * 3600 + ((l[4] - '0') * 10 + (l[5] - '0')) * 60;
        s = ::timegm(&t) - (l[0] == '+' ? off : -off);
        l.remove_prefix(6);
    } else {
        s = std::mktime(&t);
    }
    if (bracket && l.starts_with(']')) l.remove_prefix(1);
    *line = trimmed(l);
    *unix_ns = s * 1'000'000'000 + frac;
    return true;
}

}  // namespace blit
