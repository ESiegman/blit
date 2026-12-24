// Bazel and Spack: a BUILD file's targets read, `bazel aquery`'s answer made
// a compile database, the test targets `bazel query` lists, their run's
// commands and build events (bazel.hpp, bazeltests.hpp), and Spack's
// environments (spack.hpp). What Bazel 8.4.2 printed of a small workspace is
// in tests/bazel, its folders renamed, the parts nothing here reads left out;
// one library compiled for a tool of the build's too is added by hand.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "bazel.hpp"
#include "bazeltests.hpp"
#include "json.hpp"
#include "spack.hpp"

using namespace blit;

static int failed = 0;
static std::string g_dir;

static void is(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void has(const char* what, const std::string& got, const std::string& part) {
    if (got.find(part) != std::string::npos) return;
    std::printf("FAIL: %s\n    expected to find %s\n    in       %s\n", what, part.c_str(), got.c_str());
    ++failed;
}
static std::string file(const char* name) {
    std::ifstream in(g_dir + "/" + name);
    return {std::istreambuf_iterator<char>(in), {}};
}
static std::string joined(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : " | ") + s;
    return out;
}

static void targets() {
    const std::vector<BazelTarget> t = bazel_targets(R"BUILD(# cc_binary(name = "commented")
"""A file's own words: cc_binary(name = "quoted")"""
load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_test")

package(default_visibility = ["//visibility:public"])

cc_binary(
    name = "app",
    srcs = glob(["*.cc"], exclude = ["x(.cc"]),
    args = ["3", "--name 'a b'"],
    deps = select({":fast": ["//lib:fast"], "//conditions:default": []}),
)
native.cc_library(name = 'sums', srcs = ["sums.cc"], tags = ["manual", "slow"])
cc_binary(name = "plugin.so", linkshared = True)
cc_binary(name = "located", args = ["$(location :data)"], linkshared = 0)
[cc_test(name = "gen_%s" % n, srcs = [n + ".cc"]) for n in ["a", "b"]]
cc_test(name = "of_" + VARIABLE)
NAMES = ["x"]
my_cc_test(srcs = [r"raw\.cc"], name = "last")
alias(name = "short", actual = ":app")
cc_test(name = "never closed)BUILD");
    std::string got;
    for (const BazelTarget& b : t) got += (got.empty() ? "" : "; ") + b.kind + " " + b.name + ":" + std::to_string(b.line + 1) + (b.args.empty() ? "" : " [" + joined(b.args) + "]") + (b.tags.empty() ? "" : " {" + joined(b.tags) + "}") + (b.shared ? " shared" : "");
    is("a BUILD file's targets", got, "cc_binary app:7 [3 | --name 'a b']; cc_library sums:13 {manual | slow}; cc_binary plugin.so:14 shared; cc_binary located:15; my_cc_test last:19; cc_test never closed:21");
    is("labels", bazel_label("", "app") + " " + bazel_label("src/a", "app") + " " + bazel_label_of("@@//src:app") + " " + bazel_label_of("@//src:app") + " " + bazel_label_of("@@googletest+//:gtest"),
       "//:app //src/a:app //src:app //src:app @@googletest+//:gtest");
}

static void tasks() {
    std::vector<BuildTask> none;
    is("no workspace, no tasks", find_bazel("/nowhere", {{"BUILD.bazel", false}}, none) ? "found" : "none", "none");
    // (A workspace in the test's own folder: its programs are its BUILD files'.)
    const char* tmp = std::getenv("TMPDIR");
    const std::filesystem::path ws = std::filesystem::path(tmp && *tmp ? tmp : "/tmp") / "bazel_test_ws";
    std::filesystem::remove_all(ws);
    for (const char* d : {"src", "tools", "vendor/other", ".hidden"}) std::filesystem::create_directories(ws / d);
    const auto put = [&](const char* path, const char* text) { std::ofstream(ws / path) << text; };
    put("MODULE.bazel", "module(name = \"sample\")\n");
    put("BUILD", "cc_binary(name = \"top\")\n");
    put("src/BUILD", "cc_binary(name = \"not_read\")\n");
    put("src/BUILD.bazel", "cc_binary(name = \"app\", args = [\"3\"])\nrust_binary(name = \"tool\")\n");
    put("tools/BUILD.bazel", "py_binary(name = \"gen\")\ncc_library(name = \"lib\")\n");
    put("vendor/other/WORKSPACE", "");
    put("vendor/other/BUILD", "cc_binary(name = \"another_workspaces\")\n");
    put(".hidden/BUILD", "cc_binary(name = \"hidden\")\n");
    std::vector<BuildTask> t;
    find_bazel(ws.string(), {{"MODULE.bazel", false}}, t);
    std::string got;
    for (size_t i = 6; i < t.size(); ++i) {
        std::string cmd = t[i].cmd;
        for (size_t at; (at = cmd.find(ws.string())) != std::string::npos;) cmd.replace(at, ws.string().size(), "WS");
        got += (got.empty() ? "" : "; ") + t[i].name + " = " + cmd + (t[i].before.empty() ? "" : " <- " + t[i].before);
    }
    is("the programs' tasks", got,
       "Build //:top (debug) = bazel build -c dbg //:top; Run //:top = WS/bazel-bin/top <- Build //:top (debug); "
       "Build //src:app (debug) = bazel build -c dbg //src:app; Run //src:app = WS/bazel-bin/src/app 3 <- Build //src:app (debug); "
       "Build //src:tool (debug) = bazel build -c dbg //src:tool; Run //src:tool = WS/bazel-bin/src/tool <- Build //src:tool (debug); "
       "Run //tools:gen = bazel run //tools:gen");
    is("what is debugged", t[9].program + " " + t[9].args, ws.string() + "/bazel-bin/src/app 3");
    is("the default", t[0].name + (t[0].def ? " (default) " : " ") + t[0].cmd, "Build (default) bazel build //...");
    std::filesystem::remove_all(ws);
}

static void database() {
    std::string why;
    const std::string db = bazel_compile_db(file("aquery.txt"), "/w/sample", &why);
    json::Doc doc;
    is("the database reads", doc.parse(db) ? "yes" : "no", "yes");
    std::string files, app, sums;
    for (const json::Value e : doc.root()) {
        files += (files.empty() ? "" : " ") + std::string(e["file"].str());
        std::string line;
        for (const json::Value w : e["arguments"]) line += (line.empty() ? "" : " ") + std::string(w.str());
        if (e["file"].str().ends_with("main.cc")) app = line;
        if (e["file"].str().ends_with("sums.cc")) sums = line;
        is("run in the workspace", std::string(e["directory"].str()), "/w/sample");
    }
    is("each file of its own once", files, "/w/sample/lib/sums.cc /w/sample/src/main.cc /w/sample/tests/google_test.cc /w/sample/tests/sums_test.cc");
    has("the compiler and its flags", app, "/usr/bin/gcc -U_FORTIFY_SOURCE");
    has("its own folders", app, "-iquote . -iquote /home/ann/.cache/bazel/_bazel_ann/41d28e/execroot/_main/bazel-out/k8-fastbuild/bin -iquote /home/ann/.cache/bazel/_bazel_ann/41d28e/external/rules_cc+");
    has("the source whole", app, "-c /w/sample/src/main.cc");
    for (const char* gone : {"-MF", "-MD", "-frandom-seed", "-fno-canonical-system-headers", "-o /w"}) is(gone, app.find(gone) == std::string::npos ? "gone" : app, "gone");
    is("a library as the program has it, not the build's tool", sums.find("-exec-") == std::string::npos ? "the program's" : sums, "the program's");
    // Apple's compiler, by Bazel's wrapper, and a source the build makes.
    const std::string apple = bazel_compile_db("output_base: /ob\nexecution_root: /ob/execroot/_main\nblit-bazel-aquery\n"
                                               R"({"actions":[{"configurationId":"ab12","arguments":["external/rules_apple/crosstool/wrapped_clang_pp","-isysroot","__BAZEL_XCODE_SDKROOT__","-F__BAZEL_XCODE_SDKROOT__/x","DEBUG_PREFIX_MAP_PWD=.","-isystemexternal/a/include","-c","bazel-out/darwin/bin/gen.cc","-o","x.o"]},{"arguments":["cc","-c","lib/a.h"]}],"configuration":[{"id":"ab12","mnemonic":"darwin-fastbuild"}]})",
                                               "/w", &why);
    is("macOS's", apple, "[\n  {\"directory\":\"/w\",\"file\":\"/ob/execroot/_main/bazel-out/darwin/bin/gen.cc\",\"arguments\":[\"clang++\",\"-isystem/ob/external/a/include\",\"-c\",\"/ob/execroot/_main/bazel-out/darwin/bin/gen.cc\",\"-o\",\"x.o\"]}\n]\n");
    is("nothing compiled", bazel_compile_db("output_base: /ob\nexecution_root: /ob/x\nblit-bazel-aquery\n{}", "/w", &why) + why, "no C or C++ file is compiled in this workspace");
    is("no answer", bazel_compile_db("ERROR: no such package\n", "/w", &why) + why, "bazel aquery said nothing blit can read");
    is("cut short", bazel_compile_db("output_base: /ob\nexecution_root: /ob/x\nblit-bazel-aquery\n{\"actions\":[", "/w", &why) + why, "bazel aquery said nothing blit can read");
}

static void tests() {
    const TestAdapter& a = bazel_test_adapter();
    const std::vector<TestCase> t = a.list(file("query.xml"));
    std::string got;
    for (const TestCase& c : t) got += (got.empty() ? "" : "; ") + c.id + " " + c.name + " in " + c.group + " " + c.source;
    is("the targets listed", got.substr(0, got.find("; ")), "//tests:broken_test broken_test in //tests /w/sample/tests/BUILD.bazel");
    is("how many", std::to_string(t.size()), "6");
    const auto find = [&](std::string_view name) { return *std::ranges::find(t, name, &TestCase::name); };
    const TestCase sums = find("sums_test"), script = find("slow_test");
    is("made from its sources", std::string(a.made_from(sums, "/w/sample/tests/sums_test.cc") ? "yes" : "no") + (a.made_from(sums, "/w/sample/tests/sums_test.c") ? " yes" : " no"), "yes no");
    is("some of them", a.run({&sums, &script}, false, "/t/r.json"), "rm -f '/t/r.json'; bazel test --keep_going --test_output=errors --build_event_json_file='/t/r.json' //tests:sums_test //tests:slow_test");
    is("all of them", a.run({&sums}, true, "/t/r.json"), "rm -f '/t/r.json'; bazel test --keep_going --test_output=errors --build_event_json_file='/t/r.json' --build_tests_only //...");
    std::vector<std::string> env;
    has("built for the debugger", a.build(sums), "bazel build -c dbg //tests:sums_test && ");
    is("a script has no program", a.build(script), "");
    is("its program", a.built(sums, "INFO: x\nblit-bin /ob/bin\n", &env), "/ob/bin/tests/sums_test");
    has("where its data is", joined(env), "TEST_SRCDIR=/ob/bin/tests/sums_test.runfiles");
    is("not built", a.built(sums, "blit-bin \n", &env), "");
    const auto defs = a.defs("load(\"x\", \"cc_test\")\ncc_library(name = \"l\")\ncc_test(\n    name = \"sums_test\",\n)\n");
    is("where it is written", defs.empty() ? "" : defs[0].second + ":" + std::to_string(defs[0].first), "sums_test:2");
    is("whose it is", a.defined(sums, "/w/sample/tests/BUILD.bazel", "sums_test") && !a.defined(sums, "/w/sample/lib/BUILD.bazel", "sums_test") ? "yes" : "no", "yes");
    for (const auto& [path, bazels] : {std::pair<const char*, bool>{"BUILD", true}, {"a/BUILD.bazel", true}, {"a/BUILD.txt", false}, {"REBUILD", false}}) is(path, (test_adapter_for(path) == &a) == bazels ? "right" : "wrong", "right");
}

static void events() {
    std::string got;
    for (const TestOutcome& o : parse_bazel_events(file("events.json")))
        got += (got.empty() ? "" : "\n") + o.classname + " " + o.name + " " + (o.result == TestCase::kPassed ? "passed" : o.result == TestCase::kFailed ? "FAILED" : "not run") + " " + std::to_string(static_cast<int>(o.seconds * 1000)) + "ms " + o.message;
    is("a run's events", got,
       "//tests:sums_test sums_test passed 83ms \n"
       "//tests:broken_test broken_test FAILED 80ms tests/broken_test.cc:5: 2 + 2 is not 5\n"
       "//tests:google_test google_test FAILED 32ms tests/google_test.cc:5: Failure\n"
       "//tests:sums_test sums_test passed 83ms \n"
       "//tests:flaky_test flaky_test passed 117ms \n"
       "//tests:slow_test slow_test FAILED 3042ms timed out\n"
       "//tests:nobuild_test nobuild_test FAILED 0ms does not build: tests/nobuild_test.cc:1:21: error: 'undefined_thing' was not declared in this scope");
    for (const TestOutcome& o : parse_bazel_events(file("events.json"))) {
        if (o.name == "google_test") has("what it printed", o.failure_text, "    Which is: 5\n  6\n");
        if (o.name == "nobuild_test") has("the compiler's words", o.failure_text, "    1 | int main() { return undefined_thing; }");
    }
    // A test whose package cannot be loaded, one stopped, one that passed at its second try, a line cut short.
    const std::vector<TestOutcome> o = parse_bazel_events(R"({"id":{"targetCompleted":{"label":"@@//a:t"}},"aborted":{"reason":"ANALYSIS_FAILURE","description":"no such target '//a:missing'"}}
{"id":{"testSummary":{"label":"//b:t"}},"testSummary":{"overallStatus":"NO_STATUS"}}
{"id":{"testSummary":{"label":"//c:t"}},"testSummary":{"overallStatus":"FLAKY","totalRunDurationMillis":"5"}}
{"id":{"testSummary":{"label":"//d:t"}},"testSumm)");
    got.clear();
    for (const TestOutcome& x : o) got += x.classname + " " + std::to_string(x.result) + " " + x.message + "; ";
    is("the rest", got, "//b:t 0 ; //c:t 1 passed only when it was run again; //a:t 2 does not build: no such target '//a:missing'; ");
}

static void spack() {
    is("no environment", spack_activate_sh(kSpackNone), "");
    has("the folder's own", spack_activate_sh(kSpackOwn), "if [ -f spack.yaml ]; then ");
    has("one by name", spack_activate_sh("it's"), "command spack env activate --sh 'it'\\''s'");
    is("Spack's list", joined(spack_env_names("==> 2 environments\n    demo\n    \x1b[0;92mwork-24.1\x1b[0m   team/llvm\n")), "demo | work-24.1 | team/llvm");
    is("an empty one", joined(spack_env_names("==> No environments\n")), "");
    std::vector<BuildTask> t;
    is("no spack.yaml", find_spack("/p", {{"spack.lock", false}}, t) ? "yes" : "no", "no");
    find_spack("/p", {{"spack.yaml", false}}, t);
    is("alone, it installs", t[0].name + " " + t[0].cmd + (t[0].def ? " (default)" : ""), "Install spack -D . install (default)");
    BuildTask cmake;
    cmake.def = true;
    std::vector<BuildTask> beside{cmake};
    find_spack("/p", {{"spack.yaml", false}}, beside);
    is("beside a build, the build is what Run runs", beside[1].def ? "Spack" : "the build", "the build");
}

int main(int argc, char** argv) {
    g_dir = argc > 1 ? argv[1] : "tests/bazel";
    ::setenv("SHELL", "/bin/sh", 1);  // (fs_run's: a CI runner's account may have /usr/bin/false)
    targets();
    tasks();
    database();
    tests();
    events();
    spack();
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::puts("bazel: ok");
    return 0;
}
