"""A design's power with a simulation's activity (src/editor/saif.*,
poweractivity.*, fpgaresults.*, src/app/apppoweract.cpp): "Estimate power from
activity" writes the waves as SAIF, has Vivado (from a checkpoint) or OpenSTA
(from the script that links the design) read both and report, and shows what it
reports on the task's row and in the Docs tab.

The tools are stand-ins that check the script and the SAIF file they are given
and print a report (tests/power says where each is from); no real Vivado or
OpenSTA is run. Where tclsh is here, they run the script itself, the tool's
commands made up: that finds the design in the simulation.
"""

import os
import re
import shutil
import subprocess

VCD = """$timescale 1ns $end
$scope module tb $end
$var wire 1 c clk $end
$var wire 1 r rst $end
$var wire 1 l led $end
$scope module dut $end
$var wire 1 c clk $end
$var wire 1 r rst $end
$var wire 1 l led $end
$var reg 2 n count [1:0] $end
$scope module u_tick $end
$var wire 1 c clk $end
$upscope $end
$upscope $end
$upscope $end
$enddefinitions $end
#0
0c
1r
0l
b00 n
#10
1c
0r
b01 n
#20
0c
#30
1c
1l
b10 n
#40
0c
"""

# The tools' commands the scripts call, made up: what each was given, said.
TCL = r"""
proc get_ports {args} { return {clk rst {led}} }
proc get_property {a b} { return [expr {$a eq {NAME} ? $b : $a}] }
proc open_checkpoint {f} { puts "opened [file tail $f]" }
proc set_msg_config {id name suppress} { puts "message $name $suppress" }
proc read_saif {how scope f} { puts "read_saif $how $scope [file tail $f]" }
proc report_activity_annotation {} {}
proc report_power {args} { if {$args eq {}} { set f [open $::env(REPORT)]; puts [read $f]; close $f } }
proc read_liberty {f} { puts "liberty $f [file exists $f]" }
proc read_verilog {f} {}
proc link_design {top} { puts "linked $top" }
"""

TOOL = '#!/bin/sh\necho "$(basename "$0") $*" >> "%s"\nfor last; do :; done\nif command -v tclsh >/dev/null; then { cat "%s"; cat "$last"; } > "%s"; exec tclsh "%s"; fi\ngrep "blit: activity" "$last" | sed "s/^puts .//; s/[$]blit_in/tb\\/dut/; s/.$//"\ncat "$REPORT"\n'


def setup(t):
    P = t.path("proj")
    t.write("proj/tb.vcd", VCD)
    t.write("proj/top.v", "module top(input clk, input rst, output led);\nendmodule\n")
    t.write("stubs.tcl", TCL)
    for name in ("vivado", "sta"):
        t.write("bin/" + name, TOOL % (t.path("ran.txt"), t.path("stubs.tcl"), t.path("run.tcl"), t.path("run.tcl")), 0o755)
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n")
    t.env["PATH"] = t.path("bin") + ":" + os.environ.get("PATH", "")
    return P


def checkpoint(t):
    t.write("proj/build/post_synth.dcp", "PK")
    t.write("proj/build/post_route.dcp", "PK")
    shutil.copy(os.path.join(t.here, "power", "vivado.rpt"), t.path("vivado.rpt"))
    t.env["REPORT"] = t.path("vivado.rpt")


def script(t):
    t.write("proj/syn/sta.tcl", "read_liberty lib/cells.lib\nread_verilog gate.v\nlink_design top\nexit\n")
    t.write("proj/lib/cells.lib", "")
    log = open(os.path.join(t.here, "power", "opensta.log")).read()
    t.write("sta.rpt", log.split("\n", 1)[1])  # (without the script's own line, which this run's is to print)
    t.env["REPORT"] = t.path("sta.rpt")


ESTIMATE = "command:Estimate power from activity;settle:20000;buildwait;resultswait;frame"


def saif(t):
    return re.sub(r"\s+", " ", open(t.state(t.path("proj"), "power", "activity.saif")).read())


def test_vivado(t):
    # The routed checkpoint, not the synthesised one beside it; the waves in the project, none open.
    P = setup(t)
    checkpoint(t)
    b = t.blit(P + "/top.v", cwd=P)
    got = b("workdir:%s;buildsettle;%s;docdump:60" % (P, ESTIMATE))
    text = "\n".join(got)
    t.check("Vivado run on the script written", re.sub(r"-source .*/", "-source ", open(t.path("ran.txt")).read()), "vivado -mode batch -nojournal -nolog -source estimate.tcl\n")
    t.check("the activity: each net's", "(INSTANCE dut (NET (clk (T0 20) (T1 20) (TX 0) (TC 3) (IG 0)) (rst (T0 30) (T1 10) (TX 0) (TC 1) (IG 0))" in saif(t), True)
    t.check("its results opened as it ended", "Docs: Results: Power from activity" in text, True)
    for what, line in (
        ("whose activity, and how much of the design had one", "With the activity of `tb/dut` in `tb.vcd`, 0 ns to 40 ns, which had 97% (34/35) of the nets."),
        ("the total, dynamic and static", "| Now | 0.093 | 0.022 | 0.071 | 25.5 |"),
        ("by part", "| I/O | 0.019 W"),
        ("by instance, each a link to its module", "| [`u0`](fpga:module:1) | 2.000 mW"),
    ):
        t.check(what, line in re.sub(r" +", " ", text), True)
    report = open(t.path("vivado.rpt")).read()
    t.write("vivado.rpt", report.replace("| Clocks         |     0.002", "| Clocks         |     0.010").replace("| 0.093 ", "| 0.101 ").replace("| 0.022 ", "| 0.030 "))
    again = re.sub(r" +", " ", "\n".join(b(ESTIMATE + ";docdump:60")))
    t.check("run again: set against the run before", re.findall(r"\| Change .*|\| Clocks .*", again)[0:3:2], ["| Change | +0.008 | +0.008 | | |", "| Clocks | 0.010 W | 9.9% | +0.008 |"])


def test_opensta(t):
    # A stretch of the waves in front chosen with v; the design's own script, which ends with exit.
    P = setup(t)
    script(t)
    b = t.blit(P + "/tb.vcd", cwd=P)
    b("workdir:%s;buildsettle;wavewait" % P)
    b("key:Down;key:n;key:v;key:n;key:n;frame")
    got = "\n".join(b("%s;docdump:60" % ESTIMATE))
    t.check("OpenSTA run on the script written", re.sub(r"-exit .*/", "-exit ", open(t.path("ran.txt")).read()), "sta -no_splash -exit estimate.tcl\n")
    t.check("the stretch chosen", re.findall(r"With the activity of [^,]*, [^,]*,", got), ["With the activity of `tb/dut` in `tb.vcd`, 10 ns to 30 ns,"])
    t.check("in the unit that suits it", re.findall(r"\| Now .*", re.sub(r" +", " ", got)), ["| Now | 0.735 mW | 0.735 mW | 0.991 nW |"])
    t.check("only that stretch written", re.findall(r"\(DURATION \d+\)", saif(t)), ["(DURATION 20)"])


def test_which_design(t):
    P = setup(t)
    checkpoint(t)
    script(t)
    b = t.blit(P + "/top.v", cwd=P)
    t.check("a design for each tool: asked", b.last("workdir:%s;buildsettle;command:Estimate power from activity;settle:20000;findwait;finddump" % P), "pick [] 2 : >build/post_route.dcp  (Vivado) syn/sta.tcl  (OpenSTA)")
    b("key:Down;key:Return;settle:20000;buildwait;resultswait")
    t.check("the one chosen", open(t.path("ran.txt")).read().split()[0], "sta")


def test_the_design_found(t):
    # The script itself, run by tclsh: the instance with the design's ports, not the testbench, which has them too.
    if not shutil.which("tclsh"):
        return t.skip("tclsh is not installed here")
    P = setup(t)
    script(t)
    b = t.blit(P + "/top.v", cwd=P)
    b("workdir:%s;buildsettle;%s" % (P, ESTIMATE))
    out = subprocess.run(["tclsh", t.path("run.tcl")], capture_output=True, text=True, env=dict(os.environ, REPORT=t.env["REPORT"])).stdout
    t.check("OpenSTA's: the script's files found from the project's folder, and read on after its exit", out.split("\n")[:4],
            ["liberty lib/cells.lib 1", "linked top", "blit: activity of tb/dut in tb.vcd, 0 ns to 40 ns", "read_saif -scope tb/dut activity.saif"])
    # A simulation of something else.
    t.write("proj/tb.vcd", VCD.replace(" clk ", " a ").replace(" rst ", " b ").replace(" led ", " c "))
    b(ESTIMATE)
    out = subprocess.run(["tclsh", t.path("run.tcl")], capture_output=True, text=True, env=dict(os.environ, REPORT=t.env["REPORT"])).stdout
    t.check("none with its ports: said", out.split("\n")[2], "ERROR: no instance in the simulation has this design's ports (0 of 3 at most): is it a simulation of this design?")


def test_what_is_missing(t):
    P = setup(t)
    ask = "workdir:%s;buildsettle;command:Estimate power from activity;settle:20000" % P
    t.check("no design built", t.once(ask, P + "/top.v", cwd=P)[-1],
            "blit: No built design to estimate the power of: a design checkpoint (.dcp), or a Tcl script that reads and links the design for OpenSTA (read_liberty, read_verilog, link_design)")
    checkpoint(t)
    subprocess.run(["sh", "-c", '. "$1/without.sh" && without "$2" vivado sta', "sh", t.here, t.path("none")], check=True)
    t.check("no Vivado", t.once(ask, P + "/top.v", cwd=P, env={"PATH": t.path("none")})[-1], "blit: vivado is not installed on %s: Vivado estimates the power of build/post_route.dcp" % t.machine)
    os.remove(P + "/tb.vcd")
    t.check("no simulation", t.once(ask, P + "/top.v", cwd=P)[-1], "blit: No simulation's waves (.vcd, .fst) or activity (.saif) in the project: run its simulation first")
    t.write("proj/run.saif", '(SAIFILE (SAIFVERSION "2.0") (DURATION 40) (INSTANCE tb (INSTANCE dut (NET (clk (T0 20) (T1 20) (TC 3)) (rst (T0 40) (T1 0) (TC 0)) (led (T0 40) (T1 0) (TC 0))))))\n')
    b = t.blit(P + "/top.v", cwd=P)
    got = re.sub(r" +", " ", "\n".join(b(ask + ";buildwait;resultswait;frame;docdump:60")))
    t.check("a simulator's own activity file, as it is", "With the activity of `tb/dut` in `run.saif`, which had" in got, True)
