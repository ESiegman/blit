// Programs run and ended the one way (process.hpp's process_end,
// engine.hpp's engine_say) and talked with (childlink.hpp): what each says
// is all there, a stop is heard at once, and none outlives being ended.
#include <chrono>
#include <csignal>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include <unistd.h>

#include "childlink.hpp"
#include "engine.hpp"
#include "process.hpp"
#include "strutil.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected [%s]\n    got      [%s]\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

static std::vector<std::string> sh(const std::string& script) { return {"/bin/sh", "-c", script}; }
static bool gone(pid_t pid) { return ::kill(pid, 0) != 0; }

// Started, and past its first words.
static Process started(const std::string& script) {
    ProcessSpec spec;
    spec.argv = sh(script);
    spec.in = Stdio::kPipe;
    spec.group = true;
    Process p;
    if (!process_start(spec, &p)) std::printf("FAIL: sh did not start\n"), ++failed;
    char b[16];
    (void)!::read(p.out, b, sizeof b);
    return p;
}
static void shut(Process& p) {
    if (p.in >= 0) ::close(p.in);
    if (p.out >= 0) ::close(p.out);
    p.in = p.out = -1;
}

static void ending() {
    Process p = started("echo up; read line; exit 3");
    ::close(p.in), p.in = -1;
    check("one that ends by itself keeps its status", std::to_string(process_end(p, 5000, 5000)), "3");
    shut(p);

    p = started("trap 'exit 5' TERM; echo up; while :; do sleep 0.05; done");
    check("one asked to end ends its own way", std::to_string(process_end(p, 5000)), "5");
    shut(p);

    p = started("trap '' TERM; echo up; while :; do sleep 0.05; done");
    check("one that will not is killed", std::to_string(process_end(p, 100)), std::to_string(128 + SIGKILL));
    check("and is no zombie", gone(p.pid));
    shut(p);

    int fds[2];
    check("a pipe", pipe_cloexec(fds));
    std::string big(1 << 20, 'x'), got;
    std::thread reader([&] { process_read_all(fds[0], &got, process_now_ms() + 20'000); });
    check("all of it is written", write_whole(fds[1], big));
    ::close(fds[1]);
    reader.join();
    check("and read", got == big);
    ::close(fds[0]);
}

static void saying() {
    EngineSpec spec;
    spec.argv = sh("echo one; echo two >&2; printf three; cat; exit 4");
    spec.input = "given";
    EngineSaid said = engine_say(spec, {});
    check("its output", said.out, "one\nthreegiven\n");
    check("its errors", said.err, "two\n");
    check("its status", std::to_string(said.exit.code), "4");
    check("it ran, not well", said.ran() && !said.well());

    spec.argv = sh("echo one; sleep 0.2; echo two >&2; sleep 0.2; echo three");
    std::string heard;
    said = engine_say(spec, {}, {.together = true, .heard = [&](std::string_view l, Engine::Stream s) { heard += (s == Engine::kErr ? "!" : "") + std::string(l) + " "; }});
    check("both together, in the order they came", said.out, "one\ntwo\nthree\n");
    check("each heard as it came", heard, "one !two three ");
    said = engine_say(spec, {}, {.most = 0, .heard = {}});
    check("nothing kept", said.out + said.err, "");

    spec.argv = sh("echo $$; trap '' TERM; while :; do sleep 0.05; done");
    std::stop_source stop;
    std::thread stopper([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        stop.request_stop();
    });
    const i64 from = process_now_ms();
    said = engine_say(spec, stop.get_token());
    stopper.join();
    check("stopped", said.exit.cancelled && !said.ran());
    check("soon", process_now_ms() - from < 5000);
    check("its program is gone", gone(static_cast<pid_t>(std::atoi(said.out.c_str()))));

    std::string out, err, why;
    int code = 0;
    check("one stopped before it began", !engine_capture("", sh("echo x"), "", 0, stop.get_token(), &out, &err, &code, &why));
    check("says nothing of why", why, "");
    check("one that takes too long", !engine_capture("", sh("sleep 30"), "", 200, {}, &out, &err, &code, &why));
    check("says so", why, "it took too long");
    check("one that is not there", !engine_capture("", {"/no/such/program"}, "", 0, {}, &out, &err, &code, &why));
    check("says why", !why.empty());

    EngineSpec slow;
    slow.argv = sh("sleep 0.3");
    const std::shared_ptr<Engine> e = Engine::run(std::move(slow), {}, {});
    check("waited for however long it takes", e->wait(-1) && !e->running());
}

static void talking() {
    // What is written before it runs, and more than its pipe holds while it
    // reads nothing, gets there in order, and waits for nobody here.
    ChildLink c;
    c.write("first\n");
    std::string why;
    ProcessSpec spec;
    spec.argv = sh("sleep 0.5; cat; echo oops >&2; exit 7");
    spec.group = true;
    check("it starts", c.start(spec, &why));
    const std::string big(1 << 20, 'y');
    const i64 from = process_now_ms();
    c.write(big);
    c.write("\nlast");
    check("writing does not wait", process_now_ms() - from < 300);
    c.close_in();
    std::string got;
    c.read({}, {.out = [&](std::string_view b) { return got += b, true; }, .err = {}, .due = {}});
    check("all of it came back", got == "first\n" + big + "\nlast");
    check("its last words", c.errors(), "oops\n");
    check("its status", std::to_string(c.end(1000, 5000)), "7");
    check("asked again, the same", std::to_string(c.wait(0)), "7");
    c.shut();

    // A stop is heard at once, though it says nothing; and it ends with what it started.
    ChildLink quiet;
    spec.argv = sh("trap '' TERM; sleep 60 & echo $!; wait; wait");
    check("another starts", quiet.start(spec, &why));
    std::string said;
    std::stop_source stop;
    std::jthread stopper([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
        stop.request_stop();
    });
    const i64 then = process_now_ms();
    quiet.read(stop.get_token(), {.out = [&](std::string_view b) { return said += b, true; }, .err = {}, .due = {}});
    check("the stop is heard at once", process_now_ms() - then < 3000);
    quiet.shut();
    check("it is killed", std::to_string(quiet.end(100)), std::to_string(128 + SIGKILL));
    for (int i = 0; i < 300 && !gone(static_cast<pid_t>(std::atoi(said.c_str()))); ++i) ::usleep(10'000);
    check("what it started too", gone(static_cast<pid_t>(std::atoi(said.c_str()))));

    // Lines cut out of pieces.
    LineCut cut;
    std::string lines;
    for (const char* piece : {"a", "b\nc\r", "\n\nd"}) cut.feed(piece, [&](std::string_view l) { lines += "[" + std::string(l) + "]"; });
    check("whole lines", lines + cut.rest(), "[ab][c][]d");
}

int main() {
    ending();
    saying();
    talking();
    std::printf(failed ? "%d failed\n" : "all passed\n", failed);
    return failed ? 1 : 0;
}
