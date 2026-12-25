// Links in documents after a move (doclinks.hpp): what Markdown and HTML
// name, code, comments and web addresses left out; and the edits, on a
// project of the test's own (a set of paths): a file renamed, a folder
// moved, the moved document's own links, and what is left alone.
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "doclinks.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string links(const std::string& text, const std::string& path) {
    std::string out;
    for (const DocLink& l : doc_links(text, path)) {
        out += (out.empty() ? "" : " ") + l.target + (l.angled ? "(<)" : "");
        if (text.substr(l.start, l.end - l.start) != l.target) out += "(!)";
    }
    return out;
}

static std::string made(const std::set<std::string>& there, const std::string& path, std::string text, const FileMoves& moves) {
    const DocLinkMove how{moves, "/p", [&](const std::string& p) { return there.contains(p); }};
    const std::vector<IncludeEdit> edits = doc_link_edits(text, path, how);
    for (auto e = edits.rbegin(); e != edits.rend(); ++e) text.replace(e->start, e->end - e->start, e->text);
    return text;
}

static void test_links() {
    check("Markdown", links("[a](a.md) ![b](img/b.png \"B\") [c](<my file.md#top>) [d](d.md?raw=true#x)\n\n[ref]: ../e.md\n", "x.md"), "a.md img/b.png my file.md(<) d.md ../e.md");
    check("not files", links("[a](https://x.y/a.md) [b](#here) [c](mailto:me@x.y) [d](//cdn/x.js) [[Note]] <https://x.y>\n", "x.md"), "");
    check("not in code or comments", links("`[a](a.md)`\n\n```html\n<img src=\"b.png\">\n[b](b.md)\n```\n\n<!-- [c](c.md) <img src=\"c.png\"> -->\n\n`<img src=\"d.png\">` [e](e.md)\n", "x.md"), "e.md");
    check("HTML in Markdown", links("<p align=\"center\"><img src=\"docs/logo.png\" width=20></p>\n\n<a href='LICENSE'>x</a> [b](b.md)\n", "README.md"), "docs/logo.png LICENSE b.md");
    check("a table", links("| a | b |\n|---|---|\n| [x](x.md) | ![y](y.png) |\n", "x.md"), "x.md y.png");
    check("HTML", links("<!-- <a href=\"no.html\"> --><link rel=x href=a.css><script src=\"b.js\">if (a<b) \"<img src='no.png'>\"</script>\n<IMG SRC = 'c.png'>"
                        "<source srcset=\"d.png 1x, e.png 2x\"><a href=\"https://x.y/z\">1 < 2</a><a href=\"f.html#g\">", "x.HTML"),
          "a.css b.js c.png d.png e.png f.html");
    check("unfinished", links("<img src=\"a.png", "x.html") + links("<a href=\"b\" <a href=\"c\">", "x.html") + links("<", "x.html") + links("[a](a.md", "x.md"), "c");
    check("no document", links("[a](a.md)", "x.cpp"), "");
    check("names", std::string(links_others("/a/README.MD") ? "y" : "n") + (links_others("a/.md") ? "y" : "n") + (links_others("a.mdl") ? "y" : "n"), "ynn");
}

static void test_edits() {
    const std::set<std::string> p = {"/p/README.md", "/p/docs/setup guide.md", "/p/docs/other.md", "/p/img/new.png", "/p/docs"};
    const FileMoves file = {{"/p/docs/install.md", "/p/docs/setup guide.md"}};
    check("a file renamed", made(p, "/p/README.md", "[a](docs/install.md#linux) [b](./docs/install.md) [c](/docs/install.md) [d](<docs/install.md>) [e](docs/other.md)", file),
          "[a](docs/setup%20guide.md#linux) [b](./docs/setup%20guide.md) [c](/docs/setup%20guide.md) [d](<docs/setup guide.md>) [e](docs/other.md)");
    check("beside it", made(p, "/p/docs/other.md", "[a](install.md) <a href=\"../docs/install.md\">x</a>", file), "[a](setup%20guide.md) <a href=\"setup%20guide.md\">x</a>");
    check("a name with %20 before", made({"/p/b.md"}, "/p/README.md", "[a](my%20file.md)", {{"/p/my file.md", "/p/b.md"}}), "[a](b.md)");
    check("a picture", made(p, "/p/README.md", "<img src=\"img/old.png\"> ![x](img/old.png?raw=true)", {{"/p/img/old.png", "/p/img/new.png"}}), "<img src=\"img/new.png\"> ![x](img/new.png?raw=true)");
    const std::set<std::string> q = {"/p/README.md", "/p/LICENSE", "/p/manual", "/p/manual/a.md", "/p/manual/b.md", "/p/manual/sub/c.md"};
    const FileMoves dir = {{"/p/docs", "/p/manual"}};
    check("a folder renamed", made(q, "/p/README.md", "[a](docs/a.md) [b](docs/) [c](docs) [d](docsify)", dir), "[a](manual/a.md) [b](manual/) [c](manual) [d](docsify)");
    check("links inside it stay", made(q, "/p/manual/a.md", "[b](b.md) [c](sub/c.md) [r](../README.md) [d](../docs/b.md)", dir), "[b](b.md) [c](sub/c.md) [r](../README.md) [d](b.md)");
    const FileMoves deeper = {{"/p/a.md", "/p/manual/sub/c.md"}};
    check("the moved document's own", made(q, "/p/manual/sub/c.md", "[r](README.md) ![l](LICENSE) [m](manual/a.md) [f](manual) [s](a.md) [gone](gone.md) [t](/README.md)", deeper),
          "[r](../../README.md) ![l](../../LICENSE) [m](../a.md) [f](..) [s](c.md) [gone](gone.md) [t](/README.md)");
    check("a file that is not there", made({}, "/p/README.md", "[a](docs/install.md)", file), "[a](docs/install.md)");
    check("another machine", made({"ssh://box/p/b.md"}, "ssh://box/p/README.md", "[a](a.md)", {{"ssh://box/p/a.md", "ssh://box/p/b.md"}}), "[a](b.md)");
    const FileMoves none = file;
    check("from / with no project", std::to_string(doc_link_edits("[c](/docs/install.md)", "/p/README.md", {none, "", [](const std::string&) { return true; }}).size()), "0");
}

int main() {
    test_links();
    test_edits();
    if (!failed) std::printf("ok\n");
    return failed ? 1 : 0;
}
