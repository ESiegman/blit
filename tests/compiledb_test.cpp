// A compile database made as clangd takes it (compiledb.hpp): GCC's own
// flags out of "command" words and "arguments" strings, a macOS SDK's C
// headers out of the include folders; "" where nothing is to change.
#include <cstdio>
#include <string>

#include "compiledb.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    check("a command's word", db_without_gcc_flags(R"([{"command":"gcc -O2 -mlongcalls -c a.c","file":"a.c"}])"), R"([{"command":"gcc -O2 -c a.c","file":"a.c"}])");
    check("an argument", db_without_gcc_flags(R"([{"arguments":["gcc", "-fanalyzer", "-c", "a.c"]}])"), R"([{"arguments":["gcc", "-c", "a.c"]}])");
    check("the last argument", db_without_gcc_flags(R"([{"arguments":["gcc", "-c", "-fipa-pta"]}])"), R"([{"arguments":["gcc", "-c"]}])");
    check("a flag that only starts so", db_without_gcc_flags(R"([{"command":"gcc -fanalyzer-verbose a.c"}])"), "");
    check("none", db_without_gcc_flags(R"([{"command":"clang a.c"}])"), "");
    check("the SDK's C headers",
          db_without_sdk_includes(R"([{"directory":"/p","command":"c++ -isystem /Sdk/MacOSX.sdk/usr/include -I/p/inc -I/Sdk/MacOSX.sdk/usr/include/ a.cpp","file":"a.cpp"}])"),
          "[{\"directory\":\"/p\",\"command\":\"c++ -I/p/inc a.cpp\",\"file\":\"a.cpp\"}]\n");
    check("one in quotes, and the others' quotes kept",
          db_without_sdk_includes(R"([{"command":"c++ -isystem \"/My Sdk/X.sdk/usr/include\" -DA='b c' '-I/X.sdk/usr/include' -D\"S=\\\"x\\\"\" a.cpp >log 2>&1"}])"),
          "[{\"command\":\"c++ -DA='b c' -D\\\"S=\\\\\\\"x\\\\\\\"\\\" a.cpp >log 2>&1\"}]\n");
    check("arguments", db_without_sdk_includes(R"([{"arguments":["c++","-isystem","/X.sdk/usr/include","a.cpp"]}])"), "[{\"arguments\":[\"c++\",\"a.cpp\"]}]\n");
    check("no SDK", db_without_sdk_includes(R"([{"command":"c++ -I/usr/include a.cpp"}])"), "");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("compiledb: all passed\n");
    return failed ? 1 : 0;
}
