"""Simulations with checkpoints (appcheckpoint.cpp, simcheckpoint.hpp): a
run that saves them, the design changed and run again from the last one
before the waves' cursor, new state said and what changed marked; a full
run instead where the change leaves the checkpoint no good, or the simulator
says so; the restarted run checked against a full one; the same on each
save; and what is missing said. The simulator is a stand-in
(tests/fake-checkpoint.py): the real ones are tests/checkpoint_runs.py's.
"""

import json
import os
import shutil
import sys

COUNTER = "module counter(input clk, output reg [7:0] q);\n  initial q = 0;\n  always @(posedge clk) q <= q + 1;\nendmodule\n"
TB = ("module tb;\n  reg clk = 0;\n  always #5 clk = ~clk;\n  wire [7:0] q;\n  counter u(.clk(clk), .q(q));\n"
      '  initial begin\n    $dumpfile("tb.vcd");\n    $dumpvars(0, tb);\n    #100 $finish;\n  end\nendmodule\n')
CONFIG = {"active": "count", "configs": [{"name": "count", "simulator": "icarus", "top": "tb", "files": ["rtl/counter.v", "tb/tb.v"]}]}
RUN = "command:Run the simulation with checkpoints…;checkpointwait;settle;key:cmd+a;text:every 30ns;key:Return;checkpointwait;wavewait;settle;"
BACK = "command:Restart the simulation from the checkpoint before the cursor;checkpointwait;wavewait;settle;"
# (The waves in front, their cursor on the clock's fourteenth change: 70 ns.)
CURSOR = "open:@WAVES;frame;wavewait;" + "key:shift+n;" * 25 + "key:n;" * 14 + "frame;"


def project(t, config=CONFIG, tools=True):
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.hdl.simulator = \"icarus\"\n")
    p = t.path("p")
    shutil.rmtree(p, ignore_errors=True)
    shutil.rmtree(t.path("bin"), ignore_errors=True)
    t.write("p/rtl/counter.v", COUNTER)
    t.write("p/tb/tb.v", TB)
    if config:
        t.write("p/.blit/sim.json", json.dumps(config))
    os.makedirs(t.path("bin"), exist_ok=True)
    for name in ("iverilog", "iverilog-vpi", "vvp", "cc") if tools else ():
        t.write("bin/" + name, '#!/bin/sh\nexec "%s" -I "%s" %s "$@"\n' % (sys.executable, os.path.join(t.here, "fake-checkpoint.py"), name), 0o755)
    return p


def run(t, p, script, *files, config="count", bare=False):
    script = script.replace("@WAVES", p + "/.blit/checkpoints/" + config + "/waves.vcd")
    # (bare: no program at all is found, whatever this machine has beside its PATH)
    env = {"PATH": t.path("bin"), "BLIT_PROGRAM_DIRS": ""} if bare else {"PATH": t.path("bin") + ":" + os.environ.get("PATH", "")}
    return [l.replace(t.dir, "@") for l in t.once("workdir:%s;panel;frame;%s" % (p, script), *(files or [p + "/rtl/counter.v"]), size="1600x900", env=env) if not l.startswith("[")]


def said(lines):
    return [l[6:] for l in lines if l.startswith("blit: ")]


def change(t, was, now, file="rtl/counter.v"):
    with open(t.path("p", file)) as f:
        text = f.read()
    assert was in text
    t.write("p/" + file, text.replace(was, now))


def waves(t, config="count"):
    """q's value after each clock, from the dump that is shown."""
    with open(t.path("p/.blit/checkpoints", config, "waves.vcd")) as f:
        return " ".join(str(int(l.split()[0][1:], 2)) for l in f if l.startswith("b"))


def test_a_restart(t):
    p = project(t)
    out = run(t, p, RUN + CURSOR + "wavedump")
    t.check("three saved", said(out), ["count: 3 checkpoints, to 90 ns"])
    t.check("the run's waves, without blit's own", [l.strip("> ") for l in out if l.startswith("waves.vcd: ") or "tb." in l and " = " in l], ["waves.vcd: read, cursor 70 ns, view 0 ns to 100 ns", "tb.clk = 0", "tb.q[7:0] = 07 hex"])
    t.check("the counter", waves(t), "0 1 2 3 4 5 6 7 8 9 10")
    # Counts by 2, and has a register more.
    change(t, "q <= q + 1;\n", "q <= q + 2;\n  reg [2:0] extra = 5;\n  always @(posedge clk) extra <= extra + 1;\n")
    out = run(t, p, CURSOR + BACK + "wavedump;command:Show the simulation's checkpoints;settle;docdump:80")
    t.check("from the one before the cursor, what is new said", said(out), ["count run from its checkpoint at 60 ns; new state: tb.u.extra"])
    t.check("compared with the run before", [l.strip("> ") for l in out if l.startswith("waves.vcd: ") or "tb." in l and " = " in l], ["waves.vcd: read, cursor 70 ns, view 0 ns to 100 ns, compared with waves.vcd", "tb.clk = 0", "tb.q[7:0] = 08 hex (kept 07) differs"])
    t.check("the kept run's until then, the new one's after", waves(t), "0 1 2 3 4 5 6 8 10 12 14")
    page = "\n".join(out)
    for what, text in (("what changed", "counter (rtl/counter.v): extra, q"), ("the new register", "tb.u.extra"), ("what it goes on from", "0x5")):
        t.check("the page says " + what, text in page, True)


def test_what_comes_before(t):
    # sim.json's "prepare": before the design is built, each time; failing, nothing runs.
    config = {"configs": [{**CONFIG["configs"][0], "prepare": "echo made >>made"}]}
    p = project(t, config)
    out = run(t, p, RUN)
    with open(p + "/made") as f:
        t.check("run before", (f.read(), said(out)), ("made\n", ["count: 3 checkpoints, to 90 ns"]))
    config["configs"][0]["prepare"] = "exit 3"
    p = project(t, config)
    out = run(t, p, RUN)
    t.check("failed: no simulation", ("checkpoints, to" in " ".join(said(out)), os.path.exists(p + "/.blit/checkpoints/count/waves.vcd")), (False, False))


def test_a_check(t):
    p = project(t)
    run(t, p, RUN)
    out = run(t, p, "command:Check the restarted simulation against a full run;checkpointwait;settle")
    t.check("nothing to check yet", said(out), ["count was not run from a checkpoint last: there is nothing to check"])
    change(t, "q + 1", "q + 2")
    out = run(t, p, CURSOR + BACK + "command:Check the restarted simulation against a full run;checkpointwait;settle")
    t.check("the change showed before the checkpoint", said(out)[1:],
            ["count: the restarted run differs from 60 ns on: tb.q[7:0] was 110 there, and is 1100. The change shows before the checkpoint at 60 ns: restart from an earlier one"])
    out = run(t, p, CURSOR + BACK)
    t.check("the full run is what is kept now", said(out), ["Nothing in count has changed since the run its checkpoints are of"])
    # (A change that does nothing to the counter.)
    change(t, "endmodule", "  reg [2:0] extra = 5;\n  always @(posedge clk) extra <= extra + 1;\nendmodule")
    out = run(t, p, CURSOR + BACK + "command:Check the restarted simulation against a full run;checkpointwait;settle")
    t.check("the same", said(out)[1:], ["count: the restarted run was the same from 60 ns to the end, 100 ns, in all 2 signals"])
    change(t, "q + 2", "q + 4")
    run(t, p, CURSOR + BACK)
    change(t, "q + 4", "q + 6")
    out = run(t, p, "command:Check the restarted simulation against a full run;checkpointwait;settle")
    t.check("other sources by now", said(out), ["The sources have changed since count was restarted: restart it again, then check it"])


def test_a_full_run_instead(t):
    p = project(t)
    run(t, p, RUN)
    change(t, "#100", "#90", "tb/tb.v")
    out = run(t, p, CURSOR + BACK)
    t.check("the testbench changed", said(out), ["The checkpoint is of no use now: the testbench has changed: tb (tb/tb.v). Running count from the start", "count: 3 checkpoints, to 90 ns"])
    change(t, "q + 1", "q + 2")
    t.write("p/UNUSABLE", "")
    out = run(t, p, CURSOR + BACK + "command:Show the simulation's checkpoints;settle;docdump:80")
    t.check("the simulator found out", said(out), ["The checkpoint is of no use now: the testbench did not do as it did in the run the checkpoint is of. Running count from the start", "count: 3 checkpoints, to 90 ns"])
    t.check("why, on the page", "from the start: the testbench did not do as it did in the run the checkpoint is of." in " ".join(out), True)
    t.check("it is a whole run", waves(t), "0 2 4 6 8 10 12 14 16 18 20")
    os.remove(p + "/UNUSABLE")
    t.write("p/.blit/sim.json", json.dumps({**CONFIG, "configs": [{**CONFIG["configs"][0], "plusargs": ["+fast"]}]}))
    out = run(t, p, CURSOR + BACK)
    t.check("other options", said(out)[:1], ["The checkpoint is of no use now: the simulation's configuration has changed. Running count from the start"])


def test_from_one_picked(t):
    p = project(t)
    run(t, p, RUN)
    change(t, "q + 1", "q + 3")
    out = run(t, p, "command:Restart the simulation from a checkpoint…;checkpointwait;findwait;finddump;key:Return;checkpointwait;settle")
    t.check("each by its time", [w for w in ("30 ns", "60 ns", "90 ns") if any(w in l for l in out)], ["30 ns", "60 ns", "90 ns"])
    t.check("the first", said(out), ["count run from its checkpoint at 30 ns"])
    t.check("its waves", waves(t), "0 1 2 3 6 9 12 15 18 21 24")


def test_on_each_save(t):
    p = project(t)
    edit = "open:%s/rtl/counter.v;frame;key:cmd+f;text:q + 1;key:Return;key:Escape;text:q + 2;key:cmd+s;frame;checkpointwait;wavewait;settle;" % p
    out = run(t, p, RUN + CURSOR + "command:Rerun the simulation on each save (on or off);" + edit + "open:@WAVES;frame;wavedump")
    t.check("from the checkpoint", said(out)[-1:], ["count run from its checkpoint at 60 ns"])
    t.check("compared", [l.strip("> ") for l in out if "differs" in l], ["tb.q[7:0] = 08 hex (kept 07) differs"])
    t.check("its waves", waves(t), "0 1 2 3 4 5 6 8 10 12 14")


def test_the_testbench_in_front(t):
    p = project(t, config=None)
    out = run(t, p, RUN, p + "/tb/tb.v", config="tb")
    t.check("with no configuration", said(out), ["tb: 3 checkpoints, to 90 ns"])
    t.check("out of the way of git", open(p + "/.blit/checkpoints/.gitignore").read(), "*\n")
    out = run(t, p, "command:Run the simulation with checkpoints…;checkpointwait;settle")
    t.check("none in front", said(out), ["Open a testbench (a Verilog module with no ports), or a project with a simulation configuration (.blit/sim.json)"])


def test_what_is_missing(t):
    def told(script="command:Run the simulation with checkpoints…;checkpointwait;settle;", **how):
        p = project(t, **how)
        return p, said(run(t, p, script, bare="tools" in how))

    folder = {"active": "count", "configs": [{**CONFIG["configs"][0], "bin": t.path("nothing")}]}
    t.check("no simulator in its folder", told(config=folder)[1], ["count is simulated by Icarus, and iverilog is not in @/nothing"])
    t.check("no simulator", told(tools=False)[1], ["count is simulated by Icarus, and iverilog is not on the PATH"])
    other = {"active": "q", "configs": [{**CONFIG["configs"][0], "name": "q", "simulator": "questa"}]}
    t.check("another simulator", told(config=other)[1], ["Checkpoints are saved in Verilator or Icarus, and q is simulated by Questa"])
    t.check("none saved yet", told(BACK)[1], ['No checkpoints of count yet: "Run the simulation with checkpoints…" saves them'])
    t.check("not a time", run(t, project(t), RUN.replace("every 30ns", "soon") + "finddump")[-1:], ['input [soon] ("soon" is not a time: 10us, 2.5 ms, 400 (ns), or "every" and a time) 0 :'])
    t.check("too late a one", told(RUN.replace("every 30ns", "every 1us"))[1], ["count ended before its first checkpoint (every 1us): say an earlier time"])
    p = project(t)
    t.write("p/FAILS", "")
    t.check("a build that fails", said(run(t, p, RUN))[-1:], ["count: it did not build, or did not run: its tab has its output (it ended with status 1)"])
    # A design whose state is not all in its registers: run whole, and why.
    p = project(t)
    change(t, "q <= q + 1;", "q <= q + 1 + #1 0;")
    t.check("a design that cannot be saved", said(run(t, p, RUN))[:1], ["count runs with no checkpoints: nothing in it can be saved (counter.v:3 has a delay)"])
