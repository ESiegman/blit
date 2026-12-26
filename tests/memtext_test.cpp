// A memory's contents as text (memtext.hpp): $readmemh's, $readmemb's and
// .coe files read, a word changed where it is, a program's ELF as words;
// and the ELF its words are disassembled from (rawdisasm.hpp), read back.
#include <cstdio>
#include <format>
#include <string>

#include "elf.hpp"
#include "memimage.hpp"
#include "memtext.hpp"
#include "rawdisasm.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static std::string hx(u64 v) { return std::format("{:x}", v); }
static void check(const std::string& what, u64 got, u64 want) { check(what, std::to_string(got), std::to_string(want)); }

// "bits: address=digits ..." (x: an unknown digit in it), or why not.
static std::string said(const std::string& name, const std::string& text) {
    MemText m;
    std::string why;
    if (!mem_read(text, mem_form(name, text), &m, &why)) return why;
    std::string out = std::to_string(m.bits) + ":";
    for (const MemWord& w : m.words) out += " " + hx(w.address) + "=" + mem_digits(m, w.value) + (w.unknown ? "x" : "");
    return out;
}

// The text with words typed in place, or why not.
static std::string changed(const std::string& name, const std::string& text, size_t at, const std::string& typed) {
    MemText m;
    std::string why;
    std::vector<TextChange> c;
    if (!mem_read(text, mem_form(name, text), &m, &why) || !mem_change(m, text, at, typed, &c, &why)) return "no: " + why;
    return apply_changes(text, c);
}

static std::string digits(const std::vector<std::string>& words, u32 bits) {
    std::string s = mem_hex(words, bits);
    for (char& c : s)
        if (c == '\n') c = ' ';
    return s;
}

// A program's ELF: PT_LOADs (vaddr = paddr) of bytes at addresses.
static std::string program(bool little, bool wide, u16 machine, const std::vector<std::pair<u64, std::string>>& loads) {
    std::string out("\x7f" "ELF", 4);
    const auto put = [&](u64 v, int n) {
        for (int i = 0; i < n; ++i) out += static_cast<char>(v >> (8 * (little ? i : n - 1 - i)) & 0xff);
    };
    const int w = wide ? 8 : 4;
    const size_t header = wide ? 64 : 52, ph = wide ? 56 : 32;
    out += static_cast<char>(wide ? 2 : 1), out += static_cast<char>(little ? 1 : 2), out += '\1';
    out.resize(16, '\0');
    put(2, 2), put(machine, 2), put(1, 4), put(loads[0].first, w), put(header, w), put(0, w), put(5, 4), put(header, 2), put(ph, 2), put(loads.size(), 2), put(0, 2), put(0, 2), put(0, 2);
    size_t at = header + ph * loads.size();
    for (const auto& [addr, bytes] : loads) {
        put(1, 4);
        if (wide) put(5, 4), put(at, 8), put(addr, 8), put(addr, 8), put(bytes.size(), 8), put(bytes.size(), 8), put(4, 8);
        else put(at, 4), put(addr, 4), put(addr, 4), put(bytes.size(), 4), put(bytes.size(), 4), put(5, 4), put(4, 4);
        at += bytes.size();
    }
    for (const auto& [addr, bytes] : loads) out += bytes;
    return out;
}

static std::string words_of(const std::string& elf, u32 bits, size_t count, std::optional<u64> base) {
    std::string why;
    const auto e = Elf::read(elf, &why);
    MemProgram p;
    if (!e || !mem_from_elf(*e, bits, count, base, &p, &why)) return "no: " + why;
    return hx(p.base) + "+" + std::to_string(p.used) + ": " + digits(p.words, bits) + p.left;
}

static std::string whole_of(const std::string& elf, u32 bits, std::optional<u64> base) {
    std::string why;
    const auto e = Elf::read(elf, &why);
    MemProgram p;
    if (!e || !mem_whole_elf(*e, bits, base, &p, &why)) return "no: " + why;
    return hx(p.base) + ": " + digits(p.words, bits) + p.left;
}

// blit --memory-image's words, and what it makes or says.
static std::string image(const std::vector<std::string>& args, const std::string& elf = {}) {
    MemImageAsk ask;
    std::string text, about, why;
    if (!mem_image_args(args, &ask, &why)) return "no: " + why.substr(0, why.find('\n'));
    if (elf.empty()) return std::format("{} {} {} {} {}", ask.elf, ask.to, ask.bits, ask.base ? hx(*ask.base) : "-", ask.words);
    return mem_image_text(ask, elf, &text, &about, &why) ? about + "\n" + text : "no: " + why;
}

static void images() {
    const std::string fw = program(true, false, 243, {{0x80000000, std::string("\x13\x05\xa0\x00\x93", 5)}, {0x8000000c, "ab"}});
    check("the whole of a program", whole_of(fw, 32, {}), "80000000: 00a00513 00000093 00000000 00006261 ");
    check("from the start its vectors leave free", whole_of(program(true, false, 243, {{0x100084, "abcd"}, {0x100088, std::string(200, 'x')}}), 32, {}).substr(0, 17), "100000: 00000000 ");
    check("from an address in the middle of a part", whole_of(fw, 32, 0x80000004), "no: its bytes 0x80000000 to 0x80000004 do not fit in the block RAM (0x80000004 to 0x8000000f, 3 words of 32 bits)");
    check("a part before it: left out, said", whole_of(fw, 32, 0x8000000c), "8000000c: 00006261 5 bytes at 0x80000000");
    check("too far apart", whole_of(program(true, false, 243, {{0, "abcd"}, {0x20000000, "efgh"}}), 32, {}),
          "no: it loads bytes from 0x0 to 0x20000003, too far apart for one memory: say where the memory starts and how many words it has");
    check("nothing from there on", whole_of(fw, 32, 0x90000000).substr(0, 23), "no: it loads nothing in");
    check("the command line", image({"a.elf", "--base", "0x80000000", "b.hex", "--words", "512", "--width", "64"}), "a.elf b.hex 64 80000000 512");
    check("its defaults", image({"a.elf", "b.hex"}), "a.elf b.hex 32 - 0");
    check("one file", image({"a.elf"}), "no: usage: blit --memory-image ELF FILE [--width 32] [--base ADDRESS] [--words COUNT]");
    check("no such option", image({"a", "b", "--size", "4"}), "no: --size is not known");
    check("no number", image({"a", "b", "--base", "0x"}) + " | " + image({"a", "b", "--base"}) + " | " + image({"a", "b", "--words", "0"}),
          "no: --base needs a number (512, 0x80000000) | no: --base needs a number (512, 0x80000000) | no: --words is from 1 to 4194304");
    check("a width that is not of bytes", image({"a", "b", "--width", "9"}), "no: --width is a word's: 8, 16, 32, 64, ... (whole bytes, at most 1024)");
    check("made", image({"fw.elf", "fw.hex", "--words", "5"}, fw), "fw.hex: 5 words of 32 bits, from 0x80000000\n00a00513\n00000093\n00000000\n00006261\n00000000\n");
    check("no ELF", image({"fw.elf", "fw.hex"}, "text").substr(0, 4), "no: ");
}

static void files() {
    check("$readmemh: addresses, comments, _ and x", said("a.mem", "// a boot ROM\n@0 0000_0013 deadBEEF /* two\nlines */ 13\n@10\nxx00zz01 // last\n"), "32: 0=00000013 1=deadbeef 2=00000013 10=00000001x");
    check("a word of another width: the widest's", said("a.hex", "1 22 333\n"), "12: 0=001 1=022 2=333");
    check("wide words", said("a.mem", "00112233445566778899aabbccddeeff\n"), "128: 0=00112233445566778899aabbccddeeff");
    check("$readmemb, by its digits", said("a.mem", "00000000_00000101\n1111000011110000\n"), "16: 0=0000000000000101 1=1111000011110000");
    check("(eight zeros are hex)", said("a.mem", "00000000\n00000001\n"), "32: 0=00000000 1=00000001");
    check("not hex: where", said("a.mem", "00\n0g\n"), "line 2: \"0g\" is no hex number");
    check("0x is a 0 and an x to $readmemh", said("a.mem", "0x12\n"), "16: 0=0012x");
    check("an address with no digits", said("a.mem", "@ 12\n"), "line 1: an @ with no address");
    check("Intel HEX is another thing", said("a.hex", ":10000000\n"), "line 1: this is Intel HEX (records that start with a colon), not a memory's words");
    check("empty", said("a.mem", "// nothing\n"), "0:");
    check(".coe, hex", said("a.coe", "; made by hand\nmemory_initialization_radix=16;\nmemory_initialization_vector=\n0000, 00ff,\nABCD;\n"), "16: 0=0000 1=00ff 2=abcd");
    check(".coe, decimal, words apart by spaces", said("a.coe", "Memory_Initialization_Radix = 10;\nmemory_initialization_vector = 1 200 70000\n"), "32: 0=1 1=200 2=70000");
    check(".coe, binary", said("a.coe", "memory_initialization_radix=2;memory_initialization_vector=0101,1111;"), "4: 0=0101 1=1111");
    check(".coe with no radix", said("a.coe", "memory_initialization_vector=1;"), "line 1: memory_initialization_radix comes before the vector");
    check("a filter's .coe", said("a.coe", "radix=10;\ncoefdata=1,2;\n").substr(0, 38), "line 1: \"radix\" is not a memory's: a .");
    std::string names;
    for (const std::string& n : mem_named("// $readmemh(\"old.hex\", m);\ninitial $readmemh(\"fw.hex\", mem);\ninitial begin $display(\"// not one\"); $readmemb ( \"rom.bin\", r, 0, 3); $readmemh(FILE, x); $readmemh(\"fw.hex\", b); end")) names += n + " ";
    check("the files a source reads", names, "fw.hex rom.bin ");
}

static void edits() {
    const std::string t = "// rom\n@0\n0000_0013 DEADBEEF // two\n@8 00000001\n";
    check("a word where it is, in the file's case", changed("a.mem", t, 1, "cafe"), "// rom\n@0\n0000_0013 0000CAFE // two\n@8 00000001\n");
    check("two, one typed as 0x", changed("a.mem", t, 0, "0x1 2"), "// rom\n@0\n00000001 00000002 // two\n@8 00000001\n");
    check("over a gap: refused", changed("a.mem", t, 1, "1 2"), "no: the file has no word at 2, after 1: 2 words typed, 1 there");
    check("one past the end added", changed("a.mem", t, 2, "7 8"), "// rom\n@0\n0000_0013 DEADBEEF // two\n@8 00000007\n00000008\n");
    check("too wide", changed("a.mem", t, 0, "1ffffffff"), "no: \"1ffffffff\" does not fit in 32 bits");
    check("(but not for its zeros)", changed("a.mem", "00000013\n", 0, "0000000000000007"), "00000007\n");
    check("no number", changed("a.mem", t, 0, "xyz!"), "no: \"xyz!\" is no hex number");
    check("x as it was typed", changed("a.mem", "0013\n", 0, "xx"), "00xx\n");
    const std::string coe = "memory_initialization_radix=16;\nmemory_initialization_vector=\n0000,\n00ff;\n";
    check(".coe", changed("a.coe", coe, 1, "12"), "memory_initialization_radix=16;\nmemory_initialization_vector=\n0000,\n0012;\n");
    check(".coe: words added", changed("a.coe", coe, 2, "a b"), "memory_initialization_radix=16;\nmemory_initialization_vector=\n0000,\n00ff,\n000a,\n000b;\n");
    check(".coe in binary, typed as hex", changed("a.coe", "memory_initialization_radix=2;memory_initialization_vector=0101,1111;", 0, "0xe"), "memory_initialization_radix=2;memory_initialization_vector=1110,1111;");
    check(".coe in decimal", changed("a.coe", "memory_initialization_radix=10;memory_initialization_vector=5,7;", 0, "0x10"), "memory_initialization_radix=10;memory_initialization_vector=16,7;");
}

static void programs() {
    const std::string code("\x13\x05\xa0\x00\x93\x05\x00", 7);
    check("a little-endian program, its gaps 0", words_of(program(true, false, 243, {{0x80000000, code}, {0x8000000c, "ab"}}), 32, 4, {}), "80000000+9: 00a00513 00000593 00000000 00006261 ");
    check("a big-endian one", words_of(program(false, false, 92, {{0, code}}), 32, 2, {}), "0+7: 1305a000 93050000 ");
    check("in words of 64 bits, a 64-bit ELF", words_of(program(true, true, 243, {{0, code}}), 64, 1, {}), "0+7: 0000059300a00513 ");
    check("where its vectors leave the start free", words_of(program(true, false, 243, {{0x100084, "abcd"}}), 32, 64, {}).substr(0, 9), "100000+4:");
    check("too large", words_of(program(true, false, 243, {{0, std::string(20, 'a')}}), 32, 4, {}), "no: its bytes 0x0 to 0x13 do not fit in the block RAM (0x0 to 0xf, 4 words of 32 bits)");
    check("loaded elsewhere too: said", words_of(program(true, false, 243, {{0, "abcd"}, {0x20000000, "efgh"}}), 32, 4, {}), "no: it loads 4 bytes at 0x20000000, outside the block RAM (0x0 to 0xf, 4 words of 32 bits)");
    check("(left out when the base is given)", words_of(program(true, false, 243, {{0, "abcd"}, {0x20000000, "efgh"}}), 32, 1, 0x20000000), "20000000+4: 68676665 4 bytes at 0x0");
    check("nothing there", words_of(program(true, false, 243, {{0, "abcd"}}), 32, 1, 0x100), "no: it loads nothing into the block RAM (0x100 to 0x103, 1 words of 32 bits): 4 bytes at 0x0");
    check("words of 9 bits", words_of(program(true, false, 243, {{0, "abcd"}}), 9, 4, {}), "no: a program goes into words of whole bytes, and the memory's have 9 bits");
    MemText m;
    std::string why;
    std::vector<std::string> all;
    mem_read("@1 11 22 @4 33", MemForm::kHex, &m, &why);
    mem_dense(m, 6, &all, &why);
    check("dense", digits(all, 8), "00 11 22 00 33 00 ");
    check("with its address", mem_hex({"a"}, 8, 0x40), "@00000040\n61\n");
    const auto a = mem_random(12, 512, 1), b = mem_random(12, 512, 2);
    MemText r;
    check("random words read back", mem_read(mem_hex(a, 12), MemForm::kHex, &r, &why) && r.bits == 12 && r.words.size() == 512 && a != b, 1);
}

static void rows() {
    MemText m;
    std::string why;
    mem_read("00a00513 64636261 @8 0000zz13", MemForm::kHex, &m, &why);
    MemRowsLook look;
    look.name = "fw.mem", look.about = "RISC-V 32-bit", look.base = 0x80000000;
    const std::map<u64, std::string> code{{0x80000000, "li a0,10"}, {0x80000004, "c.one"}, {0x80000006, "c.two"}};
    look.code = &code;
    const MemRows r = mem_rows(m, look);
    check("rows", r.text.substr(r.text.find("word  ")),
          "word  address   value     text  instruction\n0000  80000000  00a00513  ....  li a0,10\n0001  80000004  64636261  abcd  c.one; c.two\n(6 words not given)\n0008  80000020  00000013  ....  (x or z digits: read as 0)\n(Enter here adds words)\n");
    std::string words;
    for (const i64 w : r.words) words += std::to_string(w) + " ";
    check("each line's word", words, "-1 -1 -1 0 1 -1 2 3 ");
    std::string runs;
    for (const auto& [at, bytes] : mem_runs(m, 0x100, true)) runs += hx(at) + "+" + std::to_string(bytes.size()) + bytes.substr(4) + " ";
    check("its bytes by runs", runs, "100+8abcd 120+4 ");
}

static void disassembly() {
    for (const bool wide : {false, true})
        for (const bool little : {true, false}) {
            CodeKind k;
            k.machine = 243, k.wide = wide, k.little = little, k.flags = 5;
            k.attributes_name = ".riscv.attributes", k.attributes = "Aattrs";
            k.thumb = !little;  // (its marks: only an Arm has them, but they are laid out the same)
            std::string why;
            const auto e = Elf::read(code_elf(k, {{0x100, "abcd"}, {0x200, "efgh"}}), &why);
            const std::string which = std::string(wide ? "64" : "32") + (little ? " little" : " big");
            if (!e) {
                check(which, why, "");
                continue;
            }
            std::string got;
            for (const ElfSection& s : e->sections())
                if (s.flags & 4) got += hx(s.addr) + "=" + std::string(e->data(s)) + " ";
            check(which + ": its code", got, "100=abcd 200=efgh ");
            const CodeKind back = code_kind_of(*e);
            check(which + ": its processor", back.name + " " + std::to_string(back.flags) + " " + back.attributes + (back.little ? " little" : " big"), std::string(wide ? "RISC-V 64-bit" : "RISC-V 32-bit") + " 5 Aattrs" + (little ? " little" : " big"));
        }
    std::string got;
    for (const auto& [at, s] : code_lines("\nx.elf:     file format elf32-littleriscv\n\n\nDisassembly of section .text:\n\n00000000 <.text>:\n   0:\tli\ta0,10\n   4:\tsw\ta0,0(sp) # 8 <x>\n"
                                          "00000100 <.text>:\n     100:      \tc.nop\n     102:      \t<unknown>\n"))
        got += hx(at) + "=" + s + "|";
    check("objdump's and llvm-objdump's lines", got, "0=li a0,10|4=sw a0,0(sp) # 8 <x>|100=c.nop|102=<unknown>|");
    check("a machine's own objdump first", objdumps_for(40).front() + " " + objdumps_for(40).back() + " " + objdumps_for(9999).front(), "arm-none-eabi-objdump objdump llvm-objdump");
}

int main() {
    files();
    edits();
    programs();
    images();
    rows();
    disassembly();
    if (!failed) std::printf("memtext: all passed\n");
    return failed ? 1 : 0;
}
