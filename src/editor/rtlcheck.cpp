#include "rtlcheck.hpp"

#include <algorithm>
#include <functional>
#include <optional>
#include <utility>

namespace blit {

namespace {

using Op = RtlExpr::Op;
using Kind = RtlStmt::Kind;
using Body = std::vector<RtlStmt>;

std::string key_of(const RtlExpr& s) { return s.path + s.part; }

// Whether one name is the other, or a field of it (s and s.valid).
bool same_or_field(std::string_view a, std::string_view b) {
    if (a.size() > b.size()) std::swap(a, b);
    return b.starts_with(a) && (b.size() == a.size() || b[a.size()] == '.');
}

// a, b and c
std::string listed(const std::vector<std::string>& names) {
    constexpr size_t kMost = 6;
    const size_t shown = names.size() > kMost + 1 ? kMost : names.size();
    std::string out;
    for (size_t i = 0; i < shown; ++i) out += (i == 0 ? "" : i + 1 == names.size() ? " and " : ", ") + names[i];
    if (shown < names.size()) out += " and " + std::to_string(names.size() - shown) + " more";
    return out;
}

void add_name(std::vector<std::string>* to, const std::string& name) {
    if (std::ranges::find(*to, name) == to->end()) to->push_back(name);
}

// Each signal an expression reads (what a call is given too, unless `known` alone).
void each_signal(const RtlExpr& e, bool known, const std::function<void(const RtlExpr&)>& f) {
    if (known && e.op == Op::kUnknown) return;
    if (e.op == Op::kSignal) f(e);
    for (const RtlExpr& k : e.kids) each_signal(k, known, f);
}

void each_assign(const Body& body, const std::function<void(const RtlStmt&)>& f) {
    for (const RtlStmt& s : body) {
        if (s.kind == Kind::kAssign) f(s);
        for (const RtlArm& a : s.arms) each_assign(a.body, f);
    }
}

bool any_call(const Body& body) {
    return std::ranges::any_of(body, [](const RtlStmt& s) { return s.kind == Kind::kCall || std::ranges::any_of(s.arms, [](const RtlArm& a) { return any_call(a.body); }); });
}

const RtlExpr* edge_in(const RtlExpr& e) {
    if (e.op == Op::kEdge) return &e;
    if (e.op == Op::kAnd)
        for (const RtlExpr& k : e.kids)
            if (const RtlExpr* x = edge_in(k)) return x;
    return nullptr;
}

const RtlExpr* edge_in(const RtlArm& a) { return a.when.size() == 1 ? edge_in(a.when[0]) : nullptr; }

struct Lit {
    RtlExpr on;
    bool inverted = false;
};

// A logic expression as one gate of signals, where it is one.
struct Gate {
    Op op = Op::kUnknown;      // kAnd or kOr, of two signals or more
    std::vector<Lit> of;
    bool logic = false;        // it is more than one gate, or chooses or decodes: it can glitch
    bool unknown = false;      // something in it cannot be told
    std::vector<std::string> from;  // (logic) what it is made of
    u32 line = 0, col = 0;     // where the gate, or that logic, is written
};

using Clocked = RtlClocked;
using Reset = RtlClocked::Reset;

struct Module {
    const RtlFile& file;
    const RtlModule& m;
    std::vector<HdlCheck>* out;

    struct Driver {
        RtlExpr value, target;
    };
    // What changes a signal, and when: while the clock is high, or low.
    struct Launch {
        std::string clock;
        bool while_high = false;
    };
    std::map<std::string, std::vector<Driver>> drivers;
    std::map<std::string, Launch> launches;
    std::set<std::string> stored;  // registers and latches (paths)
    std::vector<Clocked> clocked;
    std::set<std::pair<u32, u32>> said;  // (a clock's or a reset's logic: once)

    void say(u32 line, u32 col, std::string message) { out->push_back({line, col, std::move(message)}); }

    // ----------------------------------------------------------- gates

    const std::vector<Driver>* driver(const RtlExpr& s) const {
        if (const auto d = drivers.find(key_of(s)); d != drivers.end()) return &d->second;
        if (s.part.empty()) return nullptr;
        for (auto d = drivers.lower_bound(s.path); d != drivers.end() && d->first.starts_with(s.path); ++d) {  // (gclk[i], each of them)
            const RtlExpr& t = d->second.front().target;
            if (t.path == s.path && !t.part.empty() && !t.wide && !std::ranges::any_of(t.part, [](char c) { return c >= '0' && c <= '9'; })) return &d->second;
        }
        return nullptr;
    }

    void gate(const RtlExpr& e, bool inverted, bool follow, std::vector<std::string>* through, u32 line, u32 col, Gate* g) const {
        if (g->logic) return;
        auto fail = [&] {
            g->logic = true, g->line = line, g->col = col;
            g->from.clear();
            each_signal(e, false, [&](const RtlExpr& s) { add_name(&g->from, s.shown); });
        };
        switch (e.op) {
            case Op::kConst: return;
            case Op::kUnknown:
            case Op::kJoin:
            case Op::kEdge: g->unknown = true; return;
            case Op::kNot: return gate(e.kids[0], !inverted, follow, through, line, col, g);
            case Op::kAnd:
            case Op::kOr: {
                std::vector<const RtlExpr*> kids;
                for (const RtlExpr& k : e.kids)
                    if (k.op != Op::kConst) kids.push_back(&k);
                if (kids.size() > 1) {
                    const Op op = inverted == (e.op == Op::kAnd) ? Op::kOr : Op::kAnd;
                    if (g->op == Op::kUnknown) g->op = op, g->line = line, g->col = col;
                    if (g->op != op || std::ranges::any_of(kids, [](const RtlExpr* k) { return k->op == Op::kSignal && k->wide; })) return fail();
                }
                for (const RtlExpr* k : kids) gate(*k, inverted, follow, through, line, col, g);
                return;
            }
            case Op::kChoose:
                if (!rtl_reads_signal(e.kids[0])) {  // (by a parameter: one or the other, for good)
                    Gate a = *g, b = *g;
                    std::vector<std::string> was = *through;
                    gate(e.kids[1], inverted, follow, through, line, col, &a);
                    *through = std::move(was);
                    gate(e.kids[2], inverted, follow, through, line, col, &b);
                    *g = b.logic || a.of.empty() ? std::move(b) : std::move(a);
                    return;
                }
                [[fallthrough]];
            case Op::kOther: {
                std::set<std::string> of;
                const RtlExpr* one = nullptr;
                bool many = false;
                each_signal(e, true, [&](const RtlExpr& s) { of.insert(key_of(s)), many |= s.wide || s.moving, one = &s; });
                if (many || of.size() > 1) return fail();
                if (one) return gate(*one, inverted, follow, through, line, col, g);
                g->unknown = true;
                return;
            }
            case Op::kSignal: break;
        }
        if (e.moving) return fail();
        const std::string key = key_of(e);
        if (follow && !launches.contains(key) && !stored.contains(e.path) && std::ranges::find(*through, key) == through->end()) {
            if (const std::vector<Driver>* ds = driver(e)) {
                through->push_back(key);
                Gate first;
                for (size_t i = 0; i < ds->size(); ++i) {  // (each of its drivers: a generate's branches; one that can glitch, if any)
                    Gate x = *g;
                    std::vector<std::string> way = *through;
                    const Driver& d = (*ds)[i];
                    gate(d.value, inverted, follow, &way, d.target.line, d.target.col, &x);
                    if (i == 0 || (x.logic && !first.logic) || (x.op != Op::kUnknown && first.op == Op::kUnknown)) first = std::move(x);
                }
                *g = std::move(first);
                return;
            }
        }
        if (follow && !stored.contains(e.path) && !m.inputs.contains(e.path)) g->unknown = true;  // (an instance's output, or part of a whole)
        g->of.push_back({e, inverted});
    }

    Gate gate_of(const RtlExpr& e, bool follow, u32 line, u32 col) const {
        Gate g;
        std::vector<std::string> through;
        gate(e, false, follow, &through, line, col, &g);
        // (a & a: a)
        std::vector<Lit> of;
        for (Lit& l : g.of)
            if (std::ranges::none_of(of, [&](const Lit& x) { return key_of(x.on) == key_of(l.on) && x.inverted == l.inverted; })) of.push_back(std::move(l));
        g.of = std::move(of);
        if (g.of.size() < 2) g.op = Op::kUnknown;
        return g;
    }

    // A clock as the signal it comes from, and whether inverted on the way.
    std::optional<Lit> source(const RtlExpr& clock) const {
        const Gate g = gate_of(clock, true, 0, 0);
        if (g.logic || g.of.size() != 1) return std::nullopt;
        return g.of[0];
    }

    // ---------------------------------------------- what a process is

    static void rest_of(const RtlStmt& s, size_t from, std::vector<const Body*>* to) {
        for (size_t i = from; i < s.arms.size(); ++i) to->push_back(&s.arms[i].body);
    }

    // Its resets, from the condition of an if's branch taken in one.
    void resets_of(const RtlExpr& when, Clocked* c) const {
        const Gate g = gate_of(when, false, when.line, when.col);
        if (g.logic || g.op == Op::kAnd) c->reset_logic = &when;
        if (g.logic) return;
        for (const Lit& l : g.of) c->resets.push_back({l.on, !l.inverted});
    }

    std::optional<Clocked> clocked_of(const RtlProcess& p) const {
        if (p.timed) return std::nullopt;
        Clocked c;
        c.process = &p;
        std::vector<const RtlEvent*> edges;
        for (const RtlEvent& e : p.events)
            if (e.edge != RtlEvent::Edge::kNone) edges.push_back(&e);
        if (edges.empty()) {  // (its edge in an if: VHDL's)
            for (const RtlStmt& s : p.body) {
                if (s.kind != Kind::kIf) continue;
                const auto at = std::ranges::find_if(s.arms, [](const RtlArm& a) { return edge_in(a) != nullptr; });
                if (at == s.arms.end() || c.clock) continue;
                const RtlExpr* edge = edge_in(*at);
                c.clock = edge->kids[0], c.rising = edge->rising;
                c.at_edge.push_back(&at->body);
                for (auto a = s.arms.begin(); a != at; ++a) {
                    if (a->when.size() == 1) resets_of(a->when[0], &c);
                    c.in_reset.push_back(&a->body);
                }
                if (at != s.arms.begin()) c.choice = &s;
            }
            if (!c.clock) return std::nullopt;
            bool after = false;
            for (const RtlStmt& s : p.body) {  // (a reset after the clocked part, which only what it names has)
                if (s.kind != Kind::kIf || s.arms.empty()) continue;
                if (std::ranges::any_of(s.arms, [](const RtlArm& a) { return edge_in(a) != nullptr; })) {
                    after = true;
                } else if (after && s.arms.size() == 1 && s.arms[0].when.size() == 1) {
                    resets_of(s.arms[0].when[0], &c);
                    c.in_reset.push_back(&s.arms[0].body);
                }
            }
            return c;
        }
        auto edge_on = [&](const RtlExpr& s) {
            const auto e = std::ranges::find_if(edges, [&](const RtlEvent* x) { return key_of(x->on) == key_of(s); });
            return e == edges.end() ? nullptr : *e;
        };
        if (edges.size() == 1) {
            c.clock = edges[0]->on, c.rising = edges[0]->edge == RtlEvent::Edge::kRising;
            c.at_edge.push_back(&p.body);
            return c;
        }
        std::set<const RtlEvent*> used;
        const auto choice = std::ranges::find_if(p.body, [](const RtlStmt& s) { return s.kind == Kind::kIf; });
        if (choice == p.body.end()) return c;
        size_t k = 0;
        for (; k < choice->arms.size() && choice->arms[k].when.size() == 1; ++k) {
            const RtlExpr& when = choice->arms[k].when[0];
            const Gate g = gate_of(when, false, when.line, when.col);
            if (g.logic || g.of.empty() || !std::ranges::all_of(g.of, [&](const Lit& l) { return edge_on(l.on) != nullptr; })) break;
            if (used.size() + 1 >= edges.size()) break;  // (what is left is the clock)
            bool other_way = false;
            for (const Lit& l : g.of) {
                const RtlEvent* e = edge_on(l.on);
                const bool high = e->edge == RtlEvent::Edge::kRising;
                used.insert(e);
                c.resets.push_back({l.on, high});
                other_way |= high == l.inverted;
            }
            if (other_way && k == 0 && choice->arms.size() == 2 && choice->arms[1].when.empty()) {
                // (if (rst_n) q <= d; else q <= 0;: the reset is the else. With constants
                // only where the reset is not taken, its level is the wrong one.)
                const Body &a = choice->arms[0].body, &b = choice->arms[1].body;
                c.wrong_level = constants_only(a) && !constants_only(b);
                c.in_reset.push_back(c.wrong_level ? &a : &b);
                c.at_edge.push_back(c.wrong_level ? &b : &a);
                k = 2;
                break;
            }
            c.in_reset.push_back(&choice->arms[k].body);
        }
        if (k > 0) c.choice = &*choice;
        rest_of(*choice, k, &c.at_edge);
        for (const RtlEvent* e : edges)
            if (!used.contains(e)) {
                if (used.size() + 1 == edges.size()) c.clock = e->on, c.rising = e->edge == RtlEvent::Edge::kRising;
            }
        return c;
    }

    static bool constants_only(const Body& body) {
        bool any = false, signals = false;
        each_assign(body, [&](const RtlStmt& s) { any = true, signals |= std::ranges::any_of(s.reads, rtl_reads_signal); });
        return any && !signals;
    }

    // What each combinational process gives each signal.
    void drivers_of(const RtlProcess& p) {
        struct Given {
            std::vector<Driver> values;
            std::vector<RtlExpr> by;  // the conditions they are given by
        };
        std::map<std::string, Given> given;
        std::vector<const RtlExpr*> when;
        std::function<void(const Body&)> down = [&](const Body& body) {
            for (const RtlStmt& s : body) {
                if (s.kind == Kind::kAssign) {
                    for (const RtlExpr& t : s.targets) {
                        if (t.op != Op::kSignal || s.reads.empty()) continue;
                        Given& g = given[key_of(t)];
                        RtlExpr value = s.reads[0];
                        if (s.targets.size() > 1) value = {};  // ({a, b} = x;)
                        g.values.push_back({std::move(value), t});
                        for (const RtlExpr* w : when)
                            if (rtl_reads_signal(*w)) g.by.push_back(*w);
                    }
                    continue;
                }
                const size_t was = when.size();
                if (s.kind == Kind::kCase)
                    for (const RtlExpr& r : s.reads) when.push_back(&r);
                for (const RtlArm& a : s.arms) {
                    for (const RtlExpr& w : a.when) when.push_back(&w);  // (the branches after it are by it too)
                    down(a.body);
                }
                when.resize(was);
            }
        };
        down(p.body);
        for (auto& [key, g] : given) {
            std::vector<Driver>& to = drivers[key];
            if (g.by.empty()) {
                to.push_back(std::move(g.values.back()));  // (the last one stays)
                continue;
            }
            std::vector<RtlExpr> kids = std::move(g.by);
            for (const Driver& d : g.values) kids.push_back(d.value);
            to.push_back({rtl_make(Op::kOther, std::move(kids)), g.values.front().target});
        }
    }

    void read() {
        std::vector<const RtlProcess*> latches, logic;
        for (const RtlProcess& p : m.processes) {
            if (std::optional<Clocked> c = clocked_of(p)) {
                each_assign(p.body, [&](const RtlStmt& s) {
                    for (const RtlExpr& t : s.targets) stored.insert(t.path);
                });
                clocked.push_back(std::move(*c));
            } else if (!p.timed) {
                const bool latch = p.body.size() == 1 && p.body[0].kind == Kind::kIf && p.body[0].arms.size() == 1 && p.body[0].arms[0].when.size() == 1;
                (latch ? latches : logic).push_back(&p);
                if (latch)
                    each_assign(p.body, [&](const RtlStmt& s) {
                        for (const RtlExpr& t : s.targets) stored.insert(t.path);
                    });
            }
        }
        for (const RtlAssign& a : m.assigns)
            if (a.target.op == Op::kSignal) drivers[key_of(a.target)].push_back({a.value, a.target});
        for (const RtlProcess* p : logic) drivers_of(*p);
        // (when each register and latch changes: just after its clock's edge, or while its latch is open)
        for (const Clocked& c : clocked) {
            const std::optional<Lit> from = c.clock ? source(*c.clock) : std::nullopt;
            if (!from) continue;
            each_assign(c.process->body, [&](const RtlStmt& s) {
                for (const RtlExpr& t : s.targets) launches.insert_or_assign(key_of(t), Launch{key_of(from->on), c.rising != from->inverted});
            });
        }
        for (const RtlProcess* p : latches) {
            const RtlExpr& when = p->body[0].arms[0].when[0];
            const Gate g = gate_of(when, true, when.line, when.col);
            if (g.logic || g.of.size() != 1) continue;
            each_assign(p->body, [&](const RtlStmt& s) {
                for (const RtlExpr& t : s.targets) launches.insert_or_assign(key_of(t), Launch{key_of(g.of[0].on), !g.of[0].inverted});
            });
        }
    }

    // ---------------------------------------------------------- checks

    // clk & en where en only changes while clk is low (and the other three like it).
    bool holds_enable(const Gate& g) const {
        for (const Lit& clock : g.of) {
            const bool quiet_high = (g.op == Op::kAnd) == clock.inverted;  // (the level at which the gate shows nothing of the enable)
            const std::string name = key_of(clock.on);
            if (std::ranges::all_of(g.of, [&](const Lit& l) {
                    if (&l == &clock) return true;
                    const auto at = launches.find(key_of(l.on));
                    return at != launches.end() && at->second.clock == name && at->second.while_high == quiet_high;
                }))
                return true;
        }
        return false;
    }

    static std::vector<std::string> names_of(const Gate& g) {
        if (g.logic) return g.from;
        std::vector<std::string> names;
        for (const Lit& l : g.of) add_name(&names, l.on.shown);
        return names;
    }

    void check_clock(const RtlExpr& e, u32 line, u32 col, const std::string& shown) {
        const Gate g = gate_of(e, true, line, col);
        if (!g.logic && (g.of.size() < 2 || g.unknown || holds_enable(g))) return;
        if (!said.emplace(g.line, g.col).second) return;
        say(g.line, g.col, "Clock " + shown + " comes from logic of " + listed(names_of(g)) + ", which can glitch, and each glitch is a clock edge: use a clock enable, or a clock gate that holds its enable while the clock is active");
    }

    void check_reset(const RtlExpr& e, bool high, u32 line, u32 col, const std::string& shown) {
        const Gate g = gate_of(e, true, line, col);
        bool bad = g.logic || (g.of.size() > 1 && g.op != (high ? Op::kOr : Op::kAnd));
        for (size_t i = 0; !bad && i < g.of.size(); ++i)  // (two bits of one signal: a counter's, decoded)
            for (size_t k = 0; k < i; ++k) bad |= g.of[i].on.path == g.of[k].on.path;
        if (!bad || (g.unknown && !g.logic)) return;
        if (!said.emplace(g.line, g.col).second) return;
        say(g.line, g.col, "Asynchronous reset " + shown + " is decoded from " + listed(names_of(g)) + ", and a glitch there resets the registers: give the reset a register of its own, or reset synchronously");
    }

    void check_list(const RtlProcess& p) {
        if (p.list != RtlProcess::List::kGiven || p.timed) return;
        bool any = false;
        std::set<std::string> at_once;
        each_assign(p.body, [&](const RtlStmt& s) {
            for (const RtlExpr& t : s.targets) {
                any |= t.op == Op::kSignal;
                if (s.at_once) at_once.insert(t.path);
            }
        });
        if (!any) return;
        if (std::ranges::any_of(p.events, [](const RtlEvent& e) { return e.edge != RtlEvent::Edge::kNone; })) {
            for (const RtlEvent& e : p.events)
                if (e.edge == RtlEvent::Edge::kNone && e.on.op == Op::kSignal)
                    say(e.on.line, e.on.col, "Sensitivity list: " + e.on.shown + " has no edge, among others that do: this " + file.clocked + " runs at every change of it. Give it posedge or negedge, or take it out");
            return;
        }
        std::vector<std::string> missing;
        auto reads = [&](const RtlExpr& e) {
            each_signal(e, false, [&](const RtlExpr& s) {
                if (at_once.contains(s.path)) return;
                if (std::ranges::any_of(at_once, [&](const std::string& a) { return same_or_field(a, s.path); })) return;
                for (const RtlEvent& ev : p.events) {
                    const std::string& l = ev.on.path;
                    if (ev.on.op != Op::kSignal ? ev.on.op == Op::kUnknown && ev.on.shown == s.shown : l.size() <= s.path.size() && same_or_field(l, s.path)) return;
                }
                std::string name = s.shown.substr(0, s.path.size());
                add_name(&missing, name);
            });
        };
        std::function<void(const Body&)> down = [&](const Body& body) {
            for (const RtlStmt& s : body) {
                if (s.kind != Kind::kCall)
                    for (const RtlExpr& r : s.reads) reads(r);
                for (const RtlExpr& t : s.targets)
                    for (const RtlExpr& k : t.kids) reads(k);
                const bool clocked_if = std::ranges::any_of(s.arms, [](const RtlArm& a) { return edge_in(a) != nullptr; });
                for (const RtlArm& a : s.arms) {
                    if (const RtlExpr* edge = edge_in(a)) {  // (what is read at an edge need not be listed: its clock alone)
                        reads(edge->kids[0]);
                        break;
                    }
                    for (const RtlExpr& w : a.when) reads(w);
                    if (!clocked_if) down(a.body);  // (what an asynchronous reset loads: check_clocked says so)
                }
            }
        };
        down(p.body);
        if (missing.empty()) return;
        const bool one = missing.size() == 1;
        say(p.line, p.col, "Sensitivity list leaves out " + listed(missing) + ", which this " + file.clocked + " reads: a simulation does not see " + (one ? "it" : "them") +
                               " change, and the hardware does. Add " + (one ? "it" : "them") + ", or write " + file.list_all);
    }

    void check_clocked(const Clocked& c) {
        std::set<std::string> at_once;
        each_assign(c.process->body, [&](const RtlStmt& s) {
            if (s.at_once)
                for (const RtlExpr& t : s.targets) at_once.insert(t.path);
        });
        if (c.reset_logic)
            check_reset(*c.reset_logic, true, c.reset_logic->line, c.reset_logic->col, "of this " + file.clocked);
        else
            for (const Reset& r : c.resets) check_reset(r.on, r.high, r.on.line, r.on.col, r.on.shown);
        if (c.clock) check_clock(*c.clock, c.clock->line, c.clock->col, c.clock->op == Op::kSignal ? c.clock->shown : "of this " + file.clocked);
        if (c.resets.empty()) return;
        const std::string reset = c.resets[0].on.shown;
        if (c.wrong_level) {
            say(c.choice->line, c.choice->col, "Asynchronous reset " + reset + " starts when it goes " + (c.resets[0].high ? "high" : "low") + ", but is tested here for being " + (c.resets[0].high ? "low" : "high") +
                                                   ": the registers are cleared while it is released");
            return;
        }
        // A reset that loads a signal.
        std::vector<std::string> reset_too;
        bool all_known = true;
        for (const Body* b : c.in_reset) {
            all_known &= !any_call(*b);
            each_assign(*b, [&](const RtlStmt& s) {
                std::vector<std::string> from;
                for (const RtlExpr& r : s.reads)
                    each_signal(r, false, [&](const RtlExpr& x) {
                        if (!at_once.contains(x.path) && std::ranges::none_of(s.targets, [&](const RtlExpr& t) { return t.path == x.path; })) add_name(&from, x.shown);
                    });
                for (const RtlExpr& t : s.targets) add_name(&reset_too, t.path);
                if (!from.empty() && !s.targets.empty())
                    say(s.line, s.col, "Asynchronous reset " + reset + " loads " + s.targets[0].shown + " from " + listed(from) + ", which can change while the reset is held or as it ends: reset it to a constant");
            });
        }
        // Registers it leaves out, beside others it resets.
        if (!c.choice || !all_known || reset_too.empty()) return;
        std::vector<std::string> kept;
        for (const Body* b : c.at_edge)
            each_assign(*b, [&](const RtlStmt& s) {
                if (s.at_once) return;
                for (const RtlExpr& t : s.targets)
                    if (t.op == Op::kSignal && std::ranges::none_of(reset_too, [&](const std::string& r) { return same_or_field(r, t.path); })) add_name(&kept, t.shown.substr(0, t.path.size()));
            });
        if (kept.empty()) return;
        const bool one = kept.size() == 1;
        say(c.choice->line, c.choice->col, "Asynchronous reset " + reset + " leaves out " + listed(kept) + ", set in the same " + file.clocked + ": " + (one ? "it keeps its value" : "they keep their values") +
                                               " while " + reset + " is held, so the reset becomes " + (one ? "its" : "their") + " clock enable. Reset " + (one ? "it" : "them") + " too, or in a " + file.clocked + " without the reset");
    }

    // One reset, taken high in one process and low in another.
    void check_levels() {
        std::map<std::string, std::pair<bool, u32>> levels;
        for (const Clocked& c : clocked) {
            if (c.wrong_level || c.reset_logic) continue;
            for (const Reset& r : c.resets) {
                const auto [it, first] = levels.try_emplace(key_of(r.on), r.high, r.on.line);
                if (first || it->second.first == r.high) continue;
                say(r.on.line, r.on.col, "Asynchronous reset " + r.on.shown + " is taken when " + (r.high ? "high" : "low") + " here, and when " + (r.high ? "low" : "high") + " at line " + std::to_string(it->second.second) +
                                             ": one of the two holds its registers in reset while the other runs");
                break;
            }
        }
    }

    // The clocks and the resets it gives its instances.
    void check_instances(const std::string& path, const HdlIndex& ix, const HdlModule& me);
};

// Whether a module's port is a clock (or an asynchronous reset, *high its
// level), in its own processes or in an instance it hands it to.
struct Ports {
    const HdlIndex& ix;
    enum class Use : u8 { kNone, kClock, kResetHigh, kResetLow };
    std::map<std::pair<std::string, std::string>, Use> known;

    Use of(const HdlModule& m, const std::string& port) {
        const auto [it, first] = known.try_emplace({m.name, port}, Use::kNone);
        if (!first) return it->second;
        Use use = Use::kNone;
        if (m.clocks.contains(port)) {
            use = Use::kClock;
        } else if (const auto r = m.resets.find(port); r != m.resets.end()) {
            use = r->second ? Use::kResetHigh : Use::kResetLow;
        } else {
            for (const HdlInstance& in : m.instances) {
                each(in, [&](const std::string& to, const HdlConn& c, const HdlModule& child) {
                    if (use == Use::kNone && same_name(m, c.expr, port)) use = of(child, to);
                });
                if (use != Use::kNone) break;
            }
        }
        return known[{m.name, port}] = use;
    }

    static std::string lower(std::string s) {
        for (char& c : s) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
        return s;
    }
    static bool same_name(const HdlModule& m, const std::string& expr, const std::string& port) { return m.vhdl ? lower(expr) == port : expr == port; }

    // Each connection of an instance whose module is in the index, by its port's name there.
    template <class F>
    void each(const HdlInstance& in, F&& f) {
        const auto child = ix.modules.find(in.module);
        if (child == ix.modules.end()) return;
        const HdlModule& m = child->second;
        auto port = [&](const std::string& name) {
            return std::ranges::find_if(m.ports, [&](const HdlPort& p) { return p.name == name || lower(p.name) == name || (m.vhdl && p.name == lower(name)); });
        };
        for (size_t i = 0; i < in.conns.size(); ++i) {
            const HdlConn& c = in.conns[i];
            if (c.expr.empty()) continue;
            if (c.port.empty()) {
                if (i < m.ports.size()) f(m.ports[i].name, c, m);
            } else if (const auto p = port(c.port); p != m.ports.end()) {
                f(p->name, c, m);
            }
        }
        if (in.wildcard)  // (.*: each port left out, to the signal of its name)
            for (const HdlPort& p : m.ports)
                if (std::ranges::none_of(in.conns, [&](const HdlConn& c) { return c.port == p.name; })) f(p.name, HdlConn{p.name, p.name, in.at, in.at}, m);
    }
};

void Module::check_instances(const std::string& path, const HdlIndex& ix, const HdlModule& me) {
    Ports ports{ix, {}};
    for (const HdlInstance& in : me.instances) {
        if (in.at.file != path) continue;
        ports.each(in, [&](const std::string& to, const HdlConn& c, const HdlModule& child) {
            const Ports::Use use = ports.of(child, to);
            if (use == Ports::Use::kNone) return;
            const RtlExpr e = file.expr(m, c.expr);
            const std::string shown = e.op == Op::kSignal ? e.shown : in.name + "." + to;
            if (use == Ports::Use::kClock) check_clock(e, c.at.line, c.at.col, shown);
            else check_reset(e, use == Ports::Use::kResetHigh, c.at.line, c.at.col, shown);
        });
    }
}

}  // namespace

std::optional<RtlClocked> rtl_clocked(const RtlProcess& p) {
    static const RtlFile file;
    static const RtlModule none;
    return Module{file, none, nullptr, {}, {}, {}, {}, {}}.clocked_of(p);
}

void rtl_note_ports(const RtlFile& f, const std::map<std::string, HdlModule*>& modules) {
    for (const RtlModule& rm : f.modules) {
        const auto to = modules.find(rm.name);
        if (to == modules.end()) continue;
        for (const RtlProcess& p : rm.processes) {
            const std::optional<Clocked> c = rtl_clocked(p);
            if (!c) continue;
            if (c->clock) to->second->clocks.insert(c->clock->path);
            for (const Reset& r : c->resets) to->second->resets.try_emplace(r.on.path, r.high);
        }
    }
}

std::vector<HdlCheck> rtl_checks(const std::string& path, std::string_view text, const HdlIndex* ix) {
    std::vector<HdlCheck> out;
    HdlIndex own;
    if (!ix) own = hdl_index({{path, std::string(text)}}), ix = &own;
    const RtlFile f = vhdl_source_name(path) ? rtl_read_vhdl(text, ix) : rtl_read_verilog(text);
    for (const RtlModule& rm : f.modules) {
        Module m{f, rm, &out, {}, {}, {}, {}, {}};
        m.read();
        for (const RtlProcess& p : rm.processes) m.check_list(p);
        for (const Clocked& c : m.clocked) m.check_clocked(c);
        m.check_levels();
        if (const auto me = ix->modules.find(rm.name); me != ix->modules.end()) m.check_instances(path, *ix, me->second);
    }
    std::ranges::stable_sort(out, [](const HdlCheck& a, const HdlCheck& b) { return a.line != b.line ? a.line < b.line : a.col < b.col; });
    return out;
}

}  // namespace blit
