#include "tclsession.hpp"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>

#include "remote.hpp"
#include "process.hpp"
#include "pty.hpp"

extern char** environ;

namespace blit {

namespace {

// A mark's line: \001, its letter, the command's id (after anything the
// program put before it on the line: Vivado's prompt).
bool mark_of(std::string_view l, char* letter, u64* id, std::string_view* before) {
    const size_t at = l.find('\x01');
    if (at == std::string_view::npos || at + 2 > l.size()) return false;
    const char c = l[at + 1];
    if (c != 'B' && c != 'R' && c != 'E' && c != 'Z' && c != 'P') return false;
    u64 n = 0;
    size_t i = at + 2;
    if (i >= l.size()) return false;
    for (; i < l.size() && l[i] >= '0' && l[i] <= '9'; ++i) n = n * 10 + static_cast<u64>(l[i] - '0');
    if (i != l.size()) return false;
    *letter = c, *id = n, *before = l.substr(0, at);
    return true;
}

}  // namespace

// ---------------------------------------------------------------- framing

std::string tcl_quote(std::string_view s) {
    std::string o = "\"";
    for (const char c : s) {
        switch (c) {
            case '\\': o += "\\\\"; break;
            case '"': o += "\\\""; break;
            case '$': o += "\\$"; break;
            case '[': o += "\\["; break;
            case ']': o += "\\]"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default: o += c;
        }
    }
    return o + "\"";
}

std::string tcl_frame(u64 id, std::string_view command) {
    const std::string n = std::to_string(id);
    return "set ::blit_c " + tcl_quote(command) + "; puts \"\\001B" + n + "\"; if {[catch {uplevel #0 $::blit_c} ::blit_r]} {puts \"\\001E" + n + "\"} else {puts \"\\001R" + n +
           "\"}; puts $::blit_r; puts \"\\001Z" + n + "\"; flush stdout\n";
}

std::string tcl_hello() { return "puts \"\\001P[pid]\"; flush stdout\n"; }

std::string tcl_resync(u64 id) { return "puts \"\\001Z" + std::to_string(id) + "\"; flush stdout\n"; }

std::string tcl_interrupt_probe(u64 pid) {
    const std::string p = std::to_string(pid);
    // (A Mac's ps does not have it: sysctl's KERN_PROC_PID does, 236 bytes into
    // its struct kinfo_proc, and every Mac has the perl that can ask for that.
    // Its ps lists the words it knows instead, on stdout: a mask alone counts.)
    return "sh -c 'sed -n \"s/^SigCgt://p\" /proc/" + p + "/status 2>/dev/null | grep . || ps -o sigcatch= -p " + p + " 2>/dev/null | grep -E \"^ *[0-9a-fA-F]+ *$\" || " +
           "perl -e \"\\$^O eq q(darwin) or exit; \\$n = pack(q(Q), 648); \\$b = chr(0) x 648; \\$m = pack(q(i4), 1, 14, 1, " + p + "); syscall(202, \\$m, 4, \\$b, \\$n, 0, 0) == 0 and unpack(q(Q), \\$n) and printf(qq(%x\\n), unpack(q(x236L), \\$b))\"'";
}

TclInterrupt tcl_takes_interrupt(std::string_view said) {
    // (A mask in hex, signal 1 its lowest bit: SIGINT, 2, in the last digit.)
    while (!said.empty() && (said.back() == '\n' || said.back() == '\r' || said.back() == ' ' || said.back() == '\t')) said.remove_suffix(1);
    const size_t at = said.find_last_of(" \t\r\n");
    const std::string_view mask = at == std::string_view::npos ? said : said.substr(at + 1);
    if (mask.empty() || mask.find_first_not_of("0123456789abcdefABCDEF") != std::string_view::npos) return TclInterrupt::kUnknown;
    const char c = mask.back();
    const int digit = c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10;
    return digit & 2 ? TclInterrupt::kTakes : TclInterrupt::kEnds;
}

void TclFrames::cut(std::vector<TclEvent>* out) {
    if (at_ == kOutput) cur_.ok = false, cur_.result = "interrupted";
    if (cur_.result.ends_with('\n')) cur_.result.pop_back();  // (puts's own newline)
    if (cur_.output.ends_with('\n')) cur_.output.pop_back();
    out->push_back(std::move(cur_));
    cur_ = {};
    at_ = kOutside;
}

void TclFrames::line(std::string_view l, std::vector<TclEvent>* out) {
    char c = 0;
    u64 id = 0;
    std::string_view before;
    if (!mark_of(l, &c, &id, &before)) {
        if (at_ == kOutput) {
            cur_.output += std::string(l) + "\n";
            out->push_back({TclEvent::kLine, cur_.id, false, {}, {}, std::string(l)});  // (as it comes: a build's progress)
        }
        else if (at_ == kResult) cur_.result += std::string(l) + "\n";
        else out->push_back({TclEvent::kText, 0, false, {}, {}, std::string(l)});
        return;
    }
    // (a prompt before it: the program's own, said as text unless it is only that)
    if (const size_t t = before.find_first_not_of(" \t"); t != std::string_view::npos && !before.ends_with("% ") && !before.ends_with("%"))
        out->push_back({TclEvent::kText, 0, false, {}, {}, std::string(before)});
    switch (c) {
        case 'P': pid_ = id; break;
        case 'B':
            if (at_ != kOutside) cut(out);  // (the one before gave up its line, an interrupt's doing)
            cur_ = {};
            cur_.kind = TclEvent::kAnswer;
            cur_.id = id;
            at_ = kOutput;
            break;
        case 'R':
        case 'E':
            cur_.ok = c == 'R';
            cur_.id = id;
            at_ = kResult;
            break;
        case 'Z':
            if (at_ != kOutside && id == cur_.id) cut(out);  // (else it had ended: tcl_resync's)
            break;
    }
}

std::vector<std::string> tcl_list(std::string_view s) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i;
        if (i >= s.size()) break;
        std::string w;
        if (s[i] == '{') {
            int depth = 1;
            size_t j = i + 1;
            for (; j < s.size() && depth; ++j) {
                if (s[j] == '\\' && j + 1 < s.size()) {
                    w += s[j], w += s[++j];
                    continue;
                }
                if (s[j] == '{') ++depth;
                if (s[j] == '}' && --depth == 0) break;
                w += s[j];
            }
            i = j + 1;
        } else if (s[i] == '"') {
            size_t j = i + 1;
            for (; j < s.size() && s[j] != '"'; ++j) {
                if (s[j] == '\\' && j + 1 < s.size()) ++j;
                w += s[j];
            }
            i = j + 1;
        } else {
            for (; i < s.size() && s[i] != ' ' && s[i] != '\t' && s[i] != '\n' && s[i] != '\r'; ++i) {
                if (s[i] == '\\' && i + 1 < s.size()) ++i;
                w += s[i];
            }
        }
        out.push_back(std::move(w));
    }
    return out;
}

// ---------------------------------------------------------------- the program

struct TclSession::Link {
    std::function<void()> notify;
    pid_t pid = -1;
    std::shared_ptr<Remote> conn;
    RemoteProc proc;
    std::vector<std::string> argv;
    std::string remote_dir;
    int out = -1, err = -1;
    std::mutex write_mu;
    int in = -1;
    bool up = false;
    std::string pending;
    mutable std::mutex mu;
    std::deque<TclEvent> queue;
    std::string errors;  // (the last it wrote as errors)
    std::atomic<bool> ended{false}, stopping{false};
    std::atomic<u64> said_pid{0};
    std::jthread reader;

    bool start_remote(std::stop_token stop);
    void read_loop(std::stop_token stop);
    void send(const std::string& text);
    void end();
};

TclSession::~TclSession() { stop(); }

bool TclSession::start(const std::vector<std::string>& argv, const std::string& dir, std::function<void()> notify, std::string* err) {
    if (argv.empty()) return *err = "no program", false;
    auto l = std::make_shared<Link>();
    l->notify = std::move(notify);
    l->argv = argv;
    std::string host, there;
    if (split_remote(dir, &host, &there)) {
        l->remote_dir = dir;
    } else {
        ProcessSpec spec;
        spec.argv = argv;
        spec.cwd = dir;
        spec.in = spec.out = spec.err = Stdio::kPipe;
        spec.group = true;
        Process p;
        if (std::string why; !process_start(spec, &p, &why)) return *err = "cannot run " + argv[0] + ": " + why, false;
        l->pid = p.pid;
        l->in = p.in, l->out = p.out, l->err = p.err;
        l->up = true;
    }
    ::signal(SIGPIPE, SIG_IGN);
    Link* raw = l.get();
    l->reader = std::jthread([raw](std::stop_token stop) { raw->read_loop(stop); });
    link_ = std::move(l);
    link_->send(tcl_hello());
    return true;
}

bool TclSession::Link::start_remote(std::stop_token stop) {
    std::string host, there;
    split_remote(remote_dir, &host, &there);
    std::shared_ptr<Remote> c = Remote::get(host);
    bool ready = false;
    for (int waited = 0; !ready && waited < kRemoteWaitMs && !stop.stop_requested() && c->state() != Remote::kFailed; waited += 200) ready = c->wait_ready(200);
    auto failed = [&](const std::string& why) {
        std::lock_guard lock(mu);
        errors += why + "\n";
        return false;
    };
    if (stop.stop_requested()) return false;
    if (!ready) return failed(remote_error(remote_dir));
    RemoteProc p;
    p.keep = true;  // (what it has open outlives a dropped connection)
    std::string why;
    if (!c->spawn(argv, there, {}, &p, &why)) return failed("cannot start " + argv[0] + " there: " + why);
    {
        std::lock_guard lock(mu);
        conn = std::move(c);
        proc = p;
    }
    out = p.out, err = p.err;
    std::lock_guard lock(write_mu);
    in = p.in;
    up = true;
    for (size_t at = 0; at < pending.size();) {
        const ssize_t k = ::write(in, pending.data() + at, pending.size() - at);
        if (k > 0) at += static_cast<size_t>(k);
        else if (k < 0 && errno == EINTR) continue;
        else break;
    }
    pending.clear();
    return true;
}

void TclSession::Link::read_loop(std::stop_token stop) {
    auto finish = [&](bool lost) {
        ended = true;
        {
            std::lock_guard lock(mu);
            TclEvent e;
            e.kind = TclEvent::kEnded;
            e.text = lost ? "the connection went" : errors;
            if (!stopping) queue.push_back(std::move(e));
        }
        if (notify) notify();
    };
    if (!remote_dir.empty() && !start_remote(stop)) return finish(false);
    TclFrames frames;
    std::string text, etext;
    char buf[65536];
    pollfd fds[2] = {{out, POLLIN, 0}, {err, POLLIN, 0}};
    nfds_t watched = err >= 0 ? 2 : 1;
    while (!stop.stop_requested()) {
        const int r = ::poll(fds, watched, 1000);
        if (r < 0 && errno != EINTR) break;
        if (r <= 0) continue;
        std::vector<TclEvent> got;
        if (watched == 2 && fds[1].revents) {
            const ssize_t k = ::read(err, buf, sizeof buf);
            if (k <= 0) {
                watched = 1;
            } else {
                etext.append(buf, static_cast<size_t>(k));
                size_t at = 0;
                for (size_t nl; (nl = etext.find('\n', at)) != std::string::npos; at = nl + 1) {
                    std::string_view l = std::string_view(etext).substr(at, nl - at);
                    if (l.ends_with('\r')) l.remove_suffix(1);
                    got.push_back({TclEvent::kText, 0, false, {}, {}, std::string(l)});
                    std::lock_guard lock(mu);
                    errors = std::string(l);
                }
                etext.erase(0, at);
            }
        }
        if (fds[0].revents) {
            const ssize_t k = ::read(out, buf, sizeof buf);
            if (k == 0 || (k < 0 && errno != EINTR && errno != EAGAIN)) break;
            if (k > 0) {
                text.append(buf, static_cast<size_t>(k));
                size_t at = 0;
                for (size_t nl; (nl = text.find('\n', at)) != std::string::npos; at = nl + 1) {
                    std::string_view l = std::string_view(text).substr(at, nl - at);
                    if (l.ends_with('\r')) l.remove_suffix(1);
                    frames.line(l, &got);
                }
                text.erase(0, at);
                said_pid = frames.pid();
            }
        }
        if (!got.empty()) {
            {
                std::lock_guard lock(mu);
                for (TclEvent& e : got) queue.push_back(std::move(e));
            }
            if (notify) notify();
        }
    }
    bool lost = false;
    if (!remote_dir.empty() && !stopping) {
        std::shared_ptr<Remote> c;
        u32 id;
        {
            std::lock_guard lock(mu);
            c = conn, id = proc.id;
        }
        lost = c && id && c->wait(id, 2000) == -1;
    }
    finish(lost);
}

void TclSession::Link::send(const std::string& text) {
    std::lock_guard lock(write_mu);
    if (!up) {
        if (!ended) pending += text;
        return;
    }
    size_t at = 0;
    while (at < text.size() && in >= 0) {
        const ssize_t k = ::write(in, text.data() + at, text.size() - at);
        if (k > 0) at += static_cast<size_t>(k);
        else if (k < 0 && errno == EINTR) continue;
        else break;
    }
}

// Its input closed (a Tcl shell ends at the end of its input), then, if it lingers, killed; reaped.
void TclSession::Link::end() {
    {
        std::lock_guard lock(write_mu);
        if (in >= 0) ::close(in);
        in = -1;
        up = false;
    }
    if (pid > 0) {
        bool gone = false;
        for (int i = 0; i < 30 && !gone; ++i) {  // (3 s: Vivado writes its journal as it goes)
            gone = ::waitpid(pid, nullptr, WNOHANG) == pid;
            if (!gone) ::usleep(100'000);
        }
        if (!gone) {
            ::kill(-pid, SIGTERM);
            for (int i = 0; i < 10 && !gone; ++i) {
                gone = ::waitpid(pid, nullptr, WNOHANG) == pid;
                if (!gone) ::usleep(100'000);
            }
            if (!gone) ::kill(-pid, SIGKILL), ::waitpid(pid, nullptr, 0);
        }
    }
    reader.request_stop();
    if (reader.joinable()) reader.join();
    std::shared_ptr<Remote> c;
    u32 id;
    {
        std::lock_guard lock(mu);
        c = conn, id = proc.id;
    }
    if (c && id) {
        c->kill(id, SIGTERM);
        if (c->wait(id, 3000) == -2) c->kill(id, SIGKILL), c->wait(id, 3000);
    }
    if (out >= 0) ::close(out);
    if (err >= 0) ::close(err);
}

u64 TclSession::send(std::string_view command) {
    if (!link_) return 0;
    const u64 id = ++next_;
    link_->send(tcl_frame(id, command));
    return id;
}

bool TclSession::interrupt(u64 id) {
    if (!link_ || link_->ended) return false;
    std::shared_ptr<Remote> c;
    u32 proc = 0;
    {
        std::lock_guard lock(link_->mu);
        c = link_->conn, proc = link_->proc.id;
    }
    if (c && proc) c->kill(proc, SIGINT);
    else if (link_->pid > 0) signal_group(link_->pid, SIGINT, true);  // (once: true leaves out the second, to the program alone)
    else return false;
    link_->send(tcl_resync(id));
    return true;
}

u64 TclSession::pid() const { return link_ ? link_->said_pid.load() : 0; }

std::vector<TclEvent> TclSession::poll() {
    std::vector<TclEvent> out;
    if (!link_) return out;
    std::lock_guard lock(link_->mu);
    out.assign(std::make_move_iterator(link_->queue.begin()), std::make_move_iterator(link_->queue.end()));
    link_->queue.clear();
    return out;
}

bool TclSession::ended() const { return !link_ || link_->ended; }
bool TclSession::remote() const { return link_ && !link_->remote_dir.empty(); }

void TclSession::stop() {
    if (!link_) return;
    std::shared_ptr<Link> l = std::move(link_);
    l->stopping = true;
    std::thread([l] { l->end(); }).detach();
}

}  // namespace blit
