// Rust in the Build and Tests tabs: Cargo.toml read (cargo.hpp), what cargo
// test and cargo-nextest list, run and report (cargotests.hpp), where a
// source file has tests, rustc's errors and a panic as problems
// (buildscan.hpp), and the commands that show Rust's and Go's own types in
// lldb and gdb (debugformat.hpp).
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "buildscan.hpp"
#include "cargo.hpp"
#include "cargotests.hpp"
#include "debugformat.hpp"

using namespace blit;

static int failed = 0;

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

// ---------------------------------------------------------------- what the tools printed

static std::string artifact(const std::string& package_id, const std::string& dir, const std::string& kind, const std::string& name, const std::string& src, const std::string& exe, bool test = true) {
    return "{\"reason\":\"compiler-artifact\",\"package_id\":\"" + package_id + "\",\"manifest_path\":\"" + dir + "/Cargo.toml\",\"target\":{\"kind\":[\"" + kind + "\"],\"name\":\"" + name +
           "\",\"src_path\":\"" + dir + "/" + src + "\"},\"profile\":{\"test\":" + (test ? "true" : "false") + "},\"executable\":" + (exe.empty() ? "null" : "\"/p/target/debug/deps/" + exe + "\"") + "}\n";
}

static const std::string kId = "path+file:///p/sample-app#0.1.0";
static const std::string kArtifacts = artifact(kId, "/p/sample-app", "lib", "sample-app", "src/lib.rs", "", false) + artifact(kId, "/p/sample-app", "lib", "sample-app", "src/lib.rs", "sample_app-459d") +
                                      artifact(kId, "/p/sample-app", "bin", "sample-app", "src/main.rs", "sample_app-fdca") + artifact(kId, "/p/sample-app", "test", "it", "tests/it.rs", "it-42b5") +
                                      artifact("path+file:///p/other#two@0.2.0", "/p/other", "test", "it", "tests/it.rs", "it-77aa");
static const std::string kList = kArtifacts +
                                 "{\"reason\":\"build-finished\",\"success\":true}\n"
                                 "    Finished `test` profile [unoptimized + debuginfo] target(s) in 0.01s\n"
                                 "     Running unittests src/lib.rs (target/debug/deps/sample_app-459d)\n"
                                 "geo::area: test\n"
                                 "tests::adds: test\n"
                                 "tests::later: test\n"
                                 "speed: benchmark\n"
                                 "     Running unittests src/main.rs (target/debug/deps/sample_app-fdca)\n"
                                 "tests::adds: test\n"
                                 "     Running tests/it.rs (target/debug/deps/it-42b5)\n"
                                 "outside: test\n"
                                 "     Running tests/it.rs (target/debug/deps/it-77aa)\n"
                                 "outside: test\n"
                                 "   Doc-tests sample_app\n"
                                 "src/lib.rs - add (line 4): test\n"
                                 "all doctests ran in 4.53s; merged doctests compilation took 4.52s\n";

// (In colour, as it comes from a terminal.)
#define GREEN(w) "\x1b[1m\x1b[92m" w "\x1b[0m"
static const std::string kRun = GREEN("     Running") " unittests src/lib.rs (target/debug/deps/sample_app-459d)\n"
                                                      "\n"
                                                      "running 4 tests\n"
                                                      "test tests::later ... ignored, slow\n"
                                                      "test geo::area ... FAILED\n"
                                                      "test tests::panics - should panic ... ok\n"
                                                      "test tests::adds ... FAILED\n"
                                                      "\n"
                                                      "failures:\n"
                                                      "\n"
                                                      "---- geo::area stdout ----\n"
                                                      "\n"
                                                      "thread 'geo::area' (18337) panicked at src/geo/mod.rs:2:13:\n"
                                                      "assertion failed: 1 > 2\n"
                                                      "note: run with `RUST_BACKTRACE=1` environment variable to display a backtrace\n"
                                                      "\n"
                                                      "---- tests::adds stdout ----\n"
                                                      "said\n"
                                                      "\n"
                                                      "thread 'tests::adds' (18339) panicked at src/lib.rs:16:9:\n"
                                                      "assertion `left == right` failed: sum\n"
                                                      "  left: 3\n"
                                                      " right: 4\n"
                                                      "\n"
                                                      "\n"
                                                      "failures:\n"
                                                      "    geo::area\n"
                                                      "    tests::adds\n"
                                                      "\n"
                                                      "test result: FAILED. 1 passed; 2 failed; 1 ignored; 0 measured; 0 filtered out; finished in 0.00s\n"
                                                      "\n" GREEN("   Doc-tests") " sample_app\n"
                                                                                 "test src/lib.rs - add (line 4) ... ok\n"
                                                                                 "\n"
                                                                                 "test result: ok. 1 passed; 0 failed; 0 ignored; 0 measured; 0 filtered out; finished in 0.01s\n";

static const std::string kBorrow = "   Compiling bor v0.1.0 (/p/bor)\n"
                                   "error[E0502]: cannot borrow `v` as mutable because it is also borrowed as immutable\n"
                                   " --> src/main.rs:4:5\n"
                                   "  |\n"
                                   "3 |     let first = &v[0];\n"
                                   "  |                  - immutable borrow occurs here\n"
                                   "4 |     v.push(4);\n"
                                   "  |     ^^^^^^^^^ mutable borrow occurs here\n"
                                   "5 |     let unused = 1;\n"
                                   "6 |     println!(\"{first}\");\n"
                                   "  |                ----- immutable borrow later used here\n"
                                   "\n"
                                   "warning: unused variable: `unused`\n"
                                   " --> src/main.rs:5:9\n"
                                   "  |\n"
                                   "5 |     let unused = 1;\n"
                                   "  |         ^^^^^^ help: if this is intentional, prefix it with an underscore: `_unused`\n"
                                   "  |\n"
                                   "  = note: `#[warn(unused_variables)]` on by default\n"
                                   "\n"
                                   "For more information about this error, try `rustc --explain E0502`.\n"
                                   "warning: `bor` (bin \"bor\") generated 1 warning\n"
                                   "error: could not compile `bor` (bin \"bor\") due to 1 previous error; 1 warning emitted\n";

static std::string problems(const std::string& text, const std::string& dir) {
    BuildScan scan(dir);
    scan.feed(text);
    scan.finish();
    std::string out;
    for (const BuildProblem& p : scan.found()) {
        out += p.path + ":" + std::to_string(p.line) + ":" + std::to_string(p.col) + " " + std::to_string(p.severity) + " " + p.message + (p.code.empty() ? "" : " [" + p.code + "]") + "\n";
        for (const auto& n : p.notes) out += "  " + n.path + ":" + std::to_string(n.line) + " " + n.message + "\n";
    }
    return out;
}

static void test_manifest() {
    const CargoManifest m = parse_cargo_manifest("# a crate\n[package]\nname = \"app\" # its name\ndefault-run = \"tool\"\n\n[[bin]]\nname = \"tool\"\npath = \"src/t.rs\"\n\n[workspace]\nmembers = [\n  \"crates/*\",\n  \"x\"\n]\nexclude = [\"crates/old\"]\n");
    is("manifest: the package", m.package + " " + m.default_run + " " + (m.workspace ? "workspace" : ""), "app tool workspace");
    is("manifest: its programs", m.bins.size() == 1 ? m.bins[0].name + " " + m.bins[0].path : "", "tool src/t.rs");
    is("manifest: its members", std::to_string(m.members.size()) + (m.members.empty() ? "" : " " + m.members[0] + " " + m.members.back()) + " " + std::to_string(m.exclude.size()), "2 crates/* x 1");
    is("manifest: a workspace alone", parse_cargo_manifest("[workspace]\nmembers = [\"a\"]\n").package, "");
    is("a setting of .cargo/config.toml", toml_string("[build]\ntarget-dir = 'out'\n", "build", "target-dir"), "out");
}

static void test_list() {
    std::vector<TestCase> t = cargo_test_adapter().list(kList);
    for (TestCase& c : t) c.adapter = &cargo_test_adapter();  // (as the Tests tab does)
    std::string ids, groups;
    for (const TestCase& c : t) ids += c.id + "\n", groups += c.group + "\n";
    is("cargo test's list: each program's tests", ids,
       "sample-app.geo::area\nsample-app.tests::adds\nsample-app.tests::later\nsample-app::bin/sample-app.tests::adds\nsample-app::it.outside\ntwo::it.outside\nsample-app::doc.src/lib.rs - add (line 4)\n");
    is("and what each is listed under", groups,
       "sample-app (lib)\nsample-app (lib)\nsample-app (lib)\nsample-app (src/main.rs)\nsample-app (tests/it.rs)\ntwo (tests/it.rs)\nsample-app (documentation)\n");
    if (t.size() != 7) return;
    std::string words;
    for (const std::string& w : t[1].command) words += w + " ";
    is("a test alone, for the debugger", words, "/p/target/debug/deps/sample_app-459d --exact tests::adds --include-ignored --nocapture --test-threads=1 ");
    is("a documentation test has no program", std::to_string(t[6].command.size()) + cargo_test_adapter().build(t[6]), "0");
    has("a test's program built", cargo_test_adapter().build(t[3]), "-p sample-app --bin sample-app");
    std::vector<std::string> env;
    is("and found", cargo_test_adapter().built(t[1], artifact(kId, "/p/sample-app", "lib", "sample-app", "src/lib.rs", "sample_app-new") + "sysroot /rust\n", &env), "/p/target/debug/deps/sample_app-new");
    is("with cargo's environment", env.size() == 3 ? env[0] + " " + env[1] : "", "CARGO_MANIFEST_DIR=/p/sample-app LD_LIBRARY_PATH=/p/target/debug/deps:/rust/lib");
    is("a program that does not build", cargo_test_adapter().built(t[1], "error: no\n", &env), "");

    // Which program's a result is, where names are the same in two.
    std::vector<size_t> all;
    for (size_t i = 0; i < t.size(); ++i) all.push_back(i);
    auto which = [&](const char* name, const char* program, const std::vector<std::string>& asked = {}) { return std::to_string(adapter_test(t, all, name, program, asked)); };
    is("the library's test", which("tests::adds", "src/lib.rs sample_app-459d"), "1");
    is("the program's of the same name", which("tests::adds", "src/main.rs sample_app-fdca"), "3");
    is("built again since: by its source", which("tests::adds", "src/main.rs sample_app-0000"), "3");
    is("built again, two alike: the one asked for", which("outside", "tests/it.rs it-0000", {"two::it.outside"}), "5");
    is("the documentation's", which("src/lib.rs - add (line 4)", "doc:sample_app"), "6");
    is("nextest's name for it", which("outside", "two::it"), "5");
    is("no such program", which("tests::adds", "src/lib.rs nothing-459d"), "-1");

    // The commands.
    auto run = [&](const std::vector<const TestCase*>& some, bool every) { return cargo_test_adapter().run(some, every, "/tmp/r.xml"); };
    has("all of them", run({}, true), "cargo test --no-fail-fast $(grep");
    has("one", run({&t[1]}, false), "cargo test --no-fail-fast -p sample-app --lib -- --exact tests::adds ||");
    has("a second program's in its own command", run({&t[1], &t[4]}, false), "cargo test --no-fail-fast -p sample-app --test it -- --exact outside ||");
    has("a documentation test, by its item", run({&t[6]}, false), "-p sample-app --doc -- add ||");
    TestCase later = t[2];
    later.result = TestCase::kSkipped;
    has("an ignored one asked for by itself", run({&later}, false), "--exact --include-ignored tests::later");
    is("why a list is empty", runner_said_line("   Compiling a\nerror[E0502]: cannot borrow\n --> x\nerror: could not compile\n"), "error[E0502]: cannot borrow");
}

static void test_report() {
    std::string got;
    std::string text;
    for (const TestOutcome& o : cargo_test_adapter().report(kRun)) {
        got += o.classname + "|" + o.name + "|" + std::to_string(o.result) + "|" + o.message + "\n";
        if (o.name == "tests::adds") text = o.failure_text;
    }
    is("cargo test's report", got,
       "src/lib.rs sample_app-459d|tests::later|3|slow\n"
       "src/lib.rs sample_app-459d|geo::area|2|assertion failed: 1 > 2\n"
       "src/lib.rs sample_app-459d|tests::panics|1|\n"
       "src/lib.rs sample_app-459d|tests::adds|2|assertion `left == right` failed: sum; left: 3; right: 4\n"
       "doc:sample_app|src/lib.rs - add (line 4)|1|\n");
    is("what a failed test printed", text.substr(0, 43), "said\n\nthread 'tests::adds' (18339) panicked");
    FailureValues v;
    is("the two values", failure_values(text, &v) ? v.left_name + " " + v.left + ", " + v.right_name + " " + v.right : "", "left 3, right 4");
    is("the two values, before Rust 1.73", failure_values("  left: `\"a\"`,\n right: `\"b\"`", &v) ? v.left + " " + v.right : "", "\"a\" \"b\"");
}

static void test_nextest() {
    const std::string list = "   Compiling sample v0.1.0 (/p)\n"
                             "{\"rust-build-meta\":{\"target-directory\":\"/p/target\"},\"test-count\":2,\"rust-suites\":{\"sample\":{\"package-name\":\"sample\",\"binary-id\":\"sample\",\"binary-name\":\"sample\","
                             "\"kind\":\"lib\",\"binary-path\":\"/p/target/debug/deps/sample-459d\",\"cwd\":\"/p\",\"testcases\":{\"tests::adds\":{\"ignored\":false},\"tests::later\":{\"ignored\":true}}},"
                             "\"sample::it\":{\"package-name\":\"sample\",\"binary-id\":\"sample::it\",\"binary-name\":\"it\",\"kind\":\"test\",\"binary-path\":\"/p/target/debug/deps/it-42\",\"cwd\":\"/p\","
                             "\"testcases\":{\"outside\":{\"ignored\":false}}}}}\n";
    std::vector<TestCase> t = nextest_adapter().list(list);
    for (TestCase& c : t) c.adapter = &nextest_adapter();
    std::string ids;
    for (const TestCase& c : t) ids += c.id + " (" + c.group + ")\n";
    is("nextest's list", ids, "sample.tests::adds (sample (lib))\nsample.tests::later (sample (lib))\nsample::it.outside (sample (it))\n");
    if (t.size() != 3) return;
    has("some of nextest's", nextest_adapter().run({&t[0], &t[2]}, false, "/tmp/r.xml"), "-E '(binary_id(=sample) & test(=tests::adds)) | (binary_id(=sample::it) & test(=outside))'");
    has("its report's place", nextest_adapter().run({}, true, "/tmp/r.xml"), "--tool-config-file blit:'/tmp/r.xml.toml' $(grep");
    std::string got;
    std::vector<size_t> all = {0, 1, 2};
    for (const TestOutcome& o : nextest_adapter().report("<testsuites><testsuite name=\"sample::it\"><testcase name=\"outside\" classname=\"sample::it\" time=\"0.01\"><failure message=\"no\"/></testcase></testsuite></testsuites>"))
        got += std::to_string(adapter_test(t, all, o.name, o.classname, {})) + " " + std::to_string(o.result);
    is("nextest's report", got, "2 2");
    // Its output as it runs.
    BuildScan scan("/p");
    scan.feed("        PASS [   0.004s] (1/2) sample tests::adds\n        FAIL [   0.014s] (2/2) sample::it outside\n"
              "     Summary [   0.020s] 2 tests run: 1 passed, 1 failed, 3 skipped\n");
    scan.finish();
    got.clear();
    for (const auto& r : scan.test_results()) got += r.program + "|" + r.name + "|" + std::to_string(r.result) + "\n";
    is("nextest's output", got, "sample|tests::adds|1\nsample::it|outside|2\n");
    is("and its count", std::to_string(scan.outcome().passed) + " " + std::to_string(scan.outcome().failed) + " " + std::to_string(scan.outcome().skipped), "1 1 3");
}

static void test_defs() {
    std::string got;
    for (const auto& [line, name] : find_rust_tests("// #[test] fn no() {}\n"
                                                    "/* #[test] /* deep */ fn no() {} */\n"
                                                    "const S: &str = r#\"#[test] fn no() { \"#;\n"
                                                    "fn helper<'a>(c: &'a str) -> char { '{' }\n"
                                                    "#[cfg(test)]\n"
                                                    "mod tests {\n"
                                                    "    use super::*;\n"
                                                    "    #[test]\n"
                                                    "    #[should_panic(expected = \"x\")]\n"
                                                    "    fn adds() { let s = \"}\"; }\n"
                                                    "    fn plain() {}\n"
                                                    "    mod deep {\n"
                                                    "        #[tokio::test(flavor = \"multi_thread\")]\n"
                                                    "        async fn waits() {}\n"
                                                    "    }\n"
                                                    "    #[rstest]\n"
                                                    "    #[case(1)]\n"
                                                    "    pub fn cases(#[case] n: u32) {}\n"
                                                    "}\n"
                                                    "mod other;\n"
                                                    "#[test]\n"
                                                    "fn top() {}\n"))
        got += std::to_string(line) + " " + name + "\n";
    is("where a file has tests", got, "9 tests::adds\n13 tests::deep::waits\n17 tests::cases\n21 top\n");

    const std::vector<TestCase> t = cargo_test_adapter().list(kList);
    auto defined = [&](size_t i, const char* path, const char* def) { return std::string(cargo_test_adapter().defined(t[i], path, def) ? "yes" : "no"); };
    is("the library's own file", defined(1, "/p/sample-app/src/lib.rs", "tests::adds"), "yes");
    is("not the program's test", defined(3, "/p/sample-app/src/lib.rs", "tests::adds"), "no");
    is("the program's file", defined(3, "/p/sample-app/src/main.rs", "tests::adds"), "yes");
    is("a module's file", defined(0, "/p/sample-app/src/geo.rs", "area"), "yes");
    is("a module's folder", defined(0, "/p/sample-app/src/geo/mod.rs", "area"), "yes");
    is("a test program's file", defined(4, "/p/sample-app/tests/it.rs", "outside"), "yes");
    is("not another package's", defined(5, "/p/sample-app/tests/it.rs", "outside"), "no");
    TestCase c = t[1];
    c.name = "tests::cases::case_1";
    is("a case of rstest's", std::string(cargo_test_adapter().defined(c, "/p/sample-app/src/lib.rs", "tests::cases") ? "yes" : "no"), "yes");
    is("whose tests a file has", std::string(test_adapter_for("src/lib.rs") && !test_adapter_for("a.py") ? "yes" : "no"), "yes");
}

static void test_problems() {
    is("a borrow error, with the other places it names", problems(kBorrow, "/p/bor"),
       "/p/bor/src/main.rs:4:5 1 cannot borrow `v` as mutable because it is also borrowed as immutable [E0502]\n"
       "  /p/bor/src/main.rs:3 immutable borrow occurs here\n"
       "  /p/bor/src/main.rs:6 immutable borrow later used here\n"
       "/p/bor/src/main.rs:5:9 2 unused variable: `unused`\n"
       "  :0 note: `#[warn(unused_variables)]` on by default\n");
    is("a failed test's place", problems(kRun, "/p"),
       "/p/src/geo/mod.rs:2:13 1 assertion failed: 1 > 2 (geo::area)\n"
       "/p/src/lib.rs:16:9 1 assertion `left == right` failed: sum; left: 3; right: 4 (tests::adds)\n");
    is("a panic before Rust 1.73", problems("thread 'main' panicked at 'oh, no', src/main.rs:3:5\n", "/p"), "/p/src/main.rs:3:5 1 oh, no\n");
    is("a panic at the end of the output", problems("thread 'main' (7) panicked at src/main.rs:3:5:\noh no\n", "/p"), "/p/src/main.rs:3:5 1 oh no\n");
    is("a program's line that is not a test's", problems("test one ... two\nRunning (late)\nD\n", "/p"), "");
}

static void test_formatters() {
    std::string missing;
    std::string cmds;
    auto all = [&](std::string_view said, bool gdb) {
        cmds.clear(), missing.clear();
        for (const std::string& c : formatter_commands(said, gdb, &missing)) cmds += c + "\n";
        return cmds;
    };
    has("Rust's in lldb", all("x\nblit-formatters: Rust\t/rust/etc\n", false), "command script import \"/rust/etc/lldb_lookup.py\"");
    has("Rust's in gdb", all("blit-formatters: Rust\t/rust/etc\n", true), "/rust/etc");
    has("Go's in gdb", all("blit-formatters: Go\t/go/src/runtime\n", true), "/go/src/runtime/runtime-gdb.py");
    is("none for another program", all("warning: x\n", true) + missing, "");
    all("blit-formatters: Rust\n", true);
    has("scripts that are not there are said", missing, "Rust");
    is("the probe's words are not the debugger's", without_formatter_lines("blit-formatters: Rust\t/x\nno such file\n"), "no such file\n");
    has("the probe asks each language's tool", formatter_probe(), "rustc");
}

static void test_modules() {
    const std::string text = "fn add() {}\n\n#[cfg(test)]\nmod tests {\n    use super::*;\n\n    mod helpers {\n        pub fn one() -> i32 { 1 }\n    }\n\n    #[test]\n    fn adds() {\n        let s = \"a\n}\n\";\n    }\n\n"
                             "    mod totals {\n        #[test]\n        fn sums() {}\n    }\n}\n\n#[test]\nfn outside() {}\n";
    const auto at = [&](u32 line) {
        const TestClass c = rust_class_around(text, line);
        std::string out = c.name + ":";
        for (const u32 l : c.lines) out += " " + std::to_string(l);
        return out;
    };
    is("outside a module", at(0) + " " + at(23), ": :");
    is("on the line it begins on, in it, and on the one it ends on", at(3) + ", " + at(11) + ", " + at(21), "tests: 11 19, tests: 11 19, tests: 11 19");
    is("in a string over several lines", at(13), "tests: 11 19");
    is("one with no tests: the one around it", at(7), "tests: 11 19");
    is("one in it", at(19), "tests::totals: 19");
}

int main() {
    test_modules();
    test_manifest();
    test_list();
    test_report();
    test_nextest();
    test_defs();
    test_problems();
    test_formatters();
    std::puts(failed ? "cargo: FAILED" : "cargo: ok");
    return failed != 0;
}
