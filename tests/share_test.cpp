// share.hpp's parts that know nothing of windows (ctest: share): the
// transforms of concurrent edits (two of them both ways round, and
// sessions of a host and three guests with their messages held back at
// random), join strings, the token's comparison, and the listener: a
// guest with the right token let in, one with a wrong one refused, and the
// listening stopped for good after five wrong ones; a Unix socket's too.
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

#include "share.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string applied(std::string text, const ShareOps& ops) {
    return share_apply(text, ops) ? text : "(did not apply)";
}

// A connection's first line, within two seconds ("" if none came).
static std::string first_line(int fd) {
    std::string in;
    char buf[512];
    for (int i = 0; i < 40; ++i) {
        pollfd p{fd, POLLIN, 0};
        if (::poll(&p, 1, 50) <= 0) continue;
        const ssize_t k = ::read(fd, buf, sizeof buf);
        if (k <= 0) break;
        in.append(buf, static_cast<size_t>(k));
        if (const size_t nl = in.find('\n'); nl != std::string::npos) return in.substr(0, nl);
    }
    return in;
}

static void say(int fd, const std::string& line) {
    const std::string l = line + "\n";
    [[maybe_unused]] const ssize_t k = ::write(fd, l.data(), l.size());
}

template <class F>
static bool wait_for(F&& f) {
    for (int i = 0; i < 200; ++i) {
        if (f()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

int main() {
    // Two edits made against one text, transformed.
    {
        ShareOps a = share_ops(1, 0, "X"), b = share_ops(3, 0, "Y");
        share_transform(a, b, true);
        check("inserts apart", applied(applied("abcd", share_ops(1, 0, "X")), b), "aXbcYd");
        check("inserts apart, the other way", applied(applied("abcd", share_ops(3, 0, "Y")), a), "aXbcYd");
    }
    {
        ShareOps a = share_ops(2, 0, "A"), b = share_ops(2, 0, "B");
        share_transform(a, b, true);  // (b, the host's, goes first)
        check("inserts at one place: the host's first", applied(applied("abcd", share_ops(2, 0, "B")), a), "abBAcd");
        check("inserts at one place: the same both ways", applied(applied("abcd", share_ops(2, 0, "A")), b), "abBAcd");
    }
    {
        ShareOps in = share_ops(3, 0, "XY"), del = share_ops(1, 4, "");
        share_transform(in, del, false);
        check("typed inside what the other deleted: kept", applied(applied("abcdefg", share_ops(3, 0, "XY")), del), "aXYfg");
        check("and the other way round", applied(applied("abcdefg", share_ops(1, 4, "")), in), "aXYfg");
    }
    {
        ShareOps a = share_ops(1, 3, ""), b = share_ops(2, 4, "");
        share_transform(a, b, true);
        check("deletes that overlap", applied(applied("abcdefgh", share_ops(2, 4, "")), a), "agh");
        check("deletes that overlap, the other way", applied(applied("abcdefgh", share_ops(1, 3, "")), b), "agh");
    }
    {
        ShareOps a = share_ops(2, 2, "ZZZ"), b = share_ops(0, 3, "Q");
        share_transform(a, b, true);
        check("replaces that overlap", applied(applied("abcdef", share_ops(0, 3, "Q")), a), applied(applied("abcdef", share_ops(2, 2, "ZZZ")), b));
    }
    check("random edits and sessions converge", share_selftest(2000, 7), "");

    // Join strings.
    ShareAddr a;
    std::string why;
    check("host:port#token", share_parse("127.0.0.1:4242#abc", &a, &why) ? a.host + " " + std::to_string(a.port) + " " + a.token : why, "127.0.0.1 4242 abc");
    check("[v6]:port#token", share_parse(" [::1]:9#t \n", &a, &why) ? a.host + " " + std::to_string(a.port) + " " + a.token + " " + a.text() : why, "::1 9 t [::1]:9#t");
    check("unix:/path#token", share_parse("unix:/tmp/x/socket#tt", &a, &why) ? a.path + " " + a.token + " " + a.text() : why, "/tmp/x/socket tt unix:/tmp/x/socket#tt");
    check("no token", share_parse("127.0.0.1:4242", &a, &why) ? "taken" : why, "no token in it (it ends in #TOKEN)");
    check("not a port", share_parse("host:99999#t", &a, &why) ? "taken" : why, "the port is not one there can be");

    // Tokens.
    const std::string t1 = share_token(), t2 = share_token();
    check("a token is 32 hex digits", std::to_string(t1.size()) + (t1.find_first_not_of("0123456789abcdef") == std::string::npos ? " hex" : " not hex"), "32 hex");
    check("two tokens differ", t1 == t2 ? "same" : "differ", "differ");
    check("the same token is equal", share_token_equal(t1, t1) ? "yes" : "no", "yes");
    check("another is not", share_token_equal(t1, t2) ? "yes" : "no", "no");
    check("a prefix is not", share_token_equal(t1, t1.substr(0, 31)) ? "yes" : "no", "no");
    check("nothing is not", share_token_equal("", "") ? "yes" : "no", "no");

    // The listener: the right token let in (and what came after the hello
    // kept for the link), a wrong one refused, five and it listens no more.
    {
        ShareListener::Options o;
        o.token = t1;
        std::unique_ptr<ShareListener> l = ShareListener::open(o, [] {}, &why);
        if (!l) {
            check("listening", why, "listening");
            return 1;
        }
        ShareAddr to;
        to.host = "127.0.0.1";
        to.port = l->port();
        to.token = t1;
        int fd = share_dial(to, &why);
        say(fd, "{\"t\":\"hello\",\"v\":1,\"token\":\"" + t1 + "\",\"name\":\"ada\"}\n{\"t\":\"at\"}");
        std::vector<ShareListener::Guest> got;
        wait_for([&] {
            auto more = l->take();
            got.insert(got.end(), more.begin(), more.end());
            return !got.empty();
        });
        check("the right token: let in", got.empty() ? "no one" : got[0].name + " " + got[0].rest, "ada {\"t\":\"at\"}\n");
        if (!got.empty()) {
            // The link: lines both ways.
            ShareLink host(got[0].fd, got[0].rest, [] {});
            std::vector<std::string> lines;
            wait_for([&] {
                auto more = host.take();
                lines.insert(lines.end(), more.begin(), more.end());
                return !lines.empty();
            });
            check("the link: what came with the hello", lines.empty() ? "none" : lines[0], "{\"t\":\"at\"}");
            host.send("{\"t\":\"welcome\"}");
            check("the link: a line sent", first_line(fd), "{\"t\":\"welcome\"}");
            ::close(fd);
            check("the link: gone when the other end goes", wait_for([&] { return host.gone(); }) ? host.why() : "still there", "closed by the other end");
        }
        for (int i = 0; i < kShareMaxBad; ++i) {
            fd = share_dial(to, &why);
            if (fd < 0) {
                check("connecting to guess", why, "connected");
                break;
            }
            say(fd, "{\"t\":\"hello\",\"v\":1,\"token\":\"guess" + std::to_string(i) + "\",\"name\":\"eve\"}");
            const std::string answer = first_line(fd);
            if (i == 0) check("a wrong token: refused", answer, "{\"t\":\"bye\",\"why\":\"wrong token\"}");
            ::close(fd);
        }
        check("five wrong tokens: no more listening", wait_for([&] { return l->refused(); }) ? "refused" : "listening", "refused");
        check("and nothing is let in", std::to_string(l->take().size()), "0");
        fd = share_dial(to, &why);
        check("a connection after that: refused", fd < 0 ? why : "connected", "connection refused");
        if (fd >= 0) ::close(fd);
    }

    // A Unix socket: in a folder of its own that only this user may enter,
    // taken away when the listener goes.
    {
        ShareListener::Options o;
        o.token = t2;
        o.path = "-";
        std::string path, dir;
        {
            std::unique_ptr<ShareListener> l = ShareListener::open(o, [] {}, &why);
            if (!l) {
                check("listening on a socket", why, "listening");
                return 1;
            }
            path = l->path();
            dir = path.substr(0, path.rfind('/'));
            struct stat st{};
            ::stat(dir.c_str(), &st);
            check("the socket's folder is this user's alone", std::to_string(st.st_mode & 0777), std::to_string(0700));
            ShareAddr to;
            to.path = path;
            to.token = t2;
            const int fd = share_dial(to, &why);
            say(fd, "{\"t\":\"hello\",\"v\":1,\"token\":\"" + t2 + "\",\"name\":\"bob\"}");
            std::vector<ShareListener::Guest> got;
            wait_for([&] {
                got = l->take();
                return !got.empty();
            });
            check("a guest on the socket", got.empty() ? "no one" : got[0].name, "bob");
            for (const ShareListener::Guest& g : got) ::close(g.fd);
            if (fd >= 0) ::close(fd);
        }
        check("the socket gone with the listener", ::access(path.c_str(), F_OK) == 0 ? "there" : "gone", "gone");
        check("and its folder", ::access(dir.c_str(), F_OK) == 0 ? "there" : "gone", "gone");
    }

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("share: all passed\n");
    return failed ? 1 : 0;
}
