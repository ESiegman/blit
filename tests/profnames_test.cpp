// A profile's function names (profnames.hpp): short for a frame, tidied
// for the list, bare as the source says them.
#include <cstdio>
#include <string>

#include "framename.hpp"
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
    check("operator<<", prof_short_name("std::operator<<(std::ostream&, char const*)"), "std::operator<<");
    check("operator<<, a template, what it returns", prof_short_name("std::ostream& geo::operator<< <int>(std::ostream&, geo::Box<int> const&)"), "geo::operator<< <int>");
    check("operator<, its template arguments right after", prof_short_name("bool geo::operator<<int>(geo::Box<int> const&, geo::Box<int> const&)"), "geo::operator<<int>");
    check("operator<, a method's", prof_short_name("geo::Box<int>::operator<(geo::Box<int> const&) const"), "Box::operator<");
    check("operator>>, operator->, operator<=>", prof_short_name("a::B::operator>>(int)") + " " + prof_short_name("a::B<C<int>>::operator->() const") + " " + prof_short_name("a::B::operator<=>(a::B const&) const"),
          "B::operator>> B::operator-> B::operator<=>");
    check("not an operator", prof_short_name("geo::my_operator<int>(int)"), "my_operator<int>");
    check("operator<< bare", prof_bare_name("geo::operator<< <int>(std::ostream&, int)") + " " + prof_bare_name("geo::operator<<int>(int)"), "geo::operator<< geo::operator<");
    const auto place = [](std::string_view n) { const size_t at = frame_place_open(n); return at == std::string_view::npos ? std::string("none") : std::string(n.substr(0, at)) + "|" + std::string(n.substr(at + 2)); };
    check("a frame's place", place("run (/p/app.py:12)"), "run|/p/app.py:12)");
    check("in a folder with brackets", place("run (/p/proj (copy)/app.py:12)"), "run|/p/proj (copy)/app.py:12)");
    check("with one bracket", place("run (/p/proj (x/app.py:12)") + " " + place("run (/p/proj :)/app.py:12)"), "run|/p/proj (x/app.py:12) run|/p/proj :)/app.py:12)");
    check("after a name with brackets", place("void call(void (*)(int)) (a.cpp:3)") + " " + place("int (anonymous namespace)::f(int) (a.cpp:3)"), "void call(void (*)(int))|a.cpp:3) int (anonymous namespace)::f(int)|a.cpp:3)");
    check("none", place("run"), "none");
    check("bare", prof_bare_name("ns::Table<int>::find(int)"), "find");
    check("bare, a template", prof_bare_name("ns::lookup<int>(int)"), "lookup");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("profnames: all passed\n");
    return failed ? 1 : 0;
}
