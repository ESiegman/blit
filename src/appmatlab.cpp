// MATLAB's files in the editor (milestone 25): a live script (.mlx) shown
// read-only as the script it holds (mlx.hpp). And a MATLAB kept running in
// the background while a MATLAB file or project is open, for the runs:
// MATLAB takes ten seconds and more to start, so a run of `matlab -batch`
// that finds it ready is run in it, and starts at once.
#include <signal.h>
#include <unistd.h>

#include <atomic>
#include <cstdlib>
#include <mutex>

#include "app.hpp"
#include "build.hpp"
#include "fsio.hpp"
#include "job.hpp"
#include "matlab.hpp"
#include "mlx.hpp"
#include "wake.hpp"

namespace blit {

// (Any thread: the file read at launch is read on a loader thread.) The
// live script's bytes, just read into the tab, made its script, read-only;
// what is wrong with one that cannot be read, said in its place.
void App::mlx_load(Doc& d) {
    std::string script, why;
    if (!mlx_script(d.ed.buf.text(0, d.ed.buf.size()), &script, &why)) script = "% This live script could not be read: " + why + "\n";
    d.ed.open_bytes(d.ed.path, script);
    d.ed.mark_saved();
    d.mlx = d.read_only = true;
}


namespace {

// What MATLAB runs, kept running (written by blit beside blit_figures): at
// its top level, in a loop, so that a run's errors and warnings name no
// frame of blit's, as `matlab -batch STATEMENT` would print them:
//   blit_session('FOLDER', OWNER); while true, blit_run_ = blit_session();
//   if isnumeric(blit_run_), break, end, try, eval(blit_run_); blit_session(0);
//   catch blit_err_, blit_session(blit_err_); end, end
// A run is a file FOLDER/NAME.job (its folder, BLIT_PLOTS, then the
// statement); what it prints goes to NAME.out (the diary) and how it
// ended, 0 or 1, to NAME.done. Each run starts as a new MATLAB would: the
// workspace, globals, functions and figures cleared, the path, warnings'
// states and the folder as they were, the random numbers from the start.
// It goes when FOLDER/ready is taken away (blit is done with it) or blit,
// OWNER, has gone.
constexpr const char* kBlitSession = R"M(function out = blit_session(varargin)
%BLIT_SESSION blit's MATLAB, kept running for its runs (written by blit).
s = getappdata(groot, 'blit_session');  % (where clear all does not reach)
out = 0;
if nargin == 2
    s = struct('folder', varargin{1}, 'owner', varargin{2}, 'home', pwd, 'path', path, 'warnings', warning, 'run', '');
    setappdata(groot, 'blit_session', s);
    part = fullfile(s.folder, 'ready.part');
    fid = fopen(part, 'w');
    fprintf(fid, '%d\n', feature('getpid'));
    fclose(fid);
    movefile(part, fullfile(s.folder, 'ready'));
    return
end
if nargin == 0
    looked = tic;
    owner = tic;
    while true
        jobs = dir(fullfile(s.folder, '*.job'));
        if ~isempty(jobs)
            break
        end
        if toc(looked) > 1
            looked = tic;
            if ~isfile(fullfile(s.folder, 'ready'))
                return
            end
        end
        if toc(owner) > 5
            owner = tic;
            [gone, ~] = system(sprintf('kill -0 %d', s.owner));
            if gone ~= 0
                return
            end
        end
        pause(0.05);
    end
    job = fullfile(s.folder, jobs(1).name);
    lines = splitlines(fileread(job));
    delete(job);
    s.run = job(1:end - 4);
    setappdata(groot, 'blit_session', s);
    if numel(lines) < 3
        lines{3} = '';
    end
    setenv('BLIT_PLOTS', lines{2});
    cd(lines{1});
    rehash;
    rng('default');
    diary([s.run '.out']);
    out = strjoin(lines(3:end), newline);
    return
end
failed = isa(varargin{1}, 'MException');
if failed
    fprintf(2, '%s\n', getReport(varargin{1}, 'extended', 'hyperlinks', 'off'));
end
diary off
evalin('base', 'clear');
clear global
clear functions
close all force
path(s.path);
warning(s.warnings);
cd(s.home);
fid = fopen([s.run '.part'], 'w');
fprintf(fid, '%d\n', failed);
fclose(fid);
movefile([s.run '.part'], [s.run '.done']);
end
)M";

// What a run is given in place of `matlab` (written by blit): its
// `matlab -batch STATEMENT` run in the MATLAB kept running, when that one is
// ready and not running another, what it prints shown as it comes; else the
// MATLAB given, as it would have been. One that is starting is waited for
// (a minute at most): it is ready sooner than another would be. Ctrl+C
// ends the MATLAB kept running (blit starts another).
//   blit_matlab_run.sh SESSION_FOLDER MATLAB ARG...
constexpr const char* kRunScript = R"SH(#!/bin/sh
# A run of `MATLAB -batch STATEMENT` in the MATLAB blit keeps running (written by blit).
d=$1
m=$2
shift 2
if [ $# -eq 2 ] && [ "$1" = -batch ]; then
    i=0
    while [ ! -f "$d/ready" ] && [ -f "$d/starting" ] && [ $i -lt 1200 ]; do
        sleep 0.05
        i=$((i + 1))
    done
fi
if [ $# -eq 2 ] && [ "$1" = -batch ] && [ -f "$d/ready" ] && mkdir "$d/busy" 2>/dev/null; then
    pid=$(cat "$d/ready" 2>/dev/null)
    if [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null; then
        j="$d/run-$$"
        : >"$j.out"
        trap 'kill -9 "$pid" 2>/dev/null; rm -f "$d/ready" "$j.out" "$j.job" "$j.done"; rmdir "$d/busy" 2>/dev/null; exit 130' INT TERM HUP
        { pwd; printf '%s\n' "$BLIT_PLOTS"; printf '%s\n' "$2"; } >"$j.part" && mv "$j.part" "$j.job"
        n=0
        while :; do
            if [ -f "$j.done" ]; then fin=1; else fin=; fi
            size=$(wc -c <"$j.out" | tr -d ' ')
            if [ "${size:-0}" -gt "$n" ]; then
                tail -c +"$((n + 1))" "$j.out" | head -c "$((size - n))"
                n=$size
            fi
            [ -n "$fin" ] && break
            if ! kill -0 "$pid" 2>/dev/null; then
                rm -f "$d/ready" "$j.out" "$j.job"
                rmdir "$d/busy" 2>/dev/null
                echo "MATLAB ended during the run" >&2
                exit 1
            fi
            sleep 0.05
        done
        s=$(cat "$j.done")
        rm -f "$j.out" "$j.done"
        rmdir "$d/busy" 2>/dev/null
        exit "${s:-1}"
    fi
    rmdir "$d/busy" 2>/dev/null
fi
exec "$m" "$@"
)SH";

// (No MATLAB file or project open for a minute: it goes. BLIT_MATLAB_IDLE_MS
// for the tests.)
u64 stop_after_ns() {
    static const u64 ns = [] {
        const char* ms = std::getenv("BLIT_MATLAB_IDLE_MS");
        return (ms && *ms ? static_cast<u64>(std::strtoull(ms, nullptr, 10)) : 60'000ull) * 1'000'000ull;
    }();
    return ns;
}

}  // namespace

// The MATLAB kept running: started (on its own thread, Jobs') when a
// MATLAB file is open in a tab or the folder worked in is a MATLAB
// project, and nothing here ever waits for it; ready once it has written
// FOLDER/ready; asked to go a minute after the last is closed, or when
// blit quits.
struct App::MatlabUi {
    struct Shared {  // (the job's thread writes it)
        std::mutex mu;
        bool ended = false;
        int code = 0;
        std::string said;  // its last words, for why it ended before it was ready
    };
    Jobs jobs;
    u64 job = 0;
    std::shared_ptr<Shared> shared = std::make_shared<Shared>();
    std::string dir;  // its folder (cache/matlab/session-PID)
    bool ready = false;
    u64 started_ns = 0, unwanted_ns = 0, looked_ns = 0;
    u32 failed = 0;  // starts in a row that ended before it was ready (two: no more until what is open changes)
    u64 key = 0;     // what is open, as last looked at
    bool want = false;

    ~MatlabUi() {
        if (!dir.empty()) std::remove((dir + "/ready").c_str());  // (it goes on its own: Jobs ends it too)
    }
};

void App::matlab_stop() {
    MatlabUi& m = *matlabui_;
    if (!m.job) return;
    std::remove((m.dir + "/starting").c_str());
    std::remove((m.dir + "/ready").c_str());
    m.jobs.stop(m.job);
    m.job = 0;
    m.ready = false;
}

// Each frame and turn of the loop: whether a MATLAB is wanted (a MATLAB
// file in a tab, or the folder's tasks MATLAB's), started or stopped.
void App::matlab_tick() {
    if (!matlabui_) matlabui_ = std::make_shared<MatlabUi>();
    MatlabUi& m = *matlabui_;
    const u64 now = now_ns();
    if (m.job) {
        std::lock_guard lock(m.shared->mu);
        if (m.shared->ended) {  // (it ended: started again below, if it is still wanted)
            if (!m.ready) {
                ++m.failed;
                std::string said = m.shared->said;
                while (!said.empty() && (said.back() == '\n' || said.back() == ' ')) said.pop_back();
                if (const size_t nl = said.find_last_of('\n'); nl != std::string::npos) said.erase(0, nl + 1);
                std::fprintf(stderr, "blit: MATLAB, kept running for runs, ended as it started (%d)%s\n", m.shared->code, said.empty() ? "" : (": " + said).c_str());
            }
            m.job = 0;
            m.ready = false;
            m.shared->ended = false;
            std::remove((m.dir + "/starting").c_str());
            std::remove((m.dir + "/ready").c_str());
        }
    }
    // What is open: the tabs' files and the folder's tasks, looked at again when that changes.
    u64 key = 1469598103934665603ull;
    auto mix = [&](u64 v) { key = (key ^ v) * 1099511628211ull; };
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs) {
            mix(d->id);
            mix(std::hash<std::string>{}(d->ed.path));
            mix(std::hash<std::string>{}(d->lang));
        }
    const bool project = buildui_ && build_has_matlab();
    mix(project);
    if (key != m.key) {
        m.key = key;
        m.failed = 0;
        bool file = false;
        for (const std::unique_ptr<Pane>& p : panes_)
            for (const std::shared_ptr<Doc>& d : p->docs)
                file = file || (!d->ed.path.empty() && !is_remote(d->ed.path) && !d->term && doc_language(*d) == "matlab");
        m.want = file || project;
    }
    static const bool off = [] {  // (the tests: none, but where one asks)
        const char* e = std::getenv("BLIT_MATLAB_SESSION");
        return e && std::string_view(e) == "0";
    }();
    const bool want = m.want && cfg_.matlab_session && !off;
    if (!want) {
        if (m.job && !m.unwanted_ns) m.unwanted_ns = now;
        // (Not in the middle of a run: once it has ended.)
        if (m.job && (!cfg_.matlab_session || now - m.unwanted_ns >= stop_after_ns()) && fs_kind(m.dir + "/busy") != 2) matlab_stop();
        return;
    }
    m.unwanted_ns = 0;
    if (m.job) {
        if (!m.ready && now - m.looked_ns >= 200'000'000) {  // (written once it is ready)
            m.looked_ns = now;
            m.ready = fs_kind(m.dir + "/ready") == 1;
            if (m.ready) dirty_ = true;
        }
        return;
    }
    if (m.failed >= 2) return;
    const std::string program = matlab_program();
    if (program.empty()) return;
    const std::string helpers = cache_dir() + "/matlab";
    m.dir = helpers + "/session-" + std::to_string(::getpid());
    std::string err, had;
    if (!fs_mkdirs(m.dir, &err)) return;
    for (const FsEntry& e : fs_list(m.dir)) std::remove((m.dir + "/" + e.name).c_str());  // (what one before left)
    if (!fs_read(helpers + "/blit_session.m", &had) || had != kBlitSession) fs_write(helpers + "/blit_session.m", kBlitSession, &err);
    if (!fs_read(helpers + "/blit_matlab_run.sh", &had) || had != kRunScript) fs_write(helpers + "/blit_matlab_run.sh", kRunScript, &err);
    auto quoted = [](const std::string& v) {  // (a MATLAB string: '' for ')
        std::string out = "'";
        for (const char c : v) out += c == '\'' ? std::string("''") : std::string(1, c);
        return out + "'";
    };
    JobSpec spec;
    spec.argv = {program, "-batch",
                 "blit_session(" + quoted(m.dir) + ", " + std::to_string(::getpid()) +
                     "); while true, blit_run_ = blit_session(); if isnumeric(blit_run_), break, end, try, eval(blit_run_); blit_session(0); "
                     "catch blit_err_, blit_session(blit_err_); end, end"};
    spec.cwd = m.dir;
    spec.stream_out = spec.stream_err = true;
    spec.sink = [shared = m.shared](JobEvent&& e) {
        std::lock_guard lock(shared->mu);
        if (e.kind == JobEvent::kExit) {
            shared->ended = true;
            shared->code = e.code;
            post_wake(Wake::kBuild);
        } else {
            shared->said += e.out;
            if (shared->said.size() > 4096) shared->said.erase(0, shared->said.size() - 4096);
        }
    };
    {
        std::lock_guard lock(m.shared->mu);
        m.shared->ended = false;
        m.shared->said.clear();
    }
    fs_write(m.dir + "/starting", "", &err);  // (a run waits for it: blit_matlab_run.sh)
    m.job = m.jobs.start(std::move(spec));
    m.ready = false;
    m.started_ns = m.looked_ns = now;
}

int App::matlab_wait_ms() const {
    if (!matlabui_ || !matlabui_->job) return -1;
    const MatlabUi& m = *matlabui_;
    if (!m.ready) return 200;  // (looking for its ready)
    if (m.unwanted_ns) {
        const u64 at = m.unwanted_ns + stop_after_ns(), now = now_ns();
        return at <= now ? 1000 : static_cast<int>((at - now) / 1'000'000 + 1);  // (overdue: in a run, looked at again each second)
    }
    return -1;
}

// A run's command, `matlab -batch STATEMENT` (the PATH's MATLAB, or the one
// found here, alone or after a cd), with the MATLAB kept running in place
// of a MATLAB of its own, where that one is ready or starting: the script
// given that MATLAB too, which it runs if the other is busy or gone by then. As it
// is, where there are variables for it (they would not reach the MATLAB
// kept running), or it is not a run of MATLAB's.
std::string App::matlab_warm(const std::string& cmd, const std::string& dir) const {
    if (!matlabui_ || !matlabui_->job || is_remote(dir) || !cfg_.matlab_session) return cmd;
    const std::string program = matlab_program();
    std::vector<std::string> words{"matlab"};
    if (!program.empty()) words.push_back(sh_word(program));
    for (const std::string& w : words)
        for (size_t at = cmd.find(w + " -batch "); at != std::string::npos; at = cmd.find(w + " -batch ", at + 1))
            if (at == 0 || (at >= 3 && cmd.compare(at - 3, 3, "&& ") == 0))
                return cmd.substr(0, at) + "sh " + sh_word(cache_dir() + "/matlab/blit_matlab_run.sh") + " " + sh_word(matlabui_->dir) + " " + cmd.substr(at);
    return cmd;
}

// (The tests: the MATLAB kept running, and waiting for it to be ready.)
std::string App::matlab_dump() const {
    if (!matlabui_ || !matlabui_->job) return std::string("matlab: none") + (matlabui_ && matlabui_->want ? " (wanted)" : "");
    return matlabui_->ready ? "matlab: ready" : "matlab: starting";
}

void App::matlab_settle(u64 limit_ms) {
    settle_until([this] { return !matlabui_ || !matlabui_->job || matlabui_->ready; }, limit_ms);
}

}  // namespace blit
