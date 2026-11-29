"""Profiles' views, on profiles written by hand (perf script's text, so that
no profiler is needed and the numbers are known): the graph turned over
(bottom-up), a function's callers and callees, two profiles compared,
the timeline. And every allocation, through blit's own sampler (which
needs no profiler either).
"""

import os
import re
import shutil
import subprocess

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"


def sample(thread, time, weight, *frames):
    """A sample in perf script's text: its frames, the innermost first."""
    return "prog %s %s: %s\n" % (thread, time, weight) + "".join("\t1 %s (/t/prog)\n" % f for f in frames) + "\n"


def setup(t):
    """A program: main calls mid (which calls leaf_a and leaf_b) and other
    (which calls leaf_a); a second thread runs worker, which calls leaf_b.
    Each sample's weight is its period: 100 in all. And later: leaf_b down
    to 10, leaf_a up to 50, fresh new at 40, worker gone."""
    t.init(INIT)
    t.write(
        "a.perf",
        sample(100, "1.000", 10, "leaf_a", "mid", "main") + sample(100, "1.100", 30, "leaf_b", "mid", "main") + sample(100, "1.200", 20, "leaf_a", "other", "main") + sample(101, "1.300", 40, "leaf_b", "worker"),
    )
    t.write(
        "b.perf",
        sample(100, "1.000", 10, "leaf_a", "mid", "main") + sample(100, "1.100", 10, "leaf_b", "mid", "main") + sample(100, "1.200", 40, "leaf_a", "other", "main") + sample(100, "1.300", 40, "fresh", "main"),
    )


def run(t, script):
    """What the profile's tab says of itself (profdump's "tab:" part)."""
    tabs = [m.group(1) for m in (re.match(r".*; tab: (.*)", l) for l in t.once(script, size="1600x900")) if m]
    return tabs[-1] if tabs else ""


def test_bottom_up(t):
    # Bottom-up: where the time was spent, each with all of its own time, and
    # what called it above; again, top-down.
    setup(t)
    a = t.path("a.perf")
    t.check("bottom-up: the functions time was spent in, at the bottom", run(t, "profopen:%s;frame;key:b;frame;profdump" % a), "zoom all, bottom-up: leaf_b=70% leaf_a=30%")
    t.check("and top-down again", run(t, "profopen:%s;frame;key:b;frame;key:b;frame;profdump" % a), "zoom all")


def test_callers_and_callees(t):
    # Callers and callees of the function chosen (the heaviest by its own time
    # to start with), each with its weight there; one of them chosen in turn.
    setup(t)
    a = t.path("a.perf")
    t.check("the heaviest function's callers and callees", run(t, "profopen:%s;frame;key:c;frame;profdump" % a), "zoom all, of leaf_b: callers worker=40% mid=30% | callees")
    t.check("a caller chosen: its own callers and callees", run(t, "profopen:%s;frame;key:c;frame;key:Down;key:Return;frame;profdump" % a), "zoom all, of mid: callers main=40% | callees leaf_b=30% leaf_a=10%")


def test_two_compared(t):
    # Two compared: the later's graph, its frames coloured by how their share
    # moved (1 grown much ... 5 shrunk much); each function's own share before
    # and after, those that moved most first, one gone among them.
    setup(t)
    got = run(t, "profopen:%s;profopen:%s;frame;command:Compare with a profile…;key:Return;frame;profdump" % (t.path("a.perf"), t.path("b.perf")))
    t.check("two profiles compared", got, "zoom all, compared with 00:00: leaf_b 70%→10% fresh 0.0%→40% leaf_a 30%→50% main 0.0%→0.0%, frames: main=1")


def test_the_timeline(t):
    # The timeline: a stretch of it chosen narrows the graph and the list to
    # what ran then (the samples at 0.2 s and 0.3 s: other's leaf_a, then
    # worker's leaf_b), bottom-up too; Esc lets it go.
    setup(t)
    a = t.path("a.perf")
    t.check("a stretch of time: what ran then", run(t, "profopen:%s;frame;proftime:0.15,0.25;frame;profdump" % a), "zoom all, stretch 0.15-0.25: 1 samples, heaviest leaf_a")
    t.check("and bottom-up", run(t, "profopen:%s;frame;proftime:0.15,0.35;key:b;frame;profdump" % a), "zoom all, stretch 0.15-0.35: 2 samples, heaviest leaf_b, bottom-up: leaf_b=67% leaf_a=33%")
    t.check("Esc: all of it again", run(t, "profopen:%s;frame;proftime:0.15,0.25;frame;key:Escape;frame;profdump" % a), "zoom all")


def test_every_allocation(t):
    # Every allocation: tests/profile/allocs.c, whose make_big allocates most of
    # the bytes and keeps half of them to the end, make_small many small blocks
    # freed again. Two profiles: what was allocated, and what was still held.
    setup(t)
    shutil.copy(os.path.join(t.here, "profile", "allocs.c"), t.dir)
    subprocess.run(["cc", "-g", "-O1", "-fno-omit-frame-pointer", "-o", "allocs", "allocs.c"], cwd=t.dir, check=True)
    allocs = t.path("allocs")
    out = [l for l in t.once("prof:program=%s;prof:kind=allocations;profrecord;profwait;frame;profdump;profpanel;profpick:profiles:2;frame;profdump" % allocs, size="1600x900") if not l.startswith("[")]
    t.check(
        "every allocation: what was allocated, and what was still held at the end",
        " ;; ".join(out),
        "2 profiles; allocs (allocations) by blit, 1 thread, over 10%: make_big@allocs.c; tab: zoom all ;; 2 profiles; allocs (held) by blit, 1 thread, over 10%: make_big@allocs.c; tab: zoom all",
    )
    # No atos (addr2line elsewhere) to name the stacks with: said in each
    # profile's heading, not left to the missing source lines.
    namer, lost = ("atos", "no source lines") if t.mac else ("addr2line", "no function names or source lines")
    bare = t.path("bare")
    subprocess.run(["sh", "-c", '. "$1/without.sh" && without "$2" atos addr2line', "sh", t.here, bare], check=True)
    out = t.once("prof:program=%s;prof:kind=allocations;profrecord;profwait;frame;profnote;profpanel;profpick:profiles:2;frame;profnote" % allocs, size="1600x900", env={"PATH": bare})
    rows = [re.sub(r"; [0-9.]* MB still held .*", "; (held)", re.sub(r"; [0-9][0-9]* allocations, .*", "; (allocations)", l)) for l in out if not l.startswith("[")]
    t.check("no %s: said in both profiles" % namer, " ;; ".join(rows), "{0} is not installed on {1}, so {2}; (allocations) ;; {0} is not installed on {1}, so {2}; (held)".format(namer, t.machine, lost))
