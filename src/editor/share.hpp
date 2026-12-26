#pragma once
// Two blits editing the same files (appshare.cpp is the app's side): the
// parts that know nothing of windows. One blit, the host, listens (on a
// TCP port of this machine's loopback unless the person asks for the
// network, or on a Unix socket), behind a one-time token; others, the
// guests, connect with the join string it prints ("127.0.0.1:41234#token"
// or "unix:/path#token"). Lines of JSON go both ways (json.hpp), a message
// each; text in them is base64, so that any byte of a file goes as it is.
//
// The token itself never goes over the connection. A guest's first line
// gives a key of its own made for this connection (X25519) and a proof
// that it knows the token (BLAKE2b keyed by it); the host answers with
// its own key and proof; after that every line goes sealed
// (XChaCha20-Poly1305), with keys for each way made from the two keys and
// the token. One who listens on the network learns nothing of what goes
// over it, one who does not know the token can neither read it nor put
// anything in, and keys gone with the connection keep it unread even if
// the token is known afterwards.
//
// The host's copy of each file is the true one. Every edit is a list of
// primitive operations on byte offsets (put text in at a place, take some
// bytes out from a place) made against a version of the host's file; the
// host transforms an edit made against an older version over the edits it
// has applied since (share_transform), applies it, numbers it and sends it
// to everyone. A guest keeps at most one list of its own in flight; what
// it types meanwhile waits, and what comes from the host is transformed
// over both before it is applied there. An edit too old for the host's
// history is not guessed at: the guest's copy is sent whole again.
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "common.hpp"

namespace blit {

// One primitive operation: `del` bytes taken out at `at`, or `ins` put in
// at `at` (never both: an edit that replaces text is the two, in order).
struct ShareOp {
    u64 at = 0;
    u64 del = 0;
    std::string ins;
    bool operator==(const ShareOp&) const = default;
};
using ShareOps = std::vector<ShareOp>;

// The edit [start, start + removed) -> `text` as primitive operations.
ShareOps share_ops(u64 start, u64 removed, std::string_view text);
// a and b were both made against the same text. Afterwards a applies after
// b, and b after a, and the two orders give the same text (b's then a's ==
// a's then b's). Where both put text in at one place, b's goes first when
// b_first (the host's, already numbered, goes first on both sides).
void share_transform(ShareOps& a, ShareOps& b, bool b_first);
// The operations applied to a string (the tests', and a check on sizes:
// false when one reaches past the text's end).
bool share_apply(std::string& text, const ShareOps& ops);
// The host's side of one file: the edits it has applied, numbered (the
// last kShareHistory of them kept, to place an edit made against an older
// version).
inline constexpr size_t kShareHistory = 4096;
struct ShareServerDoc {
    u64 version = 0;  // edits applied
    u64 first = 0;    // the version history[0] was applied to
    std::deque<ShareOps> history;
    // An edit made against `base`, transformed over those applied since;
    // false when base is not in the history (the guest is sent the file again).
    bool receive(u64 base, ShareOps& ops) const;
    void commit(ShareOps ops);  // (applied to the text: numbered version + 1)
    void reset(u64 v);          // the text sent whole: no history before it
};

// A guest's side of one file: the host's version it has, its own edit in
// flight (sent, not yet answered) and what it has typed since.
struct ShareClientDoc {
    u64 version = 0;
    ShareOps inflight, buffer;
    bool awaiting = false;
    void local(const ShareOps& ops);         // typed here (applied here already)
    bool to_send(u64* base, ShareOps* out);  // the next edit to send, when none is in flight
    void ack(u64 v);                         // the host applied ours, as its version v
    ShareOps remote(u64 v, ShareOps ops);    // the host's version v: what to apply here
    void reset(u64 v);                       // the text came whole
};

// Random edits made concurrently, transformed and applied both ways, and
// sessions of a host and three guests editing at random with their
// messages delayed, `cases` times: "" when every copy came out the same,
// else the first case that did not, in words.
std::string share_selftest(int cases, u32 seed);

// A join string: where to connect and the token. "HOST:PORT#TOKEN",
// "[::1]:PORT#TOKEN" or "unix:/path#TOKEN".
struct ShareAddr {
    std::string host;  // (TCP)
    u16 port = 0;
    std::string path;  // (a Unix socket)
    std::string token;
    std::string text() const;
};
bool share_parse(std::string_view join, ShareAddr* out, std::string* why);
// 32 hex digits from the system's random source.
std::string share_token();
// The two compared in a time that does not depend on where they differ.
bool share_token_equal(std::string_view a, std::string_view b);
// A connection to the address (non-blocking, closed on exec); -1 and why.
int share_dial(const ShareAddr& a, std::string* why);
// This machine's first address on a network that is not its loopback
// (for a join string given out on the LAN); "" when it has none.
std::string share_lan_address();

// The keys of one connection, a way each, and how many lines each way
// have gone (a line's nonce).
struct ShareKeys {
    unsigned char send[32] = {}, recv[32] = {};
    u64 sent = 0, got = 0;
};
// The two first lines: the guest's hello, with its key and proof
// (`secret` kept for share_keys), and the host's answer to one (its keys,
// or false and why: "wrong token", or "another version of blit's
// sharing"). share_keys: the guest's keys from the host's answer.
struct ShareGreeting {
    unsigned char secret[32] = {}, pub[32] = {};
};
std::string share_hello(std::string_view token, ShareGreeting* g);
bool share_answer(std::string_view token, std::string_view hello, std::string* answer, ShareKeys* keys, std::string* why);
bool share_keys(std::string_view token, const ShareGreeting& g, std::string_view answer, ShareKeys* keys, std::string* why);
// A line sealed (appended to `out`: its length, its tag, the line
// encrypted), and the sealed lines at the front of `in` opened (taken out
// of it, `most` of them at most); false when one is not what the other
// end sealed.
void share_seal(ShareKeys& k, std::string_view line, std::string* out);
bool share_open(ShareKeys& k, std::string* in, std::vector<std::string>* lines, size_t most = SIZE_MAX);

// The longest line a connection carries, and so the largest file shared (its
// text is one line, in base64, with a little beside it).
inline constexpr size_t kShareLineMost = 512u << 20;
inline constexpr size_t kShareFileMost = 380u << 20;

// One connection: lines in, lines out (sealed), on a thread of its own that calls
// `wake` (from that thread) when lines have come or the connection went.
class ShareLink {
public:
    // The host's end, its keys made (`already`: sealed bytes that came
    // after the hello).
    ShareLink(int fd, ShareKeys keys, std::string already, std::function<void()> wake);
    // A guest's: the hello sent and the keys made from the answer on its
    // own thread; lines sent meanwhile wait for them. An answer that is
    // not the keys (a refusal) comes as a line.
    ShareLink(int fd, std::string token, std::function<void()> wake);
    ~ShareLink();  // (closed, its thread joined)
    ShareLink(const ShareLink&) = delete;
    ShareLink& operator=(const ShareLink&) = delete;

    // A line (without its '\n'), from any thread; false once it has gone.
    // (An end that takes none of them is dropped once 256 MB wait for it,
    // the longest of them, a large file, left out of the count.)
    bool send(std::string_view line);
    // The lines come since last asked.
    std::vector<std::string> take();
    bool gone() const { return gone_; }
    std::string why() const;  // why it went ("closed by the other end")
    // Ends it (what is waiting to be written is written first, within a second).
    void close();

private:
    void run(std::stop_token stop);
    void poke();
    void fail(const std::string& why);

    int fd_ = -1;
    int wake_r_ = -1, wake_w_ = -1;
    std::function<void()> wake_;
    mutable std::mutex mu_;
    std::string in_;                // (the thread's) bytes not yet a whole line
    ShareKeys keys_;                // (the thread's)
    std::string token_;             // (a guest's, until it has its keys)
    ShareGreeting greeting_;
    bool keyed_ = false;            // (the thread's)
    std::vector<std::string> got_;  // (mu_)
    std::deque<std::string> lines_;  // (mu_) lines sent, not yet sealed
    size_t lines_bytes_ = 0;          // (mu_)
    std::string out_;               // (the thread's) sealed, being written
    size_t out_at_ = 0;             // (the thread's) how much of it has been
    std::string why_;               // (mu_)
    bool closing_ = false;          // (mu_)
    std::atomic<bool> gone_{false};
    std::jthread thread_;  // (last: stopped first)
};

// The host's listener: a socket that takes connections only while the
// person shares, each held to a hello that proves the token, and a first
// sealed line with the guest's name, within a few seconds. After kShareMaxBad wrong tokens it stops listening for good
// (said by `refused`). Those that pass are handed over, with what they
// said, through take().
inline constexpr int kShareMaxBad = 5;
class ShareListener {
public:
    struct Options {
        u16 port = 0;          // (TCP) 0: one the system gives
        bool lan = false;      // all of this machine's addresses, not only its loopback
        std::string path;      // non-empty: a Unix socket instead, made by the listener in a folder only this user can enter (path() says where)
        std::string token;
    };
    struct Guest {
        int fd = -1;
        std::string name;
        ShareKeys keys;
        std::string rest;  // (sealed) bytes that came after the first line sealed, the guest's name
        std::string token;  // the one it proved
    };
    static std::unique_ptr<ShareListener> open(Options o, std::function<void()> wake, std::string* why);
    ~ShareListener();  // no longer listening (the socket's file taken away), its thread joined
    ShareListener(const ShareListener&) = delete;
    ShareListener& operator=(const ShareListener&) = delete;

    u16 port() const { return port_; }
    const std::string& path() const { return o_.path; }
    std::vector<Guest> take();
    // Another token from now on: a guest who proved the last one and has not
    // been taken is let go.
    void set_token(const std::string& token);
    int bad() const { return bad_; }
    bool refused() const { return refused_; }  // it stopped, after too many wrong tokens

private:
    ShareListener() = default;
    void run(std::stop_token stop);
    bool hello(int fd, std::stop_token stop, Guest* g);

    Options o_;  // (its token: mu_)
    std::function<void()> wake_;
    int fd_ = -1;
    int wake_r_ = -1, wake_w_ = -1;
    u16 port_ = 0;
    std::atomic<int> bad_{0};
    std::atomic<bool> refused_{false};
    std::mutex mu_;
    std::vector<Guest> ready_;  // (mu_)
    std::jthread thread_;       // (last)
};

}  // namespace blit
