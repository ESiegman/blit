#include "hdlblocks.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>

#include "strutil.hpp"

namespace blit {

bool hdl_about_clock(std::string_view name) {
    std::string n = str_lower(name);
    for (const std::string_view end : {"_ni", "_no", "_n", "_i", "_o"})
        if (n.ends_with(end)) {
            n.resize(n.size() - end.size());
            break;
        }
    const size_t at = n.rfind('_');
    if (at == std::string::npos) return false;
    static constexpr std::string_view kWords[] = {"en",  "ena",   "enable", "ce",    "gate",   "sel",  "select", "div",  "cnt",    "count", "req",    "request", "ack",
                                                  "ok",  "done",  "valid",  "ready", "rdy",    "lock", "locked", "stop", "status", "cause", "active", "busy",    "pending"};
    return std::ranges::contains(kWords, std::string_view(n).substr(at + 1));
}

namespace {

bool clock_port(const std::string& name) {
    if (hdl_about_clock(name)) return false;
    const std::string n = str_lower(name);
    return n == "clk" || n == "clock" || n == "aclk" || n.starts_with("clk_") || n.ends_with("_clk") || n.ends_with("clk_i") || n.starts_with("i_clk") || n.ends_with("_clock") || n.ends_with("aclk");
}
bool reset_port(const std::string& name) {
    if (hdl_about_clock(name)) return false;
    const std::string n = str_lower(name);
    return n == "rst" || n == "reset" || n == "rst_n" || n == "resetn" || n.starts_with("rst_") || n.ends_with("_rst") || n.ends_with("_rst_n") || n.ends_with("aresetn") || n.ends_with("_reset") ||
           n.starts_with("i_rst") || n.ends_with("rst_ni") || n.ends_with("rst_i");
}

// The interfaces a module makes (axi_if bus();), each instance's name and its interface's.
using Interfaces = std::map<std::string, std::string>;

// The identifiers in an expression that are the module's signals (a[3],
// {a, b}, a + 1) or its interfaces' instances (bus, bus.master).
std::vector<std::string> nets_in(const std::string& expr, const HdlModule& m, const Interfaces& made) {
    std::vector<std::string> out;
    for (size_t i = 0; i < expr.size();) {
        if (expr[i] == '\'' ) {  // (a sized number's base and digits: 8'hFF)
            ++i;
            while (i < expr.size() && std::isalnum(static_cast<unsigned char>(expr[i]))) ++i;
            continue;
        }
        if (std::isalpha(static_cast<unsigned char>(expr[i])) || expr[i] == '_') {
            size_t e = i;
            while (e < expr.size() && (std::isalnum(static_cast<unsigned char>(expr[e])) || expr[e] == '_' || expr[e] == '$')) ++e;
            const std::string w = expr.substr(i, e - i);
            if ((m.signals.contains(w) || made.contains(w)) && std::ranges::find(out, w) == out.end()) out.push_back(w);
            i = e;
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(expr[i]))) {
            while (i < expr.size() && (std::isalnum(static_cast<unsigned char>(expr[i])) || expr[i] == '_')) ++i;
            continue;
        }
        ++i;
    }
    return out;
}

// A port's width where it is written with numbers; 0 where not.
u32 width_of(const HdlPort& p) {
    if (p.ranged) return static_cast<u32>(std::abs(p.msb - p.lsb) + 1);
    return p.range.empty() ? 1 : 0;
}

// Each port's bundle: an interface's own port alone; else those sharing a
// prefix (up to the last _) with another of the box's ports, by it.
std::map<std::string, std::string> bundles(const std::vector<std::string>& ports) {
    std::map<std::string, u32> count;
    auto prefix = [](const std::string& n) {
        const size_t u = n.rfind('_');
        return u == std::string::npos || u == 0 ? std::string() : n.substr(0, u);
    };
    for (const std::string& p : ports)
        if (const std::string x = prefix(p); !x.empty()) ++count[x];
    std::map<std::string, std::string> out;
    for (const std::string& p : ports) {
        const std::string x = prefix(p);
        out[p] = !x.empty() && count[x] >= 2 ? x : p;
    }
    return out;
}

struct End {
    size_t box = 0;
    std::string port, bundle;
    int dir = 0;  // 1: drives the net, -1: reads it, 0: unknown
    u32 width = 0;
    bool width_known = true;
    std::string iface;  // (an interface port's interface)
    HdlPlace at;
};

}  // namespace

std::string hdl_bundle_protocol(const std::vector<std::string>& ports) {
    std::set<std::string> w;
    for (const std::string& p : ports) {
        const std::string n = str_lower(p);
        const size_t u = n.rfind('_');
        w.insert(u == std::string::npos ? n : n.substr(u + 1));
    }
    auto has = [&](const char* x) { return w.contains(x); };
    if (has("tvalid") && (has("tready") || has("tdata"))) return "AXI-Stream";
    if (has("awvalid") || has("arvalid") || has("wvalid") || has("rvalid")) return has("awlen") || has("arlen") || has("awburst") || has("arburst") ? "AXI" : "AXI-Lite";
    if (has("psel") && has("penable")) return "APB";
    if (has("cyc") && has("stb")) return "Wishbone";
    if (has("valid") && has("ready")) return "valid/ready";
    if (has("req") && (has("ack") || has("gnt"))) return "req/ack";
    return {};
}

HdlBlocks hdl_blocks(const HdlIndex& ix, const std::string& module) {
    HdlBlocks b;
    b.module = module;
    const auto mit = ix.modules.find(module);
    if (mit == ix.modules.end()) {
        b.why = "no module " + module + " in the sources";
        return b;
    }
    const HdlModule& m = mit->second;
    b.boxes.push_back({module, "", "", "", m.at, true});
    std::map<std::string, std::vector<End>> by_net;
    // The parent's own ports: an input drives its net inside, an output reads it.
    {
        std::vector<std::string> names;
        for (const HdlPort& p : m.ports) names.push_back(p.name);
        const auto bun = bundles(names);
        for (const HdlPort& p : m.ports) {
            if (clock_port(p.name)) {
                if (b.boxes[0].clock.empty()) b.boxes[0].clock = p.name;
                continue;
            }
            if (reset_port(p.name)) {
                if (b.boxes[0].reset.empty()) b.boxes[0].reset = p.name;
                continue;
            }
            const auto at = m.signals.find(p.name);
            by_net[p.name].push_back({0, p.name, bun.at(p.name), p.dir == "input" ? 1 : p.dir == "output" ? -1 : 0, width_of(p), width_of(p) > 0, ix.modules.contains(p.type) ? p.type : "",
                                      at == m.signals.end() ? m.at : at->second});
        }
    }
    Interfaces made;
    for (const HdlInstance& in : m.instances)
        if (const auto x = ix.modules.find(in.module); x != ix.modules.end() && x->second.is_interface) made.emplace(in.name, in.module);
    for (const HdlInstance& in : m.instances) {
        const size_t box = b.boxes.size();
        const auto cit = ix.modules.find(in.module);
        const HdlModule* cm = cit == ix.modules.end() ? nullptr : &cit->second;
        b.boxes.push_back({in.name, in.module, "", "", in.at, cm != nullptr});
        // Its connections, port by port (by position where no name; .* the rest by name).
        std::vector<std::pair<const HdlConn*, std::string>> conns;
        std::set<std::string> named;
        for (size_t k = 0; k < in.conns.size(); ++k) {
            std::string port = in.conns[k].port;
            if (port.empty() && cm && k < cm->ports.size()) port = cm->ports[k].name;
            if (port.empty()) continue;
            named.insert(port);
            conns.emplace_back(&in.conns[k], port);
        }
        std::vector<HdlConn> wild;
        if (in.wildcard && cm)
            for (const HdlPort& p : cm->ports)
                if (!named.contains(p.name) && (m.signals.contains(p.name) || made.contains(p.name))) wild.push_back({p.name, p.name, in.at, in.at});
        for (const HdlConn& c : wild) conns.emplace_back(&c, c.port);
        std::vector<std::string> names;
        for (const auto& [c, port] : conns) names.push_back(port);
        const auto bun = bundles(names);
        for (const auto& [c, port] : conns) {
            const HdlPort* p = nullptr;
            if (cm)
                for (const HdlPort& q : cm->ports)
                    if (q.name == port) p = &q;
            const std::vector<std::string> nets = nets_in(c->expr, m, made);
            if (clock_port(port)) {
                if (b.boxes[box].clock.empty() && !nets.empty()) b.boxes[box].clock = nets[0];
                continue;
            }
            if (reset_port(port)) {
                if (b.boxes[box].reset.empty() && !nets.empty()) b.boxes[box].reset = nets[0];
                continue;
            }
            // (An interface's signals go both ways: no direction and no width, whatever the port before it on the list has.)
            const auto joined = nets.empty() ? made.end() : made.find(nets[0]);
            const bool plain = p && joined == made.end();
            const int dir = !plain ? 0 : p->dir == "output" ? 1 : p->dir == "input" ? -1 : 0;
            const u32 w = plain ? width_of(*p) : 0;
            std::string iface = p && ix.modules.contains(p->type) ? p->type : std::string();
            if (iface.empty() && joined != made.end()) iface = joined->second;
            for (const std::string& n : nets) by_net[n].push_back({box, port, iface.empty() ? bun.at(port) : port, dir, nets.size() == 1 ? w : 0, p && w > 0 && nets.size() == 1, iface, c->at});
        }
    }
    // The clocks, in the order met.
    for (const HdlBox& x : b.boxes)
        if (!x.clock.empty() && std::ranges::find(b.clocks, x.clock) == b.clocks.end()) b.clocks.push_back(x.clock);
    // Edges: each pair of a net's ends where one drives it (or neither is
    // known), gathered by the two bundles; directed as most of its bits go.
    struct Acc {
        size_t a, b;
        std::string bundle_a, bundle_b;
        u32 fwd = 0, back = 0, width = 0, signals = 0;
        bool known = true;
        std::vector<std::string> nets, ports_a, ports_b, iface;
        HdlPlace at;
    };
    std::map<std::tuple<size_t, std::string, size_t, std::string>, Acc> acc;
    for (const auto& [net, ends] : by_net) {
        for (size_t i = 0; i < ends.size(); ++i)
            for (size_t j = 0; j < ends.size(); ++j) {
                const End& x = ends[i];
                const End& y = ends[j];
                if (x.box >= y.box) continue;
                if (!(x.dir == 1 || y.dir == 1 || (x.dir == 0 && y.dir == 0) || (x.dir == 0) != (y.dir == 0))) continue;
                Acc& e = acc[{x.box, x.bundle, y.box, y.bundle}];
                if (e.nets.empty()) e.a = x.box, e.b = y.box, e.bundle_a = x.bundle, e.bundle_b = y.bundle, e.at = x.box ? x.at : y.at;
                if (std::ranges::find(e.nets, net) != e.nets.end()) continue;
                e.nets.push_back(net);
                ++e.signals;
                const u32 w = x.width_known ? x.width : y.width;
                e.known &= x.width_known || y.width_known;
                e.width += w;
                if (x.dir == 1 || y.dir == -1) e.fwd += std::max<u32>(w, 1);
                else if (y.dir == 1 || x.dir == -1) e.back += std::max<u32>(w, 1);
                e.ports_a.push_back(x.port), e.ports_b.push_back(y.port);
                if (!x.iface.empty()) e.iface.push_back(x.iface);
                else if (!y.iface.empty()) e.iface.push_back(y.iface);
            }
    }
    for (auto& [k, e] : acc) {
        HdlEdge out;
        const bool flip = e.back > e.fwd;
        out.from = flip ? e.b : e.a, out.to = flip ? e.a : e.b;
        // (The bundle's name at the instance's end: the parent's own ports' names say less.)
        out.bundle = flip ? (e.b ? e.bundle_b : e.bundle_a) : (e.a ? e.bundle_a : e.bundle_b);
        out.protocol = !e.iface.empty() ? "interface " + e.iface[0] : hdl_bundle_protocol(e.a ? e.ports_a : e.ports_b);
        out.width = e.width, out.width_known = e.known, out.signals = e.signals, out.nets = e.nets, out.at = e.at;
        b.edges.push_back(std::move(out));
    }
    std::ranges::sort(b.edges, [](const HdlEdge& x, const HdlEdge& y) { return std::tie(x.from, x.to, x.bundle) < std::tie(y.from, y.to, y.bundle); });
    return b;
}

std::string hdl_blocks_mermaid(const HdlBlocks& b) {
    static const char* const kInks[] = {"#e5484d", "#3e63dd", "#30a46c", "#f76b15", "#8e4ec6", "#12a594", "#d6409f", "#978365"};
    auto id = [](size_t k) { return k ? "B" + std::to_string(k) : std::string("P"); };
    auto quote = [](std::string s) {
        for (char& c : s)
            if (c == '"') c = '\'';
        return s;
    };
    std::string md = "flowchart LR\n";
    md += "    P[[\"" + quote(b.module) + " (its ports)\"]]\n";
    for (size_t k = 1; k < b.boxes.size(); ++k) md += "    " + id(k) + "[\"" + quote(b.boxes[k].name) + "<br/>" + quote(b.boxes[k].module) + "\"]\n";
    for (const HdlEdge& e : b.edges) {
        std::string label = e.bundle;
        if (!e.protocol.empty()) label += " \xC2\xB7 " + e.protocol;
        if (e.signals > 1 || e.width > 1) label += " \xC2\xB7 " + (e.width_known ? std::to_string(e.width) : "?") + (e.width == 1 && e.width_known ? " bit" : " bits");
        md += "    " + id(e.from) + (e.signals > 1 ? " ==>" : " -->") + "|\"" + quote(label) + "\"| " + id(e.to) + "\n";
    }
    for (size_t k = 0; k < b.boxes.size(); ++k) {
        const auto c = std::ranges::find(b.clocks, b.boxes[k].clock);
        if (b.boxes[k].clock.empty() || c == b.clocks.end()) continue;
        md += "    style " + id(k) + " stroke:" + kInks[static_cast<size_t>(c - b.clocks.begin()) % std::size(kInks)] + ",stroke-width:3px\n";
    }
    return md;
}

}  // namespace blit
