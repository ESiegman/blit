"""A build's problems from more than the built-in kinds: init.lua's own
patterns (blit.build.matcher, the manual's for Questa, Xcelium and UVM
taken from the manual itself) and which a task names (problems = ...);
a run that failed with none; and problems read from a file (SARIF, GCC's
JSON diagnostics, a log).
"""

import json
import os
import re
import shutil
import subprocess

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"


def setup(t):
    t.env["HOME"] = t.path("home")
    os.makedirs(t.path("home"), exist_ok=True)


def run(t, folder, script, init=None, env=None):
    """The last line the run printed, the test's folder written ~. init, if
    given, is the init.lua (a path) for this run only."""
    e = dict(env or {})
    if init:
        e["BLIT_INIT"] = init
    out = t.once("workdir:%s;frame;%s" % (folder, script), size="1000x700", env=e)
    return out[-1].replace(t.dir, "~") if out else ""


def lines(t, script, *files, init=None, env=None):
    """Every line a run printed (no workdir: the script says), the test's folder written ~."""
    e = dict(env or {})
    if init:
        e["BLIT_INIT"] = init
    return [l.replace(t.dir, "~") for l in t.once(script, *files, size="1000x700", env=e)]


def hdl(t):
    """The manual's patterns for the commercial simulators, as it has them
    (sims.lua), and what each prints, in the shapes their documentation
    gives (hdl/): neither Questa, Xcelium nor a UVM library is on the
    machines these tests run on, so these lines are not any simulator's
    real output."""
    setup(t)
    with open(os.path.join(t.here, "..", "docs", "build-and-test.md")) as f:
        manual = f.read().split("\n")
    section, on = [], False
    for l in manual:
        if l.startswith("-- Questa and ModelSim:"):
            on = True
        if on:
            if l == "```":
                break
            section.append(l)
    sims = INIT + "".join(l + "\n" for l in section)
    t.write("sims.lua", sims)
    t.check("the manual's patterns for the simulators were found", 'blit.build.matcher("uvm"' in sims, True)
    H = "hdl/"
    t.write(H + "tb.sv", "module tb;\n  logic a;\n  assign a = nope;\n  logic x;\n  logic x;\nendmodule\n")
    t.write(
        H + "questa.sh",
        r"""printf -- '-- Compiling module tb\n'
printf "** Error: tb.sv(3): (vlog-2730) Undefined variable: 'nope'.\n"
printf "** Error (suppressible): tb.sv(5): (vlog-2388) 'x' already declared in this scope (tb).\n"
printf "** Warning: tb.sv(4): (vlog-2623) Undefined variable: 'w'.\n"
printf '** Note: (vlog-2286) Using implicit +incdir+/opt/questa/verilog_src/uvm-1.2/src from import uvm_pkg\n'
printf 'Errors: 2, Warnings: 1\n'
exit 2
""",
    )
    t.write(
        H + "vsim.sh",
        r"""printf '# ** Note: (vsim-3812) Design is being optimized...\n'
printf '# ** Warning: (vsim-3015) [PCDPC] - Port size (1) does not match connection size (4) for port '"'"'a'"'"'.\n'
printf '#    Time: 0 ps  Iteration: 0  Instance: /tb/dut File: ./tb.sv Line: 2\n'
printf '# ** Error: Assertion error.\n'
printf '#    Time: 50 ns Started: 50 ns  Scope: tb.a1 File: tb.sv Line: 6 Expr: a==1\n'
printf '# ** Error: tb.sv(3): (vlog-2730) Undefined variable: '"'"'nope'"'"'.\n'
printf '# ** Error: lost its place\n'
printf '# End time: 12:00:00 on Nov 21,2026, Elapsed time: 0:00:01\n'
printf '# ** Fatal: (vsim-3421) Value 9 for idx is out of range [0:3].\n'
printf '#    Time: 10 ns  Iteration: 0  Process: /tb/p File: tb.sv Line: 4\n'
exit 1
""",
    )
    t.write(
        H + "xcelium.sh",
        r"""printf "xmvlog: *E,UNDIDN (./tb.sv,3|13): 'nope': undeclared identifier [12.5(IEEE)].\n"
printf 'xmelab: *W,CUVWSP (./tb.sv,2|8): 1 output port was not connected:\n'
printf 'xmelab: *N,SPDUSD (./tb.sv,1|7): Include directory ./inc given but not used.\n'
printf 'xmsim: *E,ASRTST (./tb.sv,6): (time 50 NS) Assertion tb.a1 has failed\n'
exit 1
""",
    )
    t.write(
        H + "uvm.sh",
        r"""printf 'UVM_INFO @ 0: reporter [RNTST] Running test my_test...\n'
printf 'UVM_INFO ./tb.sv(1) @ 10: uvm_test_top [TRACE] not a problem\n'
printf 'UVM_WARNING ./tb.sv(4) @ 50: uvm_test_top [CFG] no config for x\n'
printf '# UVM_ERROR ./tb.sv(5) @ 100: uvm_test_top.env.sb [SCBD] mismatch: got 3, expected 4\n'
printf 'UVM_FATAL ./tb.sv(6) @ 200: uvm_test_top [TIMEOUT] watchdog expired\n'
printf -- '--- UVM Report Summary ---\nUVM_ERROR :    1\nUVM_FATAL :    1\n'
exit 1
""",
    )
    t.write(
        H + "mixed.sh",
        r"""printf "** Error: tb.sv(3): (vlog-2730) Undefined variable: 'nope'.\n"
printf 'UVM_ERROR ./tb.sv(5) @ 100: uvm_test_top [SCBD] mismatch\n'
printf 'tb.sv:2:1: error: a compiler'"'"'s\n'
exit 1
""",
    )
    t.write(H + "Makefile", "questa:\n\tsh questa.sh\nvsim:\n\tsh vsim.sh\nxcelium:\n\tsh xcelium.sh\nuvm:\n\tsh uvm.sh\nmixed:\n\tsh mixed.sh\n")
    return t.path("hdl"), t.path("sims.lua")


def test_the_simulators(t):
    H, sims = hdl(t)
    got = run(t, H, "buildrun:make questa;buildwait;problemsdump", init=sims)
    t.check(
        "Questa's compiler: errors and warnings at their lines, its notes not",
        got,
        "button: ▶ make questa · 2 errors | make questa 3 · failed (exit 2) | file tb.sv | >E 3 (vlog-2730) Undefined variable: 'nope'. | E 5 (vlog-2388) 'x' already declared in this scope (tb). | W 4 (vlog-2623) Undefined variable: 'w'.",
    )
    got = run(t, H, "buildrun:make vsim;buildwait;buildproblemsdump", init=sims)
    t.check(
        "vsim's transcript: a message and its place on the line under it; one with none is no problem",
        got,
        "W ~/hdl/tb.sv:2 (vsim-3015) [PCDPC] - Port size (1) does not match connection size (4) for port 'a'. | E ~/hdl/tb.sv:6 Assertion error. | E ~/hdl/tb.sv:3 (vlog-2730) Undefined variable: 'nope'. | E ~/hdl/tb.sv:4 (vsim-3421) Value 9 for idx is out of range [0:3].",
    )
    got = run(t, H, "buildrun:make xcelium;buildwait;buildproblemsdump", init=sims)
    t.check(
        "Xcelium: its code, a column when it gives one, its notes not",
        got,
        "E ~/hdl/tb.sv:3:13 [UNDIDN] 'nope': undeclared identifier [12.5(IEEE)]. | W ~/hdl/tb.sv:2:8 [CUVWSP] 1 output port was not connected: | E ~/hdl/tb.sv:6 [ASRTST] (time 50 NS) Assertion tb.a1 has failed",
    )
    got = run(t, H, "buildrun:make uvm;buildwait;buildproblemsdump", init=sims)
    t.check("UVM: its id as the code, UVM_INFO and the summary not", got, "W ~/hdl/tb.sv:4 [CFG] no config for x | E ~/hdl/tb.sv:5 [SCBD] mismatch: got 3, expected 4 | E ~/hdl/tb.sv:6 [TIMEOUT] watchdog expired")
    got = run(t, H, "buildrun:make uvm;buildwait;key:F8;frame;statusdump", init=sims)
    got = got[: got.rfind(" LF ")] if " LF " in got else got  # (not the file's language)
    t.check("F8 goes to them: the first error first", got, "NORMAL tb.sv | × 2 ▲ 1 Ln 5, Col 1 Spaces: 2")


def test_which_a_task_reads_with(t):
    # Which a task's output is read with: all of them, those it names, or none.
    H, sims = hdl(t)
    with open(sims) as f:
        named = t.write(
            "named.lua",
            f.read()
            + """blit.build.add("Sim", {detect = "tb.sv", tasks = {
  {name = "all", cmd = "sh mixed.sh"},
  {name = "uvm only", cmd = "sh mixed.sh", problems = {"uvm"}},
  {name = "none", cmd = "sh mixed.sh", problems = "none"},
  {name = "unknown", cmd = "sh mixed.sh", problems = {"vcs"}},
}})
""",
        )
    got = run(t, H, "buildrun:all;buildwait;buildproblemsdump", init=named)
    t.check("a task that names none: all of init.lua's, and the built-in kinds", got, "E ~/hdl/tb.sv:3 (vlog-2730) Undefined variable: 'nope'. | E ~/hdl/tb.sv:5 [SCBD] mismatch | E ~/hdl/tb.sv:2:1 a compiler's")
    got = run(t, H, "buildrun:uvm only;buildwait;buildproblemsdump", init=named)
    t.check('problems = {"uvm"}: that one alone of init.lua\'s', got, "E ~/hdl/tb.sv:5 [SCBD] mismatch | E ~/hdl/tb.sv:2:1 a compiler's")
    got = run(t, H, "buildrun:none;buildwait;buildproblemsdump", init=named)
    t.check('problems = "none": nothing in its output', got, "none")
    out = lines(t, "workdir:%s;frame;buildrun:unknown;buildwait;buildproblemsdump" % H, init=named)
    got = "".join(l + "/" for l in out[-2:])
    t.check("a name init.lua has no pattern for: said", got, "blit: No pattern called vcs (blit.build.matcher)/E ~/hdl/tb.sv:2:1 a compiler's/")
    # A run configuration names them as a task does.
    t.write("hdl/.blit/run.json", '{"configurations": [{"name": "sim", "program": "/bin/sh", "args": ["uvm.sh"], "problems": ["questa"]}]}\n')
    got = run(t, H, "buildrun:sim;buildwait;buildproblemsdump", init=sims)
    t.check('.blit/run.json\'s "problems": a list', got, "none")
    got = run(t, H, "buildrun:Run: sim;buildwait;builddump", init=sims)
    if "(last: 1)" in got:
        got = "ran"
    t.check("(and it ran)", got, "ran")
    shutil.rmtree(t.path("hdl/.blit"))


def test_a_pattern_that_is_not_one(t):
    # What init.lua is told when a pattern is not one.
    H, _ = hdl(t)

    def bad(args):
        lua = t.write("bad.lua", INIT + "print(select(2, pcall(blit.build.matcher, %s)))\n" % args)
        return run(t, H, "frame", init=lua)

    t.check("a pattern that is not one", bad('"x", {pattern = "(%a+"}'), 'blit: bad.lua:3: blit.build.matcher("x"): its pattern is not one: a ( is not closed')
    t.check("a capture it does not have", bad('"x", {pattern = "(%a+): (%d+)", file = 1, line = 3}'), 'blit: bad.lua:3: blit.build.matcher("x"): line is the number of one of its 2 captures')
    t.check("no file", bad('"x", {pattern = "(%a+): (%d+)", line = 2}'), 'blit: bad.lua:3: blit.build.matcher("x"): file is a capture\'s number, or a file\'s name')
    t.check("a severity that is neither", bad('"x", {pattern = "(%a+)", file = "a.c", severity = "loud"}'), 'blit: bad.lua:3: blit.build.matcher("x"): severity is "error" or "warning", or a capture\'s number')
    t.check("a next pattern that is not one", bad('"x", {pattern = "(%a+)", file = 1, next = {pattern = "%b()"}}'), 'blit: bad.lua:3: blit.build.matcher("x"): next: its pattern is not one: %b and %f are not supported')


def test_a_fixed_file(t):
    # A tool that names no file, and one a pattern gives for a fixed file.
    H, _ = hdl(t)
    fixed = t.write(
        "fixed.lua",
        INIT
        + """blit.build.matcher("qsb", {pattern = "^ERROR: :(%d+): (.*)$", file = "shader.frag", line = 1, message = 2})
blit.build.matcher("lint", {pattern = "^lint (%d+) (.*)$", file = "tb.sv", severity = "warning", line = 1})
""",
    )
    t.write("hdl/shader.frag", "void main() {}\n")
    with open(t.path("hdl/Makefile"), "a") as f:
        f.write("fixed:\n\t@printf \"ERROR: :1: 'x' : undeclared identifier\\nlint 2 a long line\\n\"; exit 1\n")
    got = run(t, H, "buildrun:make fixed;buildwait;buildproblemsdump", init=fixed)
    t.check("file and severity given, and no message: the line", got, "E ~/hdl/shader.frag:1 'x' : undeclared identifier | W ~/hdl/tb.sv:2 lint 2 a long line")


def failing(t):
    setup(t)
    t.write("fail/a.c", "int a;\n")
    t.write(
        "fail/Makefile",
        'quiet:\n\t@echo linking; exit 3\nwarned:\n\t@echo "a.c:1:5: warning: unused"; exit 1\nfine:\n\t@echo "a.c:1:5: warning: unused"\nerrs:\n\t@echo "a.c:1:5: error: bad"; exit 1\n',
    )
    return t.path("fail")


def test_failed_with_none(t):
    # A run that fails with no error in its output says so (the Run button,
    # the Problems tab, F8), never "No problems" under a red button.
    F = failing(t)
    got = run(t, F, "buildrun:make quiet;buildwait;problemsdump")
    t.check("failed, nothing found: the Run button and the Problems tab say so", got, "button: ▶ make quiet · failed (exit 2) | make quiet · failed (exit 2) | no problem found in its output")
    out = t.once("workdir:%s;frame;buildrun:make quiet;buildwait;key:F8" % F, size="1000x700")
    t.check("and F8", out[-1] if out else "", "blit: make quiet failed with exit code 2: no problem found in its output")
    got = run(t, F, "buildrun:make warned;buildwait;problemsdump")
    t.check("failed with warnings alone: the button says it failed, and how many", got, "button: ▶ make warned · failed (exit 2), 1 warning | make warned 1 · failed (exit 2) | no error found in its output | file a.c | >W 1:5 unused")
    got = run(t, F, "buildrun:make fine;buildwait;problemsdump")
    t.check("warnings, and it went well: as before", got, "button: ▶ make fine · 1 warning | make fine 1 · done | file a.c | >W 1:5 unused")
    got = run(t, F, "buildrun:make errs;buildwait;problemsdump")
    t.check("failed with errors: they say it", got, "button: ▶ make errs · 1 error | make errs 1 · failed (exit 2) | file a.c | >E 1:5 bad")
    got = run(t, F, "buildrun:make quiet;buildwait;buildrun:make fine;buildwait;problemsdump")
    t.check("the next run starts afresh", got, "button: ▶ make fine · 1 warning | make fine 1 · done | file a.c | >W 1:5 unused")


def test_not_installed(t):
    # A run whose program is not installed: which, and on which machine, said
    # where it would be (the Run button, the Problems tab, F8, its row), not
    # the exit code the shell gave (127). (The user's shell here is one that
    # keeps the PATH it is given, where a login shell may set it again.)
    F = failing(t)
    cmake = t.write("cmake.lua", INIT + 'blit.build.add("Here", {detect = "a.c", tasks = {"cmake --build build"}})\n')
    plainsh = t.write("plainsh", '#!/bin/sh\nshift\nexec /bin/sh -c "$@"\n', 0o755)
    without = t.path("without-cmake")
    subprocess.run(["sh", "-c", '. "$1/without.sh" && without "$2" cmake', "sh", t.here, without], check=True)
    env = {"PATH": without, "SHELL": plainsh}
    got = run(t, F, "buildrun:cmake --build build;buildwait;problemsdump", init=cmake, env=env)
    t.check(
        "not installed: the Run button and the Problems tab say which",
        got,
        "button: ▶ cmake --build build · failed (cmake is not installed) | cmake --build build · failed (cmake is not installed) | cmake is not installed on %s" % t.machine,
    )
    got = run(t, F, "buildrun:cmake --build build;buildwait;key:F8", init=cmake, env=env)
    t.check("and F8", got, "blit: cmake --build build failed: cmake is not installed on %s" % t.machine)
    got = run(t, F, "buildrun:cmake --build build;buildwait;progressdump", init=cmake, env=env)
    t.check("and its row", got, "button: ▶ cmake --build build · failed (cmake is not installed) | row: cmake is not installed")
    # The same on another machine (tests/fake-ssh.sh stands in for ssh): that one named.
    os.makedirs(t.path("there"), exist_ok=True)
    env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there")})
    out = t.once("remotewait;frame;buildrun:cmake --build build;buildwait;problemsdump", "ssh://box" + F, size="1000x700", env=dict(env, BLIT_INIT=cmake))
    t.check(
        "not installed there: that machine named",
        out[-1] if out else "",
        "button: ▶ cmake --build build · failed (cmake is not installed) | cmake --build build · failed (cmake is not installed) | cmake is not installed on box",
    )


def test_read_from_a_file(t):
    # Problems from a file a tool wrote ("Read the problems from this file"):
    # SARIF and GCC's JSON diagnostics, each problem's notes after it (<), and
    # a log read as a build's output is. tests/problems holds real output, made
    # from its src: gcc15.json and gcc15-a.json by GCC 15.3 (-fdiagnostics-format=json,
    # Arch Linux), gcc16.sarif by GCC 16.2.1 (-fdiagnostics-format=sarif-file,
    # Arch Linux); g++-16 and clang's analyzer make theirs here, when they are here.
    setup(t)
    samples = os.path.join(t.here, "problems")
    R = t.path("read")
    os.makedirs(R + "/out")
    shutil.copytree(samples + "/src", R + "/src")
    for f in ("gcc15.json", "gcc15-a.json"):
        shutil.copy(os.path.join(samples, f), R)
    # (Made in a folder on that machine: its base, originalUriBaseIds, is here a folder that is not there.)
    with open(samples + "/gcc16.sarif") as f:
        t.write("read/gcc16.sarif", f.read().replace("file:///tmp/m3-match-s/", "file://%s/elsewhere/" % t.dir))
    got = run(t, R, "problemsread:%s/gcc15.json;buildwait;buildproblemsdump" % R)
    t.check(
        "GCC's JSON: its option as the code, its children and the notes after a problem as notes",
        got,
        "E ~/read/src/d.hpp:3:27 'nothing' was not declared in this scope | E ~/read/src/c.cpp:5:9 too few arguments to function 'void take(int, int)' < ~/read/src/c.cpp:2:6 declared here | E ~/read/src/c.cpp:6:18 [-fpermissive] invalid conversion from 'const char*' to 'int' < ~/read/src/d.hpp:2:22 initializing argument 1 of 'int twice(int)' | W ~/read/src/c.cpp:4:9 [-Wunused-variable] unused variable 'unused'",
    )
    sarif = (
        "E ~/read/src/d.hpp:3:27 'nothing' was not declared in this scope < ~/read/src/c.cpp:1 included here | E ~/read/src/c.cpp:5:5 too few arguments to function 'void take(int, int)' < ~/read/src/c.cpp:2:6 declared here | E ~/read/src/c.cpp:6:18 [-fpermissive] invalid conversion from 'const char*' to 'int' < ~/read/src/d.hpp:2:18 initializing argument 1 of 'int twice(int)' | W ~/read/src/c.cpp:4:9 [-Wunused-variable] unused variable 'unused'"
    )
    got = run(t, R, "problemsread:%s/gcc16.sarif;buildwait;buildproblemsdump" % R)
    t.check("SARIF from GCC: relative to the file's folder when its base is not here; the include chain and notes", got, sarif)
    out = lines(t, "workdir:%s;frame;problemsread:%s/gcc16.sarif;buildwait;problemsdump;key:F8;frame;statusdump" % (R, R))
    got = "".join(l + "/" for l in out[-4:])
    k = got.find("Col 27")
    if k >= 0:
        got = got[: k + 6] + got[got.index("/", k) :]
    t.check(
        "said, listed, counted, and F8 goes to them",
        got,
        "blit: gcc16.sarif (SARIF): 4 problems/button: ▶  | gcc16.sarif 4 | file src/d.hpp | >▸E 3:27 'nothing' was not declared in this scope | file src/c.cpp | ▸E 5:5 too few arguments to function 'void take(int, int)' | ▸E 6:18 invalid conversion from 'const char*' to 'int' | W 4:9 unused variable 'unused'/blit: Problem 1 of 4: 'nothing' was not declared in this scope/NORMAL src/d.hpp | × 3 ▲ 1 Ln 3, Col 27/",
    )
    # A build's log of GCC's JSON: an array for each file, make's lines between.
    with open(R + "/gcc15-a.json") as a, open(R + "/gcc15.json") as c:
        t.write("read/build.log", "g++ -c src/a.cpp\n" + a.read() + "\ng++ -c src/c.cpp\n" + c.read())
    got = run(t, R, "problemsread:%s/build.log;buildwait;buildproblemsdump" % R)
    got = str(sum(1 for p in got.split("|") if p.lstrip(" ")[:2] in ("E ", "W ")))
    t.check("a log of GCC's JSON, one array after another", got, "7")
    # Between them, what a tool said in words: the linker's, make's.
    with open(R + "/gcc15.json") as c:
        t.write("read/mixed.log", "g++ -c src/c.cpp\n" + c.read() + "\nsrc/c.cpp:7: error: said in words\nmake: *** [Makefile:3: all] Error 1\n")
    got = run(t, R, "problemsread:%s/mixed.log;buildwait;buildproblemsdump" % R)
    t.check("a log of GCC's JSON and words: both", ("d.hpp:3:27 'nothing'" in got, "c.cpp:7" in got and "said in words" in got), (True, True))
    # A byte order mark, as PowerShell's Out-File writes: passed over.
    for name in ("gcc15.json", "gcc16.sarif"):
        with open(R + "/" + name) as whole:
            t.write("read/bom-" + name, "\ufeff" + whole.read())
        got = run(t, R, "problemsread:%s/bom-%s;buildwait;buildproblemsdump" % (R, name))
        t.check("a byte order mark before it: " + name, "d.hpp:3:27 'nothing' was not declared in this scope" in got, True)
    # A plain log: as a build's output, from the log's folder.
    t.write("read/out/build.txt", "make: Entering directory\nsrc/c.cpp:5:5: error: from a log\n")
    shutil.copytree(R + "/src", R + "/out/src")
    got = run(t, R, "problemsread:%s/out/build.txt;buildwait;buildproblemsdump" % R)
    t.check("a plain log: read as a build's output, from its folder", got, "E ~/read/out/src/c.cpp:5:5 from a log")
    t.write("read/other.json", '{"name": "x"}\n')
    got = run(t, R, "problemsread:%s/other.json;buildwait" % R)
    t.check("JSON that is neither: said", got, "blit: other.json is neither SARIF nor GCC's JSON diagnostics")
    got = run(t, R, "problemsread:%s/nothing-here.sarif;buildwait" % R)
    t.check("a file that is not there", got, "blit: Cannot read ~/read/nothing-here.sarif: there is no such file")
    # A group of their own, under the file's name, after the open runs'
    # (whose failures are still said, and whose problems the Run button still
    # counts); the next run's take their place.
    t.write("read/Makefile", "quiet:\n\t@exit 1\n")
    got = run(t, R, "buildrun:make quiet;buildwait;problemsread:%s/out/build.txt;buildwait;problemsdump" % R)
    t.check(
        "after the open run's (its failure still said), under the file's name",
        got,
        "button: ▶ make quiet · failed (exit 2) | make quiet · failed (exit 2) | no problem found in its output |  | build.txt 1 | file out/src/c.cpp | >E 5:5 from a log",
    )
    got = run(t, R, "problemsread:%s/out/build.txt;buildwait;buildrun:make quiet;buildwait;problemsdump" % R)
    t.check("and the next run's take theirs", got, "button: ▶ make quiet · failed (exit 2) | make quiet · failed (exit 2) | no problem found in its output")
    # The command: the file in front to begin with.
    got = run(t, R, "open:%s/gcc16.sarif;command:Read the problems from this file…;key:Return;buildwait;buildproblemsdump" % R)
    got = got.split(" |")[0]
    t.check("the command, Enter: the file in front read", got, "E ~/read/src/d.hpp:3:27 'nothing' was not declared in this scope < ~/read/src/c.cpp:1 included here")
    # Made here: GCC 16's SARIF (its base the folder it ran in, which is here;
    # the file moved away from it), and clang's analyzer's (its paths whole,
    # its path's steps as notes).
    gxx = "g++-16" if shutil.which("g++-16") else "g++"
    # (In the C locale: in another, its quotes are a language's own, as ‘this’.)
    subprocess.run([gxx, "-Wall", "-c", "src/c.cpp", "-o", "/dev/null", "-fdiagnostics-format=sarif-file"], cwd=R, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=dict(os.environ, LC_ALL="C"))
    if os.path.isfile(R + "/c.cpp.sarif"):
        os.rename(R + "/c.cpp.sarif", R + "/out/c.sarif")
        got = run(t, R, "problemsread:%s/out/c.sarif;buildwait;buildproblemsdump" % R)
        t.check("SARIF from %s here: from its base, which is here" % gxx, got, sarif)
    if shutil.which("clang"):
        subprocess.run(["clang", "--analyze", "--analyzer-output", "sarif", "-o", "out/leak.sarif", "src/leak.c"], cwd=R, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if os.path.isfile(R + "/out/leak.sarif") and os.path.getsize(R + "/out/leak.sarif") > 0:
        got = run(t, R, "problemsread:%s/out/leak.sarif;buildwait;buildproblemsdump" % R)
        t.check(
            "SARIF from clang's analyzer: its checker as the code, its path as notes",
            got,
            "W ~/read/src/leak.c:6:16 [unix.Malloc] Potential leak of memory pointed to by 'p' < ~/read/src/leak.c:4:14 Memory is allocated < ~/read/src/leak.c:5:9 Assuming 'k' is > 2 < ~/read/src/leak.c:5:5 Taking true branch | W ~/read/src/leak.c:17:14 [core.DivideZero] Division by zero < ~/read/src/leak.c:14:5 'z' initialized to 0 < ~/read/src/leak.c:15:9 Assuming 'k' is 0 < ~/read/src/leak.c:15:5 Taking false branch",
        )


REMARKS = """--- !Missed
Pass:            inline
Name:            NoDefinition
DebugLoc:        { File: src/a.cpp, Line: 5, Column: 10 }
Function:        _Z3foov
Args:
  - Callee:          _Z3barv
  - String:          ' will not be inlined into '
  - Caller:          _Z3foov
    DebugLoc:        { File: src/a.cpp, Line: 4, Column: 0 }
  - String:          ' because its definition is unavailable'
...
--- !Passed
Pass:            loop-vectorize
Name:            Vectorized
DebugLoc:        { File: src/a.cpp, Line: 9, Column: 3 }
Function:        _Z4sumsPfi
Args:
  - String:          'vectorized loop (vectorization width: '
  - VectorizationFactor: '4'
  - String:          ', interleaved count: '
  - InterleaveCount: '2'
  - String:          ')'
...
"""

DEVICE_REMARKS = """--- !Missed
Pass:            loop-unroll
Name:            FullUnrollAsDirectedTooLarge
DebugLoc:        { File: src/a.cpp, Line: 12, Column: 5 }
Function:        _Z6kernelPf
Args:
  - String:          'unable to fully unroll loop as directed by unroll pragma because unrolled size is too large'
...
"""


IPS_HEAD = '{"app_name":"count","timestamp":"2026-12-03 10:11:12.00 +0000","bug_type":"309","os_version":"macOS 26.1","name":"count"}\n'


def ips(src):
    return IPS_HEAD + json.dumps({
        "exception": {"type": "EXC_BAD_ACCESS", "signal": "SIGSEGV", "subtype": "KERN_INVALID_ADDRESS at 0x0000000000000000"},
        "usedImages": [{"path": "/w/count", "name": "count"}, {"path": "/usr/lib/system/libsystem_c.dylib", "name": "libsystem_c.dylib"}],
        "threads": [
            {"frames": [{"imageOffset": 4096, "symbol": "__semwait_signal", "imageIndex": 1}]},
            {"triggered": True, "frames": [
                {"imageOffset": 100, "symbol": "strlen", "imageIndex": 1},
                {"imageOffset": 16200, "symbol": "square", "imageIndex": 0, "sourceFile": src, "sourceLine": 7},
                {"imageOffset": 16300, "symbol": "main", "imageIndex": 0, "sourceFile": src, "sourceLine": 15}]},
        ]})


def test_a_crash_report(t):
    # macOS's crash report (.ips): the crash where the program's own code
    # was, why (the exception and signal), the crashed thread's frames under it.
    setup(t)
    t.write("crash/count.c", "\n" * 20)
    t.write("crash/count-2026-12-03-101112.ips", ips(t.path("crash/count.c")))
    got = run(t, t.path("crash"), "problemsread:%s;buildwait;buildproblemsdump" % t.path("crash/count-2026-12-03-101112.ips"))
    t.check("a crash report: the crash at its frame, why", got,
            "E ~/crash/count.c:7 [crash] Crash: EXC_BAD_ACCESS (SIGSEGV): KERN_INVALID_ADDRESS at 0x0000000000000000 in square < strlen (libsystem_c.dylib) < ~/crash/count.c:7 square (count) < ~/crash/count.c:15 main (count)")


def test_optimisation_remarks(t):
    # Clang's -fsave-optimization-record: what it did not do a warning at its
    # place (mangled names demangled), what it did only in the table; a build
    # folder's every .opt.yaml (a HIP device's among them) as one table, by pass.
    setup(t)
    R = t.path("rem")
    t.write("rem/src/a.cpp", "\n" * 20)
    t.write("rem/build/a.opt.yaml", REMARKS)
    t.write("rem/build/a-hip-amdgcn-amd-amdhsa-gfx942.opt.yaml", DEVICE_REMARKS)
    got = run(t, R, "problemsread:%s/build/a.opt.yaml;buildwait;buildproblemsdump" % R)
    t.check("a missed inlining: a warning where it was, its pass as the code", got,
            "W ~/rem/src/a.cpp:5:10 [inline/NoDefinition] bar() will not be inlined into foo() because its definition is unavailable (in foo())")
    out = lines(t, "workdir:%s;frame;remarksread:%s/build;buildwait;settle;tablewait;frame;buildproblemsdump;tabledump" % (R, R))
    t.check("a folder: the host's and the GPU's missed ones", out[-2],
            "W ~/rem/src/a.cpp:12:5 [loop-unroll/FullUnrollAsDirectedTooLarge] unable to fully unroll loop as directed by unroll pragma because unrolled size is too large (in kernel(float*)) | W ~/rem/src/a.cpp:5:10 [inline/NoDefinition] bar() will not be inlined into foo() because its definition is unavailable (in foo())")
    # (The tab shows the columns that fit; the file it read has them all.)
    with open(t.path("cache/remarks/build remarks.tsv")) as f:
        tsv = [l.replace(t.dir, "~").replace("\t", ",") for l in f.read().splitlines()[1:]]
    t.check("and every remark in a table, by pass, each with its target", out[-1].split(" | cols")[0] + " | " + " / ".join(tsv),
            "build remarks.tsv 3 rows 7 cols tab | cursor 1,1 | Missed,inline,NoDefinition,foo(),~/rem/src/a.cpp:5:10,host,bar() will not be inlined into foo() because its definition is unavailable / Missed,loop-unroll,FullUnrollAsDirectedTooLarge,kernel(float*),~/rem/src/a.cpp:12:5,gfx942,unable to fully unroll loop as directed by unroll pragma because unrolled size is too large / Passed,loop-vectorize,Vectorized,sums(float*, int),~/rem/src/a.cpp:9:3,host,vectorized loop (vectorization width: 4, interleaved count: 2)")
    got = run(t, R, "open:%s/build/a.opt.yaml;command:Read the optimisation remarks…;buildwait;settle;tablewait;frame;tabledump" % R)
    t.check("the command, on a remarks file in front: that file's", got.split(" | cursor")[0], "a.opt.yaml remarks.tsv 2 rows 7 cols tab")


def test_remarks_by_heat(t):
    # With a profile on show, the remarks at its hottest lines first: a loop's
    # at its first line has what all of its lines do.
    setup(t)
    R = t.path("rem")
    t.write("rem/src/a.cpp", "void foo(float* a, int n) {\n    int k = 0;\n\n\n    k = bar();\n\n\n\n\n\n\n    for (int i = 0; i < n; ++i)\n        a[i] += k;\n}\n")
    t.write("rem/build/a.opt.yaml", REMARKS)
    t.write("rem/build/b.opt.yaml", DEVICE_REMARKS)
    t.write("rem/p.json", json.dumps({"blit_profile": 1, "program": "a", "backend": "perf", "when": "00:00", "unit": "ns", "weight": 1000, "samples": 10, "threads": 1,
                                      "funcs": [["foo", "a", R + "/src/a.cpp", 1, 1000, 1000, 1]], "nodes": [[0, -1, 1000, 0], [0, 0, 1000, 1000]],
                                      "lines": {R + "/src/a.cpp": [[5, 40, 900], [12, 100, 860], [13, 760, 760]]}}))
    out = lines(t, "workdir:%s;frame;profopen:%s/p.json;frame;remarksread:%s/build;buildwait;settle;tablewait;frame;buildproblemsdump" % (R, R, R))
    t.check("the loop's first, with its share", [re.sub(r"^W ~/rem/src/a.cpp:(\d+).* \u00b7 ", r"\1 ", p) for p in out[-1].split(" | ")], ["12 86% of the profile", "5 4.0% of the profile"])
    with open(t.path("cache/remarks/build remarks.tsv")) as f:
        rows = [l.split("\t") for l in f.read().splitlines()]
    t.check("and in the table", [[r[0], r[2]] for r in rows], [["Profile", "Pass"], ["86%", "loop-unroll"], ["4.0%", "inline"], ["", "loop-vectorize"]])
