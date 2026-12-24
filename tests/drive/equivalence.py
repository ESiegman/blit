"""Equivalence checks in the Tests tab (src/editor/eqycheck.*, formal.*,
src/app/apptest.cpp, WaveTabs::first_rows): an .eqy file listed beside the .sby
ones, run by eqy in its folder, and what the run says read from the files it
wrote: the partitions that differ as problems in the changed design's source,
and the difference opened as waves, the two designs' signals that differ first,
at the time they do.

eqy is a stand-in (EQY below) that puts a real run's files in place: eqy 0.66's
own, for a design with one operator changed (tests/eqy). No real eqy, yosys or
solver is run.
"""

import os
import re
import shutil
import subprocess

# The run a file named "run" beside the .eqy names, copied where eqy writes its own.
EQY = '#!/bin/sh\nset -e\n[ "$1" = -f ]\necho "eqy $*" >> "%s"\nfrom=$(cat run)\nwork=$(basename "$2" .eqy | tr -cd A-Za-z0-9_)\nrm -rf "$work"\n[ "$from" = none ] && exit 1\ncp -R "$from" "$work"\ncat "$work/logfile.txt"\n[ -e "$work/PASS" ]\n'


def setup(t, design="pwm"):
    P = t.path("proj")
    shutil.copytree(os.path.join(t.here, "eqy", design), P, ignore=shutil.ignore_patterns("runs"))
    t.write("bin/eqy", EQY % t.path("ran.txt"), 0o755)
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n")
    t.env["PATH"] = t.path("bin") + ":" + os.environ.get("PATH", "")
    runs(t, design, design)
    return P


def runs(t, design, run):
    """What the next run of eqy writes: a folder of tests/eqy/DESIGN/runs, or one of the test's own."""
    path = os.path.join(t.here, "eqy", design, "runs", run)
    t.write("proj/run", path if os.path.isdir(path) else run)


def test_a_planted_difference(t):
    # The pwm's new version counts one step too many: listed, run, not equal,
    # the problem where the new design declares the output, and its waves.
    P = setup(t)
    b = t.blit(P + "/rtl/pwm.v", cwd=P)
    b("workdir:%s;frame" % P)
    t.check("listed under its file, by its tool", b.last("testdump"), "pwm.eqy: .pwm")
    t.check("run, and not equal", b.last("command:Run the tests;testdump:said"), "pwm.eqy: xpwm (Not equal: pwm.out)")
    t.check("eqy ran in the file's folder", open(t.path("ran.txt")).read(), "eqy -f pwm.eqy\n")
    got = b.one("command:Show Problems;frame;problemsdump")
    t.check("the output that differs, at its place, and where the other design has it", re.findall(r">E [^|]*", got), [">E 5:16 Not equal: pwm.out, gold's at rtl/pwm_gold.v:5 (pwm.eqy)"])
    b("command:Show Tests;frame;key:Down;frame;command:Show the test's waves;wavewait")
    t.check("the difference as waves: what differs first, then the inputs, the cursor where it does", "|".join(b("wavedump")),
            "trace.vcd: read, cursor 10 ns, view 0 ns to 20 ns|>miter.gold.out = 0| miter.gate.out = 1| miter.__pi_clk = 1| miter.__pi_count = 5 hex| miter.__pi_duty = 5 hex| miter.__pi_rst = 0")
    # Made right: the waves and the problem are the last run's no more.
    os.makedirs(t.path("same/strategies/pwm.out/sby"))
    log = open(os.path.join(t.here, "eqy/pwm/runs/pwm/logfile.txt")).read()
    log = re.sub(r".*(Failed to prove|Could not prove|Warning).*\n", "", log).replace("DONE (FAIL, rc=2)", "Successfully proved designs equivalent\nEQY 12:47:49 [pwm] DONE (PASS, rc=0)")
    t.write("same/logfile.txt", log)
    t.write("same/PASS", "")
    runs(t, "pwm", t.path("same"))
    t.check("made equal: passed", b.last("command:Run the tests;testdump:said"), "pwm.eqy: +pwm")
    t.check("no problem left", "Not equal" in b.one("command:Show Problems;frame;problemsdump"), False)
    t.check("and no waves: said", b.last("command:Show Tests;frame;key:Down;frame;command:Show the test's waves"), "blit: Passed: no counterexample")


def test_a_run_that_did_not_start(t):
    # The last run's files say nothing of this one.
    P = setup(t)
    b = t.blit(P + "/rtl/pwm.v", cwd=P)
    t.check("a run", b.last("workdir:%s;frame;command:Run the tests;testdump:said" % P), "pwm.eqy: xpwm (Not equal: pwm.out)")
    runs(t, "pwm", "none")
    t.check("one that wrote nothing", b.last("command:Run the tests;testdump:said"), "pwm.eqy: xpwm (eqy wrote no status (installed? its output says))")


def test_a_proof_of_nothing(t):
    # yosys before 0.72 "proves" the same two designs equal with eqy's sat strategy.
    P = setup(t)
    runs(t, "pwm", "pwmsat")
    t.check("not shown as proved", t.once("workdir:%s;frame;command:Run the tests;testdump:said" % P, P + "/rtl/pwm.v", cwd=P)[-1],
            "pwm.eqy: xpwm (Not proved: yosys 0.66's sat finds any two designs equal where a register has no initial value (0.72 mends it): use the sby strategy)")


def test_two_differences(t):
    # Which one's waves are shown is asked: the alu's y by the sat strategy,
    # and a second output's, whose trace is the same file.
    P = setup(t, "alu")
    two = t.path("two")
    shutil.copytree(os.path.join(t.here, "eqy/alu/runs/alucheck"), two)
    shutil.rmtree(two + "/strategies/alu.zero")
    shutil.copytree(two + "/strategies/alu.y", two + "/strategies/alu.zero")
    log = open(two + "/logfile.txt").read()
    log = log.replace("Proved equivalence of partition 'alu.zero'", "Could not prove equivalence of partition 'alu.zero'").replace("Failed to prove equivalence of partition alu.y", "Failed to prove equivalence of partition alu.y\nEQY 12:50:52 [alucheck] Failed to prove equivalence of partition alu.zero")
    t.write("two/logfile.txt", log)
    runs(t, "alu", two)
    b = t.blit(P + "/rtl/alu.v", cwd=P)
    t.check("both named", b.last("workdir:%s;frame;command:Run the tests;testdump:said" % P), "alu-check.eqy: xalu-check (Not equal: alu.y (and 1 more))")
    got = b.one("command:Show Tests;frame;key:Down;frame;command:Show the test's waves;findwait;finddump")
    t.check("which: asked", got, "pick [] 2 : >alu.y alu.zero")
    t.check("the one chosen", "|".join(b("key:Return;frame;wavewait;wavedump")),
            r"trace.vcd: read, cursor 1 ns, view 1 ns to 4 ns|>\miter.\gold.y = 00 hex| \miter.\gate.y = 14 hex| \miter.\__pi_a = 04 hex| \miter.\__pi_b = 10 hex| \miter.\__pi_op = 2 hex")


def test_no_eqy(t):
    P = setup(t)
    subprocess.run(["sh", "-c", '. "$1/without.sh" && without "$2" eqy', "sh", t.here, t.path("none")], check=True)
    b = t.blit(P + "/rtl/pwm.v", cwd=P, env={"PATH": t.path("none")})
    t.check("eqy named as missing, the check still listed", b.last("workdir:%s;frame;testdump" % P),
            "eqy is not installed on " + t.machine + ": the equivalence checks cannot run (YosysHQ's OSS CAD Suite has it) | pwm.eqy: .pwm")
