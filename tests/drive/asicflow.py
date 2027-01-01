"""Chip flows (asicflow.cpp, asiclibrelane.cpp, asicorfs.cpp,
asicsiliconcompiler.cpp, appasicflow.cpp): LibreLane, OpenROAD-flow-scripts
and SiliconCompiler (which takes a design to an FPGA too) run as tasks, each
stage's result in the ASIC flow tab, a failing one opened at its cause, and
from a stage to its layout, its congestion and its timing paths.

The runs are tests/asicflow's: a small multiply-accumulate taken through
sky130A, nangate45 and an iCE40 by the real programs, cut down. Here a stand-in of each
program writes one of them out, so no process kit is needed.
"""

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = true\n"
SHOW = "command:Show the ASIC flow;asicflowwait;frame;"
WHY = "command:Go to why the ASIC flow failed;asicflowwait;frame;"
RUN = "buildrun:ASIC flow;buildwait;resultswait;asicflowwait;frame;"
DUMP = "asicflowwait;frame;asicflowdump"
PLAN = "floorplanwait;frame;floorplandump"

# Writes a bundle ("==> path", then the file) into a folder; {run} in its paths and logs is the run's own name.
UNPACK = r'''
def unpack(bundle, to, run=None, only=None):
    import gzip, os
    for part in ("\n" + open(bundle, encoding="utf-8").read()).split("\n==> ")[1:]:
        path, _, text = part.partition("\n")
        if only and not path.startswith(only):
            continue
        if run:
            text = text.replace("runs/try/", "runs/" + run + "/")
        os.makedirs(os.path.dirname(os.path.join(to, path)), exist_ok=True)
        with (gzip.open if path.endswith(".gz") else open)(os.path.join(to, path), "wt", encoding="utf-8") as f:
            f.write(text + "\n")
'''
LIBRELANE = """#!%s
import os, sys
%s
which = open("which").read().strip()
run = "RUN_" + str(len(os.listdir("runs")) if os.path.isdir("runs") else 0)
print("librelane " + " ".join(sys.argv[1:]), flush=True)
unpack(%r + "/librelane-" + which + ".txt", "runs/" + run, run)
sys.exit(2)
"""
ORFS = """#!%s
import os, shutil, sys
%s
print("flow " + " ".join(sys.argv[1:]) + " with " + os.environ.get("TOOLS", "nothing"), flush=True)
which = open("which").read().strip()
for d in ("logs", "results", "reports", "objects"):
    shutil.rmtree(d, ignore_errors=True)
if sys.argv[1] != "clean_all":
    unpack(%r + "/orfs-" + which + ".txt", ".")
sys.exit(0 if which == "done" else 2)
"""
SMAKE = """#!%s
import os, sys
%s
print("smake " + " ".join(sys.argv[1:]), flush=True)
which, job = open("which").read().split()
unpack(%r + "/siliconcompiler-" + which + ".txt", "build/mac/" + job)
sys.exit(0 if which in ("chip", "fpga") else 1)
"""
SCRIPT = """from siliconcompiler import %s


def build(density=40):
    project = %s(Mac())
    project.constraint.area.set_density(density)
    project.run()


def dense():
    build(density=98)
"""
SOURCE = "module mac (input clk, input [7:0] a, b, output reg [15:0] p);\n%salways @(posedge clk) p <= a * bb;\nendmodule\n"


def samples(t):
    return os.path.join(t.here, "asicflow")


def says(dump, *words):
    """The first line of a tab that has all these words."""
    return next((line.strip() for line in dump.split(" | ") if all(w in line for w in words)), "no such line")


def librelane(t, which):
    """A LibreLane design, and a librelane that writes out the run named in the file `which`."""
    t.init(INIT)
    t.write("bin/librelane", LIBRELANE % (sys.executable, UNPACK, samples(t)), 0o755)
    t.write("p/which", which)
    t.write("p/config.yaml", "DESIGN_NAME: mac\nVERILOG_FILES: dir::src/*.v\nCLOCK_PERIOD: 8\nFP_CORE_UTIL: 98\n")
    return t.write("p/src/mac.v", SOURCE % "\n"), {"PATH": t.path("bin") + os.pathsep + t.env["PATH"]}


def orfs(t, which):
    """An OpenROAD-flow-scripts design, and that flow's folder with a makefile that writes out the run."""
    t.tool("make")
    t.init(INIT)
    t.write("orfs/flow/run", ORFS % (sys.executable, UNPACK, samples(t)), 0o755)
    t.write("orfs/flow/Makefile", "finish:\n\t@$(FLOW_HOME)/run finish\n%:\n\t@$(FLOW_HOME)/run $@\n.PHONY: finish\n")
    t.write("orfs/env.sh", "export TOOLS=its-own-tools\n")
    t.write("p/which", which)
    t.write("p/config.mk", "export DESIGN_NAME = mac\nexport PLATFORM = nangate45\nexport VERILOG_FILES = ./rtl/mac.v\nexport CORE_UTILIZATION = 90\n")
    t.write("p/bad/mac.v", "module mult8;\n\n;\n")
    return t.write("p/rtl/mac.v", SOURCE % ""), {"FLOW_HOME": t.path("orfs/flow"), "OPENROAD_EXE": None}


def siliconcompiler(t, which, project="ASIC"):
    """A SiliconCompiler project, and a smake that writes out the run and into the job named in the file `which`."""
    t.init(INIT)
    t.write("bin/smake", SMAKE % (sys.executable, UNPACK, samples(t)), 0o755)
    t.write("p/which", which)
    t.write("p/make.py", SCRIPT % (project, project))
    t.write("p/mac.pcf", "set_io clk 35\n")
    with open(os.path.join(samples(t), "siliconcompiler-mac.v"), encoding="utf-8") as f:
        return t.write("p/mac.v", f.read()), {"PATH": t.path("bin") + os.pathsep + t.env["PATH"]}


def start(t, file, env):
    b = t.blit(file, cwd=t.path("p"), size="1500x900", env=env)
    b("workdir:%s;buildsettle" % t.path("p"))
    return b


def test_failing_timing(t):
    """LibreLane's task: the run fails at a check, its tab is on that stage; Enter goes to the paths that fail, by the sources' names, and they are drawn on the layout."""
    b = start(t, *librelane(t, "timing"))
    said = b.last(RUN + "toastdump")
    t.check("the failure, said with a way to it", "LibreLane failed at 72 SetupViolations: 28 setup violations, the worst -0.915 ns [Show why]" in said, True)
    out = b.last(SHOW + "asicflowdump")
    t.check("the run", out.split(" | ")[:3], ["ASIC flow: mac", "LibreLane \u00b7 mac on sky130A \u00b7 run RUN_0", "failed at 72 SetupViolations: 28 setup violations, the worst -0.915 ns"])
    t.check("a stage's result", says(out, " Floorplan ", "OpenROAD").split(), "\u25b8 \u2713 13 Floorplan OpenROAD 1.0 s 45% used".split())
    t.check("the failed one", says(out, "SetupViolations", "Checker")[:3], "\u25be \u2717")
    t.check("where Enter goes", says(out, "Enter: "), "Enter: the paths that fail setup, found by 55 STAPostPNR")
    paths = b.last("key:Return;frame;timingdump")
    t.check("Enter: the paths of the stage that measured them", paths.split(" | ")[0], "Timing: mac, 55 STAPostPNR")
    t.check("the worst, by its register in the sources", "-0.915" in paths and "p (_1310_/D)" in paths, True)
    plan = b.last("vim:3G;key:g;key:f;" + PLAN)
    t.check("g f: on the layout", (plan.split(" | ")[0], "1 of " in plan and "-0.915 ns" in plan), ("Floorplan: mac.def", True))
    t.check("the command, from anywhere", b.last("open:%s;frame;" % t.path("p/src/mac.v") + WHY + "timingdump").split(" | ")[0], "Timing: mac, 55 STAPostPNR")


def test_to_the_line(t):
    """A failure in the sources opens at its line, one of a setting at the setting, though a later check reported it."""
    b = start(t, *librelane(t, "lint"))
    b(RUN)
    said = b.last("toastclick;asicflowwait;frame;statusdump")
    t.check("the message's button: the source's line", "mac.v" in said and " Ln 3," in said, True)
    t.write("p/which", "dense")
    b(SHOW)
    out = b.last(RUN + "asicflowwait:GlobalPlacementSkipIO;asicflowdump")
    t.check("the next run, in the same tab", says(out, "failed at"), "failed at 24 GlobalPlacementSkipIO: Utilization 118.182 % exceeds 100%.")
    said = b.last("key:Return;frame;statusdump")
    t.check("Enter on it: the setting's line", "config.yaml" in said and " Ln 4," in said, True)
    b(SHOW)
    t.check("[: the run before", says(b.last("key:[;" + DUMP), "run RUN_"), "LibreLane \u00b7 mac on sky130A \u00b7 run RUN_0 (2 of 2)")
    t.check("]: back", says(b.last("key:];" + DUMP), "run RUN_"), "LibreLane \u00b7 mac on sky130A \u00b7 run RUN_1 (1 of 2)")


def test_stages(t):
    """From a stage: its files and numbers, its layout, the router's plan as congestion, its log; F8 through what is wrong."""
    b = start(t, *librelane(t, "timing"))
    b(RUN + SHOW)
    out = b.last("key:g;key:g;key:shift+F8;frame;asicflowdump")
    t.check("Shift+F8 from the top: the last wrong one, opened", says(out, "\u25be", "Checker")[:7], "\u25be \u2717 72 ")
    line = 1 + b.last("asicflowdump").split(" | ")[1:].index(next(x for x in b.last("asicflowdump").split(" | ")[1:] if " GlobalRouting " in x))
    out = b.last("vim:%dG;key:Return;frame;asicflowdump" % line)
    t.check("Enter on a stage: what it left", says(out, "layout ", "mac.def"), "layout      39-openroad-globalrouting/mac.def")
    plan = b.last("vim:%dG;key:c;" % line + PLAN).split(" | ")
    t.check("c: the plan of its wires, by how full", (plan[0], plan[2]), ("Floorplan: mac.def", "congestion"))
    t.check("the kit and the size", plan[1], "LibreLane sky130A, 118 \u00d7 128 \u00b5m 17x18")
    t.check("f: by module", b.last(SHOW + "vim:%dG;key:f;" % line + PLAN).split(" | ")[2], "modules")
    t.check("t: nothing timed by then, said", "No timing report by then" in b.last(SHOW + "vim:%dG;key:t;frame;toastdump" % line), True)
    t.check("t further on", b.last(SHOW + "vim:G;key:t;frame;timingdump").split(" | ")[0], "Timing: mac, 55 STAPostPNR")
    t.check("o: its log", "openroad-globalrouting.log" in b.last(SHOW + "vim:%dG;key:o;frame;statusdump" % line), True)


def test_openroad_flow_scripts(t):
    """The other program's: its tasks with its own tools, a run that went well, its floorplan by module, and one with a module missing."""
    b = start(t, *orfs(t, "done"))
    b(RUN)
    out = b.last(SHOW + "asicflowdump")
    t.check("the run", (out.split(" | ")[1], out.split(" | ")[2][:8]), ("OpenROAD-flow-scripts \u00b7 mac on nangate45 \u00b7 run nangate45/mac/base", "done in "))
    t.check("a stage's result", says(out, "Detailed routing").split()[2:], "5_2 Detailed routing OpenROAD 12 s 3.8 mm of wire \u00b7 no routing errors".split())
    plan = b.last("command:Show the floorplan;" + PLAN)
    t.check("the floorplan, of the last run", (plan.split(" | ")[0], " u_mult " in " " + plan.replace("|", " ")), ("Floorplan: 6_final.def", True))
    t.check("the congestion", b.last("command:Show the routing congestion;" + PLAN).split(" | ")[2], "congestion")
    t.check("the timing paths, of its report", "u_mult.p[14]" in b.last("command:Show the timing paths;frame;timingdump"), True)
    t.check("nothing failed: said", "last run did not fail" in b.last(WHY + "toastdump"), True)
    t.write("p/which", "syntax")
    b(RUN)
    said = b.last(WHY + "statusdump")
    t.check("yosys's error: its line", "bad" in said and " Ln 3," in said, True)
    out = b.last(SHOW + "asicflowdump")
    t.check("what it did not come to", says(out, "Routing").split()[-2:], ["not", "reached"])


def test_database(t):
    """OpenROAD's own database, where a stage wrote nothing else, read by OpenROAD; without it, that is said."""
    file, env = orfs(t, "dense")
    b = start(t, file, env)
    b(RUN)
    said = b.last(SHOW + "key:f;floorplanwait;frame;toastdump")
    t.check("no OpenROAD: named", "OpenROAD" in said and "is not on" in said, True)
    b.close()
    t.write("bin/or", "#!%s\nimport os, re, sys\nassert 'write_def' in open(sys.argv[-1]).read()\ns = open(%r, encoding='utf-8').read()\n"
            "open(os.environ['BLIT_DEF'], 'w').write(re.search(r'==> \\S*6_final.def\\n(.*?)\\n==> ', s, re.S)[1])\n" % (sys.executable, os.path.join(samples(t), "orfs-done.txt")), 0o755)
    b = start(t, file, dict(env, OPENROAD_EXE=t.path("bin/or")))
    plan = b.last(SHOW + "key:f;" + PLAN)
    t.check("read by OpenROAD", plan.split(" | ")[0].endswith(".odb") and "u_mult" in plan, True)


def test_siliconcompiler_chip(t):
    """SiliconCompiler's: a task for each function of its make.py, a chip done with its layout, congestion and paths, then one too dense, at its setting."""
    b = start(t, *siliconcompiler(t, "chip job0"))
    b("buildrun:ASIC flow: make.py, build;buildwait;resultswait;asicflowwait;frame;")
    out = b.last(SHOW + "asicflowdump")
    t.check("the run", (out.split(" | ")[1], out.split(" | ")[2][:8]), ("SiliconCompiler \u00b7 mac on skywater130 \u00b7 run job0", "done in "))
    t.check("a stage's result", says(out, " route.detailed ", "OpenROAD").split()[2:], "19 route.detailed OpenROAD 1 min 3 s setup -8.182 ns \u00b7 hold +0.324 ns \u00b7 473.4 \u00b5W \u00b7 7.2 mm of wire".split())
    plan = b.last("command:Show the floorplan;" + PLAN).split(" | ")
    t.check("its layout, packed as it is", plan[:2], ["Floorplan: mac.def.gz", "SiliconCompiler skywater130, 96 \u00d7 96 \u00b5m 18x18"])
    t.check("the congestion", b.last("command:Show the routing congestion;" + PLAN).split(" | ")[2], "congestion")
    paths = b.last(SHOW + "vim:G;key:t;frame;timingdump")
    t.check("the timing paths", (paths.split(" | ")[0], "acc[1]" in says(paths, "-7.790")), ("Timing: mac, 23 write.views", True))
    t.write("p/which", "dense job1")
    b("buildrun:ASIC flow: make.py, dense;buildwait;resultswait;asicflowwait;frame;")
    out = b.last(SHOW + "asicflowdump")
    t.check("the next job, too dense", out.split(" | ")[1:3], ["SiliconCompiler \u00b7 mac on skywater130 \u00b7 run job1 (1 of 2)", "failed at 9 floorplan.pin_placement: Utilization 113.018 % exceeds 100%."])
    said = b.last(WHY + "statusdump")
    t.check("why: the script's setting", "make.py" in said and " Ln 6," in said, True)
    t.check("[: the job before", says(b.last(SHOW + "key:[;" + DUMP), "run job"), "SiliconCompiler \u00b7 mac on skywater130 \u00b7 run job0 (2 of 2)")


def test_siliconcompiler_fpga(t):
    """The same flow's for an FPGA, in the same views: its paths and floorplan, one slower than asked for, one with a pin left out."""
    b = start(t, *siliconcompiler(t, "fpga easy", "FPGA"))
    b("buildrun:FPGA flow: make.py, build;buildwait;resultswait;asicflowwait;frame;")
    out = b.last(SHOW + "asicflowdump")
    t.check("the run", (out.split(" | ")[1], out.split(" | ")[2][:8]), ("SiliconCompiler \u00b7 mac on ice40up5k-sg48 \u00b7 run easy", "done in "))
    t.check("its place and route", says(out, " apr ", "nextpnr").split()[2:], "3 apr nextpnr 0.4 s 53 cells \u00b7 1% used \u00b7 setup +65.574 ns".split())
    t.check("its floorplan", b.last("command:Show the floorplan;" + PLAN).split(" | ")[:2], ["Floorplan: mac.placed.json", "nextpnr up5k 26x32"])
    t.write("p/which", "fpga-slow fast")
    b("buildrun:FPGA flow: make.py, build;buildwait;resultswait;asicflowwait;frame;")
    out = b.last(SHOW + "asicflowdump")
    t.check("the next job, too slow", out.split(" | ")[1:3], ["SiliconCompiler \u00b7 mac on ice40up5k-sg48 \u00b7 run fast (1 of 2)", "failed at 3 apr: Max frequency for clock 'clk$SB_IO_IN_$glb_clk': 56.31 MHz (FAIL at 200.00 MHz)"])
    paths = b.last(WHY + "timingdump")
    t.check("why: the paths that fail", (paths.split(" | ")[0], paths.split(" | ")[2], "a_q" in says(paths, "-12.760")), ("Timing: mac, 3 apr", "Setup \u00b7 3 paths, 1 failing", True))
    t.check("those from no clock and to none: no slack, after it", [l.split()[1] == "?" for l in paths.split(" | ") if " level" in l], [False, True, True])
    t.check("g f: on the floorplan", "path 1 of 3 \u00b7 -12.760 ns, fails: a_q" in b.last("vim:3G;key:g;key:f;" + PLAN), True)
    said = b.last("key:Escape;key:/;frame;text:a_q_SB_DFFSR_Q_1_DFFLC;key:Return;frame;key:Return;frame;statusdump")
    t.check("Enter on a cell: the source, not the flow's copy of it", "mac.v" in said and " Ln 15," in said, True)
    t.write("p/which", "fpga-pins fast")
    b("buildrun:FPGA flow: make.py, build;buildwait;resultswait;asicflowwait;frame;")
    t.check("a pin left out: the constraints", "mac.pcf" in b.last(WHY + "statusdump"), True)


def test_missing(t):
    """No run, no program: each said, with the rest as it was."""
    t.init(INIT)
    t.write("p/config.yaml", "DESIGN_NAME: mac\nVERILOG_FILES: dir::src/*.v\n")
    t.write("sc/make.py", SCRIPT % ("ASIC", "ASIC"))
    b = start(t, t.write("p/src/mac.v", SOURCE % ""), {"PATH": "/usr/bin:/bin", "FLOW_HOME": None})
    t.check("no run", "No chip flow's run here: run one from the Build tab (LibreLane, OpenROAD-flow-scripts or SiliconCompiler)" in b.last(SHOW + "toastdump"), True)
    t.check("no program", "LibreLane is not installed" in b.last("buildrun:ASIC flow;frame;buildwait;toastdump"), True)
    b("workdir:%s;buildsettle" % t.path("sc"))
    t.check("nor the other", "SiliconCompiler is not installed" in b.last("buildrun:ASIC flow: make.py, build;frame;buildwait;toastdump"), True)


if __name__ == "__main__":
    drive.main(globals())
