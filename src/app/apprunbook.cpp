// Runbooks in the app (apprunbook.hpp).
#include "apprunbook.hpp"

#include <algorithm>
#include <cstdlib>

#include "appnoterun.hpp"
#include "appnotes.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "look.hpp"
#include "notefiles.hpp"
#include "notemd.hpp"
#include "notetemplate.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "termblocks.hpp"
#include "textbox.hpp"

namespace blit {

namespace {

constexpr u64 kMostText = 2u << 20;   // (a file larger than this is no run)
constexpr size_t kMostRuns = 20;      // a runbook's runs looked through for one not finished: the latest
constexpr size_t kMostSaid = 90;      // characters of a step in a question

std::string now_text() { return note_today() + " " + note_time(); }
std::string text_of(const Doc& d) { return d.ed.buf.text(0, d.ed.buf.size()); }

std::string step_said(u32 number, u32 count) { return "step " + std::to_string(number) + " of " + std::to_string(count); }

std::string system_name() {
    for (const char* k : {"USER", "LOGNAME"})
        if (const char* v = std::getenv(k); v && *v) return v;
    return {};
}

}  // namespace

// The Markdown file in front; `run`: only if it is a run. Null, and why said.
Doc* RunbookFeature::front(bool run) {
    Doc* const d = docs_.front_doc();
    if (!d || d->nb || !d->has_own_text() || (!note_file(d->ed.path) && docs_.doc_language(*d) != "markdown")) return status_.notify("A runbook is a Markdown file or a note: this is neither", 1), nullptr;
    if (d->loading) return status_.notify("The file is still being read", 1), nullptr;
    if (d->ed.path.empty()) return status_.notify("Save the runbook first: its runs go beside it", 1), nullptr;
    if (run && d->read_only) return status_.notify("The run cannot be changed here", 1), nullptr;
    return d;
}

void RunbookFeature::on_worker(const std::string& path, std::function<std::function<void()>(std::stop_token)> work) {
    ++asking_;
    auto counted = [this, work = std::move(work)](std::stop_token stop) -> std::function<void()> {
        return [this, then = work(stop)] {
            --asking_;
            if (then) then();
        };
    };
    if (!is_remote(path)) return tasks_.job(std::move(counted));
    if (tasks_.remote_errand(std::move(counted))) return;
    --asking_;
    status_.notify("The run needs its machine, which cannot be reached", 2);
}

// Who does a step: as git calls them there, else the system.
void RunbookFeature::with_who(const std::string& path, std::function<void(const std::string& who)> then) {
    std::string host, there;
    split_remote(path, &host, &there);
    if (const auto it = who_.find(host); it != who_.end()) return then(it->second);
    on_worker(path, [this, host, dir = parent_of(path), then = std::move(then)](std::stop_token stop) -> std::function<void()> {
        std::string out;
        if (!fs_run(dir, "git config user.name", &out, 5000, stop)) out.clear();
        std::string who(str_trim(out.substr(0, out.find('\n'))));
        if (who.empty()) who = system_name();
        return [this, host, who, then] { then(who_[host] = who); };
    });
}

// ---------------------------------------------------------------- a run begun, or gone on with

void RunbookFeature::start() {
    Doc* const d = front(false);
    if (!d) return;
    const Runbook book = runbook_read(text_of(*d));
    if (!book.count) return status_.notify("The note has no steps: a runbook's are its tasks (- [ ] Stop the service)", 1);
    if (book.run()) {
        At at;
        RunbookStep s;
        if (!next(*d, &at, &s)) return;
        show(*d, s.line);
        return status_.notify("Goes on at " + step_said(s.number, book.count));
    }
    struct Open {
        std::string path, row;
        u32 line = 0;
    };
    const std::string path = full_path(d->ed.path);
    on_worker(path, [this, path, id = d->id](std::stop_token stop) -> std::function<void()> {
        const std::string folder = parent_of(path), name(path_base(path));
        std::vector<std::string> names;
        for (const FsEntry& e : fs_list(folder))
            if (!e.dir && runbook_file_of(e.name, name)) names.push_back(e.name);
        std::ranges::sort(names, std::greater<>());
        if (names.size() > kMostRuns) names.resize(kMostRuns);
        std::vector<Open> open;
        for (const std::string& n : names) {
            std::string text, why;
            if (stop.stop_requested() || !fs_read_whole(folder + "/" + n, &text, &why, kMostText, stop)) continue;
            const Runbook run = runbook_read(text);
            const RunbookStep* const at = run.step(run.next());
            if (run.run() && at) open.push_back({folder + "/" + n, "Go on with the run of " + run.started + ", at " + step_said(at->number, run.count) + ": " + text_cut(at->text, kMostSaid), at->line});
        }
        return [this, open, path, id, name] {
            if (open.empty()) return begin(id, path);
            std::vector<std::string> rows;
            for (const Open& o : open) rows.push_back(o.row);
            rows.emplace_back("Start a new run");
            status_.choose(std::string(note_title(name)) + " has a run that is not finished", std::move(rows), [this, open, path, id](int i) {
                if (i < 0) return;
                if (static_cast<size_t>(i) == open.size()) return begin(id, path);
                docs_.open_at(open[static_cast<size_t>(i)].path, open[static_cast<size_t>(i)].line, 0);
            });
        };
    });
}

void RunbookFeature::begin(u64 doc, const std::string& path) {
    const Doc* const d = docs_.find_doc(doc);
    if (!d) return;
    with_who(path, [this, path, text = text_of(*d)](const std::string& who) {
        on_worker(path, [this, path, text, who](std::stop_token) -> std::function<void()> {
            const std::string when = now_text(), run = runbook_begin(text, path_base(path), when, who);
            const std::string file = parent_of(path) + "/" + runbook_file(path, when);
            std::string to = file, why;
            for (int n = 2; fs_kind(to) != 0 && n < 100; ++n) to = file.substr(0, file.size() - 3) + " " + std::to_string(n) + ".md";  // (another begun this minute)
            const bool ok = fs_kind(to) == 0 && fs_write(to, run, &why);
            const Runbook book = runbook_read(run);
            const RunbookStep* const first = book.step(book.next());
            return [this, to, ok, why, line = first ? first->line : 0, count = book.count] {
                if (!ok) return status_.notify("The run was not begun: " + (why.empty() ? to + " is there already" : why), 2);
                notes_.saved(to);
                docs_.open_at(to, line, 0);
                status_.notify("A run of " + std::to_string(count) + (count == 1 ? " step" : " steps") + " begun, kept in " + std::string(path_base(to)));
            };
        });
    });
}

// ---------------------------------------------------------------- a step

// A run's next step. False, and why said: it is no run, or none is left.
bool RunbookFeature::next(Doc& d, At* at, RunbookStep* step) {
    const Runbook book = runbook_read(text_of(d));
    if (!book.run()) return status_.notify("Not a run of a runbook: \"Start or continue the runbook\" begins one", 1), false;
    const RunbookStep* const s = book.step(book.next());
    if (!s) return status_.notify("The run is finished: every step is done" + (book.skipped ? " or skipped (" + std::to_string(book.skipped) + ")" : std::string())), false;
    *at = {d.id, s->text, s->number, book.count};
    *step = *s;
    return true;
}

void RunbookFeature::step() {
    Doc* const d = front(false);
    if (!d) return;
    if (const Runbook book = runbook_read(text_of(*d)); !book.run()) return start();  // (the runbook itself: a run of it first)
    if (!front(true)) return;
    At at;
    RunbookStep s;
    if (!next(*d, &at, &s)) return;
    if (running_.contains(d->id)) return status_.notify("The run's " + step_said(running_[d->id], at.count) + " still runs", 1);
    show(*d, s.line);
    if (s.begun()) {
        const RunbookRecord& r = s.records.back();
        status_.choose("Step " + std::to_string(s.number) + " was begun at " + r.when + (r.who.empty() ? "" : " by " + r.who) + ", and how it ended is not known",
                       {"Run it again", "It was done", "Skip it"}, [this, at, path = full_path(d->ed.path)](int i) {
                           if (i == 0) run(at);
                           else if (i > 0) with_who(path, [this, at, i](const std::string&) { record(at, i == 1 ? RunbookRecord::kDone : RunbookRecord::kSkipped, i == 1 ? "said so after it was cut off" : "after it was cut off"); });
                       });
        return;
    }
    if (!s.cells.empty()) return run(at);
    ask_record(RunbookRecord::kDone, "What came out (may be empty)");
}

// The step's code run: that it was begun is on disk before it is.
void RunbookFeature::run(const At& at) {
    const Doc* const there = docs_.find_doc(at.doc);
    if (!there) return;
    const std::string path = full_path(there->ed.path);
    if (std::string why; !workspace_.may_run(path, &why)) return status_.notify(why, 1);
    with_who(path, [this, at](const std::string&) {
        Doc* const d = docs_.find_doc(at.doc);
        if (!d || running_.contains(at.doc)) return;
        record(at, RunbookRecord::kBegun, {});
        const Runbook book = runbook_read(text_of(*d));
        const RunbookStep* const s = book.step(book.next());
        if (!s || !s->begun() || s->text != at.text) return;  // (changed since: said by record)
        if (d->ed.modified() && !is_remote(d->ed.path)) return status_.notify("Not run: the run's note could not be saved, so what is done would not be known after", 2);
        running_[at.doc] = at.number;
        const bool started = cells_.run_lines(at.doc, s->line, s->end, [this, at](bool ok, const std::string& said, u64 ns) {
            running_.erase(at.doc);
            if (!docs_.find_doc(at.doc)) return;  // (its tab was closed: its note says it was begun)
            record(at, ok ? RunbookRecord::kDone : RunbookRecord::kFailed, ok ? std::string() : runbook_said(said), term_took_text(ns));
        });
        if (started) return status_.redraw();
        running_.erase(at.doc);
        record(at, RunbookRecord::kFailed, "its code could not be started");
    });
}

void RunbookFeature::skip() { ask_record(RunbookRecord::kSkipped, "Why it is skipped (may be empty)"); }
void RunbookFeature::went_wrong() { ask_record(RunbookRecord::kFailed, "What went wrong"); }

void RunbookFeature::ask_record(RunbookRecord::Kind kind, const std::string& what) {
    Doc* const d = front(true);
    At at;
    RunbookStep s;
    if (!d || !next(*d, &at, &s)) return;
    if (running_.contains(d->id)) return status_.notify("The run's " + step_said(running_[d->id], at.count) + " still runs", 1);
    show(*d, s.line);
    status_.ask("Step " + std::to_string(at.number) + " of " + std::to_string(at.count) + ", " + text_cut(at.text, kMostSaid) + ": " + what, {}, [this, at, kind, path = full_path(d->ed.path)](const std::string& said) {
        with_who(path, [this, at, kind, said](const std::string&) { record(at, kind, said); });
    });
}

// What became of a step, written under it and saved; then the next one shown.
void RunbookFeature::record(const At& at, RunbookRecord::Kind kind, const std::string& said, const std::string& took) {
    Doc* const d = docs_.find_doc(at.doc);
    if (!d) return;
    const std::string text = text_of(*d);
    const Runbook book = runbook_read(text);
    // (The run may have been edited since: the step with that text, the one begun, else that number.)
    size_t k = Runbook::kNone;
    for (size_t i = 0; i < book.steps.size(); ++i)
        if (const RunbookStep& s = book.steps[i]; !s.group && !s.ticked && s.text == at.text && (k == Runbook::kNone || (s.begun() && !book.steps[k].begun()) || s.number == at.number)) k = i;
    if (k == Runbook::kNone) return status_.notify("Nothing written: \"" + text_cut(at.text, kMostSaid) + "\" is not among the steps still to be done any more", 1);
    std::string host, there;
    split_remote(full_path(d->ed.path), &host, &there);
    d->ed.become(runbook_put(text, k, {kind, now_text(), took, who_[host], said, 0}));
    status_.redraw();
    session_.save_docs({at.doc});
    if (kind == RunbookRecord::kBegun) return;
    const Runbook now = runbook_read(text_of(*d));
    const RunbookStep* const after = now.step(now.next());
    const std::string step = "Step " + std::to_string(at.number);
    if (after && docs_.front_doc() == d) show(*d, after->line);
    if (kind == RunbookRecord::kFailed) return status_.notify(step + " failed" + (said.empty() ? "" : ": " + said) + ". It stays the next one: do it again, or skip it", 2);
    if (!after) return status_.notify("The run is finished: " + std::to_string(now.done - now.skipped) + " done" + (now.skipped ? ", " + std::to_string(now.skipped) + " skipped" : ""));
    status_.notify(step + (kind == RunbookRecord::kDone ? " done" : " skipped") + ". Next: " + text_cut(after->text, kMostSaid));
}

void RunbookFeature::show(Doc& d, u32 line) {
    if (docs_.front_doc() != &d) docs_.show_doc(d.id);
    if (workspace_.config().modal) docs_.vim_attach();
    d.ed.move_to(d.ed.buf.line_start(std::min<u64>(line, d.ed.buf.line_count() - 1)), false);
    docs_.cursor_shown();
    status_.redraw();
}

// ---------------------------------------------------------------- what is on show

void RunbookFeature::marks(FrameDesc& fd, Font& font) {
    std::erase_if(marks_, [&](const auto& m) { return !docs_.find_doc(m.first); });
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        const Doc* const d = docs_.find_doc(g.doc);
        if (!d || d->nb || !d->has_own_text() || d->loading || d->ed.buf.size() > kMostText || !note_file(d->ed.path)) continue;
        Mark& m = marks_[d->id];
        const bool running = running_.contains(d->id);
        if (m.rev != d->ed.revision() || m.font != font.generation() || m.running != running) {
            m = {};
            m.rev = d->ed.revision(), m.font = font.generation(), m.running = running;
            // (Only a file that starts as a run does is read as one.)
            if (d->ed.buf.size() > 4 && d->ed.buf.text(0, 3) == "---") {
                const Runbook book = runbook_read(text_of(*d));
                if (const RunbookStep* const s = book.run() ? book.step(book.next()) : nullptr) {
                    const bool failed = !s->records.empty() && s->records.back().kind == RunbookRecord::kFailed;
                    const std::string said = "\xE2\x86\x90 " + step_said(s->number, book.count) + (running ? ", running" : s->begun() ? ", begun: how it ended is not known" : failed ? ", failed" : "");
                    const Ink ink = running ? ink::kAccent : s->begun() ? ink::kWarning : failed ? ink::kError : ink::kAccent;
                    TextBox box;
                    box.resize(width_of(said), 1);
                    box.put(font, 0, 0, said, ink.ink, ink.style);
                    m.cells = std::move(box.cells);
                    m.on = true, m.line = s->line;
                    m.col = d->ed.col_between(d->ed.buf.line_start(s->line), d->ed.line_end(s->line)) + 3;
                }
            }
        }
        if (!m.on) continue;
        GridNote note{m.line, m.col, m.cells.data(), static_cast<u32>(m.cells.size())};
        if (g.wrap_cols) note.count = std::min(note.count, g.wrap_cols - std::min(g.wrap_cols, note.col));
        if (!note.count || std::ranges::any_of(g.notes, [&](const GridNote& o) { return o.line == note.line; })) continue;
        std::vector<GridNote>& all = notes_on_[vi];
        all.assign(g.notes.begin(), g.notes.end());
        all.push_back(note);
        g.notes = all;
    }
}

}  // namespace blit
