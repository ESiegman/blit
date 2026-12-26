// Mutation testing (mutation.hpp): tests/mutation has mutmut 3.10's real
// results on a small project (ops.py.meta, mutmut-stats.json and `mutmut
// show` of its two survivors, in mutmut-show.txt) and StrykerJS 9's real
// mutation-testing-elements report on the same code in JavaScript (the
// schema mull writes for C and C++).
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "mutation.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string slurp(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

static std::string list(const MutationReport& r) {
    std::string s;
    for (const Mutant& m : r.mutants) s += m.file + ":" + std::to_string(m.line) + ":" + std::to_string(m.col) + " " + m.status + (m.replacement.empty() ? "" : " [" + m.replacement + "]") + "\n";
    return s;
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/mutation";
    const MutationReport mm = mutmut_collect("== meta src/calc/ops.py\n" + slurp(dir + "/ops.py.meta") + "\n" + slurp(dir + "/mutmut-show.txt"));
    check("mutmut's mutants, where they are, the survivors' changes", list(mm),
          "src/calc/ops.py:2:8 Survived [if x <= lo:]\nsrc/calc/ops.py:4:8 Survived [if x >= hi:]\nsrc/calc/ops.py:9:15 Killed\nsrc/calc/ops.py:10:11 Killed\n");
    check("the tests that ran it", mm.mutants.empty() || mm.mutants[0].tests.empty() ? "" : mm.mutants[0].tests[0], "tests/test_ops.py::test_clamp");
    size_t alive = 0;
    const double score = mutation_score(mm, &alive);
    check("the score", std::to_string(static_cast<int>(score)) + " " + std::to_string(alive), "50 2");
    const std::string md = mutation_markdown(mm, "calc");
    check("the page", md.find("| [src/calc/ops.py:2](src/calc/ops.py#L2) | `if x <= lo:` | \xE2\x80\x94 | tests/test\\_ops.py::test\\_clamp |") != std::string::npos &&
                              md.find("| src/calc/ops.py | 2 | 2 | 0 | 0 | 0 | 50% |") != std::string::npos && md.find("4 changes made; the tests caught 50.0%") != std::string::npos
                          ? "yes"
                          : md,
          "yes");
    const auto told = [](const char* status, const char* change, const char* kind) {
        Mutant m;
        m.status = status, m.replacement = change, m.mutator = kind;
        return mutant_message(m);
    };
    check("the problem of one that lived", told("Survived", "a <= b", "Equality") + "; " + told("Survived", "a <= b", "") + "; " + told("Survived", "", "Equality"),
          "no test noticed this change: a <= b (Equality); no test noticed this change: a <= b; no test noticed this change: Equality");
    check("of one no test runs", told("NoCoverage", "a <= b", ""), "no test runs this: changed to a <= b");
    check("of one whose change is not known", told("Survived", "", "") + "; " + told("NoCoverage", "", ""), "no test noticed a change made here; no test runs this");
    check("exit codes", mutmut_status(1) + mutmut_status(0) + mutmut_status(33) + mutmut_status(36), "KilledSurvivedNoCoverageTimeout");

    MutationReport st;
    std::string why;
    check("Stryker's report read", mutation_elements(slurp(dir + "/stryker.json"), &st, &why) ? std::to_string(st.mutants.size()) : why, "12");
    std::string survivors;
    for (const Mutant& m : st.mutants)
        if (m.status == "Survived") survivors += std::to_string(m.line) + ":" + std::to_string(m.col) + " " + m.mutator + " [" + m.replacement + "]; ";
    check("its survivors", survivors, "2:7 EqualityOperator [x <= lo]; 3:7 ConditionalExpression [false]; 3:7 EqualityOperator [x >= hi]; ");
    check("its score", std::to_string(static_cast<int>(mutation_score(st))), "75");
    check("not a report", mutation_elements("{\"a\": 1}", &st, &why) ? "read" : why, "not a mutation-testing-elements report (no \"files\")");
    check("no mutants", mutation_markdown({}, "x").find("No mutants") != std::string::npos ? "yes" : "no", "yes");

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("mutation: all passed\n");
    return failed ? 1 : 0;
}
