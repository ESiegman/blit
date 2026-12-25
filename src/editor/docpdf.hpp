#pragma once
// A Markdown document set on pages, as a PDF (docpdf.cpp): the same text
// the preview draws as cells (mdparse.hpp), here in a text face with its
// own widths, its math as TeX sets it and its diagrams as shapes, not
// pixels, so that a page is sharp at any size. Headings make the outline;
// links go to the web, and to headings, footnotes and references within
// it. Black on white whatever the theme.
//
// Citations are written out before it comes here (citations.hpp).
#include <functional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "font.hpp"
#include "markdown.hpp"

namespace blit {

// A picture of the text's, read: pixels as picture.h has them, or a JPEG
// whose bytes go in as they are (`jpeg` then, and `channels`).
struct DocPicture {
    std::vector<u8> rgba;
    std::string jpeg;
    int w = 0, h = 0;            // of the pixels, or the JPEG
    int full_w = 0, full_h = 0;  // the picture's own size, which says how large it is shown
    int channels = 3;
};

struct DocPdfLook {
    float page_w = 612, page_h = 792;  // points
    float margin = 72;                 // on every side of a page
    bool title = true;                 // the title block (title, author and date of the front matter)
    std::string header, footer = "{{page}}";  // over and under each page's text (doc_edge), {{page}} and {{pages}} filled in
    PrintFaces faces;                  // what text is set in
    FontFile code;                     // and code
    std::vector<FontFile> fallbacks;   // for characters those lack
    std::string made;                  // when: "D:20261222183000" ("" not said)
    std::function<bool(const std::string& src, DocPicture* out)> picture;
    MdCodeFn colour;  // code blocks' colours (as the preview's)
    i64 today = INT64_MIN;  // (for a Gantt chart: diagram.hpp's kDiagramNoDay)
    std::stop_token stop;
};

struct DocPdfMade {
    std::string bytes;
    size_t pages = 0;
    std::vector<std::string> wrong;  // pictures not found, diagrams and formulas with a mistake, links to nowhere: each once
};
// False: stopped, or nothing to set text in.
bool doc_pdf(std::string_view text, const DocPdfLook& look, DocPdfMade* out);

// What a header or footer says at the left, in the middle and at the right:
// "Draft | Report | {{page}}"; one part alone is in the middle, two are at
// the sides.
std::vector<std::string> doc_edge(std::string_view text);

// "letter" or "a4": a page's size in points. False: neither.
bool paper_size(std::string_view name, float* w, float* h);

// A JPEG's size, its colours (1: grey, 3) and whether it is to be shown as
// it lies. False: not a JPEG, or one that must be read into pixels first
// (turned by its camera, or in a printer's four colours).
bool jpeg_as_is(std::string_view bytes, int* w, int* h, int* channels);

}  // namespace blit
