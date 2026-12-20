// A profile's function names (profnames.hpp): short for a frame, tidied
// for the list, bare as the source says them.
#include <cstdio>
#include <string>

#include "profnames.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    check("short", prof_short_name("geo::Mesh::refine(int, double) const"), "refine");
    check("an operator keeps its class", prof_short_name("std::__1::vector<int, std::__1::allocator<int>>::operator[][abi:ne200100](unsigned long)"),
          "vector::operator[]");
    check("operator()", prof_short_name("main::$_0::operator()() const"), "$_0::operator()");
    check("a library's place", prof_short_name("[libc.so.6]"), "[libc.so.6]");
    check("a path", prof_short_name("/usr/lib/x.so"), "/usr/lib/x.so");
    check("Python's", prof_short_name("pkg.mod.run"), "run");
    check("tidy", prof_tidy_name("std::__1::vector<geo::P, std::__1::allocator<geo::P>>::push_back[abi:ne200100](geo::P&&)"),
          "std::vector<geo::P>::push_back(geo::P&&)");
    check("bare", prof_bare_name("ns::Table<int>::find(int)"), "find");
    check("bare, a template", prof_bare_name("ns::lookup<int>(int)"), "lookup");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("profnames: all passed\n");
    return failed ? 1 : 0;
}
