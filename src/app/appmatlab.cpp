// MATLAB's files in the editor (milestone 25): a live script (.mlx) edited
// as its text (mlxedit.hpp). And a MATLAB kept running in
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
//
// Where no MATLAB is installed (or the project asks for Octave), GNU Octave
// is in its place (matlab.hpp's matlab_runner, octavesession.hpp): a run of
// `matlab -batch` is given to it, with what it lacks for the file said; and
// blit's own features keep one at its prompt, started when they are first
// used (Octave starts in a moment: none is kept waiting for runs).
#include <fcntl.h>
#include <memory>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <ctime>
#include <mutex>
#include <stop_token>
#include <thread>

#include "appmatlab.hpp"
#include "build.hpp"
#include "builds.hpp"
#include "consoletab.hpp"
#include "doc.hpp"
#include "fnv.hpp"
#include "fsio.hpp"
#include "job.hpp"
#include "matlab.hpp"
#include "matlabneeds.hpp"
#include "matlabsession.hpp"
#include "matlabui.hpp"
#include "mlx.hpp"
#include "mlxedit.hpp"
#include "octavesession.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "threadstart.hpp"
#include "wake.hpp"

namespace blit {

// (Any thread: the file read at launch is read on a loader thread.) The
// live script's bytes, just read into the tab, made its text, to edit
// (mlxedit.hpp); an app's, its class, read-only. What is wrong with one that
// cannot be read, said in its place.
void MatlabFeature::mlx_load(Doc& d) {
    if (is_mlapp_path(d.ed.path)) return app_load(d);
    std::string bytes = d.ed.buf.text(0, d.ed.buf.size()), text, why;
    const bool ok = mlx_edit_open(bytes, &text, &why);
    if (!ok) text = "% This live script could not be read: " + why + "\n";
    d.ed.open_bytes(d.ed.path, text);
    d.ed.mark_saved();
    d.mlx = true;
    d.read_only = !ok;
    d.mlx_file = d.read_only ? nullptr : std::make_shared<std::string>(std::move(bytes));
}

// Whether the tab is saved as a live script: one that was read as one, or a
// text whose name now ends in .mlx.
bool MatlabFeature::live(const Doc& d) { return d.mlx_file || (!d.mlx && !d.nb && is_mlx_path(d.ed.path)); }

// The file the tab's text makes, and from now on what it was (false, and
// why: it could not be). Saved under the name of a .m, the plain-text live
// script.
bool MatlabFeature::mlx_bytes(Doc& d, std::string* bytes, std::string* why) {
    std::string text = d.ed.buf.text(0, d.ed.buf.size()), reason;
    if (!is_mlx_path(d.ed.path)) return *bytes = mlx_live_of_text(text), true;
    if (!d.mlx_file) text = mlx_text_of_script(text);
    if (!mlx_edit_save(d.mlx_file ? *d.mlx_file : std::string(), text, bytes, &reason)) return *why = "Not saved: " + reason, false;
    if (!d.mlx_file) {  // (a script's text saved as one: shown as the live script it is now)
        d.ed.replace(0, d.ed.buf.size(), text);
        d.mlx = true;
    }
    d.mlx_file = std::make_shared<std::string>(*bytes);
    return true;
}

bool MatlabFeature::mlx_save(Doc& d, std::string* err, unsigned flags) {
    const std::shared_ptr<std::string> was = d.mlx_file;
    std::string bytes;
    if (!mlx_bytes(d, &bytes, err)) return false;
    if (!fs_write(d.ed.path, bytes, err, flags)) {
        d.mlx_file = was;
        *err = "cannot save: " + d.ed.path + " (" + *err + ")";
        return false;
    }
    d.ed.mark_saved();
    return true;
}

namespace {

// What a run is given in place of `matlab` (written by blit): its
// `matlab -batch STATEMENT` run in the MATLAB kept running, when that one is
// ready, not running another and not blit's own (its workspace is the
// command window's): what it prints shown as it comes; else the MATLAB
// given, as it would have been. One that is starting is waited for (a
// minute at most): it is ready sooner than another would be. Ctrl+C (Stop)
// interrupts the statement, as Ctrl+C in MATLAB does: MATLAB stays.
// While one is in it, FOLDER/busy is there, with the run's process number in
// it (busy_look: one killed outright cannot take it away itself).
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
    echo $$ >"$d/busy/pid"
    leave() {
        [ "$(cat "$d/busy/pid" 2>/dev/null)" != $$ ] || rm -rf "$d/busy"
    }
    pid=$(cat "$d/ready" 2>/dev/null)
    if [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null; then
        j="$d/run-$$"
        rm -f "$j.done"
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
            leave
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
                leave
                echo "MATLAB ended during the run" >&2
                exit 1
            fi
            sleep 0.05
        done
        s=$(cat "$j.done")
        rm -f "$j.out" "$j.done"
        leave
        exit "${s:-1}"
    fi
    leave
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
    bool octave = false;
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
    const bool up = c->wait_ready(60'000, stop);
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
    const std::string mine = helpers + (octave ? "/octave" : "");
    if (octave) {
        if (!c->make_dir(mine + "/live", true, &why)) return ended("cannot make Octave's folder there: " + why);
        for (const OctaveHelper& h : octave_helpers()) {
            const std::string file = mine + "/" + std::string(h.name);
            if ((c->read(file, 1u << 20, &had) != 0 || had != h.text) && !c->write(file, std::string(h.text), &why)) return ended("cannot write " + std::string(h.name) + " there: " + why);
        }
    } else if (c->read(helpers + "/blit_session.m", 4u << 20, &had) != 0 || had != matlab_session_helper()) {
        if (!c->write(helpers + "/blit_session.m", std::string(matlab_session_helper()), &why)) return ended("cannot write blit_session.m there: " + why);
    }
    if (!plots_size.empty()) c->write(folder + "/figures/size", plots_size, &why);
    if (stop.stop_requested()) return;
    RemoteProc p;
    const std::string start = "addpath(" + matlab_quote(helpers) + "); blit_session('start', " + matlab_quote(folder) + ", 0)";
    std::vector<std::string> argv{"/bin/sh", "-c", "exec \"$0\" -nodesktop -nosplash -r \"$1\" 2>&1", program, start};
    if (octave) {
        argv = octave_session_argv(program, mine, folder, 0);
        argv.insert(argv.begin(), {"/bin/sh", "-c", "exec \"$0\" \"$@\" 2>&1"});
    }
    if (!c->spawn(argv, folder, {}, &p, &why)) return ended(std::string("cannot start ") + (octave ? "Octave" : "MATLAB") + " there: " + why);
    {
        std::lock_guard lock(mu);
        conn = c;
        proc = p.id;
    }
    if (stop.stop_requested()) {  // (told to end before it had a number to be ended by)
        for (const int fd : {p.in, p.out, p.err})
            if (fd >= 0) ::close(fd);
        c->end(p.id, 1000);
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

MatlabFeature::MatlabUi::MatlabUi(std::unique_ptr<ConsoleTab> tab) : console(std::move(tab)), con(*console) {}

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
    if (!matlabui_) matlabui_ = std::make_shared<MatlabUi>(std::make_unique<ConsoleTab>(docs_, panels_, status_, layout_, input_, ConsoleTab::Recall::kPrefix));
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

// The same, said in the command window where nothing that waited says it (the window opened, MATLAB only started).
void MatlabFeature::fail_said(const std::string& why) {
    const bool told = std::ranges::any_of(ui().waiting, [](const MatlabUi::Ask& a) { return static_cast<bool>(a.each); });
    fail(why);
    if (!told) console_said(why, 2);
}

namespace {
void busy_free(const std::string& dir) {
    std::remove((dir + "/busy/pid").c_str());
    ::rmdir((dir + "/busy").c_str());
}
}  // namespace

void MatlabFeature::stop() {
    MatlabUi& m = ui();
    if (!m.job) return;
    if (m.host.empty()) {
        std::remove((m.dir + "/starting").c_str());
        std::remove((m.dir + "/ready").c_str());
        std::remove((m.dir + "/interactive").c_str());
        busy_free(m.dir);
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
    m.debugging = m.interrupting = false;
    fail(std::string(m.name()) + " has stopped");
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
        if ((m.heard.front().kind == MatlabSaid::kFigure || m.heard.front().kind == MatlabSaid::kLive) && !m.host.empty() && m.figure != MatlabUi::kFigureHere && !far_figure(m.heard.front().text)) break;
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
                    busy_free(m.dir);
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
            case MatlabSaid::kLive: break;  // (its picture is in the Plots tab's folder, which shows it)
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

// FOLDER/busy looked at, once a second at most: the run that held it gone
// without taking it away (killed outright), it is ended as its Stop would
// have: MATLAB interrupted if it is still at it, and once it says the run is
// over (run-PID.done), and has had a second for its prompt, the run's files
// and busy go.
void MatlabFeature::busy_look() {
    MatlabUi& m = ui();
    const u64 now = now_ns();
    if (!m.job || !m.host.empty() || m.holding || now - m.busy_ns < 1'000'000'000) return;
    m.busy_ns = now;
    const std::string busy = m.dir + "/busy";
    struct stat st{};
    if (::stat(busy.c_str(), &st) != 0) return void(m.busy_dead = m.busy_done = 0);
    std::string said;
    const long pid = fs_read(busy + "/pid", &said) ? std::atol(said.c_str()) : 0;
    if (pid <= 0) {  // (none yet: just made; or killed before it wrote it, and so before it asked anything)
        if (std::time(nullptr) - st.st_mtime >= 10) busy_free(m.dir);
        return;
    }
    if (::kill(static_cast<pid_t>(pid), 0) == 0 || errno != ESRCH) return void(m.busy_dead = m.busy_done = 0);
    const std::string run = m.dir + "/run-" + std::to_string(pid);
    // (Told, and at its prompt again, with nothing said to be over: it had not been given the run.)
    if (fs_kind(run + ".done") == 1 || (m.busy_dead >= 2 && !m.interrupted_ns)) {
        if (++m.busy_done < 2) return;
        for (const char* end : {".out", ".job", ".done"}) std::remove((run + end).c_str());
        busy_free(m.dir);
        m.busy_dead = m.busy_done = 0;
    } else if (++m.busy_dead == 2 && m.pid > 0 && m.in >= 0) {  // (at the first look, it may have been told already)
        ::kill(static_cast<pid_t>(m.pid), SIGINT);
        static constexpr std::string_view kOver = "blit_session('interrupted');\n";
        (void)!::write(m.in, kOver.data(), kOver.size());
        m.interrupted_ns = now;  // (not heeded: ended, as after Ctrl+C)
    }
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
        const std::string root = workspace_.build_root();
        // (blit's own from now on: runs have MATLABs of their own, and it
        // starts in the project's folder. Another project opened since: on
        // from that one's, its startup.m run too, unless it is stopped in
        // its debugger.)
        if (!m.interactive || (m.at == MatlabUi::kIdle && m.in_root != root)) {
            if (!m.interactive && m.host.empty()) (void)fs_write(m.dir + "/interactive", "", &err);  // (blit's own temporary folder: a failure there shows as MATLAB's)
            // (A new MATLAB, told what to stop on as the one before it was.)
            if (!m.interactive) stops_again();
            m.interactive = true;
            m.in_root = root;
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
        if (!a.id.starts_with('a')) ++m.evals;
        m.running.push_back(std::move(a));
    }
}

// The dbstop lines of what it is to stop on, before whatever is asked of it first.
void MatlabFeature::stops_again() {
    MatlabUi& m = ui();
    std::vector<std::string> lines;
    if (m.stop_error) lines.emplace_back("dbstop if error\n");
    if (m.stop_warning) lines.emplace_back("dbstop if warning\n");
    if (m.stop_naninf && !m.octave) lines.emplace_back("dbstop if naninf\n");
    for (const std::string& l : lines)
        if (std::ranges::find(m.waiting, l, &MatlabUi::Ask::line) == m.waiting.end()) m.waiting.push_front({"r" + std::to_string(++m.next), l, {}, {}, true});
}

// Each frame and turn of the loop: whether a MATLAB is wanted (a MATLAB
// file in a tab, the folder's tasks MATLAB's, or blit's own features in
// use), started or stopped; what it said taken.
void MatlabFeature::tick() {
    MatlabUi& m = ui();
    app_tick();
    const u64 now = now_ns();
    // (The project's MATLAB, as its settings pin it: another, MATLAB started again with it.)
    if (workspace_.config().matlab_release != m.pinned) {
        m.pinned = workspace_.config().matlab_release;
        if (!matlab_pin(m.pinned) && !is_remote(workspace_.build_root())) status_.notify((m.pinned == "octave" ? std::string("Octave") : "MATLAB " + m.pinned) + " is not installed here: blit.opt.matlab.release names none of those found (\\ m r lists them)", 1);
        m.failed = 0;
        m.far_program = "?";  // (another machine's: looked for again)
        m.far_again_ns = 0;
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
            m.debugging = m.interrupting = false;
            m.interrupted_ns = 0;
            if (m.dir.find("://") == std::string::npos) {
                std::remove((m.dir + "/starting").c_str());
                std::remove((m.dir + "/ready").c_str());
                std::remove((m.dir + "/interactive").c_str());
                busy_free(m.dir);
            }
            fail(std::string(m.name()) + " has ended");
            if (was_ours) console_said(std::string(m.name()) + " has ended: its workspace is gone (the next command starts it again)", 2);
            console_state();
        }
    }
    // (Ctrl+C not heeded: MATLAB ended, and another started.)
    if (m.job && m.interrupted_ns && now - m.interrupted_ns >= kInterruptNs) {
        m.interrupted_ns = 0;
        status_.notify(std::string(m.name()) + " did not stop at Ctrl+C: it was ended (another is starting)", 1);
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
    u64 key = kFnvStart;
    auto mix = [&](u64 v) { key = fnv1a_step(key, v); };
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
    busy_look();
    const bool need = m.interactive || !m.waiting.empty() || !m.running.empty();
    // (Octave starts at once: one is started when it is used, none kept waiting.)
    const bool want = need || (m.want && workspace_.config().matlab_session && !off && (m.job ? !m.octave : !host.empty() || !matlab_runner().octave));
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
            for (ConsoleTab::Line& l : m.con.lines)
                if (l.style == 4 && l.text.ends_with(MatlabUi::kStartingNote)) {
                    l.text.resize(l.text.size() - MatlabUi::kStartingNote.size());
                    m.con.lines_changed();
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
                for (ConsoleTab::Line& l : m.con.lines)
                    if (l.style == 4 && l.text.ends_with(MatlabUi::kStartingNote)) {
                        l.text.resize(l.text.size() - MatlabUi::kStartingNote.size());
                        m.con.lines_changed();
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
        if (!m.waiting.empty()) fail(std::string(m.name()) + " could not start (twice): see blit's messages");
        return;
    }
    if (!host.empty()) return start_far(host, root);
    const auto [program, octave] = matlab_runner();
    if (program.empty()) {
        if (!m.waiting.empty()) fail("No MATLAB on this machine, and no Octave (blit looks on the PATH, in /Applications, /usr/local/MATLAB, /opt/MATLAB and ~/MATLAB)");
        return;
    }
    m.octave = octave;
    m.stream = MatlabStream(octave);
    const std::string helpers = cache_dir() + "/matlab";
    m.dir = helpers + "/session-" + std::to_string(::getpid());
    std::string err, had;
    if (!fs_mkdirs(m.dir, &err)) return;
    if (octave && !octave_helpers_write(helpers + "/octave", &err)) status_.notify("Cannot write Octave's helpers: " + err, 1);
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
    if (octave) {
        spec.argv = octave_session_argv(program, helpers + "/octave", m.dir, ::getpid());
        spec.argv.insert(spec.argv.begin(), {"/bin/sh", "-c", "in=$1; shift; exec \"$0\" \"$@\" <\"$in\" 2>&1"});
        spec.argv.insert(spec.argv.begin() + 4, fifo);
    }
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
        m.far_again_ns = 0;
    }
    if (m.far_program == "?") {
        if (m.waiting.empty() && now_ns() < m.far_again_ns) return;  // (it could not be looked for a moment ago, and nothing is asked)
        m.far_looking = true;
        tasks_.remote_errand([this, host, root, pin = m.pinned, find = matlab_find_command(m.pinned)](std::stop_token) -> std::function<void()> {
            std::string out;
            fs_run(root, find, &out, 30000);
            std::string program;
            const bool looked = matlab_found(out, &program);
            return [this, host, pin, looked, program] {
                MatlabUi& u = ui();
                u.far_looking = false;
                if (u.far_host == host && u.pinned == pin) {
                    if (looked) {
                        u.far_program = program;
                    } else {
                        u.far_again_ns = now_ns() + 30'000'000'000ull;
                        fail_said("Cannot look for MATLAB on " + host + ": it did not answer (asked again, blit looks again)");
                    }
                }
                status_.redraw();
                tick();
            };
        });
        return;
    }
    if (m.far_program.empty()) {
        if (!m.waiting.empty()) fail_said("No MATLAB on " + host + ", and no Octave (blit looks on its PATH, in /Applications, /usr/local/MATLAB, /opt/MATLAB and ~/MATLAB)");
        return;
    }
    m.shared = std::make_shared<MatlabUi::Shared>();
    m.far = std::make_shared<MatlabUi::Far>();
    m.far->host = host;
    m.far->program = m.far_program;
    m.octave = m.far->octave = m.far_program.substr(m.far_program.rfind('/') + 1).starts_with("octave");
    m.stream = MatlabStream(m.octave);
    if (const char* plots = std::getenv("BLIT_PLOTS"); plots && *plots) fs_read(std::string(plots) + "/size", &m.far->plots_size, 256);
    thread_start([far = m.far, shared = m.shared] { far->run(shared); }).detach();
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
        const auto give = [why, done, status = e.status, name = std::string(ui().name())](bool read, const std::string& json) {
            if (read) done(json, {});
            else done({}, why->empty() ? status == 130 ? std::string("interrupted") : name + " did not answer" : *why);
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
    m.frame = line.starts_with("dbup") ? m.frame + 1 : line.starts_with("dbdown") ? m.frame - std::min<size_t>(m.frame, 1) : 0;
    const std::string id = "r" + std::to_string(++m.next);
    m.waiting.push_back({id, line + "\n", {}, std::move(each), true});
    tick();
}

// Ctrl+C: what it runs stopped (SIGINT, as Ctrl+C in MATLAB); stopped in its
// debugger, the debugging quit. MATLAB stays, its workspace with it.
void MatlabFeature::interrupt() {
    MatlabUi& m = ui();
    if (!m.job || !m.ready) return status_.notify(std::string(runner().name()) + " is not running", 1);
    if (m.debugging && m.running.size() <= 1) {
        raw("dbquit", {});
        return status_.notify("Debugging quit (dbquit)");
    }
    if (m.at != MatlabUi::kRunning && m.waiting.empty()) return status_.notify(std::string(m.name()) + " is not running anything");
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

std::string MatlabFeature::running() const {
    if (!matlabui_ || matlabui_->at != MatlabUi::kRunning) return {};
    for (const MatlabUi::Ask& a : matlabui_->running)
        if (a.id.starts_with('q')) {
            const std::string_view code = str_trim(a.code);
            return std::string(str_trim(code.substr(0, code.find('\n'))));
        }
    return {};
}

bool MatlabFeature::idle() const {
    return matlabui_ && matlabui_->job && matlabui_->ready && matlabui_->at == MatlabUi::kIdle && matlabui_->waiting.empty() && matlabui_->running.empty();
}

u64 MatlabFeature::workspace_stamp() {
    if (!matlabui_ || !matlabui_->ready || !matlabui_->interactive || !matlabui_->host.empty()) return 0;
    if (matlabui_->copy_due && matlabui_->at == MatlabUi::kIdle && matlabui_->waiting.empty()) matlabui_->copy_due = false, ++matlabui_->evals;
    return static_cast<u64>(matlabui_->pid) << 32 | (matlabui_->evals + 1);
}

bool MatlabFeature::workspace_copy(const std::string& file, const std::string& paths, const std::vector<std::string>& names, std::function<void(bool ok)> done) {
    if (!workspace_stamp()) return false;
    if (matlabui_->at != MatlabUi::kIdle || !matlabui_->waiting.empty()) return matlabui_->copy_due = true, false;
    std::vector<std::string> args{file, paths};
    args.insert(args.end(), names.begin(), names.end());
    question("copy", args, [done = std::move(done)](const std::string& json, const std::string&) { done(!json.empty()); });
    return true;
}

long MatlabFeature::pid() const { return matlabui_ && matlabui_->job && matlabui_->host.empty() ? matlabui_->pid : 0; }  // (another machine's is no process here)

// A command, a section's run or a question's that has not answered yet: the
// tests' settle waits for them (and for MATLAB at its prompt).
void MatlabFeature::answered(u64 limit_ms) {
    tasks_.settle_until([this] { return !matlabui_ || (matlabui_->waiting.empty() && !matlabui_->fetching && ((matlabui_->running.empty() && matlabui_->at != MatlabUi::kRunning) || matlabui_->at == MatlabUi::kStopped)); }, limit_ms);
}

// A run's command, `matlab -batch STATEMENT` (the PATH's MATLAB, or the one
// found here, alone or after a cd), with the MATLAB kept running in place
// of a MATLAB of its own, where that one is ready or starting: the script
// given that MATLAB too (the pinned one, where a project pins one), which
// it runs if the other is busy or gone by then. As it is, where there are
// variables for it (they would not reach the MATLAB kept running), or it
// is not a run of MATLAB's. Either way the run's figures are drawn into the
// Plots tab as it goes (blit_figures start). With no MATLAB, Octave's.
std::string MatlabFeature::warm(const std::string& given_cmd, const std::string& dir) const {
    if (given_cmd.find(" -batch ") == std::string::npos) return given_cmd;
    if (is_remote(dir)) return matlab_or_octave_command(given_cmd);
    std::string cmd = given_cmd;
    if (const MatlabRunner run = matlab_runner(); run.octave) {
        const Doc* const ran = octave_doc(cmd);
        const std::string helpers = cache_dir() + "/matlab/octave", extra = octave_live(ran);
        cmd = octave_command(cmd, matlab_program(), run.program, helpers + (extra.empty() ? "" : ":" + extra));
        if (cmd == given_cmd) return cmd;
        std::string err;
        if (!octave_helpers_write(helpers, &err)) status_.notify("Cannot write Octave's helpers: " + err, 1);
        octave_ran(ran);
        return cmd;
    }
    // (Into its statement, where that ends with blit_figures.)
    if (cmd.find("blit_figures, end") != std::string::npos)
        if (const size_t at = cmd.find(" -batch "); cmd[at + 8] == '\'' || cmd[at + 8] == '"') cmd.insert(at + 9, "blit_figures start; ");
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

MatlabRunner MatlabFeature::runner() const {
    if (matlabui_ && matlabui_->job) return {matlabui_->program, matlabui_->octave};
    return matlab_runner();
}

// The live script in front, for Octave, which reads no .mlx: its code as a
// .m of the same name in blit's cache, put on Octave's path for the run.
std::string MatlabFeature::octave_live(const Doc* d) const {
    if (!d || !d->mlx_file || is_remote(d->ed.path)) return {};
    const std::string dir = cache_dir() + "/matlab/octave-live", name = d->ed.path.substr(d->ed.path.rfind('/') + 1);
    std::string script, why;
    if (!mlx_script(*d->mlx_file, &script, &why) || !fs_mkdirs(dir, &why) || !fs_write(dir + "/" + name.substr(0, name.rfind('.')) + ".m", script, &why)) return {};
    return dir;
}

const Doc* MatlabFeature::octave_doc(const std::string& cmd) const {
    size_t at = cmd.find(" -batch ");
    if (at == std::string::npos) return nullptr;
    at += 8;
    if (at < cmd.size() && (cmd[at] == '\'' || cmd[at] == '"')) ++at;
    const std::string name = cmd.substr(at, matlab_name_length(std::string_view(cmd).substr(at)));
    for (const Doc* d : docs_.open_docs()) {
        const std::string file = d->ed.path.substr(d->ed.path.rfind('/') + 1);
        if (!name.empty() && (file == name + ".m" || file == name + ".mlx")) return d;
    }
    return nullptr;
}

// Said once a file, and again when what is lacking changes.
void MatlabFeature::octave_ran(const Doc* d) const {
    if (!d) return;
    const std::string name = d->ed.path.substr(d->ed.path.rfind('/') + 1);
    std::string lacks;
    if (docs_.doc_language(*d) == "matlab" && d->ed.buf.size() < (2u << 20)) {
        std::set<std::string> beside;  // (the functions beside it are the project's)
        for (const FsEntry& e : fs_list(d->ed.path.substr(0, d->ed.path.rfind('/'))))
            beside.insert(e.name.starts_with('@') || e.name.starts_with('+') ? e.name.substr(1) : e.name.substr(0, e.name.rfind('.')));
        const MatlabCode code = matlab_code(d->ed.buf.text(0, d->ed.buf.size()));
        lacks = octave_lacks_line(octave_lacks(code, name, [&](const std::string& n) { return beside.contains(n); }, nullptr));
    }
    if (!octave_said_.insert(name + "\n" + lacks).second) return;
    const std::string why = matlab_program().empty() ? "No MATLAB here: Octave runs it" : "Octave runs it";
    status_.notify(why + (lacks.empty() ? std::string() : ". " + lacks + " (\\ m o says what to use)"), lacks.empty() ? 0 : 1);
}

// (The tests: the MATLAB kept running, and waiting for it to be ready.)
std::string MatlabFeature::dump() const {
    if (matlabui_ && matlabui_->job && matlabui_->octave) return "octave: " + std::string(!matlabui_->ready ? "starting" : matlabui_->debugging ? "stopped " + matlabui_->where : "ready");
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
