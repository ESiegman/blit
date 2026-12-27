#include "schematic.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <queue>
#include <set>
#include <span>
#include <tuple>

#include "hdlblocks.hpp"
#include "strutil.hpp"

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

// Whether a vendor's primitive is a register, by its type: Xilinx's FDRE and
// LDCE, Lattice's FD1P3AX and TRELLIS_FF, iCE40's SB_DFFE, Gowin's DFFR,
// Intel's dffeas.
bool primitive_flop(std::string_view type) {
    std::string t(type);
    for (char& c : t) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const std::string_view stem : {"fdre", "fdse", "fdce", "fdpe", "fdcp", "fdrse", "fd1", "fl1", "ldce", "ldpe", "ldcp", "ifs1", "ofs1", "trellis_ff", "sb_dff", "dff", "dlatch"})
        if (t.starts_with(stem)) return true;
    return false;
}

// A flop's label: what kind of register it is, from its type.
std::string flop_label(std::string_view t) {
    if (t.find("dlatch") != std::string_view::npos || t.find("DLATCH") != std::string_view::npos) return "LATCH";
    if (t.starts_with("$sr") || t.starts_with("$_SR")) return "SR";
    return "DFF";
}

bool clockish(std::string_view pin) { return pin == "CLK" || pin == "C" || pin == "CK" || pin == "clk"; }
bool resetish(std::string_view pin) {
    return pin == "SRST" || pin == "ARST" || pin == "CLR" || pin == "R" || pin == "ALOAD" || pin == "PRE" || pin == "CD" || pin == "PD" || pin == "LSR" || pin == "clrn";
}

// A pin's place in the drawn order: data first, then enables and resets, the clock last.
int pin_rank(std::string_view p) {
    if (clockish(p)) return 9;
    if (resetish(p)) return 8;
    if (p == "EN" || p == "E" || p == "CE" || p == "SP" || p == "ena") return 7;
    return 0;
}


bool clock_name(std::string_view net) {
    if (hdl_about_clock(net)) return false;
    const std::string n = str_lower(net);
    return n == "clk" || n == "clock" || n.starts_with("clk_") || n.ends_with("_clk") || n == "aclk" || (n.starts_with("clk") && n.size() <= 5);
}
bool reset_name(std::string_view net) {
    if (hdl_about_clock(net)) return false;
    const std::string n = str_lower(net);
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

namespace {

// Each bit's driving cell in a module.
std::map<i64, size_t> cell_drivers(const NlModule& m) {
    std::map<i64, size_t> drv;
    for (size_t i = 0; i < m.cells.size(); ++i)
        for (const NlConn& c : m.cells[i].conns)
            if (c.dir == NlDir::kOut)
                for (const i64 b : c.bits)
                    if (b >= 0) drv[b] = i;
    return drv;
}

}  // namespace

std::vector<bool> schematic_cone(const NlModule& m, const std::vector<i64>& roots, u32 depth) {
    const std::map<i64, size_t> drv = cell_drivers(m);
    std::vector<bool> in(m.cells.size(), false);
    std::vector<i64> bits = roots;
    for (u32 level = 0; level < depth && !bits.empty(); ++level) {
        std::vector<i64> next;
        for (const i64 b : bits) {
            const auto it = drv.find(b);
            if (it == drv.end() || in[it->second]) continue;
            in[it->second] = true;
            for (const NlConn& c : m.cells[it->second].conns)
                if (c.dir != NlDir::kOut) next.insert(next.end(), c.bits.begin(), c.bits.end());
        }
        bits = std::move(next);
    }
    return in;
}

void schematic_cone_behind(const NlModule& m, size_t cell, std::vector<bool>* cone) {
    if (cell >= m.cells.size()) return;
    cone->resize(m.cells.size(), false);
    (*cone)[cell] = true;
    const std::map<i64, size_t> drv = cell_drivers(m);
    for (const NlConn& c : m.cells[cell].conns)
        if (c.dir != NlDir::kOut)
            for (const i64 b : c.bits)
                if (const auto it = drv.find(b); it != drv.end()) (*cone)[it->second] = true;
}

bool schematic_build(const Netlist& nl, const NlModule& m, const SchOptions& opt, const DiagramStyle& style, Schematic* out, std::string* why) {
    Schematic& s = *out;
    s = Schematic{};
    s.module = m.name, s.shown = m.shown;
    const DiagramFont& font = *style.font;
    const float sz = style.size, small = sz * 0.8f;
    const float pitch = sz * 1.5f, pad = sz * 0.6f;

    const NlNets named(m);
    // Where each bit is driven from: a node's out pin, and the bit's place in it.
    struct Drive {
        int node = -1, pin = 0;
        size_t at = 0;
    };
    // (Several drive a bit of a tri-state bus, each with a wire to what takes it.)
    std::map<i64, std::vector<Drive>> driver;
    std::map<std::pair<int, int>, const std::vector<i64>*> driven;  // an out pin's bits
    // The pins that take bits: a node's in pin, and its bits.
    struct Load {
        int node, pin;
        const std::vector<i64>* bits;
        std::string pin_name;
    };
    std::vector<Load> loads;
    // (a cone: the bits its cells take and drive; those driven by the cells left out)
    const std::vector<bool>* only = opt.cells && opt.cells->size() == m.cells.size() ? opt.cells : nullptr;
    std::set<i64> kept_in, kept_out, cut;
    if (only)
        for (size_t i = 0; i < m.cells.size(); ++i)
            for (const NlConn& c : m.cells[i].conns)
                for (const i64 b : c.bits) {
                    if (b < 0) continue;
                    if (c.dir == NlDir::kOut) ((*only)[i] ? kept_out : cut).insert(b);
                    else if ((*only)[i]) kept_in.insert(b);
                }

    for (size_t i = 0; i < m.ports.size(); ++i) {
        const NlPort& p = m.ports[i];
        if (only && !std::ranges::any_of(p.bits, [&](i64 b) { return p.dir == NlDir::kOut ? kept_out.contains(b) : kept_in.contains(b); })) continue;
        SchNode n;
        n.kind = p.dir == NlDir::kIn ? SchNode::kIn : p.dir == NlDir::kOut ? SchNode::kOut : SchNode::kInOut;
        n.sym = SchNode::kPort;
        n.name = n.label = p.name;
        n.index = static_cast<i64>(i);
        n.src = m.src;
        const u32 w = static_cast<u32>(p.bits.size());
        if (const NlNet* net = named.of(p.bits.empty() ? 0 : p.bits[0]); net) n.src = net->src;
        const int me = static_cast<int>(s.nodes.size());
        if (p.dir != NlDir::kOut) {  // (drives what it is wired to inside)
            n.outs.push_back({p.name, w, true});
            driven[{me, 0}] = &p.bits;
            for (size_t b = 0; b < p.bits.size(); ++b)
                if (p.bits[b] >= 0) driver[p.bits[b]].push_back({me, 0, b});
        }
        if (p.dir != NlDir::kIn) n.ins.push_back({p.name, w, false});
        s.nodes.push_back(std::move(n));
        if (p.dir != NlDir::kIn) loads.push_back({me, 0, &m.ports[i].bits, p.name});
    }
    for (size_t i = 0; i < m.cells.size(); ++i) {
        if (only && !(*only)[i]) continue;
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
            n.sym = primitive_flop(c.type) ? SchNode::kFlop : SchNode::kBox;
            n.label = c.type;
        } else {
            const SymOf so = sym_of(c.type);
            n.sym = so.sym;
            n.invert = so.invert;
            n.label = so.sym == SchNode::kFlop ? flop_label(c.type) : so.label;
            if (so.sym == SchNode::kBox) n.label = c.type.substr(1);
            // (A flop yosys named itself, $procdff$12: named by the register
            // it is, the net its Q drives, \count, its bit left out.)
            if (so.sym == SchNode::kFlop && n.name.empty())
                for (const NlConn& q : c.conns)
                    if (q.port == "Q" && !q.bits.empty())
                        if (const NlNet* net = named.of(q.bits[0]); net && !net->hidden) {
                            n.name = net->name.starts_with('\\') ? net->name.substr(1) : net->name;
                            if (const size_t b = n.name.find('['); b != std::string::npos && b > 0) n.name.resize(b);
                        }
        }
        // Its pins: data first, then enables and resets, the clock last; outputs in order.
        // (A primitive's that is no register by their names, I0 to I5: a netlist has them in any order.)
        std::vector<size_t> order(c.conns.size());
        for (size_t k = 0; k < order.size(); ++k) order[k] = k;
        if (n.kind == SchNode::kCell && n.sym == SchNode::kBox && !c.type.starts_with('$'))
            std::ranges::stable_sort(order, {}, [&](size_t k) {
                const std::string_view p = c.conns[k].port;
                const size_t stem = p.find_last_not_of("0123456789") + 1;
                return std::tuple(p.substr(0, stem), p.size(), p.substr(stem));
            });
        else
            std::ranges::stable_sort(order, {}, [&](size_t k) {  // (a module's own clk or ena is where its ports have it)
                const std::string_view p = c.conns[k].port;
                return n.sym != SchNode::kFlop && !p.empty() && p[0] >= 'a' ? 0 : pin_rank(p);
            });
        const int me = static_cast<int>(s.nodes.size());
        for (const size_t k : order) {
            const NlConn& conn = c.conns[k];
            const u32 w = static_cast<u32>(conn.bits.size());
            if (conn.dir == NlDir::kOut) {
                const int pin = static_cast<int>(n.outs.size());
                n.outs.push_back({conn.port, w, true});
                driven[{me, pin}] = &conn.bits;
                for (size_t b = 0; b < conn.bits.size(); ++b)
                    if (conn.bits[b] >= 0) driver[conn.bits[b]].push_back({me, pin, b});
            } else {
                const int pin = static_cast<int>(n.ins.size());
                n.ins.push_back({conn.port, w, false});
                loads.push_back({me, pin, &conn.bits, conn.port});
            }
        }
        s.nodes.push_back(std::move(n));
    }

    // A run of a node's pin's bits as the source names them: a port's by
    // its declared range ([8:1], or [0:7] counting up), a cell's from 0.
    auto part = [&](int node, size_t lo, size_t hi) {
        const SchNode& n = s.nodes[static_cast<size_t>(node)];
        if (n.sym != SchNode::kPort || n.index < 0) return range(lo, hi);
        const NlPort& p = m.ports[static_cast<size_t>(n.index)];
        const i64 a = p.upto ? p.offset + static_cast<i64>(p.bits.size()) - 1 - static_cast<i64>(hi) : p.offset + static_cast<i64>(hi);
        const i64 b = p.upto ? p.offset + static_cast<i64>(p.bits.size()) - 1 - static_cast<i64>(lo) : p.offset + static_cast<i64>(lo);
        return a == b ? "[" + std::to_string(a) + "]" : "[" + std::to_string(a) + ":" + std::to_string(b) + "]";
    };
    // What a run of bits is called: its net's name, with the bits of it they
    // are where not all; nets of a bit each, from the last to the first
    // (data[7:0]); "" where no net of a name has them.
    auto called = [&](std::span<const i64> run) -> std::string {
        const NlNet* net = run.empty() ? nullptr : named.of(run.front());
        if (!net || net->hidden || net->name.starts_with('$')) return {};
        if (const auto at = std::ranges::search(net->bits, run); !at.empty()) {
            const size_t lo = static_cast<size_t>(at.begin() - net->bits.begin());
            return net->name + (run.size() == net->bits.size() ? std::string() : range(lo, lo + run.size() - 1));
        }
        const NlNet* last = named.of(run.back());
        if (!last || last == net) return {};
        const size_t a = net->name.rfind('['), b = last->name.rfind('[');
        if (a == std::string::npos || b != a || net->name.find(']', a) + 1 != net->name.size() || last->name.find(']', b) + 1 != last->name.size() || net->name.compare(0, a, last->name, 0, b) != 0) return {};
        return last->name.substr(0, last->name.size() - 1) + ":" + net->name.substr(a + 1);
    };
    std::vector<size_t> wire_at;  // each wire's lowest bit of its driver's pin
    // Each load's bits in runs: from one driver's consecutive bits, or
    // constants. Each run has a row of the pin, the most significant first.
    for (const Load& ld : loads) {
        const std::vector<i64>& bits = *ld.bits;
        const size_t wire0 = s.wires.size(), stub0 = s.stubs.size();
        int runs = 0;
        size_t i = 0;
        while (i < bits.size()) {
            if (bits[i] < 0) {  // (constants: their value at the pin, into the bits they are of it)
                size_t j = i;
                std::vector<i64> run;
                while (j < bits.size() && bits[j] < 0) run.push_back(bits[j++]);
                s.stubs.push_back({ld.node, ld.pin, false, const_text(run) + (run.size() != bits.size() ? " \xE2\x86\x92 " + part(ld.node, i, j - 1) : std::string()), true, runs++});
                i = j;
                continue;
            }
            if (cut.contains(bits[i]) && !driver.contains(bits[i])) {  // (from a cell out of the cone: the net's name, and more behind it)
                size_t j = i;
                while (j < bits.size() && bits[j] >= 0 && cut.contains(bits[j]) && !driver.contains(bits[j])) ++j;
                const NlNet* net = named.of(bits[i]);
                std::string name = net ? net->name : std::string("net");
                // (some of a bus, a net a bit: from its last to its first, data[7:0])
                if (const std::string bus = j - i > 1 ? called(std::span(bits).subspan(i, j - i)) : std::string(); !bus.empty()) name = bus;
                if (name.starts_with('$')) name = "\xE2\x80\xA6";
                else name += " \xE2\x80\xA6";
                s.stubs.push_back({ld.node, ld.pin, false, name, false, runs++});
                i = j;
                continue;
            }
            // (undriven: left unwired; and a port that is both ways is not wired to itself)
            const auto drives = [&](i64 bit) {
                std::vector<Drive> by;
                if (const auto d = driver.find(bit); d != driver.end())
                    for (const Drive& x : d->second)
                        if (x.node != ld.node) by.push_back(x);
                return by;
            };
            const std::vector<Drive> by = drives(bits[i]);
            if (by.empty()) {
                ++i;
                continue;
            }
            size_t j = i + 1;
            while (j < bits.size() && bits[j] >= 0 && std::ranges::equal(by, drives(bits[j]), [&](const Drive& x, const Drive& y) { return x.node == y.node && x.pin == y.pin && y.at == x.at + (j - i); })) ++j;
            for (const Drive& d : by) {
                SchWire w;
                w.from = d.node, w.from_pin = d.pin, w.to = ld.node, w.to_pin = ld.pin;
                w.to_row = runs;
                w.width = static_cast<u32>(j - i);
                const u32 dw = s.nodes[static_cast<size_t>(w.from)].outs[static_cast<size_t>(w.from_pin)].width;
                if (w.width != dw) w.slice = part(w.from, d.at, d.at + (j - i) - 1);
                if (const NlNet* net = named.of(bits[i]); net && !net->hidden) w.net = net->name;
                s.wires.push_back(std::move(w));
                wire_at.push_back(d.at);
            }
            ++runs;
            i = j;
        }
        s.nodes[static_cast<size_t>(ld.node)].ins[static_cast<size_t>(ld.pin)].rows = static_cast<u32>(std::max(1, runs));
        for (size_t k = wire0; k < s.wires.size(); ++k) s.wires[k].to_row = runs - 1 - s.wires[k].to_row;
        for (size_t k = stub0; k < s.stubs.size(); ++k) s.stubs[k].row = runs - 1 - s.stubs[k].row;
    }

    // Clocks, resets and nets that drive many pins: stubs, not wires. What
    // clocks or resets something is told, and named, by the bits of the pin
    // each wire takes: one bit of a counter that clocks a register says
    // nothing of the rest of it.
    {
        std::map<std::pair<int, int>, std::vector<size_t>> by_driver;
        for (size_t k = 0; k < s.wires.size(); ++k) by_driver[{s.wires[k].from, s.wires[k].from_pin}].push_back(k);
        std::vector<bool> gone(s.wires.size(), false);
        std::set<std::tuple<int, int, int>> stubbed;  // (a tri-state bus's drivers have one stub at a pin together)
        for (const auto& [drv, ks] : by_driver) {
            const SchNode& dn = s.nodes[static_cast<size_t>(drv.first)];
            const std::vector<i64>& bits = *driven.at(drv);
            const std::string pin_name = dn.kind == SchNode::kIn || dn.kind == SchNode::kInOut ? dn.name : std::string();
            const std::string whole = !pin_name.empty() ? pin_name : called(bits);
            const std::string its_pin = (dn.name.empty() ? dn.label : dn.name) + "." + dn.outs[static_cast<size_t>(drv.second)].name;
            // (A run's own name: a port's by its declared bits, else its net's, else its driver's pin.)
            const auto name_of = [&](size_t k) {
                const SchWire& w = s.wires[k];
                if (w.slice.empty() && !whole.empty()) return whole;
                if (!pin_name.empty()) return pin_name + w.slice;
                const std::string own = called(std::span(bits).subspan(wire_at[k], w.width));
                return !own.empty() ? own : (!whole.empty() ? whole : its_pin) + w.slice;
            };
            std::map<std::pair<size_t, u32>, std::vector<size_t>> runs;  // the wires of the same bits
            for (const size_t k : ks) runs[{wire_at[k], s.wires[k].width}].push_back(k);
            const bool many = ks.size() > opt.stub_fanout;
            std::vector<std::string> names;
            size_t taken = 0;
            for (const auto& [run, rs] : runs) {
                bool clock = false, reset = false;
                for (const size_t k : rs) {
                    const SchNode& to = s.nodes[static_cast<size_t>(s.wires[k].to)];
                    // (a pin is a clock or a reset by its name on a register only: a blackbox's C or R may be anything)
                    const std::string& pin = to.ins[static_cast<size_t>(s.wires[k].to_pin)].name;
                    clock = clock || (to.sym == SchNode::kFlop && clockish(pin));
                    reset = reset || (to.sym == SchNode::kFlop && resetish(pin));
                }
                const std::string& net = !s.wires[rs.front()].net.empty() ? s.wires[rs.front()].net : pin_name;
                // (a net with no name is wired however it is used: a stub of it would say nothing)
                if (!many && (net.empty() || rs.size() < 2 || !(clock || reset || clock_name(net) || reset_name(net)))) continue;
                const std::string name = name_of(rs.front());
                names.push_back(name);
                taken += rs.size();
                for (const size_t k : rs) {
                    const SchWire& w = s.wires[k];
                    gone[k] = true;
                    if (stubbed.insert({w.to, w.to_pin, w.to_row}).second) s.stubs.push_back({w.to, w.to_pin, false, name, false, w.to_row});
                }
            }
            if (names.empty()) continue;
            // (The pin's own: all of it where all its wires are gone, else the parts that are.)
            std::string said = taken == ks.size() ? whole : std::string();
            if (said.empty() && std::ranges::all_of(names, [&](const std::string& n) { return n.starts_with(its_pin); })) said = its_pin;
            if (said.empty())
                for (size_t i = 0; i < names.size(); ++i) {
                    if (i == 3) {
                        said += ", \xE2\x80\xA6";
                        break;
                    }
                    said += (i ? ", " : "") + names[i];
                }
            s.stubs.push_back({drv.first, drv.second, true, std::move(said), false, 0, taken < ks.size()});
        }
        std::vector<SchWire> kept;
        for (size_t k = 0; k < s.wires.size(); ++k)
            if (!gone[k]) kept.push_back(std::move(s.wires[k]));
        s.wires = std::move(kept);
    }

    // Each node's size from its pins (a row for each run into one) and words.
    for (SchNode& n : s.nodes) {
        // (a multiplexer's select comes in at the bottom, where it is one run)
        if (n.sym == SchNode::kMux && n.ins.size() >= 2 && n.ins.back().rows == 1) n.ins.back().under = true;
        size_t in_rows = 0;
        for (const SchPin& p : n.ins) in_rows += p.rows;
        const size_t rows = std::max<size_t>({in_rows, n.outs.size(), 1});
        float w = 0, h = static_cast<float>(rows) * pitch + pad;
        switch (n.sym) {
            case SchNode::kPort:
                w = font.width(n.label, sz, true) + sz * 1.6f;
                h = std::max(sz * 1.6f, static_cast<float>(rows) * pitch);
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
                h = std::max(sz * 1.8f, static_cast<float>(rows) * pitch);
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
                if (!n.type.starts_with('$')) w = std::max(w, font.width(n.name, small));  // (a primitive's own name, under it, is long)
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
    auto word_of = [](const SchWire& w) { return !w.slice.empty() ? w.slice : w.width > 1 ? std::to_string(w.width) : std::string(); };
    // (room beside each node for the words at its pins: constants, stubs' names, buses' widths and parts)
    std::vector<float> room_l(s.nodes.size(), 0), room_r(s.nodes.size(), 0);
    for (const SchStub& st : s.stubs) {
        const SchNode& n = s.nodes[static_cast<size_t>(st.node)];
        if (!st.out && n.ins[static_cast<size_t>(st.pin)].under) continue;
        float& room = (st.out ? room_r : room_l)[static_cast<size_t>(st.node)];
        room = std::max(room, font.width(st.net, small) + sz * 1.6f);
    }
    for (const SchWire& w : s.wires) {
        const std::string word = word_of(w);
        if (word.empty() || s.nodes[static_cast<size_t>(w.to)].ins[static_cast<size_t>(w.to_pin)].under) continue;
        room_l[static_cast<size_t>(w.to)] = std::max(room_l[static_cast<size_t>(w.to)], font.width(word, small * 0.9f) + sz * 0.9f);
    }
    for (size_t i = 0; i < s.nodes.size(); ++i) {
        LayeredGraph::Node gn;
        gn.id = std::to_string(i);
        gn.w = s.nodes[i].w, gn.h = s.nodes[i].h;
        gn.end_room = std::max(room_l[i], room_r[i]);
        g.nodes.push_back(std::move(gn));
    }
    {
        std::map<std::pair<int, int>, size_t> edge_of;  // (one layered edge for each pair of nodes wired)
        for (const SchWire& w : s.wires) {
            if (w.from == w.to) continue;
            const auto [it, fresh] = edge_of.try_emplace({w.from, w.to}, g.edges.size());
            if (!fresh) continue;
            LayeredGraph::Edge e;
            e.from = w.from, e.to = w.to;
            g.edges.push_back(std::move(e));
        }
    }
    if (!diagram_layered(&g, style, why)) return false;
    // The module's inputs in a column of their own at the left, its outputs
    // in one at the right (past everything else and the words beside it),
    // as a schematic has them. One wired to a single pin near its own
    // height is moved level with it (its wire straight); then those in a
    // column are kept apart down it.
    auto run_at = [](const SchPin& p, int row) { return DiagramVec{p.x, p.y + (static_cast<float>(row) - static_cast<float>(p.rows - 1) / 2) * p.step}; };
    auto place = [&] {
        for (size_t i = 0; i < s.nodes.size(); ++i) {
            SchNode& n = s.nodes[i];
            n.x = g.nodes[i].x - n.w / 2, n.y = g.nodes[i].y - n.h / 2;
            const float top = n.sym == SchNode::kBox ? sz * 2.2f : n.sym == SchNode::kFlop ? sz * 0.3f : 0;
            // (the first `count` of its in pins down its side from y0, a row each run)
            auto place_ins = [&](float y0, float span, size_t count) {
                size_t total = 0, c = 0;
                for (size_t k = 0; k < count; ++k) total += n.ins[k].rows;
                const float step = span / static_cast<float>(std::max<size_t>(total, 1));
                for (size_t k = 0; k < count; ++k) {
                    SchPin& p = n.ins[k];
                    p.x = n.x - (n.sym == SchNode::kXor ? sz * 0.35f : 0), p.step = step;  // (an XOR's at its outer arc)
                    p.y = y0 + step * (static_cast<float>(c) + static_cast<float>(p.rows) / 2);
                    c += p.rows;
                }
            };
            if (n.sym == SchNode::kMux && !n.ins.empty() && n.ins.back().under) {  // (its select at the bottom, the data at its side)
                place_ins(n.y + n.h * 0.1f, n.h * 0.8f, n.ins.size() - 1);
                SchPin& sel = n.ins.back();
                sel.x = n.x + n.w / 2, sel.y = n.y + n.h * 0.9f, sel.step = 0;
            } else {
                place_ins(n.y + top, n.h - top, n.ins.size());
            }
            const float step = (n.h - top) / static_cast<float>(std::max<size_t>(n.outs.size(), 1));
            for (size_t k = 0; k < n.outs.size(); ++k) n.outs[k].x = n.x + n.w + (n.invert ? sz * 0.5f : 0), n.outs[k].y = n.y + top + step * (static_cast<float>(k) + 0.5f);
        }
    };
    {
        auto column = [&](SchNode::Kind kind, bool left) {
            std::vector<size_t> col;
            float edge = left ? 1e30f : -1e30f, widest = 0;
            for (size_t i = 0; i < s.nodes.size(); ++i) {
                const SchNode& n = s.nodes[i];
                if (n.kind == kind) {
                    col.push_back(i);
                    widest = std::max(widest, left ? n.w + room_r[i] : room_l[i]);
                } else if (left) {
                    if (n.kind != SchNode::kOut) edge = std::min(edge, g.nodes[i].x - n.w / 2 - room_l[i]);  // (an output is moved too)
                } else {
                    edge = std::max(edge, g.nodes[i].x + n.w / 2 + room_r[i]);
                }
            }
            if (col.empty() || std::fabs(edge) > 1e29f) return;
            // (their left sides in a line; the outputs' past the words at their own pins too)
            const float x0 = left ? edge - sz * 3 - widest : edge + std::max(sz * 3, widest + sz);
            for (const size_t i : col) g.nodes[i].x = x0 + s.nodes[i].w / 2;
        };
        column(SchNode::kIn, true);
        column(SchNode::kOut, false);
        place();
        std::vector<int> wired(s.nodes.size(), 0);
        std::vector<float> level(s.nodes.size(), 0);
        for (const SchWire& w : s.wires) {
            const DiagramVec a{0, s.nodes[static_cast<size_t>(w.from)].outs[static_cast<size_t>(w.from_pin)].y};
            const DiagramVec b = run_at(s.nodes[static_cast<size_t>(w.to)].ins[static_cast<size_t>(w.to_pin)], w.to_row);
            ++wired[static_cast<size_t>(w.from)], ++wired[static_cast<size_t>(w.to)];
            if (s.nodes[static_cast<size_t>(w.to)].kind == SchNode::kOut) ++wired[static_cast<size_t>(w.from)];  // (an input wired to an output: the output moves)
            level[static_cast<size_t>(w.from)] = b.y - a.y, level[static_cast<size_t>(w.to)] = a.y - b.y;
        }
        for (const SchNode::Kind kind : {SchNode::kIn, SchNode::kOut}) {
            std::vector<size_t> col;
            for (size_t i = 0; i < s.nodes.size(); ++i) {
                if (s.nodes[i].kind != kind) continue;
                col.push_back(i);
                if (wired[i] == 1 && std::fabs(level[i]) < sz * 1.2f) g.nodes[i].y += level[i];
            }
            std::ranges::stable_sort(col, [&](size_t a, size_t b) { return g.nodes[a].y < g.nodes[b].y; });
            float floor = -1e30f;
            for (const size_t i : col) {
                const float top = g.nodes[i].y - s.nodes[i].h / 2;
                if (top < floor) g.nodes[i].y += floor - top;
                floor = g.nodes[i].y + s.nodes[i].h / 2 + sz * 0.9f;
            }
        }
        place();
    }
    // The words at the pins, and each stub's short line.
    for (const SchStub& st : s.stubs) {
        const SchNode& n = s.nodes[static_cast<size_t>(st.node)];
        const SchPin& p = st.out ? n.outs[static_cast<size_t>(st.pin)] : n.ins[static_cast<size_t>(st.pin)];
        const DiagramVec at = st.out ? DiagramVec{p.x, p.y} : run_at(p, st.row);
        if (!st.out && p.under) {
            const float below = n.y + n.h;
            s.ticks.push_back({at, {at.x, below + sz * 1.0f}});
            s.labels.push_back({st.net, at.x - sz * 0.3f, below + sz * 1.0f, small, 2, st.value});
            continue;
        }
        if (st.over) {
            s.labels.push_back({st.net, at.x + sz * 0.3f, at.y - sz * 0.3f, small, 0, false});
            continue;
        }
        const float dir = st.out ? 1.f : -1.f;
        s.ticks.push_back({at, {at.x + dir * sz * 1.2f, at.y}});
        s.labels.push_back({st.net, at.x + dir * sz * 1.4f, at.y + sz * 0.3f, small, static_cast<u8>(st.out ? 0 : 2), st.value});
    }
    const size_t stub_labels = s.labels.size();
    for (const SchWire& w : s.wires) {
        const std::string word = word_of(w);
        if (word.empty()) continue;
        const SchNode& n = s.nodes[static_cast<size_t>(w.to)];
        const SchPin& p = n.ins[static_cast<size_t>(w.to_pin)];
        const DiagramVec at = run_at(p, w.to_row);
        if (p.under) s.labels.push_back({word, at.x - sz * 0.3f, n.y + n.h + sz * 1.0f, small * 0.9f, 2, false});
        else s.labels.push_back({word, at.x - sz * 0.3f, at.y - sz * 0.3f, small * 0.9f, 2, false});
    }

    // The wires. Each finds its way over a grid of lines (a line at every
    // pin's height, and others between) from what is drawn of its net so
    // far to its pin: through no box and no words, along no line another
    // net is on or too near (it may cross one), with as few corners as it
    // can. A net's wires so share what they can of their way, as a trunk.
    struct Rect {
        float x0, y0, x1, y1;
    };
    std::vector<Rect> walls;
    for (const SchNode& n : s.nodes)
        walls.push_back({n.x - sz * 0.5f - (n.sym == SchNode::kXor ? sz * 0.35f : 0), n.y - sz * 0.5f, n.x + n.w + (n.invert ? sz * 0.5f : 0) + sz * 0.5f, n.y + n.h + sz * 0.5f});
    auto label_box = [&](const SchLabel& l) {
        const float w = font.width(l.text, l.size), x0 = l.align == 2 ? l.x - w : l.x;
        return Rect{x0, l.y - l.size * 0.8f, x0 + w, l.y + l.size * 0.1f};
    };
    for (size_t i = 0; i < s.labels.size(); ++i) {
        const Rect r = label_box(s.labels[i]);
        // (a stub's words are on its pin's line; a wire's sit just over the wire)
        walls.push_back({r.x0 - sz * 0.25f, r.y0 - sz * 0.1f, r.x1 + sz * 0.25f, r.y1 + (i < stub_labels ? sz * 0.2f : sz * 0.1f)});
    }
    for (const auto& [a, b] : s.ticks) walls.push_back({std::min(a.x, b.x) - sz * 0.5f, std::min(a.y, b.y) - sz * 0.5f, std::max(a.x, b.x) + sz * 0.5f, std::max(a.y, b.y) + sz * 0.5f});

    const float grid = sz * 0.6f, apart = sz * 0.45f;
    Rect all{1e30f, 1e30f, -1e30f, -1e30f};
    for (const Rect& r : walls) all.x0 = std::min(all.x0, r.x0), all.y0 = std::min(all.y0, r.y0), all.x1 = std::max(all.x1, r.x1), all.y1 = std::max(all.y1, r.y1);
    if (walls.empty()) all = {0, 0, 0, 0};
    const float around = grid * (8 + static_cast<float>(std::min<size_t>(40, s.wires.size() / 3)));
    // The lines: every `grid`, and where a pin must be met exactly (one of the first too near one of those left out).
    auto lines_of = [&](float lo, float hi, std::vector<float> pins) {
        std::ranges::sort(pins);
        std::vector<float> got;
        for (const float p : pins)
            if (got.empty() || p - got.back() > 0.01f) got.push_back(p);
        const size_t exact = got.size();
        for (float v = lo; v <= hi; v += grid) {
            const auto it = std::lower_bound(got.begin(), got.begin() + static_cast<std::ptrdiff_t>(exact), v);
            const bool near_next = it != got.begin() + static_cast<std::ptrdiff_t>(exact) && *it - v < grid * 0.3f;
            const bool near_last = it != got.begin() && v - *(it - 1) < grid * 0.3f;
            if (!near_next && !near_last) got.push_back(v);
        }
        std::ranges::sort(got);
        return got;
    };
    std::vector<float> pin_xs, pin_ys;
    for (const SchWire& w : s.wires) {
        const SchPin& a = s.nodes[static_cast<size_t>(w.from)].outs[static_cast<size_t>(w.from_pin)];
        const SchPin& b = s.nodes[static_cast<size_t>(w.to)].ins[static_cast<size_t>(w.to_pin)];
        pin_ys.push_back(a.y);
        if (b.under) pin_xs.push_back(b.x);
        else pin_ys.push_back(run_at(b, w.to_row).y);
    }
    const std::vector<float> xs = lines_of(all.x0 - around, all.x1 + around, pin_xs), ys = lines_of(all.y0 - around, all.y1 + around, pin_ys);
    const int nx = static_cast<int>(xs.size()), ny = static_cast<int>(ys.size());
    const bool maze = !s.wires.empty() && static_cast<long long>(nx) * ny <= 3'000'000;  // (past that: each wire across and down, as it comes)
    auto index_of = [](const std::vector<float>& v, float at) {
        const auto it = std::lower_bound(v.begin(), v.end(), at - 0.015f);  // (lines_of drops a pin's line up to 0.01 past another's)
        return static_cast<int>(it - v.begin());
    };
    std::vector<u8> wall, close;
    std::vector<int> h_net, v_net, h_kept, v_kept;  // the net on the line right of (and under) each crossing; the net a pin's way out keeps
    std::vector<std::pair<int, int>> x_near, y_near;  // each line's neighbours too near to run beside
    if (maze) {
        const size_t cells = static_cast<size_t>(nx) * static_cast<size_t>(ny);
        wall.assign(cells, 0), close.assign(cells, 0);
        h_net.assign(cells, -1), v_net.assign(cells, -1), h_kept.assign(cells, -1), v_kept.assign(cells, -1);
        auto fill = [&](std::vector<u8>& into, const Rect& r) {
            const int i0 = static_cast<int>(std::upper_bound(xs.begin(), xs.end(), r.x0) - xs.begin()), i1 = static_cast<int>(std::lower_bound(xs.begin(), xs.end(), r.x1) - xs.begin());
            const int j0 = static_cast<int>(std::upper_bound(ys.begin(), ys.end(), r.y0) - ys.begin()), j1 = static_cast<int>(std::lower_bound(ys.begin(), ys.end(), r.y1) - ys.begin());
            for (int j = j0; j < j1; ++j)
                for (int i = i0; i < i1; ++i) into[static_cast<size_t>(j) * static_cast<size_t>(nx) + static_cast<size_t>(i)] = 1;
        };
        for (const Rect& r : walls) fill(wall, r), fill(close, {r.x0 - sz, r.y0 - sz, r.x1 + sz, r.y1 + sz});
        auto nears = [&](const std::vector<float>& v) {
            std::vector<std::pair<int, int>> got(v.size());
            for (int i = 0; i < static_cast<int>(v.size()); ++i) {
                int lo = i, hi = i;
                while (lo > 0 && v[static_cast<size_t>(i)] - v[static_cast<size_t>(lo - 1)] < apart) --lo;
                while (hi + 1 < static_cast<int>(v.size()) && v[static_cast<size_t>(hi + 1)] - v[static_cast<size_t>(i)] < apart) ++hi;
                got[static_cast<size_t>(i)] = {lo, hi};
            }
            return got;
        };
        x_near = nears(xs), y_near = nears(ys);
    }
    auto cell = [&](int ix, int iy) { return static_cast<size_t>(iy) * static_cast<size_t>(nx) + static_cast<size_t>(ix); };
    // May net `net` run along the line from crossing (ix, iy) right (or
    // down) to the next: no other net on it, on the same line just before
    // or after it, or on a line too near beside it.
    auto free_h = [&](int net, int ix, int iy) {
        const auto [j0, j1] = y_near[static_cast<size_t>(iy)];
        for (int j = j0; j <= j1; ++j) {
            for (int i = std::max(0, ix - 1); i <= std::min(nx - 2, ix + 1); ++i)
                if (const int o = h_net[cell(i, j)]; o >= 0 && o != net) return false;
            for (int i = ix; i <= ix + 1; ++i)
                if (const int o = h_kept[cell(i, j)]; o >= 0 && o != net) return false;
        }
        return true;
    };
    auto free_v = [&](int net, int ix, int iy) {
        const auto [i0, i1] = x_near[static_cast<size_t>(ix)];
        for (int i = i0; i <= i1; ++i) {
            for (int j = std::max(0, iy - 1); j <= std::min(ny - 2, iy + 1); ++j)
                if (const int o = v_net[cell(i, j)]; o >= 0 && o != net) return false;
            for (int j = iy; j <= iy + 1; ++j)
                if (const int o = v_kept[cell(i, j)]; o >= 0 && o != net) return false;
        }
        return true;
    };

    // Each wire's net (its driver's pin), and where its ends leave their
    // boxes: the first crossing out of the pin clear of everything.
    std::map<std::pair<int, int>, int> net_of;
    struct Net {
        int root = -1;
        std::vector<int> tree;        // the crossings its wires are on so far
        std::map<int, int> parent;    // each one's next towards the driver (-1: the root)
        std::vector<int> ends;        // where its wires leave the grid for their pins
    };
    std::vector<Net> nets;
    std::vector<int> wire_net(s.wires.size(), -1), wire_end(s.wires.size(), -1);
    enum { kEast, kWest, kSouth, kNorth };
    if (maze) {
        for (size_t k = 0; k < s.wires.size(); ++k) {
            const SchWire& w = s.wires[k];
            const SchPin& a = s.nodes[static_cast<size_t>(w.from)].outs[static_cast<size_t>(w.from_pin)];
            const auto [it, fresh] = net_of.try_emplace({w.from, w.from_pin}, static_cast<int>(nets.size()));
            if (fresh) {
                Net net;
                const int iy = index_of(ys, a.y);
                for (int ix = static_cast<int>(std::upper_bound(xs.begin(), xs.end(), a.x + 0.01f) - xs.begin()); ix < nx && iy < ny; ++ix)
                    if (!wall[cell(ix, iy)]) {
                        net.root = static_cast<int>(cell(ix, iy));
                        break;
                    }
                nets.push_back(std::move(net));
            }
            wire_net[k] = it->second;
            const SchPin& b = s.nodes[static_cast<size_t>(w.to)].ins[static_cast<size_t>(w.to_pin)];
            const DiagramVec at = run_at(b, w.to_row);
            if (b.under) {
                const int ix = index_of(xs, at.x);
                for (int iy = static_cast<int>(std::upper_bound(ys.begin(), ys.end(), at.y + 0.01f) - ys.begin()); iy < ny && ix < nx; ++iy)
                    if (!wall[cell(ix, iy)]) {
                        wire_end[k] = static_cast<int>(cell(ix, iy));
                        break;
                    }
            } else {
                const int iy = index_of(ys, at.y);
                for (int ix = static_cast<int>(std::lower_bound(xs.begin(), xs.end(), at.x - 0.01f) - xs.begin()) - 1; ix >= 0 && iy < ny; --ix)
                    if (!wall[cell(ix, iy)]) {
                        wire_end[k] = static_cast<int>(cell(ix, iy));
                        break;
                    }
            }
        }
        // (a pin's way out is its net's: another may cross it, not run into it)
        for (size_t k = 0; k < s.wires.size(); ++k) {
            const SchPin& b = s.nodes[static_cast<size_t>(s.wires[k].to)].ins[static_cast<size_t>(s.wires[k].to_pin)];
            if (wire_end[k] >= 0) (b.under ? v_kept : h_kept)[static_cast<size_t>(wire_end[k])] = wire_net[k];
        }
        for (size_t n = 0; n < nets.size(); ++n)
            if (nets[n].root >= 0) h_kept[static_cast<size_t>(nets[n].root)] = static_cast<int>(n);
    }

    // The search: from any crossing of the net's tree to the wire's end,
    // the cheapest way (its length, a corner and a crossing each costing
    // more; `strict`: off other nets' lines, else along them at a price).
    std::vector<float> cost;
    std::vector<u32> stamp;
    std::vector<u8> came;  // (the way it was going before each: 4, where it starts)
    u32 search_id = 0;
    long long work = 200'000'000;
    if (maze) cost.assign(wall.size() * 4, 0), stamp.assign(wall.size() * 4, 0), came.assign(wall.size() * 4, 4);
    const float corner = sz * 2.5f, crossing = sz * 1.2f;
    auto search = [&](int net, int end, int end_dir, bool strict) -> std::vector<int> {
        const Net& nt = nets[static_cast<size_t>(net)];
        ++search_id;
        using Item = std::pair<float, int>;
        std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
        const int ex = end % nx, ey = end / nx;
        const float root_x = xs[static_cast<size_t>(nt.root % nx)];
        auto ahead = [&](int c) { return std::fabs(xs[static_cast<size_t>(c % nx)] - xs[static_cast<size_t>(ex)]) + std::fabs(ys[static_cast<size_t>(c / nx)] - ys[static_cast<size_t>(ey)]); };
        auto start = [&](int c, int dir) {
            const size_t st = static_cast<size_t>(c) * 4 + static_cast<size_t>(dir);
            stamp[st] = search_id, cost[st] = 0, came[st] = 4;
            open.push({ahead(c), static_cast<int>(st)});
        };
        if (nt.tree.size() <= 1) {
            start(nt.root, kEast);  // (out of its pin, to the right)
        } else {
            for (const int c : nt.tree)
                for (int dir = 0; dir < 4; ++dir) start(c, dir);
        }
        int found = -1;
        long long steps = 0;
        while (!open.empty()) {
            const auto [f, st] = open.top();
            open.pop();
            const int c = st / 4, dir = st % 4;
            const float so_far = cost[static_cast<size_t>(st)];
            if (f > so_far + ahead(c) + 0.01f) continue;  // (a better way to it was found since)
            if (c == end) {
                found = st;
                break;
            }
            if (++steps > 1'500'000 || --work < 0 || (steps % 8192 == 0 && style.stop.stop_requested())) break;
            const int ix = c % nx, iy = c / nx;
            for (int to = 0; to < 4; ++to) {
                if ((to ^ 1) == dir) continue;  // (not back the way it came)
                const int jx = ix + (to == kEast ? 1 : to == kWest ? -1 : 0), jy = iy + (to == kSouth ? 1 : to == kNorth ? -1 : 0);
                if (jx < 0 || jy < 0 || jx >= nx || jy >= ny || wall[cell(jx, jy)]) continue;
                const bool across = to == kEast || to == kWest;
                const int lx = std::min(ix, jx), ly = std::min(iy, jy);
                float step = across ? xs[static_cast<size_t>(lx + 1)] - xs[static_cast<size_t>(lx)] : ys[static_cast<size_t>(ly + 1)] - ys[static_cast<size_t>(ly)];
                const float len = step;
                if (close[cell(jx, jy)]) step *= 1.5f;  // (rather not along a box's side)
                const bool clear = across ? free_h(net, lx, ly) : free_v(net, lx, ly);
                if (!clear) {
                    if (strict) continue;
                    step += sz * 8;
                }
                if (to != dir) step += corner;
                // (another net's line met square: crossed)
                if (across) {
                    const int up = jy > 0 ? v_net[cell(jx, jy - 1)] : -1, down = v_net[cell(jx, jy)];
                    if ((up >= 0 && up != net) || (down >= 0 && down != net)) step += crossing;
                } else {
                    const int left = jx > 0 ? h_net[cell(jx - 1, jy)] : -1, right = h_net[cell(jx, jy)];
                    if ((left >= 0 && left != net) || (right >= 0 && right != net)) step += crossing;
                    // (a net turns down as soon as it may: its wires share that as their trunk)
                    step += len * 0.04f * std::min(1.0f, std::fabs(xs[static_cast<size_t>(jx)] - root_x) / (sz * 60));
                }
                const int next = static_cast<int>(cell(jx, jy));
                if (next == end && to != end_dir) step += corner;
                const size_t ns = static_cast<size_t>(next) * 4 + static_cast<size_t>(to);
                const float total = so_far + step;
                if (stamp[ns] == search_id && cost[ns] <= total) continue;
                stamp[ns] = search_id, cost[ns] = total, came[ns] = static_cast<u8>(dir);
                open.push({total + ahead(next), static_cast<int>(ns)});
            }
        }
        std::vector<int> path;
        for (int st = found; st >= 0;) {
            const int c = st / 4, dir = st % 4, before = came[static_cast<size_t>(st)];
            path.push_back(c);
            if (before > 3) break;
            st = (c - (dir == kEast ? 1 : dir == kWest ? -1 : dir == kSouth ? nx : -nx)) * 4 + before;
        }
        std::ranges::reverse(path);
        return path;
    };
    // (Where the search cannot be made, or finds no way: across, down and across, or round under what is between.)
    auto plain = [&](size_t k) {
        SchWire& w = s.wires[k];
        const SchPin& a = s.nodes[static_cast<size_t>(w.from)].outs[static_cast<size_t>(w.from_pin)];
        const SchPin& bp = s.nodes[static_cast<size_t>(w.to)].ins[static_cast<size_t>(w.to_pin)];
        const DiagramVec b = run_at(bp, w.to_row);
        if (b.x > a.x + sz * 1.5f && !bp.under) {
            const float x = (a.x + b.x) / 2;
            w.pts = {{a.x, a.y}, {x, a.y}, {x, b.y}, b};
            return;
        }
        const float left = b.x - sz, right = a.x + sz;
        float under = std::max(a.y, b.y);
        for (const SchNode& n : s.nodes)
            if (n.x + n.w >= std::min(left, right) && n.x <= std::max(left, right)) under = std::max(under, n.y + n.h);
        under += sz;
        if (bp.under) w.pts = {{a.x, a.y}, {right, a.y}, {right, under}, {b.x, under}, b};
        else w.pts = {{a.x, a.y}, {right, a.y}, {right, under}, {left, under}, {left, b.y}, b};
    };
    {
        // The shortest first (those forward before those back), so that the long go round them.
        std::vector<size_t> order(s.wires.size());
        std::vector<float> far(s.wires.size(), 0);
        for (size_t k = 0; k < order.size(); ++k) {
            order[k] = k;
            const SchWire& w = s.wires[k];
            const SchPin& a = s.nodes[static_cast<size_t>(w.from)].outs[static_cast<size_t>(w.from_pin)];
            const DiagramVec b = run_at(s.nodes[static_cast<size_t>(w.to)].ins[static_cast<size_t>(w.to_pin)], w.to_row);
            far[k] = std::fabs(b.x - a.x) + std::fabs(b.y - a.y) + (b.x < a.x ? 1e6f : 0);
        }
        std::ranges::stable_sort(order, [&](size_t x, size_t y) { return far[x] < far[y]; });
        for (const size_t k : order) {
            if (style.stop.stop_requested()) {
                *why = "stopped";
                return false;
            }
            SchWire& w = s.wires[k];
            const int n = wire_net[k], end = wire_end[k];
            if (!maze || n < 0 || end < 0 || nets[static_cast<size_t>(n)].root < 0) {
                plain(k);
                continue;
            }
            Net& nt = nets[static_cast<size_t>(n)];
            if (nt.tree.empty()) nt.tree.push_back(nt.root), nt.parent[nt.root] = -1;
            const SchPin& bp = s.nodes[static_cast<size_t>(w.to)].ins[static_cast<size_t>(w.to_pin)];
            const int end_dir = bp.under ? kNorth : kEast;
            std::vector<int> path;
            if (nt.parent.count(end)) path = {end};
            if (path.empty()) path = search(n, end, end_dir, true);
            if (path.empty()) path = search(n, end, end_dir, false);
            if (path.empty()) {
                plain(k);
                continue;
            }
            for (size_t i = 1; i < path.size(); ++i) {
                const int p = path[i - 1], c = path[i];
                if (p / nx == c / nx) h_net[static_cast<size_t>(std::min(p, c))] = n;
                else v_net[static_cast<size_t>(std::min(p, c))] = n;
                if (nt.parent.try_emplace(c, p).second) nt.tree.push_back(c);
            }
            nt.ends.push_back(end);
            // Its points: from its pin, back along the tree to the driver's.
            const SchPin& a = s.nodes[static_cast<size_t>(w.from)].outs[static_cast<size_t>(w.from_pin)];
            std::vector<DiagramVec> pts{run_at(bp, w.to_row)};
            for (int c = end, guard = nx * ny; c >= 0 && guard-- > 0;) {
                pts.push_back({xs[static_cast<size_t>(c % nx)], ys[static_cast<size_t>(c / nx)]});
                const auto up = nt.parent.find(c);
                c = up == nt.parent.end() ? -1 : up->second;
            }
            pts.push_back({a.x, a.y});
            std::ranges::reverse(pts);
            for (const DiagramVec& q : pts) {  // (its corners only)
                const size_t m2 = w.pts.size();
                if (m2 >= 2 && ((std::fabs(w.pts[m2 - 2].x - w.pts[m2 - 1].x) < 0.01f && std::fabs(w.pts[m2 - 1].x - q.x) < 0.01f) ||
                                (std::fabs(w.pts[m2 - 2].y - w.pts[m2 - 1].y) < 0.01f && std::fabs(w.pts[m2 - 1].y - q.y) < 0.01f)))
                    w.pts.back() = q;
                else if (m2 == 0 || std::fabs(w.pts.back().x - q.x) + std::fabs(w.pts.back().y - q.y) > 0.01f)
                    w.pts.push_back(q);
            }
        }
    }
    // Rippers: each part of a bus cut off at the corner where it turns off
    // the bus, the first crossing (from its pin back) that more than its own
    // wire goes through, or where nothing else goes with it, its first
    // corner past its driver's pin.
    if (maze) {
        std::vector<std::map<int, int>> through(nets.size());  // (each crossing: how many wires' ends are past it)
        for (size_t k = 0; k < s.wires.size(); ++k) {
            const int n = wire_net[k];
            if (n < 0 || wire_end[k] < 0 || s.wires[k].pts.empty()) continue;
            const Net& nt = nets[static_cast<size_t>(n)];
            for (int c = wire_end[k], guard = nx * ny; c >= 0 && guard-- > 0;) {
                ++through[static_cast<size_t>(n)][c];
                const auto up = nt.parent.find(c);
                c = up == nt.parent.end() ? -1 : up->second;
            }
        }
        for (size_t k = 0; k < s.wires.size(); ++k) {
            SchWire& w = s.wires[k];
            w.bus = s.nodes[static_cast<size_t>(w.from)].outs[static_cast<size_t>(w.from_pin)].width;
            const int n = wire_net[k];
            if (w.slice.empty() || w.bus <= 1 || n < 0 || wire_end[k] < 0 || w.pts.size() < 2) continue;
            const Net& nt = nets[static_cast<size_t>(n)];
            const std::map<int, int>& thr = through[static_cast<size_t>(n)];
            int branch = -1;
            for (int c = wire_end[k], guard = nx * ny; c >= 0 && guard-- > 0;) {
                if (const auto t = thr.find(c); t != thr.end() && t->second >= 2) {
                    branch = c;
                    break;
                }
                const auto up = nt.parent.find(c);
                c = up == nt.parent.end() ? -1 : up->second;
            }
            // (the corner at the branch, else the next one on towards the pin)
            size_t at = 1;
            if (branch >= 0) {
                const DiagramVec b{xs[static_cast<size_t>(branch % nx)], ys[static_cast<size_t>(branch / nx)]};
                at = 0;
                for (size_t i = 0; i + 1 < w.pts.size() && !at; ++i) {
                    const DiagramVec p = w.pts[i], q = w.pts[i + 1];
                    if (i > 0 && std::fabs(p.x - b.x) + std::fabs(p.y - b.y) < 0.01f) {
                        at = i;
                    } else if (std::fabs(q.x - b.x) + std::fabs(q.y - b.y) < 0.01f) {
                        at = i + 1;
                    } else if (b.x >= std::min(p.x, q.x) - 0.01f && b.x <= std::max(p.x, q.x) + 0.01f && b.y >= std::min(p.y, q.y) - 0.01f && b.y <= std::max(p.y, q.y) + 0.01f) {
                        at = i + 1;
                        // (on straight to its pin from there: no corner to cut, only the bus narrowing there)
                        if (at + 1 >= w.pts.size()) {
                            w.pts.insert(w.pts.begin() + static_cast<std::ptrdiff_t>(at), {b, b});
                            w.ripper = static_cast<int>(at);
                            at = 0;
                            break;
                        }
                    }
                }
            }
            if (at == 1 && w.pts.size() == 2 && branch < 0) {  // (straight from its driver, alone: narrowing a little way out)
                const DiagramVec a = w.pts[0], e = w.pts[1];
                const float len = std::fabs(e.x - a.x) + std::fabs(e.y - a.y);
                if (len > sz * 2) {
                    const DiagramVec mid{a.x + (e.x - a.x) / len * sz, a.y + (e.y - a.y) / len * sz};
                    w.pts.insert(w.pts.begin() + 1, {mid, mid});
                    w.ripper = 1;
                }
                continue;
            }
            if (at == 0 || at + 1 >= w.pts.size()) continue;
            const DiagramVec p = w.pts[at - 1], c = w.pts[at], q = w.pts[at + 1];
            const float len_in = std::fabs(c.x - p.x) + std::fabs(c.y - p.y), len_out = std::fabs(q.x - c.x) + std::fabs(q.y - c.y);
            const float r = std::min({sz * 0.7f, len_in * 0.5f, len_out * 0.5f});
            if (r < sz * 0.15f) continue;
            const DiagramVec din{(c.x - p.x) / len_in, (c.y - p.y) / len_in}, dout{(q.x - c.x) / len_out, (q.y - c.y) / len_out};
            if (std::fabs(din.x * dout.x + din.y * dout.y) > 0.5f) continue;  // (no turn there)
            w.pts[at] = {c.x - din.x * r, c.y - din.y * r};
            w.pts.insert(w.pts.begin() + static_cast<std::ptrdiff_t>(at) + 1, DiagramVec{c.x + dout.x * r, c.y + dout.y * r});
            w.ripper = static_cast<int>(at);
        }
    }

    // A dot where a net's wires part: a crossing of its tree three ways or more meet at.
    for (const Net& nt : nets) {
        std::map<int, int> ways;
        for (const auto& [c, p] : nt.parent)
            if (p >= 0) ++ways[c], ++ways[p];
        if (!nt.parent.empty()) ++ways[nt.root];
        std::vector<int> ends = nt.ends;
        std::ranges::sort(ends);
        ends.erase(std::unique(ends.begin(), ends.end()), ends.end());
        for (const int c : ends) ++ways[c];
        for (const auto& [c, n] : ways)
            if (n >= 3) s.dots.push_back({xs[static_cast<size_t>(c % nx)], ys[static_cast<size_t>(c / nx)]});
    }

    // The whole: every box, word and wire, from 0, 0.
    {
        Rect box{1e30f, 1e30f, -1e30f, -1e30f};
        auto take = [&](float x, float y) { box.x0 = std::min(box.x0, x), box.y0 = std::min(box.y0, y), box.x1 = std::max(box.x1, x), box.y1 = std::max(box.y1, y); };
        for (const SchNode& n : s.nodes) take(n.x - sz * 0.4f, n.y), take(n.x + n.w + sz * 0.6f, n.y + n.h);
        for (const SchLabel& l : s.labels) {
            const Rect r = label_box(l);
            take(r.x0, r.y0), take(r.x1, r.y1 + l.size * 0.2f);
        }
        for (const auto& [a, b] : s.ticks) take(a.x, a.y), take(b.x, b.y);
        for (const SchWire& w : s.wires)
            for (const DiagramVec& q : w.pts) take(q.x, q.y);
        if (box.x1 < box.x0) box = {0, 0, 0, 0};
        const float dx = -box.x0, dy = -box.y0;
        for (SchNode& n : s.nodes) {
            n.x += dx, n.y += dy;
            for (SchPin& p : n.ins) p.x += dx, p.y += dy;
            for (SchPin& p : n.outs) p.x += dx, p.y += dy;
        }
        for (SchLabel& l : s.labels) l.x += dx, l.y += dy;
        for (auto& [a, b] : s.ticks) a.x += dx, a.y += dy, b.x += dx, b.y += dy;
        for (SchWire& w : s.wires)
            for (DiagramVec& q : w.pts) q.x += dx, q.y += dy;
        for (DiagramVec& q : s.dots) q.x += dx, q.y += dy;
        s.w = box.x1 - box.x0, s.h = box.y1 - box.y0;
    }
    auto behind = [](const SchStub& st) { return st.net.ends_with("\xE2\x80\xA6"); };  // (fed from out of a cone)
    const size_t stubbed = static_cast<size_t>(std::ranges::count_if(s.stubs, [&](const SchStub& st) { return !st.value && !st.out && !behind(st); }));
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
    // Wires under the symbols; a bus thicker.
    for (const SchWire& w : s.wires) {
        if (w.pts.size() < 2) continue;
        const i32 step = s.nodes[static_cast<size_t>(w.from)].on_path;
        const bool on_path = step >= 0 && s.nodes[static_cast<size_t>(w.to)].on_path == step + 1;
        // (a part of a bus: the bus's width up to its ripper, the part's from there)
        auto stroke = [&](size_t from, size_t to, u32 width) {
            RasterPath path;
            path.move_to(X(w.pts[from].x), Y(w.pts[from].y));
            for (size_t k = from + 1; k <= to; ++k) path.line_to(X(w.pts[k].x), Y(w.pts[k].y));
            d.shape(std::move(path), {}, on_path ? accent : wire, width > 1 || on_path ? line * 2.4f : line, {}, RasterStroke::kButt);
        };
        const size_t last = w.pts.size() - 1;
        if (w.ripper > 0 && static_cast<size_t>(w.ripper) < last) {
            stroke(0, static_cast<size_t>(w.ripper), w.bus);
            stroke(static_cast<size_t>(w.ripper), last, w.width);
        } else {
            stroke(0, last, w.width);
        }
    }
    // Stubs: a short line from the pin. The words at the pins: a stub's net, a bus's width and part.
    for (const auto& [a, b] : s.ticks) {
        RasterPath path;
        path.move_to(X(a.x), Y(a.y));
        path.line_to(X(b.x), Y(b.y));
        d.shape(std::move(path), {}, wire, line);
    }
    for (const SchLabel& l : s.labels) d.text(l.text, X(l.x), Y(l.y), l.size, l.value ? muted : word, font, l.align);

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
                // (each pin's wire on to the curve of its back)
                for (const SchPin& pin : n.ins)
                    for (u32 r = 0; r < pin.rows; ++r) {
                        const float py = Y(pin.y) + (static_cast<float>(r) - static_cast<float>(pin.rows - 1) / 2) * pin.step, t = std::clamp((py - y) / h, 0.0f, 1.0f);
                        RasterPath in;
                        in.move_to(X(pin.x), py);
                        in.line_to(X(pin.x) + 2 * t * (1 - t) * w * 0.3f + line, py);
                        d.shape(std::move(in), {}, wire, pin.width > 1 ? line * 2.4f : line, {}, RasterStroke::kButt);
                    }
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
                const bool two = n.ins.size() == 3 && n.type != "$pmux";
                for (size_t k = 0; k < n.ins.size(); ++k) {  // (each input's select value; a select at the side by its name)
                    if (n.ins[k].under) continue;
                    d.text(two && k < 2 ? std::to_string(k) : n.ins[k].name, x + sz * 0.25f, Y(n.ins[k].y) + lbl, small * 0.85f, muted, font);
                }
                break;
            }
            case SchNode::kFlop: {
                d.text(n.label, x + w / 2, y + sz * 1.05f, small, muted, font, 1, true);
                // (The register it is, under it: its name, or its Q net's, as a box's instance is.)
                if (!n.name.empty()) d.text(n.name, x + w / 2, y + h + sz * 0.95f, small, muted, font, 1);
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

SchPlace schematic_place(const Schematic& s, float size, float density, float side) {
    const float margin = 2 * size, w = s.w + 2 * margin, h = s.h + 2 * margin;
    return {margin, std::min({density, side / std::max(1.0f, w), side / std::max(1.0f, h)}), density};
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
    if (from < 0 || static_cast<size_t>(from) >= s.nodes.size()) {  // (none yet: the one at the top left, whatever order the netlist has them in)
        size_t first = 0;
        auto leftmost = [&](const SchNode& n) { return std::ranges::none_of(s.nodes, [&](const SchNode& o) { return o.x + o.w <= n.x; }); };
        for (size_t i = 0; i < s.nodes.size(); ++i) {
            const SchNode &n = s.nodes[i], &f = s.nodes[first];
            if (leftmost(n) && (!leftmost(f) || n.y < f.y)) first = i;
        }
        return static_cast<int>(first);
    }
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
        // (To the right or left: in another column. One above or below it whose box is wider has its middle to a side too.)
        if (dx && b.x < a.x + a.w && a.x < b.x + b.w) continue;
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
               (w.width > 1 ? " :" + std::to_string(w.width) : "") + (w.ripper >= 0 ? " ripper" : "");
    for (const SchStub& st : s.stubs) out += "\nstub " + pin_name(st.node, st.pin, st.out) + " " + st.net + (st.over ? " over" : "");
    return out;
}

}  // namespace blit
