// A tab named on Vim's command line and completed there (tabnames.hpp).
#include "tabnames.hpp"

#include <cstdio>

using namespace blit;

namespace {

int failures = 0;
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failures;
    std::printf("FAILED %s\n  got:  %s\n  want: %s\n", what.c_str(), got.c_str(), want.c_str());
}

const std::vector<std::string> kTabs = {"/p/src/main.c", "/p/lib/main.c", "/p/src/main.cpp", "/p/domain.txt", "my notes", "", "/p/42"};

std::string named(std::string_view typed) {
    std::string out;
    for (const size_t i : tabs_named(kTabs, typed)) out += (out.empty() ? "" : " ") + std::to_string(i);
    return out;
}
std::string completed(const std::vector<std::string>& tabs, std::string_view typed) {
    std::string out;
    for (const std::string& c : tab_completions(tabs, typed)) out += (out.empty() ? "" : "|") + c;
    return out;
}

}  // namespace

int main() {
    check("the start of a name, before a piece inside another", named("mai"), "0 1 2");
    check("a whole name, before one that goes on", named("main.c"), "0 1");
    check("a piece of a path", named("lib/ma"), "1");
    check("a whole path", named("/p/src/main.c"), "0");
    check("a piece inside a name", named("omain"), "3");
    check("none", named("zebra"), "");

    check("names, a folder before one there are two of", completed(kTabs, "mai"), "src/main.c|lib/main.c|main.cpp|domain.txt");
    check("a piece with a folder in it", completed(kTabs, "c/main.c"), "src/main.c|src/main.cpp");
    check("a title with a blank", completed(kTabs, "my n"), "my notes");
    check("a name that is a number: with its folder", completed(kTabs, "42"), "p/42");
    check("nothing typed: every tab with a name", completed(kTabs, ""), "src/main.c|lib/main.c|main.cpp|domain.txt|my notes|p/42");
    check("one path the end of another", completed({"/a/b.c", "/z/a/b.c"}, "b"), "/a/b.c|z/a/b.c");
    check("two that nothing tells apart", completed({"Terminal", "Terminal"}, "T"), "");
    // Each one names its tab alone.
    for (const std::string& c : tab_completions(kTabs, "")) check("alone: " + c, std::to_string(tabs_named(kTabs, c).size()), "1");
    if (failures) std::printf("%d failures\n", failures);
    else std::printf("ok\n");
    return failures != 0;
}
