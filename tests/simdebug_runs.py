#!/usr/bin/env python3
"""tests/simdebug's counter debugged line by line through `blit --sim-dap`,
as the Debug tab does it, in each simulator there is: Icarus (VPI), Verilator
(DPI) and GHDL, and where a simulator is not installed a stand-in: GHDL's
debugger as it was recorded, Vivado's console as 2026.2's answered (and that
one itself too, where it is on the PATH). Each: breakpoints, conditions, steps by statement and by
clock, the variables, instances and processes, and the waves with each
stop's time. And a simulator that cannot stop at a line, one that is not
installed, and a source its simulator will not compile with stops in it.

  tests/simdebug_runs.py PATH/TO/blit [NAME...]
  tests/simdebug_runs.py PATH/TO/blit --record      (GHDL's, with the real one)
"""
import concurrent.futures
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "simdebug"))
from dap import Dap  # noqa: E402

KIT = os.path.join(HERE, "simdebug")
SV, VHDL = ["counter.sv", "counter_tb.sv"], ["counter.vhd", "counter_tb.vhd"]

# Icarus, but for a counter.sv with a stop in it: refused, at the source's own line.
PICKY = r"""#!/bin/sh
for list; do case "$list" in *.f)
    for f in $(tr -d '"' < "$list"); do case "$f" in *counter.sv)
        if grep -q blit_at "$f"; then
            echo "$(sed -n 's/^`line [0-9]* "\(.*\)".*/\1/p' "$f" | head -1):1: syntax error"
            exit 1
        fi
    esac; done
esac; done
PATH=@PATH@
exec iverilog "$@"
"""


class Run:
    """A project with one simulation, debugged; what is not as it should be in `bad`."""

    def __init__(self, blit, base, name, tool, files, env=None, change=None, **config):
        self.blit, self.root, self.bad = blit, os.path.join(base, name), []
        os.makedirs(self.root + "/.blit")
        for f in files:
            shutil.copy(os.path.join(KIT, f), self.root)
        for f, (was, now) in (change or {}).items():
            with open(os.path.join(self.root, f)) as g:
                text = g.read()
            assert was in text
            with open(os.path.join(self.root, f), "w") as g:
                g.write(text.replace(was, now, 1))
        with open(self.root + "/.blit/sim.json", "w") as f:
            json.dump({"configs": [{"name": tool, "simulator": tool, "files": files, "top": "counter_tb", **config}]}, f)
        self.waves = "%s/.blit/sim/%s/debug/waves.vcd" % (self.root, tool)
        self.dap = Dap(blit, self.root, env={**os.environ, **(env or {})})
        self.dap.body("initialize")
        self.told = self.dap.ask("launch", root=self.root)

    def path(self, name):
        return os.path.join(self.root, name)

    def line(self, name, text):
        with open(self.path(name)) as f:
            return next(i for i, l in enumerate(f, 1) if text in l)

    def eq(self, what, got, want):
        if got != want:
            self.bad.append("%s: %r, wanted %r" % (what, got, want))

    def has(self, what, got, want):
        if want not in got:
            self.bad.append("%s: %r has no %r" % (what, got, want))

    def changes(self):
        """The waves' last change now, in ps (None: none there)."""
        if not os.path.exists(self.waves):
            return None
        with open(self.waves) as f:
            text = f.read()
        unit = 1000 if "1 fs" in text or "1fs" in text else 1
        return max([int(l[1:]) for l in text.splitlines() if l.startswith("#") and l[1:].isdigit()] or [0]) / unit


def verilog(r, processes=True, functions=True):
    """The SystemVerilog design's tour, the same in every simulator of it."""
    d, sv = r.dap, r.path("counter.sv")
    en, call, inner, last = r.line("counter.sv", "end else if (en)"), r.line("counter.sv", "r <= next(r)"), r.line("counter.sv", "`NEXT(a)"), r.line("counter.sv", "assign q")
    r.eq("launched", r.told["success"], True)
    b = d.breaks(sv, {"line": en, "condition": "r == 3"}, last + 1, r.line("counter.sv", "always_ff") - 1)
    r.eq("a breakpoint on a line that does nothing: none, and why", (b[1]["verified"], b[1].get("message")), (False, "nothing is done on this line or after it in its module"))
    r.eq("and one before a statement: moved to it", (b[2]["verified"], b[2]["line"] > r.line("counter.sv", "always_ff") - 1), (True, True))
    d.breaks(sv, {"line": en, "condition": "r == 3"}, {"line": call, "logMessage": "from {r}"})
    d.body("configurationDone")
    r.eq("the condition", (d.stop(), d.why), ("counter.sv:%d" % en, "breakpoint"))
    r.eq("r there", d.value("r"), "8'h03 (3)")
    r.has("the log message, each time", d.said, "from 8'h02 (2)\n")
    ps, scope = r.time, d.frames[0]["name"]
    r.has("its process", scope, "always_ff @(posedge clk or negedge rst_n)")
    r.has("and instance", " ".join(f["name"] for f in d.frames), "counter_tb: instance ")
    r.eq("ports", {k: v for k, v in d.shown("Ports").items() if k != "odd"}, {"clk": "1", "en": "1", "q": "8'h03 (3)", "rst_n": "1"})
    r.eq("signals", {k: d.shown("Signals")[k] for k in ("r",)}, {"r": "8'h03 (3)"})
    r.eq("instances", sorted(d.shown("Instances", len(d.frames) - 1)), ["dut", "lane[0]", "lane[1]"])
    r.eq("an expression", d.value("counter_tb.lane[1].u.r + 1"), "4")
    r.has("a name there is none of", d.value("nope"), "there is no nope here")
    r.eq("the waves to just before", r.changes() < ps and r.changes() >= ps - 5000, True)
    # One statement on; into the function, and out.
    d.breaks(sv)
    r.eq("step", d.go("next"), "counter.sv:%d" % call)
    r.eq("in the same process", d.frames[0]["name"], scope)
    r.has("a generate block's own", d.value("counter_tb.lane[1].lq"), "8'h03 (3)")
    if functions:
        r.eq("into the function", d.go("stepIn"), "counter.sv:%d" % inner)
        r.eq("and over the rest of the call", d.go("next"), "counter.sv:%d" % (inner + 1))
    r.eq("time stands still", r.time, ps)
    # The clock's next edge: the same process, ten nanoseconds on.
    r.eq("a clock", d.go("blitStepClock"), "counter.sv:%d" % r.line("counter.sv", "if (!rst_n)"))
    r.eq("ten nanoseconds on", r.time, ps + 10000)
    r.eq("where it was", d.frames[0]["name"], scope)
    r.eq("r one more", d.value("r"), "8'h04 (4)")
    if processes:
        r.has("the processes", [t["name"] for t in d.body("threads")["threads"]], "counter_tb: always #5")
    if not functions:  # (Vivado's: it takes a function's lines into what calls it)
        d.breaks(sv, inner)
        d.said = ""
        r.eq("to its end", d.go(), None)
        r.has("a line it cannot stop at, said", d.said, "Vivado's simulator cannot stop at counter.sv:%d" % inner)
        return
    r.eq("to its end", d.go(), None)


def vhdl(r):
    d, v = r.dap, r.path("counter.vhd")
    seen, call, inner = r.line("counter.vhd", "seen := seen + 1"), r.line("counter.vhd", "plus_one(r)"), r.line("counter.vhd", "t := a + 1")
    r.eq("launched", r.told["success"], True)
    d.breaks(v, {"line": seen, "condition": "r = 2"}, {"line": call, "logMessage": "from {seen}"})
    d.body("configurationDone")
    r.eq("the condition", (d.stop(), d.why), ("counter.vhd:%d" % seen, "breakpoint"))
    r.has("the log message", d.said, "from 2\n")
    ps, scope = r.time, d.frames[0]["name"]
    r.eq("where", [f["name"] for f in d.frames], ["counter_tb.dut: count: process (clk)", "counter_tb: instance dut"])
    r.eq("locals", d.shown("Locals"), {"seen": "2"})
    r.eq("ports", d.shown("Ports"), {"clk": "'1'", "rst": "'0'", "en": "'1'", "q": '"00000010"'})
    r.eq("instances", list(d.shown("Instances", 1)), ["dut"])
    r.eq("processes", len(d.body("threads")["threads"]), 4)
    d.breaks(v)
    r.eq("step", d.go("next"), "counter.vhd:%d" % call)
    r.eq("into the function", d.go("stepIn"), "counter.vhd:%d" % inner)
    r.eq("on its own frame", d.frames[0]["name"], "plus_one")
    r.eq("a clock", d.go("blitStepClock"), "counter.vhd:%d" % r.line("counter.vhd", "if rst = '1'"))
    r.eq("ten nanoseconds on", r.time, ps + 10000)
    r.eq("where it was", d.frames[0]["name"], scope)
    r.eq("to its end", d.go(), None)
    r.eq("the waves, of all of it", r.changes() >= 45000, True)


def endless(r):
    """A testbench that never ends: paused as it runs, given a breakpoint as it runs, and its simulator ended with the session."""
    d = r.dap
    d.body("configurationDone")
    d.body("pause", threadId=1)
    r.eq("paused as it was still built: at its first statement", (d.stop(), d.at), ("counter_tb.sv:%d" % r.line("counter_tb.sv", "#12 rst_n"), "0 ns"))
    d.body("continue", threadId=1)
    time.sleep(0.5)
    d.body("pause", threadId=1)
    where = d.stop()
    r.eq("paused somewhere", (where or "").startswith("counter"), True)
    d.body("continue", threadId=1)
    line = r.line("counter.sv", "r <= next(r)")
    d.breaks(r.path("counter.sv"), line)
    r.eq("a breakpoint set as it ran", d.stop(), "counter.sv:%d" % line)
    d.close()
    left = subprocess.run(["ps", "-A", "-o", "args="], capture_output=True, text=True).stdout
    r.eq("no simulator left", [l for l in left.splitlines() if r.root in l], [])


def cannot(r):
    r.eq("nvc: said at once", (r.told["success"], r.told.get("message")),
         (False, "nvc has no way to stop at a line of the sources: breakpoints and steps need another simulator (GHDL for VHDL)"))


def missing(r):
    if r.told["success"]:
        r.dap.body("configurationDone")
        r.dap.event("terminated")
    r.has("a simulator not here, named", r.told.get("message", "") + r.dap.said, "iverilog")


def refused(r):
    """A simulator that will not compile one source with a stop in it: the rest still stops, and that is said."""
    d = r.dap
    d.breaks(r.path("counter_tb.sv"), r.line("counter_tb.sv", "pulse(2)"))
    d.body("configurationDone")
    r.eq("the other source stops", d.stop(), "counter_tb.sv:%d" % r.line("counter_tb.sv", "pulse(2)"))
    r.has("and it is said", d.said, "no stops in counter.sv: its simulator would not compile it with blit's stops in it")


def prepared(r):
    """What the configuration has come before a run is, before the design is compiled."""
    r.dap.body("configurationDone")
    r.eq("run to its end", r.dap.stop(), None)
    r.has("said", r.dap.said, "firmware made")
    r.eq("before the compile", os.path.exists(r.path("made")), True)


def unprepared(r):
    r.dap.body("configurationDone")
    r.eq("ended", r.dap.stop(), None)
    r.has("why", r.dap.said, "no compiler")
    r.has("and said", r.dap.said, "what comes before the simulation failed")


def broken(r):
    r.dap.body("configurationDone")
    r.eq("ended", r.dap.stop(), None)
    r.has("the design's own error, at its own line", r.dap.said, "counter.sv:")
    r.has("and said", r.dap.said, "the design does not compile")


def script(path, text):
    with open(path, "w") as f:
        f.write(text)
    os.chmod(path, 0o755)


def main():
    blit, *only = sys.argv[1:]
    blit, recording = os.path.abspath(blit), only == ["--record"]
    base = tempfile.mkdtemp(prefix="simdebug")
    here = {t: shutil.which(t) for t in ("iverilog", "verilator", "ghdl", "tclsh")}
    path = os.environ["PATH"]
    bins = os.path.join(base, "bin")
    os.makedirs(bins)
    for t in ("xvlog", "xelab"):
        script(os.path.join(bins, t), "#!/bin/sh\nexit 0\n")
    shutil.copy(os.path.join(KIT, "xsim"), bins)
    kept = os.path.join(base, "kept")  # (GHDL's stand-in)
    os.makedirs(kept)
    if recording or not here["ghdl"]:
        os.symlink(os.path.join(KIT, "ghdl"), os.path.join(kept, "ghdl"))
    if here["iverilog"]:  # (an Icarus that takes no stops in counter.sv)
        script(os.path.join(bins, "iverilog"), PICKY.replace("@PATH@", path))
    runs = {}
    if recording:
        runs["ghdl"] = (vhdl, "ghdl", VHDL, dict(env={"PATH": kept + ":" + path, "GHDL_RECORDED": here["ghdl"]}))
    else:
        if here["iverilog"]:
            runs["icarus"] = (verilog, "icarus", SV, {})
            runs["endless"] = (endless, "icarus", SV, dict(change={"counter_tb.sv": ("$finish;", "")}))
            runs["refused"] = (refused, "icarus", SV, dict(env={"PATH": bins + ":" + path}))
            runs["prepared"] = (prepared, "icarus", SV, dict(prepare="echo firmware made; touch made"))
            runs["unprepared"] = (unprepared, "icarus", SV, dict(prepare="echo no compiler; exit 2"))
            runs["broken"] = (broken, "icarus", SV, dict(change={"counter.sv": ("state_t state;", "state_t state")}))
        if here["verilator"]:
            runs["verilator"] = (verilog, "verilator", SV, {})
        runs["ghdl"] = (vhdl, "ghdl", VHDL, dict(env={"PATH": kept + ":" + path}))
        if here["tclsh"]:
            runs["xsim"] = (lambda r: verilog(r, processes=False, functions=False), "xsim", SV, dict(env={"PATH": bins + ":" + path}))
        if shutil.which("xsim"):  # (Vivado's own, where it is on the PATH with a licence)
            runs["vivado"] = (lambda r: verilog(r, processes=False, functions=False), "xsim", SV, {})
        runs["nvc"] = (cannot, "nvc", VHDL, {})
        none = os.path.join(base, "none")
        os.makedirs(none)
        for t in ("sh", "mkdir", "cat", "rm"):
            os.symlink(shutil.which(t), os.path.join(none, t))
        runs["missing"] = (missing, "icarus", SV, dict(env={"PATH": none, "SHELL": "/bin/sh"}))

    def one(name):
        test, tool, files, more = runs[name]
        r = None
        try:
            r = Run(blit, base, name, tool, files, **more)
            heard = r.dap.event

            def event(*names, **how):  # (the time told before each stop, kept)
                got = heard("blitSimStopped", *names, **how)
                while got[0] == "blitSimStopped" and "blitSimStopped" not in names:
                    r.time = got[1]["ps"]
                    got = heard("blitSimStopped", *names, **how)
                return got

            r.dap.event = event
            test(r)
        except (EOFError, TimeoutError, RuntimeError, KeyError, StopIteration) as e:
            r = r or type("None", (), {"bad": [], "dap": None})
            r.bad.append("%s: %s" % (type(e).__name__, e))
        said = r.dap.said if r.dap else ""
        if r.dap:
            r.dap.close()
        return name, r.bad, said

    bad = 0
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        for name, why, said in pool.map(one, [n for n in runs if not only or recording or n in only]):
            print(("FAIL: " if why else "ok: ") + name + "".join("\n  " + w for w in why) + ("\n  it said: " + said[-1500:] if why else ""))
            bad += bool(why)
    print("not here: " + (", ".join(t for t, p in here.items() if not p) or "none"))
    shutil.rmtree(base, ignore_errors=True)
    return bool(bad)


if __name__ == "__main__":
    sys.exit(main())
