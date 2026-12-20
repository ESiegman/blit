// The cores systemd keeps, read (coredumps.hpp): coredumpctl's JSON, those
// whose core is gone left out.
#include <cstdio>
#include <string>
#include <vector>

#include "coredumps.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    std::vector<CoreDump> cores;
    const bool ok = coredumps_read(R"([{"time":1700000000000000,"pid":42,"uid":1000,"gid":1000,"sig":11,"corefile":"present","exe":"/home/me/app"},)"
                                   R"({"time":1700000001000000,"pid":43,"corefile":"missing","exe":"/usr/bin/x"}])",
                                   &cores);
    std::string got;
    for (const CoreDump& c : cores) got += std::to_string(c.pid) + " " + c.exe + " " + std::to_string(c.time) + "|";
    check("present ones", std::string(ok ? "" : "no ") + got, "42 /home/me/app 1700000000000000|");
    check("not JSON", coredumps_read("No coredumps found.", &cores) ? "yes" : "no", "no");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("coredumps: all passed\n");
    return failed ? 1 : 0;
}
