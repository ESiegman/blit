"""Plotly's, Bokeh's and Altair's plots: each a still picture in the Plots tab
and in a notebook's output, and live in the browser from a file here (o);
what draws the pictures missing, named; nothing fetched from the network;
and those of another machine's scripts. The libraries, vl-convert and the
browser that draws are stand-ins (tests/webplots).
"""

import glob
import json
import os
import re
import shutil
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

THREE = """import sys
import plotly.graph_objects as go
go.Figure(layout={'title': {'text': '<b>Sales</b>'}}).show()
from bokeh.plotting import figure, show
show(figure(title='Load'))
import altair as alt
alt.Chart({'values': [1]}, title='Rain').show()
print('all shown')
"""


def setup(t, browser=True):
    py = shutil.which("python3")
    if not py:
        t.skip("no python3")
    here = os.path.join(t.here, "webplots")
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n")
    t.env["PYTHONPATH"] = os.path.join(here, "lib")
    t.env["PYTHONDONTWRITEBYTECODE"] = "1"  # (the stand-ins' folder is the source's: nothing is written in it)
    t.env["FAKE_BROWSER_LOG"] = t.path("browser.log")
    t.env["BLIT_PLOT_BROWSER"] = os.path.join(here, "fake-browser.py") if browser else t.path("no-such-browser")
    t.env["BLIT_TERM_SHELL"] = "exec env PS1='$ ' %s -i +m" % ("/bin/dash" if t.mac else "/bin/sh")
    return py


def opened(out):
    """The pages blit opened, as text."""
    paths = [l.split("file://", 1)[1] for l in out if l.startswith("blit: opens file://")]
    return paths, [open(p, encoding="utf-8").read() if os.path.exists(p) else "" for p in paths]


def size_of(path):
    with open(path, "rb") as f:
        return struct.unpack(">II", f.read(24)[16:24])


def test_scripts(t):
    # A script's three plots in the Plots tab, each titled as it is; o opens the one shown.
    py = setup(t)
    t.write("p/three.py", THREE)
    p = t.path("p")
    out = t.once("workdir:%s;term:%s;termlast:$;text:%s three.py;key:Return;termwait:all shown;plotswait:3;frame;plotsdump;key:cmd+alt+Right;frame;key:o;key:[;frame;key:o;key:[;frame;key:o;command:Open the plot in the browser" % (p, p, py),
                 p + "/three.py", size="1400x800")
    t.check("in the Plots tab, by their titles", [l for l in out if re.match(r"\d+ plots ", l)], ["3 plots Sales Load >Rain"])
    paths, pages = opened(out)
    t.check("o: each one's page, a file here", (len(paths), all(q.startswith(t.path("cache/plots/")) for q in paths)), (4, True))
    pages += [""] * 4
    t.check("Altair's, Bokeh's, Plotly's (and by the command)", ["embed(" in pages[0], "data-root-id" in pages[1], "js-plotly-plot" in pages[2], pages[3] == pages[2]], [True] * 4)
    scripts = [re.findall(r'src="([^"]*)"', g) for g in pages[:3]]
    t.check("each reads its library from beside it, and nothing from the network",
            [len(s) == 1 and os.path.isfile(os.path.join(os.path.dirname(q), s[0])) for s, q in zip(scripts, paths)], [True] * 3)
    sizes = [size_of(f) for f in sorted(glob.glob(t.path("cache/plots/*/*.png")))]
    t.check("Plotly's drawn at the tab's size; Bokeh's and Altair's at their own, twice as fine", (sizes[0][0] >= 560, sizes[1:]), (True, [(1200, 800), (600, 400)]))
    log = open(t.path("browser.log")).read()
    t.check("the browser: no window, no network", all("--headless" in l and "--host-resolver-rules=MAP * ~NOTFOUND" in l and "--no-proxy-server" in l for l in log.splitlines() if l.startswith("--")), True)
    t.check("and a profile of its own, gone after", [os.path.exists(d) for d in re.findall(r"--user-data-dir=(\S+)", log)], [False, False])


def test_no_exporter(t):
    # No browser that draws, and no vl-convert: each named, on the Plots tab
    # and in the terminal; Plotly's and Bokeh's still open live. A chart
    # whose data is on the network is not fetched.
    py = setup(t, browser=False)
    lib = t.path("lib")
    shutil.copytree(os.path.join(t.here, "webplots", "lib"), lib, ignore=shutil.ignore_patterns("vl_convert.py", "__pycache__"))
    t.env["PYTHONPATH"] = lib
    t.write("p/three.py", THREE)
    p = t.path("p")
    out = t.once("workdir:%s;term:%s;termlast:$;text:%s three.py;key:Return;termwait:all shown;plotswait:3;frame;plotsdump;key:cmd+alt+Right;frame;key:o;key:[;key:o;key:[;key:o" % (p, p, py), p + "/three.py", size="1400x800")
    said = [l[6:] for l in out if l.startswith("blit: ")]
    chrome = "Chrome, Chromium, Edge or Brave"
    vl = "Altair's plots need vl-convert, which is not installed (pip install vl-convert-python)"
    t.check("shown all the same", [l for l in out if re.match(r"\d+ plots ", l)], ["3 plots Sales Load >Rain"])
    t.check("each named, as it comes", [w in said for w in ("Plotly's pictures need %s, and none is installed (pip install kaleido, then plotly_get_chrome, fetches one)" % chrome, "Bokeh's pictures need %s, and none is installed" % chrome, vl)], [True] * 3)
    t.check("o: Altair's has no page, said why", said.count(vl) >= 2, True)
    t.check("Bokeh's and Plotly's: live without a picture", ["data-root-id" in g or "js-plotly-plot" in g for g in opened(out)[1]], [True, True])

    t.env["PYTHONPATH"] = os.path.join(t.here, "webplots", "lib")
    t.write("p/far.py", "import altair as alt\nalt.Chart({'url': 'https://data.invalid/cars.json'}, title='Cars').show()\nprint('all shown')\n")
    out = t.once("workdir:%s;term:%s;termlast:$;text:%s far.py;key:Return;termwait:all shown;plotswait:1;frame" % (p, p, py), p + "/far.py", size="1400x800")
    t.check("data on the network: not fetched, said", "blit: Its data is on the network (https://data.invalid/cars.json), which is not fetched for a picture" in out, True)


def notebook(path, cells):
    with open(path, "w") as f:
        json.dump({"cells": [{"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [], "source": s} for s in cells], "metadata": {}, "nbformat": 4, "nbformat_minor": 5}, f)


CELLS = ["import plotly.graph_objects as go\ngo.Figure(layout={'title': {'text': 'Sales'}})", "from bokeh.plotting import figure, show\nshow(figure(title='Load'))",
         "import altair as alt\nalt.Chart({'values': [1]}, title='Rain')"]


def test_notebooks(t):
    # A notebook's cells: each plot a picture in its output (kept as Jupyter
    # keeps it, live there, with the picture beside), and the cell's page
    # in the browser live, made by the project's Python.
    setup(t)
    n = t.path("p/n.ipynb")
    os.makedirs(t.path("p"), exist_ok=True)
    notebook(n, CELLS)
    page = "command:Open the cell's outputs in the browser;messagewait:n-cell%d.html;"
    out = t.once("open:%s;mdwait;command:Run all the cells;nbwait;imagewait;mdwait;nbcells;save;vim:1G;%scommand:Go to the next cell;%scommand:Go to the next cell;%sframe" % (n, page % 1, page % 2, page % 3), size="1400x1000")
    with open(n) as f:
        outs = [c["outputs"] for c in json.load(f)["cells"]]
    kinds = [sorted(o[0]["data"]) if len(o) == 1 else o for o in outs]
    t.check("each cell's output: its data, and its picture", kinds,
            [["application/vnd.plotly.v1+json", "image/png", "text/plain"], ["application/javascript", "application/vnd.bokehjs_exec.v0+json", "image/png", "text/html", "text/plain"],
             ["application/vnd.vegalite.v6+json", "image/png", "text/plain"]])
    t.check("the picture's size on the page", [o[0]["metadata"].get("image/png") for o in outs if o], [{"width": 700, "height": 450}, {"width": 600, "height": 400}, {"width": 300, "height": 200}])
    pages = opened(out)[1] + [""] * 3
    t.check("live: each with its library in it", ["srcdoc=" in pages[0] and "/* plotly.js */" in pages[0], "/* bokeh.js */" in pages[1] and "embed('p1')" in pages[1], "srcdoc=" in pages[2] and "/* vega.js v6.4 */" in pages[2]], [True] * 3)
    t.check("nothing left of making them", glob.glob(t.path("cache/outputs/web-*")), [])


def test_notebook_without_an_exporter(t):
    # No browser: the output says what is missing; o in the notebook's view opens it live.
    setup(t, browser=False)
    n = t.path("p/n.ipynb")
    os.makedirs(t.path("p"), exist_ok=True)
    notebook(n, CELLS[:1])
    out = t.once("open:%s;mdwait;command:Run all the cells;nbwait;mdwait;nbview;key:cmd+alt+Right;frame;key:o;messagewait:in the browser:;frame" % n, size="1400x1000")
    t.check("named in the output", "Plotly's pictures need Chrome, Chromium, Edge or Brave" in " ".join(re.sub(r"^\d+: *", "", l) for l in out), True)
    t.check("o: live all the same", ["/* plotly.js */" in g for g in opened(out)[1]], [True])


def test_another_machine(t):
    # A script on another machine: its picture fetched into the Plots tab, its
    # page and library brought here when o asks for them.
    py = setup(t)
    T = t.path("there")
    shutil.copytree(os.path.join(t.here, "webplots", "lib"), T + "/proj", ignore=shutil.ignore_patterns("__pycache__"))
    with open(T + "/proj/three.py", "w") as f:
        f.write(THREE)
    t.env["BLIT_SSH"] = os.path.join(t.here, "fake-ssh.sh")
    t.env["BLIT_FAKE_HOME"] = T
    b = t.blit(size="1400x800")
    try:
        b("workdir:ssh://box%s/proj;term;frame;termwait:$;text:%s three.py;key:Return;termwait:all shown;plotswait:3;frame" % (T, py))
        t.check("fetched into the Plots tab", b.last("plotsdump"), "3 plots Sales Load >Rain")
        t.check("its page is there until it is asked for", (len(glob.glob(t.path("cache/plots/*/*.html"))), len(glob.glob(T + "/.cache/blit/plots/*/*.html"))), (0, 3))
        out = b("key:cmd+alt+Right;frame;key:o;messagewait:live in the browser;frame")
        paths, pages = opened(out)
        scripts = re.findall(r'src="([^"]*)"', pages[0]) if pages else []
        t.check("o: brought here with what it reads", (len(paths), len(scripts), all(os.path.isfile(os.path.join(os.path.dirname(paths[0]), s)) for s in scripts)), (1, 1, True))
    finally:
        b.close()

