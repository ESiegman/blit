// MISRA C through cppcheck (misra.hpp): vendor folders found, the command
// made, and cppcheck's findings tallied by rule.
#include <cstdio>
#include <set>
#include <string>

#include "misra.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string join(const std::vector<std::string>& v) {
    std::string o;
    for (const std::string& s : v) o += (o.empty() ? "" : " ") + s;
    return o;
}

int main() {
    // An STM32CubeMX project's folders (Drivers is ST's HAL; "notes" a file, not a folder).
    static const std::set<std::string> dirs = {"Core", "Drivers", "Middlewares", "build", "cmake-build-debug", "src", ".git"};
    const std::vector<std::string> entries = {"Core", "Drivers", "Middlewares", "build", "cmake-build-debug", "src", ".git", "notes", "vendor"};
    check("vendor folders", join(misra_vendor_dirs(entries, [](const std::string& n, const void*) { return dirs.contains(n); }, nullptr)),
          ".git Drivers Middlewares build cmake-build-debug");

    MisraInputs in;
    in.root = "/p/fw";
    in.db_dir = "/p/fw/build";
    in.skip = {"Drivers", "build"};
    in.out = "/c/misra/findings.txt";
    in.jobs = 8;
    // (What cppcheck says besides its findings goes to a file of its own; its findings are warnings.)
    const std::string sorted =
        "BLIT_INFO=/c/misra/findings.txt.info awk 'index($0, \": information: \") { print > (ENVIRON[\"BLIT_INFO\"]); next } "
        "{ if (match($0, /:[0-9]+: (error|style|performance|portability|debug): /)) { i = index(substr($0, RSTART), \": \"); $0 = substr($0, 1, RSTART + i) \"warning: \" substr($0, RSTART + RLENGTH) } print; fflush() }'";
    check("the command, rule numbers only",
          misra_command(in),
          "command -v cppcheck >/dev/null 2>&1 || { echo 'cppcheck is not installed' >&2; exit 127; }; { cppcheck --addon=misra --enable=information --inline-suppr --quiet -j 8 --template='{file}:{line}:{column}: {severity}: {message} [{id}]' -i /p/fw/Drivers "
          "--suppress='*:/p/fw/Drivers/*' -i /p/fw/build --suppress='*:/p/fw/build/*' --suppress=missingIncludeSystem --project=/p/fw/build/compile_commands.json "
          "2>&1; echo $? > /c/misra/findings.txt.status; } | " + sorted + " | tee /c/misra/findings.txt; exit $(cat /c/misra/findings.txt.status)");
    in.rule_texts = "/p/fw/misra.txt";
    in.addon_json = "/c/misra/misra.json";
    in.suppressions = "/p/fw/cppcheck-suppressions.txt";
    in.db_dir.clear();
    in.skip.clear();
    check("the command, with rule texts and suppressions, no database",
          misra_command(in),
          "command -v cppcheck >/dev/null 2>&1 || { echo 'cppcheck is not installed' >&2; exit 127; }; { cppcheck --addon=/c/misra/misra.json --enable=information --inline-suppr --quiet -j 8 --template='{file}:{line}:{column}: {severity}: {message} [{id}]' "
          "--suppressions-list=/p/fw/cppcheck-suppressions.txt --suppress=missingIncludeSystem /p/fw 2>&1; echo $? > /c/misra/findings.txt.status; } | " + sorted + " | tee /c/misra/findings.txt; exit $(cat /c/misra/findings.txt.status)");
    check("the addon's JSON", misra_addon_json("/p/fw/misra \"rules\".txt"), "{\"script\": \"misra.py\", \"args\": [\"--rule-texts=/p/fw/misra \\\"rules\\\".txt\"]}\n");
    check("the addon's JSON, no texts", misra_addon_json(""), "{\"script\": \"misra.py\"}\n");

    const std::string out =
        "/p/fw/Core/Src/main.c:40:5: warning: misra violation (use --rule-texts=<file> to get proper output) [misra-c2012-10.4]\n"
        "/p/fw/Core/Src/main.c:12:1: warning: misra violation (use --rule-texts=<file> to get proper output) [misra-c2012-8.4]\n"
        "/p/fw/Core/Src/uart.c:7:3: warning: misra violation (use --rule-texts=<file> to get proper output) [misra-c2012-10.4]\n"
        "/p/fw/Core/Src/uart.c:9:3: warning: misra violation (use --rule-texts=<file> to get proper output) [misra-c2012-10.10]\n"
        "/p/fw/Core/Src/uart.c:20:9: warning: Variable 'x' is assigned a value that is never used. [unreadVariable]\n"
        "/usr/include/stdio.h:0:0: warning: Include file not found [missingIncludeSystem]\n"
        "Checking /p/fw/Core/Src/main.c ...\n";
    const MisraTally t = misra_tally(out, "/p/fw");
    std::string rules;
    for (const MisraRule& r : t.rules) rules += r.rule + " x" + std::to_string(r.count) + " at " + r.first + " in " + std::to_string(r.files.size()) + "; ";
    check("tallied by rule, in their order", rules, "8.4 x1 at Core/Src/main.c:12 in 1; 10.4 x2 at Core/Src/main.c:40 in 2; 10.10 x1 at Core/Src/uart.c:9 in 1; unreadVariable x1 at Core/Src/uart.c:20 in 1; ");
    check("totals", std::to_string(t.total) + " in " + std::to_string(t.files) + (t.no_texts ? ", no texts" : ""), "5 in 2, no texts");
    MisraInputs shown;
    shown.root = "/p/fw";
    shown.db_dir = "/p/fw/build";
    shown.skip = {"Drivers"};
    const std::string md = misra_markdown(t, shown);
    check("the page's first line", md.substr(0, md.find("\n\n", 12)), "# MISRA C\n\n5 findings of 4 rules in 2 files, from /p/fw/build/compile_commands.json. Left out: Drivers.");
    check("the page's row", md.find("| 10.4 | 2 | Core/Src/main.c:40 | 2 | misra violation (use --rule-texts=<file> to get proper output) |") != std::string::npos ? "row" : md, "row");
    check("the page asks for the rule texts", md.find("misra.txt in the project") != std::string::npos ? "asks" : md, "asks");
    check("nothing found", misra_markdown(misra_tally("", "/p"), shown).substr(11, 38), "cppcheck's misra addon found nothing, ");

    // cppcheck itself failing is no clean result.
    check("why it failed: its own error", misra_failure("cppcheck: error: Failed to load project. An error occurred.\nmore\n"), "Failed to load project. An error occurred.");
    check("why it failed: its last words", misra_failure("/p/a.c:1:1: warning: x [misra-c2012-8.4]\nTraceback (most recent call last):\nKeyError: 'x'\n\n"), "KeyError: 'x'");
    check("why it failed: it did not say", misra_failure("/p/a.c:1:1: warning: x [misra-c2012-8.4]\n"), "");
    shown.status = 1, shown.failure = "Failed to load project";
    const std::string bad = misra_markdown(misra_tally("", "/p"), shown);
    const std::string page = "**cppcheck failed** (exit status 1): Failed to load project\n\nThe code was not checked, or not all of it.\n\nNo findings before it stopped";
    check("the page of a failure", bad.substr(11, page.size()), page);

    if (failed) {
        std::printf("%d failed\n", failed);
        return 1;
    }
    std::printf("misra: all passed\n");
    return 0;
}
