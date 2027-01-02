"""The Tests tab: a project's tests found (CTest's in a configured build
folder; pytest's, where pytest is installed), run all, one, or the failed
ones again, how each went read from the reports, and the marks where
tests are defined. Needs cmake and a C++ compiler.
"""

import glob
import os
import re
import shutil
import subprocess
import sys
import time

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"

CMAKELISTS = """cmake_minimum_required(VERSION 3.21)
project(tp CXX)
enable_testing()
add_executable(check check.cpp)
add_test(NAME adds COMMAND check adds)
add_test(NAME breaks COMMAND check breaks)
"""
CHECK_CPP = """#include <cstdio>
#include <cstring>
// TEST(Not, Registered) is a test the runner does not have: no mark.
int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "breaks") == 0) return std::puts("2 + 2 is not 5"), 1;
    return std::puts("ok"), 0;
}
"""

# The .venv's stand-in for its Python: pytest and coverage.py as they would answer.
VENV_PYTHON = r"""#!/bin/sh
[ "$1" = -m ] || exit 1
module=$2
shift 2
if [ "$module" = coverage ]; then
    if [ "$1" = json ]; then  # json -q -o FILE
        [ "$FAKE_ENV" = yes ] && printf '{"files": {"tests/test_v.py": {"executed_lines": [1, 2, 5], "missing_lines": [6]}}}' >"$4"
        exit 0
    fi
    shift 3  # run -m pytest
fi
set -f  # (the ids are not patterns)
ids=
for a in "$@"; do
    case $a in
        --collect-only) printf 'tests/test_v.py::test_one\ntests/test_v.py::test_two\ntests/test_v.py::test_p[1]\ntests/test_v.py::test_p[2]\n\n4 tests collected in 0.01s\n'; exit 0 ;;
        --junitxml=*) report=${a#--junitxml=} ;;
        *::*) ids="$ids ${a#*::}" ;;
    esac
done
if [ -e tests/test_bad.py ]; then  # (as pytest reports a module it cannot import: and nothing runs)
    printf '<testsuites><testsuite><testcase classname="" name="tests.test_bad" time="0"><error message="collection failure">tests/test_bad.py:1: in &lt;module&gt;\nE   ModuleNotFoundError: No module named &apos;nosuch&apos;</error></testcase></testsuite></testsuites>' >"$report"
    exit 2
fi
{
    printf '<testsuites><testsuite>'
    for t in ${ids:-test_one test_two test_p[1] test_p[2]}; do  # (those asked for; none: all, test_two failing)
        if [ "$t" = test_two ]; then printf '<testcase classname="tests.test_v" name="%s" time="0.1"><failure message="no"/></testcase>' "$t"
        else printf '<testcase classname="tests.test_v" name="%s" time="0.1"/>' "$t"; fi
    done
    printf '</testsuite></testsuites>'
} >"$report"
"""
LONG = "total_of_a_cart_with_a_voucher_and_two_taxes_rounded_to_the_cent_then_sent_again_to_shop"[:85]
TEST_V = 'def test_one():\n    pass\n\n\ndef test_two():\n    pass\n\n\n@pytest.mark.parametrize("n", [1, 2])\ndef test_p(n):\n    assert n\n'


def setup(t):
    t.init(INIT)


def cmake(*args, what="testing: cannot build the project"):
    """cmake run as the shell suite ran it; its failure is the suite's."""
    if subprocess.run(["cmake"] + list(args), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode != 0:
        raise AssertionError(what)


def has_pytest():
    if shutil.which("pytest"):
        return True
    return subprocess.run(["python3", "-m", "pytest", "--version"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0


def project(t):
    """A project: two CTest tests (one fails), and two pytest ones (one fails), built."""
    setup(t)
    t.write("p/CMakeLists.txt", CMAKELISTS)
    t.write("p/check.cpp", CHECK_CPP)
    t.write(
        "p/tests/test_math.py",
        """def test_adds():
    assert 1 + 1 == 2


class TestMore:
    def test_fails(self):
        assert 2 + 2 == 5
""",
    )
    P = t.path("p")
    cmake("-S", P, "-B", P + "/build")
    cmake("--build", P + "/build")
    # (Where pytest is not installed, its tests are not found: the CTest part alone.)
    pytest = has_pytest()
    return P, pytest, (lambda s: s if pytest else "")


def out(t, script, *files, size="1200x800", env=None):
    return t.once(script, *files, size=size, env=env)


def last(lines, keep=lambda l: True):
    lines = [l for l in lines if keep(l)]
    return lines[-1] if lines else ""


def unsaid(l):
    return not l.startswith("blit: ")


def said(l):
    return l.startswith("blit: ")


def run(t, P, file, script, env=None):
    """The last line the script prints (not blit's notifications)."""
    return last(out(t, "workdir:%s;frame;%s" % (P, script), file, env=env), unsaid)


def newer(t, build, path, text):
    """path written with text, its build's outputs made older first: what
    make tells by their times (to the second) sees it newer, as the shell
    suite's second's sleep made sure."""
    old = time.time() - 10
    for f in glob.glob(build + "/**/*.o", recursive=True) + [build + "/check"]:
        if os.path.exists(f):
            os.utime(f, (old, old))
    with open(path, "w") as f:
        f.write(text)


def test_ctest_and_pytest(t):
    P, pytest, py = project(t)
    c = P + "/check.cpp"
    t.check("the tests found, by folder and file, none run yet", run(t, P, c, "testdump"), "build: .adds .breaks" + py(" | tests/test_math.py: .test_adds .test_fails"))
    t.check("all run: each as its report says", run(t, P, c, "command:Run the tests;testdump"), "build: +adds xbreaks" + py(" | tests/test_math.py: +test_adds xtest_fails"))
    # (A CTest test's failure: what it said, CTest's report saying only "Failed".)
    # (pytest's may be marked first: which ends first is the machine's.)
    got = run(t, P, c, "command:Run the tests;testdump:live:%d" % (4 if pytest else 2))
    t.check("a failed CTest test: what it said (CTest's report says only Failed)", re.search(r"[+x]adds x?breaks( \([^)]*\))?", got).group(0) if re.search(r"[+x]adds", got) else got, "+adds xbreaks (2 + 2 is not 5)")
    vim = t.write("vim.lua", "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.restore = false\n")
    t.check("and with gX in Normal mode", run(t, P, c, "vim:gX;testdump", env={"BLIT_INIT": vim}), "build: +adds xbreaks" + py(" | tests/test_math.py: +test_adds xtest_fails"))
    t.check("one run from the tab", run(t, P, c, "testdump;command:Show Tests;frame;key:Down;key:Return;testdump"), "build: .adds xbreaks" + py(" | tests/test_math.py: .test_adds .test_fails"))
    t.check("the failed ones again, none yet", last(out(t, "workdir:%s;frame;testdump;command:Run the failed tests again" % P, c), said), "blit: No test has failed")
    if pytest:
        m = P + "/tests/test_math.py"
        t.check("the marks where they are defined, in the file in front", run(t, P, m, "testdump"), "build: .adds .breaks | tests/test_math.py: .test_adds .test_fails | here: 1. 6.")
        t.check(
            "the test at the cursor run: its mark too",
            run(t, P, m, "key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;command:Run the test at the cursor;testdump"),
            "build: .adds .breaks | tests/test_math.py: .test_adds xtest_fails | here: 1. 6x",
        )
        t.check("the failed ones again", run(t, P, m, "command:Run the tests;testdump;command:Run the failed tests again;testdump"), "build: +adds xbreaks | tests/test_math.py: +test_adds xtest_fails | here: 1+ 6x")


def venv_project(t):
    """A project whose .venv's Python answers as pytest and coverage.py would."""
    setup(t)
    t.write("venv/tests/test_v.py", TEST_V)
    t.write("venv/.blit/run.json", '{ "configurations": [ { "name": "t", "program": "tests/test_v.py", "env": { "FAKE_ENV": "yes" } } ] }\n')
    t.write("venv/.venv/bin/python", VENV_PYTHON, 0o755)
    return t.path("venv")


def test_the_projects_pytest(t):
    # pytest and coverage.py as the project's Python has them (its .venv's,
    # here one that answers as they would), not the PATH's; the coverage
    # report made in the run configuration's environment too.
    V = venv_project(t)
    f = V + "/tests/test_v.py"
    t.env["BLIT_TRACE_TESTS"] = "1"
    got = last(out(t, "workdir:%s;frame;builddump;command:Run the tests;testdump" % V, f))
    t.check("pytest in the project's .venv: found and run", got, "tests/test_v.py: +test_one xtest_two +test_p[1] +test_p[2] | here: 1+ 5x 10+ 10+")
    got = last(out(t, "workdir:%s;frame;testdump;vim:11G;command:Run the test at the cursor;testdump" % V, f))
    t.check("a parametrised test at the cursor: its cases run, not the test before it", got, "tests/test_v.py: .test_one .test_two +test_p[1] +test_p[2] | here: 1. 5. 10+ 10+")
    got = last(out(t, "workdir:%s;frame;builddump;command:Run the tests with coverage;testdump;coveragedump" % V, f))
    t.check("and coverage.py there, its report in the run configuration's environment", got, "here: ran 1 2 5, missed 6 | files: tests/test_v.py=75%")
    t.write("venv/tests/test_bad.py", "import nosuch\n")
    got = last(out(t, "workdir:%s;frame;testdump;command:Run the tests;testdump" % V, f), said)
    t.check("a module pytest could not collect: said, and why", got, "blit: pytest could not collect tests/test_bad.py: ModuleNotFoundError: No module named 'nosuch'")
    os.remove(V + "/tests/test_bad.py")
    os.remove(V + "/.venv/bin/python")
    got = last(out(t, "workdir:%s;frame;testdump" % V, f))
    if got.startswith("No tests found: ") and got.endswith("No module named pytest"):
        got = "said"
    if not has_pytest():
        t.check("with no pytest: why none were found", got, "said")


# A Python that has no pytest, whatever this machine's has: the rest as python3 does.
NO_PYTEST = """#!/bin/sh
if [ "$1" = -m ] && [ "$2" = pytest ]; then
    echo "$0: No module named pytest" >&2
    exit 1
fi
exec python3 "$@"
"""
TEST_U = """import unittest


class TestSums(unittest.TestCase):
    def test_adds(self):
        self.assertEqual(1 + 1, 2)

    def test_fails(self):
        self.assertEqual(2 + 2, 5)

    @unittest.skip("not now")
    def test_later(self):
        pass
"""


def test_unittest_without_pytest(t):
    # A project whose tests are unittest's, its Python with no pytest: they
    # are listed, run (all, one, those that failed) and marked as pytest's are.
    setup(t)
    t.tool("python3")
    U = t.path("ut")
    t.write("ut/tests/__init__.py", "")
    f = t.write("ut/tests/test_u.py", TEST_U)
    t.write("ut/tests/test_bad.py", "import nosuch\n")
    t.write("ut/requirements.txt", "")
    t.write("ut/.venv/bin/python", NO_PYTEST, 0o755)
    got = out(t, "workdir:%s;frame;testdump" % U, f)
    t.check("listed; a file that cannot be imported: said, and why", last(got, unsaid), "Not listed: tests/test_bad.py: ModuleNotFoundError: No module named 'nosuch' | tests/test_u.py: .test_adds .test_fails .test_later | here: 5. 8. 12.")
    os.remove(U + "/tests/test_bad.py")
    got = out(t, "workdir:%s;frame;testdump;command:Run the tests;testdump;vim:5G;command:Run the test at the cursor;testdump;command:Run the failed tests again;testdump" % U, f)
    lines = [l for l in got if l.startswith("tests/test_u.py: ")]
    t.check("run: each as it went", lines[1:2], ["tests/test_u.py: +test_adds xtest_fails -test_later | here: 5+ 8x 12."])
    t.check("one alone, and the failed again: the same", lines[2:], [lines[1]] * 2)
    # Run again from Recent Runs, by a blit started later: with blit's module written for it again.
    got = out(t, "workdir:%s;frame;command:Show the recent runs;runswait;frame;key:End;key:shift+R;settle;buildwait;runswait;runsdump;frame;key:cmd+alt+Down;termend;termdump" % U, f)
    t.check("run again later", any("No module named blit_unittest" in l for l in got), False)
    t.check("and it ran", [l.count("exit 1") for l in got if l.startswith("runs: ")], [3])


def test_found_before_the_project_was_chosen(t):
    # The file opened first: its own folder is the one worked in, and the
    # tests there are found with the PATH's python3 (nothing above it says
    # otherwise) before the project's folder is chosen. Run after it is:
    # looked for again there, with its .venv's Python, not run with that
    # list and that Python. (That look may end before a slow driver's
    # script comes. As macOS's CI met it: "No tests
    # found: .../python3.15: No module named pytest" said, none run.) The
    # first testdump: that look ended before the folder is chosen.
    V = venv_project(t)
    f = V + "/tests/test_v.py"
    t.env["BLIT_TRACE_TESTS"] = "1"
    got = last(out(t, "testdump;workdir:%s;frame;command:Run the tests;testdump" % V, f))
    t.check("found again in the project's folder, and run with its .venv's Python", got, "tests/test_v.py: +test_one xtest_two +test_p[1] +test_p[2] | here: 1+ 5x 10+ 10+")
    got = last(out(t, "testdump;workdir:%s;frame;vim:11G;command:Run the test at the cursor;testdump" % V, f))
    t.check("and the test at the cursor", got, "tests/test_v.py: .test_one .test_two +test_p[1] +test_p[2] | here: 1. 5. 10+ 10+")


def test_one_name_twice(t):
    # One name at a module's level and in its Test class: each def is its own
    # test, and the cursor on one runs that one alone.
    setup(t)
    K = t.path("same")
    t.write("same/tests/test_k.py", "def test_x():\n    pass\n\n\nclass TestK:\n    def test_x(self):\n        pass\n")
    t.write(
        "same/.venv/bin/python",
        r"""#!/bin/sh
shift 2  # -m pytest
set -f
ids=
for a in "$@"; do
    case $a in
        --collect-only) printf 'tests/test_k.py::test_x\ntests/test_k.py::TestK::test_x\n\n2 tests collected in 0.01s\n'; exit 0 ;;
        --junitxml=*) report=${a#--junitxml=} ;;
        *::*) ids="$ids ${a#*::}" ;;
    esac
done
{
    printf '<testsuites><testsuite>'
    for t in ${ids:-test_x TestK::test_x}; do
        case $t in
            TestK::*) printf '<testcase classname="tests.test_k.TestK" name="%s" time="0.1"/>' "${t#TestK::}" ;;
            *) printf '<testcase classname="tests.test_k" name="%s" time="0.1"/>' "$t" ;;
        esac
    done
    printf '</testsuite></testsuites>'
} >"$report"
""",
        0o755,
    )
    f = K + "/tests/test_k.py"
    got = last(out(t, "workdir:%s;frame;testdump;vim:1G;command:Run the test at the cursor;testdump" % K, f))
    t.check("one name at a module's level and in a Test class: the cursor's alone", got, "tests/test_k.py: +test_x .test_x | here: 1+ 6.")
    got = last(out(t, "workdir:%s;frame;testdump;vim:6G;command:Run the test at the cursor;testdump" % K, f))
    t.check("and the cursor on the class's", got, "tests/test_k.py: .test_x +test_x | here: 1. 6+")


def test_one_file_name_twice(t):
    # Two files of one name, one in a folder of the other's path further in:
    # a def is its own file's test alone.
    setup(t)
    K = t.path("nest")
    t.write("nest/tests/test_k.py", "def test_x():\n    pass\n")
    t.write("nest/sub/tests/test_k.py", "def test_x():\n    pass\n")
    t.write("nest/.venv/bin/python", "#!/bin/sh\ncase \"$*\" in *--collect-only*) printf 'sub/tests/test_k.py::test_x\\ntests/test_k.py::test_x\\n\\n2 tests collected in 0.01s\\n';; esac\n", 0o755)
    got = run(t, K, K + "/sub/tests/test_k.py", "testdump")
    t.check("the file further in: its test, not the other's too", got, "sub/tests/test_k.py: .test_x | tests/test_k.py: .test_x | here: 1.")
    got = run(t, K, K + "/tests/test_k.py", "testdump")
    t.check("and the other", got, "sub/tests/test_k.py: .test_x | tests/test_k.py: .test_x | here: 1.")


def test_pinned(t):
    # The Python blit.opt.python.interpreter pins, over the PATH's: pytest found
    # and run with it (the .venv's stand-in above, out of any project).
    setup(t)
    N = t.path("pinned")
    t.write("pinned/tests/test_v.py", TEST_V)
    pinned = t.write("pinned-python", VENV_PYTHON, 0o755)
    pin = t.write("pin.lua", INIT + 'blit.opt.python.interpreter = "%s"\n' % pinned)
    got = last(out(t, "workdir:%s;frame;command:Run the tests;testdump" % N, N + "/tests/test_v.py", env={"BLIT_INIT": pin}))
    t.check("pytest with the Python the settings pin", got, "tests/test_v.py: +test_one xtest_two +test_p[1] +test_p[2] | here: 1+ 5x 10+ 10+")
    # The Build tab's Python tasks are run with it too, and a .py file with no project.
    says = t.write("says-python", '#!/bin/sh\ncase "$1" in *.py|-m) echo "$*" >>"%s";; esac\n' % t.path("said.txt"), 0o755)
    pin = t.write("pin.lua", INIT + 'blit.opt.python.interpreter = "%s"\n' % says)
    t.write("tasks/main.py", "print(1)\n")
    t.write("tasks/requirements.txt", "")
    t.write("alone/one.py", "print(1)\n")
    out(t, "workdir:%s;frame;buildrun:Run;buildwait" % t.path("tasks"), t.path("tasks/main.py"), env={"BLIT_INIT": pin})
    t.check("a Python task of the Build tab's: the Python the settings pin", read_file(t.path("said.txt")) if os.path.exists(t.path("said.txt")) else "not run", "main.py\n")
    out(t, "workdir:%s;frame;buildrun:Run the file;buildwait" % t.path("alone"), t.path("alone/one.py"), env={"BLIT_INIT": pin})
    t.check("a file with no project: that Python too", "one.py" in (read_file(t.path("said.txt")) if os.path.exists(t.path("said.txt")) else ""), True)


def test_on_another_machine(t):
    # On another machine (tests/fake-ssh.sh's): found and run with the .venv's
    # Python there, and a run with coverage that recorded none names it by its
    # path in the project, as here. The waves a run wrote there are found there.
    setup(t)
    R = t.path("there/r")
    t.write("there/r/tests/test_r.py", "def test_r():\n    pass\n")
    t.write(
        "there/r/.venv/bin/python",
        r"""#!/bin/sh
[ "$1" = -m ] || exit 1
module=$2
shift 2
if [ "$module" = coverage ]; then
    [ "$1" = json ] && exit 0  # (nothing recorded)
    shift 3  # run -m pytest
fi
for a in "$@"; do
    case $a in
        --collect-only) printf 'tests/test_r.py::test_r\n\n1 test collected in 0.01s\n'; exit 0 ;;
        --junitxml=*) printf '<testsuites><testsuite><testcase classname="tests.test_r" name="test_r" time="0.1"/></testsuite></testsuites>' >"${a#--junitxml=}"
            printf '$timescale 1ns $end\n$scope module top $end\n$var wire 1 ! clk $end\n$upscope $end\n$enddefinitions $end\n#0\n0!\n#5\n1!\n#10\n0!\n' >run.vcd ;;
    esac
done
""",
        0o755,
    )
    env = {"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there")}
    script = "remotewait;workdir:ssh://box%s;frame;testdump;command:Run the tests with coverage;testdump" % R
    got = last(out(t, script, "ssh://box%s/tests/test_r.py" % R, env=env), unsaid)
    t.check("on another machine: the .venv's pytest there", got, "tests/test_r.py: +test_r | here: 1+")
    got = last(out(t, script, "ssh://box%s/tests/test_r.py" % R, env=env), said)
    t.check("and coverage.py not there: named by its path in the project", got, "blit: No coverage was recorded (coverage.py installed for .venv/bin/python?)")
    got = out(t, script.replace("command:Run the tests with coverage", "command:Run the tests") + ";command:Show Tests;frame;command:Show the test's waves;settle;wavewait;wavedump", "ssh://box%s/tests/test_r.py" % R, env=env)
    t.check("its waves: those the run wrote there", "run.vcd" if any(l.startswith("run.vcd") for l in got) else got, "run.vcd")


def test_until_it_fails_on_another_machine(t):
    # The first run there waits for blit's pytest plugins to be written: it
    # is still run as many times as asked. (The .venv's stand-in counts its
    # runs, and fails the third.)
    setup(t)
    R = t.path("there/r")
    t.write("there/r/tests/test_d.py", "def test_list():\n    assert [1, 2, 3] == [1, 2, 4]\n\n\ndef test_flaky():\n    assert 1\n")
    t.write("there/r/.venv/bin/python", DIFF_PYTHON, 0o755)
    env = {"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there")}
    script = "remotewait;lua:blit.opt.test.max_runs = 5;workdir:ssh://box%s;frame;testdump;vim:5G;command:Run the test many times…;key:Return;testdump" % R
    got = last(out(t, script, "ssh://box%s/tests/test_d.py" % R, env=env), said)
    t.check("run until it failed, the third time", (got, read_file(R + "/.runs")), ("blit: test_flaky: 1 of 3 runs failed (33%)", "3\n"))


def test_a_junit_report_on_another_machine(t):
    # A report read there is read again when a task's run there changes it;
    # and a run's waves are looked for there.
    setup(t)
    R = t.path("there/r")
    t.write("there/r/report.xml", '<testsuites><testsuite><testcase classname="led" name="on"/></testsuite></testsuites>\n')
    t.write("there/r/new.xml", '<testsuites><testsuite><testcase classname="led" name="on"><failure message="off"/></testcase></testsuite></testsuites>\n')
    t.write("there/r/Makefile", "leds:\n\t@cp new.xml report.xml\n")
    t.write("there/r/main.c", "int main(void) { return 0; }\n")
    old = time.time() - 100
    os.utime(R + "/report.xml", (old, old))
    env = {"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there")}
    script = "remotewait;workdir:ssh://box%s;frame;testdump;command:Read test results from a JUnit report…;text:report.xml;findwait;key:Return;settle;testdump" % R
    got = last(out(t, script, "ssh://box%s/main.c" % R, env=env), unsaid)
    t.check("a report there read", got, "report.xml (JUnit): +led.on")
    got = last(out(t, script + ";buildrun:make leds;buildwait;settle;testdump", "ssh://box%s/main.c" % R, env=env), unsaid)
    t.check("and read again once a run there changed it", got, "report.xml (JUnit): xled.on")


def test_gcov_coverage(t):
    # Coverage, read with GCC's gcov from a build made with --coverage: the
    # lines run and missed, each file's share (none of a function no test calls).
    setup(t)
    gcc = None
    for c in ("g++-16", "g++-15", "g++-14", "g++-13", "g++"):
        if shutil.which(c):
            v = subprocess.run([c, "--version"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True).stdout
            if "Free Software Foundation" in v:
                gcc = c
                break
    if not gcc:
        t.skip("no GCC on %s" % t.machine)
    C = t.path("cov")
    t.write("cov/CMakeLists.txt", "cmake_minimum_required(VERSION 3.21)\nproject(cov CXX)\nenable_testing()\nadd_executable(run run.cpp)\nadd_test(NAME runs COMMAND run)\n")
    t.write(
        "cov/run.cpp",
        """int never() {
    return 3;
}

int main() {
    int sum = 0;
    for (int i = 0; i < 3; ++i) sum += i;
    return sum == 3 ? 0 : 1;
}
""",
    )
    cmake("-S", C, "-B", C + "/build", "-DCMAKE_CXX_COMPILER=" + gcc, "-DCMAKE_CXX_FLAGS=--coverage", what="testing: cannot build with coverage")
    cmake("--build", C + "/build", what="testing: cannot build with coverage")
    f = C + "/run.cpp"
    got = last(out(t, "workdir:%s;frame;command:Run the tests with coverage;testdump;coveragedump" % C, f))
    t.check("a run with coverage: the lines run and missed in the file in front, and its share", got, "here: ran 5 6 7 8, missed 1 2 | files: run.cpp=67%")
    got = last(out(t, "workdir:%s;frame;command:Run the tests with coverage;testdump;command:Show or hide coverage;coveragedump" % C, f))
    t.check("hidden", got, "here: none | files: run.cpp=67%")
    got = last(out(t, "workdir:%s;frame;command:Run the tests with coverage;testdump;key:End;text:x;coveragedump" % C, f))
    t.check("not on a file changed since", got, "here: none | files: run.cpp=67%")


def test_two_build_folders(t):
    # One source built in two folders: what either ran is run, and counted
    # once; a task's output marks the tests of the folder it ran, alone.
    setup(t)
    gcc = next((c for c in ("g++-16", "g++-15", "g++-14", "g++-13", "g++") if shutil.which(c) and "Free Software Foundation" in subprocess.run([c, "--version"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True).stdout), None)
    if not gcc:
        t.skip("no GCC on %s" % t.machine)
    C = t.path("two")
    t.write("two/CMakeLists.txt", "cmake_minimum_required(VERSION 3.21)\nproject(two CXX)\nenable_testing()\nadd_executable(run run.cpp)\nadd_test(NAME runs COMMAND run)\n")
    f = t.write("two/run.cpp", "int never() {\n    return 3;\n}\n\nint main(int argc, char**) {\n    if (argc == WANT)\n        return never() - 3;\n    return 0;\n}\n")
    for d, want in (("build", 1), ("build-b", 2)):
        cmake("-S", C, "-B", C + "/" + d, "-DCMAKE_CXX_COMPILER=" + gcc, "-DCMAKE_CXX_FLAGS=--coverage -DWANT=%d" % want, what="testing: cannot build with coverage")
        cmake("--build", C + "/" + d, what="testing: cannot build with coverage")
    got = last(out(t, "workdir:%s;frame;command:Run the tests with coverage;testdump;coveragedump" % C, f))
    t.check("the coverage of both, each line once", got, "here: ran 1 2 5 6 7 8, missed | files: run.cpp=100%")
    t.write("two/Makefile", "b:\n\t@ctest --test-dir build-b\n")
    got = run(t, C, f, "testdump;buildrun:make b;buildwait;testdump")
    t.check("CTest's output: the folder it says it ran", got, "build: .runs | build-b: +runs")


RUN_CPP = """int never() {
    return 3;
}

int main() {
    int sum = 0;
    for (int i = 0; i < 3; ++i) sum += i;
    return sum == 3 ? 0 : 1;
}
"""


def ran_missed(got):
    """Whether a coverage dump has main's loop run and never's body missed (Clang's tools count lines a little otherwise than GCC's)."""
    m = re.match(r"here: ran ([\d ]*), missed ([\d ]*) \| files: run.cpp=(\d+)%", got)
    if not m:
        return got
    return "loop ran, never missed" if "7" in m.group(1).split() and "2" in m.group(2).split() and "7" not in m.group(2).split() else got


def test_clang_coverage(t):
    # Clang's coverage: built with --coverage, read with LLVM's gcov's text
    # (it writes no JSON); built with -fprofile-instr-generate
    # -fcoverage-mapping, each test's profile merged by llvm-profdata and
    # exported by llvm-cov as lcov. And a coverage file from elsewhere loaded.
    setup(t)
    cxx = "c++" if t.mac else shutil.which("clang++")
    if not cxx or not shutil.which(cxx):
        t.skip("no Clang on %s" % t.machine)
    L = t.path("llvmcov")
    t.write("llvmcov/CMakeLists.txt", "cmake_minimum_required(VERSION 3.21)\nproject(cov CXX)\nenable_testing()\nadd_executable(run run.cpp)\nadd_test(NAME runs COMMAND run)\n")
    t.write("llvmcov/run.cpp", RUN_CPP)
    cmake("-S", L, "-B", L + "/build", "-DCMAKE_CXX_COMPILER=" + cxx, "-DCMAKE_CXX_FLAGS=--coverage", what="testing: cannot build with clang's coverage")
    cmake("--build", L + "/build", what="testing: cannot build with clang's coverage")
    got = last(out(t, "workdir:%s;frame;command:Run the tests with coverage;testdump;coveragedump" % L, L + "/run.cpp"))
    t.check("--coverage: LLVM's gcov's text read", ran_missed(got), "loop ran, never missed")
    profdata = shutil.which("llvm-profdata") or (subprocess.run(["xcrun", "-f", "llvm-profdata"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True).stdout.strip() if t.mac else "")
    if profdata:
        S = t.path("srccov")
        t.write("srccov/CMakeLists.txt", "cmake_minimum_required(VERSION 3.21)\nproject(cov CXX)\nenable_testing()\nadd_executable(run run.cpp)\nadd_test(NAME runs COMMAND run)\n")
        t.write("srccov/run.cpp", RUN_CPP)
        cmake("-S", S, "-B", S + "/build", "-DCMAKE_CXX_COMPILER=" + cxx, "-DCMAKE_CXX_FLAGS=-fprofile-instr-generate -fcoverage-mapping", what="testing: cannot build with source-based coverage")
        cmake("--build", S + "/build", what="testing: cannot build with source-based coverage")
        got = last(out(t, "workdir:%s;frame;command:Run the tests with coverage;testdump;coveragedump" % S, S + "/run.cpp"))
        t.check("source-based: the profiles merged, exported as lcov and read", ran_missed(got), "loop ran, never missed")
    # A file from elsewhere: lcov (Verilator's, a CI run's), gcov's JSON or text, coverage.py's JSON.
    t.write("llvmcov/elsewhere.info", "TN:\nSF:%s/run.cpp\nDA:2,0\nDA:6,1\nDA:7,4\nend_of_record\n" % L)
    got = last(out(t, "workdir:%s;frame;coverageread:%s/elsewhere.info;settle;coveragedump" % (L, L), L + "/run.cpp"))
    t.check("loaded from an lcov file", got, "here: ran 6 7, missed 2 | files: run.cpp=67%")


FAKE_GTEST = r"""#!/bin/sh
# A stand-in for a GoogleTest program: what --gtest_list_tests lists, and a
# run of those --gtest_filter picks, its report where --gtest_output says.
case "$*" in *--gtest_list_tests*) printf 'Math.\n  Adds\n  Subs\nText.\n  Joins\n'; exit 0;; esac
filter=; out=
for a; do case "$a" in --gtest_filter=*) filter=${a#--gtest_filter=};; --gtest_output=xml:*) out=${a#--gtest_output=xml:};; esac; done
echo "ran ${filter:-all}" >> "$(dirname "$0")/ran.txt"
picked() { [ -z "$filter" ] && return 0; case ":$filter:" in *":$1:"*) return 0;; esac; return 1; }
{
    printf '<?xml version="1.0" encoding="UTF-8"?>\n<testsuites>\n<testsuite name="Math">\n'
    picked Math.Adds && printf '<testcase name="Adds" status="run" result="completed" time="0.001" classname="Math"/>\n'
    picked Math.Subs && printf '<testcase name="Subs" status="run" result="completed" time="0.001" classname="Math"><failure message="math.cpp:9&#x0A;Expected equality" type=""/></testcase>\n'
    printf '</testsuite>\n<testsuite name="Text">\n'
    picked Text.Joins && printf '<testcase name="Joins" status="run" result="completed" time="0.001" classname="Text"/>\n'
    printf '</testsuite>\n</testsuites>\n'
} > "${out:-/dev/null}"
picked Math.Subs && exit 1
exit 0
"""


def test_a_programs_own_tests(t):
    # A GoogleTest program CTest runs as one test: its own tests listed
    # (--gtest_list_tests), by suite; run all, one (at the cursor, by its
    # TEST), or the failed again, each by its filter, its report read.
    setup(t)
    G = t.path("gt")
    t.write("gt/unit.sh", FAKE_GTEST, 0o755)
    t.write("gt/CMakeLists.txt", "cmake_minimum_required(VERSION 3.21)\nproject(gt NONE)\nenable_testing()\nadd_test(NAME unit COMMAND ${CMAKE_SOURCE_DIR}/unit.sh)\nadd_test(NAME plain COMMAND true)\n")
    m = t.write("gt/math.cpp", "#include <gtest/gtest.h>\n\nTEST(Math, Adds) { EXPECT_EQ(1 + 1, 2); }\n\nTEST(Math, Subs) { EXPECT_EQ(2 - 1, 0); }\n")
    cmake("-S", G, "-B", G + "/build")
    ran = lambda: open(G + "/ran.txt").read().strip().replace("\n", ", ") if os.path.exists(G + "/ran.txt") else "nothing"
    t.check("listed by the program, a group for each suite; CTest's other test as it was", run(t, G, m, "testdump"), "unit: Math: .Adds .Subs | unit: Text: .Joins | build: .plain | here: 3. 5.")
    t.check("all run: the program once, with none of its own left to CTest", "%s | %s" % (run(t, G, m, "command:Run the tests;testdump"), ran()), "unit: Math: +Adds xSubs | unit: Text: +Joins | build: +plain | here: 3+ 5x | ran all")
    os.remove(G + "/ran.txt")
    t.check("the test at the cursor: by its filter", "%s | %s" % (run(t, G, m, "key:Down;key:Down;command:Run the test at the cursor;testdump"), ran()), "unit: Math: +Adds .Subs | unit: Text: .Joins | build: .plain | here: 3+ 5. | ran Math.Adds")
    os.remove(G + "/ran.txt")
    t.check("the failed ones again", "%s | %s" % (run(t, G, m, "command:Run the tests;testdump;command:Run the failed tests again;testdump"), ran()), "unit: Math: +Adds xSubs | unit: Text: +Joins | build: +plain | here: 3+ 5x | ran all, ran Math.Subs")


# The .venv's stand-in for pytest, of a file with classes: test_new is listed
# from the second time on (written since); each run's ids go to args.txt.
CART_PYTHON = r"""#!/bin/sh
[ "$1" = -m ] || exit 1
shift 2
ids=
for a in "$@"; do
    case $a in
        --collect-only)
            echo . >> collected.txt
            for i in TestCart::test_from_base TestCart::test_sync TestCart::TestTotals::test_LONG test_alone; do echo "tests/test_cart.py::$i"; done
            [ "$(wc -l < collected.txt)" -ge 2 ] && echo tests/test_cart.py::test_new
            printf 'tests/test_other.py::test_cart_elsewhere\n\n6 tests collected in 0.01s\n'; exit 0 ;;
        --junitxml=*) report=${a#--junitxml=} ;;
        *::*) ids="$ids $a" ;;
    esac
done
echo "${ids:-all}" >> args.txt
{
    printf '<testsuites><testsuite>'
    for i in ${ids:-tests/test_cart.py::TestCart::test_from_base tests/test_cart.py::TestCart::test_sync tests/test_cart.py::TestCart::TestTotals::test_LONG tests/test_cart.py::test_alone tests/test_other.py::test_cart_elsewhere}; do
        class=$(echo "${i%::*}" | sed 's/\.py//; s/::/./g; s,/,.,g')
        case $i in
            *test_LONG) printf '<testcase classname="%s" name="%s" time="0.25"><failure message="assert 41.5 == 42.0">no</failure></testcase>' "$class" "${i##*::}" ;;
            *sync) printf '<testcase classname="%s" name="%s" time="1.5"/>' "$class" "${i##*::}" ;;
            *elsewhere) printf '<testcase classname="%s" name="%s" time="0.5"/>' "$class" "${i##*::}" ;;
            *) printf '<testcase classname="%s" name="%s" time="0.01"/>' "$class" "${i##*::}" ;;
        esac
    done
    printf '</testsuite></testsuites>'
} >"$report"
""".replace("LONG", LONG)
CART_PY = """class TestCart(Base):
    def setup_method(self):
        self.cart = Cart()

    def test_sync(self):
        pass

    class TestTotals:
        def test_LONG(self):
            assert 1


def test_alone():
    pass


def test_new():
    pass
""".replace("LONG", LONG)


def cart(t):
    setup(t)
    t.write("cart/.venv/bin/python", CART_PYTHON, 0o755)
    t.write("cart/tests/test_other.py", "def test_cart_elsewhere():\n    pass\n")
    return t.path("cart"), t.write("cart/tests/test_cart.py", CART_PY)


def test_a_files_tests_and_a_classs(t):
    # "Run the tests in this file" and "Run the tests in this class":
    # pytest's by their ids, a base's too, which the file does not define;
    # one written since they were listed looked for first.
    P, f = cart(t)
    asked = lambda: read_file(P + "/args.txt").split("\n")[-2].replace("tests/test_cart.py::", "").split()
    long = "TestCart::TestTotals::test_" + LONG
    ids = "TestCart::test_from_base TestCart::test_sync " + long
    run(t, P, f, "testdump;command:Run the tests in this file;testdump")
    t.check("the file's: one written since too, no other file's", asked(), (ids + " test_alone test_new").split())
    run(t, P, f, "testdump;vim:3G;command:Run the tests in this class;testdump")
    t.check("the class's: a base's and a nested class's too", asked(), ids.split())
    run(t, P, f, "vim:10G;command:Run the tests in this class;testdump")
    t.check("the innermost class's, asked for before they are found", asked(), [long])
    got = last(out(t, "workdir:%s;frame;testdump;vim:13G;command:Run the tests in this class" % P, f), said)
    t.check("in no class: said", got, "blit: No test class around the cursor")
    got = last(out(t, "workdir:%s;frame;testdump;command:Run the tests in this file" % P, t.write("cart/shop.py", "x = 1\n")), said)
    t.check("a file with none: said", got, "blit: No tests in shop.py")


def test_why_first_and_the_slowest(t):
    P, f = cart(t)
    ran = "command:Run the tests;testdump;command:Show Tests;frame;"
    shown = lambda keys, cols=100: last(out(t, "workdir:%s;frame;%s%stestdump:drawn:%d" % (P, ran, keys, cols), f), unsaid).split(" ;; ")
    t.check("the name is 90 characters", len("test_" + LONG), 90)
    got = [r for r in shown("") if r.startswith("\u2717")]
    t.check("at 100 columns: why it failed, its name cut, its time", [(r.split(" | ")[1], r.split(" | ")[2][:10], r.split(" | ")[2][-1], r.split(" | ")[3]) for r in got], [("assert 41.5 == 42.0", "test_total", "\u2026", "250 ms")])
    got = [r for r in shown("", 36) if r.startswith("\u2717")]
    t.check("in a narrow panel too", [r.split(" | ")[1] for r in got], ["assert 41.5 == 42.0"])
    names = lambda rows: [(r.split(" | ")[0][2:], r.split(" | ")[-2][:10]) for r in rows]
    t.check("the slowest first", names(shown("key:shift+S;")), [("1500 ms", "test_sync"), ("500 ms", "test_cart_"), ("250 ms", "test_total"), ("10 ms", "test_from_"), ("10 ms", "test_alone"), ("", "test_new")])
    t.check("only those that passed", names(shown("key:shift+S;key:shift+P;"))[:3], [("1500 ms", "test_sync"), ("500 ms", "test_cart_"), ("10 ms", "test_from_")])
    got = out(t, "workdir:%s;frame;%skey:/;text:SYNC;key:Return;key:shift+S;testdump:drawn:100;key:Escape;testdump:drawn:100" % (P, ran), f)
    got = [l for l in got if unsaid(l)][-2:]
    t.check("with a text; Esc: all, under their files again", (got[0], len(got[1].split(" ;; ")), got[1].startswith("\u2713 |")), ("\u2713 1500 ms | test_sync | tests/test_cart.py", 6, True))


def test_the_flaky_ones(t):
    # Slowest first, flaky only and a text, together: test_flaky has passed and failed with nothing saved between.
    setup(t)
    f = t.write("d/tests/test_d.py", "def test_list():\n    assert [1, 2, 3] == [1, 2, 4]\n\n\ndef test_flaky():\n    assert 1\n")
    t.write("d/.venv/bin/python", DIFF_PYTHON, 0o755)
    script = "lua:blit.opt.test.max_runs = 5;workdir:%s;frame;testdump;vim:5G;command:Run the test many times…;key:Return;testdump;command:Show Tests;frame;key:shift+L;key:shift+S;testdump:drawn:100;key:/;text:flak;key:Return;testdump:drawn:100"
    got = [l for l in out(t, script % t.path("d"), f) if unsaid(l)][-2:]
    row = "\u2717  | 1 of 3 runs failed (33%): AssertionError: 3 != 2 | test_flaky | flaky \u00b7 tests/test_d.py"
    t.check("flaky only, slowest first, and with a text", got, [row, row])


def test_a_cpp_files_tests_and_a_suites(t):
    setup(t)
    G = t.path("gt")
    t.write("gt/unit.sh", FAKE_GTEST, 0o755)
    t.write("gt/CMakeLists.txt", "cmake_minimum_required(VERSION 3.21)\nproject(gt NONE)\nenable_testing()\nadd_test(NAME unit COMMAND ${CMAKE_SOURCE_DIR}/unit.sh)\nadd_test(NAME plain COMMAND true)\n")
    m = t.write("gt/math.cpp", "#include <gtest/gtest.h>\n\nclass Math : public testing::Test {\n};\n\nTEST_F(Math, Adds) { EXPECT_EQ(1 + 1, 2); }\n\nTEST_F(Math, Subs) { EXPECT_EQ(2 - 1, 0); }\n\nTEST(Text, Joins) {\n}\n")
    cmake("-S", G, "-B", G + "/build")
    ran = lambda: read_file(G + "/ran.txt").split("\n")[-2]
    got = run(t, G, m, "testdump;command:Run the tests in this file;testdump")
    t.check("the file's, not CTest's other", (got, ran()), ("unit: Math: +Adds xSubs | unit: Text: +Joins | build: .plain | here: 6+ 8x 10+", "ran all"))  # (all of its program's: no filter)
    run(t, G, m, "testdump;vim:3G;command:Run the tests in this class;testdump")
    t.check("the suite's, from its fixture", ran(), "ran Math.Adds:Math.Subs")
    run(t, G, m, "testdump;vim:11G;command:Run the tests in this class;testdump")
    t.check("another suite's", ran(), "ran Text.Joins")


def test_a_programs_name_inside_anothers(t):
    # A program and a CTest test whose names are the start or the end of
    # others' (unit_fast and unit, math_slow and math): each listed, and
    # each run once.
    setup(t)
    G = t.path("gs")
    t.write("gs/unit_fast", FAKE_GTEST.replace("echo \"ran ", "echo \"fast "), 0o755)
    t.write("gs/unit", FAKE_GTEST.replace("echo \"ran ", "echo \"unit "), 0o755)
    t.write("gs/CMakeLists.txt", "cmake_minimum_required(VERSION 3.21)\nproject(gs NONE)\nenable_testing()\nadd_test(NAME math_slow COMMAND ${CMAKE_SOURCE_DIR}/unit_fast)\nadd_test(NAME math COMMAND ${CMAKE_SOURCE_DIR}/unit)\nadd_test(NAME plain COMMAND true)\n")
    m = t.write("gs/notes.txt", "x\n")
    cmake("-S", G, "-B", G + "/build")
    t.check("both programs' tests listed", run(t, G, m, "testdump"), "math_slow: Math: .Adds .Subs | math_slow: Text: .Joins | math: Math: .Adds .Subs | math: Text: .Joins | build: .plain")
    run(t, G, m, "command:Run the tests;testdump")
    t.check("all run: each program once", sorted(read_file(G + "/ran.txt").split("\n")), ["", "fast all", "unit all"])


def test_a_presets_layout(t):
    # A preset's layout: configured into build/debug, one level in.
    setup(t)
    Q = t.path("q")
    t.write("q/CMakeLists.txt", CMAKELISTS)
    t.write("q/check.cpp", CHECK_CPP)
    cmake("-S", Q, "-B", Q + "/build/debug", what="testing: cannot configure build/debug")
    t.check("a build folder one level in (build/debug)", last(out(t, "workdir:%s;frame;testdump" % Q, Q + "/check.cpp")), "debug: .adds .breaks")
    t.write("empty/a.txt", "")
    got = last(out(t, "workdir:%s;frame;testdump" % t.path("empty"), t.path("empty/a.txt")))
    t.check("none: where they would have been looked for", got, "No tests found: CTest's are found in a build folder that has been configured, pytest's beside a test_*.py, Vitest's and Jest's beside a package.json that names them, and a build's test task (make test) in the Build tab")


def test_a_task_that_runs_tests(t):
    # A task of the Build tab's that runs a test program: its tests marked
    # here as its output says how each went (tests/output: the real output of
    # GoogleTest 1.17.0's and Catch2 3.8.1's programs and CTest 4.5's run, as
    # tests/build.sh says), added under the task where no runner here has
    # them, with their marks where they are defined; one run from here runs
    # the task again.
    P, pytest, py = project(t)
    O = os.path.join(t.here, "output")
    G = t.path("gt")
    t.write(
        "gt/tests/gtest_math.cpp",
        """#include <gtest/gtest.h>
#include "../math.h"

TEST(Math, Adds) {
    EXPECT_EQ(add(1, 2), 3);
}

TEST(Math, Breaks) {
    EXPECT_EQ(add(1, 2), 4);
    EXPECT_TRUE(add(2, 2) == 5) << "two and two";
}

TEST(Math, Later) {
    GTEST_SKIP() << "not yet";
}
""",
    )
    t.write("gt/Makefile", 'gtest:\n\t@echo ran >>runs.log; cat "%s/gtest.txt"; exit 1\ncatch2:\n\t@cat "%s/catch2-durations.txt"; exit 1\n' % (O, O))
    g = G + "/tests/gtest_math.cpp"
    got = last(out(t, "workdir:%s;frame;buildrun:make gtest;buildwait;testdump" % G, g), unsaid)
    t.check("GoogleTest's, from a task's output: under the task, and their marks", got, "make gtest (GoogleTest): +Math.Adds xMath.Breaks -Math.Later | here: 4+ 8x 13.")
    got = last(out(t, "workdir:%s;frame;testdump;buildrun:make catch2;buildwait;testdump" % G, g), unsaid)
    t.check("Catch2's (each named, with --durations yes), the tab looked at first", got, "make catch2 (Catch2): +adds numbers xbreaks on purpose -skipped for now")
    if os.path.exists(G + "/runs.log"):
        os.remove(G + "/runs.log")
    out(t, "workdir:%s;frame;buildrun:make gtest;buildwait;testdump;command:Run the failed tests again;buildwait;builddump" % G, g)
    with open(G + "/runs.log") as f:
        got = str(len(f.read().splitlines()))
    t.check("one of them run from here: the task again", got, "2")
    t.write("p/Makefile", 'ctest:\n\t@cat "%s/ctest.txt"; exit 1\n' % O)
    c = P + "/check.cpp"
    t.check(
        "CTest's own lines: the folder's tests of those names marked (one it has not, added)",
        run(t, P, c, "buildrun:make ctest;buildwait;testdump"),
        "build: +adds xbreaks" + py(" | tests/test_math.py: .test_adds .test_fails") + " | make ctest (CTest): -later",
    )
    t.check(
        "and with the tab looked at first",
        run(t, P, c, "testdump;buildrun:make ctest;buildwait;testdump"),
        "build: +adds xbreaks" + py(" | tests/test_math.py: .test_adds .test_fails") + " | make ctest (CTest): -later",
    )
    os.remove(P + "/Makefile")


def test_several_tasks_that_run_tests(t):
    # Tests that only the Build tab's tasks run, of two of them: run again,
    # each task is, one after the other.
    setup(t)
    O = os.path.join(t.here, "output")
    G = t.path("st")
    f = t.write("st/a.txt", "x\n")
    t.write("st/Makefile", 'gtest:\n\t@echo gtest >>runs.log; cat "%s/gtest.txt"; exit 1\ncatch2:\n\t@echo catch2 >>runs.log; cat "%s/catch2-durations.txt"; exit 1\n' % (O, O))
    both = "workdir:%s;frame;testdump;buildrun:make gtest;buildwait;buildrun:make catch2;buildwait;testdump;" % G
    for name in ("Run the failed tests again", "Run the tests"):
        if os.path.exists(G + "/runs.log"):
            os.remove(G + "/runs.log")
        out(t, both + "command:%s;buildwait;settle;buildwait;settle" % name, f)
        t.check(name + ": both tasks", read_file(G + "/runs.log").split(), ["gtest", "catch2", "gtest", "catch2"])


def test_a_make_test_target(t):
    # A Makefile's test target (as blit's own C template writes), where no
    # runner here lists its tests: one entry, that runs the task and is
    # marked by how it ended.
    setup(t)
    M = t.path("mk")
    t.write("mk/main.c", "int main(void) { return 0; }\n")
    t.write("mk/Makefile", "all:\n\t@true\ntest:\n\t@echo ran >>runs.log; test ! -e fails\n")
    got = last(out(t, "workdir:%s;frame;buildwait;testdump" % M, M + "/main.c"), unsaid)
    t.check("found, not run", got, "Build tab: .make test")
    got = last(out(t, "workdir:%s;frame;buildwait;testdump;command:Run the tests;buildwait;testdump" % M, M + "/main.c"), unsaid)
    t.check("run from here: the task, passed", got, "Build tab: +make test")
    t.write("mk/fails", "yes\n")
    got = last(out(t, "workdir:%s;frame;buildwait;testdump;command:Run the tests;buildwait;testdump" % M, M + "/main.c"), unsaid)
    t.check("and failed", got, "Build tab: xmake test")


def test_the_build_first(t):
    # The folder's build first (CMake's Build, here), and the tests only if it
    # went well: a check.cpp whose breaks passes now is built before they run;
    # one that does not compile says so, and nothing runs.
    P, pytest, py = project(t)
    c = P + "/check.cpp"
    newer(t, P + "/build", c, CHECK_CPP.replace('return std::puts("2 + 2 is not 5"), 1;', 'return std::puts("fixed"), 0;'))
    t.check("the build before the tests: what they run is what was built", run(t, P, c, "command:Run the tests;testdump"), "build: +adds +breaks" + py(" | tests/test_math.py: +test_adds xtest_fails"))
    newer(t, P + "/build", c, "int main( {\n")
    lines = [l for l in out(t, "workdir:%s;frame;command:Run the tests;testdump" % P, P + "/tests/test_math.py") if not re.match(r"(Warning|  )", l)]
    got = "".join(re.sub(r" \| here:( [0-9]+[.+x])*$", "", l) + " " for l in lines[-2:])  # (the marks in the file in front, there once its syntax is read: not what is tested)
    t.check("a build that fails: it says so, and no test runs", got, "blit: Build failed: the tests did not start build: .adds .breaks" + py(" | tests/test_math.py: .test_adds .test_fails") + " ")


def test_no_ctest(t):
    # A configured build folder, and no ctest to ask (the user's shell keeps
    # the PATH it is given, which has none): said, not just "No tests found".
    setup(t)
    C = t.path("conly")
    t.write("conly/CMakeLists.txt", "cmake_minimum_required(VERSION 3.21)\nproject(c NONE)\nenable_testing()\nadd_test(NAME t COMMAND true)\n")
    subprocess.run(["cmake", "-S", C, "-B", C + "/build"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    bare = t.path("bare")
    subprocess.run(["sh", "-c", '. "$1/without.sh" && without "$2" ctest cmake', "sh", t.here, bare], check=True)
    plainsh = t.write("plainsh", '#!/bin/sh\nshift\nexec /bin/sh -c "$@"\n', 0o755)
    env = {"SHELL": plainsh, "PATH": bare}
    got = last(out(t, "workdir:%s;frame;testdump" % C, C + "/CMakeLists.txt", env=env), unsaid)
    t.check("ctest not installed: said where the tests would be", got, "No tests found: ctest is not installed on %s" % t.machine)
    # And where pytest's tests are found beside them (a .venv's Python that
    # answers as pytest would): said above those, not only when there are none.
    t.write("conly/tests/test_v.py", TEST_V)
    t.write("conly/.venv/bin/python", '#!/bin/sh\nprintf "tests/test_v.py::test_one\\ntests/test_v.py::test_two\\n\\n2 tests collected in 0.01s\\n"\n', 0o755)
    got = last(out(t, "workdir:%s;frame;command:Show Tests;frame;testdump" % C, C + "/CMakeLists.txt", env=env), unsaid)
    t.check("ctest not installed, pytest's tests found: said above them", got, "ctest is not installed on %s, so CTest's tests are not listed | tests/test_v.py: .test_one .test_two" % t.machine)


LIVE_PY = '''import time

import pytest

X = 1


def test_first():
    assert X == 2


class TestGroup:
    def test_in(self):
        pass

    @pytest.mark.parametrize("n", [1, 2])
    def test_case(self, n):
        assert n < 2


@pytest.mark.skip(reason="not now")
def test_skipped():
    pass


def test_slow():
    time.sleep(3)  # (deliberate: a test still running while the others are marked)
'''


def test_live_pytest(t):
    # pytest's tests marked as each ends (blit's plugin says so in the
    # output, which the Tests tab reads as it comes): a failure with the line
    # in its test's file and its message, which is a problem there too; a
    # class and a test's cases a level in, in the tab; and "Run the tests on
    # each save": a file saved, the failed ones again.
    setup(t)
    if not has_pytest():
        t.skip("no pytest")
    t.write("live/tests/test_live.py", LIVE_PY)
    P, f = t.path("live"), t.path("live/tests/test_live.py")
    got = last(out(t, "workdir:%s;frame;command:Run the tests;testdump:live:5" % P, f), unsaid)
    t.check("as they end, the run going on", got,
            "running: xtest_first@test_live.py:9 (assert 1 == 2) +test_in +test_case[1] xtest_case[2]@test_live.py:18 (assert 2 < 2) -test_skipped")
    got = out(t, "workdir:%s;frame;command:Run the tests;testdump;command:Show Tests;testdump:rows;buildmarks;problemsdump" % P, f)
    t.check("the tab: the class and the test's cases a level in", [l for l in got if l.startswith("tests/test_live.py")][-1],
            "tests/test_live.py (pytest) 6 |   xtest_first |   TestGroup 3 |     +test_in |     test_case 2 |       +test_case[1] |       xtest_case[2] |   -test_skipped |   +test_slow")
    t.check("a failure at its line, in the file", [l for l in got if "9:" in l][0], "9:5-17E")
    t.check("and in the problems", [l for l in got if l.startswith("button:")][-1].split(" | ")[3:], [">E 9 assert 1 == 2 (test_first)", "E 18 assert 2 < 2 (test_case[2])"])
    got = last(out(t, "workdir:%s;frame;command:Run the tests;testdump;command:Test on each save;key:ctrl+End;text:X = 2\n;command:Save;testdump" % P, f), unsaid)
    t.check("saved: the failed ones run again", got, "tests/test_live.py: +test_first +test_in +test_case[1] xtest_case[2] -test_skipped +test_slow | here: 8+ 13+ 17+ 17x 22. 26+")
TWISTER = """<?xml version='1.0' encoding='utf-8'?>
<testsuites>
<testsuite name="qemu_cortex_m3" time="12.1" tests="3" failures="1" errors="0" skipped="1">
<testcase classname="kernel.common" name="kernel.common.timing" time="1.2" />
<testcase classname="kernel.common" name="kernel.common.misra" time="0.8"><failure message="failed" type="failure">Assertion failed at main.c:12</failure></testcase>
<testcase classname="kernel.common" name="kernel.common.nano" time="0"><skipped type="skipped" message="filtered" /></testcase>
</testsuite>
</testsuites>
"""

PIO = """<?xml version="1.0" ?>
<testsuites name="PlatformIO" tests="2" errors="0" failures="0" skipped="0">
<testsuite name="nucleo_f401re:test_blink" tests="2">
<testcase name="test_led_on" classname="nucleo_f401re.test_blink" time="0.01"/>
<testcase name="test_led_off" classname="nucleo_f401re.test_blink" time="0.01"/>
</testsuite>
</testsuites>
"""


def test_a_junit_report(t):
    # On-target tests: a JUnit report read into the tab under its name (pio
    # test --junit-output-path's), read again when a task's run changes it;
    # twister's own (twister-out/twister_report.xml) read once a run writes it.
    setup(t)
    Z = t.path("z")
    t.write("z/report.xml", PIO)
    t.write("z/Makefile", "pio:\n\t@sed -i.was 's/name=\"test_led_off\" classname=\"nucleo_f401re.test_blink\" time=\"0.01\"\\/>/name=\"test_led_off\" classname=\"nucleo_f401re.test_blink\"><failure message=\"LED stayed on\"\\/><\\/testcase>/' report.xml\ntwister:\n\t@mkdir -p twister-out && cp twister.xml twister-out/twister_report.xml\n")
    t.write("z/twister.xml", TWISTER)
    t.write("z/main.c", "int main(void) { return 0; }\n")
    f = Z + "/main.c"
    got = out(t, "workdir:%s;frame;command:Read test results from a JUnit report…;text:report.xml;key:Return;testdump" % Z, f)
    t.check("read: under the report's name", (last(got, said), last(got, unsaid)), ("blit: report.xml: 2 passed", "report.xml (JUnit): +nucleo_f401re.test_blink.test_led_on +nucleo_f401re.test_blink.test_led_off"))
    got = out(t, "workdir:%s;frame;command:Read test results from a JUnit report…;text:report.xml;key:Return;buildrun:make pio;buildwait;testdump" % Z, f)
    t.check("read again when a run changes it", (last(got, said), last(got, unsaid)), ("blit: report.xml: 1 failed, 1 passed", "report.xml (JUnit): +nucleo_f401re.test_blink.test_led_on xnucleo_f401re.test_blink.test_led_off"))
    got = out(t, "workdir:%s;frame;buildrun:make twister;buildwait;testdump" % Z, f)
    t.check("twister's, once a run writes it", (last(got, said), last(got, unsaid)), ("blit: twister_report.xml: 1 failed, 1 passed, 1 skipped", "twister_report.xml (JUnit): +kernel.common.timing xkernel.common.misra -kernel.common.nano"))
    t.check("one of them run from here: what writes the report said", last(out(t, "workdir:%s;frame;buildrun:make twister;buildwait;testdump;command:Run the failed tests again" % Z, f), said), "blit: Those came from twister_report.xml: run what writes it (twister, pio test, a task), and the Tests tab reads it again once it changes")
    t.check("not a report", last(out(t, "workdir:%s;frame;command:Read test results from a JUnit report…;text:main.c;key:Return" % Z, f), said), "blit: main.c has no test cases (a JUnit report has <testcase>s)")


def test_pytests_own_junit_report(t):
    # pytest --junitxml's report: the pytest tests here marked, none added.
    V = venv_project(t)
    t.write("venv/r.xml", '<testsuites><testsuite><testcase classname="tests.test_v" name="test_one"/><testcase classname="tests.test_v" name="test_two"><failure message="no"/></testcase>'
            '<testcase classname="tests.test_v" name="test_p[1]"/><testcase classname="tests.test_v" name="test_gone"/></testsuite></testsuites>\n')
    got = run(t, V, V + "/tests/test_v.py", "testdump;command:Read test results from a JUnit report…;text:r.xml;key:Return;settle;testdump")
    t.check("those here marked, one that is not added", got, "tests/test_v.py: +test_one xtest_two +test_p[1] .test_p[2] | r.xml (JUnit): +tests.test_v.test_gone | here: 1+ 5x 10+ 10.")
    got = run(t, V, V + "/tests/test_v.py", "command:Read test results from a JUnit report…;text:r.xml;key:Return;settle;testdump")
    t.check("read before the tests were found: the same", got, "tests/test_v.py: +test_one xtest_two +test_p[1] .test_p[2] | r.xml (JUnit): +tests.test_v.test_gone | here: 1+ 5x 10+ 10.")


# The .venv's stand-in for pytest: test_list fails comparing two lists;
# test_flaky passes its first two runs (a count in .runs) and fails after.
DIFF_PYTHON = r"""#!/bin/sh
[ "$1" = -m ] || exit 1
shift 2
ids= report=/dev/null
for a in "$@"; do
    case $a in
        --collect-only) printf 'tests/test_d.py::test_list\ntests/test_d.py::test_flaky\n\n2 tests collected in 0.01s\n'; exit 0 ;;
        --junitxml=*) report=${a#--junitxml=} ;;
        *::*) ids="$ids ${a#*::}" ;;
    esac
done
echo "$*" > args.txt
n=$(cat .runs 2>/dev/null || echo 0); n=$((n+1)); echo $n > .runs
status=0
{
    printf '<testsuites><testsuite>'
    for t in ${ids:-test_list test_flaky}; do
        if [ "$t" = test_list ]; then
            printf '<testcase classname="tests.test_d" name="test_list" time="0.1"><failure message="assert [1, 2, 3] == [1, 2, 4]">def test_list():\n&gt;       assert [1, 2, 3] == [1, 2, 4]\nE       assert [1, 2, 3] == [1, 2, 4]\nE         At index 2 diff: 3 != 4 (&#8594; caf&#xE9;)\n\ntests/test_d.py:2: AssertionError</failure></testcase>'
            status=1
        elif [ $n -ge 3 ]; then
            printf '<testcase classname="tests.test_d" name="test_flaky" time="0.1"><failure message="AssertionError: 3 != 2">AssertionError: 3 != 2</failure></testcase>'
            echo 'E       AssertionError: 3 != 2' >&2
            status=1
        else
            printf '<testcase classname="tests.test_d" name="test_flaky" time="0.1"/>'
        fi
    done
    printf '</testsuite></testsuites>'
} >"$report"
exit $status
"""


def test_a_failure_in_colour(t):
    # pytest run in colour: its report cannot hold an ESC and writes each as
    # #x1B; the failure's text, what the test printed and the diff have none.
    setup(t)
    t.write("d/tests/test_d.py", "def test_list():\n    assert [1, 2, 3] == [1, 2, 4]\n\n\ndef test_flaky():\n    assert 1\n")
    t.write("d/.venv/bin/python", DIFF_PYTHON.replace("E       assert [1, 2, 3] == [1, 2, 4]", "#x1B[1m#x1B[31mE       assert [1, 2, 3] == [1, 2, 4]#x1B[0m"), 0o755)
    got = last(out(t, "workdir:%s;frame;command:Run the tests;testdump;command:Show the test's failure;testfailure" % t.path("d"), t.path("d/tests/test_d.py")))
    t.check("no colour codes in the failure", ("x1B" in got, "[31m" in got, "E       assert [1, 2, 3] == [1, 2, 4] | " in got), (False, False, True))


def test_a_failure_as_a_diff_until_it_fails(t):
    # "Show the test's failure": the values the assertion compared, under
    # each other, where they differ lit, above the failure's text. "Run the
    # test many times", one at a time: run again until a run fails, how many
    # it was said, and one that passed the runs before it is flaky. python.pytest_args: more
    # words for pytest.
    setup(t)
    t.write("d/tests/test_d.py", "def test_list():\n    assert [1, 2, 3] == [1, 2, 4]\n\n\ndef test_flaky():\n    assert 1\n")
    t.write("d/.venv/bin/python", DIFF_PYTHON, 0o755)
    D = t.path("d")
    f = D + "/tests/test_d.py"
    got = last(out(t, "workdir:%s;frame;command:Run the tests;testdump;command:Show the test's failure;testfailure" % D, f))
    t.check("the failure: the two lists, and its text", got,
            "tests/test_d.py · test_list failed | assert [1, 2, 3] == [1, 2, 4] |  | left:  [1, 2, 3] | right: [1, 2, 4] |  | The failure | def test_list(): | >       assert [1, 2, 3] == [1, 2, 4] | "
            "E       assert [1, 2, 3] == [1, 2, 4] | E         At index 2 diff: 3 != 4 (→ café) |  | tests/test_d.py:2: AssertionError")
    os.remove(D + "/.runs")
    got = last(out(t, "lua:blit.opt.test.max_runs = 5;lua:blit.opt.python.pytest_args = '-x --tb=short';workdir:%s;frame;testdump;vim:5G;command:Run the test many times…;key:Return;testdump" % D, f), said)
    t.check("failed on its third run: flaky", got, "blit: test_flaky: 1 of 3 runs failed (33%)")
    t.check("python.pytest_args given to pytest", "-x --tb=short" in read_file(D + "/args.txt"), True)
    os.remove(D + "/.runs")
    t.write("d/.runs", "-10\n")
    got = last(out(t, "lua:blit.opt.test.max_runs = 4;workdir:%s;frame;testdump;vim:5G;command:Run the test many times…;key:Return;testdump" % D, f), said)
    t.check("none failed: said", got, "blit: test_flaky: 4 runs passed")


def read_file(path):
    with open(path) as f:
        return f.read()


COCOTB_V = """module counter(input clk, input rst, output reg [7:0] count);
  always @(posedge clk) if (rst) count <= 0; else count <= count + 1;
endmodule
"""

COCOTB_PY = """import cocotb
from cocotb.clock import Clock
from cocotb.triggers import RisingEdge, ClockCycles


@cocotb.test()
async def counts_up(dut):
    cocotb.start_soon(Clock(dut.clk, 10, unit="ns").start())
    dut.rst.value = 1
    await ClockCycles(dut.clk, 2)
    dut.rst.value = 0
    await ClockCycles(dut.clk, 5)
    seen = int(dut.count.value)
    assert seen >= 4


@cocotb.test()
async def wraps_wrongly(dut):
    cocotb.start_soon(Clock(dut.clk, 10, unit="ns").start())
    dut.rst.value = 1
    await RisingEdge(dut.clk)
    dut.rst.value = 0
    await ClockCycles(dut.clk, 3)
    assert int(dut.count.value) == 99, "count is not 99"
"""

COCOTB_MK = """SIM ?= icarus
TOPLEVEL_LANG ?= verilog
VERILOG_SOURCES += $(PWD)/counter.v
COCOTB_TOPLEVEL = counter
COCOTB_TEST_MODULES = test_counter
include $(shell cocotb-config --makefiles)/Makefile.sim
"""


def test_cocotb(t):
    # cocotb's testbenches (a Makefile that includes cocotb's, its test
    # modules' @cocotb.test functions): listed as module.test, run by make
    # with waves on, each marked as cocotb's results.xml says (a failure's
    # message), one run alone (COCOTB_TEST_FILTER), its waves (w) the dump
    # the run wrote, and debugged (d): debugpy in the simulator's Python,
    # blit's debugger attached, stopped at a breakpoint in the testbench.
    t.tool("cocotb-config")
    t.tool("iverilog")
    t.write("c/counter.v", COCOTB_V)
    py = t.write("c/test_counter.py", COCOTB_PY)
    t.write("c/Makefile", COCOTB_MK)
    P = t.path("c")
    t.check("found: module.test", run(t, P, py, "testdump"), "cocotb: .test_counter.counts_up .test_counter.wraps_wrongly")
    t.check("run: as results.xml says", run(t, P, py, "command:Run the tests;testdump"), "cocotb: +test_counter.counts_up xtest_counter.wraps_wrongly")
    t.check("one run alone", run(t, P, py, "testdump;command:Show Tests;frame;key:Return;testdump"), "cocotb: +test_counter.counts_up .test_counter.wraps_wrongly")
    lines = [l for l in out(t, "workdir:%s;frame;command:Run the tests;testdump;command:Show the test's waves;wavewait;wavedump" % P, py) if not l.startswith("[")]
    t.check("its waves: the dump the run wrote", "waves" if any(l.startswith("counter.fst") for l in lines) else " ;; ".join(lines), "waves")
    # Debugged: a breakpoint on the line after the count is read, its value there.
    got = run(t, P, py, "testdump;break:14;command:Show Tests;frame;key:d;buildtextwait:waiting for blit;debugwait:stopped;debugdump")
    t.check("debugged: stopped at the breakpoint in the testbench, its locals", re.sub(r"dut=.*seen", "dut=... seen", got), "stopped (breakpoint); stack: counts_up@14; vars: dut=... seen=4")


def test_the_tests_a_change_touches(t):
    # pytest-testmon's idea, by imports: core.py changed reaches api.py,
    # which test_api.py imports; test_other.py imports neither and is not
    # run. Nothing changed: said, nothing run. (A C++ source reaching the
    # tests that include its header: tests/testpick_test.cpp.)
    t.init(INIT.replace("blit.opt.git.enabled = false\n", ""))
    if not has_pytest():
        t.skip("no pytest")
    t.write("tc/pkg/__init__.py", "")
    t.write("tc/pkg/core.py", "def two():\n    return 2\n")
    t.write("tc/pkg/api.py", "from pkg.core import two\n\n\ndef four():\n    return two() * 2\n")
    t.write("tc/pkg/other.py", "def one():\n    return 1\n")
    t.write("tc/tests/test_api.py", "from pkg.api import four\n\n\ndef test_four():\n    assert four() == 4\n")
    t.write("tc/tests/test_other.py", "from pkg.other import one\n\n\ndef test_one():\n    assert one() == 1\n")
    t.write("tc/conftest.py", "")
    P = t.path("tc")
    env = dict(t.env)
    env.update({"GIT_CONFIG_GLOBAL": "/dev/null", "GIT_CONFIG_SYSTEM": "/dev/null"})
    for args in (["init", "-q", "-b", "main"], ["add", "-A"], ["-c", "user.name=t", "-c", "user.email=t@example.invalid", "commit", "-q", "-m", "Start"]):
        subprocess.run(["git", "-C", P] + args, env=env, check=True, stdout=subprocess.DEVNULL)
    f = P + "/pkg/core.py"
    got = out(t, "workdir:%s;frame;testdump;command:Run the tests the change touches;messagewait:Nothing has changed" % P, f)
    t.check("nothing changed: said", last(got, said), "blit: Nothing has changed since the last commit")
    t.write("tc/pkg/core.py", "def two():\n    return 1 + 1\n")
    t.write("tc/pkg/new.py", "X = 1\n")  # (a new source file: changed too, though nothing imports it)
    got = out(t, "workdir:%s;frame;testdump;command:Run the tests the change touches;settle;testdump" % P, f)
    t.check("core.py changed: test_api.py's test, not test_other.py's", last(got, unsaid), "tests/test_api.py: +test_four | tests/test_other.py: .test_one")
    t.check("and said so", [l for l in got if "the change touches" in l][-1:], ["blit: Running the 1 test the change touches (2 files changed)"])
    # Names git would quote (and octal digits): a letter past ASCII, a quotation mark.
    subprocess.run(["git", "-C", P, "checkout", "-q", "pkg/core.py"], env=env, check=True)
    os.remove(P + "/pkg/new.py")
    t.write("tc/tests/test_größe.py", "def test_size():\n    assert True\n")
    got = out(t, "workdir:%s;frame;testdump;command:Run the tests the change touches;settle;testdump" % P, f)
    t.check("a new file with a letter past ASCII in its name", last(got, unsaid).replace("test_gro\u0308\u00dfe", "test_größe"), "tests/test_api.py: .test_four | tests/test_größe.py: +test_size | tests/test_other.py: .test_one")


MUT_OPS = "def clamp(x, lo, hi):\n    if x < lo:\n        return lo\n    if x > hi:\n        return hi\n    return x\n\n\ndef scale(x, k=2):\n    return x * k\n"
MUT_TEST = "from calc.ops import clamp, scale\n\n\ndef test_clamp():\n    assert clamp(5, 0, 10) == 5\n    assert clamp(-1, 0, 10) == 0\n\n\ndef test_scale():\n    assert scale(3) == 6\n"


def test_mutation_testing_with_mutmut(t):
    # "Run mutation testing (mutmut, mull)": real mutmut on a project whose
    # tests never try clamp's edges: its two boundary changes (< to <=,
    # > to >=) live, scale's two die. The survivors are problems on their
    # lines, with the change; the page scores the tests.
    t.init(INIT)
    t.tool("mutmut")
    t.write("mt/src/calc/__init__.py", "")
    t.write("mt/src/calc/ops.py", MUT_OPS)
    t.write("mt/tests/test_ops.py", MUT_TEST)
    t.write("mt/pyproject.toml", '[project]\nname = "calc"\nversion = "0.1"\n\n[tool.mutmut]\nsource_paths = ["src/"]\npythonpath = ["src"]\n\n[tool.pytest.ini_options]\npythonpath = ["src"]\n')
    P = t.path("mt")
    got = out(t, "workdir:%s;frame;command:Run mutation testing (mutmut, mull);pywait;buildwait;settle:120000;frame;docdump:30;problemsdump" % P, P + "/src/calc/ops.py")
    text = "\n".join(got)
    t.check("the page", "# Mutation testing: mt (mutmut)" in text and "4 changes made; the tests caught 50.0%" in text, True)
    t.check("a survivor, its change and the test that ran it", "| [src/calc/ops.py:2](src/calc/ops.py#L2) | `if x <= lo:` |" in text and "tests/test_ops.py::test_clamp" in text, True)
    t.check("as problems on their lines", "W 2:8 no test noticed this change: if x <= lo:" in text and "W 4:8 no test noticed this change: if x >= hi:" in text, True)


def test_mutmut_of_the_projects_python(t):
    # mutmut found through the project's Python, whose environment is
    # neither on the PATH nor a .venv in the folder (Poetry's, conda's): a
    # stand-in there, whose changes no test runs are shown too. A change
    # mutmut does not describe has no empty clause.
    P = t.path("po")
    env = t.path("envs/po")
    subprocess.run([sys.executable, "-m", "venv", "--without-pip", env], check=True, capture_output=True)
    t.write("envs/po/bin/mutmut", """#!/bin/sh
case "$1" in
run) mkdir -p mutants; echo '{"exit_code_by_key": {"ops.x_f__mutmut_1": 0, "ops.x_f__mutmut_2": 33, "ops.x_f__mutmut_3": 33},
 "source_span_by_key": {"ops.x_f__mutmut_1": [2, 5, 2, 9], "ops.x_f__mutmut_2": [3, 5, 3, 9], "ops.x_f__mutmut_3": [4, 5, 4, 9]}}' > mutants/ops.py.meta;;
results) printf '    ops.x_f__mutmut_1: survived\\n    ops.x_f__mutmut_2: no tests\\n    ops.x_f__mutmut_3: no tests\\n';;
show) case "$2" in *_1) printf '# %s: survived\\n--- a\\n+++ b\\n-    a = 1\\n+    a = 2\\n' "$2";; *_2) printf '# %s: no tests\\n--- a\\n+++ b\\n-    b = 1\\n+    b = 2\\n' "$2";; esac;;
esac
""", 0o755)
    t.write("po/ops.py", "def f():\n    a = 1\n    b = 1\n    return a\n")
    t.write("po/pyproject.toml", '[project]\nname = "po"\nversion = "0.1"\n')
    t.init(INIT + 'blit.opt.python.interpreter = "%s/bin/python"\n' % env)
    text = "\n".join(out(t, "workdir:%s;frame;command:Run mutation testing (mutmut, mull);pywait;buildwait;settle:60000;frame;docdump:30;problemsdump" % P, P + "/ops.py"))
    t.check("run, and its results read", "# Mutation testing: po (mutmut)" in text, True)
    t.check("a survivor's change", re.findall(r"W 2:5 ([^|\n]*[^|\n ])", text), ["no test noticed this change: a = 2"])
    t.check("a change no test runs, and one not described", re.findall(r"W [34]:5 ([^|\n]*[^|\n ])", text), ["no test runs this: changed to b = 2", "no test runs this"])


def test_a_mutation_report(t):
    # "Show a mutation report (Stryker, mull)": a mutation-testing-elements
    # report (StrykerJS's own, on the same code in JavaScript; mull writes
    # the same schema) found where Stryker puts it, its survivors problems.
    t.init(INIT)
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "mutation", "stryker.json")) as f:
        report = f.read()
    P = t.path("sj")
    t.write("sj/src/ops.js", "function clamp(x, lo, hi) {\n  if (x < lo) return lo;\n  if (x > hi) return hi;\n  return x;\n}\n")
    t.write("sj/reports/mutation/mutation.json", report.replace('"projectRoot": "/p"', '"projectRoot": "%s"' % P))
    got = "\n".join(out(t, "workdir:%s;frame;command:Show a mutation report (Stryker, mull);settle;frame;docdump:20;problemsdump" % P, P + "/src/ops.js"))
    t.check("the page", "# Mutation testing: mutation.json (StrykerJS)" in got or "# Mutation testing: mutation.json (" in got, True)
    t.check("its score", "12 changes made; the tests caught 75.0%" in got, True)
    t.check("a survivor on its line", "W 2:7 no test noticed this change: x <= lo (EqualityOperator)" in got, True)


def test_a_run_closed(t):
    # A run's terminal given to another run (or closed) before the tests
    # ended: that run is over, as if stopped, and the tests can run again
    # (once what reports it left are read, which testdump waits for).
    setup(t)
    t.write("closed/CMakeLists.txt", "cmake_minimum_required(VERSION 3.21)\nproject(closed NONE)\nenable_testing()\nadd_test(NAME first COMMAND true)\nadd_test(NAME second COMMAND sh ${CMAKE_SOURCE_DIR}/slow.sh)\n")
    t.write("closed/slow.sh", "[ -e fast ] || { touch fast; exec sleep 60; }\n")
    t.write("closed/a.txt", "a\n")
    P = t.path("closed")
    cmake("-S", P, "-B", P + "/build")
    for what, how in (("its terminal closed", "command:Go to the split below;command:Close the tab;settle"), ("its terminal given to another run", "buildrun:Hello;buildwait")):
        t.write("closed/.blit/tasks.json", '[{"label": "Hello", "command": "echo hello"}]\n')
        if os.path.exists(P + "/build/fast"):
            os.remove(P + "/build/fast")
        started = time.time()
        got = out(t, "workdir:%s;frame;testdump;command:Run the tests;wait:1500;%s;testdump;command:Run the tests;testdump" % (P, how), P + "/a.txt")
        t.check(what + ": the tests run again", last(got, unsaid), "build: +first +second")
        t.check(what + ": the first run not waited for", time.time() - started < 50, True)


def test_a_cocotb_test_not_debugged_now(t):
    # Debug on a cocotb test while others run: it is not started, and leaves
    # nothing behind, so the next run waits for no debugger.
    setup(t)
    t.write("cc/bin/cocotb-config", '#!/bin/sh\necho "%s"\n' % t.path("cc/mk"), 0o755)
    t.write("cc/mk/Makefile.sim", 'all:\n\t@echo "port $${BLIT_DEBUGPY_PORT:-none}" >> "%s"; sleep 2\n' % t.path("cc/ran.txt"))
    t.write("cc/p/Makefile", COCOTB_MK)
    t.write("cc/p/counter.v", COCOTB_V)
    py = t.write("cc/p/test_counter.py", COCOTB_PY)
    env = {"PATH": t.path("cc/bin") + os.pathsep + t.env.get("PATH", os.environ["PATH"])}
    script = "workdir:%s;frame;testdump;command:Run the tests;frame;command:Show Tests;frame;key:Down;key:d;frame;testdump;command:Run the tests;testdump" % t.path("cc/p")
    got = out(t, script, py, env=env)
    t.check("it says why not", any("Tests are running" in l for l in got), True)
    t.check("and does not say that it is debugged", any("attaches once" in l for l in got), False)
    with open(t.path("cc/ran.txt")) as f:
        t.check("the run after it: an ordinary one", f.read().split("\n")[:-1], ["port none"] * 2)


def test_a_double_click_in_the_tests_tab(t):
    # On a file of the coverage it opens that file; on the coverage's heading
    # it does nothing (it ran every test before); on a test it runs it.
    V = venv_project(t)
    f = t.write("venv/other.txt", "other\n")
    script = "workdir:%s;frame;builddump;command:Run the tests with coverage;testdump;command:Show Tests;frame;testdump:rows" % V
    rows = last(out(t, script, f)).split(" | ")
    at = next(i for i, r in enumerate(rows) if r.startswith("Coverage ")) + 1
    got = out(t, script + ";testdump:twice:%d;tabsdump" % at, f)
    t.check("a file's row: the file", "test_v.py" in last(got), True)
    got = out(t, script + ";lua:print('now');testdump:twice:%d;settle;testdump" % (at - 1), f)
    t.check("the heading over the files: no run", [l for l in got[got.index("blit: now") + 1:] if "passed" in l or "Running" in l], [])


def test_names_with_spaces_and_unittest_classes(t):
    # A parametrised test's id with spaces in it is listed, marked as it ran
    # and run alone; the tests of a unittest class of any name have their
    # marks where they are defined.
    if not has_pytest():
        t.skip("no pytest")
    setup(t)
    f = t.write(
        "sp/test_sp.py",
        """import unittest

import pytest


@pytest.mark.parametrize("a", ["1 + 2", "x  y"])
def test_add(a):
    assert a != "x  y"


class SumsWork(unittest.TestCase):
    def test_one(self):
        self.assertEqual(1, 1)

    def test_two(self):
        self.assertEqual(1, 2)
""",
    )
    P = t.path("sp")
    t.check("listed, and marked in the file", run(t, P, f, "testdump"), "test_sp.py: .test_add[1 + 2] .test_add[x  y] .test_one .test_two | here: 7. 7. 12. 15.")
    t.check("run: each as it went", run(t, P, f, "command:Run the tests;testdump"), "test_sp.py: +test_add[1 + 2] xtest_add[x  y] +test_one xtest_two | here: 7+ 7x 12+ 15x")
    t.check("the one at the cursor alone", run(t, P, f, "vim:15G;command:Run the test at the cursor;testdump"), "test_sp.py: .test_add[1 + 2] .test_add[x  y] .test_one xtest_two | here: 7. 7. 12. 15x")


def test_results_are_kept(t):
    # How the tests went is there again in the next blit, for each build
    # folder its own; the line a test failed at, from the command and from o
    # in the Tests tab.
    P, pytest, py = project(t)
    c = P + "/check.cpp"
    env = {"BLIT_STATE_DB": t.path("state/state.db")}
    ran = "build: +adds xbreaks" + py(" | tests/test_math.py: +test_adds xtest_fails")
    t.check("run", run(t, P, c, "command:Run the tests;testdump", env=env), ran)
    t.check("the next blit: as they went", run(t, P, c, "testdump", env=env), ran)
    t.check("and why one failed", "2 + 2 is not 5" in run(t, P, c, "testdump;command:Show the test's failure;testfailure", env=env), True)
    t.check("the failed ones run again", run(t, P, c, "testdump;command:Run the failed tests again;testdump", env=env), ran)
    t.check("no state kept: none run", run(t, P, c, "testdump"), "build: .adds .breaks" + py(" | tests/test_math.py: .test_adds .test_fails"))
    cmake("-S", P, "-B", P + "/build-two")
    cmake("--build", P + "/build-two")
    t.check("another build folder's have not run", run(t, P, c, "testdump", env=env), "build: +adds xbreaks | build-two: .adds .breaks" + py(" | tests/test_math.py: +test_adds xtest_fails"))
    # Where a test's runner names no line: the first place its output has.
    t.write("q/CMakeLists.txt", CMAKELISTS)
    t.write("q/check.cpp", '#include <cstdio>\n#include <cstring>\nint main(int argc, char** argv) {\n    if (argc > 1 && std::strcmp(argv[1], "breaks") == 0)\n        return std::printf("%s:%d: Failure\\nExpected 5\\n", __FILE__, __LINE__), 1;\n    return 0;\n}\n')
    q = t.path("q")
    cmake("-S", q, "-B", q + "/build")
    cmake("--build", q + "/build")
    got = out(t, "workdir:%s;frame;command:Run the tests;testdump;command:Go to the line where the test failed;frame;vimdump" % q, q + "/check.cpp")
    t.check("the line its output names", last(got, unsaid).split(" | ")[2], "5:1")
    got = out(t, "workdir:%s;frame;command:Run the tests;testdump;command:Show Tests;frame;key:o;key:Down;key:o;frame;vimdump" % q, q + "/check.cpp")
    t.check("o in the Tests tab: on one that passed, on the one that failed", ([l for l in got if l.startswith("blit: adds")], last(got, unsaid).split(" | ")[2]), (["blit: adds has not failed"], "5:1"))
    if not pytest:
        return
    m = P + "/tests/test_math.py"
    got = out(t, "workdir:%s;frame;testdump;command:Go to the line where the test failed;frame;vimdump" % P, m, env=env)
    t.check("to the line it failed at", last(got, unsaid).split(" | ")[2:], ["7:1", "        assert 2 + 2 == 5"])
    t.check("and what it said there", last(got, said).startswith("blit: test_fails failed here: "), True)
