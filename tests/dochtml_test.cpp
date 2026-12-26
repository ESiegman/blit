// Markdown as one file of HTML (dochtml.hpp): each element closed where it
// was opened, text of any kind as text, nothing that runs or is fetched,
// links that go somewhere; and put into a page of the user's own.
//   dochtml_test [FILE]   a document with some of everything written to FILE
#include <algorithm>
#include <cstdio>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "diagram.hpp"
#include "dochtml.hpp"
#include "font.hpp"
#include "mdparse.hpp"
#include "strutil.hpp"

using namespace blit;

static int failed = 0;
static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}
static void check(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

// The first thing wrong with a page: an element not closed in its place, an
// attribute or an element that could run something or fetch it, a name twice.
static std::string wrong_with(const std::string& page) {
    static const std::set<std::string> kAlone = {"meta", "br", "hr", "img", "input", "path", "rect", "!doctype", "!--"};
    static const std::set<std::string> kNever = {"script", "iframe", "object", "embed", "link", "base", "form", "video", "audio", "button"};
    std::vector<std::string> open;
    std::set<std::string> names;
    for (size_t at = 0; (at = page.find('<', at)) != std::string::npos;) {
        const size_t end = page.find('>', at);
        if (end == std::string::npos) return "a < with no >";
        const std::string tag = page.substr(at + 1, end - at - 1);
        at = end + 1;
        const bool closing = tag.starts_with('/');
        const std::string name = str_lower(tag.starts_with("!--") ? "!--" : tag.substr(closing, tag.find_first_of(" /", closing) - closing));
        if (kNever.contains(name)) return "a <" + name + ">";
        for (size_t k = 0; (k = tag.find(' ', k)) != std::string::npos;) {  // (its attributes)
            ++k;
            const size_t eq = tag.find_first_of("= ", k);
            if (eq == std::string::npos || tag[eq] == ' ') continue;
            const size_t close = tag.find('"', eq + 2);
            if (tag[eq + 1] != '"' || close == std::string::npos) return "an attribute in <" + tag.substr(0, 80);
            const std::string key = tag.substr(k, eq - k), value = tag.substr(eq + 2, close - eq - 2);
            if (key.starts_with("on")) return "an " + key;
            if (key == "src" && !value.starts_with("data:image/")) return "fetched: " + value.substr(0, 60);
            if (key == "href" && (value.contains("script:") || value.starts_with("data:"))) return "a link to " + value;
            if (key == "id" && !names.insert(value).second) return "two of the name " + value;
            k = close;
        }
        if (kAlone.contains(name) || tag.ends_with('/')) continue;
        if (!closing) open.push_back(name);
        else if (open.empty() || open.back() != name) return "</" + name + "> in <" + (open.empty() ? "" : open.back()) + ">";
        else open.pop_back();
        if (name == "style" && !closing) at = page.find("</style>", at);
    }
    return open.empty() ? "" : "<" + open.back() + "> not closed";
}

static DocHtmlLook look() {
    static const PrintFaces faces = print_faces("");
    static DiagramFont font;
    static const bool ok = font.open(faces.regular.path, faces.regular.index, font_fallbacks());
    DocHtmlLook l;
    l.font = ok ? &font : nullptr, l.name = "Test";
    l.picture = [](const std::string& src, std::string* bytes, std::string* mime) { return *bytes = "(" + src + ")", *mime = "image/png", src != "no.png"; };
    return l;
}
static std::string body_of(std::string_view md, const DocHtmlLook& l = look()) {
    DocHtmlMade m;
    check("made", doc_html(md, l, &m));
    check(std::string(md.substr(0, 50)) + ": the page", wrong_with(m.bytes), "");
    const size_t from = m.bytes.find("<main>\n");
    if (from == std::string::npos) return m.bytes;
    return m.bytes.substr(from + 7, m.bytes.find("</main>") - from - 7);
}

static const char* const kAll =
    "---\ntitle: A \"Lab\" & more\nauthor: Test Author\ndate: 24 December 2026\n---\n\n# First\n\nText with *emphasis*, **more**, `code <b>`, ~~gone~~, ==marked==, H<sub>2</sub>O and a [link](https://example.com/?a=1&b=2)[^n].\n\n"
    "- one\n- two\n  1. in\n  2. it\n\n- [x] done\n- [ ] not\n\n> quoted\n\n> [!WARNING]\n> careful\n\n> [!definition] Group\n> A set\n\n"
    "| a | b |\n|--:|:-:|\n| 1 | `x` |\n\n```cpp\nint main() { return 1 < 2; }\n```\n\n```diff\n+a\n-b\n```\n\n```mermaid\nflowchart LR\n  A[Source] --> B{Parses?}\n```\n\n"
    "$$\n\\frac{\\sqrt{\\pi}}{2}\n$$\n\nInline $a^2$.\n\n![a cat](cat.png)\n\n<details open><summary>More</summary>\n\nhidden\n\n</details>\n\nTerm\n: what it is\n\n## Second\n\n[up](#first)\n\n[^n]: The note, with $x$.\n";

static void pieces() {
    const auto is = [](const char* md, const std::string& want) { check(md, body_of(md), want); };
    is("Hello *there*\n", "<p>Hello <em>there</em></p>\n");
    is("a < b & \"c\"\n", "<p>a &lt; b &amp; &quot;c&quot;</p>\n");
    is("# A b\n\n# A b\n", "<h1 id=\"a-b\">A b</h1>\n<h1 id=\"a-b-1\">A b</h1>\n");
    // (names as GitHub makes them: letters of any script, small; no marks)
    {
        MdSlugs names;
        std::string got;
        for (const char* title : {"Setup_guide: part 1", "\u00c9t\u00e9 \u00e0 la mer", "\u0416\u0423\u041a", "\u65e5\u672c\u8a9e", "Why\u2014\u201cnow\u201d? \U0001F680 Go", "e\u0301t"}) got += names.of(title) + "|";
        check("headings' names", got, "setup_guide-part-1|\u00e9t\u00e9-\u00e0-la-mer|\u0436\u0443\u043a|\u65e5\u672c\u8a9e|whynow--go|e\u0301t|");
    }
    is("- a\n- b\n", "<ul>\n<li>a\n</li>\n<li>b\n</li>\n</ul>\n");
    is("3. a\n", "<ol start=\"3\">\n<li>a\n</li>\n</ol>\n");
    is("- [x] a\n", "<ul>\n<li class=\"task done\"><input type=\"checkbox\" checked disabled>a\n</li>\n</ul>\n");
    is("```\na < b\n```\n", "<pre><code>a &lt; b\n</code></pre>\n");
    is("```output error run:00112233\nboom\n```\n", "<pre class=\"output\"><code><span style=\"color:#b3261e\">boom\n</span></code></pre>\n");
    is("| a |\n|--:|\n| 1 |\n", "<table>\n<thead><tr><th style=\"text-align:right\">a</th></tr></thead>\n<tbody>\n<tr><td style=\"text-align:right\">1</td></tr>\n</tbody></table>\n");
    is("![a cat](cat.png)\n", "<p class=\"alone\"><img src=\"data:image/png;base64,KGNhdC5wbmcp\" alt=\"a cat\"></p>\n");
    is("[x](javascript:alert(1)) [y](a.md)\n", "<p>x <a href=\"a.md\">y</a></p>\n");
    is("<script>alert(1)</script>\n\nx\n", "<p>x</p>\n");
    is("<div onclick=\"x()\" align=\"center\">mid <b>b</b></div>\n", "<div class=\"centre\">mid <strong>b</strong>\n</div>\n");
    is("<details><summary>More</summary>\n\nhidden\n\n</details>\n", "<details><summary>More\n</summary>\n<p>hidden</p>\n</details>\n");
    is("- <div>\n\nafter </div>\n", "<ul>\n<li><div></div>\n</li>\n</ul>\n<p>after </p>\n");
    DocHtmlMade m;
    check("some of everything", doc_html(kAll, look(), &m));
    check("nothing wrong", m.wrong.empty() ? "" : m.wrong[0], "");
    check("its page", wrong_with(m.bytes), "");
    for (const char* want : {"<title>A &quot;Lab&quot; &amp; more</title>", "<p>Test Author</p>", "<sub>2</sub>", "<mark>marked</mark>", "class=\"callout\"", "Definition: Group", "href=\"#fn-1\" id=\"fnref-1\"", "<li id=\"fn-1\">", "aria-label=\"Source, Parses?\"", "class=\"tex\"",
                             "<dt>Term</dt>", "<details open>", "<!DOCTYPE html>\n<!-- Written by blit -->\n"})
        check(want, m.bytes.contains(want));
    check("one title block fewer", !body_of(kAll, [] { DocHtmlLook l = look(); l.title = false; return l; }()).contains("Test Author"));
    check("what is wrong is said", doc_html("[a](#nowhere) ![x](no.png) $\\notacommand{$\n", look(), &m) && m.wrong.size() == 3);
}

static void pages() {
    DocHtmlLook l = look();
    l.page = "<!doctype html>\n<html><head><title>{{title}}</title><style>{{ style }}</style></head><body><h6>{{author}} {{nothing}}</h6>{{contents}}{{body}}</body></html>\n";
    l.values = {{"author", "A <b>"}};
    DocHtmlMade m;
    check("into a page", doc_html("# One\n\n### Two\n\n## Three\n\n# {{title}}\n", l, &m));
    check("that page", wrong_with(m.bytes), "");
    check("its values are text", m.bytes.contains("<h6>A &lt;b&gt; {{nothing}}</h6>"));
    check("once", m.bytes.contains(">{{title}}</h1>"));
    check("the contents", m.bytes.contains("<li><a href=\"#one\">One</a><ul><li><ul>\n<li><a href=\"#two\">Two</a></li></ul></li>\n<li><a href=\"#three\">Three</a></li></ul></li>"));
    check("blit's mark after its doctype", m.bytes.starts_with("<!doctype html>\n<!-- Written by blit -->\n"));
    check("a name with no value is said", m.wrong.size() == 1 && m.wrong[0].contains("{{nothing}}"));
    l.page = "<body>top</body>";
    check("one with no place for the text", doc_html("x\n", l, &m) && m.bytes == "<!-- Written by blit -->\n<body>top<p>x</p>\n</body>");
    l = look();
    l.header = "Left | {{page}}", l.footer = "{{page}} of {{pages}}", l.css = "h1{color:red}", l.family = "Some\"Face";
    check("round the text", doc_html("x\n", l, &m) && m.bytes.contains("<header><span>Left</span><span></span><span></span></header>") && !m.bytes.contains("<footer>") && m.bytes.contains("h1{color:red}</style>") && m.bytes.contains("\"SomeFace\","));
    l.css = "</style><b>";
    check("a style that ends itself", doc_html("x\n", l, &m) && wrong_with(m.bytes).empty() && m.wrong.size() == 1);
    std::stop_source stop;
    stop.request_stop();
    l.stop = stop.get_token();
    check("stopped", !doc_html("x", l, &m));
}

// A page in parts: what one leaves open ends with it, links go from one to
// another, each has pictures of its own, HTML is put in as it is.
static void parts() {
    DocHtmlMade m;
    std::vector<DocHtmlPart> all = {{"# One\n\n[to two](#two) <div>\n\nopen", {}, {}}, {{}, "<section>\n", {}}, {"# Two\n\n![p](p.png) a[^1]\n\n[^1]: x", {}, [](const std::string&, std::string* bytes, std::string* mime) { return *bytes = "own", *mime = "image/png", true; }}, {{}, "</section>\n", {}}, {"![p](p.png) b[^1]\n\n[^1]: y", {}, {}}};
    check("parts", doc_html_parts(all, look(), &m));
    check("nothing wrong with them", m.wrong.empty() ? "" : m.wrong[0], "");
    check("a page of them", wrong_with(m.bytes), "");
    check("a link to another's heading", m.bytes.contains("href=\"#two\"") && m.bytes.contains("id=\"two\""));
    check("its own picture", m.bytes.contains("base64,b3du\""));
    check("the look's where it has none", m.bytes.contains("base64,KHAucG5nKQ==\""));
}

// Text of any kind, cut and joined anywhere: a page whose elements are closed.
static void any_text() {
    const std::string all(kAll);
    static const char* const kBits[] = {"<div>", "</div>", "<details>", "</details>", "<td>", "</p>", "<p align=center>", "<h2>", "</h2>", "<ul><li>", "> ", "- ", "\n\n", "\n", "    ", "```\n", "<a href=\"javascript:x\">", "</a>", "<img src=x onerror=y>", "\"", "[a](\"<b>)", "&lt;", "\x01", "\xFF", "<pre>", "$", "|"};
    std::mt19937 rng(7);
    const auto below = [&](size_t n) { return static_cast<size_t>(rng() % n); };
    for (int k = 0; k < 400; ++k) {
        std::string text;
        for (size_t n = 2 + below(12); n > 0; --n) {
            const size_t from = below(all.size());
            text += below(2) ? std::string(kBits[below(std::size(kBits))]) : all.substr(from, below(120));
        }
        DocHtmlLook l = look();
        l.font = nullptr;
        DocHtmlMade m;
        doc_html(text, l, &m);
        if (const std::string w = wrong_with(m.bytes); !w.empty()) return check("text number " + std::to_string(k) + ":\n" + text, w, "");
    }
}

int main(int argc, char** argv) {
    if (argc > 1) {
        DocHtmlMade m;
        doc_html(kAll, look(), &m);
        if (FILE* f = std::fopen(argv[1], "wb")) std::fwrite(m.bytes.data(), 1, m.bytes.size(), f), std::fclose(f);
    }
    pieces();
    pages();
    parts();
    any_text();
    if (!failed) std::puts("dochtml: ok");
    return failed != 0;
}
