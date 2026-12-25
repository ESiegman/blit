#include "keepwire.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace blit {

namespace {

void put_len(std::string* to, size_t n) {
    for (int k = 0; k < 4; ++k) to->push_back(static_cast<char>((n >> (8 * k)) & 255));
}
size_t get_len(const char* p) {
    size_t n = 0;
    for (int k = 0; k < 4; ++k) n |= static_cast<size_t>(static_cast<unsigned char>(p[k])) << (8 * k);
    return n;
}

void own(int fd) { ::fcntl(fd, F_SETFD, FD_CLOEXEC); }

// (A write to a socket whose other end has gone fails, and does not end this process.)
void no_sigpipe([[maybe_unused]] int fd) {
#if defined(SO_NOSIGPIPE)
    int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
}
ssize_t put_some(int fd, const char* p, size_t n) {
#if defined(MSG_NOSIGNAL)
    return ::send(fd, p, n, MSG_NOSIGNAL);
#else
    return ::send(fd, p, n, 0);
#endif
}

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
    no_sigpipe(fd);
    return fd;
}

}  // namespace

// ---------------------------------------------------------------- messages

std::string keep_pack(const KeepFields& f) {
    std::string s;
    for (const auto& [name, value] : f) put_len(&s, name.size()), put_len(&s, value.size()), s += name, s += value;
    return s;
}
KeepFields keep_unpack(std::string_view s) {
    KeepFields f;
    while (s.size() >= 8) {
        const size_t a = get_len(s.data()), b = get_len(s.data() + 4);
        s.remove_prefix(8);
        if (a > s.size() || b > s.size() - a) break;
        f.emplace_back(s.substr(0, a), s.substr(a, b));
        s.remove_prefix(a + b);
    }
    return f;
}
std::string keep_field(const KeepFields& f, std::string_view name) {
    for (const auto& [n, v] : f)
        if (n == name) return v;
    return {};
}
i64 keep_number(const KeepFields& f, std::string_view name) {
    const std::string v = keep_field(f, name);
    i64 n = 0;
    std::from_chars(v.data(), v.data() + v.size(), n);
    return n;
}

std::string keep_message(u8 type, std::string_view body) {
    std::string s;
    s.reserve(body.size() + 5);
    put_len(&s, body.size());
    s.push_back(static_cast<char>(type));
    s += body;
    return s;
}

bool keep_messages(std::string* in, const std::function<void(u8, std::string_view)>& each) {
    size_t at = 0;
    bool good = true;
    while (in->size() - at >= 5) {
        const size_t n = get_len(in->data() + at);
        if (n > kKeepMost) {
            good = false;
            break;
        }
        if (in->size() - at < 5 + n) break;
        each(static_cast<u8>((*in)[at + 4]), std::string_view(*in).substr(at + 5, n));
        at += 5 + n;
    }
    in->erase(0, at);
    return good;
}

bool keep_put(int fd, std::string_view s) {
    while (!s.empty()) {
        const ssize_t k = put_some(fd, s.data(), s.size());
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

bool keep_take(int fd, int ms, u8* type, std::string* body, std::vector<int>* fds, std::stop_token stop) {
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
            if (n > kKeepMost) return false;
            *type = static_cast<u8>(head[4]);
            body->resize(n);
            want += n;
            if (n) continue;
        }
        return true;
    }
}

// ---------------------------------------------------------------- sockets

// Beside blit's agent's socket, not in a folder the system empties at the
// end of a login (XDG_RUNTIME_DIR), which these outlive. A blit with a state
// folder of its own (the tests') has its keepers apart too: in it, or,
// where that is too long for a socket's name (104 bytes on a Mac), in $TMPDIR.
// (BLIT_AGENT_RUN: the agent's folder itself, where the tests put it.)
std::string keep_dir(const std::string& kind) {
    const char* const run = std::getenv("BLIT_AGENT_RUN");
    const std::string mine = run && *run ? std::string(run) : "/tmp/blit-" + std::to_string(static_cast<unsigned>(::getuid()));
    std::string dir = mine + "/" + kind;
    if (const char* own_state = std::getenv("BLIT_STATE_DIR"); own_state && *own_state) {
        dir = std::string(own_state) + "/" + kind;
        if (dir.size() + 18 < sizeof(sockaddr_un{}.sun_path)) {
            ::mkdir(own_state, 0700);
            return private_dir(dir) ? dir : std::string();
        }
        u32 h = 2166136261u;
        for (const char c : dir) h = (h ^ static_cast<unsigned char>(c)) * 16777619u;
        char name[24];
        std::snprintf(name, sizeof name, "-%08x", h);
        if (const char* tmp = std::getenv("TMPDIR"); tmp && *tmp == '/') {
            dir = std::string(tmp) + "/" + kind + name;
            if (dir.size() + 18 < sizeof(sockaddr_un{}.sun_path)) return private_dir(dir) ? dir : std::string();
        }
        dir = mine + "/" + kind + name;
    }
    return private_dir(mine) && private_dir(dir) ? dir : std::string();
}

std::string keep_new_id() {
    static std::atomic<u32> count{0};
    char id[32];
    std::snprintf(id, sizeof id, "%08x%06x%02x", static_cast<u32>(std::time(nullptr)), static_cast<u32>(::getpid()) & 0xFFFFFFu, count++ & 255u);
    return id;
}

bool keep_good_id(std::string_view id) {
    return !id.empty() && id.size() <= 32 && std::ranges::all_of(id, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

void keep_each(const std::string& dir, u8 ask, u8 is, int ms, const std::function<void(const std::string&, const KeepFields&)>& each) {
    if (dir.empty()) return;
    std::vector<std::string> names;
    if (DIR* d = ::opendir(dir.c_str())) {
        while (const dirent* e = ::readdir(d))
            if (keep_good_id(e->d_name)) names.emplace_back(e->d_name);
        ::closedir(d);
    }
    for (const std::string& id : names) {
        bool gone = false;
        const int fd = keep_reach(dir + "/" + id, &gone);
        if (gone) ::unlink((dir + "/" + id).c_str());
        if (fd < 0) continue;
        u8 type = 0;
        std::string body;
        if (keep_put(fd, keep_message(ask, {})) && keep_take(fd, ms, &type, &body) && type == is) each(id, keep_unpack(body));
        ::close(fd);
    }
}

int keep_reach(const std::string& path, bool* gone) {
    sockaddr_un a;
    const int fd = socket_for(path, &a);
    if (fd < 0) return -1;
    if (::connect(fd, reinterpret_cast<const sockaddr*>(&a), sizeof a) == 0) return fd;
    if (gone) *gone = errno == ECONNREFUSED;
    ::close(fd);
    return -1;
}

void keep_not_waiting(int fd) { ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK); }

bool KeepListener::listen() {
    sockaddr_un a;
    const int s = socket_for(path, &a);
    if (s < 0) return false;
    const mode_t was = ::umask(077);
    const bool ok = ::bind(s, reinterpret_cast<const sockaddr*>(&a), sizeof a) == 0 && ::listen(s, 8) == 0;
    ::umask(was);
    struct stat st;
    if (!ok || ::stat(path.c_str(), &st) != 0) return ::close(s), false;
    keep_not_waiting(s);
    if (fd >= 0) ::close(fd);
    fd = s;
    named_ = st.st_ino;
    return true;
}

bool KeepListener::look() {
    struct stat st;
    if (::stat(path.c_str(), &st) == 0 && st.st_ino == named_) return true;
    if (const size_t slash = path.rfind('/'); slash != std::string::npos) {
        const std::string dir = path.substr(0, slash);
        (void)private_dir(dir.substr(0, dir.rfind('/')));
        (void)private_dir(dir);
    }
    return listen();
}

int KeepListener::accept() {
    const int s = ::accept(fd, nullptr, nullptr);
    if (s >= 0) own(s), keep_not_waiting(s), no_sigpipe(s);
    return s;
}

void KeepListener::remove() {
    struct stat st;
    if (fd >= 0 && ::stat(path.c_str(), &st) == 0 && st.st_ino == named_) ::unlink(path.c_str());
}

bool KeepConn::take(const std::function<void(u8, std::string_view)>& each) {
    char buf[16384];
    for (;;) {
        const ssize_t k = ::read(fd, buf, sizeof buf);
        if (k < 0 && errno == EINTR) continue;
        if (k < 0 && would_block(errno)) return true;
        if (k <= 0) return false;
        in.append(buf, static_cast<size_t>(k));
        if (!keep_messages(&in, each)) return false;
    }
}

bool KeepConn::give() {
    while (out_at < out.size()) {
        const ssize_t k = put_some(fd, out.data() + out_at, out.size() - out_at);
        if (k > 0) out_at += static_cast<size_t>(k);
        else if (k < 0 && errno == EINTR) continue;
        else return k < 0 && would_block(errno);
    }
    out = std::string(), out_at = 0;
    return true;
}

}  // namespace blit
