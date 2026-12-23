#include "simstop.hpp"

#include <algorithm>
#include <charconv>
#include <cstdlib>

namespace blit {

namespace {

std::vector<std::string_view> split(std::string_view s, char at) {
    std::vector<std::string_view> out;
    for (size_t i = 0;;) {
        const size_t e = s.find(at, i);
        out.push_back(s.substr(i, e == std::string_view::npos ? e : e - i));
        if (e == std::string_view::npos) return out;
        i = e + 1;
    }
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && static_cast<unsigned char>(s.front()) <= ' ') s.remove_prefix(1);
    while (!s.empty() && static_cast<unsigned char>(s.back()) <= ' ') s.remove_suffix(1);
    return s;
}

template <class T>
bool number(std::string_view s, T* out) {
    const auto [end, err] = std::from_chars(s.data(), s.data() + s.size(), *out);
    return err == std::errc{} && end == s.data() + s.size();
}

// A field of blit_simdbg.c's, its escapes undone.
std::string field(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\' || i + 1 == s.size()) out += s[i];
        else ++i, out += s[i] == 't' ? '\t' : s[i] == 'n' ? '\n' : s[i];
    }
    return out;
}

bool same_or_inside(std::string_view scope, std::string_view around) {
    return around.empty() || (scope.starts_with(around) && (scope.size() == around.size() || scope[around.size()] == '.'));
}

std::string_view outer(std::string_view scope) {
    const size_t dot = scope.rfind('.');
    return dot == std::string_view::npos ? std::string_view() : scope.substr(0, dot);
}

// "15ns", "15 ns", "1.5 us" in 10^-15 seconds.
bool time_fs(std::string_view s, u64* fs) {
    s = trim(s);
    const size_t n = std::min(s.find_first_not_of("0123456789."), s.size());
    const std::string_view unit = trim(s.substr(n));
    static constexpr std::pair<std::string_view, u64> kUnits[] = {
        {"fs", 1}, {"ps", 1'000}, {"ns", 1'000'000}, {"us", 1'000'000'000}, {"ms", 1'000'000'000'000}, {"s", 1'000'000'000'000'000}, {"sec", 1'000'000'000'000'000}};
    const auto u = std::ranges::find(kUnits, unit, &std::pair<std::string_view, u64>::first);
    if (!n || u == std::end(kUnits)) return false;
    const std::string_view num = s.substr(0, n);
    const size_t dot = num.find('.');
    u64 whole = 0;
    if (!number(num.substr(0, dot), &whole)) return false;
    *fs = whole * u->second;
    u64 place = u->second / 10;
    if (dot != std::string_view::npos)
        for (const char c : num.substr(dot + 1)) {
            if (c == '.') return false;
            *fs += static_cast<u64>(c - '0') * place, place /= 10;
        }
    return true;
}

}  // namespace

const std::vector<SimStopper>& sim_stoppers() {
    // (Questa, Xcelium and VCS keep a signal to be read by VPI only if told to.)
    static const std::vector<SimStopper> all = {
        {"icarus", SimWay::kVpi, "__ICARUS__=1", {}, {}},
        {"verilator", SimWay::kDpi, "VERILATOR=1 verilator=1 VERILATOR_TIMING=1", "-Wno-lint --vpi --public-flat-rw --trace -Wno-TIMESCALEMOD -j 0 -CFLAGS -DBLIT_SIM_VERILATOR", {}},
        {"questa", SimWay::kDpi, "MODEL_TECH=1 QUESTA=1", {}, {}},
        {"xcelium", SimWay::kDpi, "XCELIUM=1 INCA=1", "-access +r", {}},
        {"vcs", SimWay::kDpi, "VCS=1", "-debug_access+r +vpi", {}},
        {"ghdl", SimWay::kGhdl, {}, {}, {}},
        {"xsim", SimWay::kVivado, "XILINX_SIMULATOR=1", {}, {}},
        {"nvc", SimWay::kNone, {}, {}, "nvc has no way to stop at a line of the sources"},
    };
    return all;
}

const SimStopper* sim_stopper(const SimConfig& c, std::string* why) {
    auto others = [&](bool vhdl) {
        std::string s;
        for (const SimStopper& t : sim_stoppers())
            if (t.way != SimWay::kNone && (t.tool == "ghdl") == vhdl) s += (s.empty() ? "" : ", ") + std::string(sim_tool_name(t.tool));
        return s;
    };
    const auto it = std::ranges::find(sim_stoppers(), c.tool, &SimStopper::tool);
    if (it == sim_stoppers().end()) return *why = c.name + " names no simulator that blit knows how to stop at a line. These can: " + others(false) + ", and " + others(true) + " for VHDL", nullptr;
    if (it->way == SimWay::kNone) return *why = std::string(it->why) + ": breakpoints and steps need another simulator (" + others(true) + " for VHDL)", nullptr;
    if (!c.command.empty()) return *why = c.name + " runs a command of the project's own, which blit cannot build to stop at a line: give the configuration its simulator, sources and top instead", nullptr;
    return &*it;
}

// ---- time

std::string sim_time_text(u64 time, int precision) {
    if (!time) return "0 ns";
    static constexpr std::pair<int, const char*> kUnits[] = {{0, " s"}, {-3, " ms"}, {-6, " us"}, {-9, " ns"}, {-12, " ps"}, {-15, " fs"}};
    std::string digits = std::to_string(time);
    const int top = precision + static_cast<int>(digits.size()) - 1;  // (its first digit's power of ten)
    for (const auto& [power, unit] : kUnits) {
        if (top < power && power != -15) continue;
        if (precision >= power) return digits + std::string(static_cast<size_t>(precision - power), '0') + unit;
        const size_t after = static_cast<size_t>(power - precision);
        if (digits.size() <= after) digits.insert(0, after + 1 - digits.size(), '0');
        std::string rest = digits.substr(digits.size() - after);
        while (rest.ends_with('0')) rest.pop_back();
        return digits.substr(0, digits.size() - after) + (rest.empty() ? "" : "." + rest) + unit;
    }
    return digits;
}

u64 sim_time_ps(u64 time, int precision) {
    for (; precision > -12; --precision) time *= 10;
    for (; precision < -12; ++precision) time /= 10;
    return time;
}

// ---- steps

const ProbeOwner::Edge* sim_clock(const ProbeOwner& o) {
    for (const ProbeOwner::Edge& e : o.edges) {
        std::string n = e.signal;
        for (char& c : n) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
        if (n.find("rst") == std::string::npos && n.find("reset") == std::string::npos && n.find("clear") == std::string::npos && n.find("clr") == std::string::npos) return &e;
    }
    return o.edges.empty() ? nullptr : &o.edges.front();
}

SimStep sim_step(const ProbeDesign& d, SimGo go, const SimStop& from) {
    SimStep s;
    s.go = go, s.from = from;
    auto all_of = [&](u32 owner) {
        for (u32 i = 0; i < d.sites.size(); ++i)
            if (d.sites[i].owner == owner) s.sites.push_back(i);
    };
    const u32 owner = d.sites[from.at.site].owner;
    switch (go) {
        case SimGo::kContinue: break;
        case SimGo::kIn: s.every = true; break;
        case SimGo::kNext:
            all_of(owner);
            for (const SimPlace& p : from.from)
                if (d.sites[p.site].owner != owner) all_of(d.sites[p.site].owner);
            break;
        case SimGo::kOut:
            if (from.from.empty()) s.every = true;
            for (const SimPlace& p : from.from)
                if (d.sites[p.site].owner != owner) all_of(d.sites[p.site].owner);
            break;
        case SimGo::kClock: {
            const SimPlace& p = from.process();
            if (const ProbeOwner& o = d.owners[d.sites[p.site].owner]; o.clocked != ~0u) {
                s.sites = {o.clocked}, s.scope = p.scope;
                break;
            }
            for (std::string_view scope = p.scope;; scope = outer(scope)) {
                const ProbeModule* m = scope.empty() ? nullptr : d.of(scope, {});
                for (const ProbeOwner& o : d.owners)
                    if (o.clocked != ~0u && !o.sub() && (scope.empty() || (m && o.module == m->name))) s.sites.push_back(o.clocked);
                if (!s.sites.empty()) s.scope = scope;
                if (!s.sites.empty() || scope.empty()) break;
            }
            if (s.sites.empty()) s.why = "no process of the design waits for a clock's edge";
            break;
        }
    }
    return s;
}

bool sim_arrived(const ProbeDesign& d, const SimStep& s, const SimStop& now, const std::function<int(const std::string&, const std::string&)>& level) {
    const u32 owner = d.sites[now.at.site].owner, was = d.sites[s.from.at.site].owner;
    switch (s.go) {
        case SimGo::kContinue: return false;
        case SimGo::kIn: return true;
        case SimGo::kNext:
            if (owner == was && now.at.scope == s.from.at.scope && now.from.size() <= s.from.from.size()) return true;
            [[fallthrough]];
        case SimGo::kOut:
            if (s.from.from.empty()) return s.go == SimGo::kOut && (owner != was || now.at.scope != s.from.at.scope) && !d.owners[owner].sub();
            return now.from.size() < s.from.from.size() &&
                   std::ranges::any_of(s.from.from, [&](const SimPlace& p) { return d.sites[p.site].owner == owner && p.scope == now.at.scope; });
        case SimGo::kClock: {
            if (now.time <= s.from.time || d.owners[owner].clocked != now.at.site || !same_or_inside(now.at.scope, s.scope)) return false;
            const ProbeOwner::Edge* e = sim_clock(d.owners[owner]);
            if (!e || d.owners[owner].edges.size() < 2) return true;
            const int is = level(now.at.scope, e->signal);
            return is < 0 || (is == 1) == e->rising;
        }
    }
    return false;
}

// ---- values

bool sim_signed_type(std::string_view t) {
    return t == "int" || t == "integer" || t == "byte" || t == "shortint" || t == "longint" || t == "vpiIntegerVar" || t == "vpiIntVar" || t == "vpiByteVar" || t == "vpiShortIntVar" || t == "vpiLongIntVar";
}

bool sim_value_number(std::string_view v, u64* out) {
    if (!v.starts_with('b')) return false;
    v.remove_prefix(1);
    while (v.size() > 64 && v.front() == '0') v.remove_prefix(1);
    if (v.empty() || v.size() > 64) return false;
    u64 n = 0;
    for (const char c : v) {
        if (c != '0' && c != '1') return false;
        n = n << 1 | static_cast<u64>(c - '0');
    }
    return *out = n, true;
}

std::string sim_value_text(std::string_view v, bool is_signed, std::string_view named) {
    if (v.empty()) return {};
    const char kind = v.front();
    const std::string_view text = v.substr(1);
    if (kind == 's') return "\"" + std::string(text) + "\"";
    if (kind != 'b') return std::string(text);
    if (text.size() == 1 && named.empty()) return std::string(text);
    const size_t size = text.size();
    u64 n = 0;
    const bool known = sim_value_number(v, &n);
    if (known && !named.empty()) return std::string(named) + " (" + std::to_string(n) + ")";
    if (known && is_signed) {
        if (size < 64 && text.front() == '1') n |= ~0ull << size;
        return std::to_string(static_cast<i64>(n));
    }
    const std::string width = std::to_string(size) + "'";
    if (std::ranges::all_of(text, [&](char c) { return c == text.front(); }) && (text.front() == 'x' || text.front() == 'z')) return width + "b" + text.front();
    const bool unknown = text.find_first_not_of("01") != std::string_view::npos;
    if (size <= 4 || (unknown && size <= 32)) return width + "b" + std::string(text) + (known && size > 1 ? " (" + std::to_string(n) + ")" : "");
    std::string hex;
    for (size_t i = 0, len = size % 4 ? size % 4 : 4; i < size; i += len, len = 4) {
        const std::string_view four = text.substr(i, len);
        u32 h = 0;
        char odd = 0;  // (x or z in it: X or Z where not all four are)
        for (const char c : four) {
            if (c == '0' || c == '1') h = h << 1 | static_cast<u32>(c - '0');
            else odd = std::ranges::all_of(four, [&](char o) { return o == c; }) ? c : static_cast<char>(c - 32);
        }
        hex += odd ? odd : "0123456789abcdef"[h & 15];
    }
    return width + "h" + hex + (known ? " (" + std::to_string(n) + ")" : "");
}

// ---- blit_simdbg.c

bool simdbg_object(std::string_view line, SimObject* out) {
    const std::vector<std::string_view> f = split(line, '\t');
    if (f.size() < 7 || f[0].size() != 1) return false;
    switch (f[0][0]) {
        case 'S': out->kind = SimObject::Kind::kSignal; break;
        case 'P': out->kind = SimObject::Kind::kParameter; break;
        case 'M': out->kind = SimObject::Kind::kArray; break;
        case 'I': out->kind = SimObject::Kind::kInstance; break;
        case 'G': out->kind = SimObject::Kind::kBlock; break;
        default: return false;
    }
    out->name = field(f[1]), out->type = std::string(f[2]), out->value = field(f[6]);
    out->size = out->left = out->right = 0;
    (void)(number(f[3], &out->size) && number(f[4], &out->left) && number(f[5], &out->right));  // (an instance has none)
    return true;
}

bool simdbg_stop(std::string_view line, SimStop* stop) {
    const std::vector<std::string_view> f = split(line, '\t');
    if (f.size() < 3) return false;
    if (f[0] == "local") {
        stop->locals.push_back({field(f[1]), field(f[2])});
    } else if (f[0] == "time") {
        if (!number(f[1], &stop->time) || !number(f[2], &stop->precision)) stop->time = 0;
    } else if (f[0] == "from" || f[0] == "stop") {
        SimPlace p{0, field(f[2])};
        if (!number(f[1], &p.site)) return false;
        if (f[0] == "stop") return stop->at = std::move(p), true;
        stop->from.push_back(std::move(p));
    }
    return false;
}

std::string simdbg_sites(const ProbeDesign& d) {
    size_t calls = 0;
    for (const ProbeSite& s : d.sites) calls += s.calls.size();
    std::string out = std::to_string(d.owners.size()) + " " + std::to_string(d.sites.size()) + " " + std::to_string(calls) + "\n";
    for (const ProbeOwner& o : d.owners) out += (o.sub() ? "1 " : "0 ") + std::to_string(o.first) + "\n";
    for (const ProbeSite& s : d.sites) {
        out += std::to_string(s.owner) + " " + std::to_string(s.calls.size());
        for (const u32 c : s.calls) out += " " + std::to_string(c);
        out += "\n";
    }
    return out;
}

// ---- GHDL

std::string ghdl_path(std::string_view path) {
    if (path.starts_with('/')) path.remove_prefix(1);
    std::string out(path);
    std::ranges::replace(out, '/', '.');
    return out;
}

bool ghdl_prompt(std::string* said) {
    for (const std::string_view p : {"debug> ", "init> "})
        if (said->ends_with(p)) return said->resize(said->size() - p.size()), true;
    return false;
}

bool ghdl_stopped(std::string_view said, std::string* output, std::string* file, u32* line, u32* col) {
    constexpr std::string_view kAt = "stopped at: ";
    size_t at = said.rfind(kAt);
    while (at != std::string_view::npos && at && said[at - 1] != '\n') at = said.rfind(kAt, at - 1);
    if (at == std::string_view::npos) return *output = said, false;
    std::string_view w = said.substr(at + kAt.size());
    w = trim(w.substr(0, w.find('\n')));  // "FILE:LINE:COL:"
    if (w.ends_with(':')) w.remove_suffix(1);
    const size_t c = w.rfind(':'), l = c == std::string_view::npos || !c ? std::string_view::npos : w.rfind(':', c - 1);
    if (l == std::string_view::npos || !number(w.substr(l + 1, c - l - 1), line) || !number(w.substr(c + 1), col)) return *output = said, false;
    *file = w.substr(0, l);
    *output = said.substr(0, at);
    return true;
}

std::vector<GhdlSignal> ghdl_signals(std::string_view said) {  // "8: /tb/dut/en [in] = '0'"
    std::vector<GhdlSignal> out;
    for (const std::string_view l : split(said, '\n')) {
        GhdlSignal s;
        const size_t colon = l.find(": /"), way = l.find(" ["), is = l.find("] = ");
        if (colon == std::string_view::npos || way == std::string_view::npos || is == std::string_view::npos || !number(l.substr(0, colon), &s.index)) continue;
        const std::string path = ghdl_path(l.substr(colon + 2, way - colon - 2));
        s.scope = outer(path), s.name = path.substr(s.scope.empty() ? 0 : s.scope.size() + 1);
        s.way = l.substr(way + 2, is - way - 2), s.value = trim(l.substr(is + 4));
        out.push_back(std::move(s));
    }
    return out;
}

std::vector<GhdlProcess> ghdl_processes(std::string_view said) {  // "2: /tb/dut/P0  (cnt.vhd:12:3)"
    std::vector<GhdlProcess> out;
    for (const std::string_view l : split(said, '\n')) {
        GhdlProcess p;
        u32 n = 0;
        const size_t colon = l.find(": /"), open = l.find("  ("), shut = l.rfind(')');
        if (colon == std::string_view::npos || open == std::string_view::npos || shut == std::string_view::npos || shut < open || !number(l.substr(0, colon), &n)) continue;
        const std::string_view at = l.substr(open + 3, shut - open - 3);
        const size_t c = at.rfind(':'), ln = c == std::string_view::npos || !c ? std::string_view::npos : at.rfind(':', c - 1);
        if (ln == std::string_view::npos || !number(at.substr(ln + 1, c - ln - 1), &p.line) || !number(at.substr(c + 1), &p.col)) continue;
        p.path = ghdl_path(l.substr(colon + 2, open - colon - 2)), p.file = at.substr(0, ln);
        out.push_back(std::move(p));
    }
    return out;
}

bool ghdl_time(std::string_view said, u64* fs) {
    const size_t at = said.find("now: ");
    return at != std::string_view::npos && time_fs(said.substr(at + 5, said.find('\n', at) - at - 5), fs);
}

bool ghdl_value(std::string_view said, std::string* value, std::string* why) {
    // (An error's: "*debug*2*:1:1:error: no declaration for "x"", the expression, a mark under it.)
    if (const size_t e = said.find("error: "); e != std::string_view::npos && said.starts_with("*debug*")) {
        *why = trim(said.substr(e + 7, said.find('\n', e) - e - 7));
        return false;
    }
    const size_t nl = said.find('\n');  // (the expression, as it read it)
    *value = nl == std::string_view::npos ? std::string() : std::string(trim(said.substr(nl + 1)));
    if (value->empty()) *why = "GHDL gave no value";
    return !value->empty();
}

std::vector<SimLocal> ghdl_locals(std::string_view said) {  // "variable "n": discrete = 3"
    std::vector<SimLocal> out;
    for (const std::string_view l : split(said, '\n')) {
        const size_t a = l.find('"'), b = a == std::string_view::npos ? a : l.find("\": ", a + 1);
        if (b == std::string_view::npos || trim(l.substr(0, a)).empty()) continue;
        out.push_back({std::string(l.substr(a + 1, b - a - 1)), std::string(trim(l.substr(b + 3, l.find(" = ", b) - b - 3)))});
    }
    return out;
}

// ---- Vivado's simulator

bool xsim_stopped(std::string_view said, std::string* file, u32* line) {  // Stopped at time : 15 ns : File "/d/cnt.sv" Line 12
    const size_t at = said.rfind("Stopped at time");
    if (at == std::string_view::npos) return false;
    const std::string_view l = said.substr(at, said.find('\n', at) - at);
    const size_t f = l.find("File \""), e = l.rfind("\" Line ");
    if (f == std::string_view::npos || e == std::string_view::npos || e < f + 6) return false;
    *file = l.substr(f + 6, e - f - 6);
    return number(trim(l.substr(e + 7)), line);
}

bool xsim_time(std::string_view said, u64* ps) {
    u64 fs = 0;
    if (!time_fs(said, &fs)) return false;
    return *ps = fs / 1000, true;
}

bool xsim_process(std::string_view scope) {  // Always19_1: a word, its line, its number
    size_t i = 0;
    while (i < scope.size() && ((scope[i] >= 'a' && scope[i] <= 'z') || (scope[i] >= 'A' && scope[i] <= 'Z'))) ++i;
    if (!i || scope[0] < 'A' || scope[0] > 'Z') return false;
    const size_t bar = scope.find('_', i);
    const auto digits = [](std::string_view s) { return !s.empty() && s.find_first_not_of("0123456789") == std::string_view::npos; };
    return bar != std::string_view::npos && digits(scope.substr(i, bar - i)) && digits(scope.substr(bar + 1));
}

std::string xsim_value(std::string_view said) {
    std::string v(trim(said));
    for (char& c : v) c = c == 'X' ? 'x' : c == 'Z' ? 'z' : c;
    return v.empty() ? v : (v.find_first_not_of("01xz") == std::string::npos ? "b" : "t") + v;
}

}  // namespace blit
