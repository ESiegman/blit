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
        "/:[0-9]+:[0-9]+: (style|warning|performance|portability): / && !/\\[misra-[^]]*\\]$/ { next } "
        "{ if (match($0, /:[0-9]+: (error|style|performance|portability|debug): /)) { i = index(substr($0, RSTART), \": \"); $0 = substr($0, 1, RSTART + i) \"warning: \" substr($0, RSTART + RLENGTH) } print; fflush() }'";
    check("the command, rule numbers only",
          misra_command(in),
          "command -v cppcheck >/dev/null 2>&1 || { echo 'cppcheck is not installed' >&2; exit 127; }; { cppcheck --addon=misra --enable=style,information --inline-suppr --quiet -j 8 --template='{file}:{line}:{column}: {severity}: {message} [{id}]' -i /p/fw/Drivers "
          "--suppress='*:/p/fw/Drivers/*' -i /p/fw/build --suppress='*:/p/fw/build/*' --suppress=missingIncludeSystem --project=/p/fw/build/compile_commands.json "
          "2>&1; echo $? > /c/misra/findings.txt.status; } | " + sorted + " | tee /c/misra/findings.txt; exit $(cat /c/misra/findings.txt.status)");
    in.rule_texts = "/p/fw/misra.txt";
    in.addon_json = "/c/misra/misra.json";
    in.suppressions = "/p/fw/cppcheck-suppressions.txt";
    in.db_dir.clear();
    in.skip.clear();
    check("the command, with rule texts and suppressions, no database",
          misra_command(in),
          "command -v cppcheck >/dev/null 2>&1 || { echo 'cppcheck is not installed' >&2; exit 127; }; { cppcheck --addon=/c/misra/misra.json --enable=style,information --inline-suppr --quiet -j 8 --template='{file}:{line}:{column}: {severity}: {message} [{id}]' "
          "--suppressions-list=/p/fw/cppcheck-suppressions.txt --suppress=missingIncludeSystem /p/fw 2>&1; echo $? > /c/misra/findings.txt.status; } | " + sorted + " | tee /c/misra/findings.txt; exit $(cat /c/misra/findings.txt.status)");
    // One file: the project read, what cppcheck kept of it used again, and the findings elsewhere left out.
    MisraInputs one;
    one.root = "/p/fw";
    one.db_dir = "/p/fw/build";
    one.skip = {"Drivers", "build"};
    one.out = "/c/misra/findings.txt";
    one.cache = "/c/misra/1f";
    const auto has = [](const char* what, const std::string& text, const char* part, bool there = true) { check(what, (text.find(part) != std::string::npos) == there ? part : text, part); };
    const std::string whole = misra_command(one);
    one.only = "/p/fw/Core/Src/main.c";
    const std::string file = misra_command(one);
    // (From cppcheck's own start to its end.)
    const auto asked = [](const std::string& c) {
        const size_t at = c.find("{ cppcheck --addon");
        return c.substr(at, c.find(" 2>&1;", at) - at);
    };
    check("one file is asked for as the project is", asked(file), asked(whole));
    has("with the folder of what was read", file, " --cppcheck-build-dir=/c/misra/1f/build ");
    has("which is made first", file, "mkdir -p /c/misra/1f/build || exit 1; { cppcheck");
    has("kept while its key is the same", file, "cmp -s /c/misra/1f/key.new /c/misra/1f/key || rm -rf /c/misra/1f/build; rm -f /c/misra/1f/key;");
    has("the project's starts with none", whole, "cmp -s", false);
    has("emptied", whole, "rm -rf /c/misra/1f/build; rm -f /c/misra/1f/key;");
    has("the key of a run that ended well", file, "[ \"$(cat /c/misra/findings.txt.status)\" = 0 ] && mv -f /c/misra/1f/key.new /c/misra/1f/key; exit ");
    has("only its findings", file, " BLIT_ONLY=/p/fw/Core/Src/main.c awk ");
    has("every rule's", file, "8\\.7", false);
    has("the project's findings, all", whole, "BLIT_ONLY", false);
    one.only = "/p/fw/Drivers/hal.h", one.cache.clear();
    has("a vendor's header: looked for in the project's files", misra_command(one), " -i /p/fw/Drivers -i /p/fw/build --suppress='*:/p/fw/build/*' --suppress=missingIncludeSystem --project=/p/fw/build/compile_commands.json 2>&1;");
    // One that the project's check does not read: by itself, nothing of it kept.
    one.only = "/p/fw/Drivers/hal.c", one.alone = true, one.cache = "/c/misra/1f";
    has("alone, by the database", misra_command(one), " --suppress=missingIncludeSystem --project=/p/fw/build/compile_commands.json --file-filter=/p/fw/Drivers/hal.c 2>&1;");
    has("no folder of what was read", misra_command(one), "/c/misra/1f", false);
    has("none of a rule that takes the whole project", misra_command(one), "(2\\.3|2\\.4|2\\.5|8\\.7)");
    one.only = "/p/fw/tool.c", one.db_dir.clear();
    has("alone, with no command", misra_command(one), " --suppress=missingIncludeSystem /p/fw/tool.c 2>&1;");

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

    MisraInputs one_shown = shown;
    one_shown.only = "/p/fw/Core/Src/uart.c", one_shown.cache = "/c/misra/1f";
    const MisraTally one_found = misra_tally("/p/fw/Core/Src/uart.c:7:3: warning: m [misra-c2012-10.4]\n", "/p/fw");
    const std::string one_md = misra_markdown(one_found, one_shown);
    check("one file's page", one_md.substr(0, one_md.find("\n\n", 20)), "# MISRA C: uart.c\n\n1 finding of 1 rule in Core/Src/uart.c, the whole project read, from /p/fw/build/compile_commands.json. Left out: Drivers.");
    has("which says what a later one costs", one_md, "Every rule is judged, those that hold the project's files against each other too. cppcheck keeps what it has read");
    one_shown.alone = true, one_shown.why = "it has no command in X";
    const std::string alone_md = misra_markdown(one_found, one_shown);
    check("one read alone", alone_md.substr(0, alone_md.find("\n\n", 20)), "# MISRA C: uart.c\n\n1 finding of 1 rule in Core/Src/uart.c, read alone: it has no command in X.");
    has("which says what was not judged", alone_md, "could not be judged for it: types, tags and macros nothing uses (2.3, 2.4, 2.5)");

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
