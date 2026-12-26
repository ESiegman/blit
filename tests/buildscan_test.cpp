// Where a build's output puts a problem (src/core/buildscan.cpp): a Python
// traceback at the program's own innermost frame, not a library's; a
// sanitizer's report in a project that is in a folder of the system's.
#include <cstdio>
#include <string>

#include "buildscan.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string found(const std::string& dir, const std::string& text) {
    BuildScan s(dir);
    s.feed(text);
    s.finish();
    std::string out;
    for (const BuildProblem& p : s.found()) out += (out.empty() ? "" : " | ") + p.path + ":" + std::to_string(p.line) + " " + p.message;
    return out;
}

static std::string traceback(std::initializer_list<const char*> frames) {
    std::string out = "Traceback (most recent call last):\n";
    int line = 0;
    for (const char* f : frames) out += "  File \"" + std::string(f) + "\", line " + std::to_string(++line) + ", in f\n    call()\n    ^^^^\n";
    return out + "ValueError: bad\n";
}

int main() {
    const char *json = "/usr/lib/python3.12/json/__init__.py", *decoder = "/usr/lib/python3.12/json/decoder.py";
    check("raised in Python's own library: where it was called", found("/w", traceback({"/w/main.py", "/w/load.py", json, decoder})), "/w/load.py:2 ValueError: bad");
    check("in a package, of the project's own environment too", found("/w", traceback({"/w/main.py", "/w/.venv/lib/python3.12/site-packages/pkg/a.py"})), "/w/main.py:1 ValueError: bad");
    check("a library that calls the program back", found("/w", traceback({"/w/main.py", json, "/w/hook.py"})), "/w/hook.py:3 ValueError: bad");
    check("called by a library first", found("/w", traceback({json, "/w/hook.py", decoder})), "/w/hook.py:2 ValueError: bad");
    check("nothing but libraries: the innermost", found("/w", traceback({json, decoder})), "/usr/lib/python3.12/json/decoder.py:2 ValueError: bad");
    check("a Mac's framework", found("/w", traceback({"/w/main.py", "/Library/Frameworks/Python.framework/Versions/3.12/lib/python3.12/json/decoder.py"})), "/w/main.py:1 ValueError: bad");
    check("a project inside such a folder is still the program's own", found("/opt/lib/python3/w", traceback({"/opt/lib/python3/w/main.py", decoder})), "/opt/lib/python3/w/main.py:1 ValueError: bad");
    check("one after another: each its own", found("/w", traceback({"/w/a.py", decoder}) + traceback({decoder})), "/w/a.py:1 ValueError: bad | /usr/lib/python3.12/json/decoder.py:1 ValueError: bad");

    const auto report = [](const std::string& first, const std::string& second) {
        return "==7==ERROR: AddressSanitizer: heap-buffer-overflow on address 0x6 at pc 0x1 bp 0x2 sp 0x3\nREAD of size 4 at 0x6 thread T0\n    #0 0x1 in copy " + first + ":9:1\n    #1 0x2 in main " + second +
               ":5:12\nSUMMARY: AddressSanitizer: heap-buffer-overflow\n";
    };
    const std::string what = " AddressSanitizer: heap-buffer-overflow: READ of size 4";
    check("a container's /usr/src/app", found("/usr/src/app", report("/usr/include/c++/16/bits/copy.h", "/usr/src/app/a.c")), "/usr/src/app/a.c:5" + what);
    check("a project in /opt", found("/opt/thing", report("/opt/other/lib.c", "/opt/thing/a.c")), "/opt/thing/a.c:5" + what);
    check("a project elsewhere: the system's frames passed over", found("/w", report("/usr/src/app/a.c", "/w/a.c")), "/w/a.c:5" + what);

    // CTest's lines: its tests are those of the folder it says it tests.
    BuildScan tests("/w");
    tests.feed("Test project /w/build-asan\n    Start 1: math\n1/1 Test #1: math ...   Passed    0.01 sec\n\nTotal Test time (real) =   0.02 sec\n");
    tests.feed("[ RUN      ] Add.Small\n[       OK ] Add.Small (0 ms)\n");
    tests.finish();
    std::string went;
    for (const BuildScan::TestResult& r : tests.test_results()) went += r.name + " in " + (r.dir.empty() ? "?" : r.dir) + "; ";
    check("CTest's folder, and none once it has ended", went, "math in /w/build-asan; Add.Small in ?; ");

    // Words any script may say are no board being flashed; after the tool's own, they are its.
    const auto flashed = [](const std::string& text) {
        BuildScan s("/w");
        s.feed(text);
        return s.progress().engine;
    };
    check("a script that wrote a file", flashed("Wrote 4096 bytes to a.bin\nverified 12 bytes in 1s\n"), "");

    if (!failed) std::puts("buildscan_test: ok");
    return failed ? 1 : 0;
}
