"""A file's preview in place of it (apppreview.cpp): over the file in its own
split, and back with the same key or Esc; the file's tab, cursor, undo and
unsaved text as they were, its view at the preview's place when that was
read on; for everything that has a preview beside its file.

`dump` prints the splits and their tabs (> the keyboard's, * in front);
`viewtop` the first line on show and the cursor's.
"""

import os
import shutil

import notebook

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
SIZE = "1200x800"
HERE = "command:Preview in place of the file (on or off);frame;mdwait;frame"
BESIDE = "command:Preview beside the file;frame;mdwait;frame"


def setup(t):
    t.init(INIT)
    t.write("work/a.md", "# Top\n\n" + "".join("## Part %d\n\nwords of %d\n\n" % (i, i) for i in range(1, 80)))
    t.write("work/s.svg", '<svg xmlns="http://www.w3.org/2000/svg" width="20" height="20"><rect width="20" height="20" fill="red"/></svg>\n')
    t.write("work/g.dot", 'digraph "app" {\n  a -> b;\n}\n')
    t.write("work/j.json", '{"one": [1, 2], "two": {"three": 3}}\n')
    t.write("work/x.txt", "plain\n")
    return t.path("work/a.md")


def out(t, script, *files):
    return t.once(script, *files, size=SIZE)


def last(t, script, *files):
    got = out(t, script, *files)
    return got[-1] if got else ""


def test_markdown(t):
    a = setup(t)
    t.check("in the file's own split, no split made", last(t, HERE + ";dump", a), ">[a.md Preview: a.md*]")
    t.check("drawn there", last(t, HERE + ";mdtop", a), "top 0: Top")
    t.check("the same command: back, the preview gone", last(t, HERE + ";" + HERE + ";dump", a), ">[a.md*]")
    t.check("its key does both", out(t, "keyof:Preview in place of the file;frame;mdwait;dump;keyof:Preview in place of the file;frame;dump", a)[-2:], [">[a.md Preview: a.md*]", ">[a.md*]"])
    t.check("Esc: back", last(t, HERE + ";key:Escape;frame;dump", a), ">[a.md*]")
    t.check("unsaved text shown, and kept with its undo", out(t, "text:New ;frame;" + HERE + ";mdtop;key:Escape;frame;dump;vimdump;key:cmd+z;frame;vimdump", a)[-3:],
            out(t, "text:New ;frame;dump;vimdump;key:cmd+z;frame;vimdump", a)[-3:])


def test_the_place(t):
    a = setup(t)
    t.check("not read on: the view as it was", out(t, "viewtop;" + HERE + ";key:Escape;frame;viewtop", a)[-2:], ["top 1, cursor 1"] * 2)
    got = out(t, HERE + ";" + ";".join(["key:PageDown"] * 3) + ";frame;mdtop;key:Escape;frame;viewtop", a)
    part = int(got[-2].split()[-1])  # "top N: Part P", or "words of P"
    line = int(got[-1].split()[1].rstrip(","))
    t.check("read on: the same lines of the file, its cursor where it was", (part > 3, abs(line - (4 * part - 1)) <= 3, got[-1].endswith("cursor 1")), (True, True, True))
    end = int(last(t, ("key:PageDown;" * 6) + "frame;" + HERE + ";mdtop", a).split()[1].rstrip(":"))
    t.check("opened where the file was", end > 60, True)
    t.check("and back there, untouched", len(set(out(t, ("key:PageDown;" * 6) + "frame;viewtop;" + HERE + ";key:Escape;frame;viewtop", a)[-2:])), 1)


def test_the_others(t):
    setup(t)
    for f, title in (("s.svg", "Preview: s.svg"), ("g.dot", "Diagram: g.dot"), ("j.json", "JSON: j.json")):
        file = t.path("work/" + f)
        wait = ";wait:300;frame;frame"
        t.check(f + ": in place", last(t, HERE + wait + ";dump", file), ">[%s %s*]" % (f, title))
        t.check(f + ": Esc back", last(t, HERE + wait + ";key:Escape;frame;dump", file), ">[%s*]" % f)
        t.check(f + ": with one beside it too", last(t, BESIDE + wait + ";open:%s;frame;" % file + HERE + wait + ";key:Escape;frame;dump", file).count(title.split(": ")[0]), 1)
    x = t.path("work/x.txt")
    t.check("a file with none: said, nothing opened", out(t, HERE + ";dump", x)[-1], ">[x.txt*]")
    t.check("one asked for in vain takes no later tab for its own", last(t, HERE + ";open:%s;frame;" % t.path("work/s.svg") + "key:Escape;frame;dump", x), ">[x.txt s.svg*]")


def test_what_has_none(t):
    # A new file is taken for Markdown; what a tool said, in a tab of its
    # own, is not.
    setup(t)
    t.check("a new file: a preview", "Preview" in last(t, "text:# Hi;" + HERE + ";dump"), True)
    got = out(t, "command:Why did this open?;frame;" + HERE + ";dump", t.path("work/x.txt"))
    t.check("a tab of blit's own words: none, and said", (any("No preview: " in l for l in got), "Preview" in got[-1]), (True, False))


def test_from_one_to_the_other(t):
    a = setup(t)
    t.check("beside, from the one in place", last(t, HERE + ";" + BESIDE + ";dump", a), "H(>[a.md*] | [Preview: a.md*])0.50")
    t.check("in place, with one beside", last(t, BESIDE + ";" + HERE + ";dump", a), "H(>[a.md Preview: a.md*] | [Preview: a.md*])0.50")
    t.check("and back: the one beside stays", last(t, BESIDE + ";" + HERE + ";key:Escape;frame;dump", a), "H(>[a.md*] | [Preview: a.md*])0.50")
    t.check("left by its tab, and gone back to", last(t, HERE + ";command:Go to the previous tab;frame;" + HERE + ";dump", a), ">[a.md Preview: a.md*]")


def test_ones_read_first(t):
    # A notebook, a markup (through its program: read on a thread) and the
    # tables of an FPGA tool's report (one is chosen first).
    setup(t)
    n = t.path("work/n.ipynb")
    notebook.make(n)
    got = t.once("open:%s;mdwait;keyof:Preview beside the file;frame;%s;dump;key:Escape;frame;dump" % (n, HERE), size=SIZE)
    t.check("a notebook, its view beside it shut first", got[-2:], [">[n.ipynb Notebook: n.ipynb*]", ">[n.ipynb*]"])
    shutil.copy(os.path.join(t.here, "reports", "util.rpt"), t.path("work/util.rpt"))
    got = t.once(HERE + ";key:Return;frame;frame;dump;key:Escape;frame;dump", t.path("work/util.rpt"), size=SIZE)
    t.check("a report's table", got[-2:], [">[util.rpt Report: util.rpt \u00b7 Summary*]", ">[util.rpt*]"])
    t.write("bin/rst2html5", "#!/bin/sh\ncat >/dev/null\nprintf '<html><head><title>From rst</title></head><body><p>read</p></body></html>'\n", 0o755)
    env = dict(t.env, PATH=t.path("bin") + ":/usr/bin:/bin")
    got = t.once("command:Preview in place of the file (on or off);settle;frame;frame;dump;key:Escape;frame;dump", t.write("work/x.rst", "Title\n=====\n"), size=SIZE, env=env)
    t.check("reStructuredText", got[-2:], [">[x.rst Docs: From rst*]", ">[x.rst*]"])


def test_presenting(t):
    # Presentation mode's slides are such a preview: its key goes back to the
    # file, no tab left behind; and one in place already is what is presented.
    a = setup(t)
    show = "command:Presentation mode (on or off);frame"
    t.check("from the slides to the file and back", [l for l in out(t, show + ";dump;" + HERE + ";dump;" + HERE + ";dump;" + show + ";dump", a) if l.startswith(">")],
            [">[a.md Preview: a.md*]", ">[a.md*]", ">[a.md Preview: a.md*]", ">[a.md* Preview: a.md]"])
    t.check("in place already", last(t, HERE + ";" + show + ";dump", a), ">[a.md Preview: a.md*]")
    got = out(t, "command:Problems in the drawer;frame;" + show + ";drawerdump;dump;command:Show or hide the drawer;frame;drawerdump", a)
    t.check("the drawer put away for it, and there for its key", got[-3:], ["no drawer", ">[a.md Preview: a.md*]", "Problems | Problems | keyboard | inside"])
