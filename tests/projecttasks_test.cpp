// What the Build tab works out before it runs a task (taskplan.hpp,
// taskwatch.hpp, cleanenv.hpp): the order of what a task needs, with its
// services; the globs a task is watched by, and a burst of saves; what a
// clean run leaves out of the shell, and what its output says was hidden.
#include <cstdio>
#include <string>

#include "build.hpp"
#include "cleanenv.hpp"
#include "servicewait.hpp"
#include "taskplan.hpp"
#include "taskwatch.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, bool got) { check(what, got ? "true" : "false", "true"); }

static std::string join(const std::vector<std::string>& v, const char* sep = " ") {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : sep) + s;
    return out;
}

static BuildTask task(const char* name, std::vector<std::string> needs = {}, bool service = false, int port = 0) {
    BuildTask t;
    t.system = "Tasks", t.name = name, t.cmd = name;
    t.needs = std::move(needs);
    t.service = t.lasting = service;
    t.ready.port = port;
    return t;
}

static std::string plan(const std::vector<BuildTask>& tasks, const char* of, const std::string& up = {}, const std::string& starting = {}, bool apart = false) {
    const TaskPlan p = task_plan(tasks, tasks[static_cast<size_t>(task_named(tasks, of))], [&](const BuildTask& t) { return t.name == up ? ServiceNow::kUp : t.name == starting ? ServiceNow::kStarting : ServiceNow::kDown; }, apart);
    if (!p.error.empty()) return p.error;
    std::string out;
    const auto names = [&](const std::vector<int>& l) {
        for (const int i : l) out += tasks[static_cast<size_t>(i)].name + " ";
    };
    for (const TaskPlan::Service& s : p.services) {
        names(s.first);
        out += "[" + tasks[static_cast<size_t>(s.task)].name + (s.running ? " running" : "") + "] ";
    }
    names(p.first);
    return out + "-> " + of;
}

int main() {
    // ---- what a task needs
    const std::vector<BuildTask> t = {task("gen"), task("build", {"gen"}), task("db", {}, true, 5432), task("server", {"build", "db"}, true, 8080), task("test", {"build", "server"}), task("quiet", {"build"}, true), task("e2e", {"quiet", "build"}),
                                      task("a", {"b"}), task("b", {"a"}), task("lost", {"nowhere"})};
    check("nothing", plan(t, "gen"), "-> gen");
    check("a chain, in order", plan(t, "build"), "gen -> build");
    check("services, each after what it needs; nothing run twice", plan(t, "test"), "[db] gen build [server] -> test");
    check("one that answers is not started, nor what it needs", plan(t, "test", "server"), "gen build -> test");
    check("one that is starting is only waited for", plan(t, "test", "", "server"), "[server running] gen build -> test");
    check("after a service with nothing to wait for, its tasks run again", plan(t, "e2e"), "gen build [quiet] gen build -> e2e");
    check("in a copy, all of them", plan(t, "test", "", "", true), "[db] gen build [server] gen build -> test");
    check("a round", plan(t, "a"), "a needs itself: a needs b needs a");
    check("one that is not there", plan(t, "lost"), "No task called nowhere to run before lost");
    std::vector<BuildTask> gone = {task("fmt"), task("all", {"fmt"})};
    gone[0].missing = "clang-format is not installed";
    check("one whose tool is not there", plan(gone, "all"), "clang-format is not installed: fmt cannot run before all");

    // ---- globs
    check("a line of globs", join(watch_globs("src/**/*.{c,h}, *.py  !gen/"), "|"), "src/**/*.{c,h}|*.py|!gen/");
    const auto match = [](const char* globs, const char* path) { return watch_match(watch_globs(globs), path); };
    check("a name anywhere", match("*.py", "a/b/c.py") && match("*.py", "c.py") && !match("*.py", "c.pyc"));
    check("folders", match("src/**/*.c", "src/a.c") && match("src/**/*.c", "src/x/y/a.c") && !match("src/**/*.c", "lib/a.c") && !match("src/*.c", "src/x/a.c"));
    check("braces, sets, ?", match("*.{c,h}", "a.h") && match("t[0-9].c", "t5.c") && !match("t[0-9].c", "tx.c") && match("a?.c", "ab.c"));
    check("a folder's name", match("src/", "src/x/y.z") && !match("src/", "osrc/x"));
    check("left out, whatever the order", !match("!gen/ **/*", "gen/a.c") && match("!gen/ **/*", "b.c"));
    const auto skips = [](const char* globs, const std::string& name) {
        for (const std::string& s : watch_skipped(watch_globs(globs)))
            if (s == name) return true;
        return false;
    };
    check("tools' folders are not looked into, unless named", skips("**/*", "node_modules") && skips("**/*", ".git") && !skips("node_modules/x/*.js", "node_modules"));

    // ---- a burst
    constexpr u64 ms = 1'000'000;
    SaveBurst b;
    check("none yet", !b.any());
    b.heard(1000 * ms);
    b.heard(1200 * ms);
    check("not over while they come", std::to_string(b.left(1300 * ms) / ms), "150");
    check("over once it is quiet", b.left(1450 * ms) == 0);
    check("when it began", std::to_string(b.began() / ms), "1000");
    for (u64 at = 1200; at < 7000; at += 100) b.heard(at * ms);
    check("over in the end even if they go on", b.left(6000 * ms) == 0);

    // ---- a clean environment
    CleanRun r;
    r.root = "/p", r.copy = "/tmp/c", r.task = "make";
    r.vars = {"MODE=x"}, r.keep = {"LICENSE_FILE"};
    check("what is left out", join(clean_left_out({"HOME=/h", "PATH=/b", "CPATH=/i", "MODE=y", "MY_SDK=/s", "LICENSE_FILE=1", "BLIT_INIT=a", "SHLVL=1", "x=1"}, r)), "CPATH MY_SDK");
    check("the copy", clean_folder("/tmp/c"), "/tmp/c/w");
    const CleanLook look{[](const std::string& p) { return p == "gentool" || p == "mytool" ? std::string("/home/u/bin") : std::string(); }, [](const std::string& f) { return f == "gen.h" || f == "cfg/local.cfg" || f == "x.txt" || f == "dep.o"; }};
    check("a program only the shell finds",
          join(clean_findings("/bin/sh: 1: gentool: not found\nmake: mytool: No such file or directory\nmake: *** [Makefile:2: all] Error 127\nsh: other: command not found\n", {"CPATH"}, look), "; "),
          "gentool is in /home/u/bin, which only your shell puts on the PATH; mytool is in /home/u/bin, which only your shell puts on the PATH");
    check("variables", join(clean_findings("x\n[MY_SDK is set in your shell, not here: src/Makefile:3 names it]\n", {"CPATH", "MY_SDK"}, look), "; "),
          "MY_SDK is set only in your shell, and src/Makefile:3 names it; CPATH is set only in your shell (it adds folders of headers)");

    check("files",
          join(clean_findings("src/a.c:1:10: fatal error: gen.h: No such file or directory\ncat: cfg/local.cfg: No such file or directory\nFileNotFoundError: [Errno 2] No such file or directory: 'x.txt'\n"
                              "make: *** No rule to make target 'dep.o', needed by 'all'.  Stop.\ncat: gone: No such file or directory\n",
                              {"CPATH"}, look), "; "),
          "gen.h is in your project, but git ignores it; cfg/local.cfg is in your project, but git ignores it; x.txt is in your project, but git ignores it; dep.o is in your project, but git ignores it");

    // ---- a service's condition, in words
    ServiceReady ready;
    ready.port = 8080, ready.output = "listening";
    check("ready when", ready_words(ready), "port 8080, \"listening\" in its output");

    if (!failed) std::printf("projecttasks: all good\n");
    return failed ? 1 : 0;
}
