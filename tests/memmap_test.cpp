// A chip's memory map (src/editor/memmap.hpp): its text read and said again,
// what goes where, the gaps and the overlaps; the linker script and the C
// header written; linker scripts read back in (tests/memmap: an Arm
// microcontroller's as its vendor writes them, a RISC-V soft core's, and
// the ones the tests' boards are linked with); a line changed; the picture.
// With `--new TARGET`, `--read LD MAP` and `--write MAP LD H` it is what tests/drive/memmap.py links with.
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "diagram.hpp"
#include "diagrampage.hpp"
#include "diagramtab.hpp"
#include "memmap.hpp"

using namespace blit;

namespace {

int failed = 0;
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::fprintf(stderr, "FAIL %s\n  got  %s\n  want %s\n", what.c_str(), got.c_str(), want.c_str());
}
void check(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

std::string file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    if (!f) check("reading " + path, false);
    return s.str();
}
bool has(const std::string& text, const std::string& what) { return text.find(what) != std::string::npos; }

// "FLASH: .text 0x..+96K, free 0x..+4K | RAM: ..."
std::string words(const MemMap& m) {
    const MemPlan p = memmap_plan(m);
    auto name = [&](int k) { return m.items[static_cast<size_t>(k)].name; };
    auto span = [&](const MemSpan& s) {
        static const char* const kKinds[] = {"", "free", "overlap", "past"};
        std::string w = s.kind == MemSpan::kItem ? name(s.item) + (s.copy ? " copy" : "") : kKinds[s.kind];
        if (s.kind == MemSpan::kOverlap) w += " " + name(s.item) + "/" + name(s.other);
        return w + " " + (s.placed ? mem_hex(s.lo) : "?") + "+" + (s.sized ? "" : s.kind == MemSpan::kFree ? "<=" : "?") + (s.sized || s.kind == MemSpan::kFree ? mem_size(s.hi - s.lo) : "");
    };
    std::string out;
    for (const MemPlan::Region& r : p.regions) {
        out += (out.empty() ? "" : " | ") + name(r.item) + ":";
        for (size_t k = 0; k < r.spans.size(); ++k) out += (k ? ", " : " ") + span(r.spans[k]);
    }
    return out;
}
std::string space_words(const MemMap& m) {
    std::string out;
    for (const MemSpan& s : memmap_plan(m).space) {
        const std::string n = s.item >= 0 ? m.items[static_cast<size_t>(s.item)].name : "";
        out += (out.empty() ? "" : ", ") + (s.kind == MemSpan::kFree ? "gap" : s.kind == MemSpan::kOverlap ? "overlap " + n + "/" + m.items[static_cast<size_t>(s.other)].name : n) + " " + mem_hex(s.lo) + "+" + mem_size(s.hi - s.lo);
    }
    return out;
}
std::string wrongs(const MemMap& m) {
    std::string out;
    for (const MemProblem& p : memmap_plan(m).problems) out += (out.empty() ? "" : " | ") + std::to_string(p.line) + (p.severity == 1 ? ": " : "? ") + p.text;
    return out;
}

const char* const kBoard = R"(# The board
memmap "Sensor board"
target riscv
prefix SOC_
linker out/board.ld

stack_size = 4K
region FLASH rx at 0x20400000 size 512K "SPI flash"  # run in place
region RAM rwx at 0x80000000 size 16K
device UART0 at 0x10013000 size 4K "console"

script ENTRY(_start)
section .text in FLASH size 96K
section .data in RAM from FLASH size 2K
section .bss in RAM size 1000
section .fast in RAM at 0x80002000 align 16 keep {
    *(.fast .fast.*)
    . += 256;   /* { a brace } */
}
section .stack in RAM at ORIGIN(RAM) + LENGTH(RAM) - stack_size size stack_size
)";

void reading() {
    const MemMap m = memmap_parse(kBoard);
    check("read whole", wrongs(m), "");
    check("its title, target, prefix and file", m.title + "|" + m.target + "|" + m.prefix + "|" + m.linker, "Sensor board|riscv|SOC_|out/board.ld");
    check("laid out", words(m),
          "FLASH: .text 0x20400000+96K, .data copy 0x20418000+2K, free 0x20418800+414K | "
          "RAM: .data 0x80000000+2K, .bss 0x80000800+1000, free 0x80000BE8+0x1418, .fast 0x80002000+?, free ?+<=4K, .stack 0x80003000+4K");
    check("the address space", space_words(m),
          "gap 0x00000000+262220K, UART0 0x10013000+4K, gap 0x10014000+266160K, FLASH 0x20400000+512K, gap 0x20480000+1568256K, RAM 0x80000000+16K");
    const MemMap again = memmap_parse(memmap_text(m));
    check("said again, the same", memmap_text(again), memmap_text(m));
    check("and laid out the same", words(again), words(m));
    check("a body's lines kept", again.items[again.items.size() - 2].body, "*(.fast .fast.*)\n. += 256;   /* { a brace } */");

    check("an expression's end", ld_expression("ORIGIN(RAM) + 0x10*(2 + 3) size 4K") == std::string("ORIGIN(RAM) + 0x10*(2 + 3)").size());
    const MemMap e = memmap_parse("a = 1K << 2 | 3\nb = a > 4096 ? MAX(a, 5) : 0\nc = 010 + 1M / 4 % 7\nd = ALIGN(13, 8)\ne = -1 + 2\nf = 4G\ng = g\n");
    std::string v;
    for (const MemItem& it : e.items) v += it.name + "=" + (it.size.known ? std::to_string(it.size.v) : "?") + " ";
    check("ld's numbers", v, "a=4099 b=4099 c=" + std::to_string(8 + (1048576 / 4) % 7) + " d=16 e=1 g=? ");
    check("not one", wrongs(e), "6: f needs a number");
}

void wrong() {
    check("each mistake by its line", wrongs(memmap_parse("region RAM rwx at 0x20000000\nregion\nfoo bar\nsection .x\nregion R at 0 size 4K colour red\nsection .y in RAMM\ntarget z80\nscript\n")),
          "1: RAM needs a size: size 64K | 2: region needs a name | 3: \"foo\" is not known: region, device, section, script, NAME = number, target, linker, header or prefix | "
          "4: .x needs a region: in RAM | 5: \"colour\" is not known here: at, size or a \"note\" | 6: .y: there is no region RAMM | 7: no target \"z80\": riscv, arm, aarch64, microblaze | "
          "8: script needs a statement of ld's: script ENTRY(_start)");
    check("a { with no }", wrongs(memmap_parse("region R at 0 size 4K\nsection .a in R {\n  *(.a)\n")), "2: the { has no }");
    const char* const kClash =
        "region A at 0x1000 size 8K\nregion B at 0x2000 size 8K\nsection .one in A at 0x1000 size 3K\nsection .two in A at 0x1800 size 1K\nsection .big in B size 9K\nsection .out in B at 0x9000 size 16\nregion A at 0x9000 size 1K\n";
    const MemMap m = memmap_parse(kClash);
    check("overlaps, and what does not fit", words(m),
          "A: .one 0x00001000+3K, overlap .one/.two 0x00001800+1K, .two 0x00001800+1K, free 0x00001C00+5K | "
          "B: .big 0x00002000+9K, free 0x00004400+19K, .out 0x00009000+16, past 0x00004000+0x5010 | A: free 0x00009000+1K");
    check("regions that overlap", space_words(m), "gap 0x00000000+4K, A 0x00001000+8K, overlap A/B 0x00002000+4K, B 0x00002000+8K, gap 0x00004000+20K, A 0x00009000+1K");
    check("said, each with its line", wrongs(m),
          "2? A and B overlap: 4K from 0x00002000 | 4: .one and .two overlap in A: 1K from 0x00001800 | "
          "6: .out at 0x00009000 is outside B (0x00002000 to 0x00003FFF) | 6: B is too small by 0x5010 | 7: A is there twice");
    check("a stack needs a size", wrongs(memmap_parse("region R at 0 size 4K\nsection .stack in R\nsection .b in R align 3\n")), "2: .stack needs a size: it only takes room | 3: .b's alignment is no power of 2: 3");
    check("more than there is, no place known", words(memmap_parse("region R at 0 size 4K\nsection .a in R\nsection .b in R size 5K\n")), "R: .a 0x00000000+?, .b ?+5K, past ?+1K");
}

void writing() {
    const MemMap m = memmap_parse(kBoard);
    const std::string ld = memmap_ld(m, "board.memmap");
    check("the script", ld, R"(/* Generated by blit from board.memmap: change that file and write this one again. */

MEMORY
{
  FLASH (rx) : ORIGIN = 0x20400000, LENGTH = 512K  /* SPI flash */
  RAM (rwx)  : ORIGIN = 0x80000000, LENGTH = 16K
}

OUTPUT_ARCH(riscv)
stack_size = 4K;
ENTRY(_start)

SECTIONS
{
  .text : ALIGN(8)
  {
    __text_start = .;
    KEEP(*(.init))
    *(.text .text.* .gnu.linkonce.t.*)
    KEEP(*(.fini))
    *(.rodata .rodata.* .srodata .srodata.* .gnu.linkonce.r.*)
    . = ALIGN(8);
    __text_end = .;
  } > FLASH
  ASSERT(SIZEOF(.text) <= 96K, ".text is larger than its 96K in the memory map")

  .data : ALIGN(8)
  {
    __data_start = .;
    *(.data .data.* .gnu.linkonce.d.*)
    . = ALIGN(8);
    PROVIDE(__global_pointer$ = . + 0x800);
    *(.sdata .sdata.* .gnu.linkonce.s.*)
    . = ALIGN(8);
    __data_end = .;
  } > RAM AT> FLASH
  __data_load = LOADADDR(.data);
  ASSERT(SIZEOF(.data) <= 2K, ".data is larger than its 2K in the memory map")

  .bss : ALIGN(8)
  {
    __bss_start = .;
    *(.sbss .sbss.* .gnu.linkonce.sb.*)
    *(.bss .bss.* .gnu.linkonce.b.*)
    *(COMMON)
    . = ALIGN(8);
    __bss_end = .;
    PROVIDE(end = .);
    PROVIDE(_end = .);
  } > RAM
  ASSERT(SIZEOF(.bss) <= 1000, ".bss is larger than its 1000 in the memory map")

  .fast 0x80002000 : ALIGN(16)
  {
    *(.fast .fast.*)
    . += 256;   /* { a brace } */
  } > RAM

  .stack ORIGIN(RAM) + LENGTH(RAM) - stack_size (NOLOAD) :
  {
    __stack_start = .;
    . += stack_size;
    __stack_end = .;
  } > RAM
}
)");
    check("the header", memmap_header(m, "board.memmap", "board.h"), R"(/* Generated by blit from board.memmap: change that file and write this one again. */
#ifndef BOARD_H
#define BOARD_H

#define SOC_FLASH_ORIGIN 0x20400000  /* SPI flash */
#define SOC_FLASH_LENGTH 0x00080000  /* 512K */
#define SOC_FLASH_END 0x20480000  /* the first address past it */

#define SOC_RAM_ORIGIN 0x80000000
#define SOC_RAM_LENGTH 0x00004000  /* 16K */
#define SOC_RAM_END 0x80004000  /* the first address past it */

#define SOC_UART0_ORIGIN 0x10013000  /* console */
#define SOC_UART0_LENGTH 0x00001000  /* 4K */
#define SOC_UART0_END 0x10014000  /* the first address past it */

#define SOC_STACK_SIZE 0x00001000  /* 4K */

/* Where the linker put each section: their addresses are what counts. */
#ifndef __ASSEMBLER__
extern char __text_start[], __text_end[];
extern char __data_start[], __data_end[], __data_load[];
extern char __bss_start[], __bss_end[];
extern char __stack_start[], __stack_end[];
#endif

#endif
)");
    check("known for blit's own", memmap_generated(ld) && !memmap_generated("/* my own */\nMEMORY {}\n"));
    // Written, read back and written: the same script, the same map (but for
    // what a script has no word for: its title, its devices).
    std::vector<std::string> left;
    const MemMap back = memmap_from_ld(ld, &left);
    check("nothing lost", left.empty());
    check("read back, written the same", memmap_ld(back, "board.memmap"), ld);
    check("as short as it was", memmap_text(back), R"(memmap
target riscv

region FLASH rx at 0x20400000 size 512K "SPI flash"
region RAM rwx at 0x80000000 size 16K

stack_size = 4K
script ENTRY(_start)

section .text in FLASH size 96K
section .data in RAM from FLASH size 2K
section .bss in RAM size 1000
section .fast in RAM at 0x80002000 align 16 {
    *(.fast .fast.*)
    . += 256;   /* { a brace } */
}
section .stack in RAM at ORIGIN(RAM) + LENGTH(RAM) - stack_size size stack_size
)");
    for (const MemTarget& t : memmap_targets()) {
        const std::string text = memmap_starter(t, "New");
        const MemMap s = memmap_parse(text);
        check("a new map for " + std::string(t.name), wrongs(s), "");
        const std::string script = memmap_ld(s, "new.memmap");
        check("its script read back", memmap_ld(memmap_from_ld(script, nullptr), "new.memmap"), script);
        check("its architecture said", has(script, "OUTPUT_ARCH(" + std::string(t.arch) + ")"));
    }
}

void scripts(const std::string& dir) {
    // The vendor's shape: a comment for everything, READONLY, a heap and
    // stack check, /DISCARD/, .ARM.attributes.
    std::vector<std::string> left;
    MemMap m = memmap_from_ld(file(dir + "/stm32.ld"), &left);
    check("an Arm vendor's script read whole", left.empty());
    check("its regions and sections", words(m),
          "RAM: .data 0x20000000+?, .bss ?+?, ._user_heap_stack ?+0x600, free ?+<=0x1FA00 | "
          "FLASH: .isr_vector 0x08000000+?, .text ?+?, .rodata ?+?, .ARM.extab ?+?, .ARM ?+?, .init_array ?+?, .data copy ?+?, free ?+<=512K");
    std::string text = memmap_text(m);
    check("its comments kept", has(text, "# Highest address of the user mode stack\n_estack = ORIGIN(RAM) + LENGTH(RAM)\n"));
    check("what is in no region kept", has(text, "script {\n    /DISCARD/ :\n    {\n") && has(text, "script .ARM.attributes 0 : { *(.ARM.attributes) }\n"));
    check("a section's type kept", has(text, "section .ARM.extab in FLASH type \"READONLY\" {\n"));
    check("the map read again", wrongs(memmap_parse(text)), "");
    std::string once = memmap_ld(memmap_parse(text), "x");
    check("written, read and written: the same", memmap_ld(memmap_from_ld(once, &left), "x"), once);
    check("ENTRY before SECTIONS, /DISCARD/ in it", once.find("ENTRY(") < once.find("SECTIONS") && once.find("/DISCARD/") > once.find("SECTIONS"));

    // A soft core's: PROVIDEs, aliases, symbols on the lines between
    // sections, an alignment by a symbol, program headers, a fill.
    m = memmap_from_ld(file(dir + "/softcore.ld"), &left);
    check("a RISC-V soft core's read whole", left.empty());
    check("through its aliases", wrongs(m), "");
    check("its sections", words(m), "BRAM: .init 0x00000000+?, .text ?+?, .data copy ?+?, free ?+<=32K | DRAM: .data 0x40000000+?, .bss ?+?, .stack ?+2K, free ?+<=4094K");
    text = memmap_text(m);
    check("an alias kept", has(text, "script REGION_ALIAS(\"REGION_TEXT\", BRAM);\n"));
    check("a program header and a fill kept", has(text, "section .init in REGION_TEXT align 4 tail \":text =0x00000013\" {\n"));
    once = memmap_ld(memmap_parse(text), "x");
    check("PHDRS and aliases before SECTIONS", std::max(once.find("PHDRS"), once.find("REGION_ALIAS")) < once.find("SECTIONS"));
    check("the place between sections kept", once.find(". = ALIGN(16);") > once.find(".text") && once.find(". = ALIGN(16);") < once.find(".data"));
    check("written, read and written: the same", memmap_ld(memmap_from_ld(once, &left), "x"), once);

    for (const char* name : {"faults/sifive_e.ld", "faults/microbit.ld", "faults/an505.ld", "boards/cm.ld"}) {
        left.clear();
        m = memmap_from_ld(file(dir + "/../" + name), &left);
        check(std::string(name) + " read whole", left.empty() && wrongs(m).empty() && memmap_plan(m).regions.size() == 2);
        once = memmap_ld(m, "x");
        check(std::string(name) + " the same again", memmap_ld(memmap_from_ld(once, nullptr), "x"), once);
    }
    left.clear();
    m = memmap_from_ld("MEMORY {\n  INCLUDE regions.x\n  RAM : org = 0x100, len = 1K\n}\n#if X\nSECTIONS { .a : { *(.a) } >RAM }\n#endif\n", &left);
    check("what is no region said", left.empty() ? "" : left[0], "line 2, not a region: INCLUDE regions.x");
    check("the rest read", memmap_text(m), "memmap\n\nregion RAM at 0x100 size 1K\n\nscript #if X\n\nsection .a in RAM {\n    *(.a)\n}\n\nscript #endif\n");
    for (const char* bad : {"MEMORY {", "MEMORY { A : ORIGIN = ", "SECTIONS { .a : {", "SECTIONS { .a :", "/* never", "x = ", "SECTIONS { .a : { } > ", "ENTRY(", "\"", "SECTIONS { .a : \"{", "MEMORY { RAM ( "}) (void)memmap_from_ld(bad, nullptr);
}

void editing() {
    const std::string text = kBoard;
    const MemMap m = memmap_parse(text);
    TextChange c;
    std::string why;
    auto at = [&](const std::string& name) {
        for (size_t k = 0; k < m.items.size(); ++k)
            if (m.items[k].name == name) return static_cast<int>(k);
        return -1;
    };
    auto order = [](const MemMap& n) {
        std::string s;
        for (const MemItem& it : n.items) s += it.name + (it.name.empty() ? "" : " ");
        return s;
    };
    check("a region offered past the last", memmap_new_region(m), "region RAM2 rwx at 0x80004000 size 64K");
    check("a region added", memmap_add(text, m, -1, memmap_new_region(m), &c, &why));
    check("after the regions", order(memmap_parse(apply_changes(text, {c}))), "stack_size FLASH RAM UART0 RAM2 .text .data .bss .fast .stack ");
    check("a section added after another", memmap_add(text, m, at(".fast"), "section .dma in RAM size 1K", &c, &why));
    check("past its }", order(memmap_parse(apply_changes(text, {c}))), "stack_size FLASH RAM UART0 .text .data .bss .fast .dma .stack ");
    check("a line that is none refused", !memmap_add(text, m, -1, "region X", &c, &why));
    check("and why", why, "X needs an address: at 0x20000000");
    check("the head of one with lines changed", memmap_change(text, m, at(".fast"), "section .quick in RAM", &c, &why));
    MemMap n = memmap_parse(apply_changes(text, {c}));
    check("its lines the same", n.items[static_cast<size_t>(at(".fast"))].name + "|" + n.items[static_cast<size_t>(at(".fast"))].body, ".quick|*(.fast .fast.*)\n. += 256;   /* { a brace } */");
    check("a region's line changed", memmap_change(text, m, at("FLASH"), "region FLASH rx at 0 size 1M", &c, &why));
    check("its comment stays", has(apply_changes(text, {c}), "region FLASH rx at 0 size 1M # run in place\n"));
    check("taken out", memmap_change(text, m, at(".fast"), "", &c, &why));
    check("all of it", order(memmap_parse(apply_changes(text, {c}))), "stack_size FLASH RAM UART0 .text .data .bss .stack ");
    check("moved up", memmap_move(text, m, at(".stack"), -1, &c));
    n = memmap_parse(apply_changes(text, {c}));
    check("the two changed over", order(n) + wrongs(n), "stack_size FLASH RAM UART0 .text .data .bss .stack .fast ");
    check("the first goes no higher", !memmap_move(text, m, at(".text"), -1, &c));
    const std::string bare = "region A at 0 size 1\nregion B at 1 size 1";
    check("the last line without its end", memmap_move(bare, memmap_parse(bare), 0, 1, &c) && apply_changes(bare, {c}) == "region B at 1 size 1\nregion A at 0 size 1");
}

void drawing() {
    DiagramFont font;  // (none opened: measured as a monospace font)
    DiagramStyle st;
    st.font = &font;
    const MemMap m = memmap_parse(kBoard);
    const DiagramPage page = memmap_page(m, kBoard, "/w/board.memmap");
    Drawing d;
    DiagramGeometry geo;
    std::vector<DiagramPlaced> placed;
    std::string err;
    check("drawn", diagram_tab_draw(page, 0, 1, st, &d, &placed, &err, &geo));
    // (the chosen box lit: its line heavier than any other's)
    const auto heaviest = [&](int chosen) {
        Drawing one;
        std::vector<DiagramPlaced> where;
        (void)diagram_tab_draw(page, 0, chosen, st, &one, &where, &err, nullptr);
        float w = 0;
        for (const DiagramItem& i : one.items) w = std::max(w, i.width);
        return w;
    };
    check("the chosen one stands out", heaviest(3) > heaviest(-1));
    check("every box has its place", placed.size() == page.nodes.size() && !placed.empty());
    std::string got;
    for (const DiagramPlaced& p : placed) got += page.nodes[static_cast<size_t>(p.node)].about + " @" + std::to_string(page.nodes[static_cast<size_t>(p.node)].line) + "\n";
    check("down the page, the lowest address first", got,
          "UART0 \xC2\xB7 0x10013000 to 0x10013FFF \xC2\xB7 4K @10\nnothing here \xC2\xB7 0x10014000 to 0x203FFFFF \xC2\xB7 259.9M @0\n"
          "FLASH (rx) \xC2\xB7 0x20400000 to 0x2047FFFF \xC2\xB7 98K of 512K (19%) @8\n.text \xC2\xB7 0x20400000 to 0x20417FFF \xC2\xB7 96K @13\n"
          ".data (its copy, for RAM) \xC2\xB7 0x20418000 to 0x204187FF \xC2\xB7 2K @14\nfree \xC2\xB7 0x20418800 to 0x2047FFFF \xC2\xB7 414K @0\n"
          "nothing here \xC2\xB7 0x20480000 to 0x7FFFFFFF \xC2\xB7 1.5G @0\nRAM (rwx) \xC2\xB7 0x80000000 to 0x80003FFF \xC2\xB7 at least 7K of 16K (44%) @9\n"
          ".data (from FLASH) \xC2\xB7 0x80000000 to 0x800007FF \xC2\xB7 2K @14\n.bss \xC2\xB7 0x80000800 to 0x80000BE7 \xC2\xB7 1000 bytes @15\n"
          "free \xC2\xB7 0x80000BE8 to 0x80001FFF \xC2\xB7 5K @0\n.fast \xC2\xB7 0x80002000 \xC2\xB7 size not said @16\n"
          "free \xC2\xB7 address not known \xC2\xB7 at most 4K @0\n.stack \xC2\xB7 0x80003000 to 0x80003FFF \xC2\xB7 4K @20\n");
    for (size_t a = 0; a < placed.size(); ++a)
        for (size_t b = a + 1; b < placed.size(); ++b) {
            const DiagramPlaced &p = placed[a], &q = placed[b];
            if (p.x < q.x + q.w && q.x < p.x + p.w && p.y < q.y + q.h && q.y < p.y + p.h) check("two boxes over each other: " + std::to_string(a) + ", " + std::to_string(b), false);
        }
const auto at = [&](size_t k) { return memmap_node_item(m, page.nodes[k].id); };
    check("a box's item", at(2) >= 0 ? m.items[static_cast<size_t>(at(2))].name : "none", "FLASH");
    check("a gap's: none", at(1) == -1);
    check("its tables", has(page.details, "| [FLASH](/w/board.memmap#L8) | 0x20400000 to 0x2047FFFF | 98K of 512K (19%) | rx | SPI flash |"));
    const char* const kClash = "region A at 0x1000 size 8K\nregion B at 0x2000 size 8K\nsection .one in A size 9K\n";
    const DiagramPage bad = memmap_page(memmap_parse(kClash), kClash, "");
    check("what is wrong drawn too", diagram_tab_draw(bad, 0, -1, st, &d, &placed, &err, &geo));
    check("as boxes", bad.nodes.size() == 6 && has(bad.nodes[2].about, "does not fit") && has(bad.nodes[3].about, "overlap: A and B \xC2\xB7 0x00002000 to 0x00002FFF \xC2\xB7 4K"));
    check("and in words, by the line", std::ranges::any_of(d.items, [](const DiagramItem& i) { return i.text == "line 2: A and B overlap: 4K from 0x00002000"; }));
    check("no map", diagram_make("memmap \"x\"\nregion Q\n", st, &d, &err, &geo) == kDiagramError && err == "line 2: Q needs an address: at 0x20000000");
}

}  // namespace

int main(int argc, char** argv) {
    const std::vector<std::string> a(argv + 1, argv + argc);
    if (a.size() == 4 && a[0] == "--write") {
        const MemMap m = memmap_parse(file(a[1]));
        std::ofstream(a[2]) << memmap_ld(m, "map");
        std::ofstream(a[3]) << memmap_header(m, "map", "map.h");
        return failed != 0;
    }
    if (a.size() == 2 && a[0] == "--new") return std::printf("%s", memmap_starter(*memmap_target(a[1]), "New").c_str()) < 0;
    if (a.size() == 3 && a[0] == "--read") {
        std::vector<std::string> left;
        std::ofstream(a[2]) << memmap_text(memmap_from_ld(file(a[1]), &left));
        return failed != 0 || !left.empty();
    }
    if (a.empty()) return 2;
    reading();
    wrong();
    writing();
    scripts(a[0]);
    editing();
    drawing();
    if (failed) std::fprintf(stderr, "%d failed\n", failed);
    return failed != 0;
}
