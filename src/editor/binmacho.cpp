// Mach-O files (a Mac's, an iPhone's, bare Arm and RISC-V ones) as the
// binary inspector's model (binfile.hpp): their load commands (Apple's
// mach-o/loader.h, nlist.h and stab.h), and a universal file's program for
// each processor (fat.h). Which library each needed symbol is from is in
// the file (two-level names); which object each of its own is from is in
// the debug map the linker leaves (N_OSO).
#include <algorithm>
#include <unordered_map>

#include "amount.hpp"
#include "binfile.hpp"
#include "sizemap.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// The processors, each with what an ELF calls it, for the disassemblers.
struct Cpu {
    u32 type;
    const char* name;
    u16 elf;
    bool wide;
    u32 flags;
};
constexpr u32 k64 = 0x01000000, k6432 = 0x02000000;
constexpr Cpu kCpus[] = {
    {7, "x86", 3, false, 0}, {7 | k64, "x86-64", 62, true, 0}, {12, "ARM", 40, false, 0x05000000}, {12 | k64, "AArch64", 183, true, 0},
    {12 | k6432, "AArch64 (32-bit addresses)", 183, false, 0}, {18, "PowerPC", 20, false, 0}, {18 | k64, "PowerPC 64", 21, true, 0},
    {24, "RISC-V", 243, false, 1},
};
const Cpu* cpu_of(u32 type) {
    for (const Cpu& c : kCpus)
        if (c.type == type) return &c;
    return nullptr;
}
// The ones told apart further by their subtype.
std::string cpu_name(u32 type, u32 sub) {
    sub &= 0xffffff;
    const Cpu* const c = cpu_of(type);
    std::string n = c ? c->name : "processor " + std::to_string(type);
    if (type == (12 | k64) && sub == 2) n += " (arm64e)";
    if (type == (7 | k64) && sub == 8) n += " (Haswell)";
    if (type == 12)
        for (const auto& [s, v] : {std::pair{6u, "v6"}, {9u, "v7"}, {11u, "v7s"}, {12u, "v7k"}, {14u, "v6-M"}, {15u, "v7-M"}, {16u, "v7E-M"}})
            if (s == sub) n += v;
    return n;
}

std::string_view file_kind(u32 t) {
    static constexpr const char* kKinds[] = {"", "object", "executable", "fixed library", "core dump", "preloaded program", "shared library", "dynamic linker", "bundle", "library stub", "debug symbols", "kernel extension", "file set"};
    return t < std::size(kKinds) ? kKinds[t] : "";
}

std::string section_type(u32 flags) {
    static constexpr const char* kTypes[] = {"regular", "zerofill", "cstrings", "4-byte literals", "8-byte literals", "literal pointers", "lazy pointers to others' symbols", "pointers to others' symbols", "symbol stubs", "initializer pointers",
                                             "terminator pointers", "coalesced", "large zerofill", "interposing", "16-byte literals", "DTrace", "lazy library pointers", "thread-local", "thread-local zerofill", "thread-local variables"};
    const u32 t = flags & 0xff;
    return t < std::size(kTypes) ? kTypes[t] : "type " + std::to_string(t);
}

std::string version(u64 v) {
    std::string s = std::to_string(v >> 16) + "." + std::to_string(v >> 8 & 255);
    if (v & 255) s += "." + std::to_string(v & 255);
    return s;
}

std::string protection(u64 p) { return std::string(p & 1 ? "R" : "") + (p & 2 ? "W" : "") + (p & 4 ? "X" : ""); }

bool magic_of(std::string_view head, bool* wide, bool* little) {
    if (head.size() < 28) return false;
    for (const bool l : {true, false}) {
        const u64 m = BinBytes{head, l}.at(0, 4);
        if (m != 0xfeedface && m != 0xfeedfacf) continue;
        *wide = m & 1, *little = l;
        return true;
    }
    return false;
}

// What an object's code and data say of other places. Its processors number
// the kinds of them each in its own way: 0 is an address in all.
struct Reference {
    u32 cputype;
    u8 kind;
    enum How : u8 { kMinus, kNear, kAside } how;  // taken from the address that is next; a distance from here; more to the one that is next
};
constexpr Reference kReferences[] = {
    {0x01000007, 1, Reference::kNear}, {0x01000007, 2, Reference::kNear}, {0x01000007, 5, Reference::kMinus},  // x86-64: SIGNED, BRANCH, SUBTRACTOR
    {0x0100000c, 1, Reference::kMinus}, {0x0100000c, 10, Reference::kAside},                                  // arm64: SUBTRACTOR, ADDEND
};
struct Relocated {
    u32 section, at, count;
};
struct SymbolTable {
    u64 symbols = 0, count = 0, strings = 0, strings_size = 0;
};
std::vector<BinRef> refs_of(const std::string& bytes, const std::vector<Relocated>& relocations, const SymbolTable& table, const std::vector<BinSection>& sections, bool wide, bool little, u32 cputype) {
    std::vector<BinRef> out;
    BinBytes from{bytes, little};
    const BinBytes names{from.cut(table.strings, table.strings_size)};
    for (const Relocated& s : relocations) {
        const BinSection& in = sections[s.section];
        BinBytes own{in.bytes, little};
        u64 minus = 0, aside = 0;
        bool taken = false;
        for (u64 i = 0; i < s.count && from.ok; ++i) {
            const u64 where = from.at(s.at + 8 * i, 4), info = from.at(s.at + 8 * i + 4, 4);
            if (where & 0x80000000) continue;  // (a 32-bit program's, written otherwise)
            const u64 number = little ? info & 0xffffff : info >> 8;
            const bool external = little ? info >> 27 & 1 : info >> 4 & 1;
            const u64 length = little ? info >> 25 & 3 : info >> 5 & 3;
            const u8 kind = static_cast<u8>(little ? info >> 28 : info & 15);
            const auto k = std::ranges::find_if(kReferences, [&](const Reference& x) { return x.cputype == cputype && x.kind == kind; });
            const bool known = k != std::end(kReferences);
            if (known && k->how == Reference::kAside) {
                aside = (number ^ 0x800000) - 0x800000;
                continue;
            }
            BinRef r;
            r.section = s.section, r.at = in.addr + where, r.bytes = static_cast<u8>(1u << length);
            u64 value = 0;
            if (external) {
                if (number >= table.count) continue;
                const u64 y = table.symbols + number * (wide ? 16 : 12);
                const u64 type = from.at(y + 4, 1), sect = from.at(y + 5, 1);
                r.name = names.text(from.at(y, 4));
                value = from.at(y + 8, wide ? 8 : 4);
                if ((type & 0x0e) == 0x0e && sect && sect <= sections.size()) r.target = static_cast<u32>(sect - 1);
            } else if (number && number <= sections.size()) {
                r.target = static_cast<u32>(number - 1);
            }
            if (known && k->how == Reference::kMinus) {
                minus = value, taken = true;
                continue;
            }
            const bool near = known && k->how == Reference::kNear;
            if (kind && !near) {
                r.how = BinRef::kCode, r.value = value + std::exchange(aside, 0);
                out.push_back(r);
                taken = false;
                continue;
            }
            // What is there already is added: to a symbol's address, or it
            // is the address in this file (or how far that is).
            const u32 unused = 64 - 8 * r.bytes;
            const u64 there = static_cast<u64>(static_cast<i64>(own.at(where, r.bytes) << unused) >> unused);
            if (near) r.how = BinRef::kNear, r.value = external ? value + there - 4 : r.at + there;
            else if (std::exchange(taken, false)) r.how = BinRef::kNear, r.value = value + there + r.at - minus;
            else r.how = BinRef::kAddress, r.value = value + there;
            out.push_back(r);
        }
    }
    return out;
}

// What the loader writes (Apple's mach-o/fixup-chains.h): each page's words
// to write are a chain, every one saying how far the next is, and each
// either an address here or an import by its number.
struct Chained {
    u16 format;
    u8 stride;
    bool from_start;  // (its addresses are counted from the file's first)
    bool arm64e;
};
constexpr Chained kChained[] = {{1, 8, false, true}, {2, 4, false, false}, {6, 4, true, false}, {7, 4, true, true}, {9, 8, true, true}, {12, 8, true, true}};

void chained_slots(BinBytes b, u64 start, const std::vector<BinSegment>& segments, std::vector<BinSlot>* out) {
    const u64 imports = b.at(8, 4), names = b.at(12, 4), count = b.at(16, 4), kind = b.at(20, 4), at = b.at(4, 4);
    if (b.at(24, 4) || kind < 1 || kind > 3) return;  // (its names packed)
    const u64 each = kind == 1 ? 4 : kind == 2 ? 8 : 16;
    const auto import = [&](u64 number, u64 more) {
        BinSlot s;
        if (number >= count) return s;
        const u64 x = b.at(imports + number * each, kind == 3 ? 8 : 4);
        s.name = b.text(names + (kind == 3 ? x >> 32 : x >> 9));
        s.to = more + (kind == 1 ? 0 : kind == 2 ? static_cast<u64>(static_cast<i64>(static_cast<i32>(b.at(imports + number * each + 4, 4)))) : b.at(imports + number * each + 8, 8));
        return s;
    };
    const u64 of = b.at(at, 4);
    for (u64 g = 0; g < of && b.ok; ++g) {
        const u64 to = b.at(at + 4 + 4 * g, 4);
        if (!to) continue;
        const u64 p = at + to, page = b.at(p + 4, 2), format = b.at(p + 6, 2), from = start + b.at(p + 8, 8), pages = b.at(p + 20, 2);
        const auto c = std::ranges::find(kChained, format, &Chained::format);
        const auto in = std::ranges::find_if(segments, [&](const BinSegment& s) { return s.addr == from && !s.bytes.empty(); });
        if (c == std::end(kChained) || in == segments.end()) continue;
        BinBytes words{in->bytes, b.little};
        for (u64 i = 0; i < pages && b.ok; ++i) {
            u64 o = b.at(p + 22 + 2 * i, 2);
            if (o == 0xffff) continue;
            for (o += i * page; o < (i + 1) * page;) {
                const u64 w = words.at(o, 8);
                if (!words.ok) return;
                const bool bind = c->arm64e ? w >> 62 & 1 : w >> 63;
                BinSlot s;
                if (bind && c->arm64e) s = import(w & (format == 12 ? 0xffffff : 0xffff), w >> 63 ? 0 : ((w >> 32 & 0x7ffff) ^ 0x40000) - 0x40000);
                else if (bind) s = import(w & 0xffffff, w >> 24 & 0xff);
                else if (!c->arm64e) s.to = (w & 0xfffffffff) + (c->from_start ? start : 0);
                else if (w >> 63) s.to = (w & 0xffffffff) + start;
                else s.to = (w & 0x7ffffffffff) + (c->from_start ? start : 0);
                s.at = from + o;
                out->push_back(s);
                const u64 next = c->arm64e ? w >> 51 & 0x7ff : w >> 51 & 0xfff;
                if (!next) break;
                o += next * c->stride;
            }
        }
    }
}

}  // namespace

bool macho_is(std::string_view, std::string_view head) {
    bool wide, little;
    return magic_of(head, &wide, &little);
}

bool macho_read(const BinInput& in, BinFile* f, std::string* why) {
    bool wide = false, little = true;
    if (!magic_of(*in.bytes, &wide, &little)) return *why = "not a Mach-O file", false;
    BinBytes b{*in.bytes, little};
    f->format = "Mach-O", f->prefix = '_';
    const u32 cputype = static_cast<u32>(b.at(4, 4)), sub = static_cast<u32>(b.at(8, 4)), type = static_cast<u32>(b.at(12, 4)), commands = static_cast<u32>(b.at(16, 4));
    const u32 flags = static_cast<u32>(b.at(24, 4));
    f->machine = cpu_name(cputype, sub);
    f->kind = file_kind(type);
    if (type == 2 && flags & 0x200000) f->kind += ", at any address";  // (MH_PIE)
    f->facts.push_back(std::string(wide ? "64-bit" : "32-bit") + ", " + f->machine + ", " + (little ? "little-endian" : "big-endian"));
    if (const Cpu* c = cpu_of(cputype)) {
        f->code.name = c->name, f->code.machine = c->elf, f->code.wide = c->wide, f->code.little = little, f->code.flags = c->flags;
        f->code.thumb = cputype == 12 && (sub & 0xff) >= 9;  // (Armv7 on: Thumb, but where a symbol says otherwise)
    }
    f->objdumps = {"llvm-objdump", "objdump"};  // (LLVM's alone read Mach-O; a Mac's objdump is one)

    SymbolTable table;
    std::vector<Relocated> relocations;  // (an object's, of its debug information)
    std::vector<Relocated> others;       // (and of its code and data)
    struct Indirect {
        u64 at, count, each, first;
    };
    std::vector<Indirect> indirect;  // (its stubs and pointers to others' symbols: each one's symbol is in a table)
    u64 indirect_at = 0, indirect_count = 0, chains = 0, chains_size = 0;
    std::vector<std::string> libraries;  // (by their ordinal, from 1)
    const auto room = [&](const char* name, u64 from, u64 size) {
        if (from && size) f->extents.push_back({name, from, size, ~0u});
    };
    u64 main_at = ~0ull, text = 0;
    u64 at = wide ? 32 : 28;
    for (u32 i = 0; i < commands; ++i) {
        const u32 cmd = static_cast<u32>(b.at(at, 4));
        const u64 size = b.at(at + 4, 4);
        if (!b.ok || size < 8 || size > b.b.size() - at) return *why = "cut short in its load commands", false;
        const auto named = [&](u64 off) { return std::string(b.text(at + b.at(at + off, 4), size)); };
        switch (cmd & 0x7fffffff) {
            case 0x1: case 0x19: {  // LC_SEGMENT, LC_SEGMENT_64
                const bool w = cmd == 0x19;
                BinSegment g;
                g.name = b.text(at + 8, 16);
                const u32 word = w ? 8 : 4;
                u64 p = at + 24;
                g.addr = g.stored = b.at(p, word), g.size = b.at(p + word, word);
                g.file_size = b.at(p + 3 * word, word);
                g.bytes = b.cut(b.at(p + 2 * word, word), g.file_size);
                p += 4 * word;
                g.flags = protection(b.at(p + 4, 4));
                const u64 sections = b.at(p + 8, 4), each = w ? 80 : 68;
                p += 16;
                if (g.name == "__TEXT") text = g.addr;
                if (sections > size / each) return *why = "its segment " + g.name + " has more sections than room for them", false;
                for (u64 s = 0; s < sections; ++s, p += each) {
                    BinSection o;
                    const std::string segment(b.text(p + 16, 16));
                    o.tool = b.text(p, 16), o.name = segment + "," + o.tool;
                    u64 q = p + 32;
                    o.addr = b.at(q, word), o.size = b.at(q + word, word), q += 2 * word;
                    o.offset = b.at(q, 4);
                    const u32 sf = static_cast<u32>(b.at(q + 16, 4)), t = sf & 0xff;
                    o.type = section_type(sf);
                    const bool zero = t == 1 || t == 12 || t == 18, debug = sf & 0x02000000 || segment == "__DWARF";
                    o.loaded = !debug;
                    // (An object's one segment is RWX: what its sections are for says how each is loaded.)
                    const bool code = sf & 0x80000400;
                    const std::string prot = type == 1 ? code ? "RX" : segment.starts_with("__DATA") ? "RW" : "R" : g.flags;
                    if (o.loaded) o.flags = prot;
                    o.use = debug ? BinSection::kDebug : zero ? BinSection::kZeroed : code ? BinSection::kCode : prot.find('W') != std::string::npos ? BinSection::kData : BinSection::kReadOnly;
                    if (!zero && o.offset) o.bytes = b.cut(o.offset, o.size);  // (at 0: a .dSYM's, whose program has it)
                    if (const u64 each_one = t == 8 ? b.at(q + 24, 4) : t == 6 || t == 7 ? word : 0; each_one) indirect.push_back({o.addr, o.size / each_one, each_one, b.at(q + 20, 4)});
                    if (type == 1) (debug && segment == "__DWARF" ? relocations : others).push_back({static_cast<u32>(f->sections.size()), static_cast<u32>(b.at(q + 8, 4)), static_cast<u32>(b.at(q + 12, 4))});
                    f->sections.push_back(std::move(o));
                }
                if (!g.name.empty()) f->segments.push_back(std::move(g));
                break;
            }
            case 0x2: table = {b.at(at + 8, 4), b.at(at + 12, 4), b.at(at + 16, 4), b.at(at + 20, 4)}; break;  // LC_SYMTAB
            case 0xc: case 0x18: case 0x1f: case 0x20: case 0x23: {  // LC_LOAD_DYLIB, weak, re-exported, lazy, upward
                const u32 c = cmd & 0x7fffffff;
                f->needs.push_back({named(8), {}, c == 0x18 ? "weak" : c == 0x1f ? "re-exported" : c == 0x20 ? "loaded when first used" : c == 0x23 ? "upward" : ""});
                libraries.push_back(f->needs.back().name);
                break;
            }
            case 0xd: f->notes.emplace_back("known as", named(8) + ", version " + version(b.at(at + 16, 4))); break;  // LC_ID_DYLIB
            case 0xe: f->notes.emplace_back("started by", named(8)); break;                                            // LC_LOAD_DYLINKER
            case 0x1c: f->search.push_back(named(8)); break;                                                            // LC_RPATH
            case 0x1b: {  // LC_UUID
                std::string id;
                for (u32 k = 0; k < 16; ++k) {
                    if (k == 4 || k == 6 || k == 8 || k == 10) id += '-';
                    static constexpr char kHex[] = "0123456789abcdef";
                    const u64 v = b.at(at + 8 + k, 1);
                    id += kHex[v >> 4], id += kHex[v & 15];
                }
                f->facts.push_back("uuid " + id);
                f->id = std::move(id);
                break;
            }
            case 0x28: main_at = b.at(at + 8, 8); break;  // LC_MAIN: an offset from __TEXT
            case 0x32: {                                  // LC_BUILD_VERSION
                static constexpr const char* kOn[] = {"", "macOS", "iOS", "tvOS", "watchOS", "bridgeOS", "Mac Catalyst", "iOS simulator", "tvOS simulator", "watchOS simulator", "DriverKit", "visionOS", "visionOS simulator"};
                const u64 on = b.at(at + 8, 4);
                f->notes.emplace_back("built for", std::string(on < std::size(kOn) ? kOn[on] : "platform " + std::to_string(on)) + " " + version(b.at(at + 12, 4)) + (b.at(at + 16, 4) ? ", with the " + version(b.at(at + 16, 4)) + " SDK" : ""));
                break;
            }
            case 0x24: case 0x25: case 0x2f: case 0x30:  // LC_VERSION_MIN_...
                f->notes.emplace_back("built for", std::string(cmd == 0x24 ? "macOS " : cmd == 0x25 ? "iOS " : cmd == 0x2f ? "tvOS " : "watchOS ") + version(b.at(at + 8, 4)));
                break;
            case 0x1d:  // LC_CODE_SIGNATURE
                f->notes.emplace_back("signed", size_text(b.at(at + 12, 4)) + " of signature");
                room("signature", b.at(at + 8, 4), b.at(at + 12, 4));
                break;
            case 0xb:  // LC_DYSYMTAB
                indirect_at = b.at(at + 56, 4), indirect_count = b.at(at + 60, 4);
                room("table of indirect symbols", indirect_at, indirect_count * 4);
                break;
            case 0x22:  // LC_DYLD_INFO
                for (const auto& [k, name] : {std::pair{8u, "rebasing"}, {16u, "binding"}, {24u, "weak binding"}, {32u, "lazy binding"}, {40u, "exports"}}) room(name, b.at(at + k, 4), b.at(at + k + 4, 4));
                break;
            case 0x1e: room("split segment table", b.at(at + 8, 4), b.at(at + 12, 4)); break;
            case 0x26: room("where functions start", b.at(at + 8, 4), b.at(at + 12, 4)); break;
            case 0x29: room("data in code", b.at(at + 8, 4), b.at(at + 12, 4)); break;
            case 0x33: room("exports", b.at(at + 8, 4), b.at(at + 12, 4)); break;
            case 0x34:
                chains = b.at(at + 8, 4), chains_size = b.at(at + 12, 4);
                room("fixups", chains, chains_size);
                break;
            case 0x21: case 0x2c:  // LC_ENCRYPTION_INFO
                if (b.at(at + 16, 4)) f->notes.emplace_back("encrypted", size_text(b.at(at + 12, 4)) + " of it");
                break;
            default: break;
        }
        at += size;
        if (!b.ok) return *why = "cut short in its load commands", false;
    }
    if (main_at != ~0ull) f->entry = text + main_at, f->has_entry = true;
    f->extents.push_back({"file header", 0, at, ~0u});
    room("symbol table", table.symbols, table.count * (wide ? 16 : 12));
    room("symbols' names", table.strings, table.strings_size);
    if (type == 1 && !relocations.empty())
        f->fixes = [bytes = in.bytes, relocations, symbols = table.symbols, count = table.count, wide, little] {
            // (Those against a symbol: its address added to what is there. The rest are right already.)
            std::vector<BinFix> out;
            BinBytes from{*bytes, little};
            for (const Relocated& s : relocations)
                for (u64 i = 0; i < s.count && from.ok; ++i) {
                    const u64 where = from.at(s.at + 8 * i, 4), info = from.at(s.at + 8 * i + 4, 4);
                    const u64 number = little ? info & 0xffffff : info >> 8;
                    const bool external = little ? info >> 27 & 1 : info >> 4 & 1;
                    const u64 length = little ? info >> 25 & 3 : info >> 5 & 3, kind = little ? info >> 28 : info & 15;
                    if (!external || kind || number >= count || where & 0x80000000) continue;
                    out.push_back({BinFix::kAdd, static_cast<u8>(1u << length), s.section, ~0u, where, from.at(symbols + number * (wide ? 16 : 12) + 8, wide ? 8 : 4)});
                }
            return out;
        };

    if (type == 1)
        f->refs = [bytes = in.bytes, others, table, wide, little, cputype, sections = f->sections] {
            return refs_of(*bytes, others, table, sections, wide, little, cputype);
        };
    else
        f->slots = [bytes = in.bytes, held = f->segments, indirect, indirect_at, indirect_count, chains, chains_size, table, wide, little, text] {
            std::vector<BinSlot> out;
            BinBytes from{*bytes, little};
            const BinBytes names{from.cut(table.strings, table.strings_size)};
            if (chains) chained_slots({from.cut(chains, chains_size), little}, text, held, &out);
            const size_t known = out.size();  // (those the loader's chains have said)
            std::ranges::sort(out, {}, &BinSlot::at);
            for (const Indirect& s : indirect)
                for (u64 i = 0; i < s.count && s.first + i < indirect_count && out.size() - known < indirect_count && from.ok; ++i) {
                    const u64 number = from.at(indirect_at + 4 * (s.first + i), 4), place = s.at + i * s.each;
                    if (number >= table.count || std::ranges::binary_search(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(known), place, {}, &BinSlot::at)) continue;  // (one in this file is so marked)
                    out.push_back({place, names.text(from.at(table.symbols + number * (wide ? 16 : 12), 4)), 0});
                }
            return out;
        };

    // The symbols. Among them, the linker's notes (stabs) of the objects it
    // took each function and variable from.
    const u64 each = wide ? 16 : 12;
    const std::string_view symbols = b.cut(table.symbols, std::min(table.count * each, b.b.size() - std::min<u64>(table.symbols, b.b.size())) / each * each);
    BinBytes s{symbols, little};
    const BinBytes names{b.cut(table.strings, table.strings_size)};
    std::unordered_map<u64, std::pair<u32, u32>> from_at;  // (an address to its object and its source)
    std::unordered_map<std::string_view, std::pair<u32, u32>> from_name;
    std::unordered_map<u64, u64> size_at;
    u32 object = 0, source = 0;
    std::string folder;
    u64 function = ~0ull;
    for (u64 p = 0; p + each <= symbols.size(); p += each) {
        const std::string_view name = names.text(s.at(p, 4));
        const u8 t = static_cast<u8>(s.at(p + 4, 1)), sect = static_cast<u8>(s.at(p + 5, 1));
        const u32 desc = static_cast<u32>(s.at(p + 6, 2));
        const u64 value = s.at(p + 8, wide ? 8 : 4);
        if (t & 0xe0) {
            if (t == 0x64) {  // N_SO: a source's folder, its name, then an empty one at its end
                if (name.empty()) object = source = 0, folder.clear();
                else if (name.ends_with('/')) folder = name;
                else source = f->place(name.starts_with('/') ? std::string(name) : folder + std::string(name));
            } else if (t == 0x66) {  // N_OSO
                object = f->place(std::string(path_base(name)));
            } else if (t == 0x24 && sect) {  // N_FUN: a function, then its size
                if (!name.empty()) from_at[function = value] = {object, source};
                else if (function != ~0ull) size_at[function] = value;
            } else if (t == 0x26) {
                from_at[value] = {object, source};
            } else if (t == 0x20) {
                from_name[name] = {object, source};
            }
            continue;
        }
        BinSymbol y;
        y.name = name;
        const u8 kind = t & 0x0e;
        const bool external = t & 1;
        if (name.empty()) continue;
        if (kind == 0 && !value) {  // (undefined: its library's number is with it)
            y.needed = true;
            y.bind = desc & 0x40 ? BinSymbol::kWeak : BinSymbol::kGlobal;
            const u32 lib = desc >> 8 & 0xff;
            if (flags & 0x80) y.from = f->place(lib && lib <= libraries.size() ? libraries[lib - 1] : lib == 0xfe ? "whatever has it when it runs" : lib == 0xff ? "the program that loads it" : "");
        } else if (kind == 0) {
            y.size = value, y.kind = BinSymbol::kObject;  // (a common one: the linker gives it room)
            y.exported = external;
        } else if (kind == 0xe && sect && sect <= f->sections.size()) {
            y.section = sect - 1u;
            y.addr = value;
            const BinSection& o = f->sections[y.section];
            if (value < o.addr || value - o.addr > o.size) y.section = ~0u;  // (the header's own, _mh_execute_header, is said to be in the first)
            y.kind = y.section == ~0u ? BinSymbol::kLabel : o.use == BinSection::kCode ? BinSymbol::kFunction : o.loaded ? BinSymbol::kObject : BinSymbol::kLabel;
            y.bind = !external ? BinSymbol::kLocal : desc & 0x80 ? BinSymbol::kWeak : BinSymbol::kGlobal;
            y.exported = external && !(t & 0x10);  // (N_PEXT: kept in)
        } else {
            continue;
        }
        f->symbols.push_back(y);
    }
    // A symbol's size: what the linker said, else up to the next in its section.
    std::vector<BinSymbol*> order;
    for (BinSymbol& y : f->symbols) {
        if (y.section == ~0u) continue;
        order.push_back(&y);
        const auto a = from_at.find(y.addr);
        if (a != from_at.end()) y.from = a->second.first, y.source = a->second.second;
        else if (const auto n = from_name.find(y.name); n != from_name.end()) y.from = n->second.first, y.source = n->second.second;
    }
    std::ranges::stable_sort(order, [](const BinSymbol* a, const BinSymbol* c) { return a->section != c->section ? a->section < c->section : a->addr < c->addr; });
    for (size_t i = order.size(), next = i; i-- > 0;) {
        BinSymbol& y = *order[i];
        if (i + 1 < order.size() && (order[i + 1]->section != y.section || order[i + 1]->addr != y.addr)) next = i + 1;
        const BinSection& o = f->sections[y.section];
        const u64 end = next < order.size() && order[next]->section == y.section ? order[next]->addr : o.addr + o.size;
        const auto said = size_at.find(y.addr);
        y.size = said != size_at.end() ? said->second : end > y.addr ? end - y.addr : 0;
    }
    return true;
}

// ---------------------------------------------------------------- one for each processor

bool universal_is(std::string_view, std::string_view head) {
    BinBytes b{head, false};
    const u64 magic = b.at(0, 4), n = b.at(4, 4);
    return b.ok && (magic == 0xcafebabe || magic == 0xcafebabf) && n > 0 && n < 32;  // (a Java class starts so too: its version there is 45 or more)
}

bool universal_read(const BinInput& in, BinFile* f, std::string* why) {
    BinBytes b{*in.bytes, false};
    f->format = "universal Mach-O";
    f->kind = "a program for each processor";
    const bool wide = b.at(0, 4) == 0xcafebabf;
    const u64 n = b.at(4, 4), each = wide ? 32 : 20;
    for (u64 i = 0; i < n; ++i) {
        const u64 at = 8 + i * each;
        BinPart p;
        p.name = cpu_name(static_cast<u32>(b.at(at, 4)), static_cast<u32>(b.at(at + 4, 4)));
        p.offset = b.at(at + 8, wide ? 8 : 4), p.size = b.at(at + (wide ? 16 : 12), wide ? 8 : 4);
        const std::string_view part = b.cut(p.offset, p.size);
        const BinFormat* const format = bin_format(p.name, part.substr(0, 4096));
        p.what = format ? format->name : "";
        p.opens = format;
        f->extents.push_back({"the program for " + p.name, p.offset, part.size(), static_cast<u32>(i)});
        f->parts.push_back(std::move(p));
    }
    if (!b.ok) return *why = "cut short in its list of processors", false;
    f->extents.push_back({"file header", 0, 8 + n * each, ~0u});
    return true;
}

}  // namespace blit
