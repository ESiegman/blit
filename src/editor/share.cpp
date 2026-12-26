#include "share.hpp"
#include "process.hpp"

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
#include <iterator>
#include <random>
#include <utility>

#include "json.hpp"
#include "loopback.hpp"
#include "monocypher.h"
#include "threadstart.hpp"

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

bool no_op(const ShareOp& o) { return !o.del && o.ins.empty(); }

// An insert and a delete made against the same text: each made what it is
// after the other. An insert inside what is deleted survives it: the
// delete is cut in two around it (what was typed there is not lost), its
// second part in *cut.
void ins_del(ShareOp& in, ShareOp& del, ShareOp* cut) {
    const u64 p = in.at, q = del.at, n = del.del, s = in.ins.size();
    if (p <= q) {
        del.at = q + s;
    } else if (p >= q + n) {
        in.at = p - n;
    } else {
        in.at = q;
        del.del = p - q;
        *cut = {q + s, q + n - p, {}};
    }
}

// What is left of a delete after another: what that has not taken out already (nothing: 0 long).
ShareOp del_after(const ShareOp& a, const ShareOp& b) {
    const u64 p1 = a.at, e1 = a.at + a.del, p2 = b.at, e2 = b.at + b.del;
    const u64 lo = std::max(p1, p2), hi = std::min(e1, e2);
    const u64 overlap = hi > lo ? hi - lo : 0;
    return {p1 <= p2 ? p1 : p1 >= e2 ? p1 - b.del : p2, a.del - overlap, {}};
}

// One operation of each side, each made what it is after the other (no_op:
// nothing is left of it); of one cut in two, the second part.
void transform1(ShareOp& a, ShareOp& b, bool b_first, ShareOp* a_cut, ShareOp* b_cut) {
    if (is_ins(a) && is_ins(b)) {
        if (a.at < b.at || (a.at == b.at && !b_first)) b.at += a.ins.size();
        else a.at += b.ins.size();
    } else if (is_ins(a)) {
        ins_del(a, b, b_cut);
    } else if (is_ins(b)) {
        ins_del(b, a, a_cut);
    } else {
        ShareOp left = del_after(a, b);
        b = del_after(b, a);
        a = std::move(left);
    }
}

// One operation against all of b, which comes out as it is after it; what
// it has become, added to *out.
void transform_all(ShareOp a, ShareOps& b, bool b_first, ShareOps* out) {
    // (Its parts yet to go against b, each from where it was cut off, the
    // next last: a delete is cut by every insert inside it.)
    std::vector<std::pair<ShareOp, size_t>> parts;
    parts.emplace_back(std::move(a), 0);
    ShareOps after;
    while (!parts.empty()) {
        auto [op, from] = std::move(parts.back());
        parts.pop_back();
        after.clear();
        size_t i = from;
        for (; i < b.size() && !no_op(op); ++i) {
            ShareOp op_cut, b_cut;
            transform1(op, b[i], b_first, &op_cut, &b_cut);
            if (!no_op(b[i])) after.push_back(std::move(b[i]));
            if (!no_op(b_cut)) after.push_back(std::move(b_cut));
            if (!no_op(op_cut)) parts.emplace_back(std::move(op_cut), from + after.size());
        }
        after.insert(after.end(), std::make_move_iterator(b.begin() + static_cast<std::ptrdiff_t>(i)), std::make_move_iterator(b.end()));
        b.resize(from);
        b.insert(b.end(), std::make_move_iterator(after.begin()), std::make_move_iterator(after.end()));
        if (!no_op(op)) out->push_back(std::move(op));
    }
}

}  // namespace

// a is taken an operation at a time, each against all of b (b coming out
// as it is after that one). In loops, nothing copied: a Replace All is a
// list of a hundred thousand.
void share_transform(ShareOps& a, ShareOps& b, bool b_first) {
    std::erase_if(a, no_op);
    std::erase_if(b, no_op);
    if (a.empty() || b.empty()) return;
    ShareOps out;
    out.reserve(a.size());
    for (ShareOp& o : a) transform_all(std::move(o), b, b_first, &out);
    a = std::move(out);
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

// ---------------------------------------------------------------- keys and sealed lines

namespace {

void random_bytes(unsigned char* out, size_t n) {
    bool got = false;
    if (const int fd = ::open("/dev/urandom", O_RDONLY | O_CLOEXEC); fd >= 0) {
        got = ::read(fd, out, n) == static_cast<ssize_t>(n);
        ::close(fd);
    }
    if (!got) {
        std::random_device rd;
        for (size_t i = 0; i < n; ++i) out[i] = static_cast<unsigned char>(rd());
    }
}

std::string hex(const unsigned char* b, size_t n) {
    static const char d[] = "0123456789abcdef";
    std::string out;
    for (size_t i = 0; i < n; ++i) out += d[b[i] >> 4], out += d[b[i] & 15];
    return out;
}

bool unhex32(std::string_view h, unsigned char out[32]) {
    if (h.size() != 64) return false;
    auto v = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    for (size_t i = 0; i < 32; ++i) {
        const int hi = v(h[2 * i]), lo = v(h[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = static_cast<unsigned char>(hi << 4 | lo);
    }
    return true;
}

// BLAKE2b keyed by the token, over a label and the parts given.
void keyed(std::string_view token, const char* label, std::initializer_list<const unsigned char*> parts, unsigned char out[32]) {
    crypto_blake2b_ctx c;
    crypto_blake2b_keyed_init(&c, 32, reinterpret_cast<const uint8_t*>(token.data()), std::min<size_t>(token.size(), 64));
    crypto_blake2b_update(&c, reinterpret_cast<const uint8_t*>(label), std::strlen(label));
    for (const unsigned char* p : parts) crypto_blake2b_update(&c, p, 32);
    crypto_blake2b_final(&c, out);
}

constexpr int kVersion = 2;  // (1: the token sent as it is, nothing sealed)

}  // namespace

std::string share_hello(std::string_view token, ShareGreeting* g) {
    random_bytes(g->secret, 32);
    crypto_x25519_public_key(g->pub, g->secret);
    unsigned char proof[32];
    keyed(token, "blit-share guest", {g->pub}, proof);
    json::Writer w;
    w.begin_object().member("t", "hello").member("v", kVersion).member("key", hex(g->pub, 32)).member("proof", hex(proof, 32)).end_object();
    return w.out;
}

bool share_answer(std::string_view token, std::string_view hello, std::string* answer, ShareKeys* keys, std::string* why) {
    json::Doc d;
    if (!d.parse(std::string(hello))) return *why = "not a hello", false;
    const json::Value m = d.root();
    if (m["t"].str() != "hello") return *why = "not a hello", false;
    if (m["v"].integer() != kVersion) return *why = "another version of blit's sharing", false;
    unsigned char theirs[32], proof[32], want[32];
    if (!unhex32(m["key"].str(), theirs) || !unhex32(m["proof"].str(), proof)) return *why = "not a hello", false;
    keyed(token, "blit-share guest", {theirs}, want);
    if (crypto_verify32(proof, want) != 0) return *why = "wrong token", false;
    unsigned char secret[32], pub[32], shared[32];
    random_bytes(secret, 32);
    crypto_x25519_public_key(pub, secret);
    crypto_x25519(shared, secret, theirs);
    keyed(token, "blit-share host", {theirs, pub, shared}, proof);
    keyed(token, "blit-share guest to host", {shared, theirs, pub}, keys->recv);
    keyed(token, "blit-share host to guest", {shared, theirs, pub}, keys->send);
    keys->sent = keys->got = 0;
    crypto_wipe(secret, 32);
    crypto_wipe(shared, 32);
    json::Writer w;
    w.begin_object().member("t", "keys").member("key", hex(pub, 32)).member("proof", hex(proof, 32)).end_object();
    *answer = w.out;
    return true;
}

bool share_keys(std::string_view token, const ShareGreeting& g, std::string_view answer, ShareKeys* keys, std::string* why) {
    json::Doc d;
    if (!d.parse(std::string(answer)) || d.root()["t"].str() != "keys") return *why = "the host did not answer the hello", false;
    const json::Value m = d.root();
    unsigned char theirs[32], proof[32], want[32], shared[32];
    if (!unhex32(m["key"].str(), theirs) || !unhex32(m["proof"].str(), proof)) return *why = "the host did not answer the hello", false;
    crypto_x25519(shared, g.secret, theirs);
    keyed(token, "blit-share host", {g.pub, theirs, shared}, want);
    if (crypto_verify32(proof, want) != 0) {
        crypto_wipe(shared, 32);
        return *why = "the other end does not know the token", false;
    }
    keyed(token, "blit-share guest to host", {shared, g.pub, theirs}, keys->send);
    keyed(token, "blit-share host to guest", {shared, g.pub, theirs}, keys->recv);
    keys->sent = keys->got = 0;
    crypto_wipe(shared, 32);
    return true;
}

namespace {
constexpr size_t kSealHead = 4 + 16;  // a sealed line's length (big-endian) and its tag
void nonce_of(u64 n, unsigned char out[24]) {
    std::memset(out, 0, 24);
    for (int i = 0; i < 8; ++i) out[i] = static_cast<unsigned char>(n >> (8 * i));
}
}  // namespace

void share_seal(ShareKeys& k, std::string_view line, std::string* out) {
    const size_t at = out->size();
    const u32 n = static_cast<u32>(line.size());
    out->resize(at + kSealHead + line.size());
    unsigned char* p = reinterpret_cast<unsigned char*>(out->data()) + at;
    p[0] = static_cast<unsigned char>(n >> 24), p[1] = static_cast<unsigned char>(n >> 16), p[2] = static_cast<unsigned char>(n >> 8), p[3] = static_cast<unsigned char>(n);
    unsigned char nonce[24];
    nonce_of(k.sent++, nonce);
    crypto_aead_lock(p + kSealHead, p + 4, k.send, nonce, p, 4, reinterpret_cast<const uint8_t*>(line.data()), line.size());
}

bool share_open(ShareKeys& k, std::string* in, std::vector<std::string>* lines, size_t most) {
    size_t from = 0;
    bool ok = true;
    for (size_t taken = 0; taken < most && in->size() - from >= kSealHead; ++taken) {
        const unsigned char* p = reinterpret_cast<const unsigned char*>(in->data()) + from;
        const size_t n = size_t{p[0]} << 24 | size_t{p[1]} << 16 | size_t{p[2]} << 8 | size_t{p[3]};
        if (in->size() - from - kSealHead < n) break;
        std::string line(n, '\0');
        unsigned char nonce[24];
        nonce_of(k.got, nonce);
        if (crypto_aead_unlock(reinterpret_cast<uint8_t*>(line.data()), p + 4, k.recv, nonce, p, 4, p + kSealHead, n) != 0) {
            ok = false;
            break;
        }
        ++k.got;
        lines->push_back(std::move(line));
        from += kSealHead + n;
    }
    in->erase(0, from);
    return ok;
}

namespace {

void nonblocking(int fd) {
    ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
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
    if (!pipe_cloexec(p)) return false;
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
constexpr size_t kMaxBehind = 256u << 20;  // waiting for a guest that reads none of it: it is dropped
constexpr size_t kSealAtOnce = 64u << 10;  // (small lines sealed together, to go in one write)
}  // namespace

ShareLink::ShareLink(int fd, ShareKeys keys, std::string already, std::function<void()> wake)
    : fd_(fd), wake_(std::move(wake)), in_(std::move(already)), keys_(keys), keyed_(true) {
    if (!make_pipe(&wake_r_, &wake_w_)) wake_r_ = wake_w_ = -1;
    thread_ = jthread_start([this](std::stop_token stop) { run(stop); });
}

ShareLink::ShareLink(int fd, std::string token, std::function<void()> wake) : fd_(fd), wake_(std::move(wake)), token_(std::move(token)) {
    out_ = share_hello(token_, &greeting_) + "\n";
    if (!make_pipe(&wake_r_, &wake_w_)) wake_r_ = wake_w_ = -1;
    thread_ = jthread_start([this](std::stop_token stop) { run(stop); });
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
    crypto_wipe(&keys_, sizeof keys_);
    crypto_wipe(&greeting_, sizeof greeting_);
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
        lines_.emplace_back(line);
        lines_bytes_ += line.size();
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
    auto deliver = [&](std::vector<std::string>& lines) {
        if (lines.empty()) return;
        {
            std::lock_guard lock(mu_);
            for (std::string& l : lines) got_.push_back(std::move(l));
        }
        lines.clear();
        if (wake_) wake_();
    };
    // What has come: a guest's answer to its hello first (the keys, or a
    // refusal passed on as a line), then sealed lines.
    auto split = [&]() -> bool {
        std::vector<std::string> lines;
        if (!keyed_) {
            const size_t nl = in_.find('\n');
            if (nl == std::string::npos) return in_.size() <= 4096 || (fail("the host did not answer the hello"), false);
            const std::string first = in_.substr(0, nl);
            in_.erase(0, nl + 1);
            std::string why;
            if (!share_keys(token_, greeting_, first, &keys_, &why)) {
                json::Doc d;
                if (d.parse(first) && d.root()["t"].str() == "bye") {  // (refused: said as the host said it)
                    lines.push_back(first);
                    deliver(lines);
                    return true;
                }
                fail(why);
                return false;
            }
            keyed_ = true;
            crypto_wipe(&greeting_, sizeof greeting_);
            token_.clear();
            poke();  // (the lines waiting for the keys)
        }
        if (in_.size() >= 4) {
            const unsigned char* p = reinterpret_cast<const unsigned char*>(in_.data());
            if ((size_t{p[0]} << 24 | size_t{p[1]} << 16 | size_t{p[2]} << 8 | size_t{p[3]}) > kShareLineMost) return fail("a message too large"), false;
        }
        const bool ok = share_open(keys_, &in_, &lines);
        deliver(lines);
        if (!ok) fail("a message that the other end did not seal (garbled, or not from it)");
        return ok;
    };
    if (keyed_ && !split()) {
        gone_ = true;
        return;
    }
    int closing_waits = 0;  // (polls that timed out while closing, what is left still unwritten)
    char buf[65536];
    while (!stop.stop_requested() && !gone_) {
        bool closing = false;
        std::vector<std::string> next;  // (sealed once what was before them has gone, with mu_ let go of)
        {
            std::lock_guard lock(mu_);
            if (keyed_ && out_.empty())
                for (size_t n = 0; !lines_.empty() && (next.empty() || n + lines_.front().size() <= kSealAtOnce);) {
                    n += lines_.front().size();
                    lines_bytes_ -= lines_.front().size();
                    next.push_back(std::move(lines_.front()));
                    lines_.pop_front();
                }
            closing = closing_ && lines_.empty();
            if (lines_bytes_ > kMaxBehind && lines_bytes_ - std::ranges::max(lines_, {}, &std::string::size).size() > kMaxBehind) {
                out_.clear();
                out_at_ = 0;
                next.clear();
                lines_.clear();
                lines_bytes_ = 0;
                why_ = "it fell too far behind";
                closing = true;
            }
        }
        for (const std::string& l : next) share_seal(keys_, l, &out_);
        next.clear();
        const bool want_out = !out_.empty();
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
                if (!split()) break;
            }
        }
        if (p[0].revents & POLLOUT) {
            const ssize_t k = ::send(fd_, out_.data() + out_at_, out_.size() - out_at_, kSendFlags);
            if (k > 0) {
                out_at_ += static_cast<size_t>(k);
            } else if (k < 0 && errno != EAGAIN && errno != EINTR) {
                std::lock_guard lock(mu_);
                why_ = std::strerror(errno);
                out_at_ = out_.size();
            }
            if (out_at_ == out_.size()) {
                if (out_.capacity() > (1u << 20)) out_ = {};  // (a large file's room not kept)
                out_.clear();
                out_at_ = 0;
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
    l->thread_ = jthread_start([raw](std::stop_token stop) { raw->run(stop); });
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

void ShareListener::set_token(const std::string& token) {
    std::lock_guard lock(mu_);
    o_.token = token;
    for (const Guest& g : ready_) ::close(g.fd);
    ready_.clear();
}

// The first line from a connection, within three seconds: a hello that
// proves the token (answered with the keys, or a refusal), then the first
// line sealed, with the guest's name.
bool ShareListener::hello(int fd, std::stop_token stop, Guest* g) {
    std::string in;
    char buf[4096];
    bool answered = false;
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
        if (in.size() > (answered ? size_t{1} << 20 : size_t{4096})) return false;
        if (!answered) {
            const size_t nl = in.find('\n');
            if (nl == std::string::npos) continue;
            std::string answer, why;
            {
                std::lock_guard lock(mu_);
                g->token = o_.token;
            }
            if (!share_answer(g->token, std::string_view(in).substr(0, nl), &answer, &g->keys, &why)) {
                if (why == "not a hello") return false;
                if (why == "wrong token") bad_.fetch_add(1);
                json::Writer w;
                w.begin_object().member("t", "bye").member("why", why).end_object();
                w.out += '\n';
                [[maybe_unused]] const ssize_t s = ::send(fd, w.out.data(), w.out.size(), kSendFlags);
                return false;
            }
            answer += '\n';
            if (::send(fd, answer.data(), answer.size(), kSendFlags) != static_cast<ssize_t>(answer.size())) return false;
            answered = true;
            in.erase(0, nl + 1);
        }
        std::vector<std::string> lines;
        if (!share_open(g->keys, &in, &lines, 1)) return false;
        if (lines.empty()) continue;
        json::Doc d;
        if (!d.parse(lines[0]) || d.root()["t"].str() != "hello") return false;
        g->fd = fd;
        g->name = std::string(d.root()["name"].str());
        g->rest = std::move(in);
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
            bool now = false;  // (the token has not been changed meanwhile)
            {
                std::lock_guard lock(mu_);
                if ((now = g.token == o_.token)) ready_.push_back(std::move(g));
            }
            if (!now) ::close(c);
            else if (wake_) wake_();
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
