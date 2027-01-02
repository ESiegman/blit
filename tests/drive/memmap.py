"""The memory-map designer (src/app/appmemmap.cpp, src/editor/memmap.cpp): a
new map made and drawn, regions and sections added, changed, moved and
taken out with the picture's keys, what overlaps or does not fit marked;
its linker script and C header written, not over a file that is someone's
own unasked; linker scripts read back into maps. What is written links
with GNU ld for an Arm chip and a RISC-V soft core, and a script read in and
written again links to the same bytes at the same addresses.
"""

import os
import re
import shutil
import subprocess

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
SHOWN = ";diagramwait;frame"
DRAW = "command:Draw the memory map" + SHOWN + ";command:Go to the split on the right"
WRITE = "command:Write the memory map's linker script and C header;settle"
TOOLS = {
    "arm": (("arm-none-eabi-",), ["-mcpu=cortex-m4", "-mthumb"], []),
    "riscv": (("riscv64-elf-", "riscv64-unknown-elf-", "riscv-none-elf-"), ["-march=rv32i", "-mabi=ilp32"], ["-m", "elf32lriscv"]),
}

BOARD = """memmap "Board"
region FLASH rx at 0x08000000 size 64K
region RAM rwx at 0x20000000 size 16K
device UART at 0x40002000 size 4K
section .text in FLASH size 40K
section .data in RAM from FLASH size 1K
section .bss in RAM size 2K
"""

# Startup code by the header's names, and something in each section.
START = """#include "board.h"
int counter = 5;
int zero[16];
const char words[] = "read only";
static void ctor(void) { zero[0]++; }
__attribute__((section(".init_array"), used)) static void (*const up)(void) = ctor;
void run(void) {
    for (volatile char *d = __data_start, *s = __data_load; d < __data_end;) *d++ = *s++;
    for (volatile char *d = __bss_start; d < __bss_end;) *d++ = 0;
    counter += zero[3] + words[1] + (int)(MEM_RAM_ORIGIN + MEM_STACK_SIZE);
    for (;;) {}
}
#ifdef __riscv
__asm__(".section .init,\\"ax\\"\\n.globl _start\\n_start:\\n.option push\\n.option norelax\\nla gp, __global_pointer$\\n.option pop\\nla sp, __stack_end\\nj run\\n");
#else
void Reset_Handler(void) { run(); }
__attribute__((section(".isr_vector"), used)) const void *const vectors[2] = {__stack_end, (void *)Reset_Handler};
#endif
"""

# For the scripts read in: only what every script has.
PLAIN = """int counter = 5, zero[16];
const char words[] = "read only";
void _start(void) { counter += zero[3] + words[1]; }
void Reset_Handler(void) { _start(); }
__attribute__((section(".init"), used)) int first = 1;
__attribute__((section(".isr_vector"), used)) void (*const vectors[])(void) = {Reset_Handler};
"""


def setup(t):
    t.init(INIT)
    os.makedirs(t.path("w"), exist_ok=True)
    return t.path("w")


def read(path):
    with open(path) as f:
        return f.read()


def boxes(out):
    """Of a diagram tab's dump: each box, the chosen one after >."""
    return [l.strip().split(": ", 1)[-1] if not l.startswith("> ") else "> " + l.split(": ", 1)[-1] for l in out if (l.startswith("  ") or l.startswith("> ")) and " · " in l]


def names(out):
    return " | ".join(re.sub(r"^(nothing here).*", r"\1", b.split(" · ")[0].split(" (")[0] + " " + b.split(" · ")[2].split(" (board")[0]) for b in boxes(out))


def said(b, script):
    """The last of the messages on show after the script, that of a drawing's checks aside."""
    return [l for l in b(script + ";toastdump") if "(memory map):" not in l][-1].split(" [")[0].strip().removeprefix("blit: ")


def asked(typed):
    """The question's line typed anew, and Return."""
    return ";key:cmd+a;text:%s;key:Return;settle" % typed.replace(";", "\\;")


def tools(t, target):
    prefixes, cflags, ldflags = TOOLS[target]
    for p in prefixes:
        if shutil.which(p + "gcc") and shutil.which(p + "ld"):
            return p, cflags, ldflags
    t.skip("no " + " nor ".join(p + "gcc" for p in prefixes))


def linked(t, target, d, source, script, out):
    """The source linked by the script: its sections, their loads and its symbols, and its bytes."""
    p, cflags, ldflags = tools(t, target)
    t.write("w/%s.c" % out, source)
    for lib in ("libc.a", "libm.a", "libgcc.a"):  # a vendor's script names them
        t.write("w/" + lib, "!<arch>\n")
    for cmd in (
        [p + "gcc", *cflags, "-Os", "-ffreestanding", "-fno-builtin", "-ffunction-sections", "-fdata-sections", "-I" + d, "-c", out + ".c", "-o", out + ".o"],
        [p + "ld", *ldflags, "-L.", "-T", script, out + ".o", "-o", out + ".elf"],
        [p + "objcopy", "-O", "binary", "-j", ".data", out + ".elf", out + ".bin"],
    ):
        r = subprocess.run(cmd, cwd=d, capture_output=True, text=True)
        if r.returncode:
            return {"failed": " ".join(cmd[:1]) + ": " + r.stderr.strip()}
    heads = subprocess.run([p + "objdump", "-h", out + ".elf"], cwd=d, capture_output=True, text=True).stdout
    syms = subprocess.run([p + "nm", "-n", out + ".elf"], cwd=d, capture_output=True, text=True).stdout
    data = subprocess.run([p + "objdump", "-s", out + ".elf"], cwd=d, capture_output=True, text=True).stdout
    rows = [l.split() for l in heads.splitlines() if l.strip()[:1].isdigit()]
    return {
        "at": {r[1]: (int(r[3], 16), int(r[4], 16), int(r[2], 16)) for r in rows if int(r[3], 16) or r[1] in (".init", ".text")},
        "symbols": {l.split()[2]: int(l.split()[0], 16) for l in syms.splitlines() if len(l.split()) == 3},
        "all": syms + "\n".join(data.splitlines()[2:]),
    }


def test_new_and_linked(t):
    """A new map for each kind of processor: made, drawn, written, and linked with the compiler's own ld."""
    d = setup(t)
    for target, label, rom, ram in (("arm", "Arm microcontroller", 0x08000000, 0x20000000), ("riscv", "RISC-V soft core", 0, 0x80000000)):
        for f in ("board.memmap", "board.ld", "board.h"):
            if os.path.exists(d + "/" + f):
                os.remove(d + "/" + f)
        b = t.blit(size="1500x1000", cwd=d)
        b("workdir:%s;frame;command:New memory map\u2026;text:%s;key:Return;settle%s%s" % (d, label.split()[0], asked(d + "/board.memmap"), SHOWN))
        t.check("%s: made" % target, read(d + "/board.memmap").splitlines()[:2], ['memmap "board"', "target " + target])
        b(DRAW)
        got = b("diagramtab")
        t.check("%s: drawn, following its text" % target, [l for l in got if l.startswith(("tab ", "follows", "why"))], ["tab Memory map: board.memmap", "follows its file"])
        t.check("%s: written" % target, said(b, "key:w;settle"), "Wrote board.ld and board.h")
        link = linked(t, target, d, START, "board.ld", "a")
        t.check("%s: it links" % target, link.get("failed", ""), "")
        if "failed" in link:
            continue
        at, sym = link["at"], link["symbols"]
        first = ".isr_vector" if target == "arm" else ".init"
        t.check("%s: the first thing where the processor starts" % target, at[first][0], rom)
        t.check("%s: data in RAM, loaded after the program" % target, (at[".data"][0], at[".data"][1] == sym["__data_load"], rom < at[".data"][1] < rom + 0x1000), (ram, True, True))
        t.check("%s: the stack at the end of RAM" % target, sym["__stack_end"] - ram, 128 * 1024 if target == "arm" else 32 * 1024)


def test_changed_in_the_picture(t):
    """Sections and regions added, changed, moved and taken out with the picture's keys: each an edit of the text."""
    d = setup(t)
    t.write("w/board.memmap", BOARD)
    b = t.blit(d + "/board.memmap", size="1500x1000")
    got = b(DRAW + ";diagramtab")
    t.check("drawn: each region, what is in it, what is free", names(got),
            "FLASH 41K of 64K (64%) | .text 40K | .data 1K | free 23K | nothing here | RAM 3K of 16K (19%) | .data 1K | .bss 2K | free 13K | nothing here | UART 4K")
    text = lambda: b("command:Go to the split on the left;docdump:99;command:Go to the split on the right")  # noqa: E731
    lines = lambda: [l[2:].replace("|", "").rstrip() for l in text()[1:] if l.strip("> |")]  # noqa: E731
    b("key:j" + ";key:j" * 5)
    t.check("a region chosen", [x for x in boxes(b("diagramtab")) if x.startswith(">")][0][:9], "> RAM (rw")
    t.check("a section is offered in it", "section .name in RAM size 4K" in b.one("key:a;finddump"), True)
    b("key:Escape;key:a" + asked("section .dma in RAM size 12K align 32") + SHOWN)
    t.check("added after the others", lines()[-1], "section .dma in RAM size 12K align 32")
    t.check("free room gone down", "free 1K" in names(b("diagramtab")), True)
    b("key:r" + asked("region RAM2 rwx at 0x20003000 size 8K") + SHOWN)
    out = b("diagramtab")
    t.check("a region over another: marked", [x for x in boxes(out) if "overlap" in x], ["overlap: RAM and RAM2 · 0x20003000 to 0x20003FFF · 4K (board.memmap:4)"])
    t.check("a mistake is not put in", "Not added: Q needs an address: at 0x20000000)" in b.one("key:r" + asked("region Q rwx") + ";finddump"), True)
    b("key:Escape")
    n = len(boxes(out))
    b("key:Escape" + ";key:j" * n)
    while ".bss" not in ([x for x in boxes(b("diagramtab")) if x.startswith(">")] or [""])[0]:
        b("key:k")
    b("key:c" + asked("section .bss in RAM size 14K") + SHOWN)
    out = b("diagramtab")
    t.check("changed: it does not fit, marked", [x.split(" · ")[0] + " " + x.split(" · ")[2].split(" (")[0] for x in boxes(out) if "does not" in x], ["does not fit 11K"])
    t.check("not written while it does not", said(b, "key:w;settle"), "Not written: line 9: RAM is too small by 11K")
    t.check("no file made", os.path.exists(d + "/board.ld"), False)
    b("key:Escape;key:shift+K" + SHOWN)  # (back from the Problems tab)
    t.check("moved before the one above", [l.split()[1] for l in lines() if l.startswith("section")], [".text", ".bss", ".data", ".dma"])
    t.check("still the one chosen", "> .bss" in "\n".join(boxes(b("diagramtab"))), True)
    b("key:x" + SHOWN)
    t.check("taken out", [l.split()[1] for l in lines() if l.startswith("section")], [".text", ".data", ".dma"])
    b("command:Go to the split on the left;key:cmd+z" + SHOWN)
    t.check("undone in the text", [l.split()[1] for l in lines() if l.startswith("section")], [".text", ".bss", ".data", ".dma"])


def test_written(t):
    """The files written beside the map; one that is someone's own asked about; undone as one."""
    d = setup(t)
    t.write("w/board.memmap", BOARD)
    b = t.blit(d + "/board.memmap", size="1200x800")
    t.check("from the text", said(b, WRITE), "Wrote board.ld and board.h")
    ld = read(d + "/board.ld")
    t.check("a budget the link keeps to", 'ASSERT(SIZEOF(.text) <= 40K, ".text is larger than its 40K in the memory map")' in ld, True)
    t.check("the header", "#define MEM_UART_ORIGIN 0x40002000" in read(d + "/board.h"), True)
    t.check("again: nothing to do", said(b, WRITE), "board.ld and board.h are as the map says already")
    b("command:Undo the last change to files;settle")
    t.check("both taken back", [os.path.exists(d + "/board" + e) for e in (".ld", ".h")], [False, False])
    t.write("w/board.ld", "MEMORY { MINE : ORIGIN = 0, LENGTH = 1K }\n")
    t.check("one not blit's own: asked", "board.ld is there already, and blit did not write it. Write over it?" in b.one(WRITE + ";asked"), True)


def test_read_back(t):
    """Scripts of the kinds vendors write, read into a map and drawn; written again, they link the same."""
    d = setup(t)
    for target, name in (("arm", "stm32"), ("riscv", "softcore")):
        shutil.copy(os.path.join(t.here, "memmap", name + ".ld"), d)
        was = read(d + "/%s.ld" % name)
        b = t.blit(d + "/%s.ld" % name, size="1500x1000")
        got = b(DRAW + ";diagramtab")
        t.check("%s: a script drawn as it is" % name, got[0], "tab Memory map: %s.ld" % name)
        b("command:Go to the split on the left;command:Read a linker script into a memory map\u2026;settle" + asked(d + "/%s.memmap" % name) + SHOWN)
        t.check("%s: read into a map" % name, read(d + "/%s.memmap" % name).splitlines()[0], "memmap")
        t.check("%s: drawn" % name, "tab Memory map: %s.memmap" % name in b(DRAW + ";diagramtab"), True)
        t.write("w/%s.memmap" % name, read(d + "/%s.memmap" % name).replace("memmap\n", "memmap\nlinker again.ld\n", 1))
        b2 = t.blit(d + "/%s.memmap" % name, size="1200x800")
        b2(WRITE)
        t.check("%s: the script itself as it was" % name, read(d + "/%s.ld" % name) == was, True)
        one, two = linked(t, target, d, PLAIN, name + ".ld", "one"), linked(t, target, d, PLAIN, "again.ld", "two")
        t.check("%s: both link" % name, (one.get("failed", ""), two.get("failed", "")), ("", ""))
        t.check("%s: to the same places and bytes" % name, one == two, True)


def test_in_markdown(t):
    """A memmap block of a Markdown file, drawn in its preview."""
    d = setup(t)
    t.write("w/notes.md", "# Flash\n\n```memmap\nregion FLASH rx at 0x08000000 size 128K\nsection boot in FLASH size 16K\n```\n")
    t.write("w/bad.md", "# Flash\n\n```memmap\nregion FLASH rx\n```\n")
    show = "frame;mdpreview;frame;diagramwait;settle;frame;diagramwait;frame;mddump"
    t.check("a picture", sum(l.startswith("picture: diagram:") for l in t.blit(d + "/notes.md", size="1500x1000")(show)), 1)
    t.check("the mistake said under its code", "line 1: FLASH needs an address" in t.blit(d + "/bad.md", size="1500x1000").one(show), True)
