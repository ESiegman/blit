"""An HLS schedule drawn (src/app/apphls.cpp, src/editor/hlsschedule.hpp):
which cycle each operation of a C++ loop is in and what holds it back, from
what Vitis HLS and Bambu left of a run; opened on the line the cursor is on,
Enter to a line or into the function a call runs, the newest run of either
tool, and what is not there named. The reports are tests/hls/schedule's,
written by hand in each tool's layout: neither tool is run.
"""

import os
import re
import shutil

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
SHOW = "command:Show the HLS schedule;diagramwait;frame"
DUMP = ";diagramwait;frame;diagramtab"


def project(t, name, *tools):
    """A project with these tools' runs in it, the last one the newest: its folder."""
    t.init(INIT)
    d = t.path(name)
    t.write(name + "/.clangd", "CompileFlags: {}\n")  # (else its lack is said, whenever that is found)
    for n, tool in enumerate(tools):
        at = os.path.join(d, tool)
        shutil.copytree(os.path.join(t.here, "hls", "schedule", tool), at)
        for folder, _, files in os.walk(at):
            for f in files:
                os.utime(os.path.join(folder, f), (1_700_000_000 + 100 * n,) * 2)
    return d


def open_at(t, d, f):
    b = t.blit(os.path.join(d, f), cwd=d, env={"BLIT_INIT": t.write("plain.lua", INIT)})
    b("workdir:" + d + ";frame")
    return b


def chosen(out):
    """The chosen row: its name, its cycles, why it starts no sooner."""
    return [" \u00b7 ".join(l[2:].split(" \u00b7 ")[:3]) for l in out if l.startswith("> ")]


def tab(out):
    return next((l for l in out if l.startswith("tab ")), "none")


def shown(out):
    """The diagram in front: which, and the loops in it with what keeps their passes apart."""
    out = [l for l in out if re.match(r"diagram \d|\| (loop|limit)\t", l)]
    return [l if l.startswith("diagram ") else " \u00b7 ".join(l.split("\t")[7:]) if l.startswith("| loop") else l.split("\t")[3] for l in out]


def test_vitis_hls(t):
    """From a line of the C++: its operation chosen, in the function that has it; to the source; up; into a call."""
    d = project(t, "p", "vitis")
    b = open_at(t, d, "vitis/src/fir.cpp")
    out = b("vim:8G;" + SHOW + ";diagramtab")
    t.check("the tab", tab(out), "tab HLS schedule: fir")
    t.check("the line's operation, in the function it is in", chosen(out), ["o4: x_load (load) \u00b7 cycles 1 to 2 \u00b7 starts with the pass"])
    t.check("its loop, and what keeps the passes apart", shown(out), [
        "diagram 2 of 2 fir_Pipeline_MAC",
        "MAC \u00b7 fir.cpp:6 \u00b7 II 4 (1 wanted) \u00b7 9 cycles a pass \u00b7 128 passes \u00b7 516 cycles in all",
        "acc_load must wait for store_ln8 of the pass before, through acc (Vitis HLS)",
        "add (cycle 6) needs store_ln8 from the pass before (cycle 9): 4 cycles apart"])
    t.check("every operation with its line", [l.split("(")[-1] for l in out if re.match(r"[> ] o7: ", l)], ["fir.cpp:8)"])
    t.check("down to the sum", chosen(b("key:j;key:j;key:j;key:j" + DUMP)), ["o8: add (fadd) \u00b7 cycles 6 to 9 \u00b7 mul ends 2.32 ns into its cycle: 2.34 ns more is past the 3.65 ns there is"])
    t.check("Enter goes to its line", b("key:Return;docdump")[-1].replace("|", ""), ">         acc += x[i] * c[i];")
    out = b(SHOW + ";key:BackSpace" + DUMP)
    t.check("up to what calls it", shown(out)[0], "diagram 1 of 2 fir")
    t.check("a loop short of a port", shown(out)[1:], ["SMOOTH \u00b7 fir.cpp:11 \u00b7 II 3 (1 wanted) \u00b7 3 cycles a pass \u00b7 62 passes \u00b7 186 cycles in all", "h has too few ports for the loads of one pass (Vitis HLS)"])
    t.check("into the call", shown(b("key:g;key:g;key:Return" + DUMP))[0], "diagram 2 of 2 fir_Pipeline_MAC")


def test_loops_table(t):
    """Bambu's run, which has no report: its loops as a page, that as a table, Enter to the C line."""
    d = project(t, "p", "bambu")
    b = open_at(t, d, "bambu/dot.c")
    out = b("command:Show the HLS report;diagramwait;frame;vim:/at line 3;key:Return;key:Return;tablewait;frame;tabledump")
    t.check("titled by the run, its loop", (out[-1].split(" 1 rows")[0], "1:at line 3,dot," in out[-1]), ("HLS: dot \u00b7 Loops", True))
    t.check("sorted: by its pass's cycles, as the graphs say no latency", "| sorted Cycles of a pass down |" in out[-1], True)
    t.check("Enter: the loop in the C", "dot.c | Ln 3," in b("key:Return;frame;statusdump")[-1], True)


def test_without_the_log(t):
    """Vitis HLS's log gone: said, and the reasons are the schedule's own."""
    d = project(t, "p", "vitis")
    os.remove(os.path.join(d, "vitis/hls/hls/hls.log"))
    out = open_at(t, d, "vitis/src/fir.cpp")("vim:13G;" + SHOW + ";diagramtab")
    t.check("what is missing", [l for l in out if l.startswith("The run's log")], ["The run's log was not found: what Vitis HLS said of the loops that missed their interval is not here."])
    t.check("the ports counted", shown(out)[-1], "h is used 3 times a pass through one port")


def test_bambu(t):
    """Bambu's run in the same view, the newer of two tools'; its lines worked out from the source."""
    d = project(t, "p", "vitis", "bambu")
    b = open_at(t, d, "bambu/dot.c")
    out = b("vim:4G;" + SHOW + ";diagramtab")
    t.check("the newest run", tab(out), "tab HLS schedule: dot")
    t.check("the line's operation", chosen(out), ["o1: load _33613 (load) \u00b7 cycles 2 to 3 \u00b7 starts with the pass"])
    t.check("its loop", shown(out), ["diagram 1 of 1 dot", "at line 3 \u00b7 ~dot.c:3 \u00b7 II 2 (1 wanted) \u00b7 4 cycles a pass", "MEMORY_CTRL_1-1 is needed 2 times a pass, and there is one"])
    t.check("the lines said to be worked out", any(l.startswith("Bambu's graphs name no line of the source") for l in out), True)
    t.check("the load after waits for the memory", chosen(b("key:j;key:j;key:j" + DUMP)), ["o2: load _33615 (load) \u00b7 cycles 3 to 4 \u00b7 shares its unit (MEMORY_CTRL_1-1) with load _33613"])
    os.utime(os.path.join(d, "vitis/hls/hls/syn/report/csynth.rpt"))
    t.check("the other tool run again: its schedule", tab(b(SHOW + ";diagramtab")), "tab HLS schedule: fir")


def test_what_is_missing(t):
    """No run, and a run whose schedule is gone: how to have one."""
    d = project(t, "p")
    f = t.write("p/a.cpp", "int a() { return 1; }\n")
    b = open_at(t, d, f)
    t.check("no run of any tool", b.one(SHOW).count("No HLS schedule here yet: Vitis HLS: run HLS synthesis; Bambu: run bambu with --print-dot -v4, its output kept in a .log file"), 1)
    shutil.copytree(os.path.join(t.here, "hls", "schedule", "vitis"), os.path.join(d, "vitis"))
    shutil.rmtree(os.path.join(d, "vitis/hls/hls/.autopilot"))
    t.check("its schedule gone", "no schedule in Vitis HLS's reports (.verbose.sched.rpt)" in b.one(SHOW), True)
