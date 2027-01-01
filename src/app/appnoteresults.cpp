// A note's live results in the app (appnoteresults.hpp): what the previews
// show of them, and the commands that put one into a note and freeze it.
#include "appnoteresults.hpp"

#include <algorithm>
#include <optional>
#include <shared_mutex>
#include <utility>

#include "appnotequeries.hpp"
#include "appnotes.hpp"
#include "doc.hpp"
#include "fnv.hpp"
#include "fsio.hpp"
#include "imagetabs.hpp"
#include "lsp.hpp"
#include "mainqueue.hpp"
#include "notelinks.hpp"
#include "noteresult.hpp"
#include "noteresultread.hpp"
#include "paths.hpp"
#include "pathwatch.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "tabletabs.hpp"
#include "textchange.hpp"
#include "wave.hpp"
#include "wavetabs.hpp"

namespace blit {

namespace {

constexpr u32 kQuietMs = 300;         // a file being written, or a run's rows: once they are all there
constexpr size_t kMostProjects = 24;  // whose results are offered

// What is on show in a tab, as a result of its file: a dump's signals and
// time, a table's plot, a picture. None: it is none of these.
std::optional<NoteResultAsk> asked_of(const Doc& d) {
    NoteResultAsk a;
    if (d.wave) {
        a.kind = NoteResultAsk::kWaves, a.target = tilde_path(WaveTabs::path(*d.wave));
        const WaveTabs::OnShow on = WaveTabs::on_show(*d.wave);
        const std::shared_ptr<const Wave> w = WaveTabs::dump(*d.wave);
        if (on.signals.empty() || !w) return std::nullopt;
        const std::shared_lock lock(w->mu);
        a.signals = on.signals, a.from = note_wave_time(*w, on.from), a.to = note_wave_time(*w, on.to);
        return a;
    }
    a.kind = NoteResultAsk::kPlot;
    if (d.image) {
        const std::string& path = ImageTabs::path(*d.image);
        if (!note_result_picture(path)) return std::nullopt;
        return a.target = tilde_path(path), a;
    }
    const std::string full = d.ed.path.empty() ? std::string() : full_path(d.ed.path);
    if (full.empty()) return std::nullopt;
    if (d.table && TableTabs::is_table_path(full)) {
        a.target = tilde_path(full);
        if (std::string x; TableTabs::plotted(*d.table, &x, &a.y, &a.points)) a.x = x.empty() ? "row" : x;
        return a;
    }
    if (TableTabs::is_table_path(full) || note_result_picture(full)) return a.target = tilde_path(full), a;
    return std::nullopt;
}

// What a block is known by: the same one in the notes of two folders is two.
std::string key_of(const NoteResultHome& home, const std::string& block) { return home.folder + "\n" + home.shut + "\n" + block; }

std::string row_of(const NoteResultAsk& a) {
    if (a.kind == NoteResultAsk::kWaves)
        return "The waves on show: " + std::to_string(a.signals.size()) + (a.signals.size() == 1 ? " signal, " : " signals, ") + a.from + " to " + a.to;
    return (note_result_picture(a.target) ? "The picture on show: " : "The table on show, plotted: ") + std::string(path_base(a.target));
}

}  // namespace

NoteResultsFeature::NoteResultsFeature(NotesFeature& notes, NoteQueriesFeature& queries, BufferAccess& docs, Status& status, TaskRunner& tasks, Workspace& workspace, InputAccess& input)
    : notes_(notes), queries_(queries), docs_(docs), status_(status), tasks_(tasks), workspace_(workspace), input_(input), known_(std::make_shared<const Known>()) {}
NoteResultsFeature::~NoteResultsFeature() = default;

bool NoteResultsFeature::busy() const { return under_way_ > 0 || queries_.busy(); }

// (`note` is a path, or a cell's or an unsaved note's: the first folder's.)
NoteResultHome NoteResultsFeature::home_of(const std::string& note) const { return note_result_home_of(notes_.folders(), notes_.inside(note)); }

// ---------------------------------------------------------------- shown

std::function<std::string(const std::string& block, i64 line)> NoteResultsFeature::shown(const std::string& note) const {
    return [known = known_, home = home_of(note), query = queries_.shown(note)](const std::string& block, i64 line) {
        if (NoteQueriesFeature::is(block)) return query(block);
        if (const auto it = known->find(key_of(home, block)); it != known->end()) return note_result_markdown(*it->second, line);
        NoteResultShown s;
        if (!note_result_ask(block, &s.ask, &s.why)) s.how = NoteResultShown::kWrong;
        return note_result_markdown(s, line);
    };
}

u64 NoteResultsFeature::gen(const std::vector<std::string>& blocks, const std::string& note) const {
    if (blocks.empty()) return 0;
    const NoteResultHome home = home_of(note);
    u64 h = 0;
    for (const std::string& b : blocks)
        if (NoteQueriesFeature::is(b)) h = fnv1a_step(h, queries_.gen(b, note));
        else if (const auto it = entries_.find(key_of(home, b)); it != entries_.end()) h = fnv1a_step(h, it->second.gen);
    return h;
}

void NoteResultsFeature::want(u64 view, const std::vector<std::string>& all, const std::string& note) {
    std::vector<std::string> blocks, asked;
    for (const std::string& b : all) (NoteQueriesFeature::is(b) ? asked : blocks).push_back(b);
    queries_.want(view, asked, note);
    const NoteResultHome home = blocks.empty() ? NoteResultHome() : home_of(note);
    std::set<std::string> keys;
    for (const std::string& b : blocks) keys.insert(key_of(home, b));
    std::vector<std::string> gone;
    for (auto& [key, e] : entries_) {
        if (!keys.contains(key)) e.views.erase(view);
        if (e.views.empty()) gone.push_back(key);
    }
    for (const std::string& k : gone) forget(k);
    for (const std::string& b : blocks) {
        const std::string key = key_of(home, b);
        const auto [it, fresh] = entries_.try_emplace(key);
        it->second.views.insert(view);
        if (!fresh) continue;
        it->second.block = b, it->second.home = home;
        read(key);
    }
}

void NoteResultsFeature::forget(const std::string& key) {
    watch(key, {});
    entries_.erase(key);
}

void NoteResultsFeature::watch(const std::string& key, const std::vector<std::string>& paths) {
    Entry& e = entries_[key];
    for (const std::string& p : e.watched) {
        if (std::ranges::find(paths, p) != paths.end()) continue;
        Watch& w = watches_[p];
        w.keys.erase(key);
        if (w.keys.empty()) watches_.erase(p);
    }
    for (const std::string& p : paths) {
        Watch& w = watches_[p];
        w.keys.insert(key);
        if (w.on) continue;
        PathWatchSpec spec;
        spec.path = p, spec.quiet_ms = kQuietMs;
        spec.notify = [this, p, main = tasks_.main_queue().handle()] { main.post([this, p] { changed(p); }); };
        w.on = std::make_unique<PathWatch>(std::move(spec));
    }
    e.watched = paths;
}

void NoteResultsFeature::changed(const std::string& path) {
    const auto it = watches_.find(path);
    if (it == watches_.end()) return;
    (void)it->second.on->take();
    const std::vector<std::string> keys(it->second.keys.begin(), it->second.keys.end());
    for (const std::string& k : keys) {
        Entry& e = entries_[k];
        std::erase_if(e.views, [&](u64 v) { return !(v & kSplit) && !docs_.find_doc(v); });  // (previews closed since)
        if (e.views.empty()) forget(k);
        else read(k);
    }
}

void NoteResultsFeature::read(const std::string& key) {
    Entry& e = entries_[key];
    if (e.reading) return void(e.again = true);
    e.reading = true, e.again = false;
    ++under_way_;
    tasks_.job([this, key, block = e.block, notes = e.home](std::stop_token stop) -> std::function<void()> {
        auto now = std::make_shared<const NoteResultShown>(note_result_get(block, notes, true, stop));
        return [this, key, now, paths = note_result_watched(block, notes)] {
            --under_way_;
            const auto it = entries_.find(key);
            if (it == entries_.end()) return;
            Entry& got = it->second;
            got.reading = false;
            const bool first = got.watched.empty();
            watch(key, paths);
            if (std::string said = note_result_markdown(*now, 0) + now->picture; !got.now || said != got.said) {
                got.now = now, got.said = std::move(said), got.gen = ++gens_;
                Known all;
                for (const auto& [k, x] : entries_)
                    if (x.now) all.emplace(k, x.now);
                known_ = std::make_shared<const Known>(std::move(all));
                status_.redraw();
            }
            if (got.again || first) read(key);  // (first: it may have changed before it was watched)
        };
    });
}

// ---------------------------------------------------------------- put into a note

bool NoteResultsFeature::in_note() const {
    const Doc* const d = docs_.front_doc();
    return d && !d->read_only && !d->drawn_over() && note_file(d->ed.path) && !notes_.inside(full_path(d->ed.path)).empty();
}

void NoteResultsFeature::put(const NoteResultAsk& ask, bool note, u64 doc) {
    const std::string block = note_result_block(ask);
    if (!note) {
        input_.clip_set(block);
        return status_.notify("Copied: paste it into a note, whose preview shows the result");
    }
    Doc* const d = docs_.front_doc();
    if (!d || d->id != doc) return;  // (another tab by now)
    // (On a line of its own: the cursor's, if nothing is on it, else after it.)
    const Buffer& buf = d->ed.buf;
    const u64 line = docs_.front_cursor_line(), from = buf.line_start(line), end = line + 1 < buf.line_count() ? buf.line_start(line + 1) - 1 : buf.size();
    const bool bare = str_trim(buf.text(from, end - from)).empty();
    const std::string text = (bare ? "" : "\n\n") + std::string(str_trim_right(block, "\n"));
    if (!docs_.front_changes({{bare ? from : end, end, text}}, {(bare ? from : end) + text.size()})) return;
    docs_.cursor_shown();
    status_.redraw();
}

void NoteResultsFeature::embed() {
    const Doc* const front = docs_.front_doc();
    const bool note = in_note();
    const u64 doc = front ? front->id : 0;
    std::vector<NoteResultFound> here;
    if (front && !note)
        if (const std::optional<NoteResultAsk> a = asked_of(*front)) here.push_back({*a, row_of(*a)});
    std::vector<std::string> projects;
    const auto add = [&](const std::string& path) {
        if (!path.empty() && !is_remote(path) && projects.size() < kMostProjects && std::ranges::find(projects, path) == projects.end()) projects.push_back(path);
    };
    if (const std::string* open = workspace_.open_folder()) add(*open);
    for (const std::string& p : workspace_.extra_folders()) add(p);
    add(workspace_.build_root());
    for (const std::string& p : workspace_.recent_folders()) add(p);
    ++under_way_;
    tasks_.job([this, note, doc, here = std::move(here), projects = std::move(projects)](std::stop_token stop) mutable -> std::function<void()> {
        for (const std::string& p : projects) {
            if (stop.stop_requested()) break;
            for (NoteResultFound& f : note_results_of(p)) {
                f.said = std::string(path_base(p)) + ": " + f.ask.task + " (" + note_result_word(f.ask.kind) + "), " + f.said;
                here.push_back(std::move(f));
            }
        }
        return [this, note, doc, found = std::move(here)] {
            --under_way_;
            std::vector<std::string> rows;
            for (const NoteResultFound& f : found) rows.push_back(f.said);
            const size_t files = rows.size();
            rows.emplace_back("A data file's plot, or a picture\xE2\x80\xA6");
            rows.emplace_back("A stretch of a waveform\xE2\x80\xA6");
            status_.choose(note ? "Embed which result" : "Copy which result for a note", rows, [this, note, doc, found, files](int i) {
                if (i < 0) return;
                const size_t k = static_cast<size_t>(i);
                if (k < files) return put(found[k].ask, note, doc);
                const bool waves = k > files;
                status_.ask_file(waves ? "Which dump" : "Which CSV, TSV or picture", {}, [this, note, doc, waves](const std::string& picked) -> std::string {
                    if (picked.empty()) return {};
                    NoteResultAsk a;
                    a.kind = waves ? NoteResultAsk::kWaves : NoteResultAsk::kPlot, a.target = tilde_path(full_path(picked));
                    const bool can = waves ? WaveTabs::is_wave_path(picked) : TableTabs::is_table_path(picked) || note_result_picture(picked);
                    if (is_remote(a.target)) return "That file is on another machine: a note shows only what is on this one";
                    if (!can) return std::string(path_base(picked)) + (waves ? " is no waveform dump" : " is no CSV, TSV or picture");
                    put(a, note, doc);
                    return {};
                });
            });
            status_.find_ask_footer(note ? "It shows the newest run, and runs nothing" : "Copied, to paste into a note");
        };
    });
}

// ---------------------------------------------------------------- frozen

void NoteResultsFeature::freeze(u64 doc, u32 line, i64 run) {
    Doc* const d = docs_.find_doc(doc);
    if (!d) return;
    if (d->read_only) return status_.notify("The note is read-only", 1);
    const std::optional<NoteResultEdit> e = note_result_freeze(d->ed.buf.text(0, d->ed.buf.size()), line, run);
    if (!e) return;
    const u64 c = d->ed.cursor();  // (it stays where it was in the text)
    if (docs_.front_doc() == d) (void)docs_.front_changes({{e->from, e->to, e->text}}, {c < e->to ? std::min<u64>(c, e->from) : c - (e->to - e->from) + e->text.size()});
    else d->ed.apply_remote(e->from, e->to - e->from, e->text);
    status_.notify(run ? "Frozen at the run of " + note_result_time(run) : "It follows the newest run again");
}

bool NoteResultsFeature::follow(const std::string& url, u64 doc, u32 from) {
    if (queries_.follow(url, doc)) return true;
    u32 line = 0;
    i64 run = 0;
    if (!note_result_link(url, &line, &run)) return false;
    freeze(doc, from + line, run);
    return true;
}

void NoteResultsFeature::freeze_here() {
    const Doc* const d = docs_.front_doc();
    const u32 line = static_cast<u32>(docs_.front_cursor_line());
    const std::optional<std::string> block = d && in_note() ? note_result_at(d->ed.buf.text(0, d->ed.buf.size()), line) : std::nullopt;
    if (!block) return status_.notify("Put the cursor in a note's ```result block first", 1);
    ++under_way_;
    tasks_.job([this, block = *block, line, doc = d->id, notes = home_of(full_path(d->ed.path))](std::stop_token) -> std::function<void()> {
        return [this, block, line, doc, runs = note_result_runs(block, notes)] {
            --under_way_;
            if (runs.empty()) return status_.notify("There is no run of it here to freeze it at", 1);
            std::vector<std::string> rows{"The newest, as it changes"};
            for (const NoteResultRun& r : runs) rows.push_back(r.said);
            status_.choose("Show which run", std::move(rows), [this, block, line, doc, runs](int i) {
                const Doc* const now = docs_.find_doc(doc);
                if (i < 0 || static_cast<size_t>(i) > runs.size() || !now || note_result_at(now->ed.buf.text(0, now->ed.buf.size()), line) != block) return;
                freeze(doc, line, i ? runs[static_cast<size_t>(i) - 1].at : 0);
            });
        };
    });
}

}  // namespace blit
