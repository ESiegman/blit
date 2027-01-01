// The symbols that changed between two builds (src/editor/bindiff.hpp), and
// those whose bytes differ only in addresses that moved (binmoved.hpp): a
// program built twice for seven processors (tests/bindiff), an archive made
// of its objects, and small ELFs made here for what a loader writes.
#include <algorithm>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "bindiff.hpp"
#include "elfdiff.hpp"
#include "fsio.hpp"
#include "hexdiff.hpp"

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
    check("read " + name, fs_read_whole(dir + "/bindiff/" + name, &b, &why, u64{64} << 20, {}), why);
    return b;
}

std::shared_ptr<const BinFile> program(const std::string& bytes, const std::string& name) {
    auto f = bin_program(bytes);
    check(name + " is a program", f != nullptr);
    return f ? f : std::make_shared<const BinFile>();
}

// The symbols that changed, by how, in the order of their names.
std::string symbols(const BinDiff& d, BinChange::How how) {
    std::vector<std::string> names;
    for (const BinChange& c : d.changes)
        if (c.of == BinChange::kSymbol && c.how == how && c.kind != BinSymbol::kLabel) names.push_back(c.shown);
    std::ranges::sort(names);
    std::string out;
    for (const std::string& n : names) out += (out.empty() ? "" : " ") + n;
    return out;
}

const std::string kOther = "other_call other_field other_number other_steps other_string";

void built_twice(const std::string& name, const std::string& was, const std::string& now, bool mac) {
    const auto a = program(was, name), b = program(now, name);
    const BinDiff d = bin_diff(*a, *b);
    same(name + ": edited, the same size", symbols(d, BinChange::kBytes), kOther);
    same(name + ": new", symbols(d, BinChange::kNew), mac ? "fresh fresh_count fresh_import fresh_imports fresh_table" : "fresh fresh_count fresh_table");
    same(name + ": grown", symbols(d, BinChange::kSize), "start");
    same(name + ": gone", symbols(d, BinChange::kGone), "");
    // (And the other way round.)
    same(name + ": back", symbols(bin_diff(*b, *a), BinChange::kBytes), kOther);
    check(name + ": the same as itself", bin_diff(*a, *a).changes.empty());
}

// An `ar` archive of files, as GNU's writes one.
std::string archive(const std::vector<std::pair<std::string, std::string>>& files) {
    std::string out = "!<arch>\n";
    for (const auto& [name, bytes] : files) {
        const auto cell = [&](std::string text, size_t width) { text.resize(width, ' '), out += text; };
        cell(name + "/", 16), cell("0", 12), cell("0", 6), cell("0", 6), cell("644", 8), cell(std::to_string(bytes.size()), 10);
        out += "`\n" + bytes;
        if (bytes.size() & 1) out += '\n';
    }
    return out;
}

void real_programs() {
    for (const char* name : {"thumb", "thumb-wide", "arm", "rv32", "rv64", "xtensa", "avr"}) built_twice(std::string(name) + " ELF", bytes_of(std::string(name) + "-was.elf"), bytes_of(std::string(name) + "-now.elf"), false);
    for (const char* name : {"x86_64", "aarch64", "riscv64", "armv7", "i386"}) built_twice(std::string(name) + " ELF object", bytes_of(std::string(name) + "-was.o"), bytes_of(std::string(name) + "-now.o"), false);
    for (const char* name : {"mac-arm64", "mac-x86_64"}) {
        built_twice(std::string(name) + " Mach-O", bytes_of(std::string(name) + "-was.macho"), bytes_of(std::string(name) + "-now.macho"), true);
        built_twice(std::string(name) + " Mach-O object", bytes_of(std::string(name) + "-was.o"), bytes_of(std::string(name) + "-now.o"), true);
    }
}

void archives() {
    const std::string x = bytes_of("x86_64-was.o"), y = bytes_of("x86_64-now.o"), m = bytes_of("mac-arm64-was.o"), n = bytes_of("mac-arm64-now.o");
    built_twice("an ELF archive", archive({{"moved.o", x}}), archive({{"moved.o", y}}), false);
    built_twice("a Mach-O archive", archive({{"moved.o", m}}), archive({{"moved.o", n}}), true);
    // One function in two members, as an inline one is: its copies are set against each other's, whatever the members' order.
    const auto d = bin_diff(*program(archive({{"a.o", x}, {"b.o", y}}), "two"), *program(archive({{"b.o", y}, {"a.o", x}}), "two"));
    same("members in another order", symbols(d, BinChange::kBytes), "");
}

// ---------------------------------------------------------------- ELFs made here

void put(std::string* b, u64 v, int n) {
    for (int i = 0; i < n; ++i) b->push_back(static_cast<char>((v >> (8 * i)) & 0xff));
}
void put_at(std::string* b, size_t at, u64 v, int n) {
    for (int i = 0; i < n; ++i) (*b)[at + static_cast<size_t>(i)] = static_cast<char>((v >> (8 * i)) & 0xff);
}

struct Sec {
    std::string name;
    u64 addr;
    std::string bytes;
    u64 flags = 2;
    u32 type = 1, link = 0;
};
struct Sym {
    std::string name;
    u64 value, size;
    u8 type = 2;
    u16 section = 1;
};

// An x86-64 library, at any address: its sections, those of its loader (the
// imports `needs`, the relocations `written`), and its symbols.
struct Written {
    u64 at;
    u32 import;  // (from 1; 0: an address in it)
    u64 to = 0;
};
std::string library(std::vector<Sec> secs, const std::vector<Sym>& syms, const std::vector<std::string>& needs, const std::vector<Written>& written) {
    const auto entry = [](std::string* table, std::string* names, const std::string& name, u8 info, u16 section, u64 value, u64 size) {
        put(table, names->size(), 4), put(table, info, 1), put(table, 0, 1), put(table, section, 2), put(table, value, 8), put(table, size, 8);
        *names += name + '\0';
    };
    std::string dynsym(24, '\0'), dynstr(1, '\0'), symtab(24, '\0'), strtab(1, '\0'), rela;
    for (const std::string& n : needs) entry(&dynsym, &dynstr, n, 0x12, 0, 0, 0);
    for (const Sym& y : syms) entry(&symtab, &strtab, y.name, static_cast<u8>(0x10 | y.type), y.section, y.value, y.size);
    for (const Written& w : written) put(&rela, w.at, 8), put(&rela, u64{w.import} << 32 | (w.import ? 6 : 8), 8), put(&rela, w.to, 8);
    const u32 n = static_cast<u32>(secs.size());
    secs.push_back({".dynsym", 0x100, dynsym, 2, 11, n + 2});
    secs.push_back({".dynstr", 0x200, dynstr, 2, 3});
    secs.push_back({".rela.dyn", 0x300, rela, 2, 4, n + 1});
    secs.push_back({".symtab", 0, symtab, 0, 2, n + 5});
    secs.push_back({".strtab", 0, strtab, 0, 3});
    std::string names(1, '\0'), b(64, '\0'), table(64, '\0');
    secs.push_back({".shstrtab", 0, {}, 0, 3});
    for (const Sec& s : secs) names += s.name + '\0';
    secs.back().bytes = names;
    size_t name = 1;
    for (const Sec& s : secs) {
        put(&table, name, 4), put(&table, s.type, 4), put(&table, s.flags, 8), put(&table, s.addr, 8), put(&table, b.size(), 8), put(&table, s.bytes.size(), 8);
        put(&table, s.link, 4), put(&table, 1, 4), put(&table, 1, 8), put(&table, s.type == 2 || s.type == 4 || s.type == 11 ? 24 : 0, 8);
        name += s.name.size() + 1;
        b += s.bytes;
    }
    b.replace(0, 7, std::string("\x7f" "ELF\2\1\1", 7));
    put_at(&b, 16, 3, 2), put_at(&b, 18, 62, 2), put_at(&b, 20, 1, 4), put_at(&b, 40, b.size(), 8);
    put_at(&b, 52, 64, 2), put_at(&b, 58, 64, 2), put_at(&b, 60, secs.size() + 1, 2), put_at(&b, 62, secs.size(), 2);
    return b + table;
}

// Instructions of four bytes that say how far `to` is, at `at` of a section at `base`.
void far(std::string* code, u64 base, const std::string& op, u64 to, const std::string& after = {}) {
    *code += op;
    put(code, to - (base + code->size() + 4 + after.size()), 4);
    *code += after;
}

struct Program {
    u64 moved = 0;                           // (how much further its code is; each section after it more)
    std::vector<std::string> needs{"puts", "write"};
    std::string text = "only moved";
    std::string called = "puts";
    u8 number = 5;
    u64 table_to = 0;                        // (what a table's second entry leads into)
};
std::string library(const Program& p) {
    const u64 text = 0x1000, plt = 0x2000 + 2 * p.moved, rodata = 0x3000 + 3 * p.moved, got = 0x5000 + 4 * p.moved, data = 0x6000 + 5 * p.moved;
    const auto import = [&](const std::string& n) { return static_cast<u64>(std::ranges::find(p.needs, n) - p.needs.begin()); };
    std::string code(static_cast<size_t>(p.moved), '\x90');
    std::vector<Sym> syms;
    const auto function = [&](const std::string& name, const std::function<void()>& make) {
        const u64 from = code.size();
        make();
        syms.push_back({name, text + from, code.size() - from});
        while (code.size() % 16) code += '\xcc';
    };
    if (p.moved) syms.push_back({"fresh", text, p.moved});
    function("leaf", [&] { code += "\x8d\x04\x7f\xc3"; });
    const u64 leaf = syms.back().value;
    function("calls_import", [&] { far(&code, text, "\xe8", plt + 16 * import(p.called)), code += '\xc3'; });
    function("through_table", [&] { far(&code, text, "\xff\x15", got + 8 * import("write")), code += '\xc3'; });
    function("says", [&] { far(&code, text, "\x48\x8d\x3d", rodata + 8), code += '\xc3'; });
    function("stores", [&] { far(&code, text, "\xc7\x05", data + 32, std::string(1, static_cast<char>(p.number)) + std::string(3, '\0')), code += '\xc3'; });
    function("looks", [&] { far(&code, text, "\x48\x8d\x15", rodata + 32), code += "\x48\x63\x04\xba\x48\x01\xd0\xff\xe0"; });
    const u64 looks = syms.back().value;
    std::string stubs, constant("\1\2\3\4\5\6\7\10", 8);
    for (size_t i = 0; i < p.needs.size(); ++i) far(&stubs, plt, "\xff\x25", got + 8 * i), stubs += std::string(10, '\xcc');
    constant += p.text + '\0';
    constant.resize(32, '\0');
    put(&constant, looks + 7 - (rodata + 32), 4), put(&constant, looks + 9 - (rodata + 32), 4);  // (a switch's: each case's distance from here)
    std::vector<Written> written;
    for (size_t i = 0; i < p.needs.size(); ++i) written.push_back({got + 8 * i, static_cast<u32>(i + 1)});
    written.push_back({data, 0, leaf}), written.push_back({data + 8, 0, leaf + p.table_to}), written.push_back({data + 16, static_cast<u32>(import("puts") + 1)});
    syms.push_back({"table", data, 24, 1, 5}), syms.push_back({"number", data + 32, 4, 1, 5});
    return library({{".text", text, code, 6}, {".plt", plt, stubs, 6}, {".rodata", rodata, constant}, {".got", got, std::string(8 * p.needs.size(), '\0'), 3}, {".data", data, std::string(40, '\0'), 3}}, syms, p.needs, written);
}

void loaders_words() {
    const auto changed = [](const Program& p, const Program& q) { return symbols(bin_diff(*program(library(p), "a library"), *program(library(q), "a library")), BinChange::kBytes); };
    const Program was;
    Program now;
    now.moved = 64;
    same("a library: all moved", changed(was, now), "");
    now.needs = {"abort", "puts", "write"};
    same("a library: an import before the others", changed(was, now), "");
    now.called = "write";
    same("a library: another import called", changed(was, now), "calls_import");
    now.called = "puts", now.text = "only mover";
    same("a library: another text", changed(was, now), "says");
    now.text = was.text, now.number = 6;
    same("a library: another number beside an address", changed(was, now), "stores");
    now.number = was.number, now.table_to = 2;
    same("a library: a table's entry that its loader writes", changed(was, now), "table");
    // (Nothing moved: an address that leads elsewhere.)
    Program still;
    still.called = "write";
    same("a library: nothing moved but what is called", changed(was, still), "calls_import");
}

void shown() {
    // What each view says of it: the terminal's report, the hex diff's table.
    const std::string a = bytes_of("thumb-was.elf"), b = bytes_of("thumb-now.elf");
    std::string out;
    check("the report: they differ", elf_diff(*program(a, "was"), *program(b, "now"), "was.elf", "now.elf", &out) == 1);
    check("the report: an edit of the same size", out.find("  ~ other_number                             FUNC            8  (same size, bytes differ)\n") != std::string::npos, out);
    check("the report: not one that moved", out.find("moved_") == std::string::npos, out);
    const auto table = [](const std::string& x, const std::string& y) { return hex_diff_lay(x, y, hex_diff(x, y), "was", "now").text; };
    for (const auto& [x, y] : {std::pair{a, b}, {bytes_of("mac-arm64-was.macho"), bytes_of("mac-arm64-now.macho")}, {archive({{"moved.o", bytes_of("aarch64-was.o")}}), archive({{"moved.o", bytes_of("aarch64-now.o")}})}}) {
        const std::string all = table(x, y), t = all.substr(0, all.find("\n@@ "));
        check("the table: its heading", t.find("\nSymbols that changed\n") != std::string::npos, t);
        check("the table: an edit of the same size", t.find("other_number ") != std::string::npos && t.find("  other bytes\n") != std::string::npos, t);
        check("the table: not one that moved", t.find("moved_") == std::string::npos, t);
    }
}

void edges() {
    // One stopped ends; damaged ones, and an object against a program, are no trouble.
    const std::string a = bytes_of("x86_64-was.o"), b = bytes_of("x86_64-now.o");
    std::stop_source stop;
    stop.request_stop();
    check("stopped: cut short", bin_diff(*program(a, "a"), *program(b, "b"), stop.get_token()).changes.size() <= bin_diff(*program(a, "a"), *program(b, "b")).changes.size());
    for (const char* name : {"x86_64-now.o", "thumb-now.elf", "rv32-now.elf", "xtensa-now.elf", "avr-now.elf", "mac-arm64-now.macho", "mac-arm64-now.o"}) {
        const std::string whole = bytes_of(name);
        const auto f = program(whole, name);
        u32 x = 7;
        for (int i = 0; i < 300; ++i) {
            std::string cut = whole;
            for (int k = 0; k < 12; ++k) x = x * 1664525 + 1013904223, cut[(x >> 8) % cut.size()] = static_cast<char>(x);
            if (i % 3 == 0) cut.resize((x >> 4) % cut.size());
            if (const auto g = bin_program(cut)) (void)bin_diff(*f, *g), (void)bin_diff(*g, *f);
        }
    }
    const BinDiff d = bin_diff(*program(a, "an object"), *program(bytes_of("thumb-now.elf"), "a program"));
    same("an object against a program: by size alone", symbols(d, BinChange::kBytes), "");
}

}  // namespace

int main(int argc, char** argv) {
    dir = argc > 1 ? argv[1] : "tests";
    same("a symbol's key", symbol_key("init", "") + ", " + symbol_key("init", "uart.c"), "init, init (uart.c)");
    real_programs();
    archives();
    loaders_words();
    shown();
    edges();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("bindiff: all passed\n");
    return failed ? 1 : 0;
}
