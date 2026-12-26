// What vcpkg calls the machine a CMake toolchain file is for
// (vcpkgstate.hpp): its triplet, from the file's set() lines however CMake
// lets them be written.
#include "vcpkgstate.hpp"

#include <cstdio>
#include <string>

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& toolchain, const std::string& want) {
    std::string why;
    std::string got = vcpkg_triplet_for(toolchain, &why);
    if (got.empty()) got = why;
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    check("as usually written", "set(CMAKE_SYSTEM_NAME Linux)\nset(CMAKE_SYSTEM_PROCESSOR aarch64)\n", "arm64-linux");
    check("in capitals, spaces about the bracket, quotes", "SET(CMAKE_SYSTEM_NAME \"Linux\")\nset ( CMAKE_SYSTEM_PROCESSOR\tx86_64 )\n", "x64-linux");
    check("a longer name is another variable", "set(CMAKE_SYSTEM_NAME_LONG Windows)\nset(CMAKE_SYSTEM_NAME Linux)\nset(CMAKE_SYSTEM_PROCESSOR armv7)\n", "arm-linux");
    check("a variable used, and one unset", "unset(CMAKE_SYSTEM_NAME CACHE)\nset(NAME ${CMAKE_SYSTEM_NAME} x)\nmessage(CMAKE_SYSTEM_NAME Darwin)\n", "the toolchain sets no CMAKE_SYSTEM_NAME");
    check("a line in a comment", "# set(CMAKE_SYSTEM_NAME Windows)\nset(CMAKE_SYSTEM_NAME Linux)\nset(CMAKE_SYSTEM_PROCESSOR i686)\n", "x86-linux");
    check("bare metal", "set(CMAKE_SYSTEM_NAME Generic)\n", "vcpkg has no triplet for generic (bare metal)");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("vcpkgstate: all passed\n");
    return failed ? 1 : 0;
}
