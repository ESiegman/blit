// Colours in code. Each one on show has a bar under it in that colour
// (editor.colour_swatches), the hover says its other forms and its contrast,
// and "Pick a colour…" opens a picker on the one at the cursor: a square of
// how strong and how bright it is, a bar of hues, one of opacity, the forms
// it can be written in, and its contrast on white, on black and against the
// colour it is used with. Enter writes it as it was written (its digits, its
// commas, its suffixes: colourvalue.hpp), or in the form chosen. With no
// colour at the cursor it makes a new one there.
#include "appcolour.hpp"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keycode.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>

#include "colourvalue.hpp"
#include "doc.hpp"
#include "frame.hpp"
#include "paintnote.hpp"
#include "render.hpp"
#include "uipaint.hpp"

namespace blit {

namespace {

constexpr u64 kLineMost = 4096;       // (the bytes of a line looked at: one longer is data)
constexpr size_t kSheetMost = 1 << 16;  // the text around a colour a style sheet's rule is looked for in

// The line a byte is on ("" for one too long).
std::string line_at(const Editor& ed, u64 off, u64* start) {
    const u64 line = ed.buf.line_of(off);
    *start = ed.buf.line_start(line);
    const u64 end = ed.line_end(line);
    return end - *start > kLineMost ? std::string() : ed.buf.text(*start, end - *start);
}

std::string ratio_text(double r) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f", std::floor(r * 100) / 100);  // (never rounded up to a grade it has not)
    return buf;
}

// The colour one is used with, and what it is.
struct Partner {
    Colour colour;
    std::string what;
    bool under = false;  // the colour itself is the one behind
};
std::optional<Partner> partner_of(const Editor& ed, const std::string& lang, u64 line_start, const std::string& line, const ColourLit& lit) {
    if (colour_sheet(lang) || lang == "html") {
        const u64 at = line_start + lit.start, from = at > kSheetMost ? at - kSheetMost : 0;
        const std::string text = ed.buf.text(from, std::min<u64>(ed.buf.size() - from, 2 * kSheetMost));
        if (const std::optional<Colour> c = css_partner(text, static_cast<size_t>(at - from))) {
            const size_t semi = line.substr(0, lit.start).find("background");
            const bool ground = semi != std::string::npos;
            return Partner{*c, ground ? "its text" : "its background", ground};
        }
    }
    // (A theme's line: { fg = "#...", bg = "#..." }.)
    std::optional<Partner> out;
    size_t near = ~size_t{0};
    for (const ColourLit& o : colours_in(line, lang)) {
        if (!o.sure || o.start == lit.start) continue;
        const size_t far = o.start > lit.start ? o.start - lit.end : lit.start - o.end;
        if (far < near) near = far, out = Partner{o.colour, "beside it", false};
    }
    return out;
}

// A form for a language: a shader's colours are vectors.
std::string text_for(ColourForm f, const Colour& c, const std::string& lang) {
    const std::string t = colour_text(f, c);
    if (f != ColourForm::kFloats) return t;
    const char n = std::ranges::count(t, ',') == 3 ? '4' : '3';
    if (lang == "glsl") return std::string("vec") + n + t;
    if (lang == "hlsl" || lang == "metal") return std::string("float") + n + t;
    return t;
}

// What a tab's text is written in, for its colours.
std::string lang_of(BufferAccess& docs, const Doc& d) {
    const std::string lang = docs.doc_language(d);
    return lang.empty() ? colour_lang(d.ed.path) : lang;
}

struct Spot {
    int x = 0, y = 0, w = 0, h = 0;
    bool has(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

}  // namespace

struct ColourFeature::Picker {
    enum Part { kSquare, kHue, kAlpha, kForms, kParts };
    // What it is of.
    u64 doc = 0, revision = 0, line_start = 0, at = 0;
    std::string line, lang;
    std::optional<ColourLit> lit;  // (none: a new one, put in at the cursor)
    Colour was, now;
    Hsv hsv;  // of `now`: kept, for a gray has no hue to say
    std::optional<Partner> against;
    // The forms: the first as it is written (or, of a new one, the language's own).
    std::vector<ColourForm> forms;
    size_t form = 0;
    int part = kSquare;
    int drag = -1;
    // Its pictures: the square, the hues, the opacities, and the colour as it
    // was and is.
    u32 images[5] = {};
    u32 device = 0;
    double square_hue = -1;
    Colour strip{-1, 0, 0, 0}, shown{-1, 0, 0, 0};
    bool was_made = false;
    Renderer* gpu = nullptr;
    // Where it was last drawn.
    Spot box, spots[kParts];
    std::vector<Spot> rows;

    // Its pictures given back. (Not as it goes: at the end the renderer goes first.)
    void drop() {
        if (gpu && gpu->device_generation() == device)
            for (const u32 id : images)
                if (id) gpu->image_drop(id);
        gpu = nullptr;
    }
    // What a row of the forms writes.
    std::string written(size_t i) const {
        if (i == 0 && lit) return colour_rewritten(*lit, line, now);
        return i < forms.size() ? text_for(forms[i], now, lang) : std::string();
    }
    void set(const Colour& c) {
        const Hsv h = colour_hsv(c);
        hsv = {h.s > 0 && h.v > 0 ? h.h : hsv.h, h.v > 0 ? h.s : hsv.s, h.v};
        now = c;
    }
    void turned() { now = hsv_colour(hsv, now.a); }
    void picture(size_t i, const std::vector<u8>& px, int w, int h) {
        if (images[i]) gpu->image_drop(images[i]);
        images[i] = gpu->image_add(px.data(), w, h, false);
    }
    void pictures(Renderer& r);
};

namespace {

void pixel(std::vector<u8>& px, const Colour& c) {
    for (const double v : {c.r * c.a, c.g * c.a, c.b * c.a, c.a}) px.push_back(static_cast<u8>(std::lround(std::clamp(v, 0.0, 1.0) * 255)));
}
bool same(const Colour& a, const Colour& b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }

}  // namespace

// The pictures made again where what they show has changed.
void ColourFeature::Picker::pictures(Renderer& r) {
    if (gpu != &r || device != r.device_generation()) {  // (the GPU's device made again: those are gone with it)
        gpu = &r, device = r.device_generation();
        std::ranges::fill(images, 0u);
        square_hue = -1, strip.r = shown.r = -1, was_made = false;
    }
    std::vector<u8> px;
    if (square_hue != hsv.h) {
        square_hue = hsv.h;
        constexpr int kSide = 64;
        for (int y = 0; y < kSide; ++y)
            for (int x = 0; x < kSide; ++x) pixel(px, hsv_colour({hsv.h, x / (kSide - 1.0), 1 - y / (kSide - 1.0)}, 1));
        picture(0, px, kSide, kSide);
    }
    if (!images[1]) {
        px.clear();
        for (int x = 0; x < 256; ++x) pixel(px, hsv_colour({x * 360 / 255.0, 1, 1}, 1));
        picture(1, px, 256, 1);
    }
    if (Colour solid{now.r, now.g, now.b, 1}; !same(strip, solid)) {
        strip = solid;
        px.clear();
        for (int x = 0; x < 64; ++x) solid.a = x / 63.0, pixel(px, solid);
        picture(2, px, 64, 1);
    }
    if (!was_made) {
        was_made = true;
        px.clear();
        pixel(px, was);
        picture(3, px, 1, 1);
    }
    if (!same(shown, now)) {
        shown = now;
        px.clear();
        pixel(px, now);
        picture(4, px, 1, 1);
    }
}

ColourFeature::ColourFeature(BufferAccess& docs, FrameAccess& frame, LayoutAccess& layout, Status& status, Workspace& workspace)
    : docs_(docs), frame_(frame), layout_(layout), status_(status), workspace_(workspace) {}
ColourFeature::~ColourFeature() = default;

// ---------------------------------------------------------------- in the text

std::vector<std::string> ColourFeature::hover(u64 off) const {
    const Doc& d = *docs_.front_doc();
    if (!d.has_own_text() || off >= d.ed.buf.size()) return {};
    u64 start = 0;
    const std::string line = line_at(d.ed, off, &start), lang = lang_of(docs_, d);
    const std::optional<ColourLit> lit = colour_at(line, static_cast<size_t>(off - start), lang);
    if (!lit || !lit->sure || off >= start + lit->end) return {};
    const Colour& c = lit->colour;
    std::vector<std::string> out = {"colour " + colour_text(ColourForm::kHex, c)};
    const std::string name = colour_text(ColourForm::kName, c);
    if (!name.empty() && lit->form != ColourForm::kName) out[0] += " (" + name + ")";
    if (lit->digits == 8) out[0] += ", its bytes " + std::string(colour_order_name(lit->order));
    out.push_back(colour_text(ColourForm::kRgb, c) + "  " + colour_text(ColourForm::kHsl, c));
    out.push_back(colour_text(ColourForm::kOklch, c));
    out.push_back("contrast " + ratio_text(colour_contrast(c, {1, 1, 1, 1})) + " on white, " + ratio_text(colour_contrast(c, {0, 0, 0, 1})) + " on black");
    if (const std::optional<Partner> p = partner_of(d.ed, lang, start, line, *lit)) {
        const double r = p->under ? colour_contrast(p->colour, c) : colour_contrast(c, p->colour);
        out.push_back("contrast " + ratio_text(r) + " with " + colour_text(ColourForm::kHex, p->colour) + " (" + p->what + "): " + contrast_grade(r));
    }
    return out;
}

void ColourFeature::marks(FrameDesc& fd) {
    swatches_.clear();
    UiPaint* const ui = frame_.painter();
    if (!workspace_.config().colour_swatches || !ui || !ui->ok()) return;
    const UiChrome chrome = frame_.chrome();
    const std::vector<std::pair<Pane*, Doc*>> fronts = layout_.front_splits();
    std::erase_if(seen_, [&](const auto& s) { return std::ranges::none_of(fronts, [&](const auto& f) { return f.first == s.first; }); });  // (closed splits)
    for (const auto& [split, front] : fronts) {
        const u32 view = frame_.split_view(split);
        if (view >= fd.view_count) continue;
        const Doc& d = *front;
        const TextView& v = fd.views[view];
        const GridSpec& g = v.grid;
        if (v.buf != &d.ed.buf || g.doc != d.id || !d.has_own_text() || d.marks || d.loading) continue;
        Seen& seen = seen_[split];
        if (seen.doc != d.id || seen.revision != d.ed.revision()) {
            seen = {d.id, d.ed.revision(), {}};
        } else if (seen.lines.size() > 4096) {
            seen.lines.clear();  // (scrolled through)
        }
        const Font& font = v.font ? *v.font : frame_.font();
        const int cw = font.cell_w(), ch = font.cell_h();
        const int thick = std::max(2, ch / 9), rim = std::max(1, frame_.pt(0.5f));
        const std::string lang = lang_of(docs_, d);
        const u64 lines = d.ed.buf.line_count();
        ui->after(0);  // (over the text, under every box)
        ui->clip(v.x, v.y, v.x + v.w, v.y + v.h);
        for (u32 r = v.blank_rows; r < g.rows; ++r) {
            const u64 line = g.line_at(r - v.blank_rows);
            if (line >= lines) break;
            auto it = seen.lines.find(line);
            if (it == seen.lines.end()) {
                it = seen.lines.emplace(line, std::vector<Swatch>()).first;
                const u64 start = d.ed.buf.line_start(line), end = d.ed.line_end(line);
                if (end - start <= kLineMost)
                    for (const ColourLit& l : colours_in(d.ed.buf.text(start, end - start), lang))
                        if (l.sure) it->second.push_back({d.ed.col_between(start, start + l.start), d.ed.col_between(start, start + l.end), {static_cast<float>(l.colour.r), static_cast<float>(l.colour.g), static_cast<float>(l.colour.b), 1}});
            }
            if (it->second.empty()) continue;
            // Where a column of the line is in the row, past the inlay hints
            // before it (a wrapped row has only those of its own part).
            const bool wrapped = g.row_ends != nullptr;
            const u64 from = wrapped ? g.col_at(r - v.blank_rows) : 0, to = wrapped ? g.end_at(r - v.blank_rows) : ~0ull;
            auto place = [&](u64 col, bool past) {
                u64 at = col - from;
                for (const GridNote& n : g.inserts)
                    if (n.line == line && n.col >= from && (n.col < col || (past && n.col == col))) at += n.count;
                return static_cast<i64>(at) - (wrapped ? 0 : static_cast<i64>(g.first_col)) + g.lead;
            };
            for (const Swatch& s : it->second) {
                const u64 c0 = std::max<u64>(s.col0, from), c1 = std::min<u64>(s.col1, to);
                if (c0 >= c1) continue;
                if (std::ranges::any_of(g.masks, [&](const GridDeco& m) { return m.line == line && m.col0 < s.col1 && m.col1 > s.col0; })) continue;  // (a secret, drawn as dots)
                const i64 a = place(c0, true), b = place(c1, false);
                if (b <= 0 || a >= g.cols) continue;
                const int x0 = v.x + static_cast<int>(std::lround(static_cast<double>(std::max<i64>(a, -1) * cw) - static_cast<double>(v.origin[0])));
                const int x1 = v.x + static_cast<int>(std::lround(static_cast<double>(std::min<i64>(b, g.cols) * cw) - static_cast<double>(v.origin[0])));
                const int y1 = v.y + static_cast<int>(std::lround(static_cast<double>((r + 1) * static_cast<u32>(ch)) - static_cast<double>(v.origin[1])));
                ui->rect(x0, y1 - thick - rim, x1 - x0, thick + rim, chrome.faint);  // (a rim, for a colour that is the background's)
                ui->rect(x0 + rim, y1 - thick, x1 - x0 - 2 * rim, thick - rim, s.rgba);
                if (view == frame_.focus_view()) {
                    char buf[64];
                    std::snprintf(buf, sizeof buf, "%s%llu:%u=#%02lx%02lx%02lx", swatches_.empty() ? "" : " ", static_cast<unsigned long long>(line + 1), s.col0 + 1, std::lround(s.rgba[0] * 255), std::lround(s.rgba[1] * 255), std::lround(s.rgba[2] * 255));
                    swatches_ += buf;
                }
            }
        }
        ui->unclip();
        ui->over_popups();
    }
}

std::string ColourFeature::swatches() const { return "colours: " + (swatches_.empty() ? std::string("none") : swatches_); }

// ---------------------------------------------------------------- the picker

bool ColourFeature::open() const { return picker_ != nullptr; }

void ColourFeature::close() {
    if (picker_) picker_->drop();
    picker_.reset();
    status_.redraw();
}

void ColourFeature::pick() {
    const Doc* d = docs_.front_doc();
    if (!d || !d->has_own_text() || d->read_only || d->loading) return status_.notify("The tab in front is not one to edit");
    frame_.popups_close();
    auto p = std::make_unique<Picker>();
    p->doc = d->id, p->revision = d->ed.revision(), p->at = d->ed.cursor();
    p->line = line_at(d->ed, p->at, &p->line_start);
    p->lang = lang_of(docs_, *d);
    p->lit = colour_at(p->line, static_cast<size_t>(p->at - p->line_start), p->lang);
    if (!p->lit) {  // (else the only one of the line, so that its start will do)
        std::vector<ColourLit> all = colours_in(p->line, p->lang);
        std::erase_if(all, [](const ColourLit& l) { return !l.sure; });
        if (all.size() == 1) p->lit = std::move(all[0]);
    }
    if (p->lit) {
        p->forms.push_back(p->lit->form);
        p->against = partner_of(d->ed, p->lang, p->line_start, p->line, *p->lit);
    }
    const bool shader = p->lang == "glsl" || p->lang == "hlsl" || p->lang == "metal";
    if (!p->lit && shader) p->forms.push_back(ColourForm::kFloats);
    for (const ColourForm f : colour_forms())
        if ((p->lit || !shader || f != ColourForm::kFloats) && !(p->lit && f == p->lit->form && text_for(f, p->lit->colour, p->lang) == colour_rewritten(*p->lit, p->line, p->lit->colour))) p->forms.push_back(f);  // (not again as it is written)
    p->was = p->lit ? p->lit->colour : last_ ? Colour{(*last_)[0], (*last_)[1], (*last_)[2], (*last_)[3]} : Colour{0x3b / 255.0, 0x82 / 255.0, 0xf6 / 255.0, 1};
    p->set(p->was);
    if (picker_) picker_->drop();
    picker_ = std::move(p);
    status_.redraw();
}

void ColourFeature::write() {
    const std::unique_ptr<Picker> p = std::move(picker_);
    p->drop();
    status_.redraw();
    const Doc* d = docs_.front_doc();
    if (!d || d->id != p->doc || d->ed.revision() != p->revision) return status_.notify("The text has changed since: the colour is not written", 1);
    std::string text = p->written(p->form);
    if (text.empty()) text = colour_text(ColourForm::kHex, p->now);  // (a name for one that has none)
    last_ = {p->now.r, p->now.g, p->now.b, p->now.a};
    if (!p->lit) return docs_.paste(text);
    const u64 from = p->line_start + p->lit->start, to = p->line_start + p->lit->end;
    if (p->line.substr(p->lit->start, p->lit->end - p->lit->start) == text) return;
    docs_.front_changes({{from, to, text}}, {from});
}

void ColourFeature::set_format(size_t which) {
    Picker& p = *picker_;
    p.form = which % p.forms.size();
    status_.redraw();
}

void ColourFeature::type_ask() {
    status_.ask("Colour (#ff8800, rgb(255 136 0), 1.0, 0.53, 0.0, tomato)", {}, [this](const std::string& typed) -> std::string {
        if (!picker_) return {};
        const std::optional<Colour> c = colour_typed(typed);
        if (!c) return "Not a colour: " + typed;
        picker_->set(*c);
        status_.redraw();
        return {};
    });
}

void ColourFeature::against_ask() {
    status_.ask("Contrast against (a colour)", picker_->against ? colour_text(ColourForm::kHex, picker_->against->colour) : "#ffffff", [this](const std::string& typed) -> std::string {
        if (!picker_) return {};
        const std::optional<Colour> c = colour_typed(typed);
        if (!c) return "Not a colour: " + typed;
        picker_->against = Partner{*c, "the one typed", false};
        status_.redraw();
        return {};
    });
}

// Moves by keys in the part that has them.
void ColourFeature::step(int dx, int dy, bool far) {
    Picker& p = *picker_;
    const double by = far ? 0.1 : 0.01;
    switch (p.part) {
        case Picker::kSquare:
            p.hsv.s = std::clamp(p.hsv.s + dx * by, 0.0, 1.0);
            p.hsv.v = std::clamp(p.hsv.v - dy * by, 0.0, 1.0);
            p.turned();
            break;
        case Picker::kHue:
            p.hsv.h = std::fmod(p.hsv.h + (dx - dy) * (far ? 10 : 1) + 360, 360.0);
            p.turned();
            break;
        case Picker::kAlpha:
            if (p.lit && p.form == 0 && !p.lit->takes_alpha()) return status_.notify("This one is written with no opacity");
            p.now.a = std::clamp(std::round((p.now.a + (dx - dy) * by) * 100) / 100, 0.0, 1.0);
            break;
        default: set_format(p.form + p.forms.size() + static_cast<size_t>(dx + dy > 0 ? 1 : -1)); break;
    }
    status_.redraw();
}

bool ColourFeature::key(const SDL_KeyboardEvent& k) {
    if (!picker_) return false;
    if (k.key == SDLK_ESCAPE || (k.key == SDLK_C && (k.mod & SDL_KMOD_CTRL)) || (k.key == SDLK_LEFTBRACKET && (k.mod & SDL_KMOD_CTRL))) return close(), true;
    if (k.key == SDLK_LSHIFT || k.key == SDLK_RSHIFT || k.key == SDLK_LCTRL || k.key == SDLK_RCTRL || k.key == SDLK_LALT || k.key == SDLK_RALT || k.key == SDLK_LGUI || k.key == SDLK_RGUI) return true;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return close(), false;  // (a command's: it goes on to it)
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER: write(); break;
        case SDLK_TAB:
            picker_->part = (picker_->part + (shift ? Picker::kParts - 1 : 1)) % Picker::kParts;
            status_.redraw();
            break;
        case SDLK_LEFT: step(-1, 0, shift); break;
        case SDLK_RIGHT: step(1, 0, shift); break;
        case SDLK_UP: step(0, -1, shift); break;
        case SDLK_DOWN: step(0, 1, shift); break;
        default: break;  // (the rest come as text)
    }
    return true;
}

bool ColourFeature::text(const char* typed) {
    if (!picker_) return false;
    Picker& p = *picker_;
    switch (typed[0]) {
        case 'h': step(-1, 0, false); break;
        case 'l': step(1, 0, false); break;
        case 'k': step(0, -1, false); break;
        case 'j': step(0, 1, false); break;
        case 'H': step(-1, 0, true); break;
        case 'L': step(1, 0, true); break;
        case 'K': step(0, -1, true); break;
        case 'J': step(0, 1, true); break;
        case 'f': set_format(p.form + 1); break;
        case 'F': set_format(p.form + p.forms.size() - 1); break;
        case 't': type_ask(); break;
        case 'c': against_ask(); break;
        case 'o':  // (eight digits read in another order: the same text, another colour)
            if (p.lit && p.lit->digits == 8) {
                const std::string digits = p.line.substr(p.lit->end - 8, 8);
                p.lit->order = static_cast<ColourOrder>((static_cast<size_t>(p.lit->order) + 1) % kColourOrders);
                p.lit->colour = colour_digits(digits, p.lit->order);
                p.was = p.lit->colour, p.was_made = false;
                p.set(p.was);
                status_.redraw();
            } else {
                status_.notify("Only eight hex digits can be in another order");
            }
            break;
        default: break;
    }
    return true;
}

void ColourFeature::drag_to(int px, int py) {
    Picker& p = *picker_;
    const Spot& s = p.spots[p.drag];
    const double x = std::clamp((px - s.x) / std::max(1.0, s.w - 1.0), 0.0, 1.0), y = std::clamp((py - s.y) / std::max(1.0, s.h - 1.0), 0.0, 1.0);
    if (p.drag == Picker::kSquare) p.hsv.s = x, p.hsv.v = 1 - y, p.turned();
    if (p.drag == Picker::kHue) p.hsv.h = std::min(x * 360, 359.9), p.turned();
    if (p.drag == Picker::kAlpha && !(p.lit && p.form == 0 && !p.lit->takes_alpha())) p.now.a = std::round(x * 100) / 100;
    status_.redraw();
}

bool ColourFeature::mouse_down(const SDL_MouseButtonEvent& b) {
    if (!picker_) return false;
    Picker& p = *picker_;
    const int x = static_cast<int>(b.x * frame_.density()), y = static_cast<int>(b.y * frame_.density());
    if (!p.box.has(x, y)) return close(), true;
    if (b.button != SDL_BUTTON_LEFT) return true;
    for (int i = Picker::kSquare; i <= Picker::kAlpha; ++i)
        if (p.spots[i].has(x, y)) {
            p.part = p.drag = i;
            drag_to(x, y);
            return true;
        }
    for (size_t i = 0; i < p.rows.size(); ++i)
        if (p.rows[i].has(x, y)) {
            p.part = Picker::kForms;
            set_format(i);
            if (b.clicks == 2) write();
            return true;
        }
    return true;
}

bool ColourFeature::mouse_motion(float x, float y) {
    if (!picker_) return false;
    const int px = static_cast<int>(x * frame_.density()), py = static_cast<int>(y * frame_.density());
    if (picker_->drag >= 0) return drag_to(px, py), true;
    return picker_->box.has(px, py);
}

bool ColourFeature::mouse_up() {
    if (!picker_ || picker_->drag < 0) return false;
    picker_->drag = -1;
    return true;
}

void ColourFeature::layout(int w, int h, FrameDesc& fd) {
    if (!picker_) return;
    UiPaint* const painter = frame_.painter();
    const Doc* d = docs_.front_doc();
    if (!d || d->id != picker_->doc || d->ed.revision() != picker_->revision) return close();  // (another tab, or the text changed: it is of nothing now)
    if (!painter || !painter->ok() || fd.popup_count >= std::size(fd.popups)) return;
    UiPaint& ui = *painter;
    Picker& p = *picker_;
    p.pictures(frame_.renderer());
    const UiChrome c = frame_.chrome();
    const float pt = 12;
    const int pad = frame_.pt(14), gap = frame_.pt(10), row = frame_.pt(20), side = frame_.pt(180), high = frame_.pt(130), bar = frame_.pt(14), forms_w = frame_.pt(310);
    const int line_px = std::max(1, frame_.pt(1));
    const int right_h = static_cast<int>(p.forms.size()) * row, left_h = high + 2 * (gap + bar) + gap + frame_.pt(34);
    const int body = std::max(right_h, left_h);
    const int ratios = p.against ? 3 : 2;
    const int box_w = 2 * pad + side + gap + forms_w, box_h = 2 * pad + body + gap + ratios * row + gap + row;

    // Under the colour (over it where there is no room), inside the window.
    const FrameAccess::FrontSplit s = frame_.front_split();
    const u64 line = d->ed.buf.line_of(p.at);
    const u32 col = d->ed.col_between(p.line_start, p.lit ? p.line_start + p.lit->start : p.at);
    const int y = s.text_y + static_cast<int>(static_cast<double>(frame_.row_of_line(line)) * frame_.text_ch() - s.scroll_y);
    const int floor = h - frame_.status_px() - frame_.pt(4);
    int by = y + frame_.text_ch() + frame_.pt(6);
    if (by + box_h > floor) by = y - box_h - frame_.pt(6) >= frame_.toolbar_px() ? y - box_h - frame_.pt(6) : std::max(0, floor - box_h);
    const int bx = std::clamp(s.text_x + s.pad_x + static_cast<int>(col) * frame_.text_cw() - static_cast<int>(s.scroll_x), frame_.pt(4), std::max(frame_.pt(4), w - box_w - frame_.pt(4)));
    p.box = {bx, by, box_w, box_h};

    static constexpr u32 kNone = 0;
    Popup& pop = fd.popups[fd.popup_count++];
    pop = Popup{};
    pop.x = bx, pop.y = by, pop.w = box_w, pop.h = box_h;
    pop.cols = pop.rows = 1, pop.cells = &kNone, pop.pad_x = box_w;
    paint_ground(fd, PaintPart::kPicker, {0, 0, w, h}, "shuts it");
    paint_hit(fd, PaintPart::kPicker, {bx, by, bx + box_w, by + box_h}, "box");
    frame_.float_menu(pop);
    ui.over_popups();
    ui.clip(bx, by, bx + box_w, by + box_h);
    auto draw = [&](size_t i, const Spot& at) {  // (one of its pictures, on squares where it is seen through)
        if (!p.images[i] || fd.picture_count >= kMaxPictures) return;
        PictureDraw& pd = fd.pictures[fd.picture_count++];
        pd = {};
        pd.image = p.images[i];
        pd.rect[0] = static_cast<float>(at.x), pd.rect[1] = static_cast<float>(at.y), pd.rect[2] = static_cast<float>(at.x + at.w), pd.rect[3] = static_cast<float>(at.y + at.h);
        pd.clip[0] = at.x, pd.clip[1] = at.y, pd.clip[2] = at.x + at.w, pd.clip[3] = at.y + at.h;
        pd.after = fd.popup_count;
        if (i >= 2) {
            pd.clear = true;
            pd.checker = static_cast<float>(frame_.pt(5));
            for (int k = 0; k < 4; ++k) pd.check_a[k] = k == 3 ? 1.0f : 0.8f, pd.check_b[k] = k == 3 ? 1.0f : 0.55f;
        }
    };
    auto rim = [&](const Spot& at, bool keys) { ui.rect(at.x - line_px, at.y - line_px, at.w + 2 * line_px, at.h + 2 * line_px, keys ? c.accent : c.line); };
    static constexpr float kWhite[4] = {1, 1, 1, 1}, kBlack[4] = {0, 0, 0, 1};

    // The square, its hue's strengths across and brightness up, and the two bars.
    const int x0 = bx + pad, y0 = by + pad;
    p.spots[Picker::kSquare] = {x0, y0, side, high};
    p.spots[Picker::kHue] = {x0, y0 + high + gap, side, bar};
    p.spots[Picker::kAlpha] = {x0, y0 + high + 2 * gap + bar, side, bar};
    for (int i = 0; i < 3; ++i) {
        rim(p.spots[i], p.part == i);
        draw(static_cast<size_t>(i), p.spots[i]);
        paint_hit(fd, PaintPart::kPicker, {p.spots[i].x, p.spots[i].y, p.spots[i].x + p.spots[i].w, p.spots[i].y + p.spots[i].h}, "slider");
    }
    const int dot = frame_.pt(9);
    auto knob = [&](int x, int yy, int kw, int kh) {
        ui.rect(x - kw / 2, yy - kh / 2, kw, kh, kBlack, 1);
        ui.rect(x - kw / 2 + line_px, yy - kh / 2 + line_px, kw - 2 * line_px, kh - 2 * line_px, kWhite, 1);
    };
    const int kx = x0 + static_cast<int>(std::lround(p.hsv.s * (side - 1))), ky = y0 + static_cast<int>(std::lround((1 - p.hsv.v) * (high - 1)));
    knob(kx, ky, dot, dot);
    const float mine[4] = {static_cast<float>(p.now.r), static_cast<float>(p.now.g), static_cast<float>(p.now.b), 1};
    ui.rect(kx - dot / 2 + 2 * line_px, ky - dot / 2 + 2 * line_px, dot - 4 * line_px, dot - 4 * line_px, mine);
    knob(x0 + static_cast<int>(std::lround(p.hsv.h / 360 * (side - 1))), p.spots[1].y + bar / 2, frame_.pt(5), bar + frame_.pt(4));
    knob(x0 + static_cast<int>(std::lround(p.now.a * (side - 1))), p.spots[2].y + bar / 2, frame_.pt(5), bar + frame_.pt(4));
    // As it was, and as it is.
    const Spot before{x0, p.spots[2].y + bar + gap, side / 2, frame_.pt(34)}, after{x0 + side / 2, before.y, side - side / 2, before.h};
    rim({x0, before.y, side, before.h}, false);
    draw(3, before);
    draw(4, after);
    auto ink_on = [&](const Colour& k) { return colour_contrast({1, 1, 1, 1}, {k.r * k.a + 0.7 * (1 - k.a), k.g * k.a + 0.7 * (1 - k.a), k.b * k.a + 0.7 * (1 - k.a), 1}) > 4.5 ? kWhite : kBlack; };
    ui.text(before.x + frame_.pt(5), before.y, before.h, "was", 10.5f, ink_on(p.was));
    ui.text(after.x + frame_.pt(5), after.y, after.h, "now", 10.5f, ink_on(p.now));

    // The forms it can be written in.
    const int fx = x0 + side + gap;
    p.spots[Picker::kForms] = {fx, y0, forms_w, right_h};
    p.rows.clear();
    for (size_t i = 0; i < p.forms.size(); ++i) {
        const Spot at{fx, y0 + static_cast<int>(i) * row, forms_w, row};
        p.rows.push_back(at);
        const bool on = i == p.form;
        if (on) ui.rect(at.x, at.y, at.w, at.h, p.part == Picker::kForms ? c.sel : c.active, static_cast<float>(frame_.pt(3)));
        ui.text(at.x + frame_.pt(6), at.y, row, i == 0 && p.lit ? "As written" : colour_form_name(p.forms[i]), pt, on ? c.text : c.muted, false, frame_.pt(66));
        const std::string t = p.written(i);
        ui.code(at.x + frame_.pt(74), at.y, row, t.empty() ? "none" : t, pt, t.empty() ? c.faint : c.text, forms_w - frame_.pt(78));
    }

    // Its contrast.
    int cy = y0 + body + gap;
    ui.rect(bx + pad, cy - gap / 2, box_w - 2 * pad, line_px, c.line);
    auto ratio = [&](const Colour& other, bool under, const std::string& what) {
        const Colour &top = under ? other : p.now, &low = under ? p.now : other;
        const double r = colour_contrast(top, low);
        const Spot sample{bx + pad, cy + frame_.pt(2), frame_.pt(56), row - frame_.pt(4)};
        const float ground[4] = {static_cast<float>(low.r), static_cast<float>(low.g), static_cast<float>(low.b), 1};
        const float ink[4] = {static_cast<float>(top.r * top.a + low.r * (1 - top.a)), static_cast<float>(top.g * top.a + low.g * (1 - top.a)), static_cast<float>(top.b * top.a + low.b * (1 - top.a)), 1};
        rim(sample, false);
        ui.rect(sample.x, sample.y, sample.w, sample.h, ground);
        ui.text_mid(sample.x + sample.w / 2, sample.y, sample.h, "Sample", 11.5f, ink);
        const int tx = sample.x + sample.w + gap;
        ui.code(tx, cy, row, ratio_text(r), pt, c.text);
        ui.text(tx + frame_.pt(48), cy, row, what, pt, c.muted, false, frame_.pt(250));
        ui.text_end(bx + box_w - pad, cy, row, contrast_grade(r), pt, r >= 4.5 ? c.green : r >= 3 ? c.amber : c.red, true);
        cy += row;
    };
    if (p.against) ratio(p.against->colour, p.against->under, "with " + colour_text(ColourForm::kHex, p.against->colour) + ", " + p.against->what);
    ratio({1, 1, 1, 1}, false, "on white");
    ratio({0, 0, 0, 1}, false, "on black");
    ui.text(bx + pad, cy + gap, row, p.lit ? "Enter write   Tab next part   f form   t type one   c contrast with   Esc leave it" : "Enter insert   Tab next part   f form   t type one   c contrast with   Esc leave it", 10.5f, c.faint, false, box_w - 2 * pad);
    ui.unclip();
}

std::string ColourFeature::dump() const {
    if (!picker_) return "picker: shut";
    const Picker& p = *picker_;
    static constexpr const char* kPartNames[] = {"square", "hue", "opacity", "forms"};
    char buf[96];
    std::snprintf(buf, sizeof buf, "picker: %s was %s, h %.0f s %.0f v %.0f, on the ", colour_text(ColourForm::kHex, p.now).c_str(), colour_text(ColourForm::kHex, p.was).c_str(), p.hsv.h, p.hsv.s * 100, p.hsv.v * 100);
    std::string out = std::string(buf) + kPartNames[p.part];
    for (size_t i = 0; i < p.forms.size(); ++i) out += std::string(i == p.form ? "\n> " : "\n  ") + (i == 0 && p.lit ? "As written" : colour_form_name(p.forms[i])) + ": " + p.written(i);
    if (p.against) {
        const double r = p.against->under ? colour_contrast(p.against->colour, p.now) : colour_contrast(p.now, p.against->colour);
        out += "\ncontrast " + ratio_text(r) + " with " + colour_text(ColourForm::kHex, p.against->colour) + ", " + p.against->what + ": " + contrast_grade(r);
    }
    out += "\ncontrast " + ratio_text(colour_contrast(p.now, {1, 1, 1, 1})) + " on white, " + ratio_text(colour_contrast(p.now, {0, 0, 0, 1})) + " on black";
    return out;
}

// Where the picker's parts are, in the window's points (tests): the square,
// the hues, the opacities, then each form's row, as X,Y,W,H.
std::string ColourFeature::places() const {
    if (!picker_) return "shut";
    std::string out;
    auto add = [&](const Spot& s) {
        char buf[64];
        const double k = frame_.density();
        std::snprintf(buf, sizeof buf, "%s%.0f,%.0f,%.0f,%.0f", out.empty() ? "" : " ", s.x / k, s.y / k, s.w / k, s.h / k);
        out += buf;
    };
    for (int i = Picker::kSquare; i <= Picker::kAlpha; ++i) add(picker_->spots[i]);
    for (const Spot& s : picker_->rows) add(s);
    return out;
}

}  // namespace blit
