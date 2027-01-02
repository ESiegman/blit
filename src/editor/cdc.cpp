#include "cdc.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <unordered_map>

#include "strutil.hpp"

namespace blit {

namespace {

bool is_flop(const NlCell& c) { return c.type.starts_with("$") && c.type.find("dff") != std::string::npos; }

const NlConn* pin(const NlCell& c, std::string_view name) {
    for (const NlConn& k : c.conns)
        if (k.port == name) return &k;
    return nullptr;
}

struct FlopBit {
    size_t cell = 0;
    i64 clk = 0, d = 0, q = 0, arst = 0;  // (arst 0: none)
};

// "sync.meta[0].valid" is of sync.meta, as a netlist has it.
std::string whole_signal(const std::string& name) {
    const size_t dot = name.find('.');
    return name.substr(0, dot == std::string::npos ? dot : name.find_first_of(".[(", dot + 1));
}
std::string whole_clock(const std::string& name) { return name.ends_with("]") || name.ends_with(")") ? name.substr(0, name.find_last_of("[(")) : name; }

// What the sources say, found by a netlist's names.
class SourceNames {
public:
    SourceNames(const HdlIndex* ix, std::string top, const CdcSources* sources) : ix_(ix), top_(std::move(top)) {
        if (!sources) return;
        for (const CdcFound& f : sources->found) by_from_[{f.reset, whole_signal(f.from)}].push_back(&f);
    }
    // A name in the flattened design as a waiver has it: u_rx.meta is sync.meta.
    std::string of_module(const std::string& name) const {
        std::string signal;
        const HdlModule* m = ix_ ? hdl_path_signal(*ix_, top_ + "." + name, &signal) : nullptr;
        return m ? m->name + "." + signal : name;
    }
    std::vector<std::string> of_module(std::vector<std::string> names) const {
        for (std::string& n : names) n = of_module(n);
        return names;
    }
    // A crossing (or a reset in a clock) as they have it: one, or one for each field of a struct.
    std::vector<const CdcFound*> found(bool reset, const std::vector<std::string>& from, const std::vector<std::string>& to) const {
        std::vector<const CdcFound*> out;
        for (const std::string& a : from)
            if (const auto it = by_from_.find({reset, whole_signal(a)}); it != by_from_.end())
                for (const CdcFound* f : it->second)
                    if (std::ranges::find(out, f) == out.end() && std::ranges::any_of(to, [&](const std::string& b) { return reset ? whole_clock(b) == whole_clock(f->to) : whole_signal(b) == whole_signal(f->to); })) out.push_back(f);
        return out;
    }

private:
    const HdlIndex* ix_;
    std::string top_;
    std::map<std::pair<bool, std::string>, std::vector<const CdcFound*>> by_from_;
};

// What is to be accepted: each problem the sources have of it, else it by any of its names.
std::vector<CdcNames> problems_of(const std::vector<const CdcFound*>& found, const std::vector<std::string>& from, const std::vector<std::string>& to) {
    std::vector<CdcNames> out;
    for (const CdcFound* f : found)
        if (f->flagged) out.push_back({{f->from, f->to}});
    if (!out.empty()) return out;
    CdcNames any;
    for (const std::string& a : from)
        for (const std::string& b : to) any.emplace_back(a, b);
    return {std::move(any)};
}

}  // namespace

AcceptedFinding cdc_finding(bool reset, const std::string& from, const std::string& to) { return {reset ? Accepted::kReset : Accepted::kCrossing, from, to, {}, 0}; }

const Accepted* cdc_accepted_by(const AcceptedStore& store, bool reset, const CdcNames& names) {
    for (const auto& [from, to] : names)
        if (const Accepted* a = store.find(cdc_finding(reset, from, to))) return a;
    return nullptr;
}

std::vector<const Accepted*> cdc_accepted_by(const AcceptedStore& store, bool reset, const std::vector<CdcNames>& problems) {
    std::vector<const Accepted*> out;
    for (const CdcNames& p : problems) {
        const Accepted* a = cdc_accepted_by(store, reset, p);
        if (!a) return {};
        if (std::ranges::find(out, a) == out.end()) out.push_back(a);
    }
    return out;
}

CdcReport cdc_report(const Netlist& nl, const HdlIndex* ix, const CdcSources* from_sources) {
    CdcReport r;
    const NlModule* top = nullptr;
    for (const NlModule& m : nl.modules)
        if (m.top) top = &m;
    for (const NlModule& m : nl.modules)
        if (!top && !m.blackbox) top = &m;
    if (!top) {
        r.why = "no module in the netlist";
        return r;
    }
    const NlModule& m = *top;
    const NlNets nets(m);
    auto net_name = [&](i64 bit) {
        const NlNet* n = bit >= 2 ? nets.of(bit) : nullptr;
        return n ? n->name : bit == kBit0 ? std::string("0") : bit == kBit1 ? std::string("1") : "bit " + std::to_string(bit);
    };
    const SourceNames said(ix, m.name, from_sources);
    std::unordered_map<i64, std::vector<const NlNet*>> nets_of;  // (every name of a bit, yosys's own aside)
    for (const NlNet& n : m.nets)
        if (!n.hidden)
            for (const i64 b : n.bits)
                if (auto& all = nets_of[b]; b >= 2 && (all.empty() || all.back() != &n)) all.push_back(&n);
    auto names_of = [&](i64 bit) {
        std::vector<std::string> out;
        if (const auto it = nets_of.find(bit); it != nets_of.end())
            for (const NlNet* n : it->second) out.push_back(n->name);
        if (out.empty()) out.push_back(net_name(bit));
        return out;
    };
    // Flip-flops, a bit each; what drives each bit; what reads each bit.
    std::vector<FlopBit> flops;
    std::map<i64, size_t> flop_of_q;        // Q bit -> flop bit
    std::map<i64, size_t> comb_driver;      // a logic cell's output bit -> cell
    std::map<i64, std::vector<std::pair<size_t, std::string>>> loads;  // bit -> (cell, pin)
    for (size_t ci = 0; ci < m.cells.size(); ++ci) {
        const NlCell& c = m.cells[ci];
        for (const NlConn& k : c.conns)
            for (const i64 b : k.bits)
                if (k.dir != NlDir::kOut && b >= 2) loads[b].push_back({ci, k.port});
        if (is_flop(c)) {
            const NlConn* clk = pin(c, "CLK");
            const NlConn* d = pin(c, "D");
            const NlConn* q = pin(c, "Q");
            // (Its asynchronous reset: $adff's ARST; what yosys-slang makes
            // of one, $aldff's ALOAD (a load of a constant); $dffsr's CLR,
            // else SET, a bit each.)
            const NlConn* ar = pin(c, "ARST");
            if (!ar) ar = pin(c, "ALOAD");
            if (!ar) ar = pin(c, "CLR");
            if (!ar) ar = pin(c, "SET");
            if (!clk || clk->bits.empty() || !d || !q) continue;
            for (size_t k = 0; k < q->bits.size() && k < d->bits.size(); ++k) {
                const i64 arst = !ar || ar->bits.empty() ? 0 : ar->bits[k < ar->bits.size() ? k : 0];
                flops.push_back({ci, clk->bits[0], d->bits[k], q->bits[k], arst});
                flop_of_q[q->bits[k]] = flops.size() - 1;
            }
        } else {
            for (const NlConn& k : c.conns)
                if (k.dir == NlDir::kOut)
                    for (const i64 b : k.bits)
                        if (b >= 2) comb_driver[b] = ci;
        }
    }
    if (flops.empty()) {
        r.why = "no flip-flops in the design";
        return r;
    }
    std::unordered_map<i64, std::string> clocks;                // (each clock's bit, its name)
    std::unordered_map<i64, std::vector<size_t>> flops_fed_by;  // a D bit -> the flop bits
    for (size_t k = 0; k < flops.size(); ++k) {
        clocks.try_emplace(flops[k].clk, net_name(flops[k].clk));
        flops_fed_by[flops[k].d].push_back(k);
    }
    auto domain = [&](const FlopBit& f) -> const std::string& { return clocks.at(f.clk); };
    auto reg = [&](const FlopBit& f) { return net_name(f.q); };
    // A clock's or a reset's names, those before an inverter too: the sources name it there.
    auto names_behind = [&](i64 bit) {
        std::vector<std::string> out = names_of(bit);
        for (int n = 0; n < 64; ++n) {
            const auto c = comb_driver.find(bit);
            if (c == comb_driver.end()) break;
            const NlCell& cell = m.cells[c->second];
            const NlConn *a = pin(cell, "A"), *y = pin(cell, "Y");
            if (!a || !y || (cell.type != "$not" && cell.type != "$logic_not" && cell.type != "$pos" && cell.type != "$buf")) break;
            const size_t at = cell.type == "$logic_not" ? 0 : static_cast<size_t>(std::ranges::find(y->bits, bit) - y->bits.begin());
            if (at >= a->bits.size() || (cell.type == "$logic_not" && a->bits.size() != 1)) break;
            bit = a->bits[at];
            for (std::string& name : names_of(bit)) out.push_back(std::move(name));
        }
        return out;
    };
    // Domains.
    std::map<std::string, size_t> dom_at;
    for (const FlopBit& f : flops) {
        const std::string d = domain(f);
        auto [it, fresh] = dom_at.try_emplace(d, r.domains.size());
        if (fresh) r.domains.push_back({d, 0, {}});
        CdcDomain& x = r.domains[it->second];
        ++x.flops;
        if (x.registers.size() < 6 && std::ranges::find(x.registers, reg(f)) == x.registers.end()) x.registers.push_back(reg(f));
    }
    std::ranges::sort(r.domains, [](const CdcDomain& a, const CdcDomain& b) { return a.clock < b.clock; });
    // A bit's sources: the flip-flop bits reached back through logic (and
    // whether straight, or through a mux's select), stopping at flip-flops.
    struct Source {
        size_t flop;
        bool direct, select;
    };
    auto sources = [&](i64 start) {
        std::vector<Source> out;
        std::set<std::pair<i64, bool>> seen;
        std::vector<std::tuple<i64, bool, bool>> todo = {{start, true, false}};
        while (!todo.empty() && seen.size() < 20000) {
            const auto [b, direct, select] = todo.back();
            todo.pop_back();
            if (b < 2 || !seen.insert({b, select}).second) continue;
            if (const auto f = flop_of_q.find(b); f != flop_of_q.end()) {
                out.push_back({f->second, direct, select});
                continue;
            }
            const auto c = comb_driver.find(b);
            if (c == comb_driver.end()) continue;  // (an input of the design)
            const NlCell& cell = m.cells[c->second];
            for (const NlConn& k : cell.conns) {
                if (k.dir == NlDir::kOut) continue;
                const bool sel = select || ((cell.type == "$mux" || cell.type == "$pmux") && k.port == "S");
                for (const i64 x : k.bits) todo.push_back({x, false, sel});
            }
        }
        return out;
    };
    // (A flip-flop bit's loads: the flip-flops it feeds straight, alone.)
    auto feeds_only_flop = [&](const FlopBit& f, size_t* next) {
        const auto l = loads.find(f.q);
        if (l == loads.end() || l->second.size() != 1 || l->second[0].second != "D") return false;
        const auto fed = flops_fed_by.find(f.q);
        if (fed == flops_fed_by.end()) return false;
        const auto k = std::ranges::find_if(fed->second, [&](size_t x) { return domain(flops[x]) == domain(f); });
        if (k == fed->second.end()) return false;
        *next = *k;
        return true;
    };
    std::vector<std::vector<Source>> src(flops.size());
    for (size_t k = 0; k < flops.size(); ++k) src[k] = sources(flops[k].d);
    // The second (and later) stages of single-bit two-flop synchronizers: their outputs are synchronized.
    std::set<size_t> synced_out;
    for (size_t k = 0; k < flops.size(); ++k) {
        const FlopBit& f = flops[k];
        if (src[k].size() != 1 || !src[k][0].direct || domain(flops[src[k][0].flop]) == domain(f)) continue;
        size_t next = 0, at = k;
        while (feeds_only_flop(flops[at], &next) && synced_out.size() < flops.size()) {
            synced_out.insert(next);
            at = next;
        }
    }
    // Crossings, by the source register and the receiving one.
    struct Group {
        size_t from_cell, to_cell;
        std::set<i64> bits;
        bool logic = false, all_direct = true;
        std::vector<size_t> to_bits;
    };
    std::map<std::pair<size_t, size_t>, Group> groups;
    for (size_t k = 0; k < flops.size(); ++k) {
        const FlopBit& f = flops[k];
        for (const Source& s : src[k]) {
            const FlopBit& g = flops[s.flop];
            if (domain(g) == domain(f)) continue;
            Group& x = groups[{g.cell, f.cell}];
            x.from_cell = g.cell, x.to_cell = f.cell;
            if (x.bits.insert(f.q).second) x.to_bits.push_back(k);
            if (!s.direct) x.logic = true, x.all_direct = false;
        }
    }
    for (auto& [key, x] : groups) {
        const FlopBit& to = flops[x.to_bits.front()];
        size_t from_bit = 0;
        for (const Source& s : src[x.to_bits.front()])
            if (flops[s.flop].cell == x.from_cell) from_bit = s.flop;
        CdcCrossing c;
        c.from_domain = domain(flops[from_bit]), c.to_domain = domain(to);
        c.from_reg = reg(flops[from_bit]), c.to_reg = reg(to);
        // (A register's name without its bit: yosys names the net, the bits are its.)
        if (const NlNet* n = to.q >= 2 ? nets.of(to.q) : nullptr) c.to_reg = n->name;
        if (const NlNet* n = flops[from_bit].q >= 2 ? nets.of(flops[from_bit].q) : nullptr) c.from_reg = n->name;
        c.bits = static_cast<u32>(x.bits.size());
        c.logic = x.logic;
        std::string file;
        u32 line = 0, col = 0;
        if (netlist_src(m.cells[x.to_cell].src, &file, &line, &col)) c.file = file, c.line = line;
        // Stages: the receiving bit fed straight, then flip-flops in a row, each feeding only the next.
        u32 stages = 1;
        size_t at = x.to_bits.front(), next = 0;
        while (stages < 6 && feeds_only_flop(flops[at], &next)) ++stages, at = next;
        // What the sources say of it, by their rule; where they have no such crossing, its names by the same.
        const std::vector<std::string> from_names = said.of_module(names_of(flops[from_bit].q)), to_names = said.of_module(names_of(to.q));
        const std::vector<const CdcFound*> same = said.found(false, from_names, to_names);
        auto own = [](const std::string& name) { return name.substr(name.rfind('.') + 1); };
        CdcGray gray = same.empty() ? cdc_gray(own(c.from_reg), own(c.to_reg), [] { return false; }) : same[0]->gray;
        if (std::ranges::any_of(same, [](const CdcFound* f) { return f->gray == CdcGray::kNo; })) gray = CdcGray::kNo;
        // An enable synchronized into this domain: a select on its way in from a synchronizer's output.
        std::string enable;
        for (const size_t b : x.to_bits)
            for (const Source& s : src[b])
                if (s.select && synced_out.contains(s.flop) && domain(flops[s.flop]) == c.to_domain) enable = reg(flops[s.flop]);
        if (x.all_direct && stages >= 2 && c.bits == 1) {
            c.kind = CdcCrossing::kTwoFlop, c.stages = stages;
            c.what = std::to_string(stages) + "-flop synchronizer";
        } else if (x.all_direct && stages >= 2 && gray != CdcGray::kNo) {
            c.kind = CdcCrossing::kGray, c.stages = stages;
            c.what = std::string("Gray-coded (") + (gray == CdcGray::kMade ? "as it is made" : "by its name") + "), through " + std::to_string(stages) + "-flop synchronizers";
        } else if (!enable.empty()) {
            c.kind = CdcCrossing::kEnable;
            c.what = "taken in under an enable synchronized into this domain (" + enable + "): a handshake, or a mux that holds it";
        } else if (x.all_direct && stages >= 2) {
            c.what = std::to_string(c.bits) + " bits through " + std::to_string(stages) + "-flop synchronizers: they can arrive on different cycles unless only one changes at a time (Gray-code it, or take it in under a synchronized enable)";
        } else if (stages >= 2 && c.logic) {
            c.what = "flip-flops in a row, but logic between the domains before the first: it can catch a glitch (register it in its own domain first)";
        } else {
            c.what = "no synchronizer recognized" + std::string(c.logic ? ", and logic between the domains" : "");
        }
        if (c.kind == CdcCrossing::kNone) c.problems = problems_of(same, from_names, to_names);
        r.crossings.push_back(std::move(c));
    }
    std::ranges::sort(r.crossings, [](const CdcCrossing& a, const CdcCrossing& b) {
        const bool fa = a.kind == CdcCrossing::kNone, fb = b.kind == CdcCrossing::kNone;
        return std::tie(fb, a.to_domain, a.to_reg) < std::tie(fa, b.to_domain, b.to_reg);
    });
    // Asynchronous resets: the domains that use each; a reset synchronizer's flip-flops
    // (reset by it, fed a constant or the one before them) set aside.
    std::map<i64, std::vector<size_t>> by_reset;
    for (size_t k = 0; k < flops.size(); ++k)
        if (flops[k].arst >= 2) by_reset[flops[k].arst].push_back(k);
    for (const auto& [net, users] : by_reset) {
        std::set<size_t> rs;
        for (bool grew = true; grew;) {
            grew = false;
            for (const size_t k : users) {
                if (rs.contains(k)) continue;
                const i64 d = flops[k].d;
                const auto q = flop_of_q.find(d);
                if (d == kBit0 || d == kBit1 || (q != flop_of_q.end() && rs.contains(q->second))) rs.insert(k), grew = true;
            }
        }
        CdcReset x;
        x.net = net_name(net);
        std::set<std::string> direct, own_sync;
        for (const size_t k : users) {
            const std::string d = domain(flops[k]);
            if (std::ranges::find(x.domains, d) == x.domains.end()) x.domains.push_back(d);
            if (rs.contains(k)) own_sync.insert(d);
            else direct.insert(d);
        }
        // (The reset a synchronizer gives: driven by a flip-flop of the domain that uses it.)
        const auto drv = flop_of_q.find(net);
        for (const std::string& d : x.domains)
            if (drv != flop_of_q.end() && domain(flops[drv->second]) == d) x.synced.push_back(d);
        std::vector<std::string> bare;
        for (const std::string& d : direct)
            if (std::ranges::find(x.synced, d) == x.synced.end()) bare.push_back(d);
        if (drv != flop_of_q.end()) {
            x.what = "from a reset synchronizer in " + domain(flops[drv->second]);
        } else {
            x.what = comb_driver.contains(net) ? "made by logic" : "an input of the design";
        }
        if (!own_sync.empty()) {
            std::string s;
            for (const std::string& d : own_sync) s += (s.empty() ? "" : ", ") + d;
            x.what += "; it resets a reset synchronizer in " + s;
        }
        if (!bare.empty()) {
            x.flagged = true;
            std::string s;
            const std::vector<std::string> names = said.of_module(names_behind(net));
            for (const std::string& d : bare) {
                s += (s.empty() ? "" : ", ") + d;
                const auto user = std::ranges::find_if(users, [&](size_t k) { return domain(flops[k]) == d; });
                const std::vector<std::string> clock = names_behind(flops[*user].clk);
                x.bare.push_back({d, problems_of(said.found(true, names, clock), names, clock)});
            }
            x.what += "; released asynchronously in " + s + " (no reset synchronizer there): flip-flops can leave reset on different cycles";
        }
        r.resets.push_back(std::move(x));
    }
    return r;
}

}  // namespace blit
