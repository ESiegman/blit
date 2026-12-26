// Programs, libraries, object files, archives, images and maps read into
// the binary inspector's one model (src/editor/binfile.hpp): real files of
// ELF and Mach-O for x86-64, Arm and RISC-V (tests/binaries, make.sh), and
// each of them cut short and damaged.
#include <cstdio>
#include <cstdlib>
#include <string>

#include "binfile.hpp"
#include "bininspect.hpp"
#include "fsio.hpp"
#include "fwimage.hpp"
#include "sizemap.hpp"

using namespace blit;

namespace {

int failed = 0;
std::string dir;

void check(const char* what, bool ok, const std::string& got = {}) {
    if (ok) return;
    std::printf("FAIL: %s\n%s\n", what, got.c_str());
    ++failed;
}

std::string bytes_of(const std::string& name) {
    std::string b, why;
    check(("read " + name).c_str(), fs_read_whole(dir + "/" + (name.find('/') == std::string::npos ? "binaries/" + name : name), &b, &why, u64{64} << 20, {}), why);
    return b;
}

std::shared_ptr<const BinFile> open(const std::string& name) {
    BinInput in;
    in.path = dir + "/" + (name.find('/') == std::string::npos ? "binaries/" + name : name);
    in.bytes = std::make_shared<const std::string>(bytes_of(name));
    in.disk = [](const std::string& path, std::string* b) { return fs_read(path, b, u64{64} << 20); };
    std::string why;
    auto f = bin_read(std::move(in), &why);
    check(("open " + name).c_str(), f != nullptr, why);
    return f ? f : std::make_shared<const BinFile>();
}

// What it was read as, to compare and to print.
std::string words(const BinFile& f) {
    std::string out = f.format + " | " + f.kind + " | " + f.machine;
    for (const std::string& s : f.facts) out += " | " + s;
    for (const auto& [k, v] : f.notes) out += "\n" + k + ": " + v;
    if (f.has_entry) out += "\nentry " + bin_hex(f.entry);
    for (const BinSegment& s : f.segments) out += "\nsegment " + s.name + " " + s.flags + " " + bin_hex(s.addr) + " " + std::to_string(s.size);
    for (const BinSection& s : f.sections)
        out += "\nsection " + bin_section_name(f, s) + " " + bin_use(s.use) + " " + s.type + " " + s.flags + " " + bin_hex(s.addr) + " " + std::to_string(s.size) + (s.bytes.empty() ? " no bytes" : "");
    for (size_t i = 0; i < f.symbols.size(); ++i) {
        const BinSymbol& s = f.symbols[i];
        out += "\nsymbol " + std::string(f.name_of(i)) + " " + (s.needed ? "needed" : bin_kind(s.kind)) + " " + bin_bind(s) + " " + bin_hex(s.addr) + " " + std::to_string(s.size) + " [" +
               (s.section < f.sections.size() ? f.sections[s.section].name : "") + "] from " + f.places[s.from] + " source " + f.places[s.source];
    }
    for (const BinLibrary& l : f.needs) out += "\nneeds " + l.name + " at " + l.path.substr(l.path.rfind('/') + 1) + " " + l.note;
    for (const std::string& s : f.search) out += "\nsearch " + s;
    for (const BinPart& p : f.parts) out += "\npart " + p.name + " " + p.what + " " + std::to_string(p.size) + (p.opens ? " opens" : "");
    return out + "\n";
}

void has(const char* file, const BinFile& f, std::initializer_list<const char*> lines) {
    const std::string all = words(f);
    for (const char* l : lines) check((std::string(file) + ": " + l).c_str(), all.find(l) != std::string::npos, all);
}

void elf_files() {
    const auto x64 = open("prog-x64.elf");
    has("prog-x64.elf", *x64,
        {"ELF | executable, at any address | x86-64", "started by: /lib64/ld-linux-x86-64.so.2", "entry 0x00001612", "segment LOAD RX", "section .text code PROGBITS RX 0x000015f0 117",
         "section .bss zeroed NOBITS RW 0x000037d0 4096 no bytes", "section .rodata read-only", "section .debug_info debug", "symbol kTable object global 0x00000390 600 [.rodata]",
         "symbol maybe function weak", "symbol hidden function local 0x00001651 20 [.text] from  source prog.c", "symbol help needed global 0x00000000 0 [] from libhelp.so", "needs libhelp.so at libhelp.so",
         "needs libc.so.6 at", "search $ORIGIN"});
    check("its processor is known to an objdump", x64->code.known() && !x64->objdumps.empty());
    const BinSymbol* const s = x64->symbol_at(0x1600);
    check("the symbol an address is in", s && s->name == "add_up");
    check("none where there is none", !x64->symbol_at(0x10));
    has("libhelp.so", *open("libhelp.so"), {"ELF | shared library | x86-64", "known as: libhelp.so", "symbol help function exported"});
    has("motor-m0.elf", *open("elf/motor-m0.elf"), {"ELF | executable | ARM", "Thumb", "symbol main function global 0x00008024", "section .bss zeroed", "symbol ticks object local 0x0000905c 4 [.bss] from  source main.c"});
    has("motor-m0-be-dwarf4-zlib.elf", *open("elf/motor-m0-be-dwarf4-zlib.elf"), {"big-endian", "section .text code"});
    const auto rv = open("prog-rv32.elf");
    has("prog-rv32.elf", *rv, {"ELF | executable | RISC-V", "compressed instructions", "symbol start function global 0x2000001c 68 [.text]", "section .data data PROGBITS RW 0x80000000 4"});
    check("the assembler's own labels are left out", words(*rv).find("symbol .L0") == std::string::npos);
    has("cxx-x64.o", *open("cxx-x64.o"), {"ELF | object", "symbol shape::Square::area() const function exported", "symbol sum(shape::Square const*, unsigned int) function"});
}

void macho_files() {
    const auto x64 = open("prog-x64.macho");
    has("prog-x64.macho", *x64,
        {"Mach-O | executable, at any address | x86-64", "built for: macOS 13.0", "entry 0x1000005a5", "segment __TEXT RX", "section __TEXT,__text code regular RX 0x100000578 144",
         "section __DATA,__common zeroed zerofill RW 0x100002010 4096 no bytes", "symbol add_up function exported 0x100000578 34 [__TEXT,__text] from x86_64-prog.o source ./prog.c", "symbol maybe function weak",
         "symbol hidden function local", "symbol puts needed global 0x00000000 0 [] from /usr/lib/libSystem.B.dylib", "needs @rpath/libhelp.dylib", "search @loader_path"});
    const auto arm = open("prog-arm64.macho");
    has("prog-arm64.macho", *arm, {"Mach-O | executable, at any address | AArch64", "symbol start function exported", "signed:", "from arm64-prog.o source ./prog.c", "symbol help needed global 0x00000000 0 [] from @rpath/libhelp.dylib"});
    check("a Mach-O's processor is known as an ELF's is", x64->code.known() && arm->code.known() && x64->code.machine == open("prog-x64.elf")->code.machine);
    has("help-armv7m.macho.o", *open("help-armv7m.macho.o"), {"Mach-O | object | ARMv7-M", "symbol help function exported"});
    has("help-rv32.macho.o", *open("help-rv32.macho.o"), {"Mach-O | object | RISC-V | 32-bit", "symbol help function exported"});
}

void archives() {
    const auto a = open("libprog.a");
    has("libprog.a", *a,
        {"archive | static library | x86-64 | 2 members", "section prog.o .text code", "section help.o .text code", "symbol add_up function exported", "symbol help needed global 0x00000000 0 [] from help.o source prog.o",
         "symbol puts needed global 0x00000000 0 [] from  source prog.o", "part prog.o x86-64 object", "part help.o x86-64 object"});
    std::string why;
    const auto one = bin_part(*a, 1, &why);
    check("a member read by itself", one && one->format == "ELF" && one->symbols.size() >= 2, why);
    check("no such member", !bin_part(*a, 9, &why));
    const auto u = open("help-universal.o");
    has("help-universal.o", *u, {"universal Mach-O", "part x86-64 ", "part AArch64 "});
    const auto arm = bin_part(*u, 1, &why);
    check("one processor's of a universal file", arm && arm->machine == "AArch64", why);
}

std::shared_ptr<const BinFile> of(const char* name, std::string bytes, std::string* why) {
    BinInput in;
    in.name = name, in.bytes = std::make_shared<const std::string>(std::move(bytes));
    return bin_read(std::move(in), why);
}

void others() {
    std::string why;
    const auto hex = of("fw.hex", ":0400000001020304F2\n:0400100011121314A2\n:00000001FF\n", &why);
    check("an Intel HEX's ranges", hex && hex->ranges && hex->sections.size() == 2 && hex->sections[1].addr == 0x10 && hex->sections[1].bytes == "\x11\x12\x13\x14", why);
    if (hex) check("and as an image again", bin_image(*hex).ranges.size() == 2);
    // (A segment said to be near the end of all addresses, its end past it: not in the file, the others read.)
    std::string elf = bytes_of("prog-x64.elf");
    for (int k = 0; k < 8; ++k) elf[64 + 8 + static_cast<size_t>(k)] = static_cast<char>(k ? 0xFF : 0x00), elf[64 + 32 + static_cast<size_t>(k)] = static_cast<char>(k ? 0x00 : 0xFF);
    elf[64] = 1;  // (the first program header made a PT_LOAD)
    elf[64 + 33] = 1;
    FwImage odd;
    check("an ELF's segment past every end", fw_read(elf, "elf", &odd, &why), why);
    const auto map = open("prog-rv32.map");
    check("a linker map", map->tree && map->format == "LLD map" && !bin_formats().back().opens);
    check("text is none of them", !of("notes.txt", "hello, world\n", &why) && !why.empty());
    check("nor an empty file", !of("fw.elf", "", &why));
    FwImage img;
    img.format = "read back", img.ranges.push_back({0x08000000, "abcd", {}});
    const auto flash = bin_of_image(std::move(img));
    check("a flash read back", flash->sections.size() == 1 && flash->sections[0].addr == 0x08000000 && flash->sections[0].bytes == "abcd" && !flash->bytes);
    // Entropy: nothing in a run of one byte, all there is in every byte once.
    std::string all;
    for (int i = 0; i < 256; ++i) all += static_cast<char>(i);
    check("no entropy", bin_entropy(std::string(512, 'x')) == 0);
    check("all the entropy there is", bin_entropy(all) > 7.99f);
    const std::vector<u8> heat = bin_heat(std::string(256, 'x') + all, 2);
    check("by block", heat.size() == 2 && heat[0] == 0 && heat[1] == 255);
}

// Every file cut at many lengths, and with bytes changed: read or refused,
// never past its end (the sanitizers' build says so).
void damaged() {
    u32 seed = 12345;
    const auto next = [&] { return seed = seed * 1103515245 + 12345, seed >> 8; };
    for (const char* name : {"cxx-x64.o", "libhelp.so", "prog-x64.elf", "prog-x64.macho", "help-armv7m.macho.o", "help-rv32.macho.o", "libprog.a", "help-universal.o", "prog-rv32.map"}) {
        const std::string whole = bytes_of(name);
        std::string why;
        for (int i = 0; i < 60; ++i) (void)of(name, whole.substr(0, whole.size() * static_cast<size_t>(i) / 60), &why);
        for (int i = 0; i < 300; ++i) {
            std::string b = whole;
            // (Mostly in the headers, where sizes and offsets are.)
            for (int k = 0; k < 4; ++k) b[next() % (i % 3 ? std::min<size_t>(b.size(), 1024) : b.size())] = static_cast<char>(i % 2 ? 0xff : next());
            const auto f = of(name, std::move(b), &why);
            for (size_t p = 0; f && p < f->parts.size() && p < 4; ++p) (void)bin_part(*f, p, &why);
        }
    }
}

void sizes() {
    std::string why;
    SizeTree t;
    check("a Mach-O's sizes", bin_sizes(*open("prog-x64.macho"), &t, &why), why);
    bool found = false;
    for (u32 i = 0; i < t.nodes.size(); ++i) found = found || t.path(i) == "__TEXT/__text/x86_64-prog.o/add_up";
    check("by segment, section, object and symbol", found);
    check("an archive's", bin_sizes(*open("libprog.a"), &t, &why), why);
    found = false;
    for (u32 i = 0; i < t.nodes.size(); ++i) found = found || (t.path(i) == "prog.o/.rodata/kTable" && t.nodes[i].size == 600);
    check("by member, section and symbol", found);
    check("an ELF's", bin_sizes(*open("prog-rv32.elf"), &t, &why), why);
    // The objects a linker's map names, put to the symbols.
    std::string name;
    const auto rv = open("prog-rv32.elf");
    check("the map beside it is its own", bin_map_of(dir + "/binaries/prog-rv32.elf", *rv, &t, &name, {}) && name == "prog-rv32.map", name);
    const std::vector<std::string> from = bin_map_objects(*rv, t);
    for (size_t i = 0; i < rv->symbols.size(); ++i)
        if (rv->symbols[i].name == "help") check("the object a symbol is from", from[i] == "rv-help.o", from[i]);
    // A Mach-O program's, by Apple's ld: an archive's member, what the linker made itself, a C++ name, what was left out.
    const auto mac = open("prog-mac.macho");
    const std::string path = dir + "/binaries/prog-mac.macho";
    check("a Mach-O's map beside it is its own", bin_map_of(path, *mac, &t, &name, {}) && name == "prog-mac.map" && t.from == "Mach-O linker map", name + " " + t.from);
    const auto has_node = [&](const std::string& at, u64 size, SizeNode::Kind kind) {
        bool got = false;
        for (u32 i = 0; i < t.nodes.size(); ++i) got = got || (t.path(i) == at && t.nodes[i].size == size && t.nodes[i].kind == kind);
        check(at.c_str(), got);
    };
    has_node("__TEXT/__text/mac-prog.o/add_up", 0x30, SizeNode::kSymbol);
    has_node("__TEXT/__text/libmac.a(mac-help.o)/help", 0x14, SizeNode::kSymbol);
    has_node("__TEXT/__text/mac-cxx.o/sum(shape::Square const*, unsigned int)", 0x2c, SizeNode::kSymbol);
    has_node("__TEXT/__unwind_info/(the linker's)/compact unwind info", 0x60, SizeNode::kSymbol);
    has_node("__DATA/__common/mac-prog.o/zeroed", 4096, SizeNode::kSymbol);
    has_node("Discarded input sections/mac-cxx.o/shape::Square::area() const", 12, SizeNode::kSymbol);
    const std::vector<std::string> mac_from = bin_map_objects(*mac, t);
    for (size_t i = 0; i < mac->symbols.size(); ++i)
        if (mac->name_of(i) == "help") check("the object a Mach-O's symbol is from", mac_from[i] == "libmac.a(mac-help.o)", mac_from[i]);
    check("nor a Mach-O's for another", !bin_map_of(dir + "/binaries/prog-arm64.macho", *open("prog-arm64.macho"), &t, &name, {}));
    check("an object has none", !bin_map_of(dir + "/binaries/prog-mac.macho", *open("help-armv7m.macho.o"), &t, &name, {}));
    const auto mac_map = open("prog-mac.map");
    check("a Mach-O linker's map by itself", mac_map->tree && mac_map->format == "Mach-O linker map" && mac_map->kind == "linker map", mac_map->format);
    check("another program's map is not taken", !bin_map_of(dir + "/binaries/prog-x64.elf", *open("prog-x64.elf"), &t, &name, {}));
}

}  // namespace

static void same(const char* what, const std::string& got, const std::string& want) { check(what, got == want, got); }

// An ESP8266's image, whose segments follow its first eight bytes, and an ESP32's.
static void esp_images() {
    auto le = [](u32 v) { std::string s; for (int i = 0; i < 4; ++i) s += static_cast<char>(v >> (8 * i)); return s; };
    auto segment = [&](u32 at, size_t n) { return le(at) + le(static_cast<u32>(n)) + std::string(n, 'x'); };
    auto read = [](const std::string& bytes) {
        FwImage img;
        std::string why, out;
        if (!fw_read(bytes, "esp", &img, &why)) return "not: " + why;
        for (const std::string& f : img.facts) out += f + " | ";
        for (const FwRange& r : img.ranges) out += r.from + ":" + std::to_string(r.bytes.size()) + " ";
        return out;
    };
    const std::string old = std::string("\xE9\x02\x02\x40", 4) + le(0x40100004) + segment(0x40100000, 32) + segment(0x3FFE8000, 16);
    same("an ESP8266's", read(old), "ESP8266 | flash DIO, 4 MB | 2 segments | DRAM:16 IRAM:32 ");
    const std::string head = std::string("\xE9\x02\x02\x20", 4) + le(0x40375000) + std::string("\xEE\0\0\0\x09\0", 6) + std::string(10, '\0');
    const std::string now = head + segment(0x3C020000, 32) + segment(0x40374000, 16);
    same("an ESP32-S3's", read(now), "ESP32-S3 | flash DIO, 4 MB | 2 segments | DROM:32 IRAM:16 ");
    same("one cut short", read(now.substr(0, now.size() - 8)), "not: segment 1 is past the file's end");
    same("an ESP8266's cut short", read(old.substr(0, 60)).substr(0, 4), "not:");
}

int main(int argc, char** argv) {
    if (argc < 2) return std::printf("usage: %s DIR [FILE...]\n", argv[0]), 2;
    dir = argv[1];
    if (argc > 2) {
        for (int i = 2; i < argc; ++i) std::printf("== %s\n%s", argv[i], words(*open(argv[i])).c_str());
        return 0;
    }
    esp_images();
    elf_files();
    macho_files();
    archives();
    others();
    damaged();
    sizes();
    if (!failed) std::printf("binfile: ok\n");
    return failed ? 1 : 0;
}
