#include "termkeep.hpp"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/prctl.h>
#endif

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <thread>
#include <utility>

#include "keepwire.hpp"
#include "process.hpp"
#include "pty.hpp"
#include "threadstart.hpp"

namespace blit {

namespace {

// ---------------------------------------------------------------- what is said

// (keepwire.hpp's messages, of named fields.) Types and names are kept as
// they are for good: an updated blit joins keepers its older self started.
enum : u8 {
    // A blit's.
    kAsk = 'i',     // -> kIs
    kJoin = 'j',    // -> kJoined, kPast for each piece, kNow; or kNo
    kResize = 'r',  // cols, rows, wpx, hpx
    kBelongs = 's', // root, idle
    kEnd = 'e',     // hard
    kSeen = 'd',    // its end was seen: nothing more to keep
    // The keeper's.
    kIs = 'I',
    kJoined = 'J',  // (the terminal's descriptor and the output pipe's with it)
    kNo = 'N',      // why
    kPast = 'P',    // at, cols, rows, bytes
    kNow = 'L',     // (what comes next is by the pipe)
    kEnded = 'X',   // status
};
constexpr int kTidyMs = 60'000;      // the keeper looks at its socket's name, and whether it is idle, this often
constexpr u64 kKillNs = 700'000'000ull;  // one hung up on that has not ended by then is killed

u32 small(const KeepFields& f, std::string_view name) { return static_cast<u32>(std::clamp<i64>(keep_number(f, name), 0, 65535)); }

KeptInfo info_of(const KeepFields& f) {
    KeptInfo i;
    i.id = keep_field(f, "id"), i.command = keep_field(f, "command"), i.title = keep_field(f, "title"), i.cwd = keep_field(f, "cwd"), i.root = keep_field(f, "root");
    i.pid = keep_number(f, "pid"), i.keeper = keep_number(f, "keeper"), i.front = keep_number(f, "front"), i.started = keep_number(f, "started");
    i.ran_ms = static_cast<u64>(keep_number(f, "ran")), i.quiet_s = static_cast<u64>(keep_number(f, "quiet")), i.idle_s = static_cast<u64>(keep_number(f, "idle"));
    i.joined = keep_number(f, "joined") != 0, i.ended = keep_number(f, "ended") != 0;
    i.status = static_cast<int>(keep_number(f, "status"));
    return i;
}

}  // namespace

// ---------------------------------------------------------------- blit's side

std::string kept_dir() { return keep_dir("terminals"); }

std::vector<KeptInfo> kept_list(int ms) {
    std::vector<KeptInfo> all;
    keep_each(kept_dir(), kAsk, kIs, ms, [&](const std::string& id, const KeepFields& f) {
        all.push_back(info_of(f));
        all.back().id = id;
    });
    std::ranges::stable_sort(all, [](const KeptInfo& a, const KeptInfo& b) { return a.started != b.started ? a.started < b.started : a.keeper < b.keeper; });
    return all;
}

bool kept_end(const std::string& id) {
    if (!keep_good_id(id)) return false;
    const int fd = keep_reach(kept_dir() + "/" + id);
    if (fd < 0) return false;
    const bool said = keep_put(fd, keep_message(kEnd, {}));
    ::close(fd);
    return said;
}

std::string kept_start(const std::string& program, const KeepSpec& s, std::string* why) {
    const std::string dir = kept_dir();
    if (dir.empty()) return *why = "no folder for its socket", std::string();
    const std::string id = keep_new_id();
    ProcessSpec p;
    p.argv = {program, "--keep-terminal"};
    p.in = Stdio::kPipe, p.out = Stdio::kPipe;
    p.session = true;
    Process proc;
    if (!process_start(p, &proc, why)) return {};
    KeepFields f = {{"id", id}, {"socket", dir + "/" + id}, {"cwd", s.cwd}, {"cols", std::to_string(s.cols)}, {"rows", std::to_string(s.rows)},
                {"command", s.command}, {"title", s.title}, {"root", s.root}, {"idle", std::to_string(s.idle_s)}};
    for (const std::string& a : s.argv) f.emplace_back("arg", a);
    for (const std::string& e : s.env) f.emplace_back("env", e);
    std::string_view left;
    const std::string asked = keep_pack(f);
    for (left = asked; !left.empty();) {
        const ssize_t k = ::write(proc.in, left.data(), left.size());
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) break;
        left.remove_prefix(static_cast<size_t>(k));
    }
    ::close(proc.in);
    std::string said;
    process_read_all(proc.out, &said, process_now_ms() + 10'000);
    ::close(proc.out);
    const bool up = said == "ok\n";
    if (!up) process_kill(proc, SIGKILL);
    // (blit's child until blit goes: waited for by a thread nothing waits for.)
    thread_start([pid = proc.pid] { (void)process_wait(pid); }).detach();
    if (up) return id;
    while (!said.empty() && said.back() == '\n') said.pop_back();
    *why = said.empty() ? "its keeper did not start" : said;
    return {};
}

std::shared_ptr<KeptLink> KeptLink::join(const std::string& id, std::string* why) {
    std::shared_ptr<KeptLink> l(new KeptLink);
    l->fd_ = keep_good_id(id) ? keep_reach(kept_dir() + "/" + id) : -1;
    u8 type = 0;
    std::string body;
    std::vector<int> fds;
    const bool answered = l->fd_ >= 0 && keep_put(l->fd_, keep_message(kJoin, {})) && keep_take(l->fd_, 5000, &type, &body, &fds);
    if (fds.size() == 2) l->tty_ = fds[0], l->out_ = fds[1];
    else
        for (const int fd : fds) ::close(fd);
    const KeepFields f = keep_unpack(body);
    if (!answered || type != kJoined || l->out_ < 0) {
        *why = answered && type == kNo ? keep_field(f, "why") : "it has ended";
        if (l->tty_ >= 0) ::close(l->tty_);
        if (l->out_ >= 0) ::close(l->out_);
        return nullptr;
    }
    l->info_ = info_of(f);
    l->info_.id = id;
    l->root_ = l->info_.root, l->idle_s_ = l->info_.idle_s;
    return l;
}

KeptLink::~KeptLink() {
    if (fd_ >= 0) ::close(fd_);
}

bool KeptLink::past(KeptPiece* p) {
    u8 type = 0;
    std::string body;
    if (!keep_take(fd_, 5000, &type, &body) || type != kPast) return false;
    const KeepFields f = keep_unpack(body);
    p->at_ns = static_cast<u64>(keep_number(f, "at"));
    p->cols = small(f, "cols"), p->rows = small(f, "rows");
    p->bytes = keep_field(f, "bytes");
    return true;
}

void KeptLink::say(u8 type, std::string_view body) {
    std::lock_guard lock(mu_);
    (void)keep_put(fd_, keep_message(type, body));
}

void KeptLink::resize(u32 cols, u32 rows, u32 width_px, u32 height_px) {
    say(kResize, keep_pack({{"cols", std::to_string(cols)}, {"rows", std::to_string(rows)}, {"wpx", std::to_string(width_px)}, {"hpx", std::to_string(height_px)}}));
}

void KeptLink::belongs(const std::string& root, u64 idle_s) {
    if (root == root_ && idle_s == idle_s_) return;
    root_ = root, idle_s_ = idle_s;
    say(kBelongs, keep_pack({{"root", root}, {"idle", std::to_string(idle_s)}}));
}

void KeptLink::end(bool hard) { say(kEnd, keep_pack({{"hard", hard ? "1" : "0"}})); }

int KeptLink::wait_end(std::stop_token stop) {
    for (;;) {
        u8 type = 0;
        std::string body;
        if (keep_take(fd_, 1000, &type, &body, nullptr, stop)) {
            if (type != kEnded) continue;
            const int status = static_cast<int>(keep_number(keep_unpack(body), "status"));
            say(kSeen, {});
            return status;
        }
        if (stop.stop_requested()) return -2;
        // (Nothing said for a while, its program closed its terminal and
        // runs on; or the keeper has gone.)
        char c;
        if (const ssize_t k = ::recv(fd_, &c, 1, MSG_PEEK | MSG_DONTWAIT); k == 0 || (k < 0 && !would_block(errno) && errno != EINTR)) return -1;
    }
}

// ---------------------------------------------------------------- the keeper

namespace {

int signal_pipe[2] = {-1, -1};
extern "C" void on_signal(int sig) {
    const int was = errno;
    const char c = sig == SIGCHLD ? 'c' : 't';
    (void)!::write(signal_pipe[1], &c, 1);
    errno = was;
}

struct Keeper {
    std::string id, command, title, cwd, root;
    u64 idle_ns = 0;
    Pty pty;
    KeptOutput output{80, 24};
    u32 cols = 80, rows = 24;
    KeepListener socket;
    bool open = true;                      // the program's terminal has more to come
    bool exited = false, ending = false, killed = false, seen = false;
    int status = 0;
    u64 began = 0, over = 0, last = 0, kill_at = 0;
    i64 started = 0;

    struct Conn {
        KeepConn to;
        bool joined = false, told = false;  // (told: how it ended)
    };
    std::vector<Conn> conns;
    int pipe = -1;        // to the blit that has it (-1: none has, or all has been written)
    std::string pending;  // what the pipe had no room for yet: nothing more is read meanwhile
    size_t pending_at = 0;

    Conn* joined() {
        for (Conn& c : conns)
            if (c.joined) return &c;
        return nullptr;
    }

    bool lost = false;  // (nor can it be: no blit can reach it again)

    i64 front() const {
        if (exited || !open || !command.empty()) return 0;
        const pid_t p = ::tcgetpgrp(pty.fd);
        return p > 0 && p != pty.pid ? p : 0;
    }

    std::string is() {
        const u64 now = now_ns();
        return keep_pack({{"id", id}, {"command", command}, {"title", title}, {"cwd", cwd}, {"root", root}, {"pid", std::to_string(pty.pid)},
                     {"keeper", std::to_string(::getpid())}, {"front", std::to_string(front())}, {"started", std::to_string(started)},
                     {"ran", std::to_string(((exited ? over : now) - began) / 1'000'000)}, {"quiet", std::to_string((now - last) / 1'000'000'000)},
                     {"idle", std::to_string(idle_ns / 1'000'000'000)}, {"joined", joined() ? "1" : "0"}, {"ended", exited ? "1" : "0"},
                     {"status", std::to_string(status)}});
    }

    static void say(Conn& c, u8 type, std::string_view body) { c.to.say(type, body); }

    void join(Conn& c) {
        if (joined()) return say(c, kNo, keep_pack({{"why", "another blit window has it"}}));
        int ends[2];
        if (!pipe_cloexec(ends)) return say(c, kNo, keep_pack({{"why", std::strerror(errno)}}));
        keep_not_waiting(ends[0]), keep_not_waiting(ends[1]);
        // (The descriptors go with the first of the answer, by itself: nothing else is said to it yet.)
        const std::string first = keep_message(kJoined, is());
        iovec v{const_cast<char*>(first.data()), first.size()};
        alignas(cmsghdr) char room[CMSG_SPACE(2 * sizeof(int))] = {};
        msghdr m{};
        m.msg_iov = &v, m.msg_iovlen = 1;
        m.msg_control = room, m.msg_controllen = sizeof room;
        cmsghdr* h = CMSG_FIRSTHDR(&m);
        h->cmsg_level = SOL_SOCKET, h->cmsg_type = SCM_RIGHTS, h->cmsg_len = CMSG_LEN(2 * sizeof(int));
        const int fds[2] = {pty.fd, ends[0]};
        std::memcpy(CMSG_DATA(h), fds, sizeof fds);
        const ssize_t k = ::sendmsg(c.to.fd, &m, 0);
        ::close(ends[0]);
        if (k <= 0) {
            ::close(ends[1]);
            return say(c, kNo, keep_pack({{"why", "it could not hand its terminal over"}}));
        }
        c.to.out += first.substr(static_cast<size_t>(k));
        c.joined = true;
        pipe = ends[1];
        pending.clear(), pending_at = 0;
        for (const KeptPiece& p : output.all())
            say(c, kPast, keep_pack({{"at", std::to_string(p.at_ns)}, {"cols", std::to_string(p.cols)}, {"rows", std::to_string(p.rows)}, {"bytes", p.bytes}}));
        say(c, kNow, {});
    }

    void end(bool hard) {
        if (exited) {  // (nothing to end: only what it left to be seen)
            seen = true;
            return;
        }
        if (!ending) ending = true, kill_at = now_ns() + kKillNs;
        if (hard) kill_at = now_ns();
        else signal_group(pty.pid, SIGHUP, false, open ? pty.fd : -1);
    }

    void heard(Conn& c, u8 type, std::string_view body) {
        const KeepFields f = keep_unpack(body);
        switch (type) {
            case kAsk: say(c, kIs, is()); break;
            case kJoin: join(c); break;
            case kResize: {
                const u32 w = small(f, "cols"), h = small(f, "rows");
                if (!w || !h || !open) break;
                if (w != cols || h != rows) output.resized(cols = w, rows = h, now_ns());
                pty_resize(pty.fd, h, w, small(f, "wpx"), small(f, "hpx"));
                break;
            }
            case kBelongs: root = keep_field(f, "root"), idle_ns = static_cast<u64>(std::max<i64>(keep_number(f, "idle"), 0)) * 1'000'000'000ull; break;
            case kEnd: end(keep_number(f, "hard") != 0); break;
            case kSeen: seen = true; break;
            default: break;  // (a later blit's)
        }
    }

    void pass_on() {
        while (pipe >= 0 && pending_at < pending.size()) {
            const ssize_t k = ::write(pipe, pending.data() + pending_at, pending.size() - pending_at);
            if (k > 0) {
                pending_at += static_cast<size_t>(k);
            } else if (k < 0 && errno == EINTR) {
                continue;
            } else if (k < 0 && would_block(errno)) {
                return;
            } else {  // (it has gone: its socket says so next)
                ::close(pipe);
                pipe = -1;
            }
        }
        pending.clear(), pending_at = 0;
    }

    void read_program() {
        char buf[65536];
        const ssize_t k = ::read(pty.fd, buf, sizeof buf);
        if (k > 0) {
            last = now_ns();
            const std::string_view got(buf, static_cast<size_t>(k));
            output.wrote(got, last);
            if (pipe >= 0) pending.assign(got), pending_at = 0, pass_on();
        } else if (k == 0 || (errno != EINTR && !would_block(errno))) {
            open = false;
        }
    }

    void reap() {
        int st = 0;
        if (exited || ::waitpid(pty.pid, &st, WNOHANG) != pty.pid) return;
        exited = true;
        status = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + (WIFSIGNALED(st) ? WTERMSIG(st) : 0);
        over = now_ns();
    }

    int run() {
        for (;;) {
            const u64 now = now_ns();
            if (ending && !exited && !killed && now >= kill_at) killed = true, signal_group(pty.pid, SIGKILL, false, open ? pty.fd : -1);
            // (Killed: what it started may hold its terminal open yet.)
            if (exited && killed) open = false;
            const bool done = exited && !open && pending_at >= pending.size();
            Conn* const blit = joined();
            if (done && blit && !blit->told) {
                if (pipe >= 0) ::close(pipe), pipe = -1;
                say(*blit, kEnded, keep_pack({{"status", std::to_string(status)}}));
                blit->told = true;
            }
            if (done && (seen || (!blit && (ending || (command.empty() && status == 0))))) return 0;
            const bool idle = !blit && !ending && (idle_ns || lost) && (exited || (command.empty() && !front()));
            if (idle && (lost || now - last >= idle_ns)) {
                if (exited) return 0;
                end(false);
                continue;
            }

            std::vector<pollfd> p;
            p.push_back({signal_pipe[0], POLLIN, 0});
            p.push_back({socket.fd, POLLIN, 0});
            p.push_back({open && pending.empty() ? pty.fd : -1, POLLIN, 0});
            p.push_back({pipe, static_cast<short>(pending.empty() ? 0 : POLLOUT), 0});
            const size_t n = conns.size();
            for (const Conn& c : conns) p.push_back({c.to.fd, static_cast<short>(POLLIN | (c.to.out.empty() ? 0 : POLLOUT)), 0});
            i64 wait = kTidyMs;
            if (ending && !exited && !killed) wait = std::min<i64>(wait, static_cast<i64>((kill_at - std::min(kill_at, now)) / 1'000'000) + 1);
            if (idle && idle_ns) wait = std::min<i64>(wait, static_cast<i64>((idle_ns - (now - last)) / 1'000'000) + 1);
            const int r = ::poll(p.data(), static_cast<nfds_t>(p.size()), static_cast<int>(wait));
            if (r < 0 && errno != EINTR) return 1;
            if (r == 0) lost = !socket.look();
            if (r > 0 && p[0].revents) {
                char what[64];
                const ssize_t k = ::read(signal_pipe[0], what, sizeof what);
                for (ssize_t i = 0; i < k; ++i)
                    if (what[i] == 't') end(false);
            }
            reap();
            if (r <= 0) continue;
            if (p[3].revents & (POLLERR | POLLNVAL)) ::close(pipe), pipe = -1;  // (its blit reads no more: its socket says so next)
            if (p[3].revents) pass_on();
            if (p[2].revents) read_program();
            for (size_t i = n; i-- > 0;) {
                Conn& c = conns[i];
                const short got = p[4 + i].revents;
                bool there = true;
                if (got & (POLLIN | POLLHUP | POLLERR)) there = c.to.take([&](u8 type, std::string_view body) { heard(c, type, body); });
                if (there) there = c.to.give();
                if (there) continue;
                if (c.joined) {  // (its blit has gone, however it went: the program goes on)
                    if (pipe >= 0) ::close(pipe), pipe = -1;
                    pending.clear(), pending_at = 0;
                    last = now_ns();
                }
                ::close(c.to.fd);
                conns.erase(conns.begin() + static_cast<std::ptrdiff_t>(i));
            }
            if (p[1].revents & POLLIN) {
                if (const int fd = socket.accept(); fd >= 0) conns.push_back({{fd, {}, {}, 0}});
            }
        }
    }
};

}  // namespace

int keep_terminal_main() {
    std::string asked;
    process_read_all(0, &asked, process_now_ms() + 10'000);
    const KeepFields f = keep_unpack(asked);
    auto k = std::make_unique<Keeper>();
    k->id = keep_field(f, "id"), k->socket.path = keep_field(f, "socket"), k->command = keep_field(f, "command"), k->title = keep_field(f, "title");
    k->cwd = keep_field(f, "cwd"), k->root = keep_field(f, "root");
    k->idle_ns = static_cast<u64>(std::max<i64>(keep_number(f, "idle"), 0)) * 1'000'000'000ull;
    k->cols = std::max(small(f, "cols"), 1u), k->rows = std::max(small(f, "rows"), 1u);
    std::vector<std::string> argv, env;
    for (const auto& [name, value] : f) {
        if (name == "arg") argv.push_back(value);
        if (name == "env") env.push_back(value);
    }
    auto no = [&](const std::string& why) {
        std::printf("%s\n", why.c_str());
        k->socket.remove();
        return 1;
    };
    if (!keep_good_id(k->id) || argv.empty()) return no("blit --keep-terminal is started by blit, which says what to run");
    if (!pipe_cloexec(signal_pipe)) return no(std::strerror(errno));
    keep_not_waiting(signal_pipe[0]), keep_not_waiting(signal_pipe[1]);
    struct sigaction sa{};
    sa.sa_handler = on_signal;
    sa.sa_flags = SA_RESTART;
    for (const int sig : {SIGCHLD, SIGTERM, SIGINT}) ::sigaction(sig, &sa, nullptr);
    ::signal(SIGPIPE, SIG_IGN);
    ::signal(SIGHUP, SIG_IGN);
#if defined(__linux__)
    ::prctl(PR_SET_NAME, "blit-terminal", 0, 0, 0);
#endif
    if (!k->socket.listen()) return no(std::string("cannot make its socket: ") + std::strerror(errno));
    k->output = KeptOutput(k->cols, k->rows);
    std::string err;
    k->began = k->last = now_ns();
    k->started = static_cast<i64>(std::time(nullptr));
    if (!pty_spawn(argv, k->cwd, env, k->rows, k->cols, &k->pty, &err)) return no(err);
    std::printf("ok\n");
    std::fflush(stdout);
    if (const int null = ::open("/dev/null", O_RDWR); null >= 0) {
        for (const int fd : {0, 1, 2}) ::dup2(null, fd);
        if (null > 2) ::close(null);
    }
    (void)!::chdir("/");  // (no folder held)
    const int r = k->run();
    k->socket.remove();
    return r;
}

}  // namespace blit
