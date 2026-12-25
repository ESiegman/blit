#include "termkeep.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/prctl.h>
#endif

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <thread>
#include <utility>

#include "process.hpp"
#include "pty.hpp"

namespace blit {

namespace {

// ---------------------------------------------------------------- what is said

// A message is its length (of what follows its type), its type, and what it
// says: named fields, each a name and a value by their lengths. Types and
// names are kept as they are for good: an updated blit joins keepers its
// older self started.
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
constexpr size_t kMost = 64u << 20;  // (no message is this long: what says so is not a keeper's)
constexpr int kTidyMs = 60'000;      // the keeper looks at its socket's name, and whether it is idle, this often
constexpr u64 kKillNs = 700'000'000ull;  // one hung up on that has not ended by then is killed

using Fields = std::vector<std::pair<std::string, std::string>>;

void put_len(std::string* to, size_t n) {
    for (int k = 0; k < 4; ++k) to->push_back(static_cast<char>((n >> (8 * k)) & 255));
}
size_t get_len(const char* p) {
    size_t n = 0;
    for (int k = 0; k < 4; ++k) n |= static_cast<size_t>(static_cast<unsigned char>(p[k])) << (8 * k);
    return n;
}

std::string pack(const Fields& f) {
    std::string s;
    for (const auto& [name, value] : f) put_len(&s, name.size()), put_len(&s, value.size()), s += name, s += value;
    return s;
}
Fields unpack(std::string_view s) {
    Fields f;
    while (s.size() >= 8) {
        const size_t a = get_len(s.data()), b = get_len(s.data() + 4);
        s.remove_prefix(8);
        if (a > s.size() || b > s.size() - a) break;
        f.emplace_back(s.substr(0, a), s.substr(a, b));
        s.remove_prefix(a + b);
    }
    return f;
}
std::string field(const Fields& f, std::string_view name) {
    for (const auto& [n, v] : f)
        if (n == name) return v;
    return {};
}
i64 number(const Fields& f, std::string_view name) {
    const std::string v = field(f, name);
    i64 n = 0;
    std::from_chars(v.data(), v.data() + v.size(), n);
    return n;
}
u32 small(const Fields& f, std::string_view name) { return static_cast<u32>(std::clamp<i64>(number(f, name), 0, 65535)); }

std::string message(u8 type, std::string_view body) {
    std::string s;
    s.reserve(body.size() + 5);
    put_len(&s, body.size());
    s.push_back(static_cast<char>(type));
    s += body;
    return s;
}

KeptInfo info_of(const Fields& f) {
    KeptInfo i;
    i.id = field(f, "id"), i.command = field(f, "command"), i.title = field(f, "title"), i.cwd = field(f, "cwd"), i.root = field(f, "root");
    i.pid = number(f, "pid"), i.keeper = number(f, "keeper"), i.front = number(f, "front"), i.started = number(f, "started");
    i.ran_ms = static_cast<u64>(number(f, "ran")), i.quiet_s = static_cast<u64>(number(f, "quiet")), i.idle_s = static_cast<u64>(number(f, "idle"));
    i.joined = number(f, "joined") != 0, i.ended = number(f, "ended") != 0;
    i.status = static_cast<int>(number(f, "status"));
    return i;
}

// ---------------------------------------------------------------- its socket

void not_waiting(int fd) { ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK); }
void own(int fd) { ::fcntl(fd, F_SETFD, FD_CLOEXEC); }

bool private_dir(const std::string& dir) {
    ::mkdir(dir.c_str(), 0700);
    struct stat st;
    if (::lstat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != ::getuid()) return false;
    return (st.st_mode & 077) == 0 || ::chmod(dir.c_str(), 0700) == 0;
}

int socket_for(const std::string& path, sockaddr_un* a) {
    std::memset(a, 0, sizeof *a);
    a->sun_family = AF_UNIX;
    if (path.empty() || path.size() >= sizeof a->sun_path) return -1;
    std::memcpy(a->sun_path, path.c_str(), path.size() + 1);
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    own(fd);
#if defined(SO_NOSIGPIPE)
    int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
    return fd;
}

// Everything written (a socket's buffer full is waited for, a few seconds), or false.
bool put_all(int fd, std::string_view s) {
    while (!s.empty()) {
#if defined(MSG_NOSIGNAL)
        const ssize_t k = ::send(fd, s.data(), s.size(), MSG_NOSIGNAL);
#else
        const ssize_t k = ::send(fd, s.data(), s.size(), 0);
#endif
        if (k > 0) {
            s.remove_prefix(static_cast<size_t>(k));
        } else if (k < 0 && errno == EINTR) {
            continue;
        } else if (k < 0 && would_block(errno)) {
            pollfd p{fd, POLLOUT, 0};
            if (::poll(&p, 1, 3000) <= 0) return false;
        } else {
            return false;
        }
    }
    return true;
}

// The next message, waited for until `ms` go by with nothing more of it, or
// `stop`; the descriptors that came with it.
bool take_message(int fd, int ms, u8* type, std::string* body, std::vector<int>* fds = nullptr, std::stop_token stop = {}) {
    char head[5];
    size_t had = 0;
    size_t want = sizeof head;
    body->clear();
    for (int left = ms;;) {
        if (stop.stop_requested()) return false;
        pollfd p{fd, POLLIN, 0};
        const int slice = std::min(left, 100);
        const int r = ::poll(&p, 1, slice);
        if (r < 0 && errno != EINTR) return false;
        if (r <= 0) {
            if (r == 0 && (left -= slice) <= 0) return false;
            continue;
        }
        const bool in_head = had < sizeof head;
        iovec v{in_head ? head + had : body->data() + (had - sizeof head), want - had};
        alignas(cmsghdr) char room[CMSG_SPACE(4 * sizeof(int))];
        msghdr m{};
        m.msg_iov = &v, m.msg_iovlen = 1;
        m.msg_control = room, m.msg_controllen = sizeof room;
        const ssize_t k = ::recvmsg(fd, &m, 0);
        if (k < 0 && (errno == EINTR || would_block(errno))) continue;
        if (k <= 0) return false;
        for (cmsghdr* c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c)) {
            if (c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS) continue;
            const size_t n = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
            for (size_t i = 0; i < n; ++i) {
                int got;
                std::memcpy(&got, CMSG_DATA(c) + i * sizeof(int), sizeof got);
                own(got);
                if (fds) fds->push_back(got);
                else ::close(got);
            }
        }
        left = ms;
        had += static_cast<size_t>(k);
        if (had < want) continue;
        if (in_head) {
            const size_t n = get_len(head);
            if (n > kMost) return false;
            *type = static_cast<u8>(head[4]);
            body->resize(n);
            want += n;
            if (n) continue;
        }
        return true;
    }
}

int reach(const std::string& path, bool* gone = nullptr) {
    sockaddr_un a;
    const int fd = socket_for(path, &a);
    if (fd < 0) return -1;
    if (::connect(fd, reinterpret_cast<const sockaddr*>(&a), sizeof a) == 0) return fd;
    if (gone) *gone = errno == ECONNREFUSED;
    ::close(fd);
    return -1;
}

bool good_id(std::string_view id) {
    return !id.empty() && id.size() <= 32 && std::ranges::all_of(id, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

}  // namespace

// ---------------------------------------------------------------- blit's side

// Beside blit's agent's socket, not in a folder the system empties at the
// end of a login (XDG_RUNTIME_DIR), which these outlive. A blit with a state
// folder of its own (the tests') has its kept terminals apart too: in it, or,
// where that is too long for a socket's name (104 bytes on a Mac), in $TMPDIR.
// (BLIT_AGENT_RUN: the agent's folder itself, where the tests put it.)
std::string kept_dir() {
    const char* const run = std::getenv("BLIT_AGENT_RUN");
    const std::string mine = run && *run ? std::string(run) : "/tmp/blit-" + std::to_string(static_cast<unsigned>(::getuid()));
    std::string dir = mine + "/terminals";
    if (const char* own_state = std::getenv("BLIT_STATE_DIR"); own_state && *own_state) {
        dir = std::string(own_state) + "/terminals";
        if (dir.size() + 18 < sizeof(sockaddr_un{}.sun_path)) {
            ::mkdir(own_state, 0700);
            return private_dir(dir) ? dir : std::string();
        }
        u32 h = 2166136261u;
        for (const char c : dir) h = (h ^ static_cast<unsigned char>(c)) * 16777619u;
        char name[32];
        std::snprintf(name, sizeof name, "/terminals-%08x", h);
        if (const char* tmp = std::getenv("TMPDIR"); tmp && *tmp == '/') {
            dir = std::string(tmp) + name;
            if (dir.size() + 18 < sizeof(sockaddr_un{}.sun_path)) return private_dir(dir) ? dir : std::string();
        }
        dir = mine + name;
    }
    return private_dir(mine) && private_dir(dir) ? dir : std::string();
}

std::vector<KeptInfo> kept_list(int ms) {
    std::vector<KeptInfo> all;
    const std::string dir = kept_dir();
    if (dir.empty()) return all;
    std::vector<std::string> names;
    if (DIR* d = ::opendir(dir.c_str())) {
        while (const dirent* e = ::readdir(d))
            if (good_id(e->d_name)) names.emplace_back(e->d_name);
        ::closedir(d);
    }
    for (const std::string& id : names) {
        bool gone = false;
        const int fd = reach(dir + "/" + id, &gone);
        if (gone) ::unlink((dir + "/" + id).c_str());
        if (fd < 0) continue;
        u8 type = 0;
        std::string body;
        if (put_all(fd, message(kAsk, {})) && take_message(fd, ms, &type, &body) && type == kIs) {
            all.push_back(info_of(unpack(body)));
            all.back().id = id;
        }
        ::close(fd);
    }
    std::ranges::stable_sort(all, [](const KeptInfo& a, const KeptInfo& b) { return a.started != b.started ? a.started < b.started : a.keeper < b.keeper; });
    return all;
}

bool kept_end(const std::string& id) {
    if (!good_id(id)) return false;
    const int fd = reach(kept_dir() + "/" + id);
    if (fd < 0) return false;
    const bool said = put_all(fd, message(kEnd, {}));
    ::close(fd);
    return said;
}

std::string kept_start(const std::string& program, const KeepSpec& s, std::string* why) {
    const std::string dir = kept_dir();
    if (dir.empty()) return *why = "no folder for its socket", std::string();
    static std::atomic<u32> count{0};
    char id[32];
    std::snprintf(id, sizeof id, "%08x%06x%02x", static_cast<u32>(std::time(nullptr)), static_cast<u32>(::getpid()) & 0xFFFFFFu, count++ & 255u);
    ProcessSpec p;
    p.argv = {program, "--keep-terminal"};
    p.in = Stdio::kPipe, p.out = Stdio::kPipe;
    p.session = true;
    Process proc;
    if (!process_start(p, &proc, why)) return {};
    Fields f = {{"id", id}, {"socket", dir + "/" + id}, {"cwd", s.cwd}, {"cols", std::to_string(s.cols)}, {"rows", std::to_string(s.rows)},
                {"command", s.command}, {"title", s.title}, {"root", s.root}, {"idle", std::to_string(s.idle_s)}};
    for (const std::string& a : s.argv) f.emplace_back("arg", a);
    for (const std::string& e : s.env) f.emplace_back("env", e);
    std::string_view left;
    const std::string asked = pack(f);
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
    std::thread([pid = proc.pid] { (void)process_wait(pid); }).detach();
    if (up) return id;
    while (!said.empty() && said.back() == '\n') said.pop_back();
    *why = said.empty() ? "its keeper did not start" : said;
    return {};
}

std::shared_ptr<KeptLink> KeptLink::join(const std::string& id, std::string* why) {
    std::shared_ptr<KeptLink> l(new KeptLink);
    l->fd_ = good_id(id) ? reach(kept_dir() + "/" + id) : -1;
    u8 type = 0;
    std::string body;
    std::vector<int> fds;
    const bool answered = l->fd_ >= 0 && put_all(l->fd_, message(kJoin, {})) && take_message(l->fd_, 5000, &type, &body, &fds);
    if (fds.size() == 2) l->tty_ = fds[0], l->out_ = fds[1];
    else
        for (const int fd : fds) ::close(fd);
    const Fields f = unpack(body);
    if (!answered || type != kJoined || l->out_ < 0) {
        *why = answered && type == kNo ? field(f, "why") : "it has ended";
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
    if (!take_message(fd_, 5000, &type, &body) || type != kPast) return false;
    const Fields f = unpack(body);
    p->at_ns = static_cast<u64>(number(f, "at"));
    p->cols = small(f, "cols"), p->rows = small(f, "rows");
    p->bytes = field(f, "bytes");
    return true;
}

void KeptLink::say(u8 type, std::string_view body) {
    std::lock_guard lock(mu_);
    (void)put_all(fd_, message(type, body));
}

void KeptLink::resize(u32 cols, u32 rows, u32 width_px, u32 height_px) {
    say(kResize, pack({{"cols", std::to_string(cols)}, {"rows", std::to_string(rows)}, {"wpx", std::to_string(width_px)}, {"hpx", std::to_string(height_px)}}));
}

void KeptLink::belongs(const std::string& root, u64 idle_s) {
    if (root == root_ && idle_s == idle_s_) return;
    root_ = root, idle_s_ = idle_s;
    say(kBelongs, pack({{"root", root}, {"idle", std::to_string(idle_s)}}));
}

void KeptLink::end(bool hard) { say(kEnd, pack({{"hard", hard ? "1" : "0"}})); }

int KeptLink::wait_end(std::stop_token stop) {
    for (;;) {
        u8 type = 0;
        std::string body;
        if (take_message(fd_, 1000, &type, &body, nullptr, stop)) {
            if (type != kEnded) continue;
            const int status = static_cast<int>(number(unpack(body), "status"));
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
    std::string id, path, command, title, cwd, root;
    u64 idle_ns = 0;
    Pty pty;
    KeptOutput output{80, 24};
    u32 cols = 80, rows = 24;
    int listening = -1;
    ino_t named = 0;  // (the socket's file, as this keeper made it)
    bool open = true;                      // the program's terminal has more to come
    bool exited = false, ending = false, killed = false, seen = false;
    int status = 0;
    u64 began = 0, over = 0, last = 0, kill_at = 0;
    i64 started = 0;

    struct Conn {
        int fd;
        std::string in, out;
        size_t out_at = 0;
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

    bool listen_here() {
        sockaddr_un a;
        const int fd = socket_for(path, &a);
        if (fd < 0) return false;
        const mode_t was = ::umask(077);
        const bool ok = ::bind(fd, reinterpret_cast<const sockaddr*>(&a), sizeof a) == 0 && ::listen(fd, 8) == 0;
        ::umask(was);
        struct stat st;
        if (!ok || ::stat(path.c_str(), &st) != 0) return ::close(fd), false;
        not_waiting(fd);
        if (listening >= 0) ::close(listening);
        listening = fd;
        named = st.st_ino;
        return true;
    }
    // Its name taken away (a /tmp swept clean): made again.
    void look_at_name() {
        struct stat st;
        if (::stat(path.c_str(), &st) == 0 && st.st_ino == named) return;
        if (const size_t slash = path.rfind('/'); slash != std::string::npos) {
            const std::string dir = path.substr(0, slash);
            (void)private_dir(dir.substr(0, dir.rfind('/')));
            (void)private_dir(dir);
        }
        lost = !listen_here();
    }
    bool lost = false;  // (nor can it be: no blit can reach it again)

    i64 front() const {
        if (exited || !open || !command.empty()) return 0;
        const pid_t p = ::tcgetpgrp(pty.fd);
        return p > 0 && p != pty.pid ? p : 0;
    }

    std::string is() {
        const u64 now = now_ns();
        return pack({{"id", id}, {"command", command}, {"title", title}, {"cwd", cwd}, {"root", root}, {"pid", std::to_string(pty.pid)},
                     {"keeper", std::to_string(::getpid())}, {"front", std::to_string(front())}, {"started", std::to_string(started)},
                     {"ran", std::to_string(((exited ? over : now) - began) / 1'000'000)}, {"quiet", std::to_string((now - last) / 1'000'000'000)},
                     {"idle", std::to_string(idle_ns / 1'000'000'000)}, {"joined", joined() ? "1" : "0"}, {"ended", exited ? "1" : "0"},
                     {"status", std::to_string(status)}});
    }

    static void say(Conn& c, u8 type, std::string_view body) { c.out += message(type, body); }

    void join(Conn& c) {
        if (joined()) return say(c, kNo, pack({{"why", "another blit window has it"}}));
        int ends[2];
        if (!pipe_cloexec(ends)) return say(c, kNo, pack({{"why", std::strerror(errno)}}));
        not_waiting(ends[0]), not_waiting(ends[1]);
        // (The descriptors go with the first of the answer, by itself: nothing else is said to it yet.)
        const std::string first = message(kJoined, is());
        iovec v{const_cast<char*>(first.data()), first.size()};
        alignas(cmsghdr) char room[CMSG_SPACE(2 * sizeof(int))] = {};
        msghdr m{};
        m.msg_iov = &v, m.msg_iovlen = 1;
        m.msg_control = room, m.msg_controllen = sizeof room;
        cmsghdr* h = CMSG_FIRSTHDR(&m);
        h->cmsg_level = SOL_SOCKET, h->cmsg_type = SCM_RIGHTS, h->cmsg_len = CMSG_LEN(2 * sizeof(int));
        const int fds[2] = {pty.fd, ends[0]};
        std::memcpy(CMSG_DATA(h), fds, sizeof fds);
        const ssize_t k = ::sendmsg(c.fd, &m, 0);
        ::close(ends[0]);
        if (k <= 0) {
            ::close(ends[1]);
            return say(c, kNo, pack({{"why", "it could not hand its terminal over"}}));
        }
        c.out += first.substr(static_cast<size_t>(k));
        c.joined = true;
        pipe = ends[1];
        pending.clear(), pending_at = 0;
        for (const KeptPiece& p : output.all())
            say(c, kPast, pack({{"at", std::to_string(p.at_ns)}, {"cols", std::to_string(p.cols)}, {"rows", std::to_string(p.rows)}, {"bytes", p.bytes}}));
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
        const Fields f = unpack(body);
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
            case kBelongs: root = field(f, "root"), idle_ns = static_cast<u64>(std::max<i64>(number(f, "idle"), 0)) * 1'000'000'000ull; break;
            case kEnd: end(number(f, "hard") != 0); break;
            case kSeen: seen = true; break;
            default: break;  // (a later blit's)
        }
    }

    // What came from a blit; false once it has gone.
    bool take(Conn& c) {
        char buf[16384];
        for (;;) {
            const ssize_t k = ::read(c.fd, buf, sizeof buf);
            if (k < 0 && errno == EINTR) continue;
            if (k < 0 && would_block(errno)) return true;
            if (k <= 0) return false;
            c.in.append(buf, static_cast<size_t>(k));
            while (c.in.size() >= 5) {
                const size_t n = get_len(c.in.data());
                if (n > kMost) return false;
                if (c.in.size() < 5 + n) break;
                const std::string body = c.in.substr(5, n);
                const u8 type = static_cast<u8>(c.in[4]);
                c.in.erase(0, 5 + n);
                heard(c, type, body);
            }
        }
    }
    static bool give(Conn& c) {
        while (c.out_at < c.out.size()) {
#if defined(MSG_NOSIGNAL)
            const ssize_t k = ::send(c.fd, c.out.data() + c.out_at, c.out.size() - c.out_at, MSG_NOSIGNAL);
#else
            const ssize_t k = ::send(c.fd, c.out.data() + c.out_at, c.out.size() - c.out_at, 0);
#endif
            if (k > 0) c.out_at += static_cast<size_t>(k);
            else if (k < 0 && errno == EINTR) continue;
            else return k < 0 && would_block(errno);
        }
        c.out = std::string(), c.out_at = 0;
        return true;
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
                say(*blit, kEnded, pack({{"status", std::to_string(status)}}));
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
            p.push_back({listening, POLLIN, 0});
            p.push_back({open && pending.empty() ? pty.fd : -1, POLLIN, 0});
            p.push_back({pipe, static_cast<short>(pending.empty() ? 0 : POLLOUT), 0});
            const size_t n = conns.size();
            for (const Conn& c : conns) p.push_back({c.fd, static_cast<short>(POLLIN | (c.out.empty() ? 0 : POLLOUT)), 0});
            i64 wait = kTidyMs;
            if (ending && !exited && !killed) wait = std::min<i64>(wait, static_cast<i64>((kill_at - std::min(kill_at, now)) / 1'000'000) + 1);
            if (idle && idle_ns) wait = std::min<i64>(wait, static_cast<i64>((idle_ns - (now - last)) / 1'000'000) + 1);
            const int r = ::poll(p.data(), static_cast<nfds_t>(p.size()), static_cast<int>(wait));
            if (r < 0 && errno != EINTR) return 1;
            if (r == 0) look_at_name();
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
                if (got & (POLLIN | POLLHUP | POLLERR)) there = take(c);
                if (there) there = give(c);
                if (there) continue;
                if (c.joined) {  // (its blit has gone, however it went: the program goes on)
                    if (pipe >= 0) ::close(pipe), pipe = -1;
                    pending.clear(), pending_at = 0;
                    last = now_ns();
                }
                ::close(c.fd);
                conns.erase(conns.begin() + static_cast<std::ptrdiff_t>(i));
            }
            if (p[1].revents & POLLIN) {
                const int fd = ::accept(listening, nullptr, nullptr);
                if (fd >= 0) {
                    own(fd), not_waiting(fd);
#if defined(SO_NOSIGPIPE)
                    int one = 1;
                    ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
                    conns.push_back({fd, {}, {}});
                }
            }
        }
    }
};

}  // namespace

int keep_terminal_main() {
    std::string asked;
    process_read_all(0, &asked, process_now_ms() + 10'000);
    const Fields f = unpack(asked);
    auto k = std::make_unique<Keeper>();
    k->id = field(f, "id"), k->path = field(f, "socket"), k->command = field(f, "command"), k->title = field(f, "title");
    k->cwd = field(f, "cwd"), k->root = field(f, "root");
    k->idle_ns = static_cast<u64>(std::max<i64>(number(f, "idle"), 0)) * 1'000'000'000ull;
    k->cols = std::max(small(f, "cols"), 1u), k->rows = std::max(small(f, "rows"), 1u);
    std::vector<std::string> argv, env;
    for (const auto& [name, value] : f) {
        if (name == "arg") argv.push_back(value);
        if (name == "env") env.push_back(value);
    }
    auto no = [&](const std::string& why) {
        std::printf("%s\n", why.c_str());
        if (k->listening >= 0) ::unlink(k->path.c_str());
        return 1;
    };
    if (!good_id(k->id) || argv.empty()) return no("blit --keep-terminal is started by blit, which says what to run");
    if (!pipe_cloexec(signal_pipe)) return no(std::strerror(errno));
    not_waiting(signal_pipe[0]), not_waiting(signal_pipe[1]);
    struct sigaction sa{};
    sa.sa_handler = on_signal;
    sa.sa_flags = SA_RESTART;
    for (const int sig : {SIGCHLD, SIGTERM, SIGINT}) ::sigaction(sig, &sa, nullptr);
    ::signal(SIGPIPE, SIG_IGN);
    ::signal(SIGHUP, SIG_IGN);
#if defined(__linux__)
    ::prctl(PR_SET_NAME, "blit-terminal", 0, 0, 0);
#endif
    if (!k->listen_here()) return no(std::string("cannot make its socket: ") + std::strerror(errno));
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
    if (struct stat st; ::stat(k->path.c_str(), &st) == 0 && st.st_ino == k->named) ::unlink(k->path.c_str());
    return r;
}

}  // namespace blit
