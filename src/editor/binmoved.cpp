#include "binmoved.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "elf.hpp"
#include "objcode.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u16 kX86 = 3, kArm = 40, kX64 = 62, kAvr = 83, kXtensa = 94, kArm64 = 183, kRiscv = 243;
constexpr u64 kAvrData = 0x800000;  // (where an AVR's memory is in its ELF, beside its flash)
constexpr int kDeep = 3;            // (an address of an address of an address)

i64 extend(u64 v, u32 bits) { return static_cast<i64>(v << (64 - bits)) >> (64 - bits); }
u64 away(u64 from, i64 by) { return from + static_cast<u64>(by); }

u64 get(std::string_view b, size_t at, u32 n, bool little = true) { return BinBytes{b, little}.at(at, n); }

// A place: an address, and its section where that is known (an object's may all start at 0).
struct Place {
    u64 at = 0;
    u32 section = ~0u;
};

// An instruction of both files, where they are in step.
struct Insn {
    size_t at;
    u32 a, b;
    bool wide;
};

// A symbol's bytes in both files, and where they are.
struct Pair {
    std::string_view a, b;
    u64 at_a = 0, at_b = 0;
    bool code = false;
    std::vector<Insn> insns = {};  // (a RISC-V's, once asked for: its instructions are of two sizes)
};

// "count.3": its name without the number a compiler tells it apart by.
std::string_view unnumbered(std::string_view name) {
    const size_t dot = name.find_last_not_of("0123456789");
    return dot != std::string_view::npos && dot + 1 < name.size() && name[dot] == '.' ? name.substr(0, dot) : name;
}

// How long the text is that starts here (0: none does).
size_t text_length(std::string_view b) {
    for (size_t i = 0; i < b.size(); ++i) {
        const u8 c = static_cast<u8>(b[i]);
        if (!c) return i;
        if (c >= 0xfe || (c < 0x20 && c != '\t' && c != '\n' && c != '\r' && c != 0x1b)) return 0;
    }
    return 0;
}

struct Side {
    const BinFile& f;
    std::vector<u32> order;   // the defined symbols, by section and address
    std::vector<u32> placed;  // a linked program's sections in memory, by address
    std::vector<BinSlot> slots;
    std::vector<BinRef> refs;
    std::vector<std::tuple<u32, std::string_view, u32>> called;  // an object's symbols, by section and name
    std::optional<u64> gp;    // a RISC-V's global pointer
    u32 home = ~0u;           // an object's: the section of the symbol in hand, the one its distances stay in

    explicit Side(const BinFile& file) : f(file), refs(object_refs(file)) {
        for (u32 i = 0; i < f.symbols.size(); ++i) {
            const BinSymbol& s = f.symbols[i];
            if (s.needed || s.section >= f.sections.size() || s.name.empty()) continue;
            if (!bin_made_up(f, s.name)) order.push_back(i);
            if (f.refs) called.emplace_back(s.section, s.name, i);
        }
        std::ranges::sort(called);
        if (f.elf)
            for (const ElfSymbol& s : f.elf->absolutes())
                if (s.name == "__global_pointer$") gp = s.value;
        std::ranges::stable_sort(order, {}, [&](u32 i) { return std::tuple(f.symbols[i].section, f.symbols[i].addr); });
        if (f.slots) slots = f.slots();
        std::ranges::stable_sort(slots, {}, &BinSlot::at);
        // (A thread's own zeroed data has addresses others have too.)
        for (u32 i = 0; i < f.sections.size() && !f.refs; ++i)
            if (f.sections[i].loaded && f.sections[i].size && f.sections[i].name != ".tbss") placed.push_back(i);
        std::ranges::stable_sort(placed, {}, [&](u32 i) { return f.sections[i].addr; });
    }

    u32 word() const { return f.code.machine == kAvr ? 2 : f.code.wide ? 8 : 4; }

    // The section an address is in, its end taken for its own where no other starts there.
    u32 section_at(u64 at) const {
        if (home != ~0u) return at - f.sections[home].addr <= f.sections[home].size ? home : ~0u;
        const auto it = std::ranges::upper_bound(placed, at, {}, [&](u32 i) { return f.sections[i].addr; });
        if (it == placed.begin()) return ~0u;
        const BinSection& s = f.sections[*(it - 1)];
        return at - s.addr <= s.size ? *(it - 1) : ~0u;
    }

    const BinSlot* slot(u64 at) const {
        const auto it = std::ranges::lower_bound(slots, at, {}, &BinSlot::at);
        return it != slots.end() && it->at == at ? &*it : nullptr;
    }

    struct Named {
        u32 symbol;
        u64 into;
    };
    // The symbols a place is in; and those, data, that end there (a loop's last address).
    void named(const Place& p, std::vector<Named>* in, std::vector<Named>* past) const {
        auto it = std::ranges::upper_bound(order, std::tuple(p.section, p.at), {}, [&](u32 i) { return std::tuple(f.symbols[i].section, f.symbols[i].addr); });
        for (int back = 0; it != order.begin() && back < 64; ++back) {
            const BinSymbol& s = f.symbols[*--it];
            if (s.section != p.section) break;
            const u64 into = p.at - s.addr;
            if (into < s.size || !into) in->push_back({*it, into});
            else if (into == s.size && s.kind == BinSymbol::kObject) past->push_back({*it, into});
        }
        // (A mark with no size, a linker script's, only where nothing else is: it is on whatever comes first.)
        const auto mark = [&](const Named& n) { return !f.symbols[n.symbol].size; };
        if (!std::ranges::all_of(*in, mark)) std::erase_if(*in, mark);
    }

    // What the file has from a place on, to its section's end.
    std::string_view bytes(const Place& p) const {
        const BinSection& s = f.sections[p.section];
        return p.at >= s.addr && p.at - s.addr < s.bytes.size() ? s.bytes.substr(static_cast<size_t>(p.at - s.addr)) : std::string_view();
    }
};

// ---------------------------------------------------------------- instructions

// An x86's four bytes that say how far something is from the next
// instruction: how many more the instruction has after them, and how many it
// reads there (0: not known). None when what is before them is no such
// instruction.
struct Operand {
    u32 after = 0, width = 0;
};
std::optional<Operand> x86_operand(std::string_view b, size_t at) {
    const auto back = [&](size_t n) { return at >= n ? static_cast<int>(static_cast<u8>(b[at - n])) : -1; };
    if (back(1) == 0xe8 || back(1) == 0xe9 || (back(2) == 0x0f && back(1) >= 0x80 && back(1) < 0x90)) return Operand{};
    if (back(1) < 0 || (back(1) & 0xc7) != 5 || back(2) < 0) return std::nullopt;  // (a ModRM byte for "this far on")
    const int op = back(2), reg = back(1) >> 3 & 7;
    // Which table its opcode is in, and the prefix that is a part of it (1: 66, 2: F3, 3: F2).
    int table = 0, prefix = 0;
    bool wide = false;
    const auto among = [&](std::initializer_list<int> list) { return std::ranges::find(list, op) != list.end(); };
    const bool numbered = among({0x69, 0x6b, 0x80, 0x81, 0x83, 0xc0, 0xc1, 0xc7, 0xf6, 0xf7});  // (what looks like a prefix is the end of the one before)
    if (back(4) == 0xc5 && !numbered) table = 1, prefix = back(3) & 3;
    else if (back(5) == 0xc4 && !numbered) table = back(4) & 31, prefix = back(3) & 3;
    else if (back(6) == 0x62) table = back(5) & 7, prefix = back(4) & 3;
    else {
        size_t n = 3;
        if (back(3) == 0x0f) table = 1, n = 4;
        else if (back(4) == 0x0f && (back(3) == 0x38 || back(3) == 0x3a)) table = back(3) == 0x38 ? 2 : 3, n = 5;
        if ((back(n) & 0xf0) == 0x40 && back(n) >= 0) wide = back(n) & 8, ++n;
        prefix = back(n) == 0x66 ? 1 : back(n) == 0xf3 ? 2 : back(n) == 0xf2 ? 3 : 0;
    }
    Operand o;
    const u32 number = prefix == 1 ? 2 : 4, whole = wide ? 8 : number;
    if (table == 0) {
        if (among({0x80, 0x83, 0xc0, 0xc1, 0xc6, 0x6b}) || (op == 0xf6 && reg < 2)) o.after = 1;
        if (among({0x81, 0xc7, 0x69}) || (op == 0xf7 && reg < 2)) o.after = number;
        o.width = op == 0x8d ? 0 : op == 0xff ? 8 : op & 1 || op == 0x6b ? whole : 1;
    } else if (table == 1) {
        if (among({0x70, 0x71, 0x72, 0x73, 0xa4, 0xac, 0xba, 0xc2, 0xc4, 0xc5, 0xc6})) o.after = 1;
        if (among({0xb6, 0xbe})) o.width = 1;
        else if (among({0xb7, 0xbf})) o.width = 2;
        else if (op == 0x6f) o.width = 16;
        else if (op == 0x7e && prefix == 2) o.width = 8;
        else if (prefix >= 2) o.width = prefix == 2 ? 4 : 8;
        else if (op == 0x28 || (op >= 0x51 && op <= 0x5f) || (op >= 0xd0 && op != 0xd6)) o.width = 16;
    } else if (table == 3) {
        o.after = 1;
    }
    return o;
}

// A processor whose instructions make an address of two parts: a base (a
// page, or the upper bits), and what a later one adds to it.
struct Base {
    u32 reg;
    u64 value;
};
struct Use {
    u32 reg;
    u64 value;
    u32 width;
};

// AArch64's (the Arm ARM's C4.1).
std::optional<Base> arm64_base(u32 w, u64 at) {
    if ((w & 0x9f000000) != 0x90000000) return std::nullopt;  // (ADRP)
    return Base{w & 31, away(at & ~u64{0xfff}, extend((w >> 5 & 0x7ffff) << 2 | (w >> 29 & 3), 21) * 4096)};
}
std::optional<Use> arm64_use(u32 w) {
    const u32 reg = w >> 5 & 31, number = w >> 10 & 0xfff;
    if ((w & 0xffc00000) == 0x91000000) return Use{reg, number, 0};  // (ADD, a number)
    if ((w & 0x3b000000) != 0x39000000) return std::nullopt;         // (a load or store, its offset a number)
    const u32 size = w & 0x04800000 && (w & 0x04800000) == 0x04800000 ? 16 : 1u << (w >> 30);
    return Use{reg, u64{number} * size, size};
}
bool arm64_writes(u32 w, u32 reg) {
    if ((w & 0x1c000000) == 0x14000000) return ((w & 0xfc000000) == 0x94000000 || (w & 0xfffffc1f) == 0xd63f0000) && reg < 19;  // (a branch: a call may change those)
    const bool memory = (w & 0x0a000000) == 0x08000000, pair = memory && (w & 0x3a000000) == 0x28000000;
    if (memory && (w & 0x04000000 || !(w & (pair ? 0x00400000 : 0x00c00000)))) return false;  // (a store, or of a register for numbers with a point)
    if ((w & 0x0e000000) == 0x0e000000) return false;                                         // (a sum of those)
    return (w & 31) == reg || (pair && (w >> 10 & 31) == reg);
}
// Where one goes, or what it reads, by how far that is: the bits that say so.
struct Near {
    u32 mask;  // (the bits that are not the distance)
    u32 is;
    u32 shift, bits, by;
};
constexpr Near kArm64Near[] = {
    {0x7c000000, 0x14000000, 0, 26, 4},  // B, BL
    {0xff000010, 0x54000000, 5, 19, 4},  // B.cond
    {0x7e000000, 0x34000000, 5, 19, 4},  // CBZ
    {0x3b000000, 0x18000000, 5, 19, 4},  // LDR from here
    {0x7e000000, 0x36000000, 5, 14, 4},  // TBZ
};

// RISC-V's (the unprivileged ISA's chapter of listings).
std::optional<Base> riscv_base(u32 w, bool wide, u64 at) {
    if (!wide) {  // (C.LUI)
        if ((w & 0xe003) != 0x6001 || (w >> 7 & 31) == 2) return std::nullopt;
        return Base{w >> 7 & 31, static_cast<u64>(extend((w >> 12 & 1) << 5 | (w >> 2 & 31), 6) * 4096)};
    }
    const u64 upper = static_cast<u64>(extend(w & 0xfffff000, 32));
    if ((w & 0x7f) == 0x17) return Base{w >> 7 & 31, at + upper};  // (AUIPC)
    if ((w & 0x7f) == 0x37) return Base{w >> 7 & 31, upper};       // (LUI)
    return std::nullopt;
}
std::optional<Use> riscv_use(u32 w, bool wide) {
    if (!wide) return std::nullopt;
    const u32 op = w & 0x7f, kind = w >> 12 & 7, reg = w >> 15 & 31;
    const bool store = op == 0x23 || op == 0x27;
    if (!store && op != 0x03 && op != 0x07 && op != 0x67 && !(op == 0x13 && !kind)) return std::nullopt;
    const u64 number = static_cast<u64>(store ? extend((w >> 25) << 5 | (w >> 7 & 31), 12) : extend(w >> 20, 12));
    return Use{reg, number, op == 0x13 || op == 0x67 ? 0 : 1u << (kind & 3)};
}
// The register one writes (0: none), and those it adds up to it.
struct Written {
    u32 reg = 0;
    u32 from = 0;  // (a bit a register)
};
Written riscv_written(u32 w, bool wide) {
    if (wide) {
        const u32 op = w & 0x7f;
        if (op == 0x23 || op == 0x27 || op == 0x63 || op == 0x07 || op == 0x53) return {};
        const bool adds = op == 0x33 && ((w & 0xfe007000) == 0 || (w & 0xfe001000) == 0x20000000);  // (ADD; SH1ADD and on)
        return {w >> 7 & 31, adds ? 1u << (w >> 15 & 31) | 1u << (w >> 20 & 31) : 0};
    }
    const u32 quarter = w & 3, kind = w >> 13 & 7, full = w >> 7 & 31, other = w >> 2 & 31;
    if (quarter == 0) return {kind == 0 || kind == 2 || kind == 3 ? (w >> 2 & 7) + 8 : 0, 0};
    if (quarter == 1) return {kind < 4 ? full : kind == 4 ? (w >> 7 & 7) + 8 : 0, 0};
    if (kind == 4 && other) return {full, (w >> 12 & 1 ? 1u << full : 0) | 1u << other};  // (C.ADD, C.MV)
    return {kind == 0 || kind == 2 || kind == 3 ? full : 0, 0};
}
// JAL's distance, and C.J's.
std::optional<i64> riscv_jump(u32 w, bool wide, bool is64) {
    if (wide) {
        if ((w & 0x7f) != 0x6f) return std::nullopt;
        return extend((w >> 31) << 20 | (w >> 12 & 0xff) << 12 | (w >> 20 & 1) << 11 | (w >> 21 & 0x3ff) << 1, 21);
    }
    if ((w & 0xe003) != 0xa001 && (is64 || (w & 0xe003) != 0x2001)) return std::nullopt;
    return extend((w >> 12 & 1) << 11 | (w >> 8 & 1) << 10 | (w >> 9 & 3) << 8 | (w >> 6 & 1) << 7 | (w >> 7 & 1) << 6 | (w >> 2 & 1) << 5 | (w >> 11 & 1) << 4 | (w >> 3 & 7) << 1, 12);
}

// Thumb's 32-bit branches, and its moves of half an address (`upper`: the
// other half), as its two halfwords, the first in the upper bits.
struct Half {
    u32 reg;
    u32 value;
    bool upper;
};
std::optional<i64> thumb_branch(u32 w, bool* arm) {
    if ((w & 0xf8008000) != 0xf0008000 || (w & 0x5000) == 0) return std::nullopt;
    *arm = (w & 0xd000) == 0xc000;  // (BLX)
    const u32 s = w >> 26 & 1, j1 = w >> 13 & 1, j2 = w >> 11 & 1;
    return extend(s << 24 | (~(j1 ^ s) & 1) << 23 | (~(j2 ^ s) & 1) << 22 | (w >> 16 & 0x3ff) << 12 | (w & 0x7ff) << 1, 25);
}
std::optional<Half> thumb_half(u32 w) {
    if ((w & 0xfb708000) != 0xf2400000) return std::nullopt;
    return Half{w >> 8 & 15, (w >> 16 & 15) << 12 | (w >> 26 & 1) << 11 | (w >> 12 & 7) << 8 | (w & 0xff), (w >> 23 & 1) != 0};
}
std::optional<Half> arm_half(u32 w) {
    if ((w & 0x0fb00000) != 0x03000000) return std::nullopt;
    return Half{w >> 12 & 15, (w >> 16 & 15) << 12 | (w & 0xfff), (w >> 22 & 1) != 0};
}

// An AVR's numbers put in a register: half an address, or half of what is
// taken away to add one.
struct AvrHalf {
    u32 op, reg, value;
};
std::optional<AvrHalf> avr_half(u32 w) {
    const u32 op = w >> 12;
    if (op != 0xe && op != 3 && op != 4 && op != 5) return std::nullopt;  // (LDI, CPI, SBCI, SUBI)
    return AvrHalf{op, 16 + (w >> 4 & 15), (w >> 4 & 0xf0) | (w & 15)};
}

}  // namespace

bool bin_made_up(const BinFile& f, std::string_view name) {
    if (f.prefix != '_') return name.starts_with(".L");
    if (name.starts_with("l_") || name.starts_with("lCPI")) return true;
    return name.starts_with("ltmp") && name.size() > 4 && name.find_first_not_of("0123456789", 4) == std::string_view::npos;
}

struct BinSame::Work {
    Side a, b;
    Work(const BinFile& was, const BinFile& now) : a(was), b(now) {}

    // ------------------------------------------------------------ places

    bool same_name(const Side::Named& x, const Side::Named& y) const {
        if (x.into != y.into) return false;
        const BinSymbol &s = a.f.symbols[x.symbol], &t = b.f.symbols[y.symbol];
        const bool own = s.bind == BinSymbol::kLocal && t.bind == BinSymbol::kLocal;
        if (s.name == t.name) return !own || !s.source || !t.source || path_base(a.f.places[s.source]) == path_base(b.f.places[t.source]);
        // (One the compiler numbered, renumbered: what it holds says it is the same.)
        if (!own || s.size != t.size || unnumbered(s.name) != unnumbered(t.name) || unnumbered(s.name) == s.name) return false;
        return a.bytes({s.addr, s.section}).substr(0, static_cast<size_t>(s.size)) == b.bytes({t.addr, t.section}).substr(0, static_cast<size_t>(t.size));
    }

    bool same_slot(const BinSlot& x, const BinSlot& y, int deep) const {
        if (x.name != y.name) return false;
        return !x.name.empty() ? x.to == y.to : same(Place{x.to}, Place{y.to}, 0, deep + 1);
    }

    // Whether what is at the two places is the same. `width`: how much of it is read (0: not known).
    bool same(Place x, Place y, u32 width, int deep = 0) const {
        if (deep > kDeep) return false;
        if (x.section == ~0u) x.section = a.section_at(x.at);
        if (y.section == ~0u) y.section = b.section_at(y.at);
        if (x.section >= a.f.sections.size() || y.section >= b.f.sections.size()) return x.section == y.section && x.at == y.at;
        std::vector<Side::Named> in_a, in_b, past_a, past_b;
        a.named(x, &in_a, &past_a), b.named(y, &in_b, &past_b);
        const auto any = [&](const auto& p, const auto& q) {
            return std::ranges::any_of(p, [&](const auto& s) { return std::ranges::any_of(q, [&](const auto& t) { return same_name(s, t); }); });
        };
        if (any(in_a, in_b) || any(past_a, past_b)) return true;
        if (!in_a.empty() || !in_b.empty()) return false;
        const BinSlot *s = a.slot(x.at), *t = b.slot(y.at);
        if (s || t) return s && t && same_slot(*s, *t, deep);
        return same_bytes(x, y, width, deep);
    }

    // Where no symbol is: the same text, or the same number.
    bool same_bytes(const Place& x, const Place& y, u32 width, int deep) const {
        const BinSection &s = a.f.sections[x.section], &t = b.f.sections[y.section];
        if (s.name != t.name) return false;
        const std::string_view p = a.bytes(x), q = b.bytes(y);
        if (p.empty() || q.empty()) return p.empty() && q.empty();
        bool text = false;
        if (!width && s.use != BinSection::kCode) {
            const size_t n = text_length(p);
            text = n != 0;
            if (text && p.substr(0, n + 1) == q.substr(0, n + 1)) return true;
            // (An empty text is another's end.)
            if (!p[0] && !q[0] && x.at > s.addr && y.at > t.addr && s.bytes[static_cast<size_t>(x.at - s.addr) - 1] && t.bytes[static_cast<size_t>(y.at - t.addr) - 1]) return true;
        }
        const size_t n = std::min<size_t>(width ? width : 8, std::min(p.size(), q.size()));
        if (!text && p.substr(0, n) == q.substr(0, n)) return true;
        const u32 word = a.word();
        if (n >= word && address(get(p, 0, word, a.f.code.little), get(q, 0, word, b.f.code.little), deep + 1)) return true;
        // (A switch's table: how far each case is from it.)
        return n >= 4 && distance(x.at, y.at, p, q, 0, deep + 1);
    }

    // Two addresses, each one in its file.
    bool address(u64 x, u64 y, int deep = 0) const {
        if (!x || !y || a.home != ~0u) return false;  // (an object's are still to be written)
        if (a.f.code.machine == kAvr) return same_data(x, y, deep) || same_in(2 * x, 2 * y, deep);
        return same_in(x, y, deep);
    }
    bool same_data(u64 x, u64 y, int deep) const { return same_in(kAvrData + x, kAvrData + y, deep); }
    bool same_in(u64 x, u64 y, int deep) const {
        const u32 s = a.section_at(x), t = b.section_at(y);
        if (s == ~0u || t == ~0u) return false;
        if (a.f.code.machine == kArm && a.f.sections[s].use == BinSection::kCode) {  // (a Thumb function's lowest bit says that it is one)
            if ((x ^ y) & 1) return false;
            x &= ~u64{1}, y &= ~u64{1};
        }
        return same(Place{x, s}, Place{y, t}, 0, deep);
    }
    // Four bytes at `at` that say how far something is from a place.
    bool distance(u64 from_a, u64 from_b, std::string_view p, std::string_view q, size_t at, int deep) const {
        const i64 x = extend(get(p, at, 4, a.f.code.little), 32), y = extend(get(q, at, 4, b.f.code.little), 32);
        return x && y && same_in(away(from_a, x), away(from_b, y), deep);
    }

    // ------------------------------------------------------------ instructions
    // Each is asked about the byte `i`, the first that differs: where what it
    // is a part of ends, that being an address that only moved; 0 when it is not.

    size_t x86(Pair& p, size_t i) const {
        const bool wide = a.f.code.machine == kX64;
        // (A program that is not to be anywhere has no address in four bytes.)
        const bool fixed = !wide || (a.f.elf && a.f.kind == "executable" && b.f.kind == "executable");
        for (size_t back = 0; back < 4 && back <= i; ++back) {
            const size_t at = i - back;
            if (at + 4 > p.a.size()) continue;
            const i64 x = extend(get(p.a, at, 4), 32), y = extend(get(p.b, at, 4), 32);
            const std::optional<Operand> o = x86_operand(p.a, at);
            if (o && same(Place{away(p.at_a + at + 4 + o->after, x)}, Place{away(p.at_b + at + 4 + o->after, y)}, o->width)) return at + 4;
            if (fixed && address(static_cast<u64>(x) & 0xffffffff, static_cast<u64>(y) & 0xffffffff)) return at + 4;
        }
        // (A jump of two bytes, to a function near.)
        if (i && (static_cast<u8>(p.a[i - 1]) == 0xeb || (p.a[i - 1] & 0xf0) == 0x70) && p.a[i - 1] == p.b[i - 1] && same(Place{away(p.at_a + i + 1, static_cast<signed char>(p.a[i]))}, Place{away(p.at_b + i + 1, static_cast<signed char>(p.b[i]))}, 0)) return i + 1;
        for (size_t back = 0; wide && back < 8 && back <= i; ++back)
            if (i - back + 8 <= p.a.size() && address(get(p.a, i - back, 8), get(p.b, i - back, 8))) return i - back + 8;
        return 0;
    }

    size_t arm64(Pair& p, size_t i) const {
        const size_t at = i & ~size_t{3}, n = p.a.size() & ~size_t{3};
        if (at + 4 > n) return 0;
        const auto in_a = [&](size_t k) { return static_cast<u32>(get(p.a, k, 4)); };
        const auto in_b = [&](size_t k) { return static_cast<u32>(get(p.b, k, 4)); };
        const u32 x = in_a(at), y = in_b(at);
        // A base at `k` and what is added to it at `m`.
        const auto both = [&](size_t k, size_t m) {
            const auto s = arm64_base(in_a(k), p.at_a + k), t = arm64_base(in_b(k), p.at_b + k);
            const auto u = arm64_use(in_a(m)), v = arm64_use(in_b(m));
            return s && t && u && v && !((in_a(m) ^ in_b(m)) & 0xffc003ff) && same(Place{s->value + u->value}, Place{t->value + v->value}, u->width);
        };
        if (const auto base = arm64_base(x, 0)) {
            if (const auto other = arm64_base(y, 0); !other || other->reg != base->reg) return 0;
            for (size_t m = at + 4; m < n; m += 4)
                if (const auto u = arm64_use(in_a(m)); u && u->reg == base->reg && both(at, m)) return at + 4;
            return 0;
        }
        if (const auto use = arm64_use(x)) {
            for (size_t k = at; k >= 4;) {
                k -= 4;
                if (const auto base = arm64_base(in_a(k), 0); base && base->reg == use->reg) return both(k, at) ? at + 4 : 0;
                if (arm64_writes(in_a(k), use->reg)) return 0;
            }
            return 0;
        }
        if ((x & 0x9f00001f) == (y & 0x9f00001f) && (x & 0x9f000000) == 0x10000000) {  // (ADR)
            const auto by = [](u32 w) { return extend((w >> 5 & 0x7ffff) << 2 | (w >> 29 & 3), 21); };
            return same(Place{away(p.at_a + at, by(x))}, Place{away(p.at_b + at, by(y))}, 0) ? at + 4 : 0;
        }
        for (const Near& k : kArm64Near) {
            if ((x & k.mask) != k.is) continue;
            const u32 bits = ((1u << k.bits) - 1) << k.shift;
            if ((x ^ y) & ~bits) return 0;
            const auto by = [&](u32 w) { return extend((w & bits) >> k.shift, k.bits) * k.by; };
            return same(Place{away(p.at_a + at, by(x))}, Place{away(p.at_b + at, by(y))}, k.is == 0x18000000 ? x & 0x40000000 ? 8 : 4 : 0) ? at + 4 : 0;
        }
        return 0;
    }

    size_t riscv(Pair& p, size_t i) const {
        std::vector<Insn>& all = p.insns;
        for (size_t at = 0; at + 2 <= p.a.size() && (at || all.empty());) {
            const u32 x = static_cast<u32>(get(p.a, at, 2)), y = static_cast<u32>(get(p.b, at, 2));
            const bool wide = (x & 3) == 3;
            const size_t n = wide ? 4 : 2;
            if (wide != ((y & 3) == 3) || at + n > p.a.size()) break;
            all.push_back({at, wide ? static_cast<u32>(get(p.a, at, 4)) : x, wide ? static_cast<u32>(get(p.b, at, 4)) : y, wide});
            at += n;
        }
        const auto after = std::ranges::upper_bound(all, i, {}, &Insn::at);
        if (after == all.begin()) return 0;
        const size_t k = static_cast<size_t>(after - all.begin()) - 1;
        const Insn& here = all[k];
        const size_t end = here.at + (here.wide ? 4 : 2);
        if (i >= end) return 0;
        const auto both = [&](const Insn& from, const Insn& to) {
            const auto s = riscv_base(from.a, from.wide, p.at_a + from.at), t = riscv_base(from.b, from.wide, p.at_b + from.at);
            const auto u = riscv_use(to.a, to.wide), v = riscv_use(to.b, to.wide);
            if (!s || !t || !u || !v || s->reg != t->reg) return false;
            const u32 op = to.a & 0x7f, kept = op == 0x23 || op == 0x27 ? 0x01fff07f : 0x000fffff;
            const u64 most = a.f.code.wide ? ~u64{0} : 0xffffffff;
            return !((to.a ^ to.b) & kept) && same(Place{(s->value + u->value) & most}, Place{(t->value + v->value) & most}, u->width);
        };
        if (const auto x = riscv_jump(here.a, here.wide, a.f.code.wide)) {
            const auto y = riscv_jump(here.b, here.wide, b.f.code.wide);
            const bool alike = here.wide ? (here.a & 0xfff) == (here.b & 0xfff) : (here.a & 0xe003) == (here.b & 0xe003);
            return y && alike && same(Place{away(p.at_a + here.at, *x)}, Place{away(p.at_b + here.at, *y)}, 0) ? end : 0;
        }
        if (const auto base = riscv_base(here.a, here.wide, 0)) {
            u32 held = 1u << base->reg;  // (the registers that have it, or it and an index)
            for (size_t m = k + 1; m < all.size(); ++m) {
                if (const auto u = riscv_use(all[m].a, all[m].wide); u && held >> u->reg & 1 && both(here, all[m])) return end;
                if (const Written w = riscv_written(all[m].a, all[m].wide); w.from & held) held |= 1u << w.reg;
            }
            return 0;
        }
        if (const auto use = riscv_use(here.a, here.wide)) {
            const auto other = riscv_use(here.b, here.wide);
            if (use->reg == 3 && other && a.gp && b.gp)
                return !((here.a ^ here.b) & ((here.a & 0x7f) == 0x23 || (here.a & 0x7f) == 0x27 ? 0x01fff07fu : 0x000fffffu)) && same(Place{*a.gp + use->value}, Place{*b.gp + other->value}, use->width) ? end : 0;
            u32 held = 1u << use->reg;
            for (size_t m = k; m-- > 0 && held;) {
                if (const auto base = riscv_base(all[m].a, all[m].wide, 0); base && held >> base->reg & 1) return both(all[m], here) ? end : 0;
                if (const Written w = riscv_written(all[m].a, all[m].wide); w.reg && held >> w.reg & 1) held = (held & ~(1u << w.reg)) | (w.from & ~1u);
            }
        }
        return 0;
    }

    // Arm's and Thumb's: each tried where it could be one.
    size_t arm(Pair& p, size_t i) const {
        const size_t n = p.a.size();
        const auto thumb = [](std::string_view s, size_t at) { return static_cast<u32>(get(s, at, 2) << 16 | get(s, at + 2, 2)); };
        const auto whole = [](std::string_view s, size_t at) { return static_cast<u32>(get(s, at, 4)); };
        // The other half of an address: the nearest move of it to the same register.
        const auto halves = [&](size_t at, size_t step, const auto& word, const auto& read) {
            const auto x = read(word(p.a, at)), y = read(word(p.b, at));
            if (!x || !y || x->reg != y->reg || x->upper != y->upper) return false;
            const auto pair = [&](size_t k) {
                const auto s = read(word(p.a, k)), t = read(word(p.b, k));
                if (!s || !t || s->reg != x->reg || t->reg != x->reg || s->upper == x->upper || t->upper == x->upper) return false;
                const auto made = [](const Half& h, const Half& g) { return h.upper ? u64{h.value} << 16 | g.value : u64{g.value} << 16 | h.value; };
                return address(made(*x, *s), made(*y, *t));
            };
            for (size_t by = step; by < 256; by += step)
                if ((x->upper ? at >= by && pair(at - by) : at + by + 4 <= n && pair(at + by))) return true;
            return false;
        };
        for (size_t at = i & ~size_t{1}, tries = 0; tries < 2; ++tries, at -= 2) {
            if (at + 4 <= n) {
                bool to_arm = false, other_arm = false;
                const auto x = thumb_branch(thumb(p.a, at), &to_arm), y = thumb_branch(thumb(p.b, at), &other_arm);
                const auto from = [&](u64 base) { return to_arm ? (base + at + 4) & ~u64{3} : base + at + 4; };
                if (x && y && to_arm == other_arm && same(Place{away(from(p.at_a), *x)}, Place{away(from(p.at_b), *y)}, 0)) return at + 4;
                if (halves(at, 2, thumb, thumb_half)) return at + 4;
            }
            if (at < 2) break;
        }
        if (const size_t at = i & ~size_t{1}; at + 2 <= n) {  // (B, in two bytes)
            const u32 x = static_cast<u32>(get(p.a, at, 2)), y = static_cast<u32>(get(p.b, at, 2));
            if (x >> 11 == 0x1c && y >> 11 == 0x1c && same(Place{away(p.at_a + at + 4, extend(x & 0x7ff, 11) * 2)}, Place{away(p.at_b + at + 4, extend(y & 0x7ff, 11) * 2)}, 0)) return at + 2;
        }
        const size_t at = i & ~size_t{3};
        if (at + 4 > n) return 0;
        const u32 x = whole(p.a, at), y = whole(p.b, at);
        if ((x & 0x0e000000) == 0x0a000000 && !((x ^ y) & 0xff000000)) {  // (B, BL, BLX)
            const auto by = [](u32 w) { return extend(w & 0xffffff, 24) * 4 + (w >> 28 == 15 ? w >> 23 & 2 : 0); };
            if (same(Place{away(p.at_a + at + 8, by(x))}, Place{away(p.at_b + at + 8, by(y))}, 0)) return at + 4;
        }
        return halves(at, 4, whole, arm_half) ? at + 4 : 0;
    }

    size_t xtensa(Pair& p, size_t i) const {
        for (size_t back = 0; back < 3 && back <= i; ++back) {
            const size_t at = i - back;
            if (at + 3 > p.a.size()) continue;
            const u32 x = static_cast<u32>(get(p.a, at, 3)), y = static_cast<u32>(get(p.b, at, 3));
            const u32 op = x & 15;
            if (op == 1 && !((x ^ y) & 0xff)) {  // (L32R: a number kept before the function)
                const auto by = [](u32 w) { return static_cast<i64>(w >> 8) * 4 - 0x40000; };
                if (same(Place{away((p.at_a + at + 3) & ~u64{3}, by(x))}, Place{away((p.at_b + at + 3) & ~u64{3}, by(y))}, 4)) return at + 3;
            }
            if ((op == 5 || (op == 6 && !(x & 0x30))) && !((x ^ y) & 0x3f)) {  // (CALL0 to CALL12; J)
                const u64 each = op == 5 ? 4 : 1;
                const auto to = [&](u64 from, u32 w) { return away((op == 5 ? (from + at) & ~u64{3} : from + at) + 4, extend(w >> 6, 18) * static_cast<i64>(each)); };
                if (same(Place{to(p.at_a, x)}, Place{to(p.at_b, y)}, 0)) return at + 3;
            }
        }
        return 0;
    }

    size_t avr(Pair& p, size_t i) const {
        const size_t n = p.a.size(), at = i & ~size_t{1};
        const auto two = [](std::string_view s, size_t k) { return static_cast<u32>(get(s, k, 2)); };
        if (at + 2 > n) return 0;
        for (const size_t k : {at, at - 2}) {
            if (k > at || k + 4 > n) continue;
            const u32 x = two(p.a, k), y = two(p.b, k), x2 = two(p.a, k + 2), y2 = two(p.b, k + 2);
            if ((x & 0xfe0c) == 0x940c && !((x ^ y) & 0xfe0e)) {  // (JMP, CALL)
                const auto to = [](u32 w, u32 rest) { return u64{((w >> 4 & 31) << 1 | (w & 1)) << 16 | rest} * 2; };
                if (same(Place{to(x, x2)}, Place{to(y, y2)}, 0)) return k + 4;
            }
            if ((x & 0xfc0f) == 0x9000 && x == y && same(Place{kAvrData + x2}, Place{kAvrData + y2}, 1)) return k + 4;  // (LDS, STS)
        }
        const u32 x = two(p.a, at), y = two(p.b, at);
        if ((x & 0xe000) == 0xc000 && x >> 12 == y >> 12)  // (RJMP, RCALL)
            return same(Place{away(p.at_a + at + 2, extend(x & 0xfff, 12) * 2)}, Place{away(p.at_b + at + 2, extend(y & 0xfff, 12) * 2)}, 0) ? at + 2 : 0;
        const auto s = avr_half(x), t = avr_half(y);
        if (!s || !t || s->op != t->op || s->reg != t->reg) return 0;
        // (Its other half, in an instruction near: LDI beside LDI or CPI, SBCI beside SUBI.)
        for (size_t by = 2; by <= 32; by += 2)
            for (const size_t k : {at - by, at + by}) {
                if (k > n || k + 2 > n) continue;
                const auto u = avr_half(two(p.a, k)), v = avr_half(two(p.b, k));
                if (!u || !v || u->op != v->op || u->reg != v->reg) continue;
                for (const bool first : {true, false}) {  // (whether the one here is the lower half)
                    const AvrHalf &low = first ? *s : *u, &high = first ? *u : *s, &low_b = first ? *t : *v, &high_b = first ? *v : *t;
                    const bool taken = low.op == 5 && high.op == 4;
                    if (!taken && (high.op != 0xe || (low.op != 0xe && low.op != 3))) continue;
                    if (low.op != 3 && high.reg != low.reg + 1) continue;
                    const u32 v_a = (high.value << 8 | low.value), v_b = (high_b.value << 8 | low_b.value);
                    if (address(taken ? -v_a & 0xffff : v_a, taken ? -v_b & 0xffff : v_b)) return at + 2;
                    if (!taken && same_in(v_a, v_b, 0)) return at + 2;  // (data in the flash, by its byte)
                }
            }
        return 0;
    }

    size_t instruction(Pair& p, size_t i) const {
        static constexpr struct {
            u16 machine;
            size_t (Work::*read)(Pair&, size_t) const;
        } kProcessors[] = {{kX64, &Work::x86}, {kX86, &Work::x86}, {kArm64, &Work::arm64}, {kArm, &Work::arm}, {kRiscv, &Work::riscv}, {kXtensa, &Work::xtensa}, {kAvr, &Work::avr}};
        for (const auto& k : kProcessors)
            if (k.machine == a.f.code.machine) return (this->*k.read)(p, i);
        return 0;
    }

    // An address among data, or a distance from it or from the data's start.
    size_t data(Pair& p, size_t i) const {
        const u32 word = a.word();
        if (const size_t into = static_cast<size_t>((p.at_a + i) % word); into <= i && i - into + word <= p.a.size()) {
            const size_t at = i - into;
            if (address(get(p.a, at, word, a.f.code.little), get(p.b, at, word, b.f.code.little))) return at + word;
        }
        if (const size_t into = static_cast<size_t>((p.at_a + i) % 4); !p.code && into <= i && i - into + 4 <= p.a.size()) {
            const size_t at = i - into;
            if (distance(p.at_a + at, p.at_b + at, p.a, p.b, at, 0) || distance(p.at_a, p.at_b, p.a, p.b, at, 0)) return at + 4;
        }
        return 0;
    }

    // ------------------------------------------------------------ symbols

    // Two references to one symbol, and as far into it (or from it: what an
    // instruction adds to one is not always in the reference).
    bool same_target(const BinRef& r, const BinRef& s) const {
        const auto named = [](const Side& of, const BinRef& ref) {
            return std::ranges::equal_range(of.called, std::tuple(ref.target, ref.name), {}, [](const auto& c) { return std::tuple(std::get<0>(c), std::get<1>(c)); });
        };
        for (const auto& i : named(a, r))
            for (const auto& j : named(b, s)) {
                const BinSymbol &p = a.f.symbols[std::get<2>(i)], &q = b.f.symbols[std::get<2>(j)];
                if (r.value - p.addr != s.value - q.addr) continue;
                if (r.name == s.name && !bin_made_up(a.f, r.name)) return true;
                if (same(Place{p.addr, p.section}, Place{q.addr, q.section}, 0)) return true;
            }
        return false;
    }

    // An object's: what its references write is left out, and they are compared.
    bool same_refs(u32 section_a, u32 section_b, Pair* p, std::string* own_a, std::string* own_b) const {
        const auto x = refs_between(a.refs, section_a, p->at_a, p->at_a + p->a.size()), y = refs_between(b.refs, section_b, p->at_b, p->at_b + p->b.size());
        if (x.size() != y.size()) return false;
        if (x.empty()) return true;
        *own_a = p->a, *own_b = p->b;
        const bool x86 = a.f.code.machine == kX64 || a.f.code.machine == kX86;
        for (size_t i = 0; i < x.size(); ++i) {
            const BinRef &r = x[i], &s = y[i];
            const u64 at = r.at - p->at_a;
            if (at != s.at - p->at_b || r.how != s.how || r.bytes != s.bytes || (r.target == ~0u) != (s.target == ~0u)) return false;
            if (r.target == ~0u) {
                if (r.name != s.name || r.value != s.value) return false;
            } else if (!same_target(r, s)) {
                // (An x86's distance is from where the instruction ends.)
                const std::optional<Operand> o = x86 && p->code && r.how == BinRef::kNear ? x86_operand(p->a, static_cast<size_t>(at)) : std::nullopt;
                const u64 more = o ? 4 + o->after : x86 && p->code && r.how == BinRef::kNear ? 4 : 0;
                if (!same(Place{r.value + more, r.target}, Place{s.value + more, s.target}, o ? o->width : 0)) return false;
            }
            if (r.how == BinRef::kCode) continue;
            for (u64 k = at; k < at + r.bytes && k < own_a->size(); ++k) (*own_a)[static_cast<size_t>(k)] = (*own_b)[static_cast<size_t>(k)] = 0;
        }
        p->a = *own_a, p->b = *own_b;
        return true;
    }

    // A linked program's: what its loader writes in them, the same way.
    bool same_slots(Pair* p, std::string* own_a, std::string* own_b) const {
        const auto within = [](const std::vector<BinSlot>& slots, u64 from, size_t n) {
            const auto x = std::ranges::lower_bound(slots, from, {}, &BinSlot::at), y = std::ranges::lower_bound(slots, from + n, {}, &BinSlot::at);
            return std::pair(x, y);
        };
        auto [x, x_end] = within(a.slots, p->at_a, p->a.size());
        auto [y, y_end] = within(b.slots, p->at_b, p->b.size());
        if (x_end - x != y_end - y) return false;
        if (x == x_end) return true;
        *own_a = p->a, *own_b = p->b;
        for (; x != x_end; ++x, ++y) {
            const u64 at = x->at - p->at_a;
            if (at != y->at - p->at_b || !same_slot(*x, *y, 0)) return false;
            for (u64 k = at; k < at + a.word() && k < own_a->size(); ++k) (*own_a)[static_cast<size_t>(k)] = (*own_b)[static_cast<size_t>(k)] = 0;
        }
        p->a = *own_a, p->b = *own_b;
        return true;
    }

    bool symbol(u32 i, u32 j) {
        const BinSymbol &s = a.f.symbols[i], &t = b.f.symbols[j];
        const bool object = a.f.refs != nullptr;
        if (s.section >= a.f.sections.size() || t.section >= b.f.sections.size() || object != (b.f.refs != nullptr)) return true;
        const BinSection &in_a = a.f.sections[s.section], &in_b = b.f.sections[t.section];
        Pair p{a.bytes({s.addr, s.section}).substr(0, static_cast<size_t>(s.size)), b.bytes({t.addr, t.section}).substr(0, static_cast<size_t>(t.size)), s.addr, t.addr, in_a.use == BinSection::kCode};
        const auto zero = [](std::string_view held) { return held.find_first_not_of('\0') == std::string_view::npos; };
        if (p.a.empty() || p.b.empty()) {  // (one zeroed as it starts is as one with zeros in the file)
            return !((in_a.use == BinSection::kZeroed && !zero(p.b)) || (in_b.use == BinSection::kZeroed && !zero(p.a)));
        }
        if (p.a.size() != p.b.size()) return false;
        std::string own_a, own_b;
        // (An assembler may write how far it is to what is in the same section itself, with no reference.)
        a.home = object ? s.section : ~0u, b.home = object ? t.section : ~0u;
        if (object ? !same_refs(s.section, t.section, &p, &own_a, &own_b) : !same_slots(&p, &own_a, &own_b)) return false;
        if (p.a == p.b) return true;
        if (a.f.code.machine != b.f.code.machine || a.f.code.little != b.f.code.little) return false;
        for (size_t at = 0; at < p.a.size();) {
            if (p.a[at] == p.b[at]) {
                ++at;
                continue;
            }
            size_t to = p.code ? instruction(p, at) : 0;
            if (!to) to = data(p, at);
            if (to <= at) return false;
            at = to;
        }
        return true;
    }
};

BinSame::BinSame(const BinFile& was, const BinFile& now) : work_(std::make_unique<Work>(was, now)) {}
BinSame::~BinSame() = default;

bool BinSame::symbol(u32 a, u32 b) const { return work_->symbol(a, b); }

}  // namespace blit
