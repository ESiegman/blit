// Markdown set on pages (docpdf.hpp). The text becomes boxes, one under
// another: a line of a paragraph, a row of a table, a picture. Each knows
// how to put itself on a page once it is known where it goes; then the
// boxes are dealt onto pages, those that must not be parted (a heading and
// what follows, a table's head and its first row) kept together.
#include "docpdf.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <memory>
#include <set>

#include "celloutput.hpp"
#include "citations.hpp"
#include "diagram.hpp"
#include "diagramlang.hpp"
#include "mathdraw.hpp"
#include "mdparse.hpp"
#include "pdfwrite.hpp"
#include "strutil.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

constexpr float kMargin = 72, kSize = 10.5f, kLeading = 1.42f, kCodeSize = 8.8f;
constexpr u32 kNever = ~0u;

constexpr PdfInk hex(u32 rgb) { return {static_cast<float>((rgb >> 16) & 255) / 255, static_cast<float>((rgb >> 8) & 255) / 255, static_cast<float>(rgb & 255) / 255, 1}; }

// The preview's inks on paper.
PdfInk ink_of(u8 ink) {
    switch (ink) {
        case kMdText: case kMdCodePlain: case kMdQuote: return hex(0x1F2328);
        case kMdHeading1: case kMdHeading2: case kMdHeading3: case kMdHeading: return hex(0x0F1720);
        case kMdCode: return hex(0x24292F);
        case kMdLink: return hex(0x0B57A4);
        case kMdMuted: case kMdEdge: case kMdCodeComment: return hex(0x636C76);
        case kMdAccent: return hex(0x0B57A4);
        case kMdBorder: return hex(0x3A6EA5);
        case kMdLabel: return hex(0x47525D);
        case kMdError: return hex(0xB3261E);
        case kMdSlice0: return hex(0x4C78A8);
        case kMdSlice1: return hex(0xD98032);
        case kMdSlice2: return hex(0x4E9A58);
        case kMdSlice3: return hex(0xA45AA8);
        case kMdCodeKeyword: return hex(0xA6266E);
        case kMdCodeString: return hex(0x0A5C36);
        case kMdCodeFunction: return hex(0x5B3BA8);
        case kMdCodeType: return hex(0x0F5E8C);
        case kMdCodeConstant: return hex(0x8A4B08);
        case kMdCodeOperator: return hex(0x47525D);
        case kMdAnsiGreen: case kMdAdded: return hex(0x1A7F37);
        case kMdAnsiYellow: return hex(0x8F5F00);
        case kMdAnsiBlue: return hex(0x0B57A4);
        case kMdAnsiMagenta: return hex(0x7D3BA8);
        case kMdAnsiCyan: return hex(0x0E7490);
        default: return hex(0x1F2328);
    }
}
constexpr PdfInk kTone = hex(0xF3F4F6), kLine = hex(0xCBD0D6), kMark = hex(0xFFF1A8), kHead = hex(0xEBEEF2);

std::string slug(std::string_view heading) {  // (as the preview finds a heading by its link)
    std::string out;
    for (const char c : heading) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || static_cast<u8>(c) >= 0x80) out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        else if (c == ' ' || c == '-') out += '-';
    }
    return out;
}

// Something in a line: a stretch of text of one look, a formula or a picture.
struct Piece {
    std::string text;
    u32 face = 0;
    float size = kSize, width = 0, up = 0;  // (up: raised by so much)
    PdfInk ink;
    u8 tone = kMdNoTone;
    bool strike = false, underline = false, space = false;
    bool faint = false;  // a picture out of date (kStalePicture)
    std::string link;
    std::shared_ptr<const MathShape> math;
    std::string said;
    u32 picture = kNever;
    float ascent = 0, descent = 0;
};
struct TextLine {
    std::vector<Piece> pieces;
    float width = 0, ascent = 0, descent = 0;
};

struct Band {  // behind a box, and through the gap over it
    float x = 0, w = 0;
    PdfInk ink;
    bool gap = true;
};
struct Box {
    float gap = 0, h = 0;
    bool keep = false;  // on the page the next one is on
    u32 table = 0;      // the table it is a row of (its head: `head`)
    bool head = false;
    std::vector<Band> bands;
    std::vector<std::function<void(PdfWriter&, float top)>> draw;
    std::vector<std::string> places;
    int level = 0;
    std::string title;
};

class Setter {
public:
    Setter(const DocPdfLook& look, DocPdfMade* out) : look_(look), out_(*out), pdf_(look.page_w, look.page_h), right_(look.page_w - kMargin) {}

    bool open() {
        const FontFile* const files[] = {&look_.faces.regular, &look_.faces.bold, &look_.faces.italic, &look_.faces.bold_italic, &look_.code};
        if (look_.faces.regular.path.empty() && look_.code.path.empty()) return false;
        for (size_t k = 0; k < 5; ++k) {
            const bool own = !files[k]->path.empty();
            const FontFile& from = own ? *files[k] : k == 4 || look_.faces.regular.path.empty() ? (k == 4 ? look_.faces.regular : look_.code) : k == 3 && !look_.faces.bold.path.empty() ? look_.faces.bold : look_.faces.regular;
            if (!fonts_[k].open(from.path, from.index, look_.fallbacks)) return false;
            faces_[k] = pdf_.face(fonts_[k], !own && (k == 1 || (k == 3 && look_.faces.bold.path.empty())), !own && (k == 2 || k == 3));
        }
        code_bold_ = pdf_.face(fonts_[4], true, false);
        diagram_ = pdf_.face(fonts_[0], false, false);
        return true;
    }

    bool set(std::string_view text) {
        refs_.scripts_apart = true;
        title_block(front_matter(text));
        const std::vector<MdBlock> all = md_blocks(text, refs_);
        blocks(all, false);
        std::vector<const MdBlock*> notes;
        md_notes(all, notes);
        footnotes(notes);
        if (look_.stop.stop_requested()) return false;
        paginate();
        for (const std::string& l : pdf_.lost()) wrong("a link to #" + l + ", which is not in it");
        out_.pages = pdf_.pages();
        out_.bytes = pdf_.finish({title_, author_, look_.made});
        return !look_.stop.stop_requested();
    }

private:
    enum FaceOf { kRegular, kBold, kItalic, kBoldItalic, kCode };

    void wrong(std::string what) {
        if (std::ranges::find(out_.wrong, what) == out_.wrong.end()) out_.wrong.push_back(std::move(what));
    }

    // ------------------------------------------------ boxes

    void space(float gap) { gap_ = std::max(gap_, gap); }
    Box& add(Box b) {
        b.gap = std::max(b.gap, boxes_.empty() ? 0.0f : gap_);
        gap_ = 0;
        b.bands.insert(b.bands.end(), bands_.begin(), bands_.end());
        b.places.insert(b.places.end(), places_.begin(), places_.end());
        places_.clear();
        boxes_.push_back(std::move(b));
        return boxes_.back();
    }

    // ------------------------------------------------ text in lines

    struct Look {
        float size = kSize;
        PdfInk ink = ink_of(kMdText);
        bool coloured = false;  // (its own ink, whatever the spans' say)
        float leading = kLeading;
    };
    u32 face_of(const MdSpan& s) const {
        if (s.tone == kMdCodeTone) return s.style & kMdBold ? code_bold_ : faces_[kCode];
        return faces_[(s.style & kMdBold ? 1 : 0) + (s.style & kMdItalic ? 2 : 0)];
    }
    const DiagramFont& font_of(u32 face) const { return face < 5 ? fonts_[face] : face == code_bold_ ? fonts_[4] : fonts_[0]; }

    // The spans as pieces, a word or the space between two each.
    std::vector<Piece> pieces(const std::vector<MdSpan>& spans, const Look& look, float room) {
        std::vector<Piece> out;
        for (const MdSpan& s : spans) {
            if (!s.id.empty()) places_.push_back(s.id);
            if (s.link.starts_with("#fn-")) {  // (a footnote goes back to its first mark)
                std::string back = "fnref-" + s.link.substr(4);
                if (back_.insert(back).second) places_.push_back(std::move(back));
            }
            Piece p;
            p.size = look.size, p.link = s.link;
            if (s.brk) {
                p.text = "\n";
                out.push_back(std::move(p));
                continue;
            }
            const bool plain = s.ink == kMdText || s.ink == kMdQuote || (s.ink >= kMdHeading1 && s.ink <= kMdHeading);
            p.ink = plain || look.coloured ? (s.link.empty() ? look.ink : ink_of(kMdLink)) : ink_of(s.ink);
            if (!s.image.empty()) {
                if (picture_piece(s, room, &p)) {
                    out.push_back(std::move(p));
                    continue;
                }
                wrong("the picture " + s.image + " could not be read");
                p.link.clear();
                p.ink = ink_of(kMdMuted);
            }
            if (!s.tex.empty()) {
                MathShape shape;
                std::string why;
                if (math_shape(s.tex, false, &shape, &why)) {
                    const float most = room / std::max(shape.width, 0.01f);
                    p.size = std::min(look.size, most);
                    p.width = shape.width * p.size, p.ascent = shape.ascent * p.size, p.descent = shape.descent * p.size;
                    p.math = std::make_shared<const MathShape>(std::move(shape));
                    p.said = s.text;
                    out.push_back(std::move(p));
                    continue;
                }
                wrong("the formula $" + s.tex.substr(0, 60) + "$ is written as text: " + why);
            }
            p.face = face_of(s), p.tone = s.tone;
            p.strike = s.style & kMdStrike, p.underline = s.style & kMdUnderline;
            if (s.tone == kMdCodeTone) p.size *= 0.9f;
            if (s.raise) p.up = look.size * (s.raise > 0 ? 0.34f : -0.14f), p.size *= 0.7f;
            const DiagramFont& font = font_of(p.face);
            p.ascent = font.ascent(p.size) + std::max(p.up, 0.0f), p.descent = font.descent(p.size) + std::max(-p.up, 0.0f);
            // (A wide character, an ideograph, is a word: lines break between them.)
            std::string_view t = s.text;
            while (!t.empty()) {
                Piece w = p;
                size_t n = 0;
                if (t[0] == ' ' || t[0] == '\t' || t[0] == '\n') {
                    while (n < t.size() && (t[n] == ' ' || t[n] == '\t' || t[n] == '\n')) ++n;
                    w.text = " ", w.space = true;
                } else {
                    while (n < t.size() && t[n] != ' ' && t[n] != '\t' && t[n] != '\n') {
                        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(t.data()) + n, t.size() - n);
                        const bool wide = cp_width(d.cp) == 2;
                        if (wide && n > 0) break;
                        n += std::max<u32>(d.len, 1);
                        if (wide) break;
                    }
                    w.text = t.substr(0, n);
                }
                w.width = pdf_.width(w.face, w.text, w.size);
                out.push_back(std::move(w));
                t.remove_prefix(n);
            }
        }
        return out;
    }

    static bool wide_word(const Piece& p) {
        if (p.text.empty()) return false;
        return cp_width(decode_utf8(reinterpret_cast<const u8*>(p.text.data()), p.text.size()).cp) == 2;
    }

    std::vector<TextLine> lines_of(const std::vector<Piece>& all, float room) {
        std::vector<TextLine> out(1);
        const auto put = [&](Piece p) {
            TextLine& l = out.back();
            l.width += p.width;
            l.ascent = std::max(l.ascent, p.ascent), l.descent = std::max(l.descent, p.descent);
            // (Text of one look goes on as one stretch: found and copied as the words it is.)
            if (!l.pieces.empty()) {
                Piece& q = l.pieces.back();
                if (!q.math && !p.math && q.picture == kNever && p.picture == kNever && q.face == p.face && q.size == p.size && q.up == p.up && q.tone == p.tone && q.strike == p.strike && q.underline == p.underline &&
                    q.link == p.link && q.ink.r == p.ink.r && q.ink.g == p.ink.g && q.ink.b == p.ink.b) {
                    q.text += p.text, q.width += p.width, q.space = q.space && p.space;
                    return;
                }
            }
            l.pieces.push_back(std::move(p));
        };
        const auto newline = [&] {
            TextLine& l = out.back();
            while (!l.pieces.empty() && l.pieces.back().text.ends_with(' ')) {
                Piece& q = l.pieces.back();
                q.text.pop_back();
                const float w = pdf_.width(q.face, " ", q.size);
                q.width -= w, l.width -= w;
                if (q.text.empty()) l.pieces.pop_back();
            }
            out.emplace_back();
        };
        for (size_t i = 0; i < all.size();) {
            const Piece& p = all[i];
            if (p.text == "\n") {
                newline();
                ++i;
                continue;
            }
            if (p.space) {
                if (!out.back().pieces.empty()) {
                    if (out.back().width + p.width > room) newline();
                    else put(p);
                }
                ++i;
                continue;
            }
            // A word: the pieces up to the next space (a full stop after a link, a citation's bracket).
            size_t end = i + 1;
            float w = p.width;
            while (end < all.size() && !all[end].space && all[end].text != "\n" && all[end].picture == kNever && p.picture == kNever && !(wide_word(all[end - 1]) && wide_word(all[end]))) w += all[end++].width;
            if (out.back().width + w > room && !out.back().pieces.empty()) newline();
            for (; i < end; ++i) {
                if (out.back().width + all[i].width <= room + 0.01f || all[i].math || all[i].picture != kNever) {
                    if (out.back().width + all[i].width > room + 0.01f && !out.back().pieces.empty()) newline();
                    put(all[i]);
                    continue;
                }
                // Longer than a line: cut where it must be.
                std::string_view rest = all[i].text;
                while (!rest.empty()) {
                    size_t n = 0;
                    float wide = 0;
                    while (n < rest.size()) {
                        const size_t len = std::max<u32>(decode_utf8(reinterpret_cast<const u8*>(rest.data()) + n, rest.size() - n).len, 1);
                        const float one = pdf_.width(all[i].face, rest.substr(n, len), all[i].size);
                        if (out.back().width + wide + one > room && (n > 0 || !out.back().pieces.empty())) break;
                        wide += one, n += len;
                    }
                    if (n == 0) {
                        newline();
                        continue;
                    }
                    Piece part = all[i];
                    part.text = rest.substr(0, n), part.width = wide;
                    put(std::move(part));
                    rest.remove_prefix(n);
                    if (!rest.empty()) newline();
                }
            }
        }
        if (out.size() > 1 && out.back().pieces.empty()) out.pop_back();
        return out;
    }

    // A line put on the page: from x, its baseline.
    static void draw_line(PdfWriter& pdf, const TextLine& l, float x, float baseline) {
        for (const Piece& p : l.pieces) {
            const float base = baseline - p.up;
            if (p.tone == kMdCodeTone || p.tone == kMdMarkTone) pdf.rect(x - 1.2f, baseline - p.size * 0.92f, p.width + 2.4f, p.size * 1.24f, p.tone == kMdMarkTone ? kMark : kTone, p.tone == kMdMarkTone ? 0 : 2);
            if (p.math) pdf.formula(*p.math, p.said, x, base, p.size, p.ink);
            else if (p.picture != kNever) {
                pdf.image(p.picture, x, baseline - p.ascent, p.width, p.ascent);
                if (p.faint) pdf.rect(x, baseline - p.ascent, p.width, p.ascent, {1, 1, 1, 0.6f});  // (out of date)
            }
            else pdf.text(p.face, p.text, x, base, p.size, p.ink);
            if (p.strike) pdf.rect(x, base - p.size * 0.3f, p.width, 0.6f, p.ink);
            if (p.underline) pdf.rect(x, base + p.size * 0.12f, p.width, 0.6f, p.ink);
            if (!p.link.empty()) {
                const float top = baseline - std::max(p.ascent, p.size * 0.9f), h = std::max(p.ascent, p.size * 0.9f) + std::max(p.descent, p.size * 0.2f);
                if (p.link.starts_with('#')) pdf.link_to(x, top, p.width, h, p.link.substr(1));
                else pdf.link(x, top, p.width, h, p.link);
            }
            x += p.width;
        }
    }

    // How high a line is, and its baseline in that.
    static float line_height(const TextLine& l, float size, float leading, float* baseline) {
        const float usual = size * leading, up = size * leading * 0.76f;
        const float over = std::max(0.0f, l.ascent + size * 0.12f - up), under = std::max(0.0f, l.descent + size * 0.08f - (usual - up));
        *baseline = up + over;
        return usual + over + under;
    }

    // A paragraph's lines as boxes. `align` -1 left, 0 centre.
    void lines(const std::vector<TextLine>& all, const Look& look, int align = -1, bool keep = false, float first_x = 0) {
        const float room = right_ - left_;
        for (size_t k = 0; k < all.size(); ++k) {
            Box b;
            float baseline = 0;
            b.h = line_height(all[k], look.size, look.leading, &baseline);
            // (No line alone at a page's foot or head.)
            b.keep = keep || (all.size() > 1 && (k == 0 || k + 2 == all.size()));
            const float x = align == 0 ? left_ + (room - all[k].width) / 2 : left_ + (k == 0 ? -first_x : 0.0f);
            b.draw.push_back([l = all[k], x, baseline](PdfWriter& pdf, float top) { draw_line(pdf, l, x, top + baseline); });
            if (k == 0) marks(&b, baseline);
            add(std::move(b));
        }
    }
    // What stands before the first line of an item: a bullet, a number.
    void marks(Box* b, float baseline) {
        for (size_t k = 0; k < marks_.size(); ++k)  // (before its text: the order it is copied in)
            b->draw.insert(b->draw.begin() + static_cast<std::ptrdiff_t>(k), [m = marks_[k], baseline](PdfWriter& pdf, float top) { m(pdf, top + baseline); });
        marks_.clear();
    }

    std::vector<MdSpan> inline_of(std::string_view text, u8 style = 0) {
        std::vector<MdSpan> spans;
        MdSpan as;
        as.style = style;
        md_inline(text, as, refs_, spans);
        return spans;
    }

    void paragraph(const std::vector<std::string>& text, const Look& look, u8 style = 0, bool keep = false) {
        const std::vector<MdSpan> spans = inline_of(md_joined(text), style);
        // A picture alone is in the middle, with what it is under it.
        const auto shown = [](const MdSpan& s) { return !s.image.empty() || s.brk || s.text.find_first_not_of(" \t") != std::string::npos; };
        const bool alone = std::ranges::count_if(spans, shown) == 1 && std::ranges::any_of(spans, [](const MdSpan& s) { return !s.image.empty(); });
        // (An entry of the references: its lines hang under its first.)
        const bool entry = !spans.empty() && spans[0].id.starts_with("ref-");
        const float hang = entry ? 20.0f : 0.0f;
        left_ += hang;
        const std::vector<Piece> all = pieces(spans, look, right_ - left_);
        std::vector<TextLine> set;
        if (entry) {
            // (the first line begins to the left of the rest, and has that much more room)
            std::vector<Piece> led = all;
            Piece back;
            back.face = faces_[kRegular], back.size = look.size, back.width = -hang;
            led.insert(led.begin(), back);
            set = lines_of(led, right_ - left_);
            lines(set, look);
        } else {
            set = lines_of(all, right_ - left_);
            lines(set, look, alone ? 0 : -1, keep);
        }
        left_ -= hang;
    }

    // ------------------------------------------------ blocks

    void title_block(const FrontMatter& front) {
        const auto said = [&](std::string_view key) {
            std::string out;
            if (const auto it = front.find(key); it != front.end())
                for (const std::string& v : it->second) out += (out.empty() ? "" : ", ") + v;
            return out;
        };
        title_ = said("title"), author_ = said("author");
        const std::string date = said("date");
        if (title_.empty()) return;
        Look big;
        big.size = 22, big.leading = 1.25f, big.ink = ink_of(kMdHeading1);
        MdSpan s;
        s.style = kMdBold, s.text = title_;
        lines(lines_of(pieces({s}, big, right_ - left_), right_ - left_), big, 0, true);
        for (const std::string& t : {author_, date}) {
            if (t.empty()) continue;
            space(4);
            MdSpan by;
            by.text = t;
            Look quiet;
            quiet.size = 11.5f, quiet.ink = ink_of(kMdMuted);
            lines(lines_of(pieces({by}, quiet, right_ - left_), right_ - left_), quiet, 0, true);
        }
        space(22);
    }

    void blocks(const std::vector<MdBlock>& bs, bool tight) {
        const MdBlock* before = nullptr;
        for (const MdBlock& b : bs) {
            if (b.kind == MdBlock::kNote || look_.stop.stop_requested()) continue;
            if (before) space(tight ? 2.0f : 7.5f);
            block(b, tight);
            before = &b;
        }
    }

    Look body() const {
        Look l;
        l.ink = ink_;
        return l;
    }

    void heading(int level, const std::vector<std::string>& text) {
        static constexpr float kSizes[] = {19, 15, 12.5f, 11, 10.5f, 10.5f}, kOver[] = {22, 18, 14, 12, 11, 11};
        const size_t k = static_cast<size_t>(std::clamp(level, 1, 6) - 1);
        Look l;
        l.size = kSizes[k], l.leading = 1.28f, l.ink = level == 6 ? ink_of(kMdMuted) : ink_of(kMdHeading1);
        space(kOver[k]);
        const size_t first = boxes_.size();
        paragraph(text, l, kMdBold, true);
        if (boxes_.size() == first) return;
        std::string title;
        for (const MdSpan& s : inline_of(md_joined(text))) title += s.brk ? " " : s.text;
        Box& b = boxes_[first];
        b.level = std::max(level, 1), b.title = title;
        std::string name = slug(title);
        if (const int n = slugs_[name]++; n > 0) name += "-" + std::to_string(n);  // (GitHub's: a second one is name-1)
        b.places.push_back(name);
        if (level <= 2) {  // a line under the top two
            Box rule;
            rule.gap = 3, rule.h = 1, rule.keep = true;
            const float x = left_, w = right_ - left_;
            rule.draw.push_back([x, w, level](PdfWriter& pdf, float top) { pdf.rect(x, top, w, level == 1 ? 0.9f : 0.5f, kLine); });
            add(std::move(rule));
        }
        space(7);
        after_heading_ = true;
    }

    void block(const MdBlock& b, bool tight) {
        if (after_heading_) after_heading_ = false, gap_ = 7;
        switch (b.kind) {
            case MdBlock::kPara: paragraph(b.text, body()); break;
            case MdBlock::kHeading: heading(b.level, b.text); break;
            case MdBlock::kCode: code(b); break;
            case MdBlock::kQuote: quote(b); break;
            case MdBlock::kList: list(b); break;
            case MdBlock::kItem: blocks(b.kids, tight); break;
            case MdBlock::kTable: table(b); break;
            case MdBlock::kRule: rule(); break;
            case MdBlock::kHtml: html(b); break;
            case MdBlock::kNote: break;
            case MdBlock::kMath: math(b); break;
            case MdBlock::kTerm:
                paragraph(b.text, body(), kMdBold, true);
                for (size_t k = 0; k < b.kids.size(); ++k) {
                    space(2);
                    left_ += 18;
                    if (b.kids.size() > 1) mark(std::to_string(k + 1) + ".", 14, ink_of(kMdMuted));
                    blocks(b.kids[k].kids, false);
                    marks_.clear();
                    left_ -= 18;
                }
                break;
        }
    }

    void rule() {
        Box r;
        r.gap = 10, r.h = 1;
        const float x = left_, w = right_ - left_;
        r.draw.push_back([x, w](PdfWriter& pdf, float top) { pdf.rect(x, top, w, 0.6f, kLine); });
        add(std::move(r));
        space(10);
    }

    // A mark (a number) that ends `gap` before where the text starts, on its first line.
    void mark(const std::string& text, float before, const PdfInk& ink) {
        const float x = left_ - before, end = left_ - 5;
        const u32 face = faces_[kRegular];
        const float w = pdf_.width(face, text, kSize);
        marks_.push_back([=](PdfWriter& pdf, float baseline) { pdf.text(face, text, std::min(x, end - w), baseline, kSize, ink); });
    }

    void list(const MdBlock& b) {
        const int last = b.start + static_cast<int>(b.kids.size()) - 1;
        const float in = b.ordered ? std::max(18.0f, pdf_.width(faces_[kRegular], std::to_string(last) + ".", kSize) + 7) : 16.0f;
        ++lists_;
        for (size_t k = 0; k < b.kids.size(); ++k) {
            const MdBlock& item = b.kids[k];
            if (k > 0) space(b.loose ? 6.0f : 2.0f);
            left_ += in;
            const float x = left_;
            if (item.task >= 0) {
                const bool done = item.task == 1;
                marks_.push_back([x, done](PdfWriter& pdf, float baseline) {
                    const float side = 7.6f, l = x - 13, t = baseline - side + 0.4f;
                    pdf.rect(l, t, side, side, done ? ink_of(kMdAccent) : ink_of(kMdMuted), 1.4f);
                    if (!done) return pdf.rect(l + 0.8f, t + 0.8f, side - 1.6f, side - 1.6f, {1, 1, 1, 1}, 0.8f);
                    Drawing tick;
                    RasterPath p;
                    p.move_to(1.7f, 4.0f), p.line_to(3.2f, 5.5f), p.line_to(6.0f, 2.2f);
                    tick.shape(std::move(p), {}, {1, 1, 1, 1}, 1.1f, {}, RasterStroke::kRound);
                    pdf.drawing(tick, 0, l, t, 1);
                });
            } else if (b.ordered) {
                mark(std::to_string(b.start + static_cast<int>(k)) + ".", 0, ink_);
            } else {
                const int depth = lists_;
                const PdfInk ink = ink_;
                marks_.push_back([x, depth, ink](PdfWriter& pdf, float baseline) {
                    const float r = 1.7f, cx = x - 9.5f, cy = baseline - kSize * 0.27f;
                    if (depth % 3 == 0) return pdf.rect(cx - r, cy - r, 2 * r, 2 * r, ink);
                    pdf.rect(cx - r, cy - r, 2 * r, 2 * r, ink, r);
                    if (depth % 3 == 2) pdf.rect(cx - r + 0.6f, cy - r + 0.6f, 2 * r - 1.2f, 2 * r - 1.2f, {1, 1, 1, 1}, r - 0.6f);
                });
            }
            const PdfInk was = ink_;
            if (item.task == 1) ink_ = ink_of(kMdMuted);
            const size_t had = boxes_.size();
            blocks(item.kids, !b.loose);
            if (boxes_.size() == had) lines(std::vector<TextLine>(1), body());  // (one that says nothing: its mark)
            marks_.clear();
            ink_ = was;
            left_ -= in;
        }
        --lists_;
    }

    void quote(const MdBlock& b) {
        if (CellOutput of; b.level == kMdOutput && cell_output(b.info, &of)) {  // (a note's cell gave it: a line beside it, quiet if it is out of date)
            if (gap_ > 0 && !boxes_.empty()) add(Box());
            bands_.push_back({left_, 1.4f, kLine, true});
            left_ += 13;
            const PdfInk was = ink_;
            if (of.stale) ink_ = ink_of(kMdMuted);
            blocks(b.kids, false);
            ink_ = was;
            left_ -= 13;
            bands_.pop_back();
            return;
        }
        if (b.level == kMdEmbedded) {  // (a note in this one: a line beside it, its text as anywhere)
            if (gap_ > 0 && !boxes_.empty()) add(Box());
            bands_.push_back({left_, 1.4f, kLine, true});
            left_ += 13;
            blocks(b.kids, false);
            left_ -= 13;
            bands_.pop_back();
            return;
        }
        MdAlert alert = md_alert(b.level);
        std::string title = alert.title ? alert.title : "";
        std::vector<MdBlock> kids = b.kids;
        // (A note's callout: [!definition] Group, any kind.)
        if (!alert.title && !kids.empty() && kids[0].kind == MdBlock::kPara && !kids[0].text.empty())
            if (const std::string_view first = str_trim(kids[0].text[0]); first.starts_with("[!"))
                if (const size_t close = first.find(']'); close != std::string_view::npos && close > 2) {
                    title = first.substr(2, close - 2);
                    title[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(title[0])));
                    std::string_view rest = first.substr(close + 1);
                    if (rest.starts_with('-') || rest.starts_with('+')) rest.remove_prefix(1);
                    if (rest = str_trim(rest); !rest.empty()) title += ": " + std::string(rest);
                    alert.ink = kMdAnsiBlue;
                    kids[0].text.erase(kids[0].text.begin());
                    if (kids[0].text.empty()) kids.erase(kids.begin());
                }
        const bool titled = !title.empty();
        const PdfInk was = ink_;
        if (gap_ > 0 && !boxes_.empty()) {  // (the bar starts at the text, not in the gap over it)
            Box none;
            add(std::move(none));
        }
        bands_.push_back({left_, titled ? 2.6f : 2.0f, titled ? ink_of(alert.ink) : kLine, true});
        left_ += 13;
        if (!titled) ink_ = ink_of(kMdLabel);
        if (titled) {
            Look l;
            l.ink = ink_of(alert.ink), l.coloured = true;
            paragraph({title}, l, kMdBold, true);
            space(2);
        }
        blocks(kids, false);
        left_ -= 13;
        bands_.pop_back();
        ink_ = was;
    }

    void code(const MdBlock& b) {
        const std::string info = b.info.substr(0, b.info.find(' ')), kind = str_lower(info);
        if (const DiagramLanguage* language = diagram_fence(kind))
            if (diagrams(b, *language, kind)) return;
        std::string all;
        std::vector<size_t> starts;
        for (const std::string& l : b.text) starts.push_back(all.size()), all += l + "\n";
        std::vector<u8> inks;
        if (CellOutput of; cell_output(b.info, &of)) {  // (what a note's cell printed; its error; either, out of date)
            inks.assign(all.size(), of.stale ? kMdMuted : of.error ? kMdError : kMdCodePlain);
        } else if (kind == "diff" || kind == "patch") {
            for (const std::string& l : b.text) inks.insert(inks.end(), l.size() + 1, l.starts_with("@@") ? kMdAccent : l.starts_with('+') ? kMdAdded : l.starts_with('-') ? kMdError : kMdCodePlain);
        } else if (look_.colour && !info.empty() && (!look_.colour(info, all, &inks) || inks.size() != all.size())) {
            inks.clear();
        }
        const float in = 8, x = left_ + in, room = right_ - left_ - 2 * in, h = kCodeSize * 1.36f;
        const u32 face = faces_[kCode];
        const auto edge = [&](bool keep) {
            Box pad;
            pad.h = 5, pad.keep = keep;
            if (!marks_.empty()) marks(&pad, 5 + h * 0.76f);
            pad.bands.push_back({left_, right_ - left_, kTone, false});
            add(std::move(pad));
        };
        edge(true);
        struct Run {
            std::string text;
            u8 ink;
        };
        std::vector<std::vector<Run>> rows;
        for (size_t k = 0; k < b.text.size(); ++k) {
            rows.emplace_back();
            float at = 0;
            u32 col = 0;
            const std::string& l = b.text[k];
            for (size_t i = 0; i < l.size();) {
                const size_t n = l[i] == '\t' ? 1 : std::max<u32>(decode_utf8(reinterpret_cast<const u8*>(l.data()) + i, l.size() - i).len, 1);
                const std::string one = l[i] == '\t' ? std::string(4 - col % 4, ' ') : l.substr(i, n);
                const float w = pdf_.width(face, one, kCodeSize);
                if (at + w > room && at > 0) rows.emplace_back(), at = 0;
                const u8 ink = inks.empty() ? static_cast<u8>(kMdCodePlain) : inks[starts[k] + i];
                if (rows.back().empty() || rows.back().back().ink != ink) rows.back().push_back({"", ink});
                rows.back().back().text += one;
                at += w, col += static_cast<u32>(l[i] == '\t' ? one.size() : 1), i += n;
            }
        }
        for (size_t k = 0; k < rows.size(); ++k) {
            Box r;
            r.h = h;
            r.keep = k == 0 || k + 2 >= rows.size();  // (and the last with the edge under it)
            r.bands.push_back({left_, right_ - left_, kTone, false});
            r.draw.push_back([row = std::move(rows[k]), x, face, h](PdfWriter& pdf, float top) {
                float at = x;
                for (const Run& run : row) {
                    pdf.text(face, run.text, at, top + h * 0.76f, kCodeSize, ink_of(run.ink));
                    at += pdf.width(face, run.text, kCodeSize);
                }
            });
            add(std::move(r));
        }
        edge(false);
        space(9);
    }

    // The diagrams of a source, drawn; false: none could be (its text is shown).
    bool diagrams(const MdBlock& b, const DiagramLanguage& language, const std::string& kind) {
        std::string src;
        for (const std::string& l : b.text) src += l + "\n";
        DiagramStyle st;
        st.font = &fonts_[kRegular];
        st.size = 9.5f;
        st.room = right_ - left_;
        for (u32 k = 0; k < kMdInkCount; ++k) {
            const PdfInk c = ink_of(static_cast<u8>(k));
            st.palette.ink[k][0] = c.r, st.palette.ink[k][1] = c.g, st.palette.ink[k][2] = c.b;
        }
        std::fill_n(st.palette.bg, 3, 1.0f);
        st.stop = look_.stop;
        st.today = look_.today;
        bool drawn = false;
        const std::vector<DiagramSaid> all = language.read(src);
        for (const DiagramSaid& d : all) {
            auto made = std::make_shared<Drawing>();
            std::string why = d.why;
            if (d.mermaid.empty() || diagram_make(d.mermaid, st, made.get(), &why) != kDiagramDrawn || made->w <= 0 || made->h <= 0) {
                wrong(kind + ": " + (d.mermaid.empty() ? why : diagram_mistake(d.mermaid, d.lines, why)));
                continue;
            }
            if (drawn) space(10);
            drawn = true;
            const float room = right_ - left_, scale = std::min({1.0f, room / made->w, (look_.page_h - 2 * kMargin) * 0.94f / made->h});
            if (all.size() > 1 && !d.name.empty()) {
                Look quiet;
                quiet.ink = ink_of(kMdMuted), quiet.size = 9.5f;
                lines(lines_of(pieces({[&] { MdSpan s; s.text = d.name; return s; }()}, quiet, room), room), quiet, 0, true);
            }
            Box pic;
            pic.gap = 4, pic.h = made->h * scale;
            const float x = left_ + (room - made->w * scale) / 2;
            pic.draw.push_back([this, made, x, scale](PdfWriter& pdf, float top) { pdf.drawing(*made, diagram_, x, top, scale); });
            if (!marks_.empty()) marks(&pic, kSize);
            add(std::move(pic));
            for (const std::string& left : d.left_out) wrong(kind + ": " + left);
        }
        if (drawn) space(10);
        return drawn;
    }

    void math(const MdBlock& b) {
        std::string tex;
        for (const std::string& l : b.text) tex += l + "\n";
        MathShape shape;
        std::string why;
        if (!math_shape(tex, true, &shape, &why)) {
            wrong("the formula $$" + std::string(str_trim(tex)).substr(0, 60) + "$$ is written as text: " + why);
            MdSpan s;
            s.text = md_math_text(tex), s.style = kMdItalic;
            lines(lines_of(pieces({s}, body(), right_ - left_), right_ - left_), body(), 0);
            return;
        }
        const float room = right_ - left_, size = std::min({kSize * 1.05f, room / std::max(shape.width, 0.01f), (look_.page_h - 2 * kMargin) * 0.94f / std::max(shape.ascent + shape.descent, 0.01f)});
        Box m;
        m.gap = 3, m.h = (shape.ascent + shape.descent) * size + 2;
        const float x = left_ + (room - shape.width * size) / 2, up = shape.ascent * size + 1;
        if (!marks_.empty()) marks(&m, up);
        m.draw.push_back([shape = std::make_shared<const MathShape>(std::move(shape)), said = md_math_text(tex), x, up, size, ink = ink_](PdfWriter& pdf, float top) { pdf.formula(*shape, said, x, top + up, size, ink); });
        add(std::move(m));
        space(10);
    }

    void table(const MdBlock& b) {
        const size_t cols = b.align.size();
        constexpr float kPad = 5.5f, kSmall = 9.6f;
        Look l = body();
        l.size = kSmall, l.leading = 1.34f;
        std::vector<std::vector<std::vector<Piece>>> cells(b.table.size());
        std::vector<float> want(cols, 8), least(cols, 8);
        const float all_room = right_ - left_;
        for (size_t r = 0; r < b.table.size(); ++r) {
            cells[r].resize(cols);
            for (size_t c = 0; c < cols; ++c) {
                cells[r][c] = pieces(inline_of(c < b.table[r].size() ? b.table[r][c] : std::string(), r == 0 ? kMdBold : 0), l, all_room - 2 * kPad);
                float line = 0, word = 0;
                for (const Piece& p : cells[r][c]) {
                    if (p.text == "\n") line = word = 0;
                    else if (p.space) word = 0, line += p.width;
                    else word += p.width, line += p.width;
                    want[c] = std::max(want[c], line), least[c] = std::max(least[c], word);
                }
            }
        }
        // As wide as each would be; when that is too much, each its longest
        // word and a share of the rest by what more it would take.
        const float room = all_room - 2 * kPad * static_cast<float>(cols);
        const auto sum = [](const std::vector<float>& v) {
            float t = 0;
            for (const float x : v) t += x;
            return t;
        };
        std::vector<float> w = want;
        if (sum(want) > room) {
            for (float& x : least) x = std::min(x, room * 0.6f);
            const float low = sum(least), more = sum(want) - low;
            for (size_t c = 0; c < cols; ++c) w[c] = low >= room ? least[c] * room / low : least[c] + (room - low) * (want[c] - least[c]) / std::max(more, 0.01f);
        }
        const float width = sum(w) + 2 * kPad * static_cast<float>(cols), x0 = left_;
        const u32 id = ++tables_;
        for (size_t r = 0; r < cells.size(); ++r) {
            std::vector<std::vector<TextLine>> set(cols);
            size_t tall = 1;
            for (size_t c = 0; c < cols; ++c) set[c] = lines_of(cells[r][c], w[c] + 0.05f), tall = std::max(tall, set[c].size());
            for (size_t k = 0; k < tall; ++k) {  // (a box a line, so that a row longer than a page can go on)
                Box row;
                float base = 0;
                TextLine highest;
                for (size_t c = 0; c < cols; ++c)
                    if (k < set[c].size()) highest.ascent = std::max(highest.ascent, set[c][k].ascent), highest.descent = std::max(highest.descent, set[c][k].descent);
                row.h = line_height(highest, l.size, l.leading, &base);
                const float over = k == 0 ? 3.0f : 0.0f, under = k + 1 == tall ? 3.0f : 0.0f;
                row.h += over + under;
                base += over;
                row.table = id, row.head = r == 0;
                row.keep = r == 0 ? r + 1 < cells.size() || k + 1 < tall : k + 1 < tall && (tall < 12 || k == 0 || k + 2 >= tall);
                const bool last = k + 1 == tall, top_line = r == 0 && k == 0, head = r == 0;
                const float h = row.h;
                row.draw.push_back([=](PdfWriter& pdf, float top) {
                    if (head) pdf.rect(x0, top, width, h, kHead);
                    if (top_line) pdf.rect(x0, top, width, 0.7f, kLine);
                    if (last) pdf.rect(x0, top + h - 0.35f, width, head ? 0.9f : 0.5f, kLine);
                    float x = x0;
                    for (size_t c = 0; c <= cols; ++c) {
                        pdf.rect(x - 0.25f, top, 0.5f, h, kLine);
                        if (c < cols) x += w[c] + 2 * kPad;
                    }
                });
                float x = x0 + kPad;
                for (size_t c = 0; c < cols; ++c) {
                    if (k < set[c].size()) {
                        const float spare = std::max(0.0f, w[c] - set[c][k].width), at = x + (b.align[c] == 1 ? spare : b.align[c] == 0 ? spare / 2 : 0);
                        row.draw.push_back([line = std::move(set[c][k]), at, base](PdfWriter& pdf, float top) { draw_line(pdf, line, at, top + base); });
                    }
                    x += w[c] + 2 * kPad;
                }
                if (!marks_.empty()) marks(&row, base);
                add(std::move(row));
            }
        }
        space(10);
    }

    // HTML in blocks: as the preview has it, its text without the tags, its
    // pictures, headings, rules, and what is in the middle there.
    void html(const MdBlock& b) {
        std::string all;
        for (const std::string& l : b.text) all += l + "\n";
        for (const auto& [open, close] : {std::pair<std::string_view, std::string_view>{"<!--", "-->"}, {"<script", "</script>"}, {"<style", "</style>"}})
            for (size_t c; (c = str_lower(all).find(open)) != std::string::npos;) {
                const size_t e = str_lower(all).find(close, c);
                all.erase(c, e == std::string::npos ? std::string::npos : e + close.size() - c);
            }
        int level = 0;
        bool centre = false, bold = false;
        std::string text;
        const auto flush = [&] {
            const std::string t(str_trim(text));
            text.clear();
            if (t.empty()) return;
            if (level) return heading(level, {t});
            const std::vector<MdSpan> spans = inline_of(t, bold ? kMdBold : 0);
            lines(lines_of(pieces(spans, body(), right_ - left_), right_ - left_), body(), centre ? 0 : -1, bold);
            space(5);
        };
        for (size_t i = 0; i < all.size();) {
            const size_t gt = all[i] == '<' ? all.find('>', i) : std::string::npos;
            if (gt == std::string::npos) {
                text += all[i] == '\n' ? ' ' : all[i];
                ++i;
                continue;
            }
            const std::string_view tag = std::string_view(all).substr(i + 1, gt - i - 1);
            const bool closing = tag.starts_with('/');
            size_t e = closing ? 1 : 0;
            while (e < tag.size() && std::isalnum(static_cast<unsigned char>(tag[e]))) ++e;
            const std::string name = str_lower(tag.substr(closing ? 1 : 0, e - (closing ? 1 : 0)));
            const bool head = name.size() == 2 && name[0] == 'h' && name[1] >= '1' && name[1] <= '6';
            static constexpr std::string_view kBreaks[] = {"p", "div", "center", "details", "summary", "hr", "table", "tr", "ul", "ol", "li", "dl", "dt", "dd", "section", "article", "header", "footer", "figure", "figcaption", "blockquote", "pre"};
            if (head || std::ranges::find(kBreaks, name) != std::end(kBreaks)) {
                flush();
                if (head) level = closing ? 0 : name[1] - '0';
                if (name == "summary") bold = !closing;
                if (name == "center") centre = !closing;
                else if (name == "p" || name == "div" || head) centre = !closing && str_lower(md_attribute(tag, "align")) == "center";
                if (name == "hr") rule();
                if (!closing)
                    if (const std::string id = md_attribute(tag, "id"); !id.empty()) places_.push_back(id);
            } else if (name == "td" || name == "th") {
                text += closing ? "  " : "";
            } else {
                text += all.substr(i, gt + 1 - i);
            }
            i = gt + 1;
        }
        flush();
    }

    void footnotes(const std::vector<const MdBlock*>& defs) {
        std::map<std::string, const MdBlock*> by_label;
        for (const MdBlock* b : defs) by_label.emplace(b->info, b);
        if (by_label.empty() || refs_.noted.empty()) return;
        Box r;
        r.gap = 20, r.h = 6, r.keep = true;
        const float x = left_;
        r.draw.push_back([x](PdfWriter& pdf, float top) { pdf.rect(x, top, 110, 0.6f, kLine); });
        add(std::move(r));
        for (size_t done = 0; done < refs_.noted.size(); ++done) {  // (a note's text can refer to another)
            const std::string n = std::to_string(done + 1);
            space(4);
            left_ += 18;
            places_.push_back("fn-" + n);
            const u32 face = faces_[kRegular];
            const float at = left_, w = pdf_.width(face, n + ".", kSize);
            marks_.push_back([=](PdfWriter& pdf, float baseline) {  // (its number goes back to where it is referred to)
                pdf.text(face, n + ".", at - 6 - w, baseline, kSize, ink_of(kMdLink));
                pdf.link_to(at - 6 - w, baseline - kSize, w, kSize * 1.25f, "fnref-" + n);
            });
            const auto it = by_label.find(refs_.noted[done]);
            const size_t had = boxes_.size();
            if (it != by_label.end()) blocks(it->second->kids, false);
            if (boxes_.size() == had) lines(std::vector<TextLine>(1), body());
            marks_.clear();
            left_ -= 18;
        }
    }

    // ------------------------------------------------ pictures

    bool picture_piece(const MdSpan& s, float room, Piece* p) {
        auto [it, fresh] = pictures_.try_emplace(s.image);
        if (fresh && look_.picture && !look_.stop.stop_requested()) {
            DocPicture pic;
            if (look_.picture(s.image, &pic) && pic.w > 0 && pic.h > 0) {
                it->second.full_w = pic.full_w ? pic.full_w : pic.w, it->second.full_h = pic.full_h ? pic.full_h : pic.h;
                it->second.id = !pic.jpeg.empty() ? pdf_.jpeg(std::move(pic.jpeg), pic.w, pic.h, pic.channels) : pdf_.picture(pic.rgba.data(), pic.w, pic.h);
            }
        }
        const Shown& pic = it->second;
        if (pic.id == kNever) return false;
        float w = static_cast<float>(pic.full_w) * 0.75f, h = static_cast<float>(pic.full_h) * 0.75f;  // (96 to the inch, as the web has it)
        if (s.image_w && s.image_h) w = static_cast<float>(s.image_w) * 0.75f, h = static_cast<float>(s.image_h) * 0.75f;
        else if (s.image_w) h *= static_cast<float>(s.image_w) * 0.75f / w, w = static_cast<float>(s.image_w) * 0.75f;
        else if (s.image_h) w *= static_cast<float>(s.image_h) * 0.75f / h, h = static_cast<float>(s.image_h) * 0.75f;
        const float k = std::min({1.0f, room / w, (look_.page_h - 2 * kMargin) * 0.9f / h});
        p->picture = pic.id, p->width = w * k, p->ascent = h * k;
        p->faint = s.text.ends_with(kStalePicture);
        if (p->link == s.image) p->link.clear();  // (the preview's: a click opens it)
        return true;
    }

    // ------------------------------------------------ pages

    void paginate() {
        const float top = kMargin, foot = look_.page_h - kMargin;
        float y = top;
        pdf_.page();
        bool fresh = true;  // (nothing on this page yet)
        u32 on = 0;         // (the table whose rows are being put, its head on this page)
        const auto put = [&](const Box& b, bool again) {
            const float gap = fresh ? 0 : b.gap;
            for (const Band& band : b.bands) pdf_.rect(band.x, y + (band.gap ? 0 : gap), band.w, b.h + (band.gap ? gap : 0) + 0.15f, band.ink);
            y += gap;
            if (!again) {
                for (const std::string& name : b.places) pdf_.place(name, y - 8);
                if (b.level) pdf_.heading(b.level, b.title, y - 8);
            }
            for (const auto& d : b.draw) d(pdf_, y);
            y += b.h;
            if (b.h > 0) fresh = false;
        };
        for (size_t i = 0; i < boxes_.size(); ++i) {
            const Box& b = boxes_[i];
            float need = b.h + (fresh ? 0 : b.gap);
            float chain = need;
            for (size_t j = i; boxes_[j].keep && j + 1 < boxes_.size(); ++j) {
                chain += boxes_[j + 1].gap + boxes_[j + 1].h;
                if (chain > foot - top) break;
            }
            if (chain <= foot - top) need = chain;  // (more than a page together: parted after all)
            if (!fresh && y + need > foot) {
                pdf_.page();
                y = top, fresh = true;
                if (b.table && b.table == on && !b.head) {  // (the table goes on: its head again)
                    size_t h = i;
                    while (h > 0 && boxes_[h - 1].table == b.table) --h;
                    for (; h < i && boxes_[h].head; ++h) put(boxes_[h], true);
                }
            }
            put(b, false);
            on = b.table;
        }
        // The pages' numbers.
        for (size_t p = 0; p < pdf_.pages(); ++p) {
            pdf_.to_page(p);
            const std::string n = std::to_string(p + 1);
            const float w = pdf_.width(faces_[kRegular], n, 9);
            pdf_.text(faces_[kRegular], n, (look_.page_w - w) / 2, look_.page_h - kMargin * 0.55f, 9, ink_of(kMdMuted));
        }
    }

    struct Shown {
        u32 id = kNever;
        int full_w = 0, full_h = 0;
    };
    const DocPdfLook& look_;
    DocPdfMade& out_;
    DiagramFont fonts_[5];
    PdfWriter pdf_;
    u32 faces_[5] = {}, code_bold_ = 0, diagram_ = 0;
    MdRefs refs_;
    std::vector<Box> boxes_;
    std::vector<Band> bands_;
    std::vector<std::string> places_;  // (what links call the next box)
    std::vector<std::function<void(PdfWriter&, float baseline)>> marks_;
    std::set<std::string> back_;
    std::map<std::string, int> slugs_;
    std::map<std::string, Shown> pictures_;
    PdfInk ink_ = ink_of(kMdText);
    float left_ = kMargin, right_, gap_ = 0;
    int lists_ = 0;
    u32 tables_ = 0;
    bool after_heading_ = false;
    std::string title_, author_;
};

}  // namespace

bool doc_pdf(std::string_view text, const DocPdfLook& look, DocPdfMade* out) {
    *out = {};
    const auto setter = std::make_unique<Setter>(look, out);  // (large: not on a worker's stack)
    return setter->open() && setter->set(text);
}

bool paper_size(std::string_view name, float* w, float* h) {
    if (name == "letter") return *w = 612, *h = 792, true;
    if (name == "a4") return *w = 595.276f, *h = 841.89f, true;
    return false;
}

bool jpeg_as_is(std::string_view s, int* w, int* h, int* channels) {
    const auto at = [&](size_t i) { return i < s.size() ? static_cast<u32>(static_cast<u8>(s[i])) : 0u; };
    if (s.size() < 4 || at(0) != 0xFF || at(1) != 0xD8) return false;
    for (size_t i = 2; i + 4 <= s.size();) {
        if (at(i) != 0xFF) return false;
        const u32 mark = at(i + 1);
        if (mark == 0xFF) {
            ++i;
            continue;
        }
        const size_t len = at(i + 2) << 8 | at(i + 3);
        if (len < 2) return false;
        if (mark >= 0xC0 && mark <= 0xCF && mark != 0xC4 && mark != 0xC8 && mark != 0xCC) {  // the frame: its size
            *h = static_cast<int>(at(i + 5) << 8 | at(i + 6)), *w = static_cast<int>(at(i + 7) << 8 | at(i + 8)), *channels = static_cast<int>(at(i + 9));
            return *w > 0 && *h > 0 && (*channels == 1 || *channels == 3) && at(i + 4) == 8;
        }
        if (mark == 0xE1 && s.substr(i + 4, 6) == std::string_view("Exif\0\0", 6)) {  // which way up its camera was
            const size_t t = i + 10;
            const bool little = s.substr(t, 2) == "II";
            const auto two = [&](size_t k) { return little ? at(k) | at(k + 1) << 8 : at(k) << 8 | at(k + 1); };
            const size_t dir = t + (little ? two(t + 4) | two(t + 6) << 16 : two(t + 4) << 16 | two(t + 6));
            for (size_t k = 0, n = two(dir); k < n && dir + 2 + k * 12 + 12 <= i + 2 + len; ++k)
                if (two(dir + 2 + k * 12) == 0x0112 && two(dir + 2 + k * 12 + 8) > 1) return false;
        }
        if (mark == 0xDA || mark == 0xD9) return false;
        i += 2 + len;
    }
    return false;
}

}  // namespace blit
