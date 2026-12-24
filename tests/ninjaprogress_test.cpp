// How far a build has got, read from its output (ninjaprogress.hpp):
// Ninja's "[n/m]", CMake's Makefiles' "[ 42%]", a terminal's redrawn line,
// a status cut between two pieces of output, and lines that only look so.
#include <cstdio>
#include <string>

#include "ninjaprogress.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string line(std::string_view l) {
    BuildSteps s;
    return build_steps_line(l, &s) ? build_steps_words(s) : "-";
}

static std::string scan(std::string_view t) {
    BuildSteps s;
    return build_steps_scan(t, &s) ? build_steps_words(s) : "-";
}

int main() {
    check("ninja's", line("[412/1290] Building CXX object src/CMakeFiles/blit.dir/app.cpp.o"), "412/1290");
    check("the last step", line("[1290/1290] Linking CXX executable blit"), "1290/1290");
    check("cmake's makefiles", line("[ 42%] Building CXX object CMakeFiles/a.dir/a.cpp.o"), "42%");
    check("cmake's, right-aligned", line("[  5%] Built target core"), "5%");
    check("cmake's, done", line("[100%] Linking CXX executable a"), "100%");
    check("a smart terminal's redraw", line("\x1b[K[3/10] CXX a.o"), "3/10");
    check("in colour", line("\x1b[1m\x1b[32m[7/9]\x1b[0m CC b.o"), "7/9");
    check("bazel's", line("\x1b[32m[24 / 46]\x1b[0m Compiling googletest/src/gtest.cc; 1s linux-sandbox ... (4 actions, 3 running)"), "24/46");
    check("bazel's, over a thousand", line("[1,204 / 15,310] 2 / 3 tests, 1 failed; Compiling a.cc"), "1204/15310");
    check("commas that are no thousands", line("[1,2 / 15] nope"), "-");
    check("not at the start", line("  [3/10] indented"), "-");
    check("a word in brackets", line("[INFO] Scanning for projects..."), "-");
    check("not numbers", line("[3/x] nope"), "-");
    check("more done than all", line("[11/10] nope"), "-");
    check("of none", line("[0/0] nope"), "-");
    check("not closed", line("[3/10 nope"), "-");
    check("over 100%", line("[142%] nope"), "-");
    check("too many digits", line("[1234567890/9] nope"), "-");
    check("empty", line(""), "-");

    check("the last of several lines", scan("[1/3] a\n[2/3] b\n[3/3] c\n"), "3/3");
    check("a terminal's redrawn line", scan("\r[1/3] a\x1b[K\r[2/3] b\x1b[K"), "2/3");
    check("other lines after it", scan("[5/8] cc x.c\nx.c:3:1: warning: unused\n"), "5/8");
    check("none", scan("make: Nothing to be done for 'all'.\n"), "-");
    check("cut before its ]", scan("[1/3] a\n[2/3"), "1/3");
    check("windows line ends", scan("[4/6] a\r\n[5/6] b\r\n"), "5/6");

    // A status cut between two pieces: the tail kept, read with the next.
    const std::string first = "[1/9] a\n[2/9] b\n[3";
    const std::string tail(build_steps_tail(first));
    check("the tail kept", tail, "[3");
    check("read with the next piece", scan(tail + "/9] c\n"), "3/9");
    check("nothing kept after a line's end", std::string(build_steps_tail("[1/2] a\n")), "");
    check("a long line not kept", std::string(build_steps_tail(std::string(200, 'x'))), "");

    check("no words for none", build_steps_words(BuildSteps{}), "");
    check("any", BuildSteps{}.any() ? "yes" : "no", "no");

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("ninjaprogress: all passed\n");
    return failed ? 1 : 0;
}
