"""RTL debugged line by line (appsimdebug.cpp, simdap.cpp), on the counter of
tests/simdebug: F5 in a source, a breakpoint, steps by statement and by
clock, the variables, instances and processes in the Debug tab, the waves
beside the source with their cursor at the stopped time; and what cannot be
done said. Icarus, Verilator and GHDL are the real ones where they are installed,
Vivado's simulator a stand-in (that each simulator stops as it should, step
by step, is tests/simdebug_runs.py's).
"""

import json
import os
import re
import shutil

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
LOOK = "simdebugdump;debugwait:answers;settle;frame;wavewait;wavedump;debugdump;"


def project(t, simulator, name="count", vhdl=False, **config):
    t.init(INIT)
    p = t.path(name)
    shutil.rmtree(p, ignore_errors=True)
    os.makedirs(p + "/.blit")
    files = ["counter.vhd", "counter_tb.vhd"] if vhdl else ["counter.sv", "counter_tb.sv"]
    for f in files:
        shutil.copy(os.path.join(t.here, "simdebug", f), p)
    with open(p + "/.blit/sim.json", "w") as f:
        json.dump({"configs": [{"name": "count", "simulator": simulator, "files": files, "top": "counter_tb", **config}]}, f)
    return p


def vivado(t):
    """A folder with the stand-ins for Vivado's simulator (None: no tclsh)."""
    if not shutil.which("tclsh"):
        return None
    for tool in ("xvlog", "xelab"):
        t.write("bin/" + tool, "#!/bin/sh\nexit 0\n")
        os.chmod(t.path("bin/" + tool), 0o755)
    shutil.copy(os.path.join(t.here, "simdebug", "xsim"), t.path("bin"))
    return t.path("bin")


def run(t, script, *files, **kw):
    kw.setdefault("size", "2200x1300")
    return [l.replace(t.dir, "@") for l in t.once(script, *files, **kw) if not l.startswith("[")]


def said(lines):
    return [l[6:] for l in lines if l.startswith("blit: ")]


def line_of(path, text):
    with open(path) as f:
        return next(i for i, l in enumerate(f, 1) if text in l)


def times(lines):
    """At each stop, the design's time and the waves' cursor's."""
    design = [m.group(1) for l in lines for m in [re.search(r"^simulation debugged: waves waves\.vcd at ([0-9.]+ ns)", l)] if m]
    cursor = [m.group(1) for l in lines for m in [re.search(r"cursor ([0-9.]+ ns)", l)] if m]
    return design, cursor


def stops(lines):
    return [m.groups() for l in lines for m in [re.search(r"^stopped \((\w+)\).*?stack: (.*?)@(\d+) ", l)] if m]


def tour(t, simulator, env=None):
    # (Verilator builds for its first stop: a wait is 20 s at most, so three of them.)
    p = project(t, simulator)
    en, call = line_of(p + "/counter.sv", "end else if (en)"), line_of(p + "/counter.sv", "r <= next(r)")
    out = run(t, "workdir:%s;break:%d;key:F5;debugwait:stopped;debugwait:stopped;debugwait:stopped;%skey:F9;key:F10;debugwait:stopped;%scommand:Step to the next clock edge;debugwait:stopped;%skey:F5;debugwait:idle;debugdump"
              % (p, call, LOOK, LOOK, LOOK), p + "/counter.sv", env=env, timeout=100)
    at, (design, cursor) = stops(out), times(out)
    t.check(simulator + ": three stops", [(why, int(line)) for why, _, line in at], [("breakpoint", call), ("step", at and int(at[1][2])), ("step", line_of(p + "/counter.sv", "if (!rst_n)"))])
    if len(at) < 3:
        return print("\n".join(out[-30:]))
    t.check(simulator + ": the process and its instance", bool(re.match(r"counter_tb\.(dut|lane\[\d\]\.u): always_ff @\(posedge clk or negedge rst_n\)$", at[0][1])), True)
    t.check(simulator + ": the clock's step in the same one", at[2][1], at[0][1])
    t.check(simulator + ": the cursor at each stop's time (%s, %s)" % (design, cursor), len(cursor) == 3 and cursor == design, True)
    ns = [float(d.split()[0]) for d in design]
    t.check(simulator + ": a statement takes no time, a clock ten nanoseconds", (ns[1] - ns[0], ns[2] - ns[1]), (0, 10))
    t.check(simulator + ": the ports now, the clock high", any("vars: clk=1 " in l for l in out if l.startswith("stopped")), True)
    t.check(simulator + ": the waves as they were just before, low", [l.split(" = ")[1] for l in out if re.match(r"[ >]*counter_tb\.clk = ", l)][:1], ["0"])
    return out, p, en


def test_in_two_simulators(t):
    there = [s for s, program in (("icarus", "iverilog"), ("verilator", "verilator")) if shutil.which(program)]
    for s in there:
        tour(t, s)
    bins = vivado(t)
    if bins:
        tour(t, "xsim", {"PATH": bins + ":" + os.environ["PATH"]})
    if not there and not bins:
        t.skip("no Icarus, Verilator or tclsh")


def test_vhdl(t):
    if not shutil.which("ghdl"):
        t.skip("no GHDL")
    p = project(t, "ghdl", vhdl=True)
    seen = line_of(p + "/counter.vhd", "seen := seen + 1")
    out = run(t, "workdir:%s;break:%d;key:F5;debugwait:stopped;%scommand:Step to the next clock edge;debugwait:stopped;%s" % (p, seen, LOOK, LOOK), p + "/counter.vhd", timeout=60)
    design, cursor = times(out)
    t.check("the cursor at each stop's time (%s, %s)" % (design, cursor), (cursor, design), (["15 ns", "25 ns"], ["15 ns", "25 ns"]))
    t.check("a process's variable", any("vars: seen=0" in l for l in out), True)


def test_debug_tab(t):
    # What the Debug tab shows of a design: its processes, signals, instances; a step's row of its own; a breakpoint on a line that does nothing.
    if not shutil.which("iverilog"):
        t.skip("no Icarus")
    p = project(t, "icarus")
    out = run(t, "workdir:%s;break:%d;key:F5;debugwait:stopped;debugwait:answers;settle;frame;debugrows:Working directory:9;debugrows:Threads:4;debugrows:Variables:12;debugdump"
              % (p, line_of(p + "/counter_tb.sv", "pulse(2)")), p + "/counter_tb.sv")
    text = "\n".join(out)
    for what, want in (("a row for the clock's step", "Step a clock"), ("processes", "counter_tb: initial"), ("signals", "Signals"), ("instances", "Instances")):
        t.check(what, want in text or text[-1500:], True)
    out = run(t, "workdir:%s;break:%d;break:%d;key:F5;debugwait:stopped;settle;frame;debugrows:Breakpoints:3" % (p, line_of(p + "/counter.sv", "r <= next(r)"), line_of(p + "/counter.sv", "assign q") + 1), p + "/counter.sv")
    t.check("no stop on a line that does nothing, and why", any("nothing is done on this line or after it in its module" in l for l in out) or out[-6:], True)


def test_asked(t):
    # By its command: the test and the seed asked, given to the simulation.
    if not shutil.which("iverilog"):
        t.skip("no Icarus")
    p = project(t, "icarus", plusargs=["+fast"])
    with open(p + "/counter_tb.sv") as f:
        text = f.read()
    t.write("count/counter_tb.sv", text.replace("$finish;", 'begin string s; if ($value$plusargs("UVM_TESTNAME=%s", s)) $display("test %0s", s); if ($test$plusargs("fast")) $display("fast"); end\n        $finish;'))
    out = run(t, "workdir:%s;command:Debug the simulation line by line…;text:smoke 7;key:Return;debugwait:idle;debugoutwait:finish;debugdump" % p, p + "/counter_tb.sv")
    t.check("the test and the plusargs", any("test smoke" in l and "fast" in l for l in out) or out[-8:], True)


def test_cannot(t):
    # A simulator that cannot stop at a line, one that is not there, no configuration, no simulation debugged: each said.
    p = project(t, "nvc", vhdl=True)
    out = run(t, "workdir:%s;key:F5;debugwait:idle;settle;debugdump" % p, p + "/counter.vhd")
    t.check("nvc", any("nvc has no way to stop at a line of the sources: breakpoints and steps need another simulator (GHDL for VHDL)" in l for l in out) or out, True)
    out = run(t, "workdir:%s;command:Step to the next clock edge;settle" % p, p + "/counter.vhd")
    t.check("no simulation debugged", said(out)[-1:], ["No simulation is being debugged: \"Debug the simulation line by line…\" starts one"])
    # The one you chose is the one debugged, though the file's default is another.
    with open(p + "/.blit/sim.json") as f:
        config = json.load(f)
    with open(p + "/.blit/sim.json", "w") as f:
        json.dump({"configs": [{**config["configs"][0], "name": "first", "simulator": "xcelium"}, *config["configs"]]}, f)
    nvc = "nvc has no way to stop at a line"
    out = run(t, "workdir:%s;key:F5;debugwait:idle;settle;debugdump" % p, p + "/counter.vhd")
    t.check("the file's default", any(nvc in l for l in out), False)
    out = run(t, "workdir:%s;command:Choose the simulation configuration…;frame;text:count;frame;key:Return;settle;key:F5;debugwait:idle;settle;debugdump" % p, p + "/counter.vhd")
    t.check("the chosen one", any(nvc in l for l in out) or out, True)
    os.remove(p + "/.blit/sim.json")
    out = run(t, "workdir:%s;command:Debug the simulation line by line…;settle" % p, p + "/counter.vhd")
    t.check("no configuration", said(out)[-1:], ["no .blit/sim.json: \"Edit the simulation configurations\" makes one"])
