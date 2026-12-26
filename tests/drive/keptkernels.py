"""Kernels that outlive blit (src/agentcore/kernelkeep.hpp,
notebook.keep_kernels), and what each cell cost: a notebook, a script of
"# %%" cells and a note joined to the kernel they had, after a quit, a crash
and over ssh (tests/fake-ssh.sh standing in for it), with its variables, the
output it made meanwhile and the cells that were still to run; the list of
those kept, and ending one; one left idle ending by itself; each cell's time
and memory, with the run before. BLIT_KERNEL_KEEP=1 has a driven run keep
its kernels, as a window's are. Nothing here outlives its test: `done` ends
what is left. The keeper itself is tests/kernelkeep_test.cpp.
"""

import json
import os
import re
import shutil
import signal
import subprocess

import cellstops
import drive
import notebook
import noterun
import sqlcells
from kept import alive, crashes, keepers, quits, row

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"

# Three cells: one that leaves a variable; one that says it has begun (a
# file, "began"), then waits for a file ("go"); one after it, still to run
# meanwhile, which leaves a file ("done").
CELLS = [
    "import os, time\nx = 40\nprint('first')",
    "print('begun', flush=True)\nopen('%s/began', 'w').write(str(os.getpid()))\nwhile not os.path.exists('%s/go'): time.sleep(0.05)\nx += 2\nprint('meanwhile', x)",
    "x += 1\nprint('after', x)\nopen('%s/done', 'w').close()",
]


def cells(t):
    return [c.replace("%s", t.path("work")) for c in CELLS]


def setup(t, more=""):
    """work/ with plain Python as its environment's, and kernels kept."""
    t.write("work/.venv/bin/python", '#!/bin/sh\nexec python3 -S "$@"\n', 0o755)
    t.env["BLIT_KERNEL_KEEP"] = "1"
    t.init(INIT + "blit.opt.notes.folder = '%s'\n" % t.path("work") + more)


def make_notebook(path, codes):
    cell = lambda s: {"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [], "source": s.splitlines(True)}
    with open(path, "w") as f:
        json.dump({"cells": [cell(c) for c in codes], "metadata": {"language_info": {"name": "python"}}, "nbformat": 4, "nbformat_minor": 5}, f)


def kernels(t):
    """The sockets of the kernels kept, here and on the machine there."""
    return keepers(t, "kernels") + keepers(t, "kernels", "there/.blit-state")  # (fake-ssh.sh's)


def none_left(t, seconds=20):
    return drive.wait_for(lambda: not kernels(t), seconds * t.slowdown)


def wait_file(t, rel):
    return bool(drive.wait_for(lambda: os.path.exists(t.path(rel)) and (rel.endswith("done") or open(t.path(rel)).read()), 30 * t.slowdown))


def pid(t, rel="work/began"):
    return int(open(t.path(rel)).read()) if wait_file(t, rel) else 0


def said(b):
    """The list as it is now, a row to a line."""
    return [l.strip(">| ") for l in b("command:Show the kernels kept running;kernelslooked;frame;" + row(1) + ";docdump:40")][1:]


def done(t, env=None):
    """Every kernel still kept ended, through the list (over ssh with `env`: the machine connected to first)."""
    if kernels(t):
        b = t.blit(env=env)
        if env:
            b("open:ssh://box%s;remotewait" % t.path("there", "w", "other.txt"))
        b("lua:blit.opt.editor.restore = false;command:Show the kernels kept running;kernelslooked;frame")
        for _ in kernels(t):
            b(row(2) + ";key:Delete;kernelslooked;frame")
        b.close()
    t.check("no kernel left behind", none_left(t), True)


def agents(there):
    """blit's agent there and what it runs for blit, the keepers of the kernels left out."""
    ps = subprocess.run(["ps", "-axo", "pid=,command="], stdout=subprocess.PIPE, text=True).stdout
    return [int(l.split(None, 1)[0]) for l in ps.splitlines() if there + "/.cache/blit/blit-agent" in l and "--keep-kernel" not in l]


def outs(path):
    """What each cell of a saved notebook printed, in a line (an error's name for one that failed)."""
    with open(path) as f:
        return [" ".join(" ".join("".join(o["text"]) if o["output_type"] == "stream" else o.get("ename", o["output_type"]) for o in c["outputs"]).split()) for c in json.load(f)["cells"]]


def plain(line):
    """A line with its times and sizes as words."""
    return re.sub(r"\b[0-9.]+ (?:ns|µs|ms|s|min)\b", "TIME", re.sub(r"[0-9.,]+ [KMG]B\b", "SIZE", line))


def test_a_notebook_through_a_quit(t):
    setup(t)
    p = t.path("work", "n.ipynb")
    make_notebook(p, cells(t) + ["print('x is', x, os.getpid())"])
    try:
        b = t.blit()
        b("open:%s;mdwait;kernelslooked;vim:2G;key:shift+Return;key:shift+Return;key:shift+Return;nbwait:started;frame" % p)
        kernel = pid(t)
        t.check("quitting with a cell running: nothing asked of the kernel", "kernel" in quits(b, "save;key:cmd+Q;asked")[0], False)
        t.check("the kernel goes on", alive(kernel), True)
        t.write("work/go", "")
        t.check("and the cell after it runs with no blit there", wait_file(t, "work/done"), True)
        b = t.blit()
        b("open:%s;mdwait;kernelslooked;nbwait;save" % p)
        t.check("opened again: the output of all three", outs(p), ["first", "begun meanwhile 42", "after 43", ""])
        t.check("joined, not another kernel", (len(kernels(t)), "python pid %d idle" % kernel == b.last("nbkernel")), (1, True))
        end = "key:cmd+Down" if t.mac else "key:cmd+End"
        b(end + ";key:shift+Return;nbwait;save")
        t.check("its variables are there, in the same program", outs(p)[-1], "x is 43 %d" % kernel)
        b("key:" + ("cmd+W" if t.mac else "ctrl+F4") + ";frame")
        t.check("its tab closed: it ends, as before", (none_left(t), alive(kernel)), (True, False))
        b.close()
    finally:
        done(t)


def test_a_script_through_a_crash(t):
    # blit killed while the script's second cell runs: nothing was said to the
    # kernel. Opened again while the cell still runs, then what comes after.
    setup(t)
    p = t.write("work/s.py", "".join("# %%%% %d\n%s\n\n" % (k, c) for k, c in enumerate(cells(t), 1)) + "# %% 4\nprint('x is', x)\n")
    try:
        b = t.blit()
        b("open:%s;frame;kernelslooked;vim:2G;command:Run the cell in a kernel (# %%%%);key:shift+Return;key:shift+Return;nbwait:started;frame" % p)
        kernel = pid(t)
        crashes(b)
        t.check("blit killed: the kernel goes on", alive(kernel), True)
        b = t.blit()
        out = b("open:%s;frame;kernelslooked;nbwait:started;nbkernel;nbdump" % p)
        t.check("opened again as the cell runs: one kernel, a cell of it running and one to come", out[-2], "python pid %d running 1 waiting" % kernel)
        t.check("what it had written by then", [w in out[-1] for w in ("first", "begun", "meanwhile")], [True, True, False])
        t.write("work/go", "")
        out = b("nbwait;nbdump")[-1]
        t.check("then the rest, as it comes", [w in out for w in ("first", "meanwhile 42", "after 43")], [True] * 3)
        quits(b)
        t.check("and kept again", len(kernels(t)), 1)
    finally:
        done(t)


NOTE = """# Two languages

```python
import os, time
x = 40
```

```python
print('begun', flush=True)
open('%s/began', 'w').write(str(os.getpid()))
while not os.path.exists('%s/go'): time.sleep(0.05)
x += 2
print('meanwhile', x)
```

```python uses=limits.txt
print('after', x)
open('%s/done', 'w').close()
```

```sh
here=mine
echo $$ > '%s/shell'
```

```sh
echo "$here $$"
```

```r
a <- 3
```

```r
say(a)
```
"""


def test_a_note_through_a_quit(t):
    setup(t)
    t.env.update(noterun.jupyter(t))  # (R: a stand-in's)
    t.write("work/limits.txt", "4\n")
    p = t.write("work/Kept.md", NOTE.replace("%s", t.path("work")))
    at = lambda line: "vim:%dG" % line
    try:
        b = t.blit()
        b("open:%s;frame;kernelslooked;%s;key:ctrl+Return;%s;key:ctrl+Return;noterunwait;%s;command:Run the cell and those below;noterunwait:started;frame" % (p, at(22), at(31), at(4)))
        kernel, shell = pid(t), pid(t, "work/shell")
        t.check("a kernel for each language, Jupyter's too", len(kernels(t)), 3)
        quits(b, "save")
        t.check("both go on", (alive(kernel), alive(shell)), (True, True))
        t.write("work/go", "")
        t.check("the cells after it run with no blit there", wait_file(t, "work/done"), True)
        b = t.blit()
        out = b("open:%s;frame;kernelslooked;noterunwait;save;frame;noterunwait;noterundump:cells" % p)
        t.check("opened again: nothing out of date, one that uses a file neither", [l for l in out if " stale" in l], [])
        text = open(p).read()
        t.check("  what they gave, in the note", re.findall(r"```output run:\S+\n(.*?)\n```", text, re.S)[:2], ["begun\nmeanwhile 42", "after 42"])
        b("vim:/echo \"<CR>;key:ctrl+Return;noterunwait;save")
        b("vim:/say(a<CR>;key:ctrl+Return;noterunwait;save")
        t.check("Jupyter's too", "ir says 3\n" in open(p).read(), True)
        t.check("the shell is the one it was", "mine %d\n" % shell in open(p).read(), True)
        t.check("no other kernel", len(kernels(t)), 3)
        b.close()
    finally:
        done(t)


PROGRAMS = {
    "lua": ["local x = 40",
            "print('begun')\nio.stdout:flush()\nio.open('%s/began', 'w'):write('1'):close()\nwhile not io.open('%s/go') do os.execute('sleep 0.05') end\nx = x + 2\nprint('meanwhile ' .. x)",
            "io.open('%s/done', 'w'):close()\nlocal y = x + 1\nprint('after ' .. x)", "x + y"],
    "cpp": ["#include <stdio.h>\n#include <unistd.h>\nint x = 40;",
            "puts(\"begun\");\nfflush(stdout);\nFILE* began = fopen(\"%s/began\", \"w\");\nfputs(\"1\", began);\nfclose(began);\nwhile (access(\"%s/go\", F_OK)) usleep(50000);\nx += 2;\nprintf(\"meanwhile %d\\n\", x);",
            "printf(\"after %d\\n\", x);\nint y = x + 1;\nfclose(fopen(\"%s/done\", \"w\"));", "x + y"],
}
PROGRAMS["c"] = [c.replace("FILE* ", "FILE *") for c in PROGRAMS["cpp"]]


def test_lua_and_c_through_a_quit(t):
    # A program that reads its cells from blit goes on as Python does: what
    # it was asked and said is read again, so the next cell of C has what
    # those before it made, one that ran with no blit there among them.
    for lang, codes in PROGRAMS.items():
        compiler = next((c for c in {"cpp": ("g++", "g++-16", "clang++"), "c": ("gcc", "gcc-16", "clang")}.get(lang, ()) if shutil.which(c)), "")
        if lang != "lua" and not compiler:
            continue
        setup(t)
        t.env.update({"CXX" if lang == "cpp" else "CC": compiler} if compiler else {})
        work = t.path("work", lang)
        os.makedirs(work)
        p = t.write("work/%s.md" % lang, "".join("```%s\n%s\n```\n\n" % (lang, c.replace("%s", work)) for c in codes))
        lines = open(p).read().split("\n")
        starts = ["vim:%dG;command:Run the cell and stay;" % (k + 2) for k, l in enumerate(lines) if l == "```" + lang]
        try:
            b = t.blit()
            b("open:%s;frame;kernelslooked;%snoterunwait;%s%snoterunwait:started;frame" % (p, *starts[:3]))
            t.check(lang + ": at its second cell", wait_file(t, "work/%s/began" % lang), True)
            quits(b, "save")
            t.check(lang + ": kept", len(kernels(t)), 1)
            t.write("work/%s/go" % lang, "")
            t.check(lang + ": the cell after it runs with no blit there", wait_file(t, "work/%s/done" % lang), True)
            b = t.blit()
            b("open:%s;frame;kernelslooked;noterunwait;vim:/^x + y<CR>;command:Run the cell and stay;noterunwait;save" % p)
            t.check(lang + ": what they gave, and a cell with all they made", re.findall(r"```output run:\S+\n(.*?)\n```", open(p).read(), re.S), ["begun\nmeanwhile 42", "after 42", "85"])
            t.check(lang + ": in the same kernel", len(kernels(t)), 1)
            b.close()
        finally:
            done(t)


def test_sql_through_a_quit(t):
    # A SQL cell's rows are in a buffer that its kernel keeps: there again
    # with it, in the note and by their name in each language. A notebook's
    # %%sql cell that waited runs with no blit there.
    env = sqlcells.tools(t)
    t.env.update(env, BLIT_KERNEL_KEEP="1")
    p = noterun.setup(t, sqlcells.FRAMES + sqlcells.TOTALS + "\n```python\nprint(totals.column('total').to_pylist())\n```\n\n```r\nsay(totals.to_pylist()[1]['total'])\n```\n\n```sql\nSELECT count(*) AS n FROM sales\n```\n", bare=False)
    stay = "command:Run the cell and stay;noterunwait;"
    n = t.path("Notes", "n.ipynb")
    w = t.path("Notes")
    make_notebook(n, ["import pyarrow as pa, os, time\nt = pa.table({'a': [3, 4]})", CELLS[1].replace("%s", w).replace("x += 2", "x = 2"), "%%sql\n-- blit: as twice\nSELECT a * 2 AS b FROM t",
                      "print(twice.column('b').to_pylist())\nopen('%s/done', 'w').close()" % w])
    try:
        b = t.blit()
        b("open:%s;frame;kernelslooked;vim:2G;%svim:/^people<CR>;%svim:/^SELECT sales<CR>;%s" % (p, stay, stay, stay))
        b("open:%s;mdwait;kernelslooked;vim:1G;command:Run all the cells;nbwait:started;frame" % n)
        t.check("a notebook at its second cell", wait_file(t, "Notes/began"), True)
        quits(b, "save;open:%s;save" % p)
        t.check("Python's and R's kept, and the notebook's", len(kernels(t)), 3)
        t.write("Notes/go", "")
        t.check("the notebook's cells run, SQL among them", wait_file(t, "Notes/done"), True)
        b = t.blit()
        out = b("open:%s;frame;kernelslooked;noterunwait;vim:/^SELECT sales<CR>;command:Show the value at the cursor;noterunwait;tablewait;frame;tabledump" % p)
        t.check("the rows, from the buffer", any("2 rows 3 cols arrow" in l for l in out), True)
        b("open:%s;frame;vim:/^print(totals<CR>;%svim:/^say(<CR>;%svim:/^SELECT count<CR>;%ssave" % (p, stay, stay, stay))
        text = open(p).read()
        t.check("by their name in Python", "[5000, 2000]" in noterun.cell(text, "python", 1), True)
        t.check("and in R", noterun.cell(text, "r", 1), "```output run:X\nir says 2000\n```\n")
        t.check("another query over the frame there", "| 3000 |" in noterun.cell(text, "sql", 1), True)
        b("open:%s;mdwait;kernelslooked;nbwait;save" % n)
        with open(n) as f:
            cells = [c["outputs"] for c in json.load(f)["cells"]]
        t.check("the notebook's rows, and the cell after them", ("8</td>" in "".join(cells[2][0]["data"]["text/html"]) if cells[2] else cells, outs(n)[3]), (True, "[6, 8]"))
        t.check("no others", len(kernels(t)), 3)
        b.close()
    finally:
        done(t)
    t.check("the buffers went with the kernels", bool(drive.wait_for(lambda: not os.listdir(t.path("shared")), 10 * t.slowdown)), True)


def test_a_cell_under_the_debugger(t):
    # Blit quits, or is killed, with a cell stopped at a breakpoint: there is
    # nobody to let it go on, so the debugger lets go of it and it runs to
    # its end, as the cell after it does.
    cellstops.setup(t)
    t.env["BLIT_KERNEL_KEEP"] = "1"
    folder = t.path("p")
    codes = ["a = 5\nb = a + 1\nprint('b is', b)", "print('after', b)\nopen('%s/done', 'w').close()" % folder]
    p = t.write("p/n.md", "".join("```python\n%s\n```\n\n" % c for c in codes))
    for how in (quits, crashes):
        try:
            b = t.blit(size="1400x900")
            b("open:%s;frame;kernelslooked;break:3;vim:2G;command:Debug the cell;debugwait:stopped;vim:/^print('after<CR>;command:Run the cell and stay;settle:300;frame" % p)
            how(b)
            t.check(how.__name__ + ": it runs to its end, and the next one", wait_file(t, "p/done"), True)
            b = t.blit(size="1400x900")
            b("open:%s;frame;kernelslooked;noterunwait;save" % p)
            t.check(how.__name__ + ": what they gave", re.findall(r"```output run:\S+\n(.*?)\n```", open(p).read(), re.S), ["b is 6", "after 6"])
            b("vim:2G;break:3;command:Debug the cell;debugwait:stopped;key:F5;debugwait:idle;noterunwait")
            t.check(how.__name__ + ": debugged again there", len(kernels(t)), 1)
            b.close()
            os.remove(t.path("p", "done"))
            t.write("p/n.md", "".join("```python\n%s\n```\n\n" % c for c in codes))
        finally:
            done(t)


def test_the_list(t):
    setup(t)
    n, s = t.path("work", "n.ipynb"), t.write("work/s.py", "# %%\nprint('here')\n")
    make_notebook(n, cells(t))
    try:
        b = t.blit()
        b("open:%s;mdwait;kernelslooked;vim:2G;key:shift+Return;key:shift+Return;nbwait:started" % n)
        kernel = pid(t)
        quits(b)
        b = t.blit(size="1400x700")
        # (The session has the notebook back: another folder's, here, so that it has no window.)
        b.close()
        b = t.blit(size="1400x700", env={"BLIT_STATE_DIR": t.path("state"), "BLIT_INIT": t.write("none.lua", INIT + "blit.opt.editor.restore = false\n")})
        b("open:%s;frame;kernelslooked;vim:2G;command:Run the cell in a kernel (# %%%%);nbwait" % s)
        rows = said(b)
        t.check("under where each is", [l for l in rows if not re.search(r"n\.ipynb|s\.py", l)],
                ["Not open in any window", "", "Open in this window", "", "Enter: open its file, with the kernel   Delete: end it   r: look again"])
        t.check("one left, with a cell running: its file, its language, its memory", bool(re.search(r"work/n\.ipynb +python +running a cell, [0-9.]+ MB$", rows[1])), True)
        t.check("one here", bool(re.search(r"work/s\.py +python +idle for .*MB$", rows[4])), True)
        t.check("Enter: its file, and the kernel with it", bool(b(row(2) + ";key:Return;frame;mdwait;kernelslooked;frame") is not None and drive.wait_for(lambda: "pid %d running" % kernel in b.last("nbkernel"), 10 * t.slowdown)), True)
        t.check("now open here", "Not open in any window none" in " ".join(said(b)), True)
        line = 1 + next((k for k, l in enumerate(said(b)) if "n.ipynb" in l), 0)
        got = b(row(line) + ";key:Delete;kernelslooked;frame;asked")[-1]
        t.check("Delete on one that runs a cell: asked first, then ended", (got.endswith('The kernel of "n.ipynb" is running a cell. End it?'), bool(drive.wait_for(lambda: not alive(kernel), 20 * t.slowdown))), (True, True))
        b.close()
    finally:
        done(t)


def test_what_ends_one(t):
    # Idle with no blit, one ends after notebook.keep_idle; one that runs a
    # cell does not. With notebook.keep_kernels off, all end with blit.
    setup(t, "blit.opt.notebook.keep_idle = 0.0003\n")
    n, s = t.path("work", "n.ipynb"), t.write("work/s.py", "# %%\nprint('here')\n")
    make_notebook(n, cells(t))
    try:
        b = t.blit()
        b("open:%s;frame;kernelslooked;vim:2G;command:Run the cell in a kernel (# %%%%);nbwait;open:%s;mdwait;kernelslooked;vim:2G;key:shift+Return;key:shift+Return;nbwait:started" % (s, n))
        kernel = pid(t)
        t.check("two are kept", len(kernels(t)), 2)
        quits(b)
        t.check("the idle one ends", drive.wait_for(lambda: len(kernels(t)) == 1, 30 * t.slowdown), True)
        t.check("the one at work does not", alive(kernel), True)
        t.write("work/go", "")
        t.check("until it is done and idle too", none_left(t), True)
        os.remove(t.path("work", "began"))
        os.remove(t.path("work", "go"))
        t.init(INIT + "blit.opt.notebook.keep_kernels = false\n")
        b = t.blit()
        b("open:%s;mdwait;kernelslooked;vim:2G;key:shift+Return;key:shift+Return;nbwait:started" % n)
        kernel = pid(t)
        quits(b)
        t.check("with keep_kernels off: it ends with blit", (none_left(t), bool(drive.wait_for(lambda: not alive(kernel), 20 * t.slowdown))), (True, True))
    finally:
        done(t)


COSTS = ["import time\nkeep = globals().get('keep', [])", "time.sleep(0 if keep else 0.4)\nkeep.append(bytearray(b'x') * 60000000)", "b = bytearray(b'x') * 90000000\ndel b"]


def test_what_each_cell_cost(t):
    # The time and memory of each cell beside its "# %%" (a notebook), or on
    # its block (a note), with the run before's; all of them as a table.
    setup(t)
    n = t.path("work", "c.ipynb")
    make_notebook(n, COSTS)
    p = t.write("work/Costs.md", "".join("```python\n%s\n```\n\n" % c for c in COSTS) + "```sh\nsleep 0.4; seq 1 200000 | sort -rn | head -1\n```\n")
    table = "command:Show each cell's time and memory;tablewait;frame;tabledump"
    try:
        b = t.blit(size="1600x900")
        got = plain(b.last("open:%s;mdwait;kernelslooked;vim:1G;command:Run all the cells;nbwait;frame;nbdump" % n))
        # (A Mac's allocator keeps the large block given back, for the next.)
        t.check("a notebook's: after its cells' first lines", got.count("TIME") == 3 and "SIZE kept" in got and (t.mac or "SIZE at its peak" in got) or got, True)
        t.check("as a table", "3 rows 9 cols" in b.last(table), True)
        got = plain(b.last("open:%s;frame;command:Run all the cells;nbwait;frame;nbdump" % n))
        t.check("run again: another time, the one before beside it", "TIME (was TIME)" in got, True)
        before = re.search(r"2:6,.*?,([0-9.]+),([0-9.]+) 3:", b.last("command:Show each cell's time and memory;tablewait;frame;tabledump"))
        # (A cell is timed from when its beginning is heard of, which on a busy
        # machine is a few ms late: one that sleeps 0.4 s may take 0.394 s.)
        t.check("in the table too", bool(before) and float(before.group(1)) < 0.3 <= float(before.group(2)), True)
        out = [plain(l) for l in b("open:%s;frame;kernelslooked;command:Run all the cells;noterunwait;frame;noterundump:marks" % p)]
        t.check("a note's: on its blocks", ([bool(re.search(r"TIME", l)) for l in out[-4:]], "SIZE kept" in out[-3]), ([True] * 4, True))
        got = b.last(table)
        shell = re.search(r" 4:\d+,sleep 0.4.*?,([0-9.]+)", got)
        t.check("and its table, the shell's time its own", ("4 rows 9 cols" in got, bool(shell) and 0.3 <= float(shell.group(1)) < 5), (True, True))
        got = b.last("lua:blit.opt.notebook.show_costs = false;frame;open:%s;frame;nbdump" % n)
        t.check("notebook.show_costs off: not beside the code", "ms" in got, False)
        b.close()
    finally:
        done(t)


def test_a_script_and_a_note_over_ssh(t):
    setup(t)
    there = t.path("there")
    t.write("there/w/.venv/bin/python", '#!/bin/sh\nexec python3 -S "$@"\n', 0o755)
    s = t.write("there/w/s.py", "# %%%% 1\nx = 40\n\n# %%%% 2\nimport os\nopen('%s/w/script', 'w').write(str(os.getpid())); print('x is', x, os.getpid())\n" % there)
    n = t.write("there/w/Kept.md", "```python\nx = 7\n```\n\n```python\nprint('x is', x)\n```\n\n```sh\ny=mine\n```\n\n```sh\necho \"y is $y\"\n```\n")
    env = notebook.remote_env(t, there)
    script, note = "open:ssh://box%s;remotewait;frame;kernelslooked;" % s, "open:ssh://box%s;remotewait;frame;kernelslooked;" % n
    run, stay = "command:Run the cell in a kernel (# %%);nbwait;", "command:Run the cell and stay"
    try:
        b = t.blit(env=env)
        b(script + "vim:2G;" + run + note + "vim:2G;%s;vim:10G;%s;noterunwait;frame" % (stay, stay))
        t.check("three kernels there", len(kernels(t)), 3)
        quits(b)
        b = t.blit(env=dict(env, BLIT_FAKE_SLOW="0.3"))  # (a slow host: cells are asked for before what was done there is known)
        out = b(script + "vim:5G;" + run + "nbdump")
        t.check("the script's, joined", "x is 40 %d" % pid(t, "there/w/script") in out[-1], True)
        b(note + "vim:6G;%s;vim:/y is<CR>;%s;" % (stay, stay) + "noterunwait;save;remotewait")
        t.check("the note's, both", re.findall(r"```output[^\n]*\n(.*?)\n```", open(n).read(), re.S), ["x is 7", "y is mine"])
        t.check("no others", len(kernels(t)), 3)
        b.close()
    finally:
        done(t, env)


def test_over_ssh(t):
    # The kernel there, kept by blit's agent there: through a quit, the agent
    # killed under it (as a dropped connection does), and a note; listed with
    # its machine, and ended from here. The agent's own keepers are found by
    # the state folder there.
    setup(t)
    there = t.path("there")
    t.write("there/w/.venv/bin/python", '#!/bin/sh\nexec python3 -S "$@"\n', 0o755)
    codes = [c.replace(t.path("work"), there + "/w") for c in cells(t)]
    make_notebook(there + "/w/n.ipynb", codes + ["print('x is', x, os.getpid())"])
    env = notebook.remote_env(t, there)
    n = "ssh://box%s/w/n.ipynb" % there
    opens = "open:%s;remotewait;mdwait;kernelslooked" % n
    try:
        b = t.blit(env=env)
        b(opens + ";vim:2G;key:shift+Return;key:shift+Return;key:shift+Return;nbwait:started;frame")
        kernel = pid(t, "there/w/began")
        quits(b, "save;remotewait")
        t.check("blit quit: the kernel there goes on", alive(kernel), True)
        t.write("there/w/go", "")
        t.check("and its next cell runs", wait_file(t, "there/w/done"), True)
        b = t.blit(env=env)
        b(opens + ";nbwait;save;remotewait")
        t.check("opened again: the output of all three", outs(there + "/w/n.ipynb"), ["first", "begun meanwhile 42", "after 43", ""])
        for f in ("began", "go", "done"):
            os.remove(there + "/w/" + f)
        # The connection lost as a cell runs, and back: the same kernel, and
        # what it wrote meanwhile, once.
        b("vim:/begun<CR>;key:ctrl+Return;nbwait:started")
        t.check("run again there, by the kernel it had", pid(t, "there/w/began"), kernel)
        for a in agents(there):
            os.kill(a, signal.SIGKILL)
        t.write("there/w/go", "")
        end = "key:cmd+Down" if t.mac else "key:cmd+End"
        b("remotelost;remoteback;nbwait;" + end + ";key:shift+Return;nbwait;save;remotewait")
        t.check("the connection lost as a cell ran: its output once back, the kernel the same", [outs(there + "/w/n.ipynb")[k] for k in (1, 3)], ["begun meanwhile 45", "x is 45 %d" % kernel])
        b.close()
        b = t.blit(size="1400x700", env=dict(env, BLIT_INIT=t.write("none.lua", INIT + "blit.opt.editor.restore = false\n")))
        b("open:ssh://box%s/w/other.txt;remotewait" % there)
        rows = said(b)
        t.check("listed with its machine", bool(re.search(r"^ssh://box\S*(?:/w/n\.ipynb|\u2026) +python +idle for .*, ends in 2[34] h", rows[1])) or rows, True)
        b(row(2) + ";key:Delete;kernelslooked;frame")
        t.check("and ended from here", bool(drive.wait_for(lambda: not alive(kernel), 20 * t.slowdown)), True)
        os.remove(there + "/w/began")
        b(opens + ";vim:2G;key:ctrl+Return;nbwait;vim:/begun<CR>;key:ctrl+Return;nbwait")
        kernel = pid(t, "there/w/began")
        t.check("another there, kept", (alive(kernel), len(kernels(t))), (True, 1))
        b("key:" + ("cmd+W" if t.mac else "ctrl+F4") + ";frame")
        t.check("its tab closed: it ends", (none_left(t), alive(kernel)), (True, False))
        b.close()
    finally:
        done(t, env)
