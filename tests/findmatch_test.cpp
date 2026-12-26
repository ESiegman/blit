// What a search takes for a match: whole words beside punctuation past
// ASCII, letters' other cases, a line break taken by \_s, a search typed
// onto another, the lines another machine's agent sends back, and the
// folders of a scope (regex.cpp, fuzzy.cpp, finder.cpp, vim.cpp).
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "buffer.hpp"
#include "finder.hpp"
#include "findmore.hpp"
#include "fuzzy.hpp"
#include "regex.hpp"
#include "vim.hpp"

using namespace blit;

static int failed = 0;
static void same(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAILED: %s\n  got  %s\n  want %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}

// The matches of a pattern as Vim's / finds them, in a string and in a document (the same, or both are shown).
static std::string found(const std::string& pattern, const std::string& text, bool icase = false) {
    const Vim::Pattern p = Vim::make_pattern((icase ? "\\c" : "\\C") + pattern, true, false, false);
    std::string a, b;
    Vim::each_whole(std::string_view(text), p, 0, text.size() + 1, false, [&](const RegexMatch& m) { return a += "[" + text.substr(m.start, m.end - m.start) + "]", true; });
    Buffer buf;
    for (size_t i = 0; i < text.size(); ++i) buf.insert(i, text.substr(i, 1));  // (typed a byte at a time)
    Vim::each_whole(buf, p, 0, text.size() + 1, false, [&](const RegexMatch& m) { return b += "[" + text.substr(m.start, m.end - m.start) + "]", true; });
    return a == b ? a : a + " in a string, in a document " + b;
}

static std::string cased(const std::string& with, const std::string& text) {
    RegexMatch m;
    m.end = text.size();
    for (auto& g : m.group) g[0] = g[1] = RegexMatch::kUnset;
    m.group[0][0] = 0, m.group[0][1] = text.size();
    std::string out;
    regex_expand(with, m, [&](u64 a, u64 b) { return text.substr(a, b - a); }, &out);
    return out;
}

static size_t word(const std::string& hay, const std::string& w) {
    FuzzyTerm t = plain_terms(w)[0];
    t.word = true;
    return find_term(hay, t);
}

static std::string lines(const Finder& f) {
    f.wait_idle();
    const std::shared_ptr<const FindResults> r = f.results();
    std::string out = r->capped ? "capped" : "";
    for (const FindHit& h : r->hits) out += (out.empty() ? "" : " ") + std::string(r->index->path(h.file)) + ":" + std::to_string(h.line + 1) + ":" + std::to_string(h.col + 1);
    return out;
}

static bool sent_capped = false, asked_no_generated = false;

int main() {
    // Whole words: a curly quote, a dash and a guillemet are none of a word's.
    const std::string around = "\u201cfoo\u201d \u2014foo\u2014 \u00abfoo\u00bb \u00e9foo foo\u1ec7 food";
    same("\\<foo\\> beside punctuation", found("\\<foo\\>", around), "[foo][foo][foo]");
    same("and as a pattern", found("\\<fo\\+\\>", around), "[foo][foo][foo]");
    same("the start of a word alone", found("\\<fo\\+", around), "[foo][foo][foo][foo][foo]");
    same("\\k takes none of them", found("\\k\\+", "\u201cna\u00efve\u201d\u2014ok"), "[na\u00efve][ok]");
    same("a word of letters past ASCII", found("\\<\u1ec7a\\>", "\u201c\u1ec7a\u201d x\u1ec7a"), "[\u1ec7a]");
    same("in files", std::to_string(word("\u201cfoo\u201d", "foo")) + " " + std::to_string(word("\u00e9foo \u2014foo\u2014", "foo")) + " " + (word("foo\u00e9", "foo") == std::string::npos ? "none" : "one"), "3 9 none");

    // Other cases: Vietnamese, Georgian, Armenian, a title case letter; none that would be ASCII.
    same("ignoring case, a capital found", found("vi\u1ec7t", "VI\u1ec6T Vi\u1ec7t", true), "[VI\u1ec6T][Vi\u1ec7t]");
    same("the capital typed", found("\u1ec6", "\u1ec7\u1ec6", true), "[\u1ec7][\u1ec6]");
    same("in a collection", found("[\u1ec6]", "\u1ec7\u1ec6", true), "[\u1ec7][\u1ec6]");
    same("Armenian, Cyrillic past the first letters, title case", found("\u0561", "\u0531", true) + found("\u04d9", "\u04d8", true) + found("\u01c6", "\u01c4\u01c5\u01c6", true), "[\u0531][\u04d8][\u01c4][\u01c5][\u01c6]");
    same("the angstrom sign, first in a match", found("\u00e5b\\+", "\u212bb", true), "[\u212bb]");
    same("a dotted capital I is no i", found("i\\+", "\u0130i", true), "[i]");
    same("exact, no other case", found("\u1ec7", "\u1ec6\u1ec7"), "[\u1ec7]");
    same("\\U and \\L", cased("\\U&", "vi\u1ec7t \u0561") + " " + cased("\\L&", "VI\u1ec6T") + " " + cased("\\u&", "\u1ec7a"), "VI\u1ec6T \u0531 vi\u1ec7t \u1ec6a");

    // A line break in Windows' files is taken whole.
    same("\\_s at a \\r\\n", found("\\_s\\+b", "a\r\nb"), "[\r\nb]");
    same("[\\n] at one", found("[\\n]b", "a\r\nb"), "[\r\nb]");

    // A back-reference to a group the pattern has not got, in a look-behind too.
    for (const char* p : {"\\9x\\@<=a", "\\(a\\)\\2", "\\(a\\)\\3\\@<=b"}) {
        std::string why;
        same(std::string("no such group: ") + p, VimRegex::compile(p, {}, &why) ? "taken" : why.substr(0, 3), "E65");
    }
    same("one that has it, in a look-behind before it", found("\\(\\1y\\)\\@<=a\\|b", "ba"), "[b]");

    // Letters past ASCII: in either case, as typed with a capital, and fuzzily whole letters.
    {
        auto finds = [](const char* typed, const std::string& hay) {
            const FuzzyTerm t = fuzzy_terms(typed)[0];
            const size_t at = find_term(hay, t);
            return at == std::string::npos ? std::string("none") : std::to_string(at);
        };
        same("either case past ASCII", finds("\u00e9cole", "l'\u00c9COLE") + " " + finds("\u00e9cole", "\u00e9cole") + " " + finds("vi\u1ec7t", "VI\u1ec6T"), "2 0 0");
        same("a capital typed: as typed", finds("\u00c9cole", "\u00e9cole") + " " + finds("\u00c9cole", "x \u00c9cole"), "none 2");
        same("text of others", finds("\u00e9t\u00e9", "\u00c9T\u00c8 \u00e9t\u00c9"), "6");
        auto fuzzy = [](const char* typed, const char* name) { return fuzzy_score(fuzzy_terms(typed)[0], name) >= 0; };
        // (\u00e9 is C3 A9: \u00c3 is C3 83, \u00a9 is C2 A9.)
        same("no letter made of others' bytes", std::string(fuzzy("\u00e9", "\u00c3-\u00a9") ? "y" : "n") + (fuzzy("\u6f22", "\u6c22\u5b22") ? "y" : "n") + (fuzzy("r\u00e9m", "r\u00e9sum\u00e9") ? "y" : "n") + (fuzzy("r\u00e9m", "R\u00c9SUM\u00c9") ? "y" : "n"), "nnyy");
        std::vector<u32> at;
        fuzzy_score(fuzzy_terms("\u00e9m")[0], "r\u00e9sum\u00e9", &at);
        same("its places are where the letters start", at.size() == 2 ? std::to_string(at[0]) + " " + std::to_string(at[1]) : "not two", "1 5");
    }

    // Files: whole words typed on, and new folders in a scope.
    const char* tmp = std::getenv("TMPDIR");
    std::string dir = std::string(tmp ? tmp : "/tmp") + "/findmatch.XXXXXX";
    if (!mkdtemp(dir.data())) return std::puts("no folder to test in"), 1;
    const std::string names[] = {"one.txt", "two.txt"};
    auto write = [&](const std::string& name, const std::string& text) {
        if (FILE* f = std::fopen((dir + "/" + name).c_str(), "wb")) std::fwrite(text.data(), 1, text.size(), f), std::fclose(f);
    };
    write(names[0], "foo\n"), write(names[1], "a foobar\n");
    {
        Finder f;
        f.index(dir);
        f.wait_idle();
        TextQuery whole;
        whole.word = true;
        f.find_text("foo", whole);
        const std::string first = lines(f);
        f.find_text("foobar", whole);
        same("whole words, typed on from a shorter one", first + " | " + lines(f), "one.txt:1:1 | two.txt:1:3");
    }
    {
        Finder f(&finder_hooks());
        f.index(dir);
        f.wait_idle();
        TextQuery whole;
        whole.word = whole.phrase = true;
        f.find_text("foo", whole);
        const std::string first = lines(f);
        f.find_text("foobar", whole);
        same("a phrase, the same", first + " | " + lines(f), "one.txt:1:1 | two.txt:1:3");
    }

    // Other files: UTF-16 with a BOM, capitals past ASCII, one made by a tool; and a folder of the session inside the root.
    write("wide.txt", std::string("\xFF\xFE" "a\0 \0q\0u\0x\0\n\0b\0q\0u\0x\0", 22)), write("wideb.txt", std::string("\xFE\xFF" "\0q\0u\0x", 8));
    write("notwide.txt", std::string("qux\0qux", 7)), write("cap.txt", "L'\u00c9COLE\n"), write("gen.txt", "// @generated\nqux\n");
    const std::string inner = dir + "/inner";
    mkdir(inner.c_str(), 0700);
    write("inner/in.txt", "nested\n"), write("inner/kept.o", "nested\n"), write(".gitignore", "*.o\n**.tmp\n"), write("x.tmp", "nested\n");
    {
        Finder f(&finder_hooks());
        f.index(dir);
        f.wait_idle();
        f.find_text("qux");
        same("UTF-16 files, as UTF-8; no others with NULs", lines(f), "gen.txt:2:1 wide.txt:1:3 wide.txt:2:2 wideb.txt:1:1");
        FindScope sc;
        sc.skip_generated = true;
        f.find_text("qux", {}, sc);
        same("made by a tool: left out", lines(f), "wide.txt:1:3 wide.txt:2:2 wideb.txt:1:1");
        f.find_text("\u00e9cole");
        same("a capital past ASCII", lines(f), "cap.txt:1:3");
        f.find_text("nested");
        same("ignored by **.tmp and *.o", lines(f), "inner/in.txt:1:1");
    }
    {  // files over the size: how many, but not one that is not text, nor one left out as generated
        Finder f(&finder_hooks());
        FinderOptions o;
        o.max_file_bytes = 9;
        f.set_options(o);
        f.index(dir);
        f.wait_idle();
        const auto passed = [&] {
            const std::string at = lines(f);  // (first: it waits)
            return at + " + " + std::to_string(f.results()->too_big);
        };
        f.find_text("fo");
        same("passed over for their size, counted (.gitignore, gen.txt, wide.txt)", passed(), "one.txt:1:1 two.txt:1:3 + 3");
        f.find_text("foo");
        same("the same when more is typed", passed(), "one.txt:1:1 two.txt:1:3 + 3");
        FindScope sc;
        sc.skip_generated = true;
        f.find_text("foo", {}, sc);
        same("not one made by a tool, when those are left out", passed(), "one.txt:1:1 two.txt:1:3 + 2");
        sc = {};
        sc.include = {"one.txt"};
        f.find_text("foo", {}, sc);
        same("nor one that is not looked in", passed(), "one.txt:1:1 + 0");
    }
    // What a repository's own info/exclude leaves out: its top folder's, one
    // inside it, and a linked working tree's, whose .git says where it is.
    {
        for (const char* d : {"/.git", "/.git/info", "/.git/trees", "/.git/trees/t", "/inner/.git", "/inner/.git/info"}) mkdir((dir + d).c_str(), 0700);
        write(".git/info/exclude", "# mine\n/two.txt\ncap.*\n*.o\n"), write("inner/.git/info/exclude", "/in.txt\n");
        const auto listed = [](const std::string& root, bool heeded = true) {
            FinderOptions o;
            o.gitignore = heeded;
            const std::shared_ptr<FileIndex> ix = Finder::walk(root, o);
            std::string out;
            for (size_t i = 0; i < ix->size(); ++i) out += (out.empty() ? "" : " ") + std::string(ix->path(i));
            return out;
        };
        same("info/exclude heeded", listed(dir), ".gitignore gen.txt notwide.txt one.txt wide.txt wideb.txt");
        write(".gitignore", "!cap.txt\n");
        same("a .gitignore decides over it", listed(dir), ".gitignore cap.txt gen.txt notwide.txt one.txt wide.txt wideb.txt x.tmp");
        write(".gitignore", "*.o\n**.tmp\n");  // (as it was)
        std::remove((dir + "/inner/.git/info/exclude").c_str()), rmdir((dir + "/inner/.git/info").c_str()), rmdir((dir + "/inner/.git").c_str());
        write("inner/.git", "gitdir: ../.git/trees/t\n"), write(".git/trees/t/commondir", "../..\n");
        same("a linked working tree's", listed(inner), ".git in.txt");
        write(".git/info/exclude", "in.txt\n");
        same("the one it shares", listed(inner), ".git");
        same("not with search.gitignore off", listed(inner, false), ".git in.txt");
        for (const char* n : {"inner/.git", ".git/trees/t/commondir", ".git/info/exclude"}) std::remove((dir + "/" + n).c_str());
        for (const char* d : {"/.git/trees/t", "/.git/trees", "/.git/info", "/.git"}) rmdir((dir + d).c_str());
    }
    for (const bool outer : {false, true}) {
        Finder f(&finder_hooks());
        FinderOptions o;
        o.also = {outer ? dir : inner};
        f.set_options(o);
        f.index(outer ? inner : dir);
        f.wait_idle();
        f.find_text("nested");
        f.wait_idle();
        same(outer ? "a folder around the root: its files once" : "a folder in the root: its files once", std::to_string(f.results()->hits.size()), "1");
    }
    for (const char* n : {"wide.txt", "wideb.txt", "notwide.txt", "cap.txt", "gen.txt", "inner/in.txt", "inner/kept.o", ".gitignore", "x.tmp"}) std::remove((dir + "/" + n).c_str());
    rmdir(inner.c_str());

    // Another machine's lines, small letters found there in either case.
    static FinderHooks far = finder_hooks();
    far.elsewhere = [](std::string_view) { return true; };
    far.walk_elsewhere = [](const std::string&, const FinderOptions&, FileIndex* ix) {
        ix->root = "ssh://box/w";
        for (const char* p : {"a.txt", "b.txt"}) ix->offs.push_back(static_cast<u32>(ix->names.size())), ix->names += p;
        ix->offs.push_back(static_cast<u32>(ix->names.size()));
        ix->remote_walk = 1;
    };
    far.grep_elsewhere = [](const FileIndex&, const std::vector<u32>*, const std::string&, u64, size_t, bool no_generated, std::vector<FindHit>* hits, std::vector<u32>* files, bool* capped, u64* too_big,
                            const std::function<bool()>&, std::string*) {
        hits->push_back({0, 0, 0, 0, "Needle"});
        hits->push_back({1, 4, 0, 0, "NEEDLE needles needle"});
        asked_no_generated = no_generated;
        *files = {0, 1};
        *capped = sent_capped;
        *too_big = 3;
        return true;
    };
    {
        Finder f(&far);
        f.index("ssh://box/w");
        f.wait_idle();
        TextQuery exact, whole;
        exact.exact = whole.word = true;
        f.find_text("needle");
        same("elsewhere, either case", lines(f), "a.txt:1:1 b.txt:5:1");
        same("elsewhere, what was passed over there for its size", std::to_string(f.results()->too_big), "3");
        FindScope made;
        made.skip_generated = true;
        f.find_text("needle", {}, made);
        f.wait_idle();
        same("elsewhere, files made by a tool: asked there to be left out", asked_no_generated ? "asked" : "not asked", "asked");
        f.find_text("needle", exact);
        same("elsewhere, as typed", lines(f), "b.txt:5:8");
        TextQuery both = exact;
        both.word = true;
        f.find_text("needle", both);
        same("elsewhere, as typed and whole", lines(f), "b.txt:5:16");
        sent_capped = true;
        f.find_text("needles", exact);
        same("elsewhere, some left out there: said, whatever is kept", lines(f), "capped b.txt:5:8");
    }

    // A scope's files, and what is in its folders.
    FileIndex ix;
    for (const char* p : {"a.txt", "new/b.txt", "new/deep/c.txt", "newer/d.txt", "old/new/e.txt"}) ix.offs.push_back(static_cast<u32>(ix.names.size())), ix.names += p;
    ix.offs.push_back(static_cast<u32>(ix.names.size()));
    auto only = [&](std::vector<std::string> paths) {
        FindScope sc;
        sc.only = std::make_shared<const std::vector<std::string>>(std::move(paths));
        std::string out;
        for (const u32 i : sc.only_of(ix)) out += (out.empty() ? "" : " ") + std::string(ix.path(i));
        return out;
    };
    same("files", only({"a.txt", "new"}), "a.txt");
    same("a folder", only({"new/"}), "new/b.txt new/deep/c.txt");
    same("one in another", only({"old/new/", "a.txt"}), "a.txt old/new/e.txt");
    same("all of it", only({""}), "a.txt new/b.txt new/deep/c.txt newer/d.txt old/new/e.txt");

    for (const std::string& name : names) std::remove((dir + "/" + name).c_str());
    rmdir(dir.c_str());
    if (!failed) std::puts("findmatch: ok");
    return failed ? 1 : 0;
}
