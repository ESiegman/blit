// What added #include lines cost (includecost.hpp), on made-up files: a
// diamond of includes, whose file at the bottom and whose units count once;
// a header that is there already; no times kept; times for some; two targets
// that find another header by one name; a precompiled header; a circle; a
// header that is the compiler's own; the compiles fitted to the jobs there
// are; and the page.
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "includecost.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void has(const char* what, const std::string& text, const std::string& part, bool want = true) {
    if ((text.find(part) != std::string::npos) == want) return;
    std::printf("FAIL: %s\n    %s %s\n    in %s\n", what, want ? "expected" : "not expected", part.c_str(), text.c_str());
    ++failed;
}

using Files = std::map<std::string, std::string>;

static IncludeCost cost(const Files& files, const std::string& file, const std::string& text, const std::string& commands, const std::map<std::string, double>& ms = {}) {
    const IncludeFiles f{[&](const std::string& p, std::string* t) {
                             const auto it = files.find(p);
                             if (it != files.end()) *t = it->second;
                             return it != files.end();
                         },
                         [&](const std::string& p) { return files.contains(p); }, nullptr};
    return include_cost(file, files.contains(file) ? files.at(file) : "", text, include_units(commands), f, ms);
}

// "fresh/readers/all; HEADER fresh +brings before>after; ..."
static std::string said(const IncludeCost& c) {
    std::string t = std::to_string(c.fresh()) + "/" + std::to_string(c.units.size()) + "/" + std::to_string(c.all);
    for (const IncludeCost::Header& h : c.added)
        t += "; " + (h.path.empty() ? "?" + h.name : h.path) + " " + std::to_string(h.fresh) + " +" + std::to_string(h.brings) + " " + std::to_string(h.before) + ">" + std::to_string(h.after);
    return t;
}
static std::string news(const IncludeCost& c) {
    std::string t;
    for (const IncludeCost::Unit& u : c.units) t += u.source + ":" + std::to_string(u.fresh) + " ";
    return t;
}
static std::string work(const IncludeWork& w) {
    char t[96];
    std::snprintf(t, sizeof t, "%zu of %zu, %.0f ms, %.0f on the clock", w.known, w.units, w.ms, w.clock);
    return t;
}
static std::string entry(const std::string& source, const std::string& flags = "-Iinc", const std::string& out = {}) {
    return R"({"directory":"/p/b","file":"/p/)" + source + R"(","command":"c++ )" + flags + " -c /p/" + source + " -o " + (out.empty() ? source + ".o" : out) + R"("})";
}

// core.hpp is read by a.cpp through left.hpp and through right.hpp, by
// b.cpp at once and by c.cpp through left.hpp; d.cpp does not read it.
// heavy.hpp is a diamond of its own, over base.hpp.
static const Files kDiamond = {
    {"/p/core.hpp", "#pragma once\n"},
    {"/p/left.hpp", "#include \"core.hpp\"\n"},
    {"/p/right.hpp", "#include \"core.hpp\"\n"},
    {"/p/a.cpp", "#include \"left.hpp\"\n#include \"right.hpp\"\n"},
    {"/p/b.cpp", "#include \"core.hpp\"\n#include \"heavy.hpp\"\n"},
    {"/p/c.cpp", "#include \"left.hpp\"\n"},
    {"/p/d.cpp", "int d;\n"},
    {"/p/heavy.hpp", "#include \"one.hpp\"\n#include \"two.hpp\"\n"},
    {"/p/one.hpp", "#include \"base.hpp\"\n"},
    {"/p/two.hpp", "#include \"base.hpp\"\n"},
    {"/p/base.hpp", "\n"},
};
static const std::string kUnits = "[" + entry("a.cpp") + "," + entry("b.cpp") + "," + entry("c.cpp") + "," + entry("d.cpp") + "," + entry("a.cpp") + "]";

static void test_diamond() {
    const IncludeCost c = cost(kDiamond, "/p/core.hpp", "#pragma once\n#include \"heavy.hpp\"\n", kUnits);
    check("each unit once, by however many ways it reads the file", said(c), "2/3/4; /p/heavy.hpp 2 +3 1>3");
    check("each new file once, by however many ways it comes", news(c), "/p/a.cpp:4 /p/b.cpp:0 /p/c.cpp:4 ");
    const IncludeCost two = cost(kDiamond, "/p/core.hpp", "#include \"one.hpp\"\n#include \"two.hpp\"\n", kUnits);
    check("two headers that bring one file", said(two) + " " + news(two), "2/3/4; /p/one.hpp 2 +1 1>3; /p/two.hpp 2 +1 1>3 /p/a.cpp:3 /p/b.cpp:0 /p/c.cpp:3 ");
}

static void test_existing() {
    const std::map<std::string, double> ms = {{"/p/b/b.cpp.o", 700}};
    const IncludeCost c = cost(kDiamond, "/p/b.cpp", kDiamond.at("/p/b.cpp") + "#include \"base.hpp\"\n", kUnits, ms);
    check("a header that is read already, through others", said(c), "0/1/4; /p/base.hpp 0 +0 1>1");
    check("no work", work(include_work(c, true, 4)), "0 of 0, 0 ms, 0 on the clock");
    const std::string page = include_cost_markdown(c, "/p", 4, true);
    has("the page says so", page, "**Adds no work:** the translation unit that reads this file reads all of it already.");
    has("saving compiles it all the same", page, "| All that read it  |     1 |        700 ms |    700 ms |");
    check("the same line once more", said(cost(kDiamond, "/p/c.cpp", "#include \"left.hpp\"\n#include \"left.hpp\"\n", kUnits)), "0/1/4; /p/left.hpp 0 +0 2>2");
    check("a line moved, or in a comment, is not added", std::to_string(includes_added("#include <a>\n#include \"b\"\n", "#include \"b\"\n/*\n#include \"c\"\n*/\n#include <a>\n").size()), "0");
    check("the file includes itself", said(cost(kDiamond, "/p/core.hpp", "#include \"core.hpp\"\n", kUnits)), "0/3/4; /p/core.hpp 0 +0 3>3");
}

static void test_times() {
    const std::string text = "#include \"heavy.hpp\"\n";
    std::string page = include_cost_markdown(cost(kDiamond, "/p/core.hpp", text, kUnits), "/p", 8, true);
    has("no times: the units", page, "**2 translation units get more to read**, of the 3 that read this file.");
    has("no times: none made up", page, "there is no time to give");
    for (const char* t : {" ms ", " s ", "0 s", "min"}) has("no times: not one on the page", page, t, false);

    const IncludeCost some = cost(kDiamond, "/p/core.hpp", text, kUnits, {{"/p/b/a.cpp.o", 1500}, {"/p/b/b.cpp.o", 400}});
    check("a time for one of two", work(include_work(some, true, 8)) + "; " + work(include_work(some, false, 8)), "1 of 2, 1500 ms, 1500 on the clock; 2 of 3, 1900 ms, 1500 on the clock");
    page = include_cost_markdown(some, "/p", 8, true);
    has("a time for one of two, said", page, "about 1.5 s of work, counting only the 1 with a time kept.");
    has("the jobs, said", page, "8 compiles, one for each of this machine's processors");
    has("the cache, said", page, "the compile commands name none");

    IncludeCost c;
    for (const double ms : {500.0, 400.0, 300.0, 300.0}) c.units.push_back({"x", "", 1, ms});
    check("fitted to the jobs", work(include_work(c, true, 2)) + "; " + work(include_work(c, true, 1)), "4 of 4, 1500 ms, 800 on the clock; 4 of 4, 1500 ms, 1500 on the clock");

    const IncludeCost cached = cost(kDiamond, "/p/c.cpp", text, R"([{"directory":"/p/b","file":"/p/c.cpp","arguments":["/usr/bin/ccache","c++","-c","/p/c.cpp","-o","c.o"]}])", {{"/p/b/c.o", 90}});
    has("a build through ccache, said", include_cost_markdown(cached, "/p", 1, true), "A time kept from a build it answered is too short.");
}

static void test_folders() {
    const Files files = {
        {"/p/a.cpp", "#include \"api.hpp\"\n"}, {"/p/api.hpp", ""}, {"/p/x/config.hpp", "#include \"more.hpp\"\n"}, {"/p/x/more.hpp", ""}, {"/p/y/config.hpp", ""},
        {"/p/b/pch.hpp", "#include \"../y/config.hpp\"\n#include <vector>\n"},
    };
    const std::string units = "[" + entry("a.cpp", "-I../x", "x.o") + "," + entry("a.cpp", "-I /p/y", "y.o") + "," + entry("a.cpp", "-I../y -Xclang -include -Xclang /p/b/pch.hpp", "z.o") + "]";
    const IncludeCost c = cost(files, "/p/api.hpp", "#include <config.hpp>\n#include <vector>\n", units);
    check("one source in three targets, each with its own folders; one has all of it precompiled", said(c), "2/3/3; /p/x/config.hpp 2 +1 1>3; ?vector 2 +0 1>3");
    check("what is new to each", news(c), "/p/a.cpp:3 /p/a.cpp:2 /p/a.cpp:0 ");
    has("a header of the compiler's own", include_cost_markdown(c, "/p", 1, true), "| `<vector>`     |      2 | not known |");

    const Files circle = {{"/p/a.cpp", "#include \"m.hpp\"\n"}, {"/p/m.hpp", "#include \"n.hpp\"\n"}, {"/p/n.hpp", ""}, {"/p/o.hpp", "#include \"m.hpp\"\n"}};
    check("a circle ends", said(cost(circle, "/p/n.hpp", "#include \"o.hpp\"\n", "[" + entry("a.cpp") + "]")), "1/1/1; /p/o.hpp 1 +0 0>1");
    const IncludeCost less = cost(circle, "/p/a.cpp", "#include <stdio.h>\n", "[" + entry("a.cpp") + "]");
    check("one put in another's place", said(less) + " " + std::to_string(less.less), "1/1/1; ?stdio.h 1 +0 0>1 1");
    check("a file nothing reads", said(cost(circle, "/p/new.hpp", "#include \"n.hpp\"\n", "[" + entry("a.cpp") + "]")), "0/0/1; /p/n.hpp 0 +0 1>1");
}

int main() {
    test_diamond();
    test_existing();
    test_times();
    test_folders();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("includecost: ok\n");
    return failed ? 1 : 0;
}
