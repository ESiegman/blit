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
#include <memory>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <mutex>
#include <stop_token>
#include <thread>

#include "appmatlab.hpp"
#include "build.hpp"
#include "builds.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "job.hpp"
#include "matlab.hpp"
#include "matlabsession.hpp"
#include "matlabui.hpp"
#include "mlx.hpp"
#include "remote.hpp"
#include "wake.hpp"

namespace blit {

// (Any thread: the file read at launch is read on a loader thread.) The
// live script's bytes, just read into the tab, made its script, read-only;
// what is wrong with one that cannot be read, said in its place.
void MatlabFeature::mlx_load(Doc& d) {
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

// (m.job for one on another machine: no job of Jobs', the agent's process.)
constexpr u64 kFarJob = ~0ull;

// Looking for MATLAB on another machine, as matlab_root() does here: its
// PATH's (a login shell's), else the newest in /usr/local/MATLAB, /opt/MATLAB
// and ~/MATLAB; the release pinned (blit.opt.matlab.release), if there is one.
std::string far_find_command(const std::string& pinned) {
    const std::string all = "{ command -v matlab; ls -d /usr/local/MATLAB/*/bin/matlab /opt/MATLAB/*/bin/matlab \"$HOME\"/MATLAB/*/bin/matlab 2>/dev/null | sort -r; }";
    if (pinned.empty()) return all + " | head -n 1";
    return all + " | while read -r m; do r=$(cd \"$(dirname \"$(readlink -f \"$m\")\")/..\" && pwd); case \"$r\" in *" + pinned + "*) echo \"$m\"; break;; esac; done";
}

}  // namespace

// MATLAB on another machine: the agent there connected to (waited for, as a
// worker may), blit_session.m written to blit's cache there and a session
// folder made beside it (the Plots tab's size copied to its figures), MATLAB
// started in it with its input the agent's pipe; then what it says read, and
// its ready file looked for until it is there (MATLAB's process, for Ctrl+C).
// Its thread shares it and is waited for by nobody: a question to a machine
// that no longer answers may keep it a while after end().
struct MatlabFeature::MatlabUi::Far {
    std::string host, program, plots_size;
    std::stop_source stops;
    std::mutex mu;  // (of the two below)
    std::shared_ptr<Remote> conn;
    u32 proc = 0;
    void run(std::shared_ptr<Shared> shared);
    void end() {
        stops.request_stop();
        std::lock_guard lock(mu);
        if (conn && proc) conn->kill(proc, SIGTERM);
    }
};

void MatlabFeature::MatlabUi::Far::run(std::shared_ptr<Shared> box) {
    const std::stop_token stop = stops.get_token();
    auto ended = [&](const std::string& why) {
        {
            std::lock_guard lock(box->mu);
            if (!why.empty()) box->said += why + "\n";
            box->ended = true;
            box->code = why.empty() ? 0 : -1;
        }
        post_wake(Wake::kBuild);
    };
    std::shared_ptr<Remote> c = Remote::get(host);
    bool up = false;
    for (int waited = 0; !up && waited < 60'000 && !stop.stop_requested() && c->state() != Remote::kFailed; waited += 200) up = c->wait_ready(200);
    if (stop.stop_requested()) return;
    if (!up) return ended(remote_error(remote_prefix(host)));
    const std::string helpers = c->cache() + "/matlab", folder = helpers + "/session-" + std::to_string(::getpid());
    std::string why, had;
    if (!c->make_dir(folder + "/figures", true, &why)) return ended("cannot make MATLAB's folder there: " + why);
    {  // (what one before left: its ready file is not this one's)
        std::string ignored;
        fs_run(remote_prefix(host) + folder, "rm -f ready ready.part interactive *.json *.m", &ignored, 10000, stop);
    }
    if (stop.stop_requested()) return;
    if (c->read(helpers + "/blit_session.m", 4u << 20, &had) != 0 || had != matlab_session_helper())
        if (!c->write(helpers + "/blit_session.m", std::string(matlab_session_helper()), &why)) return ended("cannot write blit_session.m there: " + why);
    if (!plots_size.empty()) c->write(folder + "/figures/size", plots_size, &why);
    if (stop.stop_requested()) return;
    RemoteProc p;
    const std::string start = "addpath(" + matlab_quote(helpers) + "); blit_session('start', " + matlab_quote(folder) + ", 0)";
    if (!c->spawn({"/bin/sh", "-c", "exec \"$0\" -nodesktop -nosplash -r \"$1\" 2>&1", program, start}, folder, {}, &p, &why)) return ended("cannot start MATLAB there: " + why);
    {
        std::lock_guard lock(mu);
        conn = c;
        proc = p.id;
    }
    if (stop.stop_requested()) {  // (told to end before it had a number to be ended by)
        c->kill(p.id, SIGTERM);
        for (const int fd : {p.in, p.out, p.err})
            if (fd >= 0) ::close(fd);
        return;
    }
    {
        std::lock_guard lock(box->mu);
        box->far_in = p.in;
        box->far_dir = folder;
    }
    post_wake(Wake::kBuild);
    char buf[65536];
    pollfd fds[2] = {{p.out, POLLIN, 0}, {p.err, POLLIN, 0}};
    nfds_t watched = p.err >= 0 ? 2 : 1;
    u64 looked = 0;
    bool open = true;
    while (open && !stop.stop_requested()) {
        const int r = ::poll(fds, watched, 200);
        if (r < 0 && errno != EINTR) break;
        for (nfds_t i = 0; r > 0 && i < watched; ++i) {
            if (!fds[i].revents) continue;
            const ssize_t k = ::read(fds[i].fd, buf, sizeof buf);
            if (k <= 0) {
                if (i == 0) open = false;
                else watched = 1;
                continue;
            }
            std::lock_guard lock(box->mu);
            box->said.append(buf, static_cast<size_t>(k));
            box->out.append(buf, static_cast<size_t>(k));
            if (box->said.size() > 4096) box->said.erase(0, box->said.size() - 4096);
        }
        if (r > 0) post_wake(Wake::kBuild);
        // (Its ready file, until it is there: MATLAB's process, for Ctrl+C.)
        const u64 now = now_ns();
        bool want_pid;
        {
            std::lock_guard lock(box->mu);
            want_pid = box->far_pid == 0;
        }
        if (want_pid && now - looked >= 500'000'000ull) {
            looked = now;
            std::string pid_text;
            if (c->read(folder + "/ready", 64, &pid_text) == 0 && std::atol(pid_text.c_str()) > 0) {
                std::lock_guard lock(box->mu);
                box->far_pid = std::atol(pid_text.c_str());
                post_wake(Wake::kBuild);
            }
        }
    }
    if (p.out >= 0) ::close(p.out);
    if (p.err >= 0) ::close(p.err);
    if (!stop.stop_requested()) ended({});
}

MatlabFeature::MatlabUi::MatlabUi() = default;

MatlabFeature::MatlabUi::~MatlabUi() {
    if (!dir.empty() && host.empty()) std::remove((dir + "/ready").c_str());  // (it goes on its own: Jobs ends it too, and its input closes)
    far_end();
    if (in >= 0) ::close(in);
}

// Another machine's told to end, and let go of (its input, if it was not taken yet, closed).
void MatlabFeature::MatlabUi::far_end() {
    if (!far) return;
    far->end();
    far.reset();
    std::lock_guard lock(shared->mu);
    if (in < 0 && shared->far_in >= 0) ::close(shared->far_in);
    shared->far_in = -1;
}

MatlabFeature::MatlabUi& MatlabFeature::ui() {
    if (!matlabui_) matlabui_ = std::make_shared<MatlabUi>();
    return *matlabui_;
}

// What is asked of it, failed (it has ended, or never started): each told it ended with an error.
void MatlabFeature::fail(const std::string& why) {
    MatlabUi& m = ui();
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

void MatlabFeature::stop() {
    MatlabUi& m = ui();
    if (!m.job) return;
    if (m.host.empty()) {
        std::remove((m.dir + "/starting").c_str());
        std::remove((m.dir + "/ready").c_str());
        std::remove((m.dir + "/interactive").c_str());
        ::rmdir((m.dir + "/busy").c_str());
        m.jobs.stop(m.job);
    }
    m.far_end();
    m.heard.clear();
    m.figure = MatlabUi::kFigureNew;
    m.host.clear();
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
    fail("MATLAB has stopped");
    console_state();
}

// What it said since, taken: what blit asked for to whoever asked, the rest
// (MATLAB's own: its banner, the debugger's lines) to the command window.
void MatlabFeature::take() {
    MatlabUi& m = ui();
    std::string out;
    {
        std::lock_guard lock(m.shared->mu);
        out = std::move(m.shared->out);
        m.shared->out.clear();
    }
    if (!out.empty()) {
        if (!m.ready) m.looked_ns = 0;  // (it said something while starting: its ready looked for now, not at the next look)
        std::vector<MatlabSaid> said;
        m.stream.feed(out, &said);
        for (MatlabSaid& e : said) m.heard.push_back(std::move(e));
    }
    if (m.heard.empty() || m.taking) return;
    m.taking = true;  // (whoever is told may ask for more, which looks here again: what comes then waits its turn)
    while (!m.heard.empty()) {
        // (Another machine's figure: copied to the Plots tab's folder here,
        // with its title and axes, on the worker, and shown from there; what
        // MATLAB said after it waits for it.)
        if (m.heard.front().kind == MatlabSaid::kFigure && !m.host.empty() && m.figure != MatlabUi::kFigureHere && !far_figure(m.heard.front().text)) break;
        m.figure = MatlabUi::kFigureNew;
        MatlabSaid e = std::move(m.heard.front());
        m.heard.pop_front();
        auto find = [&](const std::string& id) -> MatlabUi::Ask* {
            for (MatlabUi::Ask& a : m.running)
                if (a.id == id) return &a;
            return nullptr;
        };
        switch (e.kind) {
            case MatlabSaid::kPrompt: {
                if (m.at == MatlabUi::kStarting) {  // (its first: at its prompt once blit_session has started it)
                    m.at = MatlabUi::kIdle;
                    console_state();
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
                if (e.stopped && (!was || m.last_sent == 'r')) stopped();
                if (!e.stopped && was) m.where.clear();
                if (m.at == MatlabUi::kIdle && m.running.empty() && m.waiting.empty() && m.holding) {
                    ::rmdir((m.dir + "/busy").c_str());
                    m.holding = false;
                }
                console_state();
                break;
            }
            case MatlabSaid::kText:
                if (MatlabUi::Ask* a = e.id.empty() ? nullptr : find(e.id); a && a->each) a->each(e);
                else if (!m.running.empty() && m.running.back().raw && m.running.back().each) m.running.back().each(e);
                else if (m.interactive) console_said(e.text, 4);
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
    m.taking = false;
    status_.redraw();
}

static void write_all(int fd, std::string_view s) {
    while (!s.empty()) {
        const ssize_t k = ::write(fd, s.data(), s.size());
        if (k > 0) s.remove_prefix(static_cast<size_t>(k));
        else if (k == 0 || errno != EINTR) return;
    }
}

// Code for another machine's MATLAB: its file written there and then its
// line to MATLAB's input, on the worker (which sends a Ctrl+C asked for
// after it, after it).
void MatlabFeature::far_ask(const std::string& id, const std::string& code, const std::string& line) {
    MatlabUi& m = ui();
    const int in = ::fcntl(m.in, F_DUPFD_CLOEXEC, 0);  // (one of its own: MATLAB may be stopped meanwhile)
    tasks_.remote_errand([this, in, shared = m.shared, file = m.dir + "/" + id + ".m", id, code, line](std::stop_token) -> std::function<void()> {
        std::string err;
        const bool wrote = fs_write(file, code, &err);
        if (wrote) write_all(in, line);
        if (in >= 0) ::close(in);
        if (wrote) return [] {};
        return [this, shared, id, err] {
            MatlabUi& u = ui();
            const auto it = std::ranges::find(u.running, id, &MatlabUi::Ask::id);
            if (u.shared != shared || it == u.running.end()) return;
            const MatlabUi::Ask failed = std::move(*it);
            u.running.erase(it);
            u.at = u.debugging ? MatlabUi::kStopped : MatlabUi::kIdle;
            if (failed.each) {
                failed.each({MatlabSaid::kError, id, "cannot write " + id + ".m: " + err, 0, false});
                failed.each({MatlabSaid::kEnd, id, {}, 1, false});
            }
            tick();
        };
    });
}

// The next thing asked, written to its input: when it is ready and at its
// prompt (or stopped in its debugger), and no run is in it (FOLDER/busy:
// held by blit from then on, until it is idle again).
void MatlabFeature::pump() {
    MatlabUi& m = ui();
    while (!m.waiting.empty() && m.ready && m.in >= 0 && (m.at == MatlabUi::kIdle || m.at == MatlabUi::kStopped)) {
        if (!m.holding && m.host.empty()) {  // (another machine's: its runs have MATLABs of their own there)
            if (::mkdir((m.dir + "/busy").c_str(), 0700) != 0) return;  // (a run is in it: once it has ended)
            m.holding = true;
        }
        std::string err;
        if (!m.interactive) {  // (blit's own from now on: runs have MATLABs of their own, and it starts in the project's folder)
            m.interactive = true;
            if (m.host.empty()) (void)fs_write(m.dir + "/interactive", "", &err);  // (blit's own temporary folder: a failure there shows as MATLAB's; no run there looks for another machine's)
            const std::string root = workspace_.build_root();
            std::string host, there = root;
            if (!root.empty() && (!split_remote(root, &host, &there) || host == m.host)) {
                const std::string id = "p" + std::to_string(++m.next);
                MatlabUi::Ask prelude{id, matlab_eval_line(id, false),
                                      "cd(" + matlab_quote(there) + "); if isfile('startup.m'), run('startup.m'), end", {}, false};
                m.waiting.push_front(std::move(prelude));
            }
        }
        MatlabUi::Ask a = std::move(m.waiting.front());
        m.waiting.pop_front();
        const bool evals = a.id.starts_with('q') || a.id.starts_with('p');  // (code run where the prompt is: its file read by blit_session, even empty)
        if (evals && !m.host.empty()) {
            far_ask(a.id, a.code, a.line);
            m.at = MatlabUi::kRunning;
            m.last_sent = a.id[0];
            m.running.push_back(std::move(a));
            continue;
        }
        if (evals && !fs_write(m.dir + "/" + a.id + ".m", a.code, &err)) {
            if (a.each) {
                a.each({MatlabSaid::kError, a.id, "cannot write " + a.id + ".m: " + err, 0, false});
                a.each({MatlabSaid::kEnd, a.id, {}, 1, false});
            }
            continue;
        }
        write_all(m.in, a.line);
        m.at = MatlabUi::kRunning;
        m.last_sent = a.id.empty() ? ' ' : a.id[0];
        m.running.push_back(std::move(a));
    }
}

// Each frame and turn of the loop: whether a MATLAB is wanted (a MATLAB
// file in a tab, the folder's tasks MATLAB's, or blit's own features in
// use), started or stopped; what it said taken.
void MatlabFeature::tick() {
    MatlabUi& m = ui();
    const u64 now = now_ns();
    // (The project's MATLAB, as its settings pin it: another, MATLAB started again with it.)
    if (workspace_.config().matlab_release != m.pinned) {
        m.pinned = workspace_.config().matlab_release;
        if (!matlab_pin(m.pinned)) status_.notify("MATLAB " + m.pinned + " is not installed here: blit.opt.matlab.release names none of those found (\\ m r lists them)", 1);
        m.failed = 0;
        if (m.job) stop();
    }
    if (m.job) {
        take();
        std::unique_lock lock(m.shared->mu);
        if (m.shared->ended && m.shared->out.empty() && m.heard.empty()) {  // (it ended, all it said taken: started again below, if it is still wanted)
            if (!m.ready) {
                ++m.failed;
                std::string said = m.shared->said;
                while (!said.empty() && (said.back() == '\n' || said.back() == ' ')) said.pop_back();
                if (const size_t nl = said.find_last_of('\n'); nl != std::string::npos) said.erase(0, nl + 1);
                std::fprintf(stderr, "blit: MATLAB, kept running for runs, ended as it started (%d)%s\n", m.shared->code, said.empty() ? "" : (": " + said).c_str());
            }
            m.shared->ended = false;
            const bool was_ours = m.interactive;
            lock.unlock();
            m.far_end();
            m.host.clear();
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
            if (m.dir.find("://") == std::string::npos) {
                std::remove((m.dir + "/starting").c_str());
                std::remove((m.dir + "/ready").c_str());
                std::remove((m.dir + "/interactive").c_str());
                ::rmdir((m.dir + "/busy").c_str());
            }
            fail("MATLAB has ended");
            if (was_ours) console_said("MATLAB has ended: its workspace is gone (the next command starts it again)", 2);
            console_state();
        }
    }
    // (Ctrl+C not heeded: MATLAB ended, and another started.)
    if (m.job && m.interrupted_ns && now - m.interrupted_ns >= kInterruptNs) {
        m.interrupted_ns = 0;
        status_.notify("MATLAB did not stop at Ctrl+C: it was ended (another is starting)", 1);
        stop();
    }
    // The machine it is for: the project's (another's, over SSH: the MATLAB
    // there, through blit's agent). The project gone to another: it goes.
    const std::string root = workspace_.build_root();
    std::string host, root_there;
    split_remote(root, &host, &root_there);
    auto on_host = [&](const std::string& path) {
        std::string h, t;
        return split_remote(path, &h, &t) && h == host;
    };
    if (m.job && m.host != host) stop();
    // What is open: the tabs' files and the folder's tasks, looked at again when that changes.
    u64 key = 1469598103934665603ull;
    auto mix = [&](u64 v) { key = (key ^ v) * 1099511628211ull; };
    mix(std::hash<std::string>{}(host));
    for (const Doc* d : docs_.open_docs()) {
        mix(d->id);
        mix(std::hash<std::string>{}(d->ed.path));
        mix(std::hash<std::string>{}(d->lang));
    }
    const bool project = matlab_.build_has_matlab();
    mix(project);
    if (key != m.key) {
        m.key = key;
        m.failed = 0;
        bool file = false;
        for (const Doc* d : docs_.open_docs())
            file = file || (!d->ed.path.empty() && (!is_remote(d->ed.path) || on_host(d->ed.path)) && !d->term && docs_.doc_language(*d) == "matlab");
        m.want = file || project;
    }
    static const bool off = [] {  // (the tests: none, but where one asks)
        const char* e = std::getenv("BLIT_MATLAB_SESSION");
        return e && std::string_view(e) == "0";
    }();
    // (blit's own features keep it, whatever is open: their workspace is in it.)
    const bool need = m.interactive || !m.waiting.empty() || !m.running.empty();
    const bool want = need || (m.want && workspace_.config().matlab_session && !off);
    if (!want) {
        if (m.job && !m.unwanted_ns) m.unwanted_ns = now;
        // (Not in the middle of a run: once it has ended.)
        if (m.job && (!workspace_.config().matlab_session || off || now - m.unwanted_ns >= stop_after_ns()) && (!m.host.empty() || fs_kind(m.dir + "/busy") != 2)) stop();
        return;
    }
    m.unwanted_ns = 0;
    if (m.job == kFarJob) {  // (another machine's: its input and folder once started there, ready once its ready file is there)
        {
            std::lock_guard lock(m.shared->mu);
            if (m.in < 0 && m.shared->far_in >= 0) {
                m.in = m.shared->far_in;
                m.there = m.shared->far_dir;
                m.dir = remote_prefix(m.host) + m.there;
            }
            if (!m.ready && m.shared->far_pid > 0 && m.in >= 0) {
                m.ready = true;
                m.pid = m.shared->far_pid;
                m.ready_ns = now;
                status_.redraw();
            }
        }
        if (m.ready && m.ready_ns == now) {
            for (MatlabUi::Said& l : m.lines)
                if (l.style == 4 && l.text.ends_with(MatlabUi::kStartingNote)) {
                    l.text.resize(l.text.size() - MatlabUi::kStartingNote.size());
                    break;
                }
            console_state();
        }
        if (m.ready && m.at == MatlabUi::kStarting && now - m.ready_ns >= 3'000'000'000ull) m.at = MatlabUi::kIdle;
        pump();
        if (m.vars_due && m.ready && m.waiting.empty() && m.running.empty() && !m.vars_asked) {
            m.vars_due = false;
            if (m.vars_doc && panels_.tab_open(m.vars_doc)) workspace();
            else m.vars_doc = 0;
        }
        return;
    }
    if (m.job) {
        if (!m.ready && now - m.looked_ns >= 1'000'000'000) {  // (written once it is ready; looked at at once when it says something)
            m.looked_ns = now;
            std::string pid;
            m.ready = fs_read(m.dir + "/ready", &pid) && !pid.empty();
            if (m.ready) {
                m.pid = std::atol(pid.c_str());
                m.ready_ns = now;
                status_.redraw();
                // (The command window's first line no longer says it is starting.)
                for (MatlabUi::Said& l : m.lines)
                    if (l.style == 4 && l.text.ends_with(MatlabUi::kStartingNote)) {
                        l.text.resize(l.text.size() - MatlabUi::kStartingNote.size());
                        break;
                    }
                console_state();
            }
        }
        // (Its first prompt not seen a while after it is ready: at it all the same.)
        if (m.ready && m.at == MatlabUi::kStarting && now - m.ready_ns >= 3'000'000'000ull) m.at = MatlabUi::kIdle;
        pump();
        // (The workspace's tab, open: listed again once what ran has ended.)
        if (m.vars_due && m.ready && m.waiting.empty() && m.running.empty() && !m.vars_asked) {
            m.vars_due = false;
            if (m.vars_doc && panels_.tab_open(m.vars_doc)) workspace();
            else m.vars_doc = 0;
        }
        return;
    }
    if (m.failed >= 2) {
        if (!m.waiting.empty()) fail("MATLAB could not start (twice): see blit's messages");
        return;
    }
    if (!host.empty()) return start_far(host, root);
    const std::string program = matlab_program();
    if (program.empty()) {
        if (!m.waiting.empty()) fail("No MATLAB on this machine (blit looks on the PATH, in /Applications, /usr/local/MATLAB, /opt/MATLAB and ~/MATLAB)");
        return;
    }
    const std::string helpers = cache_dir() + "/matlab";
    m.dir = helpers + "/session-" + std::to_string(::getpid());
    std::string err, had;
    if (!fs_mkdirs(m.dir, &err)) return;
    for (const FsEntry& e : fs_list(m.dir)) std::remove((m.dir + "/" + e.name).c_str());  // (what one before left)
    if ((!fs_read(helpers + "/blit_session.m", &had) || had != matlab_session_helper()) && !fs_write(helpers + "/blit_session.m", matlab_session_helper(), &err))
        status_.notify("Cannot write MATLAB's helpers: " + err, 1);
    if ((!fs_read(helpers + "/blit_matlab_run.sh", &had) || had != kRunScript) && !fs_write(helpers + "/blit_matlab_run.sh", kRunScript, &err))
        status_.notify("Cannot write MATLAB's helpers: " + err, 1);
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
    (void)fs_write(m.dir + "/starting", "", &err);  // (a run waits for it: blit_matlab_run.sh)
    m.job = m.jobs.start(std::move(spec));
    m.ready = false;
    m.at = MatlabUi::kStarting;
    m.started_ns = m.looked_ns = now;
}

int MatlabFeature::wait_ms() const {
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

// The project's MATLAB on another machine (matlab_tick): looked for there
// first (once a machine, on a worker), then started there (MatlabUi::Far).
void MatlabFeature::start_far(const std::string& host, const std::string& root) {
    MatlabUi& m = ui();
    if (m.far_looking || m.job) return;
    if (m.far_host != host) {
        m.far_host = host;
        m.far_program = "?";
    }
    if (m.far_program == "?") {
        m.far_looking = true;
        tasks_.remote_errand([this, host, root, find = far_find_command(workspace_.config().matlab_release)](std::stop_token) -> std::function<void()> {
            std::string out;
            fs_run(root, find, &out, 30000);
            out = out.substr(0, out.find('\n'));
            while (!out.empty() && (out.back() == '\r' || out.back() == ' ')) out.pop_back();
            return [this, host, out] {
                MatlabUi& u = ui();
                u.far_looking = false;
                if (u.far_host == host) u.far_program = out;
                status_.redraw();
                tick();
            };
        });
        return;
    }
    if (m.far_program.empty()) {
        if (!m.waiting.empty()) fail("No MATLAB on " + host + " (blit looks on its PATH, in /usr/local/MATLAB, /opt/MATLAB and ~/MATLAB)");
        return;
    }
    m.shared = std::make_shared<MatlabUi::Shared>();
    m.far = std::make_shared<MatlabUi::Far>();
    m.far->host = host;
    m.far->program = m.far_program;
    if (const char* plots = std::getenv("BLIT_PLOTS"); plots && *plots) fs_read(std::string(plots) + "/size", &m.far->plots_size, 256);
    std::thread([far = m.far, shared = m.shared] { far->run(shared); }).detach();
    m.host = host;
    m.program = m.far_program;
    m.dir.clear();
    m.there.clear();
    m.job = kFarJob;
    m.ready = false;
    m.pid = 0;
    m.at = MatlabUi::kStarting;
    m.started_ns = m.looked_ns = now_ns();
}

std::string MatlabFeature::there(const std::string& path) const {
    std::string host, there;
    return split_remote(path, &host, &there) ? there : path;
}

std::string MatlabFeature::here(const std::string& path) const {
    if (!matlabui_ || matlabui_->host.empty() || path.empty() || path.find("://") != std::string::npos) return path;
    return remote_prefix(matlabui_->host) + path;
}

// A figure another machine's MATLAB drew (its path there, `at`): its
// picture, title and axes copied to `plots` here, by the same name (drawn
// again, it is the same picture, changed); the copy's path. As it was, if it
// cannot be read. (On a worker.)
static std::string figure_copy(const std::string& from, const std::string& plots) {
    const std::string name = from.substr(from.rfind('/') + 1), stem = name.substr(0, name.size() - 4);
    std::string png, err;
    if (!fs_read(from, &png, 64u << 20)) return from;
    for (const char* more : {".title", ".axes"}) {
        std::string text;
        if (fs_read(from.substr(0, from.size() - 4) + more, &text, 1u << 20)) (void)fs_write(plots + "/" + stem + more, text, &err);  // (a file beside it, copied when there: a failure shows as MATLAB's)
    }
    // (Last: the Plots tab lists a picture as soon as it is there, by its title.)
    return fs_write(plots + "/" + name, png, &err) ? plots + "/" + name : from;
}

// The figure MATLAB on another machine has just told of, copied here: true
// if there is nothing to wait for (its path then as it is to be shown).
bool MatlabFeature::far_figure(std::string& at) {
    MatlabUi& m = ui();
    if (m.figure == MatlabUi::kFigureComing) return false;
    const char* plots = std::getenv("BLIT_PLOTS");
    const std::string from = remote_prefix(m.host) + at;
    if (!plots || !*plots || !at.ends_with(".png")) return at = from, true;
    m.figure = MatlabUi::kFigureComing;
    const bool asked = tasks_.remote_errand([this, shared = m.shared, from, dir = std::string(plots)](std::stop_token) -> std::function<void()> {
        return [this, shared, copy = figure_copy(from, dir)] {
            MatlabUi& u = ui();
            if (u.shared != shared || u.figure != MatlabUi::kFigureComing || u.heard.empty()) return;  // (stopped meanwhile)
            u.heard.front().text = copy;
            u.figure = MatlabUi::kFigureHere;
            tick();
        };
    });
    if (!asked) at = from;
    return !asked;
}

std::string MatlabFeature::eval(const std::string& code, std::function<void(const MatlabSaid&)> each) {
    MatlabUi& m = ui();
    const std::string id = "q" + std::to_string(++m.next);
    m.waiting.push_back({id, matlab_eval_line(id, m.stop_error), code, std::move(each), false});
    tick();
    return id;
}

void MatlabFeature::question(const std::string& what, const std::vector<std::string>& args, std::function<void(const std::string& json, const std::string& why)> done) {
    MatlabUi& m = ui();
    const std::string id = "a" + std::to_string(++m.next);
    auto why = std::make_shared<std::string>();
    auto each = [this, id, why, done = std::move(done)](const MatlabSaid& e) {
        if (e.kind == MatlabSaid::kError) *why += e.text;
        if (e.kind != MatlabSaid::kEnd) return;
        const std::string file = ui().dir + "/" + id + ".json";
        const auto give = [why, done, status = e.status](bool read, const std::string& json) {
            if (read) done(json, {});
            else done({}, why->empty() ? std::string(status == 130 ? "interrupted" : "MATLAB did not answer") : *why);
        };
        if (e.status != 0 || ui().host.empty()) {
            std::string json;
            const bool read = e.status == 0 && fs_read(file, &json, 64u << 20);
            std::remove(file.c_str());
            return give(read, json);
        }
        // (Another machine's: read on the worker, and left in its folder there, which the next MATLAB's start clears.)
        ++ui().fetching;
        const bool asked = tasks_.remote_errand([this, file, give](std::stop_token) -> std::function<void()> {
            auto json = std::make_shared<std::string>();
            const bool read = fs_read(file, json.get(), 64u << 20);
            return [this, give, read, json] {
                --ui().fetching;
                give(read, *json);
            };
        });
        if (asked) return;
        --ui().fetching;
        give(false, {});
    };
    m.waiting.push_back({id, matlab_ask_line(id, what, args), {}, std::move(each), false});
    tick();
}

void MatlabFeature::raw(const std::string& line, std::function<void(const MatlabSaid&)> each) {
    MatlabUi& m = ui();
    const std::string id = "r" + std::to_string(++m.next);
    m.waiting.push_back({id, line + "\n", {}, std::move(each), true});
    tick();
}

// Ctrl+C: what it runs stopped (SIGINT, as Ctrl+C in MATLAB); stopped in its
// debugger, the debugging quit. MATLAB stays, its workspace with it.
void MatlabFeature::interrupt() {
    MatlabUi& m = ui();
    if (!m.job || !m.ready) return status_.notify("MATLAB is not running", 1);
    if (m.debugging && m.running.size() <= 1) {
        raw("dbquit", {});
        return status_.notify("Debugging quit (dbquit)");
    }
    if (m.at != MatlabUi::kRunning && m.waiting.empty()) return status_.notify("MATLAB is not running anything");
    // (What waits its turn goes: it was asked before the interrupt.)
    std::deque<MatlabUi::Ask> gone = std::move(m.waiting);
    m.waiting.clear();
    for (MatlabUi::Ask& a : gone)
        if (a.each) a.each({MatlabSaid::kEnd, a.id, {}, 130, false});
    if (m.at != MatlabUi::kRunning) return;
    if (m.pid > 0 && !m.host.empty()) {  // (another machine's MATLAB: told there)
        std::string ignored;
        const std::string dir = m.dir, pid = std::to_string(m.pid);
        tasks_.remote_errand([dir, pid](std::stop_token) -> std::function<void()> {
            std::string out;
            fs_run(dir, "kill -INT " + pid, &out, 10000);
            return [] {};
        });
    } else if (m.pid > 0) {
        ::kill(static_cast<pid_t>(m.pid), SIGINT);
    }
    m.interrupting = true;
    m.interrupted_ns = now_ns();
}

void MatlabFeature::vars_stale() {
    if (matlabui_) matlabui_->vars_due = true;
}

long MatlabFeature::pid() const { return matlabui_ && matlabui_->job && matlabui_->host.empty() ? matlabui_->pid : 0; }  // (another machine's is no process here)

// A command, a section's run or a question's that has not answered yet: the
// tests' settle waits for them (and for MATLAB at its prompt).
void MatlabFeature::answered(u64 limit_ms) {
    tasks_.settle_until([this] { return !matlabui_ || (matlabui_->waiting.empty() && !matlabui_->fetching && (matlabui_->running.empty() || matlabui_->at == MatlabUi::kStopped)); }, limit_ms);
}

// A run's command, `matlab -batch STATEMENT` (the PATH's MATLAB, or the one
// found here, alone or after a cd), with the MATLAB kept running in place
// of a MATLAB of its own, where that one is ready or starting: the script
// given that MATLAB too (the pinned one, where a project pins one), which
// it runs if the other is busy or gone by then. As it is, where there are
// variables for it (they would not reach the MATLAB kept running), or it
// is not a run of MATLAB's.
std::string MatlabFeature::warm(const std::string& cmd, const std::string& dir) const {
    if (!matlabui_ || !matlabui_->job || !matlabui_->host.empty() || is_remote(dir) || !workspace_.config().matlab_session) return cmd;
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
std::string MatlabFeature::dump() const {
    if (!matlabui_ || !matlabui_->job) return std::string("matlab: none") + (matlabui_ && matlabui_->want ? " (wanted)" : "");
    const MatlabUi& m = *matlabui_;
    if (!m.ready) return "matlab: starting";
    return std::string("matlab: ready") + (m.interactive ? " (blit's)" : "") + (m.debugging ? " K>>" + (m.where.empty() ? std::string() : " " + m.where) : "") +
           (m.at == MatlabUi::kRunning ? " running" : "");
}

void MatlabFeature::settle(u64 limit_ms) {
    tasks_.settle_until([this] { return !matlabui_ || !matlabui_->job || matlabui_->ready; }, limit_ms);
}

}  // namespace blit
