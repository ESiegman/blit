// PDFs written (pdfwrite.hpp).
#include "pdfwrite.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

#include "pngwrite.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

// A number as PDF has it: no exponent, no more digits than show.
void num(std::string* out, float v) {
    if (!std::isfinite(v)) v = 0;
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.3f", static_cast<double>(v));
    std::string_view s = buf;
    while (s.ends_with('0')) s.remove_suffix(1);
    if (s.ends_with('.')) s.remove_suffix(1);
    if (s == "-0" || s.empty()) s = "0";
    *out += s;
    *out += ' ';
}
void nums(std::string* out, std::initializer_list<float> vs) {
    for (const float v : vs) num(out, v);
}

std::string hex16(std::string_view utf8) {  // (UTF-16, big endian, in hex)
    std::string out;
    char buf[16];
    const u8* p = reinterpret_cast<const u8*>(utf8.data());
    for (size_t i = 0; i < utf8.size();) {
        const Decoded d = decode_utf8(p + i, utf8.size() - i);
        i += d.len ? d.len : 1;
        if (d.cp >= 0x10000) std::snprintf(buf, sizeof buf, "%04X%04X", 0xD800u + ((d.cp - 0x10000) >> 10), 0xDC00u + ((d.cp - 0x10000) & 0x3FF));
        else std::snprintf(buf, sizeof buf, "%04X", d.cp);
        out += buf;
    }
    return out;
}
std::string text_string(std::string_view utf8) { return "<FEFF" + hex16(utf8) + ">"; }

// An address, in PDF's brackets: what is not ASCII as %XX.
std::string address_string(std::string_view s) {
    std::string out = "(";
    char buf[8];
    for (const char c : s) {
        const u8 b = static_cast<u8>(c);
        if (b <= 0x20 || b >= 0x7F) std::snprintf(buf, sizeof buf, "%%%02X", b), out += buf;
        else if (c == '(' || c == ')' || c == '\\') out += '\\', out += c;
        else out += c;
    }
    return out + ")";
}

std::string stream(std::string_view body, const std::string& dict = {}) {
    const std::string packed = zlib_pack(body);
    return "<< /Length " + std::to_string(packed.size()) + " /Filter /FlateDecode " + dict + ">>\nstream\n" + packed + "\nendstream";
}

constexpr size_t kMostLetters = 250;

}  // namespace

u32 PdfWriter::face(const DiagramFont& font, bool thicker, bool slanted) {
    faces_.push_back({&font, thicker, slanted, {}, ~0u});
    return static_cast<u32>(faces_.size() - 1);
}

float PdfWriter::width(u32 face, std::string_view text, float size) const { return faces_[face].font->width(text, size, faces_[face].thicker); }

void PdfWriter::page() {
    pages_.emplace_back();
    at_ = pages_.size() - 1;
}

// A path's operators: at (x, y) of what is written, its points times kx and ky.
void PdfWriter::outline(const RasterPath& p, float x, float y, float kx, float ky, std::string* out, float slant, float* box) const {
    size_t at = 0;
    float px = 0, py = 0;
    const auto point = [&](size_t i, float* a, float* b) {
        *a = x + (p.pts[at + i] - p.pts[at + i + 1] * slant) * kx, *b = y + p.pts[at + i + 1] * ky;
        if (box) box[0] = std::min(box[0], *a), box[1] = std::min(box[1], *b), box[2] = std::max(box[2], *a), box[3] = std::max(box[3], *b);
    };
    for (const u8 v : p.verbs) {
        float a[6];
        switch (v) {
            case RasterPath::kMove:
            case RasterPath::kLine:
                point(0, &a[0], &a[1]);
                nums(out, {a[0], a[1]});
                *out += v == RasterPath::kMove ? "m\n" : "l\n";
                px = a[0], py = a[1], at += 2;
                break;
            case RasterPath::kQuad:  // (as a cubic: PDF has no other)
                point(0, &a[0], &a[1]), point(2, &a[2], &a[3]);
                nums(out, {px + (a[0] - px) * 2 / 3, py + (a[1] - py) * 2 / 3, a[2] + (a[0] - a[2]) * 2 / 3, a[3] + (a[1] - a[3]) * 2 / 3, a[2], a[3]});
                *out += "c\n";
                px = a[2], py = a[3], at += 4;
                break;
            case RasterPath::kCubic:
                point(0, &a[0], &a[1]), point(2, &a[2], &a[3]), point(4, &a[4], &a[5]);
                nums(out, {a[0], a[1], a[2], a[3], a[4], a[5]});
                *out += "c\n";
                px = a[4], py = a[5], at += 6;
                break;
            default: *out += "h\n"; break;
        }
    }
}

// A character's font and code, drawn into it the first time it is used.
std::pair<u32, u32> PdfWriter::letter(Face& f, u32 cp, std::string_view said) {
    if (const auto it = f.codes.find(cp); it != f.codes.end()) return it->second;
    if (f.open == ~0u || fonts_[f.open].letters.size() >= kMostLetters) f.open = static_cast<u32>(fonts_.size()), fonts_.emplace_back();
    Letters& font = fonts_[f.open];
    Letters::Letter l;
    l.said = cp == 0xFFFD ? std::string_view("\xEF\xBF\xBD") : said;  // (what is not UTF-8 says that)
    RasterPath shape;
    f.font->outline(l.said, 0, 0, 1, f.thicker, &shape);
    l.advance = f.font->width(l.said, 1000, f.thicker);
    float box[4] = {1e9f, 1e9f, -1e9f, -1e9f};
    outline(shape, 0, 0, 1000, -1000, &l.body, f.slanted ? 0.2f : 0, box);
    if (!shape.empty()) {
        l.body += "f";
        std::copy(box, box + 4, l.box);
    }
    font.letters.push_back(std::move(l));
    return f.codes[cp] = {f.open, static_cast<u32>(font.letters.size())};  // (codes are from 1)
}

void PdfWriter::colour(const PdfInk& ink, bool stroke) {
    std::string& o = ops();
    nums(&o, {ink.r, ink.g, ink.b});
    o += stroke ? "RG\n" : "rg\n";
    const u32 alpha = static_cast<u32>(std::lround(std::clamp(ink.a, 0.0f, 1.0f) * 255));
    if (alpha == 255) return;
    o += "/A" + std::to_string(alpha) + " gs\n";
    if (std::vector<u32>& a = pages_[at_].alphas; std::ranges::find(a, alpha) == a.end()) a.push_back(alpha);
}

void PdfWriter::text(u32 face, std::string_view text, float x, float baseline, float size, const PdfInk& ink) {
    if (text.empty()) return;
    Face& f = faces_[face];
    std::string& o = ops();
    o += "q\n";
    colour(ink, false);
    o += "BT\n";
    nums(&o, {x, h_ - baseline});
    o += "Td\n";
    u32 in = ~0u;
    char buf[8];
    const u8* p = reinterpret_cast<const u8*>(text.data());
    for (size_t i = 0; i < text.size();) {
        const Decoded d = decode_utf8(p + i, text.size() - i);
        const std::string_view one = text.substr(i, d.len ? d.len : 1);
        i += one.size();
        const auto [font, code] = letter(f, d.cp, one);
        if (font != in) {
            if (in != ~0u) o += "> Tj\n";
            o += "/F" + std::to_string(font) + " ";
            num(&o, size);
            o += "Tf <";
            in = font;
        }
        std::snprintf(buf, sizeof buf, "%02X", code);
        o += buf;
    }
    o += "> Tj\nET\nQ\n";
}

void PdfWriter::formula(const MathShape& shape, std::string_view said, float x, float baseline, float em, const PdfInk& ink) {
    Letters::Letter l;
    size_t most = std::min<size_t>(said.size(), 200);  // (readers have a bound for what a character is)
    while (most > 0 && most < said.size() && (static_cast<u8>(said[most]) & 0xC0) == 0x80) --most;
    l.said = most ? said.substr(0, most) : std::string_view(" ");
    l.advance = shape.width * 1000;
    l.coloured = std::ranges::any_of(shape.pieces, [](const MathShape::Piece& p) { return p.own_colour; });
    float box[4] = {1e9f, 1e9f, -1e9f, -1e9f};
    for (const MathShape::Piece& p : shape.pieces) {
        l.body += "q\n";
        if (l.coloured) {
            const float c[3] = {p.own_colour ? p.rgba[0] : ink.r, p.own_colour ? p.rgba[1] : ink.g, p.own_colour ? p.rgba[2] : ink.b};
            nums(&l.body, {c[0], c[1], c[2]}), l.body += "rg ";
            nums(&l.body, {c[0], c[1], c[2]}), l.body += "RG\n";
        }
        if (p.rule) {
            nums(&l.body, {p.box[0] * 1000, -(p.box[1] + p.box[3]) * 1000, p.box[2] * 1000, p.box[3] * 1000});
            l.body += "re f\n";
            box[0] = std::min(box[0], p.box[0] * 1000), box[2] = std::max(box[2], (p.box[0] + p.box[2]) * 1000);
            box[1] = std::min(box[1], -(p.box[1] + p.box[3]) * 1000), box[3] = std::max(box[3], -p.box[1] * 1000);
        } else {
            if (p.stroke > 0) num(&l.body, p.stroke * 1000), l.body += "w\n";
            outline(p.path, 0, 0, 1000, -1000, &l.body, 0, box);
            l.body += p.stroke > 0 ? "S\n" : "f\n";
        }
        l.body += "Q\n";
    }
    if (box[0] <= box[2]) std::copy(box, box + 4, l.box);
    const auto [it, fresh] = formulas_.try_emplace(l.said + '\0' + l.body);
    if (fresh) {
        if (formulas_open_ == ~0u || fonts_[formulas_open_].letters.size() >= kMostLetters) formulas_open_ = static_cast<u32>(fonts_.size()), fonts_.emplace_back();
        Letters& font = fonts_[formulas_open_];
        font.letters.push_back(std::move(l));
        it->second = {formulas_open_, static_cast<u32>(font.letters.size())};
    }
    std::string& o = ops();
    o += "q\n";
    colour(ink, false), colour(ink, true);
    o += "BT\n";
    nums(&o, {x, h_ - baseline});
    o += "Td\n/F" + std::to_string(it->second.first) + " ";
    num(&o, em);
    char buf[8];
    std::snprintf(buf, sizeof buf, "%02X", it->second.second);
    o += "Tf <" + std::string(buf) + "> Tj\nET\nQ\n";
}

void PdfWriter::rect(float x, float y, float w, float h, const PdfInk& ink, float round) {
    std::string& o = ops();
    o += "q\n";
    colour(ink, false);
    if (round > 0) {
        RasterPath p;
        p.rect(x, y, w, h, round);
        outline(p, 0, h_, 1, -1, &o);
        o += "f\nQ\n";
        return;
    }
    nums(&o, {x, h_ - y - h, w, h});
    o += "re f\nQ\n";
}

void PdfWriter::drawing(const Drawing& d, u32 face, float x, float y, float scale) {
    for (const DiagramItem& it : d.items) {
        const PdfInk fill{it.fill.r, it.fill.g, it.fill.b, it.fill.a}, line{it.stroke.r, it.stroke.g, it.stroke.b, it.stroke.a};
        if (it.kind == DiagramItem::kText) {
            // (Its text can turn bold or italic on the way: each stretch in a face for it.)
            bool bold = it.bold, italic = it.italic;
            float at = it.x;
            std::string part;
            const auto put = [&] {
                if (part.empty()) return;
                const Face base = faces_[face];
                u32 f = 0;
                while (f < faces_.size() && !(faces_[f].font == base.font && faces_[f].thicker == bold && faces_[f].slanted == italic)) ++f;
                if (f == faces_.size()) f = this->face(*base.font, bold, italic);
                text(f, part, x + at * scale, y + it.y * scale, it.size * scale, fill);
                at += width(f, part, it.size);
                part.clear();
            };
            for (const char c : it.text) {
                if (c == static_cast<char>(kDiagramBold)) put(), bold = !bold;
                else if (c == static_cast<char>(kDiagramItalic)) put(), italic = !italic;
                else part += c;
            }
            put();
            continue;
        }
        const bool filled = !it.fill.none(), lined = !it.stroke.none() && it.width > 0;
        const auto path = [&] { outline(it.path, x, h_ - y, scale, -scale, &ops()); };
        if (filled) {
            ops() += "q\n";
            colour(fill, false);
            path();
            ops() += "f\nQ\n";
        }
        if (lined) {
            ops() += "q\n";
            colour(line, true);
            std::string& o = ops();
            num(&o, it.width * scale);
            o += "w " + std::to_string(it.cap == RasterStroke::kButt ? 0 : it.cap == RasterStroke::kRound ? 1 : 2) + " J ";
            o += std::to_string(it.join == RasterStroke::kMiter ? 0 : it.join == RasterStroke::kRoundJoin ? 1 : 2) + " j\n";
            if (!it.dash.empty()) {
                o += "[";
                for (const float v : it.dash) num(&o, v * scale);
                o += "] 0 d\n";
            }
            path();
            ops() += "S\nQ\n";
        }
    }
}

u32 PdfWriter::jpeg(std::string bytes, int w, int h, int channels) {
    Picture p;
    p.dict = "/Width " + std::to_string(w) + " /Height " + std::to_string(h) + " /BitsPerComponent 8 /ColorSpace " + (channels == 1 ? "/DeviceGray" : "/DeviceRGB") + " /Filter /DCTDecode ";
    p.bytes = std::move(bytes);
    pictures_.push_back(std::move(p));
    return static_cast<u32>(pictures_.size() - 1);
}

u32 PdfWriter::picture(const u8* rgba, int w, int h) {
    Picture p;
    const std::string size = "/Width " + std::to_string(w) + " /Height " + std::to_string(h) + " /BitsPerComponent 8 /Filter /FlateDecode ";
    const auto rows = [&](int channels) { return "/DecodeParms << /Predictor 15 /Colors " + std::to_string(channels) + " /Columns " + std::to_string(w) + " >> "; };
    p.dict = size + "/ColorSpace /DeviceRGB " + rows(3);
    if (picture_clear(rgba, w, h)) {
        const std::vector<u8> all = picture_plain(rgba, w, h, 4);
        std::vector<u8> rgb, alpha;
        rgb.reserve(all.size() / 4 * 3), alpha.reserve(all.size() / 4);
        for (size_t i = 0; i < all.size(); i += 4) rgb.insert(rgb.end(), all.begin() + static_cast<std::ptrdiff_t>(i), all.begin() + static_cast<std::ptrdiff_t>(i + 3)), alpha.push_back(all[i + 3]);
        p.bytes = zlib_pack(png_rows(rgb.data(), w, h, 3));
        const std::string mask = zlib_pack(png_rows(alpha.data(), w, h, 1));
        p.mask = "<< /Type /XObject /Subtype /Image " + size + "/ColorSpace /DeviceGray " + rows(1) + "/Length " + std::to_string(mask.size()) + " >>\nstream\n" + mask + "\nendstream";
    } else {
        const std::vector<u8> rgb = picture_plain(rgba, w, h, 3);
        p.bytes = zlib_pack(png_rows(rgb.data(), w, h, 3));
    }
    pictures_.push_back(std::move(p));
    return static_cast<u32>(pictures_.size() - 1);
}

void PdfWriter::image(u32 picture, float x, float y, float w, float h) {
    std::string& o = ops();
    o += "q\n";
    nums(&o, {w, 0, 0, h, x, h_ - y - h});
    o += "cm /P" + std::to_string(picture) + " Do\nQ\n";
    if (std::vector<u32>& p = pages_[at_].pictures; std::ranges::find(p, picture) == p.end()) p.push_back(picture);
}

static std::string link_box(float x, float y, float w, float h) {
    std::string s = "/Type /Annot /Subtype /Link /Border [0 0 0] /Rect [";
    nums(&s, {x, y - h, x + w, y});
    return s + "] ";
}

void PdfWriter::link(float x, float y, float w, float h, std::string_view address) {
    pages_[at_].links.push_back("<< " + link_box(x, h_ - y, w, h) + "/A << /S /URI /URI " + address_string(address) + " >> >>");
}
void PdfWriter::link_to(float x, float y, float w, float h, std::string_view place) { pages_[at_].to.emplace_back(place, link_box(x, h_ - y, w, h)); }
void PdfWriter::place(std::string_view name, float y) { places_.try_emplace(std::string(name), Place{at_, y}); }
void PdfWriter::heading(int level, std::string_view title, float y) { headings_.push_back({level, std::string(title), {at_, y}}); }

std::vector<std::string> PdfWriter::lost() const {
    std::set<std::string> out;
    for (const Page& p : pages_)
        for (const auto& [name, box] : p.to)
            if (!places_.contains(name)) out.insert(name);
    return {out.begin(), out.end()};
}

std::string PdfWriter::finish(const About& about) {
    // The objects: 1 the catalogue, 2 the pages, 3 what is known of it, 4 the
    // outline, then the rest as they come.
    std::vector<std::string> objects(5);
    const auto add = [&](std::string body) {
        objects.push_back(std::move(body));
        return objects.size() - 1;
    };
    const auto ref = [](size_t n) { return std::to_string(n) + " 0 R"; };
    std::string fonts;
    for (size_t f = 0; f < fonts_.size(); ++f) {
        const Letters& font = fonts_[f];
        std::string procs, names, widths, said;
        float box[4] = {0, 0, 0, 0};
        for (size_t k = 0; k < font.letters.size(); ++k) {
            const Letters::Letter& l = font.letters[k];
            std::string body;
            num(&body, l.advance);
            if (l.coloured) body += "0 d0\n";
            else body += "0 ", nums(&body, {l.box[0], l.box[1], l.box[2], l.box[3]}), body += "d1\n";
            const std::string name = "/c" + std::to_string(k + 1);
            procs += name + " " + ref(add(stream(body + l.body))) + "\n";
            names += name + " ";
            num(&widths, l.advance);
            {
                if (k % 100 == 0) said += (k ? "endbfchar\n" : "") + std::to_string(std::min<size_t>(100, font.letters.size() - k)) + " beginbfchar\n";
                char code[8];
                std::snprintf(code, sizeof code, "%02X", static_cast<unsigned>(k + 1));
                said += "<" + std::string(code) + "> <" + hex16(l.said) + ">\n";
            }
            for (int i = 0; i < 2; ++i) box[i] = std::min(box[i], l.box[i]), box[i + 2] = std::max(box[i + 2], l.box[i + 2]);
        }
        const size_t cmap = add(stream("/CIDInit /ProcSet findresource begin\n12 dict begin\nbegincmap\n/CIDSystemInfo << /Registry (Adobe) /Ordering (UCS) /Supplement 0 >> def\n"
                                       "/CMapName /Adobe-Identity-UCS def\n/CMapType 2 def\n1 begincodespacerange\n<00> <FF>\nendcodespacerange\n" +
                                       said + "endbfchar\nendcmap\nCMapName currentdict /CMap defineresource pop\nend\nend\n"));
        std::string d = "<< /Type /Font /Subtype /Type3 /FontBBox [";
        nums(&d, {box[0], box[1], box[2], box[3]});
        d += "] /FontMatrix [0.001 0 0 0.001 0 0] /FirstChar 1 /LastChar " + std::to_string(font.letters.size()) + " /Widths [" + widths + "] /Encoding << /Type /Encoding /Differences [1 " + names +
             "] >> /CharProcs <<\n" + procs + ">> /Resources << >> /ToUnicode " + ref(cmap) + " >>";
        fonts += "/F" + std::to_string(f) + " " + ref(add(std::move(d))) + " ";
    }
    std::vector<size_t> pictures;
    for (const Picture& p : pictures_) {
        const std::string mask = p.mask.empty() ? std::string() : "/SMask " + ref(add(p.mask)) + " ";
        pictures.push_back(add("<< /Type /XObject /Subtype /Image " + p.dict + mask + "/Length " + std::to_string(p.bytes.size()) + " >>\nstream\n" + p.bytes + "\nendstream"));
    }
    const size_t first = objects.size();  // (the pages, an object each, so that links can name them before they are written)
    objects.resize(first + pages_.size());
    const auto there = [&](const Place& at) {
        std::string s = "[" + ref(first + at.page) + " /XYZ 0 ";
        num(&s, std::min(h_, h_ - at.y));
        return s + "0]";
    };
    std::string kids;
    for (size_t k = 0; k < pages_.size(); ++k) {
        const Page& p = pages_[k];
        std::string links;
        for (const std::string& l : p.links) links += ref(add(l)) + " ";
        for (const auto& [name, box] : p.to)
            if (const auto it = places_.find(name); it != places_.end()) links += ref(add("<< " + box + "/Dest " + there(it->second) + " >>")) + " ";
        std::string look = "/Font << " + fonts + ">> ";
        if (!p.alphas.empty()) {
            look += "/ExtGState << ";
            for (const u32 a : p.alphas) {
                std::string v;
                num(&v, static_cast<float>(a) / 255);
                look += "/A" + std::to_string(a) + " << /ca " + v + "/CA " + v + ">> ";
            }
            look += ">> ";
        }
        if (!p.pictures.empty()) {
            look += "/XObject << ";
            for (const u32 n : p.pictures) look += "/P" + std::to_string(n) + " " + ref(pictures[n]) + " ";
            look += ">> ";
        }
        const size_t body = add(stream(p.ops));
        std::string d = "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 ";
        nums(&d, {w_, h_});
        objects[first + k] = d + "] /Resources << " + look + ">> /Contents " + ref(body) + (links.empty() ? "" : " /Annots [" + links + "]") + " >>";
        kids += ref(first + k) + " ";
    }
    // The outline: each heading under the last one before it of a lower level.
    const size_t heads = objects.size(), n = headings_.size();
    objects.resize(heads + n);
    std::vector<size_t> parent(n, ~size_t{0});
    std::vector<size_t> open;
    for (size_t k = 0; k < n; ++k) {
        while (!open.empty() && headings_[open.back()].level >= headings_[k].level) open.pop_back();
        if (!open.empty()) parent[k] = open.back();
        open.push_back(k);
    }
    std::vector<size_t> before(n, ~size_t{0}), after(n, ~size_t{0}), first_kid(n + 1, ~size_t{0}), last_kid(n + 1, ~size_t{0}), under(n + 1, 0);
    for (size_t k = 0; k < n; ++k) {
        const size_t up = parent[k] == ~size_t{0} ? n : parent[k];
        if (last_kid[up] == ~size_t{0}) first_kid[up] = k;
        else before[k] = last_kid[up], after[last_kid[up]] = k;
        last_kid[up] = k;
        for (size_t a = parent[k]; a != ~size_t{0}; a = parent[a]) ++under[a];
        ++under[n];
    }
    const auto kids_of = [&](size_t k) { return first_kid[k] == ~size_t{0} ? std::string() : " /First " + ref(heads + first_kid[k]) + " /Last " + ref(heads + last_kid[k]) + " /Count " + std::to_string(under[k]); };
    for (size_t k = 0; k < n; ++k)
        objects[heads + k] = "<< /Title " + text_string(headings_[k].title) + " /Parent " + (parent[k] == ~size_t{0} ? "4 0 R" : ref(heads + parent[k])) + " /Dest " + there(headings_[k].at) +
                             (before[k] == ~size_t{0} ? "" : " /Prev " + ref(heads + before[k])) + (after[k] == ~size_t{0} ? "" : " /Next " + ref(heads + after[k])) + kids_of(k) + " >>";
    objects[1] = std::string("<< /Type /Catalog /Pages 2 0 R") + (n ? " /Outlines 4 0 R /PageMode /UseOutlines" : "") + " /ViewerPreferences << /DisplayDocTitle " + (about.title.empty() ? "false" : "true") + " >> >>";
    objects[2] = "<< /Type /Pages /Count " + std::to_string(pages_.size()) + " /Kids [" + kids + "] >>";
    objects[3] = "<< /Producer (blit)" + (about.title.empty() ? "" : " /Title " + text_string(about.title)) + (about.author.empty() ? "" : " /Author " + text_string(about.author)) +
                 (about.made.empty() ? "" : " /CreationDate (" + about.made + ")") + " >>";
    objects[4] = "<< /Type /Outlines" + kids_of(n) + " >>";
    std::string out = "%PDF-1.7\n%\xE2\xE3\xCF\xD3\n";
    std::string table = "xref\n0 " + std::to_string(objects.size()) + "\n0000000000 65535 f \n";
    char line[32];
    for (size_t k = 1; k < objects.size(); ++k) {
        std::snprintf(line, sizeof line, "%010zu 00000 n \n", out.size());
        table += line;
        out += std::to_string(k) + " 0 obj\n" + objects[k] + "\nendobj\n";
    }
    const size_t at = out.size();
    return out + table + "trailer\n<< /Size " + std::to_string(objects.size()) + " /Root 1 0 R /Info 3 0 R >>\nstartxref\n" + std::to_string(at) + "\n%%EOF\n";
}

}  // namespace blit
