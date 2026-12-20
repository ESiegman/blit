// A build folder's targets read (cmakeproj.hpp's cmake_targets): make's
// and Ninja's help, CMake's own targets and files' objects left out, then
// the executables Ninja's own list has.
#include <cstdio>
#include <string>

#include "cmakeproj.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string joined(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += s + " ";
    return out;
}

int main() {
    bool said = false;
    check("make's", joined(cmake_targets("The following are some of the valid targets for this Makefile:\n... all (the default if no target is provided)\n"
                                         "... clean\n... depend\n... app\n... core\n... src/a.o\n... src/a.i\n",
                                         &said)),
          "all app core ");
    check("said", said ? "yes" : "no", "yes");
    check("Ninja's", joined(cmake_targets("All primary targets available:\n\nlib: phony\nall: phony\nhelp: phony\nsub/x: phony\n\n\f\n"
                                          "tool: CXX_EXECUTABLE_LINKER__tool_Debug\nlib.a: CXX_STATIC_LIBRARY_LINKER__lib_Debug\nlib: phony\n",
                                          &said)),
          "all lib tool ");
    const std::string none = joined(cmake_targets("", &said));  // (said read after it ran)
    check("nothing printed", none + (said ? "said" : "silent"), "all silent");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("cmaketargets: all passed\n");
    return failed ? 1 : 0;
}
