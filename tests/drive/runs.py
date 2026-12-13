"""Runs that remember (src/app/appprov.cpp, src/app/appvariant.cpp): code
variants in a script, wrapped and switched in place; and each run of a
task kept with its commit, the variants active, what it read and what it
wrote, so that "Where did this file come from?" names the run that wrote
a file, says whether what it read has changed since, and what differed
from the run before.
"""

import os
import re
import subprocess
import time

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"

PLOT = """total = sum(int(l) for l in open("data.csv"))
# @variant double
k = 2
# @variant triple
# k = 3
# @end
open("out.txt", "w").write(str(total * k) + "\\n")
"""


def setup(t):
    t.tool("python3")
    t.init(INIT)


def old(t, *paths):
    """Files made by the test, dated an hour ago: not what a run wrote."""
    for p in paths:
        os.utime(t.path(p), (time.time() - 3600, time.time() - 3600))


def test_variants(t):
    # Two variants of the lines chosen, one commented out; switched in place.
    setup(t)
    f = t.write("v/s.py", "x = 1\ny = x + 1\nprint(y)\n")
    out = t.once("open:%s;vim:2G;command:Wrap the lines in variants;save" % f, f)
    with open(f) as r:
        t.check("wrapped: a and b, b a commented copy", r.read(), "x = 1\n# @variant a\ny = x + 1\n# @variant b\n# y = x + 1\n# @end\nprint(y)\n")
    t.write("v/s.py", "x = 1\n# @variant fast\ny = x + 1\n# @variant slow\n# y = x + 2\n#     z = 1\n# @end\nprint(y)\n")
    out = t.once("open:%s;vim:3G;command:Switch the variant…;finddump;key:Down;key:Return;save" % f, f)
    t.check("the choices, the active one marked", [l for l in out if l.startswith("pick")][0] if any(l.startswith("pick") for l in out) else out, "pick [] 2 : >fast  (active) slow")
    with open(f) as r:
        t.check("switched: fast out, slow in (its indentation kept)", r.read(), "x = 1\n# @variant fast\n# y = x + 1\n# @variant slow\ny = x + 2\n    z = 1\n# @end\nprint(y)\n")


def test_where_a_file_came_from(t):
    # A task that reads data.csv and writes out.txt: the run that wrote it,
    # the variant it ran with, what it read the same or changed since; run
    # again with the other variant, the difference from the run before.
    setup(t)
    P = t.path("p")
    t.write("p/data.csv", "1\n2\n3\n")
    t.write("p/plot.py", PLOT)
    t.write("p/.blit/tasks.json", '{ "tasks": [ { "label": "Plot", "command": "python3 plot.py" } ] }\n')
    old(t, "p/data.csv", "p/plot.py", "p/.blit/tasks.json")
    t.once("workdir:%s;frame;buildrun:Plot;buildwait;cppwait" % P, P + "/plot.py")
    with open(P + "/out.txt") as r:
        t.check("the task ran", r.read(), "12\n")
    out = t.once("workdir:%s;frame;open:%s/out.txt;command:Where did this file come from?;lsptext" % (P, P), P + "/plot.py")
    md = out[-1] if out else ""
    t.check("the run named, and its variant", ("Written by **Plot**: `python3 plot.py`" in md, "- Variants active: double" in md, "- The file now: the same as that run wrote it" in md), (True, True, True))
    t.check("what it read: the script, and the file its text names", re.findall(r"\| `([^`]*)` \| [0-9a-f]{8} \| ([^|]*) \|", md), [("data.csv", "the same"), ("plot.py", "the same")])
    # Switched, data changed, run again.
    t.write("p/data.csv", "1\n2\n3\n4\n")
    t.write("p/plot.py", PLOT.replace("k = 2\n# @variant triple\n# k = 3", "# k = 2\n# @variant triple\nk = 3"))
    old(t, "p/data.csv", "p/plot.py")
    time.sleep(1.1)  # (a second later than the first: its files' times tell them apart)
    t.once("workdir:%s;frame;buildrun:Plot;buildwait;cppwait" % P, P + "/plot.py")
    out = t.once("workdir:%s;frame;open:%s/out.txt;command:Where did this file come from?;lsptext" % (P, P), P + "/plot.py")
    md = out[-1] if out else ""
    before = md[md.find("## Against the run before"):]
    rows = re.findall(r"\| (Variants|`data.csv`|`plot.py`|out.txt) \| ([^|]*) \| ([^|]*) \|", before)
    t.check("against the run before: the variant, the data, the script, the result", [r[0] for r in rows], ["Variants", "`data.csv`", "`plot.py`", "out.txt"])
    t.check("the variants named", rows[0][1:] if rows else (), ("double", "triple"))
    out = t.once("workdir:%s;frame;open:%s/data.csv;command:Where did this file come from?" % (P, P), P + "/plot.py")
    t.check("a file no run wrote", out[-1] if out else "", "blit: No run kept wrote data.csv (runs of tasks and scripts from blit are kept as they end)")
