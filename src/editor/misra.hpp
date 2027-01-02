#pragma once
// MISRA C checked with cppcheck's misra addon: the command (the project's
// compile_commands.json when it has one, else its folder; vendor folders
// left out; the project's rule texts and suppressions given when it has
// them), and its findings tallied by rule for a page. Over the project, or
// for one of its files, where the findings elsewhere are left out.
//
// cppcheck can't print the rules' own words without a rule texts file
// (MISRA's, which can't be shipped): misra.txt, misra_rules.txt or
// .misra.txt in the project, or BLIT_MISRA_RULES.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct MisraInputs {
    std::string root;            // the project's folder
    std::string db_dir;          // where its compile_commands.json is ("": none, its folder checked)
    std::string rule_texts;      // "" none
    std::string suppressions;    // a suppressions list ("" none)
    std::string addon_json;      // where the addon's JSON is written (with rule texts)
    std::string out;             // the findings, as cppcheck wrote them (tee)
    std::vector<std::string> skip;  // folders left out (vendor code, builds), relative to root
    std::string only;     // the one file checked ("": the project)
    // Only that file is read, as the project's check does not (`why` says so,
    // for the page: it has no command in the database, say). Any other file is
    // checked by reading the project, for the rules that hold files against each other.
    bool alone = false;
    std::string why;
    std::string cache;    // a folder of the project's own, for what cppcheck keeps of each file ("": none)
    int jobs = 4;
    int status = 0;       // (for the page) how cppcheck ended: not 0, it failed
    std::string failure;  // (and why, as it said it)
};

// Folders under the project its own code isn't in: vendors' (STM32Cube's
// Drivers and Middlewares, ESP-IDF's managed_components, a pico-sdk copy,
// CMSIS, third_party) and builds'. `is_dir` says whether one is there.
std::vector<std::string> misra_vendor_dirs(const std::vector<std::string>& entries, bool (*is_dir)(const std::string&, const void*), const void* ctx);
// The addon's JSON: misra.py with the rule texts.
std::string misra_addon_json(const std::string& rule_texts);
// The command to run (sh), its findings each a line a build's problems are
// read from ("file:line:col: warning: message [misra-c2012-R.N]"), and to
// `out` too. It ends as cppcheck ended (0 with findings or none: another
// status is a failure).
//
// With a `cache`, one file's check reads only the files that changed since
// the last (--cppcheck-build-dir) and cppcheck still holds them all against
// each other; the project's check reads them all again and leaves them there.
// cppcheck's own hash of a file covers its text, the headers it found, its
// defines, the suppressions and cppcheck's version, but not its include
// folders, its standard, the rule texts' words, or a header that was not
// there; these are in a key of blit's (`cache`/key): another one, or none (a
// run that did not finish), and the folder starts empty. One run has the
// folder at a time: the next waits for it, in this blit or another.
std::string misra_command(const MisraInputs& in);
// Why it failed, from what it wrote: its own error, else its last line that is no finding ("" none).
std::string misra_failure(std::string_view out);

struct MisraRule {
    std::string rule;     // "10.4" (or the check's id, for cppcheck's own)
    u64 count = 0;
    std::string first;    // where it is first: "src/main.c:12"
    std::string message;  // its first finding's words (the rule's, with rule texts)
    std::vector<std::string> files;
};
struct MisraTally {
    std::vector<MisraRule> rules;  // by rule number
    u64 total = 0, files = 0;
    bool no_texts = false;  // (cppcheck said to give it rule texts)
};
MisraTally misra_tally(std::string_view out, const std::string& root);
std::string misra_markdown(const MisraTally& t, const MisraInputs& in);

}  // namespace blit
