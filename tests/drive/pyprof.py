"""What blit says of a running Python program beyond its time and memory:
each line's time in the gutter (line_profiler), its calls in the Trace tab
(VizTracer), what its threads waited for, and the objects and reference
cycles it keeps. line_profiler and VizTracer are stand-ins here; the waits
and the objects are blit's own runner's, on the Python the machine has and
on a free-threaded one where there is one.
"""

import glob
import os
import re
import shutil
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"

# A hot line (7), a lock two threads take in turn (14), a list that only
# grows (28), and objects that point at each other (20).
APP = """import sys
import threading
import time
from store import CACHE, Session
def hot(n):
    total = 0
    for i in range(n): total += i * i % 7
    return total
def crunch():
    end = time.time() + 0.7
    while time.time() < end: hot(20000)
LOCK = threading.Lock()
def guarded():
    for _ in range(8):
        with LOCK: time.sleep(0.03)
class Node:
    def __init__(self, parent=None):
        self.parent, self.children = parent, []
        if parent: parent.children.append(self)
def tree(): Node(Node())
def leak():
    for i in range(1500):
        CACHE.append(Session(i))
        tree()
        if i % 300 == 0: time.sleep(0.01)
def main():
    ts = [threading.Thread(target=crunch, name="crunch-%d" % i) for i in range(3)] + [threading.Thread(target=guarded, name="guard-%d" % i) for i in range(2)]
    for t in ts: t.start()
    leak()
    for t in ts: t.join()
    print("done", len(CACHE), *sys.argv[1:])
main()
"""
STORE = "CACHE = []\nclass Session:\n    def __init__(self, i):\n        self.id = i\n        self.data = bytearray(1000)\n"

# line_profiler as far as blit's runner uses it: each line run counts for a
# millisecond, so that the times are known.
LINE_PROFILER = """import sys, threading
class Stats:
    unit = 1e-3
class LineProfiler:
    def __init__(self): self.codes, self.hits = {}, {}
    def add_function(self, f): self.codes[f.__code__] = f.__name__
    def __call__(self, f):
        self.add_function(f)
        return f
    def _see(self, frame, event, arg):
        if event == "line":
            k = (frame.f_code, frame.f_lineno)
            self.hits[k] = self.hits.get(k, 0) + 1
        return self._see if frame.f_code in self.codes else None
    def enable_by_count(self): sys.settrace(self._see), threading.settrace(self._see)
    def disable_by_count(self): sys.settrace(None), threading.settrace(None)
    def get_stats(self):
        s = Stats()
        s.timings = {}
        for (code, line), n in sorted(self.hits.items(), key=lambda k: k[0][1]):
            s.timings.setdefault((code.co_filename, code.co_firstlineno, self.codes[code]), []).append((line, n, n))
        return s
"""

# VizTracer as far as blit uses it: `-m viztracer --quiet --ignore_frozen -o FILE PROGRAM ARGS`.
VIZTRACER = """import json, runpy, sys
a = sys.argv[1:]
out = a[a.index("-o") + 1]
sys.argv = a[a.index("-o") + 2:]
runpy.run_path(sys.argv[0], run_name="__main__")
app = sys.argv[0]
ev = [{"ph": "M", "pid": 1, "tid": 1, "name": "process_name", "args": {"name": "MainProcess"}}, {"ph": "M", "pid": 1, "tid": 1, "name": "thread_name", "args": {"name": "MainThread"}}]
for name, ts, dur in (("main (%s:3)" % app, 0, 900), ("step (%s:1)" % app, 100, 300), ("builtins.print", 500, 50)):
    ev.append({"pid": 1, "tid": 1, "ts": ts, "dur": dur, "name": name, "ph": "X", "cat": "fee"})
json.dump({"traceEvents": ev, "viztracer_metadata": {"version": "1.1.1", "overflow": False}, "asked": a[:a.index("-o")]}, open(out, "w"))
"""

SMALL = "def step(n):\n    return n + 1\ndef main():\n    x = 0\n    for i in range(9):\n        x = step(x)\n    print(x)\nmain()\n"


def setup(t):
    t.init(INIT)
    # (python3 as this test runs with it, whatever the machine calls it.)
    os.makedirs(t.path("bin"), exist_ok=True)
    t.env["PATH"] = t.path("bin") + ":" + os.environ["PATH"]
    python(t, sys.executable)
    return t.path("work")


def python(t, exe):
    """The project's Python: a .venv's, which is this one."""
    p = t.write("work/.venv/bin/python", '#!/bin/sh\nexec "%s" "$@"\n' % exe, 0o755)
    for name in ("python3",):
        shutil.copy(p, t.path("work/.venv/bin", name))


def pythons(t):
    """This Python, and a free-threaded one where the machine has one: (its name, itself, whether it is free-threaded)."""
    import sysconfig

    yield "this Python", sys.executable, bool(sysconfig.get_config_var("Py_GIL_DISABLED"))
    for name in ("python3.15t", "python3.14t", "python3.13t"):
        if shutil.which(name):
            yield name, shutil.which(name), True
            return


def record(t, kind, after, program="work/app.py", args="one two"):
    w = t.path("work")
    return t.once("workdir:%s;prof:program=%s;prof:args=%s;prof:kind=%s;frame;pywait;profrecord;profwait;frame;settle;frame;%s" % (w, t.path(program), args, kind, after), size="1600x900")


def report(t):
    """The page kept beside the project's profiles, and gone after."""
    found = glob.glob(t.state(t.path("work"), "profiles", "*.md"))
    if len(found) != 1:
        return "%d pages" % len(found)
    with open(found[0], encoding="utf-8") as f:
        text = f.read()
    os.remove(found[0])
    return text


def has(t, what, text, pattern):
    t.check(what, bool(re.search(pattern, text)) or text, True)


def test_each_lines_time_in_the_gutter(t):
    w = setup(t)
    app = t.write("work/small.py", SMALL)
    t.write("mods/line_profiler.py", LINE_PROFILER)
    t.env["PYTHONPATH"] = t.path("mods")
    got = record(t, "lines", "profdump;open:%s;frame;frame;gutterdump;profdump" % app, "work/small.py", "")
    has(t, "the profile: line_profiler's", got[-3] if len(got) > 2 else "", r"small\.py by line_profiler, 1 thread")
    rows = got[-2].split()[1:9]
    # step's one line is all of its time; in main, the loop's two lines are most of it.
    t.check("each line's time beside its number, the hot ones marked", " ".join(rows), "1(1ms*) 2(9ms!) 3(1ms*) 4(1ms) 5(10ms*) 6(9ms*) 7(1ms) 8(1ms*)")
    has(t, "and in the text, each line's share of its function and how often it ran", got[-1], r"times on lines .*2Lx9 .*5Lx10 6Lx9")
    # The labels turned off: the times with them. A line changed: its time goes, the others move along.
    got = record(t, "lines", "open:%s;frame;frame;key:Down;text:# ;frame;frame;gutterdump;command:Show or hide inline performance labels;frame;frame;gutterdump" % app, "work/small.py", "")
    has(t, "a line changed has no time any more, those after it keep theirs", got[-2], r"^gutter 1\(1ms\*\) 2~?\+? 3\(1ms\*\) 4\(1ms\) ")
    t.check("no labels, no times", "(" in got[-1], False)


def test_calls_in_the_trace_tab(t):
    w = setup(t)
    t.write("work/small.py", SMALL)
    t.write("mods/viztracer/__init__.py", "")
    t.write("mods/viztracer/__main__.py", VIZTRACER)
    t.env["PYTHONPATH"] = t.path("mods")
    got = "\n".join(record(t, "calls", "tracewait;frame;tracedump", "work/small.py", "a b"))
    has(t, "VizTracer's trace opened in the Trace tab, a function by its name alone", got, r"VizTracer 1\.1\.1(.|\n)*MainThread.*main")
    t.check("the places not in the names", "small.py:3" in got, False)
    kept = glob.glob(t.state(w, "profiles", "trace", "small.py-*.json"))
    t.check("its file kept beside the project's profiles", len(kept), 1)
    if kept:
        got = t.once("workdir:%s;open:%s;frame;command:Open a trace…;key:ctrl+U;text:%s;key:Return;tracewait;frame;key:/;text:step;key:Return;frame;key:g;key:d;frame;caretdump;tabsdump" % (w, t.path("work/store.py"), kept[0]), size="1400x900")
        has(t, "from a call to its function", " ".join(got[-2:]), r"^\*1:1 .*small\.py$")


def test_what_its_threads_wait_for(t):
    w = setup(t)
    t.write("work/app.py", APP)
    t.write("work/store.py", STORE)
    for name, exe, free in pythons(t):
        python(t, exe)
        got = record(t, "waiting", "profdump;profnote")
        text = report(t)
        dump = [l for l in got if "profiles; " in l]
        has(t, name + ": the threads' waits as a profile", dump[-1] if dump else "\n".join(got), r"app\.py \(waiting\) by blit, \d+ thread, .*guarded@app\.py")
        has(t, name + ": where the lock was waited for", text, r"## Where threads waited for another lock or thread\n(\n|- .*\n)*- [0-9.]+ m?s in `guarded` \[app\.py:15\]")
        if free:
            has(t, name + ": it has no interpreter lock to wait for", text, r"No thread waits for the interpreter lock here")
            t.check(name + ": so none is said", "## Where threads waited for the interpreter lock" in text, False)
        else:
            has(t, name + ": how long they waited for the interpreter lock", text, r"\*\*Its threads waited [0-9.]+ m?s for the interpreter lock\*\*, \d+% of the time")
            has(t, name + ": the hot line, where they waited for it", text, r"## Where threads waited for the interpreter lock\n\n(- .*\n)*- [0-9.]+ m?s in `hot` \[app\.py:7\]")
        has(t, name + ": each thread by its name", text, r"\| crunch-1 \| [0-9.]+ m?s")
        t.check(name + ": the program had its arguments and ran to its end", any("could not" in l or "failed" in l for l in got), False)


def test_threads_that_soon_end(t):
    # Each is over before the sampler has looked at it twice, and the next is
    # given its ident: every one is there all the same, with what it ran.
    setup(t)
    t.write("work/brief.py", "import threading\ndef brief():\n    for i in range(20000): pass\nfor i in range(3):\n"
            "    x = threading.Thread(target=brief, name='brief-%d' % i)\n    x.start()\n    x.join()\n")
    for name, exe, free in pythons(t):
        python(t, exe)
        record(t, "waiting", "profnote", program="work/brief.py")
        text = report(t)
        has(t, name + ": how many there were", text, r"with 4 threads\.")
        ran = re.findall(r"\| (brief-\d) \| [1-9][0-9.]* [m\u00b5]s", text)
        t.check(name + ": each by its name, and that it ran", sorted(ran), ["brief-0", "brief-1", "brief-2"])


def test_what_it_keeps(t):
    w = setup(t)
    t.write("work/app.py", APP)
    t.write("work/store.py", STORE)
    for name, exe, free in pythons(t):
        python(t, exe)
        got = record(t, "objects", "caretdump")
        text = report(t)
        has(t, name + ": the variable that holds the most", text, r"\| `(store\.)?CACHE` \| `list` \| [3-6],[0-9]{3} objects")
        has(t, name + ": the leak, where it is made and what keeps it", text, r"\*\*1,500× store\.Session\*\*, .*made at \[app\.py:23\].* [▁-█]{8}")
        has(t, name + ": kept by the list", text, r"kept by `(store\.)?CACHE\[…\]`")
        has(t, name + ": the cycle, by its names", text, r"× `Node\.(parent → Node\.children|children\[…\] → Node\.parent)")
        if not text.startswith("# "):
            t.check(name + ": what blit said", "\n".join(got), "")


HOLDS = """import functools
class Node:
    all = []
    def __init__(self): Node.all.append(self)
@functools.lru_cache(maxsize=None)
def table(n): return [n] * 50
def counter():
    kept = []
    def add(): kept.append(object.__new__(Node))
    return add
for i in range(300): Node(), table(i)
count = counter()
for i in range(400): count()
"""


def test_how_things_are_kept(t):
    # A class's list, a cache of functools', a function's own variable: each by its name.
    setup(t)
    t.write("work/holds.py", HOLDS)
    record(t, "objects", "frame", "work/holds.py", "")
    text = report(t)
    for what, way in (("a class's own list", "Node.all[…]"), ("functools' cache", "table.cache[…]"), ("a closure's variable", "count's kept[…]")):
        has(t, what, text, re.escape("kept by `%s`" % way))


def test_what_is_not_installed(t):
    w = setup(t)
    t.write("work/small.py", SMALL)
    t.write("mods/line_profiler.py", "raise ImportError('not here')\n")  # (whatever this machine's Python has)
    t.write("mods/viztracer.py", "raise ImportError('not here')\n")
    t.env["PYTHONPATH"] = t.path("mods")
    for kind, says in (("lines", r"each line's time is measured by line_profiler, which is not installed \(pip install line_profiler, in the project's Python\)"),
                       ("calls", r"a Python program's calls are traced by VizTracer, which is not installed \(pip install viztracer, in the project's Python\)")):
        has(t, kind + ": said what is missing, and how to get it", "\n".join(record(t, kind, "frame", "work/small.py", "")), says)
    # The rest works without them.
    has(t, "waits: still there", "\n".join(record(t, "waiting", "frame", "work/small.py", "")) + report(t), r"# What .*small\.py's threads waited for")


def test_a_program_that_fails(t):
    w = setup(t)
    t.write("work/bad.py", "import sys\nx = [1]\ndef f():\n    raise ValueError('no luck')\nf()\n")
    got = "\n".join(record(t, "objects", "frame", "work/bad.py", ""))
    text = report(t)
    has(t, "its report is made all the same", text if text.startswith("# ") else got, r"still held when it ended")


def test_measures_offered(t):
    w = setup(t)
    app = t.write("work/small.py", SMALL)
    got = t.once("workdir:%s;prof:program=%s;profpanel;frame;command:Show what a Python program's threads wait for (the interpreter lock);profwait;frame;settle;profdump" % (w, app), size="1600x900")
    has(t, "the command records the program", "\n".join(got) + report(t), r"small\.py's threads waited for")
