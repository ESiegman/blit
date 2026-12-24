// The trace of the scripts' events (src/editor/scripttrace.hpp): what is a
// row, what is of an event under way, the same again folded into one, and
// the Script events tab's text.
#include "scripttrace.hpp"

#include <cstdio>
#include <cstdlib>
#include <ctime>

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static ScriptTrace::Hook hook(const char* place, u32 line, u64 ns, u32 fails = 0, const char* owner = "") {
    return {std::string("/c/") + place, place, line, owner, ns, fails};
}
static void run(ScriptTrace& t, ScriptTrace::Hook h, const char* what = "") {
    t.enter();
    t.call(std::move(h), what, 5000);
}
static std::string rows(const ScriptTrace& t) {
    std::string out;
    for (const ScriptTrace::Row& r : t.rows()) {
        out += (out.empty() ? "" : " | ") + std::string(r.depth, '>') + r.event + (r.about.empty() ? "" : "(" + r.about + ")") + (r.times > 1 ? "x" + std::to_string(r.times) : "");
        for (const ScriptTrace::Hook& h : r.hooks) out += " " + h.place + ":" + std::to_string(h.line) + "=" + std::to_string(h.ns) + (h.failed ? "!" : "");
        if (!r.handled) out += " -";
    }
    return out;
}

int main() {
    ::setenv("TZ", "UTC0", 1);
    ::tzset();
    ScriptTrace t;
    t.begin("BufWritePost", "a.md", 1000);
    run(t, hook("init.lua", 3, 100));
    run(t, hook("tidy.lua", 9, 2'000'000, 1, "tidy"));
    t.end();
    t.begin("BufEnter", "b.md", 2000), t.end();
    for (int i = 0; i < 3; ++i) run(t, hook("init.lua", 20, 10), "timer");
    check("events, their functions, other calls", rows(t), "BufWritePost(a.md) init.lua:3=100 tidy.lua:9=2000000! | BufEnter(b.md) - | timerx3 init.lua:20=30");

    ViewText v;
    std::vector<ScriptTraceLine> lines;
    scripttrace_text(&v, &lines, t, false);
    const std::string body = v.text.substr(v.text.find("\n\n") + 2);
    check("the tab", body,
          "00:00:01.000  BufWritePost  a.md  2.00 ms\n"
          "                   100 ns  init.lua:3\n"
          "                  2.00 ms  tidy.lua:9   tidy  failed\n"
          "00:00:02.000  BufEnter  b.md  nothing ran\n"
          "00:00:05.000  timer  \xC3\x97" "3\n"
          "                    30 ns  init.lua:20\n");
    check("its head", v.text.substr(0, v.text.find('\n')), "Script events \xC2\xB7 3 rows \xC2\xB7 2.00 ms in scripts");
    check("a line's function", std::to_string(lines[5].row) + "," + std::to_string(lines[5].hook), "0,1");
    v = {};
    scripttrace_text(&v, &lines, t, true);
    check("only what ran something", v.text.contains("BufEnter") ? "all" : "some", "some");

    // An event fired by a function called for another: under it, its time in the other's too.
    t.clear();
    t.begin("BufEnter", "a", 0);
    t.enter();
    t.begin("User", "Mine", 0);
    run(t, hook("in.lua", 1, 5));
    t.end();
    t.enter();  // (and one it calls through blit: in its own time)
    t.call(hook("other.lua", 1, 3), "x", 0);
    t.call(hook("out.lua", 7, 50), "", 0);
    t.end();
    check("one inside another", rows(t), "BufEnter(a) out.lua:7=50 | >User(Mine) in.lua:1=5");

    // The same event with another function is not the same again; paused, nothing is kept.
    t.clear();
    t.begin("A", "", 0), run(t, hook("a.lua", 1, 1)), t.end();
    t.begin("A", "", 0), run(t, hook("a.lua", 2, 1)), t.end();
    t.paused = true;
    t.begin("A", "", 0), run(t, hook("a.lua", 2, 1)), t.end();
    run(t, hook("a.lua", 2, 1), "timer");
    t.paused = false;
    check("another function, and paused", rows(t), "A a.lua:1=1 | A a.lua:2=1");
    for (size_t i = 0; i < ScriptTrace::kMost + 10; ++i) t.begin("E", std::to_string(i), 0), t.end();
    check("no more than so many", std::to_string(t.rows().size()), std::to_string(ScriptTrace::kMost));
    t.begin("B", "", 0);
    t.clear();
    run(t, hook("a.lua", 1, 1));
    t.end();
    check("cleared in the middle of one", rows(t), "");
    check("times", trace_time(12) + " " + trace_time(3400) + " " + trace_time(120'000) + " " + trace_time(1'240'000) + " " + trace_time(340'000'000) + " " + trace_time(2'100'000'000),
          "12 ns 3.4 \xC2\xB5s 120 \xC2\xB5s 1.24 ms 340 ms 2.10 s");
    if (!failed) std::printf("scripttrace: ok\n");
    return failed ? 1 : 0;
}
