"""Run the test many times: one at a time, many at once or under rr (a
stand-in), from the one question to the tab of its failures, a seed run again
and debugged, the finished run opened again after a restart, and nothing left
behind. The tests run are stand-ins for GoogleTest and
pytest (the real pytest too, where it is installed), each with a race
planted in it that some seeds lose. Needs cmake, a C++ compiler and Python.
"""

import glob
import os
import re
import shutil
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import debug  # noqa: E402
import testing  # noqa: E402

cmake, run, out, said, last = testing.cmake, testing.run, testing.out, testing.said, testing.last

# A stand-in for GoogleTest: what blit asks of its programs.
GTEST_H = r"""#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
namespace testing {
struct Test { const char *suite, *name; void (*body)(); };
inline std::vector<Test>& tests() { static std::vector<Test> all; return all; }
inline int& failures() { static int n; return n; }
inline int& seed() { static int n; return n; }
struct Add { Add(const char* suite, const char* name, void (*body)()) { tests().push_back({suite, name, body}); } };
inline void expect(bool ok, const char* file, int line, const std::string& what) {
    if (!ok) std::printf("%s:%d: Failure\n%s\n\n", file, line, what.c_str()), ++failures();
}
template <class A, class B> void expect_eq(const A& a, const B& b, const char* as, const char* bs, const char* file, int line) {
    expect(a == b, file, line, std::string("Expected equality of these values:\n  ") + as + "\n    Which is: " + std::to_string(a) + "\n  " + bs);
}
inline int run_all(int argc, char** argv) {
    std::string filter, output;
    bool list = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--gtest_list_tests") list = true;
        if (a.rfind("--gtest_filter=", 0) == 0) filter = a.substr(15);
        if (a.rfind("--gtest_random_seed=", 0) == 0) seed() = std::atoi(argv[i] + 20);
    }
    if (!seed() && std::getenv("GTEST_RANDOM_SEED")) seed() = std::atoi(std::getenv("GTEST_RANDOM_SEED"));
    std::string suite;
    for (const Test& t : tests()) {
        const std::string id = std::string(t.suite) + "." + t.name;
        if (list) {
            if (suite != t.suite) std::printf("%s.\n", t.suite);
            suite = t.suite;
            std::printf("  %s\n", t.name);
        } else if (filter.empty() || (":" + filter + ":").find(":" + id + ":") != std::string::npos) {
            const int before = failures();
            std::printf("[ RUN      ] %s\n", id.c_str());
            std::fflush(stdout);
            t.body();
            std::printf("[  %s ] %s (0 ms)\n", failures() == before ? "     OK" : "FAILED ", id.c_str());
        }
    }
    return failures() ? 1 : 0;
}
}  // namespace testing
#define TEST(suite, name) static void suite##name(); static testing::Add add_##suite##name(#suite, #name, suite##name); static void suite##name()
#define EXPECT_EQ(a, b) testing::expect_eq(a, b, #a, #b, __FILE__, __LINE__)
"""

# The race: a reader that does not wait for the writer. Which of them goes
# first is the seed's to say: one in seven loses.
QUEUE_CPP = r"""#include <fcntl.h>
#include <gtest/gtest.h>
#include <signal.h>
#include <unistd.h>

#include <atomic>
#include <thread>

static void note(const char* where, const std::string& line) {
    if (const char* const path = std::getenv(where))
        if (FILE* const f = std::fopen(path, "a")) std::fprintf(f, "%s\n", line.c_str()), std::fclose(f);
}

TEST(Queue, Drains) {
    const bool lost = testing::seed() % 7 == 0;
    std::atomic<int> turn{0}, queued{0}, drained{0};
    std::thread writer([&] { while (turn != (lost ? 1 : 0)) std::this_thread::yield(); queued = 3; ++turn; });
    std::thread reader([&] { while (turn != (lost ? 0 : 1)) std::this_thread::yield(); drained = queued.load(); ++turn; });
    writer.join();
    reader.join();
    EXPECT_EQ(drained, 3);
}

// One that fails once in fifty, its address and folder each time others.
TEST(Queue, Once) {
    const std::string folder = std::getenv("TMPDIR") ? std::getenv("TMPDIR") : "/tmp";
    if (testing::seed() % 50 == 0) testing::expect(false, __FILE__, __LINE__, "slot 0x" + std::to_string(::getpid()) + " of " + folder + "/ring was empty after " + std::to_string(::getpid() % 90 + 2) + " ms");
}

// Each run has the temporary folder to itself: no other's file is in it.
TEST(Queue, KeepsItsFile) {
    const std::string folder = std::getenv("TMPDIR") ? std::getenv("TMPDIR") : "/tmp";
    EXPECT_EQ(::open((folder + "/queue.db").c_str(), O_CREAT | O_EXCL | O_WRONLY, 0600) >= 0, 1);
    note("STRESS_FOLDERS", folder);
}

// One that hangs, with a process of its own in a session of its own.
TEST(Queue, Waits) {
    note("STRESS_PIDS", std::to_string(::getpid()));
    if (::fork() == 0) {
        ::setsid();
        ::signal(SIGTERM, SIG_IGN);
        note("STRESS_PIDS", std::to_string(::getpid()));
        ::sleep(300);
        ::_exit(0);
    }
    ::sleep(300);
}

int main(int argc, char** argv) { return testing::run_all(argc, argv); }
"""

# A CTest test of no framework: its seed from the environment, and a file its
# fixture sets up before.
PLAIN_CPP = r"""#include <cstdio>
#include <cstdlib>
int main(int argc, char** argv) {
    const char* const seed = std::getenv("BLIT_TEST_SEED");
    FILE* const f = argc > 1 ? std::fopen(argv[1], "r") : nullptr;
    if (!f) return std::puts("no table set up"), 3;
    if (seed && std::atoi(seed) % 5 == 0) return std::puts("lookup: the table was read before it was sorted"), 1;
    return 0;
}
"""

QUEUE_CMAKE = """cmake_minimum_required(VERSION 3.21)
project(queue CXX)
set(CMAKE_CXX_STANDARD 17)
find_package(Threads REQUIRED)
enable_testing()
add_executable(queue queue.cpp)
target_include_directories(queue PRIVATE include)
target_link_libraries(queue Threads::Threads)
add_test(NAME queue COMMAND queue)
add_executable(lookup lookup.cpp)
add_test(NAME table COMMAND sh -c "echo made >> table.txt")
add_test(NAME table_gone COMMAND sh -c "cat table.txt >> tables.log; rm table.txt")
add_test(NAME lookup COMMAND lookup ${CMAKE_BINARY_DIR}/table.txt)
set_tests_properties(table PROPERTIES FIXTURES_SETUP table)
set_tests_properties(table_gone PROPERTIES FIXTURES_CLEANUP table)
set_tests_properties(lookup PROPERTIES FIXTURES_REQUIRED table)
add_test(NAME ports COMMAND lookup ${CMAKE_SOURCE_DIR}/CMakeLists.txt)
set_tests_properties(ports PROPERTIES RUN_SERIAL TRUE)
"""

# The same race in Python: the order drawn by random, which the seed is given
# to (one seed in two loses: of 20 in a row, none does once in a million).
TEST_CACHE = '''import os
import random
import tempfile
import threading


def test_filled():
    order = ["fill", "read"]
    if random.randrange(2) == 0:
        order.reverse()
    cache, seen, turns = {}, [], [threading.Event() for _ in range(3)]
    turns[0].set()

    def go(who, what):
        turns[order.index(who)].wait()
        what()
        turns[order.index(who) + 1].set()

    threads = [threading.Thread(target=go, args=a) for a in (("fill", lambda: cache.update(k=1)), ("read", lambda: seen.append(cache.get("k"))))]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    assert seen == [1]


def test_folder():
    with open(os.path.join(tempfile.gettempdir(), "cache.db"), "x"):
        pass
    if os.environ.get("STRESS_FOLDERS"):
        with open(os.environ["STRESS_FOLDERS"], "a") as f:
            f.write(tempfile.gettempdir() + "\\n")
'''

# A stand-in for pytest: its listing, plugins given by -p, and a failure as it prints one.
PYTEST_INIT = "def hookimpl(**kw):\n    return lambda f: f\n"
PYTEST_MAIN = r'''import importlib, os, sys, traceback, types

args = sys.argv[1:]
file = "tests/test_cache.py"
if "--collect-only" in args:
    print(file + "::test_filled\n" + file + "::test_folder\n\n2 tests collected in 0.00s")
    sys.exit(0)
plugins = [importlib.import_module(args[i + 1]) for i, a in enumerate(args) if a == "-p"]
for a in args:
    if a.startswith("--basetemp="):
        os.makedirs(a[11:])
tell = lambda hook, *what: [getattr(p, hook)(*what) for p in plugins if hasattr(p, hook)]
tell("pytest_configure", types.SimpleNamespace(option=types.SimpleNamespace()))
failed = []
for a in args:
    if "::" not in a:
        continue
    module = {"__name__": "test_cache"}
    source = open(file).read()
    exec(compile(source, file, "exec"), module)
    tell("pytest_runtest_setup", None)
    tell("pytest_runtest_call", None)
    try:
        module[a.split("::")[1]]()
    except Exception as e:
        line = traceback.extract_tb(e.__traceback__)[-1].lineno
        text = source.split("\n")[line - 1].strip()
        failed.append(a)
        print("F\n=========== FAILURES ===========\n>       %s\nE       %s: %s\n\n%s:%d: %s" % (text, type(e).__name__, str(e) or text, file, line, type(e).__name__))
print("=========== short test summary info ===========\n" + "\n".join("FAILED " + f for f in failed) if failed else ".")
print("%d failed in 0.01s" % len(failed) if failed else "1 passed in 0.01s")
sys.exit(1 if failed else 0)
'''


def ask(how):
    """The question answered."""
    return "command:Run the test many times…;text:%s;key:Return" % how


# A stand-in for rr: a recording is a folder, with what it ran in it.
RR = """#!/bin/sh
[ "$1 $2 $3" = "record --chaos -o" ] || exit 99
mkdir "$4" || exit 98
dir=$4
shift 4
echo "$*" >"$dir/events"
"$@"
"""


def rr(t, script=RR):
    """The environment with it on the PATH."""
    t.write("rr-bin/rr", script, 0o755)
    return {"PATH": t.path("rr-bin") + os.pathsep + t.env["PATH"]}


def queue(t):
    testing.setup(t)
    t.write("q/CMakeLists.txt", QUEUE_CMAKE)
    t.write("q/include/gtest/gtest.h", GTEST_H)
    t.write("q/lookup.cpp", PLAIN_CPP)
    f = t.write("q/queue.cpp", QUEUE_CPP)
    Q = t.path("q")
    cmake("-S", Q, "-B", Q + "/build")
    cmake("--build", Q + "/build", "-j", "2")
    return Q, f


def at(source, what):
    """vim's keys to the line that has it."""
    return "vim:%dG" % (source[: source.index(what)].count("\n") + 2)


def cache(t, where="c"):
    """A folder with the Python tests, its .venv's pytest the stand-in."""
    f = t.write(where + "/tests/test_cache.py", TEST_CACHE)
    C = t.path(where)
    debug.venv(C + "/.venv")
    site = glob.glob(C + "/.venv/lib/python*/site-packages")[0]
    t.write(site + "/pytest/__init__.py", PYTEST_INIT)
    t.write(site + "/pytest/__main__.py", PYTEST_MAIN)
    return C, f


def page(t, folder, file, script, env=None):
    """The tab's text once the runs have ended, its lines together."""
    lines = out(t, "workdir:%s;frame;testdump;%s;stressdump" % (folder, script), file, env=env)
    starts = [i for i, l in enumerate(lines) if l.startswith("Stress: ")]
    return "\n".join(lines[starts[-1]:]) if starts else "\n".join(lines)


def seeds(text):
    return [int(s) for s in re.findall(r"^    seed (\d+)", text, re.M)]


def left(t):
    """Folders of runs, still there."""
    return [f for d in (t.env.get("TMPDIR") or "/tmp", t.path("there")) for _, dirs, _ in os.walk(d) for f in dirs if re.fullmatch(r"blit-stress-\d+-\d+", f)]


def alive(path):
    """Of the processes that wrote themselves down, how many run (a zombie does not)."""
    n = 0
    for pid in open(path).read().split():
        try:
            os.kill(int(pid), 0)
        except OSError:
            continue
        try:
            if open("/proc/%s/stat" % pid).read().rsplit(")", 1)[1].split()[0] == "Z":
                continue
        except OSError:
            pass
        n += 1
    return n


def check_race(t, what, got, runs, name, message, loses):
    """A race found: all the runs made, and every seed that failed one that loses it."""
    n = len(seeds(got))
    first = got.split("\n")
    t.check(what + ": all its runs made", re.sub(r"( in \d+ seconds?)? \u00b7 .*", "", first[3]) if len(first) > 3 else got, "%d runs" % runs)
    t.check(what + ": named, and how it was run", " / ".join(first[:2]), "Stress: %s / %d runs, 4 at once, 60 s each, count every failure" % (name, runs))
    t.check(what + ": the seeds that fail are the race's", "some, each" if n and all(loses(s) for s in seeds(got)) else got, "some, each")
    t.check(what + ": the rate", ("%d failed, " % n in got) and "95% sure" in got, True)
    t.check(what + ": what it said, once for them all", [l for l in first if re.match(r"\d+ times? ", l)], ["%d time%s %s" % (n, "s " if n != 1 else "  ", message)])


def test_a_race_in_googletest(t):
    # One test of a GoogleTest program, 40 seeds four at a time.
    Q, f = queue(t)
    drains = at(QUEUE_CPP, "TEST(Queue, Drains)")
    got = page(t, Q, f, "%s;%s" % (drains, ask("40 runs, 4 at once, count every failure")))
    check_race(t, "a GoogleTest race", got, 40, "Drains", "queue.cpp:%d: Expected equality of these values: drained (0), 3" % (QUEUE_CPP[: QUEUE_CPP.index("EXPECT_EQ(drained")].count("\n") + 1), lambda s: s % 7 == 0)
    t.check("nothing left of the runs", left(t), [])
    # Until the first: no more than a few of the thousand.
    got = page(t, Q, f, "%s;%s" % (drains, ask("1000 runs, 4 at once, stop at first failure")))
    ended = int((re.search(r"^(\d+) runs?(?: in \d+ seconds?)? \u00b7", got, re.M) or [0, 9999])[1])
    t.check("stopped at the first failure", "within 20" if ended <= 20 and seeds(got) else got, "within 20")
    # The same seed: Enter once, x many times.
    b = t.blit(f, size="1200x800")
    b.do("workdir", Q)
    b("frame;testdump;%s;%s;stressdump" % (drains, ask("20 runs, 4 at once, count every failure")))
    seed = seeds("\n".join(b("stressdump")))[0]
    got = "\n".join(b("key:Return;stressdump;frame;stressdump"))
    t.check("Enter: that seed once more", re.findall(r"seed (\d+) .*run again: (\w+)", got)[-1:], [(str(seed), "failed")])
    got = "\n".join(b("key:v;frame;docdump:0"))
    t.check("v: what that run said", "seed %d" % seed in "\n".join(b("docdump:30")) or got, True)
    b("key:cmd+w")
    got = "\n".join(b("key:x;stressdump"))
    t.check("x: that seed every time", "each with seed %d" % seed in got and "20 failed, 100%" in got or got, True)
    b.close()


def recent(b, more=""):
    """Recent runs' rows, the tests' (the builds before them left out)."""
    rows = [l for l in b("runsended;command:Filter the recent runs…;runswait;settle;frame;key:cmd+a;text:kind = test;key:Return;command:Show the recent runs;runswait;frame;%srunsdump" % more) if l.startswith("runs: ")]
    return [r for r in rows[-1][6:].split(" | ") if r] if rows else []


def test_once_in_fifty_each_way(t):
    # A test that fails once in fifty, found one at a time, many at once and
    # under rr by the one question, its failures one cause; each a finished
    # run that a new blit opens: the seed run again, the runs made again with
    # the same seeds, and rr's recording there to replay.
    Q, f = queue(t)
    env = rr(t)
    once = at(QUEUE_CPP, "TEST(Queue, Once)")
    b = t.blit(f, size="1300x800", env=env)
    b.do("workdir", Q)
    b("frame;testdump;" + once)
    found = {}
    for way, how in (("one at a time", "100 runs, one at a time, 60 s each, stop at first failure"), ("many at once", "1000 runs, 1 a core, 60 s each, stop at first failure"), ("under rr", "100 runs, one at a time, under rr, 60 s each, stop at first failure")):
        got = "\n".join(b("open:%s;frame;%s;command:Run the test many times…;text:%s;key:Return;stressdump" % (f, once, way)))
        got = got[got.rfind("Stress: "):]
        found[way] = seeds(got)
        t.check(way + ": found, and how it was run", ("Once\n" in got, " 1 failed, " in got or way == "many at once", [s % 50 for s in found[way]][:1]) if how.replace("1 a core", "at once") in got or " at once, 60 s each" in got or how in got else got, (True, True, [0]))
        b("runsended;runswait")
    folder = t.path("cache/rr")
    t.check("the recording went with its run", os.listdir(folder) if os.path.isdir(folder) else "no folder", [])
    # One cause, whatever the address, the folder and the time in it.
    got = "\n".join(b("open:%s;frame;%s;%s;stressdump" % (f, once, ask("200 runs, 8 at once, count every failure"))))
    t.check("one cause gives one group", [re.sub(r"0x\w+.*", "…", l) for l in got[got.rfind("Stress: "):].split("\n") if re.match(r"\d+ times? ", l)], ["4 times  queue.cpp:%d: slot …" % (QUEUE_CPP[: QUEUE_CPP.index("testing::expect(false")].count("\n") + 1)])
    b.close()

    b = t.blit(f, size="1300x800", env=env)
    b.do("workdir", Q)
    rows = recent(b)
    t.check("after a restart: four recent runs, the last first", [r.split(" ")[:2] for r in rows], [["test", "Once"]] * 4)
    for down, way in ((1, "under rr"), (2, "many at once"), (3, "one at a time")):
        recent(b, "key:Home;" + "key:Down;" * down)
        # (With a recording there are two files: the runs', and it.)
        got = "\n".join(b("key:o;settle;frame;%ssettle;runswait;stressdump" % ("text:stress.json;key:Return;" if way == "under rr" else "")))
        t.check(way + ": opened as it was", seeds(got[got.rfind("Stress: "):]), found[way])
        if way == "under rr":
            t.check("its recording is there, and its key", ("   recorded" in got, ", r replays its recording" in got), (True, True))
            said_ = last(b("key:r;settle;frame;stressdump"), said)
            t.check("r: given to rr", "rr replays on Linux alone" in said_ or ("rr cannot read " in said_ and "Once-run" in said_) or said_, True)
        got = "\n".join(b("key:Return;settle;testdump;stressdump;frame;stressdump"))
        t.check(way + ": its seed fails again", re.findall(r"seed (\d+) .*run again: (\w+)", got)[-1:], [(str(found[way][0]), "failed")])
    recent(b, "key:Home;key:Down;key:Down;key:Down;")
    got = "\n".join(b("key:shift+R;settle;testdump;stressdump"))
    t.check("run again from the list: the same seeds", seeds(got[got.rfind("Stress: "):]), found["one at a time"])
    t.check("a run more", len(recent(b)), 5)
    b.close()
    t.check("nothing left of the runs", left(t), [])


def test_the_real_rr(t):
    # rr itself, where it is and may count: the failing run recorded, kept
    # with its run, and replayed in the debugger by a blit opened later.
    real = shutil.which("rr", path=t.env["PATH"])
    if sys.platform != "linux":
        return t.skip("rr is Linux's")
    if not real:
        return t.skip("no rr")
    if not shutil.which("gdb"):
        return t.skip("no gdb")
    if subprocess.run([real, "record", "-o", t.path("rr-try"), "true"], env=t.env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode:
        return t.skip("rr cannot record here")
    Q, f = queue(t)
    once = at(QUEUE_CPP, "TEST(Queue, Once)")
    b = t.blit(f, size="1300x800")
    b.do("workdir", Q)
    b("frame;testdump;" + once)
    got = "\n".join(b(ask("100 runs, under rr") + ";stressdump"))
    got = got[got.rfind("Stress: "):]
    t.check("found under rr, and recorded", (" 1 failed, " in got, "   recorded" in got) if seeds(got) else got, (True, True))
    b("runsended;runswait")
    b.close()
    b = t.blit(f, size="1300x800")
    b.do("workdir", Q)
    recent(b, "key:Home;")
    b("key:o;settle;frame;text:stress.json;key:Return;settle;runswait;stressdump")
    got = "\n".join(b("key:r;debugwait:stopped;debugdump"))
    t.check("replayed in the debugger", bool(re.search(r"stopped \([a-z ]+\); stack: ", got)) or got, True)
    b.close()


def test_rr_that_cannot_record(t):
    # Not let to, or not there: said, and no failure of the test's.
    Q, f = queue(t)
    once = at(QUEUE_CPP, "TEST(Queue, Once)")
    env = rr(t, "#!/bin/sh\necho 'rr needs /proc/sys/kernel/perf_event_paranoid <= 1' >&2\nexit 1\n")
    got = page(t, Q, f, "%s;%s" % (once, ask("20 runs, under rr")), env=env)
    t.check("not let to", "rr cannot record here, so the test was not run: rr needs /proc/sys/kernel/perf_event_paranoid <= 1" in got or got, True)
    if not shutil.which("rr", path=t.env["PATH"]):
        lines = out(t, "workdir:%s;frame;testdump;%s;command:Run the test many times…;text:under rr;key:Return;frame;stressdump" % (Q, once), f)
        t.check("not there", last(lines, said) in ("blit: rr records on Linux alone", "blit: rr is not installed") or lines, True)
        t.check("and nothing run", lines[-1], "no stress test shown")


def test_the_programs_own_debugger(t):
    # d: the program in the debugger with the failing seed.
    debug.fake_setup(t)
    Q, f = queue(t)
    drains = at(QUEUE_CPP, "TEST(Queue, Drains)")
    b = t.blit(f, size="1200x800", env={"PATH": t.path("fake/bin") + os.pathsep + t.env["PATH"], "BLIT_FAKE_DAP_LOG": debug.flog(t)})
    b.do("workdir", Q)
    seed = seeds("\n".join(b("frame;testdump;%s;%s;stressdump" % (drains, ask("20 runs, 4 at once, count every failure")))))[0]
    b("key:d;debugwait:stopped;key:shift+F5;debugwait:idle")
    b.close()
    launch = "\n".join(debug.logged(t, "launch"))
    t.check("the test alone, its seed an argument", "--gtest_filter=Queue.Drains" in launch and "--gtest_random_seed=%d" % seed in launch or launch, True)
    t.check("and in the environment", "BLIT_TEST_SEED=%d" % seed in launch or '"BLIT_TEST_SEED":"%d"' % seed in launch or launch, True)


def test_a_folder_each(t):
    # 24 runs, 8 at once, each with a file of one name: none sees another's.
    Q, f = queue(t)
    folders = t.path("folders.txt")
    got = page(t, Q, f, "%s;%s" % (at(QUEUE_CPP, "TEST(Queue, KeepsItsFile)"), ask("24 runs, 8 at once, count every failure")), env={"STRESS_FOLDERS": folders})
    t.check("GoogleTest: none failed", "none failed" in got or got, True)
    all_of = open(folders).read().split()
    t.check("a temporary folder each, and none there after", (len(all_of), len(set(all_of)), [d for d in all_of if os.path.exists(d)], left(t)), (24, 24, [], []))
    os.remove(folders)
    C, f = cache(t)
    got = page(t, C, f, "%s;%s" % (at(TEST_CACHE, "def test_folder"), ask("24 runs, 8 at once, count every failure")), env={"STRESS_FOLDERS": folders})
    t.check("pytest: none failed", "none failed" in got or got, True)
    all_of = open(folders).read().split()
    t.check("and a temporary folder each", (len(all_of), len(set(all_of)), left(t)), (24, 24, []))


def test_nothing_left_running(t):
    # Tests that hang, each with a process in a session of its own that takes
    # no notice of SIGTERM: ended by s, by the time limit, and with blit.
    Q, f = queue(t)
    waits = at(QUEUE_CPP, "TEST(Queue, Waits)")
    pids = t.path("pids.txt")

    def started(n):
        return lambda: os.path.exists(pids) and len(open(pids).read().split()) >= n

    def begun():
        b = t.blit(f, size="1200x800", env={"STRESS_PIDS": pids})
        b.do("workdir", Q)
        b("frame;testdump;%s;%s" % (waits, ask("50 runs, 4 at once, 2 busy, count every failure")))
        for _ in range(100):
            if started(8)():
                break
            b("wait:100")
        t.check("four at once, each with its process", alive(pids), 8)
        return b

    b = begun()
    got = "\n".join(b("key:s;stressdump"))
    t.check("s: stopped, and said so", "Stopped after 0 runs" in got or got, True)
    t.check("no process left, and no folder", (alive(pids), left(t)), (0, []))
    b.close()
    os.remove(pids)
    begun().close()
    for _ in range(100):
        if not alive(pids) and not left(t):
            break
        time.sleep(0.1)
    t.check("blit closed over them: the same", (alive(pids), left(t)), (0, []))
    os.remove(pids)
    got = page(t, Q, f, "%s;%s" % (waits, ask("3 runs, 3 at once, 1 s each, count every failure")), env={"STRESS_PIDS": pids})
    t.check("each run's time limit", re.findall(r"stopped after 1 s", got), ["stopped after 1 s"] * 3)
    t.check("and none left of those", (alive(pids), left(t)), (0, []))


def test_a_race_in_pytest(t):
    testing.setup(t)
    C, f = cache(t)
    filled = at(TEST_CACHE, "def test_filled")
    got = page(t, C, f, "%s;%s" % (filled, ask("40 runs, 4 at once, count every failure")))

    def loses(seed):
        import random

        return random.Random(seed).randrange(2) == 0

    check_race(t, "a pytest race", got, 40, "test_filled", "test_cache.py:%d: AssertionError: assert seen == [1]" % (TEST_CACHE[: TEST_CACHE.index("    assert seen")].count("\n") + 1), loses)
    t.check("nothing left of the runs", left(t), [])
    b = t.blit(f, size="1200x800")
    b.do("workdir", C)
    seed = seeds("\n".join(b("frame;testdump;%s;%s;stressdump" % (filled, ask("20 runs, 4 at once, count every failure")))))[0]
    got = "\n".join(b("key:Return;stressdump;frame;stressdump"))
    t.check("Enter: that seed once more", re.findall(r"seed (\d+) .*run again: (\w+)", got)[-1:], [(str(seed), "failed")])
    b.close()


def test_debugging_a_pytest_seed(t):
    debug.wheel_setup(t)
    debug.fakedap(t)
    C, f = cache(t)
    log = t.path("dap.log")
    debug.unpacked(t, t.path("data/blit/debugpy/1.8.22"))
    b = t.blit(f, size="1200x800", env={"BLIT_FAKE_DAP_LOG": log})
    b.do("workdir", C)
    seed = seeds("\n".join(b("frame;testdump;%s;%s;stressdump" % (at(TEST_CACHE, "def test_filled"), ask("20 runs, 4 at once, count every failure")))))[0]
    b("key:d;debugwait:stopped;key:shift+F5;debugwait:idle")
    b.close()
    launch = "\n".join(l for l in open(log).read().split("\n") if l.startswith("launch"))
    t.check("d: pytest on the test, with the plugin that takes the seed", '"-p","blit_seed"' in launch and '"BLIT_TEST_SEED":"%d"' % seed in launch or launch, True)


def test_the_real_pytest(t):
    testing.setup(t)
    if not testing.has_pytest():
        t.skip("no pytest on %s" % t.machine)
    f = t.write("r/tests/test_cache.py", TEST_CACHE)
    got = page(t, t.path("r"), f, "%s;%s" % (at(TEST_CACHE, "def test_filled"), ask("24 runs, 4 at once, count every failure")))
    check_race(t, "the race, by the real pytest", got, 24, "test_filled", "test_cache.py:%d: assert [None] == [1]" % (TEST_CACHE[: TEST_CACHE.index("    assert seen")].count("\n") + 1), lambda s: __import__("random").Random(s).randrange(2) == 0)


def test_on_another_machine(t):
    # The scripts, the runs' folders and the processes there (tests/fake-ssh.sh's).
    testing.setup(t)
    C, _ = cache(t, "there/c")
    env = {"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there")}
    far = "ssh://box%s" % C
    lines = out(t, "remotewait;workdir:%s;frame;testdump;%s;%s;stressdump" % (far, at(TEST_CACHE, "def test_filled"), ask("20 runs, 4 at once, count every failure")), far + "/tests/test_cache.py", env=env)
    got = "\n".join(lines)
    t.check("found there", re.search("^20 runs", got, re.M) and len(seeds(got)) > 0 and "AssertionError: assert seen == [1]" in got or got, True)
    t.check("nothing left there", left(t), [])


def test_a_ctest_test_and_its_fixtures(t):
    # A plain CTest test: judged by ctest, its fixture set up once for all the
    # runs and cleared up after them.
    Q, f = queue(t)
    b = t.blit(f, size="1200x800")
    b.do("workdir", Q)
    # (The one chosen in the tab, not the one the editor's cursor is on.)
    b("frame;testdump;%s;command:Show Tests;frame;" % at(QUEUE_CPP, "TEST(Queue, Drains)") + "key:Down;" * 7 + "key:u;frame")
    got = "\n".join(b("text:20 runs, 4 at once, count every failure;key:Return;stressdump"))
    found = seeds(got)
    t.check("its seeds", (len(found), [s for s in found if s % 5]) if found else got, (4, []))
    t.check("what it said, not CTest's own words", "the table was read before it was sorted" in got or got, True)
    t.check("the table made once, and gone", (open(Q + "/build/tables.log").read(), os.path.exists(Q + "/build/table.txt")), ("made\n", False))
    b.close()
    b = t.blit(f, size="1200x800")
    b.do("workdir", Q)
    foot = "\n".join(b("frame;testdump;command:Show Tests;frame;" + "key:Down;" * 8 + "key:u;frame;findfoot"))
    t.check("one that is to run alone: offered so", "one at a time first, as it has RUN_SERIAL" in foot or foot, True)
    got = "\n".join(b("key:Return;stressdump"))
    t.check("and run so", "Stress: ports" in got and "100 runs, one at a time, " in got or got, True)
    b.close()


def test_the_question(t):
    # What it cannot read is said under it, with what was typed kept; what
    # cannot be run beside itself says why.
    Q, f = queue(t)
    drains = at(QUEUE_CPP, "TEST(Queue, Drains)")
    got = "\n".join(out(t, "workdir:%s;frame;testdump;%s;%s;frame;findfoot" % (Q, drains, ask("20 runs, 4 sideways")), f))
    t.check("a word it does not know, named", "sideways" in got.split("\n")[-1] or got, True)
    lines = out(t, "workdir:%s;frame;testdump;lua:blit.opt.test.stress_runs = 6;lua:blit.opt.test.stress_jobs = 2;lua:blit.opt.test.stress_seconds = 9;%s;command:Run the test many times…;text:many at once;key:Return;stressdump" % (Q, at(QUEUE_CPP, "TEST(Queue, KeepsItsFile)")), f)
    t.check("the settings are what it offers", [l for l in lines if l.startswith("6 runs, ")], ["6 runs, 2 at once, 9 s each, stop at first failure"])
    lines = out(t, "workdir:%s;frame;testdump;command:Run the test many times…;findprompt;finddump" % Q, f)
    t.check("no test at the cursor: the program F5 debugs", (bool(re.search(r"Run (queue|lookup) many times", "\n".join(lines))), [w for w in ("One at a time", "Many at once", "Under rr") if w in "\n".join(lines)]) if len(lines) > 1 else lines, (True, ["One at a time", "Many at once", "Under rr"]))
    empty = t.write("empty/notes.txt", "nothing to run\n")
    lines = out(t, "workdir:%s;frame;testdump;command:Run the test many times…" % t.path("empty"), empty)
    t.check("neither", last(lines, said), "blit: No test here (the cursor on one, or one chosen in the Tests tab), and no program chosen for F5")
