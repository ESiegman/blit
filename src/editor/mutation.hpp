#pragma once
// Mutation testing: the code changed on purpose, one small change at a
// time, the tests run on each, and the changes no test noticed (the
// survivors) shown where they are. mutmut's results (Python: its
// mutants/*.meta files, an exit code and a source span for each mutant,
// and `mutmut show`'s diff for each survivor) and mutation-testing-elements
// reports (mull's for C and C++, Stryker's, as their JSON schema has it).
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct Mutant {
    std::string id, file;  // file: as the report has it (relative to the project, mostly)
    u32 line = 0, col = 0, end_line = 0, end_col = 0;  // 1-based (0: unknown)
    std::string status;  // "Killed", "Survived", "NoCoverage", "Timeout", "CompileError", "RuntimeError", "Ignored", "Pending"
    std::string mutator, replacement;  // "EqualityOperator", "x <= lo"
    std::vector<std::string> tests;    // the tests that ran its code
};
struct MutationReport {
    std::string tool;  // "mutmut", "mull", "Stryker", ...
    std::vector<Mutant> mutants;
};

// A mutation-testing-elements JSON report (schemaVersion, files: {path: {mutants}}).
bool mutation_elements(std::string_view json, MutationReport* r, std::string* why);
// What blit's mutmut script prints: "== meta PATH" and a .meta file's JSON
// (PATH: the source it is of), "== stats" and mutmut-stats.json, "== show"
// and `mutmut show KEY`'s output, for each survivor.
MutationReport mutmut_collect(std::string_view text);
// What a mutant no test caught says of its line in Problems.
std::string mutant_message(const Mutant& m);
std::string mutmut_status(int exit_code);
// Killed (and timed out) of those that ran: what share of the changes the tests caught.
double mutation_score(const MutationReport& r, size_t* survived = nullptr);
std::string mutation_markdown(const MutationReport& r, const std::string& name);

}  // namespace blit
