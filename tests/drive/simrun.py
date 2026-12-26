"""Simulation runs and their waves (src/editor/simrun.cpp, src/app/appsim.cpp): a task
that runs Verilator, Icarus or SymbiYosys is a simulation (its row says
so); as a run of one ends, the dump it wrote opens in the wave tab beside
the run's terminal, or is read again if it is open (the view kept); which
dump: the one its output names (Icarus's vvp, SymbiYosys's counterexample
before its cover trace), else one its command names (a word, or
$dumpfile in a source it names), else the newest written during the run,
and none written before it. "Open the last run's waves" (gW): that dump
again, or with no run yet the project's newest.

Each simulator is a stand-in (tests/fake-sim.sh) writing a sample of the
real tool's output (tests/sim, each saying what made it) and copies of
the dumps the real tool wrote with it (tests/wave).
"""

import os
import re
import shutil
import subprocess

ENDED = "buildwait;simwait;wavewait"


def J(lines):
    return " ;; ".join(lines)


def setup(t):
    """The stand-ins, outside the project, each run by its whole path; a home of the test's own."""
    t.env["HOME"] = t.path("home")
    t.env["FAKE_SIM"] = t.path("fake")
    os.makedirs(t.path("home"), exist_ok=True)
    os.makedirs(t.path("fake"), exist_ok=True)
    for name in ("verilator", "iverilog", "vvp", "sby", "Vtb", "runsim"):
        t.write("bin/" + name, '#!/bin/sh\nexec sh "%s" %s "$@"\n' % (os.path.join(t.here, "fake-sim.sh"), name), 0o755)


def sim(t, name, sample, *files):
    """What each stand-in does in the next run: its sample, and "FROM TO" each file it writes."""
    for ext in (".out", ".files"):
        if os.path.exists(t.path("fake", name + ext)):
            os.remove(t.path("fake", name + ext))
    if sample:
        t.write("fake/%s.out" % name, os.path.join(t.here, "sim", sample + ".txt") + "\n")
    if files:
        t.write("fake/%s.files" % name, "".join(f + "\n" for f in files))


def fresh(t):
    """The project: the design its dumps were made from, and a task for each
    simulator, as tests/wave/make/make.sh runs them."""
    P = t.path("proj")
    B = t.path("bin")
    shutil.rmtree(P, ignore_errors=True)
    os.makedirs(P + "/.blit")
    shutil.copy(os.path.join(t.here, "wave", "make", "counter.sv"), P)
    t.write("proj/tb.v", 'module tb;\n    initial begin\n        $dumpfile("waves.vcd");\n        $dumpvars(0, tb);\n    end\nendmodule\n')
    t.write(
        "proj/.blit/tasks.json",
        """{ "tasks": [
  { "label": "Icarus", "command": "B/iverilog -g2012 '-DDUMPVARS=\\"icarus.vcd\\"' -DDUMPOFF -o tb.vvp counter.sv && B/vvp -n tb.vvp" },
  { "label": "Icarus FST", "command": "B/iverilog -g2012 '-DDUMPVARS=\\"icarus.fst\\"' -DDUMPOFF -o tb-fst.vvp counter.sv && B/vvp -n tb-fst.vvp -fst" },
  { "label": "Verilator", "command": "B/verilator --binary --trace -Wno-fatal '-DDUMPVARS=\\"verilator.vcd\\"' -DDUMPOFF --top-module tb counter.sv && ./obj_dir/Vtb" },
  { "label": "Formal", "command": "B/sby -f counter.sby" },
  { "label": "Bench", "command": "B/runsim tb.v", "kind": "simulation" },
  { "label": "Lint", "command": "B/runsim counter.sv" }
] }
""".replace("B/", B + "/"),
    )
    return P


def run(t, script):
    """The project worked in, counter.sv in front: what was printed, a line each."""
    P = t.path("proj")
    out = t.once("workdir:%s;panel;frame;%s" % (P, script), P + "/counter.sv", size="1600x900")
    return [l.replace(t.dir, "~") for l in out if not l.startswith("[")]


def heads(lines):
    """The first line of each wavedump."""
    return J(l for l in lines if re.match(r"^[a-z_.-]*\.(vcd|fst): ", l))


def W(t, name):
    return os.path.join(t.here, "wave", name)


def test_the_kinds(t):
    # Each is a simulation, said on its row; one that runs none of them is
    # not, unless it says it is.
    setup(t)
    fresh(t)
    got = J(run(t, "buildpanel;builddump:rows"))
    got = re.sub(r": [^|]*runsim[^|]*", ": not", re.sub(r": [^|]*simulation[^|]*", ": simulation", got))
    t.check("the kinds: from the commands, and as said", got, "Icarus: simulation| Icarus FST: simulation| Verilator: simulation| Formal: simulation| Bench: simulation| Lint: not")


def test_icarus(t):
    # Icarus: vvp names its dump; the wave tab opens it beside the run's
    # terminal (in the split with the file, the keyboard still there).
    setup(t)
    fresh(t)
    sim(t, "iverilog", "")
    sim(t, "vvp", "vvp", W(t, "icarus.vcd") + " icarus.vcd")
    lines = run(t, "buildrun:Icarus;%s;wavedump;tabsdump" % ENDED)
    t.check("Icarus: its dump opened, beside the terminal", J(l for l in lines if re.match(r"^(icarus|counter)", l)), "icarus.vcd: read, cursor 0 ps, view 0 ps to 2.772 us ;; counter.sv | icarus.vcd")


def test_run_again(t):
    # Run again (the same design built without DUMPOFF): the tab open is read
    # again, the rows, radix, marker and cursor kept, its values the new run's.
    setup(t)
    fresh(t)
    sim(t, "iverilog", "")
    sim(t, "vvp", "vvp", W(t, "icarus.vcd") + " icarus.vcd")
    keys = "key:j;key:j;key:j;key:j;key:r" + ";key:n" * 8 + ";key:m;key:a;key:n;key:n"
    t.write("next/vvp.out", os.path.join(t.here, "sim", "vvp-rerun.txt") + "\n")
    t.write("next/vvp.files", "%s %s\n" % (W(t, "icarus-rerun.vcd"), "icarus.vcd"))
    again = "lua:os.execute('cp %s %s %s/')" % (t.path("next", "vvp.out"), t.path("next", "vvp.files"), t.path("fake"))
    lines = run(t, "buildrun:Icarus;%s;%s;wavedump;%s;buildrun:Icarus;%s;wavedump;wavedump:load;tabsdump" % (ENDED, keys, again, ENDED))
    t.check(
        "run again: read again, the view kept, the values new",
        J(l for l in lines if re.match(r"^(icarus.vcd|>  tb.count|   tb.en)", l)),
        "icarus.vcd: read, cursor 105 ns, view 0 ps to 2.772 us, markers a=72 ns(-33 ns) ;; >  tb.count[7:0] = 10 unsigned ;;    tb.en = 1 ;; icarus.vcd: read, cursor 105 ns, view 0 ps to 2.737 us, markers a=72 ns(-33 ns) ;; >  tb.count[7:0] = 9 unsigned ;;    tb.en = 0",
    )
    t.check(
        "(the same tab, read again once)",
        J(re.sub(r"[0-9]* bytes", "N bytes", l) for l in lines if re.match(r"^(load|counter)", l)),
        "load: icarus.vcd on show, N bytes read, grown 0 times, read again 1 times, waiting for more ;; counter.sv | icarus.vcd",
    )


def test_looked_for_late(t):
    # A run's dump looked for late (the main thread busy as the run ended,
    # here for 4 s: the lateness is what is tested): still the run's, its
    # time measured from when the run started, not from when it is looked for.
    setup(t)
    fresh(t)
    sim(t, "iverilog", "")
    sim(t, "vvp", "vvp", W(t, "icarus.vcd") + " icarus.vcd")
    lines = run(t, "buildrun:Icarus;buildwait;lua:blit.opt.script.timeout_ms = 60000;lua:os.execute('sleep 4');simwait;wavewait;wavedump")
    t.check("a dump looked for late: found", heads(lines), "icarus.vcd: read, cursor 0 ps, view 0 ps to 2.772 us")


def test_icarus_fst(t):
    # Its FST.
    setup(t)
    fresh(t)
    sim(t, "iverilog", "")
    sim(t, "vvp", "vvp-fst", W(t, "icarus.fst") + " icarus.fst")
    t.check("Icarus's FST", heads(run(t, "buildrun:Icarus FST;%s;wavedump" % ENDED)), "icarus.fst: read, cursor 0 ps, view 0 ps to 2.772 us")


def test_verilator(t):
    # Verilator: its program says nothing of its dump; the command names it
    # (in a define), and it is the one written during the run.
    setup(t)
    fresh(t)
    sim(t, "verilator", "verilator", t.path("bin", "Vtb") + " obj_dir/Vtb")
    sim(t, "Vtb", "Vtb", W(t, "verilator.vcd") + " verilator.vcd", W(t, "yosys.vcd") + " obj_dir/other.vcd 1")
    t.check("Verilator: the dump its command names, of the two written", heads(run(t, "buildrun:Verilator;%s;wavedump" % ENDED)), "verilator.vcd: read, cursor 0 ps, view 0 ps to 2.772 us")


def test_verilator_coverage(t):
    # The line coverage a Verilator run wrote (an lcov tracefile, as
    # verilator_coverage --write-info makes from its coverage.dat), in the
    # sources' gutters as a test run's with coverage is.
    setup(t)
    fresh(t)
    t.write("cov/coverage.info", "TN:verilator_coverage\nSF:counter.sv\nDA:12,40\nDA:13,4\nDA:14,0\nDA:15,40\nend_of_record\n")
    sim(t, "verilator", "verilator", t.path("bin", "Vtb") + " obj_dir/Vtb")
    sim(t, "Vtb", "Vtb", W(t, "verilator.vcd") + " verilator.vcd", t.path("cov", "coverage.info") + " logs/coverage.info")
    got = run(t, "buildrun:Verilator;%s;toastdump;open:%s;frame;coveragedump" % (ENDED, t.path("proj", "counter.sv")))
    t.check("said where it was read from", any("Coverage of 1 file from logs/coverage.info" in l for l in got), True)
    t.check("the source's lines: those that ran and those missed", got[-1], "here: ran 12 13 15, missed 14 | files: counter.sv=75%")


def test_symbiyosys(t):
    # SymbiYosys: the failed assertion's counterexample, though a cover trace
    # was written too (after it).
    setup(t)
    P = fresh(t)
    for f in ("counter.v", "counter.sby"):
        shutil.copy(os.path.join(t.here, "wave", "make", "formal", f), P)
    sim(t, "sby", "sby", W(t, "sby-bmc.vcd") + " counter_bmc/engine_0/trace.vcd", W(t, "sby-cover.vcd") + " counter_cover/engine_0/trace0.vcd 1")
    lines = run(t, "buildrun:Formal;%s;wavedump;builddump" % ENDED)
    got = J(re.sub(r" \| Tasks:.*\(last", " (last", l) for l in lines if re.match(r"^(trace|Tasks)", l))
    t.check("SymbiYosys: the counterexample, not the cover trace (written after it)", got, "trace.vcd: read, cursor 0 ns, view 0 ns to 80 ns ;; Tasks: Icarus Icarus FST Verilator >Formal Bench Lint (last: 2)")


def test_dumpfile(t):
    # A run of kind simulation whose output and command name no dump: the one
    # its source's $dumpfile names, not a newer one; a dump written before the
    # run is not taken for its own.
    setup(t)
    fresh(t)
    sim(t, "runsim", "", W(t, "icarus.vcd") + " waves.vcd", W(t, "yosys.vcd") + " junk.vcd 1")
    t.check("$dumpfile in a source the command names", heads(run(t, "buildrun:Bench;%s;wavedump" % ENDED)), "waves.vcd: read, cursor 0 ps, view 0 ps to 2.772 us")
    P = fresh(t)
    shutil.copy(W(t, "yosys.vcd"), P + "/old.vcd")
    subprocess.run(["touch", "-t", "202601010000", P + "/old.vcd"], check=True)
    sim(t, "runsim", "")
    t.check("a run that wrote no dump: nothing opened", J(run(t, "buildrun:Bench;%s;wavedump;tabsdump" % ENDED)), "no wave tab ;; counter.sv")


def test_a_dump_out_of_the_folder(t):
    # A $dumpfile in a folder beside the one the run ran in: that one, not
    # another the run wrote under its own.
    setup(t)
    fresh(t)
    os.makedirs(t.path("waves"), exist_ok=True)
    t.write("proj/tb.v", 'module tb;\n    initial $dumpfile("../waves/tb.vcd");\nendmodule\n')
    sim(t, "runsim", "", W(t, "icarus.vcd") + " ../waves/tb.vcd", W(t, "yosys.vcd") + " junk.vcd")
    t.check("$dumpfile beside the folder", heads(run(t, "buildrun:Bench;%s;wavedump" % ENDED)), "tb.vcd: read, cursor 0 ps, view 0 ps to 2.772 us")


def test_a_makefiles_simulator(t):
    # A Makefile's targets that run a simulator, its lines' @ and - before it.
    setup(t)
    t.write("mk/Makefile", "all: lint\nsim:\n\t@vsim -c tb\ncosim:\n\t-@vcs tb.sv\nlint:\n\t@verilator --lint-only tb.sv\n")
    P = t.path("mk")
    got = J(l for l in t.once("workdir:%s;panel;frame;buildpanel;builddump:rows" % P, P + "/Makefile", size="1600x900") if not l.startswith("["))
    kinds = {m[0]: "simulation" in m[1] for m in re.findall(r"make (\w+): ([^|]*)", got)}
    t.check("its kinds", kinds, {"all": False, "sim": True, "cosim": True, "lint": False})


def test_the_last_runs_waves(t):
    # "Open the last run's waves": named in the command search with gW; with
    # no run yet, the project's newest dump; after a run (its tab closed),
    # that run's dump.
    setup(t)
    P = fresh(t)
    got = J(run(t, "key:cmd+shift+p;text:open the last run's waves;findwait;finddump;key:Escape"))
    got = re.sub(r"\) .*", ")", re.sub(r".* : >", "", got))
    t.check("the command search: with its keys", got, "Open the last run's waves (gW)")
    shutil.copy(W(t, "yosys.vcd"), P + "/a.vcd")
    shutil.copy(W(t, "icarus.vcd"), P + "/b.vcd")
    subprocess.run(["touch", "-t", "202601010000", P + "/a.vcd"], check=True)
    t.check("gW with no run: the newest dump in the project", heads(run(t, "vim:gW;simwait;wavewait;wavedump")), "b.vcd: read, cursor 0 ps, view 0 ps to 2.772 us")
    P = fresh(t)
    sim(t, "runsim", "", W(t, "icarus.vcd") + " waves.vcd")
    shutil.copy(W(t, "yosys.vcd"), P + "/newer.vcd")
    lines = run(t, "buildrun:Bench;%s;command:Close the tab;frame;tabsdump;lua:os.execute('touch %s/newer.vcd');vim:gW;simwait;wavewait;wavedump;tabsdump" % (ENDED, P))
    t.check("gW after a run: its dump again", J(l for l in lines if re.match(r"^(counter|waves)", l)), "counter.sv ;; waves.vcd: read, cursor 0 ps, view 0 ps to 2.772 us ;; counter.sv | waves.vcd")
    P = fresh(t)
    got = J(run(t, "vim:gW;simwait;frame"))
    found = re.findall(r"No waves[^;]*", got)
    t.check("gW with none in the project: said", "\n".join(found).replace(P, "P"), "No waves (.vcd or .fst) in ~/proj")


def test_a_testbench_from_its_mark(t):
    # "Run this testbench" (what its mark in the gutter runs): the module
    # with no ports, simulated by the simulator blit.opt.hdl.simulator says
    # (here Vivado's xsim: xvlog, xelab, xsim -R) with the sources beside
    # it, as a simulation: its dump opens in a wave tab as it ends.
    setup(t)
    P = fresh(t)
    for name in ("xvlog", "xelab", "xsim"):
        t.write("bin/" + name, '#!/bin/sh\necho "%s $*" >> %s\nexec sh "%s" %s "$@"\n' % (name, t.path("ran.txt"), os.path.join(t.here, "fake-sim.sh"), name), 0o755)
    sim(t, "xsim", "", W(t, "icarus.vcd") + " waves.vcd")
    t.init("blit.opt.hdl.simulator = \"xsim\"\nblit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n")
    out = t.once("workdir:%s;panel;frame;command:Run this testbench;%s;wavedump;tabsdump" % (P, ENDED), P + "/tb.v", size="1600x900",
                 env={"PATH": t.path("bin") + ":" + os.environ.get("PATH", "")})
    t.check("each of xsim's steps, the sources beside it given", open(t.path("ran.txt")).read(),
            "xvlog --nolog --sv counter.sv tb.v\nxelab --nolog -debug typical tb -s tb_sim\nxsim --nolog tb_sim -tclbatch build/blit_waves.tcl\n")
    t.check("its dump opened as a simulation's", J(l for l in out if re.match(r"^waves.vcd: ", l)), "waves.vcd: read, cursor 0 ps, view 0 ps to 2.772 us")


def test_a_testbench_with_no_dump(t):
    # "Run this testbench" for a testbench that writes no dump ($dumpfile):
    # one written for it (build/TB.vcd, by a module of blit's beside it),
    # with Icarus and with Verilator, and opened as the run ends.
    t.env["HOME"] = t.path("home")
    os.makedirs(t.path("home"), exist_ok=True)
    ran = 0
    for simulator, prog in (("icarus", "iverilog"), ("verilator", "verilator")):
        if not shutil.which(prog):
            continue
        ran += 1
        P = t.path("n" + simulator)
        t.write("n%s/counter.v" % simulator, "module counter(input clk, output reg [7:0] q);\n  initial q = 0;\n  always @(posedge clk) q <= q + 1;\nendmodule\n")
        t.write("n%s/tb.v" % simulator, "module tb;\n  reg clk = 0;\n  always #5 clk = ~clk;\n  wire [7:0] q;\n  counter u(.clk(clk), .q(q));\n  initial #100 $finish;\nendmodule\n")
        t.init('blit.opt.hdl.simulator = "%s"\nblit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n' % simulator)
        out = t.once("workdir:%s;panel;frame;command:Run this testbench;%s;wavedump;tabsdump" % (P, ENDED), P + "/tb.v", size="1600x900")
        t.check(simulator + ": its waves written and opened", (os.path.exists(P + "/build/tb.vcd"), any(l.startswith("tb.vcd: read") for l in out)), (True, True))
    if not ran:
        t.skip("neither Icarus Verilog nor Verilator")


def test_a_testbench_by_the_projects_simulator(t):
    # "Run this testbench" with blit.opt.hdl.simulator left "auto" in a
    # project that simulates with Verilator (its .blit/sim.json, else its
    # Makefile): Verilator, though Icarus is installed too, so the
    # project's own waves are not written over by Icarus's.
    setup(t)
    P = fresh(t)
    for name in ("verilator", "iverilog"):
        t.write("bin/" + name, '#!/bin/sh\necho "%s $*" >> %s\nexec sh "%s" %s "$@"\n' % (name, t.path("ran.txt"), os.path.join(t.here, "fake-sim.sh"), name), 0o755)
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n")
    env = {"PATH": t.path("bin") + ":" + os.environ.get("PATH", "")}

    def ran():
        if os.path.exists(t.path("ran.txt")):
            os.remove(t.path("ran.txt"))
        t.once("workdir:%s;panel;frame;command:Run this testbench;%s;builddump" % (P, ENDED), P + "/tb.v", size="1600x900", env=env)
        said = open(t.path("ran.txt")).read().split("\n") if os.path.exists(t.path("ran.txt")) else []
        return [l.replace(P + "/", "") for l in said if l and not l.startswith(("verilator --lint-only", "verilator --version"))]  # (its checks as you type left out)

    t.write("proj/.blit/sim.json", '{ "active": "v", "configs": [ { "name": "v", "simulator": "verilator", "top": "tb", "files": ["counter.sv", "tb.v"] } ] }\n')
    t.check("by .blit/sim.json's configuration", ran(), ["verilator --binary --trace -j 0 -Wno-fatal -Wno-MULTITOP --top-module tb --Mdir build/tb.obj -o tb counter.sv tb.v"])
    os.remove(t.path("proj/.blit/sim.json"))
    t.write("proj/Makefile", "test:\n\tverilator --binary --trace --top-module tb counter.sv tb.v\n\tverilator --lint-only counter.sv\n")
    t.check("else by what its Makefile runs", ran(), ["verilator --binary --trace -j 0 -Wno-fatal -Wno-MULTITOP --top-module tb --Mdir build/tb.obj -o tb counter.sv tb.v"])


def test_rerun_on_save(t):
    # "Rerun the simulation on each save": a testbench run with Icarus, then,
    # with rerunning on, a change to the counter saved: the run is done
    # again, and its waves are compared with the run before (kept first).
    if not shutil.which("iverilog") or not shutil.which("vvp"):
        t.skip("no Icarus Verilog")
    t.env["HOME"] = t.path("home")
    os.makedirs(t.path("home"), exist_ok=True)
    t.write("r/counter.v", "module counter(input clk, output reg [7:0] q);\n  initial q = 0;\n  always @(posedge clk) q <= q + 1;\nendmodule\n")
    t.write("r/tb.v", 'module tb;\n  reg clk = 0;\n  always #5 clk = ~clk;\n  wire [7:0] q;\n  counter u(.clk(clk), .q(q));\n'
                      '  initial begin\n    $dumpfile("build/tb.vcd");\n    $dumpvars(0, tb);\n    #100 $finish;\n  end\nendmodule\n')
    t.init('blit.opt.hdl.simulator = "icarus"\nblit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n')
    P = t.path("r")
    out = t.once("workdir:%s;panel;frame;command:Run this testbench;%s;wavedump;command:Rerun the simulation on each save (on or off);"
                 "open:%s/counter.v;frame;key:cmd+f;text:q + 1;key:Return;key:Escape;text:q + 2;key:cmd+s;frame;%s;open:%s/build/tb.vcd;frame;wavedump;tabsdump" % (P, ENDED, P, ENDED, P), P + "/tb.v", size="1600x900")
    heads = [l for l in out if l.startswith("tb.vcd: ")]
    t.check("run, then run again on the save, compared with the run before", heads, ["tb.vcd: read, cursor 0 s, view 0 s to 100 s", "tb.vcd: read, cursor 0 s, view 0 s to 100 s, compared with tb.vcd"])
    t.check("the counter's value differs (it counts by 2 now), the clock doesn't", [l.strip() for l in out[out.index(heads[-1]) + 1:] if l.startswith("   ")] if len(heads) == 2 else [],
            ["tb.q[7:0] = 00 hex differs", "tb.clk = 0", "tb.u.q[7:0] = 00 hex differs"])
    t.check("said", "blit: Rerunning the simulation on each save of an HDL source, its waves compared with the run before" in out, True)


def test_no_rerun_for_another_project(t):
    # With rerunning on, another project's folder opened and a source of it
    # saved: the last run is not run again; a source of its own project is.
    setup(t)
    P = fresh(t)
    sim(t, "runsim", "", W(t, "icarus.vcd") + " waves.vcd")
    t.write("other/b.v", "module b;\nendmodule\n")
    Q = t.path("other")
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n")
    log = t.path("runs")
    t.write("bin/runsim", '#!/bin/sh\necho run >> "%s"\nexec sh "%s" runsim "$@"\n' % (log, os.path.join(t.here, "fake-sim.sh")), 0o755)
    runs = lambda: len(open(log).read().split()) if os.path.exists(log) else 0
    start = "buildrun:Bench;%s;command:Rerun the simulation on each save (on or off);" % ENDED
    run(t, start + "workdir:%s;frame;open:%s/b.v;frame;text:// b;key:cmd+s;frame;%s" % (Q, Q, ENDED))
    t.check("another project's source saved: the one run", runs(), 1)
    os.remove(log)
    run(t, start + "open:%s/counter.sv;frame;text:// c;key:cmd+s;frame;%s" % (P, ENDED))
    t.check("its own project's: run again", runs(), 2)


LOCK = """module lock(input logic clk, input logic rst, input logic [7:0] in, output logic open);
  logic [1:0] st;
  always_ff @(posedge clk)
    if (rst) st <= 0;
    else case (st)
      0: st <= in == 8'h42 ? 1 : 0;
      1: st <= in == 8'h13 ? 2 : 0;
      2: st <= 2;
      default: st <= 0;
    endcase
  assign open = st == 2;
  always_ff @(posedge clk) if (!rst) assert (!(open && in == 8'hff)) else $error("opened, then 0xff");
endmodule
"""


def test_fuzzing_a_design(t):
    # "Fuzz the design with coverage": a lock that opens on 0x42 then 0x13,
    # and whose assertion fails on 0xff once open. Built with Verilator and
    # run for 3 s: the design's own constants found the way in, the
    # assertion's failure is said with its place, its waves open, and its
    # coverage over time is plotted.
    if not shutil.which("verilator"):
        t.skip("no Verilator")
    t.env["HOME"] = t.path("home")
    os.makedirs(t.path("home"), exist_ok=True)
    t.write("f/lock.sv", LOCK)
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n")
    P = t.path("f")
    out = t.once("workdir:%s;panel;frame;command:Fuzz the design with coverage (Verilator)…;text:lock;key:Return;key:ctrl+U;text:3;key:Return;%s;messagewait:branches reached;frame;wavedump;tabsdump;builddump:text" % (P, ENDED),
                 P + "/lock.sv", size="1600x900")
    said = [l for l in out if l.startswith("blit: ")]
    t.check("what it drives", "blit: Fuzzing lock for 3 s: 1 input driven, clocked by clk, reset by rst" in said, True)
    ended = [l for l in said if "branches reached" in l]
    t.check("the lock opened, and the assertion failed", [re.sub(r"[0-9]+ runs", "N runs", l) for l in ended][-1:],
            ["blit: lock: 8 of 9 branches reached in N runs; an assertion failed (the shortest input that fails it, in the waves)"])
    t.check("its waves opened", [re.sub(r"crash-[0-9]+", "crash-N", l.split(":")[0]) for l in out if re.match(r"^crash-[0-9]+.vcd: ", l)], ["crash-N.vcd"])
    t.check("the corpus's coverage in the sources' gutters", [l for l in said if l.startswith("blit: Coverage of")][:1], ["blit: Coverage of 1 file from coverage.dat"])


def test_what_the_fuzzer_is_given(t):
    # The build has the file list's +define+s; an input as wide as a parameter
    # says is driven whole; a module with a clock and a reset alone has nothing
    # to drive, which is said, not run.
    setup(t)
    t.write("bin/verilator", '#!/bin/sh\nfor a; do echo "$a"; done >> "%s"\nexit 1\n' % t.path("args"), 0o755)
    t.env["PATH"] = t.path("bin") + os.pathsep + t.env.get("PATH", os.environ["PATH"])
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n")
    t.write("fz/files.f", "+define+WIDE=1+DEPTH=16\n+define+FAST\nwide.sv\ntick.sv\n")
    t.write("fz/wide.sv", "module wide #(parameter W = 24) (input logic clk, rst, input logic [W-1:0] data, output logic q);\n  always_ff @(posedge clk) q <= rst ? 0 : ^data;\nendmodule\n")
    t.write("fz/tick.sv", "module tick(input logic clk, rst, output logic q);\n  always_ff @(posedge clk) q <= rst ? 0 : ~q;\nendmodule\n")
    P = t.path("fz")
    go = "workdir:%s;panel;frame;command:Fuzz the design with coverage (Verilator)\u2026;text:%s;key:Return;key:ctrl+U;text:1;key:Return;buildwait;frame"
    out = t.once(go % (P, "wide"), P + "/wide.sv", size="1600x900")
    t.check("one input driven", any(l.startswith("blit: Fuzzing wide for 1 s: 1 input driven, clocked by clk, reset by rst") for l in out), True)
    with open(os.path.join(t.state(P, "hdl"), "fuzz-wide", "fuzz.cpp")) as f:
        t.check("as wide as its parameter", re.findall(r"t\.data = v & (0x[0-9a-f]+)", f.read()), ["0xffffff"])
    with open(t.path("args")) as f:
        given = f.read()
    t.check("the list's defines given to Verilator", [l for l in given.split("\n") if l.startswith("-D")], ["-DWIDE=1", "-DDEPTH=16", "-DFAST"])
    out = t.once(go % (P, "tick"), P + "/tick.sv", size="1600x900")
    t.write("fz/files.f", "wide.sv\ntick.sv\nodd.sv\n")
    t.write("fz/odd.sv", "module \\odd;$(id) (input logic clk, rst, input logic [7:0] data);\nendmodule\n")
    odd = t.once("workdir:%s;panel;frame;command:Fuzz the design with coverage (Verilator)\u2026;text:odd;key:Return;frame;finddump" % P, P + "/odd.sv", size="1600x900")
    t.check("a name that is not a plain one: refused", (any("is not a plain name" in l for l in odd), odd[-1]), (True, "closed"))
    late = t.once("workdir:%s;panel;frame;command:Fuzz the design with coverage (Verilator)\u2026;text:wide;key:Return;text:soon;key:Return;frame;finddump" % P, P + "/wide.sv", size="1600x900")
    t.check("no time: said, and asked again", (any("Not a time to fuzz for: soon" in l for l in late), "[soon]" in late[-1]), (True, True))
    t.check("nothing to drive: said", "blit: Nothing to fuzz in tick: its only inputs are clocks and a reset" in out, True)
    with open(t.path("args")) as f:
        t.check("and not built", f.read().count("--coverage-line"), given.count("--coverage-line"))
