"""Bookmarks (appbookmarks.cpp), the last paste changed for an earlier copy
(appclip.cpp) and macros edited as text (appmacros.cpp).

`bookmarksdump` prints each file with how many bookmarks it has, then its
lines, each with its note in brackets and what it says (> the chosen one).
"""

import os

import remote

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = %s\n"
SIZE = "1200x800"
CODE = "int a;\n\nint f() {\n    return a;\n}\n\nint g() {\n    return 2;\n}\n"
MARK = "command:Bookmark this line\u2026;frame;text:%s;key:Return;frame"


def setup(t, modal=True):
    t.init(INIT % ("true" if modal else "false"))
    t.env["BLIT_STATE_DB"] = t.path("state/state.db")
    t.write("work/a.c", CODE)
    t.write("work/sub/b.c", "one\ntwo\nthree\n")
    return t.path("work/a.c")


def out(t, script, *files, **kw):
    return t.once(script, *files, size=SIZE, cwd=t.path("work"), **kw)


def marks(t, script, *files, **kw):
    # (The first dump: the bookmarks are read on a thread as blit starts, and are here before the script goes on.)
    return ([l for l in out(t, "bookmarksdump;" + script + ";bookmarksdump", *files, **kw) if l.startswith("bookmarks ")] or [""])[-1]


def test_kept_and_followed(t):
    a = setup(t)
    t.check("a line with a note, one without", marks(t, "frame;text:4G;" + MARK % "the answer" + ";text:7G;" + MARK % "", a),
            "bookmarks a.c 2 | 4 [the answer] return a; | >7 [] int g() {")
    t.check("there after a restart", marks(t, "frame", a), "bookmarks a.c 2 | >4 [the answer] return a; | 7 [] int g() {")
    t.check("they move with the text, and one whose line is deleted says so", marks(t, "frame;text:ggOnew;key:Escape;text:8Gdd;frame", a),
            "bookmarks a.c 2 | >5 [the answer] return a; | 8 lost [] int g() {")
    t.check("changes not saved: they are where the file has them", marks(t, "frame", a), "bookmarks a.c 2 | >4 [the answer] return a; | 7 [] int g() {")
    t.check("the line put back by u: its bookmark too", marks(t, "frame;text:7Gdd;frame;text:u;frame", a), "bookmarks a.c 2 | >4 [the answer] return a; | 7 [] int g() {")
    t.check("the line moved by dd and p", marks(t, "frame;text:7GddGp;frame", a), "bookmarks a.c 2 | >4 [the answer] return a; | 9 [] int g() {")
    t.check("edited and saved", marks(t, "frame;text:ggOnew;key:Escape;text::w;key:Return;frame", a), "bookmarks a.c 2 | >5 [the answer] return a; | 8 [] int g() {")
    t.check("the same after a restart", marks(t, "frame", a), "bookmarks a.c 2 | >5 [the answer] return a; | 8 [] int g() {")


def test_changed_outside(t):
    a, other = setup(t), t.write("work/z.txt", "z\n") or t.path("work/z.txt")
    marks(t, "frame;text:4G;" + MARK % "the answer" + ";text:8G;" + MARK % "", a)
    t.write("work/a.c", "// zero\n" + CODE)
    t.check("a file not open is looked at when the list is shown", marks(t, "frame;command:Show Bookmarks;frame;wait:300;frame", other), "bookmarks a.c 2 | >5 [the answer] return a; | 9 [] return 2;")
    t.write("work/a.c", "// one\n// two\n" + CODE.replace("return 2;", "return 2 + 2;"))
    t.check("the file changed while blit was closed: lines above, and the line itself", marks(t, "frame", a), "bookmarks a.c 2 | >6 [the answer] return a; | 10 [] return 2 + 2;")
    b = t.blit(a, size=SIZE, cwd=t.path("work"))
    b("frame;bookmarksdump")
    turned = t.write("turned.c", "int g() {\n    return 2 + 2;\n}\n\nint f() {\n    return a;\n}\n")
    t.check("changed while it is open: the functions the other way round", b("lua:os.rename('%s', '%s');watchwait;frame;bookmarksdump" % (turned, a))[-1], "bookmarks a.c 2 | 2 [] return 2 + 2; | >6 [the answer] return a;")
    b.close()
    t.write("work/a.c", "int g() {\n    return 2 + 2;\n}\n")
    t.check("the line gone from the file: kept, and said", marks(t, "frame", a), "bookmarks a.c 2 | >2 lost [the answer] return a; | 2 [] return 2 + 2;")
    os.remove(a)
    t.check("the file gone", marks(t, "frame;command:Show Bookmarks;frame;wait:300;frame", other).startswith("bookmarks a.c 2 missing | "), True)


def test_renamed(t):
    a = setup(t, modal=False)
    t.write("work/Makefile", "all:\n")  # (what makes work/ the project)
    marks(t, "frame;key:Down;" + MARK % "second", t.write("work/x.txt", "one\ntwo\n"))
    t.check("a file renamed in the side panel: its bookmarks go with it", marks(t, "key:cmd+shift+E;panel;text:x;key:F2;text:y;key:Return;treewait;frame", a), "bookmarks y.txt 1 | >2 [second] two")
    t.check("and are there after a restart", marks(t, "frame", t.path("work/y.txt")), "bookmarks y.txt 1 | >2 [second] two")


def test_on_another_machine(t):
    setup(t)
    there = remote.There(t)
    env = {"BLIT_INIT": there.init}
    here = t.write("here.txt", "here\n")
    try:
        mark = marks(t, "remotewait;frame;key:Down;" + MARK % "far away", there.r + "/notes.txt", env=env)
        t.check("a line of a file there", mark, "bookmarks notes.txt 1 | >2 [far away] world")
        t.write("there/work/notes.txt", "new\nhello\nworld\n")
        got = marks(t, "frame;command:Go to the next bookmark;frame;remotewait;frame;remotewait;frame;statusdump", here, env=env)
        t.check("changed there since: gone to and found", got, "bookmarks notes.txt 1 | >3 [far away] world")
        got = out(t, "frame;command:Go to the next bookmark;frame;remotewait;frame;remotewait;frame;vimdump", here, env=env)
        t.check("the cursor on its line", "3:1" in got[-1], True)
    finally:
        there.end()


def test_the_list(t):
    a, b = setup(t), t.path("work/sub/b.c")
    marks(t, "frame;text:4G;" + MARK % "the answer" + ";text:7G;" + MARK % "", a)
    marks(t, "frame;text:2G;" + MARK % "second", b)
    show = "frame;command:Bookmarks in the drawer;frame"
    t.check("in the drawer, with the keyboard", out(t, show + ";drawerdump", a)[-1], "Bookmarks | Bookmarks | keyboard | inside")
    t.check("Enter opens the one chosen, at its line", out(t, show + ";key:Down;key:Down;key:Return;frame;vimdump", a)[-1], "NORMAL |  | 2:1 | two")
    t.check("e changes its note", marks(t, show + ";key:e;frame;key:cmd+a;text:changed;key:Return;frame", a),
            "bookmarks a.c 2 | >4 [changed] return a; | 7 [] int g() { | b.c 1 | 2 [second] two")
    t.check("d takes it out, u puts it back", [marks(t, show + ";key:d;frame", a), marks(t, show + ";key:d;frame;key:u;frame", a)],
            ["bookmarks a.c 1 | >7 [] int g() { | b.c 1 | 2 [second] two", "bookmarks a.c 1 | >7 [] int g() { | b.c 1 | 2 [second] two"])
    step = "command:Go to the next bookmark;frame;vimdump"
    t.check("the next, on into the next file, and round", [l for l in out(t, "frame;" + ";".join([step] * 3), a) if l.startswith("NORMAL")],
            ["NORMAL |  | 7:1 | int g() {", "NORMAL |  | 2:1 | two", "NORMAL |  | 7:1 | int g() {"])
    t.check("the one before", out(t, "frame;command:Go to the previous bookmark;frame;vimdump", a)[-1], "NORMAL |  | 2:1 | two")
    t.check("a bookmarked line asks for its note again, and is not bookmarked twice", marks(t, "frame;text:7G;" + MARK % "gee", a), "bookmarks a.c 1 | >7 [gee] int g() { | b.c 1 | 2 [second] two")
    t.check("taken from its line", marks(t, "frame;text:7G;command:Remove the bookmark on this line;frame", a), "bookmarks b.c 1 | >2 [second] two")
    t.check("a tab with no file: said", "Only a line of a file" in " ".join(out(t, "frame;command:Bookmark this line\u2026;frame")), True)


def test_paste_cycling(t):
    a = setup(t, modal=False)
    t.write("work/p.py", "aa\nif x:\n    b1\n    b2\n\ndef f():\n        z\n")
    p = t.path("work/p.py")
    text = lambda s: [l for l in out(t, "frame;" + s, p) if not l.startswith("blit: Copy ")][-1]
    # aa copied, then the if's three lines, then z; z pasted at the indented last line's start.
    copies = "key:shift+Right;key:shift+Right;key:cmd+c;key:Down;key:Home;key:shift+Down;key:shift+Down;key:shift+Down;key:cmd+c;key:Down;key:Down;key:End;key:shift+Left;key:cmd+c;key:Right"
    before = ";command:Paste the copy before, in its place"
    t.check("pasted", text(copies + ";key:cmd+v;lsptext"), "aa / if x: /     b1 /     b2 /  / def f(): /         zz / ")
    t.check("the copy before, moved to where the line is indented", text(copies + ";key:cmd+v" + before + ";lsptext"),
            "aa / if x: /     b1 /     b2 /  / def f(): /         zif x: /             b1 /             b2 /  / ")
    t.check("and the one before that", text(copies + ";key:cmd+v" + before * 2 + ";lsptext"), "aa / if x: /     b1 /     b2 /  / def f(): /         zaa / ")
    t.check("the oldest: no further", text(copies + ";key:cmd+v" + before * 3 + ";lsptext"), "aa / if x: /     b1 /     b2 /  / def f(): /         zaa / ")
    t.check("and after: the first again", text(copies + ";key:cmd+v" + before * 2 + ";command:Paste the copy after, in its place" * 2 + ";lsptext"), "aa / if x: /     b1 /     b2 /  / def f(): /         zz / ")
    t.check("one step to undo", text(copies + ";key:cmd+v" + before * 2 + ";key:cmd+z;lsptext"), "aa / if x: /     b1 /     b2 /  / def f(): /         z / ")
    t.check("the keys", text(copies + ";key:cmd+v;key:alt+y;key:alt+y;key:alt+shift+y;key:alt+y;lsptext"), "aa / if x: /     b1 /     b2 /  / def f(): /         zaa / ")
    t.check("something typed since: said, nothing changed", "Nothing was just pasted" in " ".join(out(t, "frame;" + copies + ";key:cmd+v;text:!" + before + ";frame", p)), True)


def test_paste_as_markdown(t):
    setup(t, modal=False)
    t.write("work/p.md", "\n")
    t.write("work/copied.html", "<meta charset='utf-8'><h2>Setup</h2><p>Run <code>make</code>, then see <a href=\"https://example.invalid/a\">the guide</a>.</p><ul><li>one</li><li><b>two</b></li></ul>")
    p, paste = t.path("work/p.md"), "command:Paste as Markdown;lsptext"
    t.check("a copied page's piece as Markdown", out(t, "frame;cliphtml:%s;%s" % (t.path("work/copied.html"), paste), p)[-1],
            "## Setup /  / Run `make`, then see [the guide](https://example.invalid/a). /  / - one / - **two** / ")
    got = out(t, "frame;text:a *b*;key:shift+Home;key:cmd+c;key:End;%s" % paste, p)
    t.check("plain text: as it is, and said", ("no formatting" in " ".join(got), got[-1]), (True, "a *b*a *b* / "))
    got = out(t, "frame;cliphtml:%s;text:x;key:shift+Home;key:cmd+c;key:End;%s" % (t.path("work/copied.html"), paste), p)
    t.check("text copied since: that, not the page before it", got[-1], "xx / ")


def test_paste_cycling_in_vim(t):
    setup(t)
    t.write("work/v.txt", "one two\n    in\nlast\n")
    v = t.path("work/v.txt")
    last = lambda s: out(t, "frame;" + s + ";lsptext", v)[-1]
    t.check("p, then [y: the yank before", last("text:yiwwyiwp[y"), "one tonewo /     in / last / ")
    t.check("and u: one step", last("text:yiwwyiwp[yu"), "one two /     in / last / ")
    t.check("]y goes back", last("text:yiwwyiwp[y]y"), "one ttwowo /     in / last / ")
    t.check("lines, moved to where they go in", last("text:Gyyggyiwjp[y"), "one two /     in /     last / last / ")
    t.check("over a selection", last("text:yiwwyiwGviwp[y"), "one two /     in / one / ")
    t.check("a count before it: so many back", last("text:yiwwyiwGyiwP2[y"), "one two /     in / onelast / ")
    t.check("the history's pick, too", last("text:yiwwyiwGyiwP") + "|" + last("text:yiwwyiwG;command:Show the clipboard history;key:Return;frame;text:[y"), "one two /     in / lastlast / |one two /     in / lastone / ")


def test_macros_as_text(t):
    setup(t)
    t.write("work/m.txt", "a\nb\nc\n")
    m = t.path("work/m.txt")
    record = "frame;text:qaA!;key:Escape;text:jq"
    edit = ";command:Edit a macro\u2026;frame"
    t.check("listed", out(t, record + edit + ";finddump", m)[-1], "pick [] 1 : >@a   A!<Esc>j")
    t.check("in a tab, its keys as text", out(t, record + edit + ";key:Return;frame;lsptext;dump", m)[-2:], ["A!<Esc> / j / ", ">[m.txt Macro @a*]"])
    change = edit + ";key:Return;frame;text:ggf!r?;text::w;key:Return;frame"
    t.check("changed, saved and played", out(t, record + change + ";command:Close the tab;frame;text:@a;lsptext", m)[-1], "a! / b? / c / ")
    bad = " ".join(out(t, record + edit + ";key:Return;frame;text:ggO<Nonsense>;key:Escape;text::w;key:Return;frame;toastdump", m))
    t.check("what is no key: refused, and why", "Macro @a is as it was: " in bad and "Nonsense" in bad, True)
    t.check("none recorded", "No macro is recorded" in " ".join(out(t, "frame" + edit, m)), True)
