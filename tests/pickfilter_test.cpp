// What is typed in a list, read (src/agentcore/fuzzy.*): its words and its
// filters ("ext:cpp", "!word", "!ext:md"), what each lets in, what Search
// in files takes out of what is typed and what it leaves as text, and when
// a list already narrowed may be narrowed further.
#include <cstdio>
#include <string>
#include <vector>

#include "finder.hpp"
#include "fuzzy.hpp"

using namespace blit;

static int failed = 0;
static void check(const char* what, bool ok) {
    if (ok) return;
    std::printf("FAILED: %s\n", what);
    ++failed;
}
static void same(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAILED: %s\n  got  %s\n  want %s\n", what, got.c_str(), want.c_str());
    ++failed;
}

// The terms, each as its kind's sign and its text.
static std::string shown(const std::vector<FuzzyTerm>& terms) {
    static const char* const kSign[] = {"", "not:", "ext:", "notext:"};
    std::string out;
    for (const FuzzyTerm& t : terms) out += (out.empty() ? "" : " ") + std::string(kSign[t.kind]) + t.text;
    return out;
}
static std::string terms(const char* typed) { return shown(fuzzy_terms(typed)); }
static std::string text(const char* typed) {
    const TextAsked a = text_asked(typed);
    return "[" + a.text + "] " + shown(a.filters);
}
static bool path(const char* typed, const char* p) { return fuzzy_path_score(fuzzy_terms(typed), p) >= 0; }
static bool row(const char* typed, const char* r) {
    for (const FuzzyTerm& t : fuzzy_terms(typed))
        if (fuzzy_score(t, r) < 0) return false;
    return true;
}
static bool narrows(const char* was, const char* now) { return fuzzy_narrows(fuzzy_terms(was), fuzzy_terms(now)); }

int main() {
    // Read.
    same("words and filters", terms("grid ext:cpp !test !ext:md"), "grid ext:cpp not:test notext:md");
    same("several extensions, with dots, in capitals", terms("ext:.CPP,hpp,"), "ext:cpp,hpp");
    same("a sign alone is nothing yet", terms("grid ! ext: !ext: ext:,"), "grid");
    same("a backslash: the word itself", terms("\\!word \\ext:cpp \\@types \\#1"), "!word ext:cpp @types #1");
    same("a backslash before anything else stays", terms("\\n \\"), "\\n \\");
    same("no list of extensions: a word", terms("ext::foo ext:(a)"), "ext::foo ext:(a)");
    same("@ and # inside a list are plain", terms("@me #12"), "@me #12");
    same("plain terms filter nothing", shown(plain_terms("!ready ext:cpp")), "!ready ext:cpp");
    same("the words alone", fuzzy_words("draw ext:cpp !test \\!x"), "draw !x");

    // Paths.
    check("ext: keeps", path("ext:cpp", "src/grid.cpp") && !path("ext:cpp", "src/grid.hpp") && path("ext:cpp,hpp", "src/grid.hpp"));
    check("ext: in either case", path("ext:md", "README.MD"));
    check("ext: is the name's end, whole", !path("ext:c", "a.cc") && !path("ext:cpp", "x.cpp/readme") && !path("ext:gitignore", ".gitignore"));
    check("ext: of two parts", path("ext:gz", "a.tar.gz") && path("ext:tar.gz", "a.tar.gz") && !path("ext:tar", "a.tar.gz"));
    check("!ext: leaves out", !path("!ext:md", "a.md") && path("!ext:md", "a.cpp") && path("!ext:md", "Makefile"));
    check("!word leaves out, in the folders too", !path("!test", "tests/a.cpp") && !path("!test", "src/my_Test.cpp") && path("!test", "src/a.cpp"));
    check("!word is the word as it stands, not letters apart", path("!gd", "src/grid.cpp"));
    check("!Word: a capital only itself", path("!Test", "test/a") && !path("!Test", "Test/a"));
    check("!folder/ and !glob", !path("!test/", "a/test/b") && path("!test/", "latest/b") && !path("!*.md", "docs/A.md") && path("!*.md", "a.mdx"));
    check("with words", path("gr ext:cpp !test", "src/grid.cpp") && !path("zz ext:cpp", "src/grid.cpp"));
    check("filters alone match a long path", path("ext:cpp", (std::string(300, 'a') + ".cpp").c_str()));
    {
        std::vector<u32> at;
        const std::vector<FuzzyTerm> t = fuzzy_terms("ext:cpp !zz grid");
        fuzzy_path_score(t, "src/grid.cpp", &at);
        check("only the words' letters are lit", at.size() == 4 && at[0] == 4);
    }

    // Rows of other lists.
    check("!word in a row", !row("!wip", "feature/WIP one") && row("!wip", "main"));
    check("ext: in a row that names a file", row("ext:cpp", "draw \xC2\xB7 src/a.cpp:12") && row("ext:cpp", "a.cpp, b.md") && !row("ext:cpp", "a.cppx b.cpp.in"));
    check("a row that names none", !row("ext:cpp", "main") && row("!ext:cpp", "main") && !row("ext:cpp", "say .cpp"));
    check("a filter is a close match", fuzzy_word_starts(fuzzy_terms("!x")[0], "abc"));

    // The same filters over a row that names a place: its paths, each without its line.
    check("a glob over a row's place", !row("!*.md", "Title  docs/guide.md:12") && row("!*.md", "main  src/main.cpp:3") && !row("!src/gen*", "f  src/gen.cpp:4:1"));
    check("a folder over a row's place", !row("!test/", "f  test/a.cpp:3") && row("!test/", "f  contest/a.cpp:3") && !row("!test/", "f  src/test/a.cpp:3"));

    // Search in files: code stays text.
    same("code", text("!ready a != b !*p !(a/b) x!/y !"), "[!ready a != b !*p !(a/b) x!/y] ");
    same("filters", text("needle ext:cpp !ext:md !test/ !*.md !src/gen*"), "[needle] ext:cpp notext:md not:test/ not:*.md not:src/gen*");
    same("filters first", text("ext:cpp  two  words"), "[two  words] ext:cpp");
    same("spaces stay with nothing taken out", text(" a  b "), "[ a  b ] ");
    same("begun", text("needle ext:"), "[needle] ");
    same("a backslash looks for the text itself", text("\\ext:cpp \\!test/ \\n"), "[ext:cpp !test/ \\n] ");
    same("a mark alone is text", text("!"), "[!] ");

    // The scope.
    {
        FindScope sc;
        FindScope::parse("src/", &sc.include, &sc.exclude);
        const std::string before = sc.key();
        sc.filters = text_asked("ext:cpp !gen/").filters;
        check("a scope's globs and filters both", sc.any() && sc.lets_in("src/a.cpp") && !sc.lets_in("a.cpp") && !sc.lets_in("src/a.md") && !sc.lets_in("src/gen/a.cpp"));
        check("another scope", sc.key() != before);
    }

    // Narrowing.
    check("typed on", narrows("gr", "gri") && narrows("gr", "gr x") && narrows("gr !", "gr !t") && narrows("gr !t", "gr !t x"));
    check("a filter typed on leaves out less", !narrows("!t", "!te") && !narrows("ext:c", "ext:cpp") && !narrows("ext:cpp", "ext:cpp,hpp"));
    check("a word that turned into a filter", !narrows("ext", "ext:cpp") && !narrows("ext", "ext:") && !narrows("\\", "\\!a"));

    same("said", filters_said(fuzzy_terms("a ext:cpp,hpp !test !ext:md")), "only .cpp, .hpp, without test, .md");
    same("nothing said", filters_said(fuzzy_terms("a b")), "");
    if (!failed) std::printf("pickfilter: all passed\n");
    return failed ? 1 : 0;
}
