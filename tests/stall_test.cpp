// What must not wait for ever (ctest: stall): a port's connections
// carried both ways at once with more than the pipes between hold
// (pump_mux), and a background program that will not end when asked and
// goes on printing (Jobs).
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

#include "job.hpp"
#include "pump.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static i64 ms_now() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

int main() {
    // Two pumps joined by two pipes, one connection through them, and each
    // end writing 8 MB before it reads any: each pump has bytes to pass on
    // while the other's are on their way to it.
    {
        constexpr size_t kBytes = 8u << 20;
        int there[2], back[2], one[2], two[2];
        if (::pipe(there) != 0 || ::pipe(back) != 0 || ::socketpair(AF_UNIX, SOCK_STREAM, 0, one) != 0 || ::socketpair(AF_UNIX, SOCK_STREAM, 0, two) != 0) return std::perror("pipe"), 1;
        std::atomic<bool> stop{false};
        // (Neither listens: each is told of the connection by a frame written for it.)
        const char open_frame[9] = {static_cast<char>(kMuxOpen), 1, 0, 0, 0, 0, 0, 0, 0};
        if (::write(there[1], open_frame, sizeof open_frame) != 9 || ::write(back[1], open_frame, sizeof open_frame) != 9) return 1;
        std::jthread a([&] { pump_mux(back[0], there[1], {}, [&](u32) { return one[1]; }, [&] { return stop.load(); }); });
        std::jthread b([&] { pump_mux(there[0], back[1], {}, [&](u32) { return two[1]; }, [&] { return stop.load(); }); });
        std::atomic<size_t> came[2] = {0, 0};
        std::atomic<bool> right{true};
        auto end = [&](int fd, int which) {
            ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
            std::string out(kBytes, '\0'), buf(64 * 1024, '\0');
            for (size_t i = 0; i < out.size(); ++i) out[i] = static_cast<char>((i * 31 + (i >> 12) + static_cast<size_t>(which)) & 0xFF);
            size_t put = 0;
            while (!stop && (put < out.size() || came[which] < kBytes)) {
                const ssize_t w = put < out.size() ? ::write(fd, out.data() + put, out.size() - put) : 0;
                if (w > 0) put += static_cast<size_t>(w);
                const ssize_t r = put * 2 < out.size() ? 0 : ::read(fd, buf.data(), buf.size());  // (none read until half is written)
                for (ssize_t i = 0; i < r; ++i) {
                    const size_t at = came[which] + static_cast<size_t>(i);
                    if (static_cast<u8>(buf[static_cast<size_t>(i)]) != ((at * 31 + (at >> 12) + static_cast<size_t>(1 - which)) & 0xFF)) right = false;
                }
                if (r > 0) came[which] += static_cast<size_t>(r);
                if (w <= 0 && r <= 0) std::this_thread::sleep_for(std::chrono::microseconds(200));
            }
        };
        std::jthread x(end, one[0], 0), y(end, two[0], 1);
        const i64 until = ms_now() + 60'000;
        while (ms_now() < until && (came[0] < kBytes || came[1] < kBytes)) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        check("8 MB each way through one pair of pipes", std::to_string(came[0]) + " " + std::to_string(came[1]) + (right ? "" : " wrong"), std::to_string(kBytes) + " " + std::to_string(kBytes));
        stop = true;
        // (A pump that waits in a write or a read ends with its pipes.)
        x.join(), y.join();
        ::close(there[0]), ::close(back[0]);
        ::close(there[1]), ::close(back[1]);
    }

    // A program that ignores SIGTERM and never stops printing.
    {
        const i64 start = ms_now();
        {
            Jobs jobs;
            JobSpec s;
            s.argv = {"sh", "-c", "trap '' TERM; echo on; while :; do echo xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx; done"};
            s.stream_out = true;
            const u64 id = jobs.start(s);
            bool on = false;
            int code = -9;
            auto wait_until = [&](auto done) {
                for (const i64 until = ms_now() + 20'000; ms_now() < until && !done(); std::this_thread::sleep_for(std::chrono::milliseconds(2)))
                    for (const JobEvent& e : jobs.take()) on |= e.kind == JobEvent::kOut, code = e.kind == JobEvent::kExit ? e.code : code;
            };
            wait_until([&] { return on; });
            check("it runs", on ? "yes" : "no", "yes");
            jobs.stop(id);
            wait_until([&] { return code != -9; });
            check("asked to end, then killed", std::to_string(code), "137");
            jobs.start(s);  // (and one still running as they all go)
        }
        check("and nothing waits on it", ms_now() - start < 15'000 ? "yes" : std::to_string(ms_now() - start) + " ms", "yes");
    }

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("stall: all passed\n");
    return failed ? 1 : 0;
}
