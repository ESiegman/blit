// A regular expression tried with Python's re (regextest.hpp): the
// script's output read, and the page; the script itself run when there is
// a python3 here.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#include "regextest.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static void put(const std::string& path, const std::string& s) { std::ofstream(path, std::ios::binary) << s; }

int main() {
    const PyReRun r = regex_parse("m 0 5\ng key 0 3\ng - -1 -1\nm 10 12\ng key 10 11\ng - 11 12\nmore\n");
    check("matches", std::to_string(r.matches.size()) + (r.more ? "+" : ""), "2+");
    check("groups", r.matches[0].groups[0].name + std::to_string(r.matches[0].groups[1].start) + std::to_string(r.matches[1].groups[1].end), "key-112");
    const PyReRun e = regex_parse("e 3 missing ), unterminated subpattern\n");
    check("error", e.error + " @" + std::to_string(e.error_at), "missing ), unterminated subpattern @3");

    const std::string text = "abc=1\nxy=22|z\n";
    const PyReRun t = regex_parse("m 0 5\ng key 0 3\ng - 4 5\nm 6 13\ng key 6 8\ng - -1 -1\n");
    const std::string md = regex_markdown(t, "(?P<key>\\w+)=(\\d)?", text, "/p/f.txt", 10);
    check("header", std::to_string(md.find("| line | match | 1 key | 2 |") != std::string::npos), "1");
    check("row 1", std::to_string(md.find("| [10](/p/f.txt#L10) | `` abc=1 `` | `` abc `` | `` 1 `` |") != std::string::npos), "1");
    check("row 2 (pipe escaped, a group not taking part)", std::to_string(md.find("| [11](/p/f.txt#L11) | `` xy=22\\|z `` | `` xy `` | \xE2\x80\x94 |") != std::string::npos), "1");
    check("all of the text tried: nothing said of it", std::to_string(md.find("Only its first") != std::string::npos), "0");
    check("only its start tried: said", std::to_string(regex_markdown(t, "x", text, "", 1, true).find("Only its first 8 MB") != std::string::npos), "1");
    const std::string emd = regex_markdown(e, "(a(b", "", "", 1);
    check("error page", std::to_string(emd.find("at 4:\n\n```\n(a(b\n   ^\n```") != std::string::npos), "1");

    // The script, run by Python itself.
    if (std::system("python3 -c '' 2>/dev/null") == 0) {
        const std::string dir = "regextest_tmp";
        std::system(("mkdir -p " + dir).c_str());
        put(dir + "/run.py", regex_script(3));
        put(dir + "/pattern", "(?P<w>\xC3\xA9\\w+)|(x)");
        put(dir + "/text", "caf\xC3\xA9t\xC3\xA9 \xC3\xA9" "a x x x x");
        std::system(("cd " + dir + " && python3 run.py pattern text > out").c_str());
        std::ifstream in(dir + "/out");
        std::stringstream ss;
        ss << in.rdbuf();
        // (bytes: "caf" 3, é 2, "t" 1: the first match at 3, é t é is 5 bytes; "éa" at 10)
        check("python", ss.str(), "m 3 8\ng w 3 8\ng - -1 -1\nm 9 12\ng w 9 12\ng - -1 -1\nm 13 14\ng w -1 -1\ng - 13 14\nmore\n");
        put(dir + "/pattern", "b\\w");
        put(dir + "/text", "a\r\nbx\r\nby\r\n");
        std::system(("cd " + dir + " && python3 run.py pattern text > out").c_str());
        std::ifstream crlf(dir + "/out");
        std::stringstream s3;
        s3 << crlf.rdbuf();
        check("python, lines that end in \\r\\n", s3.str(), "m 3 5\nm 7 9\n");
        put(dir + "/pattern", "(a");
        std::system(("cd " + dir + " && python3 run.py pattern text > out").c_str());
        std::ifstream in2(dir + "/out");
        std::stringstream s2;
        s2 << in2.rdbuf();
        check("python error", s2.str().substr(0, 4), "e 0 ");
    }
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("regextest: all passed\n");
    return failed ? 1 : 0;
}
