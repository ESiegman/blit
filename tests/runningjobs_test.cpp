// The list of what blit runs in the background (src/editor/runningjobs.hpp):
// each row its own number, time, progress and stop; the work with no name of
// its own under the note said as it began; the words the tests' waits read.
#include <cstdio>

#include "runningjobs.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

static u64 now = 1'000'000'000'000ull;
static void pass(double seconds) { now += static_cast<u64>(seconds * 1e9); }

// The rows as they are shown, those that can be stopped with a *.
static std::string rows(RunningJobs& jobs) {
    std::string out;
    for (const RunningJob& j : jobs.list()) out += (out.empty() ? "" : " | ") + running_line(j, now) + (j.can_stop ? "*" : "");
    return out;
}

static std::string waits(RunningJobs& jobs) {
    std::string out;
    for (const std::string& w : jobs.waits()) out += (out.empty() ? "" : ", ") + w;
    return out;
}

static void named() {
    RunningJobs jobs([] { return now; });
    // Two of the same name: two rows, and only the one asked is stopped.
    std::string stopped;
    JobFacts f;
    f.name = "Check of app", f.kind = "check";
    f.stop = [&] { stopped += "a"; };
    const u64 a = jobs.begin(f);
    pass(5);
    f.machine = "box", f.progress = [] { return std::string("run 3"); };
    f.stop = [&] { stopped += "b"; };
    const u64 b = jobs.begin(f);
    pass(60);
    check("each with its time, its machine and how far it is", rows(jobs), "Check of app on box (1:00): run 3* | Check of app (1:05)*");
    check("the second stopped", jobs.stop(b));
    check("alone", stopped, "b");
    check("on the list until it has ended", rows(jobs), "Check of app on box (1:00): run 3* | Check of app (1:05)*");
    jobs.end(b);
    check("the other goes on", rows(jobs), "Check of app (1:05)*");
    check("the number of one that has ended stops nothing", !jobs.stop(b) && stopped == "b");
    jobs.end(a);
    const u64 c = jobs.begin({.name = "Check of app"});
    check("nor is it given again", c != a && c != b && !jobs.stop(a));
    check("one with no stop is not stopped", !jobs.stop(c));
    jobs.set_stop(c, [&] { stopped += "c"; });
    check("but once its stop is known", jobs.stop(c) && stopped == "bc");
}

static void asked_after() {
    RunningJobs jobs([] { return now; });
    // One that is asked whether it lives; one at a time by its key.
    bool live = true;
    jobs.begin({.name = "Recording", .key = "ppk2", .live = [&] { return live; }});
    pass(3600 + 125);
    check("hours", rows(jobs), "Recording (1:02:05)");
    check("nothing waits for what goes on as long as it is let", waits(jobs), "");
    jobs.begin({.name = "Recording again", .key = "ppk2", .live = [&] { return live; }});
    check("the next takes its place", rows(jobs), "Recording again (0:00)");
    live = false;
    check("and it goes once it has ended", rows(jobs), "");
    check("its key free again", !jobs.has("ppk2"));

    // A word followed: a row while it is on, its time from when it was first.
    jobs.follow({"git"});
    pass(2);
    jobs.follow({"git"});
    check("a word", rows(jobs), "git (0:02)");
    const u64 id = jobs.begin({.name = "Fetching the project", .waits = {"git"}});
    check("said better by another row", rows(jobs), "Fetching the project (0:00)");
    check("and waited for once", waits(jobs), "git");
    jobs.end(id);
    check("as it was", rows(jobs), "git (0:02)");
    jobs.follow({});
    check("off", rows(jobs) + waits(jobs), "");
}

static void notes() {
    RunningJobs jobs([] { return now; });
    std::string stopped;
    // Work for minutes: its note stays, whatever else is said meanwhile.
    jobs.turn();
    jobs.note("Reading the history\u2026");
    const u64 git = jobs.work("git log", {"programs"}, [&] { stopped += "git "; });
    jobs.turn();
    check("the work is said by its note, and stopped by it", rows(jobs), "Reading the history (0:00)*");
    pass(90);
    jobs.said_other();
    check("after 90 s, and another message", rows(jobs), "Reading the history (1:30)*");
    // A second, from another event: neither ends the other.
    jobs.turn();
    const u64 thread = jobs.work("work of blit's own", {"threads"});
    jobs.note("Reading the design\u2026");  // (said after it began)
    jobs.turn();
    check("two, the newest first; a thread has no stop", rows(jobs), "Reading the design (0:00) | Reading the history (1:30)*");
    check("both waited for", waits(jobs), "programs, threads");
    const std::vector<RunningJob> now_on = jobs.list();
    check("the thread's not stopped", !jobs.stop(now_on[0].id) && stopped.empty());
    check("the program's is", jobs.stop(now_on[1].id));
    check("alone", stopped, "git ");
    // What comes of the work goes on under the same note.
    u64 next = 0;
    jobs.work_over(git, [&] { next = jobs.work("git show", {"programs"}); });
    pass(30);
    check("the next step of it", rows(jobs), "Reading the design (0:30) | Reading the history (2:00)");
    jobs.work_over(next, [&] { jobs.said_other(); });
    check("what it came to takes it down, and no other", rows(jobs), "Reading the design (0:30)");
    jobs.work_over(thread, {});
    check("ended with nothing said: gone, its 20 s over", rows(jobs), "");

    // A note no work is known of: 20 s, or the next message.
    jobs.turn();
    jobs.note("Joining\u2026");
    jobs.turn();
    check("nothing waits for it", waits(jobs), "");
    pass(19);
    check("still there", rows(jobs), "Joining (0:19)");
    pass(1);
    check("20 s", rows(jobs), "");
    jobs.note("Joining\u2026");
    jobs.said_other();
    check("or what is said next", rows(jobs), "");
    // Taken down by its words.
    jobs.note("Fetching a\u2026"), jobs.note("Fetching b\u2026"), jobs.note("Reading\u2026");
    jobs.note_off([](const std::string& t) { return t.starts_with("Fetching"); });
    check("taken down", rows(jobs), "Reading (0:00)");
    jobs.said_other();

    // The note of a job that has a row of its own: no second one, said before it or after.
    jobs.note("Checking app\u2026");
    const u64 job = jobs.begin({.name = "Check of app", .note = "Checking app\u2026"});
    check("one row", rows(jobs), "Check of app (0:00)");
    jobs.note("Checking app\u2026");
    check("still", rows(jobs), "Check of app (0:00)");
    jobs.end(job);
    // Work of no note: by what it is.
    jobs.turn();
    jobs.work("git status", {"programs"}, [] {});
    check("by itself", rows(jobs), "git status (0:00)*");
}

static void on_show() {
    RunningJobs jobs([] { return now; });
    check("nothing on show: no tick", jobs.tick_ms() == -1);
    (void)jobs.changed();
    jobs.begin({.name = "quiet", .quiet = true});
    check("a quiet one: neither", jobs.tick_ms() == -1);
    jobs.end(jobs.work("a file read", {}));
    check("nor is anything to be drawn for one", !jobs.changed());
    jobs.begin({.name = "loud"});
    check("for this there is, once", jobs.changed() && !jobs.changed());
    pass(0.4);
    const int ms = jobs.tick_ms();
    check("until its next second", ms > 590 && ms <= 601);
}

int main() {
    named();
    asked_after();
    notes();
    on_show();
    if (!failed) std::printf("ok\n");
    return failed ? 1 : 0;
}
