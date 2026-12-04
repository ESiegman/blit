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


def test_on_another_machine(t):
    # On another machine (tests/fake-ssh.sh's): found and run with the .venv's
    # Python there, and a run with coverage that recorded none names it by its
    # path in the project, as here.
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
        --junitxml=*) printf '<testsuites><testsuite><testcase classname="tests.test_r" name="test_r" time="0.1"/></testsuite></testsuites>' >"${a#--junitxml=}" ;;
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
    t.check("none: where they would have been looked for", got, "No tests found: CTest's are found in a build folder that has been configured, pytest's beside a test_*.py")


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
    got = "".join(l + " " for l in lines[-2:])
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


# SymbiYosys as it answers `sby -f FILE TASK...`: each task's folder beside
# the file, with its status and log as sby writes them; bmc finds a
# counterexample (the trace below), prove passes.
FAKE_SBY = r"""#!/bin/sh
[ "$1" = -f ] && shift
file=$1
shift
stem=${file%.sby}
for task in "$@"; do
    d=${stem}_$task
    rm -rf "$d"
    mkdir -p "$d/engine_0"
    if [ "$task" = bmc ]; then
        cp ../trace.vcd "$d/engine_0/trace.vcd"
        cat >"$d/logfile.txt" <<EOF
SBY 12:00:00 [$d] engine_0: ##   0:00:00  Checking assertions in step 3..
SBY 12:00:00 [$d] engine_0: ##   0:00:00  BMC failed!
SBY 12:00:00 [$d] engine_0: ##   0:00:00  Assert failed in counter: counter.sv:9.13-9.32 (\$assert\$counter.sv:9\$4)
SBY 12:00:00 [$d] engine_0: ##   0:00:00  Writing trace to VCD file: engine_0/trace.vcd
SBY 12:00:00 [$d] summary: counterexample trace: $d/engine_0/trace.vcd
SBY 12:00:00 [$d] summary:   failed assertion counter.no_wrap at counter.sv:9.13-9.32 in step 3
SBY 12:00:00 [$d] DONE (FAIL, rc=2)
EOF
        echo "FAIL 2 0" >"$d/status"
        echo "$d: FAIL"
    else
        echo "SBY 12:00:00 [$d] DONE (PASS, rc=0)" >"$d/logfile.txt"
        echo "PASS 0 0" >"$d/status"
        echo "$d: PASS"
    fi
done
"""
COUNTER_SBY = """[tasks]
bmc
prove

[options]
bmc: mode bmc
prove: mode prove

[engines]
smtbmc

[script]
read -formal counter.sv
prep -top counter

[files]
../rtl/counter.sv
"""
COUNTER_SV = """module counter (input logic clk, output logic [1:0] count);
    initial count = 0;
    always_ff @(posedge clk) count <= count + 1;
`ifdef FORMAL
    // (it wraps)
    always_comb begin
    end
    always @(posedge clk)
        no_wrap: assert (count != 2'd3);
`endif
endmodule
"""
TRACE_VCD = """$timescale 1ns $end
$scope module counter $end
$var wire 1 ! clk $end
$var wire 2 " count [1:0] $end
$upscope $end
$enddefinitions $end
#0
0!
b00 "
#5
1!
b01 "
#10
0!
#15
1!
b10 "
#20
0!
#25
1!
b11 "
#30
0!
"""


def test_formal_runs(t):
    # An .sby file's tasks are tests in the Tests tab, run with sby in its
    # folder: how each went from its status, a failed property a problem
    # at its place (the file as [files] names it), and the counterexample
    # in a wave tab with the cursor at its end, the step that failed.
    import os

    setup(t)
    F = t.path("fv")
    t.write("fv/rtl/counter.sv", COUNTER_SV)
    t.write("fv/formal/counter.sby", COUNTER_SBY)
    t.write("fv/trace.vcd", TRACE_VCD)
    t.write("fakebin/sby", FAKE_SBY, 0o755)
    env = {"PATH": t.path("fakebin") + ":" + os.environ["PATH"]}
    f = F + "/rtl/counter.sv"
    t.check("the tasks found, under their file", run(t, F, f, "testdump", env=env), "formal/counter.sby: .bmc .prove")
    t.check("run: bmc failed, prove passed", run(t, F, f, "command:Run the tests;testdump", env=env), "formal/counter.sby: xbmc +prove")
    t.check("each task's folder written beside the file", os.path.exists(F + "/formal/counter_bmc/status") and os.path.exists(F + "/formal/counter_prove/status"), True)
    lines = out(t, "workdir:%s;frame;command:Run the tests;testdump;problemsdump" % F, f, env=env)
    got = last(lines, unsaid)
    t.check("the failed property: a problem at its line, in the file [files] names", "file rtl/counter.sv" in got and "E 9:13 Assertion failed: counter.no_wrap in step 3 (formal/counter.sby bmc)" in got, True)
    t.check("said: how they went", last(lines, lambda l: l.startswith("blit: 1 failed")), "blit: 1 failed, 1 passed")
    # Its waves: w on its row in the Tests tab, and the command.
    got = last(out(t, "workdir:%s;frame;command:Run the tests;testdump;command:Show Tests;frame;key:w;frame;wavewait;wavedump" % F, f, env=env), lambda l: l.startswith("trace.vcd: "))
    t.check("w on bmc's row: the counterexample, the cursor at its end", got.split(" ;; ")[0].startswith("trace.vcd: read, cursor 30 ns"), True)
    got = last(out(t, "workdir:%s;frame;command:Run the tests;testdump;command:Show the test's waves;frame;wavewait;wavedump" % F, f, env=env), lambda l: l.startswith("trace.vcd: "))
    t.check("Show the test's waves: the first that failed", got.split(" ;; ")[0].startswith("trace.vcd: read, cursor 30 ns"), True)
    got = last(out(t, "workdir:%s;frame;command:Run the tests;testdump;command:Show Tests;frame;key:Down;key:w" % F, f, env=env), said)
    t.check("prove's: none, said", got, "blit: Passed: no counterexample")


def test_real_sby(t):
    # SymbiYosys itself, where it is installed with Yosys and a solver: the
    # same counter's bmc fails at the step it wraps.
    import shutil

    if not (shutil.which("sby") and shutil.which("yosys") and (shutil.which("yices-smt2") or shutil.which("z3") or shutil.which("bitwuzla") or shutil.which("boolector"))):
        return t.skip("SymbiYosys is not installed here")
    setup(t)
    F = t.path("fv")
    t.write("fv/rtl/counter.sv", COUNTER_SV)
    t.write("fv/formal/counter.sby", COUNTER_SBY.replace("[tasks]\nbmc\nprove\n", "[tasks]\nbmc\n").replace("prove: mode prove\n", "").replace("smtbmc", "smtbmc" if shutil.which("yices-smt2") else "smtbmc " + ("z3" if shutil.which("z3") else "bitwuzla" if shutil.which("bitwuzla") else "boolector")))
    f = F + "/rtl/counter.sv"
    lines = out(t, "workdir:%s;frame;command:Run the tests;testdump;problemsdump" % F, f)
    t.check("sby's bmc: failed", last([l for l in lines if l.startswith("formal/")]), "formal/counter.sby: xbmc")
    got = last(lines, unsaid)
    t.check("its property a problem at line 9", "file rtl/counter.sv" in got and "E 9:" in got and "Assertion failed" in got, True)
    got = last(out(t, "workdir:%s;frame;command:Run the tests;testdump;command:Show the test's waves;frame;wavewait;wavedump" % F, f), lambda l: l.startswith("trace.vcd: "))
    t.check("its counterexample in a wave tab", got.startswith("trace.vcd: read, cursor "), True)


# VUnit's run.py as it answers --list and --xunit-xml (a test's own folder
# under vunit_out, where its waves are written).
FAKE_RUN_PY = r"""#!/usr/bin/env python3
# from vunit import VUnit (as a real one would)
import os, sys
tests = ["lib.tb_counter.counts", "lib.tb_counter.wraps"]
args = sys.argv[1:]
if "--list" in args:
    print("\n".join(tests))
    print("Listed %d tests" % len(tests))
    sys.exit(0)
xml = args[args.index("--xunit-xml") + 1]
chosen = [a for a in args if a in tests] or tests
with open(xml, "w") as f:
    f.write("<testsuite>")
    for t in chosen:
        d = "vunit_out/test_output/%s_0123abcd" % t
        os.makedirs(d, exist_ok=True)
        open(d + "/wave.vcd", "w").write(open("wave_%s.vcd" % t.rsplit(".", 1)[1]).read())
        cls, name = t.rsplit(".", 1)
        f.write('<testcase classname="%s" name="%s" time="0.5">' % (cls, name) + ('<failure message="count is 3"/>' if name == "wraps" else "") + "</testcase>")
    f.write("</testsuite>")
print("ran", " ".join(chosen))
"""
FAKE_SVUNIT = r"""#!/bin/sh
# runSVUnit [--filter A:B]: tests.xml where it runs, as SVUnit writes it.
filter=
[ "$1" = --filter ] && filter=$2
{
    printf '<testsuites><testsuite name="__ts">'
    for t in counter_ut.counts_up counter_ut.wraps; do
        case ":$filter:" in ::|*:$t:*) ;; *) continue ;; esac
        if [ $t = counter_ut.wraps ]; then printf '<testcase classname="counter_ut" name="wraps"><failure message="wrapped"/></testcase>'
        else printf '<testcase classname="counter_ut" name="counts_up"/>'; fi
    done
    printf '</testsuite></testsuites>'
} >tests.xml
echo "$filter" >ran.txt
"""


def test_hdl_runners(t):
    # VUnit's tests (a run.py that imports vunit), SVUnit's (*_unit_test.sv),
    # and a runner init.lua adds: each listed in the Tests tab, run with its
    # JUnit report read, and a test's waves the dump its run wrote, the one
    # in its own folder.
    import os

    setup(t)
    H = t.path("hw")
    t.write("hw/avu/run.py", FAKE_RUN_PY, 0o755)
    t.write("hw/avu/wave_counts.vcd", TRACE_VCD)
    t.write("hw/avu/wave_wraps.vcd", TRACE_VCD.replace("#30\n0!\n", "#30\n0!\n#40\n1!\n"))
    t.write("hw/sv/counter_unit_test.sv", "module counter_unit_test;\n  `SVUNIT_TESTS_BEGIN\n  `SVTEST(counts_up)\n  `SVTEST_END\n  `SVTEST(wraps)\n  `SVTEST_END\n  `SVUNIT_TESTS_END\nendmodule\n")
    t.write("fakebin/runSVUnit", FAKE_SVUNIT, 0o755)
    t.write("hw/mine/tests.cfg", "one\ntwo\n")
    t.write("hw/mine/go.sh", '#!/bin/sh\nprintf \'<testsuite><testcase name="one"/><testcase name="two"><failure message="no"/></testcase></testsuite>\' >"$1"\n', 0o755)
    mine = INIT + 'blit.tests.add("Mine", {detect = "tests.cfg", list = "cat tests.cfg", run = "./go.sh {junit}"})\n'
    env = {"PATH": t.path("fakebin") + ":" + os.environ["PATH"], "BLIT_INIT": t.write("mine.lua", mine)}
    f = H + "/avu/run.py"
    # (Python 3 as the project's: run.py is run with it.)
    t.check(
        "found: each runner's, under its name and folder",
        run(t, H, f, "testdump", env=env),
        "VUnit in avu: .lib.tb_counter.counts .lib.tb_counter.wraps | Mine in mine: .one .two | SVUnit in sv: .counter_ut.counts_up .counter_ut.wraps",
    )
    t.check(
        "run: each as its report says",
        run(t, H, f, "command:Run the tests;testdump", env=env),
        "VUnit in avu: +lib.tb_counter.counts xlib.tb_counter.wraps | Mine in mine: +one xtwo | SVUnit in sv: +counter_ut.counts_up xcounter_ut.wraps",
    )
    t.check("SVUnit's report, its own, kept", os.path.exists(H + "/sv/tests.xml"), True)
    t.check("all of SVUnit's: no filter", open(H + "/sv/ran.txt").read(), "\n")
    got = run(t, H, f, "command:Run the tests;testdump;command:Run the failed tests again;testdump", env=env)
    t.check("the failed ones again: those alone", open(H + "/sv/ran.txt").read(), "counter_ut.wraps\n")
    t.check("and how they went", got, "VUnit in avu: +lib.tb_counter.counts xlib.tb_counter.wraps | Mine in mine: +one xtwo | SVUnit in sv: +counter_ut.counts_up xcounter_ut.wraps")
    # A test's waves: the dump its own folder has (wraps's runs to 40 ns, counts's to 30).
    got = last(out(t, "workdir:%s;frame;command:Run the tests;testdump;command:Show the test's waves;frame;wavewait;wavedump" % H, f, env=env), lambda l: l.startswith("wave.vcd: "))
    t.check("Show the test's waves: the first that failed, VUnit's wraps, the dump in its own folder", got.split(" ;; ")[0].startswith("wave.vcd: read") and "40 ns" in got.split(" ;; ")[0], True)
    got = last(out(t, "workdir:%s;frame;command:Run the tests;testdump;command:Show Tests;frame;key:w;frame;wavewait;wavedump" % H, f, env=env), lambda l: l.startswith("wave.vcd: "))
    t.check("w on VUnit's counts: its own", got.split(" ;; ")[0].startswith("wave.vcd: read") and "30 ns" in got.split(" ;; ")[0], True)
    got = last(out(t, "workdir:%s;frame;command:Run the tests;testdump;command:Show Tests;frame;key:Down;key:Down;key:w" % H, H + "/mine/tests.cfg", env=env), said)
    # (Down twice: past Mine's heading, to its first.)
    t.check("a runner that wrote none: said", got.startswith("blit: No waves were written by the last run"), True)
    # init.lua takes VUnit away.
    env2 = dict(env, BLIT_INIT=t.write("nov.lua", mine + 'blit.tests.remove("VUnit")\n'))
    t.check("blit.tests.remove: VUnit's no longer found", run(t, H, f, "testdump", env=env2), "Mine in mine: .one .two | SVUnit in sv: .counter_ut.counts_up .counter_ut.wraps")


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
    t.write("z/Makefile", "pio:\n\t@sed -i.was 's/name=\"test_led_off\" classname=\"nucleo_f401re.test_blink\" time=\"0.01\"\\/>/name=\"test_led_off\" classname=\"nucleo_f401re.test_blink\"><failure message=\"LED stayed on\"\\/><\\/testcase>/' report.xml && rm -f report.xml.was\ntwister:\n\t@mkdir -p twister-out && cp twister.xml twister-out/twister_report.xml\n")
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
