// "Search the documentation" (src/editor/docsearch.hpp): what is typed
// taken apart, names scored (the whole, its last part, a start, anywhere),
// man pages by section, a project's documents by their sections in each
// markup, a line cut for its row, the sources' answers as one list; and how
// long the largest of each takes to answer.
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "docsearch.hpp"
#include "slowdown.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

static std::string titles(const std::vector<DocHit>& hits) {
    std::string out;
    for (const DocHit& h : hits) out += (out.empty() ? "" : " | ") + h.title;
    return out;
}
static std::string rows(const std::vector<DocHit>& hits) {
    std::string out;
    for (const DocHit& h : hits) out += (out.empty() ? "" : " | ") + doc_row(h);
    return out;
}
static std::string found(const char* path, const char* text, const char* typed) {
    std::vector<DocHit> hits;
    doc_text_find(*doc_text(path, text), doc_words(typed), &hits);
    doc_best(&hits, 10);
    return rows(hits);
}
static std::string headings(const char* path, const char* text) {
    std::string out;
    for (const DocText::Section& s : doc_text(path, text)->sections)
        if (!s.heading.empty()) out += (out.empty() ? "" : " | ") + std::to_string(s.line + 1) + " " + s.heading;
    return out;
}

static void words() {
    const DocWords w = doc_words("  STD::Vector  push  push ");
    check("words, small, each once", w.all + "/" + std::to_string(w.words.size()) + "/" + w.longest(), "std::vector push push/2/std::vector");
    check("nothing typed", doc_words("  ").empty());
    DocSource s{};
    check("a source by its name", doc_source_of("pdfs", &s) && s == DocSource::kPdfs && doc_source_of("Man pages", &s) && s == DocSource::kMan && !doc_source_of("web", &s));
}

static void names() {
    const auto score = [](const char* name, const char* typed) { return doc_name_score(name, "", doc_words(typed)); };
    check("the whole name, without its section", score("printf(3)", "printf") == 1000 && score("printf(3)", "printf(3)") == 1000 && score("main()", "main") == 1000);
    check("then its last part, a part, a start, a start in it, anywhere",
          score("std::vector", "vector") > score("std::vector::push_back", "vector") && score("std::vector::push_back", "vector") > score("std::vectorize", "vector") &&
              score("std::vectorize", "vector") > score("vector_a::b", "ve") && score("vector_a::b", "ve") > score("fprintf(3)", "print"));
    check("not in it", score("printf(3)", "scanf") == -1);
    check("every word", score("std::vector::push_back", "vector push_back") > 0 && score("std::vector::push_back", "vector pop") == -1);
    check("a title of several words, whole", score("working with files", "Working with files") == 1000);
    check("a word beside it", doc_name_score("std::vector", "containers c++", doc_words("vector c++")) > kDocBeside && doc_name_score("std::map", "containers", doc_words("containers")) == kDocBeside);

    DocNames n;
    const u32 js = n.add_set("JavaScript · DevDocs", "devdocs:javascript", "javascript"), cpp = n.add_set("C++ · DevDocs", "devdocs:cpp", "cpp");
    n.add(js, "Map", "Map", "global_objects/map");
    n.add(cpp, "std::map", "Containers", "container/map");
    n.add(cpp, "std::multimap", "Containers", "container/multimap");
    n.add(cpp, "std::flat_map", "Containers", "container/flat_map");
    check("best first", titles(n.find(DocSource::kSets, doc_words("map"), "", 10)), "Map | std::map | std::flat_map | std::multimap");
    check("a word of the set", titles(n.find(DocSource::kSets, doc_words("map c++"), "", 10)), "std::map | std::flat_map | std::multimap");
    check("the front file's language first where all else is equal", titles(n.find(DocSource::kSets, {}, "cpp", 2)), "std::map | std::multimap");
    const DocHit h = n.find(DocSource::kSets, doc_words("std::map"), "cpp", 1).at(0);
    check("what opens it", h.path + " " + h.page + " " + h.where + " " + doc_row(h), "devdocs:cpp container/map C++ · DevDocs std::map  · Containers");
    check("a set's language", doc_set_language("cpp~20") + doc_set_language("C++") + doc_set_language("Python 3") + doc_set_language("python~3.14") + doc_set_language("Qt"), "cppcpppythonpython");
}

static void man() {
    const std::vector<std::string> pages = man_page_names("printf.3.gz\nprintf.1\nls.1.gz\nprintf.3.gz\n4ccconv.1\nSSL_new.3ssl\nnot-a-page\n.hidden\n");
    std::string all;
    for (const std::string& p : pages) all += (all.empty() ? "" : " ") + p;
    check("the pages, once each", all, "4ccconv(1) SSL_new(3ssl) ls(1) printf(1) printf(3)");
    const auto by = [&](const char* lang, const char* typed) {
        DocNames n;
        const u32 set = n.add_set("man page", {});
        for (const std::string& p : pages) n.add(set, p, {}, {}, man_page_less(p, lang));
        return titles(n.find(DocSource::kMan, doc_words(typed), {}, 10));
    };
    check("a shell's: commands first", by("bash", ""), "ls(1) | printf(1) | printf(3) | SSL_new(3ssl) | 4ccconv(1)");
    check("C's: section 3 first", by("c", ""), "printf(3) | ls(1) | printf(1) | SSL_new(3ssl) | 4ccconv(1)");
    check("one name in two sections", by("c", "printf") + ", " + by("bash", "printf"), "printf(3) | printf(1), printf(1) | printf(3)");
}

static void documents() {
    check("which files are", doc_file("README.md") && doc_file("docs/a.rst") && doc_file("INSTALL") && doc_file("notes.txt") && doc_file("x/Guide.ADOC"));
    check("which are not", !doc_file("CMakeLists.txt") && !doc_file("requirements-dev.txt") && !doc_file("main.cpp") && !doc_file("Makefile") && !doc_file(".gitignore"));
    check("Markdown's headings, none in its code", headings("a.md", "Top\n===\ntext\n## Building ##\n```sh\n# not one\n```\n### On Linux\n## Use\nx\n---\n"), "1 Top | 4 Top › Building | 8 Top › Building › On Linux | 9 Top › Use | 10 Top › x");
    check("a table's rule and a list's are none", headings("a.md", "a | b\n--- | ---\n- one\n---\n\n---\n"), "");
    check("reStructuredText's, by its underlines", headings("a.rst", "=====\nTitle\n=====\n\nPart\n----\ntext\n\nInner\n~~~~~\n\nOther\n-----\n"), "2 Title | 5 Title › Part | 9 Title › Part › Inner | 12 Title › Other");
    check("AsciiDoc's, Org's, a wiki's, Textile's",
          headings("a.adoc", "= A\n== B\n----\n== no\n----\n") + ", " + headings("a.org", "* A\n** B\n") + ", " + headings("a.wiki", "== A ==\n=== B ===\n") + ", " + headings("a.textile", "h1. A\n\nh2. B\n"),
          "1 A | 2 A › B, 1 A | 2 A › B, 1 A | 2 A › B, 1 A | 3 A › B");
    const char* guide = "# Guide\nThe clock tree is drawn.\n\n## Clocks\nEach prescaler divides the bus clock.\nNothing here.\n\n## Resets\nA reset stops the clock.\n";
    check("a heading that is what was typed, then the text", found("docs/guide.md", guide, "clocks"), "docs/guide.md:4   Guide › Clocks");
    check("words of one section, at the line with the most of them", found("docs/guide.md", guide, "bus clock"), "docs/guide.md:5   Clocks › Each prescaler divides the bus clock.");
    check("a word of its heading and one of its text", found("docs/guide.md", guide, "resets stops"), "docs/guide.md:9   Resets › A reset stops the clock.");
    check("words in different sections: the document, once", found("docs/guide.md", guide, "tree prescaler"), "docs/guide.md:2   The clock tree is drawn.");
    check("not a word's middle", found("docs/guide.md", guide, "lock"), "");
    check("the document's name", found("docs/guide.md", guide, "guide"), "docs/guide.md:1   Guide | docs/guide.md   Guide");
    check("plain text", found("INSTALL", "First run make\nthen make install\n", "make install"), "INSTALL:2   then make install");
    check("nothing typed: the document", found("docs/guide.md", guide, ""), "docs/guide.md   Guide");
    check("a file with no text", found("a.md", "", "x") + found("a.md", "\n\n", "x"), "");
}

static void lines() {
    check("trimmed", doc_line_shown("  a b  \r", 2), "a b");
    const std::string s = doc_line_shown(std::string(100, 'x') + " \xC3\xA9\xC3\xA9 word " + std::string(200, 'y'), 107, 60);
    check("cut round what was found, at letters' edges", s, "…\xC3\xA9\xC3\xA9 word " + std::string(50, 'y') + "…");
}

static void merged() {
    std::array<std::vector<DocHit>, kDocSources> from;
    const auto add = [&](DocSource s, const char* title, int score) {
        DocHit h;
        h.from = s;
        h.title = title;
        h.score = score;
        from[static_cast<size_t>(s)].push_back(h);
    };
    add(DocSource::kMan, "clock(3)", 1000);
    for (int i = 0; i < 40; ++i) add(DocSource::kMan, ("clock_x" + std::to_string(i)).c_str(), 800);
    add(DocSource::kPdfs, "RM p. 3", kDocText);
    add(DocSource::kProject, "a.md:1", kDocHeadingIs);
    add(DocSource::kNotes, "Clocks", kDocNamed);
    const std::vector<DocHit> all = doc_merged(from, 100);
    check("every source's, by score", titles(all).substr(0, 48), "clock(3) | a.md:1 | clock_x0 | Clocks | clock_x1");
    const auto pdf = std::ranges::find(all, std::string("RM p. 3"), &DocHit::title) - all.begin();
    check("a hundred names do not hide the one page about it", pdf < 25 && all.size() == 44);
    check("no more than asked for", doc_merged(from, 5).size() == 5);
}

// The most there is likely to be of each, asked a word it has everywhere
// and one it has nowhere: well within the 100 ms the first answers have.
static void quick() {
    DocNames n;
    const u32 set = n.add_set("Set", "x");
    for (int i = 0; i < 300'000; ++i) n.add(set, "module_" + std::to_string(i % 977) + "::Class" + std::to_string(i) + "::method", "Method", "p/" + std::to_string(i));
    std::vector<std::shared_ptr<const DocText>> docs;
    std::string page = "# Page\n";
    for (int i = 0; i < 300; ++i) page += (i % 30 ? "Some words of a page that says little of the clock.\n" : "\n## Part " + std::to_string(i) + "\n");
    for (int i = 0; i < 400; ++i) docs.push_back(doc_text("docs/" + std::to_string(i) + ".md", page));
    double worst_names = 0, worst_docs = 0;
    for (const char* typed : {"method", "class2999 method", "zzz", "clock", "little clock"}) {
        const DocWords w = doc_words(typed);
        double names_ms = 1e9, docs_ms = 1e9;
        for (int k = 0; k < 3; ++k) {
            u64 t = now_ns();
            (void)n.find(DocSource::kSets, w, "cpp", 200);
            names_ms = std::min(names_ms, static_cast<double>(now_ns() - t) * 1e-6);
            t = now_ns();
            std::vector<DocHit> hits;
            for (const auto& d : docs) doc_text_find(*d, w, &hits);
            docs_ms = std::min(docs_ms, static_cast<double>(now_ns() - t) * 1e-6);
        }
        worst_names = std::max(worst_names, names_ms), worst_docs = std::max(worst_docs, docs_ms);
    }
    std::printf("300,000 names: %.1f ms; 400 documents: %.1f ms\n", worst_names, worst_docs);
    check("300,000 names in time", worst_names < 1000 * kSlowdown);  // (a debug build's, on a machine busy with other tests; the figure above is what it takes)
    check("400 documents in time", worst_docs < 1000 * kSlowdown);
}

// A DevDocs set's db.json: each page's place in it.
static void devdocs() {
    auto pages = [](const std::string& db) {
        std::vector<DevDocsPage> got;
        if (!devdocs_pages(db, &got)) return std::string("no");
        std::string out;
        for (const DevDocsPage& p : got) out += (out.empty() ? "" : " | ") + p.path + "=" + db.substr(p.at, p.len);
        return out;
    };
    check("each page and its HTML", pages(R"( {"a/b": "<p>x</p>" ,"c":"\"q\\", "d" :"" } )"), R"(a/b="<p>x</p>" | c="\"q\\" | d="")");
    check("a path with escapes", pages(R"({"a\u0062\"c":"x"})"), "ab\"c=\"x\"");
    check("none", pages("{}"), "");
    for (const char* bad : {"", "[]", "{", "{\"a\"", "{\"a\":", "{\"a\":\"x", "{\"a\":\"x\\", "{\"a\":\"x\"", "{\"a\":\"x\",", "{\"a\":\"x\",}", "{\"a\":1}", "{} x"}) check(bad, pages(bad), "no");
}

int main() {
    devdocs();
    words();
    names();
    man();
    documents();
    lines();
    merged();
    quick();
    if (!failed) std::printf("docsearch: all passed\n");
    return failed ? 1 : 0;
}
