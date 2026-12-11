// websocket.hpp's handshake and framing, and ideserver.hpp's server over a
// real socket (ctest: websocket): the token checked before anything is a
// WebSocket, 127.0.0.1 alone, messages both ways, a ping answered, a
// client's unmasked frame refused, and the lock file this account's alone.
// (tests/drive/ide.py is Claude Code's side, against blit itself.)
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <vector>

#include "ideserver.hpp"
#include "websocket.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string hex(std::string_view b) {
    static const char d[] = "0123456789abcdef";
    std::string out;
    for (const char c : b) out += d[static_cast<unsigned char>(c) >> 4], out += d[static_cast<unsigned char>(c) & 15];
    return out;
}

static int dial(u16 port) {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}

static void put(int fd, const std::string& s) {
    for (size_t at = 0; at < s.size();) {
        const ssize_t k = ::write(fd, s.data() + at, s.size() - at);
        if (k <= 0) return;
        at += static_cast<size_t>(k);
    }
}

// What comes within `ms`, or until it ends (or `until` is in it).
static std::string get(int fd, int ms, std::string_view until = {}) {
    std::string in;
    char buf[4096];
    for (int waited = 0; waited < ms; waited += 20) {
        pollfd p{fd, POLLIN, 0};
        if (::poll(&p, 1, 20) <= 0) continue;
        const ssize_t k = ::read(fd, buf, sizeof buf);
        if (k <= 0) break;
        in.append(buf, static_cast<size_t>(k));
        if (!until.empty() && in.find(until) != std::string::npos) break;
    }
    return in;
}

static std::string upgrade(const std::string& auth) {
    return "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Protocol: mcp\r\n" +
           (auth.empty() ? std::string() : "x-claude-code-ide-authorization: " + auth + "\r\n") + "\r\n";
}

int main() {
    // SHA-1 and base64 (FIPS 180's and RFC 4648's examples), and the key of RFC 6455's own (1.3).
    check("sha1 abc", hex(ws::sha1("abc")), "a9993e364706816aba3e25717850c26c9cd0d89d");
    check("sha1 two blocks", hex(ws::sha1("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")), "84983e441c3bd26ebaae4aa1f95129e5e54670f1");
    check("sha1 empty", hex(ws::sha1("")), "da39a3ee5e6b4b0d3255bfef95601890afd80709");
    check("base64", ws::base64("foobar") + " " + ws::base64("fooba") + " " + ws::base64("foob") + " " + ws::base64("f"), "Zm9vYmFy Zm9vYmE= Zm9vYg== Zg==");
    check("accept key", ws::accept_key("dGhlIHNhbXBsZSBub25jZQ=="), "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");

    // The request read: whole, in parts, not HTTP.
    ws::Request r;
    size_t len = 0;
    const std::string req = upgrade("abc");
    check("a request in part: more to come", std::to_string(ws::parse_request(req.substr(0, 30), &r, &len)), "0");
    const int whole = ws::parse_request(req + "rest", &r, &len);  // (each call apart: the order a + b's operands are worked out in is not fixed)
    check("whole", std::to_string(whole) + " " + std::to_string(len == req.size()), "1 1");
    check("headers, by lowercase name", r.header("X-Claude-Code-IDE-Authorization") + " " + r.method + " " + r.target, "abc GET /");
    std::string why;
    check("an upgrade", std::to_string(ws::is_upgrade(r, &why)), "1");
    check("the answer names the subprotocol asked for", std::to_string(ws::upgrade_answer(r).find("Sec-WebSocket-Protocol: mcp\r\n") != std::string::npos), "1");
    check("not HTTP", std::to_string(ws::parse_request("hello there\r\n\r\n", &r, &len)), "-1");
    check("too long", std::to_string(ws::parse_request(std::string(20000, 'x'), &r, &len)), "-1");
    ws::parse_request("POST / HTTP/1.1\r\nHost: x\r\n\r\n", &r, &len);
    const bool post = ws::is_upgrade(r, &why);
    check("a POST is not an upgrade", std::to_string(post) + " " + why, "0 not a GET");
    check("secrets compared", std::to_string(ws::same_secret("abcd", "abcd")) + std::to_string(ws::same_secret("abcd", "abce")) + std::to_string(ws::same_secret("abc", "abcd")), "100");

    // Frames: a client's masked, of each length's form; one in parts; control frames.
    const char mask[4] = {0x11, 0x22, 0x33, 0x44};
    for (const size_t n : {size_t(5), size_t(200), size_t(70000)}) {
        std::string in = ws::frame(ws::kText, std::string(n, 'q'), true, mask);
        ws::Frame f;
        const int got = ws::take_frame(in, &f, true, 1 << 20);
        check("a masked frame's length", std::to_string(got) + " " + std::to_string(f.payload.size()) + " " + std::to_string(in.empty()), "1 " + std::to_string(n) + " 1");
    }
    {
        std::string in = ws::frame(ws::kText, "unmasked");
        ws::Frame f;
        check("a client's frame not masked: refused", std::to_string(ws::take_frame(in, &f, true, 100)), "-1");
        in = ws::frame(ws::kText, std::string(300, 'x'), true, mask);
        check("over the most: refused", std::to_string(ws::take_frame(in, &f, true, 100)), "-1");
        in = ws::frame(ws::kPing, std::string(126, 'x'), true, mask);
        check("a ping over 125 bytes: refused", std::to_string(ws::take_frame(in, &f, true, 1000)), "-1");
        in = ws::frame(ws::kText, "half", true, mask);
        in.pop_back();
        check("half a frame: more to come", std::to_string(ws::take_frame(in, &f, true, 1000)), "0");
    }
    {
        ws::Reader reader(1000);
        std::string in = ws::frame(ws::kText, "hel", false, mask) + ws::frame(ws::kPing, "p", true, mask) + ws::frame(ws::kContinue, "lo", true, mask);
        ws::Frame f;
        std::string got;
        while (reader.next(in, &f) == 1) got += std::to_string(f.op) + ":" + f.payload + " ";
        check("a message in parts, a ping between them", got, "9:p 1:hello ");
        in = ws::frame(ws::kContinue, "x", true, mask);
        check("a continuation of nothing: refused", std::to_string(reader.next(in, &f)), "-1");
    }

    // The server: the token, then messages both ways.
    const std::string token = ide_token();
    check("the token: 32 hex digits", std::to_string(token.size()) + " " + std::to_string(token.find_first_not_of("0123456789abcdef") == std::string::npos), "32 1");
    check("another token each time", std::to_string(token != ide_token()), "1");
    IdeServer server;
    std::mutex mu;
    std::condition_variable cv;
    std::vector<std::string> events;
    auto note = [&](std::string e) {
        std::lock_guard lock(mu);
        events.push_back(std::move(e));
        cv.notify_all();
    };
    IdeServer::Events ev;
    u64 client = 0;
    ev.opened = [&](u64 c) { client = c, note("opened"); };
    ev.message = [&](u64, std::string t) { note("message " + t); };
    ev.closed = [&](u64) { note("closed"); };
    why.clear();
    const bool started = server.start(token, ev, &why);
    check("it starts", std::to_string(started) + why, "1");
    auto wait_for = [&](size_t n) {
        std::unique_lock lock(mu);
        cv.wait_for(lock, std::chrono::seconds(5), [&] { return events.size() >= n; });
        std::string all;
        for (const std::string& e : events) all += e + "; ";
        return all;
    };
    {
        const int fd = dial(server.port());
        sockaddr_in a{};
        socklen_t al = sizeof a;
        ::getsockname(fd, reinterpret_cast<sockaddr*>(&a), &al);
        check("on 127.0.0.1", inet_ntoa(a.sin_addr), "127.0.0.1");
        put(fd, upgrade(""));
        check("no token: 401", get(fd, 2000).substr(0, 24), "HTTP/1.1 401 Unauthorize");
        ::close(fd);
    }
    {
        const int fd = dial(server.port());
        put(fd, upgrade(std::string(32, '0')));
        check("a wrong token: 401", get(fd, 2000).substr(0, 24), "HTTP/1.1 401 Unauthorize");
        ::close(fd);
    }
    {
        const int fd = dial(server.port());
        put(fd, "GET / HTTP/1.1\r\nHost: x\r\nx-claude-code-ide-authorization: " + token + "\r\n\r\n");
        check("the token but no upgrade: 400", get(fd, 2000).substr(0, 24), "HTTP/1.1 400 Bad Request");
        ::close(fd);
    }
    check("nobody let in yet", wait_for(0), "");
    const int fd = dial(server.port());
    put(fd, upgrade(token));
    const std::string answer = get(fd, 2000, "\r\n\r\n");
    check("the right token: 101", answer.substr(0, 32), "HTTP/1.1 101 Switching Protocols");
    check("its accept key", std::to_string(answer.find("Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=") != std::string::npos), "1");
    put(fd, ws::frame(ws::kText, R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})", true, mask));
    check("opened, then its message", wait_for(2), R"(opened; message {"jsonrpc":"2.0","id":1,"method":"tools/list"}; )");
    server.send(client, "the answer");
    std::string back = get(fd, 2000, "answer");
    ws::Frame f;
    int got = ws::take_frame(back, &f, false, 1000);
    check("a message back, not masked", std::to_string(got) + " " + f.payload, "1 the answer");
    put(fd, ws::frame(ws::kPing, "hi", true, mask));
    back = get(fd, 2000, "hi");
    got = ws::take_frame(back, &f, false, 1000);
    check("a ping answered", std::to_string(got) + " " + std::to_string(f.op) + " " + f.payload, "1 10 hi");
    put(fd, ws::frame(ws::kText, "no mask"));
    back = get(fd, 2000);
    got = ws::take_frame(back, &f, false, 1000);
    check("an unmasked frame: closed (1002)", std::to_string(got) + " " + std::to_string(f.op) + " " + hex(f.payload), "1 8 03ea");
    const std::string all = wait_for(3);
    check("and gone", all.ends_with("closed; ") ? std::string("closed") : all, "closed");
    ::close(fd);
    server.stop();

    // The lock file: this account's alone, in a folder that is too.
    char dir[] = "/tmp/blit-ide-XXXXXX";
    if (::mkdtemp(dir)) {
        const std::string d = std::string(dir) + "/claude/ide";
        const std::string json = ide_lock_json(42, {"/work"}, token);
        why.clear();
        const bool written = ide_lock_write(d, 4321, json, &why);
        check("the lock file written", std::to_string(written) + why, "1");
        struct stat st{};
        ::stat((d + "/4321.lock").c_str(), &st);
        check("its mode", std::to_string(st.st_mode & 0777), std::to_string(0600));
        ::stat(d.c_str(), &st);
        check("its folder's", std::to_string(st.st_mode & 0777), std::to_string(0700));
        check("what it says", json, R"({"pid":42,"workspaceFolders":["/work"],"ideName":"blit","transport":"ws","runningInWindows":false,"authToken":")" + token + "\"}");
        ide_lock_remove(d, 4321);
        check("and gone", std::to_string(::access((d + "/4321.lock").c_str(), F_OK)), "-1");
        std::system(("rm -rf " + std::string(dir)).c_str());
    }

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("websocket ok\n");
    return failed ? 1 : 0;
}
