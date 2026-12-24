// The rule checks (rulecheck.hpp, certrules.hpp) and their waivers
// (rulewaive.hpp): what each tool wrote, recorded from the real ones
// (semgrep 1.190, ast-grep 0.51, clang-tidy 23.1, cppcheck 2.13) on the
// sources in tests/rulecheck, read into findings; the scripts that run
// them; the page; and a finding waived.
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>
#include <string>

#include "certrules.hpp"
#include "rulecheck.hpp"
#include "rulewaive.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void has(const char* what, const std::string& text, const std::string& part, bool want = true) {
    if ((text.find(part) != std::string::npos) == want) return;
    std::printf("FAIL: %s\n    %s %s\n    in       %s\n", what, want ? "expected" : "not expected", part.c_str(), text.c_str());
    ++failed;
}

static std::string slurp(const std::string& path) {
    std::ifstream in(path);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

static std::string joined(const std::vector<std::string>& v) {
    std::string o;
    for (const std::string& s : v) o += (o.empty() ? "" : ", ") + s;
    return o;
}

static std::string hits(const RuleReport& r) {
    std::string o;
    for (const RuleHit& h : r.hits) {
        o += h.path + ":" + std::to_string(h.line) + ":" + std::to_string(h.col) + " " + std::to_string(h.severity) + " " + h.rule + " <";
        for (const RuleHit::By& b : h.by) o += (&b == h.by.data() ? "" : "; ") + std::string(b.tool->name) + " " + b.check;
        o += "> +" + std::to_string(h.notes.size()) + "\n";
    }
    return o;
}

static RuleHit hit(const char* rule, const char* path, u32 line, const RuleTool& t, const char* its_check) {
    RuleHit h;
    h.rule = rule, h.path = path, h.line = line, h.col = 5, h.message = "m";
    h.by.push_back({&t, its_check, 0, {}});
    return h;
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/rulecheck";
    const RuleTool &semgrep = rule_tools()[0], &ast_grep = rule_tools()[1], &tidy = cert_tools()[0], &cppcheck = cert_tools()[1];
    std::string changed;  // (a name read from another file)
    const RuleOutput out = [&](const std::string& name) { return slurp(dir + "/" + (name == "ast-grep.err" ? changed : name)); };
    RuleRun in;
    in.root = "/p";
    in.dir = "/c/run";

    // ---- whose a rule file is, and its rules
    std::vector<std::string> ids;
    auto owner = [&](const char* text) {
        const RuleTool* t = rule_file_tool(text, &ids);
        return std::string(t ? t->name : "none") + ": " + joined(ids);
    };
    check("semgrep's", owner("rules:\n  - id: no-atoi  # why\n    metadata:\n      id: not-this\n    patterns:\n      - pattern: x\n  - languages: [c]\n    id: \"two\"\n"), "semgrep: no-atoi, two");
    check("with its dashes at the first column", owner("# c\nrules:\n- id: a\n  patterns:\n  - pattern: |\n      id: x\n  message: m\n- id: b\n"), "semgrep: a, b");
    check("in flow style", owner("rules:\n  - {paths: {x: 1}, id: flow, languages: [c]}\n"), "semgrep: flow");
    check("ast-grep's, two in a file", owner("id: one\nlanguage: c\nrule:\n  pattern: a\n---\nid: 'two'\nrule: {pattern: b}\n"), "ast-grep: one, two");
    check("another YAML file", owner("name: CI\non: push\njobs:\n  a:\n    rules: x\n"), "none: ");
    check("an ast-grep project's folders", joined(sgconfig_dirs("ruleDirs:\n  - rules\n  - \"more rules\"\ntestConfigs:\n  - testDir: t\n")), "rules, more rules");
    check("in one line", joined(sgconfig_dirs("ruleDirs: [a, 'b']\n")), "a, b");
    check("one that loads libraries", sgconfig_loads_code("ruleDirs: [a]\ncustomLanguages:\n  mojo:\n    libraryPath: m.so\n") && !sgconfig_loads_code("ruleDirs: [a]\n# customLanguages:\n") ? "yes" : "no", "yes");

    // ---- semgrep and ast-grep
    in.program = "/usr/bin/semgrep", in.program_name = "semgrep", in.rules = "/c/run/semgrep/rules", in.skip = {"third_party", "build"};
    std::string s = rule_script(in, {semgrep.script(in)});
    has("semgrep's line", s,
        "\n/usr/bin/semgrep scan --metrics=off --disable-version-check --no-rewrite-rule-ids --json --jobs 4 --config /c/run/semgrep/rules --exclude /third_party --exclude /build . > /c/run/semgrep.json\n");
    has("no way to the network", s, "https_proxy=http://127.0.0.1:9");
    has("in the project's folder", s, "\ncd /p || exit 1\n");
    has("its end marked last", s.substr(s.size() - 18), ": > /c/run/done\n");
    in.program_name = "opengrep";
    has("Opengrep, which has no metrics to turn off", semgrep.script(in), "--metrics", false);
    in.program_name = "semgrep";
    RuleReport r;
    semgrep.read(in, out, &r);
    check("semgrep's findings", hits(r), "/p/src/parse.c:6:12 1 no-atoi <semgrep no-atoi> +0\n/p/src/parse.c:11:15 3 fopen-through-storage <semgrep fopen-through-storage> +0\n");
    check("a message of two lines as one", r.hits.at(1).message, "Files are opened through storage_open(), which knows which partition they are on.");
    check("a rule it could not read", joined(r.troubles), "Rule parse error in rule broken: Invalid pattern for C: Token_views_cpp.UnclosedSymbol(\"PB look_close_paren (started at 1)\")");
    RuleReport none;
    semgrep.read(in, [](const std::string&) { return std::string(); }, &none);
    check("no report", joined(none.troubles), "semgrep ended with no report: its tab says why");

    in.program = "ast-grep", in.program_name = "ast-grep", in.rules = "/c/run/ast-grep", in.config = "/p/sgconfig.yml";
    s = ast_grep.script(in);
    has("ast-grep, the rules gathered", s, "ast-grep scan --config /c/run/ast-grep/sgconfig.yml --json=stream --globs '!third_party/**' --globs '!build/**' . >> /c/run/ast-grep.json 2>> /c/run/ast-grep.err\n");
    has("and its project file's", s, "ast-grep scan --config /p/sgconfig.yml ");
    r = {};
    ast_grep.read(in, out, &r);
    check("ast-grep's findings", hits(r), "/p/src/parse.c:13:18 2 no-malloc <ast-grep no-malloc> +1\n");
    check("no trouble", joined(r.troubles), "");
    changed = "ast-grep-bad.err";
    r = {};
    ast_grep.read(in, out, &r);
    check("a rule file it can't read", joined(r.troubles),
          "Cannot parse rule /c/ast-grep/rules/3-x.yml: error: line 1 column 1: expected mapping start (ast-grep checks nothing until it can read every rule)");

    // ---- CERT
    in = {};
    in.root = "/p", in.dir = "/c/run", in.db_dir = "/p/build", in.skip = {"third_party"}, in.cpp = true;
    in.files = {"/p/src/parse.c", "/p/src/ring.cpp"}, in.dirs = {"/p/build", "/p/build"};
    in.program = "clang-tidy", in.program_name = "clang-tidy";
    s = tidy.script(in);
    has("clang-tidy, the file's command", s, " -p /p/build \"$f\" > /c/run/tidy.$1.out 2> /c/run/tidy.$1.err\n");
    has("the files", s, "\n/p/src/parse.c\n/p/src/ring.cpp\n");
    has("each by itself, four at once", s, "| xargs -n 1 -P 4 sh /c/run/tidy.sh\n");
    r = {};
    tidy.read(in, out, &r);
    const RuleReport by_tidy = r;
    in.program = "cppcheck", in.program_name = "cppcheck";
    has("cppcheck over the same database", cppcheck.script(in), " -i /p/third_party --project=/p/build/compile_commands.json 2> /c/run/cppcheck.txt\n");
    cppcheck.read(in, out, &r);
    rule_hits_sort(&r);
    check("CERT's findings, one where two tools agree", hits(r),
          "/p/include/ring.hpp:6:28 2 OOP53-CPP <clang-tidy clang-diagnostic-reorder-ctor> +0\n"
          "/p/include/ring.hpp:11:17 1 CTR51-CPP <cppcheck invalidContainer> +3\n"
          "/p/src/parse.c:6:12 2 ERR34-C <clang-tidy cert-err34-c> +0\n"
          "/p/src/parse.c:15:9 2 STR31-C <clang-tidy clang-analyzer-security.insecureAPI.strcpy> +0\n"
          "/p/src/parse.c:19:5 1 ARR30-C <clang-tidy clang-analyzer-security.ArrayBound; clang-tidy clang-diagnostic-array-bounds; cppcheck arrayIndexOutOfBounds> +4\n"
          "/p/src/ring.cpp:7:14 2 ERR61-CPP <clang-tidy cert-err09-cpp,cert-err61-cpp; cppcheck catchExceptionByValue> +0\n"
          "/p/src/ring.cpp:10:1 2 MSC52-CPP <clang-tidy clang-diagnostic-return-type> +0\n");
    const size_t n = r.hits.size();
    cppcheck.read(in, out, &r);
    tidy.read(in, out, &r);
    check("the same again (a header's, from another file) adds nothing", std::to_string(r.hits.size()), std::to_string(n));
    in.skip = {"src"};
    RuleReport left;
    tidy.read(in, out, &left);
    check("a folder left out", hits(left), "/p/include/ring.hpp:6:28 2 OOP53-CPP <clang-tidy clang-diagnostic-reorder-ctor> +0\n");
    in.skip = {"third_party"};
    const RuleOutput broken = [](const std::string& name) {
        return name == "tidy.1.out" ? std::string("../src/parse.c:2:10: error: 'gone.h' file not found [clang-diagnostic-error]\n") : std::string();
    };
    RuleReport b;
    tidy.read(in, broken, &b);
    check("a file that does not compile", joined(b.troubles), "clang could not compile 1 file, so clang-tidy checked only part of it. The first: parse.c:2: 'gone.h' file not found");
    in.only = "/p/src/parse.c";
    has("one file", cppcheck.script(in), " --file-filter=/p/src/parse.c ");
    in.only.clear();

    // Which rule a check is of.
    check("in C, C's", cert_rule_of(tidy, "cert-msc30-c,cert-msc50-cpp", "", false), "MSC30-C");
    check("in C++, C++'s", cert_rule_of(tidy, "cert-msc30-c,cert-msc50-cpp", "", true), "MSC50-CPP");
    check("C's in C++ too, which takes it over", cert_rule_of(tidy, "cert-err34-c", "", true), "ERR34-C");
    check("a rule before an earlier edition's", cert_rule_of(tidy, "cert-err09-cpp,cert-err61-cpp", "", true), "ERR61-CPP");
    check("none of C's", cert_rule_of(tidy, "bugprone-use-after-move", "", false), "");
    check("by what it says: a leak", cert_rule_of(tidy, "clang-analyzer-unix.Malloc", "Potential leak of memory pointed to by 'p'", false), "MEM31-C");
    check("by what it says: a use after free", cert_rule_of(tidy, "clang-analyzer-unix.Malloc", "Use of memory after it is released", false), "MEM30-C");
    check("a file read once closed", cert_rule_of(tidy, "clang-analyzer-unix.Stream", "Use of a stream that might be already closed", false), "FIO46-C");
    check("one left open", cert_rule_of(tidy, "clang-analyzer-unix.Stream", "Opened stream never closed. Potential resource leak", true), "FIO51-CPP");
    check("cppcheck's by the start of its name", cert_rule_of(cppcheck, "invalidPrintfArgType_sint", "", true), "FIO47-C");
    check("not CERT's", cert_rule_of(cppcheck, "constParameterPointer", "", false), "");
    std::set<std::string> known;
    for (const CertRule& c : cert_rules())
        if (!known.insert(c.id).second) check("a rule twice", c.id, "once");
    const std::string listed = slurp(dir + "/tidy.checks");
    for (const RuleTool* t : {&tidy, &cppcheck})
        for (const std::string& id : cert_looked_for(*t, t == &tidy ? listed : "", true, true))
            if (!cert_rule(id)) check("a check's rule in the list", id, "there");
    const std::vector<std::string> in_c = cert_looked_for(tidy, listed, true, false);
    check("no C++ rule looked for in C", std::to_string(std::ranges::count_if(in_c, [](const std::string& i) { return i.ends_with("-CPP"); })), "0");
    has("an older clang-tidy, without a check", joined(cert_looked_for(tidy, "Enabled checks:\n    cert-err34-c\n", true, false)), "FLP30-C", false);

    // ---- the page
    RulePage p;
    p.title = "CERT C and C++", p.root = "/p", p.hits = by_tidy.hits, p.ran = {"clang-tidy"}, p.missing = {"cppcheck is not installed, so what it alone finds was not looked for."};
    p.skip = {"third_party"}, p.about_heading = "What it asks";
    for (const CertRule& c : cert_rules()) p.about[c.id] = c.asks;
    p.waived.push_back({"ERR33-C", "src/log.c", "nowhere to say it", 3});
    p.after = cert_coverage(cert_looked_for(tidy, listed, true, true), by_tidy.hits, true, true);
    s = rule_page(p);
    has("the page: how many", s, "6 findings of 6 rules in 3 files, by clang-tidy. 3 more are waived. Left out: third_party.");
    has("a rule's row", s, "| ERR34-C | Errors detected when a string becomes a number | 1 | src/parse.c:6 | 1 | 'atoi' used to convert");
    has("what is missing", s, "- cppcheck is not installed");
    has("what is waived, and why", s, "| ERR33-C | src/log.c | 3 | nowhere to say it |");
    has("looked for, not found", s.substr(s.find("## Looked for")), "| FLP30-C | No floating-point loop counter |");
    has("not looked for", s.substr(s.find("## Not looked for")), "| CON43-C |");
    check("a problem says which check", rule_problems(by_tidy.hits, true).at(0).message, "ERR34-C: 'atoi' used to convert a string to an integer value, but function will not report conversion errors; consider using 'strtol' instead (clang-tidy cert-err34-c)");

    // ---- waivers
    const RuleWaivers w = rule_waivers("# c\n\nERR33-C src/log.c: nowhere: to say it\nno-malloc tools/**: on the desk\nno-atoi src/a.c:\nnonsense\nno-atoi: x\n");
    check("a waiver's reason", w.list.at(0).reason, "nowhere: to say it");
    check("its rule and file", w.find("ERR33-C", "src/log.c") ? "yes" : "no", "yes");
    check("not another rule", w.find("ERR34-C", "src/log.c") ? "yes" : "no", "no");
    check("any folder", w.find("no-malloc", "tools/a/b.c") ? "yes" : "no", "yes");
    check("one with no reason waives nothing", w.find("no-atoi", "src/a.c") ? "yes" : "no", "no");
    std::string wrong;
    for (const auto& [line, why] : w.wrong) wrong += std::to_string(line) + " ";
    check("the lines that are none", wrong, "5 6 7 ");
    s = rule_waiver_added("", {"ERR33-C", "src/my log.c", "two\nlines", 0});
    check("one added is read again", rule_waivers(s).find("ERR33-C", "src/my log.c") ? rule_waivers(s).list[0].reason : "none", "two lines");

    const std::string src = "int f(void) {\n    return atoi(s) + b[2];\n#define M \\\n    atoi(s)\n}\n";
    std::string why;
    RuleHit two = hit("ERR34-C", "/p/a.c", 2, tidy, "cert-err34-c");
    check("in the source, by clang-tidy's comment", rule_waive_comment(src, two, "c", "checked before", &why), "    // Waived: checked before\n    // NOLINTNEXTLINE(cert-err34-c)\n");
    two.by.push_back({&cppcheck, "arrayIndexOutOfBounds", 0, {}});
    two.by.push_back({&tidy, "clang-diagnostic-array-bounds", 0, {}});
    check("where two tools found it, in one line both read", rule_waive_comment(src, two, "c", "r \\", &why),
          "    // Waived: r\n    // cppcheck-suppress arrayIndexOutOfBounds ; NOLINTNEXTLINE(cert-err34-c,clang-diagnostic-array-bounds)\n");
    check("semgrep's in Python", rule_waive_comment("x = 1\n", hit("no-x", "/p/a.py", 1, semgrep, "no-x"), "python", "r", &why), "# Waived: r\n# nosemgrep: no-x\n");
    check("ast-grep's in CSS, which has only comments that end", rule_waive_comment("a {}\n", hit("no-a", "/p/a.css", 1, ast_grep, "no-a"), "css", "r */ x", &why), "/* Waived: r  x */\n/* ast-grep-ignore: no-a */\n");
    check("not inside a macro", rule_waive_comment(src, hit("ERR34-C", "/p/a.c", 4, tidy, "cert-err34-c"), "c", "r", &why) + why, "a comment cannot stand inside a macro of several lines");

    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("rule checks: all passed\n");
    return 0;
}
