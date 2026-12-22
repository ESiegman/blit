// The performance HUD's figures and the ring of the last commands
// (perfhud.hpp), and a crash report of blit's own carrying them (crash.cpp):
// the ring kept in order as it wraps, the frame-time statistics, the
// subsystems' times (their own, without what is timed inside them), and
// the report's lines as the crash handler writes them (written here to a
// file, not in a crash) and as the readable report shows them.
#include <fcntl.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

#include "scratch.hpp"
#include "crash.hpp"
#include "fsio.hpp"
#include "perfhud.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, std::string_view got, std::string_view want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected [%.*s]\n    got      [%.*s]\n", what, static_cast<int>(want.size()), want.data(), static_cast<int>(got.size()), got.data());
    ++failed;
}
static void check(const char* what, double got, double want) {
    if (got > want - 1e-6 && got < want + 1e-6) return;
    std::printf("FAIL: %s\n    expected %g\n    got      %g\n", what, want, got);
    ++failed;
}

static u64 g_now = 0;
static u64 fake_clock() { return g_now; }

static std::string ring_text() {
    std::string out;
    for (u32 i = 0; i < perf::ring_kept(); ++i) {
        std::string_view t;
        perf::ring_at(i, nullptr, &t);
        out += (out.empty() ? "" : ",") + std::string(t);
    }
    return out;
}

// What crash_write writes, read back from a file.
static std::string crash_lines(u64 now) {
    std::string path_name = scratch_name("blit_perfhud_XXXXXX");
    char* const path = path_name.data();
    const int fd = ::mkstemp(path);
    if (fd < 0) return "(no temporary file)";
    perf::crash_write(fd, now);
    ::close(fd);
    std::string text;
    (void)fs_read(path, &text);
    ::unlink(path);
    return text;
}

int main() {
    // The ring: in order, the oldest let go as it wraps.
    perf::ring_clear();
    check("empty", std::to_string(perf::ring_kept()), "0");
    perf::note_command("Save");
    perf::note_command("Open a file\xE2\x80\xA6");
    perf::note_command("key Cmd+S");
    check("three, oldest first", ring_text(), "Save,Open a file\xE2\x80\xA6,key Cmd+S");
    perf::ring_clear();
    for (int i = 0; i < 100; ++i) perf::note_command("c" + std::to_string(i));
    check("100 noted, 64 kept", std::to_string(perf::ring_noted()) + " " + std::to_string(perf::ring_kept()), "100 64");
    std::string_view first, last;
    perf::ring_at(0, nullptr, &first);
    perf::ring_at(perf::kRing - 1, nullptr, &last);
    check("the oldest kept is the 37th", first, "c36");
    check("the newest last", last, "c99");
    check("none past the last", perf::ring_at(perf::kRing, nullptr, nullptr) ? "one" : "none", "none");
    std::string order_ok = "in order";
    for (u32 i = 0; i < perf::kRing; ++i) {
        std::string_view t;
        perf::ring_at(i, nullptr, &t);
        if (t != "c" + std::to_string(36 + i)) order_ok = "out of order at " + std::to_string(i);
    }
    check("every one in order across the wrap", order_ok, "in order");
    perf::ring_clear();
    perf::note_command(std::string(300, 'x'));
    perf::note_command("a\nb\tc");
    std::string_view cut, clean;
    perf::ring_at(0, nullptr, &cut);
    perf::ring_at(1, nullptr, &clean);
    check("long words cut to the slot", std::to_string(cut.size()), std::to_string(perf::kWords - 1));
    check("control characters made spaces", clean, "a b c");

    // The statistics of a row of numbers.
    float v[100], scratch[100];
    for (int i = 0; i < 100; ++i) v[i] = static_cast<float>(100 - i);  // (100 down to 1: the last is the smallest)
    perf::Stats st = perf::stats_of(v, 100, scratch);
    check("last", st.last, 1);
    check("avg", st.avg, 50.5);
    check("p99 of 1..100", st.p99, 99);
    check("max", st.max, 100);
    float one[1] = {7};
    st = perf::stats_of(one, 1, scratch);
    check("one: its p99 is itself", st.p99, 7);
    st = perf::stats_of(v, 0, scratch);
    check("none: nothing", std::to_string(st.frames) + (st.max == 0 && st.p99 == 0 ? " zero" : " not zero"), "0 zero");
    float spike[100];
    for (int i = 0; i < 100; ++i) spike[i] = 2;
    spike[20] = 40, spike[70] = 30;
    st = perf::stats_of(spike, 100, scratch);
    check("two spikes in 100: the p99 is the smaller", st.p99, 30);
    check("and the max the larger", st.max, 40);
    check("the average with them", st.avg, (98 * 2 + 70) / 100.0);

    // The subsystems' times, on a clock of the test's own.
    perf::set_clock(fake_clock);
    g_now = 1'000'000'000;
    perf::frame_end();
    check("off: no frame kept", std::to_string(perf::frame_count()), "0");
    perf::set_on(true);
    {
        const perf::Scope input(perf::kInput);
        g_now += 2'000'000;  // 2 ms of input
        {
            const perf::Scope lua(perf::kLua);
            g_now += 3'000'000;  // 3 of Lua, inside it: not the input's
        }
        g_now += 1'000'000;  // 1 more of input
    }
    {
        const perf::Scope render(perf::kRender);
        g_now += 5'000'000;
    }
    perf::move(perf::kRender, perf::kGlyphs, 1'500'000);  // (the renderer's own figure: 1.5 ms of it the glyphs)
    perf::move(perf::kRender, perf::kWait, 99'000'000);   // (more than it has: all of it, no more)
    {
        const perf::Scope idle(perf::kIdle);
        g_now += 100'000'000;  // waiting for an event: no frame's time
    }
    g_now += 500'000;  // 0.5 ms timed by no one: other
    perf::frame_end();
    check("one frame", std::to_string(perf::frame_count()), "1");
    check("input, its own time", perf::sys_last(perf::kInput), 3);
    check("Lua inside it", perf::sys_last(perf::kLua), 3);
    check("glyphs moved out of drawing", perf::sys_last(perf::kGlyphs), 1.5);
    check("drawing, the rest moved to the wait", perf::sys_last(perf::kRender), 0);
    check("the wait", perf::sys_last(perf::kWait), 3.5);
    check("idle", perf::sys_last(perf::kIdle), 100);
    check("other", perf::sys_last(perf::kOther), 0.5);
    check("the frame: the work, not the wait or idle", perf::frame_stats().last, 3 + 3 + 1.5 + 0.5);
    for (int i = 0; i < 9; ++i) {
        const perf::Scope layout(perf::kLayout);
        g_now += 1'000'000 * static_cast<u64>(i + 1);
        perf::frame_end();  // (inside the scope: its time so far, this frame's)
    }
    check("ten frames", std::to_string(perf::frame_count()), "10");
    check("layout's last", perf::sys_last(perf::kLayout), 9);
    check("layout's average over the ten", perf::sys_avg(perf::kLayout), 45.0 / 10);
    st = perf::frame_stats();
    check("the frames' last", st.last, 9);
    check("the frames' max", st.max, 9);
    check("the frames' average", st.avg, (8 + 45.0) / 10);
    check("frames in the last second: all ten", std::to_string(perf::fps()), "10");
    g_now += 2'000'000'000;
    check("two seconds on: none", std::to_string(perf::fps()), "0");
    for (u32 i = 0; i < perf::kFrames + 15; ++i) {
        g_now += 1'000'000;
        perf::frame_end();
    }
    check("the frames kept: at most kFrames", std::to_string(perf::frame_count()), std::to_string(perf::kFrames));
    check("the oldest kept: 1 ms", perf::frame_ms(0), 1);
    perf::set_on(false);
    check("off: let go", std::to_string(perf::frame_count()), "0");
    perf::set_clock(nullptr);

    // The crash report's lines: the frame, the memory, the commands with
    // how long before the crash each ran.
    perf::ring_clear();
    perf::note_frame(2'100'000);
    perf::note_memory(200u << 20, 300u << 20);
    perf::note_command("Save");
    perf::note_command("key Cmd+Shift+P");
    const u64 now = now_ns() + 1'500'000'000ull;  // (a second and a half after them)
    const std::string lines = crash_lines(now);
    check("the frame and the memory first", lines.substr(0, lines.find("cmd ")),
          "frame_us 2100\nframes 1\nresident " + std::to_string(200u << 20) + "\npeak " + std::to_string(300u << 20) + "\n");
    const std::string cmds = lines.substr(lines.find("cmd "));
    auto ago = [](const std::string& line) { return std::atoi(line.c_str() + 4); };
    const std::string c1 = cmds.substr(0, cmds.find('\n')), c2 = cmds.substr(cmds.find('\n') + 1);
    check("the commands, oldest first, their words", c1.substr(c1.find(' ', 4) + 1) + "|" + c2.substr(c2.find(' ', 4) + 1), "Save|key Cmd+Shift+P\n");
    check("each with how long before the crash (about 1500 ms)", ago(c1) >= 1490 && ago(c1) <= 1600 && ago(c2) >= 1490 && ago(c2) <= ago(c1) ? "yes" : c1 + " / " + c2, "yes");
    for (int i = 0; i < 70; ++i) perf::note_command("w" + std::to_string(i));
    const std::string wrapped = crash_lines(now_ns());
    size_t count = 0;
    for (size_t at = wrapped.find("\ncmd "); at != std::string::npos; at = wrapped.find("\ncmd ", at + 1)) ++count;
    check("a wrapped ring: its 64 newest", std::to_string(count) + (wrapped.find(" w5\n") == std::string::npos ? " w5 gone" : " w5 there") +
                                                (wrapped.find(" w69\n") != std::string::npos ? ", w69 last" : ""),
          "64 w5 gone, w69 last");

    // And the readable report: those lines as a person reads them.
    std::string dir_name = scratch_name("blit_perfhud_dirXXXXXX");
    char* const dir = dir_name.data();
    if (!::mkdtemp(dir)) {
        std::printf("FAIL: no temporary folder\n");
        return 1;
    }
    const std::string raw = std::string(dir) + "/blit-1-2.crash";
    const std::string report = "blit-crash 1\nversion 9.9\nwhen 1700000000\npid 42\nsignal SIGSEGV\naddress 0x0\nframe_us 2100\nframes 77\nresident " +
                               std::to_string(200u << 20) + "\npeak " + std::to_string(300u << 20) + "\ncmd 61500 Save\ncmd 1500 key Cmd+Shift+P\n";
    std::string why;
    (void)fs_write(raw, report, &why);
    const std::string txt_path = crash_report_readable(raw, &why);
    std::string txt;
    (void)fs_read(txt_path, &txt);
    check("the readable report: its frame and memory",
          txt.find("Its last frame took 2.1 ms (frame 77); memory in use 200 MB (the most it had been, 300 MB)\n") != std::string::npos ? "there" : txt, "there");
    const size_t at = txt.find("The last commands, oldest first:\n");
    check("its last commands, oldest first", at == std::string::npos ? txt : txt.substr(at, txt.find("\n\n", at) - at),
          "The last commands, oldest first:\n       61.5 s before  Save\n        1.5 s before  key Cmd+Shift+P");
    check("and what ended it, still first", txt.substr(0, txt.find('\n')), "blit 9.9 crashed: SIGSEGV at address 0x0");
    ::unlink(raw.c_str());
    ::unlink(txt_path.c_str());
    ::rmdir(dir);

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("perfhud: all passed\n");
    return failed ? 1 : 0;
}
