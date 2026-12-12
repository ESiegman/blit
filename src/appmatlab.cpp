// MATLAB's files in the editor (milestone 25): a live script (.mlx) shown
// read-only as the script it holds (mlx.hpp). And a MATLAB kept running in
// the background, at its prompt, while a MATLAB file or project is open:
// MATLAB takes ten seconds and more to start, so a run of `matlab -batch`
// that finds it ready is run in it, and starts at once; and once blit's
// own MATLAB features are used (the command window, a %% section run, the
// workspace: appmatlabui.cpp, appnotebook.cpp), they are answered by it,
// its workspace kept between them.
//
// Its input is a FIFO in its folder, which blit holds open (so that MATLAB
// never reads its end while blit lives, and does when blit has gone), and
// which a run's script writes its line to as well. Each line is run at
// MATLAB's prompt; blit_session (matlabsession.cpp) frames what blit asked
// for with marks, and MATLAB's prompt (">> ", "K>> " in its debugger) says
// where it is. Ctrl+C is SIGINT to MATLAB: what runs stops, MATLAB stays.
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <mutex>

#include "app.hpp"
#include "build.hpp"
#include "fsio.hpp"
#include "job.hpp"
#include "matlab.hpp"
#include "matlabsession.hpp"
#include "matlabui.hpp"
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

// What a run is given in place of `matlab` (written by blit): its
// `matlab -batch STATEMENT` run in the MATLAB kept running, when that one is
// ready, not running another and not blit's own (its workspace is the
// command window's): what it prints shown as it comes; else the MATLAB
// given, as it would have been. One that is starting is waited for (a
// minute at most): it is ready sooner than another would be. Ctrl+C (Stop)
// interrupts the statement, as Ctrl+C in MATLAB does: MATLAB stays.
//   blit_matlab_run.sh SESSION_FOLDER MATLAB ARG...
constexpr const char* kRunScript = R"SH(#!/bin/sh
# A run of `MATLAB -batch STATEMENT` in the MATLAB blit keeps running (written by blit).
d=$1
m=$2
shift 2
if [ $# -eq 2 ] && [ "$1" = -batch ] && [ ! -f "$d/interactive" ]; then
    i=0
    while [ ! -f "$d/ready" ] && [ -f "$d/starting" ] && [ $i -lt 1200 ]; do
        sleep 0.05
        i=$((i + 1))
    done
fi
if [ $# -eq 2 ] && [ "$1" = -batch ] && [ ! -f "$d/interactive" ] && [ -f "$d/ready" ] && [ -p "$d/in" ] && mkdir "$d/busy" 2>/dev/null; then
    pid=$(cat "$d/ready" 2>/dev/null)
    if [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null; then
        j="$d/run-$$"
        : >"$j.out"
        stop() {
            kill -INT "$pid" 2>/dev/null
            echo "blit_session('interrupted');" >"$d/in"
            k=0
            while [ ! -f "$j.done" ] && [ $k -lt 100 ]; do
                sleep 0.05
                k=$((k + 1))
            done
            [ -f "$j.done" ] || { kill -9 "$pid" 2>/dev/null; rm -f "$d/ready"; }
            rm -f "$j.out" "$j.job" "$j.done"
            rmdir "$d/busy" 2>/dev/null
            echo "Interrupted" >&2
            exit 130
        }
        trap stop INT TERM HUP
        { pwd; printf '%s\n' "$BLIT_PLOTS"; printf '%s\n' "$2"; } >"$j.job"
        q=$(printf '%s' "$j.job" | sed "s/'/''/g")
        echo "blit_run_ = blit_session('run', '$q'); try, eval(blit_run_); blit_session('ran', 0); catch blit_err_, blit_session('ran', blit_err_); end" >"$d/in"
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

// (No MATLAB file or project open for a minute: it goes, unless blit's own
// features have used it. BLIT_MATLAB_IDLE_MS for the tests.)
u64 stop_after_ns() {
    static const u64 ns = [] {
        const char* ms = std::getenv("BLIT_MATLAB_IDLE_MS");
        return (ms && *ms ? static_cast<u64>(std::strtoull(ms, nullptr, 10)) : 60'000ull) * 1'000'000ull;
    }();
    return ns;
}

// (MATLAB not back at its prompt this long after a Ctrl+C: it is ended.)
constexpr u64 kInterruptNs = 6'000'000'000ull;

}  // namespace

App::MatlabUi& App::matlab_ui() {
    if (!matlabui_) matlabui_ = std::make_shared<MatlabUi>();
    return *matlabui_;
}

// What is asked of it, failed (it has ended, or never started): each told it ended with an error.
void App::matlab_fail(const std::string& why) {
    MatlabUi& m = matlab_ui();
    std::vector<MatlabUi::Ask> all = std::move(m.running);
    m.running.clear();
    for (MatlabUi::Ask& a : m.waiting) all.push_back(std::move(a));
    m.waiting.clear();
    for (MatlabUi::Ask& a : all) {
        if (!a.each) continue;
        if (!why.empty()) a.each({MatlabSaid::kError, a.id, why, 0, false});
        a.each({MatlabSaid::kEnd, a.id, {}, 1, false});
    }
}

void App::matlab_stop() {
    MatlabUi& m = matlab_ui();
    if (!m.job) return;
    std::remove((m.dir + "/starting").c_str());
    std::remove((m.dir + "/ready").c_str());
    std::remove((m.dir + "/interactive").c_str());
    ::rmdir((m.dir + "/busy").c_str());
    m.jobs.stop(m.job);
    m.job = 0;
    m.ready = false;
    if (m.in >= 0) ::close(m.in);
    m.in = -1;
    m.pid = 0;
    m.at = MatlabUi::kStarting;
    m.holding = m.interactive = false;
    m.interrupted_ns = 0;
    m.stream = MatlabStream();
    m.where.clear();
    m.debugging = false;
    matlab_fail("MATLAB has stopped");
    matlab_console_state();
}

// What it said since, taken: what blit asked for to whoever asked, the rest
// (MATLAB's own: its banner, the debugger's lines) to the command window.
void App::matlab_take() {
    MatlabUi& m = matlab_ui();
    std::string out;
    {
        std::lock_guard lock(m.shared->mu);
        out = std::move(m.shared->out);
        m.shared->out.clear();
    }
    if (out.empty()) return;
    if (!m.ready) m.looked_ns = 0;  // (it said something while starting: its ready looked for now, not at the next look)
    std::vector<MatlabSaid> said;
    m.stream.feed(out, &said);
    for (MatlabSaid& e : said) {
        auto find = [&](const std::string& id) -> MatlabUi::Ask* {
            for (MatlabUi::Ask& a : m.running)
                if (a.id == id) return &a;
            return nullptr;
        };
        switch (e.kind) {
            case MatlabSaid::kPrompt: {
                if (m.at == MatlabUi::kStarting) {  // (its first: at its prompt once blit_session has started it)
                    m.at = MatlabUi::kIdle;
                    matlab_console_state();
                    break;
                }
                const bool was = m.debugging;
                m.debugging = e.stopped;
                m.at = e.stopped ? MatlabUi::kStopped : MatlabUi::kIdle;
                m.interrupted_ns = 0;
                // (A debugger's command is done when MATLAB asks again.)
                while (!m.running.empty() && m.running.back().raw) {
                    MatlabUi::Ask a = std::move(m.running.back());
                    m.running.pop_back();
                    if (a.each) a.each({MatlabSaid::kEnd, a.id, {}, 0, false});
                }
                // (Back at >> with what was asked not ended: ended by an
                // error the debugger stopped at and was quit, or by Ctrl+C.)
                if (!e.stopped && !m.running.empty()) {
                    std::vector<MatlabUi::Ask> gone = std::move(m.running);
                    m.running.clear();
                    for (MatlabUi::Ask& a : gone)
                        if (a.each) a.each({MatlabSaid::kEnd, a.id, {}, m.interrupting ? 130 : 1, false});
                }
                m.interrupting = false;
                // (Where it stopped asked again after a debugger's command, not after what runs where it is.)
                if (e.stopped && (!was || m.last_sent == 'r')) matlab_stopped();
                if (!e.stopped && was) m.where.clear();
                if (m.at == MatlabUi::kIdle && m.running.empty() && m.waiting.empty() && m.holding) {
                    ::rmdir((m.dir + "/busy").c_str());
                    m.holding = false;
                }
                matlab_console_state();
                break;
            }
            case MatlabSaid::kText:
                if (MatlabUi::Ask* a = e.id.empty() ? nullptr : find(e.id); a && a->each) a->each(e);
                else if (!m.running.empty() && m.running.back().raw && m.running.back().each) m.running.back().each(e);
                else if (m.interactive) matlab_console_said(e.text, 4);
                break;
            case MatlabSaid::kBegin:
            case MatlabSaid::kError:
            case MatlabSaid::kFigure:
                if (MatlabUi::Ask* a = find(e.id); a && a->each) a->each(e);
                break;
            case MatlabSaid::kEnd: {
                const auto it = std::ranges::find_if(m.running, [&](const MatlabUi::Ask& a) { return a.id == e.id; });
                if (it == m.running.end()) break;
                MatlabUi::Ask a = std::move(*it);
                m.running.erase(it);
                if (a.each) a.each(e);
                break;
            }
        }
    }
    dirty_ = true;
}

// The next thing asked, written to its input: when it is ready and at its
// prompt (or stopped in its debugger), and no run is in it (FOLDER/busy:
// held by blit from then on, until it is idle again).
void App::matlab_pump() {
    MatlabUi& m = matlab_ui();
    while (!m.waiting.empty() && m.ready && m.in >= 0 && (m.at == MatlabUi::kIdle || m.at == MatlabUi::kStopped)) {
        if (!m.holding) {
            if (::mkdir((m.dir + "/busy").c_str(), 0700) != 0) return;  // (a run is in it: once it has ended)
            m.holding = true;
        }
        std::string err;
        if (!m.interactive) {  // (blit's own from now on: runs have MATLABs of their own, and it starts in the project's folder)
            m.interactive = true;
            fs_write(m.dir + "/interactive", "", &err);
            const std::string root = build_root();
            if (!root.empty() && !is_remote(root)) {
                const std::string id = "p" + std::to_string(++m.next);
                MatlabUi::Ask prelude{id, matlab_eval_line(id, false),
                                      "cd(" + matlab_quote(root) + "); if isfile('startup.m'), run('startup.m'), end", {}, false};
                m.waiting.push_front(std::move(prelude));
            }
        }
        MatlabUi::Ask a = std::move(m.waiting.front());
        m.waiting.pop_front();
        const bool evals = a.id.starts_with('q') || a.id.starts_with('p');  // (code run where the prompt is: its file read by blit_session, even empty)
        if (evals && !fs_write(m.dir + "/" + a.id + ".m", a.code, &err)) {
            if (a.each) {
                a.each({MatlabSaid::kError, a.id, "cannot write " + a.id + ".m: " + err, 0, false});
                a.each({MatlabSaid::kEnd, a.id, {}, 1, false});
            }
            continue;
        }
        const char* p = a.line.data();
        size_t n = a.line.size();
        while (n > 0) {
            const ssize_t k = ::write(m.in, p, n);
            if (k > 0) p += k, n -= static_cast<size_t>(k);
            else if (k < 0 && errno == EINTR) continue;
            else break;
        }
        m.at = MatlabUi::kRunning;
        m.last_sent = a.id.empty() ? ' ' : a.id[0];
        m.running.push_back(std::move(a));
    }
}

// Each frame and turn of the loop: whether a MATLAB is wanted (a MATLAB
// file in a tab, the folder's tasks MATLAB's, or blit's own features in
// use), started or stopped; what it said taken.
void App::matlab_tick() {
    MatlabUi& m = matlab_ui();
    const u64 now = now_ns();
    // (The project's MATLAB, as its settings pin it: another, MATLAB started again with it.)
    if (cfg_.matlab_release != m.pinned) {
        m.pinned = cfg_.matlab_release;
        if (!matlab_pin(m.pinned)) notify("MATLAB " + m.pinned + " is not installed here: blit.opt.matlab.release names none of those found (\\ m r lists them)", 1);
        m.failed = 0;
        if (m.job) matlab_stop();
    }
    if (m.job) {
        matlab_take();
        std::lock_guard lock(m.shared->mu);
        if (m.shared->ended) {  // (it ended: started again below, if it is still wanted)
            if (!m.ready) {
                ++m.failed;
                std::string said = m.shared->said;
                while (!said.empty() && (said.back() == '\n' || said.back() == ' ')) said.pop_back();
                if (const size_t nl = said.find_last_of('\n'); nl != std::string::npos) said.erase(0, nl + 1);
                std::fprintf(stderr, "blit: MATLAB, kept running for runs, ended as it started (%d)%s\n", m.shared->code, said.empty() ? "" : (": " + said).c_str());
            }
            m.shared->ended = false;
            m.shared->out.clear();
            const bool was_ours = m.interactive;
            m.job = 0;
            m.ready = false;
            if (m.in >= 0) ::close(m.in);
            m.in = -1;
            m.pid = 0;
            m.at = MatlabUi::kStarting;
            m.holding = m.interactive = false;
            m.stream = MatlabStream();
            m.where.clear();
            m.debugging = false;
            std::remove((m.dir + "/starting").c_str());
            std::remove((m.dir + "/ready").c_str());
            std::remove((m.dir + "/interactive").c_str());
            ::rmdir((m.dir + "/busy").c_str());
            matlab_fail("MATLAB has ended");
            if (was_ours) matlab_console_said("MATLAB has ended: its workspace is gone (the next command starts it again)", 2);
            matlab_console_state();
        }
    }
    // (Ctrl+C not heeded: MATLAB ended, and another started.)
    if (m.job && m.interrupted_ns && now - m.interrupted_ns >= kInterruptNs) {
        m.interrupted_ns = 0;
        notify("MATLAB did not stop at Ctrl+C: it was ended (another is starting)", 1);
        matlab_stop();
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
    // (blit's own features keep it, whatever is open: their workspace is in it.)
    const bool need = m.interactive || !m.waiting.empty() || !m.running.empty();
    const bool want = need || (m.want && cfg_.matlab_session && !off);
    if (!want) {
        if (m.job && !m.unwanted_ns) m.unwanted_ns = now;
        // (Not in the middle of a run: once it has ended.)
        if (m.job && (!cfg_.matlab_session || off || now - m.unwanted_ns >= stop_after_ns()) && fs_kind(m.dir + "/busy") != 2) matlab_stop();
        return;
    }
    m.unwanted_ns = 0;
    if (m.job) {
        if (!m.ready && now - m.looked_ns >= 1'000'000'000) {  // (written once it is ready; looked at at once when it says something)
            m.looked_ns = now;
            std::string pid;
            m.ready = fs_read(m.dir + "/ready", &pid) && !pid.empty();
            if (m.ready) {
                m.pid = std::atol(pid.c_str());
                m.ready_ns = now;
                dirty_ = true;
                // (The command window's first line no longer says it is starting.)
                for (MatlabUi::Said& l : m.lines)
                    if (l.style == 4 && l.text.ends_with(MatlabUi::kStartingNote)) {
                        l.text.resize(l.text.size() - MatlabUi::kStartingNote.size());
                        break;
                    }
                matlab_console_state();
            }
        }
        // (Its first prompt not seen a while after it is ready: at it all the same.)
        if (m.ready && m.at == MatlabUi::kStarting && now - m.ready_ns >= 3'000'000'000ull) m.at = MatlabUi::kIdle;
        matlab_pump();
        // (The workspace's tab, open: listed again once what ran has ended.)
        if (m.vars_due && m.ready && m.waiting.empty() && m.running.empty() && !m.vars_asked) {
            m.vars_due = false;
            if (m.vars_doc && find_doc(m.vars_doc)) matlab_workspace();
            else m.vars_doc = 0;
        }
        return;
    }
    if (m.failed >= 2) {
        if (!m.waiting.empty()) matlab_fail("MATLAB could not start (twice): see blit's messages");
        return;
    }
    const std::string program = matlab_program();
    if (program.empty()) {
        if (!m.waiting.empty()) matlab_fail("No MATLAB on this machine (blit looks on the PATH, in /Applications, /usr/local/MATLAB, /opt/MATLAB and ~/MATLAB)");
        return;
    }
    const std::string helpers = cache_dir() + "/matlab";
    m.dir = helpers + "/session-" + std::to_string(::getpid());
    std::string err, had;
    if (!fs_mkdirs(m.dir, &err)) return;
    for (const FsEntry& e : fs_list(m.dir)) std::remove((m.dir + "/" + e.name).c_str());  // (what one before left)
    if (!fs_read(helpers + "/blit_session.m", &had) || had != matlab_session_helper()) fs_write(helpers + "/blit_session.m", matlab_session_helper(), &err);
    if (!fs_read(helpers + "/blit_matlab_run.sh", &had) || had != kRunScript) fs_write(helpers + "/blit_matlab_run.sh", kRunScript, &err);
    const std::string fifo = m.dir + "/in";
    if (::mkfifo(fifo.c_str(), 0600) != 0 && errno != EEXIST) return;
    m.in = ::open(fifo.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (m.in < 0) return;
    m.program = program;
    m.shared = std::make_shared<MatlabUi::Shared>();  // (each MATLAB's own: one stopped before says its end there, not here)
    JobSpec spec;
    // (At its prompt, its input the FIFO; what it writes as errors among what it prints, in order.)
    spec.argv = {"/bin/sh", "-c", "exec \"$0\" -nodesktop -nosplash -r \"$1\" <\"$2\" 2>&1", program,
                 "blit_session('start', " + matlab_quote(m.dir) + ", " + std::to_string(::getpid()) + ")", fifo};
    spec.cwd = m.dir;
    spec.stream_out = spec.stream_err = true;
    spec.sink = [shared = m.shared](JobEvent&& e) {
        std::lock_guard lock(shared->mu);
        if (e.kind == JobEvent::kExit) {
            shared->ended = true;
            shared->code = e.code;
        } else {
            shared->said += e.out;
            shared->out += e.out;
            if (shared->said.size() > 4096) shared->said.erase(0, shared->said.size() - 4096);
        }
        post_wake(Wake::kBuild);
    };
    {
        std::lock_guard lock(m.shared->mu);
        m.shared->ended = false;
        m.shared->said.clear();
        m.shared->out.clear();
    }
    fs_write(m.dir + "/starting", "", &err);  // (a run waits for it: blit_matlab_run.sh)
    m.job = m.jobs.start(std::move(spec));
    m.ready = false;
    m.at = MatlabUi::kStarting;
    m.started_ns = m.looked_ns = now;
}

int App::matlab_wait_ms() const {
    if (!matlabui_ || !matlabui_->job) return -1;
    const MatlabUi& m = *matlabui_;
    // (Its ready is looked for as soon as it says anything, which wakes blit,
    // and a run that holds it, blit's own, wakes blit as it ends: these are
    // only in case, not a poll that keeps an idle blit awake.)
    if (!m.ready) return 1000;  // (looking for its ready)
    if (!m.waiting.empty() && !m.holding) return 1000;  // (a run in it: looked at again for when it has ended)
    if (m.interrupted_ns) return 500;
    if (m.unwanted_ns) {
        const u64 at = m.unwanted_ns + stop_after_ns(), now = now_ns();
        return at <= now ? 1000 : static_cast<int>((at - now) / 1'000'000 + 1);  // (overdue: in a run, looked at again each second)
    }
    return -1;
}

// ---------------------------------------------------------------- asking it

std::string App::matlab_eval(const std::string& code, std::function<void(const MatlabSaid&)> each) {
    MatlabUi& m = matlab_ui();
    const std::string id = "q" + std::to_string(++m.next);
    m.waiting.push_back({id, matlab_eval_line(id, m.stop_error), code, std::move(each), false});
    matlab_tick();
    return id;
}

void App::matlab_question(const std::string& what, const std::vector<std::string>& args, std::function<void(const std::string& json, const std::string& why)> done) {
    MatlabUi& m = matlab_ui();
    const std::string id = "a" + std::to_string(++m.next);
    auto why = std::make_shared<std::string>();
    auto each = [this, id, why, done = std::move(done)](const MatlabSaid& e) {
        if (e.kind == MatlabSaid::kError) *why += e.text;
        if (e.kind != MatlabSaid::kEnd) return;
        const std::string file = matlab_ui().dir + "/" + id + ".json";
        std::string json;
        if (e.status == 0 && fs_read(file, &json, 64u << 20)) {
            std::remove(file.c_str());
            done(json, {});
        } else {
            std::remove(file.c_str());
            done({}, why->empty() ? std::string(e.status == 130 ? "interrupted" : "MATLAB did not answer") : *why);
        }
    };
    m.waiting.push_back({id, matlab_ask_line(id, what, args), {}, std::move(each), false});
    matlab_tick();
}

void App::matlab_raw(const std::string& line, std::function<void(const MatlabSaid&)> each) {
    MatlabUi& m = matlab_ui();
    const std::string id = "r" + std::to_string(++m.next);
    m.waiting.push_back({id, line + "\n", {}, std::move(each), true});
    matlab_tick();
}

// Ctrl+C: what it runs stopped (SIGINT, as Ctrl+C in MATLAB); stopped in its
// debugger, the debugging quit. MATLAB stays, its workspace with it.
void App::matlab_interrupt() {
    MatlabUi& m = matlab_ui();
    if (!m.job || !m.ready) return notify("MATLAB is not running", 1);
    if (m.debugging && m.running.size() <= 1) {
        matlab_raw("dbquit", {});
        return notify("Debugging quit (dbquit)");
    }
    if (m.at != MatlabUi::kRunning && m.waiting.empty()) return notify("MATLAB is not running anything");
    // (What waits its turn goes: it was asked before the interrupt.)
    std::deque<MatlabUi::Ask> gone = std::move(m.waiting);
    m.waiting.clear();
    for (MatlabUi::Ask& a : gone)
        if (a.each) a.each({MatlabSaid::kEnd, a.id, {}, 130, false});
    if (m.at != MatlabUi::kRunning) return;
    if (m.pid > 0) ::kill(static_cast<pid_t>(m.pid), SIGINT);
    m.interrupting = true;
    m.interrupted_ns = now_ns();
}

long App::matlab_pid() const { return matlabui_ && matlabui_->job ? matlabui_->pid : 0; }

bool App::matlab_busy() const {
    return matlabui_ && matlabui_->job && (!matlabui_->running.empty() || !matlabui_->waiting.empty()) && matlabui_->at != MatlabUi::kStopped;
}

// A command, a section's run or a question's that has not answered yet: the
// tests' settle waits for them (and for MATLAB at its prompt).
void App::matlab_answered(u64 limit_ms) {
    settle_until([this] { return !matlabui_ || (matlabui_->waiting.empty() && (matlabui_->running.empty() || matlabui_->at == MatlabUi::kStopped)); }, limit_ms);
}

// A run's command, `matlab -batch STATEMENT` (the PATH's MATLAB, or the one
// found here, alone or after a cd), with the MATLAB kept running in place
// of a MATLAB of its own, where that one is ready or starting: the script
// given that MATLAB too (the pinned one, where a project pins one), which
// it runs if the other is busy or gone by then. As it is, where there are
// variables for it (they would not reach the MATLAB kept running), or it
// is not a run of MATLAB's.
std::string App::matlab_warm(const std::string& cmd, const std::string& dir) const {
    if (!matlabui_ || !matlabui_->job || is_remote(dir) || !cfg_.matlab_session) return cmd;
    const std::string program = matlab_program();
    std::vector<std::string> words{"matlab"};
    if (!program.empty()) words.push_back(sh_word(program));
    for (const std::string& w : words)
        for (size_t at = cmd.find(w + " -batch "); at != std::string::npos; at = cmd.find(w + " -batch ", at + 1))
            if (at == 0 || (at >= 3 && cmd.compare(at - 3, 3, "&& ") == 0)) {
                const std::string given = w == "matlab" && !matlab_pinned().empty() && !program.empty() ? sh_word(program) : w;
                return cmd.substr(0, at) + "sh " + sh_word(cache_dir() + "/matlab/blit_matlab_run.sh") + " " + sh_word(matlabui_->dir) + " " + given + cmd.substr(at + w.size());
            }
    return cmd;
}

// (The tests: the MATLAB kept running, and waiting for it to be ready.)
std::string App::matlab_dump() const {
    if (!matlabui_ || !matlabui_->job) return std::string("matlab: none") + (matlabui_ && matlabui_->want ? " (wanted)" : "");
    const MatlabUi& m = *matlabui_;
    if (!m.ready) return "matlab: starting";
    return std::string("matlab: ready") + (m.interactive ? " (blit's)" : "") + (m.debugging ? " K>>" + (m.where.empty() ? std::string() : " " + m.where) : "") +
           (m.at == MatlabUi::kRunning ? " running" : "");
}

void App::matlab_settle(u64 limit_ms) {
    settle_until([this] { return !matlabui_ || !matlabui_->job || matlabui_->ready; }, limit_ms);
}

}  // namespace blit
