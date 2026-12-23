#pragma once
// A PDF written: pages of text, shapes, formulas and pictures, links within
// it and to the web, and an outline. What is put on a page is said in
// points from its top left, y going down; docpdf.cpp lays a document out,
// and knows nothing of PDF's objects.
//
// Text is in fonts of the document's own: each character used, as its
// outline (PDF's Type 3 fonts), whatever kind of file it came from, with
// what character it is, so that it is found and copied. A formula is a
// character of such a font too, which says itself as text.
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "diagram.hpp"
#include "mathdraw.hpp"
#include "raster.hpp"

namespace blit {

struct PdfInk {
    float r = 0, g = 0, b = 0, a = 1;
};

class PdfWriter {
public:
    PdfWriter(float w, float h) : w_(w), h_(h) {}

    // A face to write in: a font's own letters, thickened or slanted if it
    // has none for that. (The font is kept by the caller until finish.)
    u32 face(const DiagramFont& font, bool thicker = false, bool slanted = false);
    float width(u32 face, std::string_view text, float size) const;

    void page();  // a new page: what follows is on it
    size_t pages() const { return pages_.size(); }
    void to_page(size_t n) { at_ = n; }  // (one made before, gone back to: a page's number)

    void text(u32 face, std::string_view text, float x, float baseline, float size, const PdfInk& ink);
    void formula(const MathShape& shape, std::string_view said, float x, float baseline, float em, const PdfInk& ink);
    void rect(float x, float y, float w, float h, const PdfInk& ink, float round = 0);
    void drawing(const Drawing& d, u32 face, float x, float y, float scale);  // (a diagram, its text in the face it was laid out in)

    // Pictures: a JPEG as it is in its file, or pixels (picture.h's: their
    // colours multiplied by alpha), put on pages by their numbers.
    u32 jpeg(std::string bytes, int w, int h, int channels);
    u32 picture(const u8* rgba, int w, int h);
    void image(u32 picture, float x, float y, float w, float h);

    // Links: to an address, or to a place by its name; the names, each at a
    // height of the page it is on; an entry of the outline there.
    void link(float x, float y, float w, float h, std::string_view address);
    void link_to(float x, float y, float w, float h, std::string_view place);
    void place(std::string_view name, float y);
    void heading(int level, std::string_view title, float y);
    // The names linked to that no place has.
    std::vector<std::string> lost() const;

    struct About {
        std::string title, author, made;  // (made: "D:20261222183000", "" not said)
    };
    std::string finish(const About& about);

private:
    struct Page {
        std::string ops;
        std::vector<std::string> links;                      // (annotations written out)
        std::vector<std::pair<std::string, std::string>> to;  // (those to a place: its name, their box)
        std::vector<u32> alphas;
        std::vector<u32> pictures;
    };
    struct Letters {  // 255 characters of a face: a font of the file's
        struct Letter {
            std::string body, said;  // (what draws it, in thousandths of the size; the text it is)
            float advance = 0, box[4] = {};
            bool coloured = false;
        };
        std::vector<Letter> letters;
    };
    struct Face {
        const DiagramFont* font = nullptr;
        bool thicker = false, slanted = false;
        std::map<u32, std::pair<u32, u32>> codes;  // a character: which of fonts_, and its code there
        u32 open = ~0u;                            // (the one with room)
    };
    struct Place {
        size_t page = 0;
        float y = 0;
    };
    struct Heading {
        int level = 1;
        std::string title;
        Place at;
    };
    struct Picture {
        std::string bytes, mask, dict;
    };
    std::string& ops() { return pages_[at_].ops; }
    void colour(const PdfInk& ink, bool stroke);
    void outline(const RasterPath& p, float x, float y, float kx, float ky, std::string* out, float slant = 0, float* box = nullptr) const;
    std::pair<u32, u32> letter(Face& f, u32 cp, std::string_view said);

    float w_, h_;
    size_t at_ = 0;
    std::vector<Page> pages_;
    std::vector<Face> faces_;
    std::vector<Letters> fonts_;
    std::map<std::string, std::pair<u32, u32>, std::less<>> formulas_;  // (drawn the same: the same character)
    u32 formulas_open_ = ~0u;
    std::vector<Picture> pictures_;
    std::map<std::string, Place, std::less<>> places_;
    std::vector<Heading> headings_;
};

}  // namespace blit
