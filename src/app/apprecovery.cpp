#include "apprecovery.hpp"

#include <SDL3/SDL_filesystem.h>

#include <algorithm>
#include <ctime>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "amount.hpp"
#include "bufferaccess.hpp"
#include "config.hpp"
#include "discarded.hpp"
#include "doc.hpp"
#include "encoding.hpp"
#include "frameaccess.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "look.hpp"
#include "panelhost.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "scripthooks.hpp"
#include "sessionaccess.hpp"
#include "sizemap.hpp"
#include "status.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

void diff_text(std::string_view was, std::string_view now, std::string* text, std::vector<u32>* off, std::vector<u8>* style, i64* first);  // (apphistory.cpp)

namespace {

constexpr const char* kKeys = "+ the text blit kept   - the file without it\ny: accept   n: discard   Y N: all of them   u: undo\n] [: next, previous   Enter: go there   c: the whole file, side by side";

constexpr u64 kShownMost = 16u << 20;  // a discarded text, or its file, larger than this is not compared as it is passed over

constexpr const char* kSaid = "Text blit kept";

std::string text_of(const Doc& d) { return d.ed.buf.text(0, d.ed.buf.size()); }

std::string count(size_t n, const char* what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); }

// The text put in a tab as one edit, of what differs alone (so the cursor
// and the marks elsewhere stay where they are).
void replace_text(Editor& ed, std::string_view now) {
    const std::string was = ed.buf.text(0, ed.buf.size());
    const size_t most = std::min(was.size(), now.size());
    size_t head = static_cast<size_t>(std::mismatch(was.begin(), was.begin() + static_cast<std::ptrdiff_t>(most), now.begin()).first - was.begin());
    size_t tail = 0;
    while (tail < most - head && was[was.size() - 1 - tail] == now[now.size() - 1 - tail]) ++tail;
    // (Whole lines: never the middle of a character, or of a CRLF.)
    while (head > 0 && was[head - 1] != '\n') --head;
    while (tail > 0 && was[was.size() - tail - 1] != '\n') --tail;
    const u64 end = was.size() - tail;
    const std::string_view middle = now.substr(head, now.size() - tail - head);
    u64 cur = ed.cursor();
    ed.begin_group();
    ed.replace(head, end, middle);
    ed.end_group();
    if (end <= cur) cur = cur + middle.size() - (end - head);
    else if (head < cur) cur = head + std::min<u64>(middle.size(), cur - head);
    ed.move_to(std::min(cur, ed.buf.size()), false);
}

}  // namespace

Doc* RecoveryFeature::tab_of(const std::string& path, bool open) {
    for (int turn = 0; turn < 2; ++turn) {
        for (Doc* d : docs_.open_docs())
            if (d->has_own_text() && (d->given.empty() ? d->title.empty() && !d->ed.path.empty() && full_path(d->ed.path) == path : d->given == path)) return d->loading || d->read_only ? nullptr : d;
        if (!turn && open) views_.open_as_text(path);
        else break;
    }
    return nullptr;
}

// The change time of a tab's file, to know it is still as it was read.
i64 RecoveryFeature::stamp_of(const Doc& d) const {
    if (!d.given.empty() || is_remote(d.ed.path)) return d.disk_stamp;
    return file_stamp(d.ed.path);
}

void RecoveryFeature::put_back(const Doc& d, const UnsavedText& was, std::string disk) {
    Item it;
    it.id = ++next_id_, it.doc = d.id, it.was = was, it.text = text_of(d), it.disk = std::move(disk), it.stamp = stamp_of(d);
    if (it.text == it.disk) return;
    const bool there = it.stamp != 0 || !d.given.empty();
    PickFile f = pick_file(was.path, there ? &it.disk : nullptr, &it.text);
    f.note = "in its tab, not saved";
    items_.push_back(std::move(it));
    files_.push_back(std::move(f));
}

void RecoveryFeature::hold(Doc& d, const UnsavedText& was, std::string text, const std::string& why) {
    Item it;
    it.id = ++next_id_, it.was = was, it.text = std::move(text);
    items_.push_back(std::move(it));
    files_.emplace_back();
    files_.back().note = why;
    if (!read(items_.size() - 1, d)) return drop(items_.size() - 1);
    if (changed) changed();
}

// An item's changes, from its tab as it is now; false: there are none.
bool RecoveryFeature::read(size_t i, Doc& d) {
    Item& it = items_[i];
    const std::string now = text_of(d), note = files_[i].note;
    it.stamp = stamp_of(d);
    const bool there = it.stamp != 0 || !d.given.empty();
    if (it.doc) {
        files_[i] = pick_file(it.was.path, there ? &it.disk : nullptr, &now);
    } else {
        it.saved = !d.ed.modified();
        files_[i] = pick_file(it.was.path, there || !now.empty() ? &now : nullptr, &it.text);
    }
    files_[i].note = note;
    return !files_[i].changes.empty();
}

void RecoveryFeature::drop(size_t i) {
    items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(i));
    files_.erase(files_.begin() + static_cast<std::ptrdiff_t>(i));
}

// What an item's tab has, as decided so far.
std::string RecoveryFeature::expected(size_t i) const {
    bool there = false;
    return pick_text(files_[i], &there, items_[i].doc != 0);
}

// The items still asked about held against their tabs as they are now: one
// whose tab was closed or saved is done with, one edited there (or read
// again from disk) read anew. True if any was.
bool RecoveryFeature::fresh() {
    bool any = false;
    for (size_t i = 0; i < items_.size();) {
        const Item& it = items_[i];
        if (!pick_asked(files_[i])) {
            ++i;
            continue;
        }
        Doc* d = it.doc ? docs_.find_doc(it.doc) : tab_of(it.was.path, false);
        bool keep = true;
        if (it.doc && (!d || !d->ed.modified())) keep = false;
        else if (d && text_of(*d) != expected(i)) any = true, keep = read(i, *d);
        if (keep) {
            ++i;
            continue;
        }
        any = true;
        drop(i);
    }
    if (any) {
        done_.clear();
        if (changed) changed();
    }
    return any;
}

std::vector<RecoveryFeature::Held> RecoveryFeature::held() const {
    std::vector<Held> out;
    for (size_t i = 0; i < items_.size(); ++i)
        if (!items_[i].doc && pick_asked(files_[i])) out.push_back({items_[i].id, &items_[i].was, &items_[i].text});
    return out;
}

void RecoveryFeature::appear(bool front) {
    size_t asked = 0, files = 0;
    for (const PickFile& f : files_) asked += pick_asked(f), files += pick_asked(f) > 0;
    if (!asked) return;
    if (front) return review();
    if (page_ && panels_.tab_open(page_)) lay(-1);
    if (page_ && panels_.on_show(page_)) return;
    session_.unnotify_starting(kSaid);  // (a file of another machine's come after the last: counted with it)
    status_.notify_act(std::string(kSaid) + " differs from what is on disk: " + count(asked, "change") + " in " + count(files, "file"), 1, "Review", [this] { review(); });
}

void RecoveryFeature::review() {
    fresh();
    // (Those looked over already have had their say.)
    bool gone = false;
    for (size_t i = items_.size(); i-- > 0;)
        if (!pick_asked(files_[i])) drop(i), gone = true;
    if (gone) done_.clear();
    if (items_.empty()) {
        const bool some = !folder.empty() && !discarded_list(folder, std::time(nullptr)).empty();
        return status_.notify(std::string("No recovered text to look over") + (some ? ". \"Bring back discarded text\xE2\x80\xA6\" has what was discarded" : ""));
    }
    Doc* d = panels_.view_open(&page_, "Recovered text");
    d->style_bits[1] = kInkAdded << kCellInkShift;
    d->style_bits[2] = kInkDiagnostic << kCellInkShift;
    lay(0);
    lay(pick_next(files_, rows_, 0));
    if (workspace_.config().modal) docs_.vim_attach();
    status_.redraw();
}

// The tab's text made again, the cursor on `line` (-1: where it is).
void RecoveryFeature::lay(i64 line) {
    const std::string* root = workspace_.open_folder();
    PickPage p = pick_page(files_, {"recovered file", "Discard", "discarded", "not on disk", "", kKeys}, [root](const std::string& path) { return short_path(path, root); });
    rows_ = std::move(p.rows);
    buttons_ = std::move(p.buttons);
    panels_.view_fill(page_, std::move(p.text), std::move(p.off), std::move(p.style), line, 0);
}

bool RecoveryFeature::here(bool say) {
    if (page_ && docs_.front_id() == page_) return true;
    if (say) status_.notify("No recovered text in front: Review the recovered text opens it");
    return false;
}

// An item with its changes decided as `changes` has them, its tab changed
// to match; what of it could not be ("": all was).
std::string RecoveryFeature::put(size_t i, std::vector<PickChange> changes, Doc* d) {
    Item& it = items_[i];
    PickFile next = files_[i];
    next.changes = std::move(changes);
    bool there = false;
    const std::string now = pick_text(next, &there, it.doc != 0);
    if (d && text_of(*d) != expected(i)) return "changed since";
    const bool same = now == expected(i);
    if (!same && !d) return "cannot be changed here";
    // (Kept for a while before any of it goes.)
    const auto thrown = [](const PickFile& f) { return std::ranges::any_of(f.changes, [](const PickChange& c) { return c.state == PickChange::kRejected; }); };
    if (thrown(next) && it.kept.empty() && !folder.empty()) {
        std::string why;
        if (!discarded_keep(folder, it.was.path, it.text, std::time(nullptr), &it.kept, &why)) return it.kept.clear(), "not discarded, as it could not be kept for a while: " + why;
    } else if (!thrown(next) && !it.kept.empty() && !it.stored) {
        discarded_drop(folder, std::exchange(it.kept, {}));
    }
    if (!same) {
        replace_text(d->ed, now);
        // (As on disk again: nothing to save.)
        const std::string& disk = it.doc ? it.disk : next.before;
        if (it.saved && now == disk && !d->disk_moved && stamp_of(*d) == it.stamp) d->ed.mark_saved();
    }
    files_[i] = std::move(next);
    return {};
}

void RecoveryFeature::decide(i32 file, i32 change, bool accept) {
    if (items_.empty()) return status_.notify("No recovered text to look over");
    if (fresh()) {
        lay(0);
        lay(std::max<i64>(0, pick_next(files_, rows_, 0)));
        return status_.notify("A file here was changed, saved or closed meanwhile: its changes were read again. Look them over once more", 1);
    }
    std::vector<Was> was;
    std::string cannot;
    bool any = false, held = false, opened = false;
    i32 last = file;
    for (size_t i = 0; i < files_.size(); ++i) {
        if (file >= 0 && i != static_cast<size_t>(file)) continue;
        std::vector<PickChange> next = files_[i].changes;
        bool some = false;
        for (size_t c = 0; c < next.size(); ++c) {
            if (change >= 0 && c != static_cast<size_t>(change)) continue;
            // (One already decided: only when it is asked for by itself.)
            const PickChange::State to = accept ? PickChange::kAccepted : PickChange::kRejected;
            if (next[c].state == to || (next[c].state != PickChange::kAsked && change < 0)) continue;
            next[c].state = to;
            some = true;
        }
        if (!some) continue;
        any = true;
        const Item& it = items_[i];
        Doc* d = it.doc ? docs_.find_doc(it.doc) : tab_of(it.was.path, false);
        if (!d && !it.doc && accept) d = tab_of(it.was.path, true), opened = true;
        std::vector<PickChange> before = files_[i].changes;
        if (const std::string why = put(i, std::move(next), d); !why.empty()) {
            cannot += (cannot.empty() ? "" : ", ") + base_name(it.was.path) + " (" + why + ")";
            continue;
        }
        was.push_back({it.id, std::move(before)});
        held = held || !it.doc;
        last = static_cast<i32>(i);
    }
    if (opened) docs_.show_doc(page_);
    if (!any) return status_.notify(file < 0 ? "Every change is looked over" : "That is so already");
    if (!was.empty()) done_.push_back(std::move(was));
    // (To the next change to look over: from the one decided.)
    const i64 row = std::max<i64>(0, panels_.tab_cursor_line(page_));
    const PickRow at = static_cast<size_t>(row) < rows_.size() ? rows_[static_cast<size_t>(row)] : PickRow{};
    lay(-1);
    size_t from = 0;
    for (size_t r = 0; r < rows_.size(); ++r)
        if (rows_[r].file == (at.file >= 0 ? at.file : last) && (at.change < 0 || rows_[r].change == at.change)) {
            from = r;
            break;
        }
    lay(std::max<i64>(0, pick_next(files_, rows_, from)));
    frame_.splits_relaid();
    if (held && changed) changed();
    size_t asked = 0, accepted = 0, discarded = 0;
    for (const PickFile& f : files_)
        for (const PickChange& c : f.changes) (c.state == PickChange::kAsked ? asked : c.state == PickChange::kAccepted ? accepted : discarded) += 1;
    if (!cannot.empty()) {
        status_.notify("Not done: " + cannot, 1);
    } else if (!asked) {
        std::string say = "Every recovered change is looked over: " + std::to_string(accepted) + " accepted, " + std::to_string(discarded) + " discarded.";
        if (accepted) say += " What was accepted is in its tabs, not saved yet.";
        if (discarded && !folder.empty()) say += " What was discarded is kept for " + std::to_string(kDiscardedDays) + " days (Bring back discarded text\xE2\x80\xA6)";
        status_.notify(say);
    }
    status_.redraw();
}

void RecoveryFeature::undo() {
    if (done_.empty()) return status_.notify("Nothing to undo here");
    std::string cannot;
    bool held = false;
    std::vector<Was> last = std::move(done_.back());
    done_.pop_back();
    for (Was& w : last) {
        const auto it = std::ranges::find(items_, w.id, &Item::id);
        if (it == items_.end()) continue;
        Doc* d = it->doc ? docs_.find_doc(it->doc) : tab_of(it->was.path, false);
        held = held || !it->doc;
        if (const std::string why = put(static_cast<size_t>(it - items_.begin()), std::move(w.changes), d); !why.empty()) cannot += (cannot.empty() ? "" : ", ") + base_name(it->was.path) + " (" + why + ")";
    }
    lay(-1);
    frame_.splits_relaid();
    if (held && changed) changed();
    status_.notify(cannot.empty() ? "Undone" : "Not undone: " + cannot, cannot.empty() ? 0 : 1);
    status_.redraw();
}

void RecoveryFeature::decide_here(bool accept) {
    if (!here(true)) return;
    const i64 line = panels_.tab_cursor_line(page_);
    if (line < 0 || static_cast<size_t>(line) >= rows_.size() || rows_[static_cast<size_t>(line)].file < 0) return status_.notify("No change on this line");
    decide(rows_[static_cast<size_t>(line)].file, rows_[static_cast<size_t>(line)].change, accept);
}

bool RecoveryFeature::click(u64 off) {
    if (!here(false)) return false;
    Doc* d = docs_.front_doc();
    const u64 row = d->ed.buf.line_of(std::min(off, d->ed.buf.size())), col = off - d->ed.buf.line_start(row);
    for (const PickButton& b : buttons_)
        if (b.row == row && col >= b.from && col < b.to) {
            const PickButton at = b;  // (the page is made again)
            d->ed.move_to(off, false);
            decide(at.file, at.change, at.accept);
            return true;
        }
    return false;
}

// The line of its tab a row is about (the page numbers the file's without
// the text blit kept).
u64 RecoveryFeature::tab_line(const PickRow& at) const {
    const PickFile& f = files_[static_cast<size_t>(at.file)];
    const u32 line = at.line != ~0u ? at.line : f.changes.front().line;
    i64 to = line;
    for (const PickChange& c : f.changes)
        if (c.line + c.was.size() <= line && (c.line < line || !c.was.empty()) && (c.state == PickChange::kAccepted || (items_[static_cast<size_t>(at.file)].doc && c.state == PickChange::kAsked)))
            to += static_cast<i64>(c.now.size()) - static_cast<i64>(c.was.size());
    return static_cast<u64>(std::max<i64>(0, to));
}

void RecoveryFeature::go_to(const PickRow& at) {
    const Item& it = items_[static_cast<size_t>(at.file)];
    const u64 line = tab_line(at);
    if (it.doc && !docs_.find_doc(it.doc)) return status_.notify(base_name(it.was.path) + " is closed");
    if (const Doc* d = it.doc ? docs_.find_doc(it.doc) : tab_of(it.was.path, true)) {
        docs_.show_doc(d->id);
        Editor& ed = docs_.front_doc()->ed;
        ed.move_to(ed.buf.line_start(std::min<u64>(line, ed.buf.line_count() - 1)), false);
        docs_.cursor_shown();
    }
}

// The whole file in two columns: on the left without the text blit kept, on
// the right with it.
void RecoveryFeature::compare(size_t i) {
    const PickFile& f = files_[i];
    const std::string name = base_name(f.path);
    if (f.binary) return status_.notify(name + " is no text to compare line by line");
    // (parse_diff takes a file from its "diff" line on, as git writes it.)
    const std::string diff = "diff " + name + "\n" + pick_diff(f, name + (items_[i].doc ? " on disk" : " now"), name + " with the text blit kept");
    Doc* d = panels_.view_open(&beside_, "Recovered text, side by side");
    d->title = name + " (recovered)";
    GitDiffView v;
    diff_view(diff, parse_diff(diff), std::max<u32>(layout_.split_cols(input_.keys_split()), 20), static_cast<u32>(workspace_.config().tab_width), &v);
    d->style_bits[1] = kInkAdded << kCellInkShift;
    d->style_bits[2] = kInkDiagnostic << kCellInkShift;
    panels_.view_fill(beside_, std::move(v.text), std::move(v.off), std::move(v.style), 0, 0);
}

bool RecoveryFeature::key(const SDL_KeyboardEvent& k) {
    if (!here(false) || !panels_.view_keys() || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT))) return false;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    const i64 line = std::max<i64>(0, panels_.tab_cursor_line(page_));
    const PickRow at = static_cast<size_t>(line) < rows_.size() ? rows_[static_cast<size_t>(line)] : PickRow{};
    if (k.key == SDLK_Y || k.key == SDLK_N) {
        if (shift) decide(-1, -1, k.key == SDLK_Y);
        else decide_here(k.key == SDLK_Y);
    } else if (shift) {
        return false;
    } else if (k.key == SDLK_U) {
        undo();
    } else if (k.key == SDLK_RIGHTBRACKET || k.key == SDLK_LEFTBRACKET) {
        const bool on = k.key == SDLK_RIGHTBRACKET;
        const i64 to = pick_step(rows_, line, on);
        if (to < 0) {
            status_.notify(on ? "The last change" : "The first change");
        } else {
            Doc* d = docs_.front_doc();
            d->ed.move_to(d->ed.buf.line_start(static_cast<u64>(to)), false);
            docs_.cursor_shown();
        }
    } else if (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) {
        if (at.file < 0) return false;
        go_to(at);
    } else if (k.key == SDLK_C) {
        if (at.file < 0) return false;
        compare(static_cast<size_t>(at.file));
    } else {
        return false;
    }
    panels_.key_taken();
    status_.redraw();
    return true;
}

// A discarded text shown before it is brought back, in a tab of its own: its
// diff against the file's text now, as the local history shows a version's.
// A file that cannot be compared with here: the text itself.
void RecoveryFeature::try_discarded(const DiscardedText& t, u64* tab) {
    Doc* const open = tab_of(t.path, false);
    std::string was, why, now, text;
    std::vector<u32> off;
    std::vector<u8> style;
    i64 first = 0;
    bool there = open != nullptr;
    if (open) {
        now = text_of(*open);
    } else if (!is_remote(t.path)) {
        std::string bytes;
        const int kind = fs_kind(t.path, &why);
        if (kind == 0) there = why.empty();  // (gone: all of the text is what it has not)
        else if (kind == 1 && fs_read(t.path, &bytes, kShownMost + 1) && bytes.size() <= kShownMost) now = encoding_text(bytes), there = now.find('\0') == std::string::npos;
    }
    if (t.size > kShownMost) text = "(" + size_text(t.size) + ": too large to show here)", off = {0}, style = {4};
    else if (!discarded_read(folder, t.name, &was, &why)) text = "(it cannot be read: " + why + ")", off = {0}, style = {4};
    else if (there) diff_text(was, now, &text, &off, &style, &first);
    else text = "(no text of the file to compare with here: the discarded text itself)\n", off = {0, static_cast<u32>(text.size())}, style = {4, 0}, text += was;
    Doc* d = panels_.view_open(tab, "Discarded text");
    d->title = "Discarded: " + std::string(base_name(t.path));
    d->style_bits[1] = kInkAdded << kCellInkShift;
    d->style_bits[2] = kInkDiagnostic << kCellInkShift;
    panels_.view_fill(*tab, std::move(text), std::move(off), std::move(style), std::max<i64>(0, first), 0);
    frame_.theme_pick();
    status_.redraw();
}

// The texts discarded lately, one chosen to be looked over again.
void RecoveryFeature::bring_back() {
    const i64 now = std::time(nullptr);
    const std::vector<DiscardedText> all = folder.empty() ? std::vector<DiscardedText>() : discarded_list(folder, now);
    if (all.empty()) return status_.notify("No recovered text was discarded in the last " + std::to_string(kDiscardedDays) + " days");
    const std::string* root = workspace_.open_folder();
    std::vector<std::string> names, notes;
    for (const DiscardedText& t : all) names.push_back(short_path(t.path, root)), notes.push_back(ago_text(now - t.when) + ", " + size_text(t.size));
    const auto tab = std::make_shared<u64>(0);
    const auto shut = [this, tab, front = docs_.front_id()] {
        if (const u64 id = std::exchange(*tab, 0)) docs_.close_tab(id);
        layout_.tab_revealed(front);
        status_.redraw();
    };
    status_.find_preview_item("Bring back discarded text", std::move(names), 0, [this, all, tab](int n) {
        if (n >= 0 && static_cast<size_t>(n) < all.size()) try_discarded(all[static_cast<size_t>(n)], tab.get());
    }, [this, all, shut](int n) {
        shut();
        if (n < 0 || static_cast<size_t>(n) >= all.size()) return;
        const DiscardedText& t = all[static_cast<size_t>(n)];
        const std::string name = base_name(t.path);
        std::string text, why;
        if (!discarded_read(folder, t.name, &text, &why)) return status_.notify("The text of " + name + " cannot be read: " + why, 1);
        Doc* d = tab_of(t.path, true);
        if (!d) {
            const Doc* front = docs_.front_doc();
            if (front && front->loading) return status_.notify(name + " is still on its way: choose it again once it is here", 1);
            Doc* fresh_tab = docs_.new_tab();  // (its file cannot take it)
            fresh_tab->ed.insert(text);
            fresh_tab->ed.move_to(0, false);
            return status_.notify(name + " cannot be changed here: its discarded text is in a new tab", 1);
        }
        if (text_of(*d) == text) return status_.notify(name + " has that text already");
        const auto same = std::ranges::find(items_, t.name, &Item::kept);
        if (same != items_.end()) drop(static_cast<size_t>(same - items_.begin())), done_.clear();
        UnsavedText was;
        was.path = t.path;
        hold(*d, was, std::move(text), "discarded before");
        items_.back().kept = t.name, items_.back().stored = true;
        review();
    }, shut);
    status_.find_notes(std::move(notes));
    try_discarded(all.front(), tab.get());
}

// For the tests: the tab's lines, " | " between them.
std::string RecoveryFeature::dump() {
    if (!page_ || !panels_.tab_open(page_)) return "no recovered text shown";
    std::string out = panels_.tab_text(page_);
    for (size_t at = 0; (at = out.find('\n', at)) != std::string::npos; at += 3) out.replace(at, 1, " | ");
    return out;
}

}  // namespace blit
