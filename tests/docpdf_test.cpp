// Markdown set on pages (docpdf.hpp): the PDF read back by a reader of the
// test's own, which follows its table, inflates its streams and turns its
// fonts' codes into text again. A document of twenty pages with a diagram,
// an equation, a table and five citations has every link go somewhere; and
// text of any kind comes out as a file whose every object is there.
//   docpdf_test [FILE]   the long document written to FILE
#include <zlib.h>

#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "bibtex.hpp"
#include "citations.hpp"
#include "docpdf.hpp"
#include "pngwrite.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}
static void check(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

static std::string inflated(std::string_view s) {
    std::string out;
    z_stream z{};
    if (inflateInit(&z) != Z_OK) return out;
    z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(s.data())), z.avail_in = static_cast<uInt>(s.size());
    char buf[65536];
    int r = Z_OK;
    while (r == Z_OK) {
        z.next_out = reinterpret_cast<Bytef*>(buf), z.avail_out = sizeof buf;
        r = inflate(&z, Z_NO_FLUSH);
        out.append(buf, sizeof buf - z.avail_out);
    }
    inflateEnd(&z);
    return r == Z_STREAM_END ? out : std::string("(a stream that does not inflate)");
}

struct Pdf {
    std::vector<std::string> objects;  // by number
    std::vector<int> pages;
    std::vector<std::string> text;  // of each page
    std::vector<std::string> uris;
    std::vector<int> to;       // the page each link within it goes to
    std::vector<std::string> titles;
    std::string wrong;         // the first thing that is

    static std::string after(const std::string& s, const std::string& name, size_t from = 0) {
        const size_t at = s.find(name, from);
        return at == std::string::npos ? std::string() : s.substr(at + name.size());
    }
    std::string stream(int n) const {
        const std::string& o = objects[static_cast<size_t>(n)];
        const size_t at = o.find("stream\n");
        if (at == std::string::npos) return {};
        return inflated(std::string_view(o).substr(at + 7, static_cast<size_t>(std::atoi(after(o, "/Length ").c_str()))));
    }
    explicit Pdf(const std::string& file) { read(file); }
    void read(const std::string& file) {
        const auto bad = [&](const std::string& what) {
            if (wrong.empty()) wrong = what;
        };
        if (!file.starts_with("%PDF-1.7")) return bad("no header");
        const size_t start = file.rfind("startxref\n");
        const size_t table = static_cast<size_t>(std::atoll(file.c_str() + start + 10));
        if (file.compare(table, 7, "xref\n0 ") != 0) return bad("the table is not where it is said to be");
        const int n = std::atoi(file.c_str() + table + 7);
        const size_t rows = file.find('\n', table + 5) + 1;
        objects.resize(static_cast<size_t>(n));
        for (int k = 1; k < n; ++k) {
            const size_t at = static_cast<size_t>(std::atoll(file.c_str() + rows + static_cast<size_t>(k) * 20));
            const std::string head = std::to_string(k) + " 0 obj\n";
            if (file.compare(at, head.size(), head) != 0) return bad("object " + std::to_string(k) + " is not at its place");
            objects[static_cast<size_t>(k)] = file.substr(at + head.size(), file.find("\nendobj\n", at) - at - head.size());
        }
        // Every reference is to an object there is.
        for (const std::string& o : objects) {
            const std::string dict = o.substr(0, o.find("stream\n"));
            for (size_t at = dict.find(" 0 R"); at != std::string::npos; at = dict.find(" 0 R", at + 1)) {
                size_t from = at;
                while (from > 0 && std::isdigit(static_cast<unsigned char>(dict[from - 1]))) --from;
                const int to_n = std::atoi(dict.c_str() + from);
                if (to_n < 1 || to_n >= n) return bad("a reference to nothing");
            }
        }
        const std::string kids = after(objects[2], "/Kids [");
        for (size_t at = 0; at < kids.size() && kids[at] != ']';) {
            pages.push_back(std::atoi(kids.c_str() + at));
            at = kids.find("R ", at) + 2;
        }
        std::map<int, std::map<int, std::string>> said;  // each font's codes
        for (const int p : pages) {
            const std::string& o = objects[static_cast<size_t>(p)];
            std::map<std::string, int> fonts;
            const std::string list = after(o, "/Font << ");
            for (size_t at = 0; list.compare(at, 2, "/F") == 0;) {
                const size_t sp = list.find(' ', at);
                fonts[list.substr(at, sp - at)] = std::atoi(list.c_str() + sp);
                at = list.find("R ", sp) + 2;
            }
            for (const auto& [name, f] : fonts) {
                if (said.contains(f)) continue;
                const std::string map = stream(std::atoi(after(objects[static_cast<size_t>(f)], "/ToUnicode ").c_str()));
                size_t at = map.find("beginbfchar");
                while (at != std::string::npos && (at = map.find('<', at)) != std::string::npos) {
                    const int code = static_cast<int>(std::strtol(map.c_str() + at + 1, nullptr, 16));
                    const size_t v = map.find('<', at + 1), e = map.find('>', v);
                    std::string t;
                    for (size_t i = v + 1; i + 4 <= e; i += 4) {
                        const u32 c = static_cast<u32>(std::strtoul(map.substr(i, 4).c_str(), nullptr, 16));
                        if (c < 0x80) t += static_cast<char>(c);
                        else if (c < 0x800) t += static_cast<char>(0xC0 | (c >> 6)), t += static_cast<char>(0x80 | (c & 63));
                        else t += static_cast<char>(0xE0 | (c >> 12)), t += static_cast<char>(0x80 | ((c >> 6) & 63)), t += static_cast<char>(0x80 | (c & 63));
                    }
                    said[f][code] = t;
                    at = e;
                }
            }
            const std::string ops = stream(std::atoi(after(o, "/Contents ").c_str()));
            int open = 0;
            std::string t;
            int font = 0;
            for (size_t at = 0; at < ops.size();) {
                size_t nl = ops.find('\n', at);
                if (nl == std::string::npos) nl = ops.size();
                std::string line = ops.substr(at, nl - at);
                at = nl + 1;
                open += line == "q", open -= line == "Q";
                if (line == "BT") t += " ";
                if (line.starts_with("/F")) font = fonts[line.substr(0, line.find(' '))];
                if (line.ends_with("> Tj")) {
                    const size_t lt = line.rfind('<');
                    for (size_t i = lt + 1; line[i] != '>'; i += 2) t += said[font][static_cast<int>(std::strtol(line.substr(i, 2).c_str(), nullptr, 16))];
                }
            }
            if (open) bad("q without Q on a page");
            text.push_back(t);
            const std::string annots = after(o, "/Annots [");
            for (size_t at = 0; at < annots.size() && annots[at] != ']';) {
                const std::string& l = objects[static_cast<size_t>(std::atoi(annots.c_str() + at))];
                at = annots.find("R ", at) + 2;
                if (const std::string u = after(l, "/URI ("); !u.empty()) uris.push_back(u.substr(0, u.find(')')));
                else if (const std::string d = after(l, "/Dest ["); !d.empty()) to.push_back(page_of(std::atoi(d.c_str())));
                else bad("a link to nothing");
            }
        }
        for (const std::string& o : objects)
            if (o.starts_with("<< /Title ") && o.contains("/Dest [")) {
                titles.push_back(o.substr(10, o.find(" /Parent") - 10));
                if (page_of(std::atoi(after(o, "/Dest [").c_str())) < 0) bad("a heading on no page");
            }
        if (std::atoi(after(objects[2], "/Count ").c_str()) != static_cast<int>(pages.size())) bad("the pages are miscounted");
    }
    int page_of(int object) const {
        for (size_t k = 0; k < pages.size(); ++k)
            if (pages[k] == object) return static_cast<int>(k);
        return -1;
    }
    std::string all() const {
        std::string s;
        for (const std::string& t : text) s += t + "\n";
        return s;
    }
};

static DocPdfLook look() {
    static const PrintFaces faces = print_faces("");
    static const FontFile code = [] {
        Font f;
        std::string err;
        if (!f.init({}, &err)) std::printf("no code font: %s\n", err.c_str());
        return FontFile{f.path(), f.index()};
    }();
    DocPdfLook l;
    l.faces = faces, l.code = code;
    l.fallbacks = font_fallbacks();
    return l;
}

static DocPdfMade made(std::string_view text, const DocPdfLook& l = look()) {
    DocPdfMade m;
    check("set", doc_pdf(text, l, &m));
    return m;
}

static const char* const kBib = R"(
@article{dijkstra68, author = {Edsger W. Dijkstra}, title = {Go To Statement Considered Harmful}, journal = {Communications of the ACM}, year = 1968, doi = {10.1145/362929.362947}}
@book{knuth84, author = {Donald E. Knuth}, title = {The {\TeX}book}, publisher = {Addison-Wesley}, year = 1984}
@inproceedings{lattner04, author = {Lattner, Chris and Adve, Vikram}, title = {{LLVM}: A Compilation Framework}, booktitle = {Proc. CGO}, year = 2004, url = {https://llvm.org/pubs/}}
@book{aho06, author = {Aho, Alfred V. and Lam, Monica S. and Sethi, Ravi and Ullman, Jeffrey D.}, title = {Compilers}, publisher = {Pearson}, year = 2006}
@misc{goedel, author = {Kurt G{\"o}del}, title = {Incompleteness}, year = 1931}
)";

// The twenty pages: what "done when" asks for.
static std::string long_document() {
    std::string t = "---\ntitle: A Compiler's Middle End\nauthor: Test Author\ndate: 22 December 2026\n---\n\n"
                    "Compilers are old [@aho06], and jumps are older [@dijkstra68]. See [the last chapter](#chapter-18-the-end).\n\n"
                    "```mermaid\nflowchart LR\n  A[Source] --> B{Parses?}\n  B -- yes --> C[IR]\n  B -- no --> D[A message]\n```\n\n"
                    "$$\n\\int_0^\\infty e^{-x^2}\\,dx = \\frac{\\sqrt{\\pi}}{2}\n$$\n\n"
                    "| Pass | Time (ms) | What it does |\n| :-- | --: | :-- |\n| mem2reg | 12 | Puts variables in registers |\n| gvn | 31 | Finds values computed twice |\n\n"
                    "Inline math $a^2 + b^2$ too[^1], as @knuth84 set it.\n\n[^1]: A note at the end.\n\n";
    for (int c = 1; c <= 18; ++c) {
        t += "# Chapter " + std::to_string(c) + (c == 18 ? ": The end" : ": Something") + "\n\n";
        for (int p = 0; p < 4; ++p) {
            t += "Paragraph " + std::to_string(p) + " of it. ";
            for (int s = 0; s < 9; ++s) t += "The optimizer rewrites a value where it is used, and says nothing of it to whoever reads the result. ";
            t += "\n\n";
        }
        if (c == 9) t += "LLVM [@lattner04, sec. 2] is one, and there are limits [@goedel].\n\n";
        t += "- first\n- second\n  1. inner\n\n> quoted\n\n```cpp\nint main() { return " + std::to_string(c) + "; }\n```\n\n";
    }
    return t + "# References\n";
}

static void twenty_pages(const char* save) {
    CiteBook book;
    book.add("refs.bib", bib_read(kBib));
    for (const BibStyle style : {BibStyle::kNumbers, BibStyle::kAuthorYear}) {
        CitedText c;
        check("its citations", citations_write(long_document(), book, style, &c) && c.cited == 5 && c.unknown.empty());
        const DocPdfMade m = made(c.text);
        std::string wrong;
        for (const std::string& w : m.wrong) wrong += w + "; ";
        check("nothing wrong", wrong, "");
        if (save && style == BibStyle::kNumbers) {
            if (FILE* f = std::fopen(save, "wb")) std::fwrite(m.bytes.data(), 1, m.bytes.size(), f), std::fclose(f);
        }
        const Pdf pdf(m.bytes);
        check("read back", pdf.wrong, "");
        check("twenty pages or more", pdf.pages.size() >= 20 && pdf.pages.size() < 45 && pdf.pages.size() == m.pages);
        if (pdf.text.empty()) return;
        // Six citations (five entries, one of them in the sentence), a link to a chapter, and a footnote there and back.
        // (One cut by a line's end is two.)
        check("links within it", pdf.to.size() >= 8 && pdf.to.size() <= 12);
        const int last = static_cast<int>(pdf.pages.size()) - 1;
        std::set<int> to(pdf.to.begin(), pdf.to.end());
        check("they go to pages", !to.contains(-1) && (to.contains(last) || to.contains(last - 1)) && to.contains(0));
        std::string uris;
        for (const std::string& u : pdf.uris) uris += u + " ";
        check("links to the web", uris.contains("https://doi.org/10.1145/362929.362947") && uris.contains("https://llvm.org/pubs/"));
        check("the diagram's words", pdf.text[0].contains("Source") && pdf.text[0].contains("Parses?"));
        check("the table's", pdf.all().contains("Puts variables in registers"));
        check("a formula says itself", pdf.all().contains("\xE2\x88\xAB"));
        check("a citation's text", pdf.text[0].contains(style == BibStyle::kNumbers ? "[1]" : "Aho et al., 2006"));
        check("the references", pdf.all().contains("The TeXbook") && pdf.all().contains("G\xC3\xB6" "del"));
        check("the title", pdf.text[0].contains("A Compiler's Middle End") && pdf.objects[3].contains("/Author"));
        check("a page's number", pdf.text[4].ends_with(" 5"));
        check("the outline", std::to_string(pdf.titles.size()), "19");
    }
}

static void pieces() {
    const auto text = [](std::string_view md) {
        const Pdf pdf(made(md).bytes);
        check(std::string(md.substr(0, 40)) + ": read back", pdf.wrong, "");
        std::string s = pdf.all();
        std::string out;
        for (const char c : s)
            if (c != ' ' && c != '\n') out += c;
        return out;
    };
    const auto has = [&](std::string_view md, const std::string& want) {
        const std::string t = text(md);
        if (!t.contains(want)) check(std::string(md), t, "... " + want + " ...");
    };
    has("", "1");
    has("3. three\n4. four\n", "3.three4.four");
    has("- [x] done\n- [ ] not\n", "donenot");
    has("> [!NOTE]\n> said\n", "Notesaid");
    has("> [!definition] Group\n> A set\n", "Definition:GroupAset");
    has("H<sub>2</sub>O x<sup>2</sup>", "H2Ox2");
    has("```\n\tif x\n```\n", "ifx");
    has("<details><summary>More</summary>\n\nhidden\n\n</details>\n", "Morehidden");
    has("<p align=\"center\">middle<br>two</p>\n", "middletwo");
    has("Term\n: what it is\n", "Termwhatitis");
    has("![a cat](cat.png)\n", "acat");
    has("$\\notacommand{$ x", "x");
    has("```mermaid\nflowchart LR\nA --> \n```\n", "flowchartLR");
    has("| a | b |\n|---|---|\n| one<br>two | `c` |\n", "onectwo");
    has("\xE6\xBC\xA2\xE5\xAD\x97 \xC3\xA9", "\xC3\xA9");
    const DocPdfMade m = made("[a](#nowhere) ![x](no.png)\n");
    check("what is wrong is said", std::to_string(m.wrong.size()), "2");
    check("a link to a heading", Pdf(made("[a](#caf\xC3\xA9-two)\n\n# Caf\xC3\xA9 Two\n").bytes).to.size() == 1);
    check("two headings of one name", Pdf(made("[a](#x-1)\n\n# X\n\n# X\n").bytes).to.size() == 1);

    // Tables longer than a page have their head on each; a word longer than a line is cut.
    std::string table = "| Head | n |\n|---|---|\n";
    for (int k = 0; k < 120; ++k) table += "| row " + std::to_string(k) + " | " + std::to_string(k) + " |\n";
    const Pdf long_table(made(table).bytes);
    check("a long table's pages", long_table.pages.size() >= 3);
    for (const std::string& t : long_table.text) check("its head on each", t.contains("Head"));
    check("a long word", Pdf(made(std::string(9000, 'w')).bytes).pages.size() > 1);

    // Pictures: pixels, half clear ones too, and a JPEG as it is.
    DocPdfLook l = look();
    l.picture = [](const std::string& src, DocPicture* out) {
        out->w = 40, out->h = 20;
        if (src == "a.jpg") return out->jpeg = "\xFF\xD8(the file)\xFF\xD9", true;
        out->rgba.assign(40 * 20 * 4, src == "clear.png" ? 100 : 255);
        return src != "no.png";
    };
    const DocPdfMade p = made("![a](a.jpg) ![b](b.png) ![c](clear.png) ![b](b.png)\n", l);
    check("pictures", p.wrong.empty() && Pdf(p.bytes).wrong.empty() && p.bytes.contains("(the file)") && p.bytes.contains("/DCTDecode") && p.bytes.contains("/SMask"));

    // What an export's template says of the page: its margin, over and under the text, no title block.
    DocPdfLook framed_look = look();
    framed_look.margin = 144, framed_look.header = "Draft | Lab 3", framed_look.footer = "{{page}} of {{pages}}", framed_look.title = false;
    const std::string of_two = "---\ntitle: Nowhere\n---\n" + std::string(3000, 'w') + "\n";
    const Pdf two(made(of_two, framed_look).bytes);
    check("a header and a footer", two.pages.size() > 1 && two.text[1].contains("Draft") && two.text[1].contains("Lab 3") && two.text[1].ends_with(" 2 of " + std::to_string(two.pages.size())));
    check("no title block", !two.all().contains("Nowhere") && two.objects[3].contains(" /Title <"));
    check("a wider margin takes more pages", two.pages.size() > Pdf(made(of_two).bytes).pages.size());
    const auto edge = [](const char* t) {
        std::string s;
        for (const std::string& part : doc_edge(t)) s += "[" + part + "]";
        return s;
    };
    check("a header's parts", edge("a") + edge("a|b") + edge("a | | c") + edge(""), "[][a][][a][][b][a][][c][][][]");

    float w = 0, h = 0;
    check("papers", paper_size("a4", &w, &h) && w < 600 && paper_size("letter", &w, &h) && w == 612 && !paper_size("napkin", &w, &h));
    // (noteembed.hpp's frame round a note in another.)
    const Pdf framed(made("Before\n\n> [!embed]\n> **Groups**\n>\n> - one\n\nAfter\n").bytes);
    check("a note embedded", framed.wrong + "|" + (framed.text[0].contains("Groups") && framed.text[0].contains("one") && !framed.text[0].contains("embed") ? "drawn" : framed.text[0]), "|drawn");
    std::stop_source stop;
    stop.request_stop();
    l.stop = stop.get_token();
    DocPdfMade none;
    check("stopped", !doc_pdf("x", l, &none));
}

static void jpegs() {
    const std::string soi = "\xFF\xD8", frame("\xFF\xC0\x00\x11\x08\x00\x14\x00\x28\x03\x01\x22\x00\x02\x11\x01\x03\x11\x01", 19);
    int w = 0, h = 0, c = 0;
    check("a jpeg's size", jpeg_as_is(soi + frame, &w, &h, &c) && w == 40 && h == 20 && c == 3);
    const auto exif = [&](char way) {
        std::string tiff("MM\0*\0\0\0\x08\0\x01\x01\x12\0\x03\0\0\0\x01\0\0\0\0\0\0\0\0", 26);
        tiff[19] = way;
        const std::string body = std::string("Exif\0\0", 6) + tiff;
        return soi + "\xFF\xE1" + std::string(1, '\0') + static_cast<char>(body.size() + 2) + body + frame;
    };
    check("one the right way up", jpeg_as_is(exif(1), &w, &h, &c));
    check("one turned", !jpeg_as_is(exif(6), &w, &h, &c));
    std::string four = frame;
    four[9] = 4;
    check("a printer's colours", !jpeg_as_is(soi + four, &w, &h, &c));
    for (size_t n = 0; n < exif(1).size(); ++n) (void)jpeg_as_is(exif(1).substr(0, n), &w, &h, &c);
}

static void png() {
    std::vector<u8> px(7 * 5 * 4);
    for (size_t k = 0; k < px.size(); ++k) px[k] = static_cast<u8>(k * 37);
    for (size_t k = 3; k < px.size(); k += 4) px[k] = 255;
    const std::string s = png_write(px.data(), 7, 5);
    check("a png", s.starts_with("\x89PNG\r\n\x1a\n") && s.contains("IHDR") && s.contains("IDAT") && s.contains("IEND"));
}

static void scrambled() {
    std::mt19937 rng(11);
    const std::string seed = long_document().substr(0, 2600) + "\n- [ ] t\n  > q\n\n<div align=\"center\"><h2>x</h2></div>\n\n[x][y] ![[a.png|40]]\n\n~~s~~ ==m== `c` H~2~O\n";
    for (int round = 0; round < 60; ++round) {
        std::string t = seed.substr(rng() % (seed.size() / 2));
        for (int k = 0; k < 25 && !t.empty(); ++k) {
            const size_t at = rng() % t.size();
            switch (rng() % 4) {
                case 0: t[at] = static_cast<char>(rng()); break;
                case 1: t.erase(at, rng() % 30); break;
                case 2: t.insert(at, 1, "|`*_[]()<>#$\n-> :"[rng() % 17]); break;
                default: t.insert(at, t.substr(rng() % t.size(), rng() % 60)); break;
            }
        }
        const Pdf pdf(made(t).bytes);
        if (!pdf.wrong.empty()) return check("scrambled, round " + std::to_string(round), pdf.wrong, "");
    }
}

int main(int argc, char** argv) {
    if (look().faces.regular.path.empty() && look().code.path.empty()) {
        std::puts("docpdf: no font on this system to set text in");
        return 1;
    }
    twenty_pages(argc > 1 ? argv[1] : nullptr);
    pieces();
    jpegs();
    png();
    scrambled();
    if (!failed) std::puts("docpdf: ok");
    return failed != 0;
}
