// Local history (history.hpp): a file's text kept at each save, and every
// few minutes while it is being typed in, on a thread of its own (another
// machine's too: kept here, by its whole ssh:// or docker:// path, from the
// text here, so that the machine is never asked for it); "Show
// the file's local history" lists what was kept, each tried out as a diff
// against the text as it is now (in a tab beside it), and one chosen is
// put back, as one edit (one undo takes it back).
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <condition_variable>
#include <ctime>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>

#include "amount.hpp"
#include "apphistory.hpp"
#include "doc.hpp"
#include "secretscan.hpp"
#include "scripthooks.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "grammars.hpp"
#include "history.hpp"
#include "remote.hpp"
#include "threadstart.hpp"
#include "throwaway.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr u64 kTypedEvery = 5ull * 60 * 1'000'000'000;  // a version kept while typing goes on, this often
constexpr size_t kMost = 200;                           // versions kept of a file
constexpr u64 kLargest = 16u << 20;                     // larger files are not kept

i64 wall_ms() { return static_cast<i64>(std::time(nullptr)) * 1000 + static_cast<i64>((now_ns() / 1'000'000) % 1000); }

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
    std::vector<HistoryEntry> entries;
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

std::string when_text(const HistoryEntry& e) {
    const std::time_t t = static_cast<std::time_t>(e.when_ms / 1000);
    std::tm tm{};
    localtime_r(&t, &tm);
    char clock[32];
    std::strftime(clock, sizeof clock, "%a %e %b %H:%M", &tm);
    return ago_text(static_cast<i64>(std::time(nullptr)) - e.when_ms / 1000) + "  \xC2\xB7 " + (e.saved ? "saved" : "while typing") + "  \xC2\xB7 " + clock;
}

}  // namespace

// "Show the file's local history".
void HistoryFeature::show() {
    Doc& d = *docs_.front_doc();
    if (d.ed.path.empty() || d.read_only) return status_.notify("The tab in front is not a saved file: its local history is of a file's saves");
    std::vector<HistoryEntry> entries = history_list(folder(d));
    if (entries.empty()) return status_.notify("No local history of " + std::string(base_name(d.ed.path)));
    auto v = std::make_shared<HistoryView>();
    v->source = d.id;
    v->entries = std::move(entries);
    view_ = v;
    std::vector<std::string> rows;
    for (const HistoryEntry& e : v->entries) rows.push_back(when_text(e));
    status_.find_preview_item("Local history of " + std::string(base_name(d.ed.path)), std::move(rows), 0, [this](int i) { try_version(i); },
                            [this](int i) { put_back(i); }, [this] { close_tab(); });
    try_version(0);
}

// A version tried out: its diff against now, in the tab beside the file.
void HistoryFeature::try_version(int i) {
    if (!view_ || i < 0 || static_cast<size_t>(i) >= view_->entries.size()) return;
    HistoryView& v = *view_;
    Doc* src = docs_.find_doc(v.source);
    if (!src) return;
    std::string was;
    if (!history_read(v.entries[static_cast<size_t>(i)].file, &was)) was.clear();
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    i64 first = 0;
    diff_text(was, src->ed.buf.text(0, src->ed.buf.size()), &text, &off, &style, &first);
    Doc* tab = v.tab ? docs_.find_doc(v.tab) : nullptr;
    if (!tab) {
        tab = layout_.new_doc_after(v.source);
        tab->title = "History: " + std::string(base_name(src->ed.path));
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
void HistoryFeature::compare(u64 doc, const std::vector<HistoryEntry>& entries, int i) {
    if (i < 0 || static_cast<size_t>(i) >= entries.size()) return;
    if (!view_ || view_->source != doc) {
        view_ = std::make_shared<HistoryView>();
        view_->source = doc;
    }
    view_->entries = entries;
    try_version(i);
}

void HistoryFeature::restore(u64 doc, const std::vector<HistoryEntry>& entries, int i) {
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

// Enter: the version put back in the file, as one edit.
void HistoryFeature::put_back(int i) {
    if (!view_ || i < 0 || static_cast<size_t>(i) >= view_->entries.size()) return close_tab();
    const u64 source = view_->source;
    std::string was;
    const bool read = history_read(view_->entries[static_cast<size_t>(i)].file, &was);
    close_tab();
    Doc* d = docs_.find_doc(source);
    if (!d || !read) return;
    if (d->read_only || !d->has_own_text()) return status_.notify(std::string(base_name(d->ed.path)) + " cannot be changed in this tab: no version was put back", 1);
    if (Pane* p = layout_.tab_split(source); p != input_.keys_split()) input_.keys_back(p);
    if (workspace_.config().modal) docs_.vim_attach();
    const u64 line = d->ed.buf.line_of(d->ed.cursor());
    d->ed.replace(0, d->ed.buf.size(), was);
    d->ed.move_to(d->ed.buf.line_start(std::min<u64>(line, d->ed.buf.line_count() - 1)), false);
    docs_.cursor_shown();
    status_.redraw();
}

// For the tests: the versions kept of the file in front (saved or typed,
// newest first), once what is being written has been.
std::string HistoryFeature::dump() {
    tasks_.settle_until([&] { return !work_ || work_->idle(); }, 10'000);
    std::string out;
    for (const HistoryEntry& e : history_list(folder(*docs_.front_doc()))) out += e.saved ? "s" : "t";
    return out.empty() ? "none" : out;
}

}  // namespace blit
