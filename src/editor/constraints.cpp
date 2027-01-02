#include "constraints.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <utility>

#include "flowpage.hpp"
#include "hdlindex.hpp"
#include "mdtext.hpp"
#include "rtlwidth.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

using What = ConTarget::What;
using Kind = Constraint::Kind;

std::string leaf(const std::string& p) { return std::string(path_base(p)); }
std::string under(const std::string& path, const std::string& root) { return !root.empty() && path.starts_with(root + "/") ? path.substr(root.size() + 1) : path; }

// A tool's name for a net, a cell or a pin as the design has it: "/" and "|" as dots, in lower case.
std::string dotted(std::string_view s, const std::string& top) {
    std::string o = str_lower(s);
    for (char& c : o)
        if (c == '/' || c == '|') c = '.';
    const std::string head = str_lower(top) + ".";
    if (o.starts_with(head)) o.erase(0, head.size());
    return o;
}

// What tools add to a net's name on its way in and through a clock buffer.
constexpr std::string_view kBuffered[] = {"_c", "_ibuf", "_bufg", "_ibuf_bufg", "_inferred_clock"};

std::string ns_text(double period) {
    char b[48];
    if (period <= 0) return {};
    std::snprintf(b, sizeof b, "%.4g ns, %.4g MHz", period, 1000 / period);
    return b;
}

struct Linker {
    const HdlIndex& ix;
    const Constraints& c;
    ConLinks l{};
    std::map<std::string, size_t> clock_at{};               // the design's clocks by name, in lower case
    std::vector<std::vector<size_t>> set_by{};              // each one's constraints that say its speed
    std::map<std::string, std::vector<size_t>> by_name{};   // the constraints' clocks by the names they give them

    // Whether a target is this clock of the design.
    bool is_clock(const ConTarget& t, const CdcClock& k) const {
        if (t.what == What::kClocks) return true;
        if (t.what > What::kCell) return false;
        const std::string n = dotted(t.name, l.top);
        auto same = [&](const std::string& of) {
            const std::string have = str_lower(of);
            if (pins_match(n, have)) return true;
            return t.what != What::kPort && std::ranges::any_of(kBuffered, [&](std::string_view b) { return pins_match(n, have + std::string(b)); });
        };
        std::vector<std::string> names = k.also;
        names.push_back(k.name);
        for (const std::string& x : names)
            if (same(x)) return true;
        if (t.what == What::kPort || t.what == What::kNet) return false;
        // A register's pin (u_div/clk_out_reg/Q, clk_out_reg[2]/Q), or the cell: its signal. An instance's output pin: what comes from it.
        std::string cell = n;
        if (t.what == What::kPin && cell.find('.') != std::string::npos) {
            const std::string at = cell.substr(0, cell.rfind('.'));
            if (!k.box.empty() && pins_match(at, str_lower(k.box))) return true;
            cell = at;
        } else if (!k.box.empty() && pins_match(cell, str_lower(k.box))) {
            return true;
        }
        const size_t reg = cell.rfind("_reg");
        if (reg != std::string::npos) cell.erase(reg, 4);
        for (const std::string& x : names)
            if (pins_match(cell, str_lower(x))) return true;
        return false;
    }

    // Whether a target names the signal a clock is made from (it may be no register's clock itself: a PLL's input).
    bool is_signal(const ConTarget& t, const std::string& name) const {
        CdcClock k;
        k.name = name;
        return t.what != What::kClocks && is_clock(t, k);
    }

    const HdlPort* port(const std::string& name) const {
        const auto m = ix.modules.find(l.top);
        if (m == ix.modules.end()) return nullptr;
        const auto p = std::ranges::find_if(m->second.ports, [&](const HdlPort& x) { return x.name == name || (m->second.vhdl && x.name == str_lower(name)); });
        return p == m->second.ports.end() ? nullptr : &*p;
    }

    void find_clocks() {
        set_by.resize(l.clocks_of.size());
        for (size_t i = 0; i < l.clocks_of.size(); ++i) clock_at.emplace(str_lower(l.clocks_of[i].name), i);
        for (size_t k = 0; k < c.list.size(); ++k) {
            const Constraint& x = c.list[k];
            if (x.kind != Kind::kClock && x.kind != Kind::kMadeClock) continue;
            if (!x.name.empty()) by_name[x.name].push_back(k);
            for (size_t i = 0; i < l.clocks_of.size(); ++i)
                if (std::ranges::any_of(x.on, [&](const ConTarget& t) { return !t.left_out && is_clock(t, l.clocks_of[i]); })) set_by[i].push_back(k);
        }
    }

    // A clock constraint's period: a made clock's by that of the one it is made from.
    double period_of(size_t s, int depth = 0) const {
        const Constraint& x = c.list[s];
        if (x.period > 0 || x.ratio <= 0 || depth > 12) return x.period;
        for (const ConTarget& of : x.source)
            for (size_t k = 0; k < c.list.size(); ++k) {
                const Constraint& y = c.list[k];
                if (k == s || (y.kind != Kind::kClock && y.kind != Kind::kMadeClock)) continue;
                const bool is = of.what == What::kClock ? pins_match(of.name, y.name) : std::ranges::any_of(y.on, [&](const ConTarget& t) { return !t.name.empty() && dotted(t.name, l.top) == dotted(of.name, l.top); });
                if (const double p = is ? period_of(k, depth + 1) : 0; p > 0) return p * x.ratio;
            }
        return 0;
    }

    // How a clock's speed is known, following what it is made from.
    ConClock::State state(size_t i, std::string* why, double* period, std::vector<size_t>* by, std::set<size_t>* seen) {
        const CdcClock& k = l.clocks_of[i];
        // (One that names it before one for every clock.)
        for (const bool all : {false, true})
            for (const size_t s : set_by[i])
                if (std::ranges::any_of(c.list[s].on, [](const ConTarget& t) { return t.what == What::kClocks; }) == all) {
                    by->push_back(s);
                    if (*period <= 0) *period = period_of(s);
                    if (why->empty()) *why = all ? "by a constraint for every clock" : "by " + leaf(c.list[s].file) + ":" + std::to_string(c.list[s].line);
                }
        if (!by->empty()) return ConClock::kSet;
        if (!seen->insert(i).second) return ConClock::kNone;
        const std::string through = k.from == CdcClock::kBox ? "through " + k.box + (k.box_module.empty() ? "" : " (" + k.box_module + ")") : "through logic";
        std::string of;
        for (size_t n = 0; n < k.of.size() && n < 3; ++n) of += (n ? ", " : "") + k.of[n];
        switch (k.from) {
            case CdcClock::kPort: *why = "an input no constraint says the speed of"; return ConClock::kNone;
            case CdcClock::kNowhere: *why = "nothing drives it"; return ConClock::kNone;
            case CdcClock::kDivided: *why = "divided from " + (of.empty() ? std::string("another clock") : of) + " by a register, and wants a constraint of its own"; return ConClock::kNone;
            case CdcClock::kLogic:
            case CdcClock::kBox:
                for (const std::string& n : k.of) {
                    bool has = false;
                    if (const auto at = clock_at.find(str_lower(n)); at != clock_at.end()) {
                        std::string w;
                        double p = 0;
                        std::vector<size_t> b;
                        has = state(at->second, &w, &p, &b, seen) != ConClock::kNone;
                        if (has && k.from == CdcClock::kLogic) *period = p;
                    }
                    for (const Constraint& x : c.list)
                        if (!has && (x.kind == Kind::kClock || x.kind == Kind::kMadeClock)) has = std::ranges::any_of(x.on, [&](const ConTarget& t) { return is_signal(t, n); });
                    if (has) return *why = "from " + n + " " + through, ConClock::kFollows;
                }
                if (k.from == CdcClock::kBox) *why = k.of.empty() ? "made in " + through.substr(8) + ", whose speed nothing says" : "made " + through + " from " + of + ", which no constraint says the speed of";
                else *why = "made " + through + (of.empty() ? "" : " from " + of) + ", and no constraint says the speed of any of it";
                return ConClock::kNone;
        }
        return ConClock::kNone;
    }

    // The clocks (of l.clocks) a target names: by a constraint's name for one, or as what the design calls it.
    std::vector<size_t> named(const ConTarget& t) const {
        std::vector<size_t> out;
        for (size_t i = 0; i < l.clocks.size(); ++i) {
            const ConClock& k = l.clocks[i];
            bool is = t.what == What::kClocks;
            if (t.what == What::kClock || t.what == What::kEverything) {
                is |= t.name.empty() ? false : pins_match(t.name, k.name) || std::ranges::any_of(k.by, [&](size_t s) { return pins_match(t.name, c.list[s].name); });
                // (A tool names the clocks an instance makes itself: by its outputs' nets.)
                if (!is && k.design >= 0) is = is_clock({What::kNet, t.name, false}, l.clocks_of[static_cast<size_t>(k.design)]);
            } else if (!is && k.design >= 0) {
                is = is_clock(t, l.clocks_of[static_cast<size_t>(k.design)]);
            }
            if (is) out.push_back(i);
        }
        return out;
    }

    void link_clocks() {
        find_clocks();
        std::set<size_t> used;
        for (size_t i = 0; i < l.clocks_of.size(); ++i) {
            ConClock k;
            k.name = l.clocks_of[i].name, k.design = static_cast<int>(i);
            std::set<size_t> seen;
            k.state = state(i, &k.why, &k.period, &k.by, &seen);
            used.insert(k.by.begin(), k.by.end());
            l.clocks.push_back(std::move(k));
        }
        for (size_t s = 0; s < c.list.size(); ++s) {
            const Constraint& x = c.list[s];
            if ((x.kind != Kind::kClock && x.kind != Kind::kMadeClock) || used.contains(s) || x.name.empty()) continue;
            ConClock k;
            k.name = x.name, k.period = period_of(s), k.by = {s};
            const bool port_of = std::ranges::any_of(x.on, [&](const ConTarget& t) { return port(t.name) != nullptr; });
            k.state = x.on.empty() ? ConClock::kOutside : ConClock::kSet;
            k.why = x.on.empty() ? "outside the chip: the delays are from it" : port_of ? "an input that no register runs on itself" : "on " + x.on[0].name + ", which blit finds no register running on";
            l.clocks.push_back(std::move(k));
        }
        std::ranges::stable_sort(l.clocks, {}, [](const ConClock& k) { return k.state != ConClock::kNone; });
        for (size_t s = 0; s < c.list.size(); ++s) {
            const Constraint& x = c.list[s];
            auto on = [&](const std::vector<ConTarget>& v) {
                for (const ConTarget& t : v)
                    if (t.what == What::kClock || t.what == What::kNet || t.what == What::kClocks || t.what == What::kEverything || t.what == What::kPin)
                        for (const size_t i : named(t))
                            if (std::vector<size_t>& a = l.clocks[i].also; std::ranges::find(a, s) == a.end() && std::ranges::find(l.clocks[i].by, s) == l.clocks[i].by.end()) a.push_back(s);
            };
            if (x.kind == Kind::kClock || x.kind == Kind::kMadeClock) continue;
            on(x.on), on(x.from), on(x.to);
            if (x.kind == Kind::kInput || x.kind == Kind::kOutput) on(x.clock);
            for (const auto& g : x.groups) on(g);
        }
    }

    // Whether one of the targets is this bit of a port (or the port, by its whole name).
    static bool on_port(const std::vector<ConTarget>& v, const HdlPort& p, const std::string& bit) {
        bool is = false;
        for (const ConTarget& t : v) {
            const bool any = (t.what == What::kInputs && p.dir != "output") || (t.what == What::kOutputs && p.dir != "input") ||
                             ((t.what == What::kPort || t.what == What::kEverything) && !t.name.empty() && (pins_match(t.name, bit) || pins_match(t.name, p.name) || t.name == p.name + "[*]"));
            if (any) is = !t.left_out;
        }
        return is;
    }

    void link_ports() {
        const auto m = ix.modules.find(l.top);
        if (m == ix.modules.end()) return;
        Constraints low;  // (a VHDL top's ports are in lower case here, whatever the entity and the constraints write)
        if (m->second.vhdl) {
            low = c;
            pins_of_vhdl(&low.pins);
            for (Constraint& x : low.list)
                for (std::vector<ConTarget>* v : {&x.on, &x.from, &x.to})
                    for (ConTarget& t : *v) t.name = str_lower(t.name);
        }
        const Constraints& had = m->second.vhdl ? low : c;
        for (const HdlPort& p : m->second.ports) {
            ConPort q;
            q.name = p.name, q.dir = p.dir, q.range = p.range;
            const auto s = m->second.signals.find(p.name);
            q.at = s != m->second.signals.end() ? s->second : m->second.at;
            const std::vector<PinPort> bits = pins_of_port(m->second, p, had.pins);
            q.bits = bits.size();
            // A clock: one registers run on, one a clock is made from, or one a constraint makes a clock of.
            for (const CdcClock& k : l.clocks_of)
                q.clock |= p.dir != "output" && ((k.from == CdcClock::kPort && str_lower(k.name) == str_lower(p.name)) || (k.from == CdcClock::kBox && k.of.size() == 1 && str_lower(k.of[0]) == str_lower(p.name)));
            // The constraints whose targets could be of it, found once for all its bits.
            std::vector<size_t> mine;
            for (size_t i = 0; i < had.list.size(); ++i) {
                const Constraint& x = had.list[i];
                if (std::ranges::any_of(bits, [&](const PinPort& b) { return on_port(x.on, p, b.name) || on_port(x.from, p, b.name) || on_port(x.to, p, b.name); })) mine.push_back(i);
            }
            for (const size_t i : mine) {
                q.by.push_back(i);
                q.clock |= p.dir != "output" && had.list[i].kind == Kind::kClock && !had.list[i].on.empty() && had.list[i].on[0].what != What::kClocks;
            }
            std::vector<const PinSetting*> pins;
            for (const PinSetting& x : had.pins)
                if (x.name == p.name || pins_match(x.name, p.name) || std::ranges::any_of(bits, [&](const PinPort& b) { return pins_match(x.name, b.name); })) pins.push_back(&x);
            for (const PinPort& b : bits) {
                bool pinned = false, timed = q.clock;
                for (const PinSetting* x : pins) {
                    if (!pins_match(x->name, b.name) && !(x->name == p.name && x->prop != "pin")) continue;
                    if (x->prop == "pin") {
                        pinned = true;
                        if (q.pin.empty()) q.pin = x->value, q.pin_file = x->file, q.pin_line = x->line;
                    } else if (x->prop == "iostd" && q.iostd.empty()) {
                        q.iostd = x->value;
                    }
                }
                for (const size_t i : mine) {
                    const Constraint& x = had.list[i];
                    if (x.kind == Kind::kInput) timed |= p.dir != "output" && on_port(x.on, p, b.name);
                    else if (x.kind == Kind::kOutput) timed |= p.dir != "input" && on_port(x.on, p, b.name);
                    else if (x.kind == Kind::kFalse || x.kind == Kind::kMax) timed |= on_port(x.from, p, b.name) || on_port(x.to, p, b.name) || on_port(x.on, p, b.name);
                }
                q.pinned += pinned, q.timed += timed;
            }
            l.ports.push_back(std::move(q));
        }
    }

    // What a constraint names that the design has not got: ports and clocks
    // alone, whose names are the sources' own (a net's or a cell's may be
    // one a tool makes).
    void find_lost() {
        const bool makes_own = std::ranges::any_of(l.clocks_of, [](const CdcClock& k) { return k.from == CdcClock::kBox; });  // (a PLL's clocks have names only the tool knows)
        l.on_nothing.resize(c.list.size());
        for (size_t i = 0; i < c.list.size(); ++i) {
            const Constraint& x = c.list[i];
            auto look = [&](const std::vector<ConTarget>& v) {
                for (const ConTarget& t : v) {
                    if (!l.on_nothing[i].empty() || t.name.empty()) continue;
                    if (t.what == What::kPort) {
                        const auto m = ix.modules.find(l.top);
                        if (m == ix.modules.end()) continue;
                        if (!std::ranges::any_of(m->second.ports, [&](const HdlPort& p) {
                                const std::string low = m->second.vhdl ? str_lower(t.name) : t.name;
                                bool known = false;
                                const std::vector<PinPort> bits = pins_of_port(m->second, p, {}, &known);
                                return pins_match(low, p.name) || std::ranges::any_of(bits, [&](const PinPort& b) { return pins_match(low, b.name); }) || (!known && low.starts_with(p.name + "["));
                            }))
                            l.on_nothing[i] = "port " + t.name;
                    } else if (t.what == What::kClock && !makes_own && named(t).empty()) {
                        l.on_nothing[i] = "clock " + t.name;
                    }
                }
            };
            look(x.on), look(x.source), look(x.clock), look(x.from), look(x.to);
            for (const auto& g : x.groups) look(g);
            if (l.on_nothing[i].empty()) continue;
            l.problems.push_back({x.file, x.line, 0, x.command + ": the design has no " + l.on_nothing[i] + (l.on_nothing[i].starts_with("port") ? " (its top is " + l.top + ")" : "")});
        }
    }

    void run() {
        link_clocks();
        link_ports();
        find_lost();
        const bool unknown = std::ranges::any_of(c.list, [](const Constraint& x) { return (x.kind == Kind::kClock || x.kind == Kind::kMadeClock) && !x.known; });
        for (const ConClock& k : l.clocks) {
            if (k.state != ConClock::kNone) continue;
            const CdcClock& d = l.clocks_of[static_cast<size_t>(k.design)];
            l.problems.push_back({d.at.file, d.at.line, d.at.col, "No constraint says how fast clock " + k.name + " is (" + flow_count(d.registers, "register", "registers") + "): " + k.why +
                                                                      (unknown ? ". (A clock constraint blit cannot follow may be its)" : "")});
        }
    }
};

}  // namespace

std::string constraint_top(const HdlIndex& ix, const Constraints& c, const std::string& said) {
    if (const auto m = ix.modules.find(said); m != ix.modules.end() && !m->second.ports.empty()) return said;
    // (A testbench has no ports: what it instantiates is a top then.)
    std::vector<std::string> tops;
    std::set<std::string> seen;
    std::function<void(const std::string&)> add = [&](const std::string& name) {
        const auto m = ix.modules.find(name);
        if (m == ix.modules.end() || !seen.insert(name).second) return;
        if (!m->second.ports.empty()) return tops.push_back(name);
        for (const HdlInstance& in : m->second.instances) add(in.module);
    };
    for (const std::string& t : ix.tops) add(t);
    std::set<std::string> names;
    for (const PinSetting& s : c.pins) names.insert(s.name.substr(0, s.name.find('[')));
    for (const Constraint& x : c.list)
        for (const ConTarget& t : x.on)
            if (t.what == What::kPort) names.insert(t.name.substr(0, t.name.find('[')));
    std::set<std::string> low;  // (as a VHDL top has them)
    for (const std::string& n : names) low.insert(str_lower(n));
    std::string best = tops.empty() ? std::string() : tops[0];
    size_t most = 0;
    for (const std::string& t : tops) {
        size_t n = 0;
        const HdlModule& m = ix.modules.at(t);
        const std::set<std::string>& of = m.vhdl ? low : names;
        for (const HdlPort& p : m.ports) n += of.contains(p.name);
        if (n > most) best = t, most = n;
    }
    return best;
}

std::vector<PinPort> pins_of_port(const HdlModule& m, const HdlPort& p, const std::vector<PinSetting>& settings, bool* known) {
    bool ranged = p.ranged;
    i32 msb = p.msb, lsb = p.lsb;
    if (!ranged && p.range.size() > 2) {  // (of names: "[W-1:0]", "(W-1 downto 0)")
        const std::string inside = p.range.substr(1, p.range.size() - 2);
        constexpr i64 kFar = 1 << 30;
        const std::optional<RtlRange> r = rtl_range(m.vhdl ? str_lower(inside) : inside, {}, hdl_param_defaults(m));
        if (r && std::abs(r->left) < kFar && std::abs(r->right) < kFar) ranged = true, msb = static_cast<i32>(r->left), lsb = static_cast<i32>(r->right);
    }
    const std::string type = str_lower(p.type);
    const bool of_bits = type.empty() || type == "logic" || type == "wire" || type == "reg" || type == "bit" || type.starts_with("std_");
    const bool sure = p.array.empty() && std::ranges::count(p.written, '[') < 2 && (ranged || (p.range.empty() && of_bits));
    if (known) *known = sure;
    std::vector<PinPort> bits;
    if (sure) {
        bits = pins_bits(p.name, p.dir, ranged, msb, lsb);
        // (A bus of one bit: nextpnr calls it by the port's name alone.)
        if (ranged && bits.size() == 1 && std::ranges::any_of(settings, [&](const PinSetting& s) { return s.prop == "pin" && s.name == p.name; })) bits[0].name = p.name;
        return bits;
    }
    for (const PinSetting& s : settings)
        if (s.name.starts_with(p.name + "[") && s.name.find_first_of("*?") == std::string::npos && std::ranges::find(bits, s.name, &PinPort::name) == bits.end()) bits.push_back({s.name, p.dir});
    if (bits.empty()) bits.push_back({p.name, p.dir});
    return bits;
}

ConLinks constraint_links(const HdlIndex& ix, const std::string& top, std::vector<CdcClock> clocks, const Constraints& c) {
    Linker k{ix, c};
    k.l.top = top, k.l.clocks_of = std::move(clocks);
    k.run();
    return std::move(k.l);
}

namespace {

std::string targets(const std::vector<ConTarget>& v, size_t most = 3) {
    std::string s;
    size_t n = 0;
    for (const ConTarget& t : v) {
        if (n++ == most) return s + " and " + std::to_string(v.size() - most) + " more";
        static constexpr const char* kAll[] = {"all inputs", "all outputs", "all clocks", "everything"};
        s += (s.empty() ? "" : t.left_out ? " but " : ", ") + (t.name.empty() && t.what >= What::kInputs ? std::string(kAll[t.what - What::kInputs]) : t.name);
    }
    return s;
}

std::string constraint_words(const Constraint& x) {
    std::string s;
    if (x.kind == Kind::kClock || x.kind == Kind::kMadeClock) s = x.period > 0 ? ns_text(x.period) : x.value;
    else if (!x.value.empty()) s = x.value + (x.kind == Kind::kMulticycle ? " cycles" : x.kind == Kind::kInput || x.kind == Kind::kOutput || x.kind == Kind::kMax ? " ns" : "");
    if (!x.on.empty()) s += (s.empty() ? "" : " on ") + targets(x.on);
    if (!x.from.empty()) s += (s.empty() ? "" : " ") + std::string("from ") + targets(x.from);
    if (!x.to.empty()) s += (s.empty() ? "" : " ") + std::string("to ") + targets(x.to);
    if (!x.clock.empty()) s += " by " + targets(x.clock);
    for (const auto& g : x.groups) s += (s.empty() ? "" : " | ") + targets(g);
    return s;
}

}  // namespace

std::string constraint_clock_file(const ConLinks& l, const Constraints& c, size_t which, const std::vector<std::string>& files) {
    const auto fits = [&](const std::string& f) { return constraint_times(f) && std::ranges::find(files, f) != files.end(); };
    for (const ConPort& p : l.ports)
        if (p.name == l.clocks[which].name && fits(p.pin_file)) return p.pin_file;
    for (const Constraint& x : c.list)
        if (x.kind == Kind::kClock && fits(x.file)) return x.file;
    for (const bool any : {false, true})
        for (const std::string& f : files)
            if (constraint_times(f) && (any || str_lower(f).ends_with(".sdc"))) return f;
    return {};
}

std::string constraint_clock_line(const ConLinks& l, const Constraints& c, size_t which, std::string_view path, double period, std::string* why) {
    const ConClock& k = l.clocks[which];
    const CdcClock* const d = k.design >= 0 ? &l.clocks_of[static_cast<size_t>(k.design)] : nullptr;
    const bool port = !d || d->from == CdcClock::kPort;
    std::string name = k.name;
    if (port)  // (a VHDL port's name, lower case in the design: as the files that place it write it)
        for (const PinSetting& s : c.pins)
            if (str_lower(s.name) == str_lower(name)) name = s.name;
    char said[32];
    const std::string low = str_lower(path);
    if (low.ends_with(".lpf") || low.ends_with(".pcf")) {
        std::snprintf(said, sizeof said, "%.6g", 1000.0 / period);
        return low.ends_with(".lpf") ? std::string("FREQUENCY ") + (port ? "PORT" : "NET") + " \"" + name + "\" " + said + " MHZ;" : "set_frequency " + name + " " + said;
    }
    if (d && d->from == CdcClock::kDivided) {
        *why = k.name + " is divided from " + (d->of.empty() ? std::string("another clock") : d->of[0]) + " by a register: it wants a create_generated_clock that says by how much, not a create_clock";
        return {};
    }
    std::snprintf(said, sizeof said, "%.3f", period);
    const auto taken = [&](const std::string& n) { return std::ranges::any_of(c.list, [&](const Constraint& x) { return (x.kind == Kind::kClock || x.kind == Kind::kMadeClock) && x.name == n; }); };
    std::string as = name.substr(name.rfind('.') + 1);
    if (taken(as) && as != name) as = name;
    while (taken(as)) as += "_clk";
    const auto word = [](const std::string& s) { return s.find_first_of("[]$ ") == std::string::npos ? s : "{" + s + "}"; };
    if (!port) std::ranges::replace(name, '.', '/');
    return "create_clock -name " + word(as) + " -period " + said + " [" + (port ? "get_ports " : "get_nets ") + word(name) + "]";
}

std::optional<double> clock_period_typed(std::string_view text) {
    const std::string s = str_lower(str_trim(text, " \t"));
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (end == s.c_str() || !std::isfinite(v) || v <= 0) return {};
    const std::string_view unit = str_trim(std::string_view(end), " \t");
    static constexpr std::pair<std::string_view, double> kPeriods[] = {{"", 1}, {"ns", 1}, {"ps", 1e-3}, {"us", 1e3}, {"ms", 1e6}}, kRates[] = {{"ghz", 1}, {"mhz", 1e3}, {"khz", 1e6}, {"hz", 1e9}};
    double period = 0;
    for (const auto& [u, ns] : kPeriods)
        if (u == unit) period = v * ns;
    for (const auto& [u, ns] : kRates)
        if (u == unit) period = ns / v;
    if (period < 0.001 || period > 1e9) return {};  // (under a picosecond, over a second: no clock's)
    return period;
}

DiagramPage constraint_page(const ConLinks& l, const Constraints& c, const std::string& root, const std::string& file, u32 line, const std::string& name) {
    DiagramPage page;
    page.title = "Constraints";
    page.heading = "What the constraints of " + l.top + " cover";
    const bool any_pins = std::ranges::any_of(c.pins, [](const PinSetting& s) { return s.prop == "pin"; });
    size_t bare = 0, no_pin = 0, no_time = 0;
    for (const ConClock& k : l.clocks) bare += k.state == ConClock::kNone;
    for (const ConPort& p : l.ports) no_pin += p.pinned < p.bits, no_time += p.timed < p.bits;
    const size_t design = l.clocks_of.size();

    auto place = [&](size_t i) { return leaf(c.list[i].file) + ":" + std::to_string(c.list[i].line); };
    auto constraint_box = [&](size_t i) {
        const Constraint& x = c.list[i];
        FlowBox b;
        b.look = FlowBox::kFile;
        b.name = x.command, b.what = (constraint_words(x).empty() ? place(i) : constraint_words(x)), b.group = "constraints";
        b.mark = !l.on_nothing[i].empty() ? FlowBox::kBad : FlowBox::kNone;
        b.node.about = place(i) + " \xC2\xB7 " + x.command + " " + constraint_words(x) + (l.on_nothing[i].empty() ? "" : " \xC2\xB7 the design has no " + l.on_nothing[i]) + (x.known ? "" : " \xC2\xB7 part of it blit cannot follow");
        b.node.file = x.file, b.node.line = x.line;
        return b;
    };
    auto chosen_line = [&](size_t i) { return c.list[i].line == line && c.list[i].file == file; };

    // The clocks: what sets each, and what else names it.
    std::vector<FlowBox> boxes;
    std::vector<FlowLine> lines;
    std::map<size_t, size_t> at;  // a constraint's box
    int chosen = -1;
    for (const ConClock& k : l.clocks) {
        FlowBox b;
        b.name = k.name, b.look = FlowBox::kRound, b.group = "clocks";
        b.mark = k.state == ConClock::kNone ? FlowBox::kBad : FlowBox::kNone;
        const CdcClock* d = k.design >= 0 ? &l.clocks_of[static_cast<size_t>(k.design)] : nullptr;
        const std::string speed = k.period > 0 ? ns_text(k.period) : std::string();
        b.what = k.state == ConClock::kNone ? "no constraint" : k.state == ConClock::kOutside ? "outside the chip" : speed.empty() ? (d ? flow_count(d->registers, "register", "registers") : std::string()) : speed;
        b.node.about = k.name + ": " + (speed.empty() ? "" : speed + ", ") + k.why + (d ? " \xC2\xB7 " + flow_count(d->registers, "register", "registers") : "");
        if (d) b.node.file = d->at.file, b.node.line = d->at.line;
        else if (!k.by.empty()) b.node.file = c.list[k.by[0]].file, b.node.line = c.list[k.by[0]].line;
        if (!name.empty() && (k.name == name || (d && d->signal == name)) && chosen < 0) chosen = static_cast<int>(boxes.size());
        boxes.push_back(std::move(b));
    }
    auto box_of = [&](size_t i) {
        const auto [it, fresh] = at.try_emplace(i, boxes.size());
        if (fresh) {
            if (chosen_line(i)) chosen = static_cast<int>(boxes.size());
            boxes.push_back(constraint_box(i));
        }
        return it->second;
    };
    for (size_t n = 0; n < l.clocks.size(); ++n) {
        const ConClock& k = l.clocks[n];
        for (const size_t i : k.by) lines.push_back({box_of(i), n, {}, false, false});
        for (const size_t i : k.also)
            if (c.list[i].kind != Kind::kInput && c.list[i].kind != Kind::kOutput) lines.push_back({box_of(i), n, {}, true, false});
        if (k.design < 0) continue;
        const CdcClock& d = l.clocks_of[static_cast<size_t>(k.design)];
        const std::string how = d.from == CdcClock::kDivided ? "divided" : d.from == CdcClock::kBox ? d.box : "logic";
        for (size_t m = 0; m < l.clocks.size(); ++m)
            if (m != n && std::ranges::find(d.of, l.clocks[m].name) != d.of.end()) lines.push_back({m, n, how, false, k.state == ConClock::kNone});
    }
    // (Those of clocks the design has none of.)
    for (size_t i = 0; i < c.list.size(); ++i)
        if (!l.on_nothing[i].empty() && (c.list[i].kind == Kind::kApart || c.list[i].kind == Kind::kClock || c.list[i].kind == Kind::kMadeClock)) box_of(i);
    if (boxes.empty()) page.diagrams.push_back({"Clocks", "", "No clock, and no constraint on one.", {}});
    else flow_page(&page, "Clocks", boxes, lines, chosen, "clocks");
    page.diagrams[0].about = flow_count(design, "clock", "clocks") + " of the design's, " + (bare ? std::to_string(bare) + " with no constraint (red)" : "each with its speed known") + ". Dotted: named by a constraint that says something else of it" +
                             (page.diagrams[0].about.empty() ? "" : ". " + page.diagrams[0].about);

    // The ports: what times each, and its pin.
    const bool chose = page.chosen >= 0 && !file.empty() && chosen >= static_cast<int>(l.clocks.size());
    boxes.clear(), lines.clear(), at.clear(), chosen = -1;
    auto speedless = [&](const std::string& port) {
        return std::ranges::any_of(l.clocks, [&](const ConClock& k) { return k.state == ConClock::kNone && k.name == port; });
    };
    std::string pin_name;
    for (const PinSetting& s : c.pins)
        if (s.file == file && s.line == line && pin_name.empty()) pin_name = s.name;
    for (const ConPort& p : l.ports) {
        FlowBox b;
        b.name = p.name + (p.bits > 1 ? "[" + std::to_string(p.bits) + "]" : ""), b.group = p.dir == "input" ? "inputs" : p.dir == "output" ? "outputs" : "both ways";
        const std::string pin = p.pinned == 0 ? (any_pins ? "no pin" : "") : p.bits == 1 ? p.pin : p.pinned < p.bits ? std::to_string(p.pinned) + " of " + std::to_string(p.bits) + " pins" : std::to_string(p.bits) + " pins";
        const std::string timing = p.clock ? speedless(p.name) ? "a clock with no constraint" : "a clock" : p.timed == p.bits ? "timed" : p.timed ? std::to_string(p.timed) + " of " + std::to_string(p.bits) + " bits timed" : "not timed";
        b.what = pin + (pin.empty() ? "" : ", ") + timing;
        b.mark = (any_pins && p.pinned < p.bits) || speedless(p.name) ? FlowBox::kBad : p.timed < p.bits ? FlowBox::kWarn : FlowBox::kNone;
        b.node.about = p.dir + " " + p.name + (p.range.empty() ? "" : " " + p.range) + ": " + b.what + (p.iostd.empty() ? "" : " \xC2\xB7 " + p.iostd) + (p.pin_file.empty() ? "" : " \xC2\xB7 " + leaf(p.pin_file) + ":" + std::to_string(p.pin_line));
        b.node.file = p.at.file, b.node.line = p.at.line;
        if (!chose && (p.name == name || (!pin_name.empty() && (pins_match(pin_name, p.name) || pin_name.starts_with(p.name + "[")))) && chosen < 0) chosen = static_cast<int>(boxes.size());
        boxes.push_back(std::move(b));
    }
    for (size_t n = 0; n < l.ports.size(); ++n)
        for (const size_t i : l.ports[n].by) {
            const bool wide = std::ranges::any_of(c.list[i].on, [](const ConTarget& t) { return t.what >= What::kInputs; }) || c.list[i].on.empty();
            lines.push_back({box_of(i), n, targets(c.list[i].clock, 1), wide, false});
        }
    for (size_t i = 0; i < c.list.size(); ++i)
        if (l.on_nothing[i].starts_with("port")) box_of(i);
    if (page.chosen >= 0 && chosen >= 0 && !chose) page.chosen = -1;  // (a port that is a clock: as the port, where its constraint line is a pin's)
    if (boxes.empty()) page.diagrams.push_back({"Ports", "", "The top has no ports.", {}});
    else {
        const size_t first = flow_page(&page, "Ports", boxes, lines, chose ? -1 : chosen, "ports");
        page.diagrams[first].about = flow_count(l.ports.size(), "port", "ports") + ", " + (any_pins ? std::to_string(no_pin) + " without a pin (red), " : "") + std::to_string(no_time) + " with no delay or exception (amber)" +
                                     (page.diagrams[first].about.empty() ? "" : ". " + page.diagrams[first].about);
    }

    // The tables.
    std::string& md = page.details;
    md = "# " + page.heading + "\n\n";
    auto by_text = [&](const std::vector<size_t>& v) {
        std::string s;
        for (size_t n = 0; n < v.size() && n < 4; ++n) s += (n ? ", " : "") + place(v[n]);
        return v.size() > 4 ? s + " +" + std::to_string(v.size() - 4) : s;
    };
    md += "## Not covered\n\n";
    if (!bare && !no_time && !(any_pins && no_pin)) md += "Nothing: every clock has its speed, every port its timing" + std::string(any_pins ? " and its pin" : "") + ".\n\n";
    else {
        md += "| What | Where | Why |\n|---|---|---|\n";
        for (const ConClock& k : l.clocks)
            if (k.state == ConClock::kNone) {
                const CdcClock& d = l.clocks_of[static_cast<size_t>(k.design)];
                md += "| clock " + md_escape(k.name) + " | " + (d.at.file.empty() ? std::string() : flow_link(under(d.at.file, root), d.at.file, d.at.line)) + " | " + md_escape(k.why) + " |\n";
            }
        for (const ConPort& p : l.ports) {
            std::string why;
            if (any_pins && p.pinned < p.bits) why = p.pinned ? std::to_string(p.bits - p.pinned) + " of its " + std::to_string(p.bits) + " bits have no pin" : "no pin";
            if (p.timed < p.bits) why += (why.empty() ? "" : "; ") + (p.timed ? std::to_string(p.bits - p.timed) + " of its " + std::to_string(p.bits) + " bits have " : std::string()) + (p.dir == "output" ? "no output delay" : p.dir == "input" ? "no input delay" : "no delay");
            if (!why.empty()) md += "| " + p.dir + " " + md_escape(p.name) + " | " + flow_link(under(p.at.file, root), p.at.file, p.at.line) + " | " + why + " |\n";
        }
        md += "\n";
    }
    if (!l.clocks.empty()) {
        md += "## Clocks\n\n| Clock | Set at | Speed | Registers | How |\n|---|---|---|---|---|\n";
        for (const ConClock& k : l.clocks) {
            const CdcClock* d = k.design >= 0 ? &l.clocks_of[static_cast<size_t>(k.design)] : nullptr;
            const std::string where = !k.by.empty() ? flow_link(leaf(c.list[k.by[0]].file), c.list[k.by[0]].file, c.list[k.by[0]].line) : d && !d->at.file.empty() ? flow_link(leaf(d->at.file), d->at.file, d->at.line) : std::string();
            md += "| " + md_escape(k.name) + " | " + where + " | " + (k.period > 0 ? ns_text(k.period) : k.state == ConClock::kNone ? "not said" : "") + " | " + (d ? std::to_string(d->registers) : "") + " | " + md_escape(k.why) + " |\n";
        }
        md += "\n";
    }
    if (!l.ports.empty()) {
        md += "## Ports\n\n| Port | | Pin | I/O standard | Set at | Constrained at |\n|---|---|---|---|---|---|\n";
        for (const ConPort& p : l.ports)
            md += "| " + md_escape(p.name + (p.range.empty() ? "" : " " + p.range)) + " | " + p.dir + (p.clock ? ", a clock" : "") + " | " + (p.bits == 1 ? p.pin : std::to_string(p.pinned) + " of " + std::to_string(p.bits)) + " | " + p.iostd + " | " +
                  (p.pin_file.empty() ? "" : flow_link(leaf(p.pin_file), p.pin_file, p.pin_line)) + " | " + md_escape(by_text(p.by)) + " |\n";
        md += "\n";
    }
    if (!c.list.empty()) {
        md += "## Constraints\n\n| At | Constraint | Says |\n|---|---|---|\n";
        for (size_t i = 0; i < c.list.size(); ++i) {
            const Constraint& x = c.list[i];
            md += "| " + flow_link(under(x.file, root), x.file, x.line) + " | " + md_escape(x.command) + " | " + md_escape(constraint_words(x)) + (l.on_nothing[i].empty() ? "" : " (the design has no " + md_escape(l.on_nothing[i]) + ")") +
                  (x.known ? "" : " (part of it blit cannot follow)") + " |\n";
        }
    }
    return page;
}

}  // namespace blit
