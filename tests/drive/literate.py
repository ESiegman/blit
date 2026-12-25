"""Literate code in notes: a note's code blocks written out to the source
files they name, blocks that include others, what was edited in a file
brought back to the note, a file someone has edited never written over
without being asked about; what a build says of such a file said of the note;
and cells that are run again only when something they use has changed.

How blocks are put together, merged and brought back is
tests/literate_test.cpp, what a cell depends on tests/noteoutput_test.cpp.
"""

import os
import re
import sys

import drive

LEXER = """# A lexer

It goes over the text once.

```cpp file=src/lexer.cpp
#include "lexer.hpp"

int next(const char*& p) {
    <<skip-blanks>>
    return *p ? *p++ : 0;
}
```

Blanks mean nothing here.

```cpp name=skip-blanks
while (*p == ' ') ++p;
```

What others see of it:

```cpp file=src/lexer.hpp
int next(const char*& p);
```

And its table, from a script.

```python file=tools/table.py
<<sizes>>
print(sizes)
```

```python name=sizes
sizes = [1, 2]
```
"""

CPP = """#include "lexer.hpp"

int next(const char*& p) {
    while (*p == ' ') ++p;
    return *p ? *p++ : 0;
}
"""
HPP = "int next(const char*& p);\n"
PY = "sizes = [1, 2]\nprint(sizes)\n"

WRITE = "command:Write the note's code to its files;noteswait;frame;"
BRING = "command:Bring edits back to the note;noteswait;frame;"
GO = "command:Go between the note and its source file;noteswait;settle:200;frame;"


def setup(t, text=LEXER, extra="", bare=True):
    """A notes folder with one note, and blit's state kept: the note's path."""
    t.env["BLIT_STATE_DB"] = t.path("state/state.db")
    t.env["SHELL"] = "/bin/bash"
    folder = t.path("Notes")
    os.makedirs(folder, exist_ok=True)
    t.write("Notes/.venv/bin/python", '#!/bin/sh\nexec python3 %s"$@"\n' % ("-S " if bare else ""), 0o755)
    t.init(
        "blit.opt.git.enabled = false\nblit.opt.editor.restore = false\nblit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n"
        + 'blit.opt.notes.folder = "%s"\n' % folder
        + extra
    )
    return t.write("Notes/Lexer.md", text)


def read(path):
    with open(path) as f:
        return f.read()


def files(t):
    """The three files as they are now ("" where one is not there)."""
    out = []
    for n in ("src/lexer.cpp", "src/lexer.hpp", "tools/table.py"):
        p = t.path("Notes", n)
        out.append(read(p) if os.path.isfile(p) else "")
    return tuple(out)


def said(out, start="literate "):
    return [l[len(start):] for l in out if l.startswith(start)][-1:]


def pick(text):
    """A row of the list on show, by what is typed of it."""
    return "text:%s;frame;key:Return;noteswait;settle:200;frame;" % text


def test_out_and_back(t):
    # Written out, brought back: nothing changed on either side. An edit to
    # the note goes out, one to a file comes back to the block it is from.
    p = setup(t)
    out = t.once("frame;noteswait;literatedump;" + WRITE + "toastdump;noteswait;literatedump", p)
    t.check("before: said on their blocks", [l for l in out if l.startswith("literate ")][:1], ["literate 5: not written yet | 22: not written yet | 28: not written yet"])
    t.check("written", files(t), (CPP, HPP, PY))
    t.check("said", any("Wrote src/lexer.cpp, src/lexer.hpp and tools/table.py" in l for l in out), True)
    t.check("after: nothing is", said(out), ["none"])
    stamps = [os.stat(t.path("Notes", n)).st_mtime_ns for n in ("src/lexer.cpp", "tools/table.py")]
    out = t.once("frame;" + WRITE + "toastdump;" + BRING + "toastdump", p)
    t.check("again: nothing to do, either way", ([l for l in out if "as it has them" in l or "Nothing to bring back" in l] != [], [os.stat(t.path("Notes", n)).st_mtime_ns for n in ("src/lexer.cpp", "tools/table.py")] == stamps), (True, True))
    t.check("the note as it was", read(p), LEXER)
    # The note edited.
    t.write("Notes/Lexer.md", LEXER.replace("*p == ' '", "*p == ' ' || *p == 9"))
    out = t.once("frame;noteswait;literatedump;" + WRITE + "toastdump", p)
    t.check("the note's block changed: said on the file's", said(out), ["5: changed since it was written"])
    t.check("and written, that file alone", (files(t)[0], any("Wrote src/lexer.cpp; 2 were as the note has them" in l for l in out)), (CPP.replace("*p == ' '", "*p == ' ' || *p == 9"), True))
    # A file edited.
    t.write("Notes/tools/table.py", PY.replace("[1, 2]", "[1, 2, 4]").replace("print(sizes)", "print(sizes)\nprint(len(sizes))"))
    out = t.once("frame;noteswait;literatedump;" + BRING + "toastdump;noteswait;literatedump", p)
    t.check("a file edited: said", [l for l in out if l.startswith("literate ")][:1], ["literate 28: edited in the file"])
    text = read(p)
    t.check("brought back, each line to the block it is from", ("```python file=tools/table.py\n<<sizes>>\nprint(sizes)\nprint(len(sizes))\n```\n" in text, "```python name=sizes\nsizes = [1, 2, 4]\n```\n" in text), (True, True))
    t.check("said, and nothing left", (any("Brought tools/table.py back to Lexer.md" in l for l in out), said(out)), (True, ["none"]))
    t.check("the file stays", files(t)[2], "sizes = [1, 2, 4]\nprint(sizes)\nprint(len(sizes))\n")


def test_edited_by_hand(t):
    # A file someone edited is not written over unasked: brought back, kept,
    # or written over, which can be undone.
    p = setup(t)
    src = t.path("Notes/src/lexer.cpp")
    t.once("frame;" + WRITE, p)
    mine = CPP.replace("*p++ : 0", "*p++ : -1")
    t.write("Notes/src/lexer.cpp", mine)
    out = t.once("frame;" + WRITE + "findheading;key:Escape;frame;toastdump", p)
    t.check("asked about", "Edited by hand: src/lexer.cpp" in out, True)
    t.check("let go of: both as they were", (read(src), read(p)), (mine, LEXER))
    t.once("frame;" + WRITE + pick("Leave both"), p)
    t.check("left: likewise", (read(src), read(p)), (mine, LEXER))
    out = t.once("frame;" + WRITE + pick("Write over") + "toastdump", p)
    t.check("written over, once asked for", (read(src), read(p)), (CPP, LEXER))
    t.once("frame;command:Undo the last change to files;settle:300", p)
    t.check("which can be undone", read(src), mine)
    out = t.once("frame;" + WRITE + pick("Look at what that would change in the note") + "toastdump;frame", p)
    t.check("looked at first: nothing changed", (read(src), read(p)), (mine, LEXER))
    t.once("frame;" + WRITE + pick("Bring the file"), p)
    t.check("brought back", (read(src), "return *p ? *p++ : -1;" in read(p)), (mine, True))
    # The change to the note taken back: the file's edit is still someone's own.
    t.write("Notes/Lexer.md", LEXER)
    out = t.once("frame;" + WRITE + "findheading;key:Escape", p)
    t.check("the note put back as it was: asked again", ("Edited by hand: src/lexer.cpp" in out, read(src)), (True, mine))
    # A file that was there before any note wrote it.
    t.write("Notes/src/lexer.hpp", "// mine\n")
    t.write("Notes/Other.md", "```cpp file=src/other.hpp\nint x;\n```\n")
    t.write("Notes/src/other.hpp", "// mine\n")
    out = t.once("frame;" + WRITE + "findheading;key:Escape", t.path("Notes/Other.md"))
    t.check("one that was there before: asked", ("Was there before: src/other.hpp" in out, read(t.path("Notes/src/other.hpp"))), (True, "// mine\n"))
    # Two notes, one file.
    third = t.write("Notes/Third.md", "```cpp file=src/lexer.cpp\nint x;\n```\n")
    out = t.once("frame;" + WRITE + "toastdump", third)
    t.check("another note's file: not written", (any("is written by the note Lexer.md too" in l for l in out), read(src)), (True, mine))


def test_both_edited(t):
    # The note and the file changed in different places: both kept. In the
    # same one: which is taken is asked.
    p = setup(t)
    src = t.path("Notes/src/lexer.cpp")
    t.once("frame;" + WRITE, p)
    t.write("Notes/Lexer.md", LEXER.replace("*p == ' '", "*p == 32"))
    t.write("Notes/src/lexer.cpp", CPP.replace("*p++ : 0", "*p++ : -1"))
    out = t.once("frame;noteswait;literatedump;" + BRING, p)
    both = CPP.replace("*p++ : 0", "*p++ : -1").replace("*p == ' '", "*p == 32")
    t.check("said", said(out), ["5: changed here and in the file"])
    t.check("both kept, in both", (read(src), "*p == 32" in read(p), "*p++ : -1" in read(p)), (both, True, True))
    note = read(p)
    t.write("Notes/Lexer.md", note.replace("*p == 32", "*p == 'n'"))
    t.write("Notes/src/lexer.cpp", both.replace("*p == 32", "*p == 'f'"))
    out = t.once("frame;" + BRING + "findheading;finddump;key:Escape", p)
    t.check("the same line: asked", any("the file's in 1 place where they are not the same" in l for l in out) and "Edited here and there: src/lexer.cpp" in out, True)
    t.check("nothing changed until then", (read(src), read(p)), (both.replace("*p == 32", "*p == 'f'"), note.replace("*p == 32", "*p == 'n'")))
    t.once("frame;" + BRING + "key:Down;key:Return;noteswait;settle:200;frame", p)
    t.check("the note's taken", (read(src), read(p)), (both.replace("*p == 32", "*p == 'n'"), note.replace("*p == 32", "*p == 'n'")))


def test_from_the_file(t):
    # In the source file: the note it is from in the status bar, an edit
    # brought back from there, and the way to the line in the note and back.
    p = setup(t)
    t.once("frame;" + WRITE, p)
    src = t.path("Notes/src/lexer.cpp")
    b = t.blit(src)
    t.check("the status bar says so", "from Lexer.md" in b.one("frame;statusdump"), True)
    b("lua:blit.set_cursor(4, 12);" + GO)
    t.check("to the note, its line and column", b.last("caretdump"), "*17:8")
    b(GO)
    t.check("and back", b.last("caretdump"), "*4:12")
    b("lua:blit.set_cursor(5, 1);key:End;text: // once;" + BRING)
    t.check("saved, and brought back", ("    return *p ? *p++ : 0; // once\n" in read(src), "    return *p ? *p++ : 0; // once\n" in read(p)), (True, True))
    b.close()
    other = t.write("Notes/src/own.cpp", "int y;\n")
    out = t.once("frame;statusdump;" + BRING + "toastdump", other)
    t.check("a file no note writes", (any("from " in l for l in out if "own.cpp" in l and "No note" not in l), any("No note writes this file" in l for l in out)), (False, True))
    # The preview says each block's file, and its name.
    out = "\n".join(t.once("frame;mdpreview;mdwait;mddump", p))
    t.check("in the preview", [bool(re.search(w, out)) for w in (r"src/lexer\.cpp · cpp", r"<<skip-blanks>> · cpp", r"tools/table\.py · python")], [True] * 3)
    # The name of a block, followed.
    at = "lua:blit.set_cursor(9, 8);command:Follow the link to a note;settle:200;frame;caretdump"
    t.check("<<skip-blanks>>: to that block", t.once("frame;" + at, p)[-1], "*17:1")


def test_errors_led_to_the_note(t):
    # What a compiler says of the file is said of the note, where the line is
    # from, with its place in the file kept beside it.
    p = setup(t, LEXER.replace("while (*p == ' ')", "while (*q == ' ')").replace("sizes = [1, 2]", "sizes = [1, 2"))
    t.write("Notes/Makefile", "cpp:\n\t@echo \"src/lexer.cpp:4:13: error: 'q' was not declared in this scope\"; echo \"src/own.cpp:1:1: error: not a note's\"; exit 1\n"
            "py:\n\t@echo '  File \"tools/table.py\", line 1'; echo '    sizes = [1, 2'; echo \"SyntaxError: '[' was never closed\"; exit 1\n")
    t.write("Notes/src/own.cpp", "int y;\n")
    t.once("frame;" + WRITE, p)
    out = t.once("workdir:%s;frame;buildrun:make cpp;buildwait;problemsdump;key:F8;settle:200;caretdump" % t.path("Notes"), p)
    rows = [l for l in out if l.startswith("button:")][-1]
    t.check("C++: the note's line and column", "file Lexer.md | >▸E 17:9 'q' was not declared in this scope" in rows, True)
    t.check("another file's stays its own", "file src/own.cpp | E 1:1 not a note's" in rows, True)
    t.check("F8 goes there", out[-1], "*17:9")
    out = t.once("workdir:%s;frame;buildrun:make py;buildwait;problemsdump" % t.path("Notes"), p)
    t.check("Python's", "file Lexer.md | >▸E 34 " in [l for l in out if l.startswith("button:")][-1], True)
    # The note edited since: still the line it is now.
    t.write("Notes/Lexer.md", "Two lines\nmore.\n\n" + read(p))
    out = t.once("workdir:%s;frame;buildrun:make cpp;buildwait;problemsdump" % t.path("Notes"), p)
    t.check("the note's lines moved since", ">▸E 20:9 'q'" in [l for l in out if l.startswith("button:")][-1], True)


def test_what_cannot_be_written(t):
    # A block that is not there, a folder's name, a note in a folder that may
    # not run anything: said, and nothing written.
    p = setup(t, LEXER.replace("name=skip-blanks", "name=skip"))
    out = t.once("frame;" + WRITE + "toastdump", p)
    t.check("no such block", (any("Nothing written. Line 9: there is no block named skip-blanks" in l for l in out), files(t)), (True, ("", "", "")))
    other = t.write("Theirs/N.md", LEXER)
    out = t.once("frame;" + WRITE + "toastdump", "--notes", os.path.dirname(other), other)
    t.check("a folder of someone else's", (os.path.exists(t.path("Theirs/src")), any("may not run" in l or "may run" in l for l in out)), (False, True))
    plain = t.write("Notes/Plain.md", "# P\n\n```cpp\nint a;\n```\n")
    out = t.once("frame;" + WRITE + "toastdump", plain)
    t.check("no block names a file", any("No block of the note names a file" in l for l in out), True)


def cells(out):
    i = max(k for k, l in enumerate(out) if l == "noterun cells:")
    return [l for l in out[i + 1:] if re.match(r"^\d+ [a-z+]+\d+ ", l)]


STALE = "command:Run the stale cells;noterunwait;"

RUNS = """```python name=load
print('load', open('data.txt').read())
base = 10
```

```python uses=load,data.txt
print('fit', base)
```

```python uses=
print('alone')
```

```sh
echo "shell"; n=5
```

```sh
<<greet>>
echo "$n"
```

```sh name=greet
echo greet
```
"""


def log(t):
    p = t.path("Notes/ran")
    return read(p).split() if os.path.exists(p) else []


def test_unchanged_cells_are_passed_over(t):
    # Each cell writes what it is to a file as it runs. Those whose code, and
    # what they use, are as they were do not run again, in Python or the
    # shell; a kernel started anew first runs what the changed one needs.
    note = lambda text: re.sub(r"^print\('(\w+)'", r"open('ran', 'a').write('\1 '); print('\1'", text, flags=re.M).replace("echo ", "echo -n x >/dev/null; printf '%s ' SH >> ran; echo ").replace("SH >> ran; echo \"shell\"", "shell >> ran; echo \"shell\"").replace("SH >> ran; echo \"$n\"", "last >> ran; echo \"$n\"").replace("SH >> ran; echo greet", "greet >> ran; echo greet")
    p = setup(t, note(RUNS))
    t.write("Notes/data.txt", "1")

    def ran(script, clear=True):
        if clear and os.path.exists(t.path("Notes/ran")):
            os.remove(t.path("Notes/ran"))
        out = t.once("frame;noterunwait;" + script + "noterundump:cells;toastdump;save;settle", p)
        return out, sorted(log(t))

    out, got = ran(STALE)
    t.check("the first time: all but the block that is in another", got, ["alone", "fit", "greet", "last", "load", "shell"])
    t.check("the one with another in it", [l.split("T:")[-1] for l in cells(out) if "bash2" in l], ["greet|5"])
    out, got = ran(STALE)
    t.check("again: none", (got, any("No cell needs to run" in l for l in out)), ([], True))
    text = read(p)
    t.write("Notes/Lexer.md", text.replace("print('alone')", "print('alone!')"))
    out, got = ran(STALE)
    t.check("one changed that uses nothing: it alone", (got, any("Running 1 cell; 4 are as they were" in l for l in out)), (["alone"], True))
    t.write("Notes/data.txt", "2")
    out, got = ran("noterundump:cells;" + STALE)
    t.check("the file one uses: that, and what it needs in a new kernel", got, ["fit", "load"])
    t.write("Notes/Lexer.md", read(p).replace("echo greet\n", "echo greets\n"))
    out, got = ran(STALE)
    t.check("a block that is in one: it, and the shell's cell above", got, ["greet", "last", "shell"])
    out, got = ran("lua:blit.set_cursor(%d, 1);command:Run the cell and stay;noterunwait;" % (read(p)[: read(p).index("name=greet")].count("\n") + 2))
    t.check("the block by itself, asked for", got, ["greet"])
