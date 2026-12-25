"""Tests' expected files that changed (golden files, snapshots), as one diff
in a tab: pytest's snapshots, a C++ program's plain golden file, and what a
test left beside the expected one; each change, each file or all of them
accepted or rejected, and that taken back. pytest is a stand-in here (a
project's own .venv/bin/python); the C++ part needs cmake and a compiler.
"""

import os
import re
import subprocess

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"

# The .venv's Python: pytest, with a plugin that keeps a snapshot for each
# test in one file, as syrupy does; what each test makes now is in now.txt.
PYTHON = r'''#!/usr/bin/env python3
import os, sys
a = sys.argv[1:]
if a[:2] != ["-m", "pytest"]:
    sys.exit(1)
a = a[2:]
FILE = "tests/__snapshots__/test_shapes.ambr"
now = dict(l.rstrip("\n").split("=", 1) for l in open("now.txt"))
if "--help" in a:
    print("usage: pytest [options]\n\nsyrupy:\n  --snapshot-update     Update snapshots\n  --snapshot-details    Include details of unused snapshots")
elif "--collect-only" in a:
    print("".join("tests/test_shapes.py::%s\n" % n for n in now) + "\n%d tests collected in 0.01s" % len(now))
else:
    open("asked.txt", "a").write(" ".join(x for x in a if "=" not in x and x not in ("-p", "blit_pytest", "blit_fixtures", "blit_replay")) + "\n")
    was, name = {}, None
    for l in open(FILE) if os.path.exists(FILE) else []:
        if l.startswith("# name: "):
            name = l[8:].strip()
            was[name] = ""
        elif not l.startswith("# "):
            was[name] += l
    make = {n: "".join("  " + x + "\n" for x in v.split(",")) for n, v in now.items()}
    ids = [x.split("::")[1] for x in a if "::" in x] or list(now)
    bad = [n for n in ids if was.get(n) != make[n]]
    if "--snapshot-update" in a:
        for n in ids:
            was[n] = make[n]
        os.makedirs(os.path.dirname(FILE), exist_ok=True)
        open(FILE, "w").write("# serializer version: 1\n" + "".join("# name: %s\n%s# ---\n" % x for x in sorted(was.items())))
        bad = []
    report = [x[11:] for x in a if x.startswith("--junitxml=")][0]
    open(report, "w").write("<testsuites><testsuite>" + "".join('<testcase classname="tests.test_shapes" name="%s" time="0.1">%s</testcase>' % (n, '<failure message="AssertionError: assert [+ received] == [- snapshot]"/>' if n in bad else "") for n in ids) + "</testsuite></testsuites>")
    sys.exit(1 if bad else 0)
'''
TEST_PY = "def test_area(snapshot):\n    assert areas() == snapshot\n\n\ndef test_names(snapshot):\n    assert names() == snapshot\n\n\ndef test_title(snapshot):\n    assert title() == snapshot\n"
AMBR = "# serializer version: 1\n# name: test_area\n  square 9\n  strip 12\n# ---\n# name: test_names\n  square\n  strip\n# ---\n# name: test_title\n  Shapes\n# ---\n"


def read(path):
    if not os.path.exists(path):
        return "none"
    with open(path) as f:
        return f.read()


def snapshots(t):
    """A project whose three snapshot tests passed, two of them changed since."""
    t.init(INIT)
    t.write("s/.venv/bin/python", PYTHON, 0o755)
    t.write("s/.venv/pyvenv.cfg", "home = /usr/bin\n")
    t.write("s/tests/__snapshots__/test_shapes.ambr", AMBR)
    t.write("s/now.txt", "test_area=square 16,strip 12\ntest_names=square,strip,ring\ntest_title=Shapes\n")
    return t.path("s"), t.write("s/tests/test_shapes.py", TEST_PY), t.path("s/tests/__snapshots__/test_shapes.ambr")


def shown(line):
    """The tab's lines but the empty ones, those of its keys and those that did not change."""
    return " | ".join(l for l in line.split(" | ") if l and not l.startswith(("y: accept", "] [: next")) and not re.match(r"^ +\d+   ", l))


def said(lines):
    return [l[6:] for l in lines if l.startswith("blit: ")]


REVIEW = "workdir:%s;frame;command:Run the tests;testdump;command:Review the changed expected files;goldendump"


def test_pytest_snapshots(t):
    # The failed tests run again with the option pytest's own help names,
    # their snapshot file put back: nothing is changed by looking.
    P, f, ambr = snapshots(t)
    b = t.blit(f, size="1200x800")
    got = b(REVIEW % P)
    t.check("a failure over a snapshot says where they are reviewed", said(got)[1], "2 failed, 1 passed. e in the Tests tab reviews the expected files")
    t.check("both changes, by the test each is of", shown(got[-1]),
            "[Accept all]  [Reject all]  2 changes to look over in 1 expected file | [Accept]  [Reject]  tests/__snapshots__/test_shapes.ambr  2 changes"
            " |   [Accept]  [Reject]  test_area |      3 -   square 9 |        +   square 16 |   [Accept]  [Reject]  test_names |        +   ring")
    t.check("a change with the lines around it, of its own snapshot only", [l for l in got[-1].split(" | ") if re.match(r"^ +\d+   ", l)], ["     4     strip 12", "     7     square", "     8     strip"])
    t.check("the file as it was", read(ambr), AMBR)
    t.check("the failed ones alone, told to write", read(P + "/asked.txt").split("\n")[1], "-q --snapshot-update tests/test_shapes.py::test_area tests/test_shapes.py::test_names")
    t.check("and the tests are still failed", b.last("testdump"), "tests/test_shapes.py: xtest_area xtest_names +test_title")
    # One accepted (the cursor is on the first), the other rejected.
    got = shown(b.last("key:y;goldendump"))
    t.check("y: accepted, on to the next", got,
            "1 change to look over in 1 expected file  \xb7 1 accepted, 0 rejected | [Accept]  [Reject]  tests/__snapshots__/test_shapes.ambr  1 of 2 changes left"
            " |   test_area  \u2713 accepted |   [Accept]  [Reject]  test_names |        +   ring")
    t.check("written, that one alone", read(ambr), AMBR.replace("square 9", "square 16"))
    got = b("key:n;goldendump")
    t.check("n: rejected, and all are looked over", (said(got), shown(got[-1])),
            (["Every change looked over: 1 accepted, 1 rejected. r runs the tests again"],
             "Every change is looked over  \xb7 1 accepted, 1 rejected | tests/__snapshots__/test_shapes.ambr  \u2713 1 accepted, 1 rejected |   test_area  \u2713 accepted |   test_names  \u2717 rejected"))
    t.check("that one's snapshot as it was", read(ambr), AMBR.replace("square 9", "square 16"))
    t.check("r: those tests again", b.last("key:r;testdump"), "tests/test_shapes.py: +test_area xtest_names +test_title")
    # Taken back, one at a time.
    b("command:Review the changed expected files;goldendump")
    t.check("reviewed again: what is left", shown(b.last("goldendump")).split(" | ")[2:], ["  [Accept]  [Reject]  test_names", "       +   ring"])


def test_all_at_once_and_back(t):
    P, f, ambr = snapshots(t)
    after = AMBR.replace("square 9", "square 16").replace("  strip\n#", "  strip\n  ring\n#")
    b = t.blit(f, size="1200x800")
    b(REVIEW % P)
    b("key:shift+y;goldendump")
    t.check("Y: all of them", read(ambr), after)
    t.check("u: taken back", (said(b("key:u;goldendump")), read(ambr)), (["Undone"], AMBR))
    t.check("nothing more to take back", said(b("key:u;goldendump")), ["Nothing to undo here"])
    b("command:Accept every expected change;goldendump")
    t.check("by its command", read(ambr), after)
    b("command:Undo the last expected change;command:Reject every expected change;goldendump")
    t.check("all rejected: as it was", read(ambr), AMBR)
    # By its buttons, a whole file, and one that was changed meanwhile.
    b("command:Undo the last expected change;goldendump")
    b("frame;click:@4,4;goldendump")
    t.check("a click on the file's Accept", read(ambr), after)
    b("key:u;goldendump")
    with open(ambr, "a") as out:
        out.write("# more\n")
    got = said(b("key:y;goldendump"))
    t.check("a file changed since is not written over", (got, read(ambr)), (["Not written: test_shapes.ambr (changed since). Review them again"], AMBR + "# more\n"))


def test_moving_between_them(t):
    P, f, ambr = snapshots(t)
    b = t.blit(f, size="1200x800")
    b(REVIEW % P)
    b("key:];key:n;goldendump")
    t.check("] to the next: it alone rejected", shown(b.last("goldendump")).split(" | ")[2:], ["  [Accept]  [Reject]  test_area", "     3 -   square 9", "       +   square 16", "  test_names  \u2717 rejected"])
    t.check("Enter: that place in the expected file", b.last("goldendump;key:Return;frame;dump").split("\n")[0].count("test_shapes.ambr") > 0, True)


GOLDEN_CPP = r'''// A program whose test compares what it makes with a file, and writes the
// file when UPDATE_GOLDEN is set.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
int main(int argc, char** argv) {
    const std::string which = argc > 1 ? argv[1] : "", path = std::string(GOLDEN "/") + which + ".txt";
    std::ifstream now(SOURCE "/" + which + ".now");
    std::stringstream made, was;
    made << now.rdbuf();
    if (std::getenv("UPDATE_GOLDEN")) return std::ofstream(path) << made.str(), 0;
    was << std::ifstream(path).rdbuf();
    if (made.str() == was.str()) return 0;
    std::cout << "not as in the golden file " << path << "\n";
    if (std::getenv("LEAVE")) std::ofstream(path + ".actual") << made.str();
    return 1;
}
'''
GOLDEN_CMAKE = """cmake_minimum_required(VERSION 3.21)
project(plain CXX)
enable_testing()
add_executable(report_test report_test.cpp)
target_compile_definitions(report_test PRIVATE GOLDEN="${CMAKE_SOURCE_DIR}/golden" SOURCE="${CMAKE_SOURCE_DIR}")
add_test(NAME areas COMMAND report_test areas)
add_test(NAME names COMMAND report_test names)
add_test(NAME sides COMMAND report_test sides)
"""


def plain(t, source=GOLDEN_CPP):
    """A CMake project with three tests of plain golden files: one agrees, one changed, one has no file yet."""
    t.init(INIT)
    t.write("g/CMakeLists.txt", GOLDEN_CMAKE)
    f = t.write("g/report_test.cpp", source)
    t.write("g/areas.now", "square 16\nstrip 12\nring 3\n")
    t.write("g/names.now", "square\n")
    t.write("g/sides.now", "4\n")
    t.write("g/golden/areas.txt", "square 9\nstrip 12\ndot 0\nring 3\n")
    t.write("g/golden/sides.txt", "4\n")
    P = t.path("g")
    for args in (["-S", P, "-B", P + "/build"], ["--build", P + "/build"]):
        if subprocess.run(["cmake"] + args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode != 0:
            raise AssertionError("golden: cannot build the project")
    return P, f


def test_plain_golden_files(t):
    # The variable is found in the program's own source.
    P, f = plain(t)
    b = t.blit(f, size="1200x800")
    got = b(REVIEW % P)
    t.check("a changed file and a new one", shown(got[-1]),
            "[Accept all]  [Reject all]  3 changes to look over in 2 expected files | [Accept]  [Reject]  golden/areas.txt  2 changes"
            " |   [Accept]  [Reject]  line 1 |      1 - square 9 |        + square 16 |   [Accept]  [Reject]  line 3 |      3 - dot 0"
            " | golden/names.txt  new |   [Accept]  [Reject]  the whole file |        + square")
    t.check("both as they were", (read(P + "/golden/areas.txt"), read(P + "/golden/names.txt")), ("square 9\nstrip 12\ndot 0\nring 3\n", "none"))
    b("key:n;goldendump;command:Accept this expected change;goldendump")
    t.check("the second change alone", read(P + "/golden/areas.txt"), "square 9\nstrip 12\nring 3\n")
    b("key:y;goldendump")
    t.check("a new file accepted", read(P + "/golden/names.txt"), "square\n")
    b("key:u;goldendump")
    t.check("and taken back: not there", read(P + "/golden/names.txt"), "none")


def test_how_they_are_written_said_in_init_lua(t):
    # Not found by itself: said, naming the option; and the option.
    # (Written before the first build: the Mac's make would not see a change made in the same second.)
    P, f = plain(t, GOLDEN_CPP.replace('"UPDATE_GOLDEN"', "kName").replace("int main(", 'constexpr const char* kName = "RENEW_FILES";\nint main('))
    got = said(t.once(REVIEW % P, f))
    t.check("not found: how to say it", got[-1], 'How the failed tests write their expected files was not found: say it in blit.opt.test.golden_update ("UPDATE_GOLDEN=1", or pytest\'s option for it)')
    t.init(INIT + 'blit.opt.test.golden_update = "RENEW_FILES=yes"\n')
    got = t.once(REVIEW % P, f)[-1]
    t.check("said there", shown(got).split(" | ")[0], "[Accept all]  [Reject all]  3 changes to look over in 2 expected files")
    # (The tests looked for once more as that is found out: the same review, not a run of them.)
    got = t.once(REVIEW.replace("files;goldendump", "files;command:Look for the tests again;goldendump") % P, f)[-1]
    t.check("and with the tests looked for meanwhile", shown(got).split(" | ")[0], "[Accept all]  [Reject all]  3 changes to look over in 2 expected files")


def test_files_left_beside(t):
    # What a test left beside its expected file (approval tests' .received.,
    # a .actual): shown with nothing run; accepted, it takes its place, and
    # either way it is taken away.
    t.init(INIT)
    f = t.write("r/main.cpp", "int main() {}\n")
    t.write("r/tests/menu.approved.txt", "soup\nbread\n")
    t.write("r/tests/menu.received.txt", "soup\nrice\n")
    t.write("r/tests/list.txt", "a\n")
    t.write("r/tests/list.txt.actual", "b\n")
    t.write("r/tests/first.received.json", "{}\n")
    P = t.path("r")
    files = lambda: " ".join(sorted(os.listdir(P + "/tests")))
    b = t.blit(f, size="1200x800")
    got = b("workdir:%s;frame;command:Review the changed expected files;goldendump" % P)
    t.check("each with its expected file, one of them new", shown(got[-1]),
            "[Accept all]  [Reject all]  3 changes to look over in 3 expected files | tests/first.approved.json  new |   [Accept]  [Reject]  the whole file |        + {}"
            " | tests/list.txt |   [Accept]  [Reject]  line 1 |      1 - a |        + b | tests/menu.approved.txt |   [Accept]  [Reject]  line 2 |      2 - bread |        + rice")
    b("key:y;goldendump;key:n;goldendump;key:y;goldendump")
    t.check("in its place, and none left beside", (files(), read(P + "/tests/list.txt"), read(P + "/tests/menu.approved.txt")), ("first.approved.json list.txt menu.approved.txt", "a\n", "soup\nrice\n"))
    b("key:u;goldendump;key:u;goldendump")
    t.check("taken back: both there again", (files(), read(P + "/tests/menu.approved.txt")), ("first.approved.json list.txt list.txt.actual menu.approved.txt menu.received.txt", "soup\nbread\n"))
    t.check("with none", said(t.once("workdir:%s;frame;command:Review the changed expected files;goldendump" % t.path("s2"), t.write("s2/main.cpp", "int main() {}\n")))[-1],
            "No test has failed, and none left a file of its own beside an expected one")
