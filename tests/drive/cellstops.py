"""A notebook's, a note's or a script's cell under the debugger, in the
kernel that runs: breakpoints in it and in the cells it calls, its variables
at a stop, steps, errors, begun again and ended; and arrays that a kernel or
a stopped cell holds, shown on hover and compared, NumPy's and a GPU
library's.

debugpy is a stand-in (tests/debugpy: the same protocol over sys.settrace),
and so is the GPU library (a cupy of the test's own, whose arrays give NumPy
nothing but by .get()). The requests' translation is tests/celldebug_test.cpp,
the arrays' tests/pyarrays_test.cpp.
"""

import json
import os
import re
import subprocess

HELPER = "def grow(n):\n    m = n + 1\n    return m * 2"
MAIN = "a = 5\n\nb = grow(a)\nprint('b is', b)"
LAST = "[][3]"

CUPY = '''import sys, numpy as np


class ndarray:
    device = "<CUDA Device 0>"

    def __init__(self, a):
        self.a = np.asarray(a)

    dtype = property(lambda s: s.a.dtype)
    shape = property(lambda s: s.a.shape)
    nbytes = property(lambda s: s.a.nbytes)

    def __getitem__(self, at):
        return ndarray(self.a[at])

    def __array__(self, *a, **k):
        raise TypeError("Implicit conversion to a NumPy array is not allowed. Please use `.get()`")

    def get(self):
        return self.a


asarray = ndarray
'''


def setup(t, bare=True):
    """A folder whose Python is python3 (`bare`: without what is installed), and the stand-ins on its path."""
    t.tool("python3")
    t.init("blit.opt.git.enabled = false\nblit.opt.editor.restore = false\nblit.opt.lsp.enabled = false\nblit.opt.editor.modal = true\n")
    t.write("p/.venv/bin/python", '#!/bin/sh\nexec python3 %s"$@"\n' % ("-S " if bare else ""), 0o755)
    t.write("mods/cupy.py", CUPY)
    t.env.update({"PYTHONPATH": os.pathsep.join([os.path.join(t.here, "debugpy"), t.path("mods")]), "PYTHONDONTWRITEBYTECODE": "1", "BLIT_FAKE_DEBUGPY": t.path("asked"), "SHELL": "/bin/bash"})


def notebook(t, *cells):
    path = t.path("p", "n.ipynb")
    with open(path, "w") as f:
        json.dump({"cells": [{"cell_type": "code", "execution_count": None, "id": "c%d" % k, "metadata": {}, "outputs": [], "source": c.splitlines(True)} for k, c in enumerate(cells)],
                   "metadata": {"language_info": {"name": "python"}}, "nbformat": 4, "nbformat_minor": 5}, f)
    return path


def lines(path):
    """The lines each cell of a notebook begins at in its script, from 1."""
    with open(path) as f:
        at, out = 1, []
        for c in json.load(f)["cells"]:
            out.append(at + 1)
            at += 2 + len(c["source"])
    return out


def go(t, script, path):
    return t.once("frame;mdwait;" + script, path, size="1400x900")


def dumps(out):
    """What debugdump printed: up to its output."""
    return [l.split("; output:")[0] for l in out if re.match(r"(sessions: .*?; )?(idle|starting|running|stopped)\b", l)]


def test_a_notebooks_cell(t):
    # A breakpoint in the cell debugged and one in a cell run before it, whose
    # function it calls: a stop at each, with its variables and its stack in
    # both; stepped out of; then on to its end, its output under it.
    setup(t)
    p = notebook(t, HELPER, MAIN, LAST)
    one, two, _ = lines(p)
    out = go(t, "vim:%dG;key:shift+Return;nbwait;break:%d;break:%d;vim:%dG;key:F5;debugwait:stopped;debugdump;caretdump;" % (one, one + 1, two + 2, two)
             + "key:F5;debugwait:stopped;debugdump;caretdump;key:F10;debugwait:stopped;debugdump;"
             + "key:shift+F11;debugwait:stopped;debugdump;caretdump;key:F5;debugwait:idle;nbwait;debugdump;nbkernel;save", p)
    d = dumps(out)
    t.check("stopped in the cell, its variables", d[0], "stopped (breakpoint); stack: <module>@%d; vars: a=5" % (two + 2))
    t.check("then in the cell above it, that it calls", d[1], "stopped (breakpoint); stack: grow@%d <module>@%d; vars: n=5" % (one + 1, two + 2))
    t.check("a step over", d[2], "stopped (step); stack: grow@%d <module>@%d; vars: m=6 n=5" % (one + 2, two + 2))
    t.check("a step out, to the cell", d[3].split("; vars")[0], "stopped (step); stack: <module>@%d" % (two + 2))
    t.check("the cursor at each stop", [l for l in out if re.match(r"\*?\d+:\d+$", l)], ["*%d:1" % (two + 2), "*%d:1" % (one + 1), "*%d:1" % (two + 2)])
    t.check("ended with the cell", d[4], "idle")
    t.check("the kernel is still there", len([l for l in out if re.match(r"python pid \d+ idle", l)]), 1)
    with open(p) as f:
        cells = json.load(f)["cells"]
    t.check("its output under it, and its count", (cells[1]["execution_count"], "".join(cells[1]["outputs"][0]["text"])), (2, "b is 12\n"))


def test_an_error_and_again(t):
    # With no breakpoint the cell stops at its first line. An error stops it
    # where it was raised; F5 lets it end. Restart runs the cell again from its
    # first line; Stop interrupts it, the kernel kept.
    setup(t)
    p = notebook(t, HELPER, "x = 1\n[][3]", "import time\nk = 0\nwhile True:\n    k += 1\n    time.sleep(0.01)", "print('k', k >= 0)")
    _, two, three, four = lines(p)
    out = go(t, "vim:%dG;key:F5;debugwait:stopped;debugdump;key:F5;debugwait:stopped;debugdump;command:Restart debugging;debugwait:stopped;debugdump;key:F5;debugwait:stopped;key:F5;debugwait:idle;nbwait;save;" % two
             + "break:%d;vim:%dG;key:F5;debugwait:stopped;break:%d;key:F5;command:Stop debugging;debugwait:idle;nbwait;debugdump;vim:%dG;key:shift+Return;nbwait;save" % (three + 3, three, three + 3, four), p)
    d = dumps(out)
    t.check("stopped at its first line", d[0].split("; vars")[0], "stopped (entry); stack: <module>@%d" % two)
    t.check("stopped where it was raised", (d[1].split(":")[0], "IndexError: list index out of range" in d[1], "stack: <module>@%d; vars: x=1" % (two + 1) in d[1]), ("stopped (exception", True, True))
    t.check("begun again: at its first line once more", d[2], "stopped (entry); stack: <module>@%d; vars: x=1" % two)
    with open(p) as f:
        cells = json.load(f)["cells"]
    t.check("its error under it, once", ([o["output_type"] for o in cells[1]["outputs"]], cells[1]["execution_count"]), (["error"], 2))
    t.check("stopped: interrupted", [o.get("ename") for o in cells[2]["outputs"]], ["KeyboardInterrupt"])
    t.check("what it had made is there still", "".join(cells[3]["outputs"][0]["text"]), "k True\n")


def test_ends_with_its_kernel(t):
    # The kernel restarted, or the notebook closed, while a cell is stopped:
    # the session is over.
    setup(t)
    p = notebook(t, MAIN.replace("grow(a)", "a"))
    for what in ("command:Restart the kernel", "command:Close the tab"):
        out = go(t, "break:3;key:F5;debugwait:stopped;%s;debugwait:idle;debugdump" % what, p)
        t.check(what.split(":")[1] + ": over", dumps(out)[-1], "idle")


def test_a_note_and_a_script(t):
    # The same in a note's Python cell and in a script's; no debugger for a
    # shell's cell, which says so; F5 in a script is the script's own.
    setup(t)
    n = t.write("p/n.md", "# Growth\n\n```python\n%s\n```\n\n```python\n%s\n```\n\n```sh\necho hi\n```\n" % (HELPER, MAIN))
    out = go(t, "vim:4G;command:Run the cell and stay;noterunwait;break:5;vim:10G;command:Debug the cell;debugwait:stopped;debugdump;key:F5;debugwait:idle;noterunwait;"
             + "vim:/echo<CR>;command:Debug the cell;messagewait:no debugger;save", n)
    t.check("a note's", dumps(out)[0], "stopped (breakpoint); stack: grow@5 <module>@12; vars: n=5")
    with open(n) as f:
        t.check("its output in the note", re.findall(r"```output run:\w+\n(.*?)\n```", f.read(), re.S), ["b is 12"])
    # A cell put together from another block: stopped in that one, where it is
    # written, and begun again.
    n = t.write("p/b.md", "# Growth\n\n```python name=grow\n%s\n```\n\n```python\n<<grow>>\na = 5\nb = grow(a)\nprint('b is', b)\n```\n" % HELPER)
    out = go(t, "break:5;break:12;vim:12G;command:Debug the cell;debugwait:stopped;debugdump;key:F5;debugwait:stopped;debugdump;command:Restart debugging;debugwait:stopped;debugdump;"
             "break:12;key:F5;debugwait:stopped;key:F5;debugwait:idle;noterunwait;save", n)
    d = dumps(out)
    t.check("a block's", d[:2], ["stopped (breakpoint); stack: <module>@12; vars: a=5", "stopped (breakpoint); stack: grow@5 <module>@12; vars: n=5"])
    t.check("a block's, begun again", d[2].split("; vars")[0], "stopped (breakpoint); stack: <module>@12")
    with open(n) as f:
        t.check("its output under the cell", re.findall(r"print.*\n```\n+```output run:\w+\n(.*?)\n```", f.read(), re.S), ["b is 12"])
    s = t.write("p/s.py", "# %%%%\n%s\n\n# %%%%\n%s\n" % (HELPER, MAIN))
    out = go(t, "vim:2G;command:Run the cell in a kernel (# %%%%);nbwait;break:3;break:9;vim:7G;command:Debug the cell;debugwait:stopped;debugdump;key:F5;debugwait:stopped;debugdump;key:F5;debugwait:idle;nbwait" % (), s)
    t.check("a script's", dumps(out), ["stopped (breakpoint); stack: <module>@9; vars: a=5", "stopped (breakpoint); stack: grow@3 <module>@9; vars: n=5"])


ARRAYS = "import numpy as np, cupy\ncpu = np.arange(12, dtype='f4').reshape(3, 4)\ngot = cpu.copy()\ngot[1, 2] = np.nan\ngpu = cupy.asarray(got)"


def test_arrays(t):
    # An array on hover: its shape, range and a plot with its NaN, NumPy's and
    # the GPU library's, from the idle kernel and from a stopped cell. Two
    # compared, chosen from the list. (Where python3 has NumPy.)
    setup(t, bare=False)
    if subprocess.run(["python3", "-c", "import numpy"], capture_output=True).returncode:
        t.skip("no numpy for python3 here")
    p = notebook(t, ARRAYS, "gpu\ndone = 1")
    one, two = lines(p)
    hover = "command:Show what this is;hoverwait;frame;hoverdump:text;"
    out = "\n".join(go(t, "vim:%dG;key:shift+Return;nbwait;vim:%dG0;%skey:Escape;vim:%dG0;%s" % (one, one + 1, hover, two, hover), p))
    t.check("NumPy's, on hover", "cpu: float32 (3, 4)" in out and "0.0 to 11.0, mean 5.5" in out, True)
    t.check("the GPU library's, and where its NaN is", "gpu: float32 (3, 4)" in out and "on CUDA Device 0" in out and "1 NaN, at [1, 2]" in out and "×" in out, True)
    out = "\n".join(go(t, "vim:%dG;key:shift+Return;nbwait;break:%d;vim:%dG;key:F5;debugwait:stopped;vim:%dG0;%s" % (one, two + 1, two, two, hover), p))
    t.check("in a stopped cell", "gpu: float32 (3, 4)" in out and "1 NaN, at [1, 2]" in out, True)
    out = "\n".join(go(t, "vim:%dG;key:shift+Return;nbwait;vim:%dG0;command:Compare two live arrays…;nbwait;frame;finddump;key:Return;text:cpu;key:Return;key:Return;nbwait;frame;vim:gg;docdump:60" % (one, two), p))
    t.check("those there, listed", [w in out for w in ("cpu  float32 (3, 4)", "gpu  float32 (3, 4)")], [True, True])
    t.check("the GPU's against NumPy's", "1 of 12 values differ" in out and "[1, 2]" in out, True)


def test_on_another_machine(t):
    # A notebook on another machine (tests/fake-ssh.sh in ssh's place): its
    # breakpoints reach the kernel there, and a stop leads back to it here.
    setup(t)
    there = t.path("there")
    os.makedirs(there + "/p/.venv/bin")
    os.rename(notebook(t, HELPER, MAIN), there + "/p/n.ipynb")
    t.write("there/p/.venv/bin/python", '#!/bin/sh\nPYTHONPATH="%s" exec python3 -S "$@"\n' % t.env["PYTHONPATH"], 0o755)
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": there})
    one, two = lines(there + "/p/n.ipynb")
    out = go(t, "open:ssh://box%s/p/n.ipynb;remotewait;mdwait;vim:%dG;key:shift+Return;nbwait;break:%d;break:%d;vim:%dG;key:F5;debugwait:stopped;debugdump;" % (there, one, one + 1, two + 2, two)
             + "key:F5;debugwait:stopped;debugdump;caretdump;key:F5;debugwait:idle;nbwait;nbdump", t.write("p/x.txt", "x\n"))
    t.check("both stops", dumps(out), ["stopped (breakpoint); stack: <module>@%d; vars: a=5" % (two + 2), "stopped (breakpoint); stack: grow@%d <module>@%d; vars: n=5" % (one + 1, two + 2)])
    t.check("the cursor there, and its output", ("*%d:1" % (one + 1) in out, any("b is 12" in l for l in out)), (True, True))
