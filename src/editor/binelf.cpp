// ELF files as the binary inspector's model (binfile.hpp), over elf.hpp's
// reader: what it leaves out is read here, the symbols a file needs and the
// library that gives each (by the version it asks for, else by looking in
// the libraries it loads), and what its dynamic section and its
// processor's attributes say.
#include <algorithm>
#include <span>
#include <unordered_map>
#include <unordered_set>

#include "binfile.hpp"
#include "elf.hpp"
#include "fwimage.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u16 kArm = 40, kRiscv = 243;

struct Named {
    u64 value;
    const char* name;
};

constexpr Named kSectionTypes[] = {
    {0, "NULL"}, {1, "PROGBITS"}, {2, "SYMTAB"}, {3, "STRTAB"}, {4, "RELA"}, {5, "HASH"}, {6, "DYNAMIC"}, {7, "NOTE"}, {8, "NOBITS"},
    {9, "REL"}, {11, "DYNSYM"}, {14, "INIT_ARRAY"}, {15, "FINI_ARRAY"}, {16, "PREINIT_ARRAY"}, {17, "GROUP"}, {18, "SYMTAB_SHNDX"}, {19, "RELR"},
    {0x6ffffff5, "GNU_ATTRIBUTES"}, {0x6ffffff6, "GNU_HASH"}, {0x6ffffffd, "VERDEF"}, {0x6ffffffe, "VERNEED"}, {0x6fffffff, "VERSYM"},
};
constexpr Named kSegmentTypes[] = {
    {1, "LOAD"}, {2, "DYNAMIC"}, {3, "INTERP"}, {4, "NOTE"}, {6, "PHDR"}, {7, "TLS"},
    {0x6474e550, "GNU_EH_FRAME"}, {0x6474e551, "GNU_STACK"}, {0x6474e552, "GNU_RELRO"}, {0x6474e553, "GNU_PROPERTY"},
};

std::string named(std::span<const Named> of, u64 v) {
    for (const Named& n : of)
        if (n.value == v) return n.name;
    return hex_u64(v);
}

// Where each processor's libraries are on a Linux that keeps several.
constexpr Named kMultiarch[] = {{62, "x86_64-linux-gnu"}, {183, "aarch64-linux-gnu"}, {kArm, "arm-linux-gnueabihf"}, {kRiscv, "riscv64-linux-gnu"}, {3, "i386-linux-gnu"}};

// An entry of a symbol table as it is in the file.
struct Raw {
    std::string_view name;
    u64 value = 0, size = 0;
    u8 type = 0, bind = 0;
    u16 shndx = 0;
};
Raw raw_symbol(BinBytes& b, u64 at, std::string_view names, bool wide) {
    Raw r;
    const u64 name = b.at(at, 4);
    const u8 info = static_cast<u8>(b.at(at + (wide ? 4 : 12), 1));
    r.shndx = static_cast<u16>(b.at(at + (wide ? 6 : 14), 2));
    r.value = wide ? b.at(at + 8, 8) : b.at(at + 4, 4);
    r.size = wide ? b.at(at + 16, 8) : b.at(at + 8, 4);
    r.type = info & 15, r.bind = info >> 4;
    r.name = BinBytes{names}.text(name);
    return r;
}

template <class F>
void each_symbol(const Elf& e, const ElfSection& table, F&& fn) {
    if (table.link >= e.sections().size()) return;
    const std::string_view names = e.data(e.sections()[table.link]);
    BinBytes b{e.data(table), e.little()};
    const u64 each = e.wide() ? 24 : 16;
    for (u64 i = 1; (i + 1) * each <= b.b.size(); ++i) fn(i, raw_symbol(b, i * each, names, e.wide()));
}

// The names a library gives to those that load it.
std::unordered_set<std::string> exports_of(const Elf& e) {
    std::unordered_set<std::string> out;
    for (const ElfSection& s : e.sections())
        if (s.type == 11) each_symbol(e, s, [&](u64, const Raw& r) {
            if (r.shndx && r.bind && !r.name.empty()) out.emplace(r.name);
        });
    return out;
}

// .riscv.attributes: the extensions it is built for ("rv32imac...", its
// Tag_RISCV_arch), as the RISC-V ELF psABI lays them out.
std::string riscv_arch(const Elf& e) {
    BinBytes b{e.data(".riscv.attributes"), e.little()};
    if (b.b.size() < 6 || b.b[0] != 'A') return {};
    const std::string_view vendor = b.text(5);
    u64 at = 5 + vendor.size() + 1;
    if (vendor != "riscv" || b.at(at, 1) != 1) return {};  // (Tag_file)
    at += 5;
    const auto uleb = [&] {
        u64 v = 0;
        for (int shift = 0; shift < 64 && b.ok; shift += 7) {
            const u64 x = b.at(at++, 1);
            v |= (x & 0x7f) << shift;
            if (!(x & 0x80)) break;
        }
        return v;
    };
    while (b.ok && at < b.b.size()) {
        const u64 tag = uleb();
        if (tag & 1) {  // (odd ones are strings)
            const std::string_view v = b.text(at);
            if (tag == 5) return std::string(v);
            at += v.size() + 1;
        } else {
            uleb();
        }
    }
    return {};
}

std::string riscv_abi(u32 flags) {
    static constexpr const char* kFloat[] = {"soft-float", "single-float", "double-float", "quad-float"};
    return std::string(kFloat[flags >> 1 & 3]) + (flags & 1 ? ", compressed instructions" : "") + (flags & 8 ? ", RV32E" : "");
}

struct Dynamic {
    std::vector<std::string> needed, search;
    std::string soname;
    bool pie = false, now = false;
};
Dynamic dynamic_of(const Elf& e) {
    Dynamic d;
    const ElfSection* s = e.section(".dynamic");
    if (!s) return d;
    const std::string_view strings = s->link < e.sections().size() ? e.data(e.sections()[s->link]) : e.data(".dynstr");
    BinBytes b{e.data(*s), e.little()}, str{strings};
    const u32 w = e.address_size();
    for (u64 at = 0; at + 2 * w <= b.b.size(); at += 2 * w) {
        const u64 tag = b.at(at, w), v = b.at(at + w, w);
        if (!tag) break;
        if (tag == 1) d.needed.emplace_back(str.text(v));
        if (tag == 14) d.soname = str.text(v);
        if (tag == 15 || tag == 29)  // (DT_RPATH, DT_RUNPATH)
            for (const std::string_view p : str_split(str.text(v), ':'))
                if (!p.empty()) d.search.emplace_back(p);
        if (tag == 24 || (tag == 30 && v & 8) || (tag == 0x6ffffffb && v & 1)) d.now = true;  // (DT_BIND_NOW, DF_BIND_NOW, DF_1_NOW)
        if (tag == 0x6ffffffb && v & 0x08000000) d.pie = true;  // (DF_1_PIE)
    }
    return d;
}

// Each symbol version asked for (.gnu.version_r): its number to the library
// it is asked of and the version's name.
std::vector<std::pair<std::string, std::string>> versions_of(const Elf& e) {
    std::vector<std::pair<std::string, std::string>> out;
    for (const ElfSection& s : e.sections()) {
        if (s.type != 0x6ffffffe || s.link >= e.sections().size()) continue;
        BinBytes b{e.data(s), e.little()}, str{e.data(e.sections()[s.link])};
        u64 at = 0;
        for (u32 n = 0; n < 4096 && b.ok && at + 16 <= b.b.size(); ++n) {
            const u64 count = b.at(at + 2, 2), aux = b.at(at + 8, 4), next = b.at(at + 12, 4);
            const std::string file(str.text(b.at(at + 4, 4)));
            u64 a = at + aux;
            for (u64 i = 0; i < count && b.ok; ++i) {
                const u64 number = b.at(a + 6, 2) & 0x7fff, name = b.at(a + 8, 4), more = b.at(a + 12, 4);
                if (!b.ok) break;
                if (number >= out.size()) out.resize(static_cast<size_t>(number) + 1);
                out[static_cast<size_t>(number)] = {file, std::string(str.text(name))};
                if (!more) break;
                a += more;
            }
            if (!next) break;
            at += next;
        }
    }
    return out;
}

// The relocations a compiler leaves in an object's debug information, by
// the processor: what each writes, over how many bytes (0: a LEB128). A
// processor with no rows here has its objects' read as they are, without
// the linker's numbers.
struct Relocation {
    u16 machine;
    u16 type;
    u8 bytes;
    BinFix::How how = BinFix::kSet;
};
constexpr Relocation kRelocations[] = {
    {62, 1, 8}, {62, 10, 4}, {62, 11, 4}, {62, 17, 8}, {62, 21, 4},  // x86-64: 64, 32, 32S, DTPOFF64, DTPOFF32
    {3, 1, 4}, {3, 32, 4},                                           // x86: 32, TLS_LDO_32
    {kArm, 2, 4}, {kArm, 106, 4},                                    // Arm: ABS32, TLS_LDO32
    {183, 257, 8}, {183, 258, 4},                                    // AArch64: ABS64, ABS32
    {kRiscv, 1, 4}, {kRiscv, 2, 8}, {kRiscv, 33, 1, BinFix::kAdd}, {kRiscv, 34, 2, BinFix::kAdd}, {kRiscv, 35, 4, BinFix::kAdd}, {kRiscv, 36, 8, BinFix::kAdd},
    {kRiscv, 37, 1, BinFix::kSub}, {kRiscv, 38, 2, BinFix::kSub}, {kRiscv, 39, 4, BinFix::kSub}, {kRiscv, 40, 8, BinFix::kSub},
    {kRiscv, 54, 1}, {kRiscv, 55, 2}, {kRiscv, 56, 4}, {kRiscv, 60, 0}, {kRiscv, 61, 0, BinFix::kSub},
    {94, 1, 4}, {8, 2, 4}, {8, 18, 8}, {20, 1, 4}, {21, 1, 4}, {21, 38, 8}, {22, 4, 4}, {22, 22, 8},  // Xtensa, MIPS, PowerPC, S/390
};

std::vector<BinFix> fixes_of(const Elf& e) {
    std::vector<BinFix> out;
    const auto& sections = e.sections();
    for (const ElfSection& s : sections) {
        const bool rela = s.type == 4;
        if ((!rela && s.type != 9) || s.info >= sections.size() || !sections[s.info].name.starts_with(".debug") || s.link >= sections.size()) continue;
        BinBytes b{e.data(s), e.little()}, table{e.data(sections[s.link]), e.little()};
        const u32 word = e.address_size();
        const u64 each = word * (rela ? 3 : 2), symbol = e.wide() ? 24 : 16;
        for (u64 at = 0; at + each <= b.b.size(); at += each) {
            const u64 info = b.at(at + word, word);
            const u32 type = static_cast<u32>(e.wide() ? info & 0xffffffff : info & 0xff);
            const auto r = std::ranges::find_if(kRelocations, [&](const Relocation& x) { return x.machine == e.machine() && x.type == type; });
            if (r == std::end(kRelocations)) continue;
            const Raw y = raw_symbol(table, (e.wide() ? info >> 32 : info >> 8) * symbol, {}, e.wide());
            if (!table.ok) return out;
            BinFix x;
            // (With no number beside it, what the section has there is added to.)
            x.how = rela || r->how != BinFix::kSet ? r->how : BinFix::kAdd, x.bytes = r->bytes;
            x.section = s.info - 1u, x.at = b.at(at, word);
            x.target = y.shndx && y.shndx < sections.size() ? y.shndx - 1u : ~0u;
            u64 more = rela ? b.at(at + 2 * word, word) : 0;
            if (rela && word == 4) more = static_cast<u64>(static_cast<i64>(static_cast<i32>(more)));
            x.value = y.value + more;
            out.push_back(x);
        }
    }
    return out;
}

// Those that write a distance from where they are, over four or eight bytes
// (Arm's PREL31: the lower 31 bits of four).
struct Distance {
    u16 machine;
    u16 type;
    u8 bytes = 4;
    u8 bits = 0;  // (0: all of them)
};
constexpr Distance kDistances[] = {
    {62, 2}, {62, 4}, {62, 24, 8}, {3, 2}, {3, 4},      // x86-64: PC32, PLT32, PC64; x86: PC32, PLT32
    {kArm, 3}, {kArm, 41}, {kArm, 42, 4, 31},           // Arm: REL32, TARGET2, PREL31
    {183, 261}, {183, 260, 8}, {kRiscv, 57},            // AArch64: PREL32, PREL64; RISC-V: 32_PCREL
};

// What an object's code and data say of other places. Those of a kind in
// neither table are an instruction's: which function or variable it names.
std::vector<BinRef> refs_of(const Elf& e) {
    std::vector<BinRef> out;
    const auto& sections = e.sections();
    for (const ElfSection& s : sections) {
        const bool rela = s.type == 4;
        if ((!rela && s.type != 9) || s.info >= sections.size() || !(sections[s.info].flags & 2) || s.link >= sections.size() || sections[s.link].link >= sections.size()) continue;
        BinBytes b{e.data(s), e.little()}, table{e.data(sections[s.link]), e.little()}, bytes{e.data(sections[s.info]), e.little()};
        const std::string_view names = e.data(sections[sections[s.link].link]);
        const u32 word = e.address_size();
        const u64 each = word * (rela ? 3 : 2), symbol = e.wide() ? 24 : 16;
        for (u64 at = 0; at + each <= b.b.size(); at += each) {
            const u64 info = b.at(at + word, word);
            const u32 type = static_cast<u32>(e.wide() ? info & 0xffffffff : info & 0xff);
            const u64 number = e.wide() ? info >> 32 : info >> 8;
            if (!type || !number) continue;  // (a word to the linker alone)
            const Raw y = raw_symbol(table, number * symbol, names, e.wide());
            if (!table.ok) return out;
            BinRef r;
            r.section = s.info - 1u;
            const u64 offset = b.at(at, word);
            r.at = sections[s.info].addr + offset;
            r.target = y.shndx && y.shndx < sections.size() ? y.shndx - 1u : ~0u;
            if (y.type != 3) r.name = y.name;
            u64 more = rela ? b.at(at + 2 * word, word) : 0;
            if (rela && word == 4) more = static_cast<u64>(static_cast<i64>(static_cast<i32>(more)));
            const auto mine = [&](const auto& x) { return x.machine == e.machine() && x.type == type; };
            if (const auto k = std::ranges::find_if(kRelocations, mine); k != std::end(kRelocations)) {
                // (RISC-V's SET8 and on are a part of a distance; the rest are whole addresses.)
                const bool part = e.machine() == kRiscv && type >= 54;
                r.how = k->how == BinFix::kAdd ? BinRef::kAdd : k->how == BinFix::kSub ? BinRef::kSub : part ? BinRef::kSet : BinRef::kAddress;
                r.bytes = k->bytes;
                if (!rela) more = bytes.at(offset, r.bytes);
            } else if (const auto d = std::ranges::find_if(kDistances, mine); d != std::end(kDistances)) {
                r.how = BinRef::kNear, r.bytes = d->bytes;
                if (!rela) {
                    const u32 unused = 64 - (d->bits ? d->bits : 8 * d->bytes);
                    more = static_cast<u64>(static_cast<i64>(bytes.at(offset, d->bytes) << unused) >> unused);
                }
            } else {
                r.inside = !rela;
            }
            if (word == 4) more = static_cast<u64>(static_cast<i64>(static_cast<i32>(more)));
            // (A Thumb function's lowest bit says that it is one.)
            r.value = (e.machine() == kArm && y.type == 2 ? y.value & ~1ull : y.value) + more;
            out.push_back(r);
        }
    }
    return out;
}

// What the loader writes in a linked program: an entry a relocation, and the
// stubs (.plt) that go where one of them says.
constexpr struct {
    u16 machine;
    u8 each;
} kStubs[] = {{183, 16}, {kRiscv, 16}, {kArm, 12}, {3, 16}};  // (after a first one of their own, in their relocations' order)

std::vector<BinSlot> slots_of(const Elf& e) {
    std::vector<BinSlot> out;
    const auto& sections = e.sections();
    const u32 word = e.address_size();
    const auto held = [&](u64 at) -> u64 {  // (the word there)
        for (const ElfSection& s : sections)
            if (s.flags & 2 && s.type != 8 && at >= s.addr && at - s.addr < s.size) return BinBytes{e.data(s), e.little()}.at(at - s.addr, word);
        return 0;
    };
    size_t calls = 0, calls_end = 0;  // (those of .rela.plt)
    for (const ElfSection& s : sections) {
        const bool rela = s.type == 4;
        if ((!rela && s.type != 9) || !(s.flags & 2) || s.link >= sections.size()) continue;
        const bool named = s.link && sections[s.link].link < sections.size();
        BinBytes b{e.data(s), e.little()}, table{named ? e.data(sections[s.link]) : std::string_view(), e.little()};
        const std::string_view names = named ? e.data(sections[sections[s.link].link]) : std::string_view();
        const u64 each = word * (rela ? 3 : 2), symbol = e.wide() ? 24 : 16;
        const bool plt = s.name == ".rela.plt" || s.name == ".rel.plt";
        if (plt) calls = out.size();
        for (u64 at = 0; at + each <= b.b.size(); at += each) {
            const u64 info = b.at(at + word, word), number = e.wide() ? info >> 32 : info >> 8;
            BinSlot x;
            x.at = b.at(at, word);
            if (number) x.name = raw_symbol(table, number * symbol, names, e.wide()).name;
            x.to = rela ? b.at(at + 2 * word, word) : x.name.empty() ? held(x.at) : 0;
            out.push_back(x);
        }
        if (plt) calls_end = out.size();
    }
    std::unordered_map<u64, size_t> by_place;
    if (e.machine() == 62)
        for (size_t i = 0; i < out.size(); ++i) by_place.try_emplace(out[i].at, i);
    std::vector<BinSlot> stubs;
    for (const ElfSection& s : sections) {
        if (!s.name.starts_with(".plt") || s.type == 8 || !(s.flags & 4) || stubs.size() > 2 * out.size()) continue;
        const std::string_view code = e.data(s);
        if (e.machine() == 62) {  // (each says where: jmp *slot(%rip), after an endbr64 maybe)
            for (size_t i = code.find("\xFF\x25"); i != std::string_view::npos && i + 6 <= code.size(); i = code.find("\xFF\x25", i + 6)) {
                const i32 by = static_cast<i32>(BinBytes{code}.at(i + 2, 4));
                if (const auto x = by_place.find(s.addr + i + 6 + static_cast<u64>(static_cast<i64>(by))); x != by_place.end()) stubs.push_back({s.addr + (i & ~size_t{7}), out[x->second].name, out[x->second].to});
            }
            continue;
        }
        const auto row = std::ranges::find_if(kStubs, [&](const auto& x) { return x.machine == e.machine(); });
        const size_t n = calls_end - calls;
        if (row == std::end(kStubs) || s.name == ".plt.got" || n * row->each > code.size()) continue;
        for (size_t i = 0; i < n; ++i) stubs.push_back({s.addr + code.size() - (n - i) * row->each, out[calls + i].name, out[calls + i].to});
    }
    out.insert(out.end(), stubs.begin(), stubs.end());
    return out;
}

// The libraries it loads, where they are on this machine: in the folders it
// names, then the system's. Each one found is read for what it gives.
struct Found {
    std::string name;
    std::unordered_set<std::string> gives;
};
std::vector<Found> libraries_here(const Elf& e, const BinInput& in, BinFile* f) {
    std::vector<Found> found;
    if (!in.disk || in.path.empty()) return found;
    std::vector<std::string> dirs;
    const std::string origin(path_dir(in.path));
    for (std::string d : f->search) {
        for (const std::string_view var : {"${ORIGIN}", "$ORIGIN"})
            if (const size_t at = d.find(var); at != std::string::npos) d.replace(at, var.size(), origin);
        if (d.starts_with('/')) dirs.push_back(std::move(d));
    }
    for (const Named& m : kMultiarch)
        if (m.value == e.machine())
            for (const char* top : {"/lib/", "/usr/lib/"}) dirs.push_back(std::string(top) + m.name);
    for (const char* d : {"/lib64", "/usr/lib64", "/lib", "/usr/lib", "/usr/local/lib"}) dirs.emplace_back(d);
    for (BinLibrary& lib : f->needs) {
        for (const std::string& d : dirs) {
            const std::string path = lib.name.starts_with('/') ? lib.name : d + "/" + lib.name;
            std::string bytes, why;
            if (!in.disk(path, &bytes) || !is_elf(bytes)) continue;
            const auto l = Elf::read(std::move(bytes), &why);
            if (!l || l->machine() != e.machine() || l->wide() != e.wide()) continue;
            lib.path = path;
            found.push_back({lib.name, exports_of(*l)});
            break;
        }
    }
    return found;
}

}  // namespace

bool elf_is(std::string_view, std::string_view head) { return is_elf(head); }

bool elf_read(const BinInput& in, BinFile* f, std::string* why) {
    const std::shared_ptr<const Elf> e = Elf::read(*in.bytes, why);
    if (!e) return false;
    f->format = "ELF";
    f->elf = e;
    f->bytes = std::shared_ptr<const std::string>(in.bytes);
    f->machine = e->machine_name();
    f->entry = e->entry(), f->has_entry = e->entry() != 0;
    f->code = code_kind_of(*e);
    f->objdumps = objdumps_for(e->machine());
    const Dynamic dyn = dynamic_of(*e);
    f->search = dyn.search;
    for (const std::string& n : dyn.needed) f->needs.push_back({n, {}, {}});

    std::string interpreter;
    for (const ElfSegment& s : e->segments())
        if (s.type == 3) interpreter = BinBytes{e->bytes()}.text(s.offset, s.filesz);
    switch (e->type()) {
        case 1: f->kind = "object"; break;
        case 2: f->kind = "executable"; break;
        case 3: f->kind = dyn.pie || (!interpreter.empty() && dyn.soname.empty()) ? "executable, at any address" : "shared library"; break;
        case 4: f->kind = "core dump"; break;
        default: f->kind = "type " + std::to_string(e->type());
    }
    f->facts.push_back(std::string(e->wide() ? "64-bit" : "32-bit") + ", " + f->machine + ", " + (e->little() ? "little-endian" : "big-endian"));
    if (const std::string arm = arm_attributes(*e); !arm.empty()) f->facts.push_back(arm);
    if (e->machine() == kRiscv) {
        if (const std::string arch = riscv_arch(*e); !arch.empty()) f->notes.emplace_back("built for", arch);
        f->facts.push_back(riscv_abi(f->code.flags));
    }
    if (f->id = e->build_id(); !f->id.empty()) f->facts.push_back("build id " + f->id);
    if (!interpreter.empty()) f->notes.emplace_back("started by", interpreter);
    if (!dyn.soname.empty()) f->notes.emplace_back("known as", dyn.soname);
    if (dyn.now) f->notes.emplace_back("symbols bound", "all as it starts");

    for (const ElfSegment& s : e->segments())
        f->segments.push_back({named(kSegmentTypes, s.type), std::string(s.flags & 4 ? "R" : "") + (s.flags & 2 ? "W" : "") + (s.flags & 1 ? "X" : ""), s.vaddr, s.paddr, s.filesz, s.memsz, BinBytes{*in.bytes}.cut(s.offset, s.filesz)});

    // (Section 0 is the null one: a section's number here is one less than the file's.)
    const auto& sections = e->sections();
    for (size_t i = 1; i < sections.size(); ++i) {
        const ElfSection& s = sections[i];
        BinSection o;
        o.name = s.name.empty() ? "section " + std::to_string(i) : std::string(s.name);
        o.type = named(kSectionTypes, s.type);
        if (s.type >= 0x70000000 && s.name.ends_with(".attributes")) o.type = "ATTRIBUTES";
        o.addr = s.addr, o.offset = s.offset, o.size = s.size;
        o.loaded = s.flags & 2;
        if (o.loaded) o.flags = std::string("R") + (s.flags & 1 ? "W" : "") + (s.flags & 4 ? "X" : "");
        o.bytes = e->data(s);
        if (o.loaded) o.use = s.type == 8 ? BinSection::kZeroed : s.flags & 4 ? BinSection::kCode : s.flags & 1 ? BinSection::kData : BinSection::kReadOnly;
        else if (s.type == 8) o.use = BinSection::kZeroed;
        else if (s.name.starts_with(".debug") || s.name.starts_with(".zdebug")) o.use = BinSection::kDebug;
        f->sections.push_back(std::move(o));
    }

    // What is in the file beside them.
    BinBytes head{*in.bytes, e->little()};
    const bool wide = e->wide();
    const u64 own = head.at(wide ? 52 : 40, 2), phoff = head.at(wide ? 32 : 28, wide ? 8 : 4), shoff = head.at(wide ? 40 : 32, wide ? 8 : 4);
    f->extents.push_back({"file header", 0, own, ~0u});
    if (!e->segments().empty()) f->extents.push_back({"program headers", phoff, e->segments().size() * (wide ? 56 : 32), ~0u});
    if (!sections.empty()) f->extents.push_back({"section headers", shoff, sections.size() * (wide ? 64 : 40), ~0u});
    if (e->type() == 1) f->fixes = [e] { return fixes_of(*e); }, f->refs = [e] { return refs_of(*e); };
    if (e->type() == 2 || e->type() == 3) f->slots = [e] { return slots_of(*e); };

    // Its own symbols (elf.hpp's), those others can use marked.
    std::unordered_set<std::string_view> exported;
    const ElfSection *dynsym = nullptr, *symtab = nullptr, *versym = nullptr;
    for (const ElfSection& s : sections) {
        if (s.type == 11) dynsym = &s;
        if (s.type == 2) symtab = &s;
        if (s.type == 0x6fffffff) versym = &s;
    }
    if (dynsym) each_symbol(*e, *dynsym, [&](u64, const Raw& r) {
        if (r.shndx && r.bind) exported.insert(r.name);
    });
    f->symbols.reserve(e->symbols().size());
    for (const ElfSymbol& s : e->symbols()) {
        // (An assembler's own: its labels for the debug information, where code of a kind starts.)
        if (s.bind == 0 && !s.size && (s.name.starts_with(".L") || s.name.starts_with('$'))) continue;
        BinSymbol y;
        y.name = s.name, y.addr = s.value, y.size = s.size;
        y.section = s.shndx && s.shndx < sections.size() ? s.shndx - 1u : ~0u;
        y.kind = s.type == 2 || s.type == 10 ? BinSymbol::kFunction : s.type == 1 ? BinSymbol::kObject : BinSymbol::kLabel;
        y.bind = s.bind == 0 ? BinSymbol::kLocal : s.bind == 2 ? BinSymbol::kWeak : BinSymbol::kGlobal;
        y.exported = dynsym ? s.bind && exported.contains(s.name) : e->type() == 1 && s.bind;
        if (!s.file.empty()) y.source = f->place(std::string(s.file));
        f->symbols.push_back(y);
    }

    // Those it needs, and what gives each.
    if (const ElfSection* table = e->type() == 1 || !dynsym ? symtab : dynsym) {
        const auto versions = versions_of(*e);
        BinBytes numbers{versym ? e->data(*versym) : std::string_view(), e->little()};
        std::vector<Found> libraries;
        if (!f->needs.empty()) libraries = libraries_here(*e, in, f);
        each_symbol(*e, *table, [&](u64 i, const Raw& r) {
            if (r.shndx || r.name.empty() || r.type == 3 || r.type == 4) return;
            BinSymbol y;
            y.name = r.name, y.size = r.size;
            y.needed = true;
            y.kind = r.type == 2 || r.type == 10 ? BinSymbol::kFunction : r.type == 1 ? BinSymbol::kObject : BinSymbol::kLabel;
            y.bind = r.bind == 2 ? BinSymbol::kWeak : BinSymbol::kGlobal;
            if (table == dynsym) {
                const u64 v = 2 * (i + 1) <= numbers.b.size() ? numbers.at(2 * i, 2) & 0x7fff : 0;
                if (v > 1 && v < versions.size() && !versions[static_cast<size_t>(v)].first.empty()) {
                    y.from = f->place(versions[static_cast<size_t>(v)].first + " (" + versions[static_cast<size_t>(v)].second + ")");
                } else {
                    const std::string name(r.name);
                    for (const Found& l : libraries)
                        if (l.gives.contains(name)) {
                            y.from = f->place(l.name);
                            break;
                        }
                }
            }
            f->symbols.push_back(y);
        });
    }
    return true;
}

}  // namespace blit
