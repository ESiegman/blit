"""Tests that say where a fault is (src/app/apptest.cpp): each test run alone
with coverage, then the lines the failing tests ran and the passing ones
did not, scored with Ochiai, as a heat on the line numbers and the most
suspect first; the lines one test runs and another does not; a
property-based test's cases, as Hypothesis's observability counts them;
and a failure made smaller by delta debugging over the file's lines, the
file put back as it was. Real tools: GCC's gcov, pytest, coverage.py and
Hypothesis, where they are installed.
"""

import os
import re
import shutil
import subprocess

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"


def setup(t):
    t.init(INIT)


def gcc():
    for c in ("g++-16", "g++-15", "g++-14", "g++-13", "g++"):
        if shutil.which(c):
            v = subprocess.run([c, "--version"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True).stdout
            if "Free Software Foundation" in v:
                return c
    return None


def has(module):
    return subprocess.run(["python3", "-c", "import " + module], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0


def said(lines):
    s = [l for l in lines if l.startswith("blit: ")]
    return s[-1] if s else ""


def unsaid(lines):
    s = [l for l in lines if not l.startswith("blit: ")]
    return s


CALC = """#include <cstdlib>
int scale(int n) {
    if (n > 40)
        return n * 3;
    return n * 2;
}

int main(int argc, char** argv) {
    int n = std::atoi(argv[1]);
    return scale(n) == n * 2 ? 0 : 1;
}
"""


def test_locate_the_fault(t):
    # Four CTest tests of one program, the two with a large number failing:
    # the line only they run is the most suspect (1.00), the lines every
    # test runs less (0.71); the numbers in the file show it.
    setup(t)
    g = gcc()
    if not g:
        t.skip("no GCC on %s" % t.machine)
    C = t.path("calc")
    t.write("calc/CMakeLists.txt", "cmake_minimum_required(VERSION 3.21)\nproject(calc CXX)\nenable_testing()\nadd_executable(calc calc.cpp)\n"
            "add_test(NAME small COMMAND calc 1)\nadd_test(NAME mid COMMAND calc 5)\nadd_test(NAME big COMMAND calc 50)\nadd_test(NAME bigger COMMAND calc 70)\n")
    t.write("calc/calc.cpp", CALC)
    for args in (["-S", C, "-B", C + "/build", "-DCMAKE_CXX_COMPILER=" + g, "-DCMAKE_CXX_FLAGS=--coverage"], ["--build", C + "/build"]):
        if subprocess.run(["cmake"] + args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode != 0:
            raise AssertionError("locate: cannot build with coverage")
    f = C + "/calc.cpp"
    out = t.once("workdir:%s;frame;testdump;command:Locate the fault (each test alone, with coverage);locatedump;testdump;open:%s;coveragedump" % (C, f), f)
    rest = unsaid(out)
    t.check("the most suspect line first: only the failing tests ran it", rest[1].split(" | ")[0] if len(rest) > 1 else out, "calc.cpp:4 1.00 (2f 0p)")
    t.check("each test's result, as it ran alone", rest[2] if len(rest) > 2 else out, "build: +small +mid xbig xbigger")
    heat = dict(re.findall(r"(\d+):(\d)", rest[3])) if len(rest) > 3 else {}
    t.check("the heat on the line numbers: that line hottest, the condition every test runs cooler", (heat.get("4"), heat.get("3"), "5" in heat), ("3", "2", False))
    t.check("what it said", re.sub(r"\(\d\.\d\d\)", "(S)", said(out)), "blit: From 4 tests, 2 failing: most suspect calc.cpp:4 (S); the line numbers show how suspect each line is")
    got = said(t.once("workdir:%s;frame;command:Locate the fault (each test alone, with coverage)" % C, f))
    t.check("asked before the tests are found: they are looked for first", got, "blit: Looking for the tests… (ask again once they are found)")


def test_locate_a_crash(t):
    # The failing test ends in abort(), before the program writes its
    # coverage: said, with nothing marked (it once took blit with it).
    setup(t)
    g = gcc()
    if not g:
        t.skip("no GCC on %s" % t.machine)
    C = t.path("crash")
    t.write("crash/CMakeLists.txt", "cmake_minimum_required(VERSION 3.21)\nproject(crash CXX)\nenable_testing()\nadd_executable(crash crash.cpp)\n"
            "add_test(NAME ends COMMAND crash 1)\nadd_test(NAME aborts COMMAND crash 2)\n")
    t.write("crash/crash.cpp", "#include <cstdlib>\nint main(int, char** argv) {\n    if (std::atoi(argv[1]) == 2) std::abort();\n    return 0;\n}\n")
    for args in (["-S", C, "-B", C + "/build", "-DCMAKE_CXX_COMPILER=" + g, "-DCMAKE_CXX_FLAGS=--coverage"], ["--build", C + "/build"]):
        if subprocess.run(["cmake"] + args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode != 0:
            raise AssertionError("locate: cannot build with coverage")
    f = C + "/crash.cpp"
    out = t.once("workdir:%s;frame;testdump;command:Locate the fault (each test alone, with coverage);testdump;open:%s;coveragedump" % (C, f), f)
    t.check("each test's result", unsaid(out)[1:2], ["build: +ends xaborts"])
    t.check("no line is suspect, as the failing test recorded none", said(out),
            "blit: The failing test recorded no coverage (ended by a signal, or by _exit?): a fault is located by what each test ran")


AREA = """def area(w, h):
    return w * h


def perimeter(w, h):
    return 2 * (w + h)
"""

TEST_AREA = """from shapes import area, perimeter
def test_area():
    assert area(2, 3) == 6


def test_perimeter():
    assert perimeter(2, 3) == 10
"""


def test_lines_only_one_test_runs(t):
    # The test at the cursor against the others: the lines only it runs
    # (pytest's, through coverage.py), its feature's code.
    setup(t)
    if not (has("pytest") and has("coverage")):
        t.skip("no pytest and coverage.py on %s" % t.machine)
    t.write("fl/shapes.py", AREA)
    tf = t.write("fl/test_shapes.py", TEST_AREA)
    P = t.path("fl")
    out = t.once("workdir:%s;frame;testdump;key:Down;command:Show the lines only this test runs…;frame;key:Return;testdump;open:%s;coveragedump;open:%s/shapes.py;coveragedump" % (P, tf, P), tf)
    rest = unsaid(out)
    t.check("its own lines in the test file", rest[-2] if len(rest) > 1 else out, "here: heat 3:4 | files: shapes.py=0% test_shapes.py=0%")
    t.check("and in the code it tests: area's body, not perimeter's", rest[-1] if rest else out, "here: heat 2:4 | files: shapes.py=0% test_shapes.py=0%")
    t.check("what it said", said(out), "blit: 2 lines in 2 files that test_area runs and test_perimeter does not")


PROPS = """from hypothesis import Phase, assume, event, given, settings, strategies as st, target

FEW = settings(max_examples=20, phases=[Phase.generate], database=None, derandomize=True)


@FEW
@given(st.integers(0, 9))
def test_digits(n):
    assume(n != 3)
    event("even" if n % 2 == 0 else "odd")
    target(float(n), label="size")


@FEW
@given(st.booleans())
def test_flags(b):
    assert b in (True, False)


def test_plain():
    pass
"""


def test_property_statistics(t):
    # A pytest run with Hypothesis's observability: each property's cases
    # counted beside it in the Tests tab, and in a report (its events, its
    # targets' best, its assume()s).
    setup(t)
    if not (has("pytest") and has("hypothesis")):
        t.skip("no pytest and Hypothesis on %s" % t.machine)
    pf = t.write("hy/test_props.py", PROPS)
    P = t.path("hy")
    got = unsaid(t.once("workdir:%s;frame;testdump;command:Run the tests;testdump:stats" % P, pf))
    stats = got[-1] if got else ""
    # (How many cases Hypothesis tries is its own: the shape of what is said.)
    t.check("the properties' cases counted (a plain test none)", re.sub(r"\d+", "N", stats), "test_digits: N cases, N gave up | test_flags: N cases")
    md = unsaid(t.once("workdir:%s;frame;testdump;command:Run the tests;testdump;command:Show the property-based tests' statistics;lsptext" % P, pf))
    md = md[-1] if md else ""
    for want in ("| Property | Cases | Unique | Passed | Gave up | Failed | Time |", "## `test_props.py::test_digits`", "| even |", "| odd |", "| size | 9.00 |", "| assume() in test_digits (line 9) |"):
        t.check("the report has " + want, want in md, True)
    off = t.write("off.lua", INIT + "blit.opt.test.hypothesis_stats = false\n")
    got = unsaid(t.once("workdir:%s;frame;testdump;command:Run the tests;testdump:stats" % P, pf, env={"BLIT_INIT": off}))
    t.check("off: not observed", got[-1] if got else "", "none")


CRASH = "".join("v%d = %d\n" % (i, i) for i in range(20)) + "boom = v7 / (v3 - 3)\n" + "".join("w%d = %d\n" % (i, i) for i in range(20))


def test_reduce_a_failure(t):
    # A file made as small as it can be while the command still fails with
    # the same words: the line that divides by zero and the two it needs;
    # the file itself put back, what is left beside it and shown against it.
    setup(t)
    f = t.write("rd/crash.py", CRASH)
    P = t.path("rd")
    out = t.once("workdir:%s;frame;command:Reduce this failure…;frame;text:python3 crash.py;key:Return;frame;text:ZeroDivisionError;key:Return;buildwait;frame;lsptext" % P, f)
    with open(P + "/crash.py.reduced") as r:
        t.check("what is left: the lines the failure needs", r.read(), "v3 = 3\nv7 = 7\nboom = v7 / (v3 - 3)\n")
    with open(f) as r:
        t.check("the file put back as it was", r.read() == CRASH, True)
    t.check("what it said", said(out), "blit: Reduced from 41 lines to 3: crash.py.reduced (the file itself is as it was)")
    shown = unsaid(out)[-1] if unsaid(out) else ""
    t.check("the file against what is left", ("-v0 = 0" in shown, " boom = v7 / (v3 - 3)" in shown), (True, True))
    out = t.once("workdir:%s;frame;command:Reduce this failure…;frame;text:python3 crash.py;key:Return;frame;text:KeyError;key:Return;buildwait;frame" % P, f)
    t.check("not failing that way: nothing reduced", said(out), "blit: Nothing was reduced: its terminal says why")


LOOP = "n = 3\nwhile n:\n    n -= 1\n    m = n\nboom = 1 / n\n"


def test_reduce_past_an_endless_loop(t):
    # A try that never ends (the loop without the line that counts down) is
    # stopped, with what it started, and is not one that fails so.
    setup(t)
    f = t.write("rl/loop.py", LOOP)
    P = t.path("rl")
    out = t.once("workdir:%s;frame;command:Reduce this failure…;frame;text:python3 loop.py;key:Return;frame;text:ZeroDivisionError;key:Return;buildwait;frame" % P, f, env={"BLIT_REDUCE_LIMIT": "2"})
    t.check("it ended", said(out).startswith("blit: Reduced from 5 lines to ") or said(out), True)
    with open(f) as r:
        t.check("the file put back as it was", r.read() == LOOP, True)


BAD_C = """static int twice(int x) { return 2 * x; }
int main(void) {
    int a = twice(2);
#error broken here
    return a;
}
"""


def test_reduce_with_cvise(t):
    # A C file, where C-Vise is installed: it reduces, the file is put back.
    # (C-Vise tries one candidate at a time, each pass of its own on even
    # this small a file: on a loaded CI runner that is more than buildwait's
    # 60 s, so this waits for its end longer.)
    setup(t)
    if not shutil.which("cvise") or not shutil.which("cc"):
        t.skip("no C-Vise or cc on %s" % t.machine)
    f = t.write("cv/bad.c", BAD_C)
    P = t.path("cv")
    out = t.once("workdir:%s;frame;command:Reduce this failure…;frame;text:cc -c bad.c -o /dev/null;key:Return;frame;text:broken here;key:Return;buildwait:240000;frame" % P, f, timeout=300)
    with open(P + "/bad.c.reduced") as r:
        left = r.read()
    # (C-Vise keeps whatever still makes cc say the words: GCC quotes the line it fails on.)
    t.check("what is left: the words, and much less than there was", ("broken here" in left, len(left) < len(BAD_C) // 2), (True, True))
    with open(f) as r:
        t.check("the file put back as it was", r.read() == BAD_C, True)
    t.check("what it said", re.sub(r"\d+ lines to \d+", "N lines to M", said(out)), "blit: Reduced from N lines to M: bad.c.reduced (the file itself is as it was)")


BAD_SV = """module top(input logic a, output logic y);
  logic b, c, d;
  assign b = a;
  assign c = b;
  assign d = c;
  assign y = d & nope;
endmodule

module other(input logic x, output logic z);
  assign z = ~x;
endmodule
"""


def test_reduce_with_sv_bugpoint(t):
    # A SystemVerilog file, where sv-bugpoint is installed: it reduces with
    # it (not the lines), the file is put back.
    setup(t)
    if not shutil.which("sv-bugpoint") or not shutil.which("iverilog"):
        t.skip("no sv-bugpoint or Icarus on %s" % t.machine)
    f = t.write("svb/bad.sv", BAD_SV)
    P = t.path("svb")
    out = t.once("workdir:%s;frame;command:Reduce this failure…;frame;text:iverilog -g2012 -o /dev/null bad.sv;key:Return;frame;text:nope;key:Return;buildwait;frame" % P, f, timeout=300)
    with open(P + "/bad.sv.reduced") as r:
        left = r.read()
    t.check("what is left: the name it cannot find, the other module gone", ("nope" in left, "module other" in left, len(left) < len(BAD_SV) // 2), (True, False, True))
    with open(f) as r:
        t.check("the file put back as it was", r.read() == BAD_SV, True)
    t.check("what it said", re.sub(r"\d+ lines to \d+", "N lines to M", said(out)), "blit: Reduced from N lines to M: bad.sv.reduced (the file itself is as it was)")
    out = t.once("workdir:%s;frame;command:Reduce this failure…;frame;text:iverilog -g2012 -o /dev/null bad.sv;key:Return;frame;text:no such words;key:Return;buildwait;frame" % P, f, timeout=60)
    t.check("not failing that way: nothing reduced", said(out), "blit: Nothing was reduced: its terminal says why")


def test_stopped_while_each_runs_alone(t):
    # Stop ends all of it, not only the test that runs: the next is not
    # started, and nothing is worked out from the runs there were.
    setup(t)
    C = t.path("slow")
    t.write("slow/CMakeLists.txt", "cmake_minimum_required(VERSION 3.21)\nproject(slow NONE)\nenable_testing()\nforeach(n one two three)\n"
            "  add_test(NAME ${n} COMMAND sh -c \"echo ${n} >> ${CMAKE_SOURCE_DIR}/ran.txt; sleep 4; exit 1\")\nendforeach()\n")
    subprocess.run(["cmake", "-S", C, "-B", C + "/build"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)
    f = t.write("slow/a.txt", "a\n")
    out = t.once("workdir:%s;frame;testdump;command:Locate the fault (each test alone, with coverage);frame%s;locatedump;settle;testdump" % (C, ";wait:500;command:Show Tests;frame;key:s" * 12), f)  # (until it runs, its build first)
    ran = open(C + "/ran.txt").read().split() if os.path.exists(C + "/ran.txt") else []
    t.check("no test after the one stopped", len(ran) <= 1, True)
    t.check("said", [l for l in out if l.startswith("blit: Stopped after")], ["blit: Stopped after 0 of 3 tests run alone"])
