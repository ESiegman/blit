"""Requirements traced (src/app/appreqtrace.cpp, src/editor/reqtrace.cpp):
blocks of notes that end in ^REQ-1, of the notes that say they are for the
project (code: in their front matter) and of the project's own Markdown,
held against the comments of its C++, Python and SystemVerilog: the report,
with those that have no test first, made again as a file is saved; gone to
from the code; and the places that cite one. And links to one block of a
note: named and copied, followed, embedded.
"""

import os
import re

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"

FILES = {
    "p/src/rx.cpp": "// Samples the line (REQ-1).\nint rx() { return 16; }\n// REQ-9: gone from the notes\nint REQ = 7; int x = REQ-3;\n",
    "p/model/rx.py": "def rx():\n    \"\"\"Drops noise.\n\n    REQ-2, as the line does.\n    \"\"\"\n",
    "p/rtl/rx.sv": "module rx;\n  // REQ-3\nendmodule\n",
    "p/tests/rx_test.cpp": "// REQ-1\nint main() { return 0; }\n",
    "p/tests/test_rx.py": "def test_rx():\n    pass  # REQ-2\n",
    "p/docs/limits.md": "# Limits\n\nIt fits in 100 cells. ^LIM-1\n",
    "p/build/old.cpp": "// REQ-4\n",
    "Notes/Receiver.md": "---\ncode: p\n---\n# Receiver\n\n- Samples at 16 times the rate ^REQ-1\n- Drops noise ^REQ-2\n- Holds the byte until it is read ^REQ-3\n- Says when a byte was lost ^REQ-4\n",
    "Notes/Other.md": "---\ncode: ~/elsewhere\n---\nOf another project ^OTHER-1\n",
}


def project(t):
    for path, text in FILES.items():
        t.write(path, text)
    t.init(INIT + 'blit.opt.notes.folder = "%s"\n' % t.path("Notes"))
    return t.path("p")


def flat(out):
    return re.sub(r"\s+", " ", " ".join(out))


SHOW = "command:Show the requirements and their tests;noteswait;frame;mdwait;mddump"


def test_table(t):
    p = project(t)
    b = t.blit(p + "/src/rx.cpp", size="2800x1100", cwd=p)
    got = flat(b("workdir:%s;frame;%s" % (p, SHOW)))
    t.check("what there is", "5 requirements in 2 notes: 2 with a test, 1 only in the code, 2 in neither." in got, True)
    without, _, rest = got.partition("With a test")
    t.check("without a test: from SystemVerilog, and nowhere", re.search(r"REQ-3 │ Holds the byte until it is read │ rtl/rx\.sv:2 ", without) is not None and re.search(r"REQ-4 │ Says when a byte was lost │ none", without) is not None, True)
    t.check("one of the project's own Markdown", "LIM-1 │ It fits in 100 cells. │ none" in without, True)
    t.check("with a test: C++ and Python", "│ src/rx.cpp:1 │ tests/rx_test.cpp:1" in rest and "│ model/rx.py:4 │ tests/test_rx.py:2" in rest, True)
    t.check("named, in no note", "REQ-9: src/rx.cpp:3" in rest, True)
    t.check("nothing of another project's", "OTHER" in got, False)
    # A test written for one: the report follows.
    t.write("p/tests/hold_tb.sv", "module hold_tb;\nendmodule\n")
    b("open:%s/tests/hold_tb.sv;frame;text:// REQ-3 ;save;noteswait;frame" % p)
    report = [os.path.join(d, f) for d, _, fs in os.walk(t.dir) for f in fs if f == "requirements.md"]
    t.check("made again as a test is saved", "3 with a test, 0 only in the code" in open(report[0]).read(), True)
    b.close()


def test_to_and_from(t):
    p = project(t)
    b = t.blit(p + "/rtl/rx.sv", size="1600x900", cwd=p)
    out = b("workdir:%s;frame;key:Down;command:Go to the requirement named here;noteswait;frame;statusdump" % p)
    t.check("gone to from the code", "Receiver.md" in out[-1] and "Ln 8" in out[-1], True)
    out = flat(b("command:Show the code that cites this requirement;noteswait;frame;resultsdump"))
    t.check("and back: what cites it", "rx.sv" in out and "in the code" in out, True)
    out = b("open:%s;frame;lua:blit.set_cursor(9, 1);command:Show the code that cites this requirement;noteswait;frame;toastdump" % t.path("Notes/Receiver.md"))
    t.check("nothing does: said", any("No code or test cites REQ-4 yet" in l for l in out), True)
    b.close()


def test_none(t):
    t.write("q/a.cpp", "int a;\n")
    t.init(INIT + 'blit.opt.notes.folder = "%s"\n' % t.path("none"))
    out = t.once("workdir:%s;frame;command:Show the requirements and their tests;noteswait;frame;toastdump" % t.path("q"), t.path("q/a.cpp"), cwd=t.path("q"))
    t.check("none, and no notes folder: how to write one", any("No requirements for q yet" in l for l in out), True)


def test_block_links(t):
    project(t)
    note = t.write("Notes/Clocks.md", "# Clocks\n\nTwo clocks,\nnever one.\n\n- It locks\n  - in 2 ms\n")
    other = t.write("Notes/Top.md", "Top\n")
    b = t.blit("--notes", t.path("Notes"), note, size="1600x1000")
    b("frame;key:Down;key:Down;command:Copy a link to this block;noteswait;frame;save;settle")
    t.check("named by its first words, at its end", open(note).read(), "# Clocks\n\nTwo clocks,\nnever one. ^two-clocks-never-one\n\n- It locks\n  - in 2 ms\n")
    out = b("command:Copy a link to this block;noteswait;frame;toastdump")
    t.check("named already: only copied", any("Copied [[Clocks#^two-clocks-never-one]]" in l for l in out), True)
    b("open:%s;frame;key:cmd+A;key:cmd+V;save;settle" % other)
    t.check("it is on the clipboard", open(other).read().strip(), "[[Clocks#^two-clocks-never-one]]")
    out = b("key:Left;command:Follow the link to a note;noteswait;settle:5000;frame;statusdump")[-1]
    t.check("followed to the block", "Clocks.md" in out and "Ln 3" in out, True)
    b("open:%s;frame;key:cmd+A;text:![[Clocks#^two-clocks-never-one]];save;settle" % other)
    out = " / ".join(l.strip() for l in b("frame;mdpreview;frame;mdwait;mddump") if l.strip())
    t.check("embedded: that block alone, its id not shown", "Two clocks, never one." in out and "It locks" not in out and "^" not in out, True)
    b("open:%s;frame;key:cmd+A;text:[[Clocks#^gone]];key:Left;command:Follow the link to a note;noteswait;settle:5000;frame" % other)
    t.check("no such block: said", any('Clocks has no block "^gone"' in l for l in b("toastdump")), True)
    b.close()
