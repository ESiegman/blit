// What must not wait for ever (ctest: stall): a port's connections
// carried both ways at once with more than the pipes between hold
// (pump_mux), and a background program that will not end when asked and
// goes on printing, or that is left holding a program's output (Jobs,
// fs_run); a terminal whose folder is gone (pty_spawn).
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

#include "fsio.hpp"
#include "job.hpp"
#include "pty.hpp"
#include "pump.hpp"
#include "scratch.hpp"
#include "shell.hpp"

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

    // A connection that takes long to make holds up none of the others; what
    // is sent on it meanwhile is kept for it.
    {
        int in[2], out[2], one[2], two[2];
        if (::pipe(in) != 0 || ::pipe(out) != 0 || ::socketpair(AF_UNIX, SOCK_STREAM, 0, one) != 0 || ::socketpair(AF_UNIX, SOCK_STREAM, 0, two) != 0) return std::perror("pipe"), 1;
        std::atomic<bool> stop{false}, made{false};
        const auto frame = [](char kind, char conn, const std::string& data) { return std::string{kind, conn, 0, 0, 0, static_cast<char>(data.size()), 0, 0, 0} + data; };
        const std::string sent = frame(kMuxOpen, 1, "") + frame(kMuxData, 1, "first") + frame(kMuxOpen, 2, "") + frame(kMuxData, 2, "second");
        if (::write(in[1], sent.data(), sent.size()) != static_cast<ssize_t>(sent.size())) return 1;
        const auto comes = [](int fd, int ms) {
            pollfd p{fd, POLLIN, 0};
            char buf[64];
            const ssize_t n = ::poll(&p, 1, ms) > 0 ? ::read(fd, buf, sizeof buf) : 0;
            return n > 0 ? std::string(buf, static_cast<size_t>(n)) : std::string("nothing");
        };
        {
            std::jthread pump([&] {
                pump_mux(in[0], out[1], {}, [&](u32 conn) {
                    for (const i64 until = ms_now() + 20'000; conn == 1 && !made && ms_now() < until;) std::this_thread::sleep_for(std::chrono::milliseconds(2));
                    return conn == 1 ? one[1] : two[1];
                }, [&] { return stop.load(); });
            });
            check("the second, as the first is being made", comes(two[0], 10'000), "second");
            made = true;
            check("the first, once it is", comes(one[0], 10'000), "first");
            stop = true;
            ::close(in[1]);
        }
        for (const int fd : {in[0], out[0], out[1], one[0], two[0]}) ::close(fd);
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

    // A program that leaves another running behind it, which holds its
    // output: told ended when it has, with all it wrote itself.
    {
        const i64 start = ms_now();
        Jobs jobs;
        JobSpec s;
        s.argv = {"sh", "-c", "sleep 20 & echo $!; echo said >&2; exit 4"};
        jobs.start(s);
        std::string got;
        long left = 0;
        for (const i64 until = start + 30'000; ms_now() < until && got.empty(); std::this_thread::sleep_for(std::chrono::milliseconds(2)))
            for (const JobEvent& e : jobs.take())
                if (e.kind == JobEvent::kExit) got = std::to_string(e.code) + " " + e.err, left = std::atol(e.out.c_str());
        check("a program that leaves one behind", got, "4 said\n");
        check("is not waited for as long as that one runs", ms_now() - start < 15'000 ? "yes" : std::to_string(ms_now() - start) + " ms", "yes");
        check("which goes on", left > 0 && ::kill(static_cast<pid_t>(left), 0) == 0 ? "yes" : "no", "yes");
        if (left > 0) ::kill(static_cast<pid_t>(left), SIGKILL);
    }

    // A command that takes longer than it may: what it started ends with it.
    {
        const std::string mark = scratch_name("blit-stall-XXXXXX") + "-mark";
        ::setenv("SHELL", "/bin/sh", 1);  // (a CI runner's account may have /usr/bin/false)
        const i64 start = ms_now();
        std::string out;
        const bool ok = fs_run("/", "(sleep 3; : > " + sh_quote(mark) + ") & echo begun; wait", &out, 1500);
        check("a command out of time", (ok ? "done " : "ended ") + out, "ended begun\n");
        std::this_thread::sleep_for(std::chrono::milliseconds(std::max<i64>(0, start + 5000 - ms_now())));
        check("what it started goes on", ::access(mark.c_str(), F_OK) == 0 ? "yes" : "no", "no");
        ::unlink(mark.c_str());
    }

    // A terminal in a folder that is not there: said, and none started somewhere else.
    {
        Pty p;
        std::string why;
        check("a folder that is not there", pty_spawn({"sh", "-c", "pwd"}, "/nonexistent/dir", {}, 24, 80, &p, &why) ? "started" : why, "cannot start sh in /nonexistent/dir: No such file or directory");
        check("a file is no folder", pty_spawn({"sh", "-c", "pwd"}, "/bin/sh", {}, 24, 80, &p, &why) ? "started" : why, "cannot start sh in /bin/sh: Not a directory");
    }

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("stall: all passed\n");
    return failed ? 1 : 0;
}
