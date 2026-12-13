#include "hdlnet.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <tuple>

namespace blit {

namespace {

// Where a flattened cell or net is: its instance's path inside the top
// ("" for the top's own), from yosys's names: "$flatten\u_a.u_cnt.$procdff$10"
// and "u_a.u_cnt.q" are in u_a.u_cnt.
std::string instance_of(std::string_view name) {
    if (name.starts_with("$flatten\\")) name.remove_prefix(9);
    if (name.starts_with('\\')) name.remove_prefix(1);
    // (the instance's path ends at the last dot before the cell's own name,
    // which may have dots of its own after a $: "$add$top.sv:2$4")
    const size_t own = name.find('$');
    const std::string_view head = own == std::string_view::npos ? name : name.substr(0, own);
    const size_t dot = head.rfind('.');
    return dot == std::string_view::npos ? std::string() : std::string(head.substr(0, dot));
}

std::string within(const std::string& top, const std::string& inst) { return inst.empty() ? top : top + "." + inst; }

// The signal's bits a list of bits has, as a part of it: "[0]", "[3:2]",
// "[3,1]"; empty if it has them all.
std::string part_of(const std::vector<i64>& signal, const std::set<i64>& have) {
    std::vector<size_t> at;
    for (size_t i = 0; i < signal.size(); ++i)
        if (have.contains(signal[i])) at.push_back(i);
    if (at.size() == signal.size()) return {};
    if (at.empty()) return {};
    const bool run = at.back() - at.front() + 1 == at.size();
    if (at.size() == 1) return "[" + std::to_string(at[0]) + "]";
    if (run) return "[" + std::to_string(at.back()) + ":" + std::to_string(at.front()) + "]";
    std::string s = "[";
    for (size_t k = at.size(); k-- > 0;) s += std::to_string(at[k]) + (k ? "," : "");
    return s + "]";
}

bool same_file(std::string_view a, std::string_view b) {
    if (a == b) return true;
    // (yosys's src is the path as it was handed the file: maybe relative)
    auto tail = [](std::string_view longer, std::string_view shorter) {
        return longer.size() > shorter.size() && longer.ends_with(shorter) && longer[longer.size() - shorter.size() - 1] == '/';
    };
    return tail(a, b) || tail(b, a);
}

}  // namespace

bool hdl_net_rows(const Netlist& nl, const std::string& name, const std::string& decl_file, u32 decl_line, u32 decl_col, std::vector<HdlNetRow>* out,
                  std::string* why) {
    out->clear();
    const NlModule* top = nullptr;
    for (const NlModule& m : nl.modules)
        if (!m.blackbox && (m.top || !top)) top = &m;
    if (!top) return *why = "the netlist has no module", false;
    const std::string top_name = top->shown.empty() ? top->name : top->shown.substr(0, top->shown.find(' '));
    // The signal's nets: one for each instance of its module, by its declaration.
    std::vector<const NlNet*> mine;
    for (const NlNet& n : top->nets) {
        if (n.hidden || n.src.empty()) continue;
        const std::string_view leaf = std::string_view(n.name).substr(n.name.rfind('.') == std::string::npos ? 0 : n.name.rfind('.') + 1);
        if (leaf != name) continue;
        std::string file;
        u32 line = 0, col = 0;
        if (!netlist_src(n.src, &file, &line, &col) || line != decl_line || (decl_col && col && col != decl_col) || !same_file(file, decl_file)) continue;
        mine.push_back(&n);
    }
    if (mine.empty()) return *why = name + " is not in the elaborated design (no instance of its module, or optimised away)", false;
    std::set<std::tuple<int, std::string, std::string, std::string, u32, u32>> seen;
    auto add = [&](HdlNetRow r) {
        if (seen.emplace(static_cast<int>(r.kind), r.instance, r.what, r.file, r.line, r.col).second) out->push_back(std::move(r));
    };
    for (const NlNet* n : mine) {
        std::set<i64> bits;
        for (const i64 b : n->bits)
            if (b >= 0) bits.insert(b);
        auto overlap = [&](const std::vector<i64>& v) {
            std::set<i64> have;
            for (const i64 b : v)
                if (bits.contains(b)) have.insert(b);
            return have;
        };
        const std::string here = instance_of(n->name);
        for (const NlCell& c : top->cells) {
            if (c.type == "$scopeinfo") continue;
            for (const NlConn& k : c.conns) {
                const std::set<i64> have = overlap(k.bits);
                if (have.empty()) continue;
                HdlNetRow r;
                r.kind = k.dir == NlDir::kIn ? HdlNetRow::kReads : HdlNetRow::kDrives;
                r.own = instance_of(c.name) == here;
                r.instance = within(top_name, instance_of(c.name));
                r.what = c.type;
                r.bits = part_of(n->bits, have);
                netlist_src(c.src, &r.file, &r.line, &r.col);
                if (k.dir == NlDir::kInOut) {
                    HdlNetRow rd = r;
                    rd.kind = HdlNetRow::kReads;
                    add(std::move(rd));
                }
                add(std::move(r));
            }
        }
        // (The design's own ports: an input drives it from outside, an output is read there.)
        for (const NlPort& p : top->ports) {
            const std::set<i64> have = overlap(p.bits);
            if (have.empty()) continue;
            HdlNetRow r;
            r.kind = p.dir == NlDir::kIn ? HdlNetRow::kDrives : HdlNetRow::kReads;
            r.instance = top_name;
            r.what = std::string(p.dir == NlDir::kIn ? "input " : p.dir == NlDir::kOut ? "output " : "inout ") + p.name;
            r.bits = part_of(n->bits, have);
            for (const NlNet& pn : top->nets)
                if (pn.name == p.name) netlist_src(pn.src, &r.file, &r.line, &r.col);
            add(std::move(r));
        }
        // (The other named nets of its bits: the same wire under other names, through ports and assigns.)
        for (const NlNet& o : top->nets) {
            if (&o == n || o.hidden || std::ranges::find(mine, &o) != mine.end()) continue;
            const std::set<i64> have = overlap(o.bits);
            if (have.empty()) continue;
            HdlNetRow r;
            r.kind = HdlNetRow::kWired;
            const std::string inst = instance_of(o.name);
            r.instance = within(top_name, inst);
            r.what = inst.empty() ? o.name : o.name.substr(inst.size() + 1);
            r.bits = part_of(n->bits, have);
            netlist_src(o.src, &r.file, &r.line, &r.col);
            add(std::move(r));
        }
    }
    std::ranges::stable_sort(*out, [](const HdlNetRow& a, const HdlNetRow& b) {
        return std::tie(a.kind, a.instance, a.file, a.line) < std::tie(b.kind, b.instance, b.file, b.line);
    });
    return true;
}

}  // namespace blit
