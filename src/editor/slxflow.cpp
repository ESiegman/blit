#include "slxflow.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <map>
#include <set>

#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kNone = ~size_t{0};

// A type of block: whether its first input reaches its output in the same
// step (its other ports, a reset or an initial value, do), and the sample
// time it has when the file says none.
struct Known {
    enum Pass : u8 {
        kYes,
        kNever,    // a delay, a state
        kLength,   // unless its delay is 0 long
        kEuler,    // unless it integrates by another method than forward Euler
        kProper,   // unless its numerator is as long as its denominator
        kZeros,    // unless it has as many zeros as poles
        kMatrixD,  // unless its D is not 0
        kSaid,     // as its DirectFeedthrough says
        kAsk,      // the file does not say
    } pass = kYes;
    const char* time = "-1";
};

const Known& known(const std::string& type) {
    static const std::map<std::string, Known> k = {
        {"UnitDelay", {Known::kNever, "-1"}},
        {"Memory", {Known::kNever, "-1"}},
        {"Delay", {Known::kLength, "-1"}},
        {"DiscreteIntegrator", {Known::kEuler, "-1"}},
        {"DiscreteTransferFcn", {Known::kProper, "-1"}},
        {"DiscreteZeroPole", {Known::kZeros, "-1"}},
        {"DiscreteStateSpace", {Known::kMatrixD, "-1"}},
        {"Integrator", {Known::kNever, "0"}},
        {"SecondOrderIntegrator", {Known::kNever, "0"}},
        {"TransferFcn", {Known::kProper, "0"}},
        {"ZeroPole", {Known::kZeros, "0"}},
        {"StateSpace", {Known::kMatrixD, "0"}},
        {"TransportDelay", {Known::kSaid, "0"}},
        {"VariableTransportDelay", {Known::kSaid, "0"}},
        {"VariableTimeDelay", {Known::kSaid, "0"}},
        {"Derivative", {Known::kYes, "0"}},
        {"Clock", {Known::kYes, "0"}},
        {"Sin", {Known::kYes, "0"}},
        {"Step", {Known::kYes, "0"}},
        {"SignalGenerator", {Known::kYes, "0"}},
        {"FromWorkspace", {Known::kYes, "0"}},
        {"FromFile", {Known::kYes, "0"}},
        {"DigitalClock", {Known::kYes, "1"}},
        {"ZeroOrderHold", {Known::kYes, "1"}},
        {"RandomNumber", {Known::kYes, "0.1"}},
        {"UniformRandomNumber", {Known::kYes, "0.1"}},
        {"Constant", {Known::kYes, "inf"}},
        {"Ground", {Known::kYes, "inf"}},
        {"RateTransition", {Known::kAsk, "-1"}},
        {"ModelReference", {Known::kAsk, "-1"}},
        {"Reference", {Known::kAsk, "-1"}},
        {"S-Function", {Known::kAsk, "-1"}},
        {"M-S-Function", {Known::kAsk, "-1"}},
    };
    static const Known plain;
    const auto it = k.find(type);
    return it == k.end() ? plain : it->second;
}

// A number, or one over another ("1/100").
bool number(std::string_view s, double* out) {
    s = str_trim(s);
    if (s.empty()) return false;
    const std::string t(s);
    char* end = nullptr;
    const double a = std::strtod(t.c_str(), &end);
    if (end == t.c_str()) return false;
    std::string_view rest = str_trim(std::string_view(end));
    if (rest.empty()) return *out = a, true;
    double b = 0;
    if (rest[0] != '/' || rest.find('/', 1) != std::string_view::npos || !number(rest.substr(1), &b) || b == 0) return false;
    return *out = a / b, true;
}

// The elements of "[1 2, 3]" (or of a lone "1"); none of an expression
// whose elements cannot be told.
std::vector<std::string> elements(std::string_view s) {
    s = str_trim(s);
    std::vector<std::string> out;
    if (s.empty()) return out;
    if (s.front() != '[') {
        double v = 0;
        if (number(s, &v)) out.emplace_back(s);
        return out;
    }
    if (s.back() != ']' || s.find_first_of("(';:", 1) != std::string_view::npos) return out;
    std::string word;
    for (const char c : s.substr(1, s.size() - 2)) {
        if (c == ' ' || c == ',' || c == '\t' || c == '\n') {
            if (!word.empty()) out.push_back(std::move(word)), word.clear();
        } else {
            word += c;
        }
    }
    if (!word.empty()) out.push_back(std::move(word));
    return out;
}

SlxEdge::Pass pass_of(const SlxModel& m, const SlxBlock& b, bool first) {
    const Known& k = known(b.type);
    if (k.pass == Known::kYes || (!first && k.pass != Known::kAsk)) return SlxEdge::kYes;
    // (A list the file has only as a variable: not told.)
    auto fewer = [&](const char* top, const char* top_default, const char* bottom, const char* bottom_default) {
        std::string t = slx_param(m, b, top), d = slx_param(m, b, bottom);
        if (t.empty()) t = top_default;
        if (d.empty()) d = bottom_default;
        const bool none = str_trim(t) == "[]";
        const size_t nt = elements(t).size(), nd = elements(d).size();
        if ((!nt && !none) || !nd) return SlxEdge::kMaybe;
        return nt < nd ? SlxEdge::kNo : SlxEdge::kYes;
    };
    switch (k.pass) {
        case Known::kNever: return SlxEdge::kNo;
        case Known::kLength: return str_trim(slx_param(m, b, "DelayLength")) == "0" ? SlxEdge::kYes : SlxEdge::kNo;
        case Known::kEuler: {
            const std::string how = slx_param(m, b, "IntegratorMethod");
            return how.empty() || how.find("Forward Euler") != std::string::npos ? SlxEdge::kNo : SlxEdge::kYes;
        }
        case Known::kProper: return fewer("Numerator", "[1]", "Denominator", b.type == "TransferFcn" ? "[1 1]" : "[1 0.5]");
        case Known::kZeros: return fewer("Zeros", "[1]", "Poles", "[0 -1]");
        case Known::kMatrixD: {
            const std::string d = slx_param(m, b, "D");
            const std::vector<std::string> all = elements(d);
            if (all.empty()) return d.empty() ? SlxEdge::kYes : SlxEdge::kMaybe;
            double v = 0;
            return std::ranges::all_of(all, [&](const std::string& e) { return number(e, &v) && v == 0; }) ? SlxEdge::kNo : SlxEdge::kYes;
        }
        case Known::kSaid: return slx_param(m, b, "DirectFeedthrough") == "on" ? SlxEdge::kYes : SlxEdge::kNo;
        default: return SlxEdge::kMaybe;
    }
}

// A subsystem whose insides are the code of a MATLAB Function or a chart:
// one block, as Simulink shows it.
bool coded(const SlxModel& m, const SlxBlock& b) {
    const std::string kind = slx_param(m, b, "SFBlockType");
    return !kind.empty() && kind != "NONE";
}

// Rings: Tarjan's strongly connected parts, with a stack of its own.
std::vector<std::vector<size_t>> rings(size_t n, const std::vector<std::vector<size_t>>& out) {
    std::vector<std::vector<size_t>> found;
    std::vector<size_t> number(n, 0), low(n, 0), stack;
    std::vector<char> on(n, 0);
    size_t next = 1;
    struct Frame {
        size_t node, edge;
    };
    for (size_t s = 0; s < n; ++s) {
        if (number[s]) continue;
        std::vector<Frame> frames = {{s, 0}};
        while (!frames.empty()) {
            Frame& f = frames.back();
            const size_t v = f.node;
            if (f.edge == 0) number[v] = low[v] = next++, stack.push_back(v), on[v] = 1;
            if (f.edge < out[v].size()) {
                const size_t w = out[v][f.edge++];
                if (!number[w]) frames.push_back({w, 0});
                else if (on[w]) low[v] = std::min(low[v], number[w]);
                continue;
            }
            frames.pop_back();
            if (!frames.empty()) low[frames.back().node] = std::min(low[frames.back().node], low[v]);
            if (low[v] != number[v]) continue;
            std::vector<size_t> part;
            for (size_t w = kNone; w != v;) w = stack.back(), stack.pop_back(), on[w] = 0, part.push_back(w);
            if (part.size() > 1 || std::ranges::count(out[v], v)) std::ranges::sort(part), found.push_back(std::move(part));
        }
    }
    return found;
}

// The shortest way from a block back to itself along `out`, within `in`.
std::vector<size_t> shortest(size_t from, const std::vector<std::vector<size_t>>& out, const std::vector<int>& part, int in) {
    std::map<size_t, size_t> before;
    std::deque<size_t> todo = {from};
    while (!todo.empty()) {
        const size_t v = todo.front();
        todo.pop_front();
        for (const size_t w : out[v]) {
            if (part[w] != in) continue;
            if (w == from) {
                std::vector<size_t> way = {v};
                while (way.back() != from) way.push_back(before[way.back()]);
                std::ranges::reverse(way);
                return way;
            }
            if (before.emplace(w, v).second) todo.push_back(w);
        }
    }
    return {from};
}

SlxRate joined(const SlxRate& a, const SlxRate& b) {
    using K = SlxRate;
    if (a == b || b.kind == K::kConstant || b.kind == K::kUnknown) return a;
    if (a.kind == K::kConstant || a.kind == K::kUnknown) return b;
    if (a.kind == K::kContinuous || b.kind == K::kContinuous) return {K::kContinuous, 0, 0, {}};
    if (a.kind != K::kDiscrete || b.kind != K::kDiscrete) return a.kind == K::kTriggered ? a : b;
    SlxRate r;
    r.kind = K::kDiscrete;
    if (!a.said.empty() || !b.said.empty()) {
        const std::string x = slx_rate_text(a), y = slx_rate_text(b);
        r.said = "the faster of " + std::min(x, y) + " and " + std::max(x, y);
        if (a.said.starts_with("the faster of ") && a.said.find(y) != std::string::npos) r = a;
        if (b.said.starts_with("the faster of ") && b.said.find(x) != std::string::npos) r = b;
        return r;
    }
    // (The step both are a whole number of: the faster one, where it divides the other.)
    double x = std::max(a.period, b.period), y = std::min(a.period, b.period);
    const double least = y * 1e-6;
    while (y > least) {
        double rest = std::fmod(x, y);
        if (y - rest < least) rest = 0;
        x = std::exchange(y, rest);
    }
    r.period = x;
    if (std::abs(x - a.period) < least) r = a;
    else if (std::abs(x - b.period) < least) r = b;
    return r;
}

}  // namespace

std::string slx_param(const SlxModel& m, const SlxBlock& b, const std::string& name) {
    for (const auto& [k, v] : b.params)
        if (k == name) return v;
    if (const auto t = m.defaults.find(b.type); t != m.defaults.end())
        if (const auto p = t->second.find(name); p != t->second.end()) return p->second;
    return {};
}

std::string slx_one_line(const std::string& name) {
    std::string out;
    for (const char c : name) {
        const bool space = c == ' ' || c == '\n' || c == '\r' || c == '\t';
        if (!space) out += c;
        else if (!out.empty() && out.back() != ' ') out += ' ';
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

std::string slx_path(const SlxModel& m, const SlxAt& at) {
    const SlxSystem& s = m.systems[at.system];
    return slx_one_line(s.path) + "/" + slx_one_line(s.blocks[at.block].name);
}

bool slx_rate_read(const std::string& text, SlxRate* out) {
    *out = {};
    const std::string t(str_trim(text));
    if (t.empty()) return false;
    const std::vector<std::string> parts = elements(t);
    double period = 0, offset = 0;
    if (parts.empty() || parts.size() > 2 || !number(parts[0], &period) || (parts.size() > 1 && !number(parts[1], &offset))) {
        out->kind = SlxRate::kDiscrete, out->said = slx_one_line(t);
        return true;
    }
    if (period < 0) return false;
    if (std::isinf(period)) out->kind = SlxRate::kConstant;
    else if (period == 0) out->kind = SlxRate::kContinuous;  // (an offset of 1: held in a minor step)
    else out->kind = SlxRate::kDiscrete, out->period = period, out->offset = offset;
    return true;
}

std::string slx_rate_text(const SlxRate& r) {
    auto seconds = [](double v) {
        char b[40];
        std::snprintf(b, sizeof b, "%.6g s", v);
        return std::string(b);
    };
    switch (r.kind) {
        case SlxRate::kContinuous: return "continuous";
        case SlxRate::kConstant: return "constant";
        case SlxRate::kTriggered: return "triggered";
        case SlxRate::kSeveral: return "several sample times";
        case SlxRate::kDiscrete: return !r.said.empty() ? r.said : seconds(r.period) + (r.offset != 0 ? ", from " + seconds(r.offset) : std::string());
        default: return "inherited";
    }
}

bool SlxFlow::looped(const SlxModel& m, size_t system, const SlxLine& line) const {
    // (The line's own two blocks, or what a subsystem it ends at has inside: on one loop.)
    const SlxSystem& s = m.systems[system];
    auto block = [&](const std::string& end) {
        const std::string sid = end.substr(0, end.find('#'));
        for (size_t b = 0; b < s.blocks.size(); ++b)
            if (s.blocks[b].sid == sid) return b;
        return kNone;
    };
    const size_t a = block(line.src), b = block(line.dst);
    if (a == kNone || b == kNone) return false;
    auto end_of = [&](size_t k, const std::string& end, const char* port_type) {
        const SlxBlock& at_end = s.blocks[k];
        const size_t colon = end.find(':');
        for (size_t in = 0; in < m.systems.size() && !at_end.system.empty(); ++in) {
            if (m.systems[in].id != at_end.system || coded(m, at_end)) continue;
            for (size_t p = 0; p < m.systems[in].blocks.size(); ++p) {
                const SlxBlock& port = m.systems[in].blocks[p];
                const std::string n = slx_param(m, port, "Port");
                if (port.type == port_type && (n.empty() ? "1" : n) == (colon == std::string::npos ? "1" : end.substr(colon + 1))) return at[in][p];
            }
        }
        return at[system][k];
    };
    const size_t from = end_of(a, line.src, "Outport"), to = end_of(b, line.dst, "Inport");
    if (loop_of[from] < 0 || loop_of[from] != loop_of[to]) return false;
    return std::ranges::any_of(edges, [&](const SlxEdge& e) { return e.from == from && e.to == to && e.pass != SlxEdge::kNo; });
}

std::vector<SlxRate> SlxFlow::kinds() const {
    std::vector<SlxRate> out;
    for (const SlxRate& r : rates)
        if (r.kind != SlxRate::kUnknown && r.kind != SlxRate::kSeveral && !std::ranges::count(out, r)) out.push_back(r);
    auto rank = [](const SlxRate& r) {
        const int k = r.kind == SlxRate::kContinuous ? 0 : r.kind == SlxRate::kDiscrete ? (r.said.empty() ? 1 : 2) : r.kind == SlxRate::kTriggered ? 3 : 4;
        return std::tuple(k, r.period, r.offset, r.said);
    };
    std::ranges::sort(out, {}, rank);
    return out;
}

SlxFlow slx_flow(const SlxModel& m) {
    SlxFlow f;
    std::map<std::string, size_t> system_at;
    for (size_t s = 0; s < m.systems.size(); ++s) {
        system_at[m.systems[s].id] = s;
        f.at.emplace_back();
        for (size_t b = 0; b < m.systems[s].blocks.size(); ++b) f.at.back().push_back(f.blocks.size()), f.blocks.push_back({s, b});
    }
    const size_t n = f.blocks.size();
    auto block = [&](size_t k) -> const SlxBlock& { return m.systems[f.blocks[k].system].blocks[f.blocks[k].block]; };
    auto inside = [&](const SlxBlock& b) {
        const auto it = b.system.empty() || coded(m, b) ? system_at.end() : system_at.find(b.system);
        return it == system_at.end() ? kNone : it->second;
    };
    // A system's ports: "Inport1", "Outport2".
    std::vector<std::map<std::string, size_t>> ports(m.systems.size());
    for (size_t k = 0; k < n; ++k) {
        const SlxBlock& b = block(k);
        if (b.type != "Inport" && b.type != "Outport") continue;
        const std::string p = slx_param(m, b, "Port");
        ports[f.blocks[k].system].emplace(b.type + (p.empty() ? "1" : p), k);
    }
    auto outports = [&](size_t s) {
        std::vector<size_t> out;
        for (const auto& [name, k] : ports[s])
            if (name.starts_with("Outport")) out.push_back(k);
        return out;
    };

    // The lines, a subsystem's gone into.
    for (size_t s = 0; s < m.systems.size(); ++s) {
        std::map<std::string, size_t> by_sid;
        for (size_t b = 0; b < m.systems[s].blocks.size(); ++b) by_sid[m.systems[s].blocks[b].sid] = f.at[s][b];
        for (const SlxLine& l : m.systems[s].lines) {
            const auto a = by_sid.find(l.src.substr(0, l.src.find('#'))), z = by_sid.find(l.dst.substr(0, l.dst.find('#')));
            if (a == by_sid.end() || z == by_sid.end()) continue;
            size_t from = a->second;
            const size_t ca = l.src.find(':'), cz = l.dst.find(':');
            if (const size_t in = inside(block(from)); in != kNone) {
                const auto p = ports[in].find("Outport" + (ca == std::string::npos ? "1" : l.src.substr(ca + 1)));
                if (p == ports[in].end()) continue;
                from = p->second;
            }
            const size_t to = z->second;
            const bool plain = l.dst.find("#in") != std::string::npos;
            const std::string port = cz == std::string::npos ? "1" : l.dst.substr(cz + 1);
            if (const size_t in = inside(block(to)); in != kNone) {
                if (const auto p = ports[in].find("Inport" + port); plain && p != ports[in].end()) f.edges.push_back({from, p->second, SlxEdge::kYes, false});
                else if (!plain)  // (its enable or trigger: all it gives waits for it)
                    for (const size_t o : outports(in)) f.edges.push_back({from, o, SlxEdge::kYes, false});
                continue;
            }
            f.edges.push_back({from, to, pass_of(m, block(to), plain && port == "1"), false});
        }
    }
    // A Goto to the Froms of its tag: those of its own system, or (a tag seen elsewhere) all others'.
    for (size_t g = 0; g < n; ++g) {
        if (block(g).type != "Goto") continue;
        const std::string tag = slx_param(m, block(g), "GotoTag"), seen = slx_param(m, block(g), "TagVisibility");
        const bool local = seen.empty() || seen == "local";
        for (size_t k = 0; k < n; ++k)
            if (block(k).type == "From" && slx_param(m, block(k), "GotoTag") == tag && (!local || f.blocks[k].system == f.blocks[g].system)) f.edges.push_back({g, k, SlxEdge::kYes, false});
    }

    auto pass_graph = [&](bool atomic, bool maybe) {
        std::vector<std::vector<size_t>> out(n);
        for (const SlxEdge& e : f.edges)
            if (e.pass != SlxEdge::kNo && (atomic || !e.atomic) && (maybe || e.pass == SlxEdge::kYes)) out[e.from].push_back(e.to);
        return out;
    };
    // An atomic subsystem works all its outputs out at once: an input that
    // reaches one of them in the same step holds them all up. (The innermost
    // first: the systems are in the order they were reached.)
    for (size_t k = n; k-- > 0;) {
        const SlxBlock& b = block(k);
        const size_t in = inside(b);
        if (in == kNone) continue;
        const std::vector<SlxBlock>& blocks = m.systems[in].blocks;
        const bool controlled = std::ranges::any_of(blocks, [](const SlxBlock& x) { return x.type == "EnablePort" || x.type == "TriggerPort" || x.type == "ActionPort" || x.type == "ResetPort"; });
        if (slx_param(m, b, "TreatAsAtomicUnit") != "on" && !controlled) continue;
        const std::vector<std::vector<size_t>> out = pass_graph(true, true);
        const std::vector<size_t> outs = outports(in);
        for (const auto& [name, i] : ports[in]) {
            if (!name.starts_with("Inport")) continue;
            // (Within the subsystem: a way out of it and back is another loop's.)
            std::set<size_t> seen = {i};
            std::vector<size_t> todo = {i};
            while (!todo.empty()) {
                const size_t v = todo.back();
                todo.pop_back();
                if (v != i && f.blocks[v].system == in && block(v).type == "Outport") continue;
                for (const size_t w : out[v])
                    if (seen.insert(w).second) todo.push_back(w);
            }
            if (!std::ranges::any_of(outs, [&](size_t o) { return seen.contains(o); })) continue;
            for (const size_t o : outs)
                if (!seen.contains(o)) f.edges.push_back({i, o, SlxEdge::kYes, true});
        }
    }

    // The loops: what is one with every edge, then why.
    f.loop_of.assign(n, -1);
    const std::vector<std::vector<size_t>> all = pass_graph(true, true);
    auto parts_of = [&](const std::vector<std::vector<size_t>>& g) {
        std::vector<int> part(n, -1);
        int k = 0;
        for (const std::vector<size_t>& r : rings(n, g)) {
            for (const size_t b : r) part[b] = k;
            ++k;
        }
        return part;
    };
    const std::vector<std::vector<size_t>> sure = pass_graph(true, false), lines = pass_graph(false, true);
    const std::vector<int> in_sure = parts_of(sure), in_lines = parts_of(lines);
    for (std::vector<size_t>& r : rings(n, all)) {
        SlxLoop l;
        const int k = static_cast<int>(f.loops.size());
        for (const size_t b : r) f.loop_of[b] = k;
        auto first_in = [&](const std::vector<int>& part) {
            const auto it = std::ranges::find_if(r, [&](size_t b) { return part[b] >= 0; });
            return it == r.end() ? kNone : *it;
        };
        const size_t a = first_in(in_sure), b = first_in(in_lines);
        l.possible = a == kNone;
        // (Told along lines that are there and pass for certain, where such a ring is.)
        if (b == kNone) {
            l.ring = shortest(l.possible ? r.front() : a, l.possible ? all : sure, l.possible ? f.loop_of : in_sure, l.possible ? k : in_sure[a]);
            for (const SlxEdge& e : f.edges)
                if (e.atomic && f.loop_of[e.from] == k && f.loop_of[e.to] == k && l.atomic == kNone)
                    for (size_t s = 0; s < n; ++s)
                        if (inside(block(s)) == f.blocks[e.from].system) l.atomic = s;
        } else {
            l.ring = shortest(b, lines, in_lines, in_lines[b]);
        }
        l.all = std::move(r);
        f.loops.push_back(std::move(l));
    }

    // Sample times: each block's own, then what feeds an inheriting one, as
    // far as that goes; then, for a source that inherits, what it feeds.
    f.rates.assign(n, {});
    std::vector<char> own(n, 0);
    std::vector<char> triggered(m.systems.size(), 0);
    for (size_t s = 0; s < m.systems.size(); ++s) triggered[s] = std::ranges::any_of(m.systems[s].blocks, [](const SlxBlock& b) { return b.type == "TriggerPort"; });
    for (size_t s = 0; s < m.systems.size(); ++s)  // (a system is after the one its subsystem is in)
        for (const SlxBlock& b : m.systems[s].blocks)
            if (const size_t in = inside(b); in != kNone && triggered[s]) triggered[in] = 1;
    for (size_t k = 0; k < n; ++k) {
        const SlxBlock& b = block(k);
        const Known& type = known(b.type);
        if (inside(b) != kNone) continue;
        std::string said = b.type == "RateTransition" ? slx_param(m, b, "OutPortSampleTime") : slx_param(m, b, b.system.empty() ? "SampleTime" : "SystemSampleTime");
        // (A continuous block has no sample time to set; a pulse by time has one that does not count.)
        if (type.pass != Known::kYes && std::string_view(type.time) == "0") said = "0";
        if (b.type == "DiscretePulseGenerator" && slx_param(m, b, "PulseType") != "Sample based") said = "0";
        if (said.empty()) said = type.time;
        if (triggered[f.blocks[k].system]) f.rates[k].kind = b.type == "Constant" ? SlxRate::kConstant : SlxRate::kTriggered, own[k] = 1;
        else if (slx_rate_read(said, &f.rates[k])) own[k] = 1;
    }
    // (A rate transition gives its own rate on, not the one it is fed.)
    auto spread = [&](bool forward) {
        bool any = false;
        for (size_t turn = 0; turn < n + 1; ++turn) {
            std::vector<SlxRate> next(n);
            std::vector<char> clash(n, 0);
            for (const SlxEdge& e : f.edges) {
                if (e.atomic) continue;
                const size_t from = forward ? e.from : e.to, to = forward ? e.to : e.from;
                if (own[to] || f.rates[from].kind == SlxRate::kUnknown || (!forward && f.rates[to].kind != SlxRate::kUnknown)) continue;
                if (!forward && f.rates[from].kind == SlxRate::kConstant) continue;
                if (!forward && next[to].kind != SlxRate::kUnknown && !(next[to] == f.rates[from])) clash[to] = 1;
                next[to] = joined(next[to], f.rates[from]);
            }
            bool moved = false;
            for (size_t k = 0; k < n; ++k) {
                if (own[k] || clash[k] || next[k].kind == SlxRate::kUnknown) continue;
                const SlxRate now = joined(f.rates[k], next[k]);
                if (now == f.rates[k]) continue;
                f.rates[k] = now, moved = any = true;
            }
            if (!moved) break;
        }
        return any;
    };
    spread(true);
    if (spread(false)) spread(true);
    // A subsystem's: its blocks', where they agree.
    for (size_t k = n; k-- > 0;) {
        const size_t in = inside(block(k));
        if (in == kNone) continue;
        SlxRate r;
        for (const size_t b : f.at[in]) {
            const SlxRate& x = f.rates[b];
            if (x.kind == SlxRate::kUnknown || (x.kind == SlxRate::kConstant && r.kind != SlxRate::kUnknown)) continue;
            if (r.kind == SlxRate::kUnknown || r.kind == SlxRate::kConstant) r = x;
            else if (!(r == x)) r = {SlxRate::kSeveral, 0, 0, {}};
        }
        f.rates[k] = r;
    }
    return f;
}

}  // namespace blit
