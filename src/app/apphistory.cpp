// Local history (history.hpp): a file's text kept at each save, and every
// few minutes while it is being typed in, on a thread of its own (another
// machine's too: kept here, by its whole ssh:// or docker:// path, from the
// text here, so that the machine is never asked for it); "Show
// the file's local history" lists the file's past by time (filepast.hpp:
// what was kept, its undo states, its discarded recovered text), each tried
// out as a diff against the text as it is now (in a tab beside it), and one
// chosen is put back, as one edit (one undo takes it back). The docked
// History (appright.cpp) draws the same list, kept up here.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <condition_variable>
#include <ctime>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <utility>

#include "amount.hpp"
#include "apphistory.hpp"
#include "discarded.hpp"
#include "doc.hpp"
#include "filepast.hpp"
#include "secretscan.hpp"
#include "scripthooks.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "grammars.hpp"
#include "history.hpp"
#include "linediff.hpp"
#include "remote.hpp"
#include "threadstart.hpp"
#include "throwaway.hpp"
#include "vim.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr u64 kTypedEvery = 5ull * 60 * 1'000'000'000;  // a version kept while typing goes on, this often
constexpr size_t kMost = 200;                           // versions kept of a file
constexpr u64 kLargest = 16u << 20;                     // larger files are not kept
constexpr u64 kHashedMost = 64u << 20;                  // undo states' text read to know it as a version's
constexpr u64 kCountedAtOnce = 32u << 20;               // text whose lines one job counts (closing its tab waits for that job)
constexpr u64 kListAfterNs = 400'000'000ull;            // the docked list made again once typing pauses this long

// (The clock the undo states are stamped by, editor.cpp: the two are one list.)
i64 wall_ms() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }

}  // namespace

struct HistoryWork {
    struct Job {
        std::string dir, path, text;
        bool saved = false;
        i64 when = 0;
    };
    std::mutex mu;
    std::condition_variable cv;
    std::deque<Job> jobs;
    bool quit = false, writing = false;
    std::atomic<u64> written{0};  // versions written (the History tool lists them again when this changes)
    std::jthread thread;  // (last: it ends before what it reads goes)

    HistoryWork() {
        thread = jthread_start([this] {
            for (;;) {
                Job j;
                {
                    std::unique_lock lock(mu);
                    cv.wait(lock, [this] { return quit || !jobs.empty(); });
                    if (jobs.empty()) return;  // (quit, with nothing left to write)
                    j = std::move(jobs.front());
                    jobs.pop_front();
                    writing = true;
                }
                history_keep(j.dir, j.path, j.text, j.saved, j.when, kMost, nullptr);
                written.fetch_add(1, std::memory_order_release);
                post_wake(Wake::kHistory);
                std::lock_guard lock(mu);
                writing = false;
            }
        });
    }
    ~HistoryWork() {
        {
            std::lock_guard lock(mu);
            quit = true;
        }
        cv.notify_all();
    }
    void add(Job j) {
        {
            std::lock_guard lock(mu);
            jobs.push_back(std::move(j));
        }
        cv.notify_one();
    }
    bool idle() {
        std::lock_guard lock(mu);
        return jobs.empty() && !writing;
    }
};

struct HistoryView {
    u64 source = 0, tab = 0;  // the file's document, and the tab the diffs are shown in
    std::vector<PastText> entries;
};

// The docked History's list, and how up to date it is.
struct HistoryDocked {
    u64 doc = 0;
    std::vector<PastText> rows;
    u64 rev = 0, written = 0;         // the text, and written(), as the list was asked for
    u64 seen = 0, change_ns = 0;      // the text last seen, and when it changed
    bool asked = false, counting = false;
    size_t from = 0, to = 0;          // the rows on show
};

// What a worker makes the list from, and counts lines in.
struct PastWork {
    std::vector<Editor::UndoState> states;
    Editor::UndoTexts texts;
    std::shared_ptr<void> hold;       // (the texts' bytes, until it lets go of them)
    std::string dir;                  // the versions' folder ("": no file)
    std::string discarded, path;      // the discarded texts' folder, and the file as they name it
};

// Under blit's data folder; or, for a run with no window (the tests, the
// benchmarks), only where BLIT_HISTORY_DIR says, and not at all without it.
namespace {
const char* own_dir() {
    static const char* const dir = std::getenv("BLIT_HISTORY_DIR");  // (read once: it is asked each frame)
    return dir;
}
}  // namespace

std::string HistoryFeature::folder(const Doc& d) const {
    const char* own = own_dir();
    return own && *own ? history_dir(own, full_path(d.ed.path)) : history_dir(grammar_dir(), full_path(d.ed.path));
}

bool HistoryFeature::wanted(const Doc& d) const {
    const char* own = own_dir();
    if (!workspace_.windowed() && !(own && *own)) return false;
    // (Not a file of secrets, .env or a private key: blit keeps no copy of its own of those.)
    return workspace_.config().local_history && !d.ed.path.empty() && !d.read_only && (!d.nb || python_.nb_script(d)) && d.ed.buf.size() <= kLargest && !secret_file(d.ed.path) && !throwaway_path(d.ed.path);
}

u64 HistoryFeature::written() const { return work_ ? work_->written.load(std::memory_order_acquire) : 0; }

// A version of a document's text kept (on the history's thread).
void HistoryFeature::keep_doc(Doc& d, bool saved, std::string text) {
    if (!work_) work_ = std::make_shared<HistoryWork>();
    work_->add({folder(d), full_path(d.ed.path), std::move(text), saved, wall_ms()});
    d.hist_rev = d.ed.revision();
    d.hist_ns = now_ns();
}

// Before a file is saved: the first time this session, the text it had on
// disk is kept too (so that what was there before is never lost to it).
// Another machine's: the text it had there when it was last read, which
// its buffer still holds (none for a file not there yet, or one being
// saved there under a new name).
// What another program wrote since is as much its text as what was read.
void HistoryFeature::before_save(Doc& d, bool over) {
    if (!wanted(d) || (d.hist_disk && !over)) return;
    const bool first = !std::exchange(d.hist_disk, true);  // (not by hist_ns: typing, or a version kept while typing, comes before the first save)
    if (is_remote(d.ed.path)) {
        if (first && d.disk_stamp && !d.renamed_from) keep_doc(d, true, std::string(d.ed.buf.loaded()));  // (what is there now, if saved over: saved_over)
        return;
    }
    std::string was;
    if (fs_read(d.ed.path, &was, kLargest + 1) && was.size() <= kLargest) keep_doc(d, true, docs_.text_of_file(d, was));  // (as text, as every version is)
}

void HistoryFeature::saved_over(Doc& d, std::string was, std::string now) {
    if (!wanted(d)) return;
    if (!was.empty() && was.size() <= kLargest) keep_doc(d, true, docs_.text_of_file(d, was));
    if (now.size() <= kLargest) keep_doc(d, true, d.mlx ? docs_.text_of_file(d, now) : std::move(now));
}

void HistoryFeature::saved(Doc& d, bool by_itself) {
    if (by_itself && d.hist_ns && now_ns() - d.hist_ns < kTypedEvery) return;
    if (wanted(d)) keep_doc(d, true, d.ed.buf.text(0, d.ed.buf.size()));
}

// After each frame: the file in front, typed in for a while since its last
// version, kept as it is.
void HistoryFeature::tick() {
    Doc* const front = docs_.front_doc();
    if (!front) return;
    Doc& d = *front;
    if (!d.ed.modified() || d.hist_rev == d.ed.revision() || !wanted(d)) return;
    const u64 now = now_ns();
    if (!d.hist_ns) {  // (the clock starts at the first change)
        d.hist_ns = now;
        d.hist_rev = ~0ull - 1;
        return;
    }
    if (now - d.hist_ns >= kTypedEvery) keep_doc(d, false, d.ed.buf.text(0, d.ed.buf.size()));
}

// A version against the text now, as a unified diff: its hunks, three
// lines around each (those whose lines around would meet or overlap, one);
// style 1 what is now and was not, 2 what was and is
// not, 3 a hunk's heading.
void diff_text(std::string_view was, std::string_view now, std::string* text, std::vector<u32>* off, std::vector<u8>* style, i64* first) {
    auto lines_of = [](std::string_view t) {
        std::vector<std::string_view> out;
        for (size_t at = 0; at < t.size();) {
            size_t nl = t.find('\n', at);
            if (nl == std::string_view::npos) nl = t.size();
            out.push_back(t.substr(at, nl - at));
            at = nl + 1;
        }
        return out;
    };
    const std::vector<std::string_view> a = lines_of(was), b = lines_of(now);
    const std::vector<GitHunk> hunks = diff_lines(line_hashes(was), line_hashes(now));
    auto add = [&](u8 st, char lead, std::string_view line) {
        const u32 at = static_cast<u32>(text->size());
        if (style->empty() || style->back() != st) off->push_back(at), style->push_back(st);
        *text += lead;
        *text += line;
        *text += '\n';
    };
    *first = -1;
    i64 shift = 0;  // (a line of the text now, less this, is that line in the version)
    i64 shown = 0;  // (the lines of the text now up to here are done with)
    for (size_t k = 0; k < hunks.size(); ++k) {
        const GitHunk& h = hunks[k];
        const i64 b0 = h.line, b1 = h.line + h.count, a0 = b0 - shift, a1 = a0 + h.removed;
        const bool joined = k > 0 && b0 - shown <= 3;  // (`shown` is three lines past the hunk before)
        const i64 c0 = joined ? shown : std::max<i64>(0, b0 - 3);
        i64 c1 = std::min<i64>(static_cast<i64>(b.size()), b1 + 3);
        if (k + 1 < hunks.size()) c1 = std::min<i64>(c1, hunks[k + 1].line);
        if (!joined) add(3, '@', "@ -" + std::to_string(a0 - (b0 - c0) + 1) + " +" + std::to_string(c0 + 1) + " @@");
        if (*first < 0) *first = static_cast<i64>(std::count(text->begin(), text->end(), '\n')) - 1;
        for (i64 l = c0; l < b0; ++l) add(0, ' ', b[static_cast<size_t>(l)]);
        for (i64 l = a0; l < a1 && l < static_cast<i64>(a.size()); ++l) add(2, '-', a[static_cast<size_t>(l)]);
        for (i64 l = b0; l < b1; ++l) add(1, '+', b[static_cast<size_t>(l)]);
        for (i64 l = b1; l < c1; ++l) add(0, ' ', b[static_cast<size_t>(l)]);
        shown = c1;
        shift += static_cast<i64>(h.count) - static_cast<i64>(h.removed);
    }
    if (text->empty()) {
        off->push_back(0), style->push_back(4);
        *text = "(the same as now)";
    }
}

namespace {

std::vector<PastText> list_of(PastWork& w) {
    std::vector<DiscardedText> discarded;
    if (!w.discarded.empty() && !w.path.empty())
        for (DiscardedText& t : discarded_list(w.discarded, static_cast<i64>(std::time(nullptr))))
            if (t.path == w.path) discarded.push_back(std::move(t));
    const std::vector<HistoryEntry> versions = w.dir.empty() ? std::vector<HistoryEntry>() : history_list(w.dir);
    const bool both = w.states.size() > 1 && !versions.empty();
    return past_list(w.states, both ? past_hashes(w.texts, kHashedMost) : std::unordered_map<u64, u64>(), versions, discarded);
}

// The lines gone in and out since each of these.
void count_rows(PastWork& w, std::vector<PastText>* rows, const std::stop_token& stop) {
    const std::vector<u64> now = line_hashes(w.texts.now());
    std::unordered_map<u64, PastText*> states;
    for (PastText& t : *rows) {
        if (stop.stop_requested()) return;
        t.added = t.removed = PastText::kUnread, t.counted = true;
        std::string text, why;
        if (t.kind == PastText::kUndo) states[t.state] = &t;
        else if (t.kind == PastText::kDiscarded ? discarded_read(w.discarded, t.file, &text, &why) : history_read(t.file, &text)) past_count(&t, line_hashes(text), now);
    }
    if (states.empty()) return;
    w.texts.each([&](u64 id, std::span<const Piece> text) {
        if (const auto it = states.find(id); it != states.end()) past_count(it->second, line_hashes(text), now), states.erase(it);
        return !states.empty() && !stop.stop_requested();
    });
}

std::string name_of(const Doc& d) { return d.ed.path.empty() ? "this tab" : base_name(d.ed.path); }

}  // namespace

std::shared_ptr<PastWork> HistoryFeature::past_work(Doc& d) const {
    auto w = std::make_shared<PastWork>();
    w->hold = d.ed.piece_readers.hold();
    w->texts = d.ed.undo_texts();
    if (d.has_own_text() && !d.read_only && !d.loading) w->states = d.ed.undo_states();
    if (!d.ed.path.empty()) w->dir = folder(d);
    w->discarded = discarded;
    w->path = !d.given.empty() ? d.given : d.ed.path.empty() ? std::string() : full_path(d.ed.path);
    return w;
}

std::vector<PastText> HistoryFeature::past(Doc& d) { return list_of(*past_work(d)); }

bool HistoryFeature::past_read(const Doc& d, const PastText& t, std::string* text) const {
    std::string why;
    if (t.kind == PastText::kDiscarded) return discarded_read(discarded, t.file, text, &why);
    if (t.kind != PastText::kUndo) return history_read(t.file, text);
    // (Its number may be another state's by now: the file was opened again.)
    return d.ed.undo_text(t.state, text) && (!t.hash || history_hash(*text) == t.hash);
}

// The lines of those of rows [from, to) not counted yet, as many as one job
// takes, counted on a thread (none to count, or the text is too large: nothing).
void HistoryFeature::past_counts(Doc& d, const std::vector<PastText>& rows, size_t from, size_t to, std::function<void(const std::vector<size_t>& which, std::vector<PastText> counted)> then) {
    if (d.ed.buf.size() > kLargest) return;
    const size_t most = static_cast<size_t>(std::clamp<u64>(kCountedAtOnce / std::max<u64>(d.ed.buf.size(), 1), 1, 500));
    std::vector<size_t> which;
    std::vector<PastText> some;
    for (size_t i = from; i < std::min(to, rows.size()) && which.size() < most; ++i)
        if (!rows[i].counted) which.push_back(i), some.push_back(rows[i]);
    if (which.empty()) return;
    tasks_.job([w = past_work(d), which = std::move(which), some = std::move(some), then = std::move(then)](std::stop_token stop) -> std::function<void()> {
        std::vector<PastText> counted = some;
        count_rows(*w, &counted, stop);
        w->hold.reset();
        return [which, counted = std::move(counted), then] { then(which, counted); };
    });
}

// "Show the file's local history".
void HistoryFeature::show() {
    Doc& d = *docs_.front_doc();
    if (d.read_only) return status_.notify("The tab in front is not a file to edit: it has no local history");
    std::vector<PastText> entries = past(d);
    if (entries.empty()) return status_.notify(d.ed.path.empty() ? "Nothing has been changed in this tab yet" : "No local history of " + name_of(d));
    auto v = std::make_shared<HistoryView>();
    v->source = d.id;
    v->entries = std::move(entries);
    view_ = v;
    std::vector<std::string> rows;
    const i64 now = static_cast<i64>(std::time(nullptr));
    // (In columns: what follows two spaces or more is drawn at its own column.)
    auto column = [](std::string s, size_t wide) { return s.resize(std::max(wide, s.size()), ' '), s + "  "; };
    for (const PastText& e : v->entries) {
        const std::string clock = past_clock(e);
        rows.push_back(clock.empty() ? past_what(e) : column(clock, 19) + column(past_what(e), 20) + ago_text(now - e.when_ms / 1000));
    }
    status_.find_preview_item("Local history of " + name_of(d), std::move(rows), 0, [this](int i) { try_version(i); },
                            [this](int i) { put_back(i); }, [this] { close_tab(); });
    try_version(0);
    count_listed();
}

// The open list's rows counted, some at a time, each said at its right.
void HistoryFeature::count_listed() {
    const std::shared_ptr<HistoryView> v = view_;
    Doc* const d = v ? docs_.find_doc(v->source) : nullptr;
    if (!d) return;
    past_counts(*d, v->entries, 0, v->entries.size(), [this, v](const std::vector<size_t>& which, std::vector<PastText> counted) {
        if (view_ != v) return;  // (shut, or another's)
        for (size_t k = 0; k < which.size(); ++k) v->entries[which[k]] = std::move(counted[k]);
        std::vector<std::string> notes;
        for (const PastText& e : v->entries) notes.push_back(past_change(e));
        status_.find_notes(std::move(notes));
        status_.redraw();
        count_listed();
    });
}

// ---------------------------------------------------------------- the docked list

const std::vector<PastText>& HistoryFeature::docked() const {
    static const std::vector<PastText> none;
    return docked_ ? docked_->rows : none;
}
u64 HistoryFeature::docked_doc() const { return docked_ ? docked_->doc : 0; }
u64 HistoryFeature::docked_serial() const { return docked_serial_; }

void HistoryFeature::docked_tick(Doc* d) {
    if (!d) {
        if (docked_) docked_.reset(), ++docked_serial_, status_.redraw();
        return;
    }
    const u64 rev = d->ed.revision(), written_now = written(), now = now_ns();
    if (!docked_ || docked_->doc != d->id) {  // (another file: its list at once, not the last one's meanwhile)
        docked_ = std::make_shared<HistoryDocked>();
        docked_->doc = d->id, docked_->rev = docked_->seen = rev, docked_->written = written_now;
        docked_->rows = past(*d);
        ++docked_serial_;
        return status_.redraw();
    }
    HistoryDocked& k = *docked_;
    if (rev != k.seen) k.seen = rev, k.change_ns = now;
    if (k.asked || (written_now == k.written && (rev == k.rev || now < k.change_ns + kListAfterNs))) return;
    k.asked = true, k.rev = rev, k.written = written_now;  // (as it was before the folder is read: one written meanwhile is read next time)
    tasks_.job([this, w = past_work(*d), at = std::weak_ptr(docked_)](std::stop_token) -> std::function<void()> {
        std::vector<PastText> rows = list_of(*w);
        w->hold.reset();
        return [this, at, rows = std::move(rows)] {
            const std::shared_ptr<HistoryDocked> to = at.lock();
            if (!to) return;
            // (What was counted stays on show until it is counted again.)
            std::unordered_map<std::string, const PastText*> had;
            for (const PastText& t : to->rows) had[past_key(t)] = &t;
            std::vector<PastText> next = rows;
            for (PastText& t : next)
                if (const auto it = had.find(past_key(t)); it != had.end()) t.added = it->second->added, t.removed = it->second->removed;
            to->rows = std::move(next);
            to->asked = false;
            ++docked_serial_;
            status_.redraw();
        };
    });
}

void HistoryFeature::docked_shown(size_t from, size_t to) {
    if (!docked_) return;
    HistoryDocked& k = *docked_;
    k.from = from, k.to = to;
    Doc* const d = docs_.find_doc(k.doc);
    if (k.asked || k.counting || !d || d->ed.revision() != k.rev) return;  // (the list is to be made again first)
    k.counting = std::any_of(k.rows.begin() + static_cast<std::ptrdiff_t>(std::min(from, k.rows.size())), k.rows.begin() + static_cast<std::ptrdiff_t>(std::min(to, k.rows.size())), [](const PastText& t) { return !t.counted; }) && d->ed.buf.size() <= kLargest;
    if (!k.counting) return;
    past_counts(*d, k.rows, from, to, [this, at = std::weak_ptr(docked_), serial = docked_serial_](const std::vector<size_t>& which, std::vector<PastText> counted) {
        const std::shared_ptr<HistoryDocked> on = at.lock();
        if (!on) return;
        on->counting = false;
        if (serial == docked_serial_)
            for (size_t i = 0; i < which.size(); ++i) on->rows[which[i]] = std::move(counted[i]);
        status_.redraw();
    });
}

int HistoryFeature::docked_wait_ms() const {
    if (!docked_ || docked_->asked || docked_->seen == docked_->rev) return -1;
    const u64 now = now_ns(), due = docked_->change_ns + kListAfterNs;
    return now >= due ? 0 : static_cast<int>((due - now) / 1'000'000) + 1;
}

// (The tests: the docked list, if it is on show, is of the text as it is now
// and of every version written, the rows on show counted.)
bool HistoryFeature::docked_settled() const {
    if (!docked_) return true;
    const HistoryDocked& k = *docked_;
    const Doc* const d = docs_.find_doc(k.doc);
    if (!d || k.asked || k.counting || k.rev != d->ed.revision() || k.written != written()) return !d;
    for (size_t i = k.from; i < std::min(k.to, k.rows.size()); ++i)
        if (!k.rows[i].counted && d->ed.buf.size() <= kLargest) return false;
    return true;
}

// A version tried out: its diff against now, in the tab beside the file.
void HistoryFeature::try_version(int i) {
    if (!view_ || i < 0 || static_cast<size_t>(i) >= view_->entries.size()) return;
    HistoryView& v = *view_;
    Doc* src = docs_.find_doc(v.source);
    if (!src) return;
    std::string was;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    i64 first = 0;
    if (past_read(*src, v.entries[static_cast<size_t>(i)], &was)) diff_text(was, src->ed.buf.text(0, src->ed.buf.size()), &text, &off, &style, &first);
    else text = "(this text cannot be read, or is not kept any more)", off = {0}, style = {4};
    Doc* tab = v.tab ? docs_.find_doc(v.tab) : nullptr;
    if (!tab) {
        tab = layout_.new_doc_after(v.source);
        tab->title = "History: " + name_of(*src);
        tab->read_only = true;
        v.tab = tab->id;
    }
    panels_.view_fill(tab->id, std::move(text), std::move(off), std::move(style), std::max<i64>(0, first), 0);
    layout_.tab_revealed(v.tab);
    frame_.theme_pick();
    status_.redraw();
}

// From the docked History (appright.cpp): a version's diff in the tab beside
// the file, or the version put back.
void HistoryFeature::compare(u64 doc, const std::vector<PastText>& entries, int i) {
    if (i < 0 || static_cast<size_t>(i) >= entries.size()) return;
    if (!view_ || view_->source != doc) {
        view_ = std::make_shared<HistoryView>();
        view_->source = doc;
    }
    view_->entries = entries;
    try_version(i);
}

void HistoryFeature::restore(u64 doc, const std::vector<PastText>& entries, int i) {
    if (i < 0 || static_cast<size_t>(i) >= entries.size()) return;
    if (!view_ || view_->source != doc) {
        view_ = std::make_shared<HistoryView>();
        view_->source = doc;
    }
    view_->entries = entries;
    put_back(i);
}

// The tab of diffs goes, and the file is in front again.
void HistoryFeature::close_tab() {
    if (!view_) return;
    const HistoryView v = *view_;
    view_.reset();
    if (v.tab) docs_.close_tab(v.tab);
    layout_.tab_revealed(v.source);
    status_.redraw();
}

// Enter: the text put back in the file, as one edit: one undo takes it back,
// whichever store it came from (an undo state too: the steps between are not
// undone one by one).
void HistoryFeature::put_back(int i) {
    if (!view_ || i < 0 || static_cast<size_t>(i) >= view_->entries.size()) return close_tab();
    const u64 source = view_->source;
    const Doc* const from = docs_.find_doc(source);
    std::string was;
    const bool read = from && past_read(*from, view_->entries[static_cast<size_t>(i)], &was);
    close_tab();
    Doc* d = docs_.find_doc(source);
    if (!d) return;
    if (!read) return status_.notify("That text of " + name_of(*d) + " cannot be read, or is not kept any more: nothing was put back", 1);
    if (d->read_only || !d->has_own_text()) return status_.notify(name_of(*d) + " cannot be changed in this tab: no version was put back", 1);
    if (Pane* p = layout_.tab_split(source); p != input_.keys_split()) input_.keys_back(p);
    if (workspace_.config().modal) {
        docs_.vim_attach();
        if (const int m = input_.vim_mode(); m == Vim::kInsert || m == Vim::kReplace) input_.vim_keys("<Esc>");  // (else it would be a part of what is being typed, undone with it)
    }
    if (d->ed.buf.size() == was.size() && d->ed.buf.text(0, was.size()) == was) return status_.notify(name_of(*d) + " has that text already");
    d->ed.begin_group();
    d->ed.become(was);
    d->ed.end_group();
    docs_.cursor_shown();
    status_.redraw();
}

// For the tests: the versions kept of the file in front (saved or typed,
// newest first), once what is being written has been.
std::string HistoryFeature::dump() {
    tasks_.settle_until([&] { return (!work_ || work_->idle()) && docked_settled(); }, 10'000);
    std::string out;
    for (const HistoryEntry& e : history_list(folder(*docs_.front_doc()))) out += e.saved ? "s" : "t";
    return out.empty() ? "none" : out;
}

}  // namespace blit
