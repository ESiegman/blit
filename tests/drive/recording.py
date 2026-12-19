"""Questions asked of a recording: gdb's own record from a stop (record
full) stepped back; "Where did this value come from?" back to the line
that last wrote a variable, then to what that line read; a logpoint run
over the whole recording, each hit's values and a hit gone to; rr's chaos
mode recording a program until it fails; and "Stop at the first NaN".
gdb's (14 or later), on x86-64 Linux; the rr cases where rr can record
(not in most virtual machines: no performance counters).
"""

import os
import platform
import re
import shutil
import subprocess
import sys

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"


def gdb_here(t):
    if sys.platform == "darwin":
        return t.skip("gdb's record and x86's floating-point traps are Linux's here")
    if platform.machine() not in ("x86_64", "AMD64"):
        return t.skip("gdb's record and the floating-point traps are tried on x86-64")
    if not shutil.which("gdb") or not shutil.which("cc"):
        return t.skip("no gdb or cc")
    return None


def setup(t, name, adapter="gdb"):
    os.makedirs(t.path("here/.blit"), exist_ok=True)
    shutil.copy(os.path.join(t.here, "recording", name + ".c"), t.path("here"))
    subprocess.run(["cc", "-g", "-O0", "-o", name, name + ".c"], cwd=t.path("here"), check=True)
    debug = '"debug": { "adapter": "%s" }' % adapter if adapter else '"debug": {}'
    t.write("here/.blit/run.json", '{ "configurations": [ { "name": "%s", "program": "%s", %s } ] }\n' % (name, name, debug))
    t.init(INIT)


def run(t, script, name):
    out = t.once("workdir:%s;%s" % (t.path("here"), script), t.path("here/%s.c" % name), size="1600x900")
    return " ;; ".join(l.replace(t.dir, "@") for l in out)


def rows(got, heading):
    """The Debug tab's rows from a heading, as debugrows printed them."""
    m = re.findall(r"(%s.*?)(?: ;; (?![ ↳←◆0-9]).*)?$" % re.escape(heading), got)
    return m[-1] if m else "(no %s)" % heading


def test_where_a_value_came_from(t):
    # Stopped at main's start, recorded from there; on to the loop's line
    # that adds twice; then where total came from: the line that last wrote
    # it, what that line read, and where those came from in their turn
    # (last from scale's call, i from the loop's start).
    if gdb_here(t):
        return
    setup(t, "origin")
    got = run(t, "break:11;key:F5;debugwait:stopped;command:Record the run from here, to step back (on or off);debugwait:answers;"
                 "break:15;key:F5;debugwait:stopped;key:F5;debugwait:stopped;"
                 "origin:total;debugwait:stopped;debugrows:Where it came from:4;"
                 "debugpick:operands:2;debugwait:stopped;debugrows:Where it came from:5;"
                 "debugpick:operands:1;debugwait:stopped;debugrows:Where it came from:5;debugdump", "origin")
    t.check("recorded from main's start", "blit: Recording from here" in got, True)
    trails = [p for p in got.split(" ;; ") if p.startswith("Where it came from ")]
    t.check("total's last write: its line, and what the line read", trails[0] if trails else got,
            "Where it came from 1 | ◆ total = 3 origin.c:15 total += last; | ↳ total | ↳ last")
    t.check("last's, in its turn: scale's call", trails[1] if len(trails) > 1 else got,
            "Where it came from 2 | ◆ total = 3 origin.c:15 total += last; | ← last = 3 origin.c:14 last = scale(i); | ↳ i")
    # (last was 3 when i was 1: i's last write then was the loop's start, i = 1.)
    t.check("i's: the loop's start", trails[2] if len(trails) > 2 else got,
            "Where it came from 3 | ◆ total = 3 origin.c:15 total += last; | ← last = 3 origin.c:14 last = scale(i); | ← i = 1 origin.c:13 for (int i = 1; i <= 4; ++i) { | ↳ i")
    t.check("where it stopped: at that write", re.sub(r";.*", "", got.split(" ;; ")[-1]), "stopped (data breakpoint)")


def test_a_logpoint_over_the_whole_recording(t):
    # A logpoint on the line that adds (its message names i and total),
    # recorded from main's start to the loop's end: run over the whole
    # recording, each of its four hits with its values; Enter on the third
    # goes to that moment.
    if gdb_here(t):
        return
    setup(t, "origin")
    got = run(t, "break:11;breakif:15;key:Return;key:Return;text:i={i} total={total};key:Return;break:17;key:F5;debugwait:stopped;"
                 "command:Record the run from here, to step back (on or off);debugwait:answers;key:F5;debugwait:stopped;"
                 "sweep:15;debugwait:stopped;debugrows:Logpoint hits:6;"
                 "debugpick:hits:3;debugwait:stopped;debugdump", "origin")
    hits = [p for p in got.split(" ;; ") if p.startswith("Logpoint hits")]
    t.check("every hit, its values", hits[0] if hits else got, "Logpoint hits 4 | origin.c:15:  i  total | 1 1  0 | 2 2  3 | 3 3  9 | 4 4  18")
    t.check("said", [p for p in got.split(" ;; ") if "over the whole recording" in p][-1:], ["blit: origin.c:15: 4 hits over the whole recording (the Debug tab's \"Logpoint hits\": Enter goes to one)"])
    last = got.split(" ;; ")[-1]
    last = re.sub(r"; output: .*", "", re.sub(r"stack: ([^ ;]+)[^;]*", r"stack: \1", last))
    last = re.sub(r"vars: (.*)", lambda m: "vars: " + " ".join(sorted(m.group(1).split())), last)
    t.check("the third hit gone to: i is 3 there", last, "stopped (hit 3 of 4); stack: main@15; vars: i=3 last=9 total=9")
    csv = t.path("cache/hits/origin.c-15.csv")
    t.check("the hits as a .csv for the table view", open(csv).read() if os.path.exists(csv) else "(none)", "hit,i,total\n1,1,0\n2,2,3\n3,3,9\n4,4,18\n")


def test_stop_at_the_first_nan(t):
    # 0.0 / 0.0 makes a NaN: with "Stop at the first NaN" on, the program
    # stops there (SIGFPE), with gdb and with the machine's own debugger.
    if gdb_here(t):
        return
    for adapter in ("gdb", None):
        if adapter is None and not shutil.which("lldb-dap"):
            continue
        setup(t, "fpe", adapter)
        got = run(t, "command:Stop at the first NaN (on or off);key:F5;debugwait:stopped;debugdump", "fpe")
        stop = got.split(" ;; ")[-1]
        if "personality set failed" in stop:  # (a container that does not let lldb turn address randomization off)
            continue
        t.check("stopped at the division (%s): its signal and line" % (adapter or "lldb-dap"), ("SIGFPE" in stop, re.search(r"stack: main@[0-9]+", stop).group(0) if "stack:" in stop else stop), (True, "stack: main@8"))
        # (debugoutwait: the program's output can come after its end does.)
        got = run(t, "key:F5;debugwait:idle;debugoutwait:ratio=;debugdump", "fpe")
        t.check("without it, it runs to its end (%s)" % (adapter or "lldb-dap"), "ratio=-nan" in got or "ratio=nan" in got, True)


def test_recorded_until_it_fails(t):
    # rr's chaos mode, until a run fails: a stand-in rr (records by making
    # the folder it is given, and runs the program) and a program that
    # fails on its third run. The runs that passed leave nothing; the
    # failing one's recording is kept, in blit's cache, and said.
    if sys.platform == "darwin":
        return t.skip("rr is Linux's")
    os.makedirs(t.path("bin"), exist_ok=True)
    t.write("bin/rr", '#!/bin/sh\n# rr record --chaos -o TRACE PROGRAM ARGS\n[ "$1 $2 $3" = "record --chaos -o" ] || exit 99\nmkdir -p "$4"; shift 4; "$@"\n', 0o755)
    t.write("here/flaky", '#!/bin/sh\nn=$(cat %s 2>/dev/null || echo 0); n=$((n+1)); echo $n > %s\necho "run $n"\n[ $n -lt 3 ]\n' % (t.path("count"), t.path("count")), 0o755)
    os.makedirs(t.path("here/.blit"), exist_ok=True)
    t.write("here/.blit/run.json", '{ "configurations": [ { "name": "flaky", "program": "flaky" } ] }\n')
    t.init(INIT + "blit.opt.test.max_runs = 10\n")
    env = {"PATH": t.path("bin") + ":" + os.environ.get("PATH", "")}
    b = t.blit(env=env)
    b("workdir:%s;debug:program=%s;command:Record the program until it fails (rr chaos mode);buildwait" % (t.path("here"), t.path("here/flaky")))
    # (It runs in a terminal tab of its own: waited for by what it leaves.)
    rr = t.path("cache/rr")
    drive.wait_for(lambda: os.path.exists(t.path("count")) and open(t.path("count")).read().strip() == "3" and os.path.isdir(rr) and len(os.listdir(rr)) == 1, 20)
    t.check("run until the third run failed", open(t.path("count")).read().strip() if os.path.exists(t.path("count")) else "(never ran)", "3")
    kept = sorted(os.listdir(rr)) if os.path.isdir(rr) else []
    t.check("the failing run's recording alone is kept", len(kept) == 1 and kept[0].startswith("flaky-"), True)
