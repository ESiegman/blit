// Bytes passed between two ends (pump.hpp), and what a thread that waits is
// woken by (wakepipe.hpp): at once when it is told, and not once before.
#include "pump.hpp"

#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <string>
#include <thread>

#include "wakepipe.hpp"

using namespace blit;
using namespace std::chrono_literals;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected [%s]\n    got      [%s]\n", what, want.c_str(), got.c_str());
    ++failed;
}

static void say(int fd, const std::string& s) {
    if (::write(fd, s.data(), s.size()) != static_cast<ssize_t>(s.size())) std::printf("FAIL: a write\n"), ++failed;
}
static std::string heard(int fd) {
    char buf[64];
    const ssize_t n = ::read(fd, buf, sizeof buf);
    return n > 0 ? std::string(buf, static_cast<size_t>(n)) : "";
}

// `pump` run on a thread with two ends open and nothing said on them for a
// while: how often it looked whether to stop, then stopped by a poke.
static void idle(const char* what, const std::function<void(const std::function<bool()>&, int wake)>& pump) {
    WakePipe wake;
    std::atomic<bool> stop = false;
    std::atomic<int> looks = 0;
    std::thread th([&] {
        pump([&] {
            ++looks;
            return stop.load();
        }, wake.fd());
    });
    std::this_thread::sleep_for(100ms);
    const int before = looks;
    std::this_thread::sleep_for(900ms);
    check((std::string(what) + ": idle, it sleeps").c_str(), std::to_string(looks - before), "0");
    stop = true;
    wake.poke();
    th.join();  // (it would never end, were it not woken)
}

int main() {
    int a[2], b[2];
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, a) != 0 || ::socketpair(AF_UNIX, SOCK_STREAM, 0, b) != 0) return std::printf("no sockets\n"), 1;
    idle("two ends joined", [&](const std::function<bool()>& stop, int wake) {
        PumpJoin j{a[1], a[1], b[1], b[1]};
        pump_join(j, stop, wake);
    });
    idle("many connections on two streams", [&](const std::function<bool()>& stop, int wake) {
        pump_mux(a[1], a[1], {}, [](u32) { return -1; }, stop, wake);
    });

    // What is said while it sleeps goes on at once, and the ends of both end it.
    WakePipe wake;
    std::thread th([&] {
        PumpJoin j{a[1], a[1], b[1], b[1]};
        pump_join(j, [] { return false; }, wake.fd());
    });
    say(a[0], "there");
    check("one way", heard(b[0]), "there");
    say(b[0], "and back");
    check("and the other", heard(a[0]), "and back");
    ::shutdown(a[0], SHUT_WR);
    ::shutdown(b[0], SHUT_WR);
    th.join();

    wake.poke();
    wake.poke();
    wake.drain();
    check("a pipe drained waits again", heard(wake.fd()), "");
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("ok\n");
}
