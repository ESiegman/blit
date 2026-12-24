// What C++ exceptions add to each function of an object file (excost.hpp).
#include "excost.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <unordered_map>

#include "addrsrc.hpp"
#include "debuginfo.hpp"
#include "dwarf.hpp"

namespace blit {

namespace {

using dwarf::Cursor;

// ---------------------------------------------------------------- names

std::string_view plain(const BinFile& f, std::string_view name) {
    if (f.prefix && name.starts_with(f.prefix)) name.remove_prefix(1);
    return name;
}

// The type a reference to its type information is of ("": it is none), by
// way of the pointer to it a compiler may keep.
std::string type_named(const BinFile& f, const std::vector<BinRef>& refs, const BinRef& r, bool again = true) {
    std::string_view n = plain(f, ref_name(f, r));
    if (n.starts_with("DW.ref.")) n.remove_prefix(7);
    if (n.starts_with("_ZTI")) {
        std::string s = demangled(n);
        constexpr std::string_view kOf = "typeinfo for ";
        return s.starts_with(kOf) ? s.substr(kOf.size()) : s;
    }
    if (again && r.target != ~0u)
        if (const auto there = refs_between(refs, r.target, r.value, r.value + 1); !there.empty()) return type_named(f, refs, there[0], false);
    return {};
}

// Functions that never come back, by their symbols: what is after a call of
// one is not reached from it.
bool no_return(std::string_view n) {
    static constexpr std::string_view kNames[] = {
        "__cxa_throw", "__cxa_rethrow", "_Unwind_Resume", "__cxa_end_cleanup", "__cxa_bad_cast", "__cxa_bad_typeid", "__cxa_call_unexpected", "__cxa_call_terminate",
        "__cxa_throw_bad_array_new_length", "__cxa_pure_virtual", "__cxa_deleted_virtual", "__clang_call_terminate", "_ZSt9terminatev", "_ZSt17rethrow_exceptionNSt15__exception_ptr13exception_ptrE",
        "abort", "exit", "_exit", "_Exit", "quick_exit", "__stack_chk_fail", "__assert_fail", "__assert_rtn", "__assert_func", "longjmp",
    };
    return std::ranges::find(kNames, n) != std::end(kNames);
}
// Those that throw: the runtime's own, and the standard library's
// std::__throw_length_error and the rest.
bool throws(std::string_view n) {
    return n == "__cxa_throw" || n == "__cxa_rethrow" || n == "__cxa_bad_cast" || n == "__cxa_bad_typeid" || n == "__cxa_throw_bad_array_new_length" || n == "_ZSt17rethrow_exceptionNSt15__exception_ptr13exception_ptrE" ||
           (n.starts_with("_ZSt") && n.find("__throw_") != std::string_view::npos) || (n.starts_with("_ZNSt3__1") && n.find("__throw_") != std::string_view::npos);
}
bool terminates(std::string_view n) { return n == "__clang_call_terminate" || n == "_ZSt9terminatev" || n == "__cxa_call_terminate" || n == "__cxa_call_unexpected"; }

// A part of a function its compiler put elsewhere is of that function: its
// name without what was added ("" it is whole).
std::string_view part_of(std::string_view name) {
    for (const std::string_view more : {".cold", ".eh"})
        if (const size_t at = name.find(more); at != std::string_view::npos && at && (at + more.size() == name.size() || name[at + more.size()] == '.')) return name.substr(0, at);
    return {};
}

// A function as a person knows it. A coroutine is several: its body and what
// destroys it have the coroutine's name and a word more, or, GCC's, the name
// of a function that is given its frame.
std::string function_name(std::string_view symbol, bool* body) {
    static constexpr std::tuple<std::string_view, const char*, bool> kParts[] = {
        {".actor", ", its body", true}, {".resume", ", its body", true}, {".destroy", ", destroyed", false}, {".cleanup", ", destroyed before it ran", false}};
    std::string more;
    for (const auto& [end, words, is] : kParts)
        if (symbol.ends_with(end)) symbol.remove_suffix(end.size()), more = words, *body = is;
    constexpr std::string_view kFrame = ".Frame";
    if (const size_t frame = symbol.rfind(kFrame); !more.empty() && frame != std::string_view::npos)
        // (GCC's: the frame's type is in the name, by the coroutine's own symbol after its length.)
        for (size_t at = symbol.find("_Z", 1); at != std::string_view::npos && at < frame; at = symbol.find("_Z", at + 1)) {
            const std::string length = std::to_string(frame + kFrame.size() - at);
            if (at >= length.size() && symbol.substr(at - length.size(), length.size()) == length) return demangled(symbol.substr(at, frame - at)) + more;
        }
    std::string name = demangled(symbol);
    if (symbol.ends_with("D0Ev") && name != symbol) name += " and delete";
    return name + more;
}

// ---------------------------------------------------------------- the unwinder's tables

// A function's entry in one: its size, and where its table of what to do is.
struct Entry {
    u32 section = ~0u;  // the function's
    u64 at = 0;
    u64 size = 0;
    u32 table_section = ~0u;
    u64 table = 0, table_end = 0;  // (table_end: 0 up to the next one)
    bool packed = false;           // Apple's, which its linker keeps in place of the .eh_frame one
    bool frame = false;            // an .eh_frame's
};
struct Unwind {
    std::vector<Entry> entries;
    u64 shared = 0;
};

struct Section {
    const BinFile& f;
    const std::vector<BinRef>& refs;
    u32 index;
    const BinSection& s = f.sections[index];
    bool little = f.code.little;
    u32 word = f.code.wide ? 8 : 4;

    // What the field at an address refers to; one with no reference left to
    // write (a Mach-O's distances in one file) by what is in it.
    std::optional<BinRef> ref(u64 at, u32 bytes, bool near) const {
        const BinRef* found = nullptr;
        for (const BinRef& r : refs_between(refs, index, at, at + 1))
            if (r.how != BinRef::kSub) found = &r;
        if (found) return *found;
        Cursor c{s.bytes, at - s.addr, little};
        u64 v = c.u(bytes);
        if (!c.ok || !v) return {};
        if (bytes == 4 && v >> 31 & 1 && near) v |= ~0ull << 32;
        BinRef r;
        r.value = near ? at + v : v;
        for (u32 i = 0; i < f.sections.size() && r.target == ~0u; ++i)
            if (const BinSection& o = f.sections[i]; o.loaded && (o.addr || f.elf == nullptr) && r.value >= o.addr && r.value < o.addr + o.size) r.target = i;
        return r.target == ~0u ? std::nullopt : std::optional(r);
    }
};

// How wide a pointer is written, by its encoding (DW_EH_PE_*; 0: none is).
u32 encoded_bytes(u8 how, u32 word) {
    if (how == 0xff) return 0;
    switch (how & 7) {
    case 0: return word;
    case 2: return 2;
    case 3: return 4;
    case 4: return 8;
    default: return 0;
    }
}

// .eh_frame: a description shared by many (a CIE), then one a function.
void eh_frame(const Section& s, Unwind* out) {
    struct Shared {
        u8 pointer = 0, table = 0xff;
        bool sized = false;
    };
    std::map<u64, Shared> all;
    Cursor c{s.s.bytes, 0, s.little};
    while (c.ok && c.left() >= 4) {
        const u64 from = c.at;
        u64 length = c.u(4);
        const bool wide = length == 0xffffffff;
        if (wide) length = c.u(8);
        const u64 id_at = c.at;
        if (!length) {
            out->shared += 4;
            continue;
        }
        if (!c.ok || length > c.left()) return;
        const u64 end = id_at + length, id = c.u(wide ? 8 : 4);
        if (!id) {
            out->shared += end - from;
            Shared d;
            const u8 version = static_cast<u8>(c.u(1));
            const std::string_view more = c.cstr();
            if (version >= 4) c.skip(2);
            c.uleb(), c.sleb();
            version == 1 ? void(c.u(1)) : void(c.uleb());
            if (more.starts_with('z')) {
                d.sized = true, c.uleb();
                for (const char k : more.substr(1)) {
                    if (k == 'R') d.pointer = static_cast<u8>(c.u(1));
                    else if (k == 'L') d.table = static_cast<u8>(c.u(1));
                    else if (k == 'P') {
                        const u8 how = static_cast<u8>(c.u(1));
                        c.skip(encoded_bytes(how, s.word));
                    } else if (k != 'S' && k != 'B' && k != 'G') break;
                }
            }
            all[from] = d;
        } else {
            const auto shared = all.find(id_at - id);
            const Shared d = shared == all.end() ? Shared{} : shared->second;
            Entry e;
            e.size = end - from, e.frame = true;
            const u32 bytes = encoded_bytes(d.pointer, s.word);
            if (const auto r = s.ref(s.s.addr + c.at, bytes, d.pointer & 0x70)) e.section = r->target, e.at = r->value;
            c.skip(2 * u64{bytes});
            if (d.sized) c.uleb();
            if (const u32 n = encoded_bytes(d.table, s.word); n && c.ok)
                if (const auto r = s.ref(s.s.addr + c.at, n, d.table & 0x70)) e.table_section = r->target, e.table = r->value;
            if (e.section != ~0u) out->entries.push_back(e);
            else out->shared += e.size;
        }
        c.at = end, c.ok = true;
    }
}

// Arm's: two words a function, in the order of their addresses, the second
// a distance to the rest of it in .ARM.extab where the word itself has not
// room for it.
void arm_exidx(const Section& s, Unwind* out) {
    for (u64 at = 0; at + 8 <= s.s.bytes.size(); at += 8) {
        Entry e;
        e.size = 8;
        const auto of = s.ref(s.s.addr + at, 4, true);
        if (!of) {
            out->shared += 8;
            continue;
        }
        e.section = of->target, e.at = of->value;
        const auto rest = refs_between(s.refs, s.index, s.s.addr + at + 4, s.s.addr + at + 5);
        if (!rest.empty() && rest[0].target != ~0u) {
            const BinSection& t = s.f.sections[rest[0].target];
            // (Up to the next function's.)
            u64 end = t.addr + t.size;
            for (const BinRef& r : s.refs)
                if (r.section == s.index && r.target == rest[0].target && r.value > rest[0].value && (r.at - s.s.addr) % 8 == 4) end = std::min(end, r.value);
            Cursor c{t.bytes, rest[0].value - t.addr, s.little};
            const u64 first = c.u(4);
            if (first >> 31 && !refs_between(s.refs, rest[0].target, rest[0].value, rest[0].value + 1).size()) {
                e.size += end - rest[0].value;  // (one of the runtime's own three ways: the unwinding, and no table)
            } else {
                const u64 more = c.u(4) >> 24;  // (words of unwinding after this one)
                c.skip(more * 4);
                e.table_section = rest[0].target, e.table = t.addr + c.at, e.table_end = end;
                e.size += std::min(e.table, end) - rest[0].value;
                if (!c.ok || e.table >= end) e.table_section = ~0u;
            }
        }
        out->entries.push_back(e);
    }
}

// Apple's: a row a function, which its linker packs into a table of its own
// (four bytes for most, and eight more for one with a table of what to do).
void compact_unwind(const Section& s, Unwind* out) {
    const u32 w = s.word, row = 3 * w + 8;
    for (u64 at = 0; at + row <= s.s.bytes.size(); at += row) {
        Entry e;
        const auto of = s.ref(s.s.addr + at, w, false);
        if (!of) continue;
        e.section = of->target, e.at = of->value, e.size = 4;
        // (Where its four bytes say that they have no room for it, the other one has it.)
        Cursor c{s.s.bytes, at + w + 4, s.little};
        e.packed = (c.u(4) >> 24 & 15) != (s.f.code.machine == 183 ? 3u : 4u);
        if (const auto table = s.ref(s.s.addr + at + 2 * w + 8, w, false)) e.table_section = table->target, e.table = table->value, e.size += 8;
        out->entries.push_back(e);
    }
}

struct UnwindKind {
    std::string_view section;  // the start of its sections' names
    void (*read)(const Section&, Unwind*);
};
constexpr UnwindKind kUnwind[] = {{".eh_frame", eh_frame}, {".ARM.exidx", arm_exidx}, {"__LD,__compact_unwind", compact_unwind}, {"__TEXT,__eh_frame", eh_frame}};

// ---------------------------------------------------------------- the table of what to do where

struct Table {
    struct Site {
        u64 from = 0, size = 0;  // (from the function's start)
        u64 pad = 0;  // from the function's start (0: none, on it goes)
        u64 action = 0;
    };
    std::vector<Site> sites;
    bool quiet = false;  // (code no site covers: an exception there ends the program)
    struct Action {
        i64 filter = 0;
        u64 next = 0;
    };
    std::map<u64, Action> actions;  // by their place in the table, from 1
    u64 types = 0;   // where the types end, backwards from here (an address; 0: none are named)
    u8 type_how = 0xff;
};

// `bytes`: its section's, the distances written in.
Table read_table(const std::string& bytes, u64 addr, u64 at, bool little, u32 word) {
    Table t;
    Cursor c{bytes, at - addr, little};
    const auto encoded = [&](u8 how) -> u64 {
        if (how == 0xff) return 0;
        if ((how & 15) == 1) return c.uleb();
        if ((how & 15) == 9) return static_cast<u64>(c.sleb());
        return c.u(encoded_bytes(how, word));
    };
    const u8 start_how = static_cast<u8>(c.u(1));
    if (start_how != 0xff) encoded(start_how);  // (pads counted from elsewhere: a function in parts, not seen in an object)
    t.type_how = static_cast<u8>(c.u(1));
    if (t.type_how != 0xff) {
        const u64 to = c.uleb();
        t.types = addr + c.at + to;
    }
    const u8 how = static_cast<u8>(c.u(1));
    const u64 length = c.uleb(), end = c.at + length;
    if (!c.ok || length > c.left()) return t;
    while (c.at < end && c.ok) {
        Table::Site s;
        s.from = encoded(how), s.size = encoded(how);
        s.pad = encoded(how), s.action = c.uleb();
        if (c.ok) t.sites.push_back(s);
    }
    t.quiet = t.sites.empty();
    for (const Table::Site& s : t.sites)
        for (u64 a = s.action; a && !t.actions.contains(a);) {
            Cursor x{bytes, end + a - 1, little};
            Table::Action made;
            made.filter = x.sleb();
            const u64 from = x.at;
            const i64 next = x.sleb();
            if (!x.ok) break;
            made.next = next ? from + static_cast<u64>(next) - end + 1 : 0;
            t.actions[a] = made;
            a = made.next;
        }
    return t;
}

// ---------------------------------------------------------------- the code

struct Range {
    u32 section;
    u64 from, to;
};

// A function's code followed: what is reached from its start, what only
// from a landing pad, what can only end in a throw.
struct Flow {
    std::vector<const CodeInsn*> insns;
    std::vector<u8> normal, thrown, ending;
};
Flow follow(const ObjectCode& code, const std::vector<Range>& parts, const std::vector<LandingPad>& pads, char prefix) {
    Flow w;
    std::map<std::pair<u32, u64>, u32> where;
    for (const Range& p : parts)
        for (const CodeInsn& i : code.code(p.section, p.from, p.to)) where[{i.section, i.at}] = static_cast<u32>(w.insns.size()), w.insns.push_back(&i);
    const u32 n = static_cast<u32>(w.insns.size());
    w.normal.resize(n), w.thrown.resize(n), w.ending.resize(n);
    std::vector<u8> pad(n);
    for (const LandingPad& p : pads)
        if (const auto it = where.find({p.section, p.at}); it != where.end()) pad[it->second] = 1;
    const auto name = [&](const CodeInsn& i) {
        std::string_view s = i.callee;
        if (prefix && s.starts_with(prefix)) s.remove_prefix(1);
        return s;
    };
    bool table = false;
    std::vector<std::vector<u32>> to(n);
    for (u32 i = 0; i < n; ++i) {
        const CodeInsn& x = *w.insns[i];
        table = table || x.indirect;
        if (!x.ends && !(x.call && no_return(name(x))) && i + 1 < n && w.insns[i + 1]->section == x.section && w.insns[i + 1]->at == x.at + x.size && !pad[i + 1]) to[i].push_back(i + 1);
        if (x.to != CodeInsn::kNowhere)
            if (const auto it = where.find({x.to_section, x.to}); it != where.end()) to[i].push_back(it->second);
    }
    const auto reach = [&](u32 from, std::vector<u8>& seen, const std::vector<u8>* not_in) {
        std::vector<u32> left{from};
        while (!left.empty()) {
            const u32 i = left.back();
            left.pop_back();
            if (seen[i] || (not_in && (*not_in)[i])) continue;
            seen[i] = 1;
            left.insert(left.end(), to[i].begin(), to[i].end());
        }
    };
    if (n) reach(0, w.normal, nullptr);
    const auto from_pads = [&] {
        std::ranges::fill(w.thrown, u8{0});
        for (u32 i = 0; i < n; ++i)
            if (pad[i]) reach(i, w.thrown, &w.normal);
    };
    from_pads();
    // (A switch goes to its cases by a table: code nothing is seen to go to is one's.)
    for (u32 i = 0; i < n && table; ++i)
        if (!w.normal[i] && !w.thrown[i] && !pad[i]) reach(i, w.normal, nullptr), from_pads();
    // What can only end in a throw: from each back to where there is another way.
    std::vector<std::vector<u32>> from(n);
    std::vector<u32> ways(n);
    std::vector<u32> left;
    for (u32 i = 0; i < n; ++i) {
        ways[i] = static_cast<u32>(to[i].size());
        for (const u32 t : to[i]) from[t].push_back(i);
        if (w.normal[i] && throws(name(*w.insns[i]))) left.push_back(i), w.ending[i] = 1;
    }
    while (!left.empty()) {
        const u32 i = left.back();
        left.pop_back();
        for (const u32 b : from[i])
            if (!w.ending[b] && w.normal[b] && --ways[b] == 0) w.ending[b] = 1, left.push_back(b);
    }
    return w;
}

void once(std::vector<std::string>& list, std::string s) {
    if (!s.empty() && std::ranges::find(list, s) == list.end()) list.push_back(std::move(s));
}

// "ns::Lock" of "ns::Lock::~Lock()" ("": no destructor's name).
std::string destroyed(const std::string& name) {
    const size_t at = name.rfind("::~");
    return at == std::string::npos ? std::string() : name.substr(0, at);
}

// The lines of the code, by address, as the debug information has them.
struct Lines {
    struct Line {
        u32 line, unit, file;
    };
    std::map<u64, Line> at;
    explicit Lines(const DebugInfo* info) {
        if (!info) return;
        for (u32 u = 0; u < info->units().size(); ++u)
            for (const DebugLine& l : info->lines(u))
                if (!(l.row.flags & dwarf::LineRow::kEnd) && l.row.line) at.try_emplace(l.row.addr, Line{l.row.line, u, l.row.file});
    }
    u32 of(u64 addr) const {
        const auto it = at.upper_bound(addr);
        return it == at.begin() ? 0 : std::prev(it)->second.line;
    }
};

}  // namespace

bool object_unwinds(const BinFile& f) {
    return std::ranges::any_of(f.sections, [](const BinSection& s) { return s.size && std::ranges::any_of(kUnwind, [&](const UnwindKind& k) { return s.name.starts_with(k.section); }); });
}

ExceptionCost exception_cost(const BinFile& f, const ObjectCode& code, const DebugInfo* info) {
    ExceptionCost out;
    const std::vector<BinRef>& refs = code.refs();
    Unwind unwind;
    for (u32 i = 0; i < f.sections.size(); ++i)
        for (const UnwindKind& k : kUnwind)
            if (f.sections[i].size && f.sections[i].name.starts_with(k.section)) {
                k.read({f, refs, i}, &unwind);
                if (out.unwinder.empty()) out.unwinder = k.section;
                break;
            }
    out.shared = unwind.shared;
    if (!code.known()) out.no_code = "blit does not know how " + (f.machine.empty() ? "this processor" : f.machine) + "'s jumps are written";
    else if (code.insns().empty()) out.no_code = "no objdump read the object";

    // The functions, each with the parts of it kept elsewhere.
    struct Part {
        u32 of;
        Range code;
    };
    std::map<std::pair<u32, u64>, u32> at;            // (a function's start to its number)
    std::unordered_map<std::string_view, u32> named;  // (its symbol to that)
    std::vector<std::vector<Range>> parts;
    const auto each = [&](bool whole) {
        for (size_t i = 0; i < f.symbols.size(); ++i) {
            const BinSymbol& s = f.symbols[i];
            if (s.needed || s.kind != BinSymbol::kFunction || s.section >= f.sections.size() || !s.size || s.name.starts_with("ltmp")) continue;
            const std::string_view of = part_of(s.name);
            if (of.empty() != whole) continue;
            const Range r{s.section, s.addr, s.addr + s.size};
            if (!whole) {
                if (const auto it = named.find(of); it != named.end() && at.try_emplace({s.section, s.addr}, it->second).second) {
                    parts[it->second].push_back(r), out.functions[it->second].code += s.size;
                    continue;
                }
            }
            const auto [it, fresh] = at.try_emplace({s.section, s.addr}, static_cast<u32>(out.functions.size()));
            named.try_emplace(s.name, it->second);
            if (!fresh) continue;  // (another name of the same: a constructor's two)
            FunctionCost c;
            c.name = function_name(plain(f, s.name), &c.coroutine), c.section = s.section, c.at = s.addr, c.code = s.size;
            out.functions.push_back(std::move(c));
            parts.push_back({r});
        }
    };
    each(true), each(false);

    // Where each one's table starts, in order, for where it ends.
    std::map<u32, std::set<u64>> starts;
    for (const Entry& e : unwind.entries)
        if (e.table_section < f.sections.size()) starts[e.table_section].insert(e.table);
    std::map<u32, std::string> written;
    std::set<std::pair<u32, u64>> packed;
    for (const Entry& e : unwind.entries)
        if (e.packed) packed.emplace(e.section, e.at);
    for (const Entry& e : unwind.entries) {
        if (e.frame && packed.contains({e.section, e.at})) continue;
        const auto of = at.find({e.section, e.at});
        if (of == at.end()) {
            out.shared += e.size;
            continue;
        }
        FunctionCost& c = out.functions[of->second];
        c.unwind += e.size;
        if (e.table_section >= f.sections.size()) continue;
        const BinSection& s = f.sections[e.table_section];
        const auto next = starts[e.table_section].upper_bound(e.table);
        const u64 end = e.table_end ? e.table_end : next == starts[e.table_section].end() ? s.addr + s.size : *next;
        c.table += end - e.table;
        const auto [bytes, fresh] = written.try_emplace(e.table_section);
        if (fresh) bytes->second = refs_written(f, refs, e.table_section);
        const Table t = read_table(bytes->second, s.addr, e.table, f.code.little, f.code.wide ? 8 : 4);
        c.ends = c.ends || (t.quiet && e.section == c.section && e.at == c.at);
        const u32 each_type = encoded_bytes(t.type_how, f.code.wide ? 8 : 4);
        for (const Table::Site& site : t.sites) {
            if (!site.pad) continue;
            const u64 where = e.at + site.pad;
            auto p = std::ranges::find_if(c.pads, [&](const LandingPad& x) { return x.section == e.section && x.at == where; });
            if (p == c.pads.end()) p = c.pads.insert(c.pads.end(), LandingPad{e.section, 0, where, false, false, false, false, {}, {}});
            p->of.emplace_back(e.at + site.from, e.at + site.from + site.size);
            if (!site.action) p->cleanup = true;
            for (u64 a = site.action; a;) {
                const auto act = t.actions.find(a);
                if (act == t.actions.end()) break;
                if (const i64 filter = act->second.filter; !filter) {
                    p->cleanup = true;
                } else if (filter < 0) {
                    p->only = true;
                } else {
                    const u64 type = t.types - static_cast<u64>(filter) * each_type;
                    const auto r = refs_between(refs, e.table_section, type, type + 1);
                    if (r.empty()) p->all = true;
                    else once(p->catches, type_named(f, refs, r[0]));
                }
                a = act->second.next > a || act->second.next < a ? act->second.next : 0;
            }
        }
    }

    // Lines, and names as the debug information has its functions.
    if (info) {
        const Lines lines(info);
        for (FunctionCost& c : out.functions)
            for (LandingPad& p : c.pads) p.line = lines.of(info->address_in(p.section, p.at));
        std::unordered_map<u64, const DebugFunction*> by;
        for (const DebugFunction& d : info->functions()) by.try_emplace(d.addr, &d);
        for (FunctionCost& c : out.functions) {
            const u64 here = info->address_in(c.section, c.at);
            if (const auto it = by.find(here); it != by.end()) {
                c.line = it->second->line, c.path = info->path(it->second->unit, it->second->file);
                if (c.path.empty()) c.path = info->units()[it->second->unit].name;
            }
            if (!c.line)
                if (const auto l = lines.at.find(here); l != lines.at.end()) c.line = l->second.line, c.path = info->path(l->second.unit, l->second.file);
        }
    }
    if (!out.no_code.empty()) return out;

    for (size_t i = 0; i < out.functions.size(); ++i) {
        FunctionCost& c = out.functions[i];
        const Flow w = follow(code, parts[i], c.pads, f.prefix);
        for (LandingPad& p : c.pads) {
            // (What it does first is all that says: a call to end the program.)
            const std::span<const CodeInsn> from = code.code(p.section, p.at, p.at + 64);
            const auto call = std::ranges::find_if(from, [](const CodeInsn& x) { return !x.callee.empty() || x.ends; });
            const auto start = call == from.end() ? std::string_view() : plain(f, call->callee);
            p.quits = terminates(start) || (start == "__cxa_begin_catch" && call + 1 != from.end() && terminates(plain(f, (call + 1)->callee)));
            // (Of the function's own code, that is what noexcept does; of a handler's, only what one within another does.)
            for (size_t k = 0; k < w.insns.size() && p.quits && !c.ends; ++k)
                c.ends = w.normal[k] && w.insns[k]->call && w.insns[k]->section == p.section && std::ranges::any_of(p.of, [&](const auto& r) { return w.insns[k]->at >= r.first && w.insns[k]->at < r.second; });
        }
        if (c.name == "__clang_call_terminate") {  // (clang's, for noexcept: there for nothing else)
            c.landing = c.code;
            continue;
        }
        for (size_t k = 0; k < w.insns.size(); ++k) {
            const CodeInsn& x = *w.insns[k];
            const std::string_view callee = plain(f, x.callee);
            if (w.thrown[k]) {
                c.landing += x.size;
                if (x.callee.empty()) continue;
                once(c.destroys, destroyed(demangled(callee)));
            } else if (w.ending[k]) {
                c.throwing += x.size;
                for (const BinRef& r : code.refs(x.section, x.at, x.at + x.size)) once(c.throws, type_named(f, refs, r));
            }
        }
        // (Its address may be kept after the code, for a load from there: Arm's.)
        for (const Range& p : parts[i])
            if (c.throwing && c.throws.empty())
                for (const BinRef& r : code.refs(p.section, p.from, p.to)) once(c.throws, type_named(f, refs, r));
    }
    return out;
}

std::string exception_words(const FunctionCost& c) {
    std::string out;
    const auto add = [&](const std::string& s) { out += (out.empty() ? "" : "; ") + s; };
    const auto listed = [](const std::vector<std::string>& names) {
        std::string s;
        for (size_t i = 0; i < names.size(); ++i) s += (i ? i + 1 == names.size() ? " and " : ", " : "") + names[i];
        return s;
    };
    std::vector<LandingPad> pads = c.pads;
    std::ranges::stable_sort(pads, {}, &LandingPad::line);
    std::vector<std::pair<std::string, std::vector<u32>>> said;  // (what is caught, and on which lines)
    bool cleans = false;
    for (const LandingPad& p : pads) {
        cleans = cleans || p.cleanup;
        std::vector<std::string> what = p.catches;
        if (p.all) what.emplace_back(c.coroutine ? "everything, for its promise's unhandled_exception" : "everything");
        if (what.empty() || p.quits) continue;
        std::string all = listed(what);
        auto it = std::ranges::find(said, all, &std::pair<std::string, std::vector<u32>>::first);
        if (it == said.end()) it = said.insert(it, {std::move(all), {}});
        if (p.line && std::ranges::find(it->second, p.line) == it->second.end()) it->second.push_back(p.line);
    }
    for (const auto& [what, on] : said) {
        std::vector<std::string> numbers;
        for (const u32 l : on) numbers.push_back(std::to_string(l));
        add("catches " + what + (on.empty() ? std::string() : (on.size() == 1 ? " (line " : " (lines ") + listed(numbers) + ")"));
    }
    if (!c.destroys.empty()) add("destroys " + listed(c.destroys) + " on the way");
    else if (cleans && said.empty()) add("cleans up on the way");
    if (!c.throws.empty()) add("throws " + listed(c.throws));
    else if (c.throwing) add("throws");
    if (c.ends) add("an exception that would leave it ends the program");
    return out;
}

}  // namespace blit
