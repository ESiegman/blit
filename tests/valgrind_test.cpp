// Valgrind's XML read (valgrind.hpp): each error at the project's first
// frame, its kind, what it says (escaped), its stack as notes.
#include <cstdio>
#include <string>

#include "valgrind.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    const std::string xml = R"(<?xml version="1.0"?>
<valgrindoutput>
<error>
  <unique>0x0</unique>
  <kind>InvalidRead</kind>
  <what>Invalid read of size 4 &amp; more</what>
  <stack>
    <frame><ip>0x1</ip><fn>memcpy</fn><dir>/usr/lib</dir><file>string.c</file><line>10</line></frame>
    <frame><ip>0x2</ip><fn>read_all(int)</fn><dir>/p/src</dir><file>io.cpp</file><line>42</line></frame>
    <frame><ip>0x3</ip><fn>main</fn></frame>
  </stack>
</error>
<error>
  <kind>Leak_DefinitelyLost</kind>
  <xwhat><text>8 bytes in 1 blocks are definitely lost</text></xwhat>
  <stack><frame><fn>malloc</fn></frame></stack>
</error>
<error>
  <kind>UninitCondition</kind>
  <what>Conditional jump</what>
  <stack><frame><fn>f</fn><file>/elsewhere/a.c</file><line>0</line></frame></stack>
</error>
</valgrindoutput>
)";
    const auto v = valgrind_problems(xml, "/p");
    check("count (one with no file left out)", std::to_string(v.size()), "2");
    if (v.size() == 2) {
        check("at the project's frame", v[0].path + ":" + std::to_string(v[0].line), "/p/src/io.cpp:42");
        check("what, unescaped, and where", v[0].message, "Invalid read of size 4 & more (in read_all(int))");
        check("kind", v[0].code, "InvalidRead");
        check("notes: the frames with a file", std::to_string(v[0].notes.size()), "2");
        check("else the first with a file, line 1 at least", v[1].path + ":" + std::to_string(v[1].line), "/elsewhere/a.c:1");
    }
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("valgrind: all passed\n");
    return failed ? 1 : 0;
}
