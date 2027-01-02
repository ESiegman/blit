#include "cdcsource.hpp"

#include <algorithm>
#include <cctype>
#include <deque>
#include <functional>
#include <optional>
#include <set>
#include <utility>

#include "hdlexpr.hpp"
#include "rtlcheck.hpp"
#include "rtlwidth.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

using Op = RtlExpr::Op;
using Kind = RtlStmt::Kind;
using Body = std::vector<RtlStmt>;

constexpr size_t kMostInstances = 4000;
constexpr int kDeepest = 300;  // (of logic followed back)

// A signal of the design, wherever in it: its net, the field of it, the part.
struct Ref {
    u32 net = 0;
    std::string rest, part;  // ".valid", "[3]"
    bool moving = false;     // (its part is chosen by another signal)
};

struct Net {
    std::string name;           // from the top down: "u_rx.state"
    std::string module, local;  // the module it is declared in, its name there
    bool input = false;         // an input of the design
    std::vector<u32> writes;
    struct Read {
        u32 write = 0;          // what reads it
        bool straight = false;  // as the whole of its value, with no logic
        std::string rest, part;
    };
    std::vector<Read> reads;
    std::vector<u32> boxes;     // instances it goes to whose module has no source here
};

struct Clocking {
    std::optional<Ref> clock;
    std::vector<Ref> resets;
    std::vector<std::string> reset_names;  // (as its process writes them)
    std::vector<HdlPlace> reset_at;        // (where)
    int domain = -1;                       // in Design::domains
};

struct Write {
    enum Kind : u8 { kWire, kFlop } kind = kWire;
    u32 inst = 0;  // the instance its value is read in
    Ref to;
    std::string module, local;  // the target as its process writes it
    const RtlExpr* value = nullptr;
    std::vector<const RtlExpr*> conds;
    u32 clocking = 0;  // (kFlop)
    HdlPlace at;
};

struct Inst {
    const HdlModule* hdl = nullptr;
    const RtlModule* rtl = nullptr;
    const RtlFile* file = nullptr;
    const std::string* path = nullptr;
    std::string at;  // "u_rx." (a top's: "")
    std::map<std::string, Ref> bound;  // its signals, those of its parent's given to its ports too
    std::map<std::string, u64> values;  // its parameters'
    bool bench = false;  // a testbench's own logic: not hardware
};

struct Domain {
    std::string name;
    std::set<std::string> roots;  // the clocks it is made from
};

// A register found on the way back from a value.
struct Source {
    u32 write = 0;
    bool straight = false;  // through wires alone
    bool select = false;    // it chooses a value, it is not one
    bool memory = false;    // read out of a memory at an address
};
using Cone = std::vector<Source>;

void add_source(Cone* to, const Source& s) {
    for (Source& x : *to)
        if (x.write == s.write && x.select == s.select) {
            x.straight &= s.straight, x.memory |= s.memory;
            return;
        }
    to->push_back(s);
}

// A part that is one number, "[3]" or "(3)"; a range of numbers.
std::optional<std::pair<i64, i64>> part_of(std::string_view p) {
    if (p.size() < 3) return std::nullopt;
    p = p.substr(1, p.size() - 2);
    auto number = [](std::string_view s) -> std::optional<i64> {
        if (s.empty() || s.size() > 9 || !std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; })) return std::nullopt;
        i64 v = 0;
        for (const char c : s) v = v * 10 + (c - '0');
        return v;
    };
    for (const std::string_view mid : {std::string_view(":"), std::string_view("downto"), std::string_view("to")})
        if (const size_t at = p.find(mid); at != std::string_view::npos) {
            const auto a = number(p.substr(0, at)), b = number(p.substr(at + mid.size()));
            if (!a || !b) return std::nullopt;
            return std::pair{std::min(*a, *b), std::max(*a, *b)};
        }
    const auto n = number(p);
    return n ? std::optional(std::pair{*n, *n}) : std::nullopt;
}

bool parts_meet(std::string_view a, std::string_view b) {
    if (a.empty() || b.empty()) return true;
    const auto x = part_of(a), y = part_of(b);
    return !x || !y || (x->first <= y->second && y->first <= x->second);
}

// Whether one is the other, or a field of it (.a and .a.b).
bool rests_meet(std::string_view a, std::string_view b) {
    if (a.size() > b.size()) std::swap(a, b);
    return b.starts_with(a) && (b.size() == a.size() || b[a.size()] == '.');
}

bool meets(const Ref& a, std::string_view rest, std::string_view part) { return rests_meet(a.rest, rest) && parts_meet(a.part, part); }

// A conversion, which changes no bit: signed'(x), $unsigned(x), std_logic_vector(x).
bool is_cast(const RtlExpr& e) {
    if (e.op != Op::kUnknown || e.kids.size() != 1) return false;
    static const std::set<std::string, std::less<>> kCasts = {"$signed", "$unsigned", "signed", "unsigned", "std_logic_vector", "std_ulogic_vector", "to_stdlogicvector",
                                                              "to_stdulogicvector", "to_x01", "to_ux01", "std_logic", "std_ulogic"};
    return kCasts.contains(str_lower(e.shown));
}

// Under inverses and conversions.
const RtlExpr& bare(const RtlExpr& e) {
    const RtlExpr* x = &e;
    while ((x->op == Op::kNot && x->kids.size() == 1) || is_cast(*x)) x = &x->kids[0];
    return *x;
}

void each_signal(const RtlExpr& e, const std::function<void(const RtlExpr&)>& f) {
    if (e.op == Op::kEdge) return;
    if (e.op == Op::kSignal) f(e);
    for (const RtlExpr& k : e.kids) each_signal(k, f);
}

bool gray_name(const std::string& s) {
    const std::string l = str_lower(s);
    return l.find("gray") != std::string::npos || l.find("grey") != std::string::npos || l.find("gry") != std::string::npos;
}

// Each module's signals: the widths its instances have it as, and the domains.
using Said = std::map<std::pair<std::string, std::string>, std::pair<std::vector<std::string>, std::vector<std::string>>>;

struct Modules {
    std::map<std::string, std::vector<std::pair<const CdcSourceFile*, const RtlModule*>>> of;
    std::map<std::string, RtlWidth> types;
    std::map<std::string, u64> constants;  // (the packages')
};

// The design from one of its tops down.
struct Design {
    const HdlIndex& ix;
    const Modules& sources;
    std::stop_token stop;
    std::deque<Net> nets;  // (one added moves none)
    std::vector<Inst> insts;
    std::vector<Write> writes;
    std::vector<Clocking> clockings;
    std::vector<Domain> domains;
    std::map<std::string, int> domain_at;
    std::deque<RtlExpr> own;  // (expressions made here: a port's connection)
    std::vector<std::string> boxes;               // each instance with no source
    std::vector<std::string> box_modules;         // its module
    std::vector<std::vector<Ref>> box_nets;       // and what it is connected to,
    struct BoxPort {
        std::string name, dir;  // ("": not said)
    };
    std::vector<std::vector<BoxPort>> box_ports;  // each by which port
    std::set<std::string> clock_names, reset_names;  // (of roots)
    std::map<std::string, Cone> cones;
    std::set<std::string> cone_open;
    bool cut = false;

    Design(const HdlIndex& index, const Modules& from, std::stop_token st) : ix(index), sources(from), stop(std::move(st)) {}

    // ------------------------------------------------------ put together

    u32 new_net(const Inst& in, const std::string& name, bool input) {
        nets.push_back({in.at + name, in.hdl->name, name, input, {}, {}, {}});
        return static_cast<u32>(nets.size() - 1);
    }

    std::optional<Ref> ref(Inst& in, const RtlExpr& s) {
        const size_t dot = s.path.find('.');
        const std::string base = s.path.substr(0, dot);
        auto it = in.bound.find(base);
        if (it == in.bound.end()) it = in.bound.emplace(base, Ref{new_net(in, base, false), {}, {}, false}).first;
        Ref r = it->second;
        if (dot != std::string::npos) r.rest += s.path.substr(dot);
        r.part += s.part;
        r.moving |= s.moving;
        return r;
    }
    std::optional<Ref> ref(u32 inst, const RtlExpr& s) { return ref(insts[inst], s); }

    // Its parameters' values, a localparam's too.
    std::map<std::string, u64> values_of(const HdlModule& m, const HdlInstance* in, const std::map<std::string, u64>& outer) const {
        std::map<std::string, std::string> out;
        for (const auto& [n, v] : outer) out[n] = std::to_string(v);
        std::map<std::string, u64> known;
        std::map<std::string, std::string> given;
        for (const HdlParamValue& v : hdl_param_values(m, in, out)) given[v.name] = v.value;
        for (const HdlParam& p : m.params) {
            const auto g = given.find(p.name);
            const std::string text = g != given.end() ? g->second : p.value;
            HdlExpr e;
            std::string why;
            u64 x = 0;
            if (!text.empty() && e.parse(rtl_unscoped(m.vhdl ? str_lower(text) : text), &why) && e.eval([&](const std::string& n, u64* y) { return known.contains(n) ? (*y = known.at(n), true) : rtl_constant(sources.constants, n, y); }, &x)) known[p.name] = x;
        }
        return known;
    }

    void add_instance(const HdlModule& m, const std::string& at, std::map<std::string, Ref> bound, std::map<std::string, u64> values, bool top, std::set<std::string>* above) {
        if (stop.stop_requested()) return;
        if (insts.size() >= kMostInstances) {
            cut = true;
            return;
        }
        const u32 id = static_cast<u32>(insts.size());
        Inst fresh;
        fresh.hdl = &m, fresh.at = at, fresh.bound = std::move(bound), fresh.values = std::move(values);
        fresh.bench = top && m.ports.empty();
        if (const auto it = sources.of.find(m.name); it != sources.of.end()) {
            const auto* pick = &it->second.front();  // (the one the index has, where files of the design each have one)
            for (const auto& x : it->second)
                if (x.first->path == m.at.file) pick = &x;
            fresh.path = &pick->first->path, fresh.rtl = pick->second, fresh.file = pick->first->rtl.get();
        }
        insts.push_back(std::move(fresh));
        for (const HdlPort& p : m.ports)
            if (!insts[id].bound.contains(p.name)) {
                const u32 n = new_net(insts[id], p.name, top && p.dir == "input");
                insts[id].bound.emplace(p.name, Ref{n, {}, {}, false});
            }
        if (insts[id].rtl) add_logic(id);
        if (!above->insert(m.name).second) return;  // (a module in itself)
        for (const HdlInstance& in : m.instances) add_child(id, in, above);
        above->erase(m.name);
    }

    // Whether no source given says what a module does.
    bool empty_source(const HdlModule& m) const {
        const auto it = sources.of.find(m.name);
        return it == sources.of.end() || std::ranges::all_of(it->second, [](const auto& x) { return x.second->processes.empty() && x.second->assigns.empty(); });
    }

    void add_child(u32 parent, const HdlInstance& in, std::set<std::string>* above) {
        const auto child = ix.modules.find(in.module);
        const std::string at = insts[parent].at + in.name + ".";
        const RtlFile* file = insts[parent].file;
        if (!file) return;
        const RtlModule& rtl = *insts[parent].rtl;
        // (No source here, or one with ports alone, as a tool writes for a PLL it makes: what is in it is not known.)
        const bool hollow = child != ix.modules.end() && child->second.instances.empty() && empty_source(child->second);
        if (child == ix.modules.end() || hollow) {
            const u32 box = static_cast<u32>(boxes.size());
            boxes.push_back(insts[parent].at + in.name);
            box_modules.push_back(in.module);
            box_nets.emplace_back(), box_ports.emplace_back();
            auto join = [&](const std::string& port, const std::string& expr, const std::string& dir) {
                each_signal(file->expr(rtl, expr.empty() ? port : expr), [&](const RtlExpr& s) {
                    const Ref r = *ref(parent, s);
                    nets[r.net].boxes.push_back(box);
                    box_nets[box].push_back(r), box_ports[box].push_back({str_lower(port), dir});
                });
            };
            if (hollow) {
                for (const auto& [port, c] : hdl_connections(ix, in))
                    if (const auto p = std::ranges::find(child->second.ports, port, &HdlPort::name); p != child->second.ports.end()) join(port, c.expr, p->dir);
            } else {
                for (const HdlConn& c : in.conns) join(c.port, c.expr, {});
            }
            if (!hollow) return;
        }
        const HdlModule& m = child->second;
        std::map<std::string, Ref> bound;
        struct Given {
            const HdlPort* port;
            RtlExpr expr;
            HdlPlace at;
        };
        std::vector<Given> logic;  // (not a signal by its name: the port a net of its own)
        for (const auto& [port, c] : hdl_connections(ix, in)) {
            const auto p = std::ranges::find_if(m.ports, [&](const HdlPort& x) { return x.name == port; });
            if (p == m.ports.end()) continue;
            RtlExpr e = file->expr(rtl, c.expr);
            if (e.op == Op::kSignal && !e.moving) bound.emplace(port, *ref(parent, e));
            else logic.push_back({&*p, std::move(e), c.at});
        }
        const u32 id = static_cast<u32>(insts.size());
        // (Its own nets' connections, given once they are there: the instance made first.)
        add_instance(m, at, std::move(bound), values_of(m, &in, insts[parent].values), false, above);
        if (insts.size() <= id) return;
        for (Given& g : logic) {
            const Ref mine = insts[id].bound.at(g.port->name);
            if (g.port->dir == "input") {
                Write w;
                w.inst = parent, w.to = mine, w.module = m.name, w.local = g.port->name, w.at = g.at;
                w.value = &own.emplace_back(std::move(g.expr));
                add_write(std::move(w));
                continue;
            }
            RtlExpr port;
            port.op = Op::kSignal, port.path = port.shown = g.port->name;
            const RtlExpr* value = &own.emplace_back(std::move(port));
            each_signal(g.expr, [&](const RtlExpr& s) {  // ({carry, sum}: each of them from the port)
                Write w;
                w.inst = id, w.to = *ref(parent, s), w.module = insts[parent].hdl->name, w.local = s.path, w.at = g.at, w.value = value;
                add_write(std::move(w));
            });
        }
    }

    void add_write(Write w) {
        const u32 id = static_cast<u32>(writes.size());
        nets[w.to.net].writes.push_back(id);
        writes.push_back(std::move(w));
    }

    void add_logic(u32 id) {
        const RtlModule& m = *insts[id].rtl;
        const std::string& path = *insts[id].path;
        const bool bench = insts[id].bench;
        auto write_to = [&](const RtlExpr& target, const RtlExpr* value, std::vector<const RtlExpr*> conds, Write::Kind kind, u32 clocking, u32 line, u32 col) {
            if (target.op != Op::kSignal) return;
            Write w;
            w.kind = kind, w.inst = id, w.to = *ref(id, target), w.module = insts[id].hdl->name, w.local = target.path;
            w.value = value, w.conds = std::move(conds), w.clocking = clocking, w.at = {path, line, col};
            add_write(std::move(w));
        };
        for (const RtlAssign& a : m.assigns) {
            if (a.target.op == Op::kJoin || (a.target.op == Op::kUnknown && !a.target.kids.empty())) {
                for (const RtlExpr& t : a.target.kids) write_to(t, &a.value, {}, Write::kWire, 0, t.line, t.col);
            } else {
                write_to(a.target, &a.value, {}, Write::kWire, 0, a.target.line, a.target.col);
            }
        }
        for (const RtlProcess& p : m.processes) {
            if (p.timed) continue;  // (a testbench's)
            const std::optional<RtlClocked> c = rtl_clocked(p);
            if (c && bench) continue;
            u32 clocking = 0;
            std::set<const Body*> in_reset;
            std::set<std::string> temporary;  // (given with = and used in the block: a wire of it, no register)
            if (c) {
                Clocking k;
                if (c->clock && c->clock->op == Op::kSignal) k.clock = ref(id, *c->clock);
                for (const RtlClocked::Reset& r : c->resets) k.resets.push_back(*ref(id, r.on)), k.reset_names.push_back(r.on.path), k.reset_at.push_back({path, r.on.line, r.on.col});
                clocking = static_cast<u32>(clockings.size());
                clockings.push_back(std::move(k));
                in_reset.insert(c->in_reset.begin(), c->in_reset.end());
                temporary = temporaries(p.body);
            }
            std::vector<const RtlExpr*> conds;
            std::function<void(const Body&)> down = [&](const Body& body) {
                for (const RtlStmt& s : body) {
                    if (s.kind == Kind::kAssign) {
                        if (s.reads.empty()) continue;
                        const RtlExpr& v = s.reads[0];
                        const bool pairs = s.targets.size() > 1 && v.op == Op::kJoin && v.kids.size() == s.targets.size();
                        for (size_t i = 0; i < s.targets.size(); ++i) {
                            const bool wire = !c || (s.at_once && temporary.contains(s.targets[i].path));
                            write_to(s.targets[i], pairs ? &v.kids[i] : &v, conds, wire ? Write::kWire : Write::kFlop, clocking, s.line, s.col);
                        }
                        continue;
                    }
                    if (s.kind == Kind::kCall) continue;
                    const size_t was = conds.size();
                    if (s.kind == Kind::kCase)
                        for (const RtlExpr& r : s.reads) conds.push_back(&r);
                    for (const RtlArm& a : s.arms) {
                        for (const RtlExpr& w : a.when) conds.push_back(&w);
                        if (!in_reset.contains(&a.body)) down(a.body);
                    }
                    conds.resize(was);
                }
            };
            down(p.body);
        }
    }

    // The names a clocked block gives with = beside registers given with <=,
    // and that it does not count on from one edge to the next.
    static std::set<std::string> temporaries(const Body& body) {
        std::set<std::string> at_once, own_too;
        bool later = false;
        std::function<void(const Body&)> down = [&](const Body& b) {
            for (const RtlStmt& s : b) {
                if (s.kind == Kind::kAssign) {
                    later |= !s.at_once;
                    if (s.at_once)
                        for (const RtlExpr& t : s.targets) {
                            at_once.insert(t.path);
                            for (const RtlExpr& r : s.reads)
                                each_signal(r, [&](const RtlExpr& x) {
                                    if (x.path == t.path) own_too.insert(t.path);
                                });
                        }
                }
                for (const RtlArm& a : s.arms) down(a.body);
            }
        };
        down(body);
        if (!later) return {};
        for (const std::string& n : own_too) at_once.erase(n);
        return at_once;
    }

    // What each write reads, onto the nets it reads.
    void note_reads() {
        for (u32 w = 0; w < writes.size(); ++w) {
            const Write& x = writes[w];
            std::function<void(const RtlExpr&, bool)> down = [&](const RtlExpr& e, bool straight) {
                if (e.op == Op::kEdge) return;
                if (e.op == Op::kSignal) {
                    const Ref r = *ref(x.inst, e);
                    nets[r.net].reads.push_back({w, straight && !e.moving, r.rest, r.part});
                }
                const bool through = straight && (e.op == Op::kNot || e.op == Op::kJoin || is_cast(e));
                for (const RtlExpr& k : e.kids) down(k, through);
            };
            if (x.value) down(*x.value, true);
            for (const RtlExpr* c : x.conds) {
                if (x.kind == Write::kFlop && reset_test(x, *c)) continue;
                down(*c, false);
            }
        }
    }

    // A condition that only asks for the process's asynchronous reset.
    bool reset_test(const Write& w, const RtlExpr& cond) const {
        const std::vector<std::string>& names = clockings[w.clocking].reset_names;
        bool any = false, all = true;
        each_signal(cond, [&](const RtlExpr& s) { any = true, all &= std::ranges::find(names, s.path) != names.end(); });
        return any && all;
    }

    // --------------------------------------------------------- followed

    std::string name_of(const Ref& r) const { return nets[r.net].name + r.rest + r.part; }

    std::vector<u32> drivers(const Ref& r) const {
        std::vector<u32> out;
        for (const u32 w : nets[r.net].writes)
            if (meets(writes[w].to, r.rest, r.part)) out.push_back(w);
        return out;
    }

    // The signal it is, through wires that only give it another name (or its inverse).
    Ref root(Ref r) {
        for (int n = 0; n < 64; ++n) {
            const std::vector<u32> d = drivers(r);
            if (d.size() != 1) break;
            const Write& w = writes[d[0]];
            if (w.kind != Write::kWire || !w.conds.empty() || !w.value || w.to.part != r.part || w.to.rest != r.rest) break;
            const RtlExpr& v = bare(*w.value);
            if (v.op != Op::kSignal || v.moving) break;
            r = *ref(w.inst, v);
        }
        return r;
    }

    // The clocks a clock is made from.
    void roots(const Ref& from, std::set<std::string>* out, std::set<std::string>* seen) {
        const Ref r = root(from);
        const std::string name = name_of(r);
        if (!seen->insert(name).second || seen->size() > 500) return;
        const std::vector<u32> d = drivers(r);
        for (const u32 w : d) {
            const Write& x = writes[w];
            if (x.kind == Write::kFlop) {  // (divided from its register's clock)
                if (clockings[x.clocking].clock) roots(*clockings[x.clocking].clock, out, seen);
                continue;
            }
            std::function<void(const RtlExpr&)> down = [&](const RtlExpr& e) {
                if (e.op == Op::kSignal) {
                    roots(*ref(x.inst, e), out, seen);
                    return;
                }
                for (size_t i = e.op == Op::kChoose ? 1 : 0; i < e.kids.size(); ++i) down(e.kids[i]);
            };
            if (x.value) down(*x.value);
        }
        if (!d.empty()) return;
        out->insert(name);
        if (nets[r.net].input) return;
        for (const u32 b : nets[r.net].boxes) {  // (from a PLL, a buffer: with what else comes from it, and the clocks it is given)
            out->insert("in " + boxes[b]);
            for (const Ref& other : box_nets[b]) {
                const Ref o = root(other);
                if ((nets[o.net].input || !nets[o.net].writes.empty()) && clock_names.contains(name_of(o))) roots(o, out, seen);
            }
        }
    }

    void find_domains() {
        for (const Clocking& c : clockings) {
            if (c.clock) clock_names.insert(name_of(root(*c.clock)));
            for (const Ref& r : c.resets) reset_names.insert(name_of(root(r)));
        }
        for (Clocking& c : clockings) {
            if (!c.clock) continue;
            const Ref r = root(*c.clock);
            const std::string name = name_of(r);
            const auto [it, fresh] = domain_at.try_emplace(name, static_cast<int>(domains.size()));
            if (fresh) {
                Domain d;
                d.name = name;
                std::set<std::string> seen;
                roots(r, &d.roots, &seen);
                domains.push_back(std::move(d));
            }
            c.domain = it->second;
        }
    }

    bool related(int a, int b) const {
        if (a == b) return true;
        const Domain &x = domains[static_cast<size_t>(a)], &y = domains[static_cast<size_t>(b)];
        return std::ranges::any_of(x.roots, [&](const std::string& r) { return y.roots.contains(r); });
    }

    int domain_of(u32 write) const { return writes[write].kind == Write::kFlop ? clockings[writes[write].clocking].domain : -1; }

    // The registers a signal comes from.
    const Cone& cone(const Ref& r, int depth) {
        static const Cone kNone;
        const std::string key = std::to_string(r.net) + "|" + r.rest + "|" + r.part;
        if (const auto it = cones.find(key); it != cones.end()) return it->second;
        if (depth > kDeepest || !cone_open.insert(key).second) return kNone;
        Cone out;
        for (const u32 w : drivers(r)) {
            const Write& x = writes[w];
            if (x.kind == Write::kFlop) {
                add_source(&out, {w, true, false, r.moving && x.to.moving});
                continue;
            }
            if (x.value) follow(*x.value, x.inst, x.conds.empty(), false, false, depth + 1, &out);
            for (const RtlExpr* c : x.conds) follow(*c, x.inst, false, true, false, depth + 1, &out);
        }
        cone_open.erase(key);
        return cones.insert_or_assign(key, std::move(out)).first->second;
    }

    void follow(const RtlExpr& e, u32 inst, bool straight, bool select, bool memory, int depth, Cone* out) {
        switch (e.op) {
            case Op::kConst:
            case Op::kEdge: return;
            case Op::kSignal: {
                const Ref r = *ref(inst, e);
                for (const Source& s : cone(r, depth)) {
                    Source x = s;
                    x.straight &= straight && !e.moving, x.select |= select, x.memory |= memory || (e.moving && writes[s.write].to.moving);
                    add_source(out, x);
                }
                for (const RtlExpr& k : e.kids) follow(k, inst, false, true, false, depth, out);  // (an address)
                return;
            }
            case Op::kChoose: {
                const bool fixed = !rtl_reads_signal(e.kids[0]);  // (by a parameter)
                if (!fixed) follow(e.kids[0], inst, false, true, false, depth, out);
                for (size_t i = 1; i < e.kids.size(); ++i) follow(e.kids[i], inst, straight && fixed, select, memory, depth, out);
                return;
            }
            default: {
                const bool wires = e.op == Op::kNot || e.op == Op::kJoin || is_cast(e);
                for (const RtlExpr& k : e.kids) follow(k, inst, straight && wires, select, memory, depth, out);
            }
        }
    }

    // ------------------------------------------------------ synchronizers

    static bool same_reg(const Ref& a, const Ref& b) { return a.net == b.net && a.rest == b.rest; }

    std::optional<u64> width(u32 inst, const RtlExpr& s) {
        if (!s.part.empty()) return s.wide ? std::nullopt : std::optional<u64>(1);
        const std::optional<RtlBits> b = declared(insts[inst], s.path);
        return b && b->array.empty() ? std::optional(b->bits) : std::nullopt;
    }

    std::optional<RtlBits> declared(const Inst& in, const std::string& name) const {
        if (!in.rtl) return std::nullopt;
        RtlWidth w;
        if (const auto it = in.rtl->widths.find(name); it != in.rtl->widths.end()) {
            w = it->second;
        } else {  // (an entity's port, its architecture in another file)
            const auto p = std::ranges::find_if(in.hdl->ports, [&](const HdlPort& x) { return x.name == name; });
            if (p == in.hdl->ports.end()) return std::nullopt;
            const auto type = in.hdl->signal_types.find(name);
            w.type = !p->type.empty() ? p->type : type != in.hdl->signal_types.end() ? type->second : std::string();
            if (w.type.empty() && in.hdl->vhdl) return std::nullopt;
            if (p->range.size() > 2) w.packed.push_back(p->range.substr(1, p->range.size() - 2));
        }
        return rtl_bits(w, sources.types, [&](const std::string& n, u64* v) {
            const auto it = in.values.find(in.hdl->vhdl ? str_lower(n) : n);
            if (it == in.values.end()) return rtl_constant(sources.constants, in.hdl->vhdl ? str_lower(n) : n, v);
            *v = it->second;
            return true;
        });
    }

    // How a register takes its value in.
    struct Taken {
        bool many = false;    // more than one bit at once
        bool shift = false;   // a shift register's: {s[0], d}, or s[0] <= d with s[i] <= s[i - 1]
        bool other = false;   // it goes to an instance with no source: what that does with it is not known
        u32 stages = 1;       // flip-flops in a row, the first read by the next alone
        std::string early;    // who else reads the first
    };

    bool is_own(const Write& w, const RtlExpr& e) {
        const RtlExpr& b = bare(e);
        return b.op == Op::kSignal && same_reg(*ref(w.inst, b), w.to);
    }

    std::string early_reader(const Net::Read& r) const { return writes[r.write].module + "." + writes[r.write].local; }

    Taken taken(u32 id) {
        const Write& w = writes[id];
        Taken t;
        const RtlExpr& v = bare(*w.value);
        const Net& net = nets[w.to.net];
        const RtlExpr* in = &v;
        std::string first = w.to.part;  // the part of it that is the first flip-flop
        if (v.op == Op::kJoin && std::ranges::any_of(v.kids, [&](const RtlExpr& k) { return is_own(w, k); })) {
            t.shift = true;
            size_t others = 0;
            for (const RtlExpr& k : v.kids)
                if (!is_own(w, k)) ++others, in = &bare(k);
            t.many = others > 1;
            const std::optional<RtlBits> all = declared(insts[w.inst], w.local);
            const std::optional<u64> each = in->op == Op::kSignal ? width(w.inst, *in) : std::nullopt;
            const u64 bits = all ? all->bits * (all->array.empty() ? 1 : all->array[0]) : 0;
            t.stages = all && each && *each && w.to.part.empty() ? static_cast<u32>(std::min<u64>(bits / *each, 16)) : 2;
            const bool low = !is_own(w, v.kids.back());  // (it enters at the low end)
            first = low ? "[0]" : bits ? "[" + std::to_string(bits - 1) + "]" : "[?]";
        } else {
            for (const u32 other : net.writes)
                if (other != id && writes[other].kind == Write::kFlop && writes[other].to.rest == w.to.rest && writes[other].value && !w.to.part.empty() && is_own(w, *writes[other].value)) t.shift = true, t.stages = 2;
        }
        if (in->op == Op::kSignal) {
            const std::optional<u64> n = width(w.inst, *in);
            t.many |= n ? *n > 1 : in->wide;
        } else {
            t.many |= in->op == Op::kJoin;
        }
        if (t.shift) {
            const auto at = part_of(first);
            for (const Net::Read& r : net.reads) {
                if (!rests_meet(r.rest, w.to.rest) || same_reg(writes[r.write].to, w.to)) continue;
                const auto p = part_of(r.part);
                if (r.part.empty() || (at && p && p->first <= at->first && p->second >= at->first)) t.early = early_reader(r);
            }
            return t;
        }
        // Each flip-flop in turn, read by the next alone.
        Ref at = w.to;
        std::set<u32> seen = {id};
        while (t.stages < 6) {
            std::optional<Ref> next;
            bool ends = false;
            std::string who;
            std::function<void(const Ref&, int)> loads = [&](const Ref& r, int depth) {
                const Net& n = nets[r.net];
                if (!n.boxes.empty()) t.other |= t.stages == 1;
                for (const Net::Read& x : n.reads) {
                    if (!rests_meet(x.rest, r.rest) || !parts_meet(x.part, r.part)) continue;
                    const Write& y = writes[x.write];
                    if (insts[y.inst].bench) continue;
                    if (x.straight && y.kind == Write::kWire && y.conds.empty() && depth < 20) {
                        loads(y.to, depth + 1);
                    } else if (x.straight && y.kind == Write::kFlop && domain_of(x.write) == domain_of(id)) {
                        if (!seen.insert(x.write).second) ends = true;
                        else next = y.to;
                    } else {
                        ends = true, who = early_reader(x);
                    }
                }
            };
            loads(at, 0);
            if (t.stages == 1 && next && ends) t.early = who;
            if (!next || (ends && t.stages > 1)) break;
            ++t.stages;
            if (ends) break;
            at = *next;
        }
        return t;
    }

    // b ^ (b >> 1), or VHDL's b xor ('0' & b(3 downto 1)).
    bool gray_made(const Ref& r, int depth) {
        for (const u32 id : drivers(r)) {
            const Write& w = writes[id];
            if (!w.value) continue;
            const RtlExpr& v = bare(*w.value);
            if (v.op == Op::kSignal && depth < 8) {
                const Ref to = *ref(w.inst, v);
                if (writes[id].kind == Write::kFlop || depth == 0 || !same_reg(to, r)) {
                    if (gray_made_wire(to, depth + 1)) return true;
                }
                continue;
            }
            if (gray_value(v)) return true;
        }
        return false;
    }
    bool gray_made_wire(const Ref& r, int depth) {
        const std::vector<u32> d = drivers(r);
        return !d.empty() && std::ranges::all_of(d, [&](u32 w) { return writes[w].kind == Write::kWire; }) && gray_made(r, depth);
    }
    static bool gray_value(const RtlExpr& v) {
        if (v.op != Op::kOther || v.mark != "^" || v.kids.size() != 2) return false;
        for (const size_t i : {size_t(0), size_t(1)}) {
            const RtlExpr &a = bare(v.kids[i]), &b = bare(v.kids[1 - i]);
            if (a.op != Op::kSignal || b.kids.size() != 2) continue;
            const RtlExpr &x = bare(b.kids[0]), &y = bare(b.kids[1]);
            if (b.op == Op::kOther && (b.mark == ">>" || b.mark == ">>>") && x.op == Op::kSignal && x.path == a.path && y.op == Op::kConst && y.one) return true;
            if (b.op == Op::kJoin && x.op == Op::kConst && y.op == Op::kSignal && y.path == a.path && !y.part.empty()) return true;
        }
        return false;
    }

    // ----------------------------------------------------------- resets

    // A reset synchronizer's flip-flops: reset by it, and fed a constant or
    // the one before them.
    std::set<u32> reset_syncs() {
        std::map<std::pair<u32, std::string>, std::vector<u32>> regs;
        for (u32 w = 0; w < writes.size(); ++w)
            if (writes[w].kind == Write::kFlop) regs[{writes[w].to.net, writes[w].to.rest}].push_back(w);
        std::set<u32> out;
        for (bool grew = true; grew;) {
            grew = false;
            for (const auto& [reg, all] : regs) {
                if (out.contains(all[0])) continue;
                const bool is = std::ranges::all_of(all, [&](u32 id) {
                    const Write& w = writes[id];
                    if (clockings[w.clocking].resets.empty() || !w.value) return false;
                    if (std::ranges::any_of(w.conds, [&](const RtlExpr* c) { return rtl_reads_signal(*c) && c->op != Op::kEdge && !reset_test(w, *c); })) return false;
                    Cone from;
                    follow(*w.value, w.inst, true, false, false, 0, &from);
                    bool signals = false;
                    each_signal(*w.value, [&](const RtlExpr& s) { signals |= !is_own(w, s); });
                    if (from.empty()) return !signals;  // (a constant, or {s[0], 1'b1})
                    return std::ranges::all_of(from, [&](const Source& s) { return s.straight && (out.contains(s.write) || (same_reg(writes[s.write].to, w.to) && shifts_constant(w))); });
                });
                if (is) out.insert(all.begin(), all.end()), grew = true;
            }
        }
        return out;
    }
    bool shifts_constant(const Write& w) {
        const RtlExpr& v = bare(*w.value);
        if (v.op != Op::kJoin) return is_own(w, v) && !v.part.empty();
        return std::ranges::all_of(v.kids, [&](const RtlExpr& k) { return k.op == Op::kConst || is_own(w, k); });
    }

    // What can make a reset come: the design's inputs and the registers behind it.
    void causes(const Ref& from, const std::set<u32>& syncs, std::set<std::string>* out, std::set<std::string>* seen) {
        const Ref r = root(from);
        const std::string name = name_of(r);
        if (!seen->insert(name).second || seen->size() > 500) return;
        const std::vector<u32> d = drivers(r);
        if (d.empty()) out->insert(name);
        for (const u32 id : d) {
            const Write& w = writes[id];
            if (w.kind == Write::kFlop) {
                if (!syncs.contains(id)) out->insert(name);
                for (const Ref& a : clockings[w.clocking].resets) causes(a, syncs, out, seen);
                continue;
            }
            if (w.value) each_signal(*w.value, [&](const RtlExpr& s) { causes(*ref(w.inst, s), syncs, out, seen); });
            for (const RtlExpr* c : w.conds) each_signal(*c, [&](const RtlExpr& s) { causes(*ref(w.inst, s), syncs, out, seen); });
        }
    }

    std::map<u32, std::set<std::string>> causes_known;  // by clocking
    const std::set<std::string>& causes_of(u32 clocking, const std::set<u32>& syncs) {
        const auto [it, fresh] = causes_known.try_emplace(clocking);
        std::set<std::string> seen;
        if (fresh)
            for (const Ref& r : clockings[clocking].resets) causes(r, syncs, &it->second, &seen);
        return it->second;
    }

    // ------------------------------------------------------------ found

    std::string clock_name(int d) const { return domains[static_cast<size_t>(d)].name; }

    void find(const std::function<void(CdcFound)>& keep) {
        std::vector<Cone> into(writes.size());  // what each register comes from
        std::vector<u32> flops;
        for (u32 w = 0; w < writes.size(); ++w) {
            if (writes[w].kind != Write::kFlop || domain_of(w) < 0 || !writes[w].value) continue;
            if (stop.stop_requested()) return;
            flops.push_back(w);
            follow(*writes[w].value, writes[w].inst, true, false, false, 0, &into[w]);
            for (const RtlExpr* c : writes[w].conds)
                if (!reset_test(writes[w], *c)) follow(*c, writes[w].inst, false, true, false, 0, &into[w]);
        }
        using Reg = std::pair<u32, std::string>;
        auto reg = [&](u32 w) { return Reg{writes[w].to.net, writes[w].to.rest}; };
        // The synchronizers first: whose outputs say something of another clock's.
        struct Seen {
            Taken how;
            CdcGray gray = CdcGray::kNo;
            bool safe = false;
        };
        std::map<std::pair<u32, u32>, Seen> pairs;
        std::map<Reg, std::set<int>> synced;
        std::set<std::pair<int, int>> told;  // (from a clock, to a clock: something is synchronized)
        for (const u32 w : flops) {
            std::optional<Taken> how;
            for (const Source& s : into[w]) {
                if (domain_of(s.write) < 0 || related(domain_of(s.write), domain_of(w))) continue;
                if (!how) how = taken(w);
                Seen x;
                x.how = *how;
                x.gray = cdc_gray(writes[s.write].local, writes[w].local, [&] { return gray_made(writes[s.write].to, 0); });
                x.safe = s.straight && !s.select && how->stages >= 2 && how->early.empty() && (!how->many || x.gray != CdcGray::kNo);
                if (x.safe) {
                    told.insert({domain_of(s.write), domain_of(w)});
                    // (Every register of the row but the first; a shift register is one.)
                    if (how->shift) synced[reg(w)].insert(domain_of(s.write));
                    for (const u32 n : flops)
                        if (domain_of(n) == domain_of(w) && n != w && std::ranges::any_of(into[n], [&](const Source& y) { return y.straight && same_reg(writes[y.write].to, writes[w].to); }))
                            synced[reg(n)].insert(domain_of(s.write));
                }
                pairs.emplace(std::pair{s.write, w}, std::move(x));
            }
        }
        // And what is made from them, a few registers on (a pulse, a state).
        for (int hop = 0; hop < 3; ++hop) {
            std::map<Reg, std::set<int>> more;
            for (const u32 n : flops)
                for (const Source& y : into[n])
                    if (const auto it = synced.find(reg(y.write)); it != synced.end() && related(domain_of(y.write), domain_of(n))) more[reg(n)].insert(it->second.begin(), it->second.end());
            for (auto& [r, d] : more) synced[r].insert(d.begin(), d.end());
        }
        const std::set<u32> syncs = reset_syncs();
        for (const u32 w : flops) {
            const Write& to = writes[w];
            const int d = domain_of(w);
            for (const Source& s : into[w]) {
                const Write& from = writes[s.write];
                const int sd = domain_of(s.write);
                if (sd < 0) continue;
                CdcFound f;
                f.from = from.module + "." + from.local, f.to = to.module + "." + to.local;
                f.from_clock = clock_name(sd), f.to_clock = clock_name(d);
                f.at = to.at;
                if (related(sd, d)) {
                    reset_crossing(s, w, syncs, &f);
                    if (!f.what.empty()) keep(std::move(f));
                    continue;
                }
                const Seen& x = pairs.at({s.write, w});
                f.gray = x.gray;
                const std::string head = f.from + " (" + f.from_clock + ")", tail = f.to + " (" + f.to_clock + ")";
                const std::string rows = std::to_string(x.how.stages) + (x.how.stages == 1 ? " flip-flop" : " flip-flops in a row");
                const bool enabled = std::ranges::any_of(into[w], [&](const Source& y) {
                    if (!y.select || y.write == s.write) return false;
                    const auto it = synced.find(reg(y.write));
                    return it != synced.end() && std::ranges::any_of(it->second, [&](int from_d) { return related(from_d, sd); });
                });
                if (x.safe) {
                    f.what = rows + (x.how.many ? ", Gray-coded" : "");
                } else if (enabled && !s.select) {
                    f.what = "taken in under an enable synchronized from " + f.from_clock;
                } else if (s.memory && std::ranges::any_of(told, [&](const std::pair<int, int>& t) { return related(t.first, sd) && related(t.second, d); })) {
                    f.what = "a memory of two clocks, with something synchronized from " + f.from_clock + " to say what is written";
                } else if (x.how.other && s.straight) {
                    continue;  // (into a module with no source here: what it does with it is not known)
                } else {
                    f.flagged = true;
                    if (s.memory) {
                        f.what = "a memory of two clocks, and nothing synchronized says what is written";
                        f.message = "Memory " + head + " is read into " + tail + ", and nothing synchronized from " + f.from_clock + " says what has been written: bring a pointer or a flag through two flip-flops first";
                    } else if (s.straight && x.how.stages >= 2 && x.how.early.empty()) {
                        f.what = "a bus through " + rows + ", its bits free to arrive on different cycles";
                        f.message = "Bus " + head + " crosses to " + tail + " a bit at a time: through flip-flops its bits can arrive on different cycles. Gray-code it, or take it in under a synchronized enable";
                    } else if (s.straight && !x.how.early.empty()) {
                        f.what = "the first flip-flop is read by " + x.how.early + " too";
                        f.message = head + " crosses to " + tail + ", whose first flip-flop " + x.how.early + " reads before it has settled: read the second";
                    } else if (!s.straight && !s.select && x.how.stages >= 2) {
                        f.what = "logic before the first flip-flop";
                        f.message = head + " crosses to " + tail + " through logic, and the first flip-flop can catch a glitch of it: register it on " + f.from_clock + " first";
                    } else {
                        f.what = s.select ? "it decides what the register does, with no synchronizer" : s.straight ? "one flip-flop, and no second" : "no synchronizer";
                        f.message = head + " is read by " + tail + " with no synchronizer: " + f.to + " can catch it as it changes. Bring it through two flip-flops in a row on " + f.to_clock +
                                    (x.how.many ? " if it is one bit, or take it in under a synchronized enable" : "");
                    }
                }
                keep(std::move(f));
            }
        }
        find_resets(flops, syncs, keep);
    }

    std::string reset_shown(const Ref& r) const { return nets[r.net].module + "." + nets[r.net].local + r.rest + r.part; }

    // A register fed from one of the same clock that a reset of its own can change at any time.
    void reset_crossing(const Source& s, u32 w, const std::set<u32>& syncs, CdcFound* f) {
        const Clocking &a = clockings[writes[s.write].clocking], &b = clockings[writes[w].clocking];
        if (a.resets.empty() || b.resets.empty() || syncs.contains(s.write)) return;
        const std::set<std::string>&theirs = causes_of(writes[s.write].clocking, syncs), &mine = causes_of(writes[w].clocking, syncs);
        const auto other = std::ranges::find_if(theirs, [&](const std::string& c) { return !mine.contains(c); });
        if (other == theirs.end()) return;
        const Taken how = taken(w);
        f->flagged = !(s.straight && !s.select && how.stages >= 2 && !how.many && how.early.empty());
        const std::string reset = reset_shown(root(a.resets[0])), own_reset = reset_shown(root(b.resets[0]));
        f->what = f->flagged ? "reset by " + *other + ", which does not reset it" : "from another reset, through " + std::to_string(how.stages) + " flip-flops in a row";
        if (f->flagged)
            f->message = f->from + " is reset by " + reset + ", and " + f->to + ", which reads it, by " + own_reset + ": when " + reset + " alone comes, " + f->from + " changes between clock edges and " + f->to +
                         " can catch it. Reset both together, or bring it through two flip-flops";
    }

    void find_resets(const std::vector<u32>& flops, const std::set<u32>& syncs, const std::function<void(CdcFound)>& keep) {
        struct Into {
            Ref reset;
            HdlPlace at;
            std::set<std::string> regs;
        };
        std::map<std::pair<std::string, int>, Into> inputs;  // an input of the design let go into a clock, as it is
        for (const u32 w : flops) {
            if (syncs.contains(w)) continue;
            const int d = domain_of(w);
            const std::string name = writes[w].module + "." + writes[w].local;
            const Clocking& k = clockings[writes[w].clocking];
            for (size_t i = 0; i < k.resets.size(); i++) {
                const Ref r = root(k.resets[i]);
                const HdlPlace& at = k.reset_at[i].line ? k.reset_at[i] : writes[w].at;
                const Cone from = cone(r, 0);
                bool said = false, any = false;
                for (const Source& s : from) {
                    const int sd = domain_of(s.write);
                    if (sd < 0) continue;
                    any = true;
                    if (said || related(sd, d)) continue;
                    said = true;
                    CdcFound f;
                    f.reset = f.flagged = true;
                    f.from = reset_shown(r), f.to = f.to_clock = clock_name(d), f.from_clock = clock_name(sd);
                    f.at = at;
                    f.what = "let go on " + f.from_clock;
                    f.message = "Asynchronous reset " + f.from + " is let go on " + f.from_clock + ", and " + name + " runs on " + f.to_clock + ": its registers can leave reset on different cycles. Give " + f.to_clock +
                                " a reset synchronizer of its own";
                    keep(std::move(f));
                }
                if (any || !drivers(r).empty() || !nets[r.net].input) continue;
                Into& x = inputs[{name_of(r), d}];
                if (x.regs.empty()) x.reset = r, x.at = at;
                x.regs.insert(name);
            }
        }
        for (const auto& [key, x] : inputs) {
            const auto other = std::ranges::find_if(inputs, [&](const auto& y) { return y.first.first == key.first && !related(y.first.second, key.second); });
            if (other == inputs.end()) continue;
            CdcFound f;
            f.reset = f.flagged = true;
            f.from = reset_shown(x.reset), f.to = f.to_clock = clock_name(key.second);
            f.at = x.at;
            f.what = "let go into " + f.to_clock + " with no reset synchronizer";
            f.message = "Asynchronous reset " + f.from + " goes to registers on " + f.to_clock + " and on " + clock_name(other->first.second) + " as it is, and it can be let go in step with only one of them: " + *x.regs.begin() +
                        (x.regs.size() > 1 ? " and " + std::to_string(x.regs.size() - 1) + " more" : "") + " can leave reset on different cycles. Give " + f.to_clock + " a reset synchronizer";
            keep(std::move(f));
        }
    }

    // ----------------------------------------------------------- clocks

    // The ports of a module with no source here are told by their names: an
    // output's (CLKOUT0, CLKOP, O), a clock input's (CLKIN1, REFCLK, I); an
    // output where its declaration is here, by that.
    static bool out_port(const BoxPort& of) {
        if (!of.dir.empty()) return of.dir != "input";
        const std::string& p = of.name;
        return p == "o" || p == "q" || p.find("out") != std::string::npos || p.starts_with("clko") || p.starts_with("clkhf") || p.starts_with("clklf") || p.starts_with("osc") || p.ends_with("_o");
    }
    static bool clock_port(const BoxPort& of) {
        const std::string& p = of.name;
        return p == "i" || p == "c" || ((p.find("clk") != std::string::npos || p.find("clock") != std::string::npos || p.starts_with("ref") || p == "ib" || p == "pad") && p.find("fb") == std::string::npos);
    }
    // The instance that drives a net (its first, by an output's name if one has it by one).
    u32 driver_box(u32 net, u32 not_this) const {
        u32 best = ~0u;
        for (const u32 b : nets[net].boxes) {
            if (b == not_this) continue;
            if (best == ~0u) best = b;
            for (size_t i = 0; i < box_nets[b].size(); ++i)
                if (box_nets[b][i].net == net && out_port(box_ports[b][i])) return b;
        }
        return best;
    }
    // What an instance makes its outputs from: its clock inputs (all its
    // inputs, where none is one by its name), through the instances before it.
    void behind(u32 box, std::vector<std::string>* out, std::set<std::string>* seen, int depth) {
        if (box == ~0u || depth > 12) return;
        const bool named = std::ranges::any_of(box_ports[box], [](const BoxPort& p) { return clock_port(p) && !out_port(p); });
        for (size_t i = 0; i < box_nets[box].size(); ++i) {
            const BoxPort& port = box_ports[box][i];
            if (out_port(port) || (named && !clock_port(port))) continue;
            const Ref o = root(box_nets[box][i]);
            const std::string name = name_of(o);
            const Net& n = nets[o.net];
            if (port.dir.empty() && !n.input && n.writes.empty() && n.boxes.size() < 2 && !clock_names.contains(name)) continue;  // (it goes nowhere else: an output, left with no name to tell)
            if (!seen->insert(name).second) continue;
            out->push_back(name);
            if (!n.input && n.writes.empty()) behind(driver_box(o.net, box), out, seen, depth + 1);
        }
    }

    std::vector<CdcClock> clocks() {
        std::vector<std::set<std::pair<u32, std::string>>> regs(domains.size());
        for (u32 w = 0; w < writes.size(); ++w)
            if (const int d = domain_of(w); d >= 0) regs[static_cast<size_t>(d)].insert({writes[w].to.net, writes[w].to.rest});
        std::vector<CdcClock> out(domains.size());
        auto also = [](CdcClock* to, const std::string& n) {
            if (n != to->name && std::ranges::find(to->also, n) == to->also.end()) to->also.push_back(n);
        };
        auto made_of = [](CdcClock* to, std::string n) {
            if (n != to->name && std::ranges::find(to->of, n) == to->of.end()) to->of.push_back(std::move(n));
        };
        std::set<int> done;
        for (const Clocking& c : clockings) {
            if (c.domain < 0) continue;
            CdcClock& k = out[static_cast<size_t>(c.domain)];
            k.name = domains[static_cast<size_t>(c.domain)].name;
            Ref r = *c.clock;  // (its names on the way back to where it comes from)
            const Ref end = root(r);
            also(&k, name_of(r));
            for (int n = 0; n < 64 && name_of(r) != k.name; ++n) {
                const std::vector<u32> d = drivers(r);
                if (d.size() != 1 || !writes[d[0]].value) break;
                const RtlExpr& v = bare(*writes[d[0]].value);
                if (v.op != Op::kSignal) break;
                r = *ref(writes[d[0]].inst, v);
                also(&k, name_of(r));
            }
            if (!done.insert(c.domain).second) continue;
            const Net& net = nets[end.net];
            k.module = net.module, k.signal = net.local, k.registers = regs[static_cast<size_t>(c.domain)].size();
            if (const auto m = ix.modules.find(net.module); m != ix.modules.end())
                if (const auto s = m->second.signals.find(net.local); s != m->second.signals.end()) k.at = s->second;
            const std::vector<u32> d = drivers(end);
            if (net.input) {
                k.from = CdcClock::kPort;
            } else if (d.empty()) {
                k.from = net.boxes.empty() ? CdcClock::kNowhere : CdcClock::kBox;
                if (net.boxes.empty()) continue;
                std::set<std::string> seen = {k.name};
                const u32 box = driver_box(end.net, ~0u);
                k.box = boxes[box], k.box_module = box_modules[box];
                behind(box, &k.of, &seen, 0);
            } else {
                for (const u32 id : d) {
                    const Write& x = writes[id];
                    if (x.kind == Write::kFlop) {
                        k.from = CdcClock::kDivided;
                        if (clockings[x.clocking].clock) made_of(&k, name_of(root(*clockings[x.clocking].clock)));
                        continue;
                    }
                    if (k.from != CdcClock::kDivided) k.from = CdcClock::kLogic;
                    if (x.value) each_signal(*x.value, [&](const RtlExpr& s) { made_of(&k, name_of(root(*ref(x.inst, s)))); });
                    for (const RtlExpr* cond : x.conds) each_signal(*cond, [&](const RtlExpr& s) { made_of(&k, name_of(root(*ref(x.inst, s)))); });
                }
            }
        }
        std::erase_if(out, [](const CdcClock& k) { return k.name.empty(); });
        std::ranges::stable_sort(out, std::ranges::greater{}, &CdcClock::registers);
        return out;
    }

    // ---------------------------------------------------------- signals

    std::string domain_text(const Ref& r, const std::string& local) {
        const Ref at = root(r);
        const std::string name = name_of(at);
        if (clock_names.contains(name)) return name == local ? "clock" : "clock " + name;
        std::vector<std::string> of;
        for (const Source& s : cone(r, 0))
            if (const int d = domain_of(s.write); d >= 0 && std::ranges::find(of, clock_name(d)) == of.end()) of.push_back(clock_name(d));
        std::ranges::sort(of);
        std::string out;
        if (of.size() > 3) out = std::to_string(of.size()) + " clocks";
        else
            for (const std::string& d : of) out += (out.empty() ? "" : " + ") + d;
        if (reset_names.contains(name)) return out.empty() ? "async reset" : "async reset, " + out;
        return out;
    }

    void describe(Said* all) {
        for (u32 i = 0; i < insts.size(); ++i) {
            if (!insts[i].rtl || stop.stop_requested()) continue;
            for (const auto& [name, wide] : insts[i].rtl->signals) {
                auto& [widths, texts] = (*all)[{insts[i].hdl->name, name}];
                auto add = [](std::vector<std::string>* to, std::string s) {
                    if (!s.empty() && std::ranges::find(*to, s) == to->end()) to->push_back(std::move(s));
                };
                if (const std::optional<RtlBits> b = declared(insts[i], name)) add(&widths, rtl_bits_text(*b));
                RtlExpr e;
                e.op = Op::kSignal, e.path = name;
                add(&texts, domain_text(*ref(i, e), name));
            }
        }
    }
};

// What the instances of a module say of a signal, put together.
std::string joined(const std::vector<std::string>& v) {
    if (v.size() > 3) return {};
    std::string s;
    for (const std::string& x : v) s += (s.empty() ? "" : " or ") + x;
    return s;
}

}  // namespace

CdcGray cdc_gray(const std::string& from, const std::string& to, const std::function<bool()>& made) {
    if (gray_name(from) || gray_name(to)) return CdcGray::kNamed;
    return made() ? CdcGray::kMade : CdcGray::kNo;
}

static Modules modules_of(const std::vector<CdcSourceFile>& files) {
    Modules sources;
    std::vector<const RtlFile*> read;
    for (const CdcSourceFile& f : files) {
        if (!f.rtl) continue;
        for (const RtlModule& m : f.rtl->modules) sources.of[m.name].push_back({&f, &m});
        for (const auto& [n, w] : f.rtl->types) sources.types.try_emplace(n, w);
        read.push_back(f.rtl.get());
    }
    sources.constants = rtl_constants(read);
    return sources;
}

std::vector<CdcClock> cdc_clocks(const HdlIndex& ix, const std::vector<CdcSourceFile>& files, const std::string& top, std::stop_token stop) {
    const auto m = ix.modules.find(top);
    if (m == ix.modules.end()) return {};
    const Modules sources = modules_of(files);
    Design d(ix, sources, std::move(stop));
    std::set<std::string> above;
    d.add_instance(m->second, "", {}, d.values_of(m->second, nullptr, {}), true, &above);
    d.note_reads();
    d.find_domains();
    return d.clocks();
}

CdcSources cdc_sources(const HdlIndex& ix, const std::vector<CdcSourceFile>& files, std::stop_token stop) {
    CdcSources out;
    const Modules sources = modules_of(files);
    out.constants = sources.constants;
    Said said;
    std::set<std::string> clocks;
    std::map<std::tuple<bool, std::string, std::string>, CdcFound> each;
    for (const std::string& top : ix.tops) {
        const auto m = ix.modules.find(top);
        if (m == ix.modules.end() || stop.stop_requested()) continue;
        Design d(ix, sources, stop);
        std::set<std::string> above;
        d.add_instance(m->second, "", {}, d.values_of(m->second, nullptr, {}), true, &above);
        d.note_reads();
        d.find_domains();
        d.find([&](CdcFound f) {  // (once, however many instances; flagged if one of them is)
            const auto [it, fresh] = each.try_emplace(std::tuple(f.reset, f.from, f.to), f);
            if (!fresh && f.flagged && !it->second.flagged) it->second = std::move(f);
        });
        d.describe(&said);
        for (const Inst& in : d.insts)
            if (auto& all = out.params[in.hdl->name]; std::ranges::find(all, in.values) == all.end()) all.push_back(in.values);
        for (const Domain& x : d.domains) clocks.insert(x.name);
        out.cut |= d.cut;
    }
    for (auto& [key, f] : each) out.found.push_back(std::move(f));
    std::ranges::stable_sort(out.found, [](const CdcFound& a, const CdcFound& b) { return std::tuple(!a.flagged, a.at.file, a.at.line, a.at.col) < std::tuple(!b.flagged, b.at.file, b.at.line, b.at.col); });
    for (const auto& [key, v] : said)
        if (CdcSignal s{joined(v.first), joined(v.second)}; !s.width.empty() || !s.domain.empty()) out.signals[key.first][key.second] = std::move(s);
    out.clocks.assign(clocks.begin(), clocks.end());
    return out;
}

}  // namespace blit
