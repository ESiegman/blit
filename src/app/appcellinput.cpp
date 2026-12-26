// A line typed for a cell that asks for one (appcellinput.hpp).
#include "appcellinput.hpp"

#include <algorithm>
#include <cmath>

#include "appnotebook.hpp"
#include "appnoterun.hpp"
#include "doc.hpp"
#include "escapes.hpp"
#include "font.hpp"
#include "keymods.hpp"
#include "strutil.hpp"
#include "uipaint.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

constexpr const char* kDot = "\xE2\x80\xA2";
constexpr size_t kMostPrompt = 200, kMostTyped = 1 << 20;

// The character before a byte of a text, and the one after it.
size_t before(const std::string& s, size_t at) {
    while (at) {
        do --at;
        while (at && is_cont(static_cast<u8>(s[at])));
        if (!at || !cp_extends(decode_utf8(reinterpret_cast<const u8*>(s.data()) + at, s.size() - at).cp)) break;
    }
    return at;
}
size_t after(const std::string& s, size_t at) {
    const auto here = [&] { return decode_utf8(reinterpret_cast<const u8*>(s.data()) + at, s.size() - at); };
    if (at < s.size()) at += here().len;
    while (at < s.size() && cp_extends(here().cp)) at += here().len;
    return at;
}

// A prompt as a line of its own: the last of its lines, no escapes.
std::string prompt_line(const std::string& raw) {
    std::string s = without_escapes(raw);
    while (!s.empty() && s.back() == '\n') s.pop_back();
    if (const size_t nl = s.rfind('\n'); nl != std::string::npos) s.erase(0, nl + 1);
    std::ranges::replace(s, '\t', ' ');
    std::erase_if(s, [](char c) { return static_cast<u8>(c) < 0x20; });
    s = std::string(str_trim(s));
    if (s.size() > kMostPrompt) {
        size_t at = kMostPrompt;
        while (at && is_cont(static_cast<u8>(s[at]))) --at;
        s = s.substr(0, at) + "\xE2\x80\xA6";
    }
    return s;
}

}  // namespace

// What is typed as it is drawn, its first `bytes` (a password: a dot each).
std::string CellInputFeature::shown(const Asking& a, size_t bytes) {
    if (!a.ask.secret) return a.typed.substr(0, bytes);
    std::string out;
    for (size_t at = 0; at < bytes; at = after(a.typed, at)) out += kDot;
    return out;
}

// Whether its file is the tab in front, or the notebook whose view is.
bool CellInputFeature::in_front(const Asking& a) const {
    Doc* const d = docs_.front_doc();
    if (!d) return false;
    if (d->id == a.doc) return true;
    const Doc* const nb = views_.nb_of(*d);
    return nb && nb->id == a.doc;
}

CellInputFeature::Asking* CellInputFeature::focused() {
    if (!focus_ || input_.keys_taken_elsewhere()) return nullptr;
    const auto it = std::ranges::find_if(asking_, [&](const Asking& a) { return a.doc == focus_->doc && a.ask.key == focus_->key && a.ask.number == focus_->number; });
    return it != asking_.end() && in_front(*it) ? &*it : nullptr;
}

void CellInputFeature::tick() {
    std::vector<Asking> now;
    for (Doc* d : docs_.open_docs()) {
        Asking one;
        one.doc = d->id;
        if (const KernelAsk* const ask = NotebookFeature::asks(*d, &one.line)) {
            one.ask = *ask;
            now.push_back(one);
        } else if (!d->nb && notes_.runs(*d)) {
            for (NoteRunFeature::Asking& a : notes_.asks(*d)) {
                one.ask = std::move(a.ask), one.line = a.line;
                now.push_back(one);
            }
        }
    }
    if (now.empty() && asking_.empty()) return;
    bool changed = now.size() != asking_.size();
    for (Asking& a : now) {
        const auto had = std::ranges::find_if(asking_, [&](const Asking& o) { return same(o, a); });
        if (had != asking_.end()) {
            changed |= had->line != a.line;
            const u64 line = a.line;
            a = std::move(*had);
            a.line = line;
            had->doc = 0;
            continue;
        }
        changed = true;
        a.ask.prompt = prompt_line(a.ask.prompt);
        const Focus at{a.doc, a.ask.key, a.ask.number};
        if (in_front(a)) {
            if (!input_.keys_taken_elsewhere() && typed_ns_ <= a.ask.since) focus_ = at;
        } else {
            const Doc* const d = docs_.find_doc(a.doc);
            const std::string name = d && !d->ed.path.empty() ? d->ed.path.substr(d->ed.path.find_last_of('/') + 1) : "A file";
            status_.notify_act(name + ": a cell waits for input" + (a.ask.prompt.empty() ? "" : ": " + a.ask.prompt), 0, "Answer", [this, at] { go(at.doc, at.key, at.number); });
        }
    }
    asking_ = std::move(now);
    if (focus_ && std::ranges::none_of(asking_, [&](const Asking& a) { return a.doc == focus_->doc && a.ask.key == focus_->key && a.ask.number == focus_->number; })) focus_.reset();
    if (changed) status_.redraw();
}

// ---------------------------------------------------------------- drawn

void CellInputFeature::paint(FrameDesc& fd) {
    for (Asking& a : asking_) a.w = 0;
    UiPaint* const ui = asking_.empty() ? nullptr : frame_.painter();
    if (!ui || !ui->ok()) return;
    const UiChrome c = frame_.chrome();
    const Asking* const keys = focused();
    for (Asking& a : asking_) {
        const Doc* const d = docs_.find_doc(a.doc);
        if (!d) continue;
        // Its file's view; where that is not on show, the notebook's.
        const TextView* v = nullptr;
        bool own = false;
        for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
            const TextView& one = fd.views[vi];
            Doc* const of = docs_.find_doc(one.grid.doc);
            if (!of || one.buf != &of->ed.buf) continue;
            if (of == d && !own) v = &one, own = true;
            else if (!v && views_.nb_of(*of) == d) v = &one;
        }
        if (!v) continue;
        const GridSpec& g = v->grid;
        const Font& font = v->font ? *v->font : frame_.font();
        const int cw = font.cell_w(), ch = font.cell_h(), px = std::max(1, frame_.pt(1)), h = ch + 6 * px;
        // Under the last row that is its cell's or before it: the cell may be folded, or have scrolled out of sight.
        int y = own ? v->y : v->y + v->h - h;
        for (u32 r = v->blank_rows; own && r < g.rows; ++r) {
            const u64 line = g.line_at(r - v->blank_rows);
            if (line > a.line || line >= d->ed.buf.line_count()) break;
            y = v->y + static_cast<int>(std::lround(static_cast<float>((r + 1) * static_cast<u32>(ch)) - v->origin[1])) + px;
        }
        y = std::clamp(y, v->y, std::max(v->y, v->y + v->h - h - px));
        const int lead = v->x + static_cast<int>(g.lead) * cw, wide = std::min(v->x + v->w - cw - lead, 80 * cw);
        if (wide < 8 * cw) continue;
        a.x = lead, a.y = y, a.w = wide, a.h = h;
        const bool on = &a == keys;
        const float pt = 0.76f * static_cast<float>(ch) * 10 / static_cast<float>(std::max(1, frame_.pt(10)));
        ui->after(0), ui->clip(v->x, v->y, v->x + v->w, v->y + v->h);
        ui->frame(a.x, y, wide, h, on ? c.accent : c.line, c.field, static_cast<float>(4 * px), on ? 2 * px : px);
        int x = a.x + cw;
        if (!a.ask.prompt.empty()) x += ui->code(x, y, h, a.ask.prompt, pt, c.muted, wide / 2) + cw;
        const int inner = std::max(a.x + wide - cw - x, cw);
        const std::string all = shown(a, a.typed.size());
        const int caret = ui->code_w(shown(a, a.caret), pt);
        a.left = std::clamp(a.left, std::max(caret - inner + 2 * px, 0), std::max(caret, 0));
        a.text_x = x - a.left;
        if (all.empty()) {
            const char* const hint = on ? "Return sends the line, Ctrl+D ends the input" : "Click here to type the cell's input";
            ui->text(x + 4 * px, y, h, hint, pt, c.faint, false, inner - 4 * px);
        } else {
            ui->clip(std::max(x, v->x), v->y, std::min(x + inner, v->x + v->w), v->y + v->h);
            ui->code(a.text_x, y, h, all, pt, c.text);
        }
        if (on) ui->rect(a.text_x + caret, y + h / 5, std::max(2 * px, 2), h * 3 / 5, c.accent);
        ui->unclip(), ui->over_popups();
    }
}

// ---------------------------------------------------------------- typed

void CellInputFeature::send(Asking& a, bool end) {
    const Asking was = a;
    focus_.reset();
    std::erase_if(asking_, [&](const Asking& o) { return same(o, was); });
    status_.redraw();
    Doc* const d = docs_.find_doc(was.doc);
    if (!d) return;
    if (d->nb) NotebookFeature::answer(*d, was.typed, end);
    else notes_.answer(*d, was.ask.key, was.typed, end);
}

bool CellInputFeature::text(const char* typed) {
    Asking* const a = asking_.empty() ? nullptr : focused();
    if (!a) return typed_ns_ = now_ns(), false;
    std::string s(typed);
    std::ranges::replace(s, '\t', ' ');
    std::erase_if(s, [](char c) { return static_cast<u8>(c) < 0x20; });
    if (a->typed.size() + s.size() > kMostTyped) return true;
    a->typed.insert(a->caret, s);
    a->caret += s.size();
    status_.redraw();
    return true;
}

bool CellInputFeature::key(const SDL_KeyboardEvent& k) {
    Asking* const a = asking_.empty() ? nullptr : focused();
    if (!a) return false;
    std::string& s = a->typed;
    const bool word = k.mod & kWordMod, line = k.mod & SDL_KMOD_GUI, held = k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI);
    const auto left = [&] {
        size_t at = before(s, a->caret);
        if (line) return size_t{0};
        while (word && at && s[at] == ' ') at = before(s, at);
        while (word && at && s[before(s, at)] != ' ') at = before(s, at);
        return at;
    };
    const auto right = [&] {
        size_t at = after(s, a->caret);
        if (line) return s.size();
        while (word && at < s.size() && s[at] != ' ') at = after(s, at);
        return at;
    };
    const auto drop = [&](size_t from, size_t to) { s.erase(from, to - from), a->caret = from; };
    switch (k.key) {
        case SDLK_ESCAPE: focus_.reset(); break;
        case SDLK_RETURN: case SDLK_KP_ENTER:
            if (held) return false;
            send(*a, false);
            return true;
        case SDLK_LEFT: a->caret = left(); break;
        case SDLK_RIGHT: a->caret = right(); break;
        case SDLK_HOME: a->caret = 0; break;
        case SDLK_END: a->caret = s.size(); break;
        case SDLK_BACKSPACE: drop(left(), a->caret); break;
        case SDLK_DELETE: drop(a->caret, right()); break;
        case SDLK_V: {
            if (!(k.mod & kPrimaryMod)) return !held;
            std::string clip = input_.clip_get();
            while (!clip.empty() && (clip.back() == '\n' || clip.back() == '\r')) clip.pop_back();
            std::erase(clip, '\r');
            std::ranges::replace(clip, '\n', ' ');
            (void)text(clip.c_str());
            return true;
        }
        case SDLK_D:
            if (!(k.mod & SDL_KMOD_CTRL)) return !held;
            if (s.empty()) send(*a, true);  // (as a terminal: the end only where nothing is typed)
            return true;
        case SDLK_U:
            if (!(k.mod & SDL_KMOD_CTRL)) return !held;
            drop(0, a->caret);
            break;
        case SDLK_TAB: case SDLK_UP: case SDLK_DOWN: case SDLK_PAGEUP: case SDLK_PAGEDOWN: return !held;
        default: return !held && (k.key < SDLK_F1 || k.key > SDLK_F12);  // (what it types comes as text)
    }
    status_.redraw();
    return true;
}

bool CellInputFeature::mouse_down(const SDL_MouseButtonEvent& b) {
    if (asking_.empty() || b.button != SDL_BUTTON_LEFT) return false;
    const int x = static_cast<int>(b.x * frame_.density()), y = static_cast<int>(b.y * frame_.density());
    for (Asking& a : asking_) {
        if (!a.w || x < a.x || x >= a.x + a.w || y < a.y || y >= a.y + a.h) continue;
        focus_ = Focus{a.doc, a.ask.key, a.ask.number};
        if (UiPaint* const ui = frame_.painter()) {  // (the caret put there)
            const float pt = 0.76f * static_cast<float>(a.h - 6 * std::max(1, frame_.pt(1))) * 10 / static_cast<float>(std::max(1, frame_.pt(10)));
            size_t at = 0;
            int was = 0;
            for (size_t k = 0;; k = after(a.typed, k)) {
                const int to = ui->code_w(shown(a, k), pt);
                if (a.text_x + (was + to) / 2 <= x) at = k;
                was = to;
                if (k >= a.typed.size()) break;
            }
            a.caret = at;
        }
        status_.redraw();
        return true;
    }
    if (focus_) focus_.reset(), status_.redraw();  // (the click goes on to what it is on)
    return false;
}

// ---------------------------------------------------------------- the command

void CellInputFeature::go(u64 doc, u64 key, i64 number) {
    tick();
    const auto it = std::ranges::find_if(asking_, [&](const Asking& a) { return a.doc == doc && a.ask.key == key && a.ask.number == number; });
    if (it == asking_.end()) return status_.notify("The cell no longer waits for input");
    if (!in_front(*it)) docs_.show_doc(doc);  // (the cursor stays: the box is on show wherever that is)
    focus_ = Focus{doc, key, number};
    status_.redraw();
}

void CellInputFeature::open() {
    tick();
    if (asking_.empty()) return status_.notify("No cell waits for input");
    const auto here = std::ranges::find_if(asking_, [&](const Asking& a) { return in_front(a); });
    const Asking& a = here != asking_.end() ? *here : asking_.front();
    go(a.doc, a.ask.key, a.ask.number);
}

std::string CellInputFeature::dump() const {
    std::string out;
    for (const Asking& a : asking_) {
        const bool on = focus_ && focus_->doc == a.doc && focus_->key == a.ask.key && focus_->number == a.ask.number && !input_.keys_taken_elsewhere() && in_front(a);
        const double k = static_cast<double>(frame_.density());
        char at[64] = "hidden";
        if (a.w) std::snprintf(at, sizeof at, "%.1f %.1f", (a.x + a.w / 2.0) / k, (a.y + a.h / 2.0) / k);
        std::string typed = shown(a, a.typed.size());
        out += std::to_string(a.line + 1) + " " + a.ask.prompt + (on ? "{" : "[") + typed + (on ? "}" : "]") + (a.ask.secret ? " secret" : "") + " at " + at + "\n";
    }
    return out;
}

}  // namespace blit
