// A program's debug information (src/editor/debuginfo.hpp, over
// src/core/dwarf.hpp) and its size by what each byte is
// (src/editor/binbreak.hpp), on one program compiled every way
// tests/debuginfo/make.sh does: GCC and clang, DWARF 4 and 5, x86-64,
// AArch64 and RISC-V, linked and not, ELF and Mach-O, whole, stripped with
// the rest in a file apart, and split into .dwo files.
#include <algorithm>
#include <cstdio>
#include <map>
#include <string>

#include "addrsrc.hpp"
#include "binbreak.hpp"
#include "binfile.hpp"
#include "bininspect.hpp"
#include "debuginfo.hpp"
#include "dwarfwords.hpp"
#include "fsio.hpp"
#include "rustname.hpp"

using namespace blit;

namespace {

int failed = 0;
std::string dir;

void check(const std::string& what, bool ok, const std::string& got = {}) {
    if (ok) return;
    std::printf("FAIL: %s\n%s\n", what.c_str(), got.c_str());
    ++failed;
}
void same(const std::string& what, const std::string& got, const std::string& want) { check(what, got == want, "got:  " + got + "\nwant: " + want); }

std::string bytes_of(const std::string& name) {
    std::string b, why;
    check("read " + name, fs_read_whole(dir + "/" + name, &b, &why, u64{64} << 20, {}), why);
    return b;
}
std::shared_ptr<const BinFile> file(const std::string& name, std::string bytes) {
    std::string why;
    BinInput in;
    in.path = dir + "/" + name, in.bytes = std::make_shared<const std::string>(std::move(bytes));
    return bin_read(std::move(in), &why);
}

struct Read {
    std::shared_ptr<const BinFile> f;
    std::shared_ptr<const DebugInfo> d;
    std::string from, why;
    explicit Read(const std::string& name) : f(file(name, bytes_of(name))) {
        if (f) d = bin_debug_info(dir + "/" + name, f, &from, &why, {});
    }
};

const DebugType* type(const DebugInfo& d, const std::string& name) {
    for (const DebugType& t : d.types())
        if (t.name == name && !t.declared) return &t;
    return nullptr;
}
const DebugVariable* variable(const DebugInfo& d, const std::string& name) {
    for (const DebugVariable& v : d.variables())
        if (v.name == name) return &v;
    return nullptr;
}
const DebugFunction* function(const DebugInfo& d, const std::string& name) {
    for (const DebugFunction& x : d.functions())
        if (x.name == name) return &x;
    return nullptr;
}

// A type's members, one after another: "12 color:shop::Color 1".
std::string members(const DebugInfo& d, const std::string& name) {
    const DebugType* const t = type(d, name);
    if (!t) return "no " + name;
    std::string out = std::string(debug_kind(t->kind)) + " " + std::to_string(t->size) + ":";
    static constexpr const char* kKinds[] = {"", "base ", "static ", "", "hole"};
    for (const DebugMember& m : d.members(*t)) {
        out += " | ";
        if (m.kind == DebugMember::kEnumerator) {
            out += m.name + "=" + std::to_string(m.at);
            continue;
        }
        if (m.kind != DebugMember::kStatic) out += std::to_string(m.at) + (m.bits ? "." + std::to_string(m.bit) + "+" + std::to_string(m.bits) : "") + " ";
        out += kKinds[m.kind];
        if (m.kind == DebugMember::kHole) {
            if (!m.bits) out += " " + std::to_string(m.size);
            continue;
        }
        out += (m.name.starts_with("_vptr") ? "_vptr" : m.name) + (m.name.empty() ? "" : ":") + (m.name.starts_with("_vptr") ? "" : m.type);
    }
    return out;
}

// All that the program says of itself, whoever compiled it.
void the_program(const std::string& name, u32 pointer, u16 version, bool whole = true) {
    Read r(name);
    check(name + ": read", r.d != nullptr, r.why);
    if (!r.d) return;
    const DebugInfo& d = *r.d;
    const std::string n = name + ": ";
    same(n + "its version", std::to_string(d.units()[0].version), std::to_string(version));
    check(n + "its language", d.units()[0].language.starts_with("C++"), d.units()[0].language);
    std::string files;
    for (u32 i = 0; i < d.units().size(); ++i)
        if (d.units()[i].owner == i) files += (files.empty() ? "" : " ") + d.units()[i].name;
    same(n + "its files", files, whole ? "shapes.cpp scale.cpp" : "shapes.cpp");

    // Types: a base's room used by what is after it, bit fields, holes.
    const bool wide = pointer == 8;
    same(n + "Base", members(d, "shop::Base"), wide ? "struct 16: | 0 _vptr: | 8 id:int | 12 hole 4" : "struct 8: | 0 _vptr: | 4 id:int");
    same(n + "Box", members(d, "shop::Box"), (wide ? "struct 32: | 0 base shop::Base | 12 color:shop::Color | 13 hole 3" : "struct 32: | 0 base shop::Base | 8 color:shop::Color | 9 hole 7") + std::string(" | 16 width:u64 | 24.0+1 ready:u32 | 24.1+3 mode:u32 | 24.4+60 hole | static made:int"));
    same(n + "Color", members(d, "shop::Color"), "enum 1: | kRed=0 | kGreen=5 | kBlue=6");
    same(n + "Word", members(d, "shop::Word"), "union 4: | 0 whole:u32 | 0 bytes:u8[4]");
    same(n + "Point, C's way to name one", members(d, "shop::Point").substr(0, 11), "struct 4: |");
    same(n + "Ring<int, 4>", members(d, "shop::Ring<int, 4>"), "struct 20: | 0 items:int[4] | 16 head:u32");
    const DebugType* const box = type(d, "shop::Box");
    check(n + "where Box is", box && d.path(box->unit, box->file).ends_with("shapes.hpp") && box->line == 18);

    // Variables: where, how big, of what type.
    const auto var = [&](const char* what, const char* of, u64 size) {
        const DebugVariable* const v = variable(d, what);
        check(n + what, v != nullptr);
        if (!v) return;
        same(n + what + "'s type", d.type_of(v->entry), of);
        same(n + what + "'s size", std::to_string(d.size_of(v->entry)), std::to_string(size));
        // (As the symbol table has it.)
        const u32 in = d.section_of(v->addr, nullptr);
        check(n + what + "'s place", in != ~0u && (r.f->symbols.empty() || std::ranges::any_of(r.f->symbols, [&](const BinSymbol& s) { return s.section == in && d.address_in(in, s.addr) == v->addr; })), d.place(v->addr));
        check(n + what + "'s file", d.units()[d.units()[v->unit].owner].name == (std::string(what) == "table" ? "scale.cpp" : "shapes.cpp"));
    };
    var("shop::small", "shop::Ring<int, 4>", 20);
    var("shop::word", "shop::Word", 4);
    var("shop::Box::made", "int", 4);
    var("names", "const char *const [2]", 2 * pointer);
    var("step", "volatile Step", pointer);
    var("run::calls", "int", 4);
    if (whole) var("table", "int[64]", 256);

    // Functions, and what is in one.
    const DebugFunction* const run = function(d, "run");
    check(n + "run", run && run->line == 28 && run->size > 100);
    check(n + "a member's code, by its class", function(d, "shop::Box::area() const") != nullptr);
    check(n + "a template's", function(d, "shop::Ring<int, 4>::push(int)") != nullptr);
    if (whole) {
        const DebugFunction* const scale = function(d, "scale(int, shop::Point const&)");
        check(n + "scale", scale && scale->line == 6 && d.units()[d.units()[scale->unit].owner].name == "scale.cpp");
        std::string held;
        for (const DebugLocal& l : scale ? d.locals(*scale) : std::vector<DebugLocal>{}) held += l.name + ":" + l.type + (l.places.empty() ? " none" : "") + " ";
        same(n + "what scale has, each somewhere", held, "by:int at:const shop::Point & wide:const int ");
        size_t both = 0;
        for (const DebugFunction& x : d.functions()) both += x.name == "int shop::larger<int>(int, int)";
        check(n + "one that both files have, once", both == 1, std::to_string(both));
    }
    if (run) {
        const std::vector<DebugLocal> all = d.locals(*run);
        const auto of = [&](const char* what) { return std::ranges::find(all, what, &DebugLocal::name); };
        check(n + "count, first in a register", of("count") != all.end() && of("count")->kind == DebugLocal::kParameter && !of("count")->places.empty() && !of("count")->places[0].where.starts_with("["));
        const DebugVariable* const calls = variable(d, "run::calls");
        check(n + "a static one's address", of("calls") != all.end() && calls && of("calls")->places.size() == 1 && of("calls")->places[0].where == d.where(*calls), of("calls") == all.end() || of("calls")->places.empty() ? "" : of("calls")->places[0].where);
        check(n + "next, in the loop's own block", of("next") != all.end() && of("next")->depth == of("i")->depth && of("next")->type == "const int");
        check(n + "i starts as 0", of("i") != all.end() && !of("i")->places.empty() && of("i")->places[0].where == "the value 0");
        check(n + "at, on the stack", of("at") != all.end() && of("at")->places.size() == 1 && of("at")->places[0].where.starts_with("["));
        for (const DebugLocal& l : all)
            for (const DebugLocal::Place& p : l.places) check(n + "in its function's code", p.always || (p.lo >= run->addr && p.hi <= run->addr + run->size && p.lo < p.hi), l.name);
    }

    // The line table: rows in order, a function's first at its line.
    const std::vector<DebugLine> lines = d.lines(0);
    check(n + "lines", lines.size() > 30);
    if (run) check(n + "run's first line", std::ranges::any_of(lines, [&](const DebugLine& l) { return l.row.addr == run->addr && l.row.line == 28 && d.path(0, l.row.file) == "shapes.cpp"; }));

    // Every byte of every section is somebody's, or said to be nobody's.
    u64 total = 0, given = 0;
    for (const DebugSection& s : d.sections()) {
        u64 at = 0;
        for (const DebugSpan& x : s.spans) {
            check(n + s.name + " in order", x.at == at && x.size);
            at += x.size;
        }
        check(n + s.name + " whole", at == s.size, std::to_string(at) + " of " + std::to_string(s.size));
        total += s.size;
    }
    for (const DebugUnit& u : d.units()) given += u.total();
    for (size_t i = 0; i < kDebugParts; ++i) given += d.shared()[i] + d.nobody()[i];
    check(n + "the files' parts add up to it", total == d.total() && given == total, std::to_string(given) + " of " + std::to_string(total));
    check(n + "nearly all of it somebody's", d.nobody()[static_cast<size_t>(DebugPart::kEntries)] == 0 && d.nobody()[static_cast<size_t>(DebugPart::kLines)] == 0);
}

// Each way to add a file up comes to its size, and to what it takes in memory.
void totals(const std::string& name, bool info) {
    const Read r(name);
    if (!r.f) return check(name + ": opened", false);
    check(name + ": has debug information", !info || r.d);
    const BinSpans spans = bin_spans(*r.f, r.d.get(), {});
    for (const BinBy by : {BinBy::kSection, BinBy::kSource, BinBy::kSymbol, BinBy::kTemplate}) {
        const BinTotals t = bin_totals(*r.f, spans, by);
        const std::string n = name + " by " + std::to_string(static_cast<int>(by));
        check(n + ": the file's size", t.file->nodes[0].size == r.f->bytes->size(), std::to_string(t.file->nodes[0].size) + " of " + std::to_string(r.f->bytes->size()));
        check(n + ": what it takes in memory", t.memory->nodes[0].size == r.f->loaded(), std::to_string(t.memory->nodes[0].size) + " of " + std::to_string(r.f->loaded()));
        check(n + ": the same nodes in both", t.file->nodes.size() == t.memory->nodes.size() && t.symbol.size() == t.file->nodes.size());
        for (const SizeTree* tree : {t.file.get(), t.memory.get()})
            for (const SizeNode& x : tree->nodes) {
                u64 in = 0;
                for (const u32 k : x.kids) in += tree->nodes[k].size;
                check(n + ": " + x.name + " holds what is in it", in <= x.size && (&x != &tree->nodes[0] || in == x.size));
            }
        if (by == BinBy::kSection)
            for (const BinSection& s : r.f->sections) {
                u64 size = 0, stored = 0;
                for (const BinSection& other : r.f->sections)
                    if (other.name == s.name) size += other.loaded ? other.size : 0, stored += other.use == BinSection::kZeroed || (other.loaded && other.bytes.empty()) ? 0 : other.size;
                for (const u32 k : t.file->nodes[0].kids)
                    if (t.file->nodes[k].name == s.name) check(n + ": " + s.name, t.memory->nodes[k].size == size && t.file->nodes[k].size == stored, std::to_string(t.file->nodes[k].size) + " of " + std::to_string(stored));
            }
    }
}

u64 size_at(const SizeTree& t, const std::string& name) {
    for (const u32 k : t.nodes[0].kids)
        if (t.nodes[k].name == name) return t.nodes[k].size;
    return 0;
}

void broken_down() {
    const Read r("gcc5.elf");
    const BinSpans spans = bin_spans(*r.f, r.d.get(), {});
    const BinTotals by_source = bin_totals(*r.f, spans, BinBy::kSource), by_template = bin_totals(*r.f, spans, BinBy::kTemplate), by_symbol = bin_totals(*r.f, spans, BinBy::kSymbol);
    // (What a file adds: its code and variables, and its debug information.)
    // The copy of shop::larger that it had too, the linker left out.
    const DebugUnit& scale = r.d->units()[1];
    const u64 own = function(*r.d, "scale(int, shop::Point const&)")->size + 256;
    check("scale.cpp in the file", size_at(*by_source.file, "scale.cpp") == scale.total() + own, std::to_string(size_at(*by_source.file, "scale.cpp")));
    check("scale.cpp in memory", size_at(*by_source.memory, "scale.cpp") == own, std::to_string(size_at(*by_source.memory, "scale.cpp")));
    u64 rings = 0;
    for (const DebugFunction& f : r.d->functions())
        if (f.name.starts_with("shop::Ring<")) rings += f.size;
    check("all the Rings", rings && size_at(*by_template.file, "shop::Ring<\xE2\x80\xA6>") == rings, std::to_string(rings));
    check("a function template", size_at(*by_template.file, "shop::larger<\xE2\x80\xA6>") == function(*r.d, "int shop::larger<int>(int, int)")->size);
    for (size_t i = 0; i < by_symbol.symbol.size(); ++i)
        if (by_symbol.symbol[i] != ~0u) check("a symbol's node", by_symbol.file->nodes[i].name == r.f->name_of(by_symbol.symbol[i]));
    // By another build's: what is new, gone, and grown.
    const Read old("gcc4.elf");
    BinTotals now = bin_totals(*r.f, spans, BinBy::kSection);
    const BinTotals was = bin_totals(*old.f, bin_spans(*old.f, old.d.get(), {}), BinBy::kSection);
    size_compare(now.file.get(), *was.file), size_compare(now.memory.get(), *was.memory);
    check("compared: the nodes still go together", now.file->nodes.size() == now.memory->nodes.size());
    check("compared: the whole", now.file->nodes[0].before == static_cast<i64>(old.f->bytes->size()));
    bool gone = false;
    for (size_t i = 0; i < now.file->nodes.size(); ++i) {
        check("compared: the same names", now.file->nodes[i].name == now.memory->nodes[i].name);
        gone = gone || (now.file->nodes[i].name == ".debug_types" && now.file->nodes[i].size == 0 && now.file->nodes[i].before > 0);
    }
    check("compared: a section gone", gone);
    // The objects a linker's map names, where nothing else says.
    const Read bare("apart.elf.debug");
    std::vector<std::string> objects(bare.f->symbols.size(), "lib.a(member.o)");
    const BinTotals mapped = bin_totals(*bare.f, bin_spans(*bare.f, nullptr, objects), BinBy::kSource);
    check("by the map's objects", size_at(*mapped.memory, "lib.a(member.o)") > 500);
}

void templates() {
    const auto one = [](const char* shown, const char* of, const char* name) {
        std::string o, n;
        const bool is = bin_template(shown, &o, &n);
        same(std::string("template: ") + shown, is ? o + " / " + n : "", *of ? std::string(of) + " / " + name : "");
    };
#define X "<\xE2\x80\xA6>"
    one("std::vector<int, std::allocator<int> >::push_back(int&&)", "std::vector" X, "std::vector" X "::push_back");
    one("void std::sort<int*, std::less<int> >(int*, int*, std::less<int>)", "std::sort" X, "std::sort" X);
    one("std::map<int, a::B<c>>::Node::~Node()", "std::map" X, "std::map" X "::Node::~Node");
    one("vtable for std::function<int (int)>", "std::function" X, "vtable for std::function" X);
    one("bool operator< <int>(A<int> const&, A<int> const&)", "operator<" X, "operator<" X);
    one("A<int>::operator<<(int)", "A" X, "A" X "::operator<<");
    one("A<int>::operator->() const", "A" X, "A" X "::operator->");
    one("A<(1 > 0)>::f()", "A" X, "A" X "::f");
    one("std::enable_if<true, int>::type f<int>(int)", "f" X, "f" X);
    one("operator<(A const&, A const&)", "", "");
    one("A::operator<<(std::vector<int> const&)", "", "");
    one("f(std::vector<int>)", "", "");
    one("main", "", "");
    one("", "", "");
    one("core::ptr::drop_in_place::<alloc::string::String>", "core::ptr::drop_in_place::" X, "core::ptr::drop_in_place::" X);
    one("<alloc::vec::Vec<u8> as core::ops::Drop>::drop", "alloc::vec::Vec" X, "<alloc::vec::Vec" X " as core::ops::Drop>::drop");
    one("<a::B as core::convert::From<a::C>>::from", "<a::B as core::convert::From" X ">::from", "<a::B as core::convert::From" X ">::from");
    one("<a::B as core::fmt::Debug>::fmt", "", "");
#undef X
}

void rust_names() {
    const auto one = [](const char* name, const char* want) { same(std::string("rust: ") + name, rust_demangled(name), want); };
    one("_RNvCskwGfYPst2Cb_3foo16example_function", "foo::example_function");
    one("_RNvMs_NtCs1234_7mycrate3barNtB4_3Foo3new", "<mycrate::bar::Foo>::new");
    one("_RINvNtCs1234_4core3ptr13drop_in_placeNtNtCs9_5alloc6string6StringECsa_5hello", "core::ptr::drop_in_place::<alloc::string::String>");
    one("_RNvXCs1_1aINtCs2_1b3VechENtNtCs3_4core3ops4Drop4drop", "<b::Vec<u8> as core::ops::Drop>::drop");
    one("_RNCNvCs1_1a4main0", "a::main::{closure#0}");
    one("_RNCNvCs1_1a4mains_0", "a::main::{closure#1}");
    one("_RINvCs1_1a1fKj10_KpKb1_ReTmlEAhj4_E", "a::f::<16, _, true, &str, (u32, i32), [u8; 4]>");
    one("_RINvCs1_1a1fFUKCPhEuFG_RL0_eEB4_E", "");  // (goes back to where no type is)
    one("_RINvCs1_1a1fFUKCPhEuFG_RL0_eEbE", "a::f::<unsafe extern \"C\" fn(*const u8), for<'a> fn(&'a str) -> bool>");
    one("_RINvCs1_1a1fDNtCs2_1b1TEL_E", "a::f::<dyn b::T>");
    one("_RINvCs1_1a1fDINtCs2_1b4ItemlEp4ItemmEL_E", "a::f::<dyn b::Item<i32, Item = u32>>");
    one("_RNqCs4fqI2P2rA04_11utf8_identsu30____7hkackfecea1cbdathfdh9hlq6y", "utf8_idents::\xE1\x83\xA1\xE1\x83\x90\xE1\x83\xAD\xE1\x83\x9B\xE1\x83\x94\xE1\x83\x9A\xE1\x83\x90\xE1\x83\x93_\xE1\x83\x92\xE1\x83\x94\xE1\x83\x9B\xE1\x83\xA0\xE1\x83\x98\xE1\x83\x94\xE1\x83\x9A\xE1\x83\x98_\xE1\x83\xA1\xE1\x83\x90\xE1\x83\x93\xE1\x83\x98\xE1\x83\x9A\xE1\x83\x98");
    one("_RNvCs1_1a1f.llvm.123", "a::f");
    one("_Return", "");
    one("_R", "");
    one("_RNvCs1_1a", "");
    one("_ZN3fooE", "");
    // One that goes back to itself, and one far too deep.
    one("_RNvB_1f", "");
    std::string deep = "_RINvC1a1f";
    for (int i = 0; i < 5000; ++i) deep += 'S';
    same("rust: too deep", rust_demangled(deep + "hE"), "");
    std::string wide = "_RINvC1a1f";  // (each part twice the one before: too long)
    wide += "TyyE";
    for (int i = 0, at = 8; i < 40; ++i) {
        const char digit = static_cast<char>(at - 1 < 10 ? '0' + (at - 1) : at - 1 < 36 ? 'a' + (at - 11) : 'A' + (at - 37));
        if (at - 1 >= 62) break;
        const std::string back = std::string("B") + digit + "_";
        at = static_cast<int>(wide.size()) - 2;
        wide += "T" + back + back + "E";
    }
    check("rust: one that doubles ends", rust_demangled(wide + "E").size() <= 65536);
    same("a Rust name among the others", demangled("_RNvC1a1f"), "a::f");
    same("a C++ one still", demangled("_ZN1a1fEv"), "a::f()");
}

void registers() {
    same("x86-64's", dwarf_register(62, 0) + " " + dwarf_register(62, 7) + " " + dwarf_register(62, 17), "rax rsp xmm0");
    same("Arm's", dwarf_register(40, 0) + " " + dwarf_register(40, 13), "r0 sp");
    same("AArch64's", dwarf_register(183, 0) + " " + dwarf_register(183, 31), "x0 sp");
    same("RISC-V's", dwarf_register(243, 2) + " " + dwarf_register(243, 10), "sp a0");
    same("one not known", dwarf_register(0, 3), "register 3");
    dwarf::Reader r;
    dwarf::Head h;
    h.addr_size = 4, h.version = 5;
    const auto where = [&](std::string_view expr) { return dwarf_where(r, h, expr, 40); };
    same("nowhere", where(""), "optimized out");
    same("a register", where("\x50"), "r0");
    same("on the stack", where("\x91\x78"), "[frame \xE2\x88\x92 8]");
    same("at an address", where(std::string_view("\x03\x10\x00\x00\x20", 5)), "0x20000010");
    same("at an address and some", where(std::string_view("\x03\x10\x00\x00\x20\x23\x04", 7)), "0x20000014");
    same("through a register", where("\x7d\x08"), "[sp + 8]");
    same("a value", where("\x08\x2a\x9f"), "the value 42");
    same("a value worked out", where("\x34\x35\x21\x9f"), "the value 5");
    same("in two parts", where("\x50\x93\x04\x51\x93\x04"), "r0 (4 bytes), r1 (4 bytes)");
    same("as it was", where("\xa3\x01\x50\x9f"), "the value r0 as the function began");
    check("one not put in words: its operations", where("\x50\x51\x52").find("reg") != std::string::npos || !where("\x50\x51\x52").empty(), where("\x50\x51\x52"));
}

// Files cut short and with bytes changed: read or refused, and what is read
// still adds up. (Under a sanitizer, that nothing outside them is.)
void damaged() {
    for (const char* name : {"gcc5.elf", "gcc4.elf", "clang5.elf", "clang4.elf", "riscv.o", "mac.macho.dwarf", "split4-shapes.dwo"}) {
        const std::string whole = bytes_of(name);
        u32 seed = 12345;
        const auto next = [&] { return seed = seed * 1664525u + 1013904223u, seed >> 8; };
        for (int round = 0; round < 60; ++round) {
            std::string b = whole;
            if (round % 6 == 0) b.resize(b.size() * (next() % 90 + 10) / 100);
            else
                for (int i = 0; i < 1 << round % 6; ++i) b[64 + next() % (b.size() - 64)] = static_cast<char>(next());
            const u64 size = b.size();
            const std::shared_ptr<const BinFile> f = file(name, std::move(b));
            if (!f) continue;
            std::string why;
            const std::shared_ptr<const DebugInfo> d = DebugInfo::read(f, {}, &why);
            check(std::string(name) + " damaged: why", d || !why.empty());
            if (d) {
                for (size_t i = 0; i < d->types().size() && i < 40; ++i) d->members(d->types()[i]);
                for (const DebugFunction& x : d->functions()) d->locals(x), d->frame(x);
                for (const DebugVariable& v : d->variables()) d->type_of(v.entry), d->size_of(v.entry);
                for (u32 i = 0; i < d->units().size() && i < 8; ++i) d->lines(i), d->path(i, 1);
            }
            if (!bin_breaks(*f)) continue;
            const BinTotals t = bin_totals(*f, bin_spans(*f, d.get(), {}), BinBy::kSource);
            check(std::string(name) + " damaged: adds up", t.file->nodes[0].size == size, std::to_string(t.file->nodes[0].size) + " of " + std::to_string(size));
        }
    }
}

void apart() {
    const Read r("apart.elf");
    check("a stripped program's, beside it", r.d && r.from == dir + "/apart.elf.debug", r.from);
    // (A Mac's, where it would be; one of another build is not taken.)
    const std::vector<std::string> all = debug_files_of("/x/prog", *file("mac.macho", bytes_of("mac.macho")));
    check("where a Mac's would be", !all.empty() && all[0] == "/x/prog.dSYM/Contents/Resources/DWARF/prog", all.empty() ? "" : all[0]);
    const std::shared_ptr<const BinFile> mac = file("mac.macho", bytes_of("mac.macho")), dsym = file("mac.macho.dwarf", bytes_of("mac.macho.dwarf"));
    check("the same uuid", !mac->id.empty() && mac->id == dsym->id && mac->id != r.f->id);
    const Read none("mac.macho");
    check("none there: said", !none.d && none.why.find("no debug information") != std::string::npos, none.why);
    // One whose .dwo files are not found has what it has itself.
    std::string why;
    const std::shared_ptr<const DebugInfo> d = DebugInfo::read(file("split5.elf", bytes_of("split5.elf")), {}, &why);
    check("without its .dwo files", d && d->units().size() == 2 && d->units()[0].split == "split5-shapes.dwo" && d->types().empty() && d->lines(0).size() > 30);
    const Read with("split5.elf");
    check("with them", with.d && !with.d->units()[0].missing && with.d->total() == d->total());
    const Read dwo("split5-shapes.dwo"), old("split4-shapes.dwo");
    check("a .dwo by itself", dwo.d && type(*dwo.d, "shop::Box") && dwo.d->units()[0].total() == dwo.d->total());
    check("a .dwo from before DWARF 5", old.d && type(*old.d, "shop::Box") && old.d->units()[0].name == "shapes.cpp" && old.d->units()[0].total() == old.d->total());
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return std::printf("usage: debuginfo_test tests/debuginfo\n"), 2;
    dir = argv[1];
    the_program("gcc5.elf", 8, 5);
    the_program("gcc4.elf", 8, 4);
    the_program("clang5.elf", 8, 5);
    the_program("clang4.elf", 8, 4);
    the_program("apart.elf", 8, 5);
    the_program("mac.macho.dwarf", 8, 5);
    the_program("split5.elf", 8, 5);
    the_program("split4.elf", 8, 4);
    the_program("gcc5.o", 8, 5, false);
    the_program("riscv.o", 4, 5, false);
    for (const char* n : {"gcc5.elf", "gcc4.elf", "clang5.elf", "clang4.elf", "apart.elf", "apart.elf.debug", "gcc5.o", "riscv.o", "mac.macho.dwarf", "split4.elf", "split5.elf", "split4-shapes.dwo", "split5-shapes.dwo"}) totals(n, true);
    totals("mac.macho", false);
    for (const char* n : {"prog-x64.elf", "prog-rv32.elf"}) totals(std::string("../binaries/") + n, true);
    for (const char* n : {"libhelp.so", "libprog.a", "cxx-x64.o", "prog-arm64.macho", "prog-x64.macho", "help-universal.o", "help-armv7m.macho.o"}) totals(std::string("../binaries/") + n, false);
    for (const char* n : {"motor-m0.elf", "motor-m0-be-dwarf4-zlib.elf"}) totals(std::string("../elf/") + n, true);
    broken_down();
    templates();
    rust_names();
    registers();
    apart();
    damaged();
    std::printf(failed ? "%d failed\n" : "ok\n", failed);
    return failed ? 1 : 0;
}
