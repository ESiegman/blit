// Recordings read, and programs recorded, with a stand-in for perf first on
// the PATH (src/core/profile.cpp): what a recording is of by its events,
// perf's text that cannot be written, how a program ended. And what the
// readers under them make of a few lines: the test needs no perf.
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>

#include "profile.hpp"

using namespace blit;

namespace {

int failed = 0;
std::string dir, given;  // the test's own folder; tests/profile

void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

void spill(const std::string& path, const std::string& text) { std::ofstream(path, std::ios::binary) << text; }

std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

// What the stand-in answers: its events' names, and the text of its script
// (`times` over).
void stand_in(const std::string& events, const std::string& text, int times = 1) {
    spill(dir + "/events", events);
    spill(dir + "/text", text);
    spill(dir + "/times", std::to_string(times) + "\n");
}

std::string read(const std::string& path) {
    Profile p;
    std::string why;
    if (!read_recording(path, {}, &p, &why)) return "no: " + why;
    return p.kind + ", " + std::to_string(p.weight) + " " + p.unit + " in " + std::to_string(p.samples);
}

void recordings() {
    const std::string faults = slurp(given + "/perf-page-faults.txt"), waits = slurp(given + "/perf-waits.txt"), time = slurp(given + "/perf-script.txt");
    const std::string data = dir + "/perf.data";
    spill(data, "PERFILE2");
    const u64 page = static_cast<u64>(::sysconf(_SC_PAGESIZE));
    stand_in("page-faults:u\n# Tip: use 'perf evlist --trace-fields' to show fields for tracepoint events\n", faults);
    check("page faults: memory, in bytes", read(data), "memory, " + std::to_string(20 * page) + " bytes in 20");
    stand_in("context-switches\ndummy:u\n", waits);
    check("context switches: waiting, how long each was", read(data), "waiting, 705000000 ns in 3");
    check("its switches asked for", slurp(dir + "/asked").find("--show-switch-events") != std::string::npos ? "yes" : "no", "yes");
    std::string no_switches;
    std::istringstream lines(waits);
    for (std::string l; std::getline(lines, l);)
        if (l.find("PERF_RECORD_SWITCH") == std::string::npos) no_switches += l + "\n";
    stand_in("cs:u\n", no_switches);
    check("without when each ran again: said", read(data),
          "no: its context switches do not say when each thread ran again, so not how long it waited: record with perf record -e context-switches -c 1 --switch-events -g");
    for (const char* events : {"cycles:P\n", "cycles:P\npage-faults\n", ""}) {
        stand_in(events, time);
        check("anything else: time", read(data).substr(0, 6), "time, ");
    }

    // perf's text over the largest file that may be written: the disk full.
    stand_in("cycles:P\n", time, 400);
    std::signal(SIGXFSZ, SIG_IGN);
    rlimit was{};
    ::getrlimit(RLIMIT_FSIZE, &was);
    rlimit small = was;
    small.rlim_cur = 64 * 1024;
    ::setrlimit(RLIMIT_FSIZE, &small);
    const std::string said = read(data);
    ::setrlimit(RLIMIT_FSIZE, &was);
    check("perf's text not all written: no profile of half of it", said.substr(0, 39), "no: perf's text could not be written to");
}

#if defined(__linux__)
// A program recorded by the stand-in, which runs it and ends as it did: the
// profile's note, or why there is none.
std::string recorded(const std::string& script, bool with_check, const std::string& input = {}) {
    const std::string program = dir + "/prog";
    spill(program, "#!/bin/sh\n" + script + "\n");
    ::chmod(program.c_str(), 0755);
    stand_in("cycles:P\n", slurp(given + "/perf-script.txt"));
    spill(dir + "/paranoid", "2\n");  // (what perf may record is not this machine's to say: Ubuntu's own is 4, nothing)
    ::setenv("BLIT_PERF_PARANOID", (dir + "/paranoid").c_str(), 1);
    ProfileRequest r;
    r.program = program;
    r.cwd = dir;
    r.input = input;
    if (with_check)
        r.check = [](const std::string& of) { return std::string(of.ends_with("/prog") ? "not the thread that asked" : "another program"); };
    ProfileJob job(std::move(r), [] {});
    for (int i = 0; i < 3000 && job.state() != ProfileJob::kDone && job.state() != ProfileJob::kFailed; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (job.state() != ProfileJob::kDone) return "no: " + job.error() + " (" + job.status() + ")";
    if (!input.empty()) return job.result()->args + ": " + job.result()->output;
    return job.result()->note;
}

void programs() {
    // (The sample's own note, of its source lines or its stacks, comes after.)
    const auto crash = [](const std::string& note) { return note.starts_with("The program crashed") ? note.substr(0, note.find(" while")) : std::string("no crash"); };
    check("ended well, having printed of crashes", crash(recorded("echo 'Segmentation fault'; echo 'Traceback (most recent call last):' >&2; echo 'no SIGSEGV here'", false)), "no crash");
    check("a wrong status is no crash", crash(recorded("echo 'the Aborted jobs: 0'; exit 3", false)), "no crash");
    check("ended by a signal", crash(recorded("kill -SEGV $$", false)), "The program crashed (SIGSEGV)");
    const std::string asked = recorded("exit 0", true);
    check("what is to be said first of it, asked before it is done", asked.substr(0, asked.find(';')), "not the thread that asked");
    spill(dir + "/its input", "one\ntwo\n");
    check("given a file as its input", recorded("while read -r l; do echo \"got $l\"; done", false, dir + "/its input"), "< its input: got one\ngot two\n");
    check("an input file that is not there", recorded("exit 0", false, dir + "/none"), "no: cannot read the input file " + dir + "/none (Failed)");
    check("one that is a folder", recorded("exit 0", false, dir), "no: cannot read the input file " + dir + " (Failed)");
    check("one on another machine", recorded("exit 0", false, "ssh://box/in.txt"), "no: The input file has to be on the program's own machine: ssh://box/in.txt (Failed)");
}
#endif

void crashes() {
    check("status 0: whatever it printed", crash_said("Assertion `x' failed.\nAborted (core dumped)\nSegmentation fault\n", 0), "");
    check("an assertion", crash_said("start\nprog: a.c:3: main: Assertion `n > 0' failed.\n", 128 + SIGABRT), "The program crashed (SIGABRT) while it was recorded: prog: a.c:3: main: Assertion `n > 0' failed.");
    check("a signal, nothing printed", crash_said("", 128 + SIGBUS), "The program crashed (SIGBUS) while it was recorded.");
    check("Ctrl-C's is none", crash_said("", 128 + SIGINT), "");
    check("Python's: what was raised, not a frame", crash_said("Traceback (most recent call last):\n  File \"a.py\", line 1, in <module>\n    f()\nValueError: no such thing\n", 1),
          "The program crashed while it was recorded: ValueError: no such thing.");
    check("a test that says its assertion failed", crash_said("Assertion failed: 1 of 3 tests\n", 1), "");
    check("Rust's panic", crash_said("thread 'main' panicked at src/main.rs:2:5:\nboom\n", 101), "The program crashed while it was recorded: thread 'main' panicked at src/main.rs:2:5:.");
    check("a shell's words for the program it ran", crash_said("run.sh: line 2: 41 Segmentation fault      (core dumped) ./a\nrun.sh: line 2: 41 Segmentation fault (core dumped)\n", 139),
          "The program crashed (SIGSEGV) while it was recorded.");
    // (Instruments: the status is xctrace's.)
    check("not known: a word of it is not enough", crash_said("checks for Segmentation fault: ok\nTraceback (most recent call last):\n  f()\nKeyError: handled\n", -1), "");
    check("not known: a runtime's last words", crash_said("libc++abi: terminating due to uncaught exception of type int\n", -1), "The program crashed while it was recorded: libc++abi: terminating due to uncaught exception of type int.");
}

// A tree's nodes under `n`: "f=40/10(g=30/30)", each its total and its own.
std::string tree(const Profile& p, u32 n) {
    std::string out;
    for (const u32 k : p.nodes[n].kids) {
        const std::string under = tree(p, k);
        out += (out.empty() ? "" : " ") + p.funcs[p.nodes[k].func].name + "=" + std::to_string(p.nodes[k].total) + "/" + std::to_string(p.nodes[k].self) + (under.empty() ? "" : "(" + under + ")");
    }
    return out;
}

// One function's paths merged: every caller's in one tree, a call of it
// inside itself left where it is, each thread's its own.
void focused() {
    Profile p;
    const auto add = [&](u64 tid, u64 w, const std::vector<std::string_view>& names) {
        std::vector<Profile::Frame> f;
        for (const std::string_view n : names) f.push_back({n, "/t/prog", {}, 0});
        p.add(f, w, tid, {}, 0.1 * static_cast<double>(p.samples));
    };
    add(1, 10, {"leaf", "solve", "a", "main"});
    add(1, 5, {"solve", "a", "main"});
    add(1, 20, {"leaf", "solve", "b", "main"});
    add(1, 7, {"other", "main"});
    add(2, 40, {"solve", "leaf", "solve", "work"});
    p.finish();
    u32 solve = 0, other = 0;
    for (u32 f = 0; f < p.funcs.size(); ++f) {
        if (p.funcs[f].name == "solve") solve = f;
        if (p.funcs[f].name == "other") other = f;
    }
    const Profile q = focus_profile(p, solve);
    check("every path to it merged", tree(q, 0), "solve=75/5(leaf=70/30(solve=40/40))");
    check("what it did in all, of the whole", std::to_string(q.nodes[0].total) + " of " + std::to_string(q.weight), "75 of 82");
    std::string threads;
    for (const ProfileThread& t : q.by_thread) threads += std::to_string(t.id) + ": " + std::to_string(q.nodes[t.root].total) + " " + tree(q, t.root) + "; ";
    check("and in each thread", threads, "1: 35 solve=35/5(leaf=30/30); 2: 40 solve=40/0(leaf=40/0(solve=40/40)); ");
    check("turned over: where its time went", tree(invert_profile(q), 0), "solve=45/45(leaf=40/0(solve=40/0)) leaf=30/30(solve=30/0)");
    check("one that calls nothing", tree(focus_profile(p, other), 0), "other=7/7");
}

void readers() {
    Profile p;
    std::string why;
    const std::string sample = "1000 \n\t  10 f+0x1 (/t/prog)\n\n";
    const std::string text = "prog 7 [001] 20.500000: " + sample + "prog 7 [000] 20.000000: " + sample + "prog 7 [001] 21.000000: " + sample;
    check("samples not in time's order: read", parse_perf_script(text, "", &p, &why) ? "yes" : why, "yes");
    char took[32];
    std::snprintf(took, sizeof took, "%.3f", p.seconds);
    check("how long it took: from the first of them all", took, "1.000");

    Profile all, held;
    const std::string alloc = "blit-alloc 1\nrate 65536\ntotal 300 3\ns 65536 100 0 10 20\na 10 0 /t/prog\t_ZN3app4makeEi\na 20 0 /t/prog\tmain\n";
    check("allocations: read", parse_alloc(alloc, {}, &all, &held, &why) ? "yes" : why, "yes");
    std::string names;
    for (const ProfileFunc& f : all.funcs)
        if (f.name.find("make") != std::string::npos) names += f.name;
    check("a name only dladdr knew, demangled", names, "app::make(int)");

    // Each frame with its binary written out in it, with no id.
    std::string un;
    for (const XctraceUnnamed& u : xctrace_unnamed("<row><backtrace><frame name=\"&lt;deduplicated_symbol&gt;\" addr=\"0x100003f40\"><binary name=\"spin\" load-addr=\"0x100000000\" path=\"/p/spin\"/></frame>"
                                                   "<frame name=\"&lt;deduplicated_symbol&gt;\" addr=\"0x200000040\"><binary name=\"lib\" load-addr=\"0x200000000\" path=\"/p/lib\"/></frame></backtrace></row>"))
        un += u.binary + " " + std::to_string(u.load) + " " + std::to_string(u.addrs.size()) + ";";
    check("unnamed frames, each binary its own", un, "/p/spin 4294967296 1;/p/lib 8589934592 1;");
}

}  // namespace

int main(int argc, char** argv) {
    given = argc > 1 ? argv[1] : "tests/profile";
    const char* tmp = std::getenv("TMPDIR");
    dir = std::string(tmp && *tmp ? tmp : "/tmp") + "/blit-recording-XXXXXX";
    if (!::mkdtemp(dir.data())) return std::printf("no folder %s\n", dir.c_str()), 1;
    std::filesystem::create_directories(dir + "/bin");
    spill(dir + "/bin/perf", "#!/bin/sh\n"
                             "d='" + dir + "'\n"
                             "echo \"$*\" >> \"$d/asked\"\n"
                             "case $1 in\n"
                             "evlist) cat \"$d/events\" ;;\n"
                             "script) i=0; read n < \"$d/times\"; while [ $i -lt $n ]; do cat \"$d/text\" || exit 1; i=$((i+1)); done ;;\n"
                             "record) while [ \"$1\" != -- ]; do shift; done; shift; \"$@\" ;;\n"
                             "esac\n");
    ::chmod((dir + "/bin/perf").c_str(), 0755);
    const char* path = std::getenv("PATH");
    ::setenv("PATH", (dir + "/bin:" + (path ? path : "/usr/bin:/bin")).c_str(), 1);
    crashes();
    readers();
    focused();
    recordings();
#if defined(__linux__)
    programs();
#endif
    std::filesystem::remove_all(dir);
    if (failed) return 1;
    std::printf("recording: all passed\n");
    return 0;
}
