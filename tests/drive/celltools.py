"""Code tools in a note's cells: every cell of a language in a note is one
file to that language's server (the test server twice, as C++'s with UTF-16
columns and as Python's with bytes), so a name from an earlier cell
completes in a later one, and errors, hovers, definitions, renames and
formatting are the cell's at the cursor. No cell is ever run. The cells
read out of a note, and edits put back in them: tests/notecells_test.cpp
and tests/lspcells_test.cpp.
"""

import os
import sys

import drive

NOTE = """# Sums

```cpp
int beacon = 1;
```

Some prose: beacon, lantern.

```python
lantern = "é"; lantern  # WARN
```

- a list

  ```cpp
  /* é */ int two = beacon; // ERROR
  call(1,   2);
  ```

```py
x  =   lantern
```

```erlang
io:format("hi").
```
"""


def setup(t, extra="", modal=False, cpp=(), py=()):
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    if not os.access(fake, os.X_OK):
        raise RuntimeError("no %s" % fake)

    def one(name, lang, flags):
        words = ", ".join('"%s"' % w for w in (fake, "--name", name, "--words", "--signed") + tuple(flags))
        return 'blit.opt.lsp.servers.fake%s = { command = { %s }, languages = { "%s" }, roots = { ".root" } }\n' % (name, words, lang)

    folder = t.path("Notes")
    os.makedirs(folder, exist_ok=True)
    t.init(
        one("c", "cpp", cpp)
        + one("py", "python", ("--utf8",) + tuple(py))
        + "blit.opt.git.enabled = false\nblit.opt.editor.restore = false\nblit.opt.lsp.servers.ruff = { enabled = false }\nblit.opt.lsp.servers.marksman = { enabled = false }\n"
        + "blit.opt.editor.modal = %s\n" % ("true" if modal else "false")
        + 'blit.opt.notes.folder = "%s"\n' % folder
        + extra
    )
    path = os.path.join(folder, "Sums.md")
    with open(path, "w") as f:
        f.write(NOTE)
    return path


def at(line, col=1):
    """To a line and column of a note from its start (both from 1)."""
    return ";".join(["key:ctrl+Home" if not sys.platform == "darwin" else "key:cmd+Up"] + ["key:Down"] * (line - 1) + ["key:Right"] * (col - 1))


def run(t, script, path):
    """What the script says last, and the last line blit says of what it did."""
    out = t.once("frame;lspsettle;" + script, path, size="1400x900")
    said = [l for l in out if l.startswith("blit: ")]
    rest = [l for l in out if not l.startswith("blit: ")]
    return (rest[-1] if rest else ""), (said[-1] if said else "")


def note(out):
    """The note as lsptext prints it, a line each."""
    return out.split(" / ")


END = "key:End;"


def test_completion(t):
    # A name from an earlier cell, in a later one, with two servers; nothing
    # of the other language's, nor of the prose; and in a cell in a list.
    p = setup(t)
    t.check("both servers are up, the note on them", run(t, "lspdump", p)[0].split(" | ")[0], "fakec Notes 1; fakepy Notes 1")
    rows = lambda where, typed: run(t, "%s;key:End;key:Return;text:%s;key:ctrl+space;lspwait;frame;compdump" % (at(where), typed), p)[0].split(" || ")[0]
    t.check("Python's: from the cell above", rows(21, "lan"), "lantern  from py")
    t.check("C++'s: from the first cell, in one in a list", rows(17, "bea"), "beacon  from c | beta  void beta() | betaMax  int betaMax(int)")
    t.check("not the other language's", rows(21, "beaco"), "no completions")
    out, _ = run(t, "%s;key:End;key:Return;text:bea;key:ctrl+space;lspwait;frame;key:Return;lsptext" % at(16), p)
    t.check("put in, in front of it what the list has", note(out)[16:18], ["  beacon", "  call(1,   2);"])
    # A cell written just now: known at once, before anything is saved.
    out, _ = run(t, at(7) + ";key:End;key:Return;text:```py;key:Return;text:comet = 1;key:Return;text:```;key:Return;%s;key:End;key:Return;text:com;key:ctrl+space;lspwait;frame;compdump" % at(25), p)
    t.check("from a cell just written", out.split(" || ")[0], "comet  from py")


def test_a_note_by_a_relative_path(t):
    p = setup(t)
    out = t.once("frame;lspsettle;lspdump;%s;key:F12;lspwait;caretdump" % at(16, 23), os.path.basename(p), cwd=os.path.dirname(p))
    t.check("its cells have their servers", [l.split(" | ")[0] for l in out if "Sums.md" in l], ["fakec Notes 1; fakepy Notes 1"])
    t.check("and their answers are places in it", out[-1], "*4:5")


def test_errors(t):
    # Both servers' errors in one list, at the note's own lines and columns.
    p = setup(t)
    out, _ = run(t, "problemswait:Notes/Sums.md;problemsdump", p)
    t.check("each at its line in the note", ("E 16 found ERROR" in out, "W 10 found WARN" in out), (True, True))
    # (Each server says something of its file's first line too: of its first cell's.)
    out, _ = run(t, "problemswait:Notes/Sums.md;" + at(4, 3) + ";frame;key:F8;caretdump;key:F8;caretdump;key:F8;caretdump", p)
    t.check("F8: through both languages', a column past an é as it is on the line", out, "*16:32")


def test_hover_and_places(t):
    p = setup(t)
    hover = ";key:cmd+I;lspwait;frame;hoverdump:text"
    on_two = at(16, 23)  # (past an é: UTF-16 columns)
    out, _ = run(t, on_two + hover, p)
    t.check("a hover in a C++ cell, by its server", ("beacon" in out, "(c)" in out), (True, True))
    out, _ = run(t, at(10, 18) + hover, p)
    t.check("and in a Python one (past an é: bytes)", ("lantern" in out, "(py)" in out), (True, True))
    t.check("a definition in an earlier cell", run(t, on_two + ";key:F12;lspwait;caretdump", p)[0], "*4:5")
    t.check("and the other language's", run(t, at(21, 9) + ";key:F12;lspwait;caretdump", p)[0], "*10:1")


def test_rename(t):
    # Every use in the cells of its language; the prose stays as it is.
    p = setup(t)
    out, said = run(t, at(21, 9) + ";key:F2;lspwait;key:ctrl+U;text:lamp;key:Return;lspwait;key:Return;lspwait;lsptext", p)
    lines = note(out)
    t.check("in both cells, of its language", (lines[9], lines[20]), ('lamp = "é"; lamp  # WARN', "x  =   lamp"))
    t.check("not in the prose", lines[6], "Some prose: beacon, lantern.")
    t.check("said", said, "blit: Renamed: 3 edits in 1 file")
    out, _ = run(t, at(16, 23) + ";key:F2;lspwait;key:ctrl+U;text:lamp;key:Return;lspwait;key:Return;lspwait;lsptext", p)
    t.check("a cell in a list", (note(out)[3], note(out)[15]), ("int lamp = 1;", "  /* é */ int two = lamp; // ERROR"))


def test_formatting(t):
    # The cell at the cursor alone: by its server, by its language's program.
    p = setup(t)
    out, said = run(t, at(17, 5) + ";key:alt+shift+F;lspwait;lsptext", p)
    t.check("a cell in a list, by its server", (note(out)[16], note(out)[20]), ("  call(1, 2); // c", "x  =   lantern"))
    t.check("undone at once", note(run(t, at(17, 5) + ";key:alt+shift+F;lspwait;key:cmd+Z;lsptext", p)[0])[16], "  call(1,   2);")
    program = t.write("squeeze.py", "import re, sys\nprint(re.sub(' +', ' ', sys.stdin.read()) + 'name = %r' % sys.argv[1].split('/')[-1])\n")
    p = setup(t, 'blit.opt.format.programs = { python = { "%s", "%s", "{file}" } }\n' % (sys.executable, program or t.path("squeeze.py")))
    out, _ = run(t, at(21) + ";key:alt+shift+F;settle;frame;lsptext", p)
    t.check("by a program, given the cell's code alone and a name of its language", note(out)[19:24], ["```py", "x = lantern", "name = 'Sums.md.py'", "```", ""])
    t.check("(the other Python cell as it was)", note(out)[9], 'lantern = "é"; lantern  # WARN')


def test_edits_between(t):
    # Lines written in the prose between two cells, and one cell taken out:
    # the servers hear of the places as they are then.
    p = setup(t)
    more = at(7) + ";key:End;key:Return;text:more;key:Return;text:and more;"
    out, _ = run(t, more + at(18, 23) + ";key:F12;lspwait;caretdump", p)
    t.check("a definition above them", out, "*4:5")
    out, _ = run(t, more + at(23, 9) + ";key:F12;lspwait;caretdump", p)
    t.check("and one below", out, "*12:1")
    out, _ = run(t, at(9) + ";key:shift+Down;key:shift+Down;key:shift+Down;key:Delete;" + at(18) + ";key:End;key:Return;text:lan;key:ctrl+space;lspwait;frame;compdump", p)
    t.check("a cell deleted: its names are gone", out.split(" || ")[0], "lantern  from py")


def test_references_hints_and_actions(t):
    p = setup(t, "blit.opt.lsp.inlay_hints = true\n")
    t.check("hints and the server's colours, where the cell is", run(t, "lspwait;lspextras", p)[0], "hints: 17:8[first: ] 17:13[second: ] | colours: call=function")
    out, _ = run(t, at(4, 5) + ";key:shift+F12;lspwait;frame;finddump", p)
    t.check("a name's uses: in the cells of its language", ("Sums.md:4  int beacon = 1;" in out, "Sums.md:16  /* é */ int two = beacon;" in out, "Some prose" in out), (True, True, False))
    out, _ = run(t, at(4, 5) + ";key:alt+Return;lspwait;finddump", p)
    t.check("the actions of the cell's server", out, "pick [] 3 : >Make it capitals (c) Add a comment above (c) Not now (c) (it never is)")
    out, _ = run(t, at(21, 9) + ";key:alt+Return;lspwait;key:Return;lspwait;lsptext", p)
    t.check("one made", note(out)[20], "x  =   LANTERN_py")


def test_reference_counts(t):
    # Each definition's references counted by its own cell's server, and shown wherever the cursor is.
    t.grammar("markdown", "cpp", "python")
    p = setup(t)
    with open(p, "w") as f:
        f.write(SHAPE.replace("    return a;", "    return outer(a, f);"))
    t.check("one of C++'s, one of Python's", run(t, "settle:5000;lspwait;frame;lensdump", p)[0], "4: 2 references | 15: 1 reference")


def test_no_server(t):
    # A language whose server is not installed: named, and the others go on.
    p = setup(t, 'blit.opt.lsp.servers.erl = { command = { "no-such-erlang-server" }, languages = { "erlang" } }\n')
    out, said = run(t, at(25) + ";key:F12;lspwait;lspdump", p)
    t.check("named, with what is missing", "erlang" in said and "no-such-erlang-server" in said, True)
    t.check("the others are up", out.split(" | ")[0], "fakec Notes 1; fakepy Notes 1")
    p = setup(t)
    outside = t.write("README.md", NOTE) or t.path("README.md")
    _, said = run(t, at(4, 5) + ";key:F12;frame", outside)
    t.check("a Markdown file that is no note: said why", said, "blit: No language server for this cell: only a note's cells have one (notes.folder in Settings)")


def test_a_server_that_stops(t):
    # One language's server stops: said, started again with its cells, the other's going on meanwhile.
    p = setup(t, cpp=("--crash-once", t.path("crashed")))
    out = t.once("frame;lspwait;messagewait:fakec stopped;%s;key:F12;lspwait;caretdump;lspdumpwait:fakec Notes;lspsettle;lspdump;%s;key:F12;lspwait;caretdump" % (at(21, 9), at(16, 23)), p)
    out = [l for l in out if not l.startswith("blit: ")]
    t.check("Python's answers meanwhile", out[0], "*10:1")
    t.check("both up again", sorted(out[1].split(" | ")[0].split("; ")), ["fakec Notes 1", "fakepy Notes 1"])
    t.check("and C++'s answers", out[-1], "*4:5")


def test_snippets(t):
    # One's own snippets, postfix templates, comments: the cell's language's.
    own = 'blit.snippet("pmain", "def main():\\n    $0", {lang = "python"})\nblit.snippet("cmain", "int main() {$0}", {lang = "cpp"})\n'
    p = setup(t, own)
    out, _ = run(t, at(21) + ";key:End;key:Return;text:pmain;key:Tab;text:go();lsptext", p)
    t.check("Python's in a Python cell", note(out)[21:23], ["def main():", "    go()"])
    out, _ = run(t, at(21) + ";key:End;key:Return;text:cmain;key:Tab;lsptext", p)
    t.check("not C++'s", "int main" in out, False)
    # (The apostrophe and the bracket of the prose are none of the cell's.)
    out, _ = run(t, at(7) + ";text:It's (a bracket ;%s;key:End;key:Return;text:beacon.ret;compwait:return;frame;key:Return;lsptext" % at(4), p)
    t.check("a postfix template, of what the cell has before it", note(out)[4], "return beacon;")
    out, _ = run(t, at(4) + ";key:cmd+/;lsptext", p)
    t.check("a comment in a C++ cell", note(out)[3], "// int beacon = 1;")
    out, _ = run(t, at(10) + ";key:cmd+/;lsptext", p)
    t.check("and in a Python one", note(out)[9], '# lantern = "é"; lantern  # WARN')


SHAPE = """It's prose (with a bracket

```cpp
int outer(int a, int b) {
    if (a) {
        return b;
    }
    return a;
}
```

> quoted
>
> ```python
> def f(x, y):
>     return x
>
> z = 1
> ```

More prose.
"""


def test_text_objects(t):
    # Functions, arguments, nodes and folds in a cell, by its grammar.
    t.grammar("markdown", "cpp", "python")
    p = setup(t, modal=True)
    with open(p, "w") as f:
        f.write(SHAPE)
    vim = lambda keys: run(t, "settle:5000;vim:%s;lsptext" % keys, p)[0]
    t.check("dif: the function's inside", note(vim("5Gjdif"))[3:6], ["int outer(int a, int b) {", "}", "```"])
    t.check("daf: all of it", note(vim("5Gjdaf"))[2:4], ["```cpp", "```"])
    t.check("daa: an argument", note(vim("4Gfbdaa"))[3], "int outer(int a) {")
    t.check("daf in a quote: its lines alone", note(vim("15Gdaf"))[13:16], ["> ```python", ">", "> z = 1"])
    out, _ = run(t, "settle:5000;vim:6Gzc;frame;folddump", p)
    t.check("zc folds the block it is in", out.split(" | ")[0], "folds 5-6")
    # An edit of the code's structure: the apostrophe and the bracket in the
    # prose above are not the cell's.
    out, _ = run(t, "settle:5000;vim:4Gfa;command:Swap with the next argument, item or statement;lsptext", p)
    t.check("an argument past the next", note(out)[3], "int outer(int b, int a) {")
