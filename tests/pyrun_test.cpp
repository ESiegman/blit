// What blit's runner for Python programs writes (pyrun.hpp): the waits read
// into a profile, a lane a thread, and both reports, on a Python with an
// interpreter lock and on a free-threaded one.
#include <cstdio>
#include <string>

#include "profile.hpp"
#include "pyrun.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static void has(const char* what, const std::string& got, const std::string& part) {
    if (got.find(part) != std::string::npos) return;
    std::printf("FAIL: %s\n    expected to have %s\n    got      %s\n", what, part.c_str(), got.c_str());
    ++failed;
}

static void lacks(const char* what, const std::string& got, const std::string& part) {
    if (got.find(part) == std::string::npos) return;
    std::printf("FAIL: %s\n    expected not to have %s\n    got      %s\n", what, part.c_str(), got.c_str());
    ++failed;
}

// Two threads: one that ran and waited for the interpreter lock in work()
// (app.py:7), one that waited for another lock in guarded() (app.py:14),
// inside threading.py.
static const char* kWaits = R"({"blit_pyrun":"waits","python":"3.14.6","free":false,"gil_start":true,"gil_end":true,"seconds":2.0,
"exact":true,"clock":true,"switch_ms":5.0,
"threads":[{"name":"MainThread","run":1000000000,"core":0,"gil":1000000000,"lock":0,"call":0},
           {"name":"worker|1","run":500000000,"core":100000000,"gil":0,"lock":1400000000,"call":0}],
"frames":[["main","/t/my app.py",20],["work","/t/my app.py",7],["guarded","/t/my app.py",14],["Lock.acquire","/usr/lib/python3.14/threading.py",300],["crunch","/t/my app.py",30]],
"stacks":[[0,"gil",[0,1]],[1,"lock",[2,3]]],
"samples":[[0,1000,600000000],[1,1500,1400000000],[0,900000,400000000]],
"holders":[[4,750000000],[1,250000000]],
"modules":[{"name":"numpy._core","file":"/x/numpy.so","package":"numpy","version":"2.3.0","says":true,"abi3":false,"turned":null},
           {"name":"old_ext","file":"/x/old.so","package":"","version":"","says":null,"abi3":false,"turned":null},
           {"name":"stable","file":"/x/stable.abi3.so","package":"stable","version":"1.0","says":null,"abi3":true,"turned":null}],
"missed":false})";

static const char* kFree = R"({"blit_pyrun":"waits","python":"3.14.6","free":true,"gil_start":false,"gil_end":false,"seconds":1.0,
"exact":false,"clock":true,"switch_ms":5.0,"threads":[{"name":"MainThread","run":900000000,"core":0,"gil":0,"lock":100000000,"call":0}],
"frames":[["join","/t/app.py",3]],"stacks":[[0,"lock",[0]]],"samples":[[0,10,100000000]],"holders":[],"modules":[],"missed":true})";

static const char* kTurned = R"({"blit_pyrun":"waits","python":"3.14.6","free":true,"gil_start":false,"gil_end":true,"seconds":1.0,
"exact":true,"clock":true,"switch_ms":5.0,"threads":[{"name":"MainThread","run":900000000,"core":0,"gil":100000000,"lock":0,"call":0}],
"frames":[["f","/t/app.py",3]],"stacks":[[0,"gil",[0]]],"samples":[[0,10,100000000]],"holders":[],
"modules":[{"name":"_line_profiler","file":"/x/lp.so","package":"line_profiler","version":"5.1.0","says":false,"abi3":false,"turned":["/t/app.py",2]}],"missed":false})";

static const char* kObjects = R"({"blit_pyrun":"objects","python":"3.14.6","free":false,"seconds":1.5,"objects":3002,"bytes":3145728,"peak":4194304,"cut":false,
"holders":[["store.CACHE","dict",3000,2097152]],
"kept":[{"type":"store.Session","own":true,"count":3000,"bytes":2097152,"at":["/t/store.py",9],"ways":[["store.CACHE","[\u2026]",2900],["app.last","",100]],"more_ways":2,"growth":[0,500,1000,1500,2000,2500,2800,3000]},
        {"type":"list","own":false,"count":1,"bytes":80,"at":null,"ways":[["app.names","",1]],"more_ways":0,"growth":[]}],
"collections":4,"freed":1200,"looked":800,"left":10,"uncollectable":2,
"cycles":[["Node.parent \u2192 Node.children[\u2026] \u2192 Node",["/t/app.py",40],400,800,96000]]})";

static void waits() {
    Profile p;
    std::string why;
    check("the waits read", pyrun_waits_profile(kWaits, &p, &why) ? "yes" : why, "yes");
    p.finish();
    check("their kind and unit", p.kind + " " + p.unit + " " + p.backend, "waiting ns blit");
    std::string lanes;
    for (const ProfileThread& t : p.by_thread) lanes += t.name + "=" + std::to_string(t.weight) + " ";
    check("a lane for each thread that waited, with how long", lanes, "worker|1=1400000000 MainThread=1000000000 ");
    std::string line;
    for (const auto& [file, lines] : p.lines)
        for (const auto& [n, l] : lines) line += file + ":" + std::to_string(n) + "=" + std::to_string(l.total) + " ";
    has("the time at the line that waited", line, "/t/my app.py:7=1000000000 ");
    has("and at the line that called threading.py", line, "/t/my app.py:14=1400000000 ");

    const std::string md = pyrun_waits_markdown(kWaits, "app.py", "ssh://box");
    has("the report says how much of the time the interpreter lock took", md, "**Its threads waited 1.00 s for the interpreter lock**, 38% of the time they had Python to run.");
    has("each thread a row, its name not the table's marks", md, "| worker\\|1 | 500 ms (25%) | \xE2\x80\x93 | 1.40 s (70%) | 100 ms (5%) | \xE2\x80\x93 |");
    has("where the interpreter lock was waited for, a link with the machine's name", md, "- 1.00 s in `work` [my app.py:7](ssh://box/t/my%20app.py#L7)");
    has("another lock's wait: where the program is, not in threading.py", md, "- 1.40 s in `guarded` [my app.py:14]");
    has("who held the interpreter lock", md, "- 75%: `crunch` [my app.py:30]");
    has("a module that does not say it runs without the lock", md, "- `old_ext`\n");
    has("one built for the stable ABI", md, "- `stable` (stable 1.0): built for Python's stable ABI");
    has("one that says it runs without", md, "These say they run without it: `numpy._core` (numpy 2.3.0).");
    check("the summary", pyrun_summary(kWaits), "1.00 s waiting for the interpreter lock, 38% of the time its threads had Python to run");
}

static void free_threaded() {
    const std::string md = pyrun_waits_markdown(kFree, "app.py");
    has("free-threaded: said first", md, "Python 3.14.6, free-threaded, its interpreter lock off, 1.00 s with 1 thread.");
    has("nothing waits for the interpreter lock", md, "**No thread waits for the interpreter lock here: this Python runs without it.**");
    has("the other lock's waits are there", md, "- 100 ms in `join` [app.py:3](/t/app.py#L3)");
    has("nothing turned it on", md, "Nothing it loaded turned the lock on.");
    has("read from the lines, and said so", md, "read from the line it was at");
    has("threads left out, said", md, "did not start are left out");
    lacks("no holders where nobody waited", md, "Who held the interpreter lock");
    check("its summary", pyrun_summary(kFree), "no interpreter lock to wait for; 0.10 s waiting for other locks and threads");

    const std::string on = pyrun_waits_markdown(kTurned, "app.py");
    has("a lock turned on as it ran", on, "free-threaded, but its interpreter lock was turned on as it ran");
    has("by which module, imported where", on, "- `_line_profiler` (line\\_profiler 5.1.0) turned the lock on, imported at [app.py:2](/t/app.py#L2)");
}

static void objects() {
    const std::string md = pyrun_objects_markdown(kObjects, "app.py");
    has("how much was held", md, "**3,002 objects, 3.0 MB**");
    has("the variable that holds the most", md, "| `store.CACHE` | `dict` | 3,000 objects | 2.0 MB (67%) |");
    has("a kind of object, where it was made, and its growth", md, "- **3,000\xC3\x97 store.Session**, 2.0 MB, made at [store.py:9](/t/store.py#L9) \xE2\x96\x81\xE2\x96\x82\xE2\x96\x83\xE2\x96\x85\xE2\x96\x86\xE2\x96\x87\xE2\x96\x88\xE2\x96\x88\n");
    has("what keeps most of them", md, "  - kept by `store.CACHE[\xE2\x80\xA6]` (2,900 of them)\n  - kept by `app.last` (100 of them)\n  - and in 2 other ways\n");
    has("one that did not grow has no bars", md, "- **1\xC3\x97 list**, 80 B\n  - kept by `app.names`\n");
    has("the cycle's path, how many and where made", md, "- 400\xC3\x97 `Node.parent \xE2\x86\x92 Node.children[\xE2\x80\xA6] \xE2\x86\x92 Node`, 94 KB, made at [app.py:40](/t/app.py#L40)");
    has("what the collector did", md, "It freed 1,200 objects in 4 collections; 800 of the objects it found were looked at, 10 of them still waiting for it at the end.");
    has("what it could not free", md, "2 objects in `gc.garbage`");
    check("the summary", pyrun_summary(kObjects), "3,002 objects held at the end, 3.0 MB; the most by store.CACHE; 400 reference cycles seen");
}

static void broken() {
    Profile p;
    std::string why;
    check("objects are no waits", pyrun_waits_profile(kObjects, &p, &why) ? "read" : why, "not a Python program's waits as blit writes them");
    check("a stack whose frame is missing", pyrun_waits_profile(R"({"blit_pyrun":"waits","threads":[{"name":"a"}],"frames":[],"stacks":[[0,"gil",[3]]],"samples":[]})", &p, &why) ? "read" : why, "its frames do not match its stacks");
    check("a stack whose thread is missing", pyrun_waits_profile(R"({"blit_pyrun":"waits","threads":[],"frames":[],"stacks":[[0,"gil",[]]],"samples":[]})", &p, &why) ? "read" : why, "its threads do not match its stacks");
    check("no report of something else", pyrun_waits_markdown("{}", "x") + pyrun_objects_markdown("[1", "x") + pyrun_summary("words"), "");
}

int main() {
    waits();
    free_threaded();
    objects();
    broken();
    // The runner is there, and plain ASCII: it is written to other machines, whatever their locale.
    has("the runner", std::string(pyrun_helper().substr(0, 2000)), "blit");
    for (const char c : pyrun_helper())
        if (static_cast<unsigned char>(c) >= 0x80) {
            check("the runner in ASCII", "no", "yes");
            break;
        }
    if (!failed) std::printf("pyrun: all passed\n");
    return failed ? 1 : 0;
}
