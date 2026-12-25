// Bookmarks: a line kept with a note, a star beside its number, all of a
// project's listed in the side panel's Bookmarks tab, which the drawer shows
// too. They are in blit's own state.db (bookmarks.hpp), so they are there in
// the next session and in every window.
//
// A bookmark is a place in its file's text and moves with it as it is
// edited (BookmarkPlace). What its line and those around it say is kept as
// the file is saved; a file opened, read again or listed after something
// else wrote it has its bookmarks found again by that (bookmark_find). One
// whose line has gone stays where the line was, and says so.
#include "appbookmarks.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <cmath>

#include "blitstate.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "keymods.hpp"
#include "look.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kTextMost = 64u << 20;  // (a larger file's bookmarks stay at their line numbers)
constexpr u64 kLookMost = 8u << 20;   // (a file not open is not read for them past this)
constexpr u64 kPutMost = 1u << 20;    // (text put in is not looked through for a lost line past this)
constexpr u64 kLineMost = 4096;

bool follows_text(const Doc& d) { return d.title.empty() && !d.ed.path.empty() && !d.loading && d.has_own_text() && !d.hex; }

i64 now_ms() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }

u64 text_start(const Buffer& b, u64 line_start, u64 line_end) {
    const std::string lead = b.text(line_start, std::min(line_end - line_start, kLineMost));
    const size_t at = lead.find_first_not_of(" \t");
    return at == std::string::npos ? line_end : line_start + at;
}

// A buffer's lines, a line read at a time (each good until the next is asked for).
BookmarkLines lines_in(const Editor& ed) {
    return {ed.buf.line_count(), [&ed, held = std::make_shared<std::string>()](u64 i) {
                const u64 start = ed.buf.line_start(i);
                *held = ed.buf.text(start, std::min(ed.line_end(i) - start, kLineMost));
                return std::string_view(*held);
            }};
}

}  // namespace

// A document whose file has bookmarks: its editor listened to, their places in it.
struct BookmarksFeature::Follow final : EditListener {
    BookmarksFeature* of = nullptr;
    Editor* ed = nullptr;
    std::string raw, full;  // its path, and the whole of it
    u64 openings = ~0ull, set = 0;
    std::vector<BookmarkPlace> places;
    bool edited = false;  // since the places were last read into the bookmarks
    bool as_saved = false;  // the text was its file's when last looked at
    bool owed = false;    // and what was read is not written yet: once the file is as it is saved

    void before_edit(u64 off, u64 remove_len) override {
        for (BookmarkPlace& p : places) {
            const u64 line = ed->buf.line_of(std::min(p.at, ed->buf.size())), ls = ed->buf.line_start(line), le = ed->line_end(line);
            bookmark_before(&p, off, remove_len, ls, le, text_start(ed->buf, ls, le));
        }
    }
    void on_edit(const TextEdit& e) override {
        std::string put;
        u64 put_at = e.start;
        if (e.new_end > e.start && e.new_end - e.start <= kPutMost && std::ranges::any_of(places, [](const BookmarkPlace& p) { return p.going || p.lost; })) {
            put_at = ed->buf.line_start(ed->buf.line_of(e.start));
            put = ed->buf.text(put_at, ed->line_end(ed->buf.line_of(e.new_end)) - put_at);
        }
        for (BookmarkPlace& p : places) {
            const Bookmark* b = of->find(p.id);
            bookmark_after(&p, e.start, e.old_end, e.new_end, put, put_at, b ? std::string_view(b->anchor.text) : std::string_view());
        }
        edited = true;
    }
};

BookmarksFeature::BookmarksFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, TaskRunner& tasks, InputAccess& input)
    : docs_(docs), panels_(panels), status_(status), workspace_(workspace), tasks_(tasks), input_(input) {}
BookmarksFeature::~BookmarksFeature() = default;

Bookmark* BookmarksFeature::find(i64 id) {
    const auto it = std::ranges::find(all_, id, &Bookmark::id);
    return it == all_.end() ? nullptr : &*it;
}

void BookmarksFeature::changed(bool set) {
    ++gen_;
    if (set) ++set_gen_;
    status_.redraw();
}

// All of them read now, if they have not been.
void BookmarksFeature::load() {
    if (read_ == kRead) return;
    StateDb* db = blit_state();
    take(db ? bookmarks_read(*db) : std::vector<Bookmark>());
}

// The database's rows, in place of those here; one whose file is open is
// where its text has it, whatever its row says.
void BookmarksFeature::take(std::vector<Bookmark> rows) {
    read_ = kRead;
    for (Bookmark& b : rows)
        if (const Bookmark* now = find(b.id); now && follow_of(b.path)) b.line = now->line, b.anchor = now->anchor, b.lost = now->lost;
    for (Bookmark& b : all_)
        if (b.id < 0) rows.push_back(std::move(b));
    all_ = std::move(rows);
    changed(true);
}

void BookmarksFeature::write(Bookmark& b) {
    if (StateDb* db = blit_state()) {
        if (bookmark_keep(*db, &b, now_ms())) return;
        if (b.id == 0) status_.notify("The bookmark is not kept past this session: blit's state could not be written", 1);
    }
    if (b.id == 0) b.id = --made_here_;
}

BookmarksFeature::Follow* BookmarksFeature::follow_of(const std::string& path) {
    for (const auto& [id, f] : follows_)
        if (f->full == path && f->openings != ~0ull) return f.get();
    return nullptr;
}

// ---------------------------------------------------------------- following

void BookmarksFeature::sync() {
    if (read_ != kRead) {
        if (read_ == kReading) return;
        read_ = kReading;
        tasks_.job([this](std::stop_token) -> std::function<void()> {
            StateDb* db = blit_state();
            return [this, rows = db ? bookmarks_read(*db) : std::vector<Bookmark>()]() mutable {
                if (read_ != kRead) take(std::move(rows));
            };
        });
        return;
    }
    if (all_.empty() && follows_.empty()) return;
    for (Doc* d : docs_.open_docs()) {
        if (!follows_text(*d)) continue;
        std::unique_ptr<Follow>& f = follows_[d->id];
        if (!f) f = std::make_unique<Follow>();
        if (f->ed != &d->ed || f->raw != d->ed.path) {  // (just opened, or saved under another name)
            f->of = this;
            f->ed = &d->ed;
            if (f->owed) undo_moves(*f);  // (the old file is as it was saved)
            f->raw = d->ed.path;
            f->full = full_path(d->ed.path);
            f->openings = ~0ull;
        }
        if (f->openings != d->ed.openings() || f->set != set_gen_) attach(*f);
        settle(*f);
        if (going_ && docs_.front_id() == d->id) {
            const i64 id = std::exchange(going_, 0);
            if (const Bookmark* b = find(id); b && b->path == f->full) go(id);
        }
    }
}

// The bookmarks of a document's file that have no place in it yet given one.
void BookmarksFeature::attach(Follow& f) {
    Editor& ed = *f.ed;
    if (f.openings != ed.openings()) f.places.clear();  // (another text: they are looked for in it)
    f.openings = ed.openings();
    f.set = set_gen_;
    std::erase_if(f.places, [&](const BookmarkPlace& p) {
        const Bookmark* b = find(p.id);
        return !b || b->path != f.full;
    });
    std::string text;
    std::vector<std::string_view> lines;
    for (const Bookmark& b : all_) {
        if (b.path != f.full || std::ranges::find(f.places, b.id, &BookmarkPlace::id) != f.places.end()) continue;
        BookmarkFound at{std::min(b.line, ed.buf.line_count() - 1), !b.lost};
        if (ed.buf.size() <= kTextMost) {
            if (lines.empty()) text = ed.buf.text(0, ed.buf.size()), lines = str_split(text, '\n');
            at = bookmark_find(bookmark_lines(lines), b.anchor, b.line);
        }
        const u64 ls = ed.buf.line_start(at.line);
        f.places.push_back({b.id, text_start(ed.buf, ls, ed.line_end(at.line)), !at.sure, false});
        f.edited = true;
    }
    if (f.places.empty()) ed.unlisten(&f);
    else ed.listen(&f);
}

// The bookmarks brought up to where their places are now, with what is said there.
void BookmarksFeature::capture(Follow& f) {
    f.edited = false;
    const Editor& ed = *f.ed;
    const BookmarkLines lines = lines_in(ed);
    bool moved = false;
    for (BookmarkPlace& p : f.places) {
        Bookmark* b = find(p.id);
        if (!b) continue;
        const u64 line = ed.buf.line_of(std::min(p.at, ed.buf.size()));
        BookmarkAnchor now = p.lost ? b->anchor : bookmark_anchor(lines, line);
        if (!p.lost) p.at = text_start(ed.buf, ed.buf.line_start(line), ed.line_end(line));
        if (b->line == line && b->lost == p.lost && b->anchor == now) continue;
        b->line = line;
        b->lost = p.lost;
        b->anchor = std::move(now);
        moved = f.owed = true;
    }
    if (moved) changed(false);
}

// The places looked for in the whole text by what their bookmarks say (`lost`:
// only those whose line has gone).
void BookmarksFeature::seek(Follow& f, bool lost) {
    if (f.ed->buf.size() > kTextMost) return;
    const std::string text = f.ed->buf.text(0, f.ed->buf.size());
    const std::vector<std::string_view> lines = str_split(text, '\n');
    for (BookmarkPlace& p : f.places) {
        const Bookmark* b = find(p.id);
        if (!b || (lost && !p.lost)) continue;
        const BookmarkFound at = bookmark_find(bookmark_lines(lines), b->anchor, b->line);
        if (lost && !at.sure) continue;
        p.at = f.ed->buf.line_start(at.line);
        p.lost = !at.sure;
    }
}

void BookmarksFeature::settle(Follow& f, bool by_us) {
    // (Its file changed by something else, and read again in place: those
    // edits are lines lined up, which may take one line for another. Each
    // bookmark is looked for in the whole of it, by what was said there.)
    if (f.edited && f.as_saved && !by_us && !f.ed->modified()) seek(f, false);
    f.as_saved = !f.ed->modified();
    if (f.edited) capture(f);
    if (!f.owed || f.ed->modified()) return;
    // (As it is on disk: one whose line went is looked for once more in all
    // of it, as a line moved by another program is.)
    f.owed = false;
    if (std::ranges::any_of(f.places, &BookmarkPlace::lost)) {
        seek(f, true);
        capture(f);
        f.owed = false;
    }
    for (const BookmarkPlace& p : f.places)
        if (Bookmark* b = find(p.id)) write(*b);
}

void BookmarksFeature::saved(const std::string& path) {
    for (const auto& [id, f] : follows_)
        if (f->raw == path && f->openings != ~0ull && docs_.find_doc(id)) settle(*f, true);
}

// A document's bookmarks back where its file as saved has them.
void BookmarksFeature::undo_moves(Follow& f) {
    f.owed = f.edited = false;
    StateDb* db = blit_state();
    if (!db) return;
    for (Bookmark& row : bookmarks_read(*db)) {
        if (std::ranges::find(f.places, row.id, &BookmarkPlace::id) == f.places.end()) continue;
        if (Bookmark* b = find(row.id)) b->line = row.line, b->anchor = std::move(row.anchor), b->lost = row.lost;
    }
}

// A document closed: with changes thrown away, its bookmarks are where the file has them.
void BookmarksFeature::doc_closed(const Doc& d) {
    const auto it = follows_.find(d.id);
    if (it == follows_.end()) return;
    Follow& f = *it->second;
    settle(f);
    f.ed->unlisten(&f);
    if (f.owed) undo_moves(f);
    follows_.erase(it);
    changed(false);
}

void BookmarksFeature::renamed(const std::string& from, const std::string& to) {
    load();
    bool any = false;
    for (Bookmark& b : all_) {
        if (b.path != from && !b.path.starts_with(from + "/")) continue;
        b.path = to + b.path.substr(from.size());
        write(b);
        any = true;
    }
    if (any) changed(true);
}

// The files that are not open looked at, off the main thread: a bookmark's
// line may have moved in one since, or the file may have gone.
void BookmarksFeature::look_again() {
    std::vector<Bookmark> ask;
    for (const Bookmark& b : all_)
        if (!is_remote(b.path) && !follow_of(b.path)) ask.push_back(b);
    if (ask.empty()) return;
    tasks_.job([this, ask = std::move(ask)](std::stop_token stop) -> std::function<void()> {
        std::vector<Bookmark> now;
        std::set<std::string> gone;
        std::string path, text;
        std::vector<std::string_view> lines;
        for (const Bookmark& b : ask) {  // (by their files)
            if (stop.stop_requested()) return {};
            if (b.path != path) {
                path = b.path;
                text.clear();
                lines.clear();
                if (fs_kind(path) == 0) gone.insert(path);
                else if (fs_read(path, &text, kLookMost + 1) && text.size() <= kLookMost) lines = str_split(text, '\n');
            }
            if (lines.empty()) continue;
            const BookmarkFound at = bookmark_find(bookmark_lines(lines), b.anchor, b.line);
            if (at.line == b.line && at.sure == !b.lost) continue;
            Bookmark& to = now.emplace_back(b);
            to.line = at.line;
            to.lost = !at.sure;
            if (at.sure) to.anchor = bookmark_anchor(bookmark_lines(lines), at.line);
        }
        return [this, now = std::move(now), gone = std::move(gone)] {
            bool any = missing_ != gone;
            missing_ = gone;
            for (const Bookmark& to : now)
                if (Bookmark* b = find(to.id); b && b->path == to.path && !follow_of(b->path)) {
                    b->line = to.line, b->lost = to.lost, b->anchor = to.anchor;
                    write(*b);
                    any = true;
                }
            if (any) changed(false);
        };
    });
}

// ---------------------------------------------------------------- the commands

// The bookmark on a line of a document (0: none).
i64 BookmarksFeature::at_line(const Doc& d, u64 line) {
    const auto it = follows_.find(d.id);
    if (it == follows_.end()) return 0;
    for (const BookmarkPlace& p : it->second->places)
        if (d.ed.buf.line_of(std::min(p.at, d.ed.buf.size())) == line) return p.id;
    return 0;
}

void BookmarksFeature::here() {
    load();
    const Doc* d = docs_.front_doc();
    if (!d || !follows_text(*d)) return status_.notify("Only a line of a file can be bookmarked (a new file: once it is saved)", 1);
    sync();
    const u64 line = docs_.front_cursor_line();
    note_ask(at_line(*d, line), full_path(d->ed.path), line, d->id);
}

// A bookmark's note asked for; id 0: a new one, on that line of that document.
void BookmarksFeature::note_ask(i64 id, const std::string& path, u64 line, u64 doc) {
    const Bookmark* b = find(id);
    const std::string where = std::string(path_base(path)) + ":" + std::to_string(line + 1);
    status_.ask(b ? "Note of the bookmark at " + where : "Bookmark " + where + " with a note (or none)", b ? b->note : std::string(), [this, id, path, line, doc](const std::string& note) {
        if (Bookmark* const old = find(id)) {
            old->note = bookmark_trim(note);
            write(*old);
            return changed(false);
        }
        const Doc* d = docs_.find_doc(doc);
        if (id || !d || line >= d->ed.buf.line_count()) return;
        Bookmark made;
        made.path = path;
        made.line = line;
        made.note = bookmark_trim(note);
        made.anchor = bookmark_anchor(lines_in(d->ed), line);
        write(made);
        chosen_ = made.id;
        all_.push_back(std::move(made));
        changed(true);
    });
}

void BookmarksFeature::remove_here() {
    load();
    sync();
    const Doc* d = docs_.front_doc();
    const i64 id = d ? at_line(*d, docs_.front_cursor_line()) : 0;
    if (!id) return status_.notify("No bookmark on this line");
    remove(id);
}

void BookmarksFeature::remove(i64 id) {
    const Bookmark* b = find(id);
    if (!b) return;
    removed_ = *b;
    if (StateDb* db = blit_state(); db && id > 0) (void)bookmark_forget(*db, id);
    std::erase_if(all_, [&](const Bookmark& o) { return o.id == id; });
    changed(true);
}

void BookmarksFeature::put_back() {
    if (!removed_) return;
    Bookmark b = std::move(*removed_);
    removed_.reset();
    b.id = 0;
    write(b);
    chosen_ = b.id;
    all_.push_back(std::move(b));
    changed(true);
}

// The next in the list's order from the cursor's place in it, and round.
void BookmarksFeature::step(int by) {
    load();
    sync();
    const std::string* root = workspace_.open_folder();
    const std::string file = docs_.front_file();
    Bookmark cursor;
    if (!file.empty()) cursor.path = full_path(file);
    cursor.line = docs_.front_cursor_line();
    std::vector<Bookmark> with = all_;
    with.push_back(cursor);
    std::vector<size_t> order;
    size_t before = 0;  // (how many are before the cursor)
    for (const BookmarkRow& r : bookmark_rows(with, root ? *root : std::string(), true)) {
        if (r.heading) continue;
        if (r.mark == all_.size()) before = order.size();
        else if (const Bookmark& b = all_[r.mark]; (b.path != cursor.path || b.line != cursor.line) && (!root || b.path == cursor.path || b.path.starts_with(*root + "/"))) order.push_back(r.mark);
    }
    if (order.empty()) return status_.notify(all_.empty() ? "No bookmarks yet: \"Bookmark this line\" makes one" : "No other bookmark here");
    go(all_[order[(by > 0 ? before : before + order.size() - 1) % order.size()]].id);
}

// A bookmark's line shown, found in its file as it is now.
void BookmarksFeature::go(i64 id) {
    const Bookmark* b = find(id);
    if (!b) return;
    chosen_ = id;
    ++gen_;
    u64 col = 0;
    if (const Follow* f = follow_of(b->path)) {
        for (const BookmarkPlace& p : f->places)
            if (p.id == id && !p.lost) col = p.at - f->ed->buf.line_start(f->ed->buf.line_of(p.at));
    } else if (is_remote(b->path)) {
        going_ = id;  // (looked for in it once it is here: sync)
    } else if (fs_kind(b->path) == 0) {
        missing_.insert(b->path);
        return status_.notify(b->path + " is not there any more", 1);
    } else if (std::string text; fs_read(b->path, &text, kTextMost + 1) && text.size() <= kTextMost) {
        const std::vector<std::string_view> lines = str_split(text, '\n');
        Bookmark& to = *find(id);
        const BookmarkFound at = bookmark_find(bookmark_lines(lines), to.anchor, to.line);
        if (at.line != to.line || at.sure == to.lost) {
            to.line = at.line;
            to.lost = !at.sure;
            write(to);
        }
        if (at.sure && at.line < lines.size()) col = std::min(lines[at.line].find_first_not_of(" \t"), lines[at.line].size());
    }
    const std::string path = b->path;
    const u64 line = b->line;
    if (b->lost) status_.notify("The bookmarked line is gone from " + std::string(path_base(path)) + ": this is where it was", 1);
    input_.jump_record();
    panels_.panel_focus(false);
    docs_.open_at(path, line, col);
}

// ---------------------------------------------------------------- the tab

const std::vector<BookmarkRow>& BookmarksFeature::rows() {
    const std::string* root = workspace_.open_folder();
    const std::string in = root ? *root : std::string();
    if (rows_gen_ == gen_ && rows_root_ == in) return rows_;
    rows_gen_ = gen_;
    rows_root_ = in;
    rows_ = bookmark_rows(all_, in, everywhere_ || in.empty());
    for (size_t i = 0; i < rows_.size(); ++i)
        if (!rows_[i].heading && all_[rows_[i].mark].id == chosen_) sel_ = i;
    if (sel_ >= rows_.size()) sel_ = rows_.empty() ? 0 : rows_.size() - 1;
    if (!rows_.empty() && rows_[sel_].heading) ++sel_;  // (each heading has one under it)
    chosen_ = rows_.empty() ? 0 : all_[rows_[sel_].mark].id;
    return rows_;
}

// Shown: what other windows did read too, and the files not open looked at.
void BookmarksFeature::shown() {
    if (StateDb* db = blit_state()) take(bookmarks_read(*db));
    else load();
    look_again();
}

void BookmarksFeature::choose(i64 to, int way) {
    const std::vector<BookmarkRow>& r = rows();
    const i64 n = static_cast<i64>(r.size());
    if (!n) return;
    to = std::clamp<i64>(to, 0, n - 1);
    if (r[static_cast<size_t>(to)].heading) to = to + way > 0 && to + way < n ? to + way : to + 1;
    sel_ = static_cast<size_t>(to);
    chosen_ = all_[r[sel_].mark].id;
    ++gen_;
    status_.redraw();
}

void BookmarksFeature::draw(TextBox& box, Font& font, bool focused, const std::function<void(u32, u32, const std::string&, u32, Ink)>& name_at) {
    load();
    const std::vector<BookmarkRow>& list = rows();
    const u32 cols = box.cols, height = box.rows;
    first_ = 3;
    body_ = height > first_ + 2 ? height - first_ - 2 : 0;
    const size_t shown = static_cast<size_t>(std::ranges::count(list, false, &BookmarkRow::heading));
    if (!all_.empty()) {
        std::string head = std::to_string(shown) + (shown == 1 ? " bookmark" : " bookmarks");
        if (rows_root_.empty() || everywhere_) head += ", every folder's";
        else if (shown < all_.size()) head += " here, " + std::to_string(all_.size() - shown) + " elsewhere";
        put(box, font, 1, 0, fit_text(head, cols), ink::kMuted);
    }
    if (list.empty()) {
        u32 y = first_;
        const std::string keys = input_.command_keys_shown("Bookmark this line\xE2\x80\xA6");
        for (const std::string& line : wrap_words(all_.empty() ? "No bookmarks. \"Bookmark this line\"" + (keys.empty() ? "" : " (" + keys + ")") + " keeps the cursor's line here, with a note." : std::string("No bookmarks in this folder."), cols))
            if (y + 1 < height) put(box, font, y++, 0, line, ink::kMuted);
    }
    if (sel_ < top_) top_ = sel_;
    if (top_ == 1 && sel_ == 1) top_ = 0;  // (the first: its heading with it)
    if (body_ && sel_ >= top_ + body_) top_ = sel_ - body_ + 1;
    if (top_ + body_ > list.size()) top_ = list.size() > body_ ? list.size() - body_ : 0;
    u32 digits = 1;
    for (const BookmarkRow& r : list)
        if (!r.heading) digits = std::max(digits, static_cast<u32>(std::to_string(all_[r.mark].line + 1).size()));
    for (u32 i = 0; i < body_ && top_ + i < list.size(); ++i) {
        const BookmarkRow& r = list[top_ + i];
        const Bookmark& b = all_[r.mark];
        const u32 y = first_ + i;
        if (r.heading) {
            const bool gone = missing_.contains(b.path);
            const std::string right = gone ? "not there" : std::to_string(r.count);
            const u32 rw = width_of(right);
            const u32 c = put(box, font, y, 0, fit_text(r.text, cols > rw + 2 ? cols - rw - 2 : 1), ink::kHeading);
            if (c + 1 + rw <= cols) put(box, font, y, c + 1, right, gone ? ink::kError : ink::kMuted);
            continue;
        }
        const std::string number = std::to_string(b.line + 1);
        put(box, font, y, 1 + digits - static_cast<u32>(number.size()), number, b.lost ? ink::kError : ink::kMuted);
        // (The note, then what the line says as far as there is room.)
        const u32 x = digits + 3, room = cols > x ? cols - x : 1;
        std::string says = b.lost ? "(line gone) " + b.anchor.text : b.anchor.text;
        std::ranges::replace(says, '\t', ' ');
        if (b.note.empty()) {
            name_at(y, x, says.empty() ? "(an empty line)" : says, room, b.lost ? ink::kError : says.empty() ? ink::kMuted : ink::kText);
        } else {
            name_at(y, x, b.note, room, ink::kText);
            if (const u32 used = width_of(b.note) + 2; used + 6 < room) put(box, font, y, x + used, fit_text(says, room - used), b.lost ? ink::kError : ink::kMuted);
        }
        if (top_ + i == sel_) {
            if (focused) box.select_row(y);
            else
                for (u32 k = 0; k < cols; ++k) box.cells[static_cast<size_t>(y) * cols + k] |= kCellHover;
        }
    }
    std::vector<Hint> keys;
    if (!list.empty()) keys = {{"Enter", "open"}, {"e", "note"}, {"d", "delete"}};
    if (removed_) keys.push_back({"u", "put back"});
    if (!rows_root_.empty()) keys.push_back({"a", everywhere_ ? "this folder" : "every folder"});
    if (height > 3) put_hints(box, font, height - 1, 0, fit_hints(keys, cols, font));
}

bool BookmarksFeature::key(const SDL_KeyboardEvent& k) {
    if (k.mod & (kPrimaryMod | SDL_KMOD_CTRL | SDL_KMOD_ALT)) return false;
    const std::vector<BookmarkRow>& list = rows();
    const i64 at = static_cast<i64>(sel_), page = std::max<i64>(body_, 2) - 1;
    const i64 id = list.empty() ? 0 : all_[list[sel_].mark].id;
    switch (k.key) {
        case SDLK_UP:
        case SDLK_K: choose(at - 1, -1); break;
        case SDLK_DOWN:
        case SDLK_J: choose(at + 1, 1); break;
        case SDLK_PAGEUP: choose(at - page, -1); break;
        case SDLK_PAGEDOWN: choose(at + page, 1); break;
        case SDLK_HOME: choose(0, 1); break;
        case SDLK_END: choose(static_cast<i64>(list.size()), -1); break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER: go(id); break;
        case SDLK_E:
            if (const Bookmark* b = find(id)) note_ask(id, b->path, b->line, 0);
            break;
        case SDLK_D:
        case SDLK_DELETE: remove(id); break;
        case SDLK_U: put_back(); break;
        case SDLK_A:
            everywhere_ = !everywhere_;
            changed(false);
            break;
        default: return false;
    }
    return true;
}

// A click chooses a bookmark, twice opens it.
void BookmarksFeature::click(int row, const SDL_MouseButtonEvent& b) {
    const i64 r = static_cast<i64>(row) - first_;
    if (b.button != SDL_BUTTON_LEFT || r < 0 || r >= static_cast<i64>(body_)) return;
    const std::vector<BookmarkRow>& list = rows();
    const size_t i = top_ + static_cast<size_t>(r);
    if (i >= list.size() || list[i].heading) return;
    const i64 id = all_[list[i].mark].id;
    choose(static_cast<i64>(i), 1);
    if (b.clicks >= 2) go(id);
}

void BookmarksFeature::wheel(float dy) { choose(static_cast<i64>(sel_) + (dy > 0 ? -1 : 1) * std::max<i64>(1, std::lround(std::abs(dy) * 3)), dy > 0 ? -1 : 1); }

// A star beside a bookmarked line's number.
u32 BookmarksFeature::gutter(const Doc& d, u64 line, Font& font) const {
    const auto it = follows_.find(d.id);
    if (it == follows_.end()) return 0;
    for (const BookmarkPlace& p : it->second->places)
        if (d.ed.buf.line_of(std::min(p.at, d.ed.buf.size())) == line) return (font.glyph(0x2605) & (Font::kWide - 1)) | ((p.lost ? kInkMuted : kInkAccent) << kCellInkShift);
    return 0;
}

std::string BookmarksFeature::dump() {
    load();
    sync();
    std::string out;
    const std::vector<BookmarkRow>& list = rows();
    for (size_t i = 0; i < list.size(); ++i) {
        const BookmarkRow& r = list[i];
        const Bookmark& b = all_[r.mark];
        out += out.empty() ? "" : " | ";
        if (r.heading) out += std::string(path_base(r.text)) + " " + std::to_string(r.count) + (missing_.contains(b.path) ? " missing" : "");
        else out += (i == sel_ ? ">" : "") + std::to_string(b.line + 1) + (b.lost ? " lost" : "") + " [" + b.note + "] " + b.anchor.text;
    }
    return out.empty() ? "none" : out;
}

}  // namespace blit
