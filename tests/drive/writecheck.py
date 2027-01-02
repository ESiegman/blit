"""The one check before blit writes a file (src/app/writeaccess.hpp,
appfiletx.cpp; src/core/filewrite.cpp): each "Save as" of the manual given a
name that is taken asks the same question, whose no leaves the file as it is
and whose yes is taken back by one "Undo the last change to files"; a file
blit makes (a register map's header) is asked about only once somebody has
edited it, and the edited one comes back with one undo. A file with changes
not saved, a folder and a read-only file are refused before anything is
written. (Those that need a debugger, a board or MATLAB: debugbundle.py,
debug.py, serial.py, power.py, matlab.py, hostlogicrun.py; another machine:
remote.py.)
"""

import os
import re
import shutil
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
TOP = "key:cmd+Up;" if sys.platform == "darwin" else "key:ctrl+Home;"
UNDO = "command:Undo the last change to files;settle;frame"
TAKEN = "%s is there already, and blit has no record of writing it. Write over it?"
MINE = b"mine, and nobody else's\n"

DIAGRAM = "flowchart LR\n    a --> b\n"
WAVES = "$timescale 1ns $end\n$scope module top $end\n$var wire 1 ! clk $end\n$upscope $end\n$enddefinitions $end\n#0\n0!\n#5\n1!\n#10\n0!\n"
RDL = """addrmap uart {
    reg { field { sw = rw; hw = r; reset = 1; } en[0:0]; } ctrl @ 0x0;
    reg { field { sw = rw; hw = w; } irq[7:0]; } status @ 0x4;
};
"""
MAP = "memmap \"Board\"\nregion FLASH rx at 0x08000000 size 64K\nregion RAM rwx at 0x20000000 size 16K\nsection .text in FLASH size 40K\nsection .bss in RAM size 2K\n"
SCRIPT = "MEMORY\n{\n  FLASH (rx) : ORIGIN = 0x08000000, LENGTH = 64K\n  RAM (rwx) : ORIGIN = 0x20000000, LENGTH = 16K\n}\n"


def read(path):
    if not os.path.exists(path):
        return None
    with open(path, "rb") as f:
        return f.read()


def put(path, data=MINE):
    with open(path, "wb") as f:
        f.write(data)


def asks(t, b, what, path, save, question=None):
    """SAVE, to PATH, which is taken: asked about; no keeps it; yes, and one undo brings it back."""
    name = os.path.basename(path)
    put(path)
    b("answer:no;" + save)
    t.check(what + ": asked, Return being no", (b.last("asked"), b.last("askeddefault")), (question or TAKEN % name, "Cancel"))
    t.check(what + ": no leaves it", read(path), MINE)
    b("answer:yes;" + save)
    now = read(path)
    t.check(what + ": yes writes it", now not in (None, MINE), True)
    b(UNDO)
    t.check(what + ": back with one undo", read(path), MINE)
    t.check(what + ": nothing of blit's left beside it", [f for f in os.listdir(os.path.dirname(path)) if f.startswith(".blit-")], [])
    return now


def to(path):
    return "key:ctrl+U;text:%s;key:Return;settle;frame" % path


def test_diagrams(t):
    t.init(INIT)
    t.write("p/a.mmd", DIAGRAM)
    p = t.path("p")
    b = t.blit(p + "/a.mmd", size="1400x900", cwd=p)
    try:
        b("workdir:%s;frame;mdpreview;frame;diagramwait;command:Go to the split on the right;frame" % p)
        save = "command:Save the diagram as a picture or text\u2026;frame;%s;settle;frame"
        asks(t, b, "a diagram as an SVG", p + "/out.svg", save % to(p + "/out.svg"))
        asks(t, b, "as a PNG", p + "/out.png", save % to(p + "/out.png"))
        asks(t, b, "as text", p + "/out.mmd", save % to(p + "/out.mmd"))
        # At a document's end: what is there stays, so its question is its own; undone all the same.
        put(p + "/notes.md")
        b("answer:yes;" + save % to(p + "/notes.md"))
        t.check("at a document's end: asked its own way, and added", (b.last("asked"), read(p + "/notes.md").startswith(MINE + b"\n```mermaid\n")), ("Add the diagram at the end of notes.md?", True))
        b(UNDO)
        t.check("taken back", read(p + "/notes.md"), MINE)
    finally:
        b.close()


def test_a_table_and_waves(t):
    t.init(INIT)
    p = t.path("p")
    t.write("p/people.csv", "name,score\nada,3\nbo,4\n")
    t.write("p/w.vcd", WAVES)
    b = t.blit(p + "/people.csv", size="1400x900", cwd=p)
    try:
        b("workdir:%s;tablewait;frame" % p)
        now = asks(t, b, "a table's rows", p + "/out.csv", "command:Save the rows shown as CSV\u2026;%s;tablewait;frame;settle" % to(p + "/out.csv"))
        t.check("its rows", now, b"name,score\nada,3\nbo,4\n")
        b("open:%s/w.vcd;frame;wavewait;frame" % p)
        save = "command:Save the waves as CSV or a picture\u2026;%s;settle;frame"
        asks(t, b, "waves as CSV", p + "/waves.csv", save % to(p + "/waves.csv"))
        asks(t, b, "waves as a picture", p + "/waves.svg", save % to(p + "/waves.svg"))
    finally:
        b.close()


def test_a_profile_and_a_part_of_a_file(t):
    t.init(INIT)
    p = t.path("p")
    t.write("p/a.folded", "main;work 3\nmain;rest 1\n")
    shutil.copy(os.path.join(t.here, "nest", "router.bin"), p)
    b = t.blit(p + "/a.folded", size="1600x900", cwd=p)
    try:
        b("workdir:%s;profopen:%s/a.folded;frame" % (p, p))
        asks(t, b, "a profile", p + "/out.json", "command:Export the profile\u2026;%s;settle;frame" % to(p + "/out.json"))
        b("open:%s/router.bin;settle;command:Look inside the file\u2026;settle;frame" % p)
        rows = b.one("bindump").split("|")[3:]
        at = next(i for i, l in enumerate(rows) if "SquashFS" in l)
        b(TOP + "key:Down;" * (at + 3) + "frame")
        asks(t, b, "a part of a file", p + "/part.bin", "key:w;settle;%s" % to(p + "/part.bin"))
    finally:
        b.close()


def test_notes(t):
    t.init(INIT + 'blit.opt.notes.folder = "%s"\n' % t.path("Notes"))
    d = t.path("Notes")
    t.write("Notes/Own.md", "# Own\n\n```python\n6 * 7\n```\n")
    b = t.blit(d + "/Own.md", size="1200x800", cwd=d)
    try:
        b("frame;mdwait")
        asks(t, b, "a note as a notebook", d + "/Own.ipynb", "command:Export the note as a Jupyter notebook\u2026;key:Return;docwait;settle;frame")
        export = "command:Export to PDF;docwait;settle;frame"
        now = asks(t, b, "a PDF", d + "/Own.pdf", export, "Own.pdf is there already, and blit did not write it. Write over it?")
        # blit's own is written over without a word, and that too is undone.
        put(d + "/Own.pdf", now)
        b("open:%s/Own.md;frame;key:cmd+End;text:More;frame;%s" % (d, export))
        t.check("blit's own PDF: written over", (now[:5], read(d + "/Own.pdf") != now), (b"%PDF-", True))
        b(UNDO)
        t.check("and back", read(d + "/Own.pdf") == now, True)
    finally:
        b.close()


def test_the_editors_own(t):
    """Save as, over another file: asked in the same words, and that file brought back."""
    t.init(INIT)
    p = t.path("p")
    t.write("p/a.txt", "a's text\n")
    os.makedirs(t.path("trash"))
    env = {"BLIT_TRASH_DIR": t.path("trash"), "BLIT_STATE_DB": t.path("kept.db")}
    b = t.blit(p + "/a.txt", size="1200x800", cwd=p, env=env)
    try:
        b("workdir:%s;frame" % p)
        now = asks(t, b, "Save as", p + "/b.txt", "open:%s/a.txt;frame;command:Save as\u2026;key:ctrl+U;text:%s/b.txt;settle;key:Return;settle;frame" % (p, p))
        t.check("the tab's text", now, b"a's text\n")
        t.check("a.txt as it was", read(p + "/a.txt"), b"a's text\n")
        # One too large to be kept as text: by way of the Trash, and back out of it.
        large = b"mine\n" * (1 << 20)
        put(p + "/c.txt", large)
        out = b("open:%s/a.txt;frame;command:Save as\u2026;key:ctrl+U;text:%s/c.txt;settle;finddump;key:Return;settle;frame;asked;toastdump;statusdump" % (p, p))
        t.check("a large one written over", (read(p + "/c.txt")[:20], len(os.listdir(t.path("trash")))) if read(p + "/c.txt") != large else out, (b"a's text\n", 1))
        b(UNDO)
        t.check("a large one back with one undo", (read(p + "/c.txt") == large, sorted(f for f in os.listdir(p) if f.startswith("."))), (True, []))
        b("open:%s/a.txt;frame;command:Save as\u2026;key:ctrl+U;text:%s/b.txt;settle;key:Return;settle;frame" % (p, p))
        t.check("once more", read(p + "/b.txt"), b"a's text\n")
    finally:
        b.close()
    # Kept: undone by the next blit, which also knows what this one wrote.
    b = t.blit(p + "/a.txt", size="1200x800", cwd=p, env=env)
    try:
        out = b("workdir:%s;frame;%s;toastdump" % (p, UNDO))
        t.check("undone after blit has ended", read(p + "/b.txt") == MINE or out, True)
    finally:
        b.close()


def test_what_blit_keeps(t):
    """A workspace and a perspective of a name that is taken: the same question."""
    t.init(INIT)
    t.write("p/a.txt", "a\n")
    b = t.blit(t.path("p/a.txt"), size="1200x800")
    try:
        b("frame;folder:%s;frame;lua:blit.workspace.save('one');lua:blit.workspace.save('two');lua:blit.workspace.set('editor.tab_width', 5);lua:blit.perspective.save('wide');lua:blit.perspective.save('tall')" % t.path("p"))
        one, wide = [os.path.join(t.path("state"), "workspaces", *at) for at in (("one", "workspace"), ("two", "wide.perspective"))]
        was = read(one), read(wide)
        ask = "command:Save %s as\u2026;key:cmd+A;text:%s;key:Return;frame"
        b("answer:no;" + ask % ("perspective", "wide"))
        t.check("a perspective: asked", b.last("asked"), 'The perspective "wide" is there already, as blit wrote it. Write over it?')
        b("answer:no;" + ask % ("workspace", "one"))
        t.check("a workspace: asked", b.last("asked"), 'The workspace "one" is there already, as blit wrote it. Write over it?')
        t.check("no: both as they were", (read(one), read(wide)), was)
        b("answer:yes;lua:blit.layout.set({ panel = 'git' });frame;" + ask % ("perspective", "wide"))
        t.check("yes: another layout kept", read(wide) != was[1], True)
        b(UNDO)
        t.check("undone", read(wide), was[1])
    finally:
        b.close()


def test_a_generated_header(t):
    """A register map's header: written again without a word, asked about once it is edited, and that back with one undo."""
    t.init(INIT)
    p = t.path("p")
    t.write("p/uart.rdl", RDL)
    header = p + "/uart_regs.h"
    write = "command:Write the register map as a C header;settle;frame"
    b = t.blit(p + "/uart.rdl", size="1400x900", cwd=p)
    try:
        b("workdir:%s;frame;command:Open a register map\u2026;frame;key:Return;frame;settle" % p)
        b(write)
        first = read(header)
        t.check("written, with blit's line and a sum", bool(re.search(rb"Written by blit from uart's register map\. \(sum [0-9a-f]{8}\) \*/", first or b"")), True)
        b("answer:no;" + write)
        t.check("again: as it is, and nothing asked", (b.last("asked"), b.last("toastdump"), read(header)), ("nothing asked", b.last("toastdump"), first))
        edited = first + b"#define MY_OWN 1\n"
        put(header, edited)
        b("answer:no;" + write)
        t.check("edited: asked", (b.last("asked"), b.last("askeddefault")), ("uart_regs.h is there already, and has changed since blit wrote it. Write over it?", "Cancel"))
        t.check("no leaves it", read(header), edited)
        b("answer:yes;" + write)
        t.check("yes writes it as it was", read(header), first)
        b(UNDO)
        t.check("the edited one back with one undo", read(header), edited)
        # Another program's, and one of a blit of before the sums.
        put(header)
        b("answer:no;" + write)
        t.check("another's: asked", b.last("asked"), "uart_regs.h is there already, and blit did not write it. Write over it?")
        put(header, re.sub(rb" \(sum [0-9a-f]{8}\)", b"", first))
        b("answer:no;" + write)
        t.check("one that says the same but for the sum: nothing to ask", b.last("asked"), "nothing asked")
        # The register map changed: blit's own header follows it without a question.
        put(header, first)
    finally:
        b.close()
    t.write("p/uart.rdl", RDL.replace("status @ 0x4", "status @ 0x8"))
    b = t.blit(p + "/uart.rdl", size="1400x900", cwd=p)
    try:
        b("workdir:%s;frame;command:Open a register map\u2026;frame;key:Return;frame;settle;answer:no;%s" % (p, write))
        t.check("the map changed: written, nothing asked", (b.last("asked"), read(header) != first), ("nothing asked", True))
    finally:
        b.close()
    # A project with a header that a blit of before the sums wrote, from a map that has changed since.
    t.write("q/uart.rdl", RDL)
    put(t.path("q/uart_regs.h"), re.sub(rb" \(sum [0-9a-f]{8}\)", b"", first).replace(b"0x", b"0X", 1))
    b = t.blit(t.path("q/uart.rdl"), size="1400x900", cwd=t.path("q"))
    try:
        b("workdir:%s;frame;command:Open a register map\u2026;frame;key:Return;frame;settle;answer:no;%s" % (t.path("q"), write))
        t.check("one with no sum: asked", b.last("asked"), TAKEN % "uart_regs.h")
    finally:
        b.close()


def test_a_memory_map(t):
    """Two files as one change: both named in one question, both back with one undo; a map read from a script."""
    t.init(INIT)
    p = t.path("p")
    t.write("p/board.memmap", MAP)
    b = t.blit(p + "/board.memmap", size="1200x800", cwd=p)
    try:
        put(p + "/board.ld"), put(p + "/board.h")
        write = "command:Write the memory map's linker script and C header;settle;frame"
        b("workdir:%s;frame;answer:no;%s" % (p, write))
        t.check("both in one question", b.last("asked"), "board.ld and board.h are there already, and blit did not write all of them. Write over them?")
        b("answer:yes;" + write)
        t.check("both written", [read(p + "/board" + e) != MINE for e in (".ld", ".h")], [True, True])
        b(UNDO)
        t.check("both back with one undo", [read(p + "/board" + e) for e in (".ld", ".h")], [MINE, MINE])
        t.write("p/old.ld", SCRIPT)
        b("open:%s/old.ld;frame" % p)
        asks(t, b, "a linker script read into a map", p + "/old.memmap", "open:%s/old.ld;frame;command:Read a linker script into a memory map\u2026;%s" % (p, to(p + "/old.memmap")))
    finally:
        b.close()


def test_refused(t):
    """What cannot be written over is said before anything is, whatever the answer."""
    t.init(INIT)
    p = t.path("p")
    t.write("p/people.csv", "name,score\nada,3\n")
    t.write("p/busy.csv", "x\n")
    os.makedirs(p + "/dir.csv")
    put(p + "/fixed.csv")
    os.chmod(p + "/fixed.csv", 0o444)
    b = t.blit(p + "/people.csv", size="1400x900", cwd=p)
    try:
        b("workdir:%s;tablewait;frame;answer:yes" % p)
        save = "open:%s/people.csv;tablewait;frame;command:Save the rows shown as CSV\u2026;%%s;tablewait;settle;frame;finddump;key:Escape" % p
        t.check("a folder", any("dir.csv is a folder" in l for l in b(save % to(p + "/dir.csv"))), True)
        t.check("a read-only file", (any("fixed.csv is read-only" in l for l in b(save % to(p + "/fixed.csv"))), read(p + "/fixed.csv")), (True, MINE))
    finally:
        b.close()
