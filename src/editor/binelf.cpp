// ELF files as the binary inspector's model (binfile.hpp), over elf.hpp's
// reader: what it leaves out is read here, the symbols a file needs and the
// library that gives each (by the version it asks for, else by looking in
// the libraries it loads), and what its dynamic section and its
// processor's attributes say.
#include <algorithm>
#include <span>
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
    if (const std::string id = e->build_id(); !id.empty()) f->facts.push_back("build id " + id);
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
        else if (s.name.starts_with(".debug") || s.name.starts_with(".zdebug")) o.use = BinSection::kDebug;
        f->sections.push_back(std::move(o));
    }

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
