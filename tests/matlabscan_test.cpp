// A MATLAB error's place (src/core/buildmatlab.cpp): its stack names
// functions, not files, so a place is only where a file is there; asked
// through look_with, once for each, where asking is slow.
#include <algorithm>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "buildscan.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string found(BuildScan& s, const std::string& text) {
    s.feed(text);
    s.finish();
    std::string out;
    for (const BuildProblem& p : s.found()) out += (out.empty() ? "" : " | ") + p.path + ":" + std::to_string(p.line) + " " + p.message + (p.count > 1 ? " x" + std::to_string(p.count) : "");
    return out;
}

int main() {
    // (interp1 is MATLAB's own: its file is in no folder of the project's.)
    const std::string error = "Error using interp1 (line 128)\nSample points must be unique.\n\nError in filters/smooth (line 7)\n    y = interp1(a, b, c);\n\nError in main (line 3)\nsmooth(1);\n";
    std::map<std::string, int> asked;
    auto there = [&](const std::string& p) { return ++asked[p], p.ends_with("/w/main.m"); };
    BuildScan far("ssh://box/w");
    far.look_with(there);
    check("on another machine: the file that is there", found(far, error + "\n>> \n" + error), "ssh://box/w/main.m:3 Sample points must be unique.");
    int most = 0;
    for (const auto& [path, n] : asked) most = std::max(most, n);
    check("each file asked for once", std::to_string(most), "1");
    BuildScan none("ssh://box/w");
    check("with no way to ask: no file made up", found(none, error), "ssh://box/w/matlab:1 Sample points must be unique.");
    BuildScan here("/w", [](const std::string& p) { return p == "/w/main.m"; });
    check("on this machine", found(here, error), "/w/main.m:3 Sample points must be unique.");
    if (!failed) std::puts("matlabscan_test: ok");
    return failed ? 1 : 0;
}
