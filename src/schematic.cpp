#include "schematic.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

namespace blit {

namespace {

struct SymOf {
    SchNode::Sym sym;
    const char* label;
    bool invert;
};

// How a yosys cell is drawn: its symbol, the word in it, a bubble on its output.
SymOf sym_of(std::string_view t) {
    static const std::pair<const char*, SymOf> kTable[] = {
        {"$and", {SchNode::kAnd, "", false}},          {"$logic_and", {SchNode::kAnd, "", false}},     {"$reduce_and", {SchNode::kAnd, "&", false}},
        {"$or", {SchNode::kOr, "", false}},            {"$logic_or", {SchNode::kOr, "", false}},       {"$reduce_or", {SchNode::kOr, "|", false}},
        {"$reduce_bool", {SchNode::kOr, "|", false}},  {"$xor", {SchNode::kXor, "", false}},           {"$reduce_xor", {SchNode::kXor, "^", false}},
        {"$xnor", {SchNode::kXor, "", true}},          {"$reduce_xnor", {SchNode::kXor, "^", true}},   {"$not", {SchNode::kNot, "", true}},
        {"$logic_not", {SchNode::kNot, "", true}},     {"$pos", {SchNode::kBuf, "", false}},           {"$_AND_", {SchNode::kAnd, "", false}},
        {"$_NAND_", {SchNode::kAnd, "", true}},        {"$_OR_", {SchNode::kOr, "", false}},           {"$_NOR_", {SchNode::kOr, "", true}},
        {"$_XOR_", {SchNode::kXor, "", false}},        {"$_XNOR_", {SchNode::kXor, "", true}},         {"$_NOT_", {SchNode::kNot, "", true}},
        {"$_BUF_", {SchNode::kBuf, "", false}},        {"$mux", {SchNode::kMux, "", false}},           {"$pmux", {SchNode::kMux, "", false}},
        {"$bmux", {SchNode::kMux, "", false}},         {"$_MUX_", {SchNode::kMux, "", false}},         {"$add", {SchNode::kOp, "+", false}},
        {"$sub", {SchNode::kOp, "\xE2\x88\x92", false}}, {"$mul", {SchNode::kOp, "\xC3\x97", false}},  {"$div", {SchNode::kOp, "\xC3\xB7", false}},
        {"$mod", {SchNode::kOp, "%", false}},          {"$divfloor", {SchNode::kOp, "\xC3\xB7", false}}, {"$modfloor", {SchNode::kOp, "%", false}},
        {"$pow", {SchNode::kOp, "**", false}},         {"$neg", {SchNode::kOp, "\xE2\x88\x92", false}}, {"$eq", {SchNode::kOp, "==", false}},
        {"$eqx", {SchNode::kOp, "===", false}},        {"$ne", {SchNode::kOp, "!=", false}},           {"$nex", {SchNode::kOp, "!==", false}},
        {"$lt", {SchNode::kOp, "<", false}},           {"$le", {SchNode::kOp, "\xE2\x89\xA4", false}}, {"$gt", {SchNode::kOp, ">", false}},
        {"$ge", {SchNode::kOp, "\xE2\x89\xA5", false}}, {"$shl", {SchNode::kOp, "<<", false}},         {"$shr", {SchNode::kOp, ">>", false}},
        {"$sshl", {SchNode::kOp, "<<<", false}},       {"$sshr", {SchNode::kOp, ">>>", false}},        {"$shift", {SchNode::kOp, ">>", false}},
        {"$shiftx", {SchNode::kOp, ">>", false}},      {"$concat", {SchNode::kOp, "{,}", false}},      {"$slice", {SchNode::kOp, "[:]", false}},
    };
    for (const auto& [name, s] : kTable)
        if (t == name) return s;
    if (t.find("dff") != std::string_view::npos || t.find("DFF") != std::string_view::npos || t.find("dlatch") != std::string_view::npos || t.starts_with("$sr") ||
        t.starts_with("$_SR") || t.starts_with("$_DLATCH"))
        return {SchNode::kFlop, "", false};
    return {SchNode::kBox, "", false};
}

// A flop's label: what kind of register it is, from its type.
std::string flop_label(std::string_view t) {
    if (t.find("dlatch") != std::string_view::npos || t.find("DLATCH") != std::string_view::npos) return "LATCH";
    if (t.starts_with("$sr") || t.starts_with("$_SR")) return "SR";
    return "DFF";
}

// A pin's place in the drawn order: data first, then enables and resets, the clock last.
int pin_rank(std::string_view p) {
    if (p == "CLK" || p == "C") return 9;
    if (p == "SRST" || p == "ARST" || p == "R" || p == "CLR" || p == "ALOAD") return 8;
    if (p == "EN" || p == "E" || p == "CE") return 7;
    return 0;
}

bool clockish(std::string_view pin) { return pin == "CLK" || pin == "C"; }
bool resetish(std::string_view pin) { return pin == "SRST" || pin == "ARST" || pin == "CLR" || pin == "R" || pin == "ALOAD"; }

std::string lower(std::string_view s) {
    std::string o(s);
    for (char& c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return o;
}

bool clock_name(std::string_view net) {
    const std::string n = lower(net);
    return n == "clk" || n == "clock" || n.starts_with("clk_") || n.ends_with("_clk") || n == "aclk" || (n.starts_with("clk") && n.size() <= 5);
}
bool reset_name(std::string_view net) {
    const std::string n = lower(net);
    return n == "rst" || n == "reset" || n == "rst_n" || n == "reset_n" || n == "aresetn" || n == "rstn" || n.starts_with("rst_") || n.ends_with("_rst") || n.ends_with("_rst_n");
}

// Constant bits (least significant first) as Verilog writes them: 8'h55, 3'b1x0.
std::string const_text(const std::vector<i64>& bits) {
    const size_t n = bits.size();
    bool plain = true;
    for (const i64 b : bits) plain = plain && (b == kBit0 || b == kBit1);
    if (plain && n >= 4 && n % 4 == 0 && n <= 64) {
        std::string hex;
        for (size_t i = n; i >= 4; i -= 4) {
            int d = 0;
            for (size_t k = 0; k < 4; ++k) d = d * 2 + (bits[i - 1 - k] == kBit1 ? 1 : 0);
            hex += "0123456789abcdef"[d];
        }
        return std::to_string(n) + "'h" + hex;
    }
    std::string bin;
    for (size_t i = n; i-- > 0;) bin += bits[i] == kBit0 ? '0' : bits[i] == kBit1 ? '1' : bits[i] == kBitZ ? 'z' : 'x';
    return std::to_string(n) + "'b" + bin;
}

// A run of a pin's bits: [hi:lo] (a single bit: [n]).
std::string range(size_t lo, size_t hi) { return hi == lo ? "[" + std::to_string(lo) + "]" : "[" + std::to_string(hi) + ":" + std::to_string(lo) + "]"; }

}  // namespace

bool schematic_build(const Netlist& nl, const NlModule& m, const SchOptions& opt, const DiagramStyle& style, Schematic* out, std::string* why) {
    Schematic& s = *out;
    s = Schematic{};
    s.module = m.name, s.shown = m.shown;
    const DiagramFont& font = *style.font;
    const float sz = style.size, small = sz * 0.8f;
    const float pitch = sz * 1.5f, pad = sz * 0.6f;

    // Where each bit is driven from: a node's out pin, and the bit's place in it.
    struct Drive {
        int node = -1, pin = 0;
        size_t at = 0;
    };
    std::map<i64, Drive> driver;
    // The pins that take bits: a node's in pin, and its bits.
    struct Load {
        int node, pin;
        const std::vector<i64>* bits;
        std::string pin_name;
    };
    std::vector<Load> loads;

    for (size_t i = 0; i < m.ports.size(); ++i) {
        const NlPort& p = m.ports[i];
        SchNode n;
        n.kind = p.dir == NlDir::kIn ? SchNode::kIn : p.dir == NlDir::kOut ? SchNode::kOut : SchNode::kInOut;
        n.sym = SchNode::kPort;
        n.name = n.label = p.name;
        n.index = static_cast<i64>(i);
        n.src = m.src;
        const u32 w = static_cast<u32>(p.bits.size());
        if (const NlNet* net = m.net_of(p.bits.empty() ? 0 : p.bits[0]); net) n.src = net->src;
        const int me = static_cast<int>(s.nodes.size());
        if (p.dir != NlDir::kOut) {  // (drives what it is wired to inside)
            n.outs.push_back({p.name, w, true});
            for (size_t b = 0; b < p.bits.size(); ++b)
                if (p.bits[b] >= 0) driver[p.bits[b]] = {me, 0, b};
        }
        if (p.dir != NlDir::kIn) n.ins.push_back({p.name, w, false});
        s.nodes.push_back(std::move(n));
        if (p.dir != NlDir::kIn) loads.push_back({me, 0, &m.ports[i].bits, p.name});
    }
    for (size_t i = 0; i < m.cells.size(); ++i) {
        const NlCell& c = m.cells[i];
        SchNode n;
        n.index = static_cast<i64>(i);
        n.type = c.type;
        n.src = c.src;
        n.name = c.hidden ? std::string() : c.name;
        if (c.submodule) {
            n.kind = SchNode::kSub;
            n.sym = SchNode::kBox;
            const NlModule* sub = nl.find(c.type);
            n.label = sub ? sub->shown : c.type;
        } else if (!c.type.starts_with('$')) {  // (a blackbox, or a vendor's primitive)
            n.kind = SchNode::kCell;
            n.sym = SchNode::kBox;
            n.label = c.type;
        } else {
            const SymOf so = sym_of(c.type);
            n.sym = so.sym;
            n.invert = so.invert;
            n.label = so.sym == SchNode::kFlop ? flop_label(c.type) : so.label;
            if (so.sym == SchNode::kBox) n.label = c.type.substr(1);
        }
        // Its pins: data first, then enables and resets, the clock last; outputs in order.
        std::vector<size_t> order(c.conns.size());
        for (size_t k = 0; k < order.size(); ++k) order[k] = k;
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return pin_rank(c.conns[a].port) < pin_rank(c.conns[b].port); });
        const int me = static_cast<int>(s.nodes.size());
        for (const size_t k : order) {
            const NlConn& conn = c.conns[k];
            const u32 w = static_cast<u32>(conn.bits.size());
            if (conn.dir == NlDir::kOut) {
                const int pin = static_cast<int>(n.outs.size());
                n.outs.push_back({conn.port, w, true});
                for (size_t b = 0; b < conn.bits.size(); ++b)
                    if (conn.bits[b] >= 0) driver[conn.bits[b]] = {me, pin, b};
            } else {
                const int pin = static_cast<int>(n.ins.size());
                n.ins.push_back({conn.port, w, false});
                loads.push_back({me, pin, &conn.bits, conn.port});
            }
        }
        s.nodes.push_back(std::move(n));
    }

    // Each load's bits in runs: from one driver's consecutive bits, or constants.
    for (const Load& ld : loads) {
        const std::vector<i64>& bits = *ld.bits;
        size_t i = 0;
        while (i < bits.size()) {
            if (bits[i] < 0) {  // (constants: their value at the pin, into the bits they are of it)
                size_t j = i;
                std::vector<i64> run;
                while (j < bits.size() && bits[j] < 0) run.push_back(bits[j++]);
                s.stubs.push_back({ld.node, ld.pin, false, const_text(run) + (run.size() != bits.size() ? " \xE2\x86\x92 " + range(i, j - 1) : std::string()), true});
                i = j;
                continue;
            }
            const auto d = driver.find(bits[i]);
            if (d == driver.end()) {  // (undriven: left unwired)
                ++i;
                continue;
            }
            size_t j = i + 1;
            while (j < bits.size() && bits[j] >= 0) {
                const auto e = driver.find(bits[j]);
                if (e == driver.end() || e->second.node != d->second.node || e->second.pin != d->second.pin || e->second.at != d->second.at + (j - i)) break;
                ++j;
            }
            SchWire w;
            w.from = d->second.node, w.from_pin = d->second.pin, w.to = ld.node, w.to_pin = ld.pin;
            w.width = static_cast<u32>(j - i);
            const u32 dw = s.nodes[static_cast<size_t>(w.from)].outs[static_cast<size_t>(w.from_pin)].width;
            if (w.width != dw) w.slice = range(d->second.at, d->second.at + (j - i) - 1);
            if (const NlNet* net = m.net_of(bits[i]); net && !net->hidden) w.net = net->name;
            s.wires.push_back(std::move(w));
            i = j;
        }
    }

    // Clocks, resets and nets that drive many pins: stubs, not wires.
    {
        std::map<std::pair<int, int>, std::vector<size_t>> by_driver;
        for (size_t k = 0; k < s.wires.size(); ++k)
            if (s.nodes[static_cast<size_t>(s.wires[k].from)].kind != SchNode::kConst) by_driver[{s.wires[k].from, s.wires[k].from_pin}].push_back(k);
        std::vector<bool> gone(s.wires.size(), false);
        for (const auto& [drv, ks] : by_driver) {
            bool clock = false, reset = false;
            std::string net;
            for (const size_t k : ks) {
                const SchWire& w = s.wires[k];
                const std::string& pin = s.nodes[static_cast<size_t>(w.to)].ins[static_cast<size_t>(w.to_pin)].name;
                clock = clock || clockish(pin);
                reset = reset || resetish(pin);
                if (net.empty()) net = w.net;
            }
            const SchNode& dn = s.nodes[static_cast<size_t>(drv.first)];
            if (net.empty() && (dn.kind == SchNode::kIn || dn.kind == SchNode::kInOut)) net = dn.name;
            clock = clock || clock_name(net);
            reset = reset || reset_name(net);
            // (a net with no name is wired however it is used: a stub of it would say nothing)
            if (!(ks.size() > opt.stub_fanout || (!net.empty() && (clock || reset) && ks.size() >= 2))) continue;
            if (net.empty()) net = (dn.name.empty() ? dn.label : dn.name) + "." + dn.outs[static_cast<size_t>(drv.second)].name;
            s.stubs.push_back({drv.first, drv.second, true, net});
            for (const size_t k : ks) {
                gone[k] = true;
                s.stubs.push_back({s.wires[k].to, s.wires[k].to_pin, false, net + s.wires[k].slice});
            }
        }
        std::vector<SchWire> kept;
        for (size_t k = 0; k < s.wires.size(); ++k)
            if (!gone[k]) kept.push_back(std::move(s.wires[k]));
        s.wires = std::move(kept);
    }

    // Each node's size from its pins and words.
    for (SchNode& n : s.nodes) {
        const size_t rows = std::max<size_t>({n.ins.size(), n.outs.size(), 1});
        float w = 0, h = static_cast<float>(rows) * pitch + pad;
        switch (n.sym) {
            case SchNode::kPort:
                w = font.width(n.label, sz) + sz * 1.6f;
                h = sz * 1.6f;
                break;
            case SchNode::kValue:
                w = font.width(n.label, small) + sz * 0.8f;
                h = sz * 1.3f;
                break;
            case SchNode::kAnd: case SchNode::kOr: case SchNode::kXor:
                w = sz * 2.6f;
                h = std::max(h, sz * 2.4f);
                break;
            case SchNode::kNot: case SchNode::kBuf:
                w = sz * 2.0f;
                h = sz * 1.8f;
                break;
            case SchNode::kMux:
                w = sz * 2.2f;
                h = std::max(h, sz * 3.0f);
                break;
            case SchNode::kOp:
                w = std::max(sz * 2.4f, font.width(n.label, sz, true) + sz * 1.4f);
                h = std::max(h, sz * 2.4f);
                break;
            case SchNode::kFlop: {
                float in_w = 0, out_w = 0;
                for (const SchPin& p : n.ins) in_w = std::max(in_w, font.width(p.name, small));
                for (const SchPin& p : n.outs) out_w = std::max(out_w, font.width(p.name, small));
                w = std::max(sz * 3.6f, in_w + out_w + font.width(n.label, sz, true) + sz * 1.6f);
                h += sz * 0.6f;
                break;
            }
            case SchNode::kBox: {
                float in_w = 0, out_w = 0;
                for (const SchPin& p : n.ins) in_w = std::max(in_w, font.width(p.name, small));
                for (const SchPin& p : n.outs) out_w = std::max(out_w, font.width(p.name, small));
                const float title = std::max(font.width(n.label, sz, true), font.width(n.name, small));
                w = std::max(title + sz, in_w + out_w + sz * 2);
                h += sz * 2.2f;  // (its title: the module, the instance under it)
                break;
            }
        }
        n.w = w, n.h = h;
    }

    // Laid out in layers, left to right, wires from their drivers.
    LayeredGraph g;
    g.dir = 'R';
    g.sep = 1;
    // (room beside each node for the words at its pins: constants, stubs' names)
    std::vector<float> beside(s.nodes.size(), 0);
    for (const SchStub& st : s.stubs) beside[static_cast<size_t>(st.node)] = std::max(beside[static_cast<size_t>(st.node)], font.width(st.net, small) + sz * 1.6f);
    for (size_t i = 0; i < s.nodes.size(); ++i) {
        LayeredGraph::Node gn;
        gn.id = std::to_string(i);
        gn.w = s.nodes[i].w, gn.h = s.nodes[i].h;
        gn.end_room = beside[i];
        g.nodes.push_back(std::move(gn));
    }
    std::map<std::pair<int, int>, size_t> edge_of;  // (one layered edge for each pair of nodes wired)
    std::vector<size_t> wire_edge(s.wires.size());
    for (size_t k = 0; k < s.wires.size(); ++k) {
        const SchWire& w = s.wires[k];
        const auto [it, fresh] = edge_of.try_emplace({w.from, w.to}, g.edges.size());
        if (fresh) {
            LayeredGraph::Edge e;
            e.from = w.from, e.to = w.to;
            g.edges.push_back(std::move(e));
        }
        wire_edge[k] = it->second;
    }
    if (!diagram_layered(&g, style, why)) return false;
    s.w = g.w, s.h = g.h;
    // The module's inputs at its left edge, its outputs at its right (past
    // everything else), as a schematic has them.
    {
        float right = 0, widest_out = 0;
        for (size_t i = 0; i < s.nodes.size(); ++i) {
            const SchNode& n = s.nodes[i];
            if (n.kind == SchNode::kOut) widest_out = std::max(widest_out, n.w);
            else right = std::max(right, g.nodes[i].x + n.w / 2 + beside[i]);
        }
        const float at = right + sz * 3;
        for (size_t i = 0; i < s.nodes.size(); ++i) {
            const SchNode& n = s.nodes[i];
            if (n.kind == SchNode::kIn) g.nodes[i].x = n.w / 2;
            else if (n.kind == SchNode::kOut) g.nodes[i].x = at + n.w / 2;
        }
        if (widest_out > 0) s.w = at + widest_out;
    }
    for (size_t i = 0; i < s.nodes.size(); ++i) {
        SchNode& n = s.nodes[i];
        n.x = g.nodes[i].x - n.w / 2, n.y = g.nodes[i].y - n.h / 2;
        const float top = n.sym == SchNode::kBox ? sz * 2.2f : n.sym == SchNode::kFlop ? sz * 0.3f : 0;
        const float room = n.h - top;
        auto place = [&](std::vector<SchPin>& pins, float x) {
            const float step = room / static_cast<float>(std::max<size_t>(pins.size(), 1));
            for (size_t k = 0; k < pins.size(); ++k) pins[k].x = x, pins[k].y = n.y + top + step * (static_cast<float>(k) + 0.5f);
        };
        place(n.ins, n.x);
        place(n.outs, n.x + n.w + (n.invert ? sz * 0.5f : 0));
        if (n.sym == SchNode::kMux && n.ins.size() >= 2) {  // (its select at the bottom, the data at its side)
            SchPin& sel = n.ins.back();
            sel.x = n.x + n.w / 2, sel.y = n.y + n.h * 0.9f;
            const float step = n.h * 0.8f / static_cast<float>(n.ins.size() - 1);
            for (size_t k = 0; k + 1 < n.ins.size(); ++k) n.ins[k].y = n.y + n.h * 0.1f + step * (static_cast<float>(k) + 0.5f);
        }
    }
    // The wires, orthogonally. A wire forward follows its layered edge's
    // path (each layer it passes, at the height the layout kept for it
    // there, through no box), and between layers runs down a track of the
    // gap: one track for each net there, its wires sharing it as a trunk
    // (a dot where one branches off), the tracks in a gap kept apart by
    // assigning them as intervals are coloured (each the lowest free one).
    // A wire back to the left (a register's output to what feeds it) goes
    // out to the right, under what is between, and in from the left.
    struct Level {
        float x0, x1, y;
    };
    struct Vert {
        size_t wire;
        int gap;  // (its gap's key)
        float lo, hi;  // the gap's x
        float y0, y1;
    };
    std::vector<std::vector<Level>> levels(s.wires.size());
    std::vector<Vert> verts;
    std::vector<bool> back(s.wires.size(), false);
    for (size_t k = 0; k < s.wires.size(); ++k) {
        const SchWire& w = s.wires[k];
        const SchPin& a = s.nodes[static_cast<size_t>(w.from)].outs[static_cast<size_t>(w.from_pin)];
        const SchPin& b = s.nodes[static_cast<size_t>(w.to)].ins[static_cast<size_t>(w.to_pin)];
        if (b.x <= a.x + sz * 1.5f) {
            back[k] = true;
            continue;
        }
        std::vector<Level>& lv = levels[k];
        lv.push_back({a.x, a.x + sz * 0.4f, a.y});
        const LayeredGraph::Edge& e = g.edges[wire_edge[k]];
        for (size_t p = 1; p + 1 < e.pts.size(); ++p) {
            const DiagramVec q = e.pts[p];
            if (q.x <= a.x || q.x >= b.x) continue;
            if (std::fabs(lv.back().y - q.y) < 0.5f && lv.size() > 1) lv.back().x0 = std::min(lv.back().x0, q.x), lv.back().x1 = std::max(lv.back().x1, q.x);
            else lv.push_back({q.x, q.x, q.y});
        }
        lv.push_back({b.x - sz * 0.4f, b.x, b.y});
        for (size_t i = 0; i + 1 < lv.size(); ++i) {
            if (std::fabs(lv[i].y - lv[i + 1].y) < 0.5f) continue;
            const float lo = lv[i].x1, hi = lv[i + 1].x0;
            verts.push_back({k, static_cast<int>(std::lround((lo + hi) / 2 / std::max(1.0f, sz))), lo, hi, std::min(lv[i].y, lv[i + 1].y), std::max(lv[i].y, lv[i + 1].y)});
        }
    }
    // Each gap's trunks (a net's verticals there, as one) given tracks.
    std::map<std::pair<int, std::pair<int, int>>, std::vector<size_t>> trunk_of;  // (gap, driver) -> its verticals
    for (size_t i = 0; i < verts.size(); ++i) trunk_of[{verts[i].gap, {s.wires[verts[i].wire].from, s.wires[verts[i].wire].from_pin}}].push_back(i);
    struct Trunk {
        int gap;
        float y0, y1, lo, hi;
        std::vector<size_t> verts;
        int track = 0;
    };
    std::vector<Trunk> trunks;
    for (const auto& [key, vs] : trunk_of) {
        Trunk t{key.first, 1e30f, -1e30f, -1e30f, 1e30f, vs, 0};
        for (const size_t i : vs) t.y0 = std::min(t.y0, verts[i].y0), t.y1 = std::max(t.y1, verts[i].y1), t.lo = std::max(t.lo, verts[i].lo), t.hi = std::min(t.hi, verts[i].hi);
        trunks.push_back(std::move(t));
    }
    std::map<int, std::vector<size_t>> by_gap;
    for (size_t i = 0; i < trunks.size(); ++i) by_gap[trunks[i].gap].push_back(i);
    std::vector<float> vert_x(verts.size(), 0);
    for (auto& [gap, ts] : by_gap) {
        std::ranges::sort(ts, [&](size_t x, size_t y) { return trunks[x].y0 < trunks[y].y0; });
        std::vector<float> ends;  // (each track's last end)
        for (const size_t i : ts) {
            Trunk& t = trunks[i];
            size_t track = 0;
            while (track < ends.size() && ends[track] > t.y0 - sz * 0.4f) ++track;
            if (track == ends.size()) ends.push_back(0);
            ends[track] = t.y1;
            t.track = static_cast<int>(track);
        }
        const float n = static_cast<float>(ends.size());
        for (const size_t i : ts) {
            const Trunk& t = trunks[i];
            const float room = std::max(sz * 0.4f, t.hi - t.lo - sz * 0.8f);
            const float step = std::min(sz * 0.6f, room / std::max(1.0f, n));
            const float x = (t.lo + t.hi) / 2 + (static_cast<float>(t.track) - (n - 1) / 2) * step;
            for (const size_t v : t.verts) vert_x[v] = x;
            // (where a branch leaves the trunk between its ends: a dot)
            if (t.verts.size() > 1)
                for (const size_t v : t.verts)
                    for (const float y : {verts[v].y0, verts[v].y1})
                        if (y > t.y0 + 0.5f && y < t.y1 - 0.5f) s.dots.push_back({x, y});
        }
    }
    std::vector<size_t> next_vert(s.wires.size(), 0);
    std::vector<std::vector<size_t>> wire_verts(s.wires.size());
    for (size_t i = 0; i < verts.size(); ++i) wire_verts[verts[i].wire].push_back(i);
    for (size_t k = 0; k < s.wires.size(); ++k) {
        SchWire& w = s.wires[k];
        const SchPin& a = s.nodes[static_cast<size_t>(w.from)].outs[static_cast<size_t>(w.from_pin)];
        const SchPin& b = s.nodes[static_cast<size_t>(w.to)].ins[static_cast<size_t>(w.to_pin)];
        if (back[k]) {
            const float jitter = static_cast<float>(static_cast<int>(k * 7 % 9) - 4) * sz * 0.3f;
            const float left = b.x - sz * 1.0f - std::fabs(jitter) * 0.5f, right = a.x + sz * 1.0f + std::fabs(jitter) * 0.5f;
            float under = std::max(a.y, b.y);
            for (const SchNode& n : s.nodes)
                if (n.x + n.w >= left && n.x <= right) under = std::max(under, n.y + n.h);
            under += sz * 0.8f + std::fabs(jitter);
            w.pts = {{a.x, a.y}, {right, a.y}, {right, under}, {left, under}, {left, b.y}, {b.x, b.y}};
            s.h = std::max(s.h, under + sz);
            continue;
        }
        const std::vector<Level>& lv = levels[k];
        w.pts = {{a.x, a.y}};
        size_t vi = 0;
        for (size_t i = 0; i + 1 < lv.size(); ++i) {
            if (std::fabs(lv[i].y - lv[i + 1].y) < 0.5f) continue;
            const float x = vi < wire_verts[k].size() ? vert_x[wire_verts[k][vi++]] : (lv[i].x1 + lv[i + 1].x0) / 2;
            w.pts.push_back({x, lv[i].y});
            w.pts.push_back({x, lv[i + 1].y});
        }
        w.pts.push_back({b.x, b.y});
        (void)next_vert;
    }
    const size_t stubbed = static_cast<size_t>(std::ranges::count_if(s.stubs, [](const SchStub& st) { return !st.value && !st.out; }));
    if (stubbed) s.note = std::to_string(stubbed) + (stubbed == 1 ? " pin" : " pins") + " of clocks, resets and nets of many loads shown as stubs";
    return true;
}

void schematic_draw(const Schematic& s, const DiagramStyle& style, int lit, Drawing* out) {
    Drawing& d = *out;
    d = Drawing{};
    const DiagramFont& font = *style.font;
    const DiagramPalette& pal = style.palette;
    const float sz = style.size, small = sz * 0.8f, line = std::max(1.0f, sz / 12);
    const float margin = sz * 2;
    d.w = s.w + margin * 2, d.h = s.h + margin * 2;
    const DiagramColour box = pal.of(kMdBorder), ink = pal.of(kMdText), wire = pal.of(kMdEdge), word = pal.of(kMdLabel), muted = pal.of(kMdMuted), accent = pal.of(kMdAccent);
    const DiagramColour fill = pal.tone(kMdBorder, 0.08f), lit_fill = pal.tone(kMdAccent, 0.22f);
    auto X = [&](float x) { return x + margin; };
    auto Y = [&](float y) { return y + margin; };

    for (const DiagramVec& p : s.dots) {  // (a branch off a trunk)
        RasterPath dot;
        dot.ellipse(X(p.x), Y(p.y), line * 2.2f, line * 2.2f);
        d.shape(std::move(dot), wire, {});
    }
    std::map<std::pair<int, int>, int> labels_at;  // (several words at a pin: one above the other)
    // Wires under the symbols; a bus thicker, its width and part said by it.
    for (const SchWire& w : s.wires) {
        if (w.pts.size() < 2) continue;
        RasterPath path;
        path.move_to(X(w.pts[0].x), Y(w.pts[0].y));
        for (size_t k = 1; k < w.pts.size(); ++k) path.line_to(X(w.pts[k].x), Y(w.pts[k].y));
        d.shape(std::move(path), {}, wire, w.width > 1 ? line * 2.4f : line, {}, RasterStroke::kButt);
        std::string label = !w.slice.empty() ? w.slice : w.width > 1 ? std::to_string(w.width) : std::string();
        if (label.empty()) continue;
        const DiagramVec end = w.pts.back();
        const int nth = labels_at[{w.to, w.to_pin}]++;
        d.text(label, X(end.x) - sz * 0.3f, Y(end.y) - sz * 0.3f - static_cast<float>(nth) * small, small * 0.9f, word, font, 2);
    }
    // Stubs: a short line from the pin and the net's name.
    for (const SchStub& st : s.stubs) {
        const SchNode& n = s.nodes[static_cast<size_t>(st.node)];
        const SchPin& p = st.out ? n.outs[static_cast<size_t>(st.pin)] : n.ins[static_cast<size_t>(st.pin)];
        const float dir = st.out ? 1.f : -1.f, len = sz * 1.2f;
        const int nth = labels_at[{st.out ? -1 - st.node : st.node, st.pin}]++;  // (several at a pin: one above another)
        if (nth > 0) {
            d.text(st.net, X(p.x) + dir * (len + sz * 0.2f), Y(p.y) + sz * 0.3f - static_cast<float>(nth) * small * 1.1f, small, st.value ? muted : word, font, st.out ? 0 : 2);
            continue;
        }
        RasterPath path;
        path.move_to(X(p.x), Y(p.y));
        path.line_to(X(p.x) + dir * len, Y(p.y));
        d.shape(std::move(path), {}, wire, line);
        d.text(st.net, X(p.x) + dir * (len + sz * 0.2f), Y(p.y) + sz * 0.3f, small, st.value ? muted : word, font, st.out ? 0 : 2);
    }

    for (size_t i = 0; i < s.nodes.size(); ++i) {
        const SchNode& n = s.nodes[i];
        const float x = X(n.x), y = Y(n.y), w = n.w, h = n.h;
        const DiagramColour f = static_cast<int>(i) == lit ? lit_fill : fill;
        const DiagramColour edge = static_cast<int>(i) == lit ? accent : box;
        RasterPath p;
        switch (n.sym) {
            case SchNode::kAnd:
                p.move_to(x, y);
                p.line_to(x + w * 0.5f, y);
                p.cubic_to(x + w * 1.16f, y, x + w * 1.16f, y + h, x + w * 0.5f, y + h);
                p.line_to(x, y + h);
                p.close();
                break;
            case SchNode::kOr: case SchNode::kXor:
                p.move_to(x, y);
                p.quad_to(x + w * 0.65f, y, x + w, y + h / 2);
                p.quad_to(x + w * 0.65f, y + h, x, y + h);
                p.quad_to(x + w * 0.3f, y + h / 2, x, y);
                p.close();
                if (n.sym == SchNode::kXor) {
                    RasterPath arc;
                    arc.move_to(x - sz * 0.35f, y);
                    arc.quad_to(x - sz * 0.35f + w * 0.3f, y + h / 2, x - sz * 0.35f, y + h);
                    d.shape(std::move(arc), {}, edge, line * 1.4f);
                }
                break;
            case SchNode::kNot: case SchNode::kBuf:
                p.move_to(x, y);
                p.line_to(x + w, y + h / 2);
                p.line_to(x, y + h);
                p.close();
                break;
            case SchNode::kMux:
                p.move_to(x, y);
                p.line_to(x + w, y + h * 0.2f);
                p.line_to(x + w, y + h * 0.8f);
                p.line_to(x, y + h);
                p.close();
                break;
            case SchNode::kOp:
                p.rect(x, y, w, h, sz * 0.5f);
                break;
            case SchNode::kPort: {  // (a pentagon pointing the way data goes)
                const float tip = sz * 0.7f;
                p.move_to(x, y);
                p.line_to(x + w - tip, y);
                p.line_to(x + w, y + h / 2);
                p.line_to(x + w - tip, y + h);
                p.line_to(x, y + h);
                if (n.kind == SchNode::kOut) p.line_to(x + tip, y + h / 2);
                p.close();
                break;
            }
            case SchNode::kValue:
                p.rect(x, y, w, h, sz * 0.2f);
                break;
            default:
                p.rect(x, y, w, h, sz * 0.15f);
                break;
        }
        d.shape(std::move(p), n.sym == SchNode::kValue ? DiagramColour{} : f, edge, line * 1.4f);
        if (n.invert) {  // (a bubble at its output)
            RasterPath b;
            const float r = sz * 0.25f, cx = x + w + r;
            b.ellipse(cx, y + h / 2, r, r);
            d.shape(std::move(b), f, edge, line * 1.4f);
        }
        const float mid = y + h / 2 + font.ascent(sz) * 0.35f;
        switch (n.sym) {
            case SchNode::kPort:
                d.text(n.label, x + (n.kind == SchNode::kOut ? sz * 0.9f : sz * 0.35f), mid, sz, ink, font, 0, true);
                break;
            case SchNode::kValue:
                d.text(n.label, x + w / 2, y + h / 2 + font.ascent(small) * 0.35f, small, muted, font, 1);
                break;
            case SchNode::kOp:
                d.text(n.label, x + w / 2, mid, sz, ink, font, 1, true);
                break;
            case SchNode::kAnd: case SchNode::kOr: case SchNode::kXor:
                if (!n.label.empty()) d.text(n.label, x + w * 0.4f, mid, small, ink, font, 1);
                break;
            case SchNode::kMux: {
                const float lbl = font.ascent(small) * 0.35f;
                for (size_t k = 0; k + 1 < n.ins.size(); ++k)  // (each input's select value)
                    d.text(n.ins.size() == 3 ? std::to_string(k) : n.ins[k].name, x + sz * 0.25f, Y(n.ins[k].y) + lbl, small * 0.85f, muted, font);
                break;
            }
            case SchNode::kFlop: {
                d.text(n.label, x + w / 2, y + sz * 1.05f, small, muted, font, 1, true);
                const float lbl = font.ascent(small) * 0.35f;
                for (const SchPin& pin : n.ins) {
                    if (clockish(pin.name)) {  // (the clock's wedge)
                        RasterPath wedge;
                        wedge.move_to(x, Y(pin.y) - sz * 0.35f);
                        wedge.line_to(x + sz * 0.5f, Y(pin.y));
                        wedge.line_to(x, Y(pin.y) + sz * 0.35f);
                        d.shape(std::move(wedge), {}, edge, line * 1.2f);
                        continue;
                    }
                    d.text(pin.name, x + sz * 0.25f, Y(pin.y) + lbl, small, muted, font);
                }
                for (const SchPin& pin : n.outs) d.text(pin.name, x + w - sz * 0.25f, Y(pin.y) + lbl, small, muted, font, 2);
                break;
            }
            case SchNode::kBox: {
                d.text(n.label, x + w / 2, y + sz * 1.1f, sz, ink, font, 1, true);
                if (!n.name.empty()) d.text(n.name, x + w / 2, y + sz * 2.0f, small, muted, font, 1);
                const float lbl = font.ascent(small) * 0.35f;
                for (const SchPin& pin : n.ins) d.text(pin.name, x + sz * 0.3f, Y(pin.y) + lbl, small, muted, font);
                for (const SchPin& pin : n.outs) d.text(pin.name, x + w - sz * 0.3f, Y(pin.y) + lbl, small, muted, font, 2);
                break;
            }
            default:
                break;
        }
    }
}

int schematic_hit(const Schematic& s, float x, float y) {
    for (size_t i = 0; i < s.nodes.size(); ++i) {
        const SchNode& n = s.nodes[i];
        if (x >= n.x && x < n.x + n.w && y >= n.y && y < n.y + n.h) return static_cast<int>(i);
    }
    return -1;
}

int schematic_step(const Schematic& s, int from, int dx, int dy) {
    if (s.nodes.empty()) return -1;
    if (from < 0 || static_cast<size_t>(from) >= s.nodes.size()) return 0;
    const SchNode& a = s.nodes[static_cast<size_t>(from)];
    const float ax = a.x + a.w / 2, ay = a.y + a.h / 2;
    int best = -1;
    float best_cost = 1e30f;
    for (size_t i = 0; i < s.nodes.size(); ++i) {
        if (static_cast<int>(i) == from) continue;
        const SchNode& b = s.nodes[i];
        const float bx = b.x + b.w / 2 - ax, by = b.y + b.h / 2 - ay;
        const float along = bx * static_cast<float>(dx) + by * static_cast<float>(dy);
        if (along <= 0) continue;
        const float across = std::fabs(bx * static_cast<float>(dy) - by * static_cast<float>(dx));
        const float cost = along + across * 2;
        if (cost < best_cost) best_cost = cost, best = static_cast<int>(i);
    }
    return best;
}

std::string schematic_dump(const Schematic& s) {
    std::string out = "schematic " + s.shown + ": " + std::to_string(s.nodes.size()) + " nodes " + std::to_string(s.wires.size()) + " wires " + std::to_string(s.stubs.size()) + " stubs";
    static const char* const kKind[] = {"in", "out", "inout", "cell", "sub", "const"};
    for (const SchNode& n : s.nodes) {
        out += "\n" + std::string(kKind[n.kind]) + " " + (n.label.empty() ? n.type : n.label) + (n.name.empty() ? "" : " " + n.name) + " (";
        for (size_t k = 0; k < n.ins.size(); ++k) out += (k ? " " : "") + n.ins[k].name + (n.ins[k].width > 1 ? ":" + std::to_string(n.ins[k].width) : "");
        out += " -> ";
        for (size_t k = 0; k < n.outs.size(); ++k) out += (k ? " " : "") + n.outs[k].name + (n.outs[k].width > 1 ? ":" + std::to_string(n.outs[k].width) : "");
        out += ")";
    }
    auto pin_name = [&](int node, int pin, bool out_pin) {
        const SchNode& n = s.nodes[static_cast<size_t>(node)];
        const std::string who = !n.name.empty() ? n.name : n.label;
        const std::vector<SchPin>& ps = out_pin ? n.outs : n.ins;
        return who + "." + (static_cast<size_t>(pin) < ps.size() ? ps[static_cast<size_t>(pin)].name : "?");
    };
    for (const SchWire& w : s.wires)
        out += "\nwire " + pin_name(w.from, w.from_pin, true) + " -> " + pin_name(w.to, w.to_pin, false) + (w.net.empty() ? "" : " " + w.net) + (w.slice.empty() ? "" : " " + w.slice) +
               (w.width > 1 ? " :" + std::to_string(w.width) : "");
    for (const SchStub& st : s.stubs) out += "\nstub " + pin_name(st.node, st.pin, st.out) + " " + st.net;
    return out;
}

}  // namespace blit
