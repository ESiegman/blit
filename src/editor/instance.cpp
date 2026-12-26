#include "instance.hpp"
#include "fnv.hpp"
#include "process.hpp"

#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "remote.hpp"
#include "threadstart.hpp"

namespace blit {

namespace {

void cloexec(int fd) { ::fcntl(fd, F_SETFD, FD_CLOEXEC); }

// A write to an asker that has gone must not end blit with SIGPIPE.
void no_sigpipe(int fd) {
#if defined(SO_NOSIGPIPE)
    int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#else
    (void)fd;
#endif
}

bool address(const std::string& path, sockaddr_un* a) {
    std::memset(a, 0, sizeof *a);
    a->sun_family = AF_UNIX;
    if (path.empty() || path.size() >= sizeof a->sun_path) return false;
    std::memcpy(a->sun_path, path.c_str(), path.size() + 1);
    return true;
}

bool same_user(int fd);

// Connected only to a socket of this account's: one another account has
// put there (a /tmp of everyone's) is not handed paths and text.
int connect_to(const std::string& path) {
    sockaddr_un a;
    if (!address(path, &a)) return -1;
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    cloexec(fd);
    no_sigpipe(fd);
    if (::connect(fd, reinterpret_cast<const sockaddr*>(&a), sizeof a) != 0 || !same_user(fd)) {
        ::close(fd);
        return -1;
    }
    return fd;
}

// A folder only this account can reach, made if it is not there: not a
// link, its own, nobody else's to read or write.
bool private_dir(const std::string& dir) {
    ::mkdir(dir.c_str(), 0700);
    struct stat st;
    if (::lstat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != ::getuid()) return false;
    return (st.st_mode & 077) == 0 || ::chmod(dir.c_str(), 0700) == 0;
}

bool write_all(int fd, std::string_view s) {
    while (!s.empty()) {
        const ssize_t n = ::write(fd, s.data(), s.size());
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        s.remove_prefix(static_cast<size_t>(n));
    }
    return true;
}

// A line's text with its line breaks and backslashes written as \n, \r and \\.
std::string escaped(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (const char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else out += c;
    }
    return out;
}

std::string unescaped(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\' || i + 1 == s.size()) {
            out += s[i];
            continue;
        }
        const char n = s[++i];
        out += n == 'n' ? '\n' : n == 'r' ? '\r' : n;
    }
    return out;
}

// An ask, in lines: "blit 1", "wait" when it waits, "open LINE COL PATH"
// for each file, a script's "command", "eval" or "query" and stdin's
// "text" (each escaped), and "end". (A path with a line break in it is not
// sent.)
std::string encode(const InstanceAsk& ask) {
    std::string out = "blit 1\n";
    if (ask.wait) out += "wait\n";
    if (!ask.command.empty()) out += "command " + escaped(ask.command) + "\n";
    if (!ask.eval.empty()) out += "eval " + escaped(ask.eval) + "\n";
    if (!ask.query.empty()) out += "query " + escaped(ask.query) + "\n";
    if (ask.has_text) out += "text " + escaped(ask.text) + "\n";
    if (!ask.capture.empty()) out += "capture " + escaped(ask.capture) + "\n";
    if (!ask.capture_in.empty()) out += "into " + escaped(ask.capture_in) + "\n";
    if (!ask.compare.empty()) out += "compare " + escaped(ask.compare) + "\n";
    for (const OpenAsk& f : ask.files) {
        if (f.path.empty() || f.path.find('\n') != std::string::npos) continue;
        out += "open " + std::to_string(f.line) + " " + std::to_string(f.col) + " " + f.path + "\n";
    }
    out += "end\n";
    return out;
}

bool decode(std::string_view text, InstanceAsk* ask) {
    bool first = true, ended = false;
    while (!text.empty() && !ended) {
        const size_t nl = text.find('\n');
        if (nl == std::string_view::npos) return false;
        const std::string_view line = text.substr(0, nl);
        text.remove_prefix(nl + 1);
        if (first) {
            if (line != "blit 1") return false;
            first = false;
        } else if (line == "wait") {
            ask->wait = true;
        } else if (line == "end") {
            ended = true;
        } else if (line.starts_with("command ")) {
            ask->command = unescaped(line.substr(8)), ask->remote = true;
        } else if (line.starts_with("eval ")) {
            ask->eval = unescaped(line.substr(5)), ask->remote = true;
        } else if (line.starts_with("query ")) {
            ask->query = unescaped(line.substr(6)), ask->remote = true;
        } else if (line.starts_with("capture ")) {
            ask->capture = unescaped(line.substr(8));
        } else if (line.starts_with("into ")) {
            ask->capture_in = unescaped(line.substr(5));
        } else if (line.starts_with("compare ")) {
            ask->compare = unescaped(line.substr(8));
        } else if (line.starts_with("text ") || line == "text") {
            ask->text = line.size() > 5 ? unescaped(line.substr(5)) : std::string();
            ask->has_text = true;
        } else if (line.starts_with("open ")) {
            std::string_view rest = line.substr(5);
            auto number = [&](u64* out) {
                const size_t sp = rest.find(' ');
                if (sp == std::string_view::npos || sp == 0) return false;
                u64 v = 0;
                for (const char c : rest.substr(0, sp)) {
                    if (c < '0' || c > '9') return false;
                    v = v * 10 + static_cast<u64>(c - '0');
                }
                *out = v;
                rest.remove_prefix(sp + 1);
                return true;
            };
            OpenAsk f;
            if (!number(&f.line) || !number(&f.col) || rest.empty()) return false;
            f.path = std::string(rest);
            ask->files.push_back(std::move(f));
        }  // (anything else is from a later blit: passed over)
    }
    return ended;
}

// The asker's account (the socket's own peer, as the system says): only
// the user's own may hand files over or run anything.
bool same_user(int fd) {
#if defined(__linux__)
    struct ucred cred{};
    socklen_t len = sizeof cred;
    if (::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) != 0) return false;
    return cred.uid == ::getuid();
#elif defined(__APPLE__)
    uid_t uid = 0;
    gid_t gid = 0;
    if (::getpeereid(fd, &uid, &gid) != 0) return false;
    return uid == ::getuid();
#else
    (void)fd;
    return true;
#endif
}

// The process at the other end, 0 if the system does not say.
int peer_pid(int fd) {
#if defined(__linux__)
    struct ucred cred{};
    socklen_t len = sizeof cred;
    return ::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) == 0 ? static_cast<int>(cred.pid) : 0;
#elif defined(__APPLE__)
    pid_t pid = 0;
    socklen_t len = sizeof pid;
    return ::getsockopt(fd, SOL_LOCAL, LOCAL_PEERPID, &pid, &len) == 0 ? static_cast<int>(pid) : 0;
#else
    (void)fd;
    return 0;
#endif
}

}  // namespace

std::string instance_socket(const std::string& notes) {
    std::string which;  // (the Notes window's for one folder: that folder's hash after the program's)
    if (!notes.empty()) {
        char real[PATH_MAX], hash[16];
        std::snprintf(hash, sizeof hash, ".n%08x", fnv1a32(::realpath(notes.c_str(), real) ? std::string_view(real) : std::string_view(notes)));
        which = hash;
    }
    if (const char* own = std::getenv("BLIT_INSTANCE_SOCKET"); own && *own) return own + which;  // (the tests': a socket of their own)
    std::string dir;
#if defined(__APPLE__)
    // The user's own temporary folder, as the system has it (the same for a
    // blit started from a terminal as for one started from the Dock, which
    // TMPDIR need not be).
    char buf[PATH_MAX];
    if (::confstr(_CS_DARWIN_USER_TEMP_DIR, buf, sizeof buf) > 0) dir = buf;
#endif
#if !defined(__APPLE__)
    // Elsewhere the session's own runtime folder (only this account's), else
    // a folder of this account's own in the temporary folder: not a name in
    // /tmp itself, which another account could take first.
    if (const char* r = std::getenv("XDG_RUNTIME_DIR"); r && *r && private_dir(r)) dir = r;
#endif
    if (dir.empty()) {
        std::string tmp = "/tmp";
        if (const char* t = std::getenv("TMPDIR"); t && *t) tmp = t;
        while (tmp.size() > 1 && tmp.back() == '/') tmp.pop_back();
#if defined(__APPLE__)
        dir = tmp;  // (the system's folder for the user: their own already)
#else
        dir = tmp + "/blit-" + std::to_string(static_cast<unsigned>(::getuid()));
        if (!private_dir(dir)) dir = tmp;  // (taken by another account: the socket checks who it talks to, both ends)
#endif
    }
    while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
    char name[64];
    std::snprintf(name, sizeof name, "/blit-%u-%08x%s.sock", static_cast<unsigned>(::getuid()), fnv1a32(program_path()), which.c_str());
    std::string path = dir + name;
    if (path.size() >= sizeof(sockaddr_un{}.sun_path)) {
        const std::string own = "/tmp/blit-" + std::to_string(static_cast<unsigned>(::getuid()));
        path = (private_dir(own) ? own : std::string("/tmp")) + name;
    }
    return path;
}

bool instance_remote(const InstanceAsk& ask, std::string* reply, const std::string& socket, int ms) {
    reply->clear();
    const int fd = connect_to(socket);
    if (fd < 0) return false;
    if (!write_all(fd, encode(ask))) {
        ::close(fd);
        return false;
    }
    char buf[4096];
    for (;;) {
        if (pollfd p{fd, POLLIN, 0}; ms > 0 && ::poll(&p, 1, ms) == 0) break;
        const ssize_t n = ::read(fd, buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        reply->append(buf, static_cast<size_t>(n));
    }
    ::close(fd);
    if (reply->starts_with("no\n")) return false;
    return !reply->empty();
}

int instance_hand_over(const InstanceAsk& ask, void (*taken)(int pid), const std::string& socket) {
    const int fd = connect_to(socket);
    if (fd < 0) return -1;
    if (!write_all(fd, encode(ask))) {
        ::close(fd);
        return -1;
    }
    std::string reply;
    char buf[256];
    for (;;) {
        const ssize_t n = ::read(fd, buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        const bool had = reply.find('\n') != std::string::npos;
        reply.append(buf, static_cast<size_t>(n));
        if (!had && reply.starts_with("ok\n") && taken) taken(peer_pid(fd));
        if (reply.find('\n') != std::string::npos && !(ask.wait && reply.starts_with("ok"))) break;
        if (ask.wait && reply.find("done\n") != std::string::npos) break;
    }
    ::close(fd);
    if (reply.starts_with("no")) return -1;  // (it could not read the ask: start one of our own)
    return reply.starts_with("ok") || reply.find("done") != std::string::npos ? 0 : 1;
}

bool InstanceServer::start(std::function<void(InstanceAsk)> got, const std::string& socket) {
    path_ = socket;
    sockaddr_un a;
    if (!address(path_, &a)) return false;
    fd_ = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd_ < 0) return false;
    cloexec(fd_);
    const mode_t was = ::umask(077);  // (the user's own: nobody else may hand files over)
    bool bound = ::bind(fd_, reinterpret_cast<const sockaddr*>(&a), sizeof a) == 0;
    if (!bound && errno == EADDRINUSE) {
        if (const int other = connect_to(path_); other >= 0) {  // another blit of this program is up
            ::close(other);
        } else {  // left by one that went without tidying up
            ::unlink(path_.c_str());
            bound = ::bind(fd_, reinterpret_cast<const sockaddr*>(&a), sizeof a) == 0;
        }
    }
    ::umask(was);
    if (!bound || ::listen(fd_, 8) != 0 || !pipe_cloexec(wake_)) {
        if (bound) ::unlink(path_.c_str());
        ::close(fd_);
        fd_ = -1;
        path_.clear();
        return false;
    }
    thread_ = jthread_start([this, got = std::move(got)] {
        for (;;) {
            pollfd p[2] = {{fd_, POLLIN, 0}, {wake_[0], POLLIN, 0}};
            if (::poll(p, 2, -1) < 0) {
                if (errno == EINTR) continue;
                return;
            }
            if (p[1].revents) return;
            if (!(p[0].revents & POLLIN)) continue;
            const int c = ::accept(fd_, nullptr, nullptr);
            if (c < 0) continue;
            cloexec(c);
            no_sigpipe(c);
            // (Another account's ask, through a socket it should not reach: not taken.)
            if (!same_user(c)) {
                answer(c, "no\n");
                continue;
            }
            // The ask, read whole (an asker gets ten seconds and 64 MB: text from stdin).
            std::string in;
            char buf[65536];
            const u64 until = now_ns() + 10'000'000'000ull;
            constexpr std::string_view kEnd = "\nend\n";
            for (bool ended = false; !ended && in.size() < (64u << 20);) {
                const u64 t = now_ns();
                if (t >= until) break;
                pollfd q{c, POLLIN, 0};
                if (::poll(&q, 1, static_cast<int>((until - t) / 1'000'000) + 1) <= 0) break;
                const ssize_t n = ::read(c, buf, sizeof buf);
                if (n < 0 && errno == EINTR) continue;
                if (n <= 0) break;
                // (Its end looked for in what is new, and the few bytes before it: not through all of it at every read.)
                const size_t from = in.size() - std::min(in.size(), kEnd.size() - 1);
                in.append(buf, static_cast<size_t>(n));
                ended = in.find(kEnd, from) != std::string::npos;
            }
            InstanceAsk ask;
            if (!decode(in, &ask)) {
                answer(c, "no\n");
                continue;
            }
            if (ask.remote || !ask.capture.empty()) {
                ask.fd = c;  // (answered by the main thread: its JSON, or whether the line is kept)
            } else if (ask.wait) {
                ask.fd = c;  // (answered when its tabs have closed)
                write_all(c, "ok\n");
            } else {
                answer(c, "ok\n");
            }
            got(std::move(ask));
        }
    });
    return true;
}

void InstanceServer::stop() {
    if (fd_ < 0) return;
    if (wake_[1] >= 0) write_all(wake_[1], "x");
    if (thread_.joinable()) thread_.join();
    ::close(fd_);
    fd_ = -1;
    for (int& w : wake_) {
        if (w >= 0) ::close(w);
        w = -1;
    }
    ::unlink(path_.c_str());
    path_.clear();
}

void InstanceServer::answer(int fd, const char* what) {
    if (fd < 0) return;
    write_all(fd, what);
    ::close(fd);
}

}  // namespace blit
