// The RTL held against the register maps (regagree.hpp). A module is taken
// to have a peripheral's registers where its signals are named for them
// (regrtl.hpp); what in it is the bus's address, its write data and its
// read data is found by trying: the signal compared with constants that,
// held at each register's address in turn, lets each register's own
// flip-flops be written, and the signal that then gives them back. From
// there on names no longer matter: a bit is writable if what is written
// there changes it, and how it is written is what the logic makes of the
// bit it had and the bit written.
#include <algorithm>
#include <bit>
#include <cctype>
#include <cstdio>
#include <optional>
#include <set>
#include <tuple>
#include <utility>

#include "regagree.hpp"
#include "regrtl.hpp"
#include "rtlcheck.hpp"
#include "rtleval.hpp"

namespace blit {

namespace {

using Bit = BitLogic::Bit;
using Bits = RtlLogic::Bits;
using What = RegDiffer::What;

std::string lower(std::string_view s) {
    std::string o(s);
    for (char& c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return o;
}

std::string hex(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%llx", static_cast<unsigned long long>(v));
    return b;
}

std::string bits_word(u32 high, u32 low) { return high == low ? "bit " + std::to_string(low) : "bits " + std::to_string(high) + ":" + std::to_string(low); }

// Where a register, or one of its fields, is kept: bits of a register of the module.
struct Held {
    std::string root, shown;
    u32 at = 0, width = 0;
    const SvdField* field = nullptr;
};

// How a write changes a bit.
enum class Way : u8 { kNone, kPlain, kOneClears, kOneSets, kOneTurns, kZeroClears, kZeroSets, kOther, kUnread };

// The way a map has it.
struct Access {
    std::string said;
    bool read = true, write = true;
    Way way = Way::kPlain;
};
struct AccessRow {
    std::string_view word, said;
    bool read, write;
};
constexpr AccessRow kAccesses[] = {
    {"read-write", "read and written", true, true}, {"read-only", "read-only", true, false},          {"write-only", "write-only", false, true},
    {"writeOnce", "written once", false, true},     {"read-writeOnce", "written once", true, true},
};
struct WayRow {
    std::string_view word, said;
    Way way;
};
constexpr WayRow kWays[] = {
    {"oneToClear", "cleared by writing 1", Way::kOneClears}, {"oneToSet", "set by writing 1", Way::kOneSets},     {"oneToToggle", "inverted by writing 1", Way::kOneTurns},
    {"zeroToClear", "cleared by writing 0", Way::kZeroClears}, {"zeroToSet", "set by writing 0", Way::kZeroSets}, {"clear", "cleared by a write", Way::kOther},
    {"set", "set by a write", Way::kOther},                  {"modify", "changed by a write", Way::kOther},       {"zeroToToggle", "inverted by writing 0", Way::kOther},
};
Access access_of(const SvdRegister& r, const SvdField* f) {
    const std::string& access = f && !f->access.empty() ? f->access : r.access;
    const std::string& how = f && !f->modified.empty() ? f->modified : r.modified;
    const AccessRow* row = std::ranges::find(kAccesses, access, &AccessRow::word);
    if (row == std::end(kAccesses)) row = kAccesses;
    Access out{std::string(row->said), row->read, row->write, row->write ? Way::kPlain : Way::kNone};
    if (const WayRow* w = std::ranges::find(kWays, how, &WayRow::word); w != std::end(kWays) && out.write) out.said = std::string(w->said), out.way = w->way;
    return out;
}
const char* way_word(Way w) {
    switch (w) {
        case Way::kPlain: return "stores what is written";
        case Way::kOneClears: return "clears it by a 1";
        case Way::kOneSets: return "sets it by a 1";
        case Way::kOneTurns: return "inverts it by a 1";
        case Way::kZeroClears: return "clears it by a 0";
        case Way::kZeroSets: return "sets it by a 0";
        default: return "";
    }
}

// The numbers in a register's name: "chan[2]" 2, "uptime[63:32]" 63 and 32.
std::vector<u32> indexes(std::string_view name) {
    std::vector<u32> out;
    const size_t open = name.rfind('[');
    if (open == std::string_view::npos) return out;
    u32 n = 0;
    for (const char c : name.substr(open + 1)) {
        if (std::isdigit(static_cast<unsigned char>(c))) n = n * 10 + static_cast<u32>(c - '0');
        else out.push_back(std::exchange(n, 0));
        if (c == ']') break;
    }
    return out;
}

bool reset_name(std::string_view name) {
    const std::string n = lower(name);
    return n.find("rst") != std::string::npos || n.find("reset") != std::string::npos || n == "clr" || n == "nres" || n == "res_n" || n == "clear";
}

// Banks of registers that a generator names by number and not for the
// peripheral: LiteX's csr_bankarray_csrbank3_ctrl_w, what a read of bank 3's
// ctrl gives. Another generator's is a row.
struct BankRow {
    std::string_view word, read, chosen;  // "csrbank" 3 "_ctrl" "_w"; "_sel" when the bus means it
};
constexpr BankRow kBanks[] = {{"csrbank", "_w", "_sel"}};
// A register's name there, of one as wide as several words the word's place too: "uptime[63:32]" uptime1.
std::string bank_name(const SvdRegister& r) {
    std::string n = lower(r.name.substr(0, r.name.find('[')));
    if (const std::vector<u32> i = indexes(r.name); i.size() == 2 && r.size) n += std::to_string(i[1] / r.size);
    return n;
}
// The module's banks with just the peripheral's registers: each one's prefix, and its row.
std::vector<std::pair<std::string, const BankRow*>> banks_of(const std::map<std::string, HdlPlace>& signals, const SvdPeripheral& p) {
    std::set<std::string> own;
    for (const SvdRegister& r : p.registers) own.insert(bank_name(r));
    std::vector<std::pair<std::string, const BankRow*>> out;
    for (const BankRow& row : kBanks) {
        std::map<std::string, std::set<std::string>> all;
        for (const auto& [name, at] : signals) {
            const size_t k = name.find(row.word);
            if (k == std::string::npos || !name.ends_with(row.read)) continue;
            size_t end = k + row.word.size();
            while (end < name.size() && std::isdigit(static_cast<unsigned char>(name[end]))) ++end;
            if (end == k + row.word.size() || end + row.read.size() >= name.size() || name[end] != '_') continue;
            all[name.substr(0, end)].insert(name.substr(end + 1, name.size() - row.read.size() - end - 1));
        }
        for (const auto& [bank, names] : all)
            if (names == own || std::ranges::includes(own, names)) out.emplace_back(bank, &row);
    }
    return out;
}

struct Module {
    const RegSpace& space;
    const HdlIndex& ix;
    const SvdPeripheral& p;
    const RtlModule& m;
    std::string file;
    RtlLogic lg;
    std::vector<std::vector<Held>> held;      // by register, in the peripheral's order
    std::map<size_t, std::string> bare;       // by register: the signal named for it, where the parameters give it no bits
    std::map<std::string, u64> running, resetting;  // the resets let go, and held
    const RegStop& stop;

    // The bus's address as the module has it: a signal, how a byte's address
    // is put on it, and what each address then leaves of the logic.
    struct Decode {
        std::string name;
        u32 shift = 0;
        bool whole = true;  // (the system's address; else the offset in the peripheral)
    };
    struct Snap {
        std::map<std::string, Bits> next;
        std::map<std::string, std::vector<RtlLogic::Where>> where;
        Bits read;
        std::vector<RtlLogic::Where> read_where;
        std::vector<std::string> memories;  // written there
    };
    // Where a bit was last given its value.
    static RtlLogic::Where last(const std::vector<RtlLogic::Where>& all, u32 bit) {
        for (size_t i = all.size(); i-- > 0;)
            if (bit >= all[i].at && bit < all[i].at + all[i].width) return all[i];
        return all.empty() ? RtlLogic::Where{} : all.back();
    }
    static RtlLogic::Where last(const Snap& s, const std::string& root, u32 bit) {
        const auto w = s.where.find(root);
        return w == s.where.end() ? RtlLogic::Where{} : last(w->second, bit);
    }
    std::optional<Decode> writes, reads;
    std::optional<RtlLogic::Piece> data, out;  // the write data, the read data
    u32 bus = 32;                    // bits
    std::map<u64, Snap> at_write, at_read;
    std::optional<u64> nowhere_write, nowhere_read;  // an address no register has
    Snap reset;

    Module(const RegSpace& s, const HdlIndex& index, const SvdPeripheral& per, const std::vector<const RtlFile*>& all, const CdcSourceFile& f, const RtlModule& mod, const RegStop& st)
        : space(s), ix(index), p(per), m(mod), file(f.path), lg(index, all, *f.rtl, mod, params_of(index, mod.name)), stop(st) {}

    // The module's parameters as the design gives them, from its top down
    // (the first of its instances).
    static std::map<std::string, std::string> params_of(const HdlIndex& ix, const std::string& name, int deep = 0) {
        std::map<std::string, std::string> out;
        const auto mod = ix.modules.find(name);
        if (mod == ix.modules.end() || mod->second.params.empty() || deep > 12) return out;
        const HdlInstance* in = nullptr;
        HdlInstance given;
        std::string outer;
        for (const auto& [n, x] : ix.modules)
            for (const HdlInstance& i : x.instances)
                if (i.module == name && n != name && (!in || (in->params.empty() && !i.params.empty()))) in = &i, outer = n;
        if (in && ix.modules.at(outer).vhdl) {  // (its names are kept in lower case)
            given = *in;
            for (auto& [n, value] : given.params)
                if (value.find('"') == std::string::npos) value = lower(value);
            in = &given;
        }
        u64 v = 0;
        for (const HdlParamValue& pv : hdl_param_values(mod->second, in, in ? params_of(ix, outer, deep + 1) : std::map<std::string, std::string>{}))
            if (HdlExpr::literal(pv.value, &v)) out.emplace(pv.name, pv.value);
        return out;
    }

    // ------------------------------------------------------------ whose is whose

    // The module's registers named for each of the map's.
    size_t find_held(const std::vector<std::vector<RegSignal>>& named) {
        held.assign(p.registers.size(), {});
        // (Those kept in a struct: field_storage.ctrl.en.value.)
        struct Member {
            std::string root, path;
            std::vector<std::string> words;
            u32 at = 0, width = 0;
        };
        std::vector<Member> members;
        for (const std::string& root : lg.registers()) {
            const auto w = m.widths.find(root);
            if (w == m.widths.end()) continue;
            const std::optional<RtlShape> s = lg.shape(root);
            if (!s || s->fields.empty() || !s->array.empty() || !s->packed.empty()) continue;
            const auto go = [&](const auto& self, const RtlShape& in, Member me) -> void {
                if (in.fields.empty() || members.size() > 4000) {
                    me.width = static_cast<u32>(std::min<u64>(in.all(), 4096));
                    if (in.array.empty()) members.push_back(std::move(me));
                    return;
                }
                if (!in.array.empty() || !in.packed.empty()) return;
                for (const RtlMember& f : in.fields) {
                    Member next = me;
                    next.at += static_cast<u32>(f.lsb), next.path += "." + f.name;
                    if (const std::string n = lower(f.name); n != "value" && n != "q" && n != "data" && n != "storage") next.words.push_back(n);
                    self(self, f.shape, std::move(next));
                }
            };
            std::string own = lower(root);
            for (const std::string_view end : {"_q", "_r", "_reg", "_ff"})
                if (own.ends_with(end)) own.resize(own.size() - end.size());
            go(go, *s, Member{root, root, {own}, 0, 0});
        }
        size_t found = 0;
        for (size_t i = 0; i < p.registers.size(); ++i) {
            const SvdRegister& r = p.registers[i];
            const std::vector<u32> index = indexes(r.name);
            for (const RegSignal& s : named[i]) {
                if (s.module != m.name || !lg.is_register(s.name)) continue;
                const u32 all = lg.width(s.name);
                if (!all) continue;
                if (lg.no_bits(s.name)) {
                    bare.emplace(i, s.name);
                    continue;
                }
                Held h{s.name, s.name, 0, all, s.field};
                const std::optional<RtlShape> shape = lg.shape(s.name);
                if (shape && shape->array.size() == 1) {
                    if (index.size() != 1 || !shape->array[0].holds(index[0])) continue;
                    h.width = static_cast<u32>(shape->bits());
                    h.at = static_cast<u32>(shape->array[0].above(index[0])) * h.width;
                    h.shown += "[" + std::to_string(index[0]) + "]";
                } else if (shape && !shape->fields.empty()) {
                    continue;
                } else if (index.size() == 2 && index[0] < all) {  // (a word of one wider than the bus)
                    h.at = index[1], h.width = index[0] - index[1] + 1;
                }
                held[i].push_back(std::move(h));
            }
            for (const Member& me : members) {
                std::string tail;
                for (size_t k = me.words.size(); k-- > 0;) {
                    tail = me.words[k] + (tail.empty() ? "" : "_" + tail);
                    const SvdField* f = nullptr;
                    if (k + 1 == me.words.size() && me.words.size() > 1) continue;  // (a field's name alone says nothing)
                    if (!reg_named({&p, &r}, tail, &f)) continue;
                    held[i].push_back({me.root, me.path, me.at, me.width, f});
                    break;
                }
            }
            found += !held[i].empty();
        }
        return found + in_bank();
    }

    // Those of a bank named by its number: the one that is chosen at the
    // peripheral's address, and the flip-flops its wires give.
    std::string bank_address;    // (the address it is chosen by)
    std::string bank_elsewhere;  // (the only bank that has them: chosen at another address)
    size_t in_bank() {
        const auto mod = ix.modules.find(m.name);
        if (mod == ix.modules.end() || p.registers.empty()) return 0;
        size_t found = 0;
        const auto banks = banks_of(mod->second.signals, p);
        if (banks.empty()) return 0;
        lg.hold({});
        const std::vector<RtlLogic::Compared> with = lg.compared();
        for (const auto& [bank, row] : banks) {
            const std::string chosen = bank + std::string(row->chosen);
            if (!mod->second.signals.contains(chosen)) continue;
            const auto at_its = [&](const RtlLogic::Compared& c) {
                for (const u32 shift : {2u, 0u}) {
                    lg.hold({{c.name, p.registers[0].address >> shift}});
                    const bool is = lg.value(chosen) == Bits{BitLogic::kOne};
                    lg.hold({{c.name, ~(p.registers[0].address >> shift)}});
                    if (is && lg.value(chosen) == Bits{BitLogic::kZero}) return true;
                }
                return false;
            };
            const auto by = std::ranges::find_if(with, at_its);
            lg.hold({});
            if (by == with.end()) {
                const bool chosen_there = banks.size() == 1 && std::ranges::any_of(with, [&](const RtlLogic::Compared& c) {
                    return std::ranges::any_of(c.with, [&](u64 v) { return lg.hold({{c.name, v}}), lg.value(chosen) == Bits{BitLogic::kOne}; });
                });
                lg.hold({});
                if (chosen_there) bank_elsewhere = chosen;
                continue;
            }
            bank_address = by->name;
            for (size_t i = 0; i < p.registers.size(); ++i) {
                if (!held[i].empty()) continue;
                const std::string wire = bank + "_" + bank_name(p.registers[i]) + std::string(row->read);
                if (!mod->second.signals.contains(wire)) continue;
                const Bits bits = lg.value(wire);
                for (const Bit b : bits) {
                    const i64 v = lg.logic().is_var(b);
                    if (v < 0) continue;
                    const RtlLogic::Leaf& l = lg.leaf(static_cast<u32>(v));
                    if (l.name.empty() || !lg.is_register(l.name)) continue;
                    if (!held[i].empty() && held[i].back().root == l.name && held[i].back().at + held[i].back().width == l.bit) ++held[i].back().width;
                    else held[i].push_back({l.name, l.name, l.bit, 1, nullptr});
                }
                found += !held[i].empty();
            }
            break;
        }
        return found;
    }

    // Whose a register's bit is: the map's registers it is named for.
    bool is_of(size_t reg, const std::string& root, u32 bit) const {
        return std::ranges::any_of(held[reg], [&](const Held& h) { return h.root == root && bit >= h.at && bit < h.at + h.width; });
    }
    // A register's bit by the name the source has for it: "storage.ctrl.en" of a struct's.
    std::string shown(const std::string& root, u32 bit) const {
        for (const std::vector<Held>& v : held)
            for (const Held& h : v)
                if (h.root == root && bit >= h.at && bit < h.at + h.width) return h.shown;
        return root;
    }
    bool is_another(size_t reg, const std::string& root, u32 bit, size_t* whose) const {
        for (size_t i = 0; i < held.size(); ++i)
            if (i != reg && is_of(i, root, bit)) return *whose = i, true;
        return false;
    }

    // The module's resets: what starts a process beside its clock, and what a
    // process tests alone and is named for one.
    void find_resets() {
        const auto add = [&](const RtlExpr& e, bool high) {
            if (e.op != RtlExpr::Op::kSignal || !e.part.empty() || e.wide) return;
            for (size_t i = 0; i < held.size(); ++i)
                for (const Held& h : held[i])
                    if (h.root == e.path || h.shown == e.path) return;  // (a register's own bit that resets the rest)
            running.try_emplace(e.path, !high), resetting.try_emplace(e.path, high);
        };
        const auto test = [&](const auto& self, const RtlExpr& e, bool inverted) -> void {
            if (e.op == RtlExpr::Op::kNot && !e.kids.empty()) return self(self, e.kids[0], !inverted);
            if (e.op == RtlExpr::Op::kOr && !inverted)
                for (const RtlExpr& k : e.kids) self(self, k, false);
            if (e.op == RtlExpr::Op::kSignal && reset_name(e.path)) add(e, !inverted);
        };
        // (What it leaves is the same whatever the rest is: "if (reset_re)" of a register named reset is no reset.)
        const auto fixed = [&](const auto& self, const RtlExpr& e) -> bool {
            if (e.op == RtlExpr::Op::kSignal && m.widths.contains(e.path)) return false;
            return std::ranges::all_of(e.kids, [&](const RtlExpr& k) { return self(self, k); });
        };
        const auto leaves = [&](const auto& self, const std::vector<RtlStmt>& body) -> bool {
            return std::ranges::all_of(body, [&](const RtlStmt& s) {
                return std::ranges::all_of(s.reads, [&](const RtlExpr& e) { return !s.arms.empty() || fixed(fixed, e); }) && std::ranges::all_of(s.arms, [&](const RtlArm& a) { return self(self, a.body); });
            });
        };
        const auto look = [&](const auto& self, const std::vector<RtlStmt>& body, int deep) -> void {
            for (const RtlStmt& s : body) {
                if (s.kind != RtlStmt::Kind::kIf || s.arms.empty() || s.arms[0].when.empty()) continue;
                if (leaves(leaves, s.arms[0].body)) test(test, s.arms[0].when[0], false);
                if (deep < 2)
                    for (const RtlArm& a : s.arms) self(self, a.body, deep + 1);
            }
        };
        for (const RtlProcess& pr : m.processes) {
            const std::optional<RtlClocked> c = rtl_clocked(pr);
            if (!c) continue;
            for (const RtlClocked::Reset& r : c->resets) add(r.on, r.high);
            look(look, pr.body, 0);
        }
    }

    // ------------------------------------------------------------ the bus found

    u64 on(const Decode& d, u64 address) const { return (d.whole ? address : address - p.base) >> d.shift; }
    // As much of it as the signal has.
    u64 seen(const Decode& d, u64 address) const {
        const u32 w = lg.piece(d.name).width;
        const u64 v = on(d, address);
        return w && w < 64 ? v & ((u64{1} << w) - 1) : v;
    }

    Snap snap(const Decode& d, u64 address, const std::optional<RtlLogic::Piece>& given) {
        std::map<std::string, u64> h = running;
        h[d.name] = on(d, address);
        lg.hold(std::move(h));
        Snap s;
        for (const std::string& root : wanted) {
            s.next[root] = lg.next(root);
            if (const auto& w = lg.given(root); !w.empty()) s.where[root] = w;
        }
        if (given) {
            s.read = lg.bits(*given, true);
            s.read_where = lg.given(given->root);
            for (RtlLogic::Where& w : s.read_where) w.at = w.at > given->at ? w.at - given->at : 0;
        }
        for (const auto& [name, wide] : m.signals)
            if (wide && !lg.width(name) && !lg.given(name).empty()) s.memories.push_back(name);
        return s;
    }

    std::optional<u64> nowhere(const Decode& d) const {
        std::set<u64> used;
        u64 end = 0;
        for (const SvdRegister& r : p.registers)
            for (u64 a = r.address; a < r.address + std::max<u64>(1, r.size / 8); ++a) used.insert(seen(d, a)), end = std::max(end, a);
        // (Far from the others first: what is just past the last may be decoded as one of them.)
        for (u64 a = p.base + 4; a < p.base + 0x10000; a += 4)
            if (const u64 far = p.base + 0x10000 - a + p.base; !used.contains(seen(d, far))) return far;
        return std::nullopt;
    }

    // What the registers become at an address that is none of theirs: what
    // each bit is at most addresses, those that do the same being one; and
    // of two, what depends on the least.
    using Base = std::map<std::string, Bits>;
    Base base_of(const std::map<u64, Snap>& all) {
        std::vector<const Snap*> kinds;
        for (const auto& [a, s] : all)
            if (std::ranges::none_of(kinds, [&](const Snap* k) { return k->next == s.next; })) kinds.push_back(&s);
        Base out_;
        if (kinds.empty()) return out_;
        for (const auto& [root, bits] : kinds[0]->next)
            for (size_t b = 0; b < bits.size(); ++b) {
                std::map<Bit, size_t> votes;
                size_t most = 0;
                for (const Snap* k : kinds) most = std::max(most, ++votes[k->next.at(root)[b]]);
                std::optional<Bit> best;
                size_t least = 0;
                for (const auto& [v, n] : votes) {
                    if (n < most) continue;
                    const size_t on_ = votes.size() == 1 ? 0 : lg.depends(v).size();
                    if (!best || on_ < least) best = v, least = on_;
                }
                out_[root].push_back(*best);
            }
        return out_;
    }
    Base base_write, base_read;

    std::set<std::string> wanted;  // the registers looked at
    bool wide_ = false;            // (all of the module's)

    void ask() {
        std::set<std::string> all = wanted;
        if (out) all.insert(out->root);
        lg.want(std::move(all));
    }
    // Every register of the module looked at, not only those named for one of the map's.
    void widen() {
        if (std::exchange(wide_, true)) return;
        for (const std::string& r : lg.registers())
            if (lg.width_known(r) && lg.width(r) <= 1024) wanted.insert(r);
        ask();
        const auto again = [&](const std::optional<Decode>& d, std::map<u64, Snap>* of) {
            for (auto& [a, s] : *of) {
                if (stop && stop()) return;
                Snap now = snap(*d, a, {});
                s.next = std::move(now.next), s.where = std::move(now.where);
            }
        };
        again(writes, &at_write), again(reads, &at_read);
        base_write = base_of(at_write), base_read = base_of(at_read);
        changed_at.clear();
        at_reset();
    }
    void at_reset() {
        lg.hold(resetting);
        for (const std::string& root : wanted) {
            reset.next[root] = lg.next(root);
            if (const auto& g = lg.given(root); !g.empty()) reset.where[root] = g;
        }
    }
    bool arrays = false;           // (none is named for one of the map's)

    bool find_bus(std::string* why) {
        std::vector<RtlLogic::Compared> with = lg.compared();
        std::erase_if(with, [&](const RtlLogic::Compared& c) {
            for (size_t i = 0; i < held.size(); ++i)
                for (const Held& h : held[i])
                    if (h.root == c.name) return true;
            const std::string n = lower(c.name.substr(c.name.rfind('.') == std::string::npos ? 0 : c.name.rfind('.') + 1));
            return running.contains(c.name) || n.find("dat") != std::string::npos;
        });
        const auto rank = [](const RtlLogic::Compared& c) {
            const std::string n = lower(c.name);
            const bool named = n.find("addr") != std::string::npos || n.find("adr") != std::string::npos || n.find("offs") != std::string::npos;
            return std::pair{named, c.with.size()};
        };
        std::ranges::stable_sort(with, [&](const auto& a, const auto& b) { return rank(a) > rank(b); });
        if (!bank_address.empty() && std::ranges::any_of(with, [&](const RtlLogic::Compared& c) { return c.name == bank_address; })) std::erase_if(with, [&](const RtlLogic::Compared& c) { return c.name != bank_address; });
        if (with.size() > 6) with.resize(6);
        std::set<std::string> rank_of;  // (those named for an address)
        for (const RtlLogic::Compared& c : with)
            if (rank(c).first) rank_of.insert(c.name);
        if (with.empty()) return *why = "nothing in " + m.name + " compares an address", false;

        // The registers tried: all, or as many spread over them.
        std::vector<size_t> tried;
        for (size_t i = 0; i < p.registers.size(); ++i)
            if (!held[i].empty()) tried.push_back(i);
        if (tried.empty())
            for (size_t i = 0; i < p.registers.size(); ++i) tried.push_back(i);
        while (tried.size() > 24)
            for (size_t k = tried.size(); k-- > 1;)
                if (k % 2 && tried.size() > 24) tried.erase(tried.begin() + static_cast<std::ptrdiff_t>(k));

        // What may give the read data: as wide as a byte, and no register of the map's.
        std::vector<RtlLogic::Piece> givers;
        for (RtlLogic::Piece& q : lg.pieces())
            if (q.width >= 8 && q.width <= 1024 && !m.inputs.contains(q.root) && (!wanted.contains(q.root) || arrays)) givers.push_back(std::move(q));
        struct Best {
            Decode d;
            size_t hits = 0;      // (registers whose own flip-flops are changed there, or given)
            i64 fair = 0;         // (less those of another)
            size_t more = 0;      // (those where something is)
            bool like = false;    // (the lowest bit looked at is a word's)
            std::optional<RtlLogic::Piece> giver;
            auto worth() const { return std::tuple{hits, fair, more, like}; }
        };
        u32 word = 32;
        for (const SvdRegister& x : p.registers) word = std::min(word, std::max(8u, x.size));
        const u32 step = static_cast<u32>(std::countr_zero(std::bit_floor(word / 8)));
        std::optional<Best> w, r;
        std::map<std::pair<std::string, std::pair<u32, bool>>, std::optional<Best>> same_as;  // (the best read by each way to decode)
        std::set<std::pair<std::string, std::vector<u64>>> done;
        // (One that does for most of the registers is it: the rest are not tried.)
        const auto enough = [&](const std::optional<Best>& b, size_t each) { return b && tried.size() > 1 && b->hits * 4 >= tried.size() * 3 * each && b->fair >= 0; };
        std::map<size_t, std::set<std::pair<std::string, u32>>> written_at;  // (by register, where none is named: what the best write changes)
        const auto find = [&](bool write, bool read) {
        done.clear();
        for (const RtlLogic::Compared& c : with) {
            if ((!write || enough(w, 1)) && (!read || enough(r, 2))) break;
            // (One that no name says is an address only where none that is named does.)
            if (!rank(c).first && (write ? w.has_value() : r.has_value()) && (!w || rank_of.contains(w->d.name)) && (!r || rank_of.contains(r->d.name))) break;
            for (const u32 shift : {0u, 2u, 1u, 3u})
                for (const bool whole : {false, true}) {
                    if (stop && stop()) return false;
                    const Decode d{c.name, shift, whole};
                    std::vector<u64> puts;
                    for (const size_t i : tried) puts.push_back(seen(d, p.registers[i].address));
                    if (!done.insert({c.name, puts}).second) continue;
                    if (tried.size() > 1 && std::set<u64>(puts.begin(), puts.end()).size() < 2) continue;
                    std::map<u64, Snap> all;
                    std::map<std::string, std::map<u64, Bits>> gives;
                    const std::optional<u64> none = nowhere(d);
                    std::vector<u64> addresses;
                    for (const size_t i : tried) addresses.push_back(p.registers[i].address);
                    if (none) addresses.push_back(*none);
                    for (const u64 a : addresses) {
                        all[a] = snap(d, a, {});
                        for (const RtlLogic::Piece& g : givers) gives[g.path][a] = lg.is_register(g.root) ? Bits{} : lg.bits(g, false);
                    }
                    // (Those in registers of their own, a read answered a clock later.)
                    const std::set<std::string> had = wanted;
                    bool clocked = false;
                    for (const RtlLogic::Piece& g : givers)
                        if (lg.is_register(g.root)) wanted.insert(g.root), clocked = true;
                    if (clocked) {
                        lg.want(wanted);
                        for (const u64 a : addresses) {
                            const Snap s = snap(d, a, {});
                            for (const RtlLogic::Piece& g : givers)
                                if (lg.is_register(g.root)) gives[g.path][a] = {s.next.at(g.root).begin() + g.at, s.next.at(g.root).begin() + g.at + g.width};
                        }
                        wanted = had;
                        lg.want(wanted);
                    }
                    const bool like = c.lowest + shift == step;
                    Best now{d, 0, 0, 0, like, {}};
                    const Base none_ = base_of(all);
                    std::map<size_t, std::set<std::pair<std::string, u32>>> changed;
                    for (const size_t i : tried)
                        for (const std::string& root : wanted) {
                            const Bits& n = all[p.registers[i].address].next.at(root);
                            for (u32 b = 0; arrays && b < n.size(); ++b)
                                if (n[b] != none_.at(root)[b]) changed[i].insert({root, b});
                        }
                    for (const size_t i : tried) {
                        bool hit = false, some = false, wrong = false;
                        // (Of registers with no name, each its own: two that are one say the address is not told apart.)
                        if (arrays && std::ranges::any_of(tried, [&](size_t o) { return o != i && changed[o] == changed[i]; })) continue;
                        for (const std::string& root : wanted) {
                            const Bits& n = all[p.registers[i].address].next.at(root);
                            for (u32 b = 0; b < n.size() && !hit; ++b) {
                                if (n[b] == none_.at(root)[b]) continue;
                                some = true;
                                size_t whose = 0;
                                if (held[i].empty() || is_of(i, root, b)) hit = true;
                                else if (is_another(i, root, b, &whose)) wrong = true;
                            }
                        }
                        now.hits += hit, now.more += some, now.fair -= wrong && !hit;
                    }
                    if (write && (now.hits || now.more) && (!w || now.worth() > w->worth())) w = now, written_at = changed;
                    for (const RtlLogic::Piece& g : givers) {
                        if (!read) break;
                        Best n{d, 0, 0, 0, like, g};
                        for (const size_t i : tried) {
                            const Bits& v = gives[g.path][p.registers[i].address];
                            bool own = false, differs = true;
                            std::set<u32> of;
                            for (const Bit b : v) of.insert_range(lg.logic().of(b));
                            for (const u32 x : of) own |= !written_at[i].empty() ? written_at[i].contains({lg.leaf(x).name, lg.leaf(x).bit}) : held[i].empty() ? !lg.leaf(x).name.empty() && lg.is_register(lg.leaf(x).name) : is_of(i, lg.leaf(x).name, lg.leaf(x).bit);
                            for (const auto& [a, o] : gives[g.path])
                                if (a != p.registers[i].address && o == v) differs = false;
                            n.hits += own ? differs ? 2 : 1 : 0;
                            n.more += differs;
                            size_t whose = 0;
                            n.fair -= !own && std::ranges::any_of(of, [&](u32 x) { return is_another(i, lg.leaf(x).name, lg.leaf(x).bit, &whose); });
                        }
                        if (!n.hits) continue;
                        if (!r || n.worth() > r->worth()) r = n;
                        std::optional<Best>& same = same_as[{c.name, {shift, whole}}];
                        if (!same || n.worth() > same->worth()) same = n;
                    }
                }
        }
        return true;
        };
        // (Of registers with no name, a read gives what a write there changes: the write's first.)
        if (!(arrays ? find(true, false) && find(false, true) : find(true, true))) return false;
        // (Read by the address it is written by, where that does about as well.)
        if (w && r)
            if (const auto s = same_as.find({w->d.name, {w->d.shift, w->d.whole}}); s != same_as.end() && s->second && s->second->hits * 2 >= r->hits && s->second->more * 2 >= r->more) r = s->second;
        if (!w && !r) return *why = "how " + m.name + " decodes an address cannot be told", false;
        if (w && w->hits) writes = w->d;
        else if (w && r && r->d.name == w->d.name) writes = r->d;  // (each written at another's address: as they are read)
        else if (w) writes = w->d;
        if (r) reads = r->d, out = r->giver;
        ask();
        // Each register's address, those the module compares with, and none.
        const auto fill = [&](const Decode& d, std::map<u64, Snap>* to, std::optional<u64>* none, const std::optional<RtlLogic::Piece>& given) {
            std::set<u64> a;
            for (const SvdRegister& x : p.registers)
                for (u32 b = 0; b < std::max(1u, x.size / 8); b += 4) a.insert(x.address + b);
            for (const SvdRegister& x : p.registers) a.insert(x.address & ~u64{3}), a.insert(x.address & ~u64{7});
            for (const RtlLogic::Compared& c : with)
                if (c.name == d.name)
                    for (const u64 v : c.with)
                        if (v < 0x100000 && a.size() < 600) a.insert(d.whole ? (p.base & ~((u64{1} << std::min(63u, lg.piece(d.name).width + d.shift)) - 1)) + (v << d.shift) : p.base + (v << d.shift));
            *none = nowhere(d);
            if (*none) a.insert(**none);
            for (const u64 x : a) {
                if (stop && stop()) return;
                (*to)[x] = snap(d, x, given);
            }
        };
        if (writes) fill(*writes, &at_write, &nowhere_write, {});
        if (reads) fill(*reads, &at_read, &nowhere_read, out);
        base_write = base_of(at_write), base_read = base_of(at_read);
        at_reset();
        if (stop && stop()) return false;
        if (reads) open_reads();
        find_data();
        const u32 wide = data ? data->width : out ? out->width : 32;
        bus = std::clamp(std::bit_ceil(std::max(wide, 8u)), 8u, 1024u);
        return true;
    }

    // What a read waits for (a bus's strobes, an enable), let through: what a
    // read gives then is the register's bits and no more. It is what the
    // reads of most registers depend on alike.
    void open_reads() {
        const Bits own = lg.is_register(out->root) ? lg.present(out->root) : Bits{};
        std::set<u32> self;
        for (const Bit b : own)
            if (const i64 v = lg.logic().is_var(b); v >= 0) self.insert(static_cast<u32>(v));
        std::map<u32, std::set<u64>> at;
        std::set<u32> every;
        size_t given = 0;
        for (const SvdRegister& r : p.registers) {
            const auto s = at_read.find(r.address);
            if (s == at_read.end()) continue;
            // (Only what most of its bits wait for: a bit of the register's own is in one.)
            std::map<u32, size_t> on;
            size_t some = 0;
            for (const Bit b : s->second.read) {
                size_t others = 0;
                for (const u32 v : lg.logic().of(b))
                    if (!self.contains(v)) ++on[v], ++others;
                some += others > 0;
            }
            given += some > 0;
            for (const auto& [v, n] : on) {
                if (n * 2 >= some) at[v].insert(r.address);
                if (n == some && some > 2) every.insert(v);
            }
        }
        std::vector<std::pair<size_t, u32>> all;
        for (const auto& [v, where] : at)
            if ((where.size() >= 2 && where.size() * 2 >= given) || every.contains(v)) all.emplace_back(where.size(), v);
        std::ranges::stable_sort(all, std::greater{}, &std::pair<size_t, u32>::first);
        if (all.size() > 24) all.resize(24);
        const auto says = [&](Bit b) {  // (it is of something but what it was)
            const std::set<u32> of = lg.logic().of(b);
            return b != BitLogic::kZero && (of.empty() || std::ranges::any_of(of, [&](u32 v) { return !self.contains(v); }));
        };
        for (const auto& [n, v] : all) {
            size_t with[2] = {0, 0}, moved[2] = {0, 0};
            for (const bool value : {false, true})
                for (const u64 a : at[v])
                    for (const Bit b : at_read.at(a).read) {
                        const Bit h = lg.logic().held(b, v, value);
                        with[value] += says(h);
                        moved[value] += h != b && std::ranges::none_of(lg.logic().of(h), [&](u32 x) { return self.contains(x); });
                    }
            const bool value = std::pair{with[1], moved[1]} >= std::pair{with[0], moved[0]};
            for (auto& [a, s] : at_read)
                for (Bit& b : s.read) b = lg.logic().held(b, v, value);
        }
        // (What it is while nothing is read is not what a read gives.)
        for (auto& [a, s] : at_read)
            for (Bit& b : s.read)
                for (const u32 v : lg.logic().of(b))
                    if (self.contains(v)) b = lg.logic().held(b, v, false);
    }

    // The write data: what the registers come to depend on at their own
    // addresses alone, by the most bits.
    void find_data() {
        // (What reaches one bit of it and no other: a strobe, or a bit of the address, reaches them all.)
        std::map<std::string, std::pair<std::set<std::pair<u32, u32>>, std::set<std::pair<u32, u32>>>> by;  // the signal, (its bit, the register's place): of one, of a register of one
        for (size_t i = 0; i < p.registers.size() && writes; ++i) {
            const Snap& s = at_write.at(p.registers[i].address);
            std::map<u32, size_t> reaches;
            size_t changed = 0;
            for (const std::string& root : wanted)
                for (u32 b = 0; b < s.next.at(root).size(); ++b) {
                    const Bit was = base_write.at(root)[b], is = s.next.at(root)[b];
                    if (was == is) continue;
                    ++changed;
                    const std::set<u32> had = lg.depends(was);
                    for (const u32 v : lg.depends(is))
                        if (!had.contains(v) && !lg.leaf(v).name.empty() && !wanted.contains(lg.leaf(v).name)) ++reaches[v];
                }
            for (const auto& [v, n] : reaches) {
                const RtlLogic::Leaf& l = lg.leaf(v);
                const RtlLogic::Piece q = lg.piece_of(l.name, l.bit);
                if (n == 1) (changed > 1 ? by[q.path].first : by[q.path].second).insert({l.bit - q.at, static_cast<u32>(i)});
            }
        }
        size_t most = 0;
        for (const auto& [name, bits] : by) {
            const std::string n = lower(name);
            const bool named = n.find("dat") != std::string::npos || n.find("din") != std::string::npos || n.find("wd") != std::string::npos;
            const size_t worth = bits.first.size() * 8 + bits.second.size() * 2 + named;
            if (worth > most && lg.piece(name).width > 1) most = worth, data = lg.piece(name);
        }
    }

    // ------------------------------------------------------------ one register's bits

    struct Written {
        Way way = Way::kNone;
        std::string root;
        u32 bit = 0;
        std::string why;  // (kUnread)
    };
    std::vector<u32> data_vars;  // the write data's bits
    // How bit `lane` of the write data changes a register's bit, in a snap.
    Written way_of(const Snap& s, const std::string& root, u32 bit, u32 lane) {
        Written out_{Way::kNone, root, bit, {}};
        const Bit f = s.next.at(root)[bit];
        if (f <= BitLogic::kOne) return out_;
        const std::set<u32>& direct = lg.logic().of(f);
        if (data_vars.empty()) {
            const Bits all = lg.present(data->root);
            for (u32 b = 0; b < data->width && data->at + b < all.size(); ++b) data_vars.push_back(static_cast<u32>(lg.logic().is_var(all[data->at + b])));
        }
        if (lane >= data_vars.size()) return out_;
        const auto d = direct.find(data_vars[lane]);
        if (d == direct.end()) {
            for (const u32 v : direct) {
                if (!lg.leaf(v).name.empty() || lg.leaf(v).from.empty()) continue;
                const std::vector<Bit>& from = lg.leaf(v).from;
                for (const Bit x : from)
                    if (lg.depends(x).contains(data_vars[lane])) return out_.way = Way::kUnread, out_.why = lg.leaf(v).why, out_;
            }
            return out_;
        }
        BitLogic& l = lg.logic();
        const Bit self = lg.present(root)[bit];
        const u32 sv = static_cast<u32>(l.is_var(self));
        const Bit off = l.held(f, sv, false), on_ = l.held(f, sv, true);
        const Bit f00 = l.held(off, *d, false), f01 = l.held(off, *d, true), f10 = l.held(on_, *d, false), f11 = l.held(on_, *d, true);
        const auto can = [&](bool a, bool b, bool c, bool e) {
            Bit x = a ? f00 : l.no(f00);
            x = l.both(x, b ? f01 : l.no(f01));
            x = l.both(x, c ? f10 : l.no(f10));
            return l.both(x, e ? f11 : l.no(f11)) != BitLogic::kZero;
        };
        out_.way = can(false, true, false, true) ? Way::kPlain
                   : can(false, false, true, false) ? Way::kOneClears
                   : can(false, true, true, true) ? Way::kOneSets
                   : can(false, true, true, false) ? Way::kOneTurns
                   : can(false, false, false, true) ? Way::kZeroClears
                   : can(true, false, true, true) ? Way::kZeroSets
                                                    : Way::kOther;
        return out_;
    }

    // A register's bit on the bus: the address of its word, and the lane.
    std::pair<u64, u32> lane_of(const SvdRegister& r, u32 bit, bool exact) const {
        const u32 bytes = bus / 8;
        const u64 a = r.address + bit / 8;
        if (exact) return {r.address + bit / bus * bytes, bit % bus};
        const u64 word = a / bytes * bytes;
        return {word, static_cast<u32>(a - word) * 8 + bit % 8};
    }

    // What else takes what is written at an address: an instance that is
    // given those bits of the write data and told of it, a memory, an output. "" nothing.
    using Given = std::map<std::string, std::vector<Bits>>;
    std::map<u64, Given> given_at;
    std::string taker(u64 address, u32 lane, u32 lanes) {
        const auto s = at_write.find(address);
        if (s == at_write.end() || !data || !writes) return {};
        for (const std::string& mem : s->second.memories)
            if (std::ranges::any_of(at_write, [&](const auto& o) { return !std::ranges::contains(o.second.memories, mem); })) return "the memory " + mem;
        const auto at = [&](u64 a) -> const Given& {
            const auto [it, fresh] = given_at.try_emplace(a);
            Given& given = it->second;
            if (!fresh) return given;
            std::map<std::string, u64> h = running;
            h[writes->name] = on(*writes, a);
            lg.hold(std::move(h));
            const auto mod = ix.modules.find(m.name);
            if (mod == ix.modules.end()) return given;
            for (const HdlInstance& i : mod->second.instances)
                for (const auto& [port, c] : hdl_connections(ix, i)) given["the instance " + i.name].push_back(lg.worked_out(c.expr));
            for (const HdlPort& o : mod->second.ports)
                if (o.dir == "output" || o.dir == "out") given["the output " + o.name].push_back(lg.is_register(o.name) ? Bits{} : lg.value(o.name));
            return given;
        };
        const Given& here = at(address);
        std::vector<const Given*> elsewhere;
        for (const auto& [a, x] : at_write)
            if (a != address && elsewhere.size() < 6) elsewhere.push_back(&at(a));
        for (const auto& [who, conns] : here) {
            bool takes = false;
            for (const Bits& c : conns)
                for (const Bit b : c)
                    if (!takes)
                        for (const u32 v : lg.depends(b)) takes |= lg.leaf(v).name == data->root && lg.leaf(v).bit >= data->at + lane && lg.leaf(v).bit < data->at + lane + lanes;
            if (takes && std::ranges::any_of(elsewhere, [&, name = &who, own = &conns](const Given* there) { return there->contains(*name) && there->at(*name) != *own; })) return who;
        }
        return {};
    }

    std::map<u64, std::vector<std::pair<std::string, u32>>> changed_at;  // the registers' bits a write at an address changes
    std::vector<Written> written(size_t reg, u32 bit, bool exact) {
        std::vector<Written> own, other;
        const auto [address, lane] = lane_of(p.registers[reg], bit, exact);
        const auto s = at_write.find(address);
        if (s == at_write.end() || !data) return own;
        const auto [there, fresh] = changed_at.try_emplace(address);
        if (fresh)
            for (const std::string& root : wanted) {
                const Bits &n = s->second.next.at(root), &was = base_write.at(root);
                for (u32 b = 0; b < n.size(); ++b)
                    if (n[b] != was[b]) there->second.emplace_back(root, b);
            }
        for (const auto& [root, b] : there->second) {
            Written w = way_of(s->second, root, b, lane);
            if (w.way != Way::kNone) (is_of(reg, root, b) ? own : other).push_back(std::move(w));
        }
        std::vector<Written>& out_ = own.empty() ? other : own;
        // (A bit that the register's others wait for too: a lock, which stores what is written until it is set.)
        for (Written& w : out_) {
            if (w.way != Way::kOneSets && w.way != Way::kZeroClears) continue;
            const i64 self = lg.logic().is_var(lg.present(w.root)[w.bit]);
            size_t waits = 0;
            for (size_t k = 0; k < held[reg].size(); ++k) {
                const Held& h = held[reg][k];
                const Bits& n = s->second.next.at(h.root);
                for (u32 b = h.at; b < h.at + h.width && b < n.size(); ++b)
                    if ((h.root != w.root || b != w.bit) && lg.logic().of(n[b]).contains(static_cast<u32>(self)) && n[b] != base_write.at(h.root)[b]) ++waits;
            }
            if (waits > 1) w.way = Way::kPlain;
        }
        return out_;
    }
};

struct Rtl {
    const RegSpace& space;
    const HdlIndex& ix;
    const std::vector<CdcSourceFile>& files;
    const RegStop& stop;
    RegSide out;

    HdlPlace map_of(const SvdRegister& r) const { return reg_map_place(space, r); }

    // One register as a module has it: what differs, or why it cannot be told.
    struct Said {
        std::vector<RegDiffer> differ;
        std::string unread;
        HdlPlace at;
        bool lacks = false;    // (something of it is taken by nothing that was looked at)
        bool nothing = false;  // (nothing at all is there: a decode not understood, where most are so)
    };

    Said check(Module& mod, size_t reg) {
        const SvdRegister& r = mod.p.registers[reg];
        const std::string name = reg_full({&mod.p, &r}), offset = hex(r.address - mod.p.base);
        RtlLogic& lg = mod.lg;
        Said said;
        const auto place = [&](const RtlLogic::Where& w) { return HdlPlace{mod.file, w.line, w.col}; };
        const auto declared = [&](const std::string& root) {
            const auto m = ix.modules.find(mod.m.name);
            if (m == ix.modules.end()) return HdlPlace{mod.file, 1, 1};
            const auto s = m->second.signals.find(root);
            return s == m->second.signals.end() ? m->second.at : s->second;
        };
        const auto differ = [&](What what, std::string message, HdlPlace at) { said.differ.push_back({what, name, std::move(message), std::move(at), map_of(r)}); };
        const std::string own = mod.held[reg].empty() ? std::string() : mod.held[reg][0].root;
        const std::string own_shown = mod.held[reg].empty() ? std::string() : mod.held[reg][0].shown;
        said.at = own.empty() ? declared("") : declared(own);

        // Its fields; one with none is one field, of a width nobody says.
        std::vector<SvdField> fields = r.fields;
        const bool plain = fields.empty();
        if (plain) fields.push_back({.name = {}, .description = {}, .lsb = 0, .width = std::min(r.size, 64u), .access = {}, .modified = {}, .values = {}});
        const SvdField* first = r.fields.empty() ? nullptr : r.fields.data();
        const auto as = [&](size_t f) { return access_of(r, first ? first + f : nullptr); };
        const auto of = [&](size_t f) { return name + (fields[f].name.empty() || fields[f].name == r.name ? "" : "." + fields[f].name); };

        // The bus's lanes: by the word, or each register at the low ones.
        bool exact = false;
        if (r.size < mod.bus) {
            const auto any = [&](bool e) {
                for (const SvdField& f : fields)
                    for (u32 b = f.lsb; b < f.lsb + f.width; ++b) {
                        if (!mod.written(reg, b, e).empty()) return true;
                        const auto [a, lane] = mod.lane_of(r, b, e);
                        if (const auto s = mod.at_read.find(a); s != mod.at_read.end() && lane < s->second.read.size() && s->second.read[lane] > BitLogic::kOne) return true;
                    }
                return false;
            };
            exact = mod.lane_of(r, 0, false) != mod.lane_of(r, 0, true) && !any(false) && any(true);
        }

        std::vector<std::vector<Module::Written>> ws(64);
        std::string unread;                          // (why nothing of it is told)
        std::vector<std::string> not_told(fields.size());  // (and why a field is not)
        bool any_written = false, wants = false;
        for (size_t f = 0; f < fields.size(); ++f)
            for (u32 b = fields[f].lsb; b < std::min(fields[f].lsb + fields[f].width, 64u); ++b) {
                ws[b] = mod.written(reg, b, exact);
                any_written |= !ws[b].empty();
                wants |= as(f).write;
                for (const Module::Written& w : ws[b])
                    if (w.way == Way::kUnread && not_told[f].empty()) not_told[f] = w.why;
            }

        // Where else its own flip-flops are written.
        const auto elsewhere = [&](const Held& h) -> std::optional<u64> {
            for (const auto& [a, s] : mod.at_write) {
                if (a == mod.lane_of(r, 0, exact).first || (mod.nowhere_write && a == *mod.nowhere_write)) continue;
                for (u32 b = h.at; b < std::min<u32>(h.at + h.width, static_cast<u32>(s.next.at(h.root).size())); ++b) {
                    if (s.next.at(h.root)[b] == mod.base_write.at(h.root)[b]) continue;
                    for (u32 lane = 0; lane < mod.bus; ++lane)
                        if (const Way w = mod.way_of(s, h.root, b, lane).way; w != Way::kNone && w != Way::kUnread) return a;
                }
            }
            return std::nullopt;
        };
        const auto by_own = [&] {
            for (const auto& v : ws)
                for (const Module::Written& w : v)
                    if (mod.is_of(reg, w.root, w.bit)) return true;
            return false;
        };
        bool moved = false;
        if (wants && !mod.writes) {
            unread = "nothing in " + mod.m.name + " is written by an address";
        } else if (wants && !own.empty() && !by_own()) {
            if (const std::optional<u64> b = elsewhere(mod.held[reg][0])) {
                moved = true;
                differ(What::kAddress, own_shown + " is written at offset " + hex(*b - mod.p.base) + "; the map has " + name + " at " + offset, place(Module::last(mod.at_write.at(*b), own, mod.held[reg][0].at)));
            }
        }
        if (moved) return said;  // (the rest of it would be said of another register)
        if (wants && any_written && !by_own())
            for (const auto& v : ws)
                for (const Module::Written& w : v)
                    if (size_t whose = 0; mod.is_another(reg, w.root, w.bit, &whose) && !own.empty()) {
                        differ(What::kAddress, "a write at offset " + offset + " changes " + mod.shown(w.root, w.bit) + "; the map has " + name + " there", place(Module::last(mod.at_write.at(mod.lane_of(r, 0, exact).first), w.root, w.bit)));
                        return said;
                    }
        said.nothing = wants && !any_written;
        // (Not a flip-flop of this module: whoever has it is not followed.)
        for (size_t f = 0; f < fields.size(); ++f) {
            bool got = false;
            const u32 end = std::min(fields[f].lsb + fields[f].width, 64u);
            for (u32 b = fields[f].lsb; b < end; ++b) got |= !ws[b].empty();
            if (!as(f).write || got || fields[f].lsb >= end) continue;
            const auto [address, lane] = mod.lane_of(r, fields[f].lsb, exact);
            if (const std::string taker = mod.wide_ ? mod.taker(address, lane, end - fields[f].lsb) : std::string(); !taker.empty()) said.nothing = false, not_told[f] = "what is written there goes to " + taker;
            else if (!lg.doubt().empty() && not_told[f].empty()) not_told[f] = lg.doubt() + " is not followed";
        }

        // What a read there gives.
        const auto read_bit = [&](u32 b) -> std::optional<Bit> {
            const auto [a, lane] = mod.lane_of(r, b, exact);
            const auto s = mod.at_read.find(a);
            if (s == mod.at_read.end() || lane >= s->second.read.size()) return std::nullopt;
            return s->second.read[lane];
        };
        const auto read_place = [&](u32 b) {
            const auto s = mod.at_read.find(mod.lane_of(r, b, exact).first);
            return s == mod.at_read.end() || s->second.read_where.empty() ? said.at : place(Module::last(s->second.read_where, mod.lane_of(r, b, exact).second));
        };
        const auto write_place = [&](const std::string& root, u32 bit) {
            const auto s = mod.at_write.find(mod.lane_of(r, 0, exact).first);
            if (s != mod.at_write.end())
                if (const RtlLogic::Where w = Module::last(s->second, root, bit); w.line) return place(w);
            return said.at;
        };

        if (mod.reads) {
            bool reads_own = false;
            std::optional<size_t> other;
            std::set<u32> of_all;
            for (size_t f = 0; f < fields.size(); ++f)
                for (u32 b = fields[f].lsb; as(f).read && b < std::min(fields[f].lsb + fields[f].width, 64u); ++b)
                    if (const std::optional<Bit> x = read_bit(b)) of_all.insert_range(lg.depends(*x));
            for (const u32 v : of_all) {
                const RtlLogic::Leaf& l = lg.leaf(v);
                size_t whose = 0;
                if (mod.is_of(reg, l.name, l.bit)) reads_own = true;
                else if (mod.is_another(reg, l.name, l.bit, &whose) && !other) other = whose;
            }
            if (!own.empty() && other && !reads_own) {
                differ(What::kAddress, "a read at offset " + offset + " gives " + mod.held[*other][0].shown + "; the map has " + name + " there", read_place(0));
                return said;
            }
        }

        std::set<std::string> done;  // (what is said of the whole register once)
        for (size_t f = 0; f < fields.size(); ++f) {
            const SvdField& x = fields[f];
            const Access want = as(f);
            const u32 end = std::min(x.lsb + x.width, 64u);
            if (x.lsb >= end) continue;
            // Written.
            u32 got = 0, high = 0;
            std::string root;
            u32 root_bit = 0;
            bool own_written = false, wrong_way = false;
            Way seen_way = Way::kNone;
            for (u32 b = x.lsb; b < end; ++b) {
                bool some = false, right = false;
                for (const Module::Written& w : ws[b]) {
                    const bool field_own = std::ranges::any_of(mod.held[reg], [&](const Held& h) { return h.root == w.root && w.bit >= h.at && w.bit < h.at + h.width && (!h.field || h.field->name == x.name); });
                    if (w.way == Way::kUnread) continue;
                    some = true;
                    if (root.empty()) root = w.root, root_bit = w.bit;
                    own_written |= mod.is_of(reg, w.root, w.bit);
                    // (Of a bit that only tells the rest what to do, an acknowledge, nothing says how.)
                    right |= w.way == want.way || want.way == Way::kOther || w.way == Way::kOther || (!want.read && want.way == Way::kPlain && !field_own);
                    if (seen_way == Way::kNone) seen_way = w.way;
                }
                if (some) ++got, high = b;
                wrong_way |= some && !right;
            }
            const bool still = unread.empty() && not_told[f].empty();
            // (Flip-flops named for the field that take other bits than its own.)
            if (want.write && still && mod.writes) {
                const auto s = mod.at_write.find(mod.lane_of(r, x.lsb, exact).first);
                const u32 lane = mod.lane_of(r, x.lsb, exact).second;
                std::optional<u32> took;
                const Held* by = nullptr;
                for (const Held& h : mod.held[reg]) {
                    if (!h.field || h.field->name != x.name || s == mod.at_write.end() || by) continue;
                    const auto takes = [&](u32 k) {
                        const Way w = mod.way_of(s->second, h.root, h.at, k).way;
                        return w != Way::kNone && w != Way::kUnread;
                    };
                    if (takes(lane)) continue;
                    for (u32 k = 0; k < mod.bus && !took; ++k)
                        if (takes(k)) took = k, by = &h;
                }
                if (by) {
                    differ(What::kWidth, by->shown + " takes bit " + std::to_string(*took) + " of what is written; the map has " + of(f) + " at " + bits_word(end - 1, x.lsb), write_place(by->root, by->at));
                    continue;
                }
            }
            if (want.write && still) {
                if (!got) {
                    said.lacks = true;
                    if (!any_written) {
                        if (done.insert("write").second) differ(What::kAccess, "nothing takes what is written at offset " + offset + "; the map has " + name + " there, " + want.said, said.at);
                    } else
                        differ(What::kAccess, "nothing takes what is written to " + of(f) + " (" + bits_word(end - 1, x.lsb) + "); the map has it " + want.said, said.at);
                } else if (got < end - x.lsb && !plain) {
                    differ(What::kWidth, of(f) + " is " + std::to_string(x.width) + " bits in the map, and " + mod.shown(root, root_bit) + " keeps " + std::to_string(got) + " of what is written (up to bit " + std::to_string(high) + ")", write_place(root, root_bit));
                } else if (wrong_way) {
                    differ(What::kAccess, "the map has " + of(f) + " " + want.said + "; " + mod.shown(root, root_bit) + " " + way_word(seen_way), write_place(root, root_bit));
                } else if (!plain && (fields.size() == 1 || std::ranges::any_of(mod.held[reg], [&](const Held& h) { return h.field && h.field->name == x.name && h.root == root; }))) {
                    // (Flip-flops of the field's own that go on past it.)
                    u32 more = 0, to = std::min(r.size, 64u);
                    for (const SvdField& o : fields)
                        if (o.lsb >= end) to = std::min(to, o.lsb);
                    for (u32 b = end; b < to; ++b) {
                        bool on = false;
                        for (const Module::Written& w : mod.written(reg, b, exact)) on |= w.root == root && w.way == want.way;
                        if (!on) break;
                        ++more;
                    }
                    if (more) differ(What::kWidth, of(f) + " is " + std::to_string(x.width) + " bits in the map; " + mod.shown(root, root_bit) + " keeps " + std::to_string(x.width + more), write_place(root, root_bit));
                }
            } else if (!want.write && got && own_written && space.among(r.address, 1).size() < 2) {
                differ(What::kAccess, "the map has " + of(f) + " " + want.said + "; a write at offset " + offset + " changes " + mod.shown(root, root_bit), write_place(root, root_bit));
            }

            // Read.
            u64 constant = 0;
            u32 known = 0, zero = 0, moving = 0;
            std::string why;
            bool gives_written = false;
            for (u32 b = x.lsb; b < end; ++b) {
                const std::optional<Bit> v = read_bit(b);
                if (!v) continue;
                ++known;
                if (*v <= BitLogic::kOne) {
                    constant |= u64{*v} << (b - x.lsb);
                    zero += *v == BitLogic::kZero;
                    continue;
                }
                bool some = false;
                for (const u32 l : lg.logic().of(*v)) {
                    // (What an instance gives is a signal as any other, of one that is only read.)
                    if (!lg.leaf(l).why.empty() && why.empty() && (want.write || lg.leaf(l).name.empty())) why = lg.leaf(l).why;
                    some = true;
                    for (const Module::Written& w : ws[b]) gives_written |= lg.leaf(l).name == w.root && lg.leaf(l).bit == w.bit;
                }
                moving += some;
            }
            const u64 field_mask = x.width >= 64 ? ~u64{0} : (u64{1} << x.width) - 1;
            const u64 said_reset = r.reset >> x.lsb & field_mask, reset_mask = r.reset_mask >> x.lsb & field_mask;
            bool held_constant = false;
            if (!mod.reads) {
                if (want.read && still) not_told[f] = "what " + mod.m.name + " gives to a read cannot be told";
            } else if (want.read && known) {
                if (!moving) {
                    held_constant = true;
                    if (!want.write && reset_mask) {
                        if ((constant ^ said_reset) & reset_mask) {
                            bool there = false;
                            for (const Held& h : mod.held[reg]) there |= !h.field || h.field->name == x.name;
                            if (there && !constant) differ(What::kAccess, "a read at offset " + offset + " gives nothing of " + of(f) + ": 0 whatever it holds", read_place(x.lsb));
                            else differ(What::kReset, of(f) + " always reads as " + hex(constant) + "; the map gives it " + hex(said_reset), read_place(x.lsb));
                        } else if (std::ranges::any_of(mod.held[reg], [&](const Held& h) { return !h.field || h.field->name == x.name; })) {
                            differ(What::kAccess, "a read at offset " + offset + " gives nothing of " + of(f) + ": " + hex(constant) + " whatever it holds", read_place(x.lsb));
                        }
                    } else if (want.write && got) {
                        differ(What::kAccess, "the map has " + of(f) + " " + want.said + "; a read at offset " + offset + " gives " + hex(constant) + " whatever was written", read_place(x.lsb));
                    }
                } else if (zero && moving + zero == known && !plain && want.write && got == end - x.lsb) {
                    differ(What::kWidth, of(f) + " is " + std::to_string(x.width) + " bits in the map; a read gives " + std::to_string(moving) + " of them", read_place(x.lsb));
                } else if (zero && !want.write && !plain && moving < x.width) {
                    // (What is read is narrower than the field: a count of fewer bits, which may never need the rest.)
                    u32 top = 0;
                    for (u32 b = x.lsb; b < end; ++b)
                        if (const std::optional<Bit> v = read_bit(b); v && *v > BitLogic::kOne) top = b - x.lsb + 1;
                    if (top < x.width) differ(What::kWidth, of(f) + " is " + std::to_string(x.width) + " bits in the map; a read gives " + std::to_string(top), read_place(x.lsb));
                } else if (!why.empty() && still && !gives_written && (want.write || reset_mask)) {
                    bool ours = false;
                    for (u32 b = x.lsb; b < end; ++b)
                        if (const std::optional<Bit> v = read_bit(b))
                            for (const u32 l : lg.logic().of(*v)) ours |= mod.is_of(reg, lg.leaf(l).name, lg.leaf(l).bit);
                    if (!ours) not_told[f] = "what a read gives of it: " + why;
                }
            } else if (!want.read && gives_written) {
                differ(What::kAccess, "the map has " + of(f) + " write-only; a read at offset " + offset + " gives it back", read_place(x.lsb));
            }
            // (Written on one lane, read on another.)
            if (want.read && want.write && got && still)
                for (u32 b = x.lsb; b < end; ++b) {
                    const std::optional<Bit> v = read_bit(b);
                    const i64 var = v ? lg.logic().is_var(*v) : -1;
                    if (var < 0) continue;
                    const RtlLogic::Leaf& l = lg.leaf(static_cast<u32>(var));
                    if (l.name.empty() || std::ranges::any_of(ws[b], [&](const Module::Written& w) { return w.root == l.name && w.bit == l.bit; })) continue;
                    std::optional<u32> from;
                    for (u32 o = 0; o < 64 && !from; ++o)
                        if (std::ranges::any_of(ws[o], [&](const Module::Written& w) { return w.root == l.name && w.bit == l.bit; })) from = o;
                    if (!from) continue;
                    differ(What::kWidth, "bit " + std::to_string(b) + " of a read of " + name + " is what was written to bit " + std::to_string(*from), read_place(x.lsb));
                    break;
                }
            // Cleared by a read.
            if (r.read_changes && mod.reads && mod.at_read.size() > 1 && !own.empty()) {
                const auto s = mod.at_read.find(mod.lane_of(r, x.lsb, exact).first);
                bool clears = false, kept = false;
                for (const Held& h : mod.held[reg])
                    for (u32 b = h.at; s != mod.at_read.end() && b < h.at + h.width && b < s->second.next.at(h.root).size(); ++b)
                        kept = true, clears |= s->second.next.at(h.root)[b] != mod.base_read.at(h.root)[b];
                if (kept && !clears && done.insert("clear").second) differ(What::kAccess, "the map has " + name + " changed by a read; a read at offset " + offset + " leaves " + own_shown + " as it is", read_place(x.lsb));
            }

            // Its reset.
            if (!reset_mask || held_constant) continue;
            u64 value = 0, have = 0;
            std::string kept;
            bool none = false;
            u32 kept_bit = 0;
            for (u32 b = x.lsb; b < end; ++b) {
                if (!(reset_mask >> (b - x.lsb) & 1)) continue;
                std::string in;
                u32 bit = 0;
                for (const Module::Written& w : ws[b])
                    if (w.way != Way::kUnread && in.empty() && (want.write || mod.is_of(reg, w.root, w.bit))) in = w.root, bit = w.bit;
                if (in.empty())
                    if (const std::optional<Bit> v = read_bit(b))
                        if (const i64 var = lg.logic().is_var(*v); var >= 0 && mod.wanted.contains(lg.leaf(static_cast<u32>(var)).name)) in = lg.leaf(static_cast<u32>(var)).name, bit = lg.leaf(static_cast<u32>(var)).bit;
                if (in.empty()) continue;
                Bit v = mod.reset.next.at(in)[bit];
                if (mod.resetting.empty() || v == lg.present(in)[bit]) {
                    const std::optional<Bits> start = lg.start(in);
                    if (!start || bit >= start->size()) {
                        // (A value the hardware gives it at every clock needs no reset to be right.)
                        if (want.write) none = true, kept = in, kept_bit = bit;
                        continue;
                    }
                    v = (*start)[bit];
                }
                if (v > BitLogic::kOne) continue;
                kept = in, kept_bit = bit;
                have |= u64{1} << (b - x.lsb), value |= u64{v} << (b - x.lsb);
            }
            const RtlLogic::Where w = Module::last(mod.reset, kept, kept_bit);
            if ((value ^ said_reset) & have)
                differ(What::kReset, of(f) + " resets to " + hex(value) + " in " + mod.shown(kept, kept_bit) + "; the map gives it " + hex(said_reset), w.line ? place(w) : declared(kept));
            else if (none && done.insert("reset").second)
                differ(What::kReset, "nothing resets " + mod.shown(kept, kept_bit) + "; the map gives " + of(f) + " " + hex(said_reset) + " at a reset", declared(kept));
        }
        // (One reason: the first, with the fields it is said of where they are not all.)
        for (size_t f = 0; f < fields.size() && unread.empty(); ++f) {
            if (not_told[f].empty()) continue;
            std::string who;
            size_t n = 0;
            for (size_t k = f; k < fields.size(); ++k)
                if (not_told[k] == not_told[f] && ++n <= 3) who += (who.empty() ? "" : ", ") + fields[k].name;
            unread = n == fields.size() || who.empty() ? not_told[f] : who + (n > 3 ? " and " + std::to_string(n - 3) + " more" : "") + ": " + not_told[f];
        }
        said.unread = unread;
        return said;
    }

    void peripheral(const SvdPeripheral& p) {
        std::vector<std::vector<RegSignal>> named;
        std::map<std::string, size_t> count;
        for (const SvdRegister& r : p.registers) {
            named.push_back(reg_signals(ix, {&p, &r}, 64));
            std::set<std::string> in;
            for (const RegSignal& s : named.back()) in.insert(s.module);
            for (const std::string& m : in) ++count[m];
        }
        // (Those named for the peripheral before those that only have such signals.)
        const std::vector<std::string> own = reg_modules(ix, p);
        if (!own.empty()) std::erase_if(count, [&](const auto& c) { return c.second < 3 || c.second * 2 < p.registers.size(); });
        for (const auto& [m, x] : ix.modules)
            if (!count.contains(m) && !banks_of(x.signals, p).empty()) count[m] = p.registers.size();
        std::string family = lower(p.name);
        while (!family.empty() && std::isdigit(static_cast<unsigned char>(family.back()))) family.pop_back();
        for (const std::string& m : own) count[m] += lower(m).find(family) != std::string::npos ? 2000 : 1000;
        std::vector<std::pair<size_t, std::string>> order;
        for (const auto& [m, n] : count) order.emplace_back(n, m);
        std::ranges::stable_sort(order, std::greater{}, &std::pair<size_t, std::string>::first);
        if (order.size() > 5) order.resize(5);
        std::vector<const RtlFile*> all;
        for (const CdcSourceFile& f : files) all.push_back(f.rtl.get());

        std::vector<std::optional<Said>> got(p.registers.size());
        std::string why;
        HdlPlace where;
        for (const auto& [n, name] : order) {
            if (stop && stop()) return;
            const CdcSourceFile* in = nullptr;
            const RtlModule* m = nullptr;
            for (const CdcSourceFile& f : files)
                for (const RtlModule& x : f.rtl->modules)
                    if (x.name == name && !m) m = &x, in = &f;
            if (!m) continue;
            if (std::ranges::all_of(m->processes, [](const RtlProcess& pr) { return pr.timed; }) && !m->processes.empty()) continue;  // (a testbench)
            Module mod(space, ix, p, all, *in, *m, stop);
            const size_t held = mod.find_held(named);
            if (!mod.bank_elsewhere.empty()) {
                RegDiffer d{RegDiffer::What::kAddress, reg_full({&p, &p.registers[0]}), {}, ix.modules.at(name).signals.at(mod.bank_elsewhere), map_of(p.registers[0]), {}};
                d.message = mod.bank_elsewhere + " is not chosen at " + hex(p.registers[0].address) + ", where the map has " + p.name;
                for (size_t i = 1; i < p.registers.size(); ++i) d.also.push_back(reg_full({&p, &p.registers[i]}));
                out.differ.push_back(std::move(d));
                return;
            }
            const std::string empty = !mod.bare.empty() ? mod.bare.begin()->second : [&]() -> std::string {
                for (const std::string& r : mod.lg.registers())
                    if (mod.lg.no_bits(r)) return r;
                return {};
            }();
            // (With parameters nobody gives a value to, a peripheral may have none of its registers.)
            const auto because = [&](std::string s) { return empty.empty() ? s : s + "; its " + empty + " has no bits, with the parameters the design gives it"; };
            mod.arrays = held == 0;
            if (held)
                for (const auto& v : mod.held)
                    for (const Held& h : v) mod.wanted.insert(h.root);
            // (Registers with no name of the map's: an array of them, or the module is the peripheral's by its own name.)
            if (!held)
                for (const std::string& r : mod.lg.registers())
                    if (mod.lg.width(r) > 1 && mod.lg.width_known(r)) mod.wanted.insert(r);
            if (mod.wanted.empty()) {
                if (!empty.empty() && why.empty()) why = empty + " in " + name + " has no bits, with the parameters the design gives it";
                continue;
            }
            const auto at = ix.modules.find(name);
            std::string not_this;
            mod.lg.want(mod.wanted);
            mod.find_resets();
            if (!mod.find_bus(&not_this)) {
                if (stop && stop()) return;
                if (why.empty()) why = because(not_this), where = at == ix.modules.end() ? HdlPlace{} : at->second.at;
                continue;
            }
            if (!held && !(mod.writes && mod.reads && mod.data)) continue;
            // (An unnamed register may also be written by what this module knows nothing of: only those that are named, or all where none is.)
            std::vector<std::pair<size_t, Said>> said;
            size_t nothing = 0, asked = 0;
            for (size_t i = 0; i < p.registers.size(); ++i) {
                if (got[i] && got[i]->unread.empty()) continue;
                if (stop && stop()) return;
                Said s = check(mod, i);
                if ((s.nothing || s.lacks) && mod.data && !mod.wide_) mod.widen(), s = check(mod, i);
                said.emplace_back(i, std::move(s));
                ++asked, nothing += said.back().second.nothing;
            }
            const bool lost = mod.lg.logic().full() || (nothing > 2 && nothing * 2 > asked);
            for (auto& [i, s] : said) {
                if (lost) s.differ.clear(), s.unread = mod.lg.logic().full() ? name + " is too large to follow" : because("how " + name + " decodes an address cannot be told");
                // (Nothing of it in this module: in another, or nowhere.)
                if (s.nothing && mod.held[i].empty() && order.size() > 1 && !got[i] && s.differ.size() == 1) {
                    const bool other = std::ranges::any_of(named[i], [&, nm = name](const RegSignal& x) { return x.module != nm; });
                    if (other) continue;
                }
                got[i] = std::move(s);
            }
            if (std::ranges::all_of(got, [](const std::optional<Said>& s) { return s && s->unread.empty(); })) break;
        }
        if (std::ranges::none_of(got, [](const std::optional<Said>& s) { return s.has_value(); })) {
            if (why.empty()) why = order.empty() ? "no signal of the design is named for its registers" : "no module of the design is seen to hold its registers";
            if (!own.empty() && why.starts_with("no module")) why = "nothing in " + own.front() + " is named for its registers";
            out.unread.push_back({p.name, why, where, p.registers.empty() ? HdlPlace{} : map_of(p.registers[0]), p.registers.size()});
            return;
        }
        // (Those that are not told for one reason are said once.)
        std::map<std::string, std::vector<size_t>> unread;
        for (size_t i = 0; i < p.registers.size(); ++i) {
            const std::string name = reg_full({&p, &p.registers[i]});
            if (!got[i]) {
                unread["no signal of the design is named for it"].push_back(i);
                continue;
            }
            Said& s = *got[i];
            if (s.differ.empty() && s.unread.empty()) out.agree[name] = s.at;
            if (!s.unread.empty()) unread[s.unread].push_back(i);
            for (RegDiffer& d : s.differ) out.differ.push_back(std::move(d));
        }
        for (const auto& [reason, all_] : unread) {
            const SvdRegister& r = p.registers[all_.front()];
            std::string name = reg_full({&p, &r});
            if (all_.size() == p.registers.size() && all_.size() > 1) name = p.name;
            else if (all_.size() > 1) name += " and " + std::to_string(all_.size() - 1) + " more";
            out.unread.push_back({name, reason, got[all_.front()] ? got[all_.front()]->at : HdlPlace{}, map_of(r), all_.size()});
        }
    }
};

}  // namespace

RegSide regs_in_rtl(const RegSpace& space, std::vector<std::pair<std::string, std::string>> sources, const RegStop& stop) {
    // (A Verilog design's `define's are those of all its files: the addresses are often in one of their own.)
    std::map<std::string, std::string, std::less<>> defines;
    for (const auto& [path, text] : sources)
        if (!vhdl_source_name(path)) verilog_defines(text, &defines);
    if (!defines.empty())
        for (auto& [path, text] : sources)
            if (!vhdl_source_name(path)) text = verilog_expanded(text, defines);
    if (stop && stop()) return {};
    const HdlIndex ix = hdl_index(sources);
    std::vector<CdcSourceFile> files;
    for (const auto& [path, text] : sources) {
        if (stop && stop()) return {};
        files.push_back({path, std::make_shared<const RtlFile>(vhdl_source_name(path) ? rtl_read_vhdl(text, &ix) : rtl_read_verilog(text))});
    }
    Rtl rtl{space, ix, files, stop, {}};
    // (Of a map used more than once, timer0 and timer1, what is said of the first is as true of the others.)
    std::map<std::string, const SvdPeripheral*> first;
    std::map<const SvdPeripheral*, std::vector<const SvdPeripheral*>> alike;
    for (const SvdPeripheral& p : space.svd()->peripherals) {
        if (p.registers.empty()) continue;
        std::string shape;
        for (const SvdRegister& r : p.registers) {
            const RegSpace::Place at = space.place(r);
            shape += at.file + ":" + std::to_string(at.line) + ":" + r.name + "@" + std::to_string(r.address - p.base) + ";";
        }
        const auto [it, fresh] = first.try_emplace(shape, &p);
        if (fresh) rtl.peripheral(p);
        else alike[it->second].push_back(&p);
        if (stop && stop()) return {};
    }
    RegSide& out = rtl.out;
    for (const auto& [p, others] : alike) {
        std::map<std::string, size_t> own;
        for (size_t i = 0; i < p->registers.size(); ++i) own[reg_full({p, &p->registers[i]})] = i;
        for (const SvdPeripheral* o : others) {
            for (const auto& [name, i] : own)
                if (const auto at = out.agree.find(name); at != out.agree.end()) out.agree[reg_full({o, &o->registers[i]})] = at->second;
            for (RegDiffer& d : out.differ)
                if (const auto at = own.find(d.reg); at != own.end()) d.also.push_back(reg_full({o, &o->registers[at->second]}));
        }
        for (RegUnread& u : out.unread)
            if (u.reg == p->name || u.reg.starts_with(p->name + ".")) u.registers *= others.size() + 1;
    }
    return std::move(rtl.out);
}

}  // namespace blit
