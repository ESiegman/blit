"""The text's shape from its syntax tree: brackets coloured by how deep they
are and the pair at the cursor marked (more to come: folding, the
selection grown by the tree, the scopes pinned at the top and named
under the tabs). Needs the C++ and Python grammars (blit --install-grammar).
"""

import filecmp
import os

BASE = 'blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.restore = false\nblit.opt.theme.dark = "blit-dark"\nblit.opt.theme.light = "blit-dark"'


def setup(t):
    t.init(BASE + "\nblit.opt.editor.modal = false\n")
    t.write("vim.lua", BASE + "\nblit.opt.editor.modal = true\n")
    t.write("plain.lua", BASE + "\nblit.opt.editor.modal = false\nblit.opt.syntax.bracket_colors = false\n")
    t.write("one.lua", BASE + '\nblit.opt.editor.modal = false\nblit.opt.themes["blit-dark"].brackets = { "#ff0000" }\n')
    t.write("nocrumbs.lua", BASE + "\nblit.opt.editor.modal = false\nblit.opt.editor.breadcrumbs = false\n")
    t.write("nosticky.lua", BASE + "\nblit.opt.editor.modal = false\nblit.opt.editor.sticky_scroll = false\n")
    return "key:cmd+Down" if t.mac else "key:cmd+End"


def fresh(t):
    t.write("b.cpp", 'int f(int a[3]) {\n    if (a[0]) { g("(x"); }\n    return (a[1]);\n}\n')
    t.write("b.py", 'xs = [1, (2, {3: [4]})]\ns = "([{"\n')
    t.write("plain.txt", "some words here\nand more\n")
    t.write("indent.txt", "top\n  inner one\n  inner two\n    deeper\nback\n")
    room = "\n" * 60  # (room to scroll)
    t.write("proj/src/s.cpp", "namespace geo {\nstruct Point {\n    int x;\n    int len() const {\n        return x;\n    }\n};\nint area(int w) {\n    return w;\n}\n}\n" + room)
    t.write("proj/s.py", "class Shape:\n    def area(self):\n        return 0\n\ndef make():\n    return Shape()\n" + room)


def run(t, script, file=None, init=None):
    """The last line the script prints (but what it told); init: other settings."""
    fresh(t)
    env = {"BLIT_INIT": t.path(init + ".lua")} if init else None
    out = [l for l in t.once("frame;" + script, file or t.path("b.cpp"), size="1200x800", env=env) if not l.startswith("blit: ")]
    return out[-1] if out else ""


def match(got):
    return got.split("| inks 3 ", 1)[1] if "| inks 3 " in got else got


def test_brackets_by_depth(t):
    # Brackets by depth, and the pair at the cursor.
    t.grammar("cpp", "python")
    docend = setup(t)
    deep = "brackets 1:6=0 1:12=1 1:14=1 1:15=0 1:17=0 2:8=1 2:10=2 2:12=2 2:13=1 2:15=1 2:18=2 2:20=- 2:23=2 2:26=1 3:12=1 3:14=2 3:16=2 3:17=1 4:1=0"
    t.check("each bracket as deep as the pairs it is inside; one in a string is not the tree's", run(t, "shapedump"), deep + " | inks 3 | match none")
    t.check("in Python too", run(t, "shapedump", t.path("b.py")), "brackets 1:6=0 1:10=1 1:14=2 1:18=0 1:20=0 1:21=2 1:22=1 1:23=0 2:6=- 2:7=- 2:8=- | inks 3 | match none")
    t.check("syntax.bracket_colors = false: one ink, punctuation's", run(t, "shapedump", init="plain"), deep + " | inks 1 | match none")
    t.check("a theme's own brackets, round and round", run(t, "shapedump", init="one"), deep + " | inks 1 | match none")
    right7 = ";".join(["key:Right"] * 7)
    t.check("the cursor just after a bracket: it and its pair", match(run(t, "key:End;shapedump")), "| match 1:17 4:1")
    t.check("on one", match(run(t, "key:Down;%s;shapedump" % right7)), "| match 2:8 2:13")
    t.check("a closing one at the start of a line", match(run(t, "key:Down;key:Down;key:Down;shapedump")), "| match 1:17 4:1")
    t.check("in a string: none", match(run(t, "key:Down;key:End;%s;shapedump" % ";".join(["key:Left"] * 7))), "| match none")
    t.check("nor with a selection", match(run(t, "key:Down;%s;key:shift+Right;shapedump" % right7)), "| match none")
    t.check("Vim: the one under the block", match(run(t, "text:j;text:f(;shapedump", init="vim")), "| match 2:8 2:13")
    t.check("after an edit, where it is now", match(run(t, "key:Down;key:Home;text:x;%s;shapedump" % right7)), "| match 2:9 2:14")
    # Parentheses 2,000 deep (they once ran the syntax thread out of stack),
    # and a chain of 150 else-ifs (two levels each): every bracket coloured.
    t.write("deep.cpp", "int x = " + "(" * 2000 + "1" + ")" * 2000 + ";\n")
    got = run(t, "shapedump", t.path("deep.cpp"))
    if got.startswith("brackets 1:9=0 1:10=1 1:11=2 ") and "=-" not in got:
        got = "shaped"
    t.check("parentheses 2,000 deep", got, "shaped")
    chain = "void f(int v) {\n    if (v == 0) {\n" + "".join("    } else if (v == %d) {\n        g(%d);\n" % (i, i) for i in range(1, 150)) + "    }\n}\n"
    t.write("chain.cpp", chain)
    got = run(t, docend + ";frame;shapedump", t.path("chain.cpp"))
    if "=-" not in got and " 300:10=2 300:14=2 301:5=1 302:1=0 | inks 3 " in got:
        got = "shaped"
    t.check("the end of 150 else-ifs", got, "shaped")


def test_expand_the_selection(t):
    # Expand the selection to the tree's node around it, then its parent; shrink back.
    t.grammar("cpp", "python")
    setup(t)
    grow, shrink = "keyof:Expand the selection", "keyof:Shrink the selection"
    # (And by the keys themselves: a Mac's, or Alt+Shift with + and - elsewhere.)
    grow_keys, shrink_keys = ("key:cmd+ctrl+shift+Right", "key:cmd+ctrl+shift+Left") if t.mac else ("key:alt+shift+=", "key:alt+shift+-")
    on_g = "key:Down;key:End;" + ";".join(["key:Left"] * 10)

    def g(n, then=""):
        return ";".join([on_g] + [grow] * n) + then

    t.check("Expand: the name at the cursor", run(t, g(1, ";seldump")), "[g]")
    t.check("then what it is in", run(t, g(2, ";seldump")), '[g("(x")]')
    t.check("and what that is in", run(t, g(3, ";seldump")), '[g("(x");]')
    t.check("by their keys: expanded twice, shrunk once", run(t, "%s;%s;%s;%s;seldump" % (on_g, grow_keys, grow_keys, shrink_keys)), "[g]")
    t.check("in brackets: what is between them first", run(t, g(4, ";seldump")), '[ g("(x"); ]')
    t.check("then with them", run(t, g(5, ";seldump")), '[{ g("(x"); }]')
    t.check("up to the whole file", run(t, g(12, ";seldump")), '[int f(int a[3]) { /     if (a[0]) { g("(x"); } /     return (a[1]); / } / ]')
    t.check("Shrink goes back one", run(t, g(3, ";%s;seldump" % shrink)), '[g("(x")]')
    t.check("and back to where it started", run(t, g(2, ";%s;%s;%s;seldump" % (shrink, shrink, shrink))), "none")
    t.check("a selection made since starts again", run(t, g(1, ";key:Right;%s;seldump" % grow)), "[(]")
    t.check("Vim: Visual mode", run(t, "text:j;text:fg;%s;%s;vimdump" % (grow, grow), init="vim"), 'VISUAL | -- VISUAL -- | 2:23 |     if (a[0]) { g("(x"); }')
    t.check("the same", run(t, "text:j;text:fg;%s;%s;seldump" % (grow, grow), init="vim"), '[g("(x")]')
    t.check("no grammar: the word", run(t, grow + ";seldump", t.path("plain.txt")), "[some]")
    t.check("then its line, then everything", run(t, "%s;%s;%s;seldump" % (grow, grow, grow), t.path("plain.txt")), "[some words here / and more / ]")


def crumbshot(t, name, script):
    """The frame the script ends on (once nothing is still being made for it), as NAME.bmp."""
    fresh(t)
    t.once("workdir:%s;%s;frame;settle;frame;shotnow:%s" % (t.path("proj"), script, t.path(name + ".bmp")), t.path("proj/src/s.cpp"), size="1200x800", env={"BLIT_INIT": t.path("still.lua")})


def same_shots(t, what):
    t.check(what, filecmp.cmp(t.path("steps.bmp"), t.path("once.bmp"), shallow=False), True)


def test_breadcrumbs_and_outline(t):
    # The breadcrumbs under the tabs: the file's folders from the project's,
    # its name, and the definitions the cursor is in; the outline without a
    # language server, from the tree.
    t.grammar("cpp", "python")
    setup(t)
    S, P = t.path("proj/src/s.cpp"), t.path("proj")
    down4 = "key:Down;key:Down;key:Down;key:Down"
    t.check("the folders, the file, the namespace the cursor is in", run(t, "workdir:%s;frame;crumbsdump" % P, S), "src > s.cpp > geo")
    t.check("a method, in its struct, in its namespace", run(t, "workdir:%s;frame;%s;frame;crumbsdump" % (P, down4), S), "src > s.cpp > geo > Point > len()")
    t.check("a function", run(t, "workdir:%s;frame;%s;%s;frame;crumbsdump" % (P, down4, down4), S), "src > s.cpp > geo > area()")
    t.check("in Python", run(t, "workdir:%s;frame;key:Down;key:Down;key:Down;key:Down;key:Down;frame;crumbsdump" % P, t.path("proj/s.py")), "s.py > make()")
    # A click on a folder: Go to file, there; one outside the project, Open, there.
    def click(root, at):
        return run(t, "workdir:%s;frame;crumbsclick:%d;frame;finddump" % (root, at), S).split(" ")[:2]

    t.check("a click on a folder of the project: Go to file in it", click(P, 0), ["names", "[src/]"])
    os.makedirs(t.path("other"), exist_ok=True)
    outside = run(t, "workdir:%s;frame;crumbsdump" % t.path("other"), S)  # (the folders to src, s.cpp, geo)
    t.check("on one outside it: Open in it", click(t.path("other"), len(outside.split(" > ")) - 3), ["open", "[%s/]" % t.path("proj/src")])
    t.check("editor.breadcrumbs = false", run(t, "workdir:%s;frame;crumbsdump" % P, S, init="nocrumbs"), "none")
    # What is drawn of them, made from frame to frame as the cursor moves and
    # the text changes, against the same drawn only once, at the end.
    t.write("still.lua", BASE + "\nblit.opt.editor.modal = false\nblit.opt.editor.minimap = false\nblit.opt.editor.spell_check = false\nblit.opt.look.animations = false\nblit.opt.look.cursor_glide_ms = 0\n")
    crumbshot(t, "steps", "frame;%s;frame;text:y;frame;key:Left;frame;%s;frame" % (down4, down4))
    crumbshot(t, "once", "%s;text:y;key:Left;%s" % (down4, down4))
    same_shots(t, "the breadcrumbs drawn after typing in a method, then moving into a function, as drawn at once")
    seven = ";".join(["key:Down"] * 7 + ["key:Right"] * 5)
    crumbshot(t, "steps", "frame;%s;frame;text:Z;frame" % seven)
    crumbshot(t, "once", seven + ";text:Z")
    same_shots(t, "the breadcrumbs drawn after a function's name is typed in, as drawn at once")
    crumbshot(t, "steps", "frame;workdir:%s;key:Right;frame" % t.dir)
    crumbshot(t, "once", "workdir:%s;key:Right" % t.dir)
    same_shots(t, "the breadcrumbs drawn after the project's folder changes, as drawn at once")
    t.check(
        "the outline without a server: the tree's definitions, nested, the one the cursor is in chosen",
        run(t, "workdir:%s;frame;%s;frame;key:cmd+alt+O;frame;finddump" % (P, down4), S),
        "pick [] 4 : geo  · namespace   Point  · struct >    len  · method   area  · function",
    )
    t.check("Enter goes there", run(t, "workdir:%s;frame;key:cmd+alt+O;frame;text:are;key:Return;vimdump" % P, S), "NORMAL |  | 8:5 | int area(int w) {")
    t.check("in Python", run(t, "workdir:%s;frame;key:Down;key:Down;key:cmd+alt+O;frame;finddump" % P, t.path("proj/s.py")), "pick [] 3 : Shape  · class >  area  · method make  · function")
    t.check(
        "Cmd+Option+P without a server: the tree's definitions in the files open",
        run(t, "workdir:%s;frame;open:%s;frame;key:cmd+alt+P;frame;text:ar;frame;finddump" % (P, t.path("proj/s.py")), S),
        "pick [ar] 3 : >area  · method  · s.py:2 area  · function  · src/s.cpp:8 geo  · namespace  · src/s.cpp:1",
    )
    t.check("Enter goes there, in its tab", run(t, "workdir:%s;frame;open:%s;frame;key:cmd+alt+P;frame;text:ar;frame;key:Down;key:Return;frame;vimdump" % (P, t.path("proj/s.py")), S), "NORMAL |  | 8:5 | int area(int w) {")


def test_sticky_scroll(t):
    # Sticky scroll: the lines that open the scopes the top of the view is in.
    t.grammar("cpp", "python")
    setup(t)
    S, P, py = t.path("proj/src/s.cpp"), t.path("proj"), t.path("proj/s.py")
    t.check("at the top: none", run(t, "workdir:%s;frame;stickydump" % P, S), "none")
    t.check("the namespace's and the struct's lines, the line under them in both", run(t, "workdir:%s;frame;line:5;frame;stickydump" % P, S), "1 2")
    t.check("and the method's, the line under them in it", run(t, "workdir:%s;frame;line:3;frame;stickydump" % P, S), "1 2 4")
    t.check("a function", run(t, "workdir:%s;frame;line:8;frame;stickydump" % P, S), "1 8")
    t.check("in Python", run(t, "workdir:%s;frame;line:5;frame;stickydump" % P, py), "none")
    t.check("a method in its class", run(t, "workdir:%s;frame;line:2;frame;stickydump" % P, py), "1 2")
    md = t.path("proj/notes.md")
    t.write("proj/notes.md", "# Notes\n\nIntro.\n\n## Plan\n\n" + "".join("Plan line %d.\n" % i for i in range(1, 40)))
    t.check("in Markdown: its headings", run(t, "workdir:%s;frame;line:20;frame;stickydump" % P, md), "1 5")
    t.check("(not with the breadcrumbs' setting)", run(t, "workdir:%s;frame;line:5;frame;stickydump" % P, S, init="nocrumbs"), "1 2")
    t.check("editor.sticky_scroll = false", run(t, "workdir:%s;frame;line:5;frame;stickydump" % P, S, init="nosticky"), "none")
    t.check("a click on the struct's pinned line goes to it", run(t, "workdir:%s;frame;line:5;frame;click:@1,10;release;frame;vimdump" % P, S), "NORMAL |  | 2:1 | struct Point {")
    text = run(t, "workdir:%s;frame;line:5;frame;click:@1,10;release;frame;vimdump" % P, S, init="nosticky")
    t.check(
        "turned off once they were shown, a click there goes to the text under it, not a line they showed",
        run(t, "workdir:%s;frame;line:5;frame;lua:blit.opt.editor.sticky_scroll = false;frame;click:@1,10;release;frame;vimdump" % P, S),
        text,
    )


def test_folding(t):
    # Folding: the block at the cursor folds under its first line; the rows go
    # past it; moving, searching or jumping into it opens it.
    t.grammar("cpp", "python")
    setup(t)
    S, P = t.path("proj/src/s.cpp"), t.path("proj")
    fold, unfold = "keyof:Fold the block at the cursor", "keyof:Unfold the block at the cursor"
    w = "workdir:%s;frame;" % P
    d3 = "key:Down;key:Down;key:Down;"
    t.check("on a block's first line: it folds", run(t, w + d3 + fold + ";frame;folddump", S), "folds 4-5 | rows 1 2 3 4 6 7 8 9 10 11 12 13")
    t.check("Down goes past it", run(t, w + d3 + fold + ";key:Down;frame;vimdump", S), "NORMAL |  | 6:1 |     }")
    t.check("Up back to it", run(t, w + d3 + fold + ";key:Down;key:Up;frame;vimdump", S), "NORMAL |  | 4:1 |     int len() const {")
    t.check("inside one: the innermost around it, the cursor to its first line", run(t, w + d3 + "key:Down;" + fold + ";frame;vimdump", S), "NORMAL |  | 4:5 |     int len() const {")
    t.check("a fold in a fold", run(t, w + d3 + fold + ";key:Up;" + fold + ";frame;folddump", S), "folds 4-5 2-6 | rows 1 2 7 8 9 10 11 12 13 14 15 16")
    t.check("unfolded, the one inside stays as it was", run(t, w + d3 + fold + ";key:Up;" + fold + ";" + unfold + ";frame;folddump", S), "folds 4-5 | rows 1 2 3 4 6 7 8 9 10 11 12 13")
    t.check("every block", run(t, w + "command:Fold every block;frame;folddump", S), "folds 1-10 2-6 4-5 8-9 | rows 1 11 12 13 14 15 16 17 18 19 20 21")
    t.check("and none", run(t, w + "command:Fold every block;command:Unfold every block;frame;folddump", S), "folds none | rows 1 2 3 4 5 6 7 8 9 10 11 12")
    t.check("a jump into it opens it", run(t, w + d3 + fold + ";key:cmd+P;text::5;key:Return;frame;folddump", S), "folds none | rows 1 2 3 4 5 6 7 8 9 10 11 12")
    t.check("typing on its first line keeps it", run(t, w + d3 + fold + ";key:End;text: // here;frame;folddump", S), "folds 4-5 | rows 1 2 3 4 6 7 8 9 10 11 12 13")
    t.check("Vim: zc, and j goes past it", run(t, w + "text:jjj;text:zc;text:j;frame;vimdump", S, init="vim"), "NORMAL |  | 6:1 |     }")
    t.check("zo", run(t, w + "text:jjj;text:zc;text:zo;frame;folddump", S, init="vim"), "folds none | rows 1 2 3 4 5 6 7 8 9 10 11 12")
    t.check("za, and again, and again", run(t, w + "text:jjj;text:za;text:za;text:za;frame;folddump", S, init="vim"), "folds 4-5 | rows 1 2 3 4 6 7 8 9 10 11 12 13")
    t.check("zM", run(t, w + "text:zM;frame;folddump", S, init="vim"), "folds 1-10 2-6 4-5 8-9 | rows 1 11 12 13 14 15 16 17 18 19 20 21")
    t.check("zR", run(t, w + "text:zM;text:zR;frame;folddump", S, init="vim"), "folds none | rows 1 2 3 4 5 6 7 8 9 10 11 12")
    # A bracket that pairs with the cursor's and is on show only because lines are folded.
    t.write("long.cpp", "void g() {\n    if (1) {\n" + "        g();\n" * 80 + "    }\n}\n")
    got = run(t, "key:Down;%s;key:Up;key:End;frame;linemarks" % fold, t.path("long.cpp"))
    t.check("past a fold, the bracket that pairs with the cursor's marked", got.split(" | ")[0], "marks 1:10-10=6 84:1-1=6")
    t.check("no grammar, every block: by indentation too", run(t, "command:Fold every block;frame;folddump", t.path("indent.txt")), "folds 3-4 1-4 | rows 1 5 6")
    t.check("nothing to fold: said", t.once("frame;command:Fold every block;frame", t.path("plain.txt"), size="1200x800")[-1], "blit: Nothing to fold in this file")
    # A folded line that is wrapped: how many lines it hides said once, after
    # its end, which is where a click opens it.
    t.write("wrap.lua", BASE + "\nblit.opt.editor.modal = false\nblit.opt.editor.soft_wrap = true\n")
    t.write("wrapped.txt", "long " * 60 + "\n  hidden\n  too\nend\n")

    def wrapped(script):
        out = t.once("frame;%s;frame;%s" % (fold, script), t.path("wrapped.txt"), size="700x400", env={"BLIT_INIT": t.path("wrap.lua")})
        return out[-1]

    t.check("said once", wrapped("linemarks").split(" | notes")[1].split(" | signs")[0], " 1: # 2 lines")
    rows = [int(r.split("@")[1]) for r in wrapped("wrapdump").split(": ")[1].split(" ") if r.startswith("1@")]
    last, past = len(rows), 300 - rows[-1] + 4
    t.check("a click past the end of its text's last row opens it", wrapped("clickat:%d,%d;release;frame;folddump" % (last, past)).split(" | ")[0], "folds none")
    t.check("one in the text of a row above does not", wrapped("clickat:1,%d;release;frame;folddump" % past).split(" | ")[0], "folds 1-3")
    t.check("no grammar: by indentation", run(t, "key:Down;%s;frame;folddump" % fold, t.path("indent.txt")), "folds 1-4 | rows 1 5 6")
    # Vim's moves from fold to fold: zj zk [z ]z, by the tree's folds and by indentation.
    at = lambda keys, f=S: run(t, w + "text:%s;frame;vimdump" % keys, f, init="vim").split(" | ")[2].split(":")[0]
    t.check("zj, thrice; zk back to an end", [at("zj"), at("2zj"), at("3zj"), at("Gzk"), at("G2zk")], ["2", "4", "8", "10", "9"])
    t.check("[z, and out; ]z", [at("4jzj[z"), at("4j[z"), at("4j2[z"), at("3j]z"), at("j2]z")], ["1", "4", "2", "5", "10"])
    t.check("a shut fold is one line, and stays shut", run(t, w + "text:zM;text:Gzk;frame;folddump", S, init="vim").split(" | ")[0] + " " + at("zM;text:Gzk"), "folds 1-10 2-6 4-5 8-9 1")
    t.check("by indentation", [at("zj", t.path("indent.txt")), at("Gzk", t.path("indent.txt")), at("3j[z", t.path("indent.txt"))], ["3", "4", "3"])


def test_the_scroll_bars_marks(t):
    # The scroll bar's marks: where the cursor, the matches and the rest are.
    setup(t)
    S, P = t.path("proj/src/s.cpp"), t.path("proj")
    t.check("the cursor's place, at the top", run(t, "workdir:%s;frame;rulerdump" % P, S), "0:>")
    # (The matches waited for: settle.)
    t.check("Find in this file's matches (the cursor on the first)", run(t, "workdir:%s;frame;key:cmd+F;text:return;frame;settle;frame;rulerdump" % P, S), "3:> 7:f")
    t.check("the cursor near the end", run(t, "workdir:%s;frame;key:cmd+P;text::70;key:Return;frame;rulerdump" % P, S), "60:>")
    t.check("a file shorter than the view: none", run(t, "frame;rulerdump", t.path("plain.txt")), "none")
    t.write("tall.txt", "a\n  tall\n" * 40)
    out = t.once("frame;rulerdump;key:cmd+A;key:Backspace;frame;rulerdump;key:cmd+Z;key:%s;frame;rulerdump" % ("cmd+Up" if t.mac else "cmd+Home"), t.path("tall.txt"), size="1200x800")
    t.check("the text taken out, and put back: the marks back", out[-3:], ["0:>", "none", "0:>"])
    # A line wrapped (Markdown's lines are): the marks at the right edge of
    # each row, not on the line's text where the edge's column would fall
    # on its last row.
    t.write("wrap.md", "# printf(3) - Library Functions Manual\n\n" + "".join("line %d\n" % i for i in range(80)))
    out = [l for l in t.once("frame;rowsdump:2", t.path("wrap.md"), size="700x400") if l.startswith("rows ")]
    t.check("a wrapped line: its text whole, the cursor's mark at the edge", [r.strip() for r in out[-1].split(" |")[1:]] if out else "", ["# printf(3) - Library Functions      #", "Manual"])
