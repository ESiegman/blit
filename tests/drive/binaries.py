"""The binary inspector (src/editor/bininspect.*, src/app/appbinary.cpp): a
program, a library, an object file or an archive opened, its tabs gone
between, the commands that lead to each, its bytes with a struct laid over
them, and two compared. The files are tests/binaries' (ELF and Mach-O, for
x86-64, Arm and RISC-V), so no compiler is needed; the instructions are
looked at where an LLVM objdump is. What each reader makes of its format
is tests/binfile_test.cpp's, what each tab shows tests/bininspect_test.cpp's.
"""

import os
import re
import shutil
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
# The page's first line, by the machine's key for it.
TOP = "key:cmd+Up;" if sys.platform == "darwin" else "key:ctrl+Home;"


def setup(t, *names):
    t.init(INIT)
    p = t.path("b")
    os.makedirs(p, exist_ok=True)
    for f in names + ("prog.c",):
        shutil.copy(os.path.join(t.here, "binaries", f), p)
    return p


def page(b):
    """The page in front: its lines under the tabs and the keys."""
    return b.one("bindump").split("|")[3:]  # (a hex row's own bars come as \u00a6)


def tab(b):
    """The inspector's tab in front, by the keys it says."""
    keys = b.one("bindump").split("|")[1].strip()
    for name, start in (("Overview", "Enter opens a library"), ("Sections", "Enter its bytes"), ("Hex", "n p the next"), ("Symbols", "Enter its source"),
                        ("Debug info", "Enter opens and shuts \u00b7 o its types"), ("Contents", "Enter opens and shuts \u00b7 e takes"), ("Size", "Enter opens and shuts"),
                        ("Instructions", "Enter the line's source"), ("ABI", "c an older build"), ("Compare", "c "), ("Checksums", "a a range"), ("Parts", "Enter where it was found")):
        if keys.startswith(start):
            return name
    return keys


def go_to(lines, start):
    """The keys that put the cursor on the page's line that starts so."""
    n = [i for i, l in enumerate(lines) if l.startswith(start)][0]
    return TOP + "key:Down;" * (n + 3)


def test_a_program(t):
    p = setup(t, "prog-x64.elf", "libhelp.so")
    b = t.blit(p + "/prog.c", size="1600x900", cwd=p)
    try:
        b("open:" + p + "/prog-x64.elf;settle")
        t.check("its tabs", re.sub(r"\s+", " ", b.one("bindump").split("|")[0]).strip(), "1 Overview 2 Sections 3 Hex 4 Symbols 5 Size 6 Instructions 7 Compare 8 ABI 9 Debug info 0 Contents Checksums Parts")
        lines = page(b)
        t.check("what it is", lines[0], "prog-x64.elf \u00b7 ELF \u00b7 executable, at any address \u00b7 x86-64 \u00b7 7.4 KB in memory \u00b7 5.9 KB file \u00b7 entry 0x00001612")
        t.check("the library it needs, found beside it as its run path says", [l for l in lines if "libhelp" in l], ["  libhelp.so  " + p + "/libhelp.so"])
        strip = b.one("bindump:strip").split(" | ")
        t.check("its sections in the strip, by how random each is", [re.sub(r"\d+", "#", s) for s in strip if s.split()[0] in (".text", ".bss")], [".text # heat #", ".bss # zeroed"])
        # (The mouse on a section in the strip, and off it.)
        b("key:2;settle;frame")
        b("mouse:" + b.one("bindump:at:.rodata") + ";frame")
        t.check("under the mouse: which section, and how random its bytes are there", re.sub(r"0x\w+|\d+(\.\d+)?", "#", b.one("bindump:says")), ".rodata  #  # B  \u00b7  at +#: # bits a byte, nearly all the same")
        b("mouse:5,5;frame")
        t.check("off it", b.one("bindump:says"), "nothing")
        b("command:Show a tab of the binary inspector\u2026;text:symb;key:Return;settle;frame")
        t.check("a tab picked from the list", tab(b), "Symbols")
        b("open:" + p + "/prog.c;settle;command:Show a tab of the binary inspector\u2026;key:ctrl+U;text:" + p + "/prog-x64.elf;key:Return;settle;binwait:Sections;text:instr;key:Return;settle;frame")
        t.check("with another file in front: one asked for, then its tab", tab(b), "Instructions")
        b("key:1;settle;frame")
        # (A press on a section in the strip, then the tabs by their keys.)
        b("bindump:click:.text;frame")
        t.check("a section pressed: its line", (tab(b), b.one("bindump:strip").count(" chosen")), ("Hex", 1) if tab(b) == "Hex" else ("Sections", 1))
        went = []
        for k in "1234567890":
            b("key:" + k + ";settle;frame")
            went.append(tab(b))
        t.check("1 to 0: each tab", went, ["Overview", "Sections", "Hex", "Symbols", "Size", "Instructions", "Compare", "ABI", "Debug info", "Contents"])
        b("key:Tab;settle;frame")
        t.check("Tab: the one past the tenth", tab(b), "Checksums")
        b("key:Tab;settle;frame;key:Tab;frame")
        t.check("Tab: round to the first", tab(b), "Overview")
        b("key:shift+Tab;frame")
        t.check("Shift+Tab: back", tab(b), "Parts")
        b("key:4;settle;frame")
        lines = page(b)
        t.check("a symbol needed, and the library that gives it", [re.sub(r"\s+", " ", l).strip() for l in lines if l.startswith("  help ")], ["help needed global libhelp.so"])
        b(go_to(lines, "  add_up ") + "key:Return;settle;frame")
        t.check("Enter on a function: its source", re.search(r"^prog\.c \|.* Ln 11,", b.one("statusdump")) is not None, True)
        b("open:" + p + "/prog-x64.elf;settle;frame")
        t.check("opened again: the tab there is, where it was", (b.one("tabsdump"), tab(b)), ("prog.c | prog-x64.elf", "Symbols"))
        b(go_to(page(b), "  help ") + "key:Return;settle;frame")
        t.check("Enter on the one needed: its library", (b.one("tabsdump"), page(b)[0].split(" \u00b7 ")[:3]), ("prog.c | prog-x64.elf | libhelp.so", ["libhelp.so", "ELF", "shared library"]))
    finally:
        b.close()


def test_closed_lets_go(t):
    # A closed inspector keeps nothing of the file it read.
    p = setup(t, "prog-x64.elf")
    got = t.once("open:%s/prog-x64.elf;settle;bindump:kept;command:Close the tab;frame;bindump:kept" % p, p + "/prog.c", cwd=p)
    t.check("closed, it is let go of", [l for l in got if " kept" in l], ["1 file kept", "0 files kept"])


def test_other_formats(t):
    # A Mach-O and a RISC-V firmware with its linker's map, an archive's
    # member, and a file for two processors: the same tabs.
    p = setup(t, "prog-arm64.macho", "prog-rv32.elf", "prog-rv32.map", "libprog.a", "help-universal.o")
    b = t.blit(p + "/prog.c", size="1600x900", cwd=p)
    try:
        b("open:" + p + "/prog-arm64.macho;settle")
        t.check("a Mach-O", page(b)[0].split(" \u00b7 ")[1:4], ["Mach-O", "executable, at any address", "AArch64"])
        b("key:4;settle;frame")
        t.check("its symbols, those needed by library", [re.sub(r"\s+", " ", l).strip() for l in page(b) if l.startswith("  puts ")], ["puts needed global /usr/lib/libSystem.B.dylib"])
        if shutil.which("llvm-objdump"):
            b(go_to(page(b), "  start ") + "key:d;settle;frame")
            code = page(b)
            t.check("its instructions", (tab(b), code[0].split("  ")[0], any(re.search(r"\tstp\t", l) for l in code)), ("Instructions", "start", True))
        b("open:" + p + "/prog-rv32.elf;settle;key:5;settle;frame")
        t.check("a RISC-V firmware's sizes, by its map", page(b)[1], "from prog-rv32.map (LLD map)")
        t.check("the treemap beside them", re.sub(r" [1-9]\d*x\d+", " #", b.one("bindump:boxes")), "all | 0x80000000 # | 0x20000000 #")
        b("bindump:click:.rodata;frame")
        t.check("a box pressed: into it", b.one("bindump:boxes").split(" | ")[0], "0x80000000/.rodata")
        b("open:" + p + "/libprog.a;settle")
        b(go_to(page(b), "  prog.o ") + "key:Return;settle;frame")
        t.check("an archive's member, in an inspector of its own", (b.one("tabsdump").split(" | ")[-1], page(b)[0].split(" \u00b7 ")[1:3]), ("libprog.a(prog.o)", ["ELF", "object"]))
        b("open:" + p + "/help-universal.o;settle")
        t.check("a file for two processors", [l.split()[0] for l in page(b) if l.endswith("  Mach-O")], ["x86-64", "AArch64"])
    finally:
        b.close()


def test_what_each_byte_is(t):
    # The size by section, source file, symbol and template, against another
    # build; the debug information, its variables' bytes and functions'
    # sources. (One program by two compilers: tests/debuginfo.)
    t.init(INIT)
    p = t.path("d")
    shutil.copytree(os.path.join(t.here, "debuginfo"), p)
    b = t.blit(p + "/shapes.cpp", size="1600x900", cwd=p)
    try:
        b("open:" + p + "/gcc5.elf;settle;key:5;settle;frame")
        t.check("the memory's regions first", (tab(b), page(b)[1]), ("Size", "from gcc5.elf (ELF)"))
        went = []
        for _ in range(4):
            b("key:b;settle;frame")
            went.append((page(b)[0], page(b)[1]))
        t.check("each way adds up to the file", went, [("13.8 KB in the file \u00b7 928 B in memory", "by " + w) for w in ("section", "source file", "symbol", "template")])
        t.check("a template's copies together", [l.split("  ")[-1] for l in page(b) if "shop::Ring" in l], ["\u25b8 shop::Ring<\u2026>"])
        b("key:c;settle;frame;key:ctrl+U;text:" + p + "/gcc4.elf;key:Return;settle;key:b;settle;key:b;settle;frame")
        t.check("against another build", (page(b)[1], [re.sub(r"\s+", " ", l).strip() for l in page(b) if ".debug_loc " in l]), ("by section, compared with gcc4.elf", ["\u2212197 B \u25b8 .debug_loc (gone)"]))
        b("key:9;settle;frame")
        t.check("what each file added", (tab(b), [l.split()[-1] for l in page(b) if l.startswith("\u25b8")]), ("Debug info", ["shapes.cpp", "scale.cpp"]))
        b("key:v;key:v;frame")
        b(go_to(page(b), "  0x00402020 ") + "key:x;settle;frame")
        t.check("a variable's bytes", (tab(b), [l[:21] for l in page(b) if l.startswith("00402020")]), ("Hex", ["00402020  01 00 00 00"]))
        b("key:9;key:v;frame")
        b(go_to(page(b), "\u25b8 0x0040031f ") + "key:Return;settle;frame")
        t.check("a function's own", [re.split(r"\s{2,}", l.strip())[:4] for l in page(b) if l.startswith("      variable")], [["variable", "wide", "const int", "rax"]])
        b(go_to(page(b), "\u25be 0x0040031f ") + "key:g;settle;frame")
        t.check("its source", re.search(r"^scale\.cpp \|.* Ln 6,", b.one("statusdump")) is not None, True)
    finally:
        b.close()


def test_the_commands(t):
    # The commands there were for each of its tabs, from a program in front
    # and from a source file.
    p = setup(t, "prog-x64.elf", "prog-rv32.elf", "prog-rv32.map", "cxx-x64.o")
    b = t.blit(p + "/prog.c", size="1600x900", cwd=p)
    try:
        b("command:Inspect an ELF file;key:ctrl+U;text:" + p + "/prog-rv32.elf;key:Return;settle;frame")
        t.check("Inspect a binary (by the name it had)", (b.one("tabsdump"), tab(b)), ("prog.c | prog-rv32.elf", "Overview"))
        b("command:Open the file as hex;settle;frame")
        t.check("Open the file as hex: the whole file", (tab(b), page(b)[4].split("  ")[0], [l for l in page(b) if l.startswith("00000000  ")][0][:22]), ("Hex", "The whole file", "00000000  7f 45 4c 46  "[:22]))
        b("command:Find bytes in the hex view\u2026;key:ctrl+U;text:7f 'ELF' ??;key:Return;settle;frame")
        t.check("Find bytes: at its start", any("Found at 0x0" in l for l in b("toastdump")), True)
        b("command:Find the next bytes in the hex view;settle;frame")
        t.check("and again: only there", any("searched on from the start" in l for l in b("toastdump")), True)
        b("command:Show where the bytes are;settle;frame")
        t.check("Show where the bytes are", (tab(b), page(b)[1]), ("Size", "from prog-rv32.map (LLD map)"))
        b("command:Compare the firmware image with another build\u2026;settle;frame;key:ctrl+U;text:" + p + "/prog-x64.elf;key:Return;settle;frame")
        t.check("Compare the firmware image", (tab(b), page(b)[0].split("  ")[0], page(b)[2]), ("Compare", "prog-rv32.elf \u21c4 prog-x64.elf", "Not for the same processor"))
        b("open:" + p + "/cxx-x64.o;settle;command:Compare two builds' sizes\u2026;settle;frame;key:ctrl+U;text:" + p + "/prog-x64.elf;key:Return;settle;frame")
        t.check("Compare two builds' sizes: the one in front, with the older", (tab(b), page(b)[0].split("  ")[0]), ("Compare", "cxx-x64.o \u21c4 prog-x64.elf"))
    finally:
        b.close()
    # (One that says it is an ELF and is not: said, and its bytes to be had.)
    with open(p + "/broken.elf", "wb") as f:
        f.write(b"\x7fELF" + bytes(12))
    out = t.once("settle;bindump;command:Open the file as hex;frame;tabsdump", p + "/broken.elf", size="1600x900")
    t.check("a damaged file: why, then its bytes", (out[-2], out[-1].split(" | ")[-1]), ("broken.elf: not an ELF this reads (its class or byte order)", "Hex: broken.elf"))
    # (One in front as text, written over since by what says it is an ELF and cannot be read as one: its bytes at once.)
    late = t.write("p/late.elf", "text\n")
    b = t.blit(late, size="1600x900", cwd=p)
    try:
        with open(late, "wb") as f:
            f.write(b"\x7fELF" + bytes(12))
        out = b.one("command:Open the file as hex;settle;frame;tabsdump")
        t.check("a damaged file in front as text: its bytes", out.split(" | "), ["late.elf", "Hex: late.elf"])
    finally:
        b.close()
    # (A program given on the command line, in place of the empty tab.)
    out = t.once("settle;binwait:Sections;tabsdump;bindump", p + "/prog-x64.elf", size="1600x900")
    t.check("blit prog-x64.elf", (out[0], out[1].split("|")[3].split(" \u00b7 ")[0]), ("prog-x64.elf", "prog-x64.elf"))


def test_a_struct_in_every_view(t):
    """One struct with an array, bit-fields and padding over the same bytes in
    the inspector, the hex view and a selection: one list, and ~ swaps the
    byte order in each."""
    p = setup(t, "prog-rv32.elf")
    with open(p + "/prog-rv32.elf", "rb") as f:
        bytes_ = f.read()[0x10:0x30]
    text = t.write("b/sel.txt", " ".join("%02x" % c for c in bytes_) + "\n")
    t.write("b/rec.h", "struct rec {\n    u8 tag;\n    u16 v[3];\n    u32 mode : 3;\n    u32 step : 9;\n    u64 len;\n};\n")

    def want(order):
        n = lambda a, b: int.from_bytes(bytes_[a:b], order)
        v = ", ".join("0x%04x (%d)" % (n(i, i + 2), n(i, i + 2)) for i in (2, 4, 6))
        bits = [bytes_[8 + i // 8] >> (i % 8 if order == "little" else 7 - i % 8) & 1 for i in range(12)]
        of = lambda b: sum(x << i for i, x in enumerate(b if order == "little" else b[::-1]))
        hexed = lambda a, b: " ".join("%02x" % c for c in bytes_[a:b])
        return ["+0x0000    u8       tag        0x%02x (%d)" % (bytes_[0], bytes_[0]), "+0x0001    1 byte   (padding)  " + hexed(1, 2), "+0x0002    u16[3]   v          {%s}" % v,
                "+0x0008.0  u32:3    mode       0x%x (%d)" % (of(bits[:3]), of(bits[:3])), "+0x0008.3  u32:9    step       0x%03x (%d)" % (of(bits[3:]), of(bits[3:])),
                "+0x000a    6 bytes  (padding)  " + hexed(10, 16), "+0x0010    u64      len        0x%016x (%d)" % (n(16, 24), n(16, 24))]
    want_both = (want("little"), want("big"))
    swap = "key:shift+`;settle;frame;"

    def rows(lines):
        return [l.strip() for l in lines if l.strip().startswith("+0x")]
    b = t.blit(p + "/prog.c", size="1600x900", cwd=p)
    try:
        b("workdir:" + p + ";open:" + p + "/prog-rv32.elf;settle;key:3;frame;key:w;frame;key:a;frame;text:0x10;key:Return;frame;key:o;frame;text:rec;key:Return;settle;frame")
        first = rows(page(b))
        b(swap)
        t.check("the inspector, and ~", (first, rows(page(b))), want_both)
        b("command:Take the struct off the bytes;settle;frame;key:cmd+I;frame")
        t.check("its bytes as numbers too, in the order last read", [" ".join(l.split()) for l in b.one("hoverdump:text").split(" / ")[:4]][0::3], ["at 0x10, read big-endian (~ swaps the order)", "16-bit 0x%04x 0x%04x" % (int.from_bytes(bytes_[:2], "big"), int.from_bytes(bytes_[:2], "little"))])
        b("key:Escape;key:e;settle;frame;command:Lay a C struct over the bytes\u2026;text:rec;key:Return;cppwait;frame")
        first = rows(b.one("command:Go to the split on the right;lsptext").split(" / "))
        over = b.one("command:Go to the split on the left;" + swap + "hexoverlay")
        t.check("the hex view, and ~ over its bytes", (first, rows(b.one("command:Go to the split on the right;lsptext").split(" / "))), want_both)
        t.check("its notes swapped with them", "len=0x%016x" % int.from_bytes(bytes_[16:24], "big") in over, True)
        b("open:" + text + ";settle;command:Select all;command:Decode the selected bytes as a C struct\u2026;text:rec;key:Return;cppwait;frame")
        first = rows(b.one("lsptext").split(" / "))
        t.check("a selection, and ~", (first, rows(b.one(swap + "lsptext").split(" / "))), want_both)
    finally:
        b.close()


def test_its_bytes(t):
    # The Hex tab: an address, a symbol, a struct of the project's laid over
    # the bytes, and a byte gone to in the hex view, changed, and read again.
    p = setup(t, "prog-rv32.elf")
    t.write("b/head.h", "struct head {\n    uint8_t tag;\n    uint8_t n;\n    uint16_t rest;\n    size_t used;\n};\n")
    b = t.blit(p + "/prog.c", size="1600x900", cwd=p)
    try:
        b("workdir:" + p + ";open:" + p + "/prog-rv32.elf;settle;key:3;frame;key:a;frame;text:kTable;key:Return;frame")
        row = [l for l in page(b) if l.startswith("80001004")][0]
        t.check("a symbol gone to: its bytes, its name beside them", (row[:27], row.endswith("\u00a6  kTable")), ("80001004  07 01 02 03 00 00", True))
        b("key:o;frame;text:head;key:Return;settle;frame")
        lines = page(b)
        t.check("a struct over them", [l for l in lines if l.startswith("struct ") or l.startswith("  +")],
                ["struct head at 0x80001004 (8 bytes, 32-bit)", "  +0x0000  uint8_t   tag   0x07 (7)", "  +0x0001  uint8_t   n     0x01 (1)", "  +0x0002  uint16_t  rest  0x0302 (770)", "  +0x0004  size_t    used  0x00000000 (0)"])
        t.check("and beside its row", [l for l in lines if l.startswith("80001004")][0].endswith("\u00a6  tag=0x07  n=0x01  rest=0x0302  used=0x00000000"), True)
        b("key:u;frame")
        t.check("u: taken off", any(l.startswith("struct ") for l in page(b)), False)
        b("key:e;settle;frame")
        t.check("e: that byte in the hex view", re.search(r"^Hex: prog-rv32\.elf \| Ln 513, Col 23 ", b.one("statusdump")) is not None and "|00002000  2a 00 00 00 07 01 02 03 " in b.one("fwdump"), True)
        with open(p + "/prog-rv32.elf", "r+b") as f:
            data = f.read()
            f.seek(data.index(bytes([7, 1, 2, 3])))
            f.write(b"\x99")
        b("open:" + p + "/prog-rv32.elf;settle;frame;key:r;settle;frame")
        t.check("r: read again, on the same tab", (tab(b), [l for l in page(b) if l.startswith("80001004")][0][:13]), ("Hex", "80001004  99 "))
    finally:
        b.close()
