// Optimisation remarks by a profile: a loop's weighs what its lines do, the
// heaviest first, in the problems and in the table (remarkheat.hpp, remarks.hpp).
#include <cstdio>
#include <string>

#include "loopreport.hpp"
#include "profile.hpp"
#include "remarkheat.hpp"

using namespace blit;

static int failed = 0;
static void is(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL %s\n  got:  %s\n  want: %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}

static const char* const kText =
    "void f(float* a, int n) {\n"
    "    for (int i = 0; i < n; ++i) {\n"  // 2
    "        a[i] = g(a[i]);\n"
    "        a[i] += 1;\n"
    "    }\n"
    "    int k = 0;\n"  // 6
    "    while (k < n) ++k;\n"
    "    cold();\n"
    "}\n";

static BuildProblem at(const std::string& path, u32 line, const std::string& said, u64 heat = 0) {
    BuildProblem p;
    p.path = path, p.line = line, p.message = said, p.heat = heat;
    return p;
}

static std::string brief(const std::vector<BuildProblem>& all) {
    std::string out;
    for (const BuildProblem& p : all) out += (out.empty() ? "" : " | ") + std::to_string(p.line) + " " + p.message;
    return out;
}

int main() {
    std::string loops;
    for (const auto& [from, to] : source_loops(kText)) loops += std::to_string(from) + "-" + std::to_string(to) + " ";
    is("the loops of a text", loops, "2-5 7-7 ");

    Profile p;
    is("no profile", line_heat(nullptr) || line_heat(&p) ? "some" : "none", "none");
    p.weight = 1000;
    p.lines["/p/a.cpp"] = {{2, {10, 900}}, {3, {200, 890}}, {4, {130, 130}}, {7, {4, 4}}, {8, {0, 500}}};
    const auto heat = line_heat(&p);
    const auto read = [](const std::string& path, std::string* text) { return *text = kText, path == "/p/a.cpp"; };
    RemarkHeat of(*heat, read);
    const auto w = [&](const char* path, u32 line) { return std::to_string(of.of(path, line)); };
    is("a loop's first line: all of its lines", w("/p/a.cpp", 2), "340");
    is("another: its own", w("/p/a.cpp", 3), "200");
    is("not what it called", w("/p/a.cpp", 8), "0");
    is("a path with a step up in it", w("/p/build/../a.cpp", 7), "4");
    is("a file the profile has not", w("/p/b.cpp", 2), "0");
    is("shares in words", heat_share(340, 1000) + " " + heat_share(4, 1000) + " " + heat_share(1, 100000) + " [" + heat_share(0, 1000) + "]", "34% 0.4% <0.1% []");

    std::vector<BuildProblem> all{at("/p/b.cpp", 1, "other"), at("/p/a.cpp", 8, "call"), at("/p/a.cpp", 7, "while"), at("/p/a.cpp", 2, "loop"), at("/p/a.cpp", 3, "inline")};
    remarks_by_heat(&all, heat.get(), read);
    is("the hottest first, the rest as they were", brief(all),
       "2 loop \xC2\xB7 34% of the profile | 3 inline \xC2\xB7 20% of the profile | 7 while \xC2\xB7 0.4% of the profile | 1 other | 8 call");
    std::vector<BuildProblem> counted{at("/p/b.cpp", 1, "a", 5), at("/p/b.cpp", 2, "b", 70), at("/p/b.cpp", 3, "c")};
    remarks_by_heat(&counted, heat.get(), read);
    is("another program's profile: by the compiler's own counts", brief(counted), "2 b | 1 a | 3 c");
    remarks_by_heat(&counted, nullptr, read);
    is("no profile: those too", brief(counted), "2 b | 1 a | 3 c");

    const auto remark = [](const char* pass, u32 line, u64 hot) {
        Remark r;
        r.kind = "Missed", r.pass = pass, r.file = "/p/a.cpp", r.line = line, r.message = "m", r.hotness = hot;
        return std::pair<std::string, Remark>("host", r);
    };
    std::vector<std::pair<std::string, Remark>> rows{remark("inline", 3, 0), remark("vect", 9, 0), remark("vect", 2, 0)};
    is("the table with no weights: by pass, then place", remarks_table(rows),
       "Kind\tPass\tName\tFunction\tPlace\tTarget\tMessage\n"
       "Missed\tvect\t\t\t/p/a.cpp:2\thost\tm\nMissed\tvect\t\t\t/p/a.cpp:9\thost\tm\nMissed\tinline\t\t\t/p/a.cpp:3\thost\tm\n");
    is("with a profile's: the hottest first, its share before", remarks_table(rows, {200, 0, 340}, [](u64 h) { return heat_share(h, 1000); }),
       "Profile\tKind\tPass\tName\tFunction\tPlace\tTarget\tMessage\n"
       "34%\tMissed\tvect\t\t\t/p/a.cpp:2\thost\tm\n20%\tMissed\tinline\t\t\t/p/a.cpp:3\thost\tm\n\tMissed\tvect\t\t\t/p/a.cpp:9\thost\tm\n");
    rows[1].second.hotness = 12;
    is("with the compiler's own counts", remarks_table(rows),
       "Hotness\tKind\tPass\tName\tFunction\tPlace\tTarget\tMessage\n"
       "12\tMissed\tvect\t\t\t/p/a.cpp:9\thost\tm\n0\tMissed\tvect\t\t\t/p/a.cpp:2\thost\tm\n0\tMissed\tinline\t\t\t/p/a.cpp:3\thost\tm\n");
    if (!failed) std::printf("remarkheat: ok\n");
    return failed != 0;
}
