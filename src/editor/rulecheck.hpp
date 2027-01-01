#pragma once
// Code checked against sets of rules: the project's own and shared ones
// (semgrep's or ast-grep's files of patterns), and the CERT C and C++ coding
// standards (certrules.hpp). Everything runs on this machine from files that
// are here: no rule is fetched, nothing is sent.
//
// A checker is a row of rule_tools() (a rule file's engine) or cert_tools()
// (a program that finds what a CERT rule forbids): what it is called, the
// shell lines that run it, how what it wrote is read into findings, and the
// comment that waives one in the source. Nothing else names a tool. The
// readers are pure: they ask for the files a run left by name.
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "acceptedmarks.hpp"
#include "buildscan.hpp"
#include "common.hpp"

namespace blit {

struct RuleTool;

// What a check runs on.
struct RuleRun {
    std::string root;                // the project's folder
    std::string dir;                 // where its files go (blit's cache): each tool's output, by name
    std::string program;             // the tool's, a full path
    std::string program_name;        // the one of RuleTool::programs it is
    std::vector<std::string> skip;   // folders left out (vendor code, builds), relative to root
    std::string rules;               // a rule engine's: the folder of rule files made for it ("": none)
    std::string config;              // a rule engine's own project file, which names more ("": none)
    std::string db_dir;              // where compile_commands.json is ("": none)
    std::vector<std::string> files;  // the C and C++ sources checked one by one
    std::vector<std::string> dirs;   // and where each is compiled, which its paths are from ("": the project's folder)
    std::string only;                // the one file checked ("": the project)
    std::string suppressions;        // cppcheck's list of them ("" none)
    bool cpp = false;                // a header with no more to say (.h) is C++
    int jobs = 4;
};

struct RuleHit {
    std::string rule;     // "no-atoi", "ERR34-C"
    std::string path;     // full
    u32 line = 1, col = 0;
    u8 severity = 2;      // as BuildProblem's; 3 a hint
    std::string message;
    // Who found it: the tool, and its own name for it, which waives it in the source.
    struct By {
        const RuleTool* tool = nullptr;
        std::string check;
        u32 col = 0;          // where it put it, and in what words
        std::string message;
    };
    std::vector<By> by;
    std::vector<BuildNote> notes;
};

struct RuleReport {
    std::vector<RuleHit> hits;
    std::vector<std::string> troubles;  // what a tool said went wrong, a line each
    std::vector<CppcheckUnused> unused;  // suppressions of cppcheck's that matched nothing
    std::map<std::pair<std::string, u32>, std::vector<size_t>> at;  // the findings at a file's line (rule_hit_add's)
};

// The text of a file the run left in its folder ("": not there).
using RuleOutput = std::function<std::string(const std::string& name)>;

struct RuleTool {
    const char* name;                   // "semgrep"
    std::vector<const char*> programs;  // what to look for on the PATH, the first there run
    // Whether a rule file's text is of its kind, and the rules in it (null: it reads no rule files).
    bool (*owns)(std::string_view text, std::vector<std::string>* ids);
    std::string (*script)(const RuleRun& in);  // lines of sh, run in the project's folder
    void (*read)(const RuleRun& in, const RuleOutput& out, RuleReport* r);
    // The words of a comment on the line before a finding that waive it there.
    std::string (*ignore)(const std::vector<std::string>& checks);
    bool ignore_first = false;          // (they must begin the comment)
};

// The engines rule files are written for.
const std::vector<RuleTool>& rule_tools();

// A rule file in either's form: which engine's (null: neither's), its rules.
const RuleTool* rule_file_tool(std::string_view text, std::vector<std::string>* ids);
// The folders of rules an ast-grep project file names, as written, and
// whether it loads libraries of parsers (code, which is run only in a
// trusted folder).
std::vector<std::string> sgconfig_dirs(std::string_view text);
bool sgconfig_loads_code(std::string_view text);

// A finding added, joined to one of another check's at the same line for the
// same rule, and left out where the same one is there (a header's, found
// from each file that includes it).
void rule_hit_add(RuleReport* r, RuleHit hit);

// A run's whole script: nothing in it finds a way to the network; `done` is
// written into the folder at its end, so that a run stopped halfway is known.
std::string rule_script(const RuleRun& in, const std::vector<std::string>& parts);

// Findings by file and line; as problems, one each in the same order
// (name_checks: with what each tool calls it).
void rule_hits_sort(RuleReport* r);
std::vector<BuildProblem> rule_problems(const std::vector<RuleHit>& hits, bool name_checks);

// The next line of a text, taken off it (false: none is left).
bool take_line(std::string_view* text, std::string_view* line);

// ---------------------------------------------------------------- the page

struct RulePage {
    std::string title;
    std::string root;
    std::vector<RuleHit> hits;                   // (the waived ones not among them)
    std::vector<std::string> ran;                // the tools, as they are named
    std::vector<std::string> missing;            // a line each: a tool not here, and what went unchecked
    std::vector<std::string> troubles;
    std::vector<std::string> skip;
    std::map<std::string, std::string> about;    // a rule: what it asks, or the file it is from
    const char* about_heading = "From";
    struct Waived {
        std::string rule, path, reason;
        u64 count = 0;
    };
    std::vector<Waived> waived;
    std::string after;                           // Markdown put at its end
};
std::string rule_page(const RulePage& p);

}  // namespace blit
