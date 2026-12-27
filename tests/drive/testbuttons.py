"""The run and debug buttons beside a C++ test (GoogleTest's, Catch2's),
where it is written: its parameters and types, a test program CTest does not
know, one written since its program was built. The two libraries and the
debugger are stand-ins (the headers below; tests/fake_dap.cpp). Needs cmake
and a C++ compiler.
"""

import glob
import json
import os
import re
import shutil
import subprocess
import time

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"

# What both have: the tests by name, the ones a filter picks run, a JUnit report.
COMMON = r"""#pragma once
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
struct FakeTest { std::string suite, name; void (*run)(int); int param; };
inline std::vector<FakeTest>& fake_tests() { static std::vector<FakeTest> all; return all; }
inline bool fake_failed = false;
inline bool fake_add(FakeTest t) { fake_tests().push_back(t); return true; }
#define FAKE_EXPECT(x) do { if (!(x)) fake_failed = true; } while (0)
inline int fake_run(const char* filter, const std::string& report, bool whole) {
    if (FILE* f = std::fopen(RAN, "a")) std::fprintf(f, "%s\n", filter ? filter : "all"), std::fclose(f);
    std::string out = "<testsuites><testsuite>";
    int bad = 0;
    for (const FakeTest& t : fake_tests()) {
        const std::string id = whole ? t.name : t.suite + "." + t.name;
        const std::string picked = std::string(whole ? "," : ":") + (filter ? filter : "") + (whole ? "," : ":");
        if (filter && picked.find((whole ? "," : ":") + id + (whole ? "," : ":")) == std::string::npos) continue;
        fake_failed = false;
        t.run(t.param);
        bad += fake_failed;
        out += "<testcase classname=\"" + t.suite + "\" name=\"" + t.name + "\" time=\"0.001\">" + (fake_failed ? "<failure message=\"no\"/>" : "") + "</testcase>";
    }
    if (FILE* f = report.empty() ? nullptr : std::fopen(report.c_str(), "w")) std::fputs((out + "</testsuite></testsuites>").c_str(), f), std::fclose(f);
    return bad ? 1 : 0;
}
"""
GTEST = r"""#pragma once
#include "../fake.hpp"
#define TEST(S, N) static void S##_##N(int); static const bool S##_##N##_in = fake_add({#S, #N, S##_##N, 0}); static void S##_##N(int)
#define TEST_P(S, N) static void S##_##N(int); static const bool S##_##N##_in = fake_add({"Few/" #S, #N "/0", S##_##N, 1}) && fake_add({"Few/" #S, #N "/1", S##_##N, 2}); static void S##_##N([[maybe_unused]] int param)
#define EXPECT_EQ(a, b) FAKE_EXPECT((a) == (b))
int main(int argc, char** argv) {
    const char* filter = nullptr;
    std::string report, suite;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--gtest_list_tests")) {
            for (const FakeTest& t : fake_tests()) {
                if (t.suite != suite) std::printf("%s.\n", (suite = t.suite).c_str());
                std::printf("  %s\n", t.name.c_str());
            }
            return 0;
        }
        if (!std::strncmp(argv[i], "--gtest_filter=", 15)) filter = argv[i] + 15;
        if (!std::strncmp(argv[i], "--gtest_output=xml:", 19)) report = argv[i] + 19;
    }
    return fake_run(filter, report, false);
}
"""
CATCH = r"""#pragma once
#include "../fake.hpp"
#define FAKE_CASE2(N, L) static void fake_case_##L(int); static const bool fake_in_##L = fake_add({"notes.global", N, fake_case_##L, 0}); static void fake_case_##L(int)
#define FAKE_CASE(N, L) FAKE_CASE2(N, L)
#define TEST_CASE(N, ...) FAKE_CASE(N, __LINE__)
#define CHECK(x) FAKE_EXPECT(x)
int main(int argc, char** argv) {
    const char* filter = nullptr;
    std::string report;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--list-tests")) {
            std::string out;
            for (const FakeTest& t : fake_tests()) out += (out.empty() ? "{\"name\":\"" : ",{\"name\":\"") + t.name + "\"}";
            return std::printf("{\"listings\":{\"tests\":[%s]}}\n", out.c_str()), 0;
        }
        if (!std::strcmp(argv[i], "--reporter") && i + 1 < argc) {
            if (!std::strncmp(argv[++i], "JUnit::out=", 11)) report = argv[i] + 11;
        } else {
            filter = argv[i];
        }
    }
    return fake_run(filter, report, true);
}
"""
SHAPES = """#include <gtest/gtest.h>

TEST(Shapes, Square) {
    EXPECT_EQ(3 * 3, 9);
}

TEST_P(Sides, Grow) {
    EXPECT_EQ(param, 1);
}

// TEST(Shapes, Not) is in a comment
TEST(Shapes,
     Strip) {
    EXPECT_EQ(2 * 6, 13);
}
"""
NOTES = """#include <catch2/catch_test_macros.hpp>

TEST_CASE("a note is kept", "[notes]") {
    CHECK(true);
}

TEST_CASE("a note is lost") {
    CHECK(1 == 2);
}
"""
CMAKE = """cmake_minimum_required(VERSION 3.21)
project(two CXX)
set(CMAKE_CXX_STANDARD 20)
enable_testing()
include_directories(${CMAKE_SOURCE_DIR}/fake)
add_compile_definitions(RAN="${CMAKE_SOURCE_DIR}/ran.txt")
add_executable(shapes_test shapes_test.cpp)
add_test(NAME shapes COMMAND shapes_test)
add_executable(notes_test notes_test.cpp)
"""


def cmake(*args):
    if subprocess.run(["cmake"] + list(args), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode != 0:
        raise AssertionError("testbuttons: cannot build the project")


def project(t, build=True):
    t.init(INIT)
    t.write("two/fake/fake.hpp", COMMON)
    t.write("two/fake/gtest/gtest.h", GTEST)
    t.write("two/fake/catch2/catch_test_macros.hpp", CATCH)
    t.write("two/shapes_test.cpp", SHAPES)
    t.write("two/notes_test.cpp", NOTES)
    t.write("two/CMakeLists.txt", CMAKE)
    # (What blit asks of CMake, left in the build folder as it leaves it.)
    t.write("two/build/.cmake/api/v1/query/client-blit/query.json", '{"requests":[{"kind":"codemodel","version":2},{"kind":"cache","version":2},{"kind":"toolchains","version":1}]}\n')
    P = t.path("two")
    cmake("-S", P, "-B", P + "/build")
    if build:
        cmake("--build", P + "/build")
    return P


def ran(P):
    """What each test program was asked to run since the last look."""
    try:
        with open(P + "/ran.txt") as f:
            text = f.read().strip().replace("\n", ", ")
        os.remove(P + "/ran.txt")
        return text
    except OSError:
        return "nothing"


def buttons(b):
    """The lines with a mark in the gutter's first and second cell."""
    return b.last("testdump;frame;testbuttons")


def test_googletest(t):
    P = project(t)
    b = t.blit(P + "/shapes_test.cpp", size="1200x800")
    b("workdir:%s;frame;testdump" % P)
    t.check("a run and a debug button beside each test", buttons(b), "3 run debug, 7 run debug, 12 run debug")
    t.check("one run by its button, and passed", (b.last("breakclick:3;testdump").split(" | here: ")[1], ran(P)), ("3+ 7. 7. 12.", "Shapes.Square"))
    t.check("one over two lines, failed", (b.last("breakclick:12;testdump").split(" | here: ")[1], ran(P)), ("3+ 7. 7. 12x", "Shapes.Strip"))
    t.check("a parametrised one: each of its cases", (b.last("breakclick:7;testdump").split(" | here: ")[1], ran(P)), ("3+ 7+ 7x 12x", "Few/Sides.Grow/0:Few/Sides.Grow/1"))


def test_catch2_in_no_ctest_test(t):
    # Its program is one CMake builds, which no add_test() runs: asked for its tests all the same.
    P = project(t)
    b = t.blit(P + "/notes_test.cpp", size="1200x800")
    b("workdir:%s;frame;testdump" % P)
    t.check("a run and a debug button beside each test", buttons(b), "3 run debug, 7 run debug")
    t.check("one run by its button", (b.last("breakclick:3;testdump").split(" | here: ")[1], ran(P)), ("3+ 7.", "a note is kept"))
    t.check("the other, failed", (b.last("breakclick:7;testdump").split(" | here: ")[1], ran(P)), ("3+ 7x", "a note is lost"))


def test_written_since_the_program_was_built(t):
    # Never built: the button is there, and builds first. Then one more test
    # written, its button too.
    P = project(t, build=False)
    f = P + "/shapes_test.cpp"
    b = t.blit(f, size="1200x800")
    b("workdir:%s;frame;testdump" % P)
    t.check("before any build", buttons(b), "3 run debug, 7 run debug, 12 run debug")
    t.check("built, found and run", (b.last("breakclick:3;testdump").split(" | here: ")[1], ran(P)), ("3+ 7. 7. 12.", "Shapes.Square"))
    # (What was built made older first: the Mac's make tells times by the second.)
    old = time.time() - 10
    for made in glob.glob(P + "/build/**/shapes_test*.o", recursive=True) + [P + "/build/shapes_test"]:
        os.utime(made, (old, old))
    b("key:%s;text:TEST(Shapes, Ring) {}\n;command:Save;frame" % ("cmd+Down" if t.mac else "ctrl+End"))  # (the file's end)
    t.check("a new one", buttons(b), "3 run debug, 7 run debug, 12 run debug, 16 run debug")
    t.check("found once it is built, and run", (b.last("breakclick:16;testdump").split(" | here: ")[1].split(" ")[-1], ran(P)), ("16+", "Shapes.Ring"))


def test_build_that_ends_while_tests_are_looked_for(t):
    # The first folder looked in before the build made its programs, and the
    # second only after it had (its ctest waits for them): looked for once
    # more, and the one pressed run.
    P = project(t, build=False)
    t.write("two/build2/CTestTestfile.cmake", "")
    t.write("fake/bin/ctest", """#!/bin/sh
case "$*" in
*build2*)
    if rm "%s/slow" 2>/dev/null; then
        n=0
        while [ $n -lt 300 ] && ! { [ -x "%s/build/shapes_test" ] && [ -x "%s/build/notes_test" ]; }; do sleep 0.1; n=$((n + 1)); done
        sleep 1
    fi ;;
esac
exec "%s" "$@"
""" % (P, P, P, shutil.which("ctest", path=t.env["PATH"])), 0o755)
    b = t.blit(P + "/shapes_test.cpp", size="1200x800", env={"PATH": t.path("fake/bin") + os.pathsep + t.env["PATH"]})
    b("workdir:%s;frame;testdump" % P)
    t.check("before any build", buttons(b), "3 run debug, 7 run debug, 12 run debug")
    t.write("two/slow", "")
    said = b.last("command:Look for the tests again;breakclick:3;testdump")
    t.check("the build ended meanwhile", os.path.exists(P + "/slow"), False)
    t.check("built, found and run", (said.split(" | here: ")[-1], ran(P)), ("3+ 7. 7. 12.", "Shapes.Square"))


def test_debug(t):
    dap = os.path.join(os.path.dirname(t.binary), "blit_fakedap")
    if not os.access(dap, os.X_OK):
        t.skip("no %s" % dap)
    P = project(t)
    t.write("fake/bin/xcrun", '#!/bin/sh\ncase "$1" in --find) echo "%s" ;; lldb-dap) exec "%s" ;; *) exit 1 ;; esac\n' % (dap, dap), 0o755)
    t.write("fake/bin/lldb-dap", '#!/bin/sh\nexec "%s"\n' % dap, 0o755)
    log = t.path("fake/log")
    env = {"PATH": t.path("fake/bin") + os.pathsep + t.env["PATH"], "BLIT_FAKE_DAP_LOG": log}

    def asked(script, f):
        """The program and its arguments the debugger was asked to launch."""
        if os.path.exists(log):
            os.remove(log)
        t.once("workdir:%s;frame;testdump;%s;debugwait:stopped;key:shift+F5;debugwait:idle" % (P, script), f, env=env)
        with open(log) as said:
            line = [l for l in said.read().split("\n") if l.startswith("launch")]
        a = json.loads(re.sub(r"^launch\s*", "", line[0])) if line else {}
        return os.path.basename(a.get("program", "none")), a.get("args")

    t.check("GoogleTest's, by its debug button", asked("bugclick:3", P + "/shapes_test.cpp"), ("shapes_test", ["--gtest_filter=Shapes.Square"]))
    t.check("all the cases of a parametrised one", asked("bugclick:7", P + "/shapes_test.cpp"), ("shapes_test", ["--gtest_filter=Few/Sides.Grow/0:Few/Sides.Grow/1"]))
    t.check("Catch2's", asked("bugclick:7", P + "/notes_test.cpp"), ("notes_test", ["a note is lost"]))
    t.check("at the cursor, by its command", asked("key:Down;key:Down;command:Debug the test at the cursor", P + "/notes_test.cpp"), ("notes_test", ["a note is kept"]))
    t.check("nothing was run", ran(P), "nothing")
