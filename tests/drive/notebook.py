"""A notebook's view: opened beside the script of its cells (from the
command line too), its cells drawn as Jupyter shows them, each kind of
output (text, stderr, a DataFrame's table, pictures, Markdown, JSON,
LaTeX, an error's traceback in colour), a long one cut; following the
script's cursor, a click taking the cursor to a cell; Cmd+Shift+V; a
cell changed since it ran; outputs given as a kernel would, shown and
saved; and broken notebooks. Cells run in the notebook's kernel (plain
Python, and IPython where python3 has it): their outputs shown as they
come and saved, an error, an interrupt, a restart, run all, a kernel
that cannot start, and no process left behind.
"""

import base64
import json
import os
import re
import shutil
import signal
import struct
import subprocess
import sys
import time
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
SIZE = "2400x1500"


def J(lines, sep="|"):
    return "".join(l + sep for l in lines)


def rs(lines):
    """Their trailing spaces gone (sed 's/ *$//')."""
    return [re.sub(r" *$", "", l) for l in lines]


def grep(lines, pat):
    return [l for l in lines if re.search(pat, l)]


def grepv(lines, pat):
    return [l for l in lines if not re.search(pat, l)]


def took(line):
    """A line of nbdump, the time a cell took (after its "# %%" line) as a word."""
    return re.sub(r"^(\d+): [0-9.]+ (?:\u00b5s|ms|s)\b[^|]*", r"\1: TIME ", line)


def setup(t):
    """python3 (to write the notebooks with, as the shell suite did; the kernels' too), and blit's settings."""
    t.tool("python3")
    t.init(INIT)
    t.close = "cmd+W" if t.mac else "ctrl+F4"


def once(t, script, *files, env=None):
    return t.once(script, *files, size=SIZE, env=env)


def src(s):
    return [l + "\n" for l in s.split("\n")[:-1]] + [s.split("\n")[-1]]


def write_json(path, nb, pretty=True):
    with open(path, "w") as f:
        if pretty:
            json.dump(nb, f, indent=1, sort_keys=True)
        else:
            json.dump(nb, f)


def make(path):
    """A notebook with an output of each kind (a picture made here: a PNG's bytes)."""

    def png(w, h):
        raw = b"".join(b"\x00" + bytes([200, 40, 40]) * w for _ in range(h))

        def chunk(tag, d):
            return struct.pack(">I", len(d)) + tag + d + struct.pack(">I", zlib.crc32(tag + d) & 0xFFFFFFFF)

        return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b"")

    def code(n, s, outputs):
        return {"cell_type": "code", "execution_count": n, "metadata": {}, "outputs": outputs, "source": src(s)}

    table = (
        '<div><style scoped>.dataframe { x: y; }</style><table border="1" class="dataframe"><thead><tr style="text-align: right;">'
        "<th></th><th>planet</th><th>moons</th></tr></thead><tbody><tr><th>0</th><td>Earth &amp; Moon</td><td>1</td></tr>"
        "<tr><th>1</th><td>Mars</td><td>2</td></tr></tbody></table><p>2 rows</p></div>"
    )
    tb = [
        "\u001b[0;31mZeroDivisionError\u001b[0m   Traceback (most recent call last)",
        "Cell \u001b[0;32mIn[6], line 1\u001b[0m\n\u001b[0;32m----> 1\u001b[0m \u001b[38;5;241m1\u001b[39m\u001b[38;5;241m/\u001b[39m\u001b[38;5;241m0\u001b[39m",
        "\u001b[0;31mZeroDivisionError\u001b[0m: division by zero",
    ]
    cells = [
        {"cell_type": "markdown", "metadata": {}, "source": src("# Orbits\n\nThe **planets**.")},
        code(1, "print('hello')", [{"name": "stdout", "output_type": "stream", "text": ["hel", "lo\n"]}, {"name": "stderr", "output_type": "stream", "text": "careful\n"}]),
        code(2, "df", [{"data": {"text/html": table, "text/plain": "   planet"}, "execution_count": 2, "metadata": {}, "output_type": "execute_result"}]),
        code(3, "plot()", [{"data": {"image/png": base64.b64encode(png(64, 32)).decode(), "text/plain": "<Figure size 64x32>"}, "metadata": {}, "output_type": "display_data"}]),
        code(
            4,
            "show()",
            [
                {"data": {"text/markdown": "**bold** words", "text/plain": "md"}, "metadata": {}, "output_type": "display_data"},
                {"data": {"application/json": {"name": "Earth", "moons": [1]}, "text/plain": "js"}, "metadata": {}, "output_type": "display_data"},
                {"data": {"text/latex": "$E = mc^2$", "text/plain": "latex"}, "metadata": {}, "output_type": "display_data"},
                {"data": {"text/plain": "42"}, "execution_count": 4, "metadata": {}, "output_type": "execute_result"},
            ],
        ),
        code(
            5,
            "logo()",
            [{"data": {"image/svg+xml": '<svg xmlns="http://www.w3.org/2000/svg" width="80" height="40"><rect width="80" height="40" fill="#4c9be8"/></svg>', "text/plain": "<SVG logo>"}, "metadata": {}, "output_type": "display_data"}],
        ),
        code(6, "1/0", [{"ename": "ZeroDivisionError", "evalue": "division by zero", "output_type": "error", "traceback": tb}]),
        code(7, "loop()", [{"name": "stdout", "output_type": "stream", "text": "".join("step %d\n" % i for i in range(100))}]),
        {"cell_type": "raw", "metadata": {}, "source": src("as it is")},
        code(None, "x = 1", []),
    ]
    write_json(path, {"cells": cells, "metadata": {"language_info": {"name": "python"}}, "nbformat": 4, "nbformat_minor": 5})


def make_run(path):
    """A notebook to run."""

    def code(s):
        return {"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [], "source": src(s)}

    cells = [
        {"cell_type": "markdown", "metadata": {}, "source": src("# Running")},
        code("x = 21\nprint('half of', x * 2)\nx * 2"),
        code("import sys\nprint('careful', file=sys.stderr)\n1/0"),
        code("y = x + 1\ny"),
    ]
    write_json(path, {"cells": cells, "metadata": {"language_info": {"name": "python"}}, "nbformat": 4, "nbformat_minor": 5})


def view(t, script):
    """The notebook's view as nbview gives it (rows as "line: text"), its trailing spaces gone."""
    return rs(once(t, "open:%s;mdwait;imagewait;mdwait;%s;nbview" % (t.path("n.ipynb"), script)))


def two(s):
    """A shell's "${got% *}" and "${got#* }": up to the last space, and after the first."""
    if " " not in s:
        return s, s
    return s[: s.rfind(" ")], s[s.find(" ") + 1 :]


def coloured(lines, pat):
    """The two colours sed's pattern takes from the lines, "coloured" when there are two and they differ."""
    got = "\n".join(m.group(1) + " " + m.group(2) for m in (re.match(pat, l) for l in lines) if m)
    a, b = two(got)
    return "coloured" if got and a != b else got


def alive(*pids):
    """kill -0 on each: "alive PID " for each still there, then "gone"."""
    out = ""
    for p in pids:
        try:
            os.kill(int(p), 0)
            out += "alive %s " % p
        except (OSError, ValueError):
            pass
    return out + "gone"


def gone(*pids):
    """Waited for (each ended, or the limit): what alive says then."""
    drive.wait_for(lambda: alive(*pids) == "gone", seconds=10)
    return alive(*pids)


def pid_of(lines):
    for l in lines:
        m = re.match(r"^python pid ([0-9]*) idle$", l)
        if m:
            return m.group(1)
    return ""


def test_opened(t):
    # Opened: the script, and beside it the view (the keyboard on the script).
    setup(t)
    make(t.path("n.ipynb"))
    out = once(t, "open:%s;mdwait;dump" % t.path("n.ipynb"))
    t.check("opened: the script, and the notebook beside it", out[-1] if out else "", "H(>[n.ipynb*] | [Notebook: n.ipynb*])0.50")
    # From the command line too: the script of its cells, not its JSON.
    out = once(t, "mdwait;dump;lsptext;nbview", t.path("n.ipynb"))
    got = "\n".join(re.sub(r" *$", "", l[:50]) for k, l in enumerate(out) if k in (0, 1, 3))
    t.check("from the command line: the script of its cells, and the notebook beside it", got, "H(>[n.ipynb*] | [Notebook: n.ipynb*])0.50\n# %% [markdown] / # # Orbits / # / # The **planets\n2:         Orbits")


def test_what_it_draws(t):
    # What it draws (each row as the script's line it is of, and its text).
    setup(t)
    make(t.path("n.ipynb"))
    al = view(t, "")
    got = J(re.sub(r"^[0-9]*: *", "", l) for l in grep(al, r"In \[|Out\["))
    t.check(
        "code cells with In [n]: beside them, a result's Out[n]:",
        got,
        "In [1]:  print('hello')|In [2]:  df|Out[2]: ┌───┬──────────────┬───────┐|In [3]:  plot()|In [4]:  show()|Out[4]: 42|In [5]:  logo()|In [6]:  1/0|In [7]:  loop()|In [ ]:  x = 1|",
    )
    rows = [re.sub(r" +", " ", l) for l in grepv(grepv(grep(al, r"^(2|4|7|10): "), "━"), r"In \[")]
    t.check(
        "Markdown drawn; a stream written in parts, one text; stderr; a DataFrame as a table",
        J(grepv(rows, r": *$")),
        "2: Orbits|4: The planets.|7: hello|7: careful|10: Out[2]: ┌───┬──────────────┬───────┐|10: │ │ planet │ moons │|10: ├───┼──────────────┼───────┤|10: │ 0 │ Earth & Moon │ 1 │|10: │ 1 │ Mars │ 2 │|10: └───┴──────────────┴───────┘|10: 2 rows|",
    )
    rows = [re.sub(r"^[0-9]*: *", "", l) for l in grepv(grep(al, r"^(13|16): "), r"In \[")]
    got = re.sub(r"nb-[0-9a-f]*\.png [0-9]*x[0-9]*", "nb-HASH.png", J(l for l in rows if l), count=1)
    got = re.sub(r"(math: [^|]*?) [0-9]+x[0-9]+", r"\1", got)
    t.check("a picture shown from blit's cache; Markdown, JSON indented, LaTeX drawn as math", got, 'picture: nb-HASH.png|bold words|{|"moons": [|1|],|"name": "Earth"|}|math: E = mc²|Out[4]: 42|')
    pics = t.path("cache", "pictures")
    names = sorted(os.listdir(pics)) if os.path.isdir(pics) else []
    t.check("the picture written once, named by what is in it", str(sum(1 for n in names if re.match(r"^nb-[0-9a-f]*\.png$", n))), "1")
    # Pictures not shown for 30 days go from the cache (the next time one is
    # kept); one shown has its time set again, one newer stays.
    old = time.mktime((2020, 1, 1, 0, 0, 0, 0, 0, -1))
    shown = [n for n in names if re.match(r"^nb-[0-9a-f]*\.png$", n)]
    for n in shown:
        os.utime(os.path.join(pics, n), (old, old))
    aa = t.write("cache/pictures/nb-00000000000000aa.png", "x")
    os.utime(aa, (old, old))
    t.write("cache/pictures/nb-00000000000000bb.png", "x")
    once(t, "open:%s;mdwait;imagewait" % t.path("n.ipynb"))
    names = os.listdir(pics)
    now = time.time()
    stale = sum(1 for n in names if n.startswith("nb-") and (now - os.path.getmtime(os.path.join(pics, n))) // 86400 > 29)
    got = "%d %d" % (sum(1 for n in names if n.startswith("nb-")), stale)
    svgs = sum(1 for n in names if re.match(r"^nb-[0-9a-f]*\.svg$", n))
    t.check("pictures not shown for 30 days gone, those shown kept", got, "%d 0" % (svgs + 2))
    kept = all(os.path.exists(os.path.join(pics, n)) for n in shown) and os.path.exists(os.path.join(pics, "nb-00000000000000bb.png"))
    t.check("the picture shown, and the newer one, kept", kept, True)
    rows = [re.sub(r"nb-[0-9a-f]*\.svg [0-9]*x[0-9]*", "nb-HASH.svg", re.sub(r"^[0-9]*: *", "", l), count=1) for l in grepv(grep(al, r"^19: "), r"In \[")]
    svg = "\n".join(l for l in rows if l)
    t.check("an SVG drawn where the system reads them, else its text", "ok" if svg in ("picture: nb-HASH.svg", "<SVG logo>") else svg, "ok")
    rows = [re.sub(r"^[0-9]*: *", "", l) for l in grepv(grep(al, r"^(22|25|28): "), r"In \[")]
    t.check(
        "an error's traceback, a long output cut and how much more said, a raw cell",
        J(l for l in rows if l),
        "ZeroDivisionError   Traceback (most recent call last)|Cell In[6], line 1|----> 1 1/0|ZeroDivisionError: division by zero|" + J("step %d" % i for i in range(60)) + "… 40 more lines|as it is|",
    )
    # The traceback's colours: the theme's (the error's name in its colour for errors, not the text's).
    out = once(t, "open:%s;mdwait;mdinks" % t.path("n.ipynb"))
    t.check("a traceback's colours turned into the theme's", coloured(out, r".*\[#([0-9a-f]*)\]ZeroDivisionError\[#([0-9a-f]*)\]: division.*"), "coloured")


def test_outputs_in_the_browser(t):
    # A cell's outputs as a page in the browser: its HTML as it is (a
    # table, with its style), streams as text (stderr set apart), a
    # picture inline; a cell with none says so.
    setup(t)
    make(t.path("n.ipynb"))
    nxt = "command:Go to the next cell;"
    out = once(t, "open:%s;mdwait;%scommand:Open the cell's outputs in the browser;%scommand:Open the cell's outputs in the browser;%scommand:Open the cell's outputs in the browser" % (t.path("n.ipynb"), nxt, nxt, nxt))
    pages = [l.split("file://", 1)[1] for l in out if l.startswith("blit: opens file://")]
    t.check("opened: a page for each cell, kept in blit's cache", " ".join(re.sub(r".*/", "", p) for p in pages), "n-cell2.html n-cell3.html n-cell4.html")
    text = [open(p).read() if os.path.exists(p) else "" for p in pages] + ["", "", ""]
    t.check(
        "the streams: as text, stderr set apart",
        re.findall(r"<pre class=\"[a-z]+\">[^<]*</pre>", text[0]),
        ['<pre class="stdout">hello\n</pre>', '<pre class="stderr">careful\n</pre>'],
    )
    t.check("the table: its HTML as it is", ("<title>n.ipynb, cell 3</title>" in text[1], '<table border="1" class="dataframe">' in text[1], "Earth &amp; Moon" in text[1]), (True, True, True))
    t.check("the picture: inline", bool(re.search(r'<img src="data:image/png;base64,iVBOR[A-Za-z0-9+/=]+">', text[2])), True)
    out = once(t, "open:%s;mdwait;key:%s;command:Open the cell's outputs in the browser;toastdump" % (t.path("n.ipynb"), "cmd+Down" if t.mac else "ctrl+End"))
    t.check("a cell with none: said", [l for l in out if "outputs" in l][-1:], ["The cell has no outputs"])


def test_saved_as_a_page(t):
    # "Save the notebook as an HTML page": every cell and what it gave in one
    # file beside it, nothing run; from its text as it is now, saved or not.
    # A file of that name blit did not write is asked about first.
    setup(t)
    n, page = t.path("n.ipynb"), t.path("n.html")
    make(n)
    with open(n) as f:
        nb = json.load(f)
    nb["cells"][0]["source"] = src("# Orbits\n\nThe **planets**, ![one](attachment:one.png)")
    nb["cells"][0]["attachments"] = {"one.png": {"image/png": "aGk="}}
    write_json(n, nb)
    was = open(n).read()
    save = "command:Save the notebook as an HTML page;docwait;messagewait:n.html;frame"
    once(t, "open:%s;mdwait;vim:2GA there;%s" % (n, save))
    text = open(page).read() if os.path.exists(page) else ""
    want = ["<title>Orbits", "<strong>planets</strong>", "data:image/png;base64,aGk=", "In [1]:", '<pre class="stdout">hello\n</pre>', '<pre class="stderr">careful\n</pre>', "In [2]:", "Earth &amp; Moon", "In [3]:", "data:image/png;base64,iVBOR", "In [4]:", "<strong>bold</strong> words", "division by zero"]
    places = [text.find(w) for w in want]
    t.check("every cell and its outputs, in order", [w for w, p in zip(want, places) if p < 0] or places == sorted(places), True)
    t.check("what was typed and not saved", "there</h1>" in text or "Orbits there" in text, True)
    t.check("the notebook is as it was", open(n).read() == was, True)
    t.check("nothing fetched", re.findall(r'(?:src|href)="(?:https?:)?//', text), [])
    # blit's own page is written again without a question; another's is not.
    once(t, "open:%s;mdwait;%s" % (n, save))
    t.check("its own: written again", "Orbits there" in open(page).read(), False)
    t.write("n.html", "mine")
    out = once(t, "open:%s;mdwait;answer:no;command:Save the notebook as an HTML page;docwait;settle;frame;asked" % n)
    t.check("not blit's: asked", (open(page).read(), "n.html" in str(out)), ("mine", True))
    # A script with cells; a file that is neither.
    t.write("s.py", "# %% [markdown]\n# # Script\n\n# %%\nx = 1\n")
    once(t, "open:%s;mdwait;command:Save the notebook as an HTML page;docwait;messagewait:s.html;frame" % t.path("s.py"))
    text = open(t.path("s.html")).read() if os.path.exists(t.path("s.html")) else ""
    t.check("a script's cells", ("Script</h1>" in text, "In [ ]:" in text), (True, True))
    out = once(t, "open:%s;frame;command:Save the notebook as an HTML page;settle:200;toastdump" % t.write("a.txt", "x"))
    t.check("neither: said", "Not a notebook" in str(out), True)


def test_following_the_cursor(t):
    # Following the script's cursor to its cell (from the blank row above it),
    # and a click on a cell taking the cursor there, the keyboard back on the script.
    setup(t)
    n = t.path("n.ipynb")
    make(n)
    al = view(t, "")
    rest = al[1:]

    def line_of(pat):
        for k, l in enumerate(rest, 1):
            if re.search(pat, l):
                return k
        return 0

    out = once(t, "open:%s;mdwait;imagewait;vim:25G;mdwait;nbview" % n)
    t.check("the view follows the cursor to its cell", out[0] if out else "", "top %d @24" % (line_of(r"^24: *$") - 1))
    mars, words = line_of(r"^10: .* Mars "), line_of(r"^4: .*The planets")
    out = once(t, "open:%s;mdwait;imagewait;mdwait;nbclick:%d;docdump:0;dump;nbclick:%d;docdump:0" % (n, mars - 1, words - 1))
    t.check("a click on an output: the cursor to its cell's first line; on Markdown, to its line", J(out, "#"), "#> |df#H(>[n.ipynb*] | [Notebook: n.ipynb*])0.50##> |# The **planets**.#")


def test_preview_beside(t):
    # Cmd+Shift+V: the view closed, and opened again; closing the script closes it.
    setup(t)
    n = t.path("n.ipynb")
    make(n)
    out = once(t, "open:%s;mdwait;keyof:Preview beside the file;dump;keyof:Preview beside the file;mdwait;dump;key:%s;dump" % (n, t.close))
    t.check("Cmd+Shift+V closes the view and opens it again; closing the script closes it", J(out, "#"), ">[n.ipynb*]#H(>[n.ipynb*] | [Notebook: n.ipynb*])0.50#>[untitled*]#")


def test_go_to_a_cell(t):
    # "Go to a cell…": the Markdown cells' headings, the code cells under
    # them; the one the cursor is in chosen; Return goes to the one typed for.
    setup(t)
    f = t.write("cells.py", "# %% [markdown]\n# # Load\n\n# %%\ndf = 1\n\n# %% [markdown]\n# ## Plot it\n\n# %%\nplot(df)\n")
    b = t.blit(f, size="1400x900")
    b("frame;command:Go to line;text:5;key:Return;frame;command:Go to a cell\u2026;frame")
    t.check("the outline", [re.sub(r" {2,}\S*$", "", l) for l in b("finddump")][:1], ["pick [] 4 : Load >  Cell 2: df = 1   Plot it     Cell 4: plot(df)"])
    b("text:plot(;frame;key:Return;frame")
    t.check("gone to", b.one("caretdump"), "*11:1")
    out = t.once("frame;command:Go to a cell\u2026;frame", t.write("plain.py", "x = 1\n"), size="1400x900")
    t.check("a script with none: said", any("no # %% cells" in l for l in out), True)


def test_a_changed_cell(t):
    # A cell changed since it ran: said, its outputs quieter; the model's cells.
    setup(t)
    n = t.path("n.ipynb")
    make(n)
    out = rs(once(t, "open:%s;mdwait;vim:10GAx<Esc>;mdwait;nbview;nbcells" % n))
    got = "\n".join(grep(grep(out, r"^10: "), r"In|edited|Out") + grep(out, r"^[0-9]+ (code|markdown|raw)")[:4])
    t.check(
        "a changed cell: edited, under its label; the model's cells",
        got,
        "10: In [2]:  dfx\n10:  edited\n10: Out[2]: ┌───┬──────────────┬───────┐\n1 markdown same\n2 code [1] same stream stream\n3 code [2] changed execute_result\n4 code [3] same display_data",
    )

    def mars(script):
        return "\n".join(m for l in grep(once(t, script), "Mars") for m in re.findall(r"\[#[0-9a-f]*\]Mars", l))

    got = mars("open:%s;mdwait;vim:10GAx<Esc>;mdwait;mdinks" % n)
    plain = mars("open:%s;mdwait;mdinks" % n)
    t.check("a changed cell's outputs quieter", "quieter" if got and got != plain else got, "quieter")


def test_outputs_given(t):
    # Outputs given as a kernel gives them: drawn with the count, the line
    # after the cell, and saved.
    setup(t)
    n, k = t.path("n.ipynb"), t.path("k.ipynb")
    make(n)
    shutil.copy(n, k)
    outj = t.write("out.json", '[{"output_type": "stream", "name": "stdout", "text": "ran\\n"}, {"output_type": "execute_result", "execution_count": 8, "data": {"text/plain": "1"}, "metadata": {}}]')
    out = rs(grep(once(t, "open:%s;mdwait;nbset:10,8,%s;nbset:9,8,%s;nbview;nbdump;save" % (k, outj, outj)), r"^31: |nbset|^[0-9]+: .* \| "))
    t.check(
        "a kernel's outputs: drawn, the count beside the cell, the line after it",
        "\n".join(out),
        "nbset: no such code cell, or not outputs\n31: In [8]:  x = 1\n31:\n31:         ran\n31: Out[8]: 1\n7: careful | 10: [table] | 13: [image/png] | 16: 42 | 19: [image/svg+xml] | 22: ZeroDivisionError: division by zero | 25: step 99 | 31: 1",
    )
    shutil.copy(n, k)
    out = once(t, "open:%s;mdwait;lua:print(blit.info().modified);nbset:10,8,%s;lua:print(blit.info().modified);save;lua:print(blit.info().modified)" % (k, outj))
    t.check("a kernel's outputs: the notebook changed (closing or quitting asks first), till saved", J(out, " "), "blit: false blit: true blit: false ")


BROKEN = r"""{"cells": [
 {"cell_type": "code", "execution_count": "seven", "metadata": {}, "outputs": {"not": "a list"}, "source": "a = 1"},
 {"cell_type": "code", "execution_count": 2, "metadata": {}, "outputs": [
   {"output_type": "display_data", "data": {"image/png": "!!!", "text/plain": "<Figure>"}, "metadata": {}},
   {"output_type": "display_data", "data": {"image/png": "iVBORw0KGgo="}, "metadata": {"image/png": {"width": -5}}},
   {"output_type": "execute_result", "data": {"text/plain": 42}, "metadata": {}},
   {"output_type": "error", "ename": "E", "evalue": "v", "traceback": "not a list"},
   {"output_type": "stream", "name": "stdout", "text": "\u001b[38;5;999modd\u001b[38;2;300m \u001b]8;;http://x\u001b\\link\u001b]8;;\u001b\\ \u001b["},
   {"output_type": "display_data", "data": {"application/vnd.plotly.v1+json": {}}, "metadata": {}},
   {"output_type": "execute_result", "execution_count": 2, "data": {"text/html": "<table><tr><td colspan=\"2\">wide</td></tr><tr><td rowspan=\"9\">tall</td><td>x"}, "metadata": {}},
   {"output_type": "nonsense"}, 42, "text"], "source": "b"},
 {"cell_type": "markdown", "metadata": {}, "source": 5},
 {"cell_type": "mystery", "source": ["c = 3"]}], "metadata": {"kernelspec": 1}, "nbformat": 4, "nbformat_minor": 5}
"""


def test_broken_notebooks(t):
    # Broken notebooks: JSON that is not a notebook opens as text, without a
    # view; outputs that are not what they should be are drawn as far as they go.
    setup(t)
    bad = t.write("bad.ipynb", '{"cells": "no"}\n')
    t.check("JSON that is not a notebook: as text, no view", J(once(t, "open:%s;mdwait;dump;nbview" % bad), "#"), ">[bad.ipynb*]#no notebook view#")
    broken = t.write("broken.ipynb", BROKEN)
    out = [re.sub(r" *$", "", re.sub(r"^[0-9]*: *", "", l)) for l in once(t, "open:%s;mdwait;imagewait;mdwait;nbview;nbdump" % broken)]
    t.check(
        "broken outputs drawn as far as they go",
        J(l for l in out if l),
        "top 0 @1|In [ ]:  a = 1|In [2]:  b|<Figure>|[image/png]|E: v|odd link|[application/vnd.plotly.v1+json]|Out[2]: ┌──────┬───┐|│ wide │   │|├──────┼───┤|│ tall │ x │|└──────┴───┘|In [ ]:  c = 3|odd link|",
    )


# ---------------------------------------------------------------- running cells


def plain(t):
    """A folder whose .venv's Python is python3 without its site-packages: plain
    Python wherever the tests run (IPython's tracebacks and counts differ; it
    has cases of its own, below). Its path."""
    t.write("plain/.venv/bin/python", '#!/bin/sh\nexec python3 -S "$@"\n', 0o755)
    make_run(t.path("plain", "r.ipynb"))
    return t.path("plain")


def run(t, script, env=None):
    """blit on r.ipynb (made again first): what it says."""
    make_run(t.path("plain", "r.ipynb"))
    return rs(once(t, "open:%s;mdwait;%s" % (t.path("plain", "r.ipynb"), script), env=env))


def outputs(path):
    """Each cell of a saved notebook as "count: its outputs' types (a stream's text)"."""
    out = []
    with open(path) as f:
        for c in json.load(f)["cells"]:
            if c["cell_type"] != "code":
                continue
            kinds = [o["output_type"] + ("(" + "".join(o["text"]).strip() + ")" if o["output_type"] == "stream" else "") for o in c["outputs"]]
            out.append((str(c["execution_count"]) + ": " + " ".join(kinds)).strip())
    return "\n".join(out)


def test_shift_return(t):
    # Shift+Return: the cell run in the notebook's kernel, the cursor to the
    # next cell; its outputs in the view as they would be in Jupyter, its line
    # after it, and the time it took after its "# %%"; the notebook changed, and saved with them.
    setup(t)
    p = plain(t)
    out = run(t, "lua:print(blit.info().modified);vim:7G;key:shift+Return;docdump:0;nbwait;nbkernel;mdwait;nbview;nbdump;lua:print(blit.info().modified);save;lua:print(blit.info().modified)")
    out = [l for l in grepv(out, "━") if l]
    want = """blit: false
> |import sys
python pid %s idle
top 0 @2
2:         Running
4:
4:
5: In [1]:  x = 21
6:          print('half of', x * 2)
7:          x * 2
7:
5:         half of 42
5: Out[1]: 42
9:
9:
10: In [ ]:  import sys
11:          print('careful', file=sys.stderr)
12:          1/0
12:
14:
14:
15: In [ ]:  y = x + 1
16:          y
16:
4: TIME | 7: 42
blit: true
blit: false""" % pid_of(out)
    t.check("Shift+Return: run in the kernel, the cursor to the next cell, its outputs shown and its count, with the time it took; the notebook changed, and saved", "\n".join(took(l) for l in out), want)
    t.check("saved: the cell's outputs and count, as Jupyter writes them", outputs(p + "/r.ipynb"), "1: stream(half of 42) execute_result\nNone:\nNone:")
    with open(p + "/r.ipynb") as f:
        outs = json.load(f)["cells"][1]["outputs"]
    t.check("saved: a stream's text and text/plain as their lines, as Jupyter writes them", json.dumps(outs[0]["text"]) + " " + json.dumps(outs[1]["data"]["text/plain"]), '["half of 42\\n"] ["42"]')


def test_an_error_and_run_all(t):
    # An error: its traceback (the cell's own lines, not the kernel's), and
    # with it the cells after it, run with it, do not run (as in Jupyter).
    setup(t)
    p = plain(t)
    al = run(t, "command:Run all the cells;nbwait;nbcells;mdwait;nbview")
    t.check("run all, an error: the cells after it not run", "\n".join(grep(al, r"^[0-9] (code|markdown)")), "1 markdown same\n2 code [1] same stream execute_result\n3 code [2] same stream error\n4 code [ ] same")
    rows = [re.sub(r"^[0-9]*: *", "", l) for l in grepv(grep(al, r"^10: "), r"In \[")]
    t.check("an error's traceback, its stderr before it", J(l for l in rows if l), 'careful|Traceback (most recent call last):|File "<cell 2>", line 3, in <module>|1/0|~^~|ZeroDivisionError: division by zero|')
    # Run all with no error: each in turn, counted in order.
    out = run(t, "vim:12Gdd;command:Run all the cells;nbwait;nbcells;save")
    t.check("run all: each cell in turn", "\n".join(out), "1 markdown same\n2 code [1] same stream execute_result\n3 code [2] same stream\n4 code [3] same execute_result")
    t.check("run all, saved", outputs(p + "/r.ipynb"), "1: stream(half of 42) execute_result\n2: stream(careful)\n3: execute_result")
    # Compared with disk once saved: the notebook as it would be saved, the same.
    out = run(t, "save;command:Compare with disk;frame;lsptext")
    t.check("a notebook compared with disk, as it is saved", out[-1] if out else "", "(the same as now)")


def test_an_interrupt(t):
    # While a cell runs: In [*], it and those waiting; what it has printed so
    # far shown. An interrupt: KeyboardInterrupt in it, at once, and the cells
    # waiting do not run. (How long it took is what "at once" is tested by.)
    setup(t)
    plain(t)
    start = time.time()
    al = run(t, "vim:7GA<CR>import time<CR>print('before', flush=True)<CR>time.sleep(30)<Esc>;command:Run all the cells;nbwait:started;nbkernel;nbcells;mdwait;nbview;command:Interrupt the kernel;nbwait;nbkernel;nbcells;nbview")
    took = time.time() - start
    t.check("running: In [*], it and the cells waiting", "\n".join(re.sub(r"pid [0-9]*", "pid P", l, count=1) for l in al[:5]), "python pid P running 2 waiting\n1 markdown same\n2 code [*] same stream\n3 code [*] same\n4 code [*] same")
    rows = [re.sub(r"^5: *", "", re.sub(r"pid [0-9]*", "pid P", l, count=1)) for l in grep(al[5:], r"^(5: In|5: *before|5: *KeyboardInterrupt|python pid|[0-9] code)")]
    t.check(
        "interrupted: KeyboardInterrupt in the cell, the cells waiting not run",
        J(rows),
        "In [*]:  x = 21|before|python pid P idle|2 code [1] same stream error|3 code [ ] same|4 code [ ] same|In [1]:  x = 21|before|KeyboardInterrupt|",
    )
    t.check("interrupted at once, not after the sleep", "soon" if took < 20 else str(int(took)), "soon")


def test_restart(t):
    # Restart: what was defined is gone, and the counts start again.
    setup(t)
    plain(t)
    al = run(t, "vim:7G;key:shift+Return;nbwait;nbkernel;command:Restart the kernel;nbwait;nbkernel;vim:16G;key:shift+Return;nbwait;nbcells;mdwait;nbview")
    pids = [m.group(1) for m in (re.match(r"^python pid ([0-9]*) idle$", l) for l in al) if m]
    ok = len(pids) == 2 and pids[0] != pids[1] and gone(pids[0]) == "gone"
    t.check("restarted: another process, the one before it gone", "new" if ok else " ".join(pids) + " ", "new")
    rows = [re.sub(r"^[0-9]*: *", "", l) for l in grep(al, r"^[0-9] code|NameError")]
    t.check("restarted: x not defined, counted from 1", J(rows), "2 code [1] same stream execute_result|3 code [ ] same|4 code [1] same error|NameError: name 'x' is not defined|")


def test_changed_after_it_ran(t):
    # A cell changed after it ran keeps its outputs, said to be of other code,
    # and saving keeps them (as Jupyter does); run again, they are its own.
    setup(t)
    p = plain(t)
    al = run(t, "vim:7G;key:shift+Return;nbwait;vim:7GA + 1<Esc>;nbcells;mdwait;nbview;save;nbcells")
    codes = grep(al, r"^2 code")
    t.check("a cell changed after it ran: its outputs kept, of other code", codes[0] if codes else "", "2 code [1] changed stream execute_result")
    t.check("a cell changed after it ran: said in the view", "\n".join(re.sub(r" +", " ", l) for l in grep(al, r"^[0-9]+: +edited")), "6: edited print('half of', x * 2)")
    t.check("a cell changed after it ran: still said once saved", codes[-1] if codes else "", "2 code [1] changed stream execute_result")
    t.check("a cell changed after it ran: saved with its outputs", outputs(p + "/r.ipynb").split("\n")[0], "1: stream(half of 42) execute_result")
    out = run(t, "vim:7GA + 1<Esc>;vim:7G;key:shift+Return;nbwait;nbcells;nbdump")
    t.check("run again: its own outputs", "\n".join(took(l) for l in grep(out, r"^2 code|7: 43$")), "2 code [1] same stream execute_result\n4: TIME | 7: 43")


def test_the_status_bar(t):
    # The status bar says what the kernel is (Python or IPython, its version,
    # what it runs in) and whether it is running a cell; on the view's tab too.
    setup(t)
    plain(t)
    out = run(t, "frame;statusdump;vim:7GA<CR>import time<CR>time.sleep(30)<Esc>;vim:7G;key:shift+Return;nbwait:started;frame;statusdump;command:Interrupt the kernel;nbwait;frame;statusdump;key:cmd+alt+Right;frame;statusdump")
    rows = [re.sub(r" Ln .*", "", re.sub(r"Python [0-9][0-9.a-z+]* \([^)]*\)", "Python V (P)", re.sub(r".*\| ", "", l), count=1), count=1) for l in grep(out, r"r\.ipynb")]
    t.check("the status bar: the kernel, and whether it is busy", J(rows), "no kernel|Python V (P) · busy|Python V (P) · idle|Python V (P) · idle|")


def test_nan(t):
    # A result whose JSON has NaN and infinities (which JSON has no word for):
    # shown, as null, and text that says NaN as it is.
    setup(t)
    p = plain(t)
    code = "class J:\n    def _repr_json_(self):\n        return {'a': float('nan'), 'b': 'NaN here', 'c': [float('-inf'), 1.5]}\nJ()"
    write_json(p + "/nan.ipynb", {"cells": [{"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [], "source": code}], "metadata": {}, "nbformat": 4, "nbformat_minor": 5}, pretty=False)
    out = once(t, "open:%s/nan.ipynb;mdwait;vim:2G;key:shift+Return;nbwait;nbcells;mdwait;nbview" % p)
    rows = [re.sub(r" +", " ", re.sub(r"^Out\[1\]: *", "", re.sub(r"^[0-9]*: *", "", l))) for l in grepv(grep(out, r'^1 code|"[abc]"|null|1\.5'), "inf'")]
    t.check("a result with NaN in its JSON: shown, as null", J(rows), '1 code [1] same execute_result|"a": null,|"b": "NaN here",|"c": [|null,|1.5|')


def test_the_kernels_start_words(t):
    # blit.opt.python.kernel_wrap: the words the kernel's Python is run under
    # (srun, apptainer exec IMG; env here, which sets a variable for it).
    setup(t)
    p = plain(t)
    t.init(INIT + 'blit.opt.python.kernel_wrap = {"env", "BLIT_UNDER=the wrap"}\n')
    write_json(p + "/wrap.ipynb", {"cells": [{"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [], "source": "import os\nprint(os.environ.get('BLIT_UNDER'))"}], "metadata": {}, "nbformat": 4, "nbformat_minor": 5}, pretty=False)
    out = once(t, "open:%s/wrap.ipynb;mdwait;vim:2G;key:shift+Return;nbwait;mdwait;nbview" % p)
    t.check("run under the words given", [re.sub(r"^[0-9]*: *", "", l).strip() for l in grep(out, r"the wrap")], ["the wrap"])


def test_a_cells_terminal_width(t):
    # A cell's terminal (COLUMNS) is as wide as the view draws its outputs: a
    # rule as wide as it fills a row, whatever the window's width.
    setup(t)
    p = plain(t)
    write_json(
        p + "/cols.ipynb",
        {"cells": [{"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [], "source": "import shutil\nprint('-' * shutil.get_terminal_size().columns)"}], "metadata": {}, "nbformat": 4, "nbformat_minor": 5},
        pretty=False,
    )

    def rule(size):
        out = t.once("open:%s/cols.ipynb;mdwait;vim:2G;key:shift+Return;nbwait;mdwait;nbview" % p, size=size)
        return [len(re.sub(r"^[0-9]*: *", "", l)) for l in grep(out, r"^[0-9]+: *-+ *$")]

    wide, narrow = rule("2400x1500"), rule("1400x1000")
    ok = len(wide) == 1 and len(narrow) == 1 and wide != narrow
    t.check("a cell's terminal as wide as the view's outputs", "fits" if ok else "%s/%s" % (J(wide and map(str, wide) or [], " "), J(narrow and map(str, narrow) or [], " ")), "fits")


def test_twenty_megabytes(t):
    # 20 MB printed over a few seconds: the main thread takes it in in time
    # that grows as the output does (the model given it a few times a second,
    # a long text cut to what the view shows), and all of it is saved. (The
    # cell paces its own output, and nbspent measures the main thread's time:
    # time is what is tested.)
    setup(t)
    p = plain(t)
    code = "import sys, time\nfor i in range(100):\n    sys.stdout.write(('x' * 99 + '\\n') * 2000)\n    time.sleep(0.02)\nprint('end')"
    write_json(p + "/big.ipynb", {"cells": [{"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [], "source": code}], "metadata": {}, "nbformat": 4, "nbformat_minor": 5}, pretty=False)
    out = once(t, "open:%s/big.ipynb;mdwait;vim:2G;clock;key:shift+Return;nbwait;nbspent:400;mdwait;nbview;save" % p)
    got = J(re.sub(r"^[0-9]*: *", "", l) for l in grep(out, r"kernels taken|more lines"))
    with open(p + "/big.ipynb") as f:
        text = "".join(json.load(f)["cells"][0]["outputs"][0]["text"])
    got += " %d %d" % (len(text), text.count("\n"))
    t.check("20 MB printed: taken in at once, shown cut, saved whole", got, "kernels taken in within 400 ms|… 199971 more lines| 20000004 200001")


SPAWN = "import subprocess<CR>p = subprocess.Popen(['sleep', '60'])<CR>print('child', p.pid)<CR>"


def child_of(lines):
    for l in lines:
        m = re.match(r"^5: *child ([0-9]*)$", l)
        if m:
            return m.group(1)
    return ""


def test_no_process_left_behind(t):
    # No process left behind: the kernel (and what a cell started) ends with
    # the notebook's tab, and with blit. (Each waited for to be gone, as it
    # is once its end has been taken.)
    setup(t)
    p = plain(t)
    make_run(p + "/r.ipynb")
    b = t.blit(size=SIZE)
    out = rs(b("open:%s/r.ipynb;mdwait;vim:7GA<CR>%s<Esc>;vim:7G;key:shift+Return;nbwait;nbkernel;nbview;save;key:%s;dump" % (p, SPAWN, t.close)))
    kernel, child = pid_of(out), child_of(out)
    got = gone(kernel, child) if kernel and child else "kernel %r, child %r" % (kernel, child)
    t.check("the notebook closed: its kernel and what it started, gone", got, "gone")
    b.close()
    out = run(t, "vim:7GA<CR>%s<Esc>;vim:7G;key:shift+Return;nbwait;nbkernel;nbview" % SPAWN)
    kernel, child = pid_of(out), child_of(out)
    got = gone(kernel, child) if kernel and child else "kernel %r, child %r" % (kernel, child)
    t.check("blit quit: its kernels and what they started, gone", got, "gone")


def test_a_kernel_that_cannot_run(t):
    # A kernel that cannot run (the folder's Python is not one): said, and the
    # cell is not left waiting.
    setup(t)
    p = plain(t)
    os.makedirs(t.path("broken"))
    shutil.copy(p + "/r.ipynb", t.path("broken", "r.ipynb"))
    t.write("broken/.venv/bin/python", '#!/bin/sh\necho "not a Python" >&2\nexit 1\n', 0o755)
    out = grep(once(t, "open:%s;mdwait;vim:7G;key:shift+Return;nbwait;frame;nbcells;nbkernel" % t.path("broken", "r.ipynb")), r"^blit: |^2 code|kernel")
    got = "\n".join(out)
    if re.match(r"(?s)^blit: The kernel has stopped: not a Python.*2 code \[ \] same.*no kernel$", got):
        got = "said"
    t.check("a kernel that cannot start: said, nothing left waiting", got, "said")
    # Its Python not installed at all (python3, and uv for a uv project): which, and where.
    nopy = t.path("nopy")
    subprocess.run(["sh", "-c", '. "$1/without.sh" && without "$2" python3 uv', "sh", t.here, nopy], check=True)
    for d in ("nopy-plain", "nopy-uv"):
        os.makedirs(t.path(d))
        shutil.copy(p + "/r.ipynb", t.path(d, "r.ipynb"))
    t.write("nopy-uv/uv.lock", "")
    for d, prog in (("nopy-plain", "python3"), ("nopy-uv", "uv")):
        out = grep(once(t, "open:%s;mdwait;vim:7G;key:shift+Return;nbwait;frame" % t.path(d, "r.ipynb"), env={"PATH": nopy}), r"^blit: The kernel")
        t.check("a kernel whose %s is not installed: said so" % prog, "\n".join(out), "blit: The kernel has stopped: %s is not installed on %s" % (prog, t.machine))


def test_a_subproject(t):
    # A notebook in a subproject of the folder being worked in (its own
    # pyproject.toml and .venv): its kernel run with the subproject's Python,
    # not the project's (each Python writes what it is asked to run).
    setup(t)
    p = plain(t)
    os.makedirs(t.path("proj", "sub"))
    shutil.copy(p + "/r.ipynb", t.path("proj", "sub", "r.ipynb"))
    t.write("proj/sub/pyproject.toml", '[project]\nname = "sub"\n')
    kernels = t.path("kernels")
    for py in ("proj/.venv/bin/python", "proj/sub/.venv/bin/python"):
        t.write(py, '#!/bin/sh\n[ "$1" = -c ] || echo "$0 ${1##*/}" >>"%s"\nexec python3 -S "$@"\n' % kernels, 0o755)
    once(t, "workdir:%s;open:%s;mdwait;vim:7G;key:shift+Return;nbwait" % (t.path("proj"), t.path("proj", "sub", "r.ipynb")))
    with open(kernels) as f:
        got = J(re.sub(r"kernel-[0-9a-f]*\.py", "kernel-H.py", l.rstrip("\n").replace(t.dir, "@"), count=1) for l in f)
    t.check("a notebook in a subproject: its kernel run with the subproject's Python", got, "@/proj/sub/.venv/bin/python kernel-H.py|")


def remote_env(t, there, **extra):
    e = {"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": there}
    e.update(extra)
    return e


def agent_pids(there):
    """The agents blit started there (this test's own: their path is in its folder)."""
    ps = subprocess.run(["ps", "-axo", "pid=,command="], stdout=subprocess.PIPE, text=True).stdout
    agent = there + "/.cache/blit/blit-agent"
    return [int(l.split(None, 1)[0]) for l in ps.splitlines() if agent in l and len(l.split(None, 1)) == 2]


def test_on_another_machine(t):
    # A notebook on another machine (tests/fake-ssh.sh standing in for ssh,
    # its home a folder here): read as one, its kernel run there (the helper
    # written to blit's cache there), Ctrl+C sent there, saved as a notebook,
    # and nothing left running there.
    setup(t)
    p = plain(t)
    there = t.path("there")
    t.write("there/work/.venv/bin/python", open(p + "/.venv/bin/python").read(), 0o755)
    make_run(there + "/work/r.ipynb")
    env = remote_env(t, there)
    out = rs(
        once(
            t,
            "open:ssh://box%s/work/r.ipynb;remotewait;mdwait;dump;vim:7G;key:shift+Return;nbwait;nbkernel;vim:11GA<CR>import time<CR>time.sleep(30)<Esc>;vim:10G;key:shift+Return;nbwait:started;command:Interrupt the kernel;nbwait;nbcells;mdwait;nbview;save;remotewait" % there,
            env=env,
        )
    )
    kernel = pid_of(out)
    left = gone(*([kernel] if kernel else []))
    rows = [re.sub(r"^[0-9]*: *", "", l) for l in grep(out, r"^H\(|^[0-9] code|KeyboardInterrupt$|^5: +half")]
    t.check(
        "on another machine: run there, interrupted there",
        J(rows),
        "H(>[r.ipynb*] | [Notebook: r.ipynb*])0.50|2 code [1] same stream execute_result|3 code [2] same stream error|4 code [ ] same|half of 42|KeyboardInterrupt|",
    )
    helpers = [n for n in os.listdir(there + "/.cache/blit") if re.match(r"^kernel-[0-9a-f]*\.py$", n)]
    got = "%d %s %s" % (len(helpers), J(outputs(there + "/work/r.ipynb").split("\n")), left)
    t.check("on another machine: the helper written there once, saved as a notebook, nothing left running", got, "1 1: stream(half of 42) execute_result|2: stream(careful) error|None:| gone")
    # A cell there that writes files: once it has run, the tree lists the one
    # it made and the open one it wrote is read again (nothing watches the disk there).
    t.write("there/w/.venv/bin/python", open(p + "/.venv/bin/python").read(), 0o755)
    t.write("there/w/notes.txt", "one\n")
    cells = [
        {"cell_type": "markdown", "metadata": {}, "source": ["# Writing"]},
        {"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [], "source": ["open('made.txt', 'w').close()\n", "open('notes.txt', 'a').write('two\\n')"]},
    ]
    write_json(there + "/w/w.ipynb", {"cells": cells, "metadata": {"language_info": {"name": "python"}}, "nbformat": 4, "nbformat_minor": 5})
    out = once(
        t,
        "remotewait;key:cmd+shift+E;treewait;frame;treedump;key:Escape;open:ssh://box%s/w/w.ipynb;remotewait;mdwait;vim:7G;key:shift+Return;nbwait;ranwait;remotewait;treewait;frame;treedump;open:ssh://box%s/w/notes.txt;lsptext" % (there, there),
        "ssh://box%s/w/notes.txt" % there,
        env=env,
    )
    t.check("a cell there that has run: the tree and the open file there looked at again", J(re.sub(r"@[0-9]*", "", l) for l in grep(out, r"^tree:|^one|^ranwait")), "tree: .venv/ notes.txt w.ipynb|tree: .venv/ made.txt notes.txt w.ipynb|one / two / |")
    # A slow host: the notebook comes after the keyboard has gone to another
    # split, and its view opens beside it without taking the keyboard back.
    make_run(there + "/work/r.ipynb")
    out = once(t, "open:ssh://box%s/work/r.ipynb;key:cmd+\\;key:Escape;frame;dump;remotewait;mdwait;frame;dump" % there, env=remote_env(t, there, BLIT_FAKE_SLOW="0.3"))
    t.check("a slow host: the view opens, the keyboard stays where it went", J(out), "H([r.ipynb*] | >[untitled*])0.50|H(H([r.ipynb*] | [Notebook: r.ipynb*])0.50 | >[untitled*])0.50|")
    # Two blits writing the helper there at once each write their own file
    # first (here: another's half-written one is in the way).
    helper = [n for n in os.listdir(there + "/.cache/blit") if re.match(r"^kernel-[0-9a-f]*\.py$", n)][0]
    os.remove(there + "/.cache/blit/" + helper)
    os.mkdir(there + "/.cache/blit/" + helper + ".part")
    out = grep(once(t, "open:ssh://box%s/work/r.ipynb;remotewait;mdwait;vim:7G;key:shift+Return;nbwait;nbcells" % there, env=env), r"^2 code|kernel")
    t.check("the helper written there beside another's half-written one", "\n".join(out), "2 code [1] same stream execute_result")
    os.rmdir(there + "/.cache/blit/" + helper + ".part")
    # The kernel there lost with the machine's agent (killed, as a restart does):
    # said once connected again (by itself), and the status bar's kernel says so
    # (in red) until a cell starts another. (The agent killed by its pid; the
    # kernel's end, heard once connected again, waited for: nbwait:ended.)
    b = t.blit(size=SIZE, env=env)
    said = []

    def do(script):
        a = b._send({"script": script})
        said.extend(a.get("log", []) + a.get("out", []))

    do("open:ssh://box%s/work/r.ipynb;remotewait;mdwait;vim:7G;key:shift+Return;nbwait;nbkernel" % there)
    for pid in agent_pids(there):
        os.kill(pid, signal.SIGKILL)
    do("remotelost;remoteback;nbwait:ended;nbwait;frame;nbkernel;statusdump;key:shift+Return;nbwait;nbkernel")
    b.close()
    rows = [re.sub(r".*\| (kernel lost with box).*", r"\1", re.sub(r"pid [0-9]*", "pid P", l, count=1)) for l in grep(said, r"^blit: The kernel|^lost|^python|kernel lost")]
    t.check("the connection lost under a kernel there: said, and in the status bar", J(rows), "python pid P idle|blit: The kernel has stopped: the connection to box was lost|lost with box|kernel lost with box|python pid P idle|")


def test_ipython(t):
    # With IPython, where python3 has it: its display hooks, magics and tracebacks.
    setup(t)
    if subprocess.run(["python3", "-c", "import IPython"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode != 0:
        t.skip("no IPython for python3 here")
    os.makedirs(t.path("ipython"))
    make_run(t.path("ipython", "r.ipynb"))
    al = rs(once(t, "open:%s;mdwait;vim:7GA<CR>from IPython.display import Markdown, display<CR>display(Markdown('**rich**'))<CR>%%time 1<Esc>;command:Run all the cells;nbwait;nbkernel;nbcells;mdwait;mdinks" % t.path("ipython", "r.ipynb")))
    rows = grepv(grep([re.sub(r"\[#[0-9a-f]*\]", "", l) for l in al], r"^ipython|^[0-9] code|rich|Wall time|ZeroDivisionError|Out\["), r"display\(")
    rows = [re.sub(r" +", " ", re.sub(r"^ *", "", re.sub(r"Wall time: .*", "Wall time", re.sub(r"^[0-9]*: *", "", re.sub(r"pid [0-9]*", "pid P", l, count=1))))) for l in rows]
    t.check(
        "IPython: display(), a magic, its counts, a traceback",
        J(rows),
        "ipython pid P idle|2 code [1] same stream display_data stream execute_result|3 code [2] same stream error|4 code [ ] same|rich|Wall time|Out[1]: 1|ZeroDivisionError Traceback (most recent call last)|ZeroDivisionError: division by zero|",
    )
    t.check("IPython: its traceback in colour", coloured(al, r".*\[#([0-9a-f]*)\]ZeroDivisionError\[#([0-9a-f]*)\] *Traceback.*"), "coloured")



def test_widgets_and_bars(t):
    # Outputs that need Jupyter's widgets: a widget said in a line, as the
    # notebook kept its state (tqdm's bar as text, a slider's value), else
    # as it showed itself; and tqdm's bars, tqdm.notebook's too, run here
    # as text that moves (no widget left at 0%).
    setup(t)

    def code(s, outputs=()):
        return {"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": list(outputs), "source": src(s)}

    def view(mid, plain):
        return [{"data": {"application/vnd.jupyter.widget-view+json": {"model_id": mid, "version_major": 2, "version_minor": 0}, "text/plain": plain},
                 "metadata": {}, "output_type": "display_data"}]

    state = {"s1": {"model_name": "IntSliderModel", "state": {"description": "n", "value": 7, "min": 0, "max": 10}},
             "b": {"model_name": "HBoxModel", "state": {"children": ["IPY_MODEL_h1", "IPY_MODEL_p", "IPY_MODEL_h2"]}},
             "h1": {"model_name": "HTMLModel", "state": {"value": " 40%"}},
             "p": {"model_name": "FloatProgressModel", "state": {"value": 2, "min": 0, "max": 5, "bar_style": ""}},
             "h2": {"model_name": "HTMLModel", "state": {"value": " 2/5 [00:01&lt;00:01, 1.50it/s]"}}}
    path = t.path("s.ipynb")
    write_json(path, {"cells": [code("w.IntSlider(description='n')", view("s1", "IntSlider(value=0, description='n')")),
                                code("for i in tqdm(range(5)): pass", view("b", "  0%|          | 0/5 [00:00<?, ?it/s]")),
                                code("w.Button()", view("gone", "Button(style=ButtonStyle())"))],
                      "metadata": {"language_info": {"name": "python"},
                                   "widgets": {"application/vnd.jupyter.widget-state+json": {"state": state, "version_major": 2, "version_minor": 0}}},
                      "nbformat": 4, "nbformat_minor": 5})
    rows = [re.sub(r"^[0-9]*: *", "", l) for l in rs(once(t, "open:%s;mdwait;nbview" % path)) if re.match(r"^[0-9]*:  {8}", l)]
    t.check("widgets in a line each: as kept (a slider, tqdm's bar), else as shown", J(rows), "40%|████      | 2/5 [00:01<00:01, 1.50it/s]|".join(["IntSlider n = 7 (0 to 10)|", "Button(style=ButtonStyle())|"]))
    if subprocess.run(["python3", "-c", "import tqdm"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode != 0:
        return t.skip("no tqdm for python3 here")
    path = t.path("bars.ipynb")
    write_json(path, {"cells": [code("from tqdm.auto import tqdm\nfor i in tqdm(range(30)): pass"), code("from tqdm.notebook import tqdm\nfor i in tqdm(range(5)): pass")],
                      "metadata": {"language_info": {"name": "python"}}, "nbformat": 4, "nbformat_minor": 5})
    rows = [re.sub(r"\[00:00.*", "[...]", re.sub(r"^[0-9]*: *", "", l)) for l in rs(once(t, "open:%s;mdwait;command:Run all the cells;nbwait;mdwait;nbview" % path)) if "it/s]" in l]
    t.check("tqdm.auto and tqdm.notebook as text, run to their end", J(rows), "100%|██████████| 30/30 [...]|100%|██████████| 5/5 [...]|")


def test_cell_commands(t):
    # Jupyter's cell commands on a script's "# %%" cells (any Python file's,
    # as a notebook's): each cell's kind and first line after each, the
    # cursor's starred; undone in one step.
    setup(t)
    p = t.write("s.py", "# %%\na = 1\n\n# %%\nb = 2\nc = 3\n\n# %% [markdown]\n# Title\n# words\n")
    cases = [
        ("vim:2G", "*code:a = 1 | code:b = 2 | markdown:Title"),
        ("vim:2G;command:Move the cell down", "code:b = 2 | *code:a = 1 | markdown:Title"),
        ("vim:5G;command:Move the cell up", "*code:b = 2 | code:a = 1 | markdown:Title"),
        ("vim:2G;command:Insert a cell below", "code:a = 1 | *code: | code:b = 2 | markdown:Title"),
        ("vim:9G;command:Insert a cell below", "code:a = 1 | code:b = 2 | markdown:Title | *code:"),
        ("vim:5G;command:Insert a cell above", "code:a = 1 | *code: | code:b = 2 | markdown:Title"),
        ("vim:6G0;command:Split the cell at the cursor", "code:a = 1 | code:b = 2 | *code:c = 3 | markdown:Title"),
        ("vim:2G;command:Merge the cell with the next", "*code:a = 1 | markdown:Title"),
        ("vim:9G;command:Make the cell code", "code:a = 1 | code:b = 2 | *code:Title"),
        ("vim:5G;command:Make the cell Markdown", "code:a = 1 | *markdown:b = 2 | markdown:Title"),
        ("vim:5G;command:Delete the cell", "code:a = 1 | *markdown:Title"),
        ("vim:9G;command:Delete the cell", "code:a = 1 | *code:b = 2"),
        ("vim:2G;command:Go to the next cell;command:Go to the next cell;command:Go to the previous cell", "code:a = 1 | *code:b = 2 | markdown:Title"),
        ("vim:2G;command:Move the cell down;key:%s" % ("cmd+z" if t.mac else "ctrl+z"), "*code:a = 1 | code:b = 2 | markdown:Title"),
    ]
    for script, want in cases:
        t.check(script.replace("vim:", "").replace("command:", ""), once(t, "open:%s;%s;celldump" % (p, script))[-1], want)
    once(t, "open:%s;vim:9G;command:Make the cell code;command:Make the cell Markdown;save" % p)
    t.check("a Markdown cell made code: its comment marks off, and back", open(p).read(),
            "# %%\na = 1\n\n# %%\nb = 2\nc = 3\n\n# %% [markdown]\n# Title\n# words\n")
    once(t, "open:%s;vim:2G;command:Merge the cell with the next;save" % p)
    t.check("merged, the cells' text as one", open(p).read(), "# %%\na = 1\nb = 2\nc = 3\n\n# %% [markdown]\n# Title\n# words\n")
    # In a notebook: Ctrl+Return runs the cell and stays; the cells above,
    # and from here down; a cell's outputs cleared, and all of them.
    plain(t)
    out = run(t, "vim:7G;key:ctrl+Return;nbwait;celldump;nbcells")
    t.check("Ctrl+Return: run, the cursor staying", J(out[:2]), "markdown:# Running | *code:x = 21 | code:import sys | code:y = x + 1|1 markdown same|")
    t.check("Ctrl+Return: only it ran", J(grep(out, r"^[0-9] code")), "2 code [1] same stream execute_result|3 code [ ] same|4 code [ ] same|")
    out = run(t, "vim:15G;command:Run the cells above;nbwait;nbcells")
    t.check("the cells above, not this one", J(grep(out, r"^[0-9] code")), "2 code [1] same stream execute_result|3 code [2] same stream error|4 code [ ] same|")
    out = run(t, "vim:7G;command:Run all the cells;nbwait;vim:7G;command:Clear the cell's outputs;nbcells;command:Clear all the outputs;nbcells")
    t.check("a cell's outputs cleared, then all", J(grep(out, r"^[0-9] code")), "2 code [ ] same|3 code [2] same stream error|4 code [ ] same|2 code [ ] same|3 code [ ] same|4 code [ ] same|")


def test_traceback_links(t):
    # A traceback's places in the view go there: a cell's line (plain
    # Python's "<cell N>", IPython's "Cell In[N]"), a module's file and line.
    setup(t)
    p = plain(t)
    t.write("plain/mod.py", "def boom():\n    raise ValueError('no')\n")
    nb = t.path("plain", "r.ipynb")

    def code(s):
        return {"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [], "source": src(s)}

    write_json(nb, {"cells": [code("x = 1"), code("import mod\nmod.boom()")], "metadata": {"language_info": {"name": "python"}}, "nbformat": 4, "nbformat_minor": 5})
    out = once(t, "open:%s;mdwait;command:Run all the cells;nbwait;mdwait;mdlooks" % nb)
    links = sorted(set(re.findall(r">([a-z]+:[^\]]*)\]", "\n".join(out))))
    t.check("its places as links: the cell's line, the module's", J(links, " "), "cell:2:2 trace:%s/mod.py:2 " % p)
    out = once(t, "open:%s;mdwait;command:Run all the cells;nbwait;mdwait;mdclick:cell:2:2;frame;statusdump;mdclick:trace:%s/mod.py:2;frame;statusdump" % (nb, p))
    rows = [re.search(r"Ln [0-9]*", l).group(0) for l in out if "Ln " in l]
    names = [l.split(" |")[0] for l in out if "Ln " in l]
    t.check("clicked: the cell's line in the script, then the module's line", J(rows), "Ln 6|Ln 2|")
    t.check("the module opened", names[-1:], ["mod.py"])


def test_kernel_completion(t):
    # Completion in a notebook from its kernel once it runs: what a value
    # has (an object's attributes, after a dot), with the file's words; in
    # plain Python (rlcompleter) and with IPython's completer.
    setup(t)

    def code(s):
        return {"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [], "source": src(s)}

    for kind in ("plain", "ipython"):
        if kind == "ipython" and subprocess.run(["python3", "-c", "import IPython"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode != 0:
            continue
        p = plain(t) if kind == "plain" else t.path("ipy")
        os.makedirs(p, exist_ok=True)
        nb = os.path.join(p, "c.ipynb")
        write_json(nb, {"cells": [code("import types\nearth = types.SimpleNamespace(**{'mo' + 'ons_known': 2, 'ma' + 'ss_kg': 6e24})"), code("x = 1")],
                        "metadata": {"language_info": {"name": "python"}}, "nbformat": 4, "nbformat_minor": 5})
        out = once(t, "open:%s;mdwait;vim:2G;key:shift+Return;nbwait;vim:5GA<CR>;text:earth.;text:m;nbwait;frame;compdump" % nb)
        rows = out[-1].split(" | ")
        t.check("%s: after a dot, the value's attributes from the kernel, before the file's words" % kind, [r.split("  ")[0] for r in rows[:2]], ["mass_kg", "moons_known"])
        t.check("%s: said to be the kernel's" % kind, all("kernel" in r for r in rows[:2]), True)
        out = once(t, "open:%s;mdwait;vim:2G;key:shift+Return;nbwait;vim:5GA<CR>;text:earth.;text:mo;nbwait;frame;key:Return;frame;lsptext" % nb)
        t.check("%s: accepted" % kind, "# %% / earth.moons_known / x = 1" in out[-1], True)
        # Characters of several bytes before the cursor, in its cell and on its line.
        out = once(t, "open:%s;mdwait;vim:2G;key:shift+Return;nbwait;vim:5GA<CR>;text:# \u00e9\u00e8\u00ea \u6f22\u5b57 \U0001f600;key:Return;text:s = '\u00e9\u6f22' + earth.;text:mo;nbwait;frame;key:Return;frame;lsptext" % nb)
        t.check("%s: after characters of several bytes" % kind, "s = '\u00e9\u6f22' + earth.moons_known / " in out[-1], True)

def test_value_at_the_cursor(t):
    # "Show the value at the cursor": the name under the cursor (or the
    # expression chosen) worked out in the notebook's kernel, after the cells
    # before it, as a table in the table view: a list of rows, a list of
    # lists, a list of values; one that is no table, said.
    setup(t)
    plain(t)

    def code(s):
        return {"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [], "source": src(s)}

    path = t.path("plain", "v.ipynb")
    write_json(path, {"cells": [code("rows = [{'name': 'a', 'n': 1}, {'name': 'b', 'n': 2}]\ngrid = [[1, 2, 3], [4, 5, 6]]\nword = 'hi'")],
                      "metadata": {"language_info": {"name": "python"}}, "nbformat": 4, "nbformat_minor": 5})
    show = "open:%s;mdwait;vim:2G;key:shift+Return;nbwait;" % path

    def table(script):
        return rs(once(t, show + script))

    out = table("vim:2G0;command:Show the value at the cursor;nbwait;tablewait;frame;tabledump;tabsdump")
    dumped = [re.sub(r"blit-value-[0-9]+-[0-9]+", "blit-value-PID-N", l) for l in out if l.startswith("blit-value-")]
    t.check("a list of rows: a column each key, its cells", dumped[-1] if dumped else "", "blit-value-PID-N.csv 2 rows 2 cols ',' | cursor 1,1 | cols nameT n# | rows 1:a,1 2:b,2")
    t.check("its tab, named by the expression", any("Value: rows (2 rows)" in l for l in out), True)
    out = table("vim:3G0;command:Show the value at the cursor;nbwait;tablewait;frame;tabsdump")
    t.check("a list of lists", any("Value: grid (2 rows)" in l for l in out), True)
    out = table("vim:4G0;command:Show the value at the cursor;messagewait:not a table")
    t.check("a string: no table, said", any("word: not a table: builtins.str" in l for l in out), True)
    # K on a name, its kernel running: the documentation of the value it has
    # there (pydoc's, from the kernel), in the Docs tab.
    out = table("vim:4G0;vim:K;nbwait;settle;frame;tabsdump")
    t.check("K: the value's documentation, from the kernel", [l for l in out if l.startswith("Docs:") or "Docs: word" in l][-1:], ["Docs: word"])


def test_value_of_a_name_with_accents(t):
    # A name in any alphabet is a name, for the value at the cursor too.
    setup(t)
    plain(t)
    path = t.path("plain", "u.ipynb")
    write_json(path, {"cells": [{"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [], "source": src("gr\u00f6\u00dfe = [[1, 2], [3, 4]]")}],
                      "metadata": {"language_info": {"name": "python"}}, "nbformat": 4, "nbformat_minor": 5})
    out = once(t, "open:%s;mdwait;vim:2G;key:shift+Return;nbwait;vim:2G0;command:Show the value at the cursor;nbwait;tablewait;frame;tabsdump" % path)
    t.check("all of the name", any("Value: gr\u00f6\u00dfe (2 rows)" in l for l in out), True)


def test_a_programs_output_in_its_place(t):
    # What a program that a cell runs writes comes where it was written:
    # after what the cell printed before it, before what it printed after.
    setup(t)
    plain(t)
    path = t.path("plain", "order.ipynb")
    code = "import subprocess\nfor i in range(3):\n    print('cell', i, flush=True)\n    _ = subprocess.run(['echo', 'program %d' % i])\nprint('end')"
    write_json(path, {"cells": [{"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [], "source": src(code)}],
                      "metadata": {"language_info": {"name": "python"}}, "nbformat": 4, "nbformat_minor": 5})
    once(t, "open:%s;mdwait;vim:2G;key:shift+Return;nbwait;save" % path)
    t.check("in the order written", outputs(path), "1: stream(cell 0\nprogram 0\ncell 1\nprogram 1\ncell 2\nprogram 2\nend)")


def test_script_in_a_kernel(t):
    # "Run the cell in a kernel (# %%)": a Python script's cells run as a
    # notebook's, in a kernel of its own; the notebook's view beside it with
    # their outputs; Shift+Return then runs the next there. Saved, the file
    # is its text, as it was, and not changed by the outputs.
    setup(t)
    p = plain(t)
    s = t.write("plain/cells.py", "# %%\nx = 21\nprint('half of', x * 2)\n\n# %%\nx * 2\n")
    out = once(t, "open:%s;vim:2G;command:Run the cell in a kernel (# %%%%);nbwait;key:shift+Return;nbwait;mdwait;dump;nbview;lua:print(blit.info().modified);save" % s)
    out = [l for l in grepv(out, "\u2501") if l]
    t.check("the view beside it", "H(>[cells.py*] | [Notebook: cells.py*])0.50" in out, True)
    t.check("the outputs, in the view", [l for l in out if "Out[" in l or "half of 42" in l], ["2:         half of 42", "6: Out[2]: 42"])
    t.check("the outputs do not change the file", "blit: false" in out, True)
    with open(s) as f:
        t.check("saved as its text", f.read(), "# %%\nx = 21\nprint('half of', x * 2)\n\n# %%\nx * 2\n")


def test_autoreload(t):
    # python.autoreload: a module of the notebook's folder changed since a
    # cell imported it is imported again before the next cell runs.
    setup(t)
    plain(t)

    def code(s):
        return {"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [], "source": src(s)}

    mod = t.write("plain/helper.py", "def f():\n    return 'first'\n")
    path = t.path("plain", "a.ipynb")
    write_json(path, {"cells": [code("import helper\nhelper.f()"), code("helper.f()")],
                      "metadata": {"language_info": {"name": "python"}}, "nbformat": 4, "nbformat_minor": 5})
    # (Written again in the second it was written in, as long as before.)
    at = int(time.time()) - 60
    os.utime(mod, ns=(at * 10**9 + 5, at * 10**9 + 5))
    change = "lua:io.open('%s', 'w'):write(\"def f():\\n    return 'other'\\n\"):close();lua:os.execute('touch -t %s %s')" % (mod, time.strftime("%Y%m%d%H%M.%S", time.localtime(at)), mod)
    out = once(t, "open:%s;mdwait;vim:2G;key:shift+Return;nbwait;%s;vim:5G;key:shift+Return;nbwait;mdwait;nbview" % (path, change))
    t.check("imported again, changed", [l for l in out if "Out[" in l], ["2: Out[1]: 'first'", "6: Out[2]: 'other'"])
    init = t.write("noreload.lua", "blit.opt.python.autoreload = false\nblit.opt.lsp.enabled = false\n")
    t.write("plain/helper.py", "def f():\n    return 'first'\n")
    out = once(t, "open:%s;mdwait;vim:2G;key:shift+Return;nbwait;%s;vim:5G;key:shift+Return;nbwait;mdwait;nbview" % (path, change), env={"BLIT_INIT": init})
    t.check("off: as it was", [l for l in out if "Out[" in l], ["2: Out[1]: 'first'", "6: Out[2]: 'first'"])


def test_variables_list(t):
    # "Show the notebook's variables": the kernel's names (not modules,
    # functions or classes; not _ ones), each with its type, shape and the
    # start of its value, in a table that is asked for again after each
    # cell runs; Enter on one shows its value.
    setup(t)
    plain(t)

    def code(s):
        return {"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [], "source": src(s)}

    path = t.path("plain", "v.ipynb")
    write_json(path, {"cells": [code("import os\nx = 3\nword = 'hi'\nrows = [{'a': i, 'b': i * i} for i in range(40)]\ndef f():\n    pass\n_hidden = 1"), code("y = x + 1")],
                      "metadata": {"language_info": {"name": "python"}}, "nbformat": 4, "nbformat_minor": 5})
    show = "open:%s;mdwait;vim:2G;key:shift+Return;nbwait;command:Show the notebook's variables;nbwait;tablewait;frame;" % path

    def table(script):
        return rs(once(t, show + script))

    out = table("tabledump;tabsdump")
    t.check("its variables, by name", [l for l in out if l.startswith("Variables:")][:1],
            ["Variables: v.ipynb (3) 3 rows 4 cols ',' | cursor 1,1 | cols nameT typeT shape# valueT | rows 1:rows,list,40,[{'a': 0, 'b': 0}, {'a': 1, 'b': 1}, {'a': 2, 'b': 4}, {'a': 3, 'b': 9}, {'a': 4, 'b': 16}, ...] 2:word,str,,'hi' 3:x,int,,3"])
    t.check("its tab", "v.ipynb | Variables: v.ipynb (3)" in out, True)
    out = table("command:Go to the previous tab;vim:10G;key:shift+Return;nbwait;tablewait;frame;tabsdump;command:Go to the next tab;tablewait;frame;tabledump")
    t.check("after a run: asked again, in the same tab", "v.ipynb | Variables: v.ipynb (4)" in out and any(l.endswith("3:x,int,,3 4:y,int,,4") for l in out), True)
    out = table("key:Return;nbwait;tablewait;frame;tabsdump;command:Go to the previous tab;tabledump:opened")
    t.check("Enter: the value's table", "v.ipynb | Variables: v.ipynb (3) | Value: rows (40 rows)" in out and "opened: row rows" in out, True)


def test_dataframe_grid(t):
    # A DataFrame shown at the cursor stays in the kernel: the table view
    # pages its rows from there (256 at a time), and its sort, filter, find
    # and a column's figures are pandas' own, worked out in the kernel.
    # (Where python3 has pandas.)
    setup(t)
    if subprocess.run(["python3", "-c", "import pandas"], capture_output=True).returncode:
        return

    def code(s):
        return {"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [], "source": src(s)}

    os.makedirs(t.path("pd"))
    path = t.path("pd", "g.ipynb")
    write_json(path, {"cells": [code("import pandas as pd, numpy as np\nn = 3000\ndf = pd.DataFrame({'name': ['r%d' % i for i in range(n)], 'score': np.arange(n) % 97 * 1.5, 'city': ['Rome' if i % 3 == 0 else 'Oslo' for i in range(n)]})\ndf.loc[5, 'score'] = np.nan"), code("df")],
                      "metadata": {"language_info": {"name": "python"}}, "nbformat": 4, "nbformat_minor": 5})
    show = "open:%s;mdwait;command:Run all the cells;nbwait;vim:8G0;command:Show the value at the cursor;nbwait;tablewait;frame;" % path

    def last(script, pat="Value: df"):
        got = [l for l in rs(once(t, show + script)) if l.startswith(pat)]
        return got[-1] if got else ""

    t.check("the frame: its columns typed, its rows from the kernel", last("tabledump"),
            "Value: df (3000 rows) 3000 rows 3 cols kernel | cursor 1,1 | cols nameT score. cityT | rows 1:r0,0.0,Rome 2:r1,1.5,Oslo 3:r2,3.0,Oslo 4:r3,4.5,Rome 5:r4,6.0,Oslo")
    t.check("rows past the first block, fetched", "cursor 3000,1" in last("key:shift+G;tablewait;frame;tabledump") and "2962:r2961,76.5,Rome" in last("key:shift+G;tablewait;frame;tabledump"), True)
    t.check("sorted in the kernel", "sorted score up | cols nameT score. cityT | rows 1:r0,0.0,Rome 98:r97,0.0,Oslo" in last("key:l;key:s;tablewait;frame;tabledump"), True)
    t.check("sorted there by two columns", last("key:l;key:l;key:s;tablewait;key:h;key:shift+s;tablewait;key:shift+s;tablewait;key:g;key:g;frame;tablewait;frame;tabledump").split(" | cols")[0].split(" | ")[-1] + " "
            + " ".join(last("key:l;key:l;key:s;tablewait;key:h;key:shift+s;tablewait;key:shift+s;tablewait;key:g;key:g;frame;tablewait;frame;tabledump").split(" | rows ")[-1].split(" ")[:3]),
            "sorted city up, score down 194:r193,144.0,Oslo 291:r290,144.0,Oslo 485:r484,144.0,Oslo")
    # (0 to 96 times 1.5, by thirds; the one empty left out of its sum.)
    n = range(3000)
    rome, oslo = (sum(i % 97 * 1.5 for i in n if (i % 3 == 0) == r and i != 5) for r in (True, False))
    t.check("grouped there, the empty ones in no sum", last("key:l;key:l;key:g;key:b;tablewait;frame;tabledump", "city in "), "city in Value: df (3000 rows) 2 rows 3 cols ',' | cursor 1,1 | cols cityT rows# sum of score. | rows 1:Oslo,2000,%.15g 2:Rome,1000,%.15g" % (oslo, rome))
    t.check("a text filter", "(1000 shown)" in last("key:l;key:l;key:f;text:== Rome;key:Return;tablewait;frame;tabledump"), True)
    t.check("a number filter", "filter score > 140" in last("key:l;key:f;text:> 140;key:Return;tablewait;frame;tabledump"), True)
    t.check("found in the kernel", "cursor 3000,1" in last("key:/;text:r2999;key:Return;tablewait;tabledump"), True)
    t.check("a column's figures, the empty counted", last("key:l;key:i;tablewait;tabledump:info", "score:").startswith("score: rows 3000 empty 1 distinct 97 least 0 most 144"), True)
    write_json(path, {"cells": [code("import pandas as pd\ndf = pd.DataFrame({'id': [2**53, 2**53 + 1, 2**53 + 2], 'v': [0.0000001, 0.0000002, 3]})"), code("df")],
                      "metadata": {"language_info": {"name": "python"}}, "nbformat": 4, "nbformat_minor": 5})
    t.check("64-bit numbers one apart told apart", last("key:f;text:== %d;key:Return;tablewait;frame;tabledump" % (2**53 + 1)).split(" | rows ")[-1].split(":")[0], "2")
    t.check("grouped, whole numbers added to the last digit", last("command:Group the table's rows by this column;tablewait;frame;tabledump", "id in ").split(" | rows ")[-1].split(" ")[-1], "3:%d,1,3" % (2**53 + 2))
    t.check("a small number as it was typed", last("key:l;key:f;text:> 1.5e-7;key:Return;tablewait;frame;tabledump").split("(")[2].split(")")[0], "2 shown")


def test_array_as_picture(t):
    # "Show the array at the cursor as a picture": the array worked out in
    # the kernel, written as a .npy (float32; channels first, as torch has
    # them, moved last) and opened in the inspector, named by the
    # expression with its shape; one that is no picture's shape, said.
    # (Where python3 has numpy.)
    setup(t)
    if subprocess.run(["python3", "-c", "import numpy"], capture_output=True).returncode:
        t.skip("no numpy for python3 here")
    t.write("np/.venv/bin/python", '#!/bin/sh\nexec python3 "$@"\n', 0o755)

    def code(s):
        return {"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [], "source": src(s)}

    path = t.path("np", "p.ipynb")
    write_json(path, {"cells": [code("import numpy as np\nimg = np.arange(12, dtype=np.float64).reshape(3, 4)\nchw = np.zeros((3, 8, 6))\nchw[1] = 0.5\nflat = np.arange(5)")],
                      "metadata": {"language_info": {"name": "python"}}, "nbformat": 4, "nbformat_minor": 5})
    show = "open:%s;mdwait;vim:2G;key:shift+Return;nbwait;" % path

    def dump(script):
        out = rs(once(t, show + script))
        return [re.sub(r"blit-picture-[0-9]+-[0-9]+", "blit-picture-PID-N", re.sub(r" zoom \S+ middle \S+ at \S+", "", l)) for l in out if l.startswith("blit-picture-") or "Picture:" in l or "messagewait" in l]
    got = dump("vim:3G0;command:Show the array at the cursor as a picture;nbwait;imagewait;frame;imagedump;tabsdump")
    t.check("float64, rows and columns: float32 in the inspector, named by it with its shape",
            [re.sub(r" step .*? view ", " view ", l) for l in got], ["blit-picture-PID-N.npy: inspect ready npy <f4 (3, 4) 4x3x1 view grey   0 … 11   viridis", "p.ipynb | Picture: img (3 × 4)"])
    got = dump("vim:4G0;command:Show the array at the cursor as a picture;nbwait;imagewait;frame;imagedump")
    t.check("channels first: moved last", re.sub(r" step .*", "", got[0]) if got else "", "blit-picture-PID-N.npy: inspect ready npy <f4 (8, 6, 3) 6x8x3")
    got = dump("vim:6G0;command:Show the array at the cursor as a picture;messagewait:not a picture's shape")
    t.check("one row: not a picture, said", got, [])


def test_remote_array_as_picture(t):
    # A remote kernel's array as a picture, larger than an overview: the
    # array kept there and only its overview fetched (every fourth pixel,
    # here), then the part on show at the step it is drawn at; zoomed to
    # actual size, that part at step 1, its values the array's. (Where
    # python3 has numpy.)
    setup(t)
    if subprocess.run(["python3", "-c", "import numpy"], capture_output=True).returncode:
        t.skip("no numpy for python3 here")
    there = t.path("there")
    t.write("there/np/.venv/bin/python", '#!/bin/sh\nexec python3 "$@"\n', 0o755)
    write_json(there + "/np/p.ipynb", {"cells": [{"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [],
                                                  "source": src("import numpy as np\nbig = np.arange(3000)[None, :] + 10000.0 * np.arange(2000)[:, None]")}],
                                       "metadata": {"language_info": {"name": "python"}}, "nbformat": 4, "nbformat_minor": 5})
    show = "open:ssh://box%s/np/p.ipynb;remotewait;mdwait;vim:2G;key:shift+Return;nbwait;vim:3G0;command:Show the array at the cursor as a picture;nbwait;imagewait;frame;nbwait;imagewait;frame;" % there
    out = rs(once(t, show + "imagedump;key:1;frame;nbwait;imagewait;frame;imagedump;mouse:400,300;frame;imagedump", env=remote_env(t, there)))
    got = [re.sub(r" zoom .*", "", re.sub(r"blit-picture-[0-9]+-[0-9]+", "blit-picture-PID-N", l)) for l in out if l.startswith("blit-picture-")]
    t.check("the overview fetched, then the part on show (all of it, fitted) at step 2", re.sub(r" step \d+ tiles .* remote | view .*", " ", got[0]) if got else "",
            "blit-picture-PID-N.npy: inspect ready npy <f4 (500, 750) 3000x2000x1 overview 750x500 at step 4 parts 1 part 0,0 1500x1000 at step 2 ")
    t.check("actual size: a part at step 1", re.search(r"parts (\d+) part \S+ \S+ at step (\d+)", got[1]).groups() if len(got) > 1 and " part " in got[1] else None, ("2", "1"))
    m = re.search(r"under (\d+),(\d+)\s+(\S+)", got[2]) if len(got) > 2 else None
    t.check("the value under the mouse: the array's", bool(m) and abs(float(m.group(3)) - (int(m.group(1)) + 10000 * int(m.group(2)))) <= 1e-5 * float(m.group(3)), True)  # (as shown: 6 significant digits)


def test_command_mode(t):
    # Escape in a notebook's script gives the keyboard to its view, in
    # Jupyter's command mode: b a cell below, m Markdown, y code, j and k
    # the next cell and the one before, d d deletes the cell, z undoes;
    # Enter edits the cell (the keyboard to the script, at it).
    setup(t)
    make(t.path("n.ipynb"))
    n = t.path("n.ipynb")
    rest = " | code:show() | code:logo() | code:1/0 | code:loop() | raw:as it is | code:x = 1"
    out = once(t, "open:%s;mdwait;key:Escape;dump;key:b;key:m;key:Return;dump;celldump" % n)
    t.check("Escape: the view; b, m: a Markdown cell below; Enter: back to the script", out[-3:], [
        "H([n.ipynb*] | >[Notebook: n.ipynb*])0.50",
        "H(>[n.ipynb*] | [Notebook: n.ipynb*])0.50",
        "markdown:# Orbits | *markdown: | code:print('hello') | code:df | code:plot()" + rest])
    out = once(t, "open:%s;mdwait;key:Escape;key:j;key:j;key:d;key:d;key:k;key:m;key:Return;celldump;key:Escape;key:z;key:z;key:Return;celldump" % n)
    t.check("j j, d d: the third cell deleted; k, m: the one above made Markdown; z z: both undone", [re.sub(r"\*", "", l) for l in out[-2:]], [
        "markdown:# Orbits | markdown:print('hello') | code:plot()" + rest,
        "markdown:# Orbits | code:print('hello') | code:df | code:plot()" + rest])
    whole = "markdown:# Orbits | code:print('hello') | code:df | code:plot()" + rest
    cells = lambda keys: re.sub(r"\*", "", once(t, "open:%s;mdwait;key:Escape;%s;key:Return;celldump" % (n, keys))[-1])
    t.check("d held down: nothing deleted", cells("key:j;key:d;keyrepeat:d;keyrepeat:d"), whole)
    t.check("d, another key, d: nothing deleted", cells("key:j;key:d;key:j;key:d"), whole)


STALE = "# %%\nx = 1\ny = 10\n\n# %%\nz = x * 2\nz\n\n# %%\nw = y + 1\nw\n\n# %%\nx = 5\n"


def test_stale_cells_and_gathering(t):
    # Each cell's names, as it ran: a cell that read x is stale once a later
    # one has set x again (its first line says so), and "Run the stale
    # cells" runs it; the code behind a cell's result gathered into a new
    # script, only the statements it needs, in the order they ran.
    setup(t)
    plain(t)
    s = t.write("plain/st.py", STALE)
    go = "open:%s;vim:2G;command:Run the cell in a kernel (# %%%%);nbwait;command:Run all the cells;nbwait;mdwait" % s
    out = once(t, go + ";nbdump")
    t.check("cell 2 stale: x set again by cell 4", [l for l in out[-1].split(" | ") if "stale" in l], ["5: stale: x changed since it ran"])
    out = once(t, go + ";command:Run the stale cells;nbwait;mdwait;nbdump;nbview")
    t.check("run: which", [l for l in out if l.startswith("blit: Running the stale")], ["blit: Running the stale cells: 2"])
    t.check("none stale after", [l for l in out if "stale:" in l], [])
    t.check("and its result is x's new one", [l for l in out if "Out[" in l], ["6: Out[6]: 10", "10: Out[4]: 11"])
    out = once(t, go + ";vim:11G;command:Gather the code for this output;lsptext")
    t.check("gathered: what w needs, not x", out[-1] if out else "", "# Gathered by blit from st.py: the code behind cell 3, in the order it ran. / # (By the names each statement read and wrote: what a call changed out of sight is not seen.) /  / # %% cell 1 / y = 10 /  / # %% cell 3 / w = y + 1 / w / ")
    with open(t.path("plain", "st-gathered.py")) as f:
        t.check("written beside it", f.read().startswith("# Gathered by blit from st.py"), True)
    init = t.write("reactive.lua", INIT + "blit.opt.notebook.reactive = true\n")
    out = once(t, go + ";vim:2G;key:shift+Return;nbwait;nbwait;mdwait;nbdump;nbview", env={"BLIT_INIT": init})
    t.check("reactive: cell 1 run again, the cells below that read it after it by themselves", ([l for l in out if "stale:" in l], [l for l in out if "Out[" in l]), ([], ["6: Out[7]: 2", "10: Out[8]: 11"]))
    # A kernel that ends while those cells wait: the next run is followed by its own.
    n = t.write("plain/n", "1")
    s = t.write("plain/end.py", "# %%%%\nx = int(open('%s').read())\n\n# %%%%\nimport os\ny = os._exit(3) if x == 2 else x\n\n# %%%%\nx + 1\n" % n)
    put = lambda k: "lua:io.open('%s', 'w'):write('%d'):close()" % (n, k)
    out = once(t, "open:%s;vim:2G;command:Run the cell in a kernel (# %%%%);nbwait;command:Run all the cells;nbwait;%s;vim:2G;key:shift+Return;nbwait;nbwait;%s;vim:2G;key:shift+Return;nbwait;nbwait;mdwait;nbview" % (s, put(2), put(5)), env={"BLIT_INIT": init})
    t.check("after a kernel that ended, too", [re.sub(r"Out\[\d+\]", "Out[N]", l) for l in out if "Out[" in l], ["9: Out[N]: 6"])


TOTAL = "def total(xs):\n    # example: total([1, 2, 3])\n    s = 0\n    for x in xs:\n        s += x\n    return s\n\n\nif __name__ == \"__main__\":\n    print(total([5]))\n"


def test_read_again_as_it_was(t):
    # A notebook another program has written, read again: its cells are those
    # that ran (with one put above them, and one changed), so what is stale is
    # known and a result's code is gathered; and a cell still running gives its
    # outputs to its own cell, the ones waiting run.
    setup(t)
    p = plain(t)

    def write(name, cells):
        write_json(os.path.join(p, name), {"cells": [{"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [], "source": src(s)} for s in cells],
                                           "metadata": {"language_info": {"name": "python"}}, "nbformat": 4, "nbformat_minor": 5})
        return os.path.join(p, name)

    cells = ["x = 1\ny = 10", "z = x * 2\nz", "w = y + 1\nw", "x = 5"]
    nb = write("again.ipynb", cells)
    b = t.blit(size=SIZE)
    b("open:%s;mdwait;command:Run all the cells;nbwait;save" % nb)
    write("again.ipynb", ["# above"] + cells[:3] + ["x = 5  # changed"])
    out = b("command:Revert to disk;settle;mdwait;nbdump;nbcells")
    t.check("read again: cell 3 stale still", re.findall(r"\d+: (?:[^|]*)stale: x changed since it ran", " | ".join(out)), ["8: stale: x changed since it ran"])
    out = b("command:Run the stale cells;nbwait;mdwait;nbdump")
    t.check("read again: the stale one run", ([l for l in out if l.startswith("blit: Running the stale")], [l for l in out if "stale:" in l]), (["blit: Running the stale cells: 3"], []))
    out = b("vim:12G;command:Gather the code for this output;lsptext")
    t.check("read again: a result's code gathered", out[-1].split(" ran. / ")[-1].split(" / ", 2)[-1] if out else "", "# %% cell 2 / y = 10 /  / # %% cell 4 / w = y + 1 / w / ")
    b.close()

    go = t.path("plain", "go")
    cells = ["import os, time\nprint('begun', flush=True)\nwhile not os.path.exists(%r):\n    time.sleep(0.05)\nprint('ended')" % go, "print('after')"]
    nb = write("runs.ipynb", cells)
    b = t.blit(size=SIZE)
    b("open:%s;mdwait;command:Run all the cells;nbwait:started" % nb)
    write("runs.ipynb", ["# above"] + cells)
    out = b("command:Revert to disk;settle;mdwait;nbcells")
    t.check("read again while a cell runs: it and the one waiting are busy", [l for l in out if " code " in l], ["1 code [ ] same", "2 code [*] same stream", "3 code [*] same"])
    t.write("plain/go", "")
    out = b("nbwait;nbcells;save")
    t.check("and end in their own cells", [l for l in out if " code " in l], ["1 code [ ] same", "2 code [1] same stream", "3 code [2] same stream"])
    t.check("saved so", outputs(nb), "None:\n1: stream(begun\nended)\n2: stream(after)")
    b.close()


def test_other_languages_cells(t):
    # A "# %%" cell of an R or a Julia file is not for the Python console.
    setup(t)
    for name, text in (("a.R", "# %%\nx <- 1\n\n# %%\ny <- 2\n"), ("a.jl", "# %%\nx = 1\n\n# %%\ny = 2\n")):
        f = t.write("other/" + name, text)
        for how in ("command:Run the cell (# %%)", "command:Run the cell and stay", "command:Run the cell and those below"):
            out = once(t, "vim:2G;%s;frame;tabsdump" % how, f)
            t.check("%s, %s: said, and no console" % (name, how), (any("runs Python cells only" in l for l in out), any("Python console" in l for l in grepv(out, "runs Python cells only"))), (True, False))


def test_projection_boxes(t):
    # A function's example run: beside each line, what it set on each pass
    # through it, and what it returned; run again as typing pauses; an
    # error said on its line.
    setup(t)
    f = t.write("pj/fit.py", TOTAL)
    out = once(t, "open:%s;vim:3G;command:Show the values beside the function (projection boxes);projdump" % f)
    t.check("each line's values, a column a pass", out[-1] if out else "", "1: xs=[1, 2, 3] | 3: s=0 | 4: x=1 │ x=2 │ x=3 │ · | 5: s=1 │ s=3 │ s=6 | 6: ↦ 6")
    out = once(t, "open:%s;vim:3G;command:Show the values beside the function (projection boxes);projdump;vim:3G$i1<Esc>;projdump" % f)
    t.check("typed: run again", out[-1] if out else "", "1: xs=[1, 2, 3] | 3: s=10 | 4: x=1 │ x=2 │ x=3 │ · | 5: s=11 │ s=13 │ s=16 | 6: ↦ 16")
    out = once(t, "open:%s;vim:3G;command:Show the values beside the function (projection boxes);projdump;vim:5G$a / 0<Esc>;projdump" % f)
    t.check("an error, on its line", out[-1] if out else "", "1: xs=[1, 2, 3] | 3: s=0 | 4: x=1 | 5: x ZeroDivisionError: division by zero")
    out = once(t, "open:%s;vim:3G;command:Show the values beside the function (projection boxes);command:Show the values beside the function (projection boxes);projdump" % f)
    t.check("and off again", out[-1] if out else "", "off")
    # (Huge values: the pass's words short, and made without all of them.)
    h = t.write("pj/big.py", "def big(n):\n    # example: big(3000000)\n    xs = list(range(n))\n    d = {i: [i] * 50 for i in range(20000)}\n    s = 'x' * n\n    for i in range(200):\n        t = i\n    return len(xs)\n")
    out = once(t, "open:%s;vim:3G;command:Show the values beside the function (projection boxes);projdump" % h)
    t.check("large values: said in short, in time", "3: xs=[0, 1, 2" in (out[-1] if out else "") and "↦ 3000000" in out[-1], True)
    g = t.write("pj/noex.py", "def double(n):\n    return 2 * n\n")
    out = once(t, "open:%s;vim:2G;command:Show the values beside the function (projection boxes);frame;key:ctrl+a;text:double(21);key:Return;projdump" % g)
    t.check("no example: asked for, and kept", (out[-1] if out else "", open(t.path("pj/.blit/examples.json")).read().strip()), ("1: n=21 | 2: ↦ 42", '{"noex.py:double":"double(21)"}'))


def test_projection_boxes_of_the_function_meant(t):
    # Two classes with a method of the same name: the values are the one's
    # the cursor is in; a decorated function's too, on its def line; and a
    # comment at the margin does not end a function.
    setup(t)
    show = "command:Show the values beside the function (projection boxes);projdump"
    f = t.write("pj/two.py", "class A:\n    def go(self, n):\n        return n + 1\n\n\nclass B:\n    def go(self, n):\n        # example: B().go(3)\n        k = A().go(n)\n        return k * 2\n")
    out = once(t, "open:%s;vim:9G;%s" % (f, show))
    t.check("the method the cursor is in, alone", re.sub(r"self=[^,]*, ", "", out[-1]) if out else "", "7: n=3 | 9: k=4 | 10: \u21a6 8")
    f = t.write("pj/deco.py", "import functools\n\n\n@functools.lru_cache(\n    maxsize=None)\ndef twice(n):\n    # example: twice(4)\n    k = n * 2\n    return k\n")
    out = once(t, "open:%s;vim:8G;%s" % (f, show))
    t.check("a decorated one", out[-1] if out else "", "6: n=4 | 8: k=8 | 9: \u21a6 8")
    f = t.write("pj/margin.py", "def total(n):\n    # example: total(4)\n    k = n\n# a note at the margin\n    k += 1\n    return k\n")
    out = once(t, "open:%s;vim:5G;%s" % (f, show))
    t.check("a comment at the margin inside it", out[-1] if out else "", "1: n=4 | 3: k=4 | 5: k=5 | 6: \u21a6 5")


def jupyter_python():
    """A Python with jupyter_client and ipykernel (BLIT_TEST_JUPYTER_PYTHON's, else python3's), or None."""
    py = os.environ.get("BLIT_TEST_JUPYTER_PYTHON") or shutil.which("python3")
    ok = py and subprocess.run([py, "-c", "import jupyter_client, ipykernel"], capture_output=True).returncode == 0
    return py if ok else None


def test_a_jupyter_kernel(t):
    # The notebook's kernel chosen as a Jupyter kernelspec's (kept in blit's
    # cache by the notebook's path): blit's helper a bridge to it through
    # jupyter_client; its outputs, its error, the status bar's word of it.
    # Then a Jupyter server's (its URL, with its token): the same, over its
    # REST API and websocket. (Where a Python has jupyter_client and ipykernel,
    # and jupyter_server for the second.)
    setup(t)
    py = jupyter_python()
    if not py:
        t.skip("no Python with jupyter_client and ipykernel")
    t.write("j/.venv/bin/python", '#!/bin/sh\nexec %s "$@"\n' % py, 0o755)
    nbpath = t.path("j", "r.ipynb")
    make_run(nbpath)

    def choose(jupyter, kernel=""):
        os.makedirs(t.path("cache"), exist_ok=True)
        with open(t.path("cache", "notebook-kernels.json"), "w") as f:
            json.dump({os.path.realpath(nbpath): {"jupyter": jupyter, "kernel": kernel}}, f)

    script = "open:%s;mdwait;command:Run all the cells;nbwait;nbkernel;mdwait;nbview;statusdump" % nbpath
    choose("python3")
    out = rs(once(t, script))
    t.check("a kernelspec's: the first cell's outputs", any(l.strip().endswith("half of 42") for l in out) and any("Out[1]: 42" in l for l in out), True)
    t.check("a kernelspec's: the error, its name and message", any("ZeroDivisionError" in l for l in out), True)
    t.check("a kernelspec's: the status bar says it is Jupyter's", any("Jupyter python3 (python)" in l for l in out), True)
    left = []
    for _ in range(40):  # (its kernel ended a moment after blit has gone)
        left = [l for l in subprocess.run(["ps", "-eo", "args"], capture_output=True, text=True).stdout.splitlines() if "ipykernel_launcher" in l]
        if not left:
            break
        time.sleep(0.25)
    t.check("a kernelspec's: its kernel ended with blit", left, [])
    out = rs(once(t, "open:%s;mdwait;command:Run all the cells;nbwait;command:Show the notebook's variables;nbwait;tablewait;frame;tabledump" % nbpath))
    t.check("a kernelspec's: the notebook's variables, asked of it", [l for l in out if l.startswith("Variables")], ["Variables: r.ipynb (1) 1 rows 4 cols ',' | cursor 1,1 | cols nameT typeT shapeT value# | rows 1:x,int,,21"])
    # Its values and variables are written by the same Python as blit's own
    # kernel's (test_value_at_the_cursor, test_variables_list): the same table.
    valpath = t.path("j", "v.ipynb")
    write_json(valpath, {"cells": [{"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [],
                                    "source": src("rows = [{'name': 'a, b', 'n': 1}, {'name': 'b\\nc'}]\nword = 'hi'\nmany = list(range(40))")}],
                         "metadata": {"language_info": {"name": "python"}}, "nbformat": 4, "nbformat_minor": 5})
    with open(t.path("cache", "notebook-kernels.json"), "w") as f:
        json.dump({os.path.realpath(p): {"jupyter": "python3", "kernel": ""} for p in (nbpath, valpath)}, f)
    show = "open:%s;mdwait;vim:2G;key:shift+Return;nbwait;" % valpath
    out = rs(once(t, show + "vim:2G0;command:Show the value at the cursor;nbwait;tablewait;frame;tabledump;tabsdump"))
    dumped = [re.sub(r"blit-value-[0-9]+-[0-9]+", "blit-value-PID-N", l) for l in out if l.startswith("blit-value-")]
    t.check("a kernelspec's: a value as a table", dumped[-1][:80] if dumped else out[-4:], "blit-value-PID-N.csv 2 rows 2 cols ',' | cursor 1,1 | cols nameT n# | rows 1:a, "[:80])
    t.check("a kernelspec's: its rows counted, not its lines", any("Value: rows (2 rows)" in l for l in out), True)
    out = rs(once(t, show + "vim:3G0;command:Show the value at the cursor;messagewait:not a table"))
    t.check("a kernelspec's: no table, said as blit's own kernel does", any("word: not a table: builtins.str" in l for l in out), True)
    out = rs(once(t, show + "command:Show the notebook's variables;nbwait;tablewait;frame;tabledump"))
    t.check("a kernelspec's: the start of a long value", [l for l in out if l.startswith("Variables")],
            ["Variables: v.ipynb (3) 3 rows 4 cols ',' | cursor 1,1 | cols nameT typeT shape# valueT | rows 1:many,list,40,[0, 1, 2, 3, 4, ...] 2:rows,list,2,[{'n': 1, 'name': 'a, b'}, {'name': 'b\\nc'}] 3:word,str,,'hi'"])
    if subprocess.run([py, "-c", "import jupyter_server"], capture_output=True).returncode != 0:
        return
    import socket
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    server = subprocess.Popen([py, "-m", "jupyter_server", "--no-browser", "--port=%d" % port, "--allow-root", "--ServerApp.token=sesame", "--ServerApp.root_dir=" + t.path("j")],
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
    try:
        for _ in range(100):
            try:
                socket.create_connection(("127.0.0.1", port), 0.2).close()
                break
            except OSError:
                time.sleep(0.2)
        choose("http://127.0.0.1:%d/?token=sesame" % port)
        out = rs(once(t, script))
        t.check("a server's: the first cell's outputs", any(l.strip().endswith("half of 42") for l in out) and any("Out[1]: 42" in l for l in out), True)
        t.check("a server's: the error", any("ZeroDivisionError" in l for l in out), True)
        t.check("a server's: the status bar says so", any("on the server" in l for l in out), True)
        import urllib.request
        kernels = None
        for _ in range(40):  # (shut down a moment after blit has gone)
            with urllib.request.urlopen("http://127.0.0.1:%d/api/kernels?token=sesame" % port) as r:
                kernels = json.load(r)
            if not kernels:
                break
            time.sleep(0.25)
        t.check("a server's: its kernel shut down with blit", kernels, [])
    finally:
        os.killpg(server.pid, signal.SIGTERM)
        server.wait()


def test_a_jupyter_servers_token(t):
    # A Jupyter server's token stays out of every command line (which other
    # users' programs can read): it is sent to the server alone, also as the
    # kernel is shut down there. (A stand-in for the server: it starts a
    # kernel and closes the websocket.)
    import http.server
    import threading
    setup(t)
    p = plain(t)
    nbpath = p + "/r.ipynb"
    token, asked, lines = "sesame-of-the-test", [], []

    class Server(http.server.BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def answer(self, code, obj=None):
            asked.append((self.command, self.path.split("?")[0], self.headers.get("Authorization")))
            body = b"" if obj is None else json.dumps(obj).encode()
            self.send_response(code)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            if self.path.startswith("/api/kernelspecs"):
                return self.answer(200, {"default": "python3", "kernelspecs": {}})
            # (Both helpers run by now: this one's, and the one that shuts the kernel down after it.)
            lines.append(subprocess.run(["ps", "-axww", "-o", "args="], capture_output=True, text=True).stdout)
            self.answer(503)

        def do_POST(self):
            self.rfile.read(int(self.headers.get("Content-Length") or 0))
            self.answer(201, {"id": "k1"})

        def do_DELETE(self):
            self.answer(204)

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Server)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    try:
        os.makedirs(t.path("cache"), exist_ok=True)
        with open(t.path("cache", "notebook-kernels.json"), "w") as f:
            json.dump({os.path.realpath(nbpath): {"jupyter": "http://127.0.0.1:%d/?token=%s" % (server.server_address[1], token), "kernel": ""}}, f)
        once(t, "open:%s;mdwait;command:Run all the cells;nbwait;frame" % nbpath)
        for _ in range(100):
            if any(a[0] == "DELETE" for a in asked):
                break
            time.sleep(0.1)
    finally:
        server.shutdown()
    want = "token " + token
    t.check("what the server was asked, each time with its token", asked,
            [("GET", "/api/kernelspecs", want), ("POST", "/api/kernels", want), ("GET", "/api/kernels/k1/channels", want), ("DELETE", "/api/kernels/k1", want)])
    t.check("no command line had it", [len(lines), "127.0.0.1" in lines[0] if lines else False, token in "".join(lines)], [1, True, False])


def test_values_files_are_ones_own(t):
    # A value shown as a table goes through a file of blit's own folder, which
    # nobody else can enter.
    import stat
    setup(t)
    plain(t)
    path = t.path("plain", "cols.ipynb")
    write_json(path, {"cells": [{"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [],
                                 "source": src("cols = [[1, 'x'], [2, 'y']]\nend = 1")}],
                      "metadata": {"language_info": {"name": "python"}}, "nbformat": 4, "nbformat_minor": 5})
    tmp = t.path("tmp")  # (its own: other tests' blits, which are ended and do not quit, leave theirs in the shared one)
    os.makedirs(tmp)
    env = {"TMPDIR": tmp}

    def made():
        return [os.path.join(d, f) for d, _, fs in os.walk(tmp) for f in fs if re.match(r"blit-value-\d+-\d+\.csv$", f)]

    b = t.blit(path, size=SIZE, env=env)
    try:
        a = b._send({"script": "open:%s;mdwait;vim:2G;key:shift+Return;nbwait;vim:2G0;command:Show the value at the cursor;nbwait;tablewait;frame;tabledump" % path})
        out = [re.sub(r"blit-value-[0-9]+-[0-9]+", "blit-value-PID-N", l) for l in rs(a.get("log", []) + a.get("out", [])) if l.startswith("blit-value-")]
        t.check("the value", "blit-value-PID-N.csv 2 rows 2 cols" in (out[-1] if out else ""), True)
        found = made()
        t.check("its folder: this user's alone", sorted({(oct(stat.S_IMODE(os.stat(os.path.dirname(f)).st_mode)), os.path.realpath(os.path.dirname(f)) != os.path.realpath(tmp)) for f in found}), [("0o700", True)])
        # It goes with its tab; one still open when blit quits, with blit.
        b._send({"script": "key:%s;frame;settle" % t.close})
        t.check("its tab closed: the file is gone", made(), [])
        b._send({"script": "open:%s;frame;vim:2G0;command:Show the value at the cursor;nbwait;tablewait;frame" % path})
        t.check("shown again: another", len(made()), 1)
    finally:
        b.close()
    for f in made():
        os.remove(f)
    out = once(t, "open:%s;mdwait;vim:2G;key:shift+Return;nbwait;vim:2G0;save;command:Show the value at the cursor;nbwait;tablewait;frame;tabledump;quit" % path, env=env)
    t.check("blit quit: its file is gone too", (any(l.startswith("blit-value-") for l in out), made()), (True, []))
