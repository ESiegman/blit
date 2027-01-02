"""Profiles' views, on profiles written by hand (perf script's text, so that
no profiler is needed and the numbers are known): the graph turned over
(bottom-up), a function's callers and callees, two profiles compared,
the timeline. And every allocation, through blit's own sampler (which
needs no profiler either).
"""

import json
import os
import re
import shutil
import subprocess
import time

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


def test_exported(t):
    # "Export the profile...": speedscope's JSON or collapsed stacks, by the
    # name typed; what is there written over only when told to.
    setup(t)
    a = t.path("a.perf")
    clear = "key:cmd+a" if t.mac else "key:ctrl+a"

    def once(script):
        return " | ".join(t.once(script, size="1600x900"))

    def export(name):
        return once("profopen:%s;frame;command:Export the profile\u2026;%s;text:%s;key:Return;messagewait:Exported;frame" % (a, clear, t.path(name)))

    t.check("speedscope's JSON: said", "Exported the profile to out.json (speedscope's JSON)" in export("out.json"), True)
    with open(t.path("out.json")) as f:
        got = json.load(f)
    t.check("its functions", sorted(x["name"] for x in got["shared"]["frames"]), ["leaf_a", "leaf_b", "main", "mid", "other", "worker"])
    t.check("collapsed stacks: said", "Exported the profile to out.folded (collapsed stacks)" in export("out.folded"), True)
    with open(t.path("out.folded")) as f:
        t.check("its stacks", sorted(l.rsplit(" ", 1)[0].split(";")[-1] for l in f), ["leaf_a", "leaf_a", "leaf_b", "leaf_b"])
    t.check("read back: the same shares", run(t, "profopen:%s;frame;key:b;frame;profdump" % t.path("out.folded")), "zoom all, bottom-up: leaf_b=70% leaf_a=30%")
    t.check("no profile's tab: said", "A profile's tab is what is exported" in once("command:Export the profile\u2026;frame"), True)


def test_two_compared(t):
    # Two compared: the later's graph, its frames coloured by how their share
    # moved (1 grown much ... 5 shrunk much); each function's own share before
    # and after, those that moved most first, one gone among them.
    setup(t)
    got = run(t, "profopen:%s;profopen:%s;frame;command:Compare with a profile…;key:Return;frame;profdump" % (t.path("a.perf"), t.path("b.perf")))
    t.check("two profiles compared", got, "zoom all, compared with 00:00 (100 ns → 100 ns (+0.0%)) by time: leaf_b 70 ns→10 ns fresh 0 s→40 ns leaf_a 30 ns→50 ns main 0 s→0 s, frames: main=1")
    # Faster all over (leaf_b's samples a tenth of what they were): by time,
    # everything shrank, and the whole is said first; by share (s), leaf_a's
    # share grew, as it does when the rest got faster.
    t.write("c.perf", sample(100, "1.000", 10, "leaf_a", "mid", "main") + sample(100, "1.100", 3, "leaf_b", "mid", "main") + sample(100, "1.200", 20, "leaf_a", "other", "main") + sample(101, "1.300", 4, "leaf_b", "worker"))
    script = "profopen:%s;profopen:%s;frame;command:Compare with a profile…;key:Return;frame;profdump" % (t.path("a.perf"), t.path("c.perf"))
    t.check("faster: by time, all of it shrank", run(t, script), "zoom all, compared with 00:00 (100 ns → 37 ns (−63%)) by time: leaf_b 70 ns→7 ns worker 0 s→0 s main 0 s→0 s mid 0 s→0 s, frames: main=5 worker=5")
    t.check("and by share: leaf_a's share grew", run(t, script.replace(";profdump", ";key:s;frame;profdump")), "zoom all, compared with 00:00 (100 ns → 37 ns (−63%)) by share: leaf_a 30%→81% leaf_b 70%→19% other 0.0%→0.0% main 0.0%→0.0%, frames: main=1 worker=5")


def test_two_compared_by_mouse(t):
    # The list of what changed: a click chooses one, two open its source, and
    # the wheel scrolls it.
    t.init(INIT)
    src = t.write("prog.c", "int f(void) {\n  return 1;\n}\n" * 40)
    names = ["fn%02d" % k for k in range(40)]
    folded = lambda weigh: "".join("%s (%s:%d) %d\n" % (n, src, 3 * k + 2, weigh(k)) for k, n in enumerate(names))
    a, b = t.write("a.collapsed", folded(lambda k: 100)), t.write("b.collapsed", folded(lambda k: 100 + 10 * k))
    compare = "profopen:%s;profopen:%s;frame;command:Compare with a profile…;key:Return;frame;" % (a, b)
    chosen = lambda script: (re.search(r", chosen (.*?), frames:", run(t, compare + script + "profdump")) or [None, None])[1]
    # (The changes, most first: fn39, fn38, ...; Down's second is where the clicks go.)
    t.check("Down: the next change", chosen("key:Down;frame;"), "fn38")
    # Which row of the split the list is at: that of the click that chooses fn38.
    at = next((r for r in range(4, 60) if chosen("click:@%d,8;release;frame;" % r) == "fn38"), None)
    t.check("a click on a change chooses it", at is not None, True)
    t.check("and on the one under it", chosen("click:@%d,8;release;frame;" % (at + 1)), "fn37")
    t.check("the wheel over it scrolls the changes", chosen("mouse:@%d,8;wheel:-3;frame;" % at).split(" from row ")[-1] != "0", True)
    got = t.once(compare + "click:@%d,8;release;click:@%d,8,2;release;settle;frame;docdump:0" % (at, at), size="1600x900")
    t.check("clicked twice: its source", got[-1], "> |  return 1;")


def test_a_deep_graph(t):
    # A graph deeper than its rows: the trunk every sample goes through (30
    # frames, as _start and the runtime's are) scrolled away, so what it
    # branches into and the hottest frames at the top are in view, and
    # what is not is said. A libc++ name short: its class kept for an
    # operator, no [abi:] tag.
    t.init(INIT)
    trunk = ["t%d" % k for k in range(30, 0, -1)]
    op = "std::__1::vector<int, std::__1::allocator<int>>::operator[][abi:ne200100](unsigned long)"
    t.write("deep.perf", sample(100, "1.000", 60, op, "hot", *trunk) + sample(100, "1.100", 40, "cold", *trunk))
    got = " ".join(t.once("profopen:%s;frame;frame;proflevels" % t.path("deep.perf"), size="1600x900"))
    m = re.search(r"levels (\d+)-(\d+) of (\d+)", got)
    t.check("deep: the top level in view, the trunk scrolled away", bool(m) and m.group(2) == m.group(3) == "33" and int(m.group(1)) > 1, True)
    out = [l for l in t.once("profopen:%s;frame;profdump" % t.path("deep.perf"), size="1600x900") if "over 10%" in l]
    t.check("a libc++ operator's name, short", bool(out) and "over 10%: cold vector::operator[];" in out[-1], True)


def test_the_timeline(t):
    # The timeline: a stretch of it chosen narrows the graph and the list to
    # what ran then (the samples at 0.2 s and 0.3 s: other's leaf_a, then
    # worker's leaf_b), bottom-up too; Esc lets it go.
    setup(t)
    a = t.path("a.perf")
    t.check("a stretch of time: what ran then", run(t, "profopen:%s;frame;proftime:0.15,0.25;frame;profdump" % a), "zoom all, stretch 0.15-0.25: 1 samples, heaviest leaf_a")
    t.check("and bottom-up", run(t, "profopen:%s;frame;proftime:0.15,0.35;key:b;frame;profdump" % a), "zoom all, stretch 0.15-0.35: 2 samples, heaviest leaf_b, bottom-up: leaf_b=67% leaf_a=33%")
    t.check("Esc: all of it again", run(t, "profopen:%s;frame;proftime:0.15,0.25;frame;key:Escape;frame;profdump" % a), "zoom all")


def test_a_stretch_from_the_keyboard(t):
    # v chooses all of the time, Left and Right move its start (Shift: ten
    # columns), o makes it the end they move; v again, or Esc, lets it go.
    setup(t)
    a = t.path("a.perf")

    def after(keys):
        got = run(t, "profopen:%s;frame;%s;frame;profdump" % (a, ";frame;".join("key:" + k for k in keys)))
        m = re.search(r"stretch ([0-9.]+)-([0-9.]+): (\d+) samples", got)
        return (float(m.group(1)), float(m.group(2)), int(m.group(3))) if m else got

    t.check("v: all of it", after(["v"]), (0.0, 0.3, 4))
    start = after(["v"] + ["shift+Right"] * 2)
    t.check("Right: its start later, what ran before it left out", 0 < start[0] < 0.1 and start[1:] == (0.3, 3), True)
    one = after(["v"] + ["shift+Right"] * 2 + ["Left"])
    t.check("Left: a column back", start[0] - 0.01 <= one[0] <= start[0], True)
    end = after(["v", "o", "shift+Left"])
    t.check("o, then Left: its end earlier", end[0] == 0 and 0.2 < end[1] < 0.3 and end[2] == 3, True)
    t.check("the start never goes before the first sample", after(["v", "Left"]), (0.0, 0.3, 4))
    t.check("nor past the end: its last sample is left", after(["v"] + ["shift+Right"] * 40), (0.3, 0.3, 1))
    t.check("v again: let go of", after(["v", "Right", "v"]), "zoom all")
    t.check("Esc too", after(["v", "Right", "Escape"]), "zoom all")
    t.write("still.folded", "main;f 3\nmain;g 4\n")
    t.check("no timeline: said", "This profile has no timeline to choose a stretch of" in " ".join(t.once("profopen:%s;frame;key:v;frame;toastdump" % t.path("still.folded"), size="1600x900")), True)


def test_functions_by_name(t):
    # /: the list's functions with what is typed in their names; Esc, or one
    # the filter leaves out chosen, gives all of them back.
    setup(t)
    a = t.path("a.perf")
    find = "profopen:%s;frame;key:/;text:%%s;key:Return;frame;" % a
    t.check("those with it", run(t, find % "LEAF" + "profdump"), 'zoom all, with "LEAF" (2 of 6): leaf_b leaf_a')
    t.check("Down, and what it calls", run(t, find % "leaf" + "key:Down;key:c;frame;profdump"), 'zoom all, with "leaf" (2 of 6): leaf_b leaf_a, of leaf_a: callers other=20% mid=10% | callees')
    t.check("a caller chosen that it leaves out: all of them", run(t, find % "leaf" + "key:c;frame;key:Return;frame;profdump"), "zoom all, of worker: callers | callees leaf_b=40%")
    t.check("Esc: all of them", run(t, find % "leaf" + "key:Escape;frame;profdump"), "zoom all")
    t.check("none has it: the list as it was, and said", 'No function has "nope" in its name' in " ".join(t.once(find % "nope" + "finddump;profdump", size="1600x900")), True)
    t.check("kept in a stretch of the time", run(t, find % "leaf" + "proftime:0.15,0.25;frame;profdump"), 'zoom all, stretch 0.15-0.25: 1 samples, heaviest leaf_a, with "leaf" (2 of 6): leaf_a leaf_b')
    compare = "profopen:%s;profopen:%s;frame;command:Compare with a profile…;key:Return;frame;" % (a, t.path("b.perf"))
    t.check("of two compared", run(t, compare + "key:/;text:leaf;key:Return;frame;profdump"), "zoom all, compared with 00:00 (100 ns → 100 ns (+0.0%)) by time: leaf_b 70 ns→10 ns leaf_a 30 ns→50 ns, frames: main=1")


def test_every_path_merged(t):
    # f: the chosen function with the paths to it merged, whoever called it;
    # turned over, in a stretch, and let go of.
    setup(t)
    a = t.path("a.perf")
    leaf_a = "profopen:%s;frame;key:Down;frame;" % a
    t.write("m.perf", sample(100, "1.000", 10, "x", "solve", "a", "main") + sample(100, "1.100", 30, "y", "solve", "b", "main") + sample(100, "1.200", 20, "x", "solve", "b", "main") + sample(100, "1.300", 40, "z", "main"))
    m = "profopen:%s;frame;key:/;text:solve;key:Return;key:f;frame;" % t.path("m.perf")
    t.check("a function two others call", run(t, m + "key:Escape;frame;profdump"), "zoom all, every path to solve=60%: x=30% y=30%")
    t.check("bottom-up: where its time went", run(t, m + "key:Escape;key:b;frame;profdump"), "zoom all, bottom-up: x=30% y=30%, every path to solve")
    t.check("in a stretch of the time", run(t, m + "key:Escape;proftime:0.05,0.15;frame;profdump"), "zoom all, stretch 0.05-0.15: 1 samples, heaviest y, every path to solve=100%: y=100%")
    t.check("f again: the whole graph", run(t, leaf_a + "key:f;frame;key:f;frame;profdump"), "zoom all")
    t.check("Esc: the whole graph", run(t, leaf_a + "key:f;frame;key:Escape;frame;profdump"), "zoom all")


def test_an_input_file(t):
    # The Profile tab's input file: what the program reads as its stdin,
    # recorded (blit's own sampler here), counted, and measured five times.
    setup(t)
    t.write("in put.txt", "one\ntwo\n")
    t.write("reads.c", '#include <stdio.h>\n#include <stdlib.h>\nint main(void) {\n  char *p = malloc(1 << 20); int n = 0;\n  while (fgets(p, 100, stdin)) ++n;\n  FILE *f = fopen("%s", "a"); fprintf(f, "%%d\\n", n); fclose(f);\n  free(p);\n}\n' % t.path("lines"))
    subprocess.run(["cc", "-g", "-o", t.path("reads"), t.path("reads.c")], check=True)
    given = "prof:program=%s;prof:input=%s;" % (t.path("reads"), t.path("in put.txt"))

    def lines():
        with open(t.path("lines")) as f:
            got = f.read().split()
        os.remove(t.path("lines"))
        return got

    t.once(given + "prof:kind=allocations;profrecord;profwait", env={"BLIT_ALLOC_RATE": "1"})
    t.check("recorded: it read the file", lines(), ["2"])
    out = " ".join(t.once("prof:program=%s;prof:input=%s;prof:kind=allocations;profrecord;profwait;toastdump;profdump" % (t.path("reads"), t.path("gone")), size="1600x900"))
    t.check("one that is not there: said, and nothing run", "Cannot read the input file" in out and not os.path.exists(t.path("lines")), True)
    if t.mac:
        return
    t.write("fakebin/perf", '#!/bin/sh\nn=1\nwhile [ $# -gt 0 ] && [ "$1" != -- ]; do [ "$1" = -r ] && n=$2; shift; done\nshift\nwhile [ $n -gt 0 ]; do "$@"; n=$((n-1)); done\n', 0o755)
    t.write("rapl/energy-pkg", "event=0x02\n")
    env = {"PATH": t.path("fakebin") + os.pathsep + os.environ["PATH"], "BLIT_RAPL_EVENTS": t.path("rapl")}
    t.once(given + "command:Count the Profile tab's program's events (perf stat);settle", env=env)
    t.check("its events counted: the same", lines(), ["2"])
    t.once(given + "command:Measure the Profile tab's program's energy (RAPL);settle", env=env)
    t.check("its energy, five runs: each read all of it", lines(), ["2"] * 5)
    # Both are among the recent runs, and counted again from there.
    at = "workdir:%s;frame;" % t.path("")
    runs = lambda out: [l for l in out if l.startswith("runs: ")][-1][6:].split(" | ")
    show = "command:Show the recent runs;runswait;frame;"
    rows = runs(t.once(at + show + "runsdump", env=env))
    t.check("kept", ([r.split()[0] for r in rows], ["perf stat" in r for r in rows].count(True)), (["profile"] * len(rows), 1))
    out = t.once(at + show + "key:Down;" * ["perf stat" in r for r in rows].index(True) + "key:shift+R;settle;runsended;runsdump", env=env)
    t.check("counted again", (lines(), len(runs(out)), "perf stat" in runs(out)[0]), (["2"], len(rows) + 1, True))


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
    # The library it is counted with, blit's own to write: one that something
    # else left there is replaced, and a program gets it from nowhere else.
    kept = t.path("cache/alloc")
    library = [f for f in os.listdir(kept) if f.startswith("blit-alloc")]
    t.check("one library, in a folder only the user can write", [len(library), oct(os.stat(kept).st_mode & 0o777)], [1, "0o700"])
    library = os.path.join(kept, library[0])
    with open(library, "rb") as f:
        whole_one = f.read()
    with open(library, "wb") as f:
        f.write(b"x" * len(whole_one))
    out = t.once("prof:program=%s;prof:kind=allocations;profrecord;profwait;frame;profdump" % allocs, size="1600x900")
    with open(library, "rb") as f:
        t.check("other bytes there: written again, and used", [f.read() == whole_one, "over 10%: make_big@allocs.c" in out[-1]], [True, True])
    # No atos (addr2line elsewhere) to name the stacks with: said in each
    # profile's heading, not left to the missing source lines.
    namer, lost = ("atos", "no source lines") if t.mac else ("addr2line", "no function names or source lines")
    bare = t.path("bare")
    subprocess.run(["sh", "-c", '. "$1/without.sh" && without "$2" atos addr2line', "sh", t.here, bare], check=True)
    out = t.once("prof:program=%s;prof:kind=allocations;profrecord;profwait;frame;profnote;profpanel;profpick:profiles:2;frame;profnote" % allocs, size="1600x900", env={"PATH": bare})
    rows = [re.sub(r"; [0-9.]* MB still held .*", "; (held)", re.sub(r"; [0-9][0-9]* allocations, .*", "; (allocations)", l)) for l in out if not l.startswith("[")]
    t.check("no %s: said in both profiles" % namer, " ;; ".join(rows), "{0} is not installed on {1}, so {2}; (allocations) ;; {0} is not installed on {1}, so {2}; (held)".format(namer, t.machine, lost))


# Profiles from other tools (profread.cpp): rocpd's GPU time, speedscope's
# JSON, collapsed stacks; read as blit's own, so every view works on them.

def utc_here(*ymdhm):
    """A time in UTC (rocpd's creation time) as this machine's clock shows it, HH:MM."""
    import calendar
    import time
    return time.strftime("%H:%M", time.localtime(calendar.timegm(tuple(ymdhm) + (0, 0, 0, 0))))


def make_rocpd(path, slower=False, kernels=True, cpu=False):
    """A rocpd database as rocprofv3 writes one (schema 3.0.4: the views a
    reader asks, with the columns a real MI300X trace had): three kernels,
    one twice, on one queue; two copies to the GPU. Later (slower): the
    matmul twice as long. With cpu, the CPU's samples as rocprof-sys
    writes them (an MI300X's rocprof-sys 1.9.0): each frame a row, the
    outermost first, its own library's frames among them and its signal
    handler's after a trampoline; a millisecond apart, four in inner (its
    line known), two in setup."""
    import sqlite3
    db = sqlite3.connect(path)
    for q in ("CREATE TABLE rocpd_metadata (id INTEGER PRIMARY KEY, tag TEXT, value TEXT)",
              "INSERT INTO rocpd_metadata VALUES (1, 'schema_version', '3.0.4'), (5, 'schema_creation_time', '2026-12-01 19:04:19')",
              "CREATE TABLE processes (command TEXT, hostname TEXT, start INTEGER)",
              "INSERT INTO processes VALUES ('./app --size 1024', 'gpubox', 1000)",
              "CREATE TABLE rocpd_info_agent (type TEXT, absolute_index INTEGER, name TEXT, product_name TEXT)",
              "INSERT INTO rocpd_info_agent VALUES ('CPU', 0, 'Xeon', 'Xeon'), ('GPU', 1, 'gfx942', 'AMD Instinct MI300X VF')",
              "CREATE TABLE kernels (name TEXT, start INTEGER, \"end\" INTEGER, agent_abs_index INTEGER, queue TEXT)",
              "CREATE TABLE memory_copies (name TEXT, start INTEGER, \"end\" INTEGER)"):
        db.execute(q)
    mm = 600_000 if slower else 300_000
    for k in (("vector_add(float*)", 1_000_000, 1_050_000), ("vector_add(float*)", 1_100_000, 1_150_000),
              ("matmul(float const*)", 1_200_000, 1_200_000 + mm), ("__amd_rocclr_copyBuffer", 2_000_000, 2_005_000)) if kernels else ():
        db.execute("INSERT INTO kernels VALUES (?, ?, ?, 1, 'Queue 0')", k)
    for c in (("MEMORY_COPY_HOST_TO_DEVICE", 100_000, 400_000), ("MEMORY_COPY_HOST_TO_DEVICE", 500_000, 800_000)) if kernels else ():
        db.execute("INSERT INTO memory_copies VALUES (?, ?, ?)", c)
    if cpu:
        db.execute("CREATE TABLE samples (category TEXT, tid INTEGER, timestamp INTEGER, event_id INTEGER, extdata TEXT, line_info TEXT)")
        libc, tool, app = "/lib/x86_64-linux-gnu/libc.so.6", "/opt/rocm/lib/librocprof-sys-dl.so.1.9.0", "/work/app"
        event = 0
        for n, leaf in enumerate(["inner"] * 4 + ["setup"] * 2):
            frames = [("__libc_start_main", libc, None), ("ompt_start_tool", tool, None), ("main", app, None)]
            frames += [("work", app, None), ("inner", app, ("app.cpp", 12))] if leaf == "inner" else [("setup", app, None)]
            frames += [("__sigaction", libc, None), ("std::_Rb_tree::_M_emplace_unique", "/opt/rocm/lib/librocprof-sys.so.1.9.0", None)]
            for name, module, line in frames:
                event += 1
                db.execute("INSERT INTO samples VALUES ('timer_sampling', 4242, ?, ?, ?, ?)",
                           (3_000_000 + n * 1_000_000, event, '{"file":"%s","name":"%s","pc":"7AEA3182A28B"}' % (module, name),
                            '{"file":"%s","line":%d}' % line if line else "{}"))
    db.commit()
    db.close()
    return path


SPEEDSCOPE = """{"$schema": "https://www.speedscope.app/file-format-schema.json", "name": "job",
 "shared": {"frames": [{"name": "main", "file": "job.py", "line": 1}, {"name": "load", "file": "job.py", "line": 5}, {"name": "parse", "file": "job.py", "line": 9}]},
 "profiles": [
  {"type": "sampled", "name": "MainThread", "unit": "milliseconds", "startValue": 0, "endValue": 40,
   "samples": [[0, 1], [0, 1, 2], [0, 2]], "weights": [10, 20, 10]},
  {"type": "evented", "name": "Worker", "unit": "milliseconds", "startValue": 0, "endValue": 60,
   "events": [{"type": "O", "frame": 0, "at": 0}, {"type": "O", "frame": 2, "at": 10}, {"type": "C", "frame": 2, "at": 40}, {"type": "C", "frame": 0, "at": 60}]}
 ]}
"""

COLLAPSED = "main;mid;leaf_a 10\nmain;mid;leaf_b 30\nmain;other;leaf_a 20\nworker;leaf_b (w.py:7) 40\n"


def whole(t, script, size="1600x900", **kw):
    """profdump's lines whole (what was read, by what, its threads, its heaviest), and tabsdump's."""
    return " ;; ".join(l for l in t.once(script, size=size, **kw) if "profiles;" in l or l.startswith("untitled |") or l.startswith("GPU") or l.startswith("profopen:"))


def proton(name, metrics="", *children):
    """A node of Proton's tree, as its hatchet files have them."""
    return '{"children":[%s],"frame":{"name":"%s","type":"function"},"metrics":{%s}}' % (",".join(children), name, metrics)


def test_a_proton_profile(t):
    """Triton's profiler: each kernel's time at its definition and where it was launched, and PC samples at the kernel's own lines, on the Python and in its GPU code."""
    t.init(INIT)
    here = os.path.join(t.here, "gpu", "triton")
    py = t.write("scale.py", open(os.path.join(here, "scale.py")).read())
    run = t.write("train.py", "from scale import scale_add\n\n\ndef step():\n    scale_add[(8,)](1, 2, 3, 4, 5, BLOCK=128)\n\n\nstep()\n")
    for name in ("json", "amdgcn", "ttgir"):
        with open(os.path.join(here, "amd", "scale_add." + name)) as f:
            t.write("cache/HASH/scale_add." + name, f.read().replace("/work/", t.dir + "/").replace('"/work"', '"%s"' % t.dir))
    env = {"TRITON_CACHE_DIR": t.path("cache")}
    kernel = lambda metrics, *lines: "[" + proton("ROOT", '"count":0,"time (ns)":0', proton(run + ":8@<module>", "", proton(run + ":5@step", "", proton("scale_add", '"count":3,"device_id":"0","device_type":"HIP","time (ns)":' + metrics, *lines)))) + ',{"HIP":{"0":{"arch":"gfx942"}}}]'
    times = t.write("times.hatchet", kernel("4200000"))
    t.check("its time: the kernel's, on its GPU", whole(t, "profopen:%s;frame;profdump;open:%s;frame;frame;profdump" % (times, py), env=env),
            "1 profiles; times.hatchet (gpu) by Proton, 1 thread, over 10%: scale_add@scale.py; tab: zoom all ;; 1 profiles; times.hatchet (gpu) by Proton, 1 thread, over 10%: scale_add@scale.py; times on lines 6Fx3")
    t.check("and at the line that launched it", whole(t, "profopen:%s;open:%s;frame;frame;profdump" % (times, run), env=env).split("; ")[-1], "times on lines 4F 5Lx3 8F")
    at = lambda line, n, stalls="": proton("%s:%d@scale_add" % (py, line), '"num_samples":%d,"num_stalled_samples":%d%s' % (n, n // 2, stalls))
    samples = t.write("samples.hatchet", kernel("4200000", at(12, 60, ',"stalled_waitcnt":25,"stalled_alu_dependency":5'), at(13, 40)))
    t.check("PC samples: the kernel's own lines", whole(t, "profopen:%s;open:%s;frame;frame;profdump" % (samples, py), env=env).split("; ")[-1], "times on lines 6F 12L 13L")
    said = t.once("workdir:%s;profopen:%s;open:%s;frame;command:Show a Triton kernel's GPU code…;settle;key:Return;irdump;settle;command:Go to the split on the right;vim:gg/v_exp_f32<CR>;key:shift+K" % (t.dir, samples, py), size="1800x1000", env=env)
    t.check("on an instruction, K: what its Python line waited for", said[-4:-1], ["blit: scale.py:12: 60 samples, most stalled on waitcnt", "waitcnt  25 (41%)", "alu_dependency  5 (8%)"])


def test_other_tools(t):
    t.init(INIT)
    db = make_rocpd(t.path("app_results.db"))
    t.check("a rocpd trace: the GPU's time, each dispatch and copy weighing its own, a lane for the queue and one for copies", whole(t, "profopen:%s;frame;profdump;key:b;frame;profdump;tabsdump" % db),
            "1 profiles; app (gpu) by rocpd 3.0.4 · AMD Instinct MI300X VF (gfx942) on gpubox, 2 thread, over 10%: Host to device matmul; tab: zoom all ;; 1 profiles; app (gpu) by rocpd 3.0.4 · AMD Instinct MI300X VF (gfx942) on gpubox, 2 thread, over 10%: Host to device matmul; tab: zoom all, bottom-up: Host to device=60% matmul=30% vector_add=10.0% __amd_rocclr_copyBuffer=0.5% ;; untitled | GPU time: app " + utc_here(2026, 12, 1, 19, 4))
    sp = t.write("job.speedscope.json", SPEEDSCOPE)
    t.check("speedscope's JSON: a thread a profile, sampled and evented", whole(t, "profopen:%s;frame;profdump;key:b;frame;profdump" % sp),
            "1 profiles; job by speedscope, 2 thread, over 10%: load@job.py main@job.py parse@job.py; tab: zoom all ;; 1 profiles; job by speedscope, 2 thread, over 10%: load@job.py main@job.py parse@job.py; tab: zoom all, bottom-up: parse=60% main=30% load=10%")
    co = t.write("stacks.collapsed", COLLAPSED)
    t.check("collapsed stacks, a line each (a frame's file and line as py-spy writes them)", whole(t, "profopen:%s;frame;profdump;key:b;frame;profdump" % co),
            "1 profiles; stacks.collapsed by collapsed stacks, 1 thread, over 10%: leaf_a leaf_b@w.py; tab: zoom all ;; 1 profiles; stacks.collapsed by collapsed stacks, 1 thread, over 10%: leaf_a leaf_b@w.py; tab: zoom all, bottom-up: leaf_b=70% leaf_a=30%")
    t.check("a file that is none of them", whole(t, "profopen:%s;frame;profdump" % t.write("notes.txt", "just some words\n")),
            "profopen: not a profile this reader knows (rocpd, speedscope, collapsed stacks, perf script, cProfile, line_profiler, Scalene, Proton, blit's own)")



# Python's profiles (profread.cpp): cProfile's and line_profiler's read by
# blit's helper with the Python where the file is, Scalene's JSON here.

WORK = """def parse(n):
    s = 0
    for i in range(n):
        s += i * i
    return s


def load(n):
    return [parse(2000) for _ in range(n)]


def main():
    load(200)
    parse(1000)


main()
"""

# What `python -m cProfile -o OUT SCRIPT` does, timed by the CPU's time and
# not the clock's: on a busy machine the profile is of what else ran.
CPROF = """import cProfile, sys, time
sys.argv = sys.argv[1:]
with open(sys.argv[1]) as f:
    code = compile(f.read(), sys.argv[1], "exec")
p = cProfile.Profile(time.process_time)
try:
    p.runctx(code, {"__file__": sys.argv[1], "__name__": "__main__", "__package__": None, "__cached__": None}, None)
finally:
    p.dump_stats(sys.argv[0])
"""

# line_profiler's LineStats as it pickles them (line_profiler 5.1.0), made
# without line_profiler: a module of the same name, so that the pickle
# names line_profiler.line_profiler.LineStats as the real one's does.
FAKE_LP = """class LineStats(object):
    def __init__(self, timings, unit):
        self.timings = timings
        self.unit = unit
"""

LPROF = """import pickle, sys
sys.path.insert(0, "fake")
from line_profiler.line_profiler import LineStats
here = sys.argv[1]
s = LineStats({(here, 1, "parse"): [(2, 10, 1000), (3, 5010, 30000000), (4, 5000, 60000000), (5, 10, 2000)],
               (here, 8, "load"): [(9, 1, 9000000)]}, 1e-9)
pickle.dump(s, open("run.lprof", "wb"))
"""

# Scalene 2.4.0's JSON (scalene run, on WORK), cut down to what is read:
# its stacks with their Python and native seconds, each line's share.
def scalene(path, stacks=True):
    import json
    line = lambda n, py, c, start: {"lineno": n, "line": "", "n_cpu_percent_python": py, "n_cpu_percent_c": c, "n_sys_percent": 0.0, "start_function_line": start}
    d = {"elapsed_time_sec": 0.5, "program": "/x/work.py", "max_footprint_mb": 12.5, "max_footprint_lineno": 9, "max_footprint_fname": "/x/work.py",
         "files": {path: {"functions": [{"line": "parse", "lineno": 1}, {"line": "load", "lineno": 8}],
                          "lines": [line(3, 20.0, 10.0, 1), line(4, 40.0, 10.0, 1), line(9, 10.0, 10.0, 8)], "percent_cpu_time": 100.0}},
         "stacks": [[["%s <module>:17;" % path, "%s main:13;" % path, "%s load:9;" % path, "%s parse:4;" % path], {"python_time": 0.2, "c_time": 0.1, "count": 30}],
                    [["%s <module>:17;" % path, "%s main:14;" % path, "%s parse:4;" % path], {"python_time": 0.15, "c_time": 0.05, "count": 20}]] if stacks else []}
    return json.dumps(d)


def test_python_profiles(t):
    py = t.tool("python3")
    t.init(INIT)
    work = t.write("work.py", WORK)
    subprocess.run([py, "-c", CPROF, "work.prof", "work.py"], cwd=t.dir, check=True, stdout=subprocess.DEVNULL)
    got = whole(t, "profopen:%s;frame;profdump;key:b;frame;profdump" % t.path("work.prof")).split(" ;; ")
    t.check("cProfile's: the call tree made from its callers, the time where it was spent", got[0], "1 profiles; work.prof by cProfile, 1 thread, over 10%: parse@work.py; tab: zoom all")
    t.check("and bottom-up, parse's own time first", re.sub(r"=[0-9.]*%.*", "", got[1]), "1 profiles; work.prof by cProfile, 1 thread, over 10%: parse@work.py; tab: zoom all, bottom-up: parse")
    # (Its heading: the seconds the calls took, not none: cProfile keeps no
    # samples' times, so they are what its roots took.)
    sum = t.once("profopen:%s;frame;frame;profnote:sum" % t.path("work.prof"))[-1]
    secs = re.search(r" · ([0-9.]+) m?s · ", sum)
    t.check("cProfile's heading: the time it ran, not 0.00 s (%s)" % sum, secs is not None and float(secs.group(1)) > 0, True)
    # A module run by cProfile (python -m cProfile -m): its top, exec, is
    # called only from a cycle it is in (runpy's), and is still the root.
    t.write("pkg/__init__.py", "")
    t.write("pkg/__main__.py", "import work\n")  # (work.py runs its main as it is imported)
    subprocess.run([py, "-m", "cProfile", "-o", "mod.prof", "-m", "pkg"], cwd=t.dir, check=True, stdout=subprocess.DEVNULL)
    got = whole(t, "profopen:%s;frame;profdump" % t.path("mod.prof"))
    # (Importing is profiled too: on a slow disk its file reads can pass 10%.)
    t.check("python -m cProfile -m: the module's time, not one empty frame", "parse@work.py" in got and "builtins.exec" not in got and got.startswith("1 profiles; mod.prof by cProfile"), True)
    t.write("fake/line_profiler/__init__.py", "")
    t.write("fake/line_profiler/line_profiler.py", FAKE_LP)
    subprocess.run([py, "-c", LPROF, work], cwd=t.dir, check=True)
    got = whole(t, "profopen:%s;frame;profdump;open:%s;frame;frame;profdump;profnote" % (t.path("run.lprof"), work))
    t.check("line_profiler's: each line's time and how often it ran, as labels on its lines (a function's on its first line)", got,
            "1 profiles; run.lprof by line_profiler, 1 thread, over 10%: parse@work.py; tab: zoom all ;; "
            "1 profiles; run.lprof by line_profiler, 1 thread, over 10%: parse@work.py; times on lines 1F 3Lx5010 4Lx5000 8F 9Lx1")
    sum = t.once("profopen:%s;frame;frame;profnote:sum" % t.path("run.lprof"))[-1]
    secs = re.search(r" · ([0-9.]+) m?s · ", sum)
    t.check("line_profiler's heading: its time too (%s)" % sum, secs is not None and float(secs.group(1)) > 0, True)
    sc = t.write("scalene-profile.json", scalene(work))
    t.check("Scalene's JSON: its stacks, Python's time and native time together", whole(t, "profopen:%s;frame;profdump;key:b;frame;profdump" % sc),
            "1 profiles; work.py by Scalene, 1 thread, over 10%: parse@work.py; tab: zoom all ;; 1 profiles; work.py by Scalene, 1 thread, over 10%: parse@work.py; tab: zoom all, bottom-up: parse=100%")
    t.check("and its memory's peak, in the note", t.once("profopen:%s;frame;profnote" % sc)[-1], "its memory at most 12.5 MB (line 9 of work.py)")
    sc = t.write("old.json", scalene(work, stacks=False))
    t.check("an older Scalene's, without stacks: each line's share, in its function", whole(t, "profopen:%s;frame;profdump;key:b;frame;profdump" % sc),
            "1 profiles; work.py by Scalene, 1 thread, over 10%: load@work.py parse@work.py; tab: zoom all ;; 1 profiles; work.py by Scalene, 1 thread, over 10%: load@work.py parse@work.py; tab: zoom all, bottom-up: parse=80% load=20%")
    # What a pickle may ask for is a list of plain types and line_profiler's
    # own; and neither the folder's Python nor its modules read a profile.
    for asks, name in ((b"cbuiltins\nprint\n(S'ran'\ntR.", "a function"), (b"cline_profiler.elsewhere\nother\n.", "line_profiler's, but not its LineStats"), (b"ccollections.abc\nSized\n.", "a type not on the list")):
        said = whole(t, "profopen:%s;frame;profdump" % t.write("asks.lprof", b"\x80\x02" + asks))
        t.check("a pickle that asks for %s: not read" % name, "profopen: not line_profiler's" in said and "profiles;" not in said or said, True)
    for module in ("json", "pickle", "marshal", "pstats"):
        t.write("beside/%s.py" % module, "open(%r, 'w').close()\nraise SystemExit(1)\n" % t.path("imported"))
    t.write("beside/.venv/bin/python", "#!/bin/sh\n: >%s\nexit 1\n" % t.path("imported"), mode=0o755)
    shutil.copy(t.path("work.prof"), t.path("beside"))
    got = whole(t, "profopen:%s;frame;profdump" % t.path("beside/work.prof"), cwd=t.path("beside"))
    t.check("modules and a Python beside the profile: read without them", ["parse@work.py" in got, os.path.exists(t.path("imported"))], [True, False])
    t.check("not cProfile's after all: Python's words for why", whole(t, "profopen:%s;frame;profdump" % t.write("x.prof", "words\n")).split(" (")[0], "profopen: not cProfile's")

def test_rocpd_cpu_samples(t):
    t.init(INIT)
    db = make_rocpd(t.path("host_results.db"), kernels=False, cpu=True)
    t.check("rocprof-sys's CPU samples: each a stack again, rocprof-sys's own frames and its signal handler left out, a millisecond each", whole(t, "profopen:%s;frame;profdump;key:b;frame;profdump" % db),
            "1 profiles; app by rocpd 3.0.4 · AMD Instinct MI300X VF (gfx942) on gpubox, 1 thread, over 10%: inner@app.cpp setup; tab: zoom all"
            " ;; 1 profiles; app by rocpd 3.0.4 · AMD Instinct MI300X VF (gfx942) on gpubox, 1 thread, over 10%: inner@app.cpp setup; tab: zoom all, bottom-up: inner=67% setup=33%")
    both = make_rocpd(t.path("both_results.db"), cpu=True)
    t.check("with the GPU's kernels: the CPU's thread a lane beside the queue's and the copies'", whole(t, "profopen:%s;frame;profdump" % both).split(", over")[0],
            "1 profiles; app (gpu) by rocpd 3.0.4 · AMD Instinct MI300X VF (gfx942) on gpubox, 3 thread")


def test_rocpd_compared(t):
    t.init(INIT)
    a, b = make_rocpd(t.path("run1_results.db")), make_rocpd(t.path("run2_results.db"), slower=True)
    got = run(t, "profopen:%s;profopen:%s;frame;command:Compare with a profile…;key:Return;frame;profdump" % (a, b))
    t.check("two rocpd runs compared: which kernel got slower", got,
            "zoom all, compared with " + utc_here(2026, 12, 1, 19, 4) + " (1.00 ms → 1.30 ms (+30%)) by time: matmul 300 µs→600 µs Kernels 0 s→0 s vector_add 100 µs→100 µs __amd_rocclr_copyBuffer 5 µs→5 µs, frames: Kernels=1 Memory copies=3")


def test_rocpd_on_another_machine(t):
    t.init(INIT)
    T = t.path("fake")
    os.makedirs(T + "/work", exist_ok=True)
    make_rocpd(T + "/work/app_results.db")
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": T})
    got = whole(t, "remotewait;profopen:ssh://box%s/work/app_results.db;frame;profdump" % T)
    t.check("another machine's rocpd trace, asked there", got,
            "1 profiles; app (gpu) by rocpd 3.0.4 · AMD Instinct MI300X VF (gfx942) on gpubox, 2 thread, over 10%: Host to device matmul; tab: zoom all")


MASSIF = """desc: --time-unit=ms
cmd: ./memwait
time_unit: ms
#-----------
snapshot=0
#-----------
time=0
mem_heap_B=0
mem_heap_extra_B=0
mem_stacks_B=0
heap_tree=empty
#-----------
snapshot=1
#-----------
time=500
mem_heap_B=8000
mem_heap_extra_B=24
mem_stacks_B=0
heap_tree=peak
n3: 8000 (heap allocation functions) malloc/new/new[], --alloc-fns, etc.
 n1: 6000 0x10916B: big (memwait.c:5)
  n0: 6000 0x1091A2: main (memwait.c:20)
 n1: 1900 0x109150: small (memwait.c:3)
  n0: 1900 0x1091B0: main (memwait.c:21)
 n0: 100 in 2 places, all below massif's threshold (1.00%)
#-----------
snapshot=2
#-----------
time=1000
mem_heap_B=2000
mem_heap_extra_B=8
mem_stacks_B=0
heap_tree=empty
"""

CALLGRIND = """# callgrind format
version: 1
creator: callgrind-3.22.0
cmd: ./spin
positions: line
events: Ir
summary: 1000
ob=(1) /t/spin
fl=(1) /t/spin.c
fn=(1) main
20 10
cfn=(2) outer
calls=1 15
21 990
fn=(2)
16 30
cfn=(3) inner
calls=1 8
17 660
+1 300
fn=(3)
9 660
"""


def test_valgrinds(t):
    # Valgrind's files: massif's heap (what was allocated at its peak, by
    # where; the heap over time as the memory lane) and callgrind's call
    # graph (its instructions shared out down the calls).
    setup(t)
    t.write("massif.out.1", MASSIF)
    m = t.path("massif.out.1")
    got = [l for l in t.once("profopen:%s;frame;profdump" % m, size="1600x900") if "profiles" in l][-1]
    t.check("massif: the peak's allocations by where, and the memory lane", got,
            "1 profiles; massif.out.1 (heap) by massif, 1 thread, over 10%: big@memwait.c small@memwait.c; tab: zoom all, memory lane 3 points to 8024 bytes")
    t.write("callgrind.out.1", CALLGRIND)
    c = t.path("callgrind.out.1")
    got = [l for l in t.once("profopen:%s;frame;profdump;key:b;frame;profdump" % c, size="1600x900") if "profiles" in l]
    t.check("callgrind: the functions by their own instructions", got[0], "1 profiles; callgrind.out.1 by callgrind, 1 thread, over 10%: inner@spin.c outer@spin.c; tab: zoom all")
    t.check("and bottom-up", re.sub(r".*; tab: ", "", got[-1]), "zoom all, bottom-up: inner=66% outer=33% main=1.0%")


FAKE_PERF = r"""#!/bin/sh
# perf stat -j -o FILE -- PROGRAM...: three events' lines in FILE, as perf writes them.
while [ "$1" != "--" ]; do if [ "$1" = "-o" ]; then shift; o=$1; fi; shift; done
printf '%s\n' '{"counter-value" : "12.500000", "unit" : "msec", "event" : "task-clock", "event-runtime" : 12500000, "pcnt-running" : 100.00, "metric-value" : "0.950", "metric-unit" : "CPUs utilized"}' \
  '{"counter-value" : "<not supported>", "unit" : "", "event" : "cycles", "event-runtime" : 0, "pcnt-running" : 0.00, "metric-value" : "0.000", "metric-unit" : ""}' \
  '{"counter-value" : "40000.000000", "unit" : "", "event" : "instructions", "event-runtime" : 12000000, "pcnt-running" : 100.00, "metric-value" : "1.20", "metric-unit" : "insn per cycle"}' > "$o"
"""


def test_a_large_speedscope(t):
    # Two hundred thousand samples, each with its weight: read in the time it
    # takes to go through them once (going back to the start for each, this
    # takes minutes); samples past the weights count for one each.
    t.init(INIT)
    many = 200_000
    text = '{"$schema":"https://www.speedscope.app/file-format-schema.json","shared":{"frames":[{"name":"main"},{"name":"load"}]},"profiles":[{"type":"sampled","name":"t","unit":"none","startValue":0,"endValue":1,"samples":['
    p = t.write("many.speedscope.json", text + ",".join(["[0,1]"] * many) + '],"weights":[' + ",".join(["2"] * many) + "]}]}")
    begun = time.monotonic()
    got = whole(t, "profopen:%s;frame;profdump" % p, timeout=60)
    took = time.monotonic() - begun
    t.check("read", got.startswith("1 profiles; many.speedscope"), True)
    t.check("in well under a minute", took < 40 or took, True)


def test_a_short_pane(t):
    # Threads' lanes and a heap over a flame graph, in a pane of any height:
    # the graph keeps some rows, and nothing is drawn past the pane.
    setup(t)
    a = t.path("a.perf")
    drawn = []
    for high in range(200, 500, 31):  # (a row more each)
        got = t.once("profopen:%s;frame;proflevels;profdump" % a, size="900x%d" % high)
        t.check("a window %d high" % high, "zoom all" in got[-1] or got, True)
        levels = re.search(r"levels 1-(\d+) of 4", "\n".join(got))  # (0 of 0: a pane under eight rows shows none)
        drawn += [int(levels.group(1))] if levels else []
    t.check("three levels or more of the graph, once there is one", [len(drawn) >= 4, min(drawn, default=0) >= 3], [True, True])


def still_running(pids):
    """Those of these programs that run on, five seconds after being told to end."""
    for _ in range(100):
        left = []
        for pid in pids:
            try:
                os.kill(pid, 0)
                left.append(pid)
            except ProcessLookupError:
                pass
        if not left:
            break
        time.sleep(0.05)
    return left


SLOW_PERF = r"""#!/bin/sh
# perf record: a file for its samples. perf script, and perf stat: on and on.
if [ "$1" = record ]; then
    while [ $# -gt 0 ]; do [ "$1" = "-o" ] && : >"$2"; shift; done
    exit 0
fi
echo $$ >>"$STARTED"
exec sleep 600
"""


def test_stopping_what_does_not_end(t):
    # A perf script and a perf stat that go on and on: the window draws
    # meanwhile, Stop ends the count, and quitting ends what is being read.
    setup(t)
    if t.mac:
        t.skip("perf is Linux's")
    t.write("fakebin/perf", SLOW_PERF, mode=0o755)
    started = t.path("started")
    env = {"PATH": t.path("fakebin") + os.pathsep + os.environ["PATH"], "STARTED": started, "BLIT_PERF_PARANOID": t.write("level", "2\n")}

    def under_way():
        for _ in range(400):
            if os.path.exists(started) and open(started).read().endswith("\n"):
                return [int(p) for p in open(started).read().split()]
            time.sleep(0.05)
        return []

    b = t.blit(size="1400x900", env=env)
    b("profpanel;prof:program=/usr/bin/true;profrecord;frame")
    pids = under_way()
    begun = time.monotonic()
    b.close()
    t.check("quitting while the samples are read: at once", [len(pids), time.monotonic() - begun < 20], [1, True])
    t.check("and what was reading them has ended", still_running(pids), [])
    os.remove(started)
    b = t.blit(size="1400x900", env=env)
    b("profpanel;prof:program=/usr/bin/true;command:Count the Profile tab's program's events (perf stat);frame")
    pids = under_way()
    b("frame;frame")
    begun = time.monotonic()
    said = b("profstop;messagewait:Stopped counting;frame")
    t.check("counting, the panel drawn: Stop ends it", [len(pids), [l for l in said if l.startswith("messagewait")], time.monotonic() - begun < 20], [1, [], True])
    t.check("perf with it", still_running(pids), [])


# xcrun as a Mac's, for the raw traces xctrace leaves behind: a recording that
# ends, fails, waits for Stop or never ends ($HOW), its DTServiceHub writing
# one to a T/ as the user's temporary folder has it.
FAKE_XCRUN = """#!/bin/sh
[ "$1" = --find ] && exit 0
shift
[ "$1" = export ] && exec cat "$XML"
f=$TRACES/T/instruments$$x.ktrace
run=DTServiceHub; [ "$HOW" = unseen ] && run=Unseen
"$TRACES/$run" "$f" </dev/null >/dev/null 2>&1 &
hub=$!
trap '' INT
[ "$HOW" = waits ] && trap 'kill -9 $hub; exit 0' INT
while [ ! -s "$f" ]; do sleep 0.1; done
sleep 1  # (as long as the real one takes to start the program, at least)
echo "$hub $f" >> "$TRACES/made"
case $HOW in
ends|unseen) kill -9 $hub; echo "Output file saved" ;;
fails) kill -9 $hub; echo "Failed to start the recording" >&2; exit 1 ;;
*) while :; do sleep 0.1; done ;;
esac
"""


def test_the_raw_traces_xctrace_leaves(t):
    # xctrace leaves the raw trace of every recording in the user's temporary
    # folder. blit's recordings take theirs away: one that ended, one that
    # failed, one stopped, and one that had to be killed as blit quit (whose
    # DTServiceHub writes on), here and on another machine. Another
    # recording's, and one left before, stay. (Unseen: what a busy Mac makes
    # of a short one, over before the watch has seen its DTServiceHub, whose
    # name is another here.)
    setup(t)
    if not t.mac:
        t.skip("xctrace is a Mac's")
    os.makedirs(t.path("traces/T"))
    hub = t.path("traces/DTServiceHub")
    subprocess.run(["cc", "-o", hub, os.path.join(t.here, "profile", "fakehub.c")], check=True)
    shutil.copy(hub, t.path("traces/Unseen"))
    t.write("fakebin/xcrun", FAKE_XCRUN, mode=0o755)
    t.write("fakebin/getconf", '#!/bin/sh\necho "$TRACES/T/"\n', mode=0o755)
    t.write("there/.profile", 'PATH="%s:$PATH"\n' % t.path("fakebin"))  # (a Mac's login shell puts its own folders first)
    env = {"PATH": t.path("fakebin") + os.pathsep + os.environ["PATH"], "TRACES": t.path("traces"), "XML": os.path.join(t.here, "profile", "xctrace-time-profile.xml"),
           "BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there")}
    t.write("traces/T/instrumentsbefore.ktrace", "left before\n")
    other = subprocess.Popen([hub, t.path("traces/T/instrumentsother1.ktrace")])

    def left():
        """The traces there once this recording's own is gone (or 15 s on), and its DTServiceHub if it runs on."""
        with open(t.path("traces/made")) as f:
            pid, own = f.read().split(None, 1)
        os.remove(t.path("traces/made"))
        end = time.monotonic() + 15
        while time.monotonic() < end and (os.path.exists(own.strip()) or still_running([int(pid)])):
            time.sleep(0.1)
        return sorted(os.listdir(t.path("traces/T"))) + still_running([int(pid)])

    try:
        kept = ["instrumentsbefore.ktrace", "instrumentsother1.ktrace"]
        for on, program in (("", "/bin/ls"), ("on another machine, ", "ssh://box/bin/ls")):
            start = "profpanel;prof:program=%s;profrecord;" % program
            got = t.once(start + "profwait;frame;profdump", env=dict(env, HOW="ends"))
            t.check(on + "ended: its profile is read", any(l.startswith("1 profiles; ls") for l in got) or got, True)
            t.check(on + "ended: its raw trace is gone, and no other", left(), kept)
            t.once(start + "profwait;frame", env=dict(env, HOW="unseen"))
            t.check(on + "ended before its writer was seen: the same", left(), kept)
            got = t.once(start + "profwait;frame;profdump", env=dict(env, HOW="fails", XML="/dev/null"))
            t.check(on + "failed: the same", (any(l.startswith("failed: ") for l in got) or got, left()), (True, kept))
            t.once(start + "filewait:%s|T/;profstop;profwait;frame" % t.path("traces/made"), env=dict(env, HOW="waits"))
            t.check(on + "stopped: the same", left(), kept)
            t.once(start + "filewait:%s|T/" % t.path("traces/made"), env=dict(env, HOW="never ends"))
            t.check(on + "killed as blit quits: the same, and what wrote it has ended", left(), kept)
        t.check("the other recording goes on", other.poll(), None)
    finally:
        other.kill()
        other.wait()


def test_perf_stat(t):
    # perf stat on the Profile tab's program: each event's count, unit,
    # share of the run counted and perf's metric, as a table (Linux's; on
    # a Mac, said so).
    setup(t)
    cmd = "command:Count the Profile tab's program's events (perf stat)"
    if t.mac:
        got = t.once("prof:program=/usr/bin/true;%s" % cmd)
        t.check("a Mac: no perf, said so", got[-1], "blit: perf stat is Linux's: a Mac has no perf (Instruments' counters are its own)")
        return
    t.write("fakebin/perf", FAKE_PERF, mode=0o755)
    env = {"PATH": t.path("fakebin") + os.pathsep + os.environ["PATH"]}
    got = t.once("prof:program=/usr/bin/true;%s;settle;tablewait;frame;tabledump" % cmd, size="1600x900", env=env)
    with open(t.path("cache/perf-stat/true perf stat.tsv")) as f:
        tsv = " / ".join(l.replace("\t", ",") for l in f.read().splitlines())
    # (The figures first, the event's name after them: a narrow window cuts
    # the names, never the counts.)
    t.check("its counts as a table", "%s | %s" % (got[-1].split(" | cursor")[0], tsv),
            "true perf stat.tsv 3 rows 5 cols tab | Count,Metric,Event,Unit,Running % / 12.500,0.950 CPUs utilized,task-clock,msec,100 / ,not supported,cycles,,0 / 40000,1.20 insn per cycle,instructions,,100")


def trace(*spans):
    """Clang's -ftime-trace of one file: (name, detail, start µs, length µs) each."""
    events = ",".join('{"pid":1,"tid":1,"ph":"X","ts":%d,"dur":%d,"name":"%s","args":{"detail":"%s"}}' % (ts, dur, name, detail) for name, detail, ts, dur in spans)
    return '{"traceEvents":[%s,{"pid":1,"tid":2,"ph":"X","ts":0,"dur":9000,"name":"Total Source","args":{}}],"beginningOfTime":1000000000}' % events


def test_build_times(t):
    # A build's times: every file Clang traced (-ftime-trace), each on a
    # lane, its headers and instantiations as the flame graph; and ninja's
    # steps, on lanes as they ran at once.
    setup(t)
    t.write("b/CMakeFiles/a.dir/a.cpp.json", trace(("Frontend", "", 0, 9000), ("Source", "/usr/include/vector", 100, 6000), ("ParseClass", "std::vector", 200, 2000), ("Backend", "", 9000, 1000)))
    # (b.cpp's as Clang 19 and later write it: a file's parse a pair of events, its name on the first.)
    pair = '{"pid":1,"tid":1,"ph":"b","id":0,"cat":"Source","ts":600,"name":"Source","args":{"detail":"/usr/include/map"}},{"pid":1,"tid":1,"ph":"e","id":0,"cat":"Source","ts":2600,"name":"Source"},'
    t.write("b/CMakeFiles/a.dir/b.cpp.json", trace(("Frontend", "", 500, 3000)).replace("[", "[" + pair, 1))
    t.write("b/compile_commands.json", "[]\n")
    t.write("b/.ninja_log", "# ninja log v5\n0\t120\t0\tCMakeFiles/a.dir/a.cpp.o\tabc\n5\t300\t0\tCMakeFiles/a.dir/b.cpp.o\tdef\n300\t420\t0\tapp\t123\n")
    got = [l for l in t.once("buildtimes:%s;settle;frame;profdump;profpanel;frame;profpick:profiles:2;frame;profdump" % t.path("b"), size="1600x900") if "profiles" in l]
    t.check("ninja's steps: each, its kind, on lanes as they ran", re.sub(r"; tab: .*", "", got[0]), "2 profiles; b (ninja's steps) (build) by ninja, 2 thread, over 10%: CMakeFiles/a.dir/a.cpp.o CMakeFiles/a.dir/b.cpp.o app")
    t.check("the files Clang traced: what each spent its time on", re.sub(r"; tab: .*", "", got[-1]),
            "2 profiles; b (2 files compiled) (build) by time trace, 2 thread, over 10%: Frontend ParseClass: std::vector Source: /usr/include/map Source: /usr/include/vector")


TRACY = """name,src_file,src_line,ns_since_start,exec_time_ns,thread,value
frame,/t/game.cpp,10,1000,9000000,1,
update,/t/game.cpp,20,2000,6000000,1,
physics,/t/physics.cpp,5,3000,4000000,1,
render,/t/game.cpp,30,6100000,2900000,1,
load,"/t/io, async.cpp",7,500,3000000,2,
"""


def test_tracy(t):
    # Tracy's zones (tracy-csvexport -u: each zone run): nested as stacks,
    # each thread a lane, each zone at its place in the source.
    setup(t)
    t.write("game.csv", TRACY)
    got = [l for l in t.once("profopen:%s;frame;profdump" % t.path("game.csv"), size="1600x900") if "profiles" in l][-1]
    t.check("Tracy's zones: each its own time, under what holds it", got,
            "1 profiles; game.csv by Tracy, 2 thread, over 10%: load@io, async.cpp physics@physics.cpp render@game.cpp update@game.cpp; tab: zoom all")


def test_instructions_costs(t):
    # What each instruction cost: perf's symoff says where in its function
    # each sample was; the function chosen (the heaviest) disassembled from
    # its program, each instruction with its share of the function's own.
    t.init(INIT)
    cc = shutil.which("cc")
    if not cc:
        return t.skip("no C compiler")
    t.write("count.c", "int square(int x) { int s = 0; for (int i = 0; i < x; i++) s += x; return s; }\nint main(int c, char **v) { return square(c * 1000); }\n")
    prog = t.path("count")
    subprocess.run([cc, "-g", "-O1", "-o", prog, t.path("count.c")], check=True)
    t.write("c.perf",
            "count 100 1.000: 3\n\t1129 square+0x0 (%s)\n\t1160 main+0x10 (%s)\n\n" % (prog, prog) +
            "count 100 1.100: 1\n\t1129 square+0x7fff (%s)\n\t1160 main+0x10 (%s)\n\n" % (prog, prog))
    t.once("profopen:%s;frame;profinsns;settle;frame" % t.path("c.perf"), size="1600x900")
    with open(t.path("cache/instructions/square.txt")) as f:
        text = f.read().replace(t.dir, "~")
    costs = [l.split()[0] for l in text.splitlines() if "%" in l.split(":")[0]]
    t.check("the function's instructions: its first with what was on it, the rest not found", "%s | %s" % (text.splitlines()[0], " ".join(costs)),
            "square in ~/count: what each of its instructions cost (75% of its samples were on these) | 75.0%")


def coz_fixture(src):
    """A causal profile written by hand: a.c's line 10, made faster, speeds
    the program up (each 10% faster, a visit more of the progress point in
    each 100), in Coz's tab-separated lines; b.c's line 20 changes nothing,
    in its JSON lines; and an experiment on coz.h itself, left out."""
    out = ["startup\ttime=1000"]
    for s in range(0, 101, 10):
        out.append("experiment\tselected=%s/a.c:10\tspeedup=%.2f\tduration=1000000000\tselected-samples=9" % (src, s / 100))
        out.append("throughput-point\tname=done\tdelta=%d" % (100 + s))
        out.append('{"type":"experiment","selected":"%s/b.c:20","speedup":%.2f,"duration":1000000000,"selected_samples":4}' % (src, s / 100))
        out.append('{"type":"throughput-point","name":"done","delta":100}')
    out.append("experiment\tselected=/usr/include/coz.h:80\tspeedup=0.00\tduration=1000000000\tselected-samples=1")
    out.append("throughput-point\tname=done\tdelta=1")
    out += ["runtime\ttime=5000000000", "samples\tlocation=%s/a.c:10\tcount=80" % src, '{"type":"samples","location":"%s/b.c:20","count":40}' % src]
    return "\n".join(out) + "\n"


def test_a_causal_profile(t):
    # "Open a Coz profile…": a causal profile written by hand (both of Coz's
    # formats, one run's lines of each), read as Coz's viewer reads it. The
    # lines ranked by impact (the curve's largest normalized area: here
    # 31%, from 0% to +50% as the line goes from 0% to 100% faster), each
    # linked to its place, with its curve.
    t.init(INIT)
    P = t.path("proj")
    t.write("proj/src/a.c", "int a;\n")
    t.write("proj/profile.coz", coz_fixture(P + "/src"))
    out = t.once("workdir:%s;panel;frame;command:Open a Coz profile…;key:ctrl+U;text:%s;key:Return;messagewait:Causal profile;mdwait;docdump:40" % (P, P + "/profile.coz"), size="1600x900")
    said = [l for l in out if l.startswith("blit: Causal profile")]
    t.check("said", said, ["blit: Causal profile: 2 lines measured; optimize %s/src/a.c:10 first (impact 31%%)" % P])
    body = [re.sub(r"\]\([^)]*\)", "]", l.strip("| >").rstrip()) for l in out]
    t.check("what it measured", [l for l in body if l.startswith("Causal profile:")],
            ["Causal profile: how much faster the program goes if a line is made faster (Coz slows everything else down instead, so it can measure that). 2 lines measured in 22 experiments, against 1 progress point (done); the program ran 5 s."])
    t.check("the line to optimize first", [l for l in body if l.startswith("**Optimize first")], ["**Optimize first: [src/a.c:10]**, where making it faster speeds the program up most (impact 31%)."])
    t.check("the lines by impact", [l for l in body if l.startswith("[src/")], ["[src/a.c:10] | 31% | +50% | 80", "[src/b.c:20] | 0% | +0% | 40"])
    t.check("a.c's curve", [l for l in body if l.startswith("- done")][:1],
            ["- done: ▁▂▃▄▅▆▆▇▇██  0% → +0%, 10% → +9%, 20% → +17%, 30% → +23%, 40% → +29%, 50% → +33%, 60% → +38%, 70% → +41%, 80% → +44%, 90% → +47%, 100% → +50%"])
    t.check("its link: the line in the file", [re.search(r"\]\(([^)]*)\)", l).group(1) for l in out if l.strip("| >").startswith("[src/a.c:10]")][:1], [P + "/src/a.c#L10"])


COZ_TOY = r"""#include <coz.h>
#include <pthread.h>
#include <time.h>

static pthread_barrier_t go, done;
static volatile int stop;

static void *a(void *p) {
    while (pthread_barrier_wait(&go), !stop) {
        for (volatile long x = 0; x < 8000000; x++) {}
        pthread_barrier_wait(&done);
    }
    return p;
}

static void *b(void *p) {
    while (pthread_barrier_wait(&go), !stop) {
        for (volatile long y = 0; y < 4000000; y++) {}
        pthread_barrier_wait(&done);
    }
    return p;
}

static double now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

int main(void) {
    pthread_t ta, tb;
    pthread_barrier_init(&go, 0, 3);
    pthread_barrier_init(&done, 0, 3);
    pthread_create(&ta, 0, a, 0);
    pthread_create(&tb, 0, b, 0);
    for (const double end = now() + 30; now() < end;) {
        pthread_barrier_wait(&go);
        pthread_barrier_wait(&done);
        COZ_PROGRESS_NAMED("round");
    }
    stop = 1;
    pthread_barrier_wait(&go);
    pthread_join(ta, 0);
    pthread_join(tb, 0);
    return 0;
}
"""


def test_causal_profiling_with_coz(t):
    # "Profile with Coz…", with Coz itself (on CI's Linux image, which builds
    # it): two threads that live the whole run (Coz samples a thread in
    # batches: one that lives a few milliseconds is never sampled), a() twice
    # as long as b(), both waited for each round, a progress point each
    # round. Making b() faster does nothing (a() is still running); making
    # a() faster speeds each round up, so a()'s loop is the line that
    # matters. It runs for 30 s, for Coz's experiments (half a second each)
    # to measure enough. (Skipped where there is no coz.)
    if not shutil.which("coz"):
        t.skip("no coz")
    t.init(INIT)
    P = t.path("proj")
    t.write("proj/toy.c", COZ_TOY)
    subprocess.run(["cc", "-O1", "-g", "-pthread", "-o", "toy", "toy.c", "-ldl"], cwd=P, check=True)
    out = t.once("workdir:%s;panel;frame;command:Profile with Coz: which lines would speed the program up (causal profiling)…;key:ctrl+U;text:%s/toy;key:Return;buildwait;messagewait:Causal profile;mdwait;docdump:60" % (P, P),
                 size="1600x900", timeout=300)
    said = [l for l in out if l.startswith("blit: Causal profile") or l.startswith("blit: Coz")]
    t.check("read and said", [re.sub(r"[0-9]+ lines?|toy\.c:[0-9]+|[0-9]+%", "N", l) for l in said][-1:], ["blit: Causal profile: N measured; optimize %s/N first (impact N)" % P])
    body = [re.sub(r"\]\([^)]*\)", "]", l.strip("| >").rstrip()) for l in out]
    top = [l for l in body if l.startswith("**Optimize first")]
    a_loop = 1 + COZ_TOY.splitlines().index("        for (volatile long x = 0; x < 8000000; x++) {}")
    t.check("a()'s loop matters most", [re.sub(r"impact [0-9]+%", "impact N", l) for l in top], ["**Optimize first: [toy.c:%d]**, where making it faster speeds the program up most (impact N)." % a_loop])


FAKE_COZ = r"""#!/bin/sh
# coz run --legacy-format -o FILE --- PROGRAM...: the program run, and the
# profile beside this one written to FILE (none for a program that fails).
while [ "$1" != "---" ]; do [ "$1" = -o ] && { shift; o=$1; }; shift; done
shift; "$@" || exit 3
cat "$(dirname "$0")/profile.coz" >> "$o"
"""


def test_a_program_run_under_coz(t):
    # "Profile with Coz…", with a stand-in for Coz: the program run in its
    # folder, with its arguments; the profile read as it ends, each run's its
    # own; a run that wrote none said to have.
    t.init(INIT)
    P = t.path("proj")
    t.write("proj/src/a.c", "int a;\n")
    t.write("fakebin/coz", FAKE_COZ, mode=0o755)
    t.write("fakebin/profile.coz", coz_fixture(P + "/src"))
    t.write("proj/work", '#!/bin/sh\necho "$PWD $*" >> ran\n[ "$1" != bad ]\n', mode=0o755)
    env = {"PATH": t.path("fakebin") + os.pathsep + t.env["PATH"]}
    run = "workdir:%s;panel;frame;command:Profile with Coz: which lines would speed the program up (causal profiling)…;key:ctrl+U;text:%s/work %s;key:Return;buildwait;messagewait:%s;settle"
    said = lambda out: [l for l in out if l.startswith("blit: Causal profile") or l.startswith("blit: Coz")][-1:]
    want = ["blit: Causal profile: 2 lines measured; optimize %s/src/a.c:10 first (impact 31%%)" % P]
    t.check("read as it ends", said(t.once(run % (P, P, "'a b'", "Causal profile"), size="1600x900", env=env)), want)
    t.check("again: not added to the last", said(t.once(run % (P, P, "c", "Causal profile"), size="1600x900", env=env)), want)
    with open(t.path("proj/ran")) as f:
        t.check("in its folder, with its arguments", f.read().splitlines(), [P + " a b", P + " c"])
    t.check("no profile", said(t.once(run % (P, P, "bad", "Coz wrote"), size="1600x900", env=env)), ["blit: Coz wrote no profile (the run failed: see its output)"])


FAKE_PERF_ENERGY = r"""#!/bin/sh
# perf stat -a [-r N] -j -e EVENTS -o FILE -- PROGRAM...: the energy lines in
# FILE as perf writes them; the runs' (with -r) or the idle's (sleep).
r=; while [ "$1" != "--" ]; do case "$1" in -o) shift; o=$1 ;; -r) r=1 ;; -e) shift; echo "$1" >> "$(dirname "$0")/events" ;; esac; shift; done
shift; "$@" >/dev/null 2>&1
if [ -n "$r" ]; then
printf '%s\n' '{"counter-value" : "6.000000", "unit" : "Joules", "event" : "power/energy-pkg/", "variance" : 2.00, "event-runtime" : 1, "pcnt-running" : 100.00}' \
  '{"counter-value" : "1.500000", "unit" : "Joules", "event" : "power/energy-ram/", "variance" : 3.00, "event-runtime" : 1, "pcnt-running" : 100.00}' \
  '{"counter-value" : "500000000.000000", "unit" : "", "event" : "duration_time", "variance" : 1.00, "event-runtime" : 3, "pcnt-running" : 100.00}' > "$o"
else
printf '%s\n' '{"counter-value" : "1.000000", "unit" : "Joules", "event" : "power/energy-pkg/", "variance" : 0.00, "event-runtime" : 1, "pcnt-running" : 100.00}' \
  '{"counter-value" : "0.500000", "unit" : "Joules", "event" : "power/energy-ram/", "variance" : 0.00, "event-runtime" : 1, "pcnt-running" : 100.00}' > "$o"
fi
"""


def test_no_perf_for_top_down(t):
    # Where the pipeline slots go, with no perf on the PATH: said to be missing,
    # not that the CPU has no such metrics.
    setup(t)
    if t.mac:
        t.skip("the top-down breakdown is Linux's perf's")
    bare = t.path("bare")
    subprocess.run(["sh", "-c", '. "$1/without.sh" && without "$2" perf', "sh", t.here, bare], check=True)
    cmd = "prof:program=/usr/bin/true;command:Show where the Profile tab's program's pipeline slots go (top-down);settle;toastdump"
    said = lambda path: [l for l in t.once(cmd, size="1600x900", env={"PATH": path}) if "perf" in l and "Running" not in l][-1]
    t.check("no perf: said", said(bare).split("blit: ")[-1], "Top-down: perf is not installed on this machine [Install]")
    t.write("fakebin/perf", "#!/bin/sh\nexit 0\n", 0o755)
    t.check("a perf that knows no such groups", "has no top-down metrics for its CPU" in said(t.path("fakebin") + os.pathsep + bare), True)


def test_top_down_not_counted(t):
    # A perf that has the metrics and may not count them: its own words why.
    setup(t)
    if t.mac:
        t.skip("the top-down breakdown is Linux's perf's")
    t.write("fakebin/perf", '#!/bin/sh\nif [ "$1" = list ]; then echo "  TopdownL1"; exit; fi\necho >&2\necho "Error: No permission to enable the event." >&2\necho "Consider the setting" >&2\nexit 255\n', 0o755)
    got = t.once("prof:program=/usr/bin/true;command:Show where the Profile tab's program's pipeline slots go (top-down);settle", size="1600x900", env={"PATH": t.path("fakebin") + os.pathsep + os.environ["PATH"]})
    t.check("why, as perf said it", [l for l in got if "none of its metrics" in l][-1:], ["blit: Top-down: perf on this machine counted none of its metrics: Error: No permission to enable the event."])


def test_one_measurement_at_a_time(t):
    # Asked for a second while one is under way: said, and not begun (its
    # numbers would be of both, and Stop would end the later one only).
    setup(t)
    if t.mac:
        t.skip("perf stat is Linux's")
    t.write("fakebin/perf", '#!/bin/sh\necho x >> %s\nwhile [ ! -e %s ]; do sleep 0.05; done\n' % (t.path("ran"), t.path("go")), 0o755)
    cmd = "command:Count the Profile tab's program's events (perf stat);"
    got = t.once("prof:program=/usr/bin/true;%swait:300;%swait:300;lua:os.execute('touch %s');settle;%ssettle" % (cmd, cmd, t.path("go"), cmd), size="1600x900", env={"PATH": t.path("fakebin") + os.pathsep + os.environ["PATH"]})
    with open(t.path("ran")) as f:
        t.check("one said no to, one after it", (len([l for l in got if "Something is being measured already" in l]), len(f.read().split())), (1, 2))


RECORDS = r"""#!/bin/sh
# perf as it records (the program run) and reads (the text beside it).
case "$1" in
script) cat "$(dirname "$0")/said" ;;
record) while [ "$1" != -- ]; do shift; done; shift; "$@" ;;
esac
"""


def test_kept_where_it_was_started(t):
    # A recording under way as another folder is opened: kept with the
    # project it is of. (And the twenty latest listed, each with its file.)
    setup(t)
    if t.mac:
        t.skip("the stand-in is for perf")
    t.write("fakebin/perf", RECORDS, 0o755)
    t.write("fakebin/said", sample(100, "1.000", 10, "leaf_a", "main"))
    prog = t.write("one/prog", "#!/bin/sh\nwhile [ ! -e %s ]; do sleep 0.05; done\n" % t.path("go"), 0o755)
    for d in ("one", "two"):
        os.makedirs(t.path(d + "/.blit/profiles"))
    t.once("workdir:%s;frame;prof:program=%s;profrecord;wait:300;workdir:%s;frame;lua:os.execute('touch %s');profwait;settle;wait:500" % (t.path("one"), prog, t.path("two"), t.path("go")),
           size="1600x900", env={"PATH": t.path("fakebin") + os.pathsep + os.environ["PATH"]})
    kept = [len([f for f in os.listdir(t.path(d + "/.blit/profiles")) if f.endswith(".blitprofile")]) for d in ("one", "two")]
    t.check("in the folder it was recorded for", kept, [1, 0])


def test_times_stay_on_their_lines(t):
    # The labels go with their lines as the file is edited, and stay with
    # them as the text is made bigger.
    t.init(INIT)
    src = t.write("proj/a.c", "int a;\nint f(void) {\n    return 1;\n}\nint main(void) {\n    return f();\n}\n")
    t.write("a.perf", "".join("prog 1 %d.000: 10\n\t1 f (/t/prog)\n  %s:3\n\t1 main (/t/prog)\n  %s:6\n\n" % (i, src, src) for i in range(3)))
    got = t.once("profopen:%s;frame;open:%s;frame;profdump;key:Return;frame;profdump;command:Make the text bigger;frame;profdump" % (t.path("a.perf"), src), size="1600x900")
    lines = [l.split("times on lines ")[-1] for l in got if "times on lines" in l]
    moved = re.sub(r"\d+", lambda m: str(int(m.group()) + 1), lines[0]) if lines else ""
    t.check("as opened, a line put in above, the text bigger", lines, [lines[0], moved, moved] if lines else "labels")


def test_arguments_as_a_shell_has_them(t):
    # The Profile tab's arguments are the same words whatever runs the
    # program: Record, and what counts its events.
    setup(t)
    if t.mac:
        t.skip("perf stat is Linux's")
    t.write("fakebin/perf", '#!/bin/sh\nfor a; do printf "[%%s]" "$a"; done > %s\n' % t.path("asked"), 0o755)
    t.write("prog.py", "import json, sys\njson.dump(sys.argv[1:], open(%r, 'w'))\n" % t.path("had"))
    env = {"PATH": t.path("fakebin") + os.pathsep + os.environ["PATH"], "BLIT_PY_PROFILER": "cprofile"}
    args = "prof:args=a\\ b 'c  d' \"e'f\" $HOME x*;"
    t.once("workdir:%s;prof:program=%s;%sprofrecord;profwait" % (t.dir, t.path("prog.py"), args), env=env)
    with open(t.path("had")) as f:
        t.check("Record", json.load(f), ["a b", "c  d", "e'f", "$HOME", "x*"])
    t.once("prof:program=/usr/bin/true;%scommand:Count the Profile tab's program's events (perf stat);settle" % args, env=env)
    with open(t.path("asked")) as f:
        t.check("perf stat", f.read().split("[/usr/bin/true]")[-1], "[a b][c  d][e'f][$HOME][x*]")


def test_matlabs_recursion(t):
    # MATLAB's profile of a function that calls itself: its own time holds
    # what of its calls of itself is not shown apart, so all adds up.
    t.init(INIT)
    fn = lambda name, total, children, parents: {"name": name, "file": "", "type": "M-function", "total": total, "calls": 1, "children": children, "parents": parents, "lines": []}
    p = t.write("fact.json", json.dumps({"blit_matlab_profile": 1, "functions": [
        fn("main", 1.0, [[2, 0.8]], []), fn("fact", 0.8, [[2, 0.6], [3, 0.1]], [1, 2]), fn("prod", 0.1, [], [2])]}))
    t.check("each function's own time", run(t, "profopen:%s;frame;key:b;frame;profdump" % p), "zoom all, bottom-up: fact=70% main=20% prod=10%")


def test_old_recordings_dropped(t):
    # The traces, plots' numbers and RTOS recordings blit keeps in its cache:
    # those a day old are gone after the next start, a later one is not.
    setup(t)
    old, new = [], []
    for d in ("systrace", "numbers", "sysview"):
        old.append(t.write("cache/%s/old.txt" % d, "x\n"))
        new.append(t.write("cache/%s/new.txt" % d, "x\n"))
        os.utime(old[-1], (time.time() - 90000,) * 2)
    b = t.blit()
    until = time.time() + 20
    while time.time() < until and any(map(os.path.exists, old)):
        b("frame")
    t.check("a day old: dropped", [f for f in old if os.path.exists(f)], [])
    t.check("later ones: kept", [f for f in new if not os.path.exists(f)], [])


def test_energy(t):
    # The Profile tab's program's energy: run five times under perf stat -a
    # with the machine's RAPL energy events (energy-pkg and energy-ram here,
    # their .scale files left out), then perf over a sleep as long as one
    # run, for the idle; the page gives each domain's joules less the idle's,
    # and the power. (perf a stand-in: RAPL needs the machine's own counters.)
    setup(t)
    cmd = "command:Measure the Profile tab's program's energy (RAPL)"
    if t.mac:
        got = t.once("prof:program=/usr/bin/true;%s" % cmd)
        t.check("a Mac: said so", got[-1], "blit: RAPL's energy counters are read by Linux's perf: a Mac's are powermetrics', as root")
        return
    t.write("fakebin/perf", FAKE_PERF_ENERGY, mode=0o755)
    for e in ("energy-pkg", "energy-pkg.scale", "energy-pkg.unit", "energy-ram", "energy-ram.scale"):
        t.write("rapl/" + e, "event=0x02\n")
    env = {"PATH": t.path("fakebin") + os.pathsep + os.environ["PATH"], "BLIT_RAPL_EVENTS": t.path("rapl")}
    got = "\n".join(t.once("prof:program=/usr/bin/true;%s;settle;frame;docdump:20" % cmd, size="1600x900", env=env))
    with open(t.path("fakebin/events")) as f:
        events = f.read().split()
    t.check("the machine's energy events, then the same for the idle", events, ["power/energy-pkg/,power/energy-ram/,duration_time", "power/energy-pkg/,power/energy-ram/"])
    t.check("the package: 6 J a run, 1 J idle, 5 J its own, 10 W", "| energy-pkg (the CPU package) | 6 J | 2% | 1 J | 5 J | 10 W |" in got, True)
    t.check("memory", "| energy-ram (memory) | 1.5 J | 3% | 500 mJ | 1 J | 2 W |" in got, True)
    t.check("five runs of half a second", "5 runs, each 500 ms" in got, True)
    got = "\n".join(t.once("prof:program=/usr/bin/true;%s;settle;frame;docdump:20" % cmd, size="1600x900", env=env))
    t.check("again: the change since the last time", "| +0.0% |" in got, True)
    # Its joules kept at the commit: twice as many at the next, in "What changed".
    P = t.path("joules")
    git = ["git", "-c", "maintenance.auto=false", "-c", "gc.auto=0", "-c", "user.name=t", "-c", "user.email=t@example.invalid", "-C", P]
    t.write("joules/a.txt", "1\n")
    subprocess.run(git + ["init", "-q", "-b", "main"], check=True)
    subprocess.run(git + ["add", "-A"], check=True)
    subprocess.run(git + ["commit", "-q", "-m", "one"], check=True)
    measured = "workdir:%s;prof:program=/usr/bin/true;%s;settle;frame" % (P, cmd)
    t.once(measured, P + "/a.txt", env=env)
    subprocess.run(git + ["commit", "-q", "--allow-empty", "-m", "two"], check=True)
    t.write("fakebin/perf", FAKE_PERF_ENERGY.replace('"6.000000"', '"12.000000"'), mode=0o755)
    md = t.once(measured + ";command:What changed since the last commit;runswait;lsptext", P + "/a.txt", env=env)[-1]
    t.check("kept by commit: the package's joules", "| energy: true (pkg) | 6 J | 12 J | +100.0% | worse |" in md or md, True)
    t.check("the memory's, the same at both", "energy: true (ram)" in md, False)
