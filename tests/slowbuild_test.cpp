// Why a build is slow (ninjalog.hpp, slowbuild.hpp): Ninja's log cut into
// builds (a rebuild, a short build before a long one, a step with two
// outputs), its tools' output, the critical path through phony targets and
// the wait for a free job; compile commands grouped by target and flags;
// #include lines found among the files read; a slow header named from
// Clang's trace (both its forms) and from a compiler timed on each header
// (GCC's way: a timer that is made up); what a precompiled header and a
// unity build save, worked out by hand; and the page.
#include <cmath>
#include <cstdio>
#include <string>

#include "slowbuild.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, bool got) { check(what, got ? "true" : "false", "true"); }
static void has(const char* what, const std::string& text, const std::string& part) {
    if (text.find(part) != std::string::npos) return;
    std::printf("FAIL: %s\n    expected %s\n    in       %s\n", what, part.c_str(), text.c_str());
    ++failed;
}
static std::string num(double v) {
    char t[32];
    std::snprintf(t, sizeof t, "%.3f", v);
    return t;
}

static std::string steps_text(const std::vector<NinjaStep>& steps) {
    std::string t;
    for (const NinjaStep& s : steps) {
        if (!t.empty()) t += " ";
        for (size_t i = 0; i < s.outs.size(); ++i) t += (i ? "+" : "") + s.outs[i];
        t += ":" + std::to_string(s.start) + "-" + std::to_string(s.end) + (s.last ? "*" : "");
    }
    return t;
}

static void test_log() {
    check("a log with no steps", ninja_log_read("# ninja log v5\n").empty());
    check("one build, two outputs of one step as one", steps_text(ninja_log_read("# ninja log v5\n0\t100\t0\ta.o\taa\n5\t300\t0\tp.cc\tbb\n5\t300\t0\tp.h\tbb\n300\t420\t0\tapp\tcc\n")),
          "a.o:0-100* p.cc+p.h:5-300* app:300-420*");
    // (Built again: only a.o and app. b.o's time is still its last one's.)
    check("the last build marked, the others' last times kept", steps_text(ninja_log_read("# ninja log v5\n0\t100\t0\ta.o\taa\n5\t300\t0\tb.o\tbb\n300\t420\t0\tapp\tcc\n1\t90\t0\ta.o\taa\n90\t200\t0\tapp\tcc\n")),
          "a.o:1-90* b.o:5-300 app:90-200*");
    // (Its first step ends after the last build's last one: the time stamps,
    // in ns from Ninja 1.8 on, say it is another build.)
    const std::string t0 = "1797944757000000000", t1 = "1797944900000000000";
    check("a long build after a short one, by the time stamps", steps_text(ninja_log_read("# ninja log v7\n0\t100\t" + t0 + "\ta.o\taa\n0\t900\t" + t1 + "\tb.o\tbb\n")), "a.o:0-100 b.o:0-900*");
    // (Ninja 1.13's own log of two builds 1.2 s apart, the second's compiles
    // longer than that: only its link says that they are not the first's.)
    check("a build whose steps are longer than the time since the last one",
          steps_text(ninja_log_read("# ninja log v7\n0\t2\t1797946720622422518\tgen.h\t9e\n2\t39\t1797946720627374187\ta.o\t2c\n47\t113\t1797946720669084445\tapp\t39\n"
                                    "1\t1755\t1797946721841084515\tb.o\t9c\n0\t1764\t1797946721837084515\ta.o\t2c\n1764\t1835\t1797946723607259063\tapp\t39\n")),
          "a.o:0-1764* gen.h:0-2 b.o:1-1755* app:1764-1835*");
    // (An output that did not change keeps its old stamp, in Ninja before 1.12.)
    check("an older stamp among a build's", steps_text(ninja_log_read("# ninja log v5\n0\t100\t1797946720100000000\ta.o\taa\n10\t120\t1797940000000000000\tgen.h\tbb\n20\t900\t1797946720900000000\tb.o\tcc\n")),
          "a.o:0-100* gen.h:10-120* b.o:20-900*");
    check("one build's stamps are one build", steps_text(ninja_log_read("# ninja log v7\n0\t100\t" + t0 + "\ta.o\taa\n0\t900\t" + t0 + "\tb.o\tbb\n")), "a.o:0-100* b.o:0-900*");
}

static void test_tools() {
    const auto q = ninja_query_read("all:\n  input: phony\n    lib.a\n  outputs:\nlib.a:\n  input: ar\n    a.o\n    | tool\n    || gen\n  outputs:\n    all\na.cpp:\n  outputs:\n    a.o\n");
    std::string t;
    for (const auto& [out, in] : q) {
        t += out + "<";
        for (const std::string& i : in) t += i + ",";
        t += " ";
    }
    check("query: each target's inputs, what is made of it left out", t, "a.cpp< all<lib.a, lib.a<a.o,tool,gen, ");
    const auto targets = ninja_targets_read("a.o: CXX_COMPILER__app_Debug\nall: phony\n");
    check("targets and their rules", targets.size() == 2 && targets.at("all") == "phony" && targets.at("a.o") == "CXX_COMPILER__app_Debug");
    std::map<std::string_view, std::vector<std::string_view>> deps;
    ninja_deps_read("a.o: #deps 2, deps mtime 5 (VALID)\n    a.cpp\n    slow.hpp\n\nb.o: deps not found\nc.o: #deps 1, deps mtime 5 (STALE)\n    c.cpp\n", &deps);
    check("deps", deps.size() == 2 && deps["a.o"].size() == 2 && deps["a.o"][1] == "slow.hpp" && deps["c.o"][0] == "c.cpp");
}

static void test_path() {
    // gen.h, then a.o and b.o (which waits 20 ms for a job), then app; a
    // phony target stands between the objects and gen.h, and c.o was up to date.
    const std::vector<NinjaStep> steps = ninja_log_read("# ninja log v5\n0\t500\t0\tc.o\tcc\n0\t10\t0\tgen.h\t11\n10\t100\t0\ta.o\taa\n30\t230\t0\tb.o\tbb\n230\t260\t0\tapp\tdd\n");
    const std::map<std::string, std::vector<std::string>> inputs = {{"app", {"a.o", "b.o", "c.o"}}, {"a.o", {"a.cpp", "order"}}, {"b.o", {"b.cpp", "order"}}, {"order", {"gen.h"}}};
    const BuildPath p = build_path(steps, inputs);
    std::string t;
    for (const BuildPath::Step& s : p.steps) t += steps[s.step].outs[0] + "+" + std::to_string(s.waited) + " ";
    check("the critical path, with the wait for a job", t, "gen.h+0 b.o+20 app+0 ");
    check("its length, the clock's, the work, the steps, the jobs",
          std::to_string(p.ms) + " " + std::to_string(p.wall) + " " + std::to_string(p.work) + " " + std::to_string(p.ran) + " " + std::to_string(p.jobs), "240 260 330 4 2");
    check("with no graph: the longest step", build_path(steps, {}).steps.size() == 1);
    // (A graph that has since come to go round in a circle ends too.)
    check("a circle in the graph", std::to_string(build_path(steps, {{"a.o", {"b.o"}}, {"b.o", {"a.o"}}}).ms), "290");
}

// Three files of one target, in the project /p built in /p/b: each names
// slow.hpp (which names <vector>) and quick.hpp; c.cpp <regex> as well.
static const char* kLog = "# ninja log v5\n0\t2000\t0\tCMakeFiles/app.dir/a.cpp.o\taa\n0\t2100\t0\tCMakeFiles/app.dir/b.cpp.o\tbb\n0\t3000\t0\tCMakeFiles/app.dir/c.cpp.o\tcc\n3000\t3100\t0\tapp\tdd\n";

static std::string commands(const std::string& cc) {
    std::string t = "[";
    for (const char* f : {"a", "b", "c"})
        t += std::string(t.size() > 1 ? "," : "") + "{\"directory\":\"/p/b\",\"command\":\"ccache " + cc + " -Iinc -O2 -Werror -MD -MF CMakeFiles/app.dir/" + f + ".cpp.o.d -o CMakeFiles/app.dir/" + f + ".cpp.o -c /p/" + f +
             ".cpp\",\"file\":\"/p/" + f + ".cpp\"}";
    return t + ",{\"directory\":\"/p/b\",\"command\":\": && " + cc + " CMakeFiles/app.dir/a.cpp.o -o app\",\"file\":\"CMakeFiles/app.dir/a.cpp.o\"}]";
}

static bool read_file(const std::string& path, std::string* text) {
    if (path == "/p/slow.hpp") return *text = "#pragma once\n#include <vector>\n", true;
    if (path == "/p/quick.hpp") return *text = "#pragma once\n", true;
    if (path == "/p/c.cpp") return *text = "#include \"slow.hpp\"\n#include \"quick.hpp\"\n#include <regex>\n", true;
    if (path == "/p/a.cpp" || path == "/p/b.cpp") return *text = "#include \"slow.hpp\"\n#include \"quick.hpp\"\n#ifdef _WIN32\n#include <windows.h>\n#endif\n", true;
    return false;
}

static void fill(SlowBuild* b, const std::string& cc) {
    b->root = "/p", b->dir = "/p/b", b->system = "cmake", b->graph = true;
    b->steps = ninja_log_read(kLog);
    b->path = build_path(b->steps, {{"app", {"CMakeFiles/app.dir/a.cpp.o", "CMakeFiles/app.dir/b.cpp.o", "CMakeFiles/app.dir/c.cpp.o"}}});
    std::string text;
    for (const char* f : {"a", "b", "c"})
        text += std::string("CMakeFiles/app.dir/") + f + ".cpp.o: #deps 9, deps mtime 5 (VALID)\n    /p/" + f + ".cpp\n    ../slow.hpp\n    ../quick.hpp\n    /usr/include/c++/16/debug/vector\n    /usr/include/c++/16/vector\n" +
                (*f == 'c' ? "    /usr/include/c++/16/regex\n" : "") + "\n";
    std::map<std::string_view, std::vector<std::string_view>> deps;
    ninja_deps_read(text, &deps);
    b->units = slow_units(commands(cc), b->steps, deps, b->dir, &b->files);
    b->uses = header_uses(b->units, b->root, read_file);
}

static void test_units() {
    check("CMake's target", build_target_of("src/CMakeFiles/app.dir/sub/a.cpp.o"), "app");
    check("Meson's", build_target_of("src/tool.p/a.cpp.o"), "tool");
    check("neither's", build_target_of("obj/a.o"), "");
    SlowBuild b;
    fill(&b, "g++");
    check("the compiles, the link left out", std::to_string(b.units.size()), "3");
    if (b.units.size() != 3) return;
    check("one target's, compiled alike", b.units[0].group == b.units[2].group && b.units[0].target == "app");
    check("how long, and what it read", num(b.units[2].seconds) + " " + std::to_string(b.units[2].reads.paths.size()), "3.000 5");
    std::string t;
    for (const auto& [file, uses] : b.uses) {
        t += file + ":";
        for (const HeaderUse& u : uses.headers) t += " " + u.spelled + "=" + u.path;
        t += "\n";
    }
    check("the includes, found (what no compile read left out)", t,
          "/p/a.cpp: \"/p/slow.hpp\"=/p/slow.hpp \"/p/quick.hpp\"=/p/quick.hpp\n/p/b.cpp: \"/p/slow.hpp\"=/p/slow.hpp \"/p/quick.hpp\"=/p/quick.hpp\n"
          "/p/c.cpp: \"/p/slow.hpp\"=/p/slow.hpp \"/p/quick.hpp\"=/p/quick.hpp <regex>=/usr/include/c++/16/regex\n/p/quick.hpp:\n/p/slow.hpp: <vector>=/usr/include/c++/16/vector\n");
    std::string words;
    for (const std::string& w : probe_words(b.units[0].words, "/p/a.cpp")) words += w + " ";
    check("the command for another file: its flags alone", words, "g++ -Iinc -O2 -w ");
}

static void test_compilers() {
    const auto name = [](const char* program, const char* version) { const PchWay* w = pch_way(program, version); return std::string(w ? w->compiler : "none"); };
    check("compilers told apart", name("/usr/bin/g++-16", "") + " " + name("x86_64-linux-gnu-gcc", "") + " " + name("clang++-22", "") + " " + name("/usr/bin/c++", "Apple clang version 21.0.0") + " " +
                                      name("c++", "c++ (Ubuntu 16.2.0)\nCopyright (C) 2026 Free Software Foundation, Inc.") + " " + name("icc", ""),
          "GCC GCC Clang Clang GCC none");
}

// A compiler that takes 0.1 s to start, 1 s for slow.hpp's own lines, 0.2
// for <vector>, 0.5 for <regex> (0.1 of it <vector>'s again), 0.01 for quick.hpp.
struct Made : SlowTimer {
    std::vector<std::string> said;
    std::string refuses;  // (why it uses no precompiled header, if so)
    double read(const SlowUnit&, const std::vector<std::string>& includes) override {
        bool slow = false, vector = false, regex = false, quick = false;
        for (const std::string& i : includes) {
            if (i == "\"/p/slow.hpp\"") slow = vector = true;
            else if (i == "<vector>") vector = true;
            else if (i == "<regex>") regex = true;
            else if (i == "\"/p/quick.hpp\"") quick = true;
            else return -1;
        }
        return 0.1 + slow * 1.0 + vector * 0.2 + regex * (vector ? 0.4 : 0.5) + quick * 0.01;
    }
    bool precompiled(const SlowUnit& u, const std::vector<std::string>& includes, double* make, double* load, std::string* why) override {
        if (!refuses.empty()) return *why = refuses, false;
        *make = read(u, includes) + 0.3;
        *load = 0.15;
        return *make > 0;
    }
    bool enough(double) override { return false; }
    void doing(const std::string& what) override { said.push_back(what); }
};

static std::string costs(const SlowBuild& b) {
    std::string t;
    for (const HeaderCost& h : b.headers) t += h.path.substr(h.path.find_last_of('/') + 1) + " " + std::to_string(h.files) + "x" + num(h.own) + "/" + num(h.each) + " ";
    return t;
}

static void test_timed() {
    SlowBuild b;
    fill(&b, "g++-16");
    b.compiler = "GCC (`g++-16`)";
    has("the page before the timing", slow_build_markdown(b, 0), "Timing them with the compiler");
    Made t;
    slow_build_time(&b, t);
    check("each header: its own time, less what it includes", costs(b), "slow.hpp 3x1.000/1.200 vector 3x0.200/0.200 regex 1x0.500/0.500 quick.hpp 3x0.010/0.010 ");
    check("one target advised on", b.pch.size() == 1 && b.unity.size() == 1);
    if (b.pch.size() != 1 || b.unity.size() != 1) return;
    // slow.hpp and quick.hpp are read by all three (<vector> comes with
    // slow.hpp, <regex> is one file's): 1.21 s each. 3 x 1.21 - 3 x 0.05 - 1.61.
    std::string in;
    for (const std::string& h : b.pch[0].headers) in += h + " ";
    check("what to precompile", in, "/p/slow.hpp /p/quick.hpp ");
    check("what that saves", num(b.pch[0].saved), num(3 * 1.21 - 3 * 0.05 - 1.61));
    // Apart: 1.31 + 1.31 + 1.71; together 1.71: 2.62 for two files merged into a third.
    check("what a unity build saves", num(b.unity[0].saved), "2.620");
    const std::string md = slow_build_markdown(b, 0);
    has("the page names the header", md, "**Slowest header:** `slow.hpp` takes 1.0 s in each of 3 files, 3.0 s in all.");
    has("by GCC", md, "As GCC (`g++-16`) takes to read each alone");
    has("the critical path", md, "**Critical path:** 3.1 s in 2 steps");
    has("the most to save", md, "**Would save the most:** a unity build of `app`, about 2.6 s of compiling, 1.1 s on the clock with 2.3 steps at once.");
    has("how CMake is told of a precompiled header", md, "target_precompile_headers(app PRIVATE\n    \"${PROJECT_SOURCE_DIR}/slow.hpp\"\n    \"${PROJECT_SOURCE_DIR}/quick.hpp\")");
    has("and of a unity build", md, "set_target_properties(app PROPERTIES UNITY_BUILD ON)");
    b.system = "meson";
    has("how Meson is", slow_build_markdown(b, 0), "meson configure b -Dunity=on");
    b.system.clear();
    has("a build of no system known", slow_build_markdown(b, 0), "#include \"slow.hpp\"\n#include \"quick.hpp\"\n");
}

// Clang's trace of one file, slow.hpp in it 1.2 s with <vector>'s 0.2 (which
// reads bits/x.h), quick.hpp 0.01. `pairs`: as Clang 19 and later write a file's parse.
static std::string trace(bool pairs) {
    std::string t = "{\"traceEvents\":[";
    const auto source = [&](const char* path, int ts, int dur) {
        const std::string at = "\"pid\":1,\"tid\":1,\"name\":\"Source\"", detail = std::string(",\"args\":{\"detail\":\"") + path + "\"}";
        if (pairs) t += "{" + at + ",\"ph\":\"b\",\"id\":0,\"ts\":" + std::to_string(ts) + detail + "},{" + at + ",\"ph\":\"e\",\"id\":0,\"ts\":" + std::to_string(ts + dur) + "},";
        else t += "{" + at + ",\"ph\":\"X\",\"ts\":" + std::to_string(ts) + ",\"dur\":" + std::to_string(dur) + detail + "},";
    };
    source("/usr/include/c++/16/bits/x.h", 2000, 100000);
    source("/usr/include/c++/16/vector", 1500, 200000);
    source("../slow.hpp", 1000, 1200000);
    source("../quick.hpp", 1201000, 10000);
    return t + "{\"pid\":1,\"tid\":1,\"ph\":\"X\",\"name\":\"Frontend\",\"ts\":900,\"dur\":1300000},{\"pid\":1,\"tid\":1,\"ph\":\"X\",\"name\":\"Backend\",\"ts\":1400000,\"dur\":500000},"
               "{\"pid\":1,\"tid\":1,\"ph\":\"X\",\"name\":\"ExecuteCompiler\",\"ts\":0,\"dur\":1900000},{\"pid\":1,\"tid\":2,\"ph\":\"X\",\"name\":\"Total Source\",\"ts\":0,\"dur\":9}],\"beginningOfTime\":1}";
}

static void test_traced() {
    for (const bool pairs : {false, true}) {
        SlowBuild b;
        fill(&b, "clang++");
        TraceCompile t;
        check("a trace read", trace_compile_read(trace(pairs), "/p/b", &t));
        check("its parts", num(t.seconds) + " " + num(t.front) + " " + num(t.back), "1.900 1.300 0.500");
        b.traces["CMakeFiles/app.dir/a.cpp.o"] = t;
        check("one trace of three: not enough", !slow_headers_traced(&b));
        for (const SlowUnit& u : b.units) b.traces[u.out] = t;
        check("the headers' costs from the traces", slow_headers_traced(&b));
        check(pairs ? "from pairs" : "from whole spans", costs(b), "slow.hpp 3x1.000/1.200 vector 3x0.200/0.200 quick.hpp 3x0.010/0.010 ");
        Made m;
        slow_build_time(&b, m);
        check("the advice timed, the headers not again", b.pch.size() == 1 && num(b.pch[0].saved) == num(3 * 1.21 - 3 * 0.05 - 1.61));
        const std::string md = slow_build_markdown(b, 0);
        has("the page names the header", md, "**Slowest header:** `slow.hpp` takes 1.0 s in each of 3 files, 3.0 s in all.");
        has("by Clang", md, "As Clang timed them while it built");
        has("a file's parse and code", md, "| `c.cpp` | 3.0 s |      1.3 s |      500 ms |");
    }
    TraceCompile t;
    check("not a trace", !trace_compile_read("{\"a\":1}", "/", &t) && !trace_compile_read("x", "/", &t));
}

static void test_precompiled() {
    // CMake's own, as its commands have it for GCC and for Clang: what is
    // timed leaves it out, and what it brings counts for nothing in the
    // files that use it.
    const auto words = [](const std::vector<std::string>& w) {
        std::string t;
        for (const std::string& x : probe_words(w, "/p/a.cpp")) t += x + " ";
        return t;
    };
    check("GCC's left out", words({"g++", "-O2", "-Winvalid-pch", "-include", "/p/b/CMakeFiles/app.dir/cmake_pch.hxx", "-include", "config.h", "-o", "a.o", "-c", "/p/a.cpp"}), "g++ -O2 -Winvalid-pch -include config.h -w ");
    check("Clang's left out", words({"clang++", "-Xclang", "-include-pch", "-Xclang", "/p/b/cmake_pch.hxx.pch", "-Xclang", "-include", "-Xclang", "/p/b/cmake_pch.hxx", "-O2", "-Xclang", "-fx", "-o", "a.o", "-c", "/p/a.cpp"}),
          "clang++ -O2 -Xclang -fx -w ");
    const std::string pch = "CMakeFiles/app.dir/cmake_pch.hxx";
    const std::vector<NinjaStep> steps = ninja_log_read("# ninja log v5\n0\t900\t0\t" + pch + ".gch\taa\n900\t1000\t0\tCMakeFiles/app.dir/a.cpp.o\tbb\n");
    std::map<std::string_view, std::vector<std::string_view>> deps;
    const std::string text = pch + ".gch: #deps 3, deps mtime 5 (VALID)\n    " + pch + ".cxx\n    " + pch + "\n    /p/slow.hpp\n\nCMakeFiles/app.dir/a.cpp.o: #deps 4, deps mtime 5 (VALID)\n    /p/a.cpp\n    " + pch +
                             "\n    /p/slow.hpp\n    /p/quick.hpp\n";
    ninja_deps_read(text, &deps);
    std::set<std::string> files;
    const std::vector<SlowUnit> units = slow_units("[{\"directory\":\"/p/b\",\"command\":\"g++ -x c++-header -include " + pch + " -o " + pch + ".gch -c " + pch + ".cxx\",\"file\":\"" + pch + ".cxx\"},"
                                                   "{\"directory\":\"/p/b\",\"command\":\"g++ -include " + pch + " -o CMakeFiles/app.dir/a.cpp.o -c /p/a.cpp\",\"file\":\"/p/a.cpp\"}]",
                                                   steps, deps, "/p/b", &files);
    std::string t;
    for (const SlowUnit& u : units) {
        t += u.source + (u.makes_pch ? " makes" : "") + (u.pch ? " uses" : "") + ":";
        for (const std::string_view p : u.reads.paths) t += " " + std::string(p);
        t += "\n";
    }
    check("read by what makes it, not by what uses it", t,
          "/p/a.cpp uses: /p/quick.hpp\n/p/b/CMakeFiles/app.dir/cmake_pch.hxx.cxx makes uses: /p/b/CMakeFiles/app.dir/cmake_pch.hxx /p/slow.hpp\n");
}

static void test_refused() {
    // (GCC 16's own words, and Clang 21's, asked with a precompiled header made with other flags.)
    check("GCC's reason", compiler_said("cc1plus: warning: /c/x1/pch.h.gch: not used because 'N' is defined [-Winvalid-pch]\n/c/x1/pch.h:1:2: error: #error the precompiled header was not used\n"),
          "pch.h.gch: not used because 'N' is defined");
    check("Clang's", compiler_said("error: C++20 was disabled in precompiled file '/c/pch.h.pch' but is currently enabled\n1 error generated.\n"), "C++20 was disabled in precompiled file '/c/pch.h.pch' but is currently enabled");
    check("none given", compiler_said("/c/x1/pch.h:1:2: error: #error the precompiled header was not used\n"), "");
    SlowBuild b;
    fill(&b, "g++-16");
    Made m;
    m.refuses = "pch.h.gch: not used because 'N' is defined";
    slow_build_time(&b, m);
    const std::string md = slow_build_markdown(b, 0);
    has("said on the page", md, "**app** (3 files): not timed, the compiler did not make one that it could use (`pch.h.gch: not used because 'N' is defined`).");
    has("the rest carries on", md, "a unity build of `app`");
}

static void test_already() {
    SlowBuild b;
    fill(&b, "g++");
    for (SlowUnit& u : b.units) u.pch = true;
    Made m;
    slow_build_time(&b, m);
    has("a precompiled header there is", slow_build_markdown(b, 0), "**app** (3 files): has one already.");
    // (A growth on the page, with the commit it began at.)
    b.growth.commits = 3;
    b.growth.files.push_back({"CMakeFiles/app.dir/a.cpp.o", 700, 2000, "0123456789abcdef", 1000});
    has("what grew, in a table lined up", slow_build_markdown(b, 1000 + 7200),
        "| File    | Before |   Now | Since                 |\n"
        "| ------- | -----: | ----: | --------------------- |\n"
        "| `a.cpp` | 700 ms | 2.0 s | `0123456789`, 2 h ago |\n");
    has("and in a line at its top", slow_build_markdown(b, 0), "- **Got slower:** `a.cpp` went from 700 ms to 2.0 s at `0123456789`.");
    b.growth.all = 1.5, b.growth.all_commit = "fedcba98765432";
    has("with what every file shares", slow_build_markdown(b, 0), "- **Got slower:** every file takes 1.5 times as long since `fedcba9876`, and `a.cpp` went from 700 ms to 2.0 s at `0123456789`.");
}

int main() {
    test_log();
    test_tools();
    test_path();
    test_units();
    test_compilers();
    test_timed();
    test_traced();
    test_precompiled();
    test_refused();
    test_already();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("slowbuild: ok\n");
    return failed ? 1 : 0;
}
