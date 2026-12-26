// Valgrind's XML read (valgrind.hpp): each error at the project's first
// frame, its kind, what it says (escaped), its stack as notes,
// and what it is about (where the memory was freed and allocated) after it.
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

static void check(const char* what, bool got, bool want) { check(what, std::string(got ? "yes" : "no"), std::string(want ? "yes" : "no")); }

int main() {
    const std::string xml = R"(<?xml version="1.0"?>
<valgrindoutput>
<error>
  <unique>0x0</unique>
  <kind>InvalidRead</kind>
  <what>Invalid read of size 4 &amp; more &#8594;</what>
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
<error>
  <kind>InvalidWrite</kind>
  <what>Invalid write of size 1</what>
  <stack><frame><fn>use</fn><dir>/p/src</dir><file>use.c</file><line>7</line></frame></stack>
  <auxwhat>Address 0x4a is 0 bytes inside a block of size 8 free&apos;d</auxwhat>
  <stack>
    <frame><fn>free</fn><obj>/usr/lib/vgpreload.so</obj></frame>
    <frame><fn>drop</fn><dir>/p/src</dir><file>drop.c</file><line>3</line></frame>
  </stack>
  <auxwhat>Block was alloc&apos;d at</auxwhat>
  <stack><frame><fn>make</fn><dir>/p/src</dir><file>make.c</file><line>12</line></frame></stack>
</error>
<error>
  <kind>Race</kind>
  <xwhat><text>Possible data race during write of size 4 by thread #1</text><hthreadid>1</hthreadid></xwhat>
  <stack><frame><fn>one</fn><dir>/p</dir><file>race.c</file><line>5</line></frame></stack>
  <xauxwhat><text>This conflicts with a previous write of size 4 by thread #2</text><hthreadid>2</hthreadid></xauxwhat>
  <stack><frame><fn>two</fn><dir>/p</dir><file>race.c</file><line>9</line></frame></stack>
  <auxwhat>Location 0x10 is a global variable</auxwhat>
  <auxwhat>declared at race.c:2</auxwhat>
</error>
<error>
  <kind>InvalidFree</kind>
  <what>Invalid free()</what>
  <stack><frame><fn>free</fn></frame></stack>
  <auxwhat>Block was alloc&apos;d at</auxwhat>
  <stack><frame><fn>make</fn><dir>/p/src</dir><file>make.c</file><line>12</line></frame></stack>
</error>
<error>
  <kind>ConflictingAccess</kind>
  <what>Conflicting load by thread 3 at 0x0010c014 size 4</what>
  <stack><frame><fn>work</fn><dir>/p</dir><file>race.c</file><line>6</line></frame></stack>
  <allocation_context>
    <stack><frame><fn>main</fn><dir>/p</dir><file>race.c</file><line>12</line></frame></stack>
  </allocation_context>
  <other_segment_start>
    <stack><frame><fn>start</fn><dir>/p</dir><file>race.c</file><line>14</line></frame></stack>
  </other_segment_start>
  <other_segment_end>
    <stack><frame><fn>join</fn><dir>/p</dir><file>race.c</file><line>15</line></frame></stack>
  </other_segment_end>
</error>
<error>
  <kind>HoldtimeErr</kind>
  <acquired_at>
    <stack><frame><fn>take</fn><dir>/p</dir><file>race.c</file><line>20</line></frame></stack>
  </acquired_at>
  <what>Lock on mutex 0x1 was held during 12 ms (threshold: 10 ms).</what>
  <stack><frame><fn>give</fn><dir>/p</dir><file>race.c</file><line>22</line></frame></stack>
  <first_observed_at>
    <what>mutex</what>
    <address>0x1</address>
    <stack><frame><fn>init</fn><dir>/p</dir><file>race.c</file><line>18</line></frame></stack>
  </first_observed_at>
</error>
</valgrindoutput>
)";
    const auto v = valgrind_problems(xml, "/p");
    check("count (one with no file left out)", std::to_string(v.size()), "7");
    check("memcheck", valgrind_command(kValgrindTools[0], "/t/x y.xml", "/p/a b", "-n 1").substr(valgrind_command(kValgrindTools[0], "/t/x y.xml", "/p/a b", "-n 1").find("(umask")),
          "(umask 077; : >'/t/x y.xml'); valgrind --tool=memcheck --leak-check=full --track-origins=yes --xml=yes --xml-file='/t/x y.xml' --child-silent-after-fork=yes -- '/p/a b' -n 1");
    check("the others have none of its flags", valgrind_command(kValgrindTools[1], "/x", "/p", "").contains("--tool=helgrind --xml=yes") && valgrind_command(kValgrindTools[2], "/x", "/p", "").contains("--tool=drd --xml=yes"), true);
    const auto notes = [](const BuildProblem& p) {
        std::string s;
        for (const BuildNote& n : p.notes) s += n.path.empty() ? "[" + n.message + "]" : " " + n.message + "@" + n.path + ":" + std::to_string(n.line) + " ";
        return s;
    };
    if (v.size() == 7) {
        check("DRD: at its own stack", v[5].path + ":" + std::to_string(v[5].line), "/p/race.c:6");
        check("DRD: the other thread's segment", notes(v[5]), " work@/p/race.c:6 [The memory was allocated at] main@/p/race.c:12 [The other thread's access is after] start@/p/race.c:14 [and before] join@/p/race.c:15 ");
        check("DRD: not where the lock was taken", v[6].path + ":" + std::to_string(v[6].line), "/p/race.c:22");
        check("DRD: a lock's", notes(v[6]), " give@/p/race.c:22 [The lock was taken at] take@/p/race.c:20 [The mutex was first seen at] init@/p/race.c:18 ");
        check("at the project's frame", v[0].path + ":" + std::to_string(v[0].line), "/p/src/io.cpp:42");
        check("what, its entities read, and where", v[0].message, "Invalid read of size 4 & more \xE2\x86\x92 (in read_all(int))");
        check("kind", v[0].code, "InvalidRead");
        check("notes: the frames with a file", std::to_string(v[0].notes.size()), "2");
        check("else the first with a file, line 1 at least", v[1].path + ":" + std::to_string(v[1].line), "/elsewhere/a.c:1");
        check("a use after free: at the use", v[2].path + ":" + std::to_string(v[2].line) + " " + v[2].message, "/p/src/use.c:7 Invalid write of size 1 (in use)");
        check("then where it was freed, and where it was allocated", notes(v[2]),
              " use@/p/src/use.c:7 [Address 0x4a is 0 bytes inside a block of size 8 free'd] drop@/p/src/drop.c:3 [Block was alloc'd at] make@/p/src/make.c:12 ");
        check("a race's other access, and what no stack follows", notes(v[3]),
              " one@/p/race.c:5 [This conflicts with a previous write of size 4 by thread #2] two@/p/race.c:9 [Location 0x10 is a global variable][declared at race.c:2]");
        check("no file in its own stack: where the block came from", v[4].path + ":" + std::to_string(v[4].line), "/p/src/make.c:12");
    }
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("valgrind: all passed\n");
    return failed ? 1 : 0;
}
