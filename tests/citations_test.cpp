// Citations (bibtex.hpp, citations.hpp): BibTeX read as its tools write it,
// its mistakes said, names taken apart; citations found where they are
// text, and written in two styles with their references, each line's own
// known after; a key completed. And pictures put into a document
// (picturelink.hpp): their names and links.
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include "bibtex.hpp"
#include "citations.hpp"
#include "picturelink.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}
static void check(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

// (Markdown without its escapes: any mark of a name or a title may have one.)
static std::string plain(std::string s) {
    for (size_t i = 0; (i = s.find('\\', i)) != std::string::npos; ++i) s.erase(i, 1);
    for (size_t i = 0; (i = s.find("&#91;", i)) != std::string::npos; ++i) s.replace(i, 5, "[");
    return s;
}

static const char* const kBib = R"(% a comment, and an address: someone@example.com
@string{cacm = "Communications of the ACM"}
@article{dijkstra68,
  author = {Edsger W. Dijkstra},
  title = "Go To Statement Considered Harmful",
  journal = cacm # {},
  year = 1968, volume = 11, number = {3}, pages = {147--148},
  doi = {10.1145/362929.362947},
}
@Book{knuth84,
  AUTHOR = {Donald E. Knuth},
  Title = {The {\TeX}book},
  publisher = {Addison-Wesley},
  year = {1984}
}
@inproceedings{lattner04,
  author = {Lattner, Chris and Adve, Vikram},
  title = {{LLVM}: A Compilation Framework for Lifelong Program Analysis \& Transformation},
  booktitle = {Proc. CGO}, year = 2004, pages = {75-86}, month = mar
}
@book{aho06, author = {Aho, Alfred V. and Lam, Monica S. and Sethi, Ravi and Ullman, Jeffrey D.}, title = {Compilers: Principles, Techniques, and Tools}, edition = 2, publisher = {Pearson}, year = 2006}
@misc{goedel, author = {Kurt G{\"o}del and Ludwig van Beethoven and others}, title = {On $x_1 * y$ and *stars*}, date = {1931-05-02}, url = {https://example.org/a_b}}
@article{knuth84b, author = {Donald E. Knuth}, title = {Literate Programming}, journal = {The Computer Journal}, year = 1984}
)";

static CiteBook book(std::string_view bib = kBib) {
    CiteBook b;
    b.add("/x/refs.bib", bib_read(bib));
    return b;
}
static std::string cited(std::string_view text, BibStyle style = BibStyle::kNumbers) {
    CitedText c;
    const CiteBook b = book();
    if (!citations_write(text, b, style, &c)) return "(as it is)";
    const size_t list = c.text.find("\n## References");
    return plain(c.text.substr(0, list));
}

static void bibtex() {
    const BibFile f = bib_read(kBib);
    check("entries", std::to_string(f.entries.size()), "6");
    check("mistakes", std::to_string(f.mistakes.size()), "0");
    if (f.entries.size() < 6) return;
    const BibEntry &d = f.entries[0], &k = f.entries[1], &l = f.entries[2], &g = f.entries[4];
    check("its key", d.key, "dijkstra68");
    check("its line", std::to_string(d.line), "2");
    check("a string's name", std::string(d.field("journal")), "Communications of the ACM");
    check("a field in capitals", std::string(k.field("title")), "The TeXbook");
    check("a type in capitals", k.type, "book");
    check("an escaped mark", std::string(l.field("title")).ends_with("Analysis & Transformation"));
    check("its first name", l.authors[0].first + "|" + l.authors[0].last, "Chris|Lattner");
    check("an accent", g.authors[0].last, "G\xC3\xB6" "del");
    check("a von", g.authors[1].first + "|" + g.authors[1].von + "|" + g.authors[1].last, "Ludwig|van|Beethoven");
    check("and others", g.more_authors);
    check("a date's year", g.year(), "1931");
    check("a doi's address", d.url(), "https://doi.org/10.1145/362929.362947");
    check("a line of it", bib_line(k), "Knuth 1984, The TeXbook");
    check("one name", bib_short_names(k), "Knuth");
    check("two names", bib_short_names(l), "Lattner & Adve");
    check("more names", bib_short_names(f.entries[3]), "Aho et al.");
    check("accents", bib_plain("\\'{e} \\c{c} \\v{S} {\\o} \\\"{\\i} \\~n 1--2 ``q''"), "\xC3\xA9 \xC3\xA7 \xC5\xA0 \xC3\xB8 \xC3\xAF \xC3\xB1 1\xE2\x80\x93" "2 \xE2\x80\x9Cq\xE2\x80\x9D");
    const std::string numbers = plain(bib_reference(d, BibStyle::kNumbers)), names = plain(bib_reference(d, BibStyle::kAuthorYear));
    check("IEEE", numbers.find("E. W. Dijkstra") == 0 && numbers.contains("*Communications of the ACM*") && numbers.contains("(<https://doi.org/10.1145/362929.362947>)"));
    check("APA", names.find("Dijkstra, E. W. (1968") == 0);
    check("math in a title stays", bib_reference(g, BibStyle::kNumbers).contains("$x_1 * y$"));
    check("stars in a title are stars", bib_reference(g, BibStyle::kNumbers).contains("\\*stars\\*"));

    const BibFile bad = bib_read("@book{a, title = {x}\n@book{b, title = {y}}\n\n@book{c title = {z}}\n@book{d, title = {w}}");
    std::string keys;
    for (const BibEntry& e : bad.entries) keys += e.key + " ";
    check("the entries after a mistake", keys.ends_with("d "));
    check("a mistake's line", !bad.mistakes.empty() && bad.mistakes[0].line == 0);
    check("nothing", bib_read("").entries.empty());
}

static void found() {
    const auto keys = [](std::string_view text) {
        std::string out;
        for (const Citation& c : citations_find(text)) {
            out += c.in_text ? "(" : "[";
            for (const CiteItem& i : c.items) out += (i.prefix.empty() ? "" : i.prefix + "<") + (i.no_names ? "-" : "") + i.key + (i.suffix.empty() ? "" : ">" + i.suffix) + ";";
            out += c.in_text ? ")" : "]";
        }
        return out;
    };
    check("one", keys("As said [@knuth84]."), "[knuth84;]");
    check("several, with what is about them", keys("[see @a, p. 3; -@b]"), "[see<a>p. 3;-b;]");
    check("in a sentence", keys("@a says, and @b [p. 2] too. @c."), "(a;)(b>p. 2;)(c;)");
    check("in braces", keys("@{https://x.org/a.b}, [@{a b}]"), "(https://x.org/a.b;)[a b;]");
    check("an address is none", keys("me@example.com and <me@example.com>"), "");
    check("nor code", keys("`@a` and\n\n```\n@b\n```\n\n    @c\n"), "");
    check("nor math", keys("$x@a$"), "");
    check("nor an escaped one", keys("\\@a"), "");
    check("nor a link", keys("[@a](https://x.org)"), "");
    check("nor the front matter", keys("---\nby: '@a'\n---\n\n@b"), "(b;)");
}

static void written() {
    check("a number", cited("A [@knuth84].\n"), "A [[1]](#ref-knuth84).\n");
    check("numbers in their order", cited("[@lattner04] [@knuth84; @lattner04, p. 3]"), "[[1]](#ref-lattner04) [[2]](#ref-knuth84), [[1](#ref-lattner04), p. 3]\n");
    check("in a sentence", cited("@lattner04 wrote"), "Lattner & Adve [[1]](#ref-lattner04) wrote\n");
    check("by names", cited("A [see @lattner04, p. 3].", BibStyle::kAuthorYear), "A (see [Lattner & Adve, 2004](#ref-lattner04), p. 3).\n");
    check("the year alone", cited("Dijkstra [-@dijkstra68]", BibStyle::kAuthorYear), "Dijkstra ([1968](#ref-dijkstra68))\n");
    check("two of a year", cited("@knuth84 @knuth84b", BibStyle::kAuthorYear), "[Knuth (1984b)](#ref-knuth84) [Knuth (1984a)](#ref-knuth84b)\n");
    check("a name no file has", cited("ask @nobody"), "(as it is)");
    CitedText c;
    const CiteBook b = book();
    check("an unknown key", citations_write("[@nothere; @knuth84]\n", b, BibStyle::kNumbers, &c) && c.unknown == std::vector<std::string>{"nothere"} && plain(c.text).contains("**[nothere?]**"));

    // The list, and the lines.
    const std::string text = "# T\n\nOne [@knuth84;\n@aho06] two\n\n## References\n\n## After\nend\n";
    check("written", citations_write(text, b, BibStyle::kNumbers, &c));
    check("one list alone", c.text.find("References") == c.text.rfind("References"));
    const size_t list = c.text.find("<a id=\"ref-knuth84\">"), after = c.text.find("## After");
    check("under its own heading", list != std::string::npos && list < after && c.text.find("ref-aho06\">") < after);
    u32 line = 0;
    for (size_t i = 0; i < after; ++i) line += c.text[i] == '\n';
    check("a line after it is the source's", std::to_string(c.line_of(line)), "7");
    check("the last too", std::to_string(c.line_of(line + 1)), "8");
    u32 all = 1;
    for (const char ch : c.text) all += ch == '\n';
    check("a line for each", std::to_string(c.lines.size()), std::to_string(all));

    const FrontMatter fm = front_matter("---\ntitle: \"A: b\"\nbibliography: [a.bib, 'b.bib']\nauthor:\n  - X\n  - Y # z\n---\n");
    const auto said = [&](std::string_view k) {
        std::string s;
        if (const auto it = fm.find(k); it != fm.end())
            for (const std::string& v : it->second) s += v + ";";
        return s;
    };
    check("front matter", said("title") + said("bibliography") + said("author"), "A: b;a.bib;b.bib;X;Y;");
}

static void typed() {
    const CiteBook b = book();
    size_t from = 0, tail = 0;
    check("a key being typed", cite_typing("see [@knu", 9, &from, &tail) && from == 6 && tail == 0);
    check("in the middle of it", cite_typing("@knuth", 3, &from, &tail) && from == 1 && tail == 3);
    check("an address is not one", !cite_typing("me@exa", 6, &from, &tail));
    check("nor a word", !cite_typing("knu", 3, &from, &tail));
    const auto keys = [&](std::string_view t) {
        std::string s;
        for (const u32 k : cite_complete(b, t, 10)) s += b.entries[k].key + " ";
        return s;
    };
    check("by its start", keys("knu"), "knuth84 knuth84b ");
    check("by its names", keys("adve"), "lattner04 ");
    check("by its title", keys("harmful"), "dijkstra68 ");
}

static void pictures() {
    const auto taken = [](const std::string& n) { return n == "Lab 3-1.png" || n == "plot.png" || n == "plot-2.png"; };
    check("a name for it", picture_new_name("/n/Lab 3.md", "png", taken), "Lab 3-2.png");
    check("a copy's", picture_copy_name("/tmp/a.b.jpg", taken) + " " + picture_copy_name("/tmp/plot.png", taken), "a.b.jpg plot-3.png");
    check("inside", path_under("/n/img/a.png", "/n") + "|" + path_under("/nn/a.png", "/n") + "|" + path_under("/n", "/n"), "img/a.png||");
    check("its link", picture_link("img/my plot (2).png"), "![my plot (2)](img/my%20plot%20%282%29.png)");
    check("and back", picture_source("/n", "img/my%20plot%20%282%29.png", false), "/n/img/my plot (2).png");
    check("a file's address, with a machine's name and without", picture_source("/n", "file:///n/my%20plot.png", false) + "|" + picture_source("/n", "file://localhost/n/a.png", false), "/n/my plot.png|/n/a.png");
    check("on the web", picture_source("/n", "https://x.org/a.png", false) + "|" + picture_source("/n", "https://x.org/a.png", true), "|https://x.org/a.png");
    check("on the document's machine", picture_source("ssh://box/n", "a.png", false) + " " + picture_source("ssh://box/n", "/a.png", false), "ssh://box/n/a.png ssh://box/a.png");
    check("a list of files", uri_list_file("# copied\r\nhttps://x.org/\r\nfile:///tmp/a%20b.png\r\n"), "/tmp/a b.png");
    check("kinds", std::string(picture_kind("\x89PNG\r\n\x1a\n....")) + " " + std::string(picture_kind("\xFF\xD8\xFF\xE0")) + " " + std::string(picture_kind("RIFF....WEBPVP8 ")) + " " + std::string(picture_kind(std::string_view("II*\0", 4))) + "|" +
                        std::string(picture_kind("hello")), "png jpg webp tiff|");
}

// Any text at all is read, and what it is made into says each line's own.
static void scrambled() {
    std::mt19937 rng(7);
    const std::string seed = std::string(kBib) + "\n# T [@knuth84; see @aho06, p. 3]\n\n@lattner04 [p. 2] `@x` $a@b$ \\@ [[N@k]] @{a}\n\n## References\n";
    const CiteBook b = book();
    for (int round = 0; round < 400; ++round) {
        std::string t = seed.substr(rng() % seed.size());
        for (int k = 0; k < 12 && !t.empty(); ++k) {
            const size_t at = rng() % t.size();
            switch (rng() % 4) {
                case 0: t[at] = static_cast<char>(rng()); break;
                case 1: t.erase(at, rng() % 20); break;
                case 2: t.insert(at, 1, "@{}[]\"\\#,=\n$"[rng() % 12]); break;
                default: t.insert(at, t.substr(rng() % t.size(), rng() % 30)); break;
            }
        }
        const BibFile f = bib_read(t);
        for (const BibEntry& e : f.entries) (void)bib_reference(e, round % 2 ? BibStyle::kNumbers : BibStyle::kAuthorYear), (void)bib_line(e);
        CitedText c;
        if (!citations_write(t, b, BibStyle::kNumbers, &c)) continue;
        size_t lines = 1, of = 1;
        for (const char ch : c.text) lines += ch == '\n';
        for (const char ch : t) of += ch == '\n';
        check("scrambled: a line for each", c.lines.size() == lines);
        for (size_t k = 1; k < c.lines.size(); ++k)
            if (c.lines[k] < c.lines[k - 1] || c.lines[k] >= of) return check("scrambled: the lines go up, round " + std::to_string(round), false);
    }
}

int main() {
    bibtex();
    found();
    written();
    typed();
    pictures();
    scrambled();
    if (!failed) std::puts("citations: ok");
    return failed != 0;
}
