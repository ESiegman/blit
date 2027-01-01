// MPI programs run by rank (appmpi.hpp). The command is any that names a
// launcher (mpirun -np 8 ./solver); what it is started with is asked first,
// on the machine it runs on, then told to label each line. Recording builds
// blit's recorder there with the MPI's own mpicc, has it put into every
// rank, and reads what each wrote once the run ends, or was stopped.
#include "appmpi.hpp"

#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <cstdio>
#include <map>
#include <mutex>
#include <optional>
#include <stop_token>
#include <utility>
#include <vector>

#include "amount.hpp"
#include "appmpimap.hpp"
#include "build.hpp"
#include "doc.hpp"
#include "engine.hpp"
#include "finishedruns.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "mpilaunch.hpp"
#include "mpioutput.hpp"
#include "mpiwait.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "termtabs.hpp"
#include "viewtext.hpp"

namespace blit {

namespace {

constexpr size_t kMostRecords = size_t{256} << 20;
constexpr u64 kFillMs = 150;
constexpr const char* kRunning = "running";

// Where the ranks waited, read from the records in a folder ("": it was; else why it could not be).
std::string read_waits(const std::string& host, const std::string& dir, const std::stop_token& stop, MpiWaits* w, std::string* note) {
    const auto sh = [&](const std::string& script) {
        EngineSpec spec;
        spec.host = host, spec.argv = {"/bin/sh", "-c", script};
        return engine_say(std::move(spec), stop, {.most = kMostRecords});
    };
    const EngineSaid said = sh("cd " + sh_word(mpi_records_dir(dir)) + " && cat rank-*");
    std::string why;
    constexpr std::string_view kHead = "blit-mpi ";
    for (size_t at = said.out.starts_with(kHead) ? 0 : std::string::npos; at != std::string::npos;) {
        const size_t next = said.out.find("\nblit-mpi ", at);
        mpi_waits_add(w, std::string_view(said.out).substr(at, next == std::string::npos ? next : next + 1 - at), &why);
        at = next == std::string::npos ? next : next + 1;
    }
    if (w->ranks.empty()) return why.empty() ? "no rank wrote a record. The program has to call MPI_Init, and to use the MPI library as a shared one (not -static)" : "the ranks' records could not be read: " + why;
    mpi_waits_done(w);
    if (w->ranks.size() < static_cast<size_t>(w->size)) *note = "only " + std::to_string(w->ranks.size()) + " of " + std::to_string(w->size) + " ranks wrote a record";
    const std::vector<MpiAsk> ask = mpi_sites_ask(*w);
    if (!ask.empty()) mpi_sites_place(w, ask, sh(mpi_sites_script(ask, *w)).out);
    if (!host.empty())
        for (MpiSite& s : w->sites)
            if (s.file.starts_with('/')) s.file = remote_path(host, s.file);
    if (!w->sites.empty() && std::ranges::none_of(w->sites, [](const MpiSite& s) { return s.line > 0; }))
        *note += std::string(note->empty() ? "" : "; ") + "its calls' lines are not known (built without -g, or addr2line is not installed)";
    return {};
}

// The lines as a launcher labels them, so that what is kept can be told
// apart again (split_front's words for it: mpi_labelled).
std::string labelled(const MpiOutput& out) {
    std::string s;
    if (out.dropped()) s += "(the first " + std::to_string(out.dropped()) + " lines are not here: there were too many)\n";
    for (const MpiLine& l : out.lines()) {
        if (l.rank >= 0) s += "[1," + std::to_string(l.rank) + "]<" + (l.error ? "stderr" : "stdout") + ">:";
        s += l.text + "\n";
    }
    return s;
}

}  // namespace

// What is to be run, and where.
struct MpiFeature::Asked {
    std::string command, host, dir, state;  // (folders as that machine has them)
    bool record = false;
    std::string root;  // the project's folder, as blit names it
};

struct MpiFeature::Data {
    bool busy = false, split = false;  // (split: the output is another tab's, taken apart)
    std::optional<Asked> last;
    std::string said;  // (its message in the status bar, gone at its end)

    MpiOutput out;
    std::string title, state;
    MpiOutputShown shown;
    u64 tab = 0;
    std::vector<int> line_rank;
    std::map<int, u64> own;  // (a rank's own tab)
    std::map<int, size_t> own_lines;
    u64 filled = ~u64{0}, filled_at = 0;

    // Lines from the run's thread, not taken yet.
    struct Inbox {
        std::mutex mu;
        std::vector<std::pair<std::string, bool>> lines;
    };
    std::shared_ptr<Inbox> inbox = std::make_shared<Inbox>();
    std::stop_source job;
    RunHandle kept;  // (the run under way, for Recent runs)
};

MpiFeature::MpiFeature(MpiMapFeature& map, BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DebugAccess& debug)
    : map_(map), docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), debug_(debug), d_(std::make_unique<Data>()) {
    finished_runs().maker("mpi", {.again = [this](const FeedRun& r) { rerun(r); }, .open = [this](const FeedRun& r, const RunFile& f) { reopen(r, f.path); }});
}
MpiFeature::~MpiFeature() = default;

bool MpiFeature::busy() const { return d_->busy; }

// ---- a run

void MpiFeature::run(bool record) {
    if (d_->busy) return status_.notify_act("An MPI program is still running", 0, "Stop it", [this] { stop(); });
    std::string root = workspace_.build_root();
    if (root.empty()) root = workspace_.default_workdir();
    std::string program, args, cwd, command;
    build_.debug_target(&program, &args, &cwd);
    if (cwd.empty()) cwd = root;
    if (const BuildTask* t = build_.run_config(); t && mpi_command(t->cmd).found()) {
        command = t->cmd;
        if (!t->cwd.empty()) cwd = t->cwd.starts_with('/') || is_remote(t->cwd) ? t->cwd : root + "/" + t->cwd;
    } else if (d_->last && !d_->split) {
        command = d_->last->command;
    } else {
        if (program.empty()) program = build_.build_program();
        std::string host, there;
        if (split_remote(program, &host, &there)) program = there;
        command = "mpirun -np 4 " + (program.empty() || program.ends_with(".py") || program.starts_with("-m ") ? std::string("./program") : sh_word(program)) + (args.empty() ? "" : " " + args);
    }
    status_.ask(record ? "Record where the ranks wait, of" : "MPI command to run, its output by rank", command, [this, record, cwd, root](const std::string& typed) {
        const std::string_view text = str_trim(typed);
        if (text.empty() || !build_.run_config_trusted()) return;
        if (!mpi_command(text).found()) return status_.notify("The command starts no MPI launcher (mpirun, mpiexec or srun): " + std::string(text), 1);
        Asked a;
        a.command = text, a.record = record, a.dir = cwd, a.root = root, a.state = project_state(root, "mpi");
        std::string there;
        if (split_remote(cwd, &a.host, &there)) a.dir = there;
        if (std::string h; split_remote(a.state, &h, &there)) a.state = there;
        build_.build_first("the MPI program", [this, a] { begin(a); });
    });
}

void MpiFeature::again(bool record) {
    if (!d_->last) return run(record);
    if (d_->busy) return run(record);  // (which says so)
    Asked a = *d_->last;
    a.record = record;
    build_.build_first("the MPI program", [this, a] { begin(a); });
}

void MpiFeature::rerun(const FeedRun& r) {
    if (d_->busy) return run(false);  // (which says so)
    json::Doc ask;
    Asked a;
    if (!ask.parse(r.ask) || ask.root()["v"].integer() != 1) return status_.notify("How " + r.name + " was run was kept by another blit: start it with \"Run an MPI program\"", 1);
    a.command = r.cmd, a.dir = r.dir, a.record = ask.root()["record"].boolean(), a.root = ask.root()["root"].str(), a.state = project_state(a.root, "mpi");
    std::string there;
    if (split_remote(r.dir, &a.host, &there)) a.dir = there;
    if (std::string h; split_remote(a.state, &h, &there)) a.state = there;
    build_.build_first("the MPI program", [this, a] { begin(a); });
}

void MpiFeature::begin(const Asked& a) {
    Data& d = *d_;
    if (d.busy) return;
    d.busy = true, d.split = false, d.last = a, d.out.clear(), d.title = a.command, d.state = "starting";
    d.own_lines.clear();
    d.shown.filter = {};
    d.inbox = std::make_shared<Data::Inbox>();
    d.said = a.record ? "Recording where the MPI ranks wait\xE2\x80\xA6" : std::string();
    if (a.record) status_.notify(d.said);
    FeedRun run;
    run.kind = run.maker = "mpi", run.name = run.cmd = a.command, run.dir = a.host.empty() ? a.dir : remote_path(a.host, a.dir);
    run.ask = std::string("{\"v\":1,\"record\":") + (a.record ? "true" : "false") + ",\"root\":" + json::quoted(a.root) + "}";
    d.kept = finished_runs().begin(a.root, std::move(run));
    show();
    d.job = tasks_.telling_job([this, a](std::stop_token stop, const TaskRunner::Tell& tell) -> std::function<void()> {
        work(a, tell, stop);
        return {};
    });
}

// (On a worker.)
void MpiFeature::work(const Asked& a, const TaskRunner::Tell& tell, const std::stop_token& stop) {
    const auto end = [&](const std::string& how, int status, bool stopped = false) { tell([this, how, status, stopped] { ended(how, status, stopped); }); };
    const auto state = [&](const std::string& s) {
        tell([this, s] {
            d_->state = s, d_->filled = ~u64{0};
            status_.redraw();
        });
    };
    const auto spec_of = [&](const std::string& script) {
        EngineSpec spec;
        spec.host = a.host, spec.cwd = a.dir, spec.argv = {"/bin/sh", "-c", script};
        return spec;
    };
    const MpiCommand at = mpi_command(a.command);
    const std::string where = a.host.empty() ? std::string() : " on " + a.host;
    const EngineSaid asked = engine_say(spec_of(mpi_probe(at.launcher)), stop);
    if (stop.stop_requested()) return end("stopped", -1, true);
    if (!asked.ran()) return end("not run: " + asked.why(), -1);
    const MpiFound found = mpi_found(asked.out);
    if (found.version.empty() && !found.launcher) return end("not run: " + at.launcher + " is not installed" + where, -1);

    std::string recorder;
    if (a.record) {
        if (!found.launcher) return end("not run: blit cannot record under this " + at.launcher + " (" + found.version + ")", -1);
        if (found.cc.empty()) return end("not run: mpicc is not installed" + where + ", and " + found.launcher->name + "'s builds blit's recorder", -1);
        state("building the recorder");
        EngineSpec spec = spec_of(mpi_recorder_script(a.state, found));
        spec.input = mpi_recorder_source();
        const EngineSaid made = engine_say(std::move(spec), stop);
        if (stop.stop_requested()) return end("stopped", -1, true);
        if (!made.ran() || made.exit.code != 0) return end("not run: blit's recorder could not be built with " + found.cc + ": " + made.why(), -1);
        recorder = str_trim(made.out);
        if (const size_t nl = recorder.rfind('\n'); nl != std::string::npos) recorder.erase(0, nl + 1);
    }

    state(found.launcher ? kRunning : std::string(kRunning) + " (its output cannot be told apart: blit does not know this " + at.launcher + ", " + found.version + ")");
    const u64 from = now_ns();
    const std::shared_ptr<Data::Inbox> inbox = d_->inbox;  // (another run's is made only once this one has ended)
    std::mutex mu;
    EngineExit exit;
    const auto take = [this, inbox] {
        std::vector<std::pair<std::string, bool>> lines;
        {
            const std::lock_guard lock(inbox->mu);
            lines.swap(inbox->lines);
        }
        for (const auto& [line, error] : lines) d_->out.add(line, error);
        status_.redraw();
    };
    const std::shared_ptr<Engine> e = Engine::run(
        spec_of(mpi_run_script(mpi_command_for(a.command, at, found, recorder, a.state), a.state)),
        [&, inbox](std::string_view line, Engine::Stream s) {
            bool first = false;
            {
                const std::lock_guard lock(inbox->mu);
                first = inbox->lines.empty();
                inbox->lines.emplace_back(line, s == Engine::kErr);
            }
            if (first) tell(take);
        },
        [&](const EngineExit& x) {
            const std::lock_guard lock(mu);
            exit = x;
        });
    bool stopped = false;
    while (!e->wait(50)) {
        if (!stop.stop_requested() || stopped) continue;
        stopped = true;
        // (Asked to end as it lets its ranks: what they recorded is written then.)
        if (found.launcher && engine_say(spec_of(mpi_stop_script(a.state, *found.launcher)), {}).exit.code == 0) e->wait(3000);
        e->cancel();
    }
    std::string how;
    int status = 0;
    {
        const std::lock_guard lock(mu);
        const std::string took = " after " + time_text(static_cast<double>(now_ns() - from));
        status = !exit.started || stopped ? -1 : exit.code;
        how = !exit.started ? "not run: " + exit.error : stopped ? "stopped" + took : exit.code == 0 ? "ended well" + took : "ended with status " + std::to_string(exit.code) + took;
    }
    if (a.record) {
        state("reading the records");
        auto w = std::make_shared<MpiWaits>();
        std::string note;
        const std::string why = read_waits(a.host, a.state, {}, w.get(), &note);
        tell([this, w, why, note, command = a.command] {
            if (!why.empty()) return status_.notify("Nothing to show of the ranks' waiting: " + why, 1);
            // (In front where the run was being looked at; else its message leads to it.)
            const bool front = panels_.tab_in_front(d_->tab);
            const std::string said = map_.take(w, command, note, front);
            if (front) return status_.notify(said);
            status_.notify_act(said, 0, "Show where the ranks wait", [this] { map_.show(); });
        });
    }
    end(how, status, stopped);
}

void MpiFeature::ended(const std::string& how, int status, bool stopped) {
    Data& d = *d_;
    const bool failed = status != 0 && !stopped;
    if (const RunHandle kept = std::exchange(d.kept, nullptr)) {
        kept->run.status = status, kept->run.stopped = stopped;
        if (how.starts_with("not run")) kept->run.summary = how;
        if (std::string text = labelled(d.out); !text.empty()) {
            kept->run.log = text.size() > kFeedLogBytes * 2 ? text.substr(text.size() - kFeedLogBytes * 2) : text;
            kept->results.push_back({"output.txt", {}, std::move(text)});
        } else {
            kept->run.log = how + "\n";
        }
        finished_runs().end(kept);
    }
    d.busy = false, d.state = how, d.filled = ~u64{0};
    if (!d.said.empty()) status_.unnotify(d.said);
    if (failed) status_.notify_act("The MPI program " + (how.starts_with("not run") ? "was " + how : how), 1, "Show its output", [this] { show(); });
    status_.redraw();
}

void MpiFeature::stop() {
    if (!d_->busy) return status_.notify("No MPI program of blit's is running");
    d_->job.request_stop();
    d_->state = "stopping", d_->filled = ~u64{0};
    status_.redraw();
}

// ---- another tab's output

void MpiFeature::split_front() {
    Data& d = *d_;
    if (d.busy) return status_.notify_act("An MPI program is still running", 0, "Stop it", [this] { stop(); });
    Doc* const front = docs_.front_doc();
    if (!front) return;
    std::string text;
    if (TermLines lines; panels_.term_lines(*front, &lines)) text = std::move(lines.text);
    else text = docs_.front_text();
    if (!mpi_labelled(text)) return status_.notify("No line of this tab says which rank printed it: run the program with mpirun --tag-output (Open MPI), -prepend-rank (MPICH) or srun --label", 1);
    split(text, front->title.empty() ? std::string(path_base(front->ed.path)) : front->title, "split by rank");
}

void MpiFeature::split(const std::string& given, const std::string& title, const std::string& state) {
    Data& d = *d_;
    std::string text = given;
    d.out.clear(), d.own_lines.clear();
    while (text.ends_with('\n') || text.ends_with('\r')) text.pop_back();  // (no empty line of the launcher's at the end)
    for (const std::string_view line : str_split(text, '\n')) d.out.add(line.ends_with('\r') ? line.substr(0, line.size() - 1) : line, false);
    d.split = true, d.title = title, d.state = state, d.shown = {};
    show();
}

void MpiFeature::reopen(const FeedRun& r, const std::string& path) {
    tasks_.job([this, r, path](std::stop_token) -> std::function<void()> {
        std::string text;
        const bool ok = fs_read(path, &text, kMostRecords);
        return [this, r, path, ok, text = std::move(text)] {
            if (!ok) return status_.notify("The output kept with " + r.name + " could not be read: " + path, 1);
            if (d_->busy) return (void)docs_.open_file(path);  // (the tab is the run's under way)
            split(text, r.cmd, r.summary + ", as it was kept");
        };
    });
}

// ---- the output's tab

void MpiFeature::show() {
    Data& d = *d_;
    if (d.title.empty()) return status_.notify("No MPI program has been run yet: \"Run an MPI program, its output by rank\xE2\x80\xA6\" does");
    panels_.view_open(&d.tab, "MPI ranks");
    fill();
}

void MpiFeature::fill() {
    Data& d = *d_;
    // (Kept at its end while the cursor is there, as a log is followed.)
    const auto put = [&](u64 tab, size_t had, const MpiOutputShown& shown, std::vector<int>* line_rank) {
        const bool end = had && panels_.tab_cursor_line(tab) + 1 >= static_cast<i64>(had);
        ViewText t;
        mpi_output_text(&t, line_rank, d.out, shown);
        debug_.view_faults(tab);  // (what went to standard error, in red)
        panels_.view_fill(tab, std::move(t.text), std::move(t.off), std::move(t.style), end || (!had && d.busy) ? static_cast<i64>(line_rank->size()) - 1 : -1, 0);
    };
    d.shown.heading = d.title + " \xC2\xB7 " + d.state;
    d.shown.hints = std::string("f filter \xC2\xB7 Enter only this rank \xC2\xB7 a all \xC2\xB7 s ") + (d.shown.by_rank ? "in the order they came" : "a part for each rank") + " \xC2\xB7 o this rank in a tab of its own" +
                    (d.split ? "" : " \xC2\xB7 r run again \xC2\xB7 w record where they wait") + (map_.any() ? " \xC2\xB7 m show where they waited" : "");
    if (d.tab && panels_.tab_open(d.tab)) put(d.tab, d.line_rank.size(), d.shown, &d.line_rank);
    for (const auto& [rank, tab] : d.own) {
        if (!panels_.tab_open(tab)) continue;
        MpiOutputShown one;
        one.heading = "Rank " + std::to_string(rank) + " of " + d.shown.heading;
        one.filter.ranks = {{rank, rank}};
        std::vector<int> lines;
        put(tab, std::exchange(d.own_lines[rank], 0), one, &lines);
        d.own_lines[rank] = lines.size();
    }
    d.filled = d.out.count(), d.filled_at = SDL_GetTicks();
}

int MpiFeature::wait_ms() const {
    const Data& d = *d_;
    if (d.filled == d.out.count() || !d.tab) return -1;
    // (Much output is put into its tab less often.)
    const u64 now = SDL_GetTicks(), at = d.filled_at + (d.busy ? kFillMs + d.out.lines().size() / 50 : 0);
    return at > now ? static_cast<int>(at - now) : 0;
}

void MpiFeature::tick() {
    if (wait_ms() != 0) return;
    fill();
    status_.redraw();
}

void MpiFeature::filter_ask(const std::string& typed, const std::string& wrong) {
    status_.ask("Only these ranks (0,3-5), lines with (a text, or loss>0.5 or nan), or both", typed, [this](const std::string& s) {
        if (std::string why; !mpi_filter(s, &d_->shown.filter, &why)) return filter_ask(s, why);
        fill();
        status_.redraw();
    });
    if (!wrong.empty()) status_.find_ask_footer(wrong, true);
}

void MpiFeature::rank_tab(int rank) {
    u64& tab = d_->own[rank];
    panels_.view_open(&tab, ("Rank " + std::to_string(rank)).c_str());
    d_->own_lines[rank] = 0;
    fill();
}

bool MpiFeature::key(const SDL_KeyboardEvent& k) {
    Data& d = *d_;
    if (!d.tab || !panels_.tab_in_front(d.tab) || k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT) || !panels_.view_keys()) return false;
    const i64 line = panels_.tab_cursor_line(d.tab);
    const int rank = line >= 0 && static_cast<size_t>(line) < d.line_rank.size() ? d.line_rank[static_cast<size_t>(line)] : -1;
    std::function<void()> go;
    const auto refill = [&] { return [this] { fill(); }; };
    switch (k.key) {
        case SDLK_F: go = [this] { filter_ask(mpi_filter_typed(d_->shown.filter), {}); }; break;
        case SDLK_A: go = refill(), d.shown.filter = {}; break;
        case SDLK_S: go = refill(), d.shown.by_rank = !d.shown.by_rank; break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            if (rank < 0) return false;
            // (Again: all of them.)
            if (d.shown.filter.ranks == std::vector{std::pair{rank, rank}}) d.shown.filter.ranks.clear();
            else d.shown.filter.ranks = {{rank, rank}};
            go = refill();
            break;
        case SDLK_O:
            if (rank < 0) return false;
            go = [this, rank] { rank_tab(rank); };
            break;
        case SDLK_R:
        case SDLK_W:
            if (d.split) return false;
            go = [this, record = k.key == SDLK_W] { again(record); };
            break;
        case SDLK_M:
            if (!map_.any()) return false;
            go = [this] { map_.show(); };
            break;
        default: return false;
    }
    panels_.key_taken();
    go();
    status_.redraw();
    return true;
}

std::string MpiFeature::dump() const {
    const Data& d = *d_;
    std::string s = d.tab && panels_.tab_open(d.tab) ? panels_.tab_text(d.tab) : "no such tab";
    std::ranges::replace(s, '\n', '|');
    return s;
}

}  // namespace blit
