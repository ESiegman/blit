// A pattern tried in several engines (regexengines.hpp): what their
// programs print, the page of where they differ, and the programs
// themselves, each run where its engine is here.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "fsio.hpp"
#include "process.hpp"
#include "regexengines.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void has(const std::string& what, const std::string& in, const std::string& want) {
    if (in.find(want) == std::string::npos) check(what, in, want);
}
static void put(const std::string& path, std::string_view s) {
    std::string err;
    if (!fs_mkdirs(path.substr(0, path.rfind('/')), &err) || !fs_write(path, s, &err)) check("writing " + path, err, "");
}

static std::string shell(const std::string& script, const std::string& dir, const std::string& self, const std::vector<std::string>& given) {
    ProcessSpec p;
    p.argv = {"/bin/sh", "-c", "PY=python3 BLIT=$1; export PY BLIT; shift\n" + script, "sh", self};
    p.argv.insert(p.argv.end(), given.begin(), given.end());
    p.cwd = dir;
    std::string out;
    const int code = process_run(std::move(p), &out, 60'000);
    return code == 0 ? out : out + "x it ended with " + std::to_string(code) + "\n";
}

// What an engine finds, in a line: "0-5(1:0-3) 6-9", an error as "error".
static std::string found(const RegexOutcome& o) {
    if (!o.run.error.empty()) return "error";
    if (o.state != RegexOutcome::kRan) return "stopped: " + o.why;
    std::string s;
    for (const PyReMatch& m : o.run.matches) {
        s += (s.empty() ? "" : " ") + std::to_string(m.start) + "-" + std::to_string(m.end);
        for (const PyReGroup& g : m.groups) s += "(" + g.name + (g.start < 0 ? "none" : std::to_string(g.start) + "-" + std::to_string(g.end)) + ")";
    }
    return s;
}

int main(int argc, char** argv) {
    // (PCRE2's program is blit's own: here this one stands in for it)
    if (argc == 4 && !std::strcmp(argv[1], "--regex-pcre2")) return regex_pcre2_main(argv[2], argv[3]);

    const RegexOutcome ran = regex_outcome("v PCRE2 10.46\nw a note\nm 0 3\ng key 0 1\n");
    check("a run", std::to_string(ran.state) + ran.version + ran.note + found(ran), "1PCRE2 10.46a note0-3(key0-1)");
    check("missing", regex_outcome("n cargo\n").why, "cargo");
    const RegexOutcome stopped = regex_outcome("m 0 1\nx match limit exceeded\n");
    check("stopped", std::to_string(stopped.state) + stopped.why, "3match limit exceeded");

    // The page: "end$" on a text that ends with a line break, which some
    // engines take to be the end and some do not.
    const std::string text = "the end\nof the end\n";
    std::vector<RegexOutcome> o(regex_engines().size());
    o[0] = regex_outcome("v Python 3.14\nm 15 18\n");
    o[1] = regex_outcome("v PCRE2 10.46\nm 15 18\n");
    o[2] = regex_outcome("v Node.js 26\n");
    o[3] = regex_outcome("n node, bun or deno\n");
    o[4] = regex_outcome("e -1 missing ): (a\n");
    has("one still at work", regex_engines_markdown(o, "end$", text, "/p/a.txt", 10), "Still trying 1 engine.");
    o[5] = regex_outcome("x match limit\n");
    const std::string md = regex_engines_markdown(o, "end$", text, "/p/a.txt", 10);
    has("the summary", md, "**The engines differ: 3 answers from 4 engines**, on 19 bytes of a.txt.");
    has("a row", md, "| engine        | run by      | answer |\n| ------------- | ----------- | --- |\n| Python        | Python 3.14 | 1 match |\n| PCRE2         | PCRE2 10.46 | 1 match |\n| ECMAScript    | Node.js 26  | no match |\n| ECMAScript /u |             | not tried: it needs node, bun or deno |\n");
    has("one that does not compile, one stopped", md, "| does not compile: missing ): (a |\n| Rust          |             | stopped: match limit |");
    has("where they differ", md, "| Python, PCRE2 | ECMAScript | line:column |\n| ------------- | ---------- | --- |\n| `` end ``     | \xE2\x80\x94          | [11:8](/p/a.txt#L11) |\n");
    has("the matches", md, "## Matches (Python, PCRE2)\n\n| line               | match |\n| ------------------ | --- |\n| [11](/p/a.txt#L11) | `` end `` |");
    // The same text matched, by other groups.
    std::vector<RegexOutcome> g(regex_engines().size());
    for (RegexOutcome& x : g) x = regex_outcome("m 0 2\ng - 0 1\ng - -1 -1\n");
    has("all agree", regex_engines_markdown(g, "x", "ab", "", 1), "**All 6 engines that answered agree: 1 match**, on 2 bytes.");
    g[2] = regex_outcome("m 0 2\ng - 0 1\ng - 1 2\n");
    has("groups that differ", regex_engines_markdown(g, "x", "ab", "", 1), "| `` ab `` with 1: `` a ``, 2: \xE2\x80\x94          | `` ab `` with 1: `` a ``, 2: `` b `` | 1:1 |");
    has("a | in a cell", regex_engines_markdown(std::vector<RegexOutcome>(6, regex_outcome("m 0 2\n")), "x", "a|", "", 1), "| 1    | `` a\\| `` |");

    // The programs themselves. Every engine that is here must find what it
    // is known to find: each row is a pattern, a text and each engine's
    // matches (the first is what all others not named find).
    struct Case {
        const char* what;
        std::string pattern, text;
        std::map<std::string, std::string> want;
    };
    const std::vector<Case> cases = {
        {"groups, by name and by number, in bytes", "(?P<w>\xC3\xA9\\w+)|(x)", "caf\xC3\xA9t \xC3\xA9" "a x", {{"", "3-6(w3-6)(none) 7-10(w7-10)(none) 11-12(wnone)(11-12)"}, {"ecmascript", "error"}, {"ecmascript-u", "error"}}},
        {"the end before the last line break", "end$", "the end\nof the end\n", {{"", ""}, {"python", "15-18"}, {"pcre2", "15-18"}}},
        {"a digit of another script", "\\d+", "7 \xD9\xA3", {{"", "0-1"}, {"python", "0-1 2-4"}, {"rust", "0-1 2-4"}}},
        {"an empty match beside another", "x*", "abxd", {{"", "0-0 1-1 2-3 3-3 4-4"}, {"rust", "0-0 1-1 2-3 4-4"}, {"re2", "0-0 1-1 2-3 4-4"}}},
        {"look-ahead", "a(?=b)", "ab ac", {{"", "0-1"}, {"re2", "error"}, {"rust", "error"}}},
        {"a flag for all of it", "(?i)AB", "ab", {{"", "0-2"}}},
        {"a character past 16 bits, whole or in halves", "^.$", "\xF0\x9F\x99\x82", {{"", "0-4"}, {"ecmascript", ""}}},
        {"no such pattern", "(a", "a", {{"", "error"}}},
    };
    const std::string dir = "regexengines_tmp";
    std::string err, here;
    if (!fs_mkdirs(dir, &err)) check("a folder", err, "");
    char* const at = realpath(dir.c_str(), nullptr);
    char* const self = realpath(argv[0], nullptr);
    const std::string root = at ? at : dir, program = self ? self : argv[0];
    std::free(at), std::free(self);
    for (const RegexEngine& e : regex_engines()) {
        const std::string home = root + "/" + e.id;
        if (!fs_mkdirs(home, &err)) check("a folder", err, "");
        for (const auto& [name, file] : e.files) put(home + "/" + name, file);
        if (e.build)
            if (const RegexOutcome b = regex_outcome(shell(e.build, home, program, {})); b.state != RegexOutcome::kRan) {
                std::printf("%s not tried: %s\n", e.name, b.why.c_str());
                continue;
            }
        for (const Case& c : cases) {
            put(root + "/pattern", c.pattern), put(root + "/text", c.text);
            const RegexOutcome r = regex_outcome(shell(e.run, home, program, {root + "/pattern", root + "/text"}));
            if (r.state == RegexOutcome::kMissing) {
                std::printf("%s not tried: %s\n", e.name, r.why.c_str());
                break;
            }
            if (&c == &cases[0]) std::printf("%s: %s\n", e.name, r.version.c_str());
            const auto want = c.want.find(e.id);
            check(std::string(e.name) + ": " + c.what, found(r), want == c.want.end() ? c.want.at("") : want->second);
        }
    }

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("regexengines: all passed\n");
    return failed ? 1 : 0;
}
