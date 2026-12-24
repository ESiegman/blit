// The notes about where the cursor is (appnoteshere.hpp): the place read
// from the document in front, the index asked on its worker, the rows.
#include "appnoteshere.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <tuple>
#include <utility>

#include "appnotes.hpp"
#include "blitstate.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "keymods.hpp"
#include "look.hpp"
#include "mainqueue.hpp"
#include "notelinks.hpp"
#include "notesindex.hpp"
#include "pdftabs.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kRest = 120'000'000;        // (ns) the cursor at rest so long: asked
constexpr u64 kTyped = 400'000'000;       // and so long after a change to the text
constexpr u64 kLargestRead = 2u << 20;    // a file's tags are looked for in its comments up to here

}  // namespace

struct NotesHereFeature::Read {
    u64 generation = 0;
    std::string lang;
    NotePlaceText text;
};

NotesHereFeature::NotesHereFeature(NotesFeature& notes, BufferAccess& docs, Status& status, TaskRunner& tasks, Workspace& workspace, InputAccess& input, PanelHost& panels, FrameAccess& frame)
    : notes_(notes), docs_(docs), status_(status), tasks_(tasks), workspace_(workspace), input_(input), panels_(panels), frame_(frame) {}
NotesHereFeature::~NotesHereFeature() = default;

// ---------------------------------------------------------------- where

NotePlace NotesHereFeature::place_now(const Doc& d, const std::string& path) {
    NotePlace p;
    p.path = path;
    if (const std::string root = workspace_.front_folder(); !root.empty() && path.starts_with(root + "/")) p.rel = path.substr(root.size() + 1);
    if (note_file(path)) p.note = notes_.inside(path);
    if (d.pdf) p.page = static_cast<u32>(PdfTabs::page(*d.pdf) + 1);
    if (!d.has_own_text()) return p;
    const Buffer& b = d.ed.buf;
    const u64 cur = d.ed.cursor(), line = b.line_of(cur), start = b.line_start(line);
    p.line = p.first = p.last = static_cast<u32>(line);
    if (!p.note.empty() || cur - start > 10'000) return p;
    std::vector<NotePlaceScope> around;
    if (d.syntax.active())
        for (const SyntaxScope& s : d.syntax.structure().scopes)
            if (cur >= s.start && cur < s.end) around.push_back({s.name, s.kind, static_cast<u32>(b.line_of(s.start)), static_cast<u32>(b.line_of(std::max(s.start, s.end - 1)))});
    note_place_code(&p, b.text(start, std::min<u64>(d.ed.line_end(line) - start, 20'000)), cur - start, around, docs_.doc_language(d));
    if (!p.within.empty()) p.line = p.first;  // (moved about in it: the same place)
    return p;
}

u64 NotesHereFeature::gen() {
    const Doc* d = docs_.front_doc();
    if (!d) return gen_;
    const u64 at = d->pdf ? static_cast<u64>(PdfTabs::page(*d->pdf) + 1) : d->ed.cursor();
    const std::array<u64, 6> now{d->id, d->ed.revision(), d->hl_gen, at, notes_.index_gen(), d->loading};
    if (now != seen_) {
        const bool typed = now[0] == seen_[0] && now[1] != seen_[1], notes = now[4] != seen_[4];
        seen_ = now;
        // (A tab of no file, a terminal say: the last place stays.)
        std::string path = docs_.front_path();
        if (path.empty()) path = d->page_of;
        if (!path.empty() && !d->loading) {
            NotePlace p = place_now(*d, path);
            const bool other = p.path != want_.path;
            if (other || typed || notes || !known_ || std::tie(p.names, p.within, p.line, p.first, p.last, p.page) != std::tie(want_.names, want_.within, want_.line, want_.first, want_.last, want_.page))
                due_ns_ = now_ns() + (other || !known_ ? 0 : typed ? kTyped : kRest);
            want_ = std::move(p), want_doc_ = d->id;
        } else if (notes && !want_.path.empty()) {
            due_ns_ = now_ns() + kRest;
        }
    }
    tick();
    return gen_;
}

void NotesHereFeature::tick() {
    if (wait_ms() == 0) ask();
}

int NotesHereFeature::wait_ms() const {
    if (!due_ns_ || under_way_) return -1;
    const u64 now = now_ns();
    return now >= due_ns_ ? 0 : static_cast<int>((due_ns_ - now) / 1'000'000) + 1;
}

// ---------------------------------------------------------------- asked

void NotesHereFeature::ask() {
    due_ns_ = 0;
    no_folder_ = fs_kind(notes_.folder()) != 2 || !notes_.index();
    if (no_folder_) {
        known_ = true;
        place_ = want_;
        found_.clear();
        return rows_make();
    }
    under_way_ = true;
    // What its text says: read once for each change, on the worker.
    std::string text;
    u64 generation = 0;
    std::string lang;
    if (const Doc* d = docs_.find_doc(want_doc_); d && d->has_own_text() && d->ed.buf.size() <= kLargestRead) {
        generation = d->ed.buf.generation();
        lang = docs_.doc_language(*d);
        if (!read_ || read_->generation != generation || read_->lang != lang) text = d->ed.buf.text(0, d->ed.buf.size()), read_.reset();
    } else {
        read_ = std::make_shared<const Read>();
    }
    notes_.index()->look_up([this, place = want_, read = read_, text = std::move(text), generation, lang, hidden_gen = hidden_gen_, folder = notes_.index()->folder(), main = tasks_.main_queue().handle()](NotesDb* db) mutable {
        if (!read) read = std::make_shared<const Read>(Read{generation, lang, note_place_read(text, lang, !place.note.empty())});
        place.tags = read->text.tags, place.self = read->text.self;
        if (place.self)
            for (const NoteHeading& h : place.self->headings)
                if (h.line <= place.line) place.within = h.text, place.first = place.last = h.line;
        std::vector<NoteHere> found;
        if (db) (void)db->here(place, NoteNames(place.note.empty() ? std::vector<NoteInfo>() : db->notes(), folder), &found);
        StateDb* state = blit_state();
        main.post([this, place = std::move(place), read = std::move(read), found = std::move(found), hidden_gen, kept = state != nullptr, hidden = state ? notes_hidden_read(*state, folder) : NoteHidden()]() mutable {
            under_way_ = false;
            known_ = true;
            if (place.path != place_.path) sel_ = top_ = 0;
            place_ = std::move(place), read_ = std::move(read), found_ = std::move(found);
            if (kept && hidden_gen == hidden_gen_) hidden_ = std::move(hidden);  // (else one was hidden meanwhile: as it is here)
            rows_make();
        });
    });
}

void NotesHereFeature::rows_make() {
    // (The row chosen stays the one it was, where it is still there.)
    const auto id = [](const NoteHereRow& r, const std::vector<NoteHere>& notes) { return r.kind == NoteHereRow::kSection ? r.key : r.text + "\n" + (r.note < notes.size() ? notes[r.note].path : ""); };
    std::vector<NoteHereRow> rows = note_here_rows(found_, place_, hidden_, folded_);
    if (sel_ < rows_.size() && rows_[sel_].kind == NoteHereRow::kSection) {
        const std::string was = id(rows_[sel_], found_);
        for (u32 i = 0; i < rows.size(); ++i)
            if (id(rows[i], found_) == was) {
                sel_ = i;
                break;
            }
    }
    rows_ = std::move(rows);
    if (sel_ >= rows_.size()) sel_ = rows_.empty() ? 0 : static_cast<u32>(rows_.size() - 1);
    ++gen_;
    status_.redraw();
}

void NotesHereFeature::hide(bool everywhere) {
    if (sel_ >= rows_.size() || rows_[sel_].kind == NoteHereRow::kSection) return;
    const NoteHereRow row = rows_[sel_];
    const std::string note = found_[row.note].path, folder = notes_.index() ? notes_.index()->folder() : notes_.folder();
    StateDb* db = blit_state();
    bool kept = true;
    ++hidden_gen_;
    if (row.hidden) {
        for (const std::string& file : {place_.path, std::string()})
            if (hidden_.erase({note, file}) && db) kept &= notes_hidden_set(*db, folder, note, file, false);
    } else {
        const std::string file = everywhere ? std::string() : place_.path;
        hidden_.emplace(note, file);
        if (db) kept = notes_hidden_set(*db, folder, note, file, true);
        // (On to what comes after it.)
        while (sel_ > 0 && rows_[sel_].kind != NoteHereRow::kNote) --sel_;
    }
    rows_make();
    if (!db || !kept) status_.notify("This is not kept past this session: blit's state could not be written", 1);
}

void NotesHereFeature::renamed(const std::string& from, const std::string& to) {
    StateDb* db = blit_state();
    if (!db) return;
    ++hidden_gen_;
    (void)notes_hidden_moved(*db, notes_.folder(), from, to);
    hidden_ = notes_hidden_read(*db, notes_.folder());
}

// ---------------------------------------------------------------- the tab

void NotesHereFeature::draw(TextBox& box, bool focused) {
    Font& font = frame_.font();
    const u32 cols = box.cols, rows = box.rows, n = static_cast<u32>(rows_.size());
    std::string title = place_.path.empty() ? "Notes" : place_.title();
    if (place_.page || !place_.within.empty()) title += ": " + place_.here();
    put(box, font, 1, 0, fit_text(title, cols), ink::kHeading);
    body_ = rows > 3 ? rows - 3 : 0;
    if (rows_.empty()) {
        const std::string why = !known_ ? (want_.path.empty() ? "Open a file: the notes about it, and about what the cursor is in, are listed here." : "Reading\xE2\x80\xA6")
                                : no_folder_ ? "There are no notes yet. \"New note\xE2\x80\xA6\" makes the first."
                                             : "No notes about this yet: one that links to the file, names it or what the cursor is in, or shares a tag with it is listed here.";
        u32 y = 2;
        for (const std::string& line : wrap_words(why, cols))
            if (y + 1 < rows) put(box, font, y++, 0, line, ink::kMuted);
        return;
    }
    if (std::exchange(to_sel_, false) && body_) top_ = std::clamp(top_, sel_ + 1 > body_ ? sel_ + 1 - body_ : 0, sel_);
    top_ = std::min(top_, n > body_ ? n - body_ : 0);
    for (u32 r = 0; r < body_ && top_ + r < n; ++r) {
        const NoteHereRow& row = rows_[top_ + r];
        const u32 y = 2 + r, at = std::min(row.kind == NoteHereRow::kSection || row.kind == NoteHereRow::kNote ? 2u : 4u, cols / 2), cw = static_cast<u32>(row.count.size());
        const u32 room = cols > at + cw + 1 ? cols - at - (cw ? cw + 1 : 0) : 1;
        if (row.kind == NoteHereRow::kSection) put(box, font, y, 0, row.open ? "\xE2\x96\xBE" : "\xE2\x96\xB8", ink::kMuted);
        if (row.kind == NoteHereRow::kLine) {
            const NoteHit& h = found_[row.note].hits[row.hit].at;
            put_found(box, font, y, at, room, h.text, h.marks.empty() ? std::pair<u32, u32>() : h.marks[0]);
        } else {
            put(box, font, y, at, fit_text(row.text, room), row.kind == NoteHereRow::kSection ? ink::kHeading : row.kind == NoteHereRow::kNote && !row.hidden ? ink::kText : ink::kMuted);
        }
        if (cw && cols > at + cw) put(box, font, y, cols - cw, row.count, ink::kMuted);
        if (top_ + r != sel_) continue;
        if (focused) box.select_row(y);
        else
            for (u32 k = 0; k < cols; ++k) box.cells[static_cast<size_t>(y) * cols + k] |= kCellHover;
    }
    static constexpr Hint kSection[] = {{"Enter", "open or shut"}}, kNote[] = {{"Enter", "open"}, {"x", "hide"}, {"Shift+X", "for all files"}}, kOff[] = {{"Enter", "open"}, {"x", "show again"}};
    const bool section = rows_[sel_].kind == NoteHereRow::kSection;
    const std::vector<Hint> hints = fit_hints(section ? std::span<const Hint>(kSection) : rows_[sel_].hidden ? std::span<const Hint>(kOff) : std::span<const Hint>(kNote), cols, font);
    if (rows > 3) put_hints(box, font, rows - 1, 0, hints);
}

void NotesHereFeature::fold(int open) {
    if (sel_ >= rows_.size()) return;
    if (rows_[sel_].kind != NoteHereRow::kSection || (!rows_[sel_].open && open == 0)) {  // (Left: to what it is in)
        if (open != 0) return;
        const bool line = rows_[sel_].kind == NoteHereRow::kLine || rows_[sel_].kind == NoteHereRow::kAlso;
        for (u32 i = sel_; i-- > 0;)
            if (rows_[i].kind == NoteHereRow::kSection || (line && rows_[i].kind == NoteHereRow::kNote)) return void(sel_ = i);
        return;
    }
    const NoteHereRow& row = rows_[sel_];
    if (open == (row.open ? 1 : 0)) return;
    const std::string key = row.key;
    if (!folded_.erase(key)) folded_.insert(key);
    rows_make();
}

void NotesHereFeature::open_row() {
    if (sel_ >= rows_.size()) return;
    const NoteHereRow row = rows_[sel_];
    if (row.kind == NoteHereRow::kSection) return fold(-1);
    const NoteHit& h = found_[row.note].hits[row.kind == NoteHereRow::kLine ? row.hit : 0].at;
    const std::string path = notes_.folder() + "/" + h.path;
    const u64 line = h.line, col = h.col;
    panels_.panel_focus(false);
    input_.remember_place();
    docs_.open_at(path, line, col);
}

bool NotesHereFeature::key(const SDL_KeyboardEvent& k) {
    if (k.mod & (kPrimaryMod | SDL_KMOD_ALT | SDL_KMOD_CTRL)) return false;
    const u32 n = static_cast<u32>(rows_.size()), page = std::max(1u, body_);
    switch (k.key) {
        case SDLK_UP: sel_ = n ? (sel_ + n - 1) % n : 0; break;
        case SDLK_DOWN: sel_ = n ? (sel_ + 1) % n : 0; break;
        case SDLK_PAGEUP: sel_ = sel_ > page ? sel_ - page : 0; break;
        case SDLK_PAGEDOWN: sel_ = n ? std::min(n - 1, sel_ + page) : 0; break;
        case SDLK_HOME: sel_ = 0; break;
        case SDLK_END: sel_ = n ? n - 1 : 0; break;
        case SDLK_RIGHT: fold(1); break;
        case SDLK_LEFT: fold(0); break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER: open_row(); break;
        case SDLK_X: hide((k.mod & SDL_KMOD_SHIFT) != 0); break;
        default: return false;
    }
    to_sel_ = true;
    ++gen_;
    status_.redraw();
    return true;
}

void NotesHereFeature::click(int row, const SDL_MouseButtonEvent& b) {
    if (b.button != SDL_BUTTON_LEFT || row < 2 || static_cast<u32>(row) - 2 >= body_) return;
    const u32 i = top_ + static_cast<u32>(row) - 2;
    if (i >= rows_.size()) return;
    sel_ = i;
    if (rows_[i].kind == NoteHereRow::kSection || b.clicks >= 2) open_row();  // (a note, twice: it opens)
    ++gen_;
    status_.redraw();
}

void NotesHereFeature::wheel(float dy) {
    const i64 most = static_cast<i64>(rows_.size()) - body_, by = static_cast<i64>(dy > 0 ? dy + 0.5f : dy - 0.5f);
    top_ = static_cast<u32>(std::clamp<i64>(static_cast<i64>(top_) - by, 0, std::max<i64>(most, 0)));
    ++gen_;
    status_.redraw();
}

std::string NotesHereFeature::dump() const {
    std::string out = place_.path.empty() ? "nowhere" : place_.title() + (place_.page || !place_.within.empty() ? ": " + place_.here() : "");
    for (const NoteHereRow& r : rows_) out += " | " + std::string(r.kind == NoteHereRow::kSection ? 0 : r.kind == NoteHereRow::kNote ? 2 : 4, ' ') + r.text + (r.count.empty() ? "" : " (" + r.count + ")");
    return out + (no_folder_ ? " | no folder" : rows_.empty() ? " | none" : "");
}

}  // namespace blit
