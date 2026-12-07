#include "share.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <utility>

#include "json.hpp"
#include "loopback.hpp"

namespace blit {

// ---------------------------------------------------------------- operations

ShareOps share_ops(u64 start, u64 removed, std::string_view text) {
    ShareOps out;
    if (removed) out.push_back({start, removed, {}});
    if (!text.empty()) out.push_back({start, 0, std::string(text)});
    return out;
}

namespace {

bool is_ins(const ShareOp& o) { return !o.ins.empty(); }

// An insert and a delete made against the same text: each as it is after
// the other. An insert inside what is deleted survives it: the delete is
// cut in two around it (what was typed there is not lost).
void ins_del(const ShareOp& in, const ShareOp& del, ShareOps* in_out, ShareOps* del_out) {
    const u64 p = in.at, q = del.at, n = del.del, s = in.ins.size();
    if (p <= q) {
        *in_out = {in};
        *del_out = {{q + s, n, {}}};
    } else if (p >= q + n) {
        *in_out = {{p - n, 0, in.ins}};
        *del_out = {del};
    } else {
        *in_out = {{q, 0, in.ins}};
        *del_out = {{q, p - q, {}}, {q + s, q + n - p, {}}};
    }
}

// Two deletes: each takes out what the other has not already.
ShareOps del_del(const ShareOp& a, const ShareOp& b) {
    const u64 p1 = a.at, e1 = a.at + a.del, p2 = b.at, e2 = b.at + b.del;
    const u64 lo = std::max(p1, p2), hi = std::min(e1, e2);
    const u64 overlap = hi > lo ? hi - lo : 0;
    const u64 len = a.del - overlap;
    if (!len) return {};
    const u64 at = p1 <= p2 ? p1 : p1 >= e2 ? p1 - b.del : p2;
    return {{at, len, {}}};
}

void transform1(const ShareOp& a, const ShareOp& b, bool b_first, ShareOps* a_out, ShareOps* b_out) {
    if (is_ins(a) && is_ins(b)) {
        const bool a_before = a.at < b.at || (a.at == b.at && !b_first);
        if (a_before) {
            *a_out = {a};
            *b_out = {{b.at + a.ins.size(), 0, b.ins}};
        } else {
            *a_out = {{a.at + b.ins.size(), 0, a.ins}};
            *b_out = {b};
        }
    } else if (is_ins(a)) {
        ins_del(a, b, a_out, b_out);
    } else if (is_ins(b)) {
        ins_del(b, a, b_out, a_out);
    } else {
        *a_out = del_del(a, b);
        *b_out = del_del(b, a);
    }
}

}  // namespace

// Lists are taken an operation at a time: the first of a against all of b
// (b coming out as it is after that one), then the rest of a against that.
void share_transform(ShareOps& a, ShareOps& b, bool b_first) {
    std::erase_if(a, [](const ShareOp& o) { return !o.del && o.ins.empty(); });
    std::erase_if(b, [](const ShareOp& o) { return !o.del && o.ins.empty(); });
    if (a.empty() || b.empty()) return;
    if (a.size() == 1 && b.size() == 1) {
        ShareOps ao, bo;
        transform1(a[0], b[0], b_first, &ao, &bo);
        a = std::move(ao);
        b = std::move(bo);
        return;
    }
    if (a.size() > 1) {
        ShareOps head{a[0]}, tail(a.begin() + 1, a.end());
        share_transform(head, b, b_first);
        share_transform(tail, b, b_first);
        head.insert(head.end(), tail.begin(), tail.end());
        a = std::move(head);
        return;
    }
    ShareOps head{b[0]}, tail(b.begin() + 1, b.end());
    share_transform(a, head, b_first);
    share_transform(a, tail, b_first);
    head.insert(head.end(), tail.begin(), tail.end());
    b = std::move(head);
}

bool share_apply(std::string& text, const ShareOps& ops) {
    for (const ShareOp& o : ops) {
        if (o.at > text.size() || o.del > text.size() - o.at) return false;
        if (o.del) text.erase(o.at, o.del);
        if (!o.ins.empty()) text.insert(o.at, o.ins);
    }
    return true;
}

// ---------------------------------------------------------------- the two sides' bookkeeping

bool ShareServerDoc::receive(u64 base, ShareOps& ops) const {
    if (base < first || base > version) return false;
    for (u64 v = base; v < version; ++v) {
        ShareOps theirs = history[static_cast<size_t>(v - first)];
        share_transform(ops, theirs, true);
    }
    return true;
}

void ShareServerDoc::commit(ShareOps ops) {
    history.push_back(std::move(ops));
    ++version;
    while (history.size() > kShareHistory) {
        history.pop_front();
        ++first;
    }
}

void ShareServerDoc::reset(u64 v) {
    history.clear();
    version = first = v;
}

void ShareClientDoc::local(const ShareOps& ops) { buffer.insert(buffer.end(), ops.begin(), ops.end()); }

bool ShareClientDoc::to_send(u64* base, ShareOps* out) {
    if (awaiting || buffer.empty()) return false;
    inflight = std::move(buffer);
    buffer.clear();
    awaiting = true;
    *base = version;
    *out = inflight;
    return true;
}

void ShareClientDoc::ack(u64 v) {
    inflight.clear();
    awaiting = false;
    version = v;
}

ShareOps ShareClientDoc::remote(u64 v, ShareOps ops) {
    share_transform(ops, inflight, false);
    share_transform(ops, buffer, false);
    version = v;
    return ops;
}

void ShareClientDoc::reset(u64 v) {
    version = v;
    inflight.clear();
    buffer.clear();
    awaiting = false;
}

// A host and three guests, each with a copy of the text, edit it at
// random while their messages wait in queues, delivered in a random order
// (each queue in its own order, as a connection keeps it); at the end,
// with every queue emptied, every copy must be the host's.
std::string share_selftest(int cases, u32 seed) {
    std::mt19937 rng(seed);
    auto pick = [&](u64 n) { return n ? static_cast<u64>(rng() % n) : 0; };
    auto words = [&] {
        static const char* kBits[] = {"a", "bc", "\n", "xyz", "\xC3\xA9", " ", "{}", "12"};
        std::string s;
        for (u64 k = pick(3) + 1; k-- > 0;) s += kBits[pick(8)];
        return s;
    };
    auto edit = [&](const std::string& text) {
        const u64 at = pick(text.size() + 1);
        const u64 del = pick(3) == 0 ? 0 : pick(std::min<u64>(text.size() - at, 6) + 1);
        return share_ops(at, del, pick(3) == 0 ? std::string() : words());
    };
    for (int c = 0; c < cases; ++c) {
        // Two edits against one text, both ways round.
        std::string base;
        for (u64 k = pick(20); k-- > 0;) base += words();
        ShareOps a = edit(base), b = edit(base);
        if (pick(2)) {  // (several each, one on the other)
            std::string t = base;
            share_apply(t, a);
            const ShareOps more = edit(t);
            a.insert(a.end(), more.begin(), more.end());
        }
        ShareOps a2 = a, b2 = b;
        share_transform(a2, b2, pick(2) == 0);
        std::string x = base, y = base;
        const bool ok = share_apply(x, a) && share_apply(x, b2) && share_apply(y, b) && share_apply(y, a2);
        if (!ok || x != y) return "case " + std::to_string(c) + ": two edits came out as \"" + x + "\" and \"" + y + "\"";

        // A session.
        constexpr int kGuests = 3;
        std::string host = base;
        ShareServerDoc server;
        struct Guest {
            std::string text;
            ShareClientDoc doc;
            std::vector<std::pair<u64, ShareOps>> up;  // base, ops
            struct Down {
                bool ack = false;
                u64 version = 0;
                ShareOps ops;
            };
            std::vector<Down> down;
        } g[kGuests];
        for (Guest& k : g) k.text = base;
        auto host_edit = [&](ShareOps ops) {
            if (!share_apply(host, ops)) return false;
            for (Guest& k : g) k.down.push_back({false, server.version + 1, ops});
            server.commit(std::move(ops));
            return true;
        };
        for (int step = 0; step < 60; ++step) {
            const u64 r = pick(10);
            Guest& k = g[pick(kGuests)];
            if (r < 3) {  // a guest types
                const ShareOps ops = edit(k.text);
                if (!share_apply(k.text, ops)) return "case " + std::to_string(c) + ": a guest's own edit did not apply";
                k.doc.local(ops);
                u64 at = 0;
                ShareOps out;
                if (k.doc.to_send(&at, &out)) k.up.emplace_back(at, std::move(out));
            } else if (r < 4) {  // the host types
                if (!host_edit(edit(host))) return "case " + std::to_string(c) + ": the host's own edit did not apply";
            } else if (r < 7 && !k.up.empty()) {  // the host takes a guest's edit
                auto [at, ops] = std::move(k.up.front());
                k.up.erase(k.up.begin());
                if (!server.receive(at, ops)) return "case " + std::to_string(c) + ": the host could not place an edit";
                if (!share_apply(host, ops)) return "case " + std::to_string(c) + ": a guest's edit did not apply at the host";
                const u64 v = server.version + 1;
                for (Guest& o : g) o.down.push_back({&o == &k, v, ops});
                server.commit(std::move(ops));
            } else if (!k.down.empty()) {  // a guest hears from the host
                Guest::Down d = std::move(k.down.front());
                k.down.erase(k.down.begin());
                if (d.ack) {
                    k.doc.ack(d.version);
                } else {
                    if (d.version != k.doc.version + 1) return "case " + std::to_string(c) + ": a guest missed a version";
                    if (!share_apply(k.text, k.doc.remote(d.version, std::move(d.ops)))) return "case " + std::to_string(c) + ": the host's edit did not apply at a guest";
                }
                u64 at = 0;
                ShareOps out;
                if (k.doc.to_send(&at, &out)) k.up.emplace_back(at, std::move(out));
            }
        }
        // Everything delivered.
        for (bool more = true; more;) {
            more = false;
            for (Guest& k : g) {
                while (!k.up.empty()) {
                    auto [at, ops] = std::move(k.up.front());
                    k.up.erase(k.up.begin());
                    if (!server.receive(at, ops) || !share_apply(host, ops)) return "case " + std::to_string(c) + ": an edit failed at the host";
                    const u64 v = server.version + 1;
                    for (Guest& o : g) o.down.push_back({&o == &k, v, ops});
                    server.commit(std::move(ops));
                    more = true;
                }
                while (!k.down.empty()) {
                    Guest::Down d = std::move(k.down.front());
                    k.down.erase(k.down.begin());
                    if (d.ack) k.doc.ack(d.version);
                    else if (!share_apply(k.text, k.doc.remote(d.version, std::move(d.ops)))) return "case " + std::to_string(c) + ": an edit failed at a guest";
                    u64 at = 0;
                    ShareOps out;
                    if (k.doc.to_send(&at, &out)) k.up.emplace_back(at, std::move(out));
                    more = true;
                }
            }
        }
        for (int i = 0; i < kGuests; ++i)
            if (g[i].text != host) return "case " + std::to_string(c) + ": guest " + std::to_string(i + 1) + " has \"" + g[i].text + "\", the host \"" + host + "\"";
    }
    return {};
}

// ---------------------------------------------------------------- join strings and tokens

std::string ShareAddr::text() const {
    if (!path.empty()) return "unix:" + path + "#" + token;
    return (host.find(':') != std::string::npos ? "[" + host + "]" : host) + ":" + std::to_string(port) + "#" + token;
}

bool share_parse(std::string_view join, ShareAddr* out, std::string* why) {
    while (!join.empty() && (join.front() == ' ' || join.front() == '\t')) join.remove_prefix(1);
    while (!join.empty() && (join.back() == ' ' || join.back() == '\n' || join.back() == '\r' || join.back() == '\t')) join.remove_suffix(1);
    *out = {};
    const size_t hash = join.rfind('#');
    if (hash == std::string_view::npos || hash + 1 == join.size()) return *why = "no token in it (it ends in #TOKEN)", false;
    out->token = std::string(join.substr(hash + 1));
    std::string_view where = join.substr(0, hash);
    if (where.starts_with("unix:")) {
        out->path = std::string(where.substr(5));
        if (out->path.empty() || out->path[0] != '/') return *why = "a Unix socket's path is a whole one (unix:/path)", false;
        return true;
    }
    std::string_view port;
    if (where.starts_with("[")) {
        const size_t close = where.find(']');
        if (close == std::string_view::npos || close + 1 >= where.size() || where[close + 1] != ':') return *why = "not HOST:PORT", false;
        out->host = std::string(where.substr(1, close - 1));
        port = where.substr(close + 2);
    } else {
        const size_t colon = where.rfind(':');
        if (colon == std::string_view::npos || colon == 0) return *why = "not HOST:PORT", false;
        out->host = std::string(where.substr(0, colon));
        port = where.substr(colon + 1);
    }
    if (port.empty() || port.size() > 5 || port.find_first_not_of("0123456789") != std::string_view::npos) return *why = "the port is not a number", false;
    const int p = std::atoi(std::string(port).c_str());
    if (p <= 0 || p > 65535) return *why = "the port is not one there can be", false;
    out->port = static_cast<u16>(p);
    return true;
}

std::string share_token() {
    unsigned char bytes[16] = {};
    bool got = false;
    if (const int fd = ::open("/dev/urandom", O_RDONLY | O_CLOEXEC); fd >= 0) {
        got = ::read(fd, bytes, sizeof bytes) == static_cast<ssize_t>(sizeof bytes);
        ::close(fd);
    }
    if (!got) {
        std::random_device rd;
        for (unsigned char& b : bytes) b = static_cast<unsigned char>(rd());
    }
    std::string out;
    char hex[3];
    for (const unsigned char b : bytes) {
        std::snprintf(hex, sizeof hex, "%02x", b);
        out += hex;
    }
    return out;
}

// Every byte of the longer looked at, whatever came before: how long it
// takes says nothing of how much of a guess was right.
bool share_token_equal(std::string_view a, std::string_view b) {
    const size_t n = std::max(a.size(), b.size());
    unsigned diff = a.size() == b.size() ? 0u : 1u;
    for (size_t i = 0; i < n; ++i) {
        const unsigned x = i < a.size() ? static_cast<unsigned char>(a[i]) : 0u;
        const unsigned y = i < b.size() ? static_cast<unsigned char>(b[i]) : 0u;
        diff |= x ^ y;
    }
    return diff == 0 && n > 0;
}

namespace {

void nonblocking(int fd) {
    ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);
}

void no_sigpipe([[maybe_unused]] int fd) {
#ifdef SO_NOSIGPIPE
    int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
}

#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

bool make_pipe(int* r, int* w) {
    int p[2];
    if (::pipe(p) != 0) return false;
    nonblocking(p[0]);
    nonblocking(p[1]);
    *r = p[0];
    *w = p[1];
    return true;
}

void drain(int fd) {
    char buf[64];
    while (::read(fd, buf, sizeof buf) > 0) {
    }
}

}  // namespace

int share_dial(const ShareAddr& a, std::string* why) {
    if (!a.path.empty()) {
        sockaddr_un sa{};
        if (a.path.size() >= sizeof sa.sun_path) return *why = "the socket's path is too long", -1;
        const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd < 0) return *why = std::strerror(errno), -1;
        sa.sun_family = AF_UNIX;
        std::memcpy(sa.sun_path, a.path.c_str(), a.path.size() + 1);
        if (::connect(fd, reinterpret_cast<const sockaddr*>(&sa), sizeof sa) != 0) {
            *why = errno == ENOENT || errno == ECONNREFUSED ? "nothing is shared there" : std::strerror(errno);
            ::close(fd);
            return -1;
        }
        nonblocking(fd);
        no_sigpipe(fd);
        return fd;
    }
    LoopbackEnd end;
    end.host = a.host;
    end.port = a.port;
    const LoopbackConn c = loopback_dial_tcp(end, why, 3000);
    if (c.in >= 0) no_sigpipe(c.in);
    return c.in;
}

std::string share_lan_address() {
    ifaddrs* all = nullptr;
    if (::getifaddrs(&all) != 0) return {};
    std::string out;
    for (ifaddrs* i = all; i && out.empty(); i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !(i->ifa_flags & IFF_UP) || (i->ifa_flags & IFF_LOOPBACK)) continue;
        char text[INET_ADDRSTRLEN] = {};
        if (::inet_ntop(AF_INET, &reinterpret_cast<const sockaddr_in*>(i->ifa_addr)->sin_addr, text, sizeof text)) out = text;
    }
    ::freeifaddrs(all);
    return out;
}

// ---------------------------------------------------------------- a connection

namespace {
constexpr size_t kMaxLine = 512u << 20;  // (a file of a few hundred MB, in base64)
constexpr size_t kMaxBehind = 256u << 20;  // written to a guest that reads none of it: it is dropped
}  // namespace

ShareLink::ShareLink(int fd, std::string already, std::function<void()> wake) : fd_(fd), wake_(std::move(wake)), in_(std::move(already)) {
    if (!make_pipe(&wake_r_, &wake_w_)) wake_r_ = wake_w_ = -1;
    thread_ = std::jthread([this](std::stop_token stop) { run(stop); });
}

ShareLink::~ShareLink() {
    bool closing = false;
    {
        std::lock_guard lock(mu_);
        closing = closing_;
    }
    for (int i = 0; closing && !gone_ && i < 100; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));  // (what close() left to write: a second for it)
    thread_.request_stop();
    poke();
    if (thread_.joinable()) thread_.join();
    if (fd_ >= 0) ::close(fd_);
    if (wake_r_ >= 0) ::close(wake_r_);
    if (wake_w_ >= 0) ::close(wake_w_);
}

void ShareLink::poke() {
    if (wake_w_ >= 0) {
        const char c = 1;
        [[maybe_unused]] const ssize_t k = ::write(wake_w_, &c, 1);
    }
}

bool ShareLink::send(std::string_view line) {
    if (gone_) return false;
    {
        std::lock_guard lock(mu_);
        if (closing_) return false;
        out_.append(line);
        out_ += '\n';
    }
    poke();
    return true;
}

std::vector<std::string> ShareLink::take() {
    std::lock_guard lock(mu_);
    return std::exchange(got_, {});
}

std::string ShareLink::why() const {
    std::lock_guard lock(mu_);
    return why_;
}

void ShareLink::close() {
    {
        std::lock_guard lock(mu_);
        closing_ = true;
    }
    poke();
}

void ShareLink::fail(const std::string& why) {
    {
        std::lock_guard lock(mu_);
        if (why_.empty()) why_ = why;
    }
    gone_ = true;
    if (fd_ >= 0) ::shutdown(fd_, SHUT_RDWR);
    if (wake_) wake_();
}

void ShareLink::run(std::stop_token stop) {
    // Lines that came with the hello, before this link was made.
    auto split = [&] {
        std::vector<std::string> lines;
        size_t from = 0;
        for (size_t nl; (nl = in_.find('\n', from)) != std::string::npos; from = nl + 1) lines.emplace_back(in_, from, nl - from);
        in_.erase(0, from);
        if (lines.empty()) return;
        {
            std::lock_guard lock(mu_);
            for (std::string& l : lines) got_.push_back(std::move(l));
        }
        if (wake_) wake_();
    };
    split();
    int closing_waits = 0;  // (polls that timed out while closing, what is left still unwritten)
    char buf[65536];
    while (!stop.stop_requested() && !gone_) {
        bool want_out = false, closing = false;
        {
            std::lock_guard lock(mu_);
            want_out = !out_.empty();
            closing = closing_;
            if (out_.size() > kMaxBehind) {
                out_.clear();
                want_out = false;
                why_ = "it fell too far behind";
                closing = true;
            }
        }
        if (closing && !want_out) {
            fail("closed");
            break;
        }
        pollfd p[2] = {{fd_, static_cast<short>(POLLIN | (want_out ? POLLOUT : 0)), 0}, {wake_r_, POLLIN, 0}};
        const int r = ::poll(p, wake_r_ >= 0 ? 2 : 1, closing ? 100 : 1000);
        if (r < 0 && errno != EINTR) {
            fail(std::strerror(errno));
            break;
        }
        if (closing && r == 0 && ++closing_waits >= 10) {  // (a second, and the other end still takes none of it)
            fail("closed");
            break;
        }
        if (r <= 0) continue;
        if (p[1].revents) drain(wake_r_);
        if (p[0].revents & (POLLIN | POLLHUP | POLLERR)) {
            const ssize_t k = ::read(fd_, buf, sizeof buf);
            if (k == 0) {
                fail("closed by the other end");
                break;
            }
            if (k < 0) {
                if (errno != EAGAIN && errno != EINTR) {
                    fail(std::strerror(errno));
                    break;
                }
            } else {
                in_.append(buf, static_cast<size_t>(k));
                if (in_.size() > kMaxLine) {
                    fail("a message too large");
                    break;
                }
                split();
            }
        }
        if (p[0].revents & POLLOUT) {
            std::lock_guard lock(mu_);
            const ssize_t k = ::send(fd_, out_.data(), out_.size(), kSendFlags);
            if (k > 0) out_.erase(0, static_cast<size_t>(k));
            else if (k < 0 && errno != EAGAIN && errno != EINTR) {
                why_ = std::strerror(errno);
                out_.clear();
            }
        }
    }
    gone_ = true;
}

// ---------------------------------------------------------------- the host's listener

std::unique_ptr<ShareListener> ShareListener::open(Options o, std::function<void()> wake, std::string* why) {
    std::unique_ptr<ShareListener> l(new ShareListener());
    l->o_ = std::move(o);
    l->wake_ = std::move(wake);
    if (!l->o_.path.empty()) {
        // A folder of our own (0700) with the socket in it: no one else on
        // this machine can reach it, whatever its own mode.
        const char* tmp = std::getenv("TMPDIR");
        std::string dir = std::string(tmp && *tmp ? tmp : "/tmp");
        while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
        dir += "/blit-share-XXXXXX";
        if (!::mkdtemp(dir.data())) return *why = std::string("cannot make a folder for the socket: ") + std::strerror(errno), nullptr;
        l->o_.path = dir + "/socket";
        sockaddr_un sa{};
        if (l->o_.path.size() >= sizeof sa.sun_path) {
            ::rmdir(dir.c_str());
            return *why = "the socket's path would be too long (TMPDIR)", nullptr;
        }
        const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        sa.sun_family = AF_UNIX;
        std::memcpy(sa.sun_path, l->o_.path.c_str(), l->o_.path.size() + 1);
        if (fd < 0 || ::bind(fd, reinterpret_cast<const sockaddr*>(&sa), sizeof sa) != 0 || ::listen(fd, 4) != 0) {
            *why = std::strerror(errno);
            if (fd >= 0) ::close(fd);
            ::rmdir(dir.c_str());
            return nullptr;
        }
        ::chmod(l->o_.path.c_str(), 0600);
        nonblocking(fd);
        l->fd_ = fd;
    } else {
        const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) return *why = std::strerror(errno), nullptr;
        nonblocking(fd);
        int one = 1;
        ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(l->o_.port);
        a.sin_addr.s_addr = htonl(l->o_.lan ? INADDR_ANY : INADDR_LOOPBACK);
        if (::bind(fd, reinterpret_cast<const sockaddr*>(&a), sizeof a) != 0 || ::listen(fd, 4) != 0) {
            *why = errno == EADDRINUSE ? "port " + std::to_string(l->o_.port) + " is in use" : std::string(std::strerror(errno));
            ::close(fd);
            return nullptr;
        }
        socklen_t len = sizeof a;
        ::getsockname(fd, reinterpret_cast<sockaddr*>(&a), &len);
        l->port_ = ntohs(a.sin_port);
        l->fd_ = fd;
    }
    if (!make_pipe(&l->wake_r_, &l->wake_w_)) l->wake_r_ = l->wake_w_ = -1;
    ShareListener* raw = l.get();
    l->thread_ = std::jthread([raw](std::stop_token stop) { raw->run(stop); });
    return l;
}

ShareListener::~ShareListener() {
    thread_.request_stop();
    if (wake_w_ >= 0) {
        const char c = 1;
        [[maybe_unused]] const ssize_t k = ::write(wake_w_, &c, 1);
    }
    if (thread_.joinable()) thread_.join();
    if (fd_ >= 0) ::close(fd_);
    if (!o_.path.empty()) {
        ::unlink(o_.path.c_str());
        ::rmdir(o_.path.substr(0, o_.path.rfind('/')).c_str());
    }
    if (wake_r_ >= 0) ::close(wake_r_);
    if (wake_w_ >= 0) ::close(wake_w_);
    std::lock_guard lock(mu_);
    for (const Guest& g : ready_) ::close(g.fd);
}

std::vector<ShareListener::Guest> ShareListener::take() {
    std::lock_guard lock(mu_);
    return std::exchange(ready_, {});
}

// The first line from a connection, within three seconds: a hello with
// the token, the version of the messages and a name. Answered only with a
// refusal (the welcome is the app's).
bool ShareListener::hello(int fd, std::stop_token stop, Guest* g) {
    std::string in;
    char buf[1024];
    for (int waited = 0; waited < 3000 && !stop.stop_requested();) {
        pollfd p{fd, POLLIN, 0};
        const int r = ::poll(&p, 1, 100);
        waited += 100;
        if (r <= 0) continue;
        const ssize_t k = ::read(fd, buf, sizeof buf);
        if (k <= 0) {
            if (k < 0 && (errno == EAGAIN || errno == EINTR)) continue;
            return false;
        }
        in.append(buf, static_cast<size_t>(k));
        if (in.size() > 4096) return false;
        const size_t nl = in.find('\n');
        if (nl == std::string::npos) continue;
        json::Doc d;
        if (!d.parse(in.substr(0, nl))) return false;
        const json::Value m = d.root();
        auto refuse = [&](const char* why) {
            json::Writer w;
            w.begin_object().member("t", "bye").member("why", why).end_object();
            w.out += '\n';
            [[maybe_unused]] const ssize_t s = ::send(fd, w.out.data(), w.out.size(), kSendFlags);
            return false;
        };
        if (m["t"].str() != "hello") return false;
        if (!share_token_equal(m["token"].str(), o_.token)) {
            bad_.fetch_add(1);
            return refuse("wrong token");
        }
        if (m["v"].integer() != 1) return refuse("another version of blit's sharing");
        g->fd = fd;
        g->name = std::string(m["name"].str());
        g->rest = in.substr(nl + 1);
        return true;
    }
    return false;
}

void ShareListener::run(std::stop_token stop) {
    while (!stop.stop_requested()) {
        pollfd p[2] = {{fd_, POLLIN, 0}, {wake_r_, POLLIN, 0}};
        const int r = ::poll(p, wake_r_ >= 0 ? 2 : 1, 1000);
        if (r <= 0) continue;
        if (p[1].revents) drain(wake_r_);
        if (!(p[0].revents & POLLIN)) continue;
        const int c = ::accept(fd_, nullptr, nullptr);
        if (c < 0) continue;
        nonblocking(c);
        no_sigpipe(c);
        Guest g;
        if (hello(c, stop, &g)) {
            {
                std::lock_guard lock(mu_);
                ready_.push_back(std::move(g));
            }
            if (wake_) wake_();
            continue;
        }
        ::close(c);
        if (bad_ >= kShareMaxBad) {  // (someone is guessing: no more listening at all)
            refused_ = true;
            ::close(fd_);
            fd_ = -1;
            if (wake_) wake_();
            return;
        }
    }
}

}  // namespace blit
