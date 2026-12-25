"""What a cell gave pinned and held against later runs, sliders that write a
number in the code and run its cell again, and LaTeX drawn as math: each the
same in a notebook (.ipynb), a "# %%" file and a note, which every test here
runs through. The kernels are the test's own plain Python.

Which lines have a slider and what is written for one is
tests/cellslider_test.cpp, the file pins are kept in and the page that
compares them tests/cellpins_test.cpp, LaTeX read tests/noteoutput_test.cpp.
"""

import glob
import json
import os
import re

import drive

KINDS = ("ipynb", "py", "md")

# A picture (a square of a grey) and a formula, as a library gives them.
SHOWN = r'''
import struct, zlib
class Grey:
    def __init__(self, v): self.v = v
    def _repr_png_(self):
        chunk = lambda k, d: struct.pack(">I", len(d)) + k + d + struct.pack(">I", zlib.crc32(k + d))
        return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 40, 40, 8, 0, 0, 0, 0)) + chunk(b"IDAT", zlib.compress((b"\0" + bytes([self.v]) * 40) * 40)) + chunk(b"IEND", b"")
class Tex:
    def __init__(self, tex): self.tex = tex
    def _repr_latex_(self): return self.tex
'''.strip()


def setup(t, extra=""):
    t.tool("python3")
    os.makedirs(t.path("work"), exist_ok=True)
    t.write("work/.venv/bin/python", '#!/bin/sh\nexec python3 -S "$@"\n', 0o755)
    t.init(
        "blit.opt.git.enabled = false\nblit.opt.editor.restore = false\nblit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.soft_wrap = false\nblit.opt.editor.soft_wrap_languages = {}\n"
        + 'blit.opt.notes.folder = "%s"\n' % t.path("work") + extra
    )


def make(t, kind, codes, name="cells"):
    """A file of these cells: its path, and the line each cell's code starts at (from 1)."""
    path, text, lines = "work/%s.%s" % (name, kind), "", []
    for k, code in enumerate(codes):
        head, tail = ("```python\n", "\n```\n\n") if kind == "md" else ("# %%\n", "\n" if kind == "ipynb" else "\n\n")
        lines.append(text.count("\n") + 2)
        text += head + code + tail
    if kind == "ipynb":
        # (Its script, as blit shows it, has a blank line between cells.)
        lines, at = [], 2
        for code in codes:
            lines.append(at)
            at += code.count("\n") + 3
        cells = [{"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [], "source": code.splitlines(True)} for code in codes]
        text = json.dumps({"cells": cells, "metadata": {"language_info": {"name": "python"}}, "nbformat": 4, "nbformat_minor": 5}, indent=1) + "\n"
    return t.write(path, text), lines


def run(t, path, script, env=None):
    e = {"SHELL": "/bin/bash"}
    e.update(env or {})
    return t.once("open:%s;frame;mdwait;frame;%s" % (path, script), size="1500x1000", env=e)


def at(t, line):
    return "lua:blit.set_cursor(%d, 1);frame" % line


def ran(t, kind, line, first=True, wait="cellswait"):
    """The cell a line is in run in a kernel (`first`: the file's first), the cursor on that line."""
    how = "command:Run the cell in a kernel (# %%)" if kind == "py" and first else "command:Run the cell and stay"
    return "%s;%s;%s;%s" % (at(t, line), how, wait, at(t, line))  # (the first takes the cursor to the next cell)


def after(out, head):
    """What was printed last after a line `head`, to the next empty or headed one."""
    i = max(k for k, l in enumerate(out) if l == head)
    got = []
    for l in out[i + 1:]:
        if not l or l.endswith(":") and " " not in l and l != "marks:":
            break
        got.append(l)
    return got


def pins(out):
    got = after(out, "pins:")
    k = next(k for k, l in enumerate(got) if l.startswith("marks:"))
    return got[:k], got[k][len("marks:"):].strip()


def code(path, kind):
    with open(path) as f:
        text = f.read()
    return "\n".join("".join(c["source"]) for c in json.loads(text)["cells"]) if kind == "ipynb" else text


SLIDER = "n = 5  # @slider 0..10\nprint('n is', n)"


def test_a_slider_reruns_its_cell(t):
    # Drawn after its line; dragged, the number is written and the cell runs
    # again, with the last number however many the drag went through; all of
    # the drag is one step to undo.
    setup(t)
    for kind in KINDS:
        path, (one, two) = make(t, kind, ["print('above')", SLIDER])
        out = run(t, path, at(t, two + 1) + ";slidersdump;slide:%d,0.5,0.8,6;cellswait;slidersdump;cellpinsdump;command:Pin the cell's output;cellswait;cellpinsdump;save;settle:200" % two)
        t.check(kind + ": on show", [l.split()[:4] for l in after(out, "sliders:")][-1][:3], [str(two), "n", "=8"])
        t.check(kind + ": what the cell gave with the last number", pins(out)[0], ["%d python2 same T:n is 8" % (two - 1)])
        t.check(kind + ": the number in the code", "n = 8  # @slider 0..10\n" in code(path, kind), True)


def test_a_slider_in_a_block(t):
    # In a named block that another cell includes: that cell runs again, not
    # the block by itself.
    setup(t)
    path = t.write("work/blocks.md", "```python name=n\nn = 5  # @slider 0..10\n```\n\n```python\n<<n>>\nprint('n is', n)\n```\n")
    run(t, path, "slide:2,0.5,0.8,6;cellswait;save;settle:200")
    with open(path) as f:
        text = f.read()
    t.check("the number", "n = 8  # @slider" in text, True)
    t.check("what ran", re.findall(r"^(.*)\n```\n+```output run:\w+\n(.*)\n```", text, re.M), [("print('n is', n)", "n is 8")])


def test_undoing_a_drag(t):
    setup(t)
    for kind in KINDS:
        path, (one,) = make(t, kind, [SLIDER])
        undo = "key:cmd+Z" if t.mac else "key:ctrl+Z"
        out = run(t, path, at(t, one + 1) + ";slide:%d,0.5,1,5;cellswait;slidersdump;%s;slidersdump" % (one, undo))
        got = [l.split()[2] for l in out if re.match(r"\d+ n =", l)]
        t.check(kind + ": one step", got, ["=10", "=5"])


def test_moved_while_the_kernel_is_busy(t):
    # The cell runs again once its kernel is free, with the number as it is then.
    setup(t)
    for kind in KINDS:
        path, (one, two) = make(t, kind, ["import time\ntime.sleep(1.2)\nprint('slept')", SLIDER.replace("print(", "print('ran with', n) or print(")])
        script = ran(t, kind, one, wait="settle:300")
        script += ";slide:%d,0.5,0.2;slide:%d,0.2,0.9;cellswait;%s;command:Pin the cell's output;cellswait;cellpinsdump" % (two, two, "frame")
        out = run(t, path, script + ";" + at(t, two + 9 if kind == "md" else two + 1) + ";command:Pin the cell's output;cellswait;cellpinsdump")
        t.check(kind + ": both ran, the second with the last number", [l.split(" ", 1)[1] for l in pins(out)[0]], ["python1 same T:slept", "python2 same T:ran with 9"])


def test_making_and_stepping_a_slider(t):
    setup(t)
    for kind in KINDS:
        path, (one,) = make(t, kind, ["gain = 0.5\nprint(gain)"])
        out = run(t, path, at(t, one) + ";command:Make the number a slider;slidersdump;" + at(t, one + 1) + ";command:Move the slider up;cellswait;command:Move the slider up;cellswait;command:Move the slider down;cellswait;save;settle:200;command:Pin the cell's output;cellswait;cellpinsdump")
        line = next(l for l in code(path, kind).split("\n") if "@slider" in l)
        t.check(kind + ": made", bool(re.match(r"gain = 0\.[56]\d*  # @slider 0\.\.1( step 0\.\d+)?$", line)), True)
        t.check(kind + ": and its cell ran with it", pins(out)[0][0].split("T:")[1], line.split()[2])
        out = run(t, path, at(t, one + 1) + ";command:Make the number a slider;settle:100;toastdump")
        t.check(kind + ": a line with no number to slide", any("gives a name a number" in l for l in out), True)


def test_a_narrow_window(t):
    # Shorter where there is little room after the line; with none, along the
    # foot of its comment; it works the same.
    setup(t)
    path, (one,) = make(t, "md", ["n = 5  # @slider 0..10\nlonger = 5  # @slider 0..10 step 1        \nprint(n, longer)"])
    widths = set()
    for size in ("1100x700", "760x700", "680x700", "600x700"):
        b = t.blit(path, size=size, env={"SHELL": "/bin/bash"})
        out = b("slidersdump")
        for l in after(out, "sliders:"):
            widths.add(round(float(l.split()[4]) - float(l.split()[3])))
        got = [l.split()[2] for l in after(b("slide:%d,0.5,0.8;cellswait;slidersdump" % (one + 1)), "sliders:")]
        t.check(size + ": both on show, and moved", got, ["=5", "=8"])
        b.close()
    t.check("of several lengths", len(widths) > 2, True)


def test_no_slider(t):
    # In a file with no cells, in a comment, in a note's prose: the text as it is.
    setup(t)
    plain = t.write("work/plain.py", "n = 5  # @slider 0..10\n")
    t.check("no cells", after(run(t, plain, "slidersdump"), "sliders:"), [])
    note = t.write("work/prose.md", "n = 5  # @slider 0..10\n\n```yaml\nn = 5  # @slider 0..10\n```\n")
    t.check("no code", after(run(t, note, "slidersdump"), "sliders:"), [])
    path, (one,) = make(t, "py", ["# n = 5  # @slider 0..10\nprint(1)"])
    t.check("commented out", after(run(t, path, "slidersdump"), "sliders:"), [])


PAGE = SHOWN + "\nn = 5\nprint('one')\nprint('n is', n)\nGrey(n * 20)"


def test_a_pin_and_a_later_run(t):
    # What a cell gave pinned; run again with other code, its line says that
    # it gives something else, and the comparison beside shows what.
    setup(t)
    for kind in KINDS:
        path, (one,) = make(t, kind, [PAGE])
        n = one + PAGE.split("\n").index("n = 5")
        script = ran(t, kind, n) + ";command:Pin the cell's output;cellswait;cellpinsdump;"
        script += "command:Compare the cell's output with the pinned one;cellswait;mdwait;"
        script += "key:End;key:Backspace;text:7;" + ran(t, kind, n, False) + ";cellpinsdump;mdwait;command:Go to the split on the right;mdwait;mddump"
        out = run(t, path, script)
        first, last = [k for k, l in enumerate(out) if l == "pins:"]
        t.check(kind + ": pinned", pins(out[:last]), (["%d python1 same T:one P:%s" % (one - 1, pins(out[:last])[0][0].split("P:")[1])], "%d[= as pinned]" % (one - 1)))
        got, marks = pins(out)
        t.check(kind + ": another", (got[0].split()[2], marks), ("differs", "%d[\u2260 not as pinned]" % (one - 1)))
        page = "\n".join(out[last:])
        for what in ("Cell 1 of cells." + kind, "Not the same as pinned", "-n = 5", "+n = 7", "-n is 5", "+n is 7", "one"):
            t.check(kind + ": the page has " + what, what in page, True)


def test_pins_survive_a_restart(t):
    # Kept by blit, by the file's path: there again when it is opened anew,
    # though nothing has run (a note has what its cells gave in it).
    setup(t)
    for kind in KINDS:
        path, (one, two) = make(t, kind, ["print('other')", PAGE])
        run(t, path, ran(t, kind, two) + ";command:Pin the cell's output;cellswait;save;settle:300")
        with open(path) as f:
            t.check(kind + ": nothing of it in the file", "pin" in f.read().replace("spin", ""), False)
        # (And found again with a cell put above it by another program.)
        if kind != "ipynb":
            with open(path) as f:
                was = f.read()
            t.write("work/cells." + kind, ("```python\nzero = 0\n```\n\n" if kind == "md" else "# %%\nzero = 0\n\n") + was)
        added = {"ipynb": 0, "py": 3, "md": 4}[kind]
        out = run(t, path, "cellpinsdump;" + ran(t, kind, two + added) + ";cellpinsdump")
        first, last = [k for k, l in enumerate(out) if l == "pins:"]
        moved = two - 1 + added
        t.check(kind + ": there", pins(out[:last])[0][0].split(" T:")[0], "%d python%d %s" % (moved, 2 if kind == "ipynb" else 3, "none" if kind == "py" else "same"))
        t.check(kind + ": the same once run again", pins(out)[0][0].split()[2], "same")


def test_several_pins_and_unpinning(t):
    setup(t)
    for kind in KINDS:
        path, (one, two) = make(t, kind, ["a = 1\nprint('a', a)", "print('b')"])
        pin = ";command:Pin the cell's output;cellswait;"
        script = ran(t, kind, one) + pin + "command:Pin the cell's output;cellswait;key:End;key:Backspace;text:2;" + ran(t, kind, one, False) + pin
        script += "cellpinsdump;command:Compare the cell's output with the pinned one;cellswait;mdwait;command:Go to the split on the right;key:Left;mdwait;mddump;key:X;cellpinsdump;key:X;cellpinsdump;command:Unpin the cell's output;settle:100;toastdump"
        out = run(t, path, script)
        dumps = [k for k, l in enumerate(out) if l == "pins:"]
        t.check(kind + ": each once", [l.split(" ", 1)[1] for l in pins(out[:dumps[1]])[0]], ["python1 differs T:a 1", "python1 same T:a 2"])
        t.check(kind + ": the one before", "Pin 1 of 2" in "\n".join(out), True)
        t.check(kind + ": X unpins the one on show", [l.split(" ", 1)[1] for l in pins(out[:dumps[2]])[0]], ["python1 same T:a 2"])
        t.check(kind + ": and the last", pins(out)[0], [])
        t.check(kind + ": none left on the disk", glob.glob(t.path("**", "pins", "*.json"), recursive=True), [])


def test_a_pin_goes_with_its_file(t):
    setup(t)
    folder = t.path("work", "sub")
    os.makedirs(folder)
    path, (one,) = make(t, "py", ["print('a')"], "sub/cells")
    run(t, path, ran(t, "py", one) + ";command:Pin the cell's output;cellswait")
    # (Renamed in blit, while it is not open.)
    beside = t.write("work/sub/a.txt", "a\n")
    run(t, beside, "command:Edit the folder as text;remotewait;vim:/cells<CR>ccother.py<Esc>;key:cmd+s;asked;remotewait;settle;cellswait")
    t.check("renamed", sorted(os.listdir(folder)), ["a.txt", "other.py"])
    out = run(t, t.path("work", "sub", "other.py"), "frame;cellpinsdump")
    t.check("under its new name", pins(out)[0][:1], ["1 python1 none T:a"])
    t.check("and only there", len(glob.glob(t.path("**", "pins", "*.json"), recursive=True)), 1)


def test_what_cannot_be_pinned(t):
    setup(t)
    for kind in KINDS:
        path, (one,) = make(t, kind, ["x = 1"])
        out = run(t, path, at(t, one) + ";command:Pin the cell's output;settle:100;toastdump;command:Compare the cell's output with the pinned one;settle:100;toastdump")
        t.check(kind + ": nothing yet", any(("Run the cell in a kernel" if kind == "py" else "has given nothing yet") in l for l in out), True)
        t.check(kind + ": no pin", any("Nothing is pinned here" in l for l in out), True)


def test_latex_is_drawn(t):
    # As a formula's picture (its rows have none of its TeX), and as text
    # where it cannot be drawn.
    setup(t)
    for kind in KINDS:
        path, (one, two) = make(t, kind, [SHOWN + "\nTex(r'$\\displaystyle \\frac{1}{1+x^{2}}$')", "Tex(r'so \\(x\\) is \\nosuchcommand')"])
        out = run(t, path, ran(t, kind, one) + ";" + ran(t, kind, two + (6 if kind == "md" else 0), False) + ";save;" + ("mdpreview;" if kind == "md" else "") + "command:Go to the split on the right;mdwait;frame;mddump")
        text = "\n".join(out)
        t.check(kind + ": drawn", len(re.findall(r"math: \S+.* \d+x\d+$", text, re.M)), 1)
        t.check(kind + ": as text where it cannot be", "so x is \\nosuchcommand" in text, True)
