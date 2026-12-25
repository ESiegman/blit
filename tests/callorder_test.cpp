// The changes in call order, read (callorder.hpp): the lines a diff
// changed, and which of git grep's lines call a function and which only
// declare it.
#include "callorder.hpp"

#include <cstdio>
#include <string>
#include <vector>

using namespace blit;

static int failed = 0;
static void same(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAILED: %s\n  got  %s\n  want %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}

// How many of these lines call `name` from outside the change.
static std::string calls(const std::string& name, const std::vector<std::string>& lines) {
    CoFunc f;
    f.path = "src/json.cpp", f.name = name, f.line = 1, f.end = 3;
    std::string grep;
    for (size_t i = 0; i < lines.size(); ++i) grep += "src/use.cpp:" + std::to_string(i + 1) + ":" + lines[i] + "\n";
    std::string out;
    for (const std::string& p : co_outside({f}, grep, 100)[0].places) out += (out.empty() ? "" : " ") + p.substr(p.rfind(':') + 1);
    return out;
}

int main() {
    same("a declaration is no caller", calls("helper", {"int helper(void);", "static int helper(int x) {", "    helper(1);", "    return helper(2);", "    x = helper(3);"}), "3 4 5");
    same("a call by its scope is one", calls("dump", {"    json::dump(x);", "    ::dump(x);", "    a::b::dump(x);", "    vec<map<int, char>>::dump(x);", "    return json::dump(x);"}), "1 2 3 4 5");
    same("a definition by its scope is none", calls("dump", {"void json::dump(int x) {", "std::string json::dump(int x)", "static a::b json::dump(int x);", "json::dump(int x) {"}), "");
    same("a call given a lambda is one", calls("each", {"    list::each(all, [&](int x) {"}), "1");
    same("a constructor's definition is none", calls("Json", {"Json::Json(int x)", "a::Json::Json(int x) : x_(x) {}"}), "");
    same("operators, by their names", std::string(co_operator("operator[]") ? "y" : "n") + (co_operator("Vec::operator()") ? "y" : "n") + (co_operator("operator bool") ? "y" : "n") +
                                          (co_operator("operator_of") ? "y" : "n") + (co_operator("operator") ? "y" : "n") + (co_operator("dump") ? "y" : "n"),
         "yyynnn");
    same("a Python definition is none", calls("run", {"def run(self):", "    async def run(x):", "    run(1)", "    default = run(2)"}), "3 4");
    std::string tests;
    for (const char* p : {"src/json_test.cpp", "tests/x.cpp", "test.c", "src/JsonTest.cpp", "a/FooTests.java", "x_spec.rb", "rtl/fifo_tb.sv", "a/test_x.py", "src/apptest.cpp", "src/latest.cpp", "src/contest.py", "src/Latest.java"})
        tests += co_test_path(p) ? "y" : "n";
    same("files of tests, by their names", tests, "yyyyyyyynnnn");
    const std::string line = "use.c:4:    return first(1) + last(2);\n";
    CoFunc first, last;
    first.name = "first", last.name = "last", first.path = last.path = "many.c";
    const auto twice = co_outside({first, last}, line + line);
    same("a line found twice is one place", std::to_string(twice[0].count) + std::to_string(twice[1].count), "11");
    const std::string heads = "refs/heads/work \nrefs/heads/trunk \nrefs/heads/main \n";
    const std::string origin = "refs/remotes/origin/HEAD refs/remotes/origin/trunk\nrefs/remotes/origin/trunk \n";
    same("origin's default branch", co_base(heads + origin, "work"), "trunk");
    same("on it: what is not committed", co_base(heads + origin, "trunk"), "HEAD");
    same("not here: origin's", co_base("refs/heads/work \n" + origin, "work"), "origin/trunk");
    same("no origin: a usual name", co_base(heads, "work"), "main");
    same("develop, where that is all", co_base("refs/heads/develop \nrefs/heads/work \n", "work"), "develop");
    same("on main", co_base(heads, "main"), "HEAD");
    same("on no branch", co_base(heads, ""), "HEAD");
    same("none of them", co_base("refs/heads/work \nrefs/heads/other \n", "work"), "HEAD");
    const auto changed = diff_changed_lines("diff --git a/x.c b/x.c\n--- a/x.c\n+++ b/x.c\n@@ -3 +3,2 @@ int f()\n");
    same("a diff's lines", changed.size() == 1 && changed.begin()->first == "x.c" ? std::to_string(changed.begin()->second.size()) : "none", "2");
    if (!failed) std::puts("callorder: ok");
    return failed ? 1 : 0;
}
