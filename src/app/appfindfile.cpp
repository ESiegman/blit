// Finding in the file in front (the box's kFindFile: its matches chosen,
// counted and lit, a terminal's lines searched in place of a file's text)
// and replacing there; Search in files' files (globs, scope, vendored
// code) and replacing in them; the toggles; F4's hits and Cmd+G's; a
// results tab's hits. The box itself (its keys, rows and drawing) is
// App's (appfind.cpp); its state, FindBox, is lent through AppCore.
#include "appfind.hpp"

#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <memory>
#include <optional>
#include <stop_token>

#include <SDL3/SDL_keycode.h>

#include "findbox.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "encoding.hpp"
#include "finder.hpp"
#include "keymods.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "look.hpp"
#include "lsp.hpp"
#include "refactorplan.hpp"
#include "remote.hpp"
#include "treehost.hpp"
#include "regex.hpp"
#include "term.hpp"
#include "termtabs.hpp"
#include "utf8.hpp"
#include "vim.hpp"
#include "filetx.hpp"

namespace blit {

namespace {

// Matches counted in the file ("3 of 12"), at most, and in a file no larger
// than this: a count is made again at every letter typed, and a regular
// expression is read at about half a gigabyte a second (text as it stands
// at several).
constexpr u64 kMostCounted = 100000;
constexpr u64 kCountBytes = 64ull << 20, kCountBytesRegex = 8ull << 20;

constexpr int kFindText = FindBox::kFindText, kFindFile = FindBox::kFindFile;
constexpr int kToggleRegex = FindBox::kToggleRegex, kToggleCase = FindBox::kToggleCase, kToggleWord = FindBox::kToggleWord, kToggleKeepCase = FindBox::kToggleKeepCase, kToggleSel = FindBox::kToggleSel;
constexpr int kScopeAll = FindBox::kScopeAll, kScopeChanged = FindBox::kScopeChanged, kScopeOpen = FindBox::kScopeOpen, kScopeFolder = FindBox::kScopeFolder;

}  // namespace

FindBox::Part FindBox::part(const Buffer& text) const {
    if (!in_sel) return {0, text.size() + 1, text.size()};
    const u64 end = std::min(sel_hi, text.size()), lo = std::min(sel_lo, end);
    const bool whole_lines = end > lo && end == text.line_start(text.line_of(end));
    return {lo, whole_lines ? end : end + 1, end};
}

FindFeature::FindFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, GitAccess& repo, TermAccess& terms,
                         FrameAccess& frame, LayoutAccess& layout, InputAccess& input, SessionAccess& session,
                         RefactorAccess& refactors, TaskRunner& tasks)
    : docs_(docs), panels_(panels), status_(status), workspace_(workspace), repo_(repo), terms_(terms), frame_(frame), layout_(layout), input_(input),
      session_(session), refactors_(refactors), tasks_(tasks) {}

FindBox& FindFeature::box() { return input_.find_state(); }

Doc& FindFeature::front() { return *docs_.front_doc(); }

// A word on the bottom line: Vim's, with its modes on; else a message box.
void FindFeature::say(const std::string& text) { input_.find_say(text); }

// The files Search in files looks in: the globs typed, the scope, and
// vendored code (App::vendor_globs, and files that say they were
// generated) left out if asked.
FindScope FindFeature::scope_of() {
    FindBox& f = box();
    FindScope sc;
    FindScope::parse(f.globs, &sc.include, &sc.exclude);
    sc.filters = f.filters;  // (and those typed with the text)
    f.scope_note.clear();
    if (f.vendor_out) {
        for (const std::string& g : workspace_.config().vendor_globs) sc.exclude.push_back(g);
        sc.skip_generated = true;
    }
    const std::string base = f.root + "/";
    auto keep_only = [&](std::vector<std::string> rels) {  // (the same list as before: the same pointer)
        std::sort(rels.begin(), rels.end());
        if (!f.scope_only || *f.scope_only != rels) f.scope_only = std::make_shared<const std::vector<std::string>>(std::move(rels));
        sc.only = f.scope_only;
    };
    if (f.scope == kScopeFolder && !f.scope_folder.empty()) sc.folder = f.scope_folder;
    if (f.scope == kScopeChanged) {
        std::vector<std::string> rels;
        if (const GitStatus* st = repo_.git_status_known()) {
            for (const GitEntry& e : st->entries) {
                const std::string full = st->root + "/" + e.path;
                if (full.starts_with(base)) rels.push_back(full.substr(base.size()));
                else if (full.ends_with('/') && base.starts_with(full)) rels.emplace_back();  // (this folder is in a new one: all of it)
            }
        } else {
            f.scope_note = workspace_.config().git ? "not a git repository, or git has not answered yet" : "git is off";
        }
        keep_only(std::move(rels));
    } else if (f.scope == kScopeOpen) {
        // The files open (in any split) under the folder; one with changes
        // not saved is searched as it is in its tab.
        std::vector<std::string> rels;
        std::vector<std::pair<std::string, const Doc*>> changed;
        std::string key;
        layout_.each_tab_split([&](Pane*, Doc& d, bool) {
            if (d.ed.path.empty() || !d.title.empty() || d.loading) return;
            const std::string full = full_path(d.ed.path);
            if (!full.starts_with(base)) return;
            std::string rel = full.substr(base.size());
            if (std::ranges::find(rels, rel) != rels.end()) return;
            rels.push_back(rel);
            if (d.ed.modified() && d.ed.buf.size() <= f.walked_opt.max_file_bytes) {
                key += std::to_string(d.id) + ":" + std::to_string(d.ed.revision()) + ",";
                changed.emplace_back(std::move(rel), &d);
            }
        });
        keep_only(std::move(rels));
        if (key != f.scope_texts_key || !f.scope_texts) {
            // (Copied only when one of them is another: not at each letter typed.)
            f.scope_texts_key = key;
            std::vector<std::pair<std::string, std::string>> texts;
            for (auto& [rel, d] : changed) texts.emplace_back(std::move(rel), d->ed.buf.text(0, d->ed.buf.size()));
            f.scope_texts = std::make_shared<const std::vector<std::pair<std::string, std::string>>>(std::move(texts));
        }
        if (!f.scope_texts->empty()) sc.texts = f.scope_texts;
    }
    return sc;
}

// What is typed has changed: read it, and the first match from where the
// cursor was when the box opened is chosen (round the end if need be).
void FindFeature::file_query() {
    FindBox& f = box();
    f.pattern = FindBox::pattern_of(f);
    f.cur_ok = false;
    // (In a terminal, the nearest above the bottom of the view: its newest lines are there.)
    if (front().id == f.file_doc && !f.pattern.empty() && !f.pattern.bad()) file_go(f.file_from, !front().term, true);
    file_count();
    f.touch();
    status_.redraw();
}

// The next match after `from` (or at it, with at_from), or the one before
// it, chosen; false if there is none.
bool FindFeature::file_go(u64 from, bool forward, bool at_from) {
    FindBox& f = box();
    Doc& d = front();
    if (d.id != f.file_doc || f.pattern.empty() || f.pattern.bad()) return false;
    if (d.term) term_take(&from);
    RegexMatch m;
    const u64 after = at_from ? (from == 0 ? ~0ull : from - 1) : from;
    if (f.in_sel ? !file_go_part(from, forward, at_from, &m) : Vim::find(text_of(), f.pattern, forward ? after : from, forward, true, nullptr, ~0ull, &m) == ~0ull) {
        f.cur_ok = false;
        f.touch();
        return false;
    }
    file_select(m);
    return true;
}

// The next match in the selection the box was opened with, or the one
// before, round its ends.
bool FindFeature::file_go_part(u64 from, bool forward, bool at_from, RegexMatch* out) {
    const FindBox& f = box();
    const FindBox::Part part = f.part(text_of());
    auto look = [&](u64 lo, u64 top, bool last, auto&& wanted) {
        bool found = false;
        Vim::each_whole(text_of(), f.pattern, lo, top, false, [&](const RegexMatch& m) {
            if (m.end > part.end) return false;
            if (!wanted(m)) return true;
            *out = m;
            found = true;
            return last;
        });
        return found;
    };
    auto any = [](const RegexMatch&) { return true; };
    if (!forward) return (from > part.lo && look(part.lo, std::min(from, part.top), true, any)) || look(part.lo, part.top, true, any);
    if (from < part.top && look(std::max(from, part.lo), part.top, false, [&](const RegexMatch& m) { return m.start > from || (at_from && m.start == from) || from < part.lo; })) return true;
    return look(part.lo, part.top, false, any);
}

// A match, selected in the document (with modes, as Visual mode would
// select it), and shown.
void FindFeature::file_select(const RegexMatch& m) {
    FindBox& f = box();
    if (front().term) {  // (a terminal's: its view goes to the match's row, lit as what is selected)
        f.cur = m;
        f.cur_rev = f.term_rev;
        f.cur_ok = true;
        const auto row = std::upper_bound(f.term.rows.begin(), f.term.rows.end(), m.start) - f.term.rows.begin();
        terms_.term_view_line(front(), f.term.first + static_cast<u64>(std::max<i64>(row - 1, 0)));
        f.touch();
        status_.redraw();
        return;
    }
    Editor& ed = front().ed;
    f.cur = m;
    f.cur_rev = ed.revision();
    f.cur_ok = true;
    ed.move_to(m.start, false);
    if (m.end > m.start) ed.move_to(m.end, true);
    if (workspace_.config().modal) input_.vim_mouse();
    layout_.split_stale(input_.keys_split());
    docs_.cursor_shown();
    f.touch();
    status_.redraw();
}

// Where every match in the file starts, for "3 of 12": counted again only
// when the text or the pattern has changed (and not in a very large file).
void FindFeature::file_count() {
    FindBox& f = box();
    const Doc& d = front();
    u64 key = 1469598103934665603ull;
    auto mix = [&](u64 v) { key = (key ^ v) * 1099511628211ull; };
    mix(d.id);
    mix(d.ed.revision());
    mix(d.term ? f.term_rev : 0);
    mix(std::hash<std::string>{}(f.pattern.text));
    mix(reinterpret_cast<u64>(f.pattern.re.get()));
    mix((f.pattern.ignore_case ? 1u : 0u) | (f.pattern.word ? 2u : 0u) | (f.in_sel ? 4u : 0u));
    if (key == f.starts_key) return;
    f.starts_key = key;
    f.starts.clear();
    f.ends.clear();
    f.starts_capped = false;
    const Buffer& text = text_of();
    const FindBox::Part part = f.part(text);
    f.counted = d.id == f.file_doc && !f.pattern.empty() && !f.pattern.bad() && part.end - part.lo <= (f.pattern.re ? kCountBytesRegex : kCountBytes);
    if (!f.counted) return;
    Vim::each_whole(text, f.pattern, part.lo, part.top, false, [&](const RegexMatch& m) {
        if (m.end > part.end) return false;  // (it runs out of the selection)
        f.starts.push_back(m.start);
        if (d.term) f.ends.push_back(m.end);
        f.starts_capped = f.starts.size() >= kMostCounted;
        return !f.starts_capped;
    });
}

const Buffer& FindFeature::text_of() { return front().term ? box().term_text : front().ed.buf; }

u64 FindFeature::from_of() { return front().term ? box().file_from : front().ed.cursor(); }

// The terminal's lines taken again, if they have changed: the match chosen,
// where the box opened and `from` are moved to where their rows are now
// (a row gone: the top; the view's width changed: the bottom).
void FindFeature::term_take(u64* from) {
    FindBox& f = box();
    std::vector<u64> rows = std::move(f.term.rows);
    const u64 first = f.term.first;
    const u32 cols = f.term.cols;
    const bool alt = f.term.alt;
    if (!panels_.term_lines(front(), &f.term)) {
        f.term.rows = std::move(rows);
        return;
    }
    f.term_text.load_view(f.term.text.data(), f.term.text.size());
    ++f.term_rev;
    const bool same = cols == f.term.cols && alt == f.term.alt;
    auto moved = [&](u64 at) -> u64 {
        if (!same || rows.empty()) return f.term.text.size();
        const size_t i = static_cast<size_t>(std::upper_bound(rows.begin(), rows.end(), at) - rows.begin()) - 1;  // (rows[0] is 0)
        const u64 line = first + i;
        if (line < f.term.first) return 0;
        const u64 j = line - f.term.first;
        if (j >= f.term.rows.size()) return f.term.text.size();
        const u64 end = j + 1 < f.term.rows.size() ? f.term.rows[j + 1] : f.term.text.size();
        return std::min(f.term.rows[j] + (at - rows[i]), end);
    };
    if (f.cur_ok) {
        const u64 len = f.cur.end - f.cur.start;
        f.cur.start = moved(f.cur.start);
        f.cur.end = std::min<u64>(f.cur.start + len, f.term.text.size());
        f.cur_ok = same;
    }
    f.file_from = moved(f.file_from);
    if (from) *from = moved(*from);
}

// The box no longer finds in a terminal: its view is back on the screen,
// live, and its lines are let go of.
void FindFeature::term_let_go() {
    FindBox& f = box();
    if (f.term.gen == ~0ull) return;
    if (const Doc* d = docs_.find_doc(f.file_doc)) terms_.term_view_line(*d, ~0ull);
    f.term = {};
    f.term_text.load_view(nullptr, 0);
    f.ends.clear();
    f.starts_key = 0;
}

// Enter with "Replace with" there: the match chosen becomes what is typed
// there (by :s's rules, with regular expressions on: \1, &, \n), and the
// next is chosen; if none was chosen (or the text has changed since), the
// next is chosen first. Cmd+Enter: all of them, in one undo step.
void FindFeature::file_replace(bool all) {
    FindBox& f = box();
    Doc& d = front();
    Editor& ed = d.ed;
    if (d.id != f.file_doc || f.pattern.empty() || f.pattern.bad()) return;
    if (d.read_only) {
        say("This tab is for reading: nothing is replaced");
        return;
    }
    if (d.vendor_locked()) {
        say("Nothing is replaced: this file is " + std::string(d.vendored == "generated" ? "generated" : d.vendored == "binary" ? "binary" : "vendored") +
            ". \"Allow editing this vendored file\" lets you change it");
        return;
    }
    if (all) {
        const FindBox::Part part = f.part(ed.buf);
        u64 top = part.top;
        if (f.in_sel) Vim::each_whole(ed.buf, f.pattern, part.lo, part.top, false, [&](const RegexMatch& m) {  // (up to one that runs out of the selection)
            if (m.end <= part.end) return true;
            top = m.start;
            return false;
        });
        const u64 size = ed.buf.size();
        const u64 n = Vim::replace_all(ed, f.pattern, f.with, f.regex, part.lo, top);
        if (f.in_sel) f.sel_hi = part.end + ed.buf.size() - size;
        f.cur_ok = false;
        if (workspace_.config().modal) input_.vim_mouse();
        layout_.split_stale(input_.keys_split());
        docs_.cursor_shown();
        file_count();
        f.touch();
        say(n == 0 ? std::string("Nothing to replace") : "Replaced " + std::to_string(n) + (n == 1 ? " match" : " matches") + (f.in_sel ? " in the selection" : ""));
        return;
    }
    if (!f.cur_ok || f.cur_rev != ed.revision()) {
        file_go(ed.has_selection() ? ed.sel_min() : ed.cursor(), true, true);
        file_count();
        return;
    }
    std::string out;
    Vim::replacement(f.cur, f.with, f.regex, [&](u64 x, u64 y) { return ed.buf.text(x, y > x ? y - x : 0); }, &out);
    if (f.keep_case) Vim::match_case(ed.buf.text(f.cur.start, f.cur.end - f.cur.start), &out);
    const u64 at = f.cur.start, was_end = f.cur.end;
    const u64 size = ed.buf.size();
    ed.replace(at, was_end, out);
    if (f.in_sel) f.sel_hi = std::min(f.sel_hi, size) + ed.buf.size() - size;
    // On from after what was put in (one of nothing in place of nothing: from the next character).
    u64 next = at + out.size();
    if (out.empty() && was_end == at) next = ed.next_char(next);
    f.cur_ok = false;
    if (!file_go(next, true, true)) {
        ed.move_to(at + out.size(), false);
        if (workspace_.config().modal) input_.vim_mouse();
        docs_.cursor_shown();
    }
    layout_.split_stale(input_.keys_split());
    file_count();
    f.touch();
    status_.redraw();
}

// Cmd+Enter with "Replace with" there: how many there are to replace, asked
// about first, in the box.
void FindFeature::files_ask() {
    u64 hits = 0;
    if (!files_ready(&hits)) return;
    FindBox& f = box();
    f.asking = true;
    f.ask_hits = hits;
    f.ask_files = f.shown->files_hit;
    f.touch();
    status_.redraw();
}

// Whether the hits on show can all be replaced (*hits: how many); if not, why is said.
bool FindFeature::files_ready(u64* hits) {
    FindBox& f = box();
    if (f.pattern.empty() || f.pattern.bad() || !input_.find_current(400) || !f.shown) return false;
    const FindResults& r = *f.shown;
    if (tree_address(f.root)) return say(tree_label(f.root) + " is only to read: nothing is replaced"), false;
    if (!f.marks.empty()) return say("Replacing changes every hit: open the marked ones as a tab (" + std::string("Open Search in files' hits as a tab") + ") to replace in those alone"), false;
    if (r.searching) return say("Still searching: replace when it has finished"), false;
    if (r.capped) return say("More than " + std::to_string(Finder::kMaxLines) + " lines have it: narrow the search to replace"), false;
    *hits = 0;
    for (const FindHit& h : r.hits) *hits += h.count;
    if (*hits == 0) return say("Nothing to replace"), false;
    return true;
}

// A replace at work: what is put for what, the files not open in a tab (by
// their names from the folder searched, and whole), which the worker reads
// and writes, and the tabs, changed once those are written.
struct FindFeature::Replacing {
    struct File {
        u64 tab = 0;
        std::string rel, full;
    };
    std::vector<File> files, tabs;
    Vim::Pattern pattern, mine;  // (the worker's own: a pattern is not to be matched by two threads at once)
    std::string with;
    bool rules = false;
    u64 most = 0;
    FileTx tx{"the replace in files", 0, {}};
    u64 hits = 0, changed = 0;
    std::vector<std::string> failed;

    // One file's text read and changed as a step (false: it could not be, as `failed` says).
    bool take(const File& f, const Vim::Pattern& p) {
        std::string text;
        if (!fs_read(f.full, &text, most + 1) || text.size() > most) return failed.push_back(f.rel + (text.size() > most ? " (too large)" : " (cannot be read)")), false;
        u64 n = 0;
        const Encoding in = encoding_searched(&text);
        std::string out = encoding_encode(Vim::replace_text(text, p, with, rules, &n), in);
        if (!n) return true;
        text = encoding_before(std::move(text), in);
        tx.steps.push_back({FileStep::kText, f.full, {}, std::move(text), std::move(out)});
        hits += n;
        ++changed;
        return true;
    }
};

namespace {

// How far a replace is, told now and then, once it has taken a moment.
struct Pace {
    using Clock = std::chrono::steady_clock;
    Clock::time_point next = Clock::now() + std::chrono::milliseconds(300);
    bool due() {
        if (Clock::now() < next) return false;
        next = Clock::now() + std::chrono::milliseconds(200);
        return true;
    }
};

// The files, each one written counted.
struct CountedDisk final : FileDisk {
    std::function<void()> wrote;
    bool write(const std::string& path, const std::string& text, std::string* why) override {
        const bool ok = FileDisk::write(path, text, why);
        wrote();
        return ok;
    }
};

constexpr const char* kReplacingSaid = "Replace in files: ";

}  // namespace

bool FindFeature::replacing_free() {
    if (replacing_) say("Still replacing in files: wait until that is done");
    return !replacing_;
}

void FindFeature::replacing_said(size_t done, size_t of, const char* what) {
    session_.unnotify_starting(kReplacingSaid);
    status_.notify(kReplacingSaid + std::to_string(done) + " of " + std::to_string(of) + (of == 1 ? " file " : " files ") + what + "\xE2\x80\xA6");
}

void FindFeature::replacing_over() {
    replacing_ = false;
    session_.unnotify_starting(kReplacingSaid);
    if (std::exchange(quit_held_, false)) session_.saves_done(true, true, 0);
}

bool FindFeature::hold_quit() {
    if (!replacing_ || quit_held_) return false;
    quit_held_ = true;
    status_.notify("Replacing in files: blit quits once that is done (quit again not to wait)");
    return true;
}

// Every hit replaced, all or nothing: a file open in a tab is changed
// there (one undo step) and saved, unless it had changes of its own, which
// are not written for it (the bottom line names it); any other is read,
// changed and written, here or on another machine, on a worker, so that
// many files or a slow connection do not hold the window up. If one cannot
// be (read only, still loading, too large, not readable or writable), none
// is changed. One change to files (appfiletx.cpp): "Undo the last change to
// files" puts every one of them back.
void FindFeature::files_replace() {
    FindBox& f = box();
    f.asking = false;
    const std::shared_ptr<const FindResults> r = f.shown;
    if (!r || !r->index || f.pattern.empty() || f.pattern.bad() || !replacing_free()) return;
    auto w = std::make_shared<Replacing>();
    w->pattern = f.pattern, w->mine = FindBox::pattern_of(f);
    w->with = f.with, w->rules = f.regex;
    w->most = f.walked_opt.max_file_bytes;
    std::vector<u32> files;
    for (const FindHit& h : r->hits)
        if (files.empty() || files.back() != h.file) files.push_back(h.file);
    for (const u32 i : files) {
        Replacing::File file{0, std::string(r->index->path(i)), {}};
        file.full = index_path(*r->index, file.rel);
        if (const Doc* open = layout_.tab_of_file(full_path(file.full), nullptr)) {
            if (const char* why = open->kept_as_is()) w->failed.push_back(file.rel + " (" + why + ")");
            file.tab = open->id;
            w->tabs.push_back(std::move(file));
        } else {
            w->files.push_back(std::move(file));
        }
    }
    input_.find_close(true);
    replacing_ = true;
    if (w->files.empty() || !w->failed.empty()) return files_replaced(w);
    tasks_.telling_job([this, w](std::stop_token stop, const TaskRunner::Tell& tell) -> std::function<void()> {
        Pace pace;
        size_t n = 0;
        const auto told = [&](const char* what, size_t of) {
            ++n;
            if (pace.due()) tell([this, n, of, what] { replacing_said(n, of, what); });
        };
        for (const Replacing::File& file : w->files) {
            if (stop.stop_requested()) return {};
            (void)w->take(file, w->mine);  // (why not: in w->failed, all of them said)
            told("read", w->files.size());
        }
        n = 0;
        CountedDisk disk;
        disk.wrote = [&] { told("written", w->tx.steps.size()); };
        if (w->failed.empty()) (void)filetx_run(w->tx, TxWay::kDo, disk, &w->failed);
        return [this, w] { files_replaced(w); };
    });
}

// The files written, or not: the open ones changed, what was done kept and said.
void FindFeature::files_replaced(const std::shared_ptr<Replacing>& w) {
    if (!w->failed.empty()) {
        say("Nothing replaced, as " + std::to_string(w->failed.size()) + (w->failed.size() == 1 ? " file cannot be changed: " : " files cannot be changed: ") + session_.files_said(w->failed));
        return replacing_over();
    }
    // (A file opened in a tab meanwhile shows what is written.)
    for (const FileStep& s : w->tx.steps) panels_.report_written(s.path, s.after);
    FilesUndo undo{std::move(w->tx), {}, {}};
    std::vector<u64> clean, dirty;  // (the open files changed: saved after, unless they had changes of their own)
    for (const Replacing::File& file : w->tabs) {
        Doc* d = docs_.find_doc(file.tab);
        if (!d) {  // (closed meanwhile: changed as a file)
            w->tx = FileTx{undo.tx.what, 0, {}};
            if (w->take(file, w->pattern) && session_.files_do(w->tx, &w->failed))
                for (FileStep& s : w->tx.steps) undo.tx.steps.push_back(std::move(s));
            continue;
        }
        const bool had_changes = d->ed.modified();
        FilesUndo::Open o = files_open_before(*d);
        const u64 n = Vim::replace_all(d->ed, w->pattern, w->with, w->rules, 0, d->ed.buf.size() + 1);
        if (Pane* where = layout_.tab_split(file.tab)) layout_.split_stale(where);
        if (!n) continue;
        (had_changes ? dirty : clean).push_back(d->id);
        files_open_after(o, *d, !had_changes);
        undo.open.push_back(std::move(o));
        w->hits += n;
        ++w->changed;
    }
    std::string besides = session_.save_changed(clean, dirty);
    if (!w->failed.empty()) besides += "; not in " + session_.files_said(w->failed);
    for (FilesUndo::Open& o : undo.open)
        if (o.saved && docs_.find_doc(o.doc) && docs_.find_doc(o.doc)->ed.modified()) o.saved = false;  // (not saved after all: a question, a failure)
    session_.files_undo_keep(std::move(undo));
    if (workspace_.config().modal) docs_.vim_attach();
    say("Replaced " + std::to_string(w->hits) + (w->hits == 1 ? " hit in " : " hits in ") + std::to_string(w->changed) + (w->changed == 1 ? " file" : " files") + besides);
    replacing_over();
}

// The same looked over first (Option+Enter): every hit and what replaces
// it, one diff in a tab, each to be ticked or not (apprefactor.cpp).
void FindFeature::files_preview() {
    u64 hits = 0;
    if (!files_ready(&hits) || !replacing_free()) return;
    FindBox& f = box();
    const std::shared_ptr<const FindResults> r = f.shown;
    auto w = std::make_shared<Replacing>();
    w->mine = FindBox::pattern_of(f);
    w->with = f.with, w->rules = f.regex;
    w->most = f.walked_opt.max_file_bytes;
    auto edit = std::make_shared<LspWorkspaceEdit>();
    edit->utf16 = false;
    // (The files as they are in the list, the text of those open taken now.)
    std::vector<std::optional<std::string>> open_texts;
    for (const FindHit& h : r->hits) {
        const std::string rel(r->index->path(h.file));
        if (!w->files.empty() && w->files.back().rel == rel) continue;
        std::string full = index_path(*r->index, rel);
        if (!is_remote(full)) full = full_path(full);
        std::optional<std::string> text;
        if (const Doc* open = layout_.tab_of_file(full, nullptr)) {
            if (const char* why = open->kept_as_is()) w->failed.push_back(rel + " (" + why + ")");
            text = open->ed.buf.text(0, open->ed.buf.size());
        }
        w->files.push_back({0, rel, std::move(full)});
        open_texts.push_back(std::move(text));
    }
    RefactorAsk ask;
    ask.title = "Replace " + f.typed + (f.with.empty() ? std::string(" with nothing") : " with " + f.with);
    ask.what = "the replace in files";
    ask.done = "Replaced";
    ask.edit = edit;
    replacing_ = true;
    tasks_.telling_job([this, w, edit, ask, texts = std::move(open_texts)](std::stop_token stop, const TaskRunner::Tell& tell) -> std::function<void()> {
        Pace pace;
        for (size_t i = 0; i < w->files.size(); ++i) {
            if (stop.stop_requested()) return {};
            const Replacing::File& file = w->files[i];
            std::string text;
            if (texts[i]) {
                text = *texts[i];
            } else if (!fs_read(file.full, &text, w->most + 1) || text.size() > w->most) {
                w->failed.push_back(file.rel + (text.size() > w->most ? " (too large)" : " (cannot be read)"));
                continue;
            } else {
                (void)encoding_searched(&text);
            }
            std::vector<PlanEdit> edits;
            Vim::replace_each(text, w->mine, w->with, w->rules, [&](u64 start, u64 end, std::string&& now) { edits.push_back({start, end, std::move(now), edits.size()}); });
            if (!edits.empty()) edit->files.push_back({file.full, plan_places(text, edits)});
            if (pace.due()) tell([this, done = i + 1, of = w->files.size()] { replacing_said(done, of, "read"); });
        }
        return [this, w, ask]() mutable {
            replacing_over();
            if (!w->failed.empty())
                return say("Not shown, as " + std::to_string(w->failed.size()) + (w->failed.size() == 1 ? " file cannot be changed: " : " files cannot be changed: ") + session_.files_said(w->failed));
            if (status_.find_open() && box().mode == kFindText) input_.find_close(true);
            refactors_.refactor_show(std::move(ask));
        };
    });
}

// Search in files' hits for a results tab (appresults.cpp): those on show
// in the box, else the last shown; with what replaces them, where "Replace
// with" was there.
bool FindFeature::results(std::vector<ResultHit>* out, std::string* what, ResultReplace* replace) {
    FindBox& f = box();
    const bool open = status_.find_open() && f.mode == kFindText && f.shown && f.shown->text;
    if (open && !input_.find_current(2000)) return *what = "Still searching: show the hits when it has finished", false;  // (not those of what was typed before)
    const std::shared_ptr<const FindResults> some = open ? f.marked_hits() : nullptr;  // (those marked alone)
    const std::shared_ptr<const FindResults> r = some ? some : open ? f.shown : f.last;
    if (!r || !r->index || r->hits.empty()) return false;
    const Vim::Pattern& p = open ? f.pattern : f.last_pattern;
    const bool replacing = open ? f.replacing : f.last_replacing;
    *what = "Search: " + (open ? f.typed : f.last_text);
    if (replacing && !p.empty() && !p.bad()) {
        replace->pattern = p;
        replace->with = open ? f.with : f.last_with;
        replace->rules = open ? f.regex : f.last_regex;
    }
    for (const FindHit& h : r->hits) {
        ResultHit x;
        x.path = index_path(*r->index, r->index->path(h.file));
        if (!is_remote(x.path)) x.path = full_path(x.path);
        x.line = h.line, x.col = h.col;
        x.text = h.text;
        out->push_back(std::move(x));
    }
    if (open) input_.find_close(false);
    return true;
}

void FindFeature::file_open(bool replace, const std::string& typed, u64 sel_lo, u64 sel_hi) {
    FindBox& f = box();
    Doc& d = front();
    if (d.term) {  // a terminal's stored lines, as they are now (nothing replaced there: it is the program's)
        if (status_.find_open() && f.mode == kFindFile && f.file_doc == d.id) return;
        input_.find_box_typed(kFindFile, typed);
        term_take(nullptr);
        f.file_from = f.term.below < f.term.rows.size() ? f.term.rows[f.term.below] : f.term.text.size();
        f.cur_ok = false;
        if (!f.typed.empty()) input_.find_query();
        return;
    }
    if (workspace_.config().modal) {  // (out of Insert mode and the command line: the match is shown as Visual mode would select it)
        docs_.vim_attach();
        if (const int m = input_.vim_mode(); m == Vim::kInsert || m == Vim::kReplace || m == Vim::kCommand) input_.vim_keys("<Esc>");
    }
    if (status_.find_open() && f.mode == kFindFile && f.file_doc == d.id) {  // open already: "Replace with" comes, with the keyboard
        if (replace && !f.replacing) f.with_all = !f.with.empty();
        f.replacing = f.replacing || replace;
        f.in_with = f.replacing;
        f.touch();
        status_.redraw();
        return;
    }
    input_.find_box_typed(kFindFile, f.regex ? regex_escape(typed, 0) : typed);
    f.sel_lo = sel_lo, f.sel_hi = sel_hi;
    if (replace) {
        f.replacing = true;
        f.with_all = !f.with.empty();
        f.touch();
    }
}

// "Replace in files, showing each change first": its box, whose Cmd+Enter
// shows them; with the box open and filled in, straight to them.
void FindFeature::replace_shown_first() {
    FindBox& f = box();
    if (status_.find_open() && f.mode == kFindText && f.replacing) return files_preview();
    replace_in_files();
    f.show_first = true;
    f.touch();
}

void FindFeature::replace_in_files() {
    FindBox& f = box();
    if (status_.find_open() && f.mode == kFindText) {  // open already: the field comes, or goes
        f.replacing = !f.replacing;
        f.in_with = f.replacing;
        f.with_all = f.replacing && !f.with.empty();
        f.asking = false;
        input_.find_query();
        return;
    }
    input_.find_box(kFindText);
    f.replacing = true;
    f.in_with = !f.typed.empty();  // (the keyboard where something is to be typed first)
    f.with_all = !f.with.empty();
    input_.find_query();
}

void FindFeature::file_step(int by) {
    FindBox& f = box();
    Doc& d = front();
    Editor& ed = d.ed;
    if (f.last_file.empty() || f.last_file.bad()) {
        status_.notify("Nothing to find yet: " + key_symbols(input_.chord_text(SDLK_F, kPrimaryMod), frame_.font()) + " finds in the file");
        return;
    }
    RegexMatch m;
    if (Vim::find(ed.buf, f.last_file, ed.sel_min(), by > 0, true, nullptr, ~0ull, &m) == ~0ull) {
        status_.notify("No match for '" + f.last_file.text + "'");
        return;
    }
    ed.move_to(m.start, false);
    ed.move_to(m.end, true);
    docs_.cursor_shown();
    status_.redraw();
}

const VimPattern* FindFeature::highlight() {
    const FindBox& f = box();
    if (!status_.find_open() || f.mode != kFindFile || f.file_doc != front().id || f.pattern.empty() || f.pattern.bad()) return nullptr;
    return &f.pattern;
}

void FindFeature::toggle(int which) {
    FindBox& f = box();
    if (which == kToggleSel) {  // (what was selected as the box opened: nothing without the box)
        if (!status_.find_open() || f.mode != kFindFile || front().term) return say("Only finding in a file's text keeps to a selection");
        if (f.sel_hi <= f.sel_lo) return say("Nothing was selected when Find opened: close it, select the text to keep to, and open it again");
        f.in_sel = !f.in_sel;
        input_.find_query();
        return;
    }
    bool& on = which == kToggleRegex ? f.regex : which == kToggleCase ? f.exact : which == kToggleWord ? f.word : which == kToggleKeepCase ? f.keep_case : f.vendor_out;
    on = !on;
    if (status_.find_open() && (f.mode == kFindFile || f.mode == kFindText)) {
        f.asking = false;
        input_.find_query();
        return;
    }
    switch (which) {
        case kToggleRegex: say(f.regex ? "Regular expressions on, in Find and Search in files" : "Regular expressions off: text is found as it stands"); break;
        case kToggleCase: say(f.exact ? "Match case on, in Find and Search in files" : "Match case off: small letters match either case"); break;
        case kToggleWord: say(f.word ? "Whole words on, in Find and Search in files" : "Whole words off: a match may be part of a word"); break;
        case kToggleKeepCase: say(f.keep_case ? "Replacing keeps each match's case (foo to bar, Foo to Bar, FOO to BAR)" : "Replacing puts in what is typed, as it is typed"); break;
        default: say(f.vendor_out ? "Search in files leaves vendored and generated code out" : "Search in files looks in vendored and generated code too"); break;
    }
}

// Search in files' scope: every file, the changed ones, the open ones, or
// one folder (a path from the folder searched, or a whole path in it). The
// box opens (or searches again) with it.
void FindFeature::scope(int scope, const std::string& folder) {
    FindBox& f = box();
    f.scope = scope;
    if (scope == kScopeFolder) {
        const std::string* root = workspace_.open_folder();
        std::string top = root ? *root : workspace_.default_workdir();
        f.scope_tree.clear();
        if (tree_address(folder)) {  // (in a commit or an image: searched in place of the project)
            std::string host, there;
            split_remote(folder, &host, &there);
            top = remote_prefix(host);
            for (const std::string& extra : workspace_.extra_folders())
                if (folder == extra || folder.starts_with(extra + "/")) top = extra;
            f.scope_tree = top;
        }
        std::string rel = folder;
        if (rel.starts_with(top + "/")) rel = rel.substr(top.size() + 1);
        else if (rel == top) rel.clear();
        while (!rel.empty() && rel.back() == '/') rel.pop_back();
        f.scope_folder = rel.empty() ? std::string() : rel + "/";
        if (rel.empty() && f.scope_tree.empty()) f.scope = kScopeAll;
    }
    // (Another folder than the box is open on: opened again there.)
    const bool same = tree_address(f.root) ? (scope == kScopeFolder ? f.scope_tree == f.root : scope != kScopeChanged) : scope != kScopeFolder || f.scope_tree.empty();
    if (same && status_.find_open() && f.mode == kFindText) input_.find_query();
    else input_.find_box(kFindText);
}

// Option+S in Search in files: on to the next scope (a folder only if one
// was chosen).
void FindFeature::scope_next() {
    FindBox& f = box();
    int next = f.scope + 1;
    if (next == kScopeChanged && tree_address(f.root)) next = kScopeOpen;  // (nothing changes in a commit or an image)
    if (next == kScopeFolder && (f.scope_folder.empty() || (tree_address(f.root) && f.scope_tree != f.root))) next = kScopeAll;
    if (next > kScopeFolder) next = kScopeAll;
    f.scope = next;
    if (status_.find_open() && f.mode == kFindText) input_.find_query();
    else input_.find_box(kFindText);
}

// Option+G: the In files field, shown with the keyboard (again: back to
// what is typed; with nothing in it, it goes).
void FindFeature::globs() {
    FindBox& f = box();
    if (!status_.find_open() || f.mode != kFindText) input_.find_box(kFindText);
    if (f.in_globs) {
        f.in_globs = false;
        f.globs_on = !f.globs.empty();
    } else {
        f.globs_on = true;
        f.in_globs = true;
        f.in_with = false;
        f.globs_all = !f.globs.empty();
    }
    f.touch();
    status_.redraw();
}

const std::vector<u64>* FindFeature::file_matches(u64 doc) {
    FindBox& f = box();
    if (!status_.find_open() || f.mode != kFindFile || f.file_doc != doc || f.pattern.empty() || f.pattern.bad()) return nullptr;
    file_count();
    return f.counted ? &f.starts : nullptr;
}

u64 FindFeature::term_key(u64 doc) {
    FindBox& f = box();
    if (!status_.find_open() || f.mode != kFindFile || f.file_doc != doc || front().id != doc || f.pattern.empty() || f.pattern.bad()) return 0;
    file_count();
    if (!f.counted || f.starts.empty()) return 0;
    return (f.starts_key ^ (f.cur_ok ? f.cur.start * 2 + 1 : 0)) | 1;
}

// For each row on show, the matches that start or end on it, or go across
// it, in columns: the text's characters counted from the row's start (a
// wide one two columns), and a match that goes on past the row to its end.
void FindFeature::term_lit(u64 doc, u64 top, u32 rows, u32 cols, bool alt, std::vector<TermLit>* out) {
    out->clear();
    FindBox& f = box();
    if (!term_key(doc) || f.term.cols != cols || f.term.alt != alt || f.ends.size() != f.starts.size()) return;
    const std::string& text = f.term.text;
    auto col_of = [&](u64 from, u64 at) {  // (from a row's start)
        u32 col = 0;
        for (u64 i = from; i < at && i < text.size();) {
            const Decoded c = decode_utf8(reinterpret_cast<const u8*>(text.data()) + i, text.size() - i);
            col += static_cast<u32>(term_width(c.cp));  // (a mark is in the cell of the character before it)
            i += std::max<u32>(c.len, 1);
        }
        return col;
    };
    for (u32 r = 0; r < rows; ++r) {
        if (top + r < f.term.first) continue;
        const u64 i = top + r - f.term.first;
        if (i >= f.term.rows.size()) break;
        const u64 a = f.term.rows[i], b = i + 1 < f.term.rows.size() ? f.term.rows[i + 1] : text.size();
        // (The first match that ends after the row's start; on while they start before its end.)
        for (size_t k = static_cast<size_t>(std::upper_bound(f.ends.begin(), f.ends.end(), a) - f.ends.begin()); k < f.starts.size() && f.starts[k] < b; ++k) {
            if (f.ends[k] == f.starts[k]) continue;  // (one of nothing is not lit, as in the text)
            const u32 c0 = f.starts[k] > a ? col_of(a, f.starts[k]) : 0;
            const u32 c1 = f.ends[k] >= b ? cols : col_of(a, f.ends[k]);
            out->push_back({r, c0, std::min(std::max(c1, c0 + 1), cols), f.cur_ok && f.cur.start == f.starts[k]});
        }
    }
}

// F4 (and Shift+F4, back): the next hit of the last search in files,
// opened without the box, and which of how many it is on the bottom line.
void FindFeature::step(int by) {
    FindBox& f = box();
    const std::shared_ptr<const FindResults> r = f.last;
    if (!r || !r->index || r->hits.empty()) {
        say("No search in files yet: " + input_.command_keys_now("Search in files"));
        return;
    }
    const i64 n = static_cast<i64>(r->hits.size());
    const i64 at = f.last_at < 0 ? (by < 0 ? n - 1 : 0) : ((f.last_at + by) % n + n) % n;
    f.last_at = at;
    const FindHit& hit = r->hits[static_cast<size_t>(at)];
    const std::string path = index_path(*r->index, r->index->path(hit.file));
    input_.remember_place();  // (Ctrl-O comes back from it)
    if (!docs_.open_file(path)) return;
    layout_.front_go(hit.line, hit.col);
    say("Hit " + std::to_string(at + 1) + " of " + std::to_string(n) + (r->capped ? "+" : ""));
}

}  // namespace blit
