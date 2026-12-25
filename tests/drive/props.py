"""Property-based tests' failing cases (src/app/apptestprops.cpp): replayed
alone and the same each time, debugged, written into the test's file as an
@example; and the tests' fixtures drawn with what each cost. pytest and
Hypothesis are the real ones, where they are installed; RapidCheck and
GoogleTest are stand-ins, built with cmake.
"""

import os
import re
import shutil
import subprocess

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"

PROPS = """from hypothesis import given, strategies as st


@given(st.integers(), st.text())
def test_small(n, s):
    with open(__file__ + ".ran", "a") as f:
        f.write("%d " % n)
    assert n < 100


@given(st.integers())
def test_fine(n):
    assert n == n
"""

CONFTEST = """import time

import pytest


@pytest.fixture(scope="session")
def db():
    time.sleep(0.4)
    yield {}


@pytest.fixture
def user(db):
    return "ada"
"""

FIXTURE_TESTS = """def test_name(user):
    assert user


def test_other(user):
    assert user


def test_db(db):
    assert db == {}
"""


def has(module):
    return subprocess.run(["python3", "-c", "import " + module], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0


def said(lines):
    s = [l for l in lines if l.startswith("blit: ")]
    return s[-1] if s else ""


def cases(path):
    """What the test was tried on since the last look."""
    try:
        with open(path + ".ran") as f:
            got = f.read().split()
        os.remove(path + ".ran")
        return got
    except OSError:
        return []


def test_a_case_replayed_and_kept(t):
    if not (has("pytest") and has("hypothesis")):
        t.skip("no pytest and Hypothesis on %s" % t.machine)
    t.init(INIT)
    f = t.write("hy/test_props.py", PROPS)
    P = t.path("hy")
    b = t.blit(f, size="1200x900")
    b("workdir:%s;frame;testdump;command:Run the tests;testdump" % P)
    t.check("found by many cases", len(cases(f)) > 5, True)
    for time in ("once", "and again"):
        got = said(b("command:Replay the property's failing case;frame;testdump"))
        t.check("replayed " + time + ": the same failure", re.sub(r"s=.*?\)", "s=...)", got), "blit: Fails the same way again: test_small on test_small(n=100, s=...): " + got.split(": ", 3)[-1])
        t.check("on that case alone, " + time, cases(f), ["100"])
    b("command:Show the test's failure;frame")
    t.check("its failure names the case", "The case that fails | test_small(n=100, s=" in b.last("testfailure"), True)
    # Written into the file: above @given, its name imported, one undo.
    b("open:%s;frame;command:Save the failing case as an example;frame;command:Save;frame" % f)
    with open(f) as r:
        text = r.read()
    t.check("written as an example", re.sub(r"s=.*?\)\n", "s=...)\n", text[:text.index("def")]), "from hypothesis import example, given, strategies as st\n\n\n@example(n=100, s=...)\n@given(st.integers(), st.text())\n")
    t.check("a second time: said", said(b("command:Save the failing case as an example;frame")), "blit: It is written in the test's file already")
    b("command:Run the tests;testdump")
    t.check("tried first from now on", cases(f)[:1], ["100"])
    # Put right: the case passes.
    t.write("hy/test_props.py", PROPS.replace("n < 100", "n < 10**9"))
    b = t.blit(f, size="1200x900")
    t.write("hy/test_props.py", PROPS)
    b("workdir:%s;frame;testdump;command:Run the tests;testdump" % P)
    t.write("hy/test_props.py", PROPS.replace("n < 100", "n < 101"))
    got = said(b("command:Replay the property's failing case;frame;testdump"))
    t.check("mended: it passes, and only that is said", re.sub(r"s=.*?\)", "s=...)", got), "blit: Passes now: test_small on test_small(n=100, s=...). Run the whole test to try its other cases")


def test_a_case_kept_on_another_machine(t):
    # The test's file is not open yet, and there it takes a while to come: the
    # example is written as soon as it is there, with nothing else done.
    if not (has("pytest") and has("hypothesis")):
        t.skip("no pytest and Hypothesis on %s" % t.machine)
    t.init(INIT)
    f = t.write("there/hy/test_props.py", PROPS)
    other = t.write("there/hy/notes.txt", "nothing\n")
    P = "ssh://box" + t.path("there/hy")
    b = t.blit("ssh://box" + other, size="1200x900", env={"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there")})
    b("remotewait;workdir:%s;frame;testdump;command:Run the tests;testdump" % P)
    b("command:Save the failing case as an example;frame;remotewait;settle:300;command:Save;frame;remotewait;settle:300")
    with open(f) as r:
        text = r.read()
    t.check("written once its file has come", re.sub(r"s=.*?\)\n", "s=...)\n", text[:text.index("def")]), "from hypothesis import example, given, strategies as st\n\n\n@example(n=100, s=...)\n@given(st.integers(), st.text())\n")


def by_name(lines):
    """The graph's lines, each box called by its fixture (what pytest lists first differs by version)."""
    of = dict(re.findall(r'(f\d+)\["(\w+)<br/>', "\n".join(lines)))
    return [re.sub(r"\bf\d+\b", lambda m: of.get(m.group(), m.group()), l) for l in lines]


def test_fixtures(t):
    if not has("pytest"):
        t.skip("no pytest and Hypothesis on %s" % t.machine)
    t.init(INIT)
    t.write("fx/conftest.py", CONFTEST)
    f = t.write("fx/test_users.py", FIXTURE_TESTS)
    b = t.blit(f, size="1200x900")
    b("workdir:%s;frame;testdump" % t.path("fx"))
    got = by_name(b("command:Show the tests' fixtures;fixturewait;frame;diagramwait;diagramtab"))
    t.check("before a run: the graph, no costs", [l for l in got if l.startswith(("about", "| "))][:1], ["about 2 fixtures of 3 tests. Run the tests to see what each costs."])
    t.check("each with its scope and tests", [l for l in got if "<br/>" in l or "-->" in l], ['|     db["db<br/>session · 3 tests"]', '|     user["user<br/>function · 2 tests"]', "|     db --> user"])
    got = by_name(b("command:Run the tests;testdump;command:Show the tests' fixtures;fixturewait;frame;diagramwait;diagramtab"))
    node = [l for l in got if '["db<br/>' in l]
    t.check("run: the slow one stands out", [re.sub(r"[\d.]+ ms", "N ms", l) for l in node], ['|     db["db<br/>session · 3 tests<br/>N ms"]:::bad'])
    got = by_name(b("key:Tab;frame;diagramwait;diagramtab"))
    t.check("chosen first, with where it is written", [re.sub(r"[\d.]+ (?:µs|ms|s)\b|\d+%", "N", l) for l in got if l.startswith("> ")], ["> db: db: 3 tests (test_users.py 3) · setup N, teardown N, N of all fixtures' time (conftest.py:6)"])
    t.check("Enter goes there", b.last("key:Return;frame;statusdump").split(" | ")[0], "conftest.py")


FAKE_GTEST = r"""#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
// (One property, as RapidCheck's gtest.h says one: random by the seed, or the case it is given.)
int main(int argc, char** argv) {
    std::string report;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--gtest_list_tests")) return std::puts("Sort.\n  Keeps"), 0;
        if (!std::strncmp(argv[i], "--gtest_output=xml:", 19)) report = argv[i] + 19;
    }
    const char* params = std::getenv("RC_PARAMS");
    if (FILE* f = std::fopen(RAN, "a")) std::fprintf(f, "%s\n", params ? params : "all"), std::fclose(f);
    std::fprintf(stderr, "Using configuration: seed=77\n");
    if (FILE* f = std::fopen(report.c_str(), "w"))
        std::fputs("<testsuites><testsuite><testcase classname=\"Sort\" name=\"Keeps\" time=\"0.001\"><failure message=\"Failed\">sort_test.cpp:3&#x0A;Failed&#x0A;Falsifiable after 4 tests and 2 shrinks&#x0A;&#x0A;"
                   "std::tuple&lt;int&gt;:&#x0A;(41)&#x0A;&#x0A;sort_test.cpp:9:&#x0A;RC_ASSERT(n &lt; 41)&#x0A;</failure></testcase></testsuite></testsuites>", f), std::fclose(f);
    std::fprintf(stderr, "Some of your RapidCheck properties had failures. To reproduce these, run with:\nRC_PARAMS=\"reproduce=BcAx-9\"\n");
    return 1;
}
"""
CMAKE = """cmake_minimum_required(VERSION 3.21)
project(rc CXX)
add_compile_definitions(RAN="${CMAKE_SOURCE_DIR}/ran.txt")
include_directories(${CMAKE_SOURCE_DIR}/fake)
add_executable(sort_test sort_test.cpp)
"""


def test_a_cpp_property(t):
    if not shutil.which("cmake"):
        t.skip("no cmake on %s" % t.machine)
    t.init(INIT)
    t.write("rc/fake/gtest/gtest.h", FAKE_GTEST)
    t.write("rc/CMakeLists.txt", CMAKE)
    f = t.write("rc/sort_test.cpp", '#include <gtest/gtest.h>\n\n// RC_GTEST_PROP(Sort, Keeps, (int n))\n')
    t.write("rc/build/.cmake/api/v1/query/client-blit/query.json", '{"requests":[{"kind":"codemodel","version":2},{"kind":"cache","version":2},{"kind":"toolchains","version":1}]}\n')
    P = t.path("rc")
    for args in (["-S", P, "-B", P + "/build"], ["--build", P + "/build"]):
        if subprocess.run(["cmake"] + args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode != 0:
            raise AssertionError("props: cannot build the project")
    b = t.blit(f, size="1200x900")
    b("workdir:%s;frame;testdump;command:Run the tests;testdump" % P)
    t.check("replayed by RapidCheck's own words, printed as its program ended", said(b("command:Replay the property's failing case;frame;testdump")), "blit: Fails the same way again: Keeps on std::tuple<int>: (41): Failed")
    with open(P + "/ran.txt") as r:
        t.check("what it was run with", r.read().split(), ["all", "reproduce=BcAx-9"])
    t.check("no examples to keep", said(b("command:Save the failing case as an example;frame")), "blit: RapidCheck has no way to keep a case beside its test: it can be replayed")
