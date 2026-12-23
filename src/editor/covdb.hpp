#pragma once
// Simulators' coverage databases that only their vendor's own tool opens,
// each a row of `cov_db_kinds`: how one is known, the tool, and the shell
// commands that have the tool write what is in it as reports blit reads
// (svcov.hpp's for the bins, covlines.hpp's for the lines). Also which of
// a merged database's tests reached a bin, asked of the tool a test at a
// time. Knows no window. (Verilator's coverage.dat and UCIS XML need no
// tool: they are read as they are.)
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct CovDbKind {
    std::string_view name;     // "Questa's UCDB"
    std::string_view ending;   // what its name ends in, or, with `inside`, that of a file in its folder
    bool folder = false;       // the database is a folder of that ending
    bool inside = false;       // the database is the folder a file of that ending is in
    std::string_view program;  // the tool: "vcover"
    // Where the vendor's own setup says the tool is, tried after the PATH:
    // "QUESTA_HOME/bin", an environment variable and the folder under it.
    std::vector<std::string_view> homes;
    // The files the commands write, in the folder they run in ("" not one it has).
    std::string_view bins, lines, tests;
    std::string (*report)(const std::string& db) = nullptr;
    // One test's bins into `out`, and the file in it that has them (null: the
    // tool can't tell a merged database's tests apart).
    std::string (*one_test)(const std::string& db, const std::string& test, const std::string& out) = nullptr;
    std::string_view one_test_file;
};
std::span<const CovDbKind> cov_db_kinds();
// The database a file or folder is, or is part of, and its path; null: none.
const CovDbKind* cov_db_of(const std::string& path, bool folder, std::string* db);

// The script that reads a database into the folder `out` (made anew), with
// `bin` ahead of the PATH. It prints kCovNoTool if the tool is not there.
inline constexpr std::string_view kCovNoTool = "blit: no such tool";
std::string cov_db_script(const CovDbKind& k, const std::string& db, const std::string& out, const std::string& bin);
// The tests a database holds, from what its tool wrote of them.
std::vector<std::string> cov_db_tests(const CovDbKind& k, std::string_view text);
// The script that reads each of those tests alone, into `out`/test.0, test.1...
std::string cov_db_tests_script(const CovDbKind& k, const std::string& db, const std::vector<std::string>& tests, const std::string& out, const std::string& bin);
// That test's file.
std::string cov_db_test_file(const CovDbKind& k, const std::string& out, size_t test);
// What a tool that failed said: its error's line, else its last.
std::string cov_db_error(std::string_view log);

// Whether a file (its name) looks like a report blit reads itself.
bool cov_report_name(std::string_view name);
// The runs that files or databases (paths in one folder) are of, a name for
// each: "alu seed 3" where the paths say a test and a seed, else what the
// paths don't share.
std::vector<std::string> cov_run_names(const std::vector<std::string>& paths);
// What there is to load among `paths` (from the project's folder): first the
// folders that hold several of one kind, to be merged, then each by itself.
struct CovChoice {
    std::string label;
    std::vector<size_t> paths;
};
std::vector<CovChoice> cov_choices(const std::vector<std::string>& paths);

}  // namespace blit
