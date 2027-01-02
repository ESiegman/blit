"""Editing comforts: lines moved and copied, brackets and quotes closed as
they are typed, and more carets than one. Needs the C++ grammar for the
cases in a comment.
"""

import os
import re
import shutil
import sys
from struct import pack

import drive

BASE = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.restore = false"
SNIPS = r'''blit.snippet("fn", "int ${1:name}(${2:void})\n{\n\t$0\n}", {lang = "cpp", desc = "a function"})
blit.snippet("pair", "${1:a} = ${1:a} + ${2|one,two|};")
blit.snippet("wrap", "(${TM_SELECTED_TEXT:nothing})$0")
blit.snippet("rst", "if (!${1:rst_n}) ${2:q} <= 0; else $2 <= ${1};$0")'''

DOCEND = "key:cmd+Down" if sys.platform == "darwin" else "key:cmd+End"
UP = "keyof:Move the lines up"
DOWN = "keyof:Move the lines down"


def setup(t):
    t.init(BASE + "\nblit.opt.editor.modal = false\n")
    t.write("vim.lua", BASE + "\nblit.opt.editor.modal = true\n")
    t.write("off.lua", BASE + "\nblit.opt.editor.modal = false\nblit.opt.editor.close_pairs = false\n")
    t.write("snip.lua", BASE + "\nblit.opt.editor.modal = false\n" + SNIPS + "\n")
    t.write("snipv.lua", BASE + "\nblit.opt.editor.modal = true\n" + SNIPS + "\n")


def fresh(t):
    t.write("l.txt", "one\ntwo\nthree\nfour")
    t.write("m.txt", "foo one\nfoo two\nbar foo\nend\n")
    t.write("p.cpp", "int f() {\n    g(x);\n}\n")


def not_told(out):
    return [l for l in out if not l.startswith("blit: ")]


def run(t, script, file=None, init=None):
    """The text after it, its lines joined by " / ", and the cursor
    (vimdump's line:column), joined by " @ "."""
    fresh(t)
    env = {"BLIT_INIT": t.path(init + ".lua")} if init else None
    out = not_told(t.once("frame;%s;frame;lsptext;vimdump" % script, file or t.path("l.txt"), size="1000x600", env=env))[-2:]
    cursor = out[-1].split("|")[2].replace(" ", "") if out and len(out[-1].split("|")) > 2 else ""
    return "%s @ %s" % (out[0] if out else "", cursor)


def test_lines_moved_and_copied(t):
    setup(t)
    t.check("Option+Down: the line goes down past the next", run(t, DOWN), "two / one / three / four @ 2:1")
    t.check("Option+Up: up", run(t, "key:Down;" + UP), "two / one / three / four @ 1:1")
    t.check("onto the last line, which has no end of its own", run(t, "key:Down;key:Down;" + DOWN), "one / two / four / three @ 4:1")
    t.check("the last line: nowhere to go", run(t, "key:Down;key:Down;key:Down;" + DOWN), "one / two / three / four @ 4:1")
    t.check("the lines chosen (one the selection ends at the start of is not)", run(t, "key:Down;key:shift+Down;key:shift+Down;" + DOWN), "one / four / two / three @ 4:6")
    t.check("one undo step (the cursor back where it was)", run(t, "key:Down;%s;key:cmd+Z" % DOWN), "one / two / three / four @ 2:1")
    t.check("copied below: the cursor goes with the copy", run(t, "key:Down;command:Copy the lines down"), "one / two / two / three / four @ 3:1")
    t.check("above: it stays with the lines it was on", run(t, "key:Down;command:Copy the lines up"), "one / two / two / three / four @ 2:1")
    # In a file of CRLF lines, their ends stay so, and the cursor on its character.
    def crlf(script):
        with open(t.path("crlf.txt"), "wb") as f:
            f.write(b"one\r\ntwo\r\nthree")
        t.once("frame;key:Down;key:Right;%s;text:|;save;frame" % script, t.path("crlf.txt"), size="1000x600")
        with open(t.path("crlf.txt"), "rb") as f:
            return f.read().decode().replace("\r\n", "/")
    t.check("CRLF: a line up", crlf(UP), "t|wo/one/three/")
    t.check("CRLF: a line down, past the last", crlf(DOWN), "one/three/t|wo/")
    t.check("CRLF: copied below", crlf("command:Copy the lines down"), "one/two/t|wo/three/")
    t.check("Vim: Visual mode's lines", run(t, "text:j;text:V;text:j;" + UP, init="vim"), "two / three / one / four @ 2:5")


def test_brackets_and_quotes(t):
    # Brackets and quotes closed as they are typed.
    setup(t)
    F = t.path("p.cpp")
    t.check("an opening bracket puts its closer after the cursor", run(t, "key:Down;key:End;key:Return;text:h;text:(", F), "int f() { /     g(x); /     h() / } /  @ 3:7")
    t.check("the closer typed steps over it", run(t, "key:Down;key:End;key:Return;text:h;text:(;text:a;text:)", F), "int f() { /     g(x); /     h(a) / } /  @ 3:9")
    t.check("Backspace between them takes both", run(t, "key:Down;key:End;key:Return;text:h;text:(;key:Backspace", F), "int f() { /     g(x); /     h / } /  @ 3:6")
    t.check("quotes the same way", run(t, 'key:Down;key:End;key:Return;text:s = ";text:x;text:"', F), 'int f() { /     g(x); /     s = "x" / } /  @ 3:12')
    t.check("Enter between braces: an indented line between them", run(t, "key:Down;key:End;key:Return;text:{;key:Return;text:y", F), "int f() { /     g(x); /     { /         y /     } / } /  @ 4:10")
    t.check("with a selection: round it", run(t, "key:Down;key:End;key:Left;key:Left;key:Left;key:shift+Right;text:[", F), "int f() { /     g([x]); / } /  @ 2:9")
    t.check("not before a word", run(t, "key:Down;key:End;key:Left;key:Left;key:Left;text:(", F), "int f() { /     g((x); / } /  @ 2:8")
    t.check("nor a quote after a letter, nor in a comment", run(t, "key:Down;key:End;key:Return;text:// it's (fine", F), "int f() { /     g(x); /     // it's (fine / } /  @ 3:18")
    t.check("a closer it did not put in is typed", run(t, "key:Down;key:End;key:Left;key:Left;text:)", F), "int f() { /     g(x)); / } /  @ 2:9")
    t.check("editor.close_pairs = false", run(t, "key:Down;key:End;key:Return;text:h;text:(", F, init="off"), "int f() { /     g(x); /     h( / } /  @ 3:7")
    t.check("Vim's Insert mode", run(t, "text:jA;text: q(;text:1;text:);key:Escape", F, init="vim"), "int f() { /     g(x); q(1) / } /  @ 2:14")
    # A block typed line by line, its closer typed too: the closer Enter put
    # on a line of its own is that one, not a second left over.
    t.check("a block typed line by line: one closer", run(t, "key:Down;key:End;key:Return;text:s ;text:{;key:Return;text:a;key:Return;text:b;key:Return;text:};text: E", F),
            "int f() { /     g(x); /     s { /         a /         b /     } E / } /  @ 6:8")
    t.check("(and so in Vim's Insert mode, a bracket's)", run(t, "text:jA;key:Return;text:h;text:(;key:Return;text:n;key:Return;text:);text:,;key:Escape", F, init="vim"),
            "int f() { /     g(x); /     h( /         n /     ), / } /  @ 5:6")
    t.check("a closer typed after text on its line is typed", run(t, "key:Down;key:End;key:Return;text:s ;text:{;key:Return;text:a ;text:}", F),
            "int f() { /     g(x); /     s { /         a } /     } / } /  @ 4:12")
    # C's own: the one statement under an "if (x)" with no brace a level in,
    # and back after it; a "{" alone under it as far in as it; a label as
    # far out as its block, what is under it a level in.
    t.check("C: the statement under an if with no brace a level in", run(t, "key:Down;key:End;key:Return;text:if (x);key:Return;text:y", F),
            "int f() { /     g(x); /     if (x) /         y / } /  @ 4:10")
    t.write("b.c", "int f() {\n    if (x)\n        while (y)\n            z();\n}\n")
    t.check("C: and after it, back as far as the outermost head", run(t, "key:Down;key:Down;key:Down;key:End;key:Return;text:w", t.path("b.c")),
            "int f() { /     if (x) /         while (y) /             z(); /     w / } /  @ 5:6")
    t.check("C: a brace alone under it, as far in as the if", run(t, "key:Down;key:End;key:Return;text:if (x);key:Return;text:{", F),
            "int f() { /     g(x); /     if (x) /     {} / } /  @ 4:6")
    t.check("and in Vim's Insert mode", run(t, "text:jo;text:if (x);key:Return;text:{;key:Escape", F, init="vim"),
            "int f() { /     g(x); /     if (x) /     {} / } /  @ 4:5")
    t.write("c.cpp", "class A {\n    int x;\n};\n")
    t.check("C++: public: as far out as the class, what is under it a level in", run(t, "key:Down;key:End;key:Return;text:public:;key:Return;text:int y", t.path("c.cpp")),
            "class A { /     int x; / public: /     int y / }; /  @ 4:10")
    t.check("and in Vim's Insert mode", run(t, "text:jo;text:public:;key:Return;text:int y;key:Escape", t.path("c.cpp"), init="vim"),
            "class A { /     int x; / public: /     int y / }; /  @ 4:9")


def test_enter_without_vim(t):
    # Enter without Vim: the new line as far in as the one before, a level
    # further after a line that opens one (by the language's rules, Vim's), a
    # closer typed at the start of a line a level out; a line left holding only
    # blanks is left empty; with no language known, only the line's own indent.
    setup(t)
    F = t.path("p.cpp")
    t.write("q.py", "def f(x):\n")
    t.write("q.lua", "if x then\n")
    t.write("q.txt", "    one {\n")
    t.check("C++: after { a level in, } typed goes a level out", run(t, "key:End;key:Return;text:if (x) {;key:Return;text:y();key:Return;text:}", F, init="off"), "int f() { /     if (x) { /         y() /     } /     g(x); / } /  @ 4:6")
    t.check("the closer and its going out: one undo step", run(t, "key:End;key:Return;text:if (x) {;key:Return;text:y();key:Return;text:};key:cmd+z", F, init="off"), "int f() { /     if (x) { /         y() /          /     g(x); / } /  @ 4:9")
    t.check("what is selected replaced; a closer that comes down goes out", run(t, "key:Down;key:End;key:Left;key:Left;key:Left;key:shift+Right;key:Return", F), "int f() { /     g( /     ); / } /  @ 3:5")
    t.check(
        "Python: after a colon a level in, after return a level out; else goes out",
        run(t, "key:End;key:Return;text:for r in x:  # each;key:Return;text:if r:;key:Return;text:y = 1;key:Return;text:else:;key:Return;text:return 2;key:Return;text:z = 3", t.path("q.py")),
        "def f(x): /     for r in x:  # each /         if r: /             y = 1 /         else: /             return 2 /         z = 3 /  @ 7:14",
    )
    t.check("Lua: then opens; end, then Enter, closes", run(t, "key:End;key:Return;text:f();key:Return;text:end;key:Return;text:g()", t.path("q.lua")), "if x then /     f() / end / g() /  @ 4:4")
    t.check("Enter and the line going out: one undo step", run(t, "key:End;key:Return;text:f();key:Return;text:end;key:Return;key:cmd+z", t.path("q.lua")), "if x then /     f() /     end /  @ 3:8")
    t.check("no language: the line's indent, and a line of only blanks left empty", run(t, "key:End;key:Return;key:Return;text:two", t.path("q.txt")), "    one { /  /     two /  @ 3:8")
    t.write("r.txt", "x\n")
    t.check("a language chosen for the file: its rules from then on", run(t, "key:End;key:Return;statusclick:Plain;text:python;key:Return;text:if y:;key:Return;text:z", t.path("r.txt")), "x / if y: /     z /  @ 3:6")


def test_lines_copied_cut_and_deleted(t):
    # Nothing selected: Copy and Cut take the cursor's line, which goes back
    # above the line it is pasted on. "Delete the lines" leaves the clipboard.
    setup(t)
    l = t.path("l.txt")
    t.check("copied, and pasted above the line it is pasted on, the cursor where it was in it",
            carets(t, "key:Right;key:cmd+c;key:Down;key:Down;key:Right;key:cmd+v;text:_", l), "one / two / one / th_ree / four @ *4:4")
    t.check("cut", carets(t, "key:Down;key:Right;key:cmd+x", l), "one / three / four @ *2:2")
    t.check("cut and pasted: the line moved, and one undo each", carets(t, "key:Right;key:cmd+x;key:Down;key:cmd+v;key:cmd+z", l), "two / three / four @ *2:2")
    t.check("the last line, which has no end: cut with the one before it, pasted as a line", carets(t, "key:Down;key:Down;key:Down;key:cmd+x;key:Up;key:cmd+v", l), "one / four / two / three @ *3:1")
    t.check("over what is selected: put in its place", carets(t, "key:cmd+c;key:Down;key:shift+End;key:cmd+v", l), "one / one /  / three / four @ *3:1")
    t.check("what is selected, copied: pasted where the cursor is, as before", carets(t, "key:shift+End;key:cmd+c;key:Down;key:cmd+v", l), "one / twoone / three / four @ *2:7")
    delete = "command:Delete the lines"
    t.check("Delete the lines: the cursor's", carets(t, "key:Down;key:Right;" + delete, l), "one / three / four @ *2:2")
    t.check("those the selection is on", carets(t, "key:Right;key:shift+Down;" + delete, l), "three / four @ *1:2")
    t.check("the last one, with the line end before it", carets(t, "key:Down;key:Down;key:Down;" + delete, l), "one / two / three @ *3:1")
    t.check("the only one: an empty file", carets(t, delete, t.write("only.txt", "abc")), " @ *1:1")
    t.check("at several carets, lines apart, one step to undo", carets(t, "%s;%s;%s" % (BELOW, BELOW, delete), l), "four @ *1:1")
    t.check("and undone", carets(t, "%s;%s;%s;key:cmd+z" % (BELOW, BELOW, delete), l).split(" @")[0], "one / two / three / four")
    t.check("the clipboard as it was", carets(t, "key:cmd+c;key:Down;%s;key:cmd+v" % delete, l), "one / one / three / four @ *3:1")


def test_text_dropped(t):
    # Text dragged from another program, as SDL gives it: a line at a time,
    # then that it is whole. In where it is dropped, as a paste.
    setup(t)
    l = t.path("l.txt")
    t.check("where it was dropped, the cursor after it", carets(t, "frame;droptext:big |3|3", l), "one / two / thbig ree / four @ *3:7")
    t.check("lines, one step to undo", carets(t, "frame;droptext:A\nB|2|1", l).split(" @")[0], "one / A / Btwo / three / four")
    t.check("and undone", carets(t, "frame;droptext:A\nB|2|1;key:cmd+z", l).split(" @")[0], "one / two / three / four")
    t.check("what was selected stays", carets(t, "key:shift+End;frame;droptext:x|2|1", l), "one / xtwo / three / four @ *2:2")
    t.check("the same text as a line copied whole: in where it was dropped all the same", carets(t, "key:cmd+c;frame;droptext:one|2|2", l).split(" @")[0], "one / tonewo / three / four")
    t.check("a tab that is not to be typed in: said", any("not one to put text in" in x for x in t.once("command:Show the disk use;diskwait;frame;droptext:x|1|1", l, size="900x500")), True)


def test_enter_in_markdown(t):
    # Enter in any Markdown file's list or quote: the next item (its bullet,
    # number or [ ] put in) or the quote's next line, the end of either from
    # an empty one; Shift+Enter only a line break. With Vim's Insert mode too,
    # . doing it again. In code, and in another language, none of it.
    setup(t)
    for name, text in (("a", "- one\n"), ("n", "1. one\n2. two\n"), ("s", "1. one\n1. two\n"), ("k", "* [x] one\n"), ("q", "> one\n"), ("c", "```\n- one\n```\n")):
        t.write("e%s.md" % name, text)
    t.write("e.txt", "- one\n")
    F = lambda n: t.path("e%s.md" % n)
    nl = "key:End;key:Return;"
    t.check("a bullet, and out of the list from an empty item", run(t, nl + "text:two;key:Return;key:Return;text:after", F("a")), "- one / - two / after /  @ 3:6")
    t.check("a number, those after it counted again", run(t, nl + "text:new", F("n")), "1. one / 2. new / 3. two /  @ 2:7")
    t.check("numbers all the same stay so", run(t, nl + "text:new", F("s")), "1. one / 1. new / 1. two /  @ 2:7")
    t.check("a task", run(t, nl + "text:new", F("k")), "* [x] one / * [ ] new /  @ 2:10")
    t.check("a quote, and out of it", run(t, nl + "text:two;key:Return;key:Return;text:after", F("q")), "> one / > two / after /  @ 3:6")
    t.check("Shift+Enter: a line break", run(t, "key:End;key:shift+Return;text:two", F("a")), "- one / two /  @ 2:4")
    t.check("one undo step", run(t, nl + "key:cmd+z", F("n")), "1. one / 2. two /  @ 1:7")
    t.check("in code: a line break", run(t, "key:Down;" + nl + "text:x", F("c")), "``` / - one / x / ``` /  @ 3:2")
    t.check("no Markdown: a line break", run(t, nl + "text:x", t.path("e.txt")), "- one / x /  @ 2:2")
    t.check("Vim: Insert mode, and again with .", run(t, "text:A;key:Return;text:two;key:Escape;text:.", F("a"), init="vim"), "- one / - two / - two /  @ 3:5")
    t.check("Vim: a count", run(t, "text:2A;key:Return;text:two;key:Escape", F("n"), init="vim"), "1. one / 2. two / 3. two / 4. two /  @ 3:6")


BELOW = "command:Add a caret on the line below"
NEXT = "command:Add the next match to the carets"
EVERY = "command:Add carets to every match"


def carets(t, script, file=None, init=None):
    """The text after it (" / " between lines) and every caret."""
    fresh(t)
    out = not_told(t.once("frame;%s;frame;lsptext;caretdump" % script, file or t.path("m.txt"), size="1000x600", env={"BLIT_INIT": init or t.path("init.lua")}))[-2:]
    return "%s @ %s" % (out[0] if out else "", out[-1] if out else "")


def test_more_carets_than_one(t):
    # More carets than one: added on the lines below, at the next match and at
    # every match; typing, deleting and moving at each, one undo for all; Esc
    # leaves the primary; copied a line each, and pasted a line each where the
    # lines are as many as the carets. (And with Vim: commands at each.)
    # (The commands by name: off a Mac the line below has no key, and with Vim's
    # modes Ctrl+D is Vim's. And the text's ends: Cmd+Up and Cmd+Down on a Mac,
    # Ctrl+Home and Ctrl+End elsewhere.)
    setup(t)
    text_start = "cmd+Up" if t.mac else "ctrl+Home"
    vim = t.path("vim.lua")
    t.check("carets on the lines below, typed at each", carets(t, "%s;%s;key:End;text:!" % (BELOW, BELOW), t.path("l.txt")), "one! / two! / three! / four @ *1:5 2:5 3:7")
    # From a selection, whichever way it was made: above its first line, below its last.
    above, l = "command:Add a caret on the line above", t.path("l.txt")
    t.check("a caret above a selection made downward", carets(t, "key:Down;key:Down;key:shift+Down;%s;text:_" % above, l), "one / _two / _four @ 2:2 *3:2")
    t.check("and one made upward", carets(t, "key:Down;key:Down;key:Down;key:shift+Up;%s;text:_" % above, l), "one / _two / _four @ 2:2 *3:2")
    t.check("a caret below one made upward", carets(t, "key:Down;key:Down;key:shift+Up;%s;text:_" % BELOW, l), "one / _three / _four @ *2:2 3:2")
    t.check("the next match, thrice, typed over", carets(t, "%s;%s;%s;text:X" % (NEXT, NEXT, NEXT)), "X one / X two / bar X / end /  @ 1:2 2:2 *3:6")
    t.check("every match, deleted, then moved and typed at each (past a line's end: the next line)", carets(t, EVERY + ";key:Backspace;key:Right;text:_"), " _one /  _two / bar  / _end /  @ *1:3 2:3 4:2")
    t.check("one undo for all, the primary's selection back; Esc leaves one", carets(t, EVERY + ";key:Backspace;key:cmd+z;key:Escape"), "foo one / foo two / bar foo / end /  @ *1:4-1:1")
    t.check(
        "copied a line each, pasted a line each",
        carets(t, "%s;%s;key:End;key:shift+word+Left;key:cmd+c;key:Escape;key:%s;%s;%s;key:cmd+v" % (BELOW, BELOW, text_start, BELOW, BELOW)),
        "onefoo one / twofoo two / foobar foo / end /  @ *1:4 2:4 3:4",
    )
    # Copied with nothing selected at some of the carets (each line back to
    # its own), or at any.
    each = "%s;%s;key:shift+End;key:cmd+c;key:End;text:-;key:cmd+v" % (BELOW, BELOW)
    t.check("nothing selected at the first caret", carets(t, each, t.write("e1.txt", "\nab\ncd\n")).split("  @")[0], "- / ab-ab / cd-cd /")
    t.check("nor at the last", carets(t, each, t.write("e2.txt", "ab\ncd\n")).split(" @")[0], "ab-ab / cd-cd / -")
    t.check("nothing selected at any: the line of each, whole, cut", carets(t, "key:Down;key:Right;%s;key:cmd+x" % BELOW, t.path("l.txt")), "one / four @ *2:2")
    t.check("and pasted at as many carets, each above its line", carets(t, "key:Right;%s;key:cmd+c;key:Down;key:cmd+v" % BELOW, t.path("l.txt")), "one / one / two / two / three / four @ *3:2 5:2")
    # Whole lines copied at each go back whole, one to each caret; pasted
    # elsewhere they are those lines, with no empty ones between.
    whole = "%s;key:shift+Down;key:cmd+c;" % BELOW
    lines3 = t.write("w3.txt", "a\nb\nc\nd\n")
    t.check("whole lines, pasted at as many carets", carets(t, whole + "key:Right;key:cmd+v", lines3).split(" @")[0], "a / a / b / b / c / d / ")
    t.check("and at one", carets(t, whole + "key:Escape;key:%s;key:cmd+v" % ("cmd+Up" if t.mac else "ctrl+Home"), lines3).split(" @")[0], "a / b / a / b / c / d / ")
    t.check("Vim: a command at each", carets(t, "%s;%s;text:A!;key:Escape" % (BELOW, BELOW), t.path("l.txt"), vim), "one! / two! / three! / four @ *1:4 2:4 3:6")
    t.check("Vim: the matches as Visual mode's, changed at each", carets(t, "%s;%s;%s;text:cX;key:Escape" % (NEXT, NEXT, NEXT), t.path("m.txt"), vim), "X one / X two / bar X / end /  @ 1:1 2:1 *3:5")
    t.check("Vim: undone once, for all", carets(t, "%s;%s;text:dw;text:u" % (BELOW, BELOW), t.path("m.txt"), vim), "foo one / foo two / bar foo / end /  @ *1:1")
    t.write("q2.py", "def a():\ndef b():\n")
    t.check("Enter at each, indented by the language's rules", carets(t, BELOW + ";key:End;key:Return;text:x", t.path("q2.py")), "def a(): /     x / def b(): /     x /  @ *2:6 4:6")
    t.check("and undone once, for all", carets(t, BELOW + ";key:End;key:Return;key:cmd+z", t.path("q2.py")), "def a(): / def b(): /  @ *1:9")

    t.write("w.txt", "foo food foo foo\nx:1\nlong:2\n")
    w = t.path("w.txt")
    t.check("a word taken from the cursor: the next whole word, not the start of another", carets(t, "%s;%s;text:X" % (NEXT, NEXT), w), "X food X foo / x:1 / long:2 /  @ 1:2 *1:9")
    t.check("selected by hand: any match", carets(t, "key:shift+Right;key:shift+Right;key:shift+Right;%s;text:X" % NEXT, w), "X Xd foo foo / x:1 / long:2 /  @ 1:2 *1:4")
    t.check("skipped: the next instead", carets(t, "%s;%s;command:Skip this match for the next;text:X" % (NEXT, NEXT), w), "X food foo X / x:1 / long:2 /  @ 1:2 *1:13")
    t.check("Cmd+U: the last added taken back", carets(t, "%s;%s;command:Take back the last caret added;text:X" % (NEXT, NEXT), w), "X food foo foo / x:1 / long:2 /  @ *1:2")
    t.check("a caret at the end of each line selected", carets(t, "key:shift+Down;key:shift+Down;command:Add a caret at the end of each line selected;text:!", w), "foo food foo foo! / x:1! / long:2 /  @ 1:18 *2:5")
    t.check("the matches of a pattern in what is selected", carets(t, "key:shift+End;command:Select each match of a pattern\u2026;text:fo*;key:Return;text:Y", w), "Y Yd Y Y / x:1 / long:2 /  @ 1:2 1:4 1:7 *1:9")
    t.check("split by one", carets(t, "key:shift+End;command:Split the selection by a pattern\u2026;text: ;key:Return;text:Z", w), "Z Z Z Z / x:1 / long:2 /  @ 1:2 1:4 1:6 *1:8")
    t.check("the carets lined up", carets(t, "key:Down;key:Right;key:shift+Right;%s;command:Line the carets up;key:Left;text:|" % EVERY, w), "foo food foo foo / x   |:1 / long|:2 /  @ *2:6 3:6")

def test_snippets(t):
    # Snippets of one's own: Tab after the trigger puts one in, indented, and
    # goes from stop to stop; a stop in two places takes what is typed at both;
    # a choice is chosen; one wraps what is selected (from the list of them);
    # one for C++ is not put in elsewhere; undo, or Esc, ends it.
    setup(t)

    def snip(script, init="snip"):
        t.write("s.cpp", "x\n")
        return carets(t, script, t.path("s.cpp"), t.path(init + ".lua"))

    t.check("Tab after a trigger: the snippet, filled in from stop to stop", snip("key:End;key:Return;text:fn;key:Tab;text:add;key:Tab;key:Tab;text:return 1"), "x / int add(void) / { /     return 1 / } /  @ *4:13")
    t.check("Enter in one: as far in as the line", snip("key:End;key:Return;text:fn;key:Tab;text:add;key:Tab;key:Tab;text:a = 1;key:Return;text:return a"), "x / int add(void) / { /     a = 1 /     return a / } /  @ *5:13")
    t.check("with Vim, in Insert mode", snip("text:A;key:Return;text:fn;key:Tab;text:add;key:Tab;text:int a;key:Tab;text:return a;key:Escape", "snipv"), "x / int add(int a) / { /     return a / } /  @ *4:12")
    t.check("a stop in two places, then a choice", snip("key:End;key:Return;text:pair;key:Tab;text:k;key:Tab;key:Down;key:Return"), "x / k = k + two; /  @ *2:12")
    t.check("a stop's other places show its placeholder, not nothing", snip("key:End;key:Return;text:rst;key:Tab;key:Tab;key:Tab"), "x / if (!rst_n) q <= 0; else q <= rst_n; /  @ *2:37")
    t.check("and what is typed at the stop goes in each", snip("key:End;key:Return;text:rst;key:Tab;key:Tab;text:r"), "x / if (!rst_n) r <= 0; else r <= rst_n; /  @ *2:14 2:27")
    t.check("one wrapping what is selected, from the list", snip("key:shift+End;command:Insert a snippet…;text:wrap;key:Return;text:!"), "(x)! /  @ *1:5")
    t.check("undo ends it (Tab then puts it in again, not on to its next stop)", snip("key:End;key:Return;text:fn;key:Tab;key:cmd+z;key:Tab"), "x / int name(void) / { /      / } /  @ *2:9-2:5")
    t.write("s.txt", "x\n")
    t.check("a trigger inside a longer word, or for another language: a tab", carets(t, "key:End;key:Return;text:afn;key:Tab", t.path("s.txt"), t.path("snip.lua")), "x / afn  /  @ *2:5")
    # (Points as rows and columns of the text, @ROW,COL: any font, any frame.)
    t.check("Alt+click: a caret, gone again; Alt+drag: a column", carets(t, "click:@0,3;release;click:@2,3,1,alt;release;click:@2,3,1,alt;release;click:@1,3,1,alt;drag:@3,6,1,alt;release;text:Q"), "fooQ one / fooQo / barQo / endQ /  @ 1:5 2:5 3:5 *4:5")


def test_local_history(t):
    # Local history: the text on disk kept at the first save (frames drawn
    # while typing before it, as a window would), then each save; the versions
    # listed, each tried out as a diff against now, one put back.
    setup(t)
    hist = {"BLIT_HISTORY_DIR": t.path("data")}
    t.write("hist.txt", "one\ntwo\n")
    h = t.path("hist.txt")
    t.once("frame;text:X;frame;frame;save;text:Y;frame;save;frame", h, size="1000x600", env=hist)
    out = t.once("frame;historydump", h, size="1000x600", env=hist)
    t.check("local history: the text before the first save, and each save", out[-1] if out else "", "sss")
    out = not_told(t.once("frame;command:Show the file's local history;frame;key:Down;frame;lsptext;key:Down;frame;key:Return;frame;lsptext;dump:tabs", h, size="1000x600", env=hist))
    t.check("tried out: the diff against now; chosen: put back, the tab of diffs gone", "".join(l + "#" for l in out[-3:]), "@@ -1 +1 @@ / -Xone / +XYone /  two#one / two / #tabs: >[hist.txt*]#")
    # The list: the clock to the second, and at the right the lines in and out since.
    b = t.blit(h, size="1000x600", env=hist)
    b("frame;text:new;key:Return;frame;command:Show the file's local history;frame")
    b("settle;frame")
    rows = b.last("finddump").split(" : ", 1)[1]
    t.check("its undo states among its versions, by time", re.sub(r" {2,}", "  ", re.sub(r"\w+ \d+ \w+ \d\d:\d\d:\d\d", "WHEN", rows)),
            ">WHEN  undo step 2, now  just now WHEN  undo step 1  just now WHEN  saved  just now WHEN  saved  just now WHEN  saved  just now")
    t.check("each its lines since", b.last("findnotes"), "as now | +2 \u22121 | +1 \u22120 | +2 \u22121 | +2 \u22121")
    b("key:Down;key:Return;frame;key:cmd+z;frame")
    t.check("an undo state gone to, and one undo takes that back", b.last("lsptext"), "new / XYone / two / ")
    b.close()
    # Changes a line or two apart: one hunk, each line in it once.
    n = t.write("near.txt", "".join("%d\n" % i for i in range(1, 21)))
    t.once("frame;text:X;save;frame;key:Down;key:Down;key:Down;key:Home;text:Y;save;frame;key:cmd+Down;text:Z;save;frame" if t.mac else
           "frame;text:X;save;frame;key:Down;key:Down;key:Down;key:Home;text:Y;save;frame;key:ctrl+End;text:Z;save;frame", n, size="1000x600", env=hist)
    out = not_told(t.once("frame;command:Show the file's local history;frame;key:Down;key:Down;key:Down;frame;lsptext", n, size="1000x600", env=hist))
    t.check("two changes close together: one hunk; the one far off, its own", out[-1] if out else "", "@@ -1 +1 @@ / -1 / +X1 /  2 /  3 / -4 / +Y4 /  5 /  6 /  7 / @@ -18 +18 @@ /  18 /  19 /  20 / +Z")
    # Written over what another program wrote since: that is kept too. A file
    # in another encoding: its versions as text.
    o = t.write("over.txt", "one\n")
    b = t.blit(o, size="1000x600", env=hist)
    b("frame;text:X;save;frame")
    t.write("over.txt", "another program's\n")
    os.utime(o, (1, 1))
    b("text:Y;save;frame;key:Return;frame")
    t.check("saved over another program's text: kept first", (open(o).read(), b.last("historydump")), ("XYone\n", "ssss"))
    out = b("command:Show the file's local history;frame;key:Down;frame;lsptext;key:Escape")
    t.check("and there to go back to", "-another program's" in out[-1], True)
    b.close()
    with open(t.path("wide.txt"), "wb") as f:
        f.write("caf\u00e9\n".encode("utf-16"))
    out = not_told(t.once("frame;text:X;save;frame;historydump;command:Show the file's local history;frame;key:Down;frame;lsptext", t.path("wide.txt"), size="1000x600", env=hist))
    t.check("a UTF-16 file: the version on disk as text", out[-1], "@@ -1 +1 @@ / -caf\u00e9 / +Xcaf\u00e9")
    # Where the history cannot be kept (a file in the way of its folder): the
    # file is saved all the same, and blit goes on.
    t.write("nohist", "in the way\n")
    t.write("hist2.txt", "one\n")
    b = t.blit(t.path("hist2.txt"), size="1000x600", env={"BLIT_HISTORY_DIR": t.path("nohist")})
    b("frame;text:X;save;frame")
    b.close()
    with open(t.path("hist2.txt")) as f:
        t.check("local history that cannot be kept: saved all the same", "%s %s" % (b.proc.returncode, f.read().rstrip("\n")), "0 Xone")


def test_a_file_gone_from_under_its_tab(t):
    # Moved or deleted by another program while open: the tab says so, the
    # text stays, and saving writes it back where it was.
    setup(t)
    t.write("gone.txt", "hi\n")
    g = t.path("gone.txt")
    b = t.blit(g, size="1000x600")
    b("frame")
    os.rename(g, t.path("moved.txt"))  # (once blit has the file open: reload looks then, as coming back to the window would)
    out = b("reload;frame;tabsdump;text:x;save;frame;tabsdump")
    t.check("said, the tab marked, and saving takes the mark away", " ;; ".join(out[-3:]), "blit: gone.txt is no longer on disk: its tab keeps the text, and saving writes it back ;; gone.txt (deleted) ;; gone.txt")
    t.check("written back", "%s %s" % (os.path.exists(g), os.path.exists(t.path("moved.txt"))), "True True")


def test_spelling(t):
    # Spelling: the words of comments (not of strings, names, addresses or
    # capitals; nor a programmer's words, malloc or testbench, nor British
    # spellings, colour or initialise), of Markdown's text (not its code);
    # Option+Enter on one, its suggestions. Where there is no English
    # checker, skipped.
    t.grammar("c", "markdown")
    setup(t)
    t.write("sp.c", '// This functon adds the numbrs, see http://example.com/teh_page\n// malloc the testbench colour, initialise its behaviour\nint totl_count = 0;  // HTTP and getValue are fine\nconst char* s = "a mispelled string";\n')
    t.write("sp.md", "# Notes\n\nSome recieved text with `codde` in it.\n")
    t.write("nospell.lua", BASE + "\nblit.opt.editor.modal = true\nblit.opt.editor.spell_check = false\n")
    vim = {"BLIT_INIT": t.path("vim.lua")}
    sp = t.path("sp.c")

    def last(script, file=sp, env=vim):
        out = t.once(script, file, size="1400x600", env=env)
        return out[-1] if out else ""

    # The words checked, whatever the checker: not an address's, a scheme's
    # before "://" or a "mailto:" among them; a colon before a space keeps
    # the word.
    t.check("the words checked: none of an address", last("frame;spellwords:see http://example.com/teh_page and mailto:someone, Note: this works"), "see and Note this works")
    # Past ASCII: a word ends at a curly quote, a dash or an ellipsis; one with a letter there is left alone, and a curly apostrophe is an apostrophe.
    t.check("the words checked: those beside signs past ASCII", last("frame;spellwords:\u201cquoted\u201d one\u2014two so\u2026 caf\u00e9s na\u00efve doesn\u2019t hy\u00adphen great\U0001f389"), "quoted one two doesn\u2019t great")
    got = last("frame;spelldump")
    if got == "no checker":
        print("spelling skipped: no English checker here")
    else:
        t.check("spelling: comments, not strings, names, addresses, capitals, code words or British spellings", got, "functon numbrs")
        t.check("Markdown: its text, not its code", last("frame;spelldump", t.path("sp.md")), "recieved")
        out = t.once("frame;spelldump;vim:ff;key:alt+Return;frame;finddump;key:Return;frame;spelldump", sp, size="1400x600", env=vim)
        got = "".join(re.sub(r"pick \[\] [0-9]* : >([a-z]*) .*Add.*", r"first \1, and Add", l) + "#" for l in out[-2:])
        t.check("Option+Enter: its suggestions (the dictionary's last); chosen, it is right", got, "first function, and Add#numbrs#")
        t.check("editor.spell_check = false: none", last("frame;spelldump", env={"BLIT_INIT": t.path("nospell.lua")}), "off")
        # A terminal brought to the front while the words of a change were still
        # due to be checked: the check waits for the file to be in front again,
        # and the main loop rests meanwhile (it was woken every turn, for good).
        # (wait:500: past the check's due time, which is what is tested.)
        out = t.once("frame;vim:Ax;key:Escape;frame;key:ctrl+`;frame;wait:500;settle:3000;key:ctrl+`;frame;spelldump", sp, size="1400x600", env={"BLIT_INIT": t.path("vim.lua"), "BLIT_TERM_SHELL": "/bin/sh"})
        got = "".join(("busy" if l.startswith("settle: still busy") else l) + "#" for l in out)
        t.check("a terminal in front before a change's words were checked: the loop rests, and they are checked after", got, "functon numbrs#")
    # On Linux, no English dictionary: nothing said as a file opens, but
    # asked for (Option+Enter on a word) which is missing, and the setting's
    # row in Settings says so too. (Hunspell is linked into blit, so only the
    # dictionaries can be missing: here they are hidden.)
    if not t.mac:
        os.makedirs(t.path("no-dicts"), exist_ok=True)
        why = "there is no English dictionary (en_US, en_GB or en) for Hunspell on this machine"
        nod = {"BLIT_INIT": t.path("vim.lua"), "BLIT_HUNSPELL_DIRS": t.path("no-dicts")}
        out = t.once("frame;spelldump;vim:j;frame;spelldump", sp, size="1400x600", env=nod)
        t.check("no English checker on Linux: nothing said as a file opens", str(sum("not checked" in l for l in out)), "0")
        out = t.once("frame;spelldump;vim:ff;key:alt+Return;frame", sp, size="1400x600", env=nod)
        t.check("asked for on a word: which is missing", "\n".join(l for l in out if "Spelling is not checked" in l), "blit: Spelling is not checked: %s (editor.spell_check in Settings)" % why)
        out = t.once("frame;spelldump;settingsopen:editor.spell_check;frame;settingsdump", sp, size="1400x600", env=nod)
        t.check("and the setting's row says so", "\n".join(re.sub(r"\s+", " ", m).rstrip(" ") for l in out for m in re.findall(r"not checked here: [^|]*", l)), "not checked here: " + why)
        # blit's own en_US dictionary (beside the binary in a build folder,
        # share/blit/hunspell when installed), the only place looked in: it
        # checks the words, whatever this machine has.
        own = {"BLIT_INIT": t.path("vim.lua"), "BLIT_HUNSPELL_DIRS": os.path.join(os.path.dirname(t.binary), "hunspell")}
        t.check("blit's own English dictionary: the words checked by it", last("frame;spelldump", env=own), "functon numbrs")  # (a string's words not checked, as above)
        t.write("curly.md", "It doesn\u2019t matter \u2014 \u201crecieved\u201d\u2026\n")
        t.check("words beside curly quotes checked, a curly apostrophe right", last("frame;spelldump", t.path("curly.md"), env=own), "recieved")
        # editor.spell_language: German's words, its dictionary in Latin-1, beside English's; changed while blit runs, and one that is missing said in Settings.
        os.makedirs(t.path("dicts"), exist_ok=True)
        t.write("dicts/de_DE.aff", "SET ISO8859-1\n")
        with open(t.path("dicts/de_DE.dic"), "wb") as f:
            f.write("3\nprüfen\nWerte\ndie\n".encode("latin-1"))
        t.write("de.md", "Die Werte prüfen, prüffen. Check the recieved text.\n")
        both = dict(own, BLIT_HUNSPELL_DIRS=t.path("dicts") + ":" + own["BLIT_HUNSPELL_DIRS"])
        language = lambda l: "lua:blit.opt.editor.spell_language = '%s';frame;spelldump" % l
        out = t.once("frame;spelldump;%s;%s;%s" % (language("de"), language("en,de"), language("en")), t.path("de.md"), size="1400x600", env=both)
        t.check("English, German, both, English again", out[-4:], ["Werte recieved", "prüffen Check the recieved text", "prüffen recieved", "Werte recieved"])
        out = t.once("frame;%s;settingsopen:editor.spell_language;frame;settingsdump" % language("en,nl"), t.path("de.md"), size="1400x600", env=both)
        late = t.once("frame;settingsopen:editor.spell_language;lua:blit.opt.editor.spell_language = 'en,nl';frame;spelldump;frame;settingsdump", t.path("de.md"), size="1400x600", env=both)
        t.check("and once it is known, in Settings open already", 'there is no dictionary of "nl"' in re.sub(r"\s+", " ", " ".join(late)), True)
        t.check("a language with no dictionary: the setting's row says so", 'there is no dictionary of "nl" for Hunspell on this machine' in re.sub(r"\s+", " ", " ".join(out)), True)
        # Two folders with a dictionary: the first one's is used (the system's, before blit's own).
        os.makedirs(t.path("first-dict"), exist_ok=True)
        t.write("first-dict/en_US.aff", "SET UTF-8\n")
        t.write("first-dict/en_US.dic", "2\nfuncton\nnumbrs\n")
        got = last("frame;spelldump", env=dict(own, BLIT_HUNSPELL_DIRS=t.path("first-dict") + ":" + own["BLIT_HUNSPELL_DIRS"]))
        t.check("two dictionaries: the first folder's", "%s, %s" % ("functon" in got, "adds" in got), "False, True")


LONG = "This paragraph goes on for a good while so that it has to wrap onto the rows under it when the view is narrower than it is, which it will be here, more than once."


def wr(t, script, file, init="vim"):
    """What a run printed, but what it told."""
    return not_told(t.once("frame;" + script, file, size="900x500", env={"BLIT_INIT": t.path(init + ".lua")}))


def rows_of(line):
    m = re.search(r", ([0-9]*) rows", line)
    return int(m.group(1)) if m and m.group(1) else 0


def ln_col(line):
    return re.sub(r".*\| Ln ([0-9]*), Col ([0-9]*).*", r"\1:\2", line)


def test_large_files_and_hidden_characters(t):
    # A file with a line past editor.long_line opens with no soft wrap (said
    # once, with how to have it); invisible characters (a zero width space,
    # bidi controls) and mixed line ends are said as a file opens, and the
    # commands find the one and fix the other.
    setup(t)
    t.write("wrapall.lua", BASE + "\nblit.opt.editor.modal = true\nblit.opt.editor.soft_wrap = true\n")
    t.write("short.lua", BASE + "\nblit.opt.editor.modal = true\nblit.opt.editor.soft_wrap = true\nblit.opt.editor.long_line = 0\n")
    mini = t.write("min.js", "var a = 1; " * 1200 + "\n")
    out = t.once("frame;wrapdump", mini, size="900x500", env={"BLIT_INIT": t.path("wrapall.lua")})
    t.check("a minified file: said why", [l for l in out if l.startswith("blit: ")][-1:],
            ['blit: min.js is large (line 1 is 13200 bytes long): no language server and no soft wrap. "Use the language server and soft wrap in this large file" turns them on.'])
    t.check("and it does not wrap", out[-1], "off")
    t.check("allowed: it wraps", re.sub(r"^width .*", "on", wr(t, "command:Use the language server and soft wrap in this large file;frame;wrapdump", mini, "wrapall")[-1]), "on")
    t.check("editor.long_line = 0: none is large by its lines", re.sub(r"^width .*", "on", wr(t, "wrapdump", mini, "short")[-1]), "on")
    # Large or not goes by what the file holds now, also read again in its place.
    grown = t.write("grown.js", "var a = 1;\n")
    b = t.blit(grown, size="900x500", env={"BLIT_INIT": t.path("wrapall.lua")})
    small = b.last("frame;wrapdump")
    t.write("grown.js", "var a = 1; " * 1200 + "\n")
    large = b.last("command:Revert to disk;settle;frame;wrapdump")
    t.write("grown.js", "var a = 2;\n")
    t.check("a file that grew a long line, and lost it", (small != "off", large, b.last("command:Revert to disk;settle;frame;wrapdump") != "off"), (True, "off", True))
    b.close()
    inv = t.write("inv.c", "int a;\nint b\u200b = 1; /* \u202e } \u2066 */\n")
    said = [l for l in t.once("frame", inv, size="900x500", env={"BLIT_INIT": t.path("vim.lua")}) if l.startswith("blit: ")]
    t.check("invisible characters: counted, the first named, bidi said", said[-1:],
            ['blit: 3 invisible characters, the first a zero width space (U+200B) on line 2 (bidi controls can make code read other than it runs). "Go to the next invisible character" finds them, "Remove the invisible characters" takes them out.'])
    out = wr(t, "command:Go to the next invisible character;frame;statusdump;command:Go to the next invisible character;frame;statusdump;vim:G$;command:Go to the next invisible character;frame;statusdump", inv)
    t.check("go to the next: each in turn, then round to the first", [ln_col(l) for l in out[-3:]], ["2:6", "2:15", "2:6"])
    t.check("none: said", t.once("frame;command:Go to the next invisible character", t.write("plain.c", "int a;\n"), size="900x500", env={"BLIT_INIT": t.path("vim.lua")})[-1], "blit: No invisible characters in this file")
    b = t.blit(inv, size="900x500", env={"BLIT_INIT": t.path("vim.lua")})
    text = lambda: b.last("lsptext")
    said = lambda: [l for l in b("command:Remove the invisible characters;frame") if l.startswith("blit: ")][-1:]
    was = text()
    b("frame;vim:G$;frame")
    t.check("removed, all of them, and said", said(), ["blit: Removed 3 invisible characters"])
    t.check("the text without them, the cursor at its place in it", (text(), ln_col(b.last("frame;statusdump"))), ("int a; / int b = 1; /*  }  */ / ", "2:20"))
    b("text:u;frame")
    t.check("one step to undo", text(), was)
    b("text:i\u200b\u200d;key:Escape;frame")
    t.check("a joiner that counts only once the one before it is gone: gone too", (said(), text()), (["blit: Removed 5 invisible characters"], "int a; / int b = 1; /*  }  */ / "))
    t.check("none left: said", said(), ["blit: No invisible characters in this file"])
    b.close()
    mixed = t.write("mixed.txt", "one\r\ntwo\r\nthree\nfour\r\n")
    said = [l for l in t.once("frame", mixed, size="900x500", env={"BLIT_INIT": t.path("vim.lua")}) if l.startswith("blit: ")]
    t.check("mixed line ends: counted", said[-1:], ['blit: Mixed line ends: 3 CRLF, 1 LF. "Make the line ends LF" (or CRLF) makes them one kind.'])
    wr(t, "command:Make the line ends LF;key:cmd+s", mixed)
    with open(mixed, "rb") as f:
        t.check("made LF and saved", f.read(), b"one\ntwo\nthree\nfour\n")
    wr(t, "command:Make the line ends CRLF;key:cmd+s", mixed)
    with open(mixed, "rb") as f:
        t.check("and CRLF", f.read(), b"one\r\ntwo\r\nthree\r\nfour\r\n")


def test_soft_wrap(t):
    # Soft wrap: a Markdown file wraps (each break after a space), a C file
    # not until Option+Z; gj and gk go by rows along the row, j by lines; a
    # click on a wrapped row lands in its line; typing on keeps the map.
    setup(t)
    md = t.write("wrap.md", "# Title\n\n%s\n\nShort.\n" % LONG)
    c = t.write("wrap.c", "int x; // %s\nint y;\n" % LONG)
    got = wr(t, "wrapdump", md)[-1]
    if got.startswith("width ") and rows_of(got) > 5:
        got = "wraps"
    t.check("a Markdown file wraps by default", got, "wraps")
    breaks = [w[2:] for w in wr(t, "wrapdump", md)[-1].split(" ") if w.startswith("3@") and w != "3@0"]
    ok = "wrapped"
    for b in breaks:
        ch = LONG[int(b) - 1 : int(b)]
        if ch != " ":
            ok = "broke at %s: [%s]" % (b, ch)
    if not breaks:
        ok = "no breaks"
    t.check("each break after a space", ok, "wrapped")
    t.check("a C file does not", wr(t, "wrapdump", c)[-1], "off")
    t.check("Option+Z: it does, then not", "".join(re.sub(r"^width .*", "on", l) + " " for l in wr(t, "key:alt+z;wrapdump;key:alt+z;wrapdump", c)[-2:]), "on off ")
    out = t.once("frame;settingsopen;command:Soft wrap (on or off);wrapdump", c, size="900x500", env={"BLIT_INIT": t.path("vim.lua")})
    t.check("a tab that does not wrap (the settings screen): said, and off", "".join(l + " " for l in out[-2:]), "blit: This tab does not wrap off ")
    got = [ln_col(l) for l in wr(t, "vim:3G;vim:5l;frame;statusdump;vim:gj;frame;statusdump;vim:gk;frame;statusdump;vim:j;frame;statusdump", md)[-4:]]
    first, second, back, next_ = (got + ["", "", "", ""])[:4]
    got = " ".join(got) + " "
    if second.startswith("3:") and int(second[2:]) > 10 and back == first and next_ == "4:1":
        got = "rows"
    t.check("gj and gk by rows along the row (the line the same); j by lines", got, "rows")
    row2 = int(re.sub(r".*Col ([0-9]*).*", r"\1", wr(t, "vim:3G;vim:gj;frame;statusdump", md)[-1]))
    got = ln_col(wr(t, "click:@3,5;frame;statusdump", md)[-1])  # (the second row of line 3)
    if got.startswith("3:") and int(got[2:]) >= row2 - 2:
        got = "row"
    t.check("a click on a wrapped row lands in its line, along that row", got, "row")
    a, b = [rows_of(l) for l in wr(t, "wrapdump;vim:3G;vim:A and some more words to make it longer still<Esc>;wrapdump", md)[-2:]]
    t.check("typed on: more rows", "more" if b > a else "%d %d" % (a, b), "more")
    # Six splits of one file (each a wrap that hears its edits, with the
    # file's colours): the one typed in last keeps its map, as one split does.
    os.makedirs(t.path("six"), exist_ok=True)
    shutil.copy(md, t.path("six/wrap.md"))
    more = "vim:3G;vim:A and some more words to make it longer still<Esc>;frame;wrapdump"
    one = rows_of(wr(t, more, t.path("six/wrap.md"))[-1])
    split = "key:cmd+shift+\\;text:wrap.md;findwait;key:Return"
    out = t.once("workdir:%s;frame;%s;frame;%s" % (t.path("six"), ";".join([split] * 5), more), t.path("six/wrap.md"), size="900x1200", env={"BLIT_INIT": t.path("vim.lua")})
    t.check("six splits of a file: each one's wrap hears the edits", rows_of(out[-1] if out else ""), one)
    fold = t.write("fold.c", "int f() {\n    // %s\n    return 1;\n}\nint g;\n" % LONG)
    if wr(t, "command:Fold every block;folddump", fold)[-1].startswith("folds none"):
        print("soft wrap with folds skipped: nothing folds here (no grammar for C)")
    else:
        out = wr(t, "key:alt+z;command:Fold every block;frame;wrapdump;vim:gg;vim:j;frame;statusdump", fold)[-2:]
        got = "".join(re.sub(r".*\| Ln ([0-9]*),.*", r"Ln \1", re.sub(r"^width [0-9]*, ([0-9]*) rows: (.*)", r"\1 rows: \2", l)) + " " for l in out)
        t.check("folded lines take no rows (wrapped or not); j passes over them", got, "4 rows: 1@0 4@0 5@0 6@0 Ln 4 ")
        # Folded again with nothing new to fold (the folds listen afresh), then
        # a line opened above the fold before the next frame: the wrap measures
        # it by the folds as that edit moved them, the header still on show.
        got = re.sub(r"^width [0-9]*, ", "", wr(t, "key:alt+z;command:Fold every block;frame;command:Fold every block;vim:ggO<Esc>;frame;wrapdump", fold)[-1])
        t.check("an edit straight after folding again: the folds have moved first", got, "5 rows: 1@0 2@0 5@0 6@0 7@0")
    t.write("wrapall.lua", BASE + "\nblit.opt.editor.modal = true\nblit.opt.editor.soft_wrap = true\n")
    t.check("editor.soft_wrap = true: every file", re.sub(r"^width .*", "on", wr(t, "wrapdump", c, "wrapall")[-1]), "on")


def test_format_with_a_program(t):
    setup(t)
    t.write("f.py", "x = 1\ny = 2\n")
    prog = 'import sys; sys.stdout.write(sys.stdin.read().replace("y", "why"))'
    t.write("fmt.lua", BASE + "\nblit.opt.editor.modal = false\nblit.opt.format.programs.python = { \"python3\", \"-c\", %s }\n" % lua_str(prog))
    got = run(t, "key:Down;key:End;frame;command:Format the file, or the selected lines;settle;frame", t.path("f.py"), init="fmt")  # (formatted off the main thread)
    t.check("Format the file: the language's program, only what changed replaced", got.split(" @ ")[0], "x = 1 / why = 2 / ")
    bad = 'import sys; sys.stderr.write("bad indent\\n"); sys.exit(1)'
    t.write("bad.lua", BASE + "\nblit.opt.editor.modal = false\nblit.opt.format.programs.python = { \"python3\", \"-c\", %s }\n" % lua_str(bad))
    out = " ;; ".join(t.once("frame;command:Format the file, or the selected lines;frame;messagewait:python3 could not format it: bad indent;lsptext", t.path("f.py"), env={"BLIT_INIT": t.path("bad.lua")}))
    t.check("a program that fails: why, in its words, the text as it was", ("messagewait:" not in out) and ("x = 1 / y = 2" in out), True)


def lua_str(s):
    return "[[" + s + "]]"


def test_editorconfig(t):
    # .editorconfig: the nearest file's sections that match a file (its name
    # at any depth, or a path from the file's folder), up to one with
    # root = true; its indentation and tabs taken when it is shown (over the
    # setting and the guess), its trimming and last newline as it is saved.
    setup(t)
    t.write("ec/.editorconfig", "root = true\n\n[*]\nindent_style = space\nindent_size = 2\ntrim_trailing_whitespace = true\ninsert_final_newline = true\n\n[{Makefile,*.mk}]\nindent_style = tab\n\n[lib/**.c]\nindent_size = 8\n")
    t.write("ec/sub/.editorconfig", "\ufeff[*.py]\nindent_size = 4\n")  # (a byte order mark before its first section)
    t.write("ec/a.txt", "one   \n\tindented with a tab\ntwo\t")
    t.write("ec/Makefile", "all:\n\techo\n")
    t.write("ec/lib/x/d.c", "int d;\n")
    t.write("ec/sub/p.py", "x = 1\n")
    t.write("outside/.editorconfig", "[*]\nindent_size = 7\n")

    def dump(path, script="frame"):
        out = [l for l in t.once(script + ";ecdump;statusdump", t.path(path), size="1200x700") if not l.startswith("blit:")]
        return " ;; ".join(out[-2:])

    got = dump("ec/a.txt")
    t.check("every file: spaces, two of them, trimmed and ended; each property where it was said", got.split(" ;; ")[0],
            "spaces 2 tab 2 eol - trim 1 final 1 | indent_style@.editorconfig:4 indent_size@.editorconfig:5 trim_trailing_whitespace@.editorconfig:6 insert_final_newline@.editorconfig:7")
    t.check("its indentation in the status bar, over the guess from its tab", "Spaces: 2" in got, True)
    t.check("a section of names ({a,b}): tabs", dump("ec/Makefile").split(" ;; ")[0].startswith("tabs 2 "), True)
    t.check("a section with a path (lib/**.c): from the file's folder, any depth", dump("ec/lib/x/d.c").split(" ;; ")[0].startswith("spaces 8 tab 8 "), True)
    t.check("a nearer file's over the root's", dump("ec/sub/p.py").split(" ;; ")[0].startswith("spaces 4 tab 4 "), True)
    # The line down the text: after the longest line it says, over editor.ruler; "off": none.
    t.write("wide/.editorconfig", "root = true\n[*.c]\nmax_line_length = 100\n[*.md]\nmax_line_length = off\n")
    t.write("cc.lua", BASE + "\nblit.opt.editor.ruler = 80\n")
    for file in ("a.c", "a.md", "a.py"):
        t.write("wide/" + file, "x\n")
    ruler = lambda file: " ".join(re.findall(r"ruler \d+", " ".join(t.once("frame;ecdump", t.path("wide/" + file), size="1200x700", env={"BLIT_INIT": t.path("cc.lua")})))) or "none"
    t.check("max_line_length: the ruler, over the setting; off; not said", [ruler("a.c"), ruler("a.md"), ruler("a.py")], ["ruler 100", "none", "ruler 80"])
    # A width with no indent_style: how wide only. What the text has, or its
    # language wants, still says whether of tabs.
    t.write("w/.editorconfig", "root = true\n[*]\nindent_size = 3\n")
    t.write("w/Makefile", "all:\n")
    t.write("w/tabs.txt", "a\n\tb\n")
    t.write("w/none.txt", "a\n")
    t.write("w/two.txt", "a\n  b\n    c\n")
    for name, want in (("Makefile", "Tabs"), ("tabs.txt", "Tabs"), ("none.txt", "Spaces: 3"), ("two.txt", "Spaces: 3")):
        got = dump("w/" + name)
        t.check("indent_size alone, %s" % name, want in got or got, True)
    # A file that gets its name as it is saved has them from then on; one saved under another name, that name's.
    name = lambda path: [l for l in t.once("frame;key:cmd+n;frame;text:ix   ;key:Escape;text::;text:w %s;key:Return;settle;frame;ecdump;statusdump" % t.path(path), size="1200x700", env={"BLIT_INIT": t.path("vim.lua")}) if not l.startswith("blit:")][-2:]
    got = name("ec/fresh.txt")
    t.check("a new file, once it is saved under a name", (got[0].startswith("spaces 2 tab 2 "), "Spaces: 2" in got[1] or got[1]), (True, True))
    with open(t.path("ec/fresh.txt")) as f:
        t.check("trimmed and ended as they say", f.read(), "x\n")
    t.write("ec/other.c", "int o;\n")
    out = [l for l in t.once("frame;ecdump;text::;text:saveas %s;key:Return;settle;frame;ecdump;statusdump" % t.path("ec/lib/x/o.c"), t.path("ec/other.c"), size="1200x700", env={"BLIT_INIT": t.path("vim.lua")}) if not l.startswith("blit:")][-3:]
    t.check("saved under another name: that name's", (out[0].startswith("spaces 2 tab 2 "), out[1].startswith("spaces 8 tab 8 "), "Spaces: 8" in out[2] or out), (True, True, True))
    t.check("above the root: not read", dump("ec/a.txt").find("@.editorconfig:") >= 0 and "7" not in dump("ec/a.txt").split(" | ")[0], True)
    t.once("frame;key:Home;text:!;key:%s;frame" % ("cmd+S" if t.mac else "ctrl+S"), t.path("ec/a.txt"), size="1200x700")
    with open(t.path("ec/a.txt")) as f:
        t.check("saved: trailing white space off the line changed (not the others), a newline at its end", repr(f.read()), repr("!one\n\tindented with a tab\ntwo\t\n"))


def test_trimmed_on_save(t):
    """Trailing white space trimmed from the lines changed only, as
    .editorconfig or blit's own setting says; the whole file with
    trim_whole_file."""
    setup(t)

    def saved(name, script, init=None, ec=True):
        d = t.path(name)
        os.makedirs(d, exist_ok=True)
        if ec:
            with open(os.path.join(d, ".editorconfig"), "w") as f:
                f.write("root = true\n[*]\ntrim_trailing_whitespace = true\n")
        p = os.path.join(d, "w.txt")
        with open(p, "w") as f:
            f.write("a  \nb  \nc  \n")
        env = None
        if init:
            t.write(name + ".lua", BASE + "\nblit.opt.editor.modal = false\n" + init + "\n")
            env = {"BLIT_INIT": t.path(name + ".lua")}
        t.once("frame;" + script + ";save;frame", p, size="1000x600", env=env)
        with open(p) as f:
            return f.read().replace(" ", "_").replace("\n", "/")

    t.check(".editorconfig: only the line changed", saved("ec1", "key:Down;key:End;text:x  "), "a__/b__x/c__/")
    t.check("trim_whole_file: every line", saved("ec2", "key:Down;key:End;text:x  ", "blit.opt.editor.trim_whole_file = true"), "a/b__x/c/")
    t.check("blit's own setting, no .editorconfig", saved("ec3", "key:Down;key:End;text:x  ", "blit.opt.editor.trim_trailing = true", ec=False), "a__/b__x/c__/")
    t.check("neither: as typed", saved("ec4", "key:Down;key:End;text:x  ", None, ec=False), "a__/b__x__/c__/")


def disk_write(path, text):
    """A Lua step writing a file as another program would (blit's own terminal, an agent)."""
    return "lua:local f = io.open('%s', 'w') f:write('%s') f:close()" % (path, text.replace("\n", "\\n"))


def test_saved_over_a_change_on_disk_unseen(t):
    # Another program writes an open file that nothing told blit of (watching
    # off, the panel closed, the file deep in folders the tree never read):
    # the save looks at the disk itself, and asks first (Esc: not written;
    # Save over it: written). With no changes here, it reads the file again
    # instead. And with watching on, the file is heard of by itself, the
    # panel closed and outside any project: read again with no focus change.
    setup(t)
    off = t.write("off.lua", BASE + "\nblit.opt.editor.modal = false\nblit.opt.panel.watch = false\n")
    os.makedirs(t.path("deep/er"), exist_ok=True)
    f = t.write("deep/er/x.txt", "alpha\nbeta\n")
    ask = "blit: x.txt changed on disk: its changes here are kept, and saving asks first (Compare with disk shows the two)"
    out = t.once("frame;" + DOCEND + ";text:MINE;%s;save;frame;finddump;key:Escape;frame" % disk_write(f, "alpha\nTHERE\n"), f, size="1000x600", env={"BLIT_INIT": off})
    with open(f) as h:
        t.check("saved with the panel closed after another program wrote it: asked, and Esc writes nothing", " ;; ".join(out[-2:]) + " | " + h.read().replace("\n", " "),
                ask + " ;; pick [] (x.txt changed on disk since it was read here) 3 : >Save over it Compare with disk Revert to disk | alpha THERE ")
    t.write("deep/er/x.txt", "alpha\nbeta\n")
    t.once("frame;" + DOCEND + ";text:MINE;%s;save;frame;key:Return;frame" % disk_write(f, "alpha\nTHERE\n"), f, size="1000x600", env={"BLIT_INIT": off})
    with open(f) as h:
        t.check("and Save over it writes it", h.read().replace("\n", " "), "alpha beta MINE ")
    t.write("deep/er/x.txt", "alpha\nbeta\n")
    out = t.once("frame;%s;save;frame;lsptext" % disk_write(f, "alpha\nTHERE\n"), f, size="1000x600", env={"BLIT_INIT": off})
    with open(f) as h:
        t.check("no changes here: read again instead of written", " ;; ".join(out[-2:]) + " | " + h.read().replace("\n", " "),
                "blit: x.txt changed on disk: read again (it had no changes here to save) ;; alpha / THERE /  | alpha THERE ")
    t.write("deep/er/x.txt", "alpha\nbeta\n")
    out = t.once("frame;" + DOCEND + ";text:MINE;save;frame;text:X;save;frame;statusdump", f, size="1000x600", env={"BLIT_INIT": off})
    with open(f) as h:
        t.check("saved twice, nothing written by another: no question", out[-1] + " | " + h.read().replace("\n", " "), "x.txt | Ln 3, Col 6 Spaces: 4 LF Plain text | alpha beta MINEX ")
    os.makedirs(t.path("outside"), exist_ok=True)
    o = t.write("outside/o.txt", "one\n")
    out = t.once("frame;lua:os.execute('printf \"two\\\\n\" > %s');watchwait;frame;lsptext" % o, o, size="1000x600", cwd=t.path("deep"))
    t.check("watched by itself (the panel closed, outside the project): read again unasked", out[-1] if out else "", "two / ")


def test_encodings_kept(t):
    """UTF-16 and Latin-1 files read as text, shown in the status bar, and
    saved as they came."""
    setup(t)
    with open(t.path("u16.txt"), "wb") as f:
        f.write("hi\n".encode("utf-16"))  # (with its BOM)
    out = not_told(t.once("frame;statusdump;key:End;text:!;save;frame;lsptext", t.path("u16.txt"), size="1000x600"))
    t.check("UTF-16: read, and said in the status bar", "#".join(out[-2:]), "u16.txt | Ln 1, Col 1 Spaces: 4 UTF-16 LE LF Plain text#hi! / ")
    with open(t.path("u16.txt"), "rb") as f:
        t.check("and saved as UTF-16 again", f.read(), "hi!\n".encode("utf-16"))
    with open(t.path("l1.txt"), "wb") as f:
        f.write(b"caf\xe9\n")
    out = not_told(t.once("frame;statusdump;key:End;text:s;save;frame;lsptext", t.path("l1.txt"), size="1000x600"))
    t.check("Latin-1: read as text", "#".join(out[-2:]), "l1.txt | Ln 1, Col 1 Spaces: 4 Latin-1 LF Plain text#caf\u00e9s / ")
    with open(t.path("l1.txt"), "rb") as f:
        t.check("and saved as Latin-1", f.read(), b"caf\xe9s\n")
    out = t.once("frame;command:Change the encoding\u2026;finddump", t.path("l1.txt"), size="1000x600")
    t.check("the encodings to save or read it as", out[-1] if out else "", "pick [] 16 : Save as UTF-8 Save as UTF-8 BOM Save as UTF-16 LE Save as UTF-16 BE >Save as Latin-1  (now) Save as Windows-1252")
    with open(t.path("w1252.txt"), "wb") as f:
        f.write(b"\x93caf\xe9\x94 \x80\n")
    out = not_told(t.once("frame;statusdump;key:End;text:\u2014;save;frame;lsptext", t.path("w1252.txt"), size="1000x600"))
    t.check("Windows-1252: its curly quotes read", "#".join(out[-2:]), "w1252.txt | Ln 1, Col 1 Spaces: 4 Windows-1252 LF Plain text#\u201ccaf\u00e9\u201d \u20ac\u2014 / ")
    with open(t.path("w1252.txt"), "rb") as f:
        t.check("and saved as Windows-1252, a dash typed too", f.read(), b"\x93caf\xe9\x94 \x80\x97\n")
    with open(t.path("plain16.txt"), "wb") as f:
        f.write("hi\n".encode("utf-16-be"))
    out = not_told(t.once("frame;statusdump;key:End;text:!;save;frame", t.path("plain16.txt"), size="1000x600"))
    t.check("UTF-16 without a byte order mark: said so", out[-1] if out else "", "plain16.txt | Ln 1, Col 1 Spaces: 4 UTF-16 BE without BOM LF Plain text")
    with open(t.path("plain16.txt"), "rb") as f:
        t.check("and saved without one", f.read(), "hi!\n".encode("utf-16-be"))
    with open(t.path("stray.txt"), "wb") as f:
        f.write("caf\u00e9 \u00e9 ".encode() + b"\xff\n")
    out = t.once("frame;command:Change the encoding\u2026;key:Down;key:Down;key:Return;frame;save;frame", t.path("stray.txt"), size="1000x600")
    t.check("a byte UTF-16 has no place for: the save refused", any("1 character in stray.txt cannot be written in UTF-16 LE: not saved" in l for l in out) or out, True)
    with open(t.path("stray.txt"), "rb") as f:
        t.check("and the file as it was", f.read(), "caf\u00e9 \u00e9 ".encode() + b"\xff\n")


def test_line_ends_as_another_program_wrote_them(t):
    """A file read again with the other line ends: a line typed has them; a
    binary's or vendored code's are not changed."""
    setup(t)
    p = t.write("le.txt", "one\ntwo\n")
    b = t.blit(p, size="1000x600")
    b("frame;key:cmd+B;panel;lua:os.execute(\"printf 'one\\\\r\\\\ntwo\\\\r\\\\n' > '%s'\");watchwait;frame;key:cmd+B;frame" % p)
    t.check("the status bar says so", "CRLF" in b.last("statusdump"), True)
    b("key:Home;text:zero;key:Return;save;frame")
    b.close()
    with open(p, "rb") as f:
        t.check("Enter: a line that ends as the others", f.read(), b"zero\r\none\r\ntwo\r\n")
    v = t.write("third_party/lib/v.txt", "one\ntwo\n")
    out = t.once("workdir:%s;open:%s;frame;command:Make the line ends CRLF;save;frame" % (t.dir, v), size="1000x600")
    with open(v, "rb") as f:
        t.check("vendored code: refused, and said", (f.read(), any("endored" in l for l in out if l.startswith("blit: "))), (b"one\ntwo\n", True))


def test_a_new_files_colours(t):
    """A file named on the command line that is not there yet: its language
    from its name, coloured as it is typed."""
    setup(t)
    # (GCC's machine descriptions: a grammar blit has with nothing installed.)
    t.write("gcc/gcc/config/riscv/riscv.md", "")
    out = not_told(t.once("frame;text:(define_insn \"x\");frame;settle;tokensdump", t.path("gcc/gcc/config/riscv/new.md"), size="1000x600"))
    t.check("coloured", (out[-1] if out else "").split(" ")[0], "gccmd")


def test_quit_with_tabs_that_have_no_file(t):
    """Quitting saves the pinned files' list and a folder edited as text, and
    goes on; a new file's box put away stops it, for good."""
    setup(t)
    f = t.write("q.txt", "q\n")
    env = {"BLIT_TRASH_DIR": t.path("qbin")}
    b = t.blit(f, size="1000x600", env=env)
    b("frame;key:alt+0;command:Edit the pinned files;frame;key:Return;key:Up;text:/tmp/not-there.txt;answer:save")
    t.check("the pinned files: named, saved, and quitting goes on", b("quit;asked;alive;pinsdump")[-3:],
            ["Save the changes to Pinned files before quitting?", "quitting", "pins: 1=not-there.txt 2=q.txt"])
    b.close()
    b = t.blit(f, size="1000x600", env=env)
    b("frame;key:alt+0;command:Edit the pinned files;frame;key:Return;key:Up;text:/tmp/not-there.txt;key:cmd+T;frame;text:new;answer:save;quit;frame")
    t.check("a new file: its name asked for", (b.last("alive"), "Save" in b.last("finddump") or "save" in b.last("finddump")), ("running", True))
    b("key:Escape;frame;open:%s;frame;text:Z;save;frame" % f)
    t.check("put away: a later save does not quit", b.last("alive"), "running")
    b.close()


def test_hex_view(t):
    """A file's bytes as hex rows: typed over and saved; an offset gone to;
    a struct laid over them."""
    setup(t)
    with open(t.path("b.bin"), "wb") as f:
        f.write(b"\x7fELF" + bytes(14) + b"AB")
    out = not_told(t.once("frame;command:Open the file as hex;frame;dump;lsptext", t.path("b.bin"), size="1000x600"))
    t.check("the hex view, in a tab of its own", "#".join(out[-2:]), ">[b.bin Hex: b.bin*]#00000000  7f 45 4c 46 00 00 00 00  00 00 00 00 00 00 00 00  |.ELF............| / 00000010  00 00 41 42" + " " * 39 + "|..AB|")
    t.once("frame;command:Open the file as hex;frame;vim:11|rf;save;frame", t.path("b.bin"), size="1000x600", env={"BLIT_INIT": t.path("vim.lua")})
    with open(t.path("b.bin"), "rb") as f:
        t.check("a digit typed over, saved as bytes", f.read()[:2], b"\xffE")
    t.write("hdr.h", "struct hdr {\n    uint32_t magic;\n    uint16_t a;\n};\n")
    out = not_told(t.once("frame;command:Open the file as hex;frame;command:Lay a C struct over the bytes\u2026;text:hdr big;key:Return;cppwait;frame;command:Go to the split on the right;lsptext", t.path("b.bin"), size="1000x600"))
    t.check("a struct over the bytes (found in the project), in a tab beside", out[-1] if out else "", "struct hdr at 0x0 (8 bytes, big-endian) / +0x0000  uint32_t  magic      0xff454c46 (4282731590) / +0x0004  uint16_t  a          0x0000 (0) / +0x0006  2 bytes   (padding)  00 00")
    # A 32-bit ELF's own sizes: a pointer and a long of 4 bytes there, of 8 in a file that says nothing.
    t.write("node.h", "struct node {\n    uint8_t tag;\n    char *next;\n    long n;\n    size_t used;\n};\n")
    with open(t.path("fw.elf"), "wb") as f:
        f.write(b"\x7fELF\x01\x01\x01" + bytes(9) + b"\x02\x00\x28\x00" + bytes(4))  # (cut short: not one for the binary inspector)
    lay = "frame;command:Open the file as hex;frame;command:Lay a C struct over the bytes\u2026;text:%s;key:Return;cppwait;frame;command:Go to the split on the right;lsptext"
    for name, file, struct, want in (("a 32-bit ELF's sizes", "fw.elf", "node", ("16 bytes, 32-bit", ["0", "4", "8", "c"])), ("64-bit ones for any other file", "b.bin", "node", ("32 bytes", ["0", "8", "10", "18"])),
                                     ("32 after its name: a 32-bit machine's", "b.bin", "node 32", ("16 bytes, 32-bit", ["0", "4", "8", "c"]))):
        out = not_told(t.once(lay % struct, t.path(file), size="1000x600"))
        got = out[-1] if out else ""
        t.check(name, (got[got.find("(") + 1:got.find(")")], ["%x" % int(l.split()[0], 16) for l in got.split(" / ")[1:] if "(padding)" not in l]), want)
    # And drawn over the bytes: each field's digits and characters in its
    # ink, every other one on a tint, its value after the row it starts on;
    # following a digit typed over. (A field across two rows: on both.)
    t.write("rec.h", "struct rec {\n    uint8_t tag;\n    uint16_t n;\n    uint8_t pad[12];\n    uint32_t tail;\n} __attribute__((packed));\n")
    out = not_told(t.once("frame;command:Open the file as hex;frame;command:Lay a C struct over the bytes\u2026;text:rec;key:Return;cppwait;frame;hexoverlay;vim:11|r0;hexoverlay;command:Take the struct off the bytes;hexoverlay", t.path("b.bin"), size="1400x600", env={"BLIT_INIT": t.path("vim.lua")}))
    t.check("the fields over the bytes, beside the rows, as typed over, and taken off", " / ".join(out[-3:]),
            "1: 1@10-12* 2@13-18 1@19-55* 2@56-58 1@61-62* 2@62-64 1@64-76* 2@76-77 :: tag=0xff  n=0x4c45  pad={0x46, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, \u2026}  tail=0x41000000 | 2: 2@10-18 2@61-64 / "
            "1: 1@10-12* 2@13-18 1@19-55* 2@56-58 1@61-62* 2@62-64 1@64-76* 2@76-77 :: tag=0x0f  n=0x4c45  pad={0x46, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, \u2026}  tail=0x41000000 | 2: 2@10-18 2@61-64 / no struct laid over it")
    # Laid far down a file, from the text column's character; a double with
    # all it has; following a byte put in above it.
    with open(t.path("far.bin"), "wb") as f:
        f.write(bytes(16 * 200 + 4) + pack("<df", 3.141592653589793, 0.1) + bytes(20))
    t.write("far.h", "struct far {\n    double pi;\n    float tenth;\n};\n")
    out = not_told(t.once("frame;command:Open the file as hex;frame;vim:201G66|;command:Lay a C struct over the bytes\u2026;text:far packed;key:Return;cppwait;frame;hexoverlay;vim:100G11|i00 <Esc>;hexoverlay", t.path("far.bin"), size="1400x600", env={"BLIT_INIT": t.path("vim.lua")}))
    fields = "201: 1@22-46* 2@47-58 1@65-73* 2@73-77 :: pi=3.141592653589793  tenth=0.1"
    t.check("a struct from the text column's character, its numbers whole", out[-2] if len(out) > 1 else out, fields)
    # (at the same offset still, so at the byte before: 00 18 2d 44 54 fb 21 09, 40 cd cc cc)
    t.check("and as a byte is put in above it", out[-1] if out else "", "201: 1@19-43* 2@44-55 1@64-72* 2@72-76 :: pi=1.1153364239638998e-264  tenth=-107375104")


def test_hex_bytes_as_values(t):
    """The bytes at the hex view's cursor as numbers and a time, in the hover;
    ~ reads them in the other order; a struct over a part that is selected."""
    setup(t)
    with open(t.path("v.bin"), "wb") as f:
        f.write(b"\x65\x53\xf1\x00\x00\x00\x80\x3f" + bytes(range(24)))
    hexed = "frame;command:Open the file as hex;frame;"
    swap = "key:shift+`;frame;"
    vim = {"BLIT_INIT": t.path("vim.lua")}
    out = not_told(t.once(hexed + "vim:11|;text:K;frame;hoverdump:text;" + swap + "hoverdump:text;toastdump;key:Escape;vim:23|;text:K;frame;hoverdump:text", t.path("v.bin"), size="1200x700", env=vim))
    little, big, toast, real = [l.split(" / ") for l in out[-4:]]
    t.check("K on a byte: what begins there, in both orders", [" ".join(l.split()) for l in little if l.startswith(("at", "byte", "16-bit", "u32", "time"))],
            ["at 0x0, read little-endian (~ swaps the order)", "byte 0x65 101 'e'", "16-bit 0x5365 0x6553", "u32 %d %d" % (0x00f15365, 0x6553f100), "time 2023-11-14 22:13:20 UTC (u32, big-endian)"])
    t.check("~: the other order, first", [" ".join(l.split()) for l in big if l.startswith(("at", "16-bit", "time"))], ["at 0x0, read big-endian (~ swaps the order)", "16-bit 0x6553 0x5365", "time 2023-11-14 22:13:20 UTC (u32, big-endian)"])
    t.check("and said", "Read big-endian" in toast[0], True)
    t.check("a float, still in that order", [" ".join(l.split()) for l in real if l.startswith(("at", "f32"))], ["at 0x4, read big-endian (~ swaps the order)", "f32 4.6006e-41 subnormal 1"])
    out = not_told(t.once(hexed + "mouse:@0,11;wait:900;frame;hoverdump:text;mouse:@0,3;wait:900;frame;hoverdump:text;key:cmd+I;frame;hoverdump:text;key:Escape;command:Swap the byte order the bytes are read in;frame;hoverdump:text;lsptext", t.path("v.bin"), size="1200x700"))
    t.check("the mouse on a byte, on its row's offset, and Cmd+I", (out[-5].startswith("at 0x0, read little"), out[-4], out[-3].startswith("at 0x0, read little")), (True, "no hover", True))
    t.check("the command; the bytes as they were", (out[-2].startswith("at 0x0, read big"), out[-1].startswith("00000000  65 53 f1 00 ")), (True, True))
    out = not_told(t.once(hexed + "key:shift+`;text:~;frame;lsptext", t.path("v.bin"), size="1200x700"))
    t.check("typed without Vim's keys: no text of the rows", "~" in out[-1].split("|")[0], False)
    t.write("part.h", "struct part {\n    u16 a;\n    u8 b;\n    u32 c;\n} __attribute__((packed));\n")
    # Four bytes of the rows selected (53 f1 00 00): a struct there, reading no more than them.
    lay = hexed + "vim:14|v24|;command:Decode the selected bytes as a C struct\u2026;text:part;key:Return;cppwait;frame;hexoverlay;tabsdump;command:Go to the split on the right;lsptext;" + swap + "lsptext;command:Go to the split on the left;hexoverlay"
    out = not_told(t.once(lay, t.path("v.bin"), size="1400x700", env=vim))
    t.check("a struct over a hex view's selection: marked there, and listed beside", (out[-5], out[-3]),
            ("1: 1@13-18* 2@19-21 1@22-24* 1@62-64* 2@64-65 1@65-66* :: a=0xf153  b=0x00  c=(past the end)", "struct part at 0x1 (7 bytes, packed) / +0x0000  u16   a     0xf153 (61779) / +0x0002  u8    b     0x00 (0) / +0x0003  u32   c     (past the end)"))
    t.check("~ in the list: there and over the bytes", (out[-2], out[-1].split(" :: ")[1]), ("struct part at 0x1 (7 bytes, packed, big-endian) / +0x0000  u16   a     0x53f1 (21489) / +0x0002  u8    b     0x00 (0) / +0x0003  u32   c     (past the end)", "a=0x53f1  b=0x00  c=(past the end)"))


def test_hex_find_bytes(t):
    """Bytes looked for in a hex view: across its rows, any byte, a text; n and N go on; the text's own / is still there."""
    setup(t)
    with open(t.path("f.bin"), "wb") as f:
        f.write(bytes(14) + b"\xde\xad\xbe\xef" + bytes(10) + b"RIFF" + bytes(6) + b"\xde\xad\x00\xef" + bytes(2))
    find = "command:Find bytes in the hex view\u2026;key:ctrl+U;text:%s;key:Return;cppwait;frame;"
    env = {"BLIT_INIT": t.path("vim.lua")}
    out = not_told(t.once("frame;command:Open the file as hex;frame;" + find % "de ad be ef" + "hexoverlay;toastdump", t.path("f.bin"), size="1000x600", env=env))
    t.check("across two rows: found, both parts lit", ([l for l in out if l.startswith("lit ")], "Found at 0xe" in out[-1]), (["lit 1:53-58/75-77 2:10-15/61-63 :: "], True))
    out = not_told(t.once("frame;command:Open the file as hex;frame;" + find % "dead??ef" + "statusdump;key:n;frame;statusdump;key:n;frame;statusdump;toastdump;key:shift+n;frame;statusdump;" + find % "'RIFF'" + "statusdump", t.path("f.bin"), size="1000x600", env=env))
    at = [re.search(r"Ln (\d+), Col (\d+)", l).group(1, 2) for l in out if "Ln " in l]
    t.check("any byte; n, on from the start, N; a text", at, [("1", "54"), ("3", "29"), ("1", "54"), ("3", "29"), ("2", "48")])
    t.check("said where it went on from", any("searched on from the start" in l for l in out), True)
    out = t.once("frame;command:Open the file as hex;frame;" + find % "7f 4" + "finddump;" + find % "01 02 03" + "toastdump", t.path("f.bin"), size="1000x600", env=env)
    t.check("half a byte, and bytes not there: said", (any('a byte is two hex digits' in l for l in out), any("Not found: 01 02 03" in l for l in out)), (True, True))
    out = not_told(t.once("frame;command:Open the file as hex;frame;" + find % "'RIFF'" + "vim:/ad<CR>;frame;statusdump;key:n;text:n;frame;statusdump", t.path("f.bin"), size="1000x600", env=env))
    at = [re.search(r"Ln (\d+)", l).group(1) for l in out if "Ln " in l]
    t.check("then / : n is the text's again", at, ["3", "1"])


def test_hex_struct_on_another_machine(t):
    """A struct laid over a file there: its declaration looked for there, the
    keys at once however long that takes."""
    setup(t)
    T = t.path("fake")
    os.makedirs(T + "/p/src/deep", exist_ok=True)
    with open(T + "/p/b.bin", "wb") as f:
        f.write(b"\x7fELF\x02\x00")
    t.write("fake/p/src/deep/hdr.h", "struct hdr {\n    uint32_t magic;\n    uint16_t ver;\n};\n")
    t.write("fake/p/src/other.h", "struct hdr;\nvoid use(struct hdr* h);\n")
    env = {"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": T, "BLIT_FAKE_SLOW": "0.3"}
    there = "ssh://box" + T + "/p"
    lay = "workdir:%s;remotewait;frame;command:Open the file as hex;cppwait;remotewait;frame;command:Lay a C struct over the bytes\u2026;text:%%s;clock;key:Return;frame;within:200;cppwait;frame;" % there
    out = not_told(t.once(lay % "hdr" + "command:Go to the split on the right;lsptext", there + "/b.bin", size="1000x600", env=env))
    t.check("the struct found there, without waiting for it", out[-2:],
            ["within 200 ms", "struct hdr at 0x0 (8 bytes) / +0x0000  uint32_t  magic      0x464c457f (1179403647) / +0x0004  uint16_t  ver        0x0002 (2) / +0x0006  2 bytes   (padding)  (past the end)"])


def test_hex_view_of_a_large_file(t):
    """A large file, or another machine's: its tab at once, read only, and
    its rows when they come, the cursor at the byte asked for."""
    setup(t)
    big = t.path("big.bin")
    with open(big, "wb") as f:
        f.write(bytes(range(256)) * 8192)  # (2 MB)
    b = t.blit(big, size="1000x600", env={"BLIT_INIT": t.path("vim.lua")})
    try:
        t.check("being read: said, and nothing to save", b("command:Open the file as hex;dump;lsptext;save")[-2:], [">[big.bin Hex: big.bin*]", "Reading big.bin\u2026"])
        b("cppwait;frame")
        t.check("its rows", b.last("lsptext").startswith("00000000  00 01 02 03 04 05 06 07  08 "), True)
        t.check("the file is as it was", os.path.getsize(big), 2 << 20)
        b("command:Close the tab;frame;command:Open the file as hex;open:%s;command:Open the file as hex;cppwait;frame" % big)
        t.check("asked for twice: one tab", b.last("dump"), ">[big.bin Hex: big.bin*]")
        b("vim:11|rf;save;frame")
        with open(big, "rb") as f:
            t.check("a digit typed over, saved", f.read()[:2], b"\xf0\x01")
    finally:
        b.close()
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("home")})
    with open(t.path("there.bin"), "wb") as f:
        f.write(b"\x01\x02\x03")
    out = not_told(t.once("remotewait;frame;settle;command:Open the file as hex;cppwait;frame;lsptext", "ssh://box" + t.path("there.bin"), size="1000x600"))
    t.check("on another machine", out[-1][:18], "00000000  01 02 03")
def test_written_in_place(t):
    # Another program writes over an open file where it is (cp, > file),
    # not by putting a new file in its place: the tab's text, its line
    # numbers and its wrapped rows are then what opening the file anew shows,
    # whatever the size of what was written, and one undo takes it back.
    setup(t)
    env = {"BLIT_INIT": t.write("wrapall.lua", BASE + "\nblit.opt.editor.modal = false\nblit.opt.editor.soft_wrap = true\n")}
    was = "%s\nshort\n%s\nlast\n" % (LONG, LONG[:40])
    shows = ";frame;wrapdump;lsptext;" + DOCEND + ";frame;statusdump"
    for what, now in (("of the same size, its lines elsewhere", "short\n%s\n%s\nlast\n" % (LONG[:40], LONG)),
                      ("longer", "one\n%s\nmore\n%s\n%s\nlast\n" % (LONG, LONG, LONG)),
                      ("shorter", "%s\nlast\n" % LONG[:60])):
        f = t.write("inplace.txt", was)
        there = os.stat(f).st_ino
        b = t.blit(f, size="700x500", env=env)
        before = b("frame;wrapdump;lsptext")[-2:]
        got = b("%s;reload%s" % (disk_write(f, now), shows))[-3:]
        back = b("key:cmd+Z;frame;wrapdump;lsptext")[-2:]
        b.close()
        t.check("written over where it is, %s: as opened anew" % what, (os.stat(f).st_ino == there, got), (True, t.once("frame" + shows, f, size="700x500", env=env)[-3:]))
        t.check("and undone: as it was", back, before)
    # One too large to be read as it is opened (Editor::kOwnMost) shows the
    # file's own pages until its first edit: reverted before one and after,
    # its lines are where the file has them.
    for what, edit in (("not edited", ""), ("edited since", "text:X;")):
        f = t.write("large.txt", ("a" * 99 + "\n") * 180000)
        b = t.blit(f, size="700x500", env=env)
        b("frame")
        with open(f, "r+") as h:
            h.write(("b" * 49 + "\n") * 360000)
        got = b.last(edit + "command:Revert to disk;settle;frame;" + DOCEND + ";frame;statusdump")
        b.close()
        t.check("a large file written over where it is, %s: reverted" % what, ln_col(got), "360001:1")


def test_revert_to_disk(t):
    # "Revert to disk": what is on disk in place of the changes here, one
    # step to undo; there too when a save asks whether to write over it.
    setup(t)
    f = t.write("r.txt", "alpha\nbeta\ngamma\n")
    env = {"BLIT_INIT": t.write("plain.lua", BASE + "\nblit.opt.editor.modal = false\n")}
    go = "frame;" + DOCEND + ";text:MINE;frame;"
    text = lambda script, path=f: t.once(script + ";frame;lsptext;statusdump", path, size="1000x600", env=env)[-3:]
    t.check("reverted, and not changed any more", text(go + "command:Revert to disk"),
            ["blit: r.txt is as it is on disk (undo brings back what it had here)", "alpha / beta / gamma / ", "r.txt | Ln 4, Col 1 Spaces: 4 LF Plain text"])
    t.check("undone: the changes are back, unsaved", text(go + "command:Revert to disk;key:cmd+Z")[-2:], ["alpha / beta / gamma / MINE", "r.txt \u25cf | Ln 4, Col 5 Spaces: 4 LF Plain text"])
    out = text(go + "%s;save;frame;key:Down;key:Down;key:Return;frame" % disk_write(f, "alpha\nTHERE\n"))
    t.check("from the question of a save: what another program wrote", out[-2:-1], ["alpha / THERE / "])
    t.check("and that can be saved again unasked", text(go + "%s;save;frame;key:Down;key:Down;key:Return;frame;text:X;save;frame;finddump" % disk_write(f, "alpha\nTHAT\n"))[0], "closed")
    with open(t.path("u16.txt"), "wb") as h:
        h.write("\ufeffone\ntwo\n".encode("utf-16-le"))
    t.check("a UTF-16 file: undone too", text(go + "command:Revert to disk;lsptext;key:cmd+Z", t.path("u16.txt"))[0:2], ["one / two / ", "one / two / MINE"])
    out = text(go + "lua:os.remove('%s');command:Revert to disk;frame" % f)
    t.check("one that is gone: said, the text kept", (out[0].replace(t.dir, "~"), out[1]), ("blit: No file ~/r.txt", "alpha / THAT / X / MINE"))
    t.check("a tab with no file", t.once("frame;key:cmd+N;command:Revert to disk", size="1000x600", env=env)[-1:], ["blit: The tab in front is not a saved file: nothing on disk to go back to"])


def test_hex_view_changed_on_disk(t):
    """Its file written by another program: saving the hex view asks before
    it writes over it, as saving text does; and quitting saves it by its
    own name."""
    setup(t)
    path = t.path("h.bin")

    def put(b):
        with open(path, "wb") as f:
            f.write(b)

    def get():
        with open(path, "rb") as f:
            return f.read()

    put(b"\x01\x02\x03")
    b = t.blit(path, size="1000x600", env={"BLIT_INIT": t.path("vim.lua")})
    b("frame;command:Open the file as hex;frame;vim:12|rf;frame")
    put(b"\x01\x02\x03\x04")
    os.utime(path, (1, 1))
    out = b("save;frame;finddump")
    t.check("asked, nothing written", ([l for l in out if l.startswith("pick")], get()),
            (["pick [] (h.bin changed on disk since it was read here) 3 : >Save over it Compare with disk Revert to disk"], b"\x01\x02\x03\x04"))
    t.check("compared: the rows of both", "04" in b.last("key:Down;key:Return;frame;lsptext"), True)
    b("command:Close the tab;frame;save;frame;key:Return;frame")
    t.check("Save over it: written", get(), b"\x0f\x02\x03")
    put(b"\x05")
    os.utime(path, (2, 2))
    b("save;frame")
    t.check("no changes here: read again, not written", ("05 " in b.last("lsptext"), get()), (True, b"\x05"))
    out = b("vim:12|r7;frame;answer:save;quit;asked")
    t.check("quit: asked by its name, and saved", (out[-1:], get()), (["Save the changes to h.bin before quitting?"], b"\x07"))


def test_scratch_kept(t):
    """An untitled tab with text kept through a quit, without being asked,
    and back at the next start."""
    setup(t)
    env = {"BLIT_SCRATCH_DIR": t.path("scratch")}
    out = not_told(t.once("frame;command:New scratch tab;text:notes to self;quit;frame;asked", size="1000x600", env=env))
    t.check("quit: not asked about it", out[-1] if out else "", "nothing asked")
    t.check("kept", sorted(os.listdir(t.path("scratch"))) if os.path.isdir(t.path("scratch")) else [], ["scratch-001.txt"])
    out = not_told(t.once("frame;lsptext", size="1000x600", env=env))
    t.check("back at the next start", out[-1] if out else "", "notes to self")
    # Two blits at once: whichever quits last leaves the other's where they are.
    a = t.blit(env=env)
    a("frame;lsptext")
    b = t.blit(env=env)
    a("command:New scratch tab;text:of the first;frame")
    b("command:New scratch tab;text:of the second;frame")
    a("quit")
    b("quit")
    a.close()
    b.close()
    kept = sorted(open(os.path.join(t.path("scratch"), n)).read() for n in os.listdir(t.path("scratch")))
    t.check("two blits' scratch tabs: both kept", [k for k in kept if k.startswith("of the")], ["of the first", "of the second"])


def test_large_file_notice(t):
    """A file too large to highlight says so, with the command that does it
    all the same."""
    setup(t)
    t.write("big.lua", BASE + "\nblit.opt.editor.modal = false\nblit.opt.syntax.max_file_mb = 1\n")
    t.write("big.c", "int x;\n" * 200000)
    out = t.once("frame;messagewait:is not highlighted: it is 1.3 MB, over syntax.max_file_mb (1 MB)", t.path("big.c"), size="1000x600", env={"BLIT_INIT": t.path("big.lua")})
    t.check("said as it opens", any(l.startswith("messagewait:") for l in out), False)


def test_paste_prompts_and_reindent(t):
    """Prompts taken off lines pasted; ]p to the cursor line's indentation."""
    setup(t)
    t.write("r.py", ">>> x = 1\n... y = 2\nif x:\n    pass\n")
    out = t.once("frame;text:yj;text:G;text:p;lsptext", t.path("r.py"), size="1000x600", env={"BLIT_INIT": t.path("vim.lua")})
    t.check("p: Python's prompts taken off", out[-1] if out else "", ">>> x = 1 / ... y = 2 / if x: /     pass / x = 1 / y = 2 / ")
    t.write("reindent.lua", BASE + "\nblit.opt.editor.modal = false\nblit.opt.editor.paste_reindent = true\n")
    # At several carets: the prompts off, and the lines moved to each caret's indentation.
    t.write("r2.py", ">>> x = 1\n... y = 2\n... z = 3\nif x:\n    \n        \n")
    out = t.once("frame;key:shift+Down;key:shift+Down;key:shift+Down;key:cmd+c;key:Down;key:End;%s;key:cmd+v;lsptext" % BELOW, t.path("r2.py"), size="1000x600", env={"BLIT_INIT": t.path("reindent.lua")})
    t.check("at several carets", out[-1] if out else "",
            ">>> x = 1 / ... y = 2 / ... z = 3 / if x: /     x = 1 /     y = 2 /     z = 3 /  /         x = 1 /         y = 2 /         z = 3 /      / ")
    t.write("r.c", "int a;\nint b;\nvoid f() {\n    g();\n}\n")
    out = t.once("frame;text:yj;text:3j;text:]p;lsptext", t.path("r.c"), size="1000x600", env={"BLIT_INIT": t.path("vim.lua")})
    t.check("]p: in to the line's indentation", out[-1] if out else "", "int a; / int b; / void f() { /     g(); /     int a; /     int b; / } / ")


def test_language_inside_another(t):
    """Markdown's code blocks and SQL in strings coloured with their own
    grammar, where the grammars are installed."""
    setup(t)
    t.write("q.md", "# T\n\n```python\ndef f():\n    return 1\n```\n")
    tokens = t.once("frame;settle;tokensdump", t.path("q.md"), size="1000x600")
    if not tokens or not tokens[-1].startswith("markdown "):
        t.skip("the Markdown grammar is not installed")
    t.write("p.py", "x = 1\n")
    py = t.once("frame;settle;tokensdump", t.path("p.py"), size="1000x600")
    if not py or not py[-1].startswith("python "):
        t.skip("the Python grammar is not installed")
    t.check("a Python block in Markdown: Python's keywords coloured", "keyword" in tokens[-1] or "keyword.function" in tokens[-1], True)


def test_markdown_inline_text(t):
    """Markdown's inline text (emphasis, strong, code spans) coloured by its
    inline grammar, which the block grammar injects, where it is installed."""
    setup(t)
    data = os.environ.get("XDG_DATA_HOME") or os.path.join(os.path.expanduser("~"), ".local", "share")
    if not os.path.exists(os.path.join(data, "blit", "parsers", "markdown_inline.so")):
        t.skip("the Markdown inline grammar is not installed")
    t.write("i.md", "# T\n\nSome **bold** and *slanted* and `code` here.\n")
    tokens = t.once("frame;settle;tokensdump", t.path("i.md"), size="1000x600")
    if not tokens or not tokens[-1].startswith("markdown "):
        t.skip("the Markdown grammar is not installed")
    got = tokens[-1]
    t.check("strong text, emphasis and a code span coloured", all(any(n in got for n in w) for w in (("text.strong", "markup.strong"), ("text.emphasis", "markup.italic"), ("text.literal", "markup.raw"))), True)


def test_markdown_far_down_a_long_file(t):
    """Far down a file of many paragraphs, those on screen are coloured, and
    then those below it, with nothing typed or scrolled since."""
    setup(t)
    t.grammar("markdown", "markdown_inline")
    lines = ["Paragraph %d of the file.\n" % i for i in range(1500)]
    lines[600] = "Some **bold** here.\n"  # (on screen)
    lines[700] = "Some `code` here.\n"  # (below it, in what is coloured ahead)
    t.write("long.md", "\n".join(lines))
    got = t.once("frame;settle;vim:1202G;frame;settle;tokensdump", t.path("long.md"), size="1000x600", env={"BLIT_INIT": t.path("vim.lua")})[-1]
    t.check("strong text on screen, a code span below", [any(n in got for n in w) for w in (("text.strong", "markup.strong"), ("text.literal", "markup.raw"))], [True, True])


def test_markdown_front_matter(t):
    """A Markdown file's front matter coloured as YAML: only the grammar's
    own injections query says so (blit's code blocks and inline text do not)."""
    setup(t)
    data = os.environ.get("XDG_DATA_HOME") or os.path.join(os.path.expanduser("~"), ".local", "share")
    if not os.path.exists(os.path.join(data, "blit", "queries", "markdown", "injections.scm")):
        t.skip("the Markdown grammar's injections are not installed")
    if not os.path.exists(os.path.join(data, "blit", "parsers", "yaml.so")):
        t.skip("the YAML grammar is not installed")
    t.write("f.md", "---\ntitle: x\nn: 3\n---\n\n# T\n")
    tokens = t.once("frame;settle;tokensdump", t.path("f.md"), size="1000x600")
    if not tokens or not tokens[-1].startswith("markdown "):
        t.skip("the Markdown grammar is not installed")
    t.check("its keys and numbers coloured", "property" in tokens[-1] and "number" in tokens[-1], True)


def test_undo_in_a_region_only(t):
    """Undo in the selection only (here, the cursor's line): the newest edit
    there undone where it is now, an edit made later elsewhere (one that
    moved it down a line) kept; again, nothing more there; Undo takes the
    region's undo back."""
    setup(t)
    t.write("u.txt", "one\ntwo\nthree\n")
    U = "command:Undo in the selection only (later edits elsewhere kept)"
    out = t.once("frame;key:cmd+P;text::3;key:Return;key:End;text: 3;key:cmd+P;text::1;key:Return;text:zero;key:Return;key:cmd+P;text::4;key:Return;" + U + ";frame;lsptext;" + U +
                 ";frame;lsptext;key:cmd+Z;frame;lsptext", t.path("u.txt"), size="1000x600")
    out = [l for l in out if not l.startswith("blit: ") or "undo" in l.lower()]
    t.check("its edit undone, the later one kept; then none there; Undo takes it back", out[-4:], [
        "zero / one / two / three / ",
        "blit: No edit to undo on this line",
        "zero / one / two / three / ",
        "zero / one / two / three 3 / ",
    ])


def test_doc_comments(t):
    # A documentation comment from the function's signature: /** then Enter
    # above a C function (Doxygen), """ then Enter in a def (a Google-style
    # docstring), each a snippet whose stops Tab goes through; and the
    # command for the function at the cursor.
    setup(t)
    t.write("d.c", "\nint add(int a, int b) {\n    return a + b;\n}\n")
    t.check("Doxygen above a C function", carets(t, "text:/**;key:Return;text:Adds.;key:Tab;text:first", t.path("d.c")),
            "/** /  * @brief Adds. /  * /  * @param a first /  * @param b  /  * @return  /  */ / int add(int a, int b) { /     return a + b; / } /  @ *4:18")
    t.write("d.py", "def area(w, h):\n    return w * h\n")
    t.check("a docstring in a def", carets(t, "key:End;key:Return;text:\"\"\";key:Return;text:The area.", t.path("d.py")),
            'def area(w, h): /     """The area. /  /     Args: /         w: Description. /         h: Description. /  /     Returns: /         Description. /     """ /     return w * h /  @ *2:17')
    t.write("e.py", "def area(w, h):\n    return w * h\n")
    t.check("the command, in a def", carets(t, "key:Down;command:Document the function (Doxygen, docstring or help block);text:Area.", t.path("e.py")).split(" / ")[1], '    """Area.')
    this = "command:Document the function (Doxygen, docstring or help block);"
    t.write("call.cpp", "struct Box {\n    Box(int a);\n};\nvoid f() {\n    puts(\"x\");\n}\n")
    t.check("C++: on a call, none written", carets(t, "key:Down;key:Down;key:Down;key:Down;" + this, t.path("call.cpp")).split(" @ ")[0], "struct Box { /     Box(int a); / }; / void f() { /     puts(\"x\"); / } / ")
    t.check("on a constructor in its class, one", carets(t, "key:Down;" + this + "text:Makes one.", t.path("call.cpp")).split(" @ ")[0],
            "struct Box { /     /** /      * @brief Makes one. /      * /      * @param a  /      */ /     Box(int a); / }; / void f() { /     puts(\"x\"); / } / ")
    # JavaScript, TypeScript, Java and Rust.
    t.write("d.js", "\nconst add = (a, b = 1) => {\n    return a + b;\n};\n")
    t.check("JSDoc above an arrow function", carets(t, "text:/**;key:Return;text:Adds.;key:Tab;text:number", t.path("d.js")),
            "/** /  * Adds. /  * /  * @param {number} a  /  * @param {*} [b]  /  * @returns {*}  /  */ / const add = (a, b = 1) => { /     return a + b; / }; /  @ *4:18")
    t.write("d.ts", "class A {\n    @Get()\n    all(id: string): Row[] {\n    }\n}\n")
    t.check("TypeScript: the command, above the decorator", carets(t, "key:Down;key:Down;" + this + "text:All.", t.path("d.ts")),
            "class A { /     /** /      * All. /      * /      * @param id  /      * @returns  /      */ /     @Get() /     all(id: string): Row[] { /     } / } /  @ *3:12")
    t.write("D.java", "class D {\n    @Override\n    int f(int a) throws Oops {\n    }\n}\n")
    t.check("Javadoc", carets(t, "key:Down;" + this + "text:F.", t.path("D.java")).split(" @ ")[0],
            "class D { /     /** /      * F. /      * /      * @param a  /      * @return  /      * @throws Oops  /      */ /     @Override /     int f(int a) throws Oops { /     } / } / ")
    t.write("d.rs", "\n#[inline]\npub fn f(a: &'static str) -> u8 {\n}\n")
    t.check("rustdoc after ///", carets(t, "text:///;key:Return;text:F.", t.path("d.rs")),
            "/// F. / /// / /// # Arguments / /// / /// * `a` -  / /// / /// # Returns / /// / /// Description. / #[inline] / pub fn f(a: &'static str) -> u8 { / } /  @ *1:7")
    t.write("g.rs", "/// F.\n\nfn f(a: u8) {\n}\n")
    t.check("/// again under it: Enter", carets(t, "key:Down;text:///;key:Return", t.path("g.rs")).split(" @ ")[0], "/// F. / /// /  / fn f(a: u8) { / } / ")


def test_doc_comments_where_the_def_is(t):
    """A def's end is its colon's, whatever comes after or before it; the
    command writes only into the def the cursor is in."""
    setup(t)
    this = "command:Document the function (Doxygen, docstring or help block);"

    def lines_of(text, script, name="w.py"):
        with open(t.path(name), "wb") as f:
            f.write(text.encode())
        return carets(t, script, t.path(name)).split(" @ ")[0].split(" / ")

    got = lines_of("def f(a):  # noqa: E501\n    return a\n", 'key:End;key:Return;text:""";key:Return;text:F.')
    t.check("a comment after the colon", got[:2], ["def f(a):  # noqa: E501", '    """F.'])
    t.check("and the command", lines_of("def f(a):  # noqa\n    return a\n", this + "text:F.")[:2], ["def f(a):  # noqa", '    """F.'])
    many = "def f(\n" + "".join("    a%d: int = 0,  # a:\n" % k for k in range(10)) + "):\n    return a1\n"
    got = lines_of(many, "key:Down;key:Down;" + this + "text:F.")
    t.check("a def of many lines", (got[11:13], sum("a9:" in l for l in got)), (["):", '    """F.'], 2))
    below = "def f(a):\n    return a\n\n\nx = f(1)\n"
    t.check("below a def, in none: nothing written", lines_of(below, "key:Down;" * 4 + this), below.split("\n"))
    inner = "def f(a):\n    def g(b):\n        return b\n    return g(a)\n"
    got = lines_of(inner, "key:Down;" * 3 + this + "text:F.")
    t.check("after a def inside it: the outer one's", got[:2], ["def f(a):", '    """F.'])
    got = lines_of('def f():\n    """One.\n\n    Returns:\n', 'key:Down;key:Down;key:Down;key:End;key:Return;text:""";key:Return;text:x')
    t.check("a docstring closed under a line that ends in a colon: no second one", ([l for l in got if '"""' in l], any("Summary" in l for l in got)), (['    """One.', '        """'], False))
    # Line ends as the file's own are.
    p = t.path("c.c")
    with open(p, "wb") as f:
        f.write(b"\r\nint add(int a, int b) {\r\n}\r\n")
    t.once("frame;text:/**;key:Return;text:Adds.;key:Tab;text:first;save;frame", p, size="1000x600")
    with open(p, "rb") as f:
        got = f.read()
    t.check("in a CRLF file: every line ends so, the stops in their places", (got.count(b"\n") - got.count(b"\r\n"), b"@brief Adds.\r\n" in got, b"@param a first\r\n" in got), (0, True, True))


def test_a_snippets_variables(t):
    """A comment's marks by language (none in Python: the default), random
    numbers and the project's name."""
    setup(t)
    t.write("vars.lua", BASE + "\nblit.opt.editor.modal = false" + '\nblit.snippet("v", "${BLOCK_COMMENT_START:none}|${BLOCK_COMMENT_END:none}|$WORKSPACE_NAME|$UUID|$RANDOM|$RANDOM_HEX")\n')
    os.makedirs(t.path("myproj"), exist_ok=True)
    for file, marks in (("v.c", "/*|*/"), ("v.py", "none|none"), ("v.lua", "--[[|]]"), ("v.md", "<!--|-->")):
        t.write("myproj/" + file, "v\n")
        got = carets(t, "workdir:%s;frame;key:End;key:Tab" % t.path("myproj"), t.path("myproj/" + file), t.path("vars.lua")).split(" / ")[0]
        want = re.escape(marks) + r"\|myproj\|[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}\|[0-9]{6}\|[0-9a-f]{6}"
        t.check(file, "ok" if re.fullmatch(want, got) else got, "ok")


def test_a_snippets_comment_mark(t):
    """$LINE_COMMENT is the language's, with Vim's modes and without."""
    setup(t)
    snip = '\nblit.snippet("note", "${LINE_COMMENT}note $0")\n'
    for modal, go in (("false", "key:End;key:Tab"), ("true", "text:A;key:Tab")):
        init = t.write("mark.lua", BASE + "\nblit.opt.editor.modal = %s" % modal + snip)
        t.write("mark.py", "note\n")
        t.check("modal = " + modal, carets(t, go, t.path("mark.py"), init).split(" @ ")[0], "# note  / ")


def test_vendored_code_is_not_written_into(t):
    """Vendored code, locked: a snippet's trigger and Tab, a snippet chosen
    and a documentation comment leave it as it is, and say so."""
    setup(t)
    v = t.write("third_party/lib/v.py", "def f(a):\n    return a\npair\n")

    def after(script):
        out = t.once("workdir:%s;open:%s;frame;%s;frame;lsptext" % (t.dir, v, script), size="1000x600", env={"BLIT_INIT": t.path("snip.lua")})
        return out[-1], any("endored" in l for l in out if l.startswith("blit: "))

    same = ("def f(a): /     return a / pair / ", True)
    t.check("Tab after a trigger", after("key:Down;key:Down;key:End;key:Tab"), same)
    t.check("the command that documents a function", after("command:Document the function (Doxygen, docstring or help block)"), same)
    t.check("a snippet chosen", after("command:Insert a snippet\u2026;frame;text:pair;key:Return"), same)


def test_secrets_hidden_on_screen(t):
    """editor.redact_secrets: a .env's secret values and a token in any file
    drawn as dots (# in the rows as drawn), a dot a column; on the cursor's
    line shown, to be edited; the text itself as it was (copied, saved).
    "Show or hide the secrets on screen" shows them all, then hides them
    again; the setting off, none hidden."""
    setup(t)
    gh = "ghp_" + "abcdefghijklmnopqrstuvwxyz0123456789AB"
    t.write(".env", 'NAME=plain\nAPI_KEY=abc123\nexport DB_PASSWORD="hunter2"  # old\nTOKEN=\n')
    t.write("main.c", 'const char* k = "%s";\nint x;\n' % gh)

    def rows(script, f, **kw):
        return [l for l in t.once(script, t.path(f), size="1400x600", **kw) if l.startswith("rows") or l.startswith("blit: Secrets") or " / " in l]

    dots = "#" * len(gh)
    t.check("masked, but on the cursor's line (the first)", rows("frame;rowsdump:4", ".env"), ["rows | NAME=plain | API_KEY=###### | export DB_PASSWORD=\"#######\"  # old | TOKEN="])
    t.check("the cursor on a line: its secret shown, the others hidden again", rows("frame;key:Down;frame;rowsdump:3", ".env"), ["rows | NAME=plain | API_KEY=abc123 | export DB_PASSWORD=\"#######\"  # old"])
    t.check("a token in any file", rows("frame;key:Down;frame;rowsdump:1", "main.c"), ["rows | const char* k = \"%s\";" % dots])
    # Far along a line of 200 KB, scrolled there from the line above it.
    t.write("wide.txt", "y" * 200000 + "\n" + "x" * 199940 + " " + gh + " end\n")
    t.check("far along a long line", rows("frame;key:End;settle;frame;rowsdump:2", "wide.txt")[0].split("x")[-1], " " + dots + " end")
    t.check("the text itself whole", rows("frame;key:Down;frame;lsptext", ".env"), ['NAME=plain / API_KEY=abc123 / export DB_PASSWORD="hunter2"  # old / TOKEN= / '])
    t.check("shown for the session, then hidden again", rows("frame;command:Show or hide the secrets on screen;frame;rowsdump:2;command:Show or hide the secrets on screen;frame;rowsdump:2", ".env"), [
        "blit: Secrets shown, until blit is closed or this is chosen again",
        "rows | NAME=plain | API_KEY=abc123",
        "blit: Secrets hidden again",
        "rows | NAME=plain | API_KEY=######",
    ])
    t.write("off.lua", BASE + "\nblit.opt.editor.redact_secrets = false\n")
    t.check("the setting off: none hidden", rows("frame;rowsdump:2", ".env", env={"BLIT_INIT": t.path("off.lua")}), ["rows | NAME=plain | API_KEY=abc123"])


def test_pipe_selection(t):
    """"Pipe the selection to…": its numbers plotted, its hex bytes as a C
    struct, a Python scratch tab added to, and comparisons with the
    clipboard and between two selections."""
    setup(t)
    t.write("n.txt", "volts amps\n1.5 0.1\n1.6 0.2\n1.7 0.4\n")
    out = not_told(t.once("frame;command:Select all;command:Plot the selected numbers;frame;tablewait;frame;tabledump;tabledump:plot;dump", t.path("n.txt"), size="1400x700"))
    got = " ;; ".join(re.sub(r"^selection \d+-\d+\.csv", "selection.csv", l).split(" | last mark at")[0] for l in out[-3:])
    t.check("numbers plotted: a column a word of the first line, in the table view, each plotted", got,
            "selection.csv 3 rows 2 cols ',' | cursor 1,1 | cols volts. amps. | rows 1:1.5,0.1 2:1.6,0.2 3:1.7,0.4 ;; "
            "plot line | x row 0.5..3.5 | y volts amps 0..1.8 | points 6 marks 6 | cursor row 1 \u00b7 volts 1.5 ;; >[n.txt Plot: the selection*]")
    t.write("b.txt", "{ 0x7f, 0x45, 0x4c, 0x46, 0x02, 0x00, 0x09 }\n")
    t.write("hdr.h", "struct hdr {\n    uint32_t magic;\n    uint16_t ver;\n};\n")
    out = not_told(t.once("frame;command:Select all;command:Decode the selected bytes as a C struct\u2026;text:hdr;key:Return;cppwait;frame;dump;lsptext", t.path("b.txt"), size="1000x600"))
    t.check("the bytes with a struct (found in the project) over them, in a tab beside", " ;; ".join(out[-2:]),
            ">[b.txt Struct over the selection*] ;; struct hdr over 7 bytes selected (8 bytes) / +0x0000  uint32_t  magic      0x464c457f (1179403647) / +0x0004  uint16_t  ver        0x0002 (2) / +0x0006  2 bytes   (padding)  (past the end)")
    t.write("p.txt", "x = 1\ny = 2\n")
    out = not_told(t.once("frame;command:Select all;command:Send the selection to a Python scratch tab;frame;command:Go to the previous tab;command:Select all;command:Send the selection to a Python scratch tab;frame;dump;lsptext;statusdump", t.path("p.txt"), size="1000x600"))
    t.check("a Python scratch tab, the same one added to the second time", " ;; ".join(out[-3:]),
            ">[p.txt untitled*] ;; x = 1 / y = 2 / x = 1 / y = 2 /  ;; untitled \u25cf | Ln 5, Col 1 Spaces: 4 LF Python")
    out = not_told(t.once("frame;command:Select all;command:Copy;key:Down;text:z = 3;command:Compare the file with the clipboard;frame;dump;lsptext", t.path("p.txt"), size="1000x600"))
    t.check("the file against the clipboard (what was copied before a line was added)", " ;; ".join(out[-2:]),
            ">[p.txt p.txt (against the clipboard)*] ;; @@ -1 +1 @@ /  x = 1 /  y = 2 / +z = 3")
    t.write("l.txt", "one\ntwo\nthree\nfour\ntwo\nthree!\n")
    out = not_told(t.once("frame;vim:Vj;command:Mark the selection to compare;vim:jjjVj;command:Compare the selection with the one marked;frame;dump;lsptext", t.path("l.txt"), size="1000x600", env={"BLIT_INIT": t.path("vim.lua")}))
    t.check("two selections (Visual mode's) compared", " ;; ".join(out[-2:]),
            ">[l.txt Two selections*] ;; @@ -1 +1 @@ / -one /  two / +three!")
    out = not_told(t.once("frame;command:Pipe the selection to\u2026;frame;finddump", t.path("l.txt"), size="1000x600"))
    t.check("the list of where it goes (the whole file, with nothing selected)", out[-1] if out else "",
            "pick [] 8 : >The terminal (run there) A plot of its numbers The struct decoder (its hex bytes as a C struct)\u2026 A Python scratch tab A MATLAB scratch tab Compare it with the clipboard")


CASE = "command:Change the name's case (snake, camel, Pascal, kebab, upper)"
PICK = "command:Transform the text\u2026"


def transform(name):
    """The transform of that name chosen in the list (typed, then Enter)."""
    return "%s;text:%s;key:Return" % (PICK, name)


def test_names_case(t):
    # The name at the cursor taken on through the cases and back as it was,
    # one undo step each; every name in a selection, and one at each caret, to
    # the same case; and with Vim.
    setup(t)
    n = t.path("n.txt")
    vim = t.path("vim.lua")

    def case(times, before, after="", init=None):
        t.write("n.txt", "int HTTPServer = foo_bar;\nfoo_bar\n")
        return carets(t, ";".join(x for x in [before] + [CASE] * times + [after] if x), n, init)

    t.check("snake to camel", case(1, "key:Down"), "int HTTPServer = foo_bar; / fooBar /  @ *2:1")
    t.check("twice more: kebab, still the whole name", case(3, "key:Down"), "int HTTPServer = foo_bar; / foo-bar /  @ *2:1")
    t.check("then upper", case(4, "key:Down"), "int HTTPServer = foo_bar; / FOO_BAR /  @ *2:1")
    t.check("round to as it was written", case(5, "key:word+Right;key:word+Right"), "int HTTPServer = foo_bar; / foo_bar /  @ *1:15")
    t.check("one undo step each", case(2, "key:Down", "key:cmd+z"), "int HTTPServer = foo_bar; / fooBar /  @ *2:1")
    t.check("a selection's names, all to the same", case(1, "key:shift+End"), "int http-server = foo-bar; / foo_bar /  @ *1:27-1:1")
    t.check("at two carets", case(2, BELOW), "Int HTTPServer = foo_bar; / FooBar /  @ *1:1 2:1")
    t.check("Vim: the word under the cursor, twice", case(2, "text:j", "", vim), "int HTTPServer = foo_bar; / FooBar /  @ *2:1")
    t.check("Vim: Visual mode's", case(1, "text:jviw", "", vim), "int HTTPServer = foo_bar; / fooBar /  @ *2:1")
    out = t.once("frame;key:Down;key:Down;%s;messagewait:No name at the cursor" % CASE, n, size="1000x600", env={"BLIT_INIT": t.path("init.lua")})
    t.check("no name there: said", [l for l in out if l.startswith("messagewait:")], [])


def test_float_bit_by_bit(t):
    # The floating-point value at the cursor in a tab of its own: a literal's,
    # bytes' in a hex view (in the order they are read), a wave's row; as
    # another format, rounded another way, and how far it is from another.
    setup(t)
    vim = {"BLIT_INIT": t.path("vim.lua")}
    look = "command:Show the floating-point value here bit by bit;frame;"

    def rows(line):
        return [" ".join(r.split()) for r in line.split(" / ")]

    def got(script, path, size="1200x900"):
        return [rows(l) for l in not_told(t.once("frame;" + script, path, size=size, env=vim))]

    f = t.write("v.c", "float x = 0.1f;\n")
    out = got("text:wwwl;" + look + "lsptext;key:r;frame;text:toward zero;key:Return;frame;lsptext;key:d;frame;text:0.3;key:Return;frame;lsptext", f)
    t.check("a literal: its bits", out[-3][0], "f32 0.1 \u00b7 0x3dcccccd \u00b7 line 1 of v.c")
    t.check("the numbers next to it", [r for r in out[-3] if r.startswith(("above", "below"))], ["above 0x3dccccce 0.10000001", "below 0x3dcccccc 0.099999994"])
    t.check("rounded toward zero", (out[-2][0], "Rounding, toward zero" in out[-2]), ("f32 0.099999994 \u00b7 0x3dcccccc \u00b7 line 1 of v.c", True))
    t.check("how far from another", [r for r in out[-1] if r.startswith("steps")], ["steps 13421774 ULPs"])
    out = got("text:wwwl;" + look + "key:t;frame;text:f16;key:Return;frame;lsptext", f)
    t.check("as another format", out[-1][0], "f16 0.1 \u00b7 0x2e66 \u00b7 line 1 of v.c")
    said = t.once("frame;%smessagewait:No number at the cursor" % look, t.write("w.txt", "words\n"), size="1200x900", env=vim)
    t.check("no number there: said", [l for l in said if l.startswith("messagewait:")], [])

    with open(t.path("f.bin"), "wb") as b:
        b.write(b"\x00\x00\x80\x3f\x01\x00\xc0\x7f" + bytes(24))
    hexed = "command:Open the file as hex;frame;"
    out = got(hexed + "vim:11|;" + look + "lsptext;key:shift+`;frame;lsptext", t.path("f.bin"))
    t.check("bytes in a hex view", (out[-2][0], "bytes 00 00 80 3f, read little-endian" in out[-2]), ("f32 1 \u00b7 0x3f800000 \u00b7 at 0x0", True))
    t.check("~: the other order", (out[-1][0], "kind subnormal" in out[-1]), ("f32 4.6006e-41 \u00b7 0x0000803f \u00b7 at 0x0", True))
    out = got(hexed + "vim:23|;text:K;frame;hoverdump:text;key:Escape;" + look + "lsptext", t.path("f.bin"))
    t.check("K on a NaN: its payload", [r for r in out[-2] if r.startswith("f32 nan quiet 0x1 2.3")] != [], True)
    t.check("and in the tab", "kind quiet NaN, payload 0x1" in out[-1], True)

    t.write("f.vcd", "$timescale 1ns $end\n$scope module tb $end\n$var wire 32 ! x [31:0] $end\n$var wire 8 %% n [7:0] $end\n$var real 64 & r $end\n$upscope $end\n$enddefinitions $end\n"
            "#0\nb%s !\nb1 %%\nr0.1 &\n#20\nb%s !\n#40\nbx !\n#50\n" % (format(0x3f800000, "b"), format(0x7fe00005, "b")))
    wave = "wavewait;"
    out = got(wave + look + "lsptext", t.path("f.vcd"))
    t.check("a wave's row, by its bits", out[-1][0], "f32 1 \u00b7 0x3f800000 \u00b7 tb.x at 0 ns")
    out = got(wave + "key:j;key:j;" + look + "lsptext", t.path("f.vcd"))
    t.check("a real", out[-1][0], "f64 0.1 \u00b7 0x3fb999999999999a \u00b7 tb.r at 0 ns")
    # (The dump's cursor is kept where it was left: the first ones are at its start.)
    out = got(wave + "key:n;" + look + "lsptext", t.path("f.vcd"))
    t.check("at the cursor", (out[-1][0], "kind quiet NaN, payload 0x200005" in out[-1]), ("f32 nan \u00b7 0x7fe00005 \u00b7 tb.x at 20 ns", True))
    for keys, want in (("key:n;key:n;", "tb.x has x or z in it"), ("key:j;", "A floating-point value has 16, 32 or 64 bits: tb.n has 8")):
        said = t.once("frame;%s%s%smessagewait:%s" % (wave, keys, look, want), t.path("f.vcd"), size="1200x900", env=vim)
        t.check("said: " + want, [l for l in said if l.startswith("messagewait:")], [])


def test_values_decoded(t):
    # A value in the hover (K, the mouse, with no language server) decoded; a
    # row clicked, or a form chosen from the list, typed anew and written
    # back; a token's text in no message, nor among the answers kept.
    setup(t)
    vim = t.path("vim.lua")
    f = t.path("v.txt")
    pick = "command:Change the value here in any form\u2026;frame"
    jwt = "eyJhbGciOiJIUzI1NiJ9.eyJzdWIiOiJhbm4iLCJhIjoxfQ.c2ln"

    def got(script, text, env=None):
        t.write("v.txt", text)
        return not_told(t.once("frame;" + script, f, size="1200x700", env=dict({"BLIT_INIT": vim}, **(env or {}))))

    hover = got("text:K;frame;hoverdump:text", "0x3C00\n")
    t.check("K: a half's parts, its bytes swapped", hover[-1].split(" / ")[-3:],
            ["f16 1: sign 0, exponent 15 (2^0), fraction 0x000 (\u00d71)", "next to it in f16: 0.9995 and 1.001", "bytes swapped: 0x003c"])
    t.check("the mouse resting on it", got("mouse:@0,3;wait:900;frame;hoverdump:text", "0x3C00\n")[-1], hover[-1])
    t.check("and on a word", got("mouse:@0,3;wait:900;frame;hoverdump:text", "plain words\n")[-1], "no hover")
    bar = drive.xy(drive.Layout(got("layoutdump", "0x3C00\n")).splits[0].tab("v.txt"))
    t.check("gone on to the tabs before it was due: nothing", got("mouse:@0,3;mouse:%s;wait:900;frame;hoverdump:text" % bar, "0x3C00\n")[-1], "no hover")
    t.check("and once it is shown: it goes", got("mouse:@0,3;wait:900;frame;mouse:%s;frame;hoverdump:text" % bar, "0x3C00\n")[-1], "no hover")
    row = len(hover[-1].split(" / ")) - 2
    t.check("its row clicked: the parts typed anew", got("text:K;frame;hoverclick:%d;frame;finddump;text:0 16 0;key:Return;frame;lsptext" % row, "0x3C00\n")[-1], "0x4000 / ")
    out = got("%s;finddump;text:f32;key:Return;frame;text:2.5;key:Return;frame;lsptext;key:Escape;text:u;frame;lsptext" % pick, "x = 0x3FC00000;\n".replace("x = ", ""))
    t.check("a form chosen from the list, typed anew", out[-2], "0x40200000; / ")
    t.check("one undo step", out[-1], "0x3FC00000; / ")
    said = [l for l in t.once("frame;%s;text:f16;key:Return;frame;text:1e9;key:Return;frame;finddump;lsptext" % pick, t.write("v.txt", "0x3C00\n"), size="1200x700", env={"BLIT_INIT": vim}) if l.startswith(("blit: ", "input ")) or " / " in l]
    t.check("what does not fit: said, not written", (len(said), "that is too large for f16)" in said[0], said[-1]), (2, True, "0x3C00 / "))
    t.check("a time, in local time too", [r for r in got("text:K;frame;hoverdump:text", "1700000000\n", {"TZ": "EST5"})[-1].split(" / ") if r.startswith(("time", "local"))],
            ["time 2023-11-14 22:13:20 UTC (seconds since 1970)", "local 2023-11-14 17:13:20 -05:00"])
    t.check("Base64", got("text:wlK;frame;hoverdump:text", 's "aGVsbG8gd29ybGQ="\n')[-1], "Base64: 11 bytes of text / hello world")

    t.check("a JWT's claims", got("text:K;frame;hoverdump:text", jwt + "\n")[-1], 'JWT, HS256: its signature is not checked / header {"alg":"HS256"} / sub "ann" / a 1')
    state = t.path("values-state")
    out = t.once("frame;%s;text:sub;key:Return;frame;text:\"hunter2\";key:Return;frame;lsptext" % pick, t.write("v.txt", jwt + "\n"), size="1200x700", env={"BLIT_INIT": vim, "BLIT_STATE_DIR": state})
    t.check("a claim typed anew", [l for l in out if " / " in l], ["eyJhbGciOiJIUzI1NiJ9.eyJzdWIiOiJodW50ZXIyIiwiYSI6MX0.c2ln / "])
    t.check("said: its signature is the old one; not what it holds", [l for l in out if l.startswith("blit: ")], ["blit: Changed. The token's signature no longer matches: it has to be signed again"])
    kept = [n for d, _, names in os.walk(state) for n in names if b"hunter2" in open(os.path.join(d, n), "rb").read()]
    t.check("nor kept among the answers", kept, [])

    # (A .env file's secret on a line the cursor is not on is drawn masked.)
    t.write(".env", "NAME=plain\nTOKEN=%s\n" % jwt)
    masked = not_told(t.once("frame;mouse:@1,12;wait:900;frame;hoverdump:text;key:Down;frame;mouse:@1,13;wait:900;frame;hoverdump:text", t.path(".env"), size="1200x700", env={"BLIT_INIT": vim}))
    t.check("hidden on screen: not read out by the mouse", masked[-2], "Hidden on screen: decoded once the cursor is on its line")
    t.check("the cursor on its line: decoded", masked[-1].startswith("JWT, HS256"), True)


def test_transforms(t):
    # "Transform the text": the list, its diff beside the file, Esc leaving all
    # as it was; lines, names, letters and text transformed, of a selection, of
    # the file, of several selections and at several carets; with Vim too.
    setup(t)
    vim = t.path("vim.lua")
    f = t.path("x.txt")

    def got(script, text="b 2\na 1\nb 2\n", init=None):
        t.write("x.txt", text)
        return carets(t, script, f, init)

    t.write("x.txt", "b 2\na 1\nb 2\n")
    out = not_told(t.once("frame;%s;frame;finddump;lsptext;key:Escape;frame;lsptext" % PICK, f, size="1000x600", env={"BLIT_INIT": t.path("init.lua")}))
    t.check("the list", out[0].startswith("pick [] 34 : >Sort lines: A to Z Sort lines: backwards, Z to A"), True)
    t.check("the diff of the one chosen, under the list", out[1].replace(" / " * 16, "", 1), "@@ -1 +1 @@ / -b 2 /  a 1 / +b 2 /  b 2")
    t.check("Esc: the file as it was", out[2], "b 2 / a 1 / b 2 / ")
    t.check("the whole file sorted", got(transform("sort lines a to z")), "a 1 / b 2 / b 2 /  @ *1:1")
    t.check("one undo step", got(transform("sort lines a to z") + ";key:cmd+z"), "b 2 / a 1 / b 2 /  @ *1:1")
    t.check("unique", got(transform("unique")), "b 2 / a 1 /  @ *1:1")
    t.check("the lines selected only, still selected", got("key:shift+Down;key:shift+Down;" + transform("reverse the order")), "a 1 / b 2 / b 2 /  @ *3:1-1:1")
    t.check("the list opens at the one last chosen", got("%s;%s;key:Return" % (transform("Name: UPPER"), PICK), "foo_bar\n"), "FOO_BAR /  @ *1:1")
    t.check("the selection encoded", got("key:shift+End;" + transform("encode as base64")), "YiAy / a 1 / b 2 /  @ *1:5-1:1")
    t.check("the caret's line, less its indentation", got(transform("escape for html"), "  a < b\n"), "  a &lt; b /  @ *1:1")
    t.check("what is not in the encoding is left, and said", got("key:shift+End;" + transform("decode base64"), "b!\n"), "b! /  @ *1:3-1:1")
    every = "key:shift+Right;" + EVERY + ";"
    t.check("each selection by itself", got(every + transform("letters: all capitals")), "B 2 / a 1 / B 2 /  @ *1:2-1:1 3:2-3:1")
    pick3 = "key:shift+End;command:Select each match of a pattern\u2026;text:[a-z]\\+;key:Return;"
    t.check("selections in a line sorted among themselves", got(pick3 + transform("sort lines a to z"), "f(cc, a, bb)\n"), "a(bb, cc, f) /  @ 1:2-1:1 1:5-1:3 1:9-1:7 *1:12-1:11")
    two = "%s;%s;" % (BELOW, BELOW)
    t.check("several carets: their lines among themselves", got(two + transform("sort lines backwards"), "a\nc\nb\nz\n"), "c / b / a / z /  @ *1:1 2:1 3:1")
    t.check("and a line dropped at a caret", got(two + transform("unique")), "b 2 / a 1 /  @ *1:1 2:1 3:1")
    t.check("a word at each caret", got(two + transform("letters: all capitals"), "ab c\nde f\ngh i\n"), "AB c / DE f / GH i /  @ *1:1 2:1 3:1")
    t.check("Vim: Visual Line mode's lines", got("text:Vj;" + transform("sort lines a to z"), init=vim), "a 1 / b 2 / b 2 /  @ *1:1")
    t.check("Vim: Esc in the list leaves what was selected", got("text:Vj;%s;key:Escape;text:d" % PICK, init=vim), "b 2 /  @ *1:1")
    t.check("Vim: Visual Block mode's columns", got("key:ctrl+v;text:jj;" + transform("letters: all capitals"), init=vim), "B 2 / A 1 / B 2 /  @ *1:1 2:1 3:1")
