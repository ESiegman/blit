// "Build a pipeline step by step": the shell pipeline at the cursor, of a
// script, a shell cell of a note or a new tab, with each of its steps and
// what it gave beside it. As the line is edited, the steps from the first
// that changed on are run again, each on the kept output of the one before
// (pipepage.hpp), where the project is, this machine or another. A step that
// may write (pipechain.hpp) waits until it is told to run, each time.
#include "apppipeline.hpp"

#include <unistd.h>

#include <algorithm>

#include "config.hpp"
#include "doc.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "look.hpp"
#include "mainqueue.hpp"
#include "process.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "trust.hpp"

namespace blit {

namespace {

constexpr u64 kTypedNs = 250'000'000;  // a pause in the typing
constexpr u64 kMovedNs = 80'000'000;   // the cursor moved
constexpr u64 kShownNs = 150'000'000;  // a run longer than this is shown running
constexpr u32 kLimitMs = 10'000;       // the most a step run by itself may take
constexpr u32 kLookMs = 15'000;
constexpr u64 kTextMost = 1u << 20;    // a larger text is not read for pipelines
constexpr const char* kShellLanguage = "bash";

std::string parent(const std::string& path) { return std::string(path_dir(path)); }

}  // namespace

struct PipelineFeature::Run {
    std::shared_ptr<Engine> engine;
    size_t step = 0;
    std::string file, out, err;
    u64 began_ns = 0;
    bool off = false;      // called off: what it gives is not wanted
    bool looking = false;  // it was stopped: what it had given is being read
};

PipelineFeature::PipelineFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, LayoutAccess& layout, LspAccess& lsp)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), layout_(layout), lsp_(lsp) {}

PipelineFeature::~PipelineFeature() {
    // (Letting go of an engine ends its run. Another machine's files are removed by the next pipeline there.)
    if (running_) running_->engine.reset();
    for (const std::shared_ptr<Run>& r : ending_) r->engine.reset();
    if (!files_ || !host_.empty()) return;
    ProcessSpec spec;
    spec.argv = pipe_clear_argv(place_);
    std::string out;
    process_run(std::move(spec), &out, 2000);
}

void PipelineFeature::open() {
    Doc* d = docs_.front_doc();
    if (view_ && panels_.tab_in_front(view_)) return;
    if (!d || !d->has_own_text() || d->hex || docs_.code_language() != kShellLanguage) {
        const bool blank = d && d->has_own_text() && !d->read_only && d->ed.path.empty() && d->title.empty() && d->ed.buf.size() == 0;
        if (!blank) d = docs_.new_tab();
        if (!d) return;
        lsp_.set_language(*d, kShellLanguage);
    }
    doc_ = d->id;
    revision_ = ~0ull;
    layout_.in_other_split([this] {
        if (Doc* page = panels_.view_open(&view_, "Pipeline")) page->no_numbers = true, page->style_bits[5] = kInkDiagnostic << kCellInkShift;
    });
    look(true);
    fill();
}

// The folder a step runs in, and the machine: the project's for a file in it
// or a text of no file, else the file's.
void PipelineFeature::place(const Doc& d) {
    std::string dir = workspace_.work_root();
    const std::string& path = d.ed.path;
    if (!path.empty() && (dir.empty() || !path.starts_with(dir.ends_with('/') ? dir : dir + "/"))) dir = parent(path);
    if (dir.empty()) dir = workspace_.default_workdir();
    std::string host, there;
    if (!split_remote(dir, &host, &there)) host.clear(), there = dir;
    if (host != host_ && files_) clear();
    host_ = host, cwd_ = there;
    if (!place_.id.empty()) return;
    place_.base = host_.empty() ? cache_dir() + "/pipelines" : std::string();
    place_.id = std::to_string(::getpid()) + "-" + std::to_string(now_ns());
}

void PipelineFeature::look(bool now) {
    Doc* const d = docs_.front_doc();
    if (!d || d->id != doc_) return void(due_ns_ = 0);
    const u64 at = d->ed.cursor();
    if (!now) {
        const bool typed = d->ed.revision() != revision_;
        if (typed || at != at_) due_ns_ = typed ? now_ns() + kTypedNs : due_ns_ ? due_ns_ : now_ns() + kMovedNs;
        revision_ = d->ed.revision(), at_ = at;
        if (!due_ns_ || now_ns() < due_ns_) return;
    }
    due_ns_ = 0;
    revision_ = d->ed.revision(), at_ = at;
    u64 lo = 0, hi = d->ed.buf.size();
    if (docs_.code_language() != kShellLanguage) return;
    docs_.code_around(at, &lo, &hi);
    if (hi - lo > kTextMost) return status_.notify("This file is too large to follow its pipelines", 1);
    const std::string text = d->ed.buf.text(lo, hi - lo);
    place(*d);
    const std::string dir = host_.empty() ? cwd_ : remote_path(host_, cwd_);
    PipeChain c = pipe_chain_at(text, at - lo, {workspace_.config().pipeline_reads, !folder_held_back(dir)});
    if (c.steps.empty() && !chain_.steps.empty()) return;  // (between two pipelines: the last stays)
    const size_t step = c.step_at(at - lo);
    chain_ = std::move(c), step_ = step;
    place_.shell = pipe_shell(text);
    if (place_.shell.empty() && d->ed.path.ends_with(".zsh")) place_.shell = "zsh";
    // (As it stands it is not a pipeline: the last one's results stay until it is.)
    if (chain_.wrong.empty()) {
        std::vector<std::string> gone;
        pipe_keep(chain_, place_.shell, host_ + "\n" + cwd_, &results_, &gone);
        for (std::string& f : gone)
            if (!running_ || running_->file != f) gone_.push_back(std::move(f));
        if (running_ && (running_->step >= results_.size() || results_[running_->step].file != running_->file)) call_off();
        next();
    }
    fill_soon();
}

void PipelineFeature::drop(size_t from) {
    for (size_t i = from; i < results_.size(); ++i) {
        PipeResult fresh;
        fresh.step = results_[i].step;
        fresh.state = i < chain_.steps.size() && chain_.steps[i].writes.empty() ? PipeResult::kDue : PipeResult::kWaits;
        if (!results_[i].file.empty()) gone_.push_back(results_[i].file);
        results_[i] = std::move(fresh);
    }
}

void PipelineFeature::next() {
    if (running_ || !chain_.wrong.empty()) return;
    for (size_t i = 0; i < results_.size(); ++i) {
        const PipeResult& r = results_[i];
        if (r.state == PipeResult::kDone && r.failed.empty()) continue;
        if (r.state == PipeResult::kDue) start(i, false);
        return;
    }
}

void PipelineFeature::start(size_t step, bool told) {
    drop(step);
    auto r = std::make_shared<Run>();
    r->step = step;
    r->file = std::to_string(++files_);
    PipeResult& to = results_[step];
    to.state = PipeResult::kRuns;
    to.file = r->file;
    to.told = told;
    std::vector<std::string> gone;
    for (std::string& f : gone_)
        if (std::ranges::find(opened_, f) == opened_.end()) gone.push_back(std::move(f));
    gone_.clear();
    running_ = r;
    r->began_ns = now_ns();
    running_jobs().begin({.name = "Pipeline step " + std::to_string(step + 1), .kind = "run", .machine = host_, .key = "pipeline", .live = [w = std::weak_ptr<Run>(r), this] {
        const std::shared_ptr<Run> now = w.lock();
        return now && now == running_;
    }, .stop = [this] { stop(); }, .waits = {"a pipeline"}, .quiet = !told});
    launch(r, pipe_run_argv(place_, chain_, step, step ? results_[step - 1].file : std::string(), r->file, gone), told ? 0 : kLimitMs);
}

void PipelineFeature::launch(const std::shared_ptr<Run>& r, std::vector<std::string> argv, u32 limit_ms) {
    EngineSpec spec;
    spec.host = host_;
    spec.argv = std::move(argv);
    spec.cwd = cwd_;
    spec.timeout_ms = limit_ms;
    r->out.clear(), r->err.clear();
    MainQueue& main = tasks_.main_queue();
    r->engine = Engine::run(
        std::move(spec), [r](std::string_view line, Engine::Stream from) { (from == Engine::kErr ? r->err : r->out).append(line).push_back('\n'); },
        [this, r, &main](const EngineExit& x) { main.post([this, r, x] { ended(r, x); }); });
}

void PipelineFeature::ended(const std::shared_ptr<Run>& r, const EngineExit& x) {
    r->engine.reset();  // (it held itself, through the run)
    if (r->off) {
        std::erase(ending_, r);
        if (!r->file.empty()) gone_.push_back(r->file);
        return;
    }
    if (r != running_ || r->step >= results_.size()) return;
    PipeResult& to = results_[r->step];
    if (!r->looking) to.took_ns = now_ns() - r->began_ns;
    if (!r->looking && (x.timed_out || x.cancelled)) {
        to.late = x.timed_out, to.stopped = !x.timed_out;
        r->looking = true;
        return launch(r, pipe_look_argv(place_, r->file), kLookMs);
    }
    running_.reset();
    to.state = PipeResult::kDone;
    if (!x.started) to.failed = x.error.empty() ? "it could not be run" : x.error;
    else pipe_read_run(r->out, r->err, &to);
    next();
    fill_soon();
}

void PipelineFeature::call_off() {
    if (!running_) return;
    running_->off = true;
    if (running_->engine) running_->engine->cancel();
    ending_.push_back(std::move(running_));
    running_.reset();
}

size_t PipelineFeature::chosen() const {
    if (view_ && panels_.tab_in_front(view_)) {
        const i64 line = panels_.tab_cursor_line(view_);
        if (line >= 0 && static_cast<size_t>(line) < page_.step_of.size() && page_.step_of[static_cast<size_t>(line)] >= 0) return static_cast<size_t>(page_.step_of[static_cast<size_t>(line)]);
    }
    return step_;
}

void PipelineFeature::run_step() {
    if (!view_) return open();
    look(true);
    if (results_.empty()) return status_.notify("There is no pipeline at the cursor", 1);
    if (!chain_.wrong.empty()) return status_.notify(chain_.wrong, 1);
    if (running_) return status_.notify("Step " + std::to_string(running_->step + 1) + " is still running (s in its page stops it)");
    size_t step = 0;
    while (step < results_.size() && results_[step].state == PipeResult::kDone && results_[step].failed.empty()) ++step;
    // (On the page, a step that has run is run again; and so is the cursor's once all have.)
    const i64 line = panels_.tab_in_front(view_) ? panels_.tab_cursor_line(view_) : -1;
    const bool on_step = line >= 0 && static_cast<size_t>(line) < page_.step_of.size() && page_.step_of[static_cast<size_t>(line)] >= 0;
    if (on_step || step == results_.size()) step = std::min({step, chosen(), results_.size() - 1});
    start(step, true);
    fill();
}

void PipelineFeature::run_all() {
    if (!view_) return open();
    look(true);
    call_off();
    drop(0);
    next();
    fill();
}

void PipelineFeature::stop() {
    if (!running_ || !running_->engine) return status_.notify("No step of a pipeline is running");
    running_->engine->cancel();
}

void PipelineFeature::show_output() {
    const size_t at = chosen();
    if (!view_ || at >= results_.size() || results_[at].path.empty()) return status_.notify("This step has no output yet", 1);
    const PipeResult& r = results_[at];
    if (std::ranges::find(opened_, r.file) == opened_.end()) opened_.push_back(r.file);
    if (docs_.open_file(host_.empty() ? r.path : remote_path(host_, r.path), true)) panels_.retitle_front("Output of step " + std::to_string(at + 1));
}

bool PipelineFeature::key(const SDL_KeyboardEvent& k) {
    if (!view_ || !panels_.tab_in_front(view_)) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT) || !panels_.view_keys()) return false;
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER: run_step(); break;
        case SDLK_R: run_all(); break;
        case SDLK_S: stop(); break;
        case SDLK_O: show_output(); break;
        default: return false;
    }
    panels_.key_taken();
    return true;
}

void PipelineFeature::clear() {
    call_off();
    if (files_) {
        auto r = std::make_shared<Run>();
        r->off = true;
        ending_.push_back(r);
        launch(r, pipe_clear_argv(place_), kLookMs);
    }
    files_ = 0;
    place_ = {};
    results_.clear(), gone_.clear(), opened_.clear();
}

void PipelineFeature::tick() {
    if (!view_) return;
    if (!panels_.tab_open(view_)) {
        clear();
        chain_ = {};
        view_ = doc_ = due_ns_ = fill_ns_ = 0;
        return;
    }
    if (doc_) look(false);
    if (fill_ns_ && now_ns() >= fill_ns_) fill();
}

int PipelineFeature::wait_ms() const {
    if (!view_ || (!due_ns_ && !fill_ns_)) return -1;
    const u64 now = now_ns(), due = due_ns_ && fill_ns_ ? std::min(due_ns_, fill_ns_) : due_ns_ + fill_ns_;
    return now >= due ? 0 : static_cast<int>((due - now) / 1'000'000) + 1;
}

// The page made again: at once when nothing runs, else a little later, so
// that steps that are quick do not make it flicker as the line is typed.
void PipelineFeature::fill_soon() {
    if (!running_) return fill();
    if (!fill_ns_) fill_ns_ = now_ns() + kShownNs;
}

void PipelineFeature::fill() {
    fill_ns_ = 0;
    if (!view_ || !panels_.tab_open(view_)) return;
    // (It shows the step the text's cursor is in; with the keyboard, its own cursor stays in its step.)
    size_t step = step_, below = 0;
    if (panels_.tab_in_front(view_)) {
        const i64 line = std::max<i64>(0, panels_.tab_cursor_line(view_));
        const auto at = static_cast<size_t>(line);
        step = at < page_.step_of.size() && page_.step_of[at] >= 0 ? static_cast<size_t>(page_.step_of[at]) : page_.heads.size();
        below = step < page_.heads.size() ? at - page_.heads[step] : at;
    }
    page_ = pipe_page(chain_, results_, step_, host_.empty() ? cwd_ : host_ + ":" + cwd_);
    size_t line = step < page_.heads.size() ? page_.heads[step] : 0;
    while (below && line + 1 < page_.step_of.size() && (step >= page_.heads.size() || page_.step_of[line + 1] == static_cast<int>(step))) ++line, --below;
    panels_.view_fill(view_, page_.text, page_.off, page_.style, static_cast<i64>(line), 0);
    status_.redraw();
}

std::string PipelineFeature::dump() { return view_ && panels_.tab_open(view_) ? panels_.tab_text(view_) : std::string("no pipeline shown"); }

}  // namespace blit
