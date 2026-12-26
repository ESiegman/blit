"""The Markdown preview: what it draws of tests/markdown/*.md (compared with
the .txt beside each: rows as text), Mermaid diagrams in it, code blocks
in colour, the preview following the file as it is typed in,
Cmd+Shift+V, and pictures on the web (fetched only when the setting says).
"""

import collections
import glob
import os
import re
import shutil
import socket
import struct
import subprocess
import threading
import time

import workbench

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
DARK = INIT + 'blit.opt.theme.dark = "blit-dark"\nblit.opt.theme.light = "blit-dark"\n'
LIGHT = 'blit.opt.theme.dark = "blit-light"; blit.opt.theme.light = "blit-light"'


def setup(t):
    t.init(INIT)


def md(t, name):
    return os.path.join(t.here, "markdown", name)


def once(t, size, script, file, env=None):
    """What a run printed, every line."""
    return t.once(script, file, size=size, env=env)


def run(t, size, file, script=""):
    """What the preview shows, a row a line."""
    return [l for l in once(t, size, "frame;mdpreview;frame;%s;mddump" % script, file) if not l.startswith("[")]


def dump(t, size, file, script=""):
    """The preview's diagrams as laid out."""
    return [l for l in once(t, size, "frame;mdpreview;frame;%s;diagramdump" % script, file) if not l.startswith("[")]


def inks(t, file):
    """Each run of the preview's rows in its colour, in blit-dark whatever the system's appearance is."""
    return once(t, "1600x1100", "frame;mdpreview;frame;mdwait;mdinks", file, env={"BLIT_INIT": t.write("dark.lua", DARK)})


def looks(t, file, lua=""):
    """Each run with its colour and style (mdlooks), with lua after the settings."""
    return once(t, "1600x1100", "frame;mdpreview;frame;mdwait;mdlooks", file, env={"BLIT_INIT": t.write("looks.lua", DARK + lua + "\n")})


def count(lines, pat):
    """grep -c: how many lines have the pattern."""
    return sum(1 for l in lines if re.search(pat, l))


def pictures(lines):
    """A diagram's picture as the one row "picture: diagram" (its name and its
    size come from the font and the colours), the rows it covers as one."""
    out, skip = [], False
    for l in lines:
        if l.startswith("picture: diagram:"):
            if skip:
                out.append("")
            out.append("picture: diagram")
            skip = True
            continue
        if skip and l == "":
            continue
        if skip:
            out.append("")
        skip = False
        out.append(l)
    return out


def sed_range(lines, start, end):
    """sed -n '/START/,/END/p': from a line START matches to the next END matches (looked for from the line after), again for each START after."""
    out, inside = [], False
    for l in lines:
        if inside:
            out.append(l)
            inside = not end(l)
        elif start(l):
            out.append(l)
            inside = True
    return out


def limited(t, secs, size, script, file):
    """What a run printed, if it ended within secs seconds (else it is killed, as
    timeout(1) did, and none): a limit for what must not hang, not a wait.
    The limit is the preview's: the script's first frame (the file opened, its
    text coloured by the editor's syntax thread, which a frame waits for) comes
    before it, as blit's start does. (Colouring half a megabyte of marks on a
    line took most of the time, 1 to 2 s here and past 10 s on a busy CI
    machine, while the preview took a tenth of a second.)"""
    b = t.blit(file, size=size)
    first, _, rest = script.partition(";")
    assert first == "frame", script
    try:
        opened = b._send({"script": first})
    except Exception:
        b.close()
        return []
    timer = threading.Timer(secs * t.slowdown, b.proc.kill)
    timer.start()
    try:
        a = b._send({"script": rest})
        return b.started + opened.get("log", []) + opened.get("out", []) + a.get("log", []) + a.get("out", [])
    except Exception:
        return []
    finally:
        timer.cancel()
        b.close()


def test_drawn(t):
    setup(t)
    for f in ("sample", "edge", "diagrams", "code", "alerts", "notes", "headings", "tables", "html", "defs", "lists"):
        size = "3600x1100" if f in ("sample", "diagrams") else "1600x1100"
        got = "\n".join(pictures(run(t, size, md(t, f + ".md")))).rstrip("\n")
        with open(md(t, f + ".txt")) as fh:
            want = fh.read().rstrip("\n")
        t.check("%s.md drawn" % f, got, want)


def test_alerts(t):
    # Alerts: each kind's bar and title in a colour of its own (the theme's
    # blue, green, purple, yellow and its errors'), what it says in the text's
    # colour (a quote's is quieter), one inside another in its own.
    setup(t)
    lines = inks(t, md(t, "alerts.md"))
    got = "".join(re.sub(r" *$", "", l) + " " for l in lines if re.search(r"\](Note|Tip|Important|Warning|Caution|Risks\.|A plain quote.*)$", l))
    t.check(
        "alerts: a bar and a title in each kind's colour",
        got,
        "[#61afef]▎ [#7f848e]A plain quote stays a quote. [#61afef]▌ [#61afef]Note [#98c379]▌ [#98c379]Tip [#c678dd]▌ [#c678dd]Important [#e5c07b]▌ [#e5c07b]Warning [#e06c75]▌ [#e06c75]Caution [#e06c75]▌ [#dbdedb]Risks. [#e06c75]▌ [#61afef]▌ [#61afef]Note [#61afef]• [#98c379]▌ [#98c379]Tip ",
    )


def levels(lines):
    return "".join(l + " " for l in lines if re.search(r"\](One|Two|Three|Four|Five|Six)$", l))


def test_headings(t):
    # Headings: every level its own. The built-in themes name one colour for
    # all headings: the first level has it, the levels under it other colours
    # of the theme's (the fourth to sixth one between them), bold, the fifth
    # slanted too and the sixth only slanted; a heavy line in the first
    # level's colour under it, a quiet light one under the second. In the
    # light theme too. A level the theme names a colour for has that; a
    # colour a level above has is not taken again.
    setup(t)
    lines = looks(t, md(t, "headings.md"))
    t.check("headings: each level its own colour or style", levels(lines), "[#e06c75 b]One [#61afef b]Two [#e5c07b b]Three [#c678dd b]Four [#c678dd bi]Five [#c678dd i]Six ")
    # (The colour and the line's first character.)
    found = [m.group(1) for m in (re.match(r"^(\[#[0-9a-f]*\](━|─))", l) for l in lines) if m]
    got = "".join(" %d %s," % (found.count(k), k) for k in sorted(set(found), key=lambda s: s.encode()))
    t.check("headings: a heavy line under the first level in its colour, a light quiet one under the second", got, " 4 [#7f848e]─, 3 [#e06c75]━,")
    t.check("headings: emphasis and code in one", str(count(lines, r"^\[#c678dd b\]Four with \[#c678dd bi\]emphasis\[#c678dd b\] and \[#98c379 b t1\]code$")), "1")
    t.check("headings: in the light theme", levels(looks(t, md(t, "headings.md"), LIGHT)), "[#ca3c2c b]One [#325cc0 b]Two [#a87b00 b]Three [#a626a4 b]Four [#a626a4 bi]Five [#a626a4 i]Six ")
    got = levels(looks(t, md(t, "headings.md"), 'blit.opt.themes["blit-dark"] = { syntax = { ["markup.heading"] = "#61afef", ["markup.heading.3"] = "#00ff00" } }'))
    t.check("headings: a level's own colour from the theme; one a level above has, not again", got, "[#61afef b]One [#e5c07b b]Two [#00ff00 b]Three [#c678dd b]Four [#c678dd bi]Five [#c678dd i]Six ")


def test_tables(t):
    # Tables: their lines in the quiet muted colour (not an accent's), the
    # header's tint one band from the first line to the last (the lines
    # between its cells tinted too, the outer ones not), body rows plain.
    setup(t)
    lines = looks(t, md(t, "tables.md"))
    a = count(lines, r"^\[#7f848e\]│\[#dbdedb t2\] \[#dbdedb b t2\]Name\[#dbdedb t2\]      \[#7f848e t2\]│\[#dbdedb t2\] \[#dbdedb b t2\]Size\[#dbdedb t2\] \[#7f848e t2\]│\[#dbdedb t2\]  \[#dbdedb b t2\]Kind\[#dbdedb t2\]  \[#7f848e\]│$")
    b = count([l for l in lines if re.search(r"^\[#[0-9a-f]*\](┌|├|└)", l)], r"^(?!\[#7f848e\])")
    c = count([l for l in lines if "│" in l], r"t2.*main.cpp")
    t.check("tables: quiet lines, the header's tint one band", "%d,%d,%d" % (a, b, c), "1,0,0")


def said(lines):
    """Rows as one line of words: a formula drawn takes as many cells as the
    font makes it, so where the lines break is not compared, nor its size."""
    return re.sub(r"\s+", " ", "".join(re.sub(r"(math: .*) \d+x\d+$", r"\1 ;", l) + "\n" for l in lines)).strip()


def test_math(t):
    # Math: drawn, each formula said as its Unicode text (the test's rows);
    # what cannot be drawn (\unknown) is that text, slanted, in the text's
    # colour (in a quote, in the quote's).
    setup(t)
    with open(md(t, "math.txt")) as fh:
        want = fh.read()
    t.check("math.md drawn", said(run(t, "1600x1100", md(t, "math.md"))), said(want.split("\n")))
    f = t.write("text.md", "So $\\unknown x^2$ is.\n\n$$\\unknown = 1$$\n\n> $$\nE = \\unknown\n> $$\n")
    lines = looks(t, f)
    got = "%d,%d,%d" % (
        count(lines, r"^\[#dbdedb\]So \[#dbdedb i\]\\unknown x²\[#dbdedb\] is\.$"),
        count(lines, r"^\[#dbdedb\]  *\[#dbdedb i\]\\unknown = 1$"),
        count(lines, r"▎ \[#dbdedb\]  *\[#7f848e i\]E = \\unknown$"),
    )
    t.check("math that cannot be drawn: its text, slanted, display math in the middle", got, "1,1,1")


def coloured(t, file, script, lua, *colours):
    """How many pixels of the window are of each colour exactly (its red, green and blue)."""
    shot = t.path("math.bmp")
    once(t, "700x500", script + ";frame;shotnow:" + shot, file, env={"BLIT_INIT": t.write("math.lua", DARK + lua + "\n")})
    with open(shot, "rb") as f:
        data = f.read()
    off, = struct.unpack_from("<I", data, 10)
    step = struct.unpack_from("<H", data, 28)[0] // 8
    seen = collections.Counter(data[k: k + 3] for k in range(off, len(data) - 2, step))
    return [seen[bytes((b, g, r))] for r, g, b in colours]


def test_math_drawn(t):
    # Drawn in the theme's text colour, dark and light, and in one of its
    # own: a block an em or more each way (\rule), which no text has.
    setup(t)
    f = t.write("block.md", "$$\\rule{4em}{3em} \\color{red} \\rule{4em}{3em}$$\n")
    show = "frame;mdpreview;frame;mdwait"
    for name, lua, ink in (("dark", "", (0xDB, 0xDE, 0xDB)), ("light", LIGHT, (0x1A, 0x1A, 0x1C))):
        got = coloured(t, f, show, lua, ink, (255, 0, 0))
        t.check("math in the text's colour and one of its own, in the %s theme" % name, [n > 1500 for n in got] + [got], [True, True] + [got])
    # Typed in: the preview follows it.
    out = run(t, "1200x800", t.write("typed.md", "$$x$$\n"), "key:Right;key:Right;text:y+;frame;mdwait;")
    t.check("math typed in", said(out), "math: y+x ;")


def test_math_hover(t):
    # The mouse resting on a formula in the file, or Cmd+I in it: it drawn in
    # a box, with no language server; one that cannot be drawn as its text,
    # and why; on words, nothing.
    setup(t)
    f = t.write("hover.md", "The $x^2$ of it, `$a$`.\n\n$$\n\\frac{a}{b}\n$$\n\nNot $\\foo x$ or $\\sqrt{y$.\n")

    def hover(script):
        return re.sub(r" \d+x\d+", "", once(t, "1200x800", "frame;%s;frame;hoverdump:text" % script, f)[-1])

    t.check("Cmd+I in a formula", hover("key:Right;" * 6 + "key:cmd+I"), "math: x²")
    t.check("on its last $ too", hover("key:Right;" * 8 + "key:cmd+I"), "math: x²")
    t.check("in display math, on any of its lines", hover("key:Down;key:Down;key:Down;key:Right;key:cmd+I"), "math: a/b")
    t.check("one with a command it does not know: its text, and why", hover("key:Down;" * 6 + "key:Right;" * 6 + "key:cmd+I"), "\\foo x / Shown as text: \\foo is not a command blit knows")
    t.check("one with a brace left open", hover("key:Down;" * 6 + "key:Right;" * 18 + "key:cmd+I").split("Shown as text: ")[-1], "a { with no }")
    t.check("the mouse resting on one", hover("mouse:@0,6;wait:900"), "math: x²")
    t.check("and on a word beside it", hover("mouse:@0,1;wait:900"), "no hover")
    t.check("code is not math", hover("mouse:@0,20;wait:900"), "no hover")
    # The box has the formula's pixels in it: the text's colour, in a block.
    f = t.write("block.md", "$\\rule{4em}{3em}$\n")
    got = coloured(t, f, "frame;key:Right;key:cmd+I;frame", "", (0xDB, 0xDE, 0xDB))
    t.check("drawn in the box", [got[0] > 1500, got], [True, got])


def test_inline_html(t):
    # Inline HTML: <kbd> a key on the code's tone, <mark> and ==text== on a
    # highlighter's, <u> underlined, <s> struck and quiet, <sup> raised, <a
    # href> a link; <details> open, its summary after a marker, what it holds
    # indented; <h1 align="center"> a heading in the middle.
    setup(t)
    lines = looks(t, md(t, "html.md"))
    pats = [
        r"^\[#dbdedb\]Press \[#dbdedb t1\][^\[]*Cmd[^\[]*\[#dbdedb\]\+\[#dbdedb t1\][^\[]*Shift",
        r"\[#dbdedb\] and \[#dbdedb t5\]highlighted too\[#dbdedb\], but a == b is not\.$",
        r"\[#dbdedb u\]Underlined\[#dbdedb\], \[#dbdedb u\]inserted\[#dbdedb\], \[#7f848e s\]struck",
        r"\[#61afef >https://example.com/docs\]link",
        r"^\[#61afef\]▾ \[#dbdedb b\]More about it$",
        r"^\[#dbdedb\]  \[#dbdedb\]What it holds",
        r"^\[#dbdedb\]  *\[#e06c75 b\]blit$",
    ]
    t.check("inline HTML: keys, highlights, underlines, links, details, a heading in the middle", ",".join(str(count(lines, p)) for p in pats), "1,1,1,1,1,1,1")


def test_definition_lists(t):
    # Definition lists: the term bold, its definitions indented under it,
    # numbered quietly when there are more than one.
    setup(t)
    lines = looks(t, md(t, "defs.md"))
    pats = [r"^\[#dbdedb b\]Apple$", r"^\[#7f848e\] 1\. \[#dbdedb\]A fruit", r"^\[#7f848e\] 2\. \[#dbdedb\]A company", r"^\[#dbdedb b\]Orange$", r"^\[#dbdedb\]    \[#dbdedb\]A citrus fruit\.$"]
    t.check("definition lists: terms bold, definitions under them", ",".join(str(count(lines, p)) for p in pats), "1,1,1,1,1")


def test_task_lists(t):
    # Task lists: an open task's square quiet, a done one's crossed square in
    # the accent and its text quiet; in the light theme too.
    setup(t)
    lines = looks(t, md(t, "lists.md"))
    t.check("task lists: their squares in both themes (dark)", "".join(l + "," for l in lines[2:4]), "[#7f848e]□ [#dbdedb]to do,[#61afef]⊠ [#7f848e]done,")
    lines = looks(t, md(t, "lists.md"), LIGHT)
    t.check("task lists: their squares in both themes (light)", "".join(l + "," for l in lines[2:4]), "[#75777e]□ [#1a1a1c]to do,[#325cc0]⊠ [#75777e]done,")


def test_footnotes(t):
    # Footnotes: a mark is a link to its text at the end, the row that text
    # starts on is named for it, and the mark after the text is a link back;
    # one nothing refers to is not drawn (as on GitHub). A click on a mark puts its text
    # on show (it was not), a click on the mark after the text puts the row
    # that first referred to it at the top.
    setup(t)
    lines = looks(t, md(t, "notes.md"))
    pats = [r"footnote\[#61afef >#fn-1\]¹\[#dbdedb\]\. A", r"^#fn-1 \[#61afef\]1\. \[#dbdedb\]My reference", r"\[#61afef >#fnref-1\]↩$", r"Never referred to", r"fn-5"]
    t.check("footnotes: marks that go to their text, text that goes back", ",".join(str(count(lines, p)) for p in pats), "1,1,1,0,0")
    text = "First[^a] words.\n\n"
    for i in range(80):
        if i == 40:
            text += "Second[^b] words.\n\n"
        text += "Line %d.\n\n" % i
    text += "[^b]: The second.\n\n[^a]: The first.\n"
    notes = t.write("notes.md", text)
    out = once(t, "1600x1100", "frame;mdpreview;frame;mdwait;frame;mdtop;mdclick:#fnref-2;mdclick:#fn-1;frame;mdtop;mdclick:#fnref-2;frame;mdtop;mdclick:#fn-2;frame;mdtop;mdclick:#fnref-1;frame;mdtop", notes)
    got = "".join(re.sub(r"^top 1[0-9][0-9]: Line.*", "down at its text", l) + "|" for l in out if not l.startswith("["))
    t.check(
        "a click on a footnote's mark shows its text; on the mark after the text, the row that referred to it",
        got,
        "top 0: First¹ words.|mdclick: no such link on show|down at its text|top 82: Second² words.|down at its text|top 0: First¹ words.|",
    )


def layout_problems(lines):
    """What is wrong in a diagram's layout (diagramdump): an edge not drawn,
    two nodes over each other, a label over a node, how many at a relation's
    end (a label named A:word) over another label or with a line through it,
    an edge that does not end on its nodes or that passes through another
    node (or a subgraph neither end is in, or under a subgraph's title), a
    subgraph partly over another; a line each, nothing when all is well."""
    out = []
    st = {"d": "", "want": "", "boxes": [], "edges": []}

    def word(b):
        return b[0] == "label" and ":" in b[1] and "->" not in b[1]

    def apart(i, j):
        return i[2] + i[4] <= j[2] or j[2] + j[4] <= i[2] or i[3] + i[5] <= j[3] or j[3] + j[5] <= i[3]

    def within(o, i):
        return i[2] >= o[2] and i[3] >= o[3] and i[2] + i[4] <= o[2] + o[4] and i[3] + i[5] <= o[3] + o[5]

    def named(name):
        for b in st["boxes"]:
            if b[0] not in ("label", "title") and b[1] == name:
                return b
        return None

    def holds(o, name):
        # (A box flush with a side of its subgraph, as the periods of a timeline
        # are with their section, is in it: the dump rounds to a tenth.)
        j = named(name)
        if j is None:
            return False
        return j[2] >= o[2] - 0.2 and j[3] >= o[3] - 0.2 and j[2] + j[4] <= o[2] + o[4] + 0.2 and j[3] + j[5] <= o[3] + o[5] + 0.2

    def on(name, pt):
        j = named(name)
        if j is None:
            return False
        x, y = pt
        return j[2] - 1 <= x <= j[2] + j[4] + 1 and j[3] - 1 <= y <= j[3] + j[5] + 1

    def inside(b, x, y, m):
        return x > b[2] + m and x < b[2] + b[4] - m and y > b[3] + m and y < b[3] + b[5] - m

    def flush():
        d, boxes, edges = st["d"], st["boxes"], st["edges"]
        if st["want"] != "" and float(len(edges)) != float(st["want"]):
            out.append("%s: %s edges, %d drawn" % (d, st["want"], len(edges)))
        st["want"] = ""
        for a in range(len(boxes)):
            for b in range(a + 1, len(boxes)):
                i, j = boxes[a], boxes[b]
                if i[0] == "label" and j[0] == "label" and not word(i) and not word(j):
                    continue
                if i[0] == "cluster" or j[0] == "cluster":
                    if i[0] == "cluster" and j[0] == "cluster" and not apart(i, j) and not within(i, j) and not within(j, i):
                        out.append("%s: subgraphs %s and %s overlap" % (d, i[1], j[1]))
                    continue
                if not apart(i, j):
                    out.append("%s: %s %s and %s %s overlap" % (d, i[0], i[1], j[0], j[1]))
        for ef, et, p in edges:
            k = len(p)
            if k == 0:
                p, k = [(0.0, 0.0)], 1  # (as awk takes a point that is not there)
            for i in boxes:
                if not word(i):
                    continue
                hit = False
                for q in range(k - 1):
                    (ax, ay), (bx, by) = p[q], p[q + 1]
                    for s in range(9):
                        f = s * 0.125
                        if inside(i, ax + (bx - ax) * f, ay + (by - ay) * f, 1):
                            out.append("%s: edge %s to %s passes through %s" % (d, ef, et, i[1]))
                            hit = True
                            break
                    if hit:
                        break
            if not on(ef, p[0]) or not on(et, p[k - 1]):
                out.append("%s: edge %s to %s does not end on its nodes" % (d, ef, et))
            if ef == et:
                continue
            hit = False
            for q in range(1, k - 1):
                x, y = p[q]
                for i in boxes:
                    if i[0] == "node" and i[1] != ef and i[1] != et and inside(i, x, y, 2):
                        out.append("%s: edge %s to %s passes through %s" % (d, ef, et, i[1]))
                        hit = True
                        break
                if hit:
                    break
            # (nor under the title of a subgraph, which hid it)
            for i in boxes:
                if i[0] != "title":
                    continue
                for q in range(1, k - 1):
                    if inside(i, p[q][0], p[q][1], 1):
                        out.append("%s: edge %s to %s passes under the title of %s" % (d, ef, et, i[1]))
                        break
            # (and through no subgraph it has nothing to do with)
            for i in boxes:
                if i[0] != "cluster" or i[1] == ef or i[1] == et or holds(i, ef) or holds(i, et):
                    continue
                for q in range(1, k - 1):
                    if inside(i, p[q][0], p[q][1], 2):
                        out.append("%s: edge %s to %s passes through subgraph %s" % (d, ef, et, i[1]))
                        break
        st["boxes"], st["edges"] = [], []

    def point(s):
        x, y = s.split(",")[:2]
        return (float(x), float(y))

    for l in lines:
        f = l.split()
        if l.startswith("diagram "):
            flush()
            st["d"] = "%s %s" % (f[0], f[1] if len(f) > 1 else "")
        elif l.startswith("edges "):
            st["want"] = f[1] if len(f) > 1 else ""
        elif re.match(r"^(node|cluster|label|title) ", l):
            st["boxes"].append((f[0], f[1], float(f[-4]), float(f[-3]), float(f[-2]), float(f[-1])))
        elif l.startswith("edge "):
            st["edges"].append((f[1], f[2], [point(s) for s in f[3:]]))
    flush()
    return "\n".join(out)


def laid(lines):
    return count(lines, r"^diagram [0-9]* [0-9]*x[0-9]*$")


def test_diagrams_laid_out(t):
    # Flowcharts, state diagrams, sequence diagrams and pies are pictures, one
    # for each; their layouts are clean, wide and narrow (in a sequence
    # diagram, each participant's lifeline is a "cluster" its messages end on);
    # a mistake shows the code under what it is.
    setup(t)
    for f in ("diagrams", "layout", "sequence"):
        for size in ("3600x1100", "1200x1100"):
            layout = dump(t, size, md(t, f + ".md"))
            t.check("%s.md at %s: laid out with nothing over anything" % (f, size), layout_problems(layout), "")
            got = "%d %d" % (laid(layout), count(run(t, size, md(t, f + ".md")), r"^picture: diagram:"))
            want = {"diagrams": "5 5", "layout": "10 10"}.get(f, "6 6")
            t.check("%s.md at %s: a picture for each diagram laid out" % (f, size), got, want)


def test_class_diagrams(t):
    # Class diagrams and entity relationship diagrams too: clean, wide and
    # narrow (how many at a relation's end, as labels, clear of every box);
    # each relation from its first class (or entity) to its second; a
    # picture for each.
    setup(t)
    for size in ("3600x1100", "1200x1100"):
        layout = dump(t, size, md(t, "classes.md"))
        t.check("classes.md at %s: laid out with nothing over anything" % size, layout_problems(layout), "")
        n, c, d = {}, {}, ""
        for l in layout:
            f = l.split()
            if l.startswith("diagram "):
                d = f[1] if len(f) > 1 else ""
            if l.startswith("edge "):
                n[d] = n.get(d, 0) + 1
            if re.match(r"^label [^ ]*:", l) and not re.match(r"^label [^ ]*->", l):
                c[d] = c.get(d, 0) + 1
        got = "".join("%d:%d,%d " % (i, n.get(str(i), 0), c.get(str(i), 0)) for i in range(1, 8))
        t.check("classes.md at %s: relations and their ends' words" % size, got, "1:3,0 2:8,0 3:7,6 4:4,0 5:4,0 6:4,0 7:15,14 ")
        got = "".join(" ".join(l.split(" ")[:3]) + "," for l in layout if re.match(r"^edge (Customer Ticket|CUSTOMER ORDER|p a|Square Drawable) ", l))
        t.check("classes.md at %s: relations from the first named to the second" % size, got, "edge Customer Ticket,edge Square Drawable,edge CUSTOMER ORDER,edge p a,")
        got = "%d %d" % (laid(layout), count(run(t, size, md(t, "classes.md")), r"^picture: diagram:"))
        t.check("classes.md at %s: a picture for each diagram laid out" % size, got, "7 7")


def test_the_same_pixels_everywhere(t):
    # The same pixels on every system: the diagrams' code calls none of the
    # maths library's functions whose last bit may differ from one system's to
    # another's (hypot, sin, pow...; sqrt is exact everywhere, and the
    # rasterizer has a sine and cosine of its own).
    pat = re.compile(r"std::(hypot|sin|cos|tan|asin|acos|atan2?|pow|exp|log|log2|log10|cbrt|erf)\(|[^_a-z](hypotf?|sinf|cosf|atan2f?|powf|expf|logf)\(")
    found = []
    for name in ("diagram", "flowchart", "raster", "mathdraw", "classdiagram", "gantt", "mindmap", "sequence", "pie", "diagramlang", "plantumlplan", "d2"):
        path = os.path.join(t.here, "..", "src", "editor", name + ".cpp")
        with open(path, encoding="utf-8", errors="replace") as f:
            for k, l in enumerate(f, 1):
                l = l.rstrip("\n")
                if pat.search(l) and "raster_sincos" not in l:
                    found.append("%s:%d:%s" % (path, k, l))
    t.check("diagrams: no maths whose results differ between systems", "\n".join(found), "")


GROWN = "frame;mdpreview;frame;mdwait;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:End;text: & a1;frame;mdwait;text: & a2;frame;mdwait;text: & a3;frame;mdwait"


def grown_run(t, args=()):
    """layout.md typed in, a picture more each time, the shot taken: its exit code, whether the shot is there, and what it printed."""
    g = t.path("grown.md")
    shutil.copy(md(t, "layout.md"), g)
    shot = t.path("grown.bmp")
    if os.path.exists(shot):
        os.remove(shot)
    b = t.blit(g, size="3600x1100", args=args)
    a = b._send({"script": GROWN + ";shotnow:" + shot})
    b.close()
    printed = b.started + a.get("log", []) + a.get("out", [])
    return b.proc.returncode, os.path.isfile(shot) and os.path.getsize(shot) > 0, printed


def test_typing_in_diagrams(t):
    # Typing elsewhere in the file lays no diagram out again (the worker keeps
    # them); typing in one lays out only that one.
    setup(t)
    typed = t.path("typed.md")
    shutil.copy(md(t, "layout.md"), typed)
    lines = dump(t, "3600x1100", typed, "mdwait;key:ctrl+Home;text:# Typed;key:Return;frame;mdwait;text:more;frame;mdwait")
    t.check("typing elsewhere: each diagram laid out once", lines[0] if lines else "", "laid out 10")
    lines = dump(t, "3600x1100", typed, "mdwait;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:End;text: & a1;frame;mdwait")
    t.check("typing in the first diagram: that one laid out again", lines[0] if lines else "", "laid out 11")
    # Each version of a diagram typed in is a picture of its own: those no
    # preview shows any more are let go of at once (they held megabytes on the
    # GPU each, for a minute).
    lines = dump(t, "3600x1100", typed, "mdwait;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:End;text: & a1;frame;mdwait;text: & a2;frame;mdwait;text: & a3;frame;mdwait")
    t.check("typing in a diagram: the pictures of its old versions let go of", "\n".join(l for l in lines if l.startswith("kept ")), "kept 10")
    # Frames that draw more than those before (the preview's pictures coming
    # in, a diagram typed in made again) are drawn, and the shot taken: the GPU
    # reads only memory that is there. (Vulkan: a frame's uniforms, made larger,
    # came back with the old buffer's handle, so its descriptor set was not
    # written again and pointed at the freed memory, and the AMD card faulted
    # and lost the device, Nov 2026.) Where Vulkan's validation layers are
    # installed, the same under them, which find nothing to say.
    code, shot, printed = grown_run(t)
    lost = count(printed, r"(?i)gpuvm|context is lost|device lost|blit: vulkan")
    t.check("frames drawing more and more pictures: all drawn, the GPU never lost", "%s %s %d" % (code, "shot" if shot else "", lost), "0 shot 0")
    layers = glob.glob("/usr/share/vulkan/explicit_layer.d/*khronos_validation*") + glob.glob("/etc/vulkan/explicit_layer.d/*khronos_validation*")
    if not t.mac and layers:
        code, shot, printed = grown_run(t, args=("--debug-gpu",))
        t.check("the same under Vulkan's validation layers: nothing said", "%s %d" % (code, count(printed, r"^blit: vulkan")), "0 0")


def test_a_flowchart_drawn_down(t):
    # A flowchart too wide across for the view is drawn down instead: wide, its
    # nodes in a row; narrow, one under another.
    setup(t)
    for size in ("3600x1100", "1600x1100"):
        rows = set()
        for l in dump(t, size, md(t, "diagrams.md")):
            if l.startswith("diagram 2"):
                break
            if l.startswith("node "):
                f = l.split()
                rows.add("%.0f" % (float(f[-3]) + float(f[-1]) / 2))
        want = "1" if size == "3600x1100" else "5"
        t.check("a flowchart LR at %s: its nodes in %s rows" % (size, want), str(len(rows)), want)


def test_plans(t):
    # Gantt charts, mindmaps and timelines are pictures too, laid out cleanly
    # wide and narrow: no bars, nodes, labels or sections over each other, a
    # mindmap's branches and a timeline's joins ending on their nodes and
    # passing through no other; a mistake (a task after one there is not)
    # shows the code under its line.
    setup(t)
    for size in ("3600x1100", "1200x1100"):
        layout = dump(t, size, md(t, "plans.md"))
        t.check("plans.md at %s: laid out with nothing over anything" % size, layout_problems(layout), "")
        got = "%d,%d,%d,%d" % (laid(layout), count(layout, r"^diagram 7 error: line 4: no task nowhere to come after$"), count(layout, r"^edge "), count(layout, r"^node "))
        t.check("plans.md at %s: six laid out (with their branches and joins), one mistake" % size, got, "6,1,31,63")
        lines = run(t, size, md(t, "plans.md"))
        t.check("plans.md at %s: a picture for each, the mistake's code under it" % size, "%d,%d" % (count(lines, r"^picture: diagram:"), count(lines, r"mermaid: line 4: no task nowhere")), "6,1")


WAVEDROM = """# Transfer

```wavedrom
{ signal: [
  { name: "clk",  wave: "p.....|..." },
  { name: "dat",  wave: "x.345x|=.x", data: ["head", "body", "tail", "data"] },
  { name: "req",  wave: "0.1..0|1.0" },
  {},
  ['bus',
    { name: 'ack',  wave: "1.....|01.", },  // a comma after the last
  ],
], head: {text: 'A transfer'} }
```

```wavedrom
{ signal: [ { name: "a", wave: "01" ] }
```
"""


def test_wavedrom(t):
    # WaveDrom's timing diagrams, in a ```wavedrom fence: its JSON as
    # WaveDrom's examples write it (keys bare, strings in single quotes,
    # comments, a comma after the last), a row a signal, a gap ({}), a
    # group's name over its rows, each value's box; one that does not read
    # said under its code.
    f = t.write("wd.md", WAVEDROM)
    layout = dump(t, "1600x1100", f)
    for what, pat in (
        ("a row a signal", r"^node clk "), ("a value's box, its text from data", r"^label data "), ("the gap", r"^node \(gap\) "),
        ("the group, over its rows", r"^cluster bus "), ("set in under it", r"^node ack "),
    ):
        t.check("WaveDrom: " + what, count(layout, pat), 1)
    t.check("WaveDrom: the one whose JSON does not read", count(layout, r"^diagram 2 error: not WaveJSON"), 1)
    lines = run(t, "1600x1100", f)
    t.check("WaveDrom: a picture, and the mistake under its code", "%d,%d" % (count(lines, r"^picture: diagram:"), count(lines, r"wavedrom: not WaveJSON")), "1,1")


def tab(t, size, file, edit="", keys=""):
    """A file's diagram tab beside it (Graphviz's, a block design's), as
    painted: `edit` typed into the file first, `keys` into the tab."""
    script = "frame;mdpreview;frame;diagramwait;%s;frame;diagramwait;command:Go to the split on the right;frame;%s;frame;diagramwait;diagramtab" % (edit, keys)
    return [l for l in once(t, size, script, file) if not l.startswith("[")]


def test_dot(t):
    # Graphviz's DOT (.dot, .gv): drawn by blit in a diagram tab beside it
    # (not the Markdown preview), the flowchart it says, its nodes, edges (a
    # label on one) and a cluster as a subgraph; not a graph, said so.
    setup(t)
    g = t.write("deps.dot", 'digraph "app" {\n  rankdir=LR;\n  node [shape=box];\n  // CMake --graphviz\n  "app" -> "core" [label="links"];\n  "app" -> "SDL3";\n  subgraph cluster_t { label="third"; "SDL3"; }\n}\n')
    layout = tab(t, "1600x1100", g)
    got = "%s, nodes %s, %d edges, %d label, %d cluster" % (" ".join(l for l in layout if l.startswith(("tab ", "follows "))), " ".join(sorted(l.split()[1] for l in layout if l.startswith("node "))),
                                                        count(layout, r"^edge "), count(layout, r"^label "), count(layout, r"^cluster "))
    t.check("a DOT graph drawn as a flowchart, in a diagram tab following its file", got, "tab Diagram: deps.dot follows its file, nodes n0 n1 n2, 2 edges, 1 label, 1 cluster")
    t.check("painted", count(layout, r"^diagram painted$"), 1)
    # Its nodes chosen (j), each at the line that first names it.
    t.check("a node chosen, its line", [l for l in tab(t, "1600x1100", g, keys="key:j") if l.startswith("> ")], ["> n1: core (deps.dot:5)"])
    # Edited: painted again (a node more).
    again = tab(t, "1600x1100", g, edit='key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Home;text:app -> zlib;key:Return')
    t.check("edited: painted again", sorted(l.split()[1] for l in again if l.startswith("node ")), ["n0", "n1", "n2", "n3"])
    bad = t.write("bad.gv", "hello\n")
    t.check("not a graph: why", "said" if any(l.startswith("why ") and "not a DOT graph" in l for l in tab(t, "1600x1100", bad)) else tab(t, "1600x1100", bad), "said")


def fenced(t):
    """tests/diagrams' files, each in a Markdown fence of its language."""
    folder, out, names = os.path.join(t.here, "diagrams"), [], []
    for f in sorted(os.listdir(folder)):
        word = {"puml": "plantuml", "d2": "d2", "c4": "c4", "mmd": "mermaid"}[f.rsplit(".", 1)[1]]
        with open(os.path.join(folder, f), encoding="utf-8") as fh:
            out.append("%s:\n\n```%s\n%s```\n" % (f, word, fh.read()))
        names.append(f)
    return names, out


def test_diagram_languages(t):
    # PlantUML, D2 and C4 in Markdown fences: every kind a picture, its layout
    # clean; what is not drawn said under it, at its line; a mistake, and a
    # kind that is not drawn, said with its line over the code.
    setup(t)
    names, parts = fenced(t)
    boards = 4  # (boards.d2 is five diagrams)
    for half in (0, 1):
        f = t.write("langs%d.md" % half, "\n".join(parts[half::2]))
        layout = dump(t, "3600x1100", f)
        want = len(parts[half::2]) + (boards if "boards.d2" in names[half::2] else 0)
        t.check("diagram languages, part %d: laid out with nothing over anything" % (half + 1), layout_problems(layout), "")
        t.check("diagram languages, part %d: every kind drawn" % (half + 1), laid(layout), want)
    lines = run(t, "3600x1100", f)
    t.check("diagram languages: a picture for each", count(lines, r"^picture: diagram:"), want)
    f = t.write("wrong.md", "# Wrong\n\n```plantuml\n@startuml\nskinparam monochrome true\nA -> B : hi\n@enduml\n```\n\n```d2\na -> b\nb ->\n```\n\n```puml\n@startjson\n{}\n@endjson\n```\n")
    lines = run(t, "3600x1100", f)
    for what, pat in (("what is not drawn, at its line, under the picture", r"plantuml: line 2: skinparam is not drawn"), ("a mistake at its line", r"d2: line 2: something is wanted at the arrow's end"),
                      ("a kind that is not drawn", r"puml: line 1: PlantUML's JSON diagrams are not drawn"), ("one picture", r"^picture: diagram:")):
        t.check("diagram languages: " + what, count(lines, pat), 1)


def test_diagram_language_files(t):
    # A file of one (.puml, .d2, .mmd): a diagram tab beside it, as DOT's, its
    # nodes at the lines they are first said on, painted again as it is edited;
    # a mistake said at the file's line.
    setup(t)
    g = t.write("parts.puml", "@startuml\nskinparam shadowing false\n\n[Web] --> [Store]\ndatabase Rows\n[Store] --> Rows\n@enduml\n")
    layout = tab(t, "1600x1100", g)
    t.check("a PlantUML file in a diagram tab following it", " ".join(l for l in layout if l.startswith(("tab ", "follows "))) + " " + " ".join(sorted(l.split()[1] for l in layout if l.startswith("node "))), "tab Diagram: parts.puml follows its file n0 n1 n2")
    t.check("a node chosen, its line", [l for l in tab(t, "1600x1100", g, keys="key:j;key:j;key:j") if l.startswith("> ")], ["> n2: Rows (parts.puml:5)"])
    d = t.write("boxes.d2", "a -> b\nlayers: {\n  inside: {\n    x -> y\n  }\n}\n")
    again = tab(t, "1600x1100", d, edit="text:c -> a;key:Return")
    t.check("a D2 file, edited: painted again", sorted(l.split()[1] for l in again if l.startswith("node ")), ["n0", "n1", "n2"])
    t.check("its layer, the next diagram", [l for l in tab(t, "1600x1100", d, keys="key:];frame;diagramwait;key:j") if l.startswith("> ")], ["> n0: x (boxes.d2:4)"])
    m = t.write("flow.mmd", "flowchart TD\n  a --> b\n")
    t.check("a Mermaid file", count(tab(t, "1600x1100", m), r"^node "), 2)
    bad = t.write("bad.puml", "@startuml\nclass A\nA --|>\n@enduml\n")
    t.check("a mistake, at its line", [l for l in tab(t, "1600x1100", bad) if l.startswith("why ")], ["why line 3: a class is wanted either side of the arrow"])
    bad = t.write("bad.mmd", "flowchart TD\n  a -->\n")
    t.check("a mistake in Mermaid, at its line", count(tab(t, "1600x1100", bad), r"^why The diagram has a mistake: line 2: "), 1)


UART = """# UART receiver

```mermaid
stateDiagram-v2
    [*] --> IDLE
    IDLE --> START : rx_low
    START --> DATA : tick [rx == 0]
    START --> IDLE : tick [rx == 1]
    DATA --> DATA : tick [bits < 8]
    DATA --> STOP : tick [bits == 8]
    STOP --> IDLE : tick [rx == 1]
    PARITY --> STOP : tick
    %% ignore START, DATA, STOP: rx_low
```

# SPI

```wavedrom
{ signal: [
    { name: 'sck', wave: 'p...' },
    { name: 'mosi', wave: 'x3.4', phase: 0.3 } ],
  config: { cell: '10ns' },
  constraints: [
    'tSU: setup mosi before sck rise >= 5ns',
    'tP: sck rise to sck rise >= 10ns' ] }
```
"""


def test_state_machine_run(t):
    # A Mermaid state diagram stepped in a diagram tab: its steps numbered,
    # taken by key and by events typed, taken back; what is missing in it;
    # and followed as its text is edited.
    setup(t)
    f = t.write("uart.md", UART)

    def ran(keys):
        lines = [l for l in once(t, "1400x1000", "frame;" + "key:Down;" * 5 + "command:Run the state machine;frame;" + keys + ";frame;diagramwait;diagramtab", f) if not l.startswith("[")]
        return [l for l in lines if l.startswith(("tab ", "about ", "said ", "key 1", "key 2", "why "))], lines

    said, lines = ran("frame")
    t.check("begun", said, ["tab Run: UART receiver", "about At IDLE", "said At IDLE", "key 1 rx_low \u2192 START"])
    t.check("a state nothing reaches, events missed", [l for l in lines if l.startswith(("  PARITY", "  IDLE"))],
            ["  IDLE: IDLE: rx_low \u2192 START \u00b7 IDLE has no transition on tick (uart.md:5)", "  PARITY: PARITY: tick \u2192 STOP \u00b7 PARITY is never reached (uart.md:12)"])
    t.check("the state lit", count(lines, r"^\| +style IDLE fill:#"), 1)
    said, lines = ran("key:1;key:1")
    t.check("two steps by their numbers", said, ["tab Run: UART receiver", "about At DATA", "said At DATA", "key 1 tick [bits < 8] \u2192 DATA", "key 2 tick [bits == 8] \u2192 STOP"])
    t.check("the arrow taken, lit", count(lines, r"^\| +linkStyle 2 stroke:#"), 1)
    t.check("one back", ran("key:1;key:1;key:u")[0][1], "about At START")
    t.check("from the start again", ran("key:1;key:1;key:r")[0][1], "about At IDLE")
    t.check("events typed", ran("key:e;text:rx_low, tick [rx == 0], tick [bits < 8]*8, tick [bits == 8];key:Return")[0][1], "about At STOP")
    got = once(t, "1400x1000", "frame;" + "key:Down;" * 5 + "command:Run the state machine;frame;key:e;text:tick;key:Return;frame;statusdump", f)
    t.check("one it has no transition on: said", any("IDLE has no transition on tick" in l for l in got), True)
    # Edited: the run goes on where it was; the missing one added is missing no more.
    edit = "key:1;key:1;command:Go to the previous tab;frame;key:End;key:Return;text:IDLE --> IDLE : tick;frame;command:Go to the next tab"
    said, lines = ran(edit)
    t.check("edited: still there, nothing missed in IDLE", (said[1], [l for l in lines if l.startswith("  IDLE")]), ("about At DATA", ["  IDLE: IDLE: rx_low \u2192 START, tick \u2192 IDLE (uart.md:5)"]))
    tables = once(t, "1400x1000", "frame;" + "key:Down;" * 5 + "command:Run the state machine;frame;key:t;settle;frame;docdump:60", f)
    t.check("its tables", all(any(w in l for l in tables) for w in ("PARITY is never reached", "missing", "ignored")), True)


def test_timing_constraints(t):
    # A timing diagram's constraints: the broken one marked in the preview's
    # drawing and in a diagram tab of its own, each a row to choose, gone to.
    setup(t)
    f = t.write("uart.md", UART)
    layout = once(t, "1400x1000", "frame;mdpreview;frame;frame;diagramdump", f)
    t.check("the preview marks the broken", (count(layout, r"^broken tSU 3 ns "), count(layout, r"^met tP 10 ns ")), (2, 3))
    lines = [l for l in once(t, "1400x1000", "frame;" + "key:Down;" * 21 + "command:Check the timing diagram;frame;diagramwait;key:j;frame;diagramwait;diagramtab;key:Return;frame;statusdump", f) if not l.startswith("[")]
    t.check("in a tab", [l for l in lines if l.startswith(("tab ", "about ", "> "))],
            ["tab Timing: SPI", "about 1 of 2 constraints hold \u00b7 1 broken", "> constraint tSU: tSU: setup mosi before sck rise >= 5ns \u00b7 measured 3 times, broken 2 (uart.md:24)"])
    # Files of their own: a preview beside each.
    w = t.write("spi.wavedrom", "{ signal: [ { name: 'cs', wave: '10.1' } ], constraints: ['tCS: cs low >= 3'] }\n")
    t.check("a .wavedrom file", [l for l in tab(t, "1400x1000", w) if l.startswith(("tab ", "about ", "broken "))][:2], ["tab Diagram: spi.wavedrom", "about 0 of 1 constraint holds \u00b7 1 broken"])
    m = t.write("m.mmd", "stateDiagram-v2\n    [*] --> A\n    A --> [*] : go\n")
    t.check("a .mmd file", count(tab(t, "1400x1000", m), r"^node A "), 1)
    t.check("neither in it: said", any("No timing diagram in this file" in l for l in once(t, "1400x1000", "frame;command:Check the timing diagram;frame;statusdump", m)), True)


def test_block_design(t):
    # A Vivado block design (.bd, JSON): drawn in a diagram tab beside it,
    # a flowchart of its blocks and the design's ports, interfaces and nets
    # as edges, each block said when chosen (its IP and version); its
    # blocks and address map as its tables (t). (tests/blockdesign/system.bd
    # is written by hand in Vivado 2026.2's shape: see its README.)
    setup(t)
    with open(os.path.join(t.here, "blockdesign", "system.bd")) as f:
        g = t.write("system.bd", f.read())
    layout = tab(t, "1600x1100", g)
    got = "%d nodes, %d edges, %d tables" % (count(layout, r"^node "), count(layout, r"^edge "), count(layout, r"^tables$"))
    t.check("a block design drawn as a flowchart: 4 blocks and 4 ports, 9 connections", got, "8 nodes, 9 edges, 1 tables")
    chosen = tab(t, "1600x1100", g, keys="key:j")
    t.check("j: the first node chosen, said", [l for l in chosen if l.startswith("> ")], ["> p4: The design's port DDR (out)"])
    # Wider than its split: not shrunk past 70% of its words' size, shown from its top left.
    shown = [l for l in once(t, "1600x1100", "frame;mdpreview;frame;diagramwait;command:Go to the split on the right;frame;imagedump", g) if " zoom " in l]
    left = [("zoom 70%" in l, float(re.sub(r".* middle ([\d.]+),.*", r"\1", l)) < 0.5) for l in shown]
    t.check("too wide: at 70%, its left shown (the middle left of the picture's)", left, [(True, True)])
    # Its tables (t): a tab beside it, their columns lined up.
    tables = [l for l in once(t, "1600x1100", "frame;mdpreview;frame;diagramwait;command:Go to the split on the right;frame;key:t;settle;frame;docdump:12;tabsdump", g) if not l.startswith("[")]
    t.check("its tables, lined up in a tab beside it", [l for l in tables if "axi_gpio_0" in l or l.startswith("Block design: system.bd: tables")][:2],
            ["Block design: system.bd: tables", "  axi_gpio_0             axi_gpio             2.0"])
    bad = t.write("old.bd", '<?xml version="1.0"?>\n<bd:repository/>\n')
    t.check("an XML block design: why", "said" if any(l.startswith("why ") and "before 2017" in l for l in tab(t, "1600x1100", bad)) else tab(t, "1600x1100", bad), "said")


def test_today(t):
    # A Gantt chart that marks today is laid out again when the day changes
    # (and not before: its marker is at the day's midnight), at that day; one
    # that does not is kept. (16081 is 11 January 2014.)
    setup(t)
    today = t.write("today.md", "```mermaid\ngantt\n  dateFormat YYYY-MM-DD\n  todayMarker stroke:#0f0\n  A :a, 2014-01-01, 30d\n  B :b, 2014-01-11, 2d\n```\n\n```mermaid\ngantt\n  A :c, 2014-01-01, 30d\n```\n")
    n = b = tt = ""
    for l in dump(t, "3600x1100", today, "mdwait;mdtoday:16080;key:ctrl+Home;text:x;key:Return;key:Left;frame;mdwait;text:y;frame;mdwait;mdtoday:16081;text:z;frame;mdwait"):
        f = l.split()
        if l.startswith("laid out"):
            n = f[2]
        if l.startswith("node b "):
            b = f[2]
        if l.startswith("today "):
            tt = f[2]

    def same(x, y):
        try:
            return float(x) == float(y)
        except ValueError:
            return x == y

    t.check("a chart marking today: laid out again the next day, its marker at that day", "%s %d" % (n, 1 if b != "" and same(b, tt) else 0), "4 1")


def test_code_colours(t):
    # Code blocks in colour: each run of a row in the colour it is drawn in,
    # with the theme's keywords made red. A language with a grammar is coloured
    # by it, by its name or another (c++, py, sh); one with none stays as it was,
    # a run in one colour. (Only where the grammars are installed.)
    setup(t)
    listed = subprocess.run([t.binary, "--grammars"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, env=t.env).stdout
    if not all(re.search(r"(?m)^ *%s +installed" % g, listed) for g in ("cpp", "python", "bash")):
        t.skip("the cpp, python and bash grammars are not all installed")
    colours = t.write("colours.lua", DARK + 'blit.opt.themes["blit-dark"] = { syntax = { keyword = "#ff0000" } }\n')
    lines = once(t, "1600x1100", "frame;mdpreview;frame;mdinks", md(t, "code.md"), env={"BLIT_INIT": colours})
    got = "%d,%d,%d" % (count(lines, r"main.*\[#ff0000\]return"), count(lines, r"\[#ff0000\]def"), count(lines, r"\[#ff0000\]for.*\[#ff0000\]done"))
    got += ",%d,%d" % (sum(l.count("[#") for l in lines if "int plain" in l), sum(l.count("[#") for l in lines if "no language" in l))
    t.check("code blocks coloured by their language's grammar, in the theme's colours", got, "1,1,1,1,1")


def test_diffs(t):
    # Fenced diffs and patches: added lines in the Git views' colour for
    # them, removed ones in the errors', a hunk's header in the accent, a
    # file's header and git's notes quiet, the rest as code is.
    setup(t)
    picked = sed_range(inks(t, md(t, "code.md")), lambda l: "diff --git" in l, lambda l: "hello, world" in l)
    got = "".join(re.sub(r"^\[#dbdedb\] ", "", l)[:12] + "," for l in picked)
    t.check(
        "diffs: added, removed, hunks and headers in their colours",
        got,
        "[#7f848e]dif,[#7f848e]ind,[#7f848e]---,[#7f848e]+++,[#61afef]@@ ,[#dbdedb]   ,[#e06c75]-  ,[#98c379]+  ,[#98c379]+  ,[#dbdedb]   ,[#7f848e]\\ N,,,[#7f848e]   ,[#61afef]@@ ,[#e06c75]-he,[#98c379]+he,",
    )


def test_it_follows_the_file(t):
    # It follows the file: typed at the top, drawn at once.
    setup(t)
    live = t.path("live.md")
    shutil.copy(md(t, "edge.md"), live)
    lines = run(t, "1600x1100", live, "key:ctrl+Home;text:# Typed;key:Return;key:Return;frame")
    t.check("what is typed in the file is in the preview", lines[0] if lines else "", "Typed")


def test_preview_beside(t):
    # Cmd+Shift+V: the preview in a split to the right, the keyboard left with the file; again, the same preview.
    setup(t)
    out = [l for l in once(t, "1600x1100", "frame;keyof:Preview beside the file;frame;keyof:Preview beside the file;frame;dump", md(t, "edge.md")) if not l.startswith("[")]
    t.check("Cmd+Shift+V: beside it, once", out[-1] if out else "", "H(>[edge.md*] | [Preview: edge.md*])0.50")
    # On a file that is not Markdown (a tool's log), it refuses on the
    # bottom line rather than drawing the text as Markdown; on a tool's
    # report, it is the report's tables (the Report view's), not Markdown.
    text = "Copyright 1986-2025 Xilinx, Inc. All Rights Reserved.\n# Utilization\n| Site Type | Used |\n"
    log = t.write("synth.log", text)
    out = [l for l in once(t, "1600x1100", "frame;keyof:Preview beside the file;frame;dump", log) if not l.startswith("[")]
    t.check("Cmd+Shift+V on a file that is not Markdown: refused", "".join(l + " " for l in out), "blit: No preview: synth.log is not Markdown, another markup, a notebook or an SVG >[synth.log*] ")
    rpt = t.write("synth.rpt", text)
    out = [l for l in once(t, "1600x1100", "frame;keyof:Preview beside the file;frame;dump", rpt) if not l.startswith("[")]
    t.check("on a report: its tables, not Markdown", "".join(l + " " for l in out), "blit: No tables in this report >[synth.rpt*] ")


def test_odd_text(t):
    # Odd text: wide characters in a code block a few columns wide (it once
    # drew rows forever), quotes nested thousands deep, a comment with blank
    # lines in it, a pie's title on its first line, and a rule at the top that
    # is not front matter. (A run that must not hang has a limit, as
    # timeout(1) gave the shell's: killed past it, it printed nothing.)
    setup(t)
    wide = t.write("wide.md", "```\n漢字漢字\n```\n")
    n = count(limited(t, 20, "420x600", "frame;mdpreview;frame;mddump", wide), "漢")
    t.check("wide characters in a very narrow preview", "drawn" if n >= 1 else str(n), "drawn")
    deep = t.write("deep.md", ">" * 5000 + " deep\n")
    n = count(limited(t, 20, "1600x1100", "frame;mdpreview;frame;mddump", deep), ">")
    t.check("quotes nested 5,000 deep: drawn (the deepest as text), no crash", "drawn" if n >= 1 else str(n), "drawn")
    loops = t.write("loops.md", "```mermaid\nsequenceDiagram\n" + "".join("loop x%d\n" % i for i in range(2000)) + "A->>B: hi\n" + "end\n" * 2000 + "```\n")
    n = count(limited(t, 20, "1600x1100", "frame;mdpreview;frame;mdwait;mddump", loops), r"^picture: diagram:")
    t.check("a sequence diagram's loops nested 2,000 deep: drawn, in time", str(n), "1")
    marks = t.write(
        "marks.md",
        "*a **b `c` [d](e) _f_ " * 20000 + "\n\n" + "[" * 100000 + "\n\n" + "~~a " * 100000 + "\n\n" + "<" * 100000 + ">\n\n" + "[" * 50000 + "]" * 50000 + "\n\n" + "[a](" * 50000 + "\n\nthe end\n",
    )
    n = count(limited(t, 10, "1600x1100", "frame;mdpreview;frame;mddump", marks), r"^the end")
    t.check("lines of half a megabyte full of marks that close nothing: drawn, in time (each mark once looked to the end of the line)", str(n), "1")
    # What the preview has learnt to draw since, by the hundred thousand too:
    # footnotes' marks (of one that is there, and that close nothing), and
    # footnotes that each refer to the next.
    marks = t.write("marks.md", "[^a] " * 100000 + "\n\n" + "[^" * 100000 + "\n\n" + "".join("[^n%d]: to [^n%d] and [^a]\n" % (i, i + 1) for i in range(20000)) + "\n[^a]: the end\n")
    n = count(limited(t, 10, "1600x1100", "frame;mdpreview;frame;mddump", marks), r"1\. the end ↩$")
    t.check("footnotes' marks by the hundred thousand, and footnotes that refer to each other: drawn, in time", str(n), "1")
    # Inline HTML by the hundred thousand: tags that close nothing (each
    # looked to the end of the line for its closing tag), comments that never
    # end, == that close nothing, and tags nested that deep.
    marks = t.write(
        "marks.md",
        "<kbd>a " * 100000 + "\n\n" + "<sup>a <b>b <a href=x>c " * 30000 + "\n\n" + "a " + "<!-- a " * 100000 + "\n\n" + "==a " * 100000 + "\n\n" + "<b>" * 50000 + "x" + "</b>" * 50000 + "\n\n"
        + "<details><summary>s</summary>\n" * 20000 + "\n\nthe end\n",
    )
    n = count(limited(t, 10, "1600x1100", "frame;mdpreview;frame;mddump", marks), r"^ *the end")
    t.check("inline HTML's tags by the hundred thousand, comments that never end, nested that deep: drawn, in time", str(n), "1")
    # Definitions by the hundred thousand, under one term and each under its own.
    marks = t.write("marks.md", "term\n" + "".join(": d%d\n" % i for i in range(100000)) + "\n" + "".join("t%d\n: d\n" % i for i in range(50000)) + "\nthe end\n")
    n = count(limited(t, 10, "1600x1100", "frame;mdpreview;frame;mddump", marks), r"^the end")
    t.check("definitions by the hundred thousand: drawn, in time", str(n), "1")
    # Math by the hundred thousand: $ that close nothing (each looked to the
    # end of the line for its close), $$ and \( the same, $` with no `$, math
    # that opens a hundred thousand braces and closes none, and math nested
    # a hundred thousand deep.
    marks = t.write(
        "marks.md",
        "$a " * 100000 + "\n\n" + "$$a " * 100000 + "\n\n" + "\\(a " * 100000 + "\n\n" + "$`a " * 100000 + "\n\n" + "$" + "x^{" * 100000 + "$\n\n" + "$" + "\\sqrt{" * 100000 + "x" + "}" * 100000 + "$\n\n"
        + "$$\n" + "\\frac{a}{b} \\\\\n" * 50000 + "$$\n\nthe end\n",
    )
    n = count(limited(t, 10, "1600x1100", "frame;mdpreview;frame;mddump", marks), r"^the end")
    t.check("math's marks by the hundred thousand, braces that never close and nested that deep: drawn, in time", str(n), "1")
    nested = t.write("nested.md", "```mermaid\nflowchart TD\n" + "".join("subgraph s%d\n" % i for i in range(800)) + "x --> y\n" + "end\n" * 800 + "```\n")
    n = count(limited(t, 20, "1600x1100", "frame;mdpreview;frame;mdwait;mddump", nested), r"subgraphs nested too deeply")
    t.check("subgraphs nested 800 deep: said to be too deep (laid out, they ran a Mac's preview thread out of stack)", str(n), "1")
    long_ = t.write("long.md", "```mermaid\ngraph TD\n" + "".join("a%d --> a%d\n" % (i, i + 1) for i in range(1399)) + "".join("a0 --> a%d\n" % (1399 - i % 50) for i in range(1500)) + "```\n")
    n = count(limited(t, 20, "1600x1100", "frame;mdpreview;frame;mdwait;mddump", long_), r"too large to draw")
    t.check("edges across thousands of ranks: too large to draw, said at once (they took seconds and gigabytes)", str(n), "1")
    # Subgraphs, namespaces and composite states nested hundreds deep (each
    # level laid out by recursion, on the worker: it ran out of stack): a
    # mistake, said with its line.
    nested = t.write(
        "nested.md",
        "```mermaid\nflowchart TD\n" + "".join("subgraph s%d\n" % i for i in range(500)) + "a --> b\n" + "end\n" * 500 + "```\n"
        + "```mermaid\nclassDiagram\n" + "".join("namespace n%d {\n" % i for i in range(500)) + "class A\n" + "}\n" * 500 + "```\n"
        + "```mermaid\nstateDiagram-v2\n" + "".join("state s%d {\nstate s%d {\n}\n}\n" % (i, i + 1) for i in range(300)) + "```\n",
    )
    got = "".join(l + "," for l in limited(t, 20, "1600x1100", "frame;mdpreview;frame;mdwait;mddump", nested) if "nested too deeply" in l)
    t.check("subgraphs, namespaces and states nested hundreds deep: a mistake, no crash", got, "mermaid: line 34: subgraphs nested too deeply,mermaid: line 34: namespaces nested too deeply,mermaid: line 127: states nested too deeply,")
    # A diagram's mistake in a narrow preview: wrapped, all of it shown (it ran
    # off the right edge).
    mistake = t.write("mistake.md", '```mermaid\nerDiagram\n    CUSTOMER ||--x{ ORDER : places\n```\n')
    picked = sed_range(run(t, "900x600", mistake, "mdwait"), lambda l: l.startswith("mermaid: line 2"), lambda l: l.endswith('x{"'))
    rows = max(len(picked), 1)  # (as wc -l counted printf's one line for none)
    got = "%d rows: %s" % (rows, "".join(l + " " for l in picked) if picked else " ")
    if not got.startswith("1 "):
        got = got.split(" ", 1)[1]
    t.check("a diagram's mistake, wrapped", got, 'rows: mermaid: line 2: a relation like ||--o{ is wanted at "||--x{" ')
    odd = t.write("odd.md", '<!--\nhidden\n\nstill hidden\n-->\nshown\n\n```mermaid\npie title Pets\n  "Dogs" : 3\n  "Cats" : 1\n```\n')
    lines = run(t, "1600x1100", odd, "mdwait")
    seen = "%d,%d" % (count(lines, "hidden"), count(lines, "shown"))
    got = "%s,%d" % (seen, count(dump(t, "1600x1100", odd), r"^node title "))
    t.check("a comment over blank lines, gone; a pie's title on its first line", got, "0,1,1")
    rule = t.write("rule.md", "---\nA rule above this line\n\nsome text\n\n---\n\nmore\n")
    t.check("a rule at the top is not front matter", str(count(run(t, "1600x1100", rule), "A rule above this line")), "1")


def test_web_pictures(t):
    # Pictures on the web (markdown.web_pictures): their alt text, as a link,
    # while the setting is off (as it starts); fetched when it is on (here from
    # a server on this machine, never the network) and kept in blit's cache,
    # and drawn from there once the server has gone.
    setup(t)
    info = subprocess.run([t.binary, "--offscreen", "800x600", "--info"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, env=t.env).stdout
    if re.search(r"(?m)^pictures    none", info):
        t.skip("blit reads no pictures on this system yet")
    python = t.tool("python3")
    site = t.path("site")
    os.makedirs(site)
    shutil.copy(os.path.join(t.here, "images", "quad.png"), site)
    server = subprocess.Popen([python, "-u", "-m", "http.server", "0", "--bind", "127.0.0.1", "--directory", site], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    try:
        # (The port it took: the line it says it serves on, read as it comes.)
        port = ""
        for _ in range(20):
            line = server.stdout.readline()
            if not line:
                break
            m = re.search(r"port ([0-9]+)", line)
            if m:
                port = m.group(1)
                break
        web = t.write("web.md", "# Web\n\n![from the web](http://127.0.0.1:%s/quad.png)\n" % port)
        on = t.write("web.lua", INIT + "blit.opt.markdown.web_pictures = true\n")

        def shown(env=None):
            lines = [l for l in once(t, "1600x1100", "frame;mdpreview;frame;imagewait;frame;mdwait;mddump", web, env=env) if not l.startswith("[") and l != ""]
            return (lines[-1] if lines else "").replace(":%s/" % port, ":PORT/")

        t.check("a picture on the web, the setting off: its alt text", shown(), "▣ from the web")
        t.check("the setting on: fetched, and drawn", shown({"BLIT_INIT": on}), "picture: http://127.0.0.1:PORT/quad.png 8x4")
    finally:
        server.kill()
        server.wait()
    got = shown({"BLIT_INIT": on})
    kept = len(os.listdir(t.path("cache", "pictures"))) if os.path.isdir(t.path("cache", "pictures")) else 0
    t.check("the server gone: drawn from blit's cache", "%s, %d kept" % (got, kept), "picture: http://127.0.0.1:PORT/quad.png 8x4, 1 kept")


def test_quit_while_a_web_picture_comes(t):
    """A server that takes the request and never answers: blit ends at once, not when the fetch gives up (20 s)."""
    setup(t)
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    s.listen(8)
    try:
        web = t.write("slow.md", "# Web\n\n![from the web](http://127.0.0.1:%d/quad.png)\n" % s.getsockname()[1])
        on = t.write("web.lua", INIT + "blit.opt.markdown.web_pictures = true\n")
        t0 = time.monotonic()
        once(t, "1600x1100", "frame;mdpreview;frame;wait:500;frame", web, env={"BLIT_INIT": on})
        took = time.monotonic() - t0
        s.settimeout(1)
        s.accept()[0].close()  # (it was asked for)
        t.check("ended well before the fetch's own limit", took < 15 or took, True)
    finally:
        s.close()


def test_a_link_that_is_not_a_web_page(t):
    """A link in a document to anything but a web page or mail is opened only once the question about it is answered."""
    p = t.write("links.md", "# Links\n\n[site](https://example.org/a) [mail](mailto:a@example.org) [app](someapp://do/this)\n")

    def said(script):
        return [l for l in once(t, "1600x1100", "frame;mdpreview;frame;mdwait;frame;" + script, p) if "opens" in l or l.startswith("pick")]
    t.check("a web page, mail: opened", said("mdclick:https://example.org/a;frame;mdclick:mailto:a@example.org;frame"), ["blit: opens https://example.org/a", "blit: opens mailto:a@example.org"])
    t.check("another: asked, and shown", said("mdclick:someapp://do/this;frame;finddump"), ["pick [] 3 : someapp://do/this >Open it Cancel"])
    long = "someapp://" + "".join("%03d/" % i for i in range(150))
    t.write("links.md", "# Links\n\n[site](https://example.org/a) [mail](mailto:a@example.org) [app](someapp://do/this) [long](%s)\n" % long)
    t.check("a long one: in rows of 60, how much is not shown said", said("mdclick:%s;frame;finddump" % long), ["pick [] 11 : " + " ".join(long[i:i + 60] for i in range(0, 360, 60))])  # (its first six rows)
    t.check("Open it", said("mdclick:someapp://do/this;frame;key:Return;frame"), ["blit: opens someapp://do/this"])
    t.check("Cancel, or Escape: not opened", said("mdclick:someapp://do/this;frame;key:Down;key:Return;frame;mdclick:someapp://do/this;frame;key:Escape;frame"), [])


def test_links_to_headings(t):
    """A link to a heading goes to it by the name GitHub gives it: letters of
    any script, underscores, a number after a second of the same name; one
    written percent-encoded, and a heading written as HTML."""
    setup(t)
    heads = ["setup_guide", "Caf\u00e9 \u00e0 la carte", "\u0416\u0423\u041a", "Steps", "Steps", "C++: `new` & *old*", "A heading that is long enough to be drawn on two rows of the preview, whatever its size, in a window as narrow as this one is here"]
    links = ["#setup_guide", "#caf%C3%A9-\u00e0-la-carte", "#\u0436\u0443\u043a", "#steps-1", "#c-new--old", "#" + heads[-1].lower().replace(",", "").replace(" ", "-"), "#by-hand"]
    words = "".join("Line %d.\n\n" % i for i in range(60))
    p = t.write("heads.md", " ".join("[%d](%s)" % (k, l) for k, l in enumerate(links)) + "\n\n" + words + "".join("## %s\n\n%s" % (h, words) for h in heads) + "<h2>By hand</h2>\n\n" + words)
    out = [l for l in once(t, "1400x900", "frame;mdpreview;frame;mdwait;frame;" + "".join("mdclick:%s;frame;mdtop;key:Home;frame;" % l for l in links), p) if l.startswith(("top ", "mdclick"))]
    said = [re.sub(r"^top \d+: ", "", l).strip() for l in out]
    at = [int(l.split(" ")[1][:-1]) for l in out if l.startswith("top ")]
    t.check("each at its heading", said[:5] + [said[5][:22]] + said[6:], ["setup_guide", "Caf\u00e9 \u00e0 la carte", "\u0416\u0423\u041a", "Steps", "C++: new & old", "A heading that is long", "By hand"])
    t.check("one below the other", at == sorted(set(at)), True)


def test_contents_and_heading_links(t):
    # "Insert or update the table of contents": its links go where the
    # preview goes for them; again after a heading more, only the list is
    # written; one undo takes it back. "Copy a link to this heading".
    setup(t)
    f = t.write("guide.md", "# Guide\n\n## Set up\n\ntext\n\n## Set up\n\n### Last *one*\n" + "\nmore\n" * 60)
    toc = "command:Insert or update the table of contents;frame;"
    b = t.blit(f, size="1400x900")
    b("frame;" + toc + "save")
    with open(f) as g:
        t.check("under the title", g.read().split("\n\n### ")[0], "# Guide\n\n<!-- toc -->\n\n- [Set up](#set-up)\n- [Set up](#set-up-1)\n  - [Last one](#last-one)\n\n<!-- tocstop -->\n\n## Set up\n\ntext\n\n## Set up")
    t.check("again: nothing to do", any("is up to date" in l for l in b(toc)), True)
    out = b("command:Go to line;text:16;key:Return;frame;command:Copy a link to this heading;frame")
    t.check("a link to the heading under the cursor, the second of its name", [l for l in out if "Copied" in l], ["blit: Copied [Set up](#set-up-1)"])
    b("text:## More;key:Return;" + toc + "save")
    with open(f) as g:
        t.check("a heading more: in the list", g.read().split("\n")[4:8], ["- [Set up](#set-up)", "- [Set up](#set-up-1)", "- [More](#more)", "  - [Last one](#last-one)"])
    b("key:cmd+Z;save")
    with open(f) as g:
        t.check("undone as one", "(#more)" in g.read(), False)
    c = t.write("prog.c", "int x;\n")
    out = t.once("frame;" + toc, c, size="1400x900")
    t.check("another kind of file: said", any("Not a Markdown file" in l for l in out), True)


def test_links_to_files(t):
    """A link in the preview to a file: its name percent-decoded, file://
    addresses too; one that is not there is said, and no tab is opened."""
    setup(t)
    t.write("docs/other page.md", "# Other\n")
    t.write("docs/100%.txt", "all\n")
    p = t.write("docs/files.md", "[a](other%%20page.md) [b](file://%s/other%%20page.md) [c](not%%20there.md) [d](100%%25.txt) [e](file://%s/gone.md)\n" % ((os.path.dirname(t.write("docs/x", "")),) * 2))
    folder = os.path.dirname(p)

    def after(link):
        out = once(t, "1400x900", "frame;mdpreview;frame;mdwait;frame;mdclick:%s;settle;frame;tabsdump" % link, p)
        return "other page.md" in out[-1] or "100%.txt" in out[-1], "there.md" in out[-1] or "gone.md" in out[-1], any(l.startswith("blit: ") and ("not there.md" in l or "gone.md" in l) for l in out)

    t.check("%20", after("other%20page.md"), (True, False, False))
    t.check("file://", after("file://%s/other%%20page.md" % folder), (True, False, False))
    t.check("%25", after("100%25.txt"), (True, False, False))
    t.check("one that is not there", after("not%20there.md"), (False, False, True))
    t.check("nor by file://", after("file://%s/gone.md" % folder), (False, False, True))
    t.check("none of them made", sorted(os.listdir(folder)), ["100%.txt", "files.md", "other page.md", "x"])


def test_wheel_and_slides(t):
    """The wheel moves the preview by scroll.lines; presenting, the last slide
    goes to the top however short it is."""
    setup(t)
    p = t.write("slides.md", "# One\n\n[Up](#one)\n\n" + "".join("Line %d.\n\n" % i for i in range(60)) + "# Two\n\nWords.\n\n# Three\n\nWords.\n\n# Last\n\nShort.\n")
    tops = lambda script, more="": [l for l in once(t, "1400x900", "frame;mdpreview;frame;mdwait;frame;" + script, p, env={"BLIT_INIT": t.write("s.lua", INIT + more)}) if l.startswith("top ")]
    at = lambda lines: [int(l.split(" ")[1][:-1]) for l in lines]
    t.check("scroll.lines as it is, and set", (at(tops("mdclick:#one;frame;wheel:-1;frame;mdtop")), at(tops("mdclick:#one;frame;wheel:-1;frame;mdtop;wheel:-1;frame;mdtop", "blit.opt.scroll.lines = 7\n"))), ([3], [7, 14]))
    show = "command:Presentation mode (on or off);frame;mdwait;frame;"
    two, three, last, end, back = at(tops(show + 4 * "key:Right;frame;mdtop;" + "key:Left;frame;mdtop"))
    t.check("presenting: each slide at the top, the last too (as far below the one before as that is below its own), and back (%s)" % [two, three, last], (three - two > 0, last - three, end, back), (True, three - two, last, three))


def test_a_docs_tabs_links(t):
    """The Docs tab in the preview: a link clicked goes on from its page's
    address, as Enter on it does."""
    setup(t)
    workbench.docset(t, "Words", [("Lisp", "Type", "in/start.html")],
                     [("in/start.html", "<html><head><title>Start</title></head><body><p><a href='../next.html'>Next</a></p></body></html>"),
                      ("next.html", "<html><head><title>The next</title></head><body><p>Reached.</p></body></html>")])
    find = "command:Search the documentation\u2026;settle;frame;text:lisp;settle;frame;key:Return;settle;frame;"
    out = once(t, "1400x900", find + "mdpreview;frame;mdwait;frame;mdlooks;", t.write("a.txt", "a\n"), env=dict(t.env, BLIT_DOCSETS=t.path("docsets")))
    link = next((m.group(1) for m in (re.search(r">([^\]]*next\.html)\]", l) for l in out) if m), "")
    out = once(t, "1400x900", find + "mdpreview;frame;mdwait;frame;mdclick:%s;settle;frame;mdwait;frame;mddump;tabsdump" % link, t.path("a.txt"), env=dict(t.env, BLIT_DOCSETS=t.path("docsets")))
    t.check("the page it names (%s): %s" % (link, out[-3:]), any("Reached." in l for l in out), True)


def test_a_diagram_tab_beside_a_preview(t):
    """A diagram's own tab stays painted while a Markdown preview beside it is
    drawn again."""
    setup(t)
    g = t.write("deps.dot", "digraph { a -> b; }\n")
    p = t.write("notes.md", "# Notes\n\n```mermaid\nflowchart LR\n  x --> y\n```\n")
    out = once(t, "1600x1100", "frame;mdpreview;frame;diagramwait;command:Go to the split on the right;frame;diagramwait;diagramtab;command:Go to the split on the left;frame;open:%s;frame;mdpreview;frame;mdwait;frame;"
               "command:Go to the split on the left;frame;text:More;frame;mdwait;frame;text: words;frame;mdwait;frame;command:Go to the split on the right;frame;command:Go to the split on the right;frame;diagramwait;frame;diagramtab" % p, g)
    t.check("painted before and after: %s" % [l for l in out if "painted" in l or l.startswith("tab ")], count(out, r"^diagram painted$"), 2)
