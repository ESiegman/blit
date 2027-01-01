"""Rust: a crate built, run, tested and debugged with no settings of its own.
Cargo's tasks in the Build tab, the borrow checker's error in the Problems
tab and in the text (rust-analyzer's), cargo test's and cargo-nextest's tests
in the Tests tab, and a test and a program stopped at a breakpoint with a
Vec, a String, a HashMap and an Option shown as what they hold. With a
stand-in for cargo first, then with the real one where it is here.
"""

import os
import re
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import debug  # noqa: E402

INIT = "blit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"
NO_LSP = INIT + "blit.opt.lsp.enabled = false\n"

LIB = """pub fn add(a: i32, b: i32) -> i32 {
    a + b
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn adds() {
        assert_eq!(add(1, 2), 3);
    }

    #[test]
    fn fails() {
        let got = add(1, 2);
        assert_eq!(got, 4, "the sum");
    }

    #[test]
    #[ignore = "slow"]
    fn later() {}
}
"""
MAIN = """use std::collections::HashMap;

fn main() {
    let mut v = vec![1, 2, 3];
    let name = String::from("hello");
    let mut ages = HashMap::new();
    ages.insert("ann", 41);
    let some: Option<i32> = Some(5);
    v.push(4);
    println!("{name} {v:?} {ages:?} {some:?}");
}
"""
BORROW = """fn main() {
    let mut v = vec![1, 2, 3];
    let first = &v[0];
    v.push(4);
    println!("{first}");
}
"""

# A stand-in for cargo: builds nothing, answers as the real one does.
CARGO = r"""#!/bin/sh
echo "$*" >> "$FAKE_LOG"
here=$(pwd)
artifact() { printf '{"reason":"compiler-artifact","package_id":"path+file://%s#sample@0.1.0","manifest_path":"%s/Cargo.toml","target":{"kind":["%s"],"name":"%s","src_path":"%s/%s"},"profile":{"test":true},"executable":"%s/target/debug/deps/%s"}\n' "$here" "$here" "$1" "$2" "$here" "$3" "$here" "$4"; }
case "$*" in
    *"--no-run"*) artifact lib sample src/lib.rs sample-1a; artifact test it tests/it.rs it-2b; echo '{"reason":"build-finished","success":true}' ;;
    *"--list"*)
        echo '     Running unittests src/lib.rs (target/debug/deps/sample-1a)'
        printf 'tests::adds: test\ntests::fails: test\ntests::later: test\n'
        echo '     Running tests/it.rs (target/debug/deps/it-2b)'
        echo 'outside: test'
        echo '   Doc-tests sample' ;;
    "nextest list"*) printf '{"rust-suites":{"sample":{"package-name":"sample","binary-id":"sample","binary-name":"sample","kind":"lib","binary-path":"%s/t/sample-1a","cwd":"%s","testcases":{"tests::adds":{"ignored":false},"tests::fails":{"ignored":false},"tests::later":{"ignored":true}}}}}\n' "$here" "$here" ;;
    "nextest run"*)
        for a in "$@"; do case $a in blit:*) report=$(sed -n 's/^path = "\(.*\)"/\1/p' "${a#blit:}") ;; esac; done
        echo '        PASS [   0.004s] (1/2) sample tests::adds'
        echo '        FAIL [   0.004s] (2/2) sample tests::fails'
        printf '<testsuites><testsuite name="sample"><testcase name="tests::adds" classname="sample" time="0.1"/><testcase name="tests::fails" classname="sample" time="0.1"><failure message="no">no</failure></testcase></testsuite></testsuites>' > "$report"
        exit 100 ;;
    test*)
        echo '     Running unittests src/lib.rs (target/debug/deps/sample-9z)'  # (built another way since it was listed)
        case "$*" in *"--exact"*) case "$*" in *tests::adds*) echo 'test tests::adds ... ok'; echo; echo 'test result: ok. 1 passed; 0 failed; 0 ignored; 0 measured; 2 filtered out; finished in 0.00s'; exit 0 ;; esac ;; esac
        printf 'test tests::adds ... ok\ntest tests::later ... ignored, slow\ntest tests::fails ... FAILED\n\nfailures:\n\n---- tests::fails stdout ----\n\n'
        printf "thread 'tests::fails' (12) panicked at src/lib.rs:17:9:\nassertion \`left == right\` failed: the sum\n  left: 3\n right: 4\n\n\nfailures:\n    tests::fails\n\n"
        printf 'test result: FAILED. 1 passed; 1 failed; 1 ignored; 0 measured; 0 filtered out; finished in 0.00s\n\n'
        echo '     Running tests/it.rs (target/debug/deps/it-2b)'
        printf 'test outside ... ok\n\ntest result: ok. 1 passed; 0 failed; 0 ignored; 0 measured; 0 filtered out; finished in 0.00s\n'
        exit 101 ;;
    build*)
        printf 'error[E0502]: cannot borrow `v` as mutable because it is also borrowed as immutable\n --> src/main.rs:4:5\n  |\n3 |     let first = &v[0];\n  |                  - immutable borrow occurs here\n4 |     v.push(4);\n  |     ^^^^^^^^^ mutable borrow occurs here\n\nerror: could not compile `sample` (bin "sample") due to 1 previous error\n'
        exit 101 ;;
esac
"""


def crate(t, main=MAIN):
    t.write("app/Cargo.toml", '[package]\nname = "sample"\nversion = "0.1.0"\nedition = "2021"\n')
    t.write("app/src/lib.rs", LIB)
    t.write("app/src/main.rs", main)
    t.write("app/tests/it.rs", "#[test]\nfn outside() {\n    assert_eq!(sample::add(2, 2), 4);\n}\n")
    return t.path("app")


def stand_in(t):
    """A crate, and the stand-in for cargo first on the PATH."""
    t.init(NO_LSP)
    P = crate(t)
    t.write("bin/cargo", CARGO, 0o755)
    t.env.update({"PATH": t.path("bin") + ":" + os.environ["PATH"], "FAKE_LOG": t.path("cargo.txt")})
    return P


def lines(t, script, file, **kw):
    return t.once("workdir:%s;buildsettle;frame;%s" % (os.path.dirname(os.path.dirname(file)), script), file, size="1400x900", **kw)


def last(out, said=False):
    out = [l for l in out if l.startswith("blit: ") == said]
    return out[-1] if out else ""


def commands(t):
    with open(t.path("cargo.txt")) as f:
        return f.read().splitlines()


# ---------------------------------------------------------------- with the stand-in

def test_cargos_tasks(t):
    P = stand_in(t)
    got = " ".join(lines(t, "builddump", P + "/src/main.rs"))
    for name in ("Build", "Build (release)", "Check", "Test", "Clippy", "Format", "Documentation", "Clean", "Run sample"):
        t.check("the Build tab has " + name, name in got, True)
    got = last(lines(t, "buildrun:Build;buildwait;buildproblemsdump", P + "/src/main.rs"))
    t.check("a borrow error, with the borrow it names", "src/main.rs:4:5" in got and "E0502" in got and "immutable borrow occurs here" in got, True)


def test_the_tests_tab(t):
    P = stand_in(t)
    f = P + "/src/lib.rs"
    t.check("each program's tests, and the marks where they are written", last(lines(t, "command:Run the tests;testdump", f)),
            "sample (lib): +tests::adds xtests::fails -tests::later | sample (tests/it.rs): +outside | here: 10+ 15x 22.")
    got = last(lines(t, "command:Run the tests;testdump;command:Show the test's failure;testfailure", f))
    t.check("a failure's two values", "left:  3 | right: 4" in got, True)
    os.remove(t.path("cargo.txt"))
    got = last(lines(t, "testdump;vim:11G;command:Run the test at the cursor;testdump", f))
    t.check("the one at the cursor", got, "sample (lib): +tests::adds .tests::fails .tests::later | sample (tests/it.rs): .outside | here: 10+ 15. 22.")
    t.check("asked for alone", commands(t)[-1], "test --no-fail-fast -p sample --lib -- --exact tests::adds")
    alike = "test --no-fail-fast -p sample --lib -- --exact tests::adds tests::fails tests::later"
    last(lines(t, "testdump;command:Run the tests in this file;testdump", f))
    t.check("the file's", commands(t)[-1], alike)
    last(lines(t, "testdump;vim:7G;command:Run the tests in this class;testdump", f))
    t.check("its module's", commands(t)[-1], alike)
    t.check("in no module: said", last(lines(t, "testdump;vim:2G;command:Run the tests in this class", f), True), "blit: No test class around the cursor")


def test_nextest(t):
    P = stand_in(t)
    t.write("app/.config/nextest.toml", "[profile.default]\nretries = 0\n")
    shutil.copy(t.path("bin/cargo"), t.path("bin/cargo-nextest"))
    got = last(lines(t, "command:Run the tests;testdump", P + "/src/lib.rs"))
    t.check("nextest's, where the project has its settings", got, "sample (lib): +tests::adds xtests::fails .tests::later | here: 10+ 15x 22.")


def test_a_tool_that_is_missing(t):
    # cargo not there: said by its name, and the rest goes on.
    t.init(NO_LSP)
    P = crate(t)
    path = ":".join(d for d in os.environ["PATH"].split(":") if not os.path.exists(os.path.join(d, "cargo")))
    if shutil.which("cargo", path=path) or not shutil.which("sh", path=path):
        t.skip("cargo is among the system's own programs")
    t.write("home/.profile", "")
    out = lines(t, "command:Run the tests;testdump", P + "/src/lib.rs", env={"PATH": path, "HOME": t.path("home")})
    t.check("cargo named", any("cargo is not installed on" in l for l in out), True)


def test_the_language_server_not_all_there(t):
    # rustup's stand-in for a component it has not added: what to do, said.
    t.init(INIT)
    P = crate(t)
    t.write("bin/rust-analyzer", "#!/bin/sh\necho \"error: Unknown binary 'rust-analyzer' in official toolchain 'stable'.\" >&2\nexit 1\n", 0o755)
    out = lines(t, "lspsettle;statusdump", P + "/src/main.rs", env={"PATH": t.path("bin") + ":" + os.environ["PATH"]})
    t.check("how to add it", any("rustup component add rust-analyzer" in l for l in out), True)


# ---------------------------------------------------------------- with the real one

def real(t, *more):
    for name in ("cargo", "rustc") + more:
        if not shutil.which(name) or subprocess.run([name, "--version"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode != 0:
            t.skip("no " + name)
    # (Rust's own folders found from a HOME of the test's.)
    for v, d in (("RUSTUP_HOME", ".rustup"), ("CARGO_HOME", ".cargo")):
        t.env[v] = os.environ.get(v) or os.path.join(os.path.expanduser("~"), d)
    t.env["CARGO_NET_OFFLINE"] = "true"


def test_a_sample_crate(t):
    # One borrow error, one failing test and one breakpoint.
    real(t)
    t.init(NO_LSP)
    P = crate(t, BORROW)
    got = last(lines(t, "buildrun:Build;buildwait:240000;buildproblemsdump", P + "/src/main.rs"))
    t.check("the borrow error", "src/main.rs:4:5" in got and "E0502" in got and "immutable borrow occurs here" in got, True)
    t.write("app/src/main.rs", MAIN)
    out = lines(t, "buildrun:Run sample;buildwait:240000;builddump:text", P + "/src/main.rs")
    t.check("built and run", any('hello [1, 2, 3, 4] {"ann": 41} Some(5)' in l for l in out), True)
    got = last(lines(t, "command:Run the tests;testdump;buildproblemsdump;testdump", P + "/src/lib.rs"))
    t.check("the failing test, among those that pass", got,
            "sample (lib): +tests::adds xtests::fails -tests::later | sample (tests/it.rs): +outside | here: 10+ 15x 22.")
    if not debug.has_debugger():
        t.skip("no debugger")
    # Its own types as what they hold, in each debugger here.
    for a in debug.adapters():
        out = lines(t, a + "debug:program=%s/target/debug/sample;break:10;key:F5;debugwait:stopped;debugdump" % P, P + "/src/main.rs")
        got = last(out)
        t.check(a + "stopped at the breakpoint", "main@10" in got, True)
        t.check(a + "the String read", bool(re.search(r'name="hello"', got)), True)
        t.check(a + "the Vec by its size", bool(re.search(r"\bv=(Vec\(size=4\)|size=4)", got)), True)
        t.check(a + "the HashMap by its size", bool(re.search(r"ages=(HashMap\(size=1\)|size=1)", got)), True)
        t.check(a + "the Option by what it has", bool(re.search(r"some=Some\(5\)", got)), True)
        out = lines(t, a + "testdump;break:17;vim:16G;command:Debug the test at the cursor;debugwait:stopped;debugdump", P + "/src/lib.rs")
        got = last(out)
        t.check(a + "a test stopped in", "fails@17" in got and "got=3" in got, True)


def test_a_workspace(t):
    # A workspace of two crates with tests of the same names: each its own.
    real(t)
    t.init(NO_LSP)
    t.write("w/Cargo.toml", '[workspace]\nmembers = ["crates/*"]\nresolver = "2"\n')
    for n, sum_ in (("a", 2), ("b", 3)):
        t.write("w/crates/%s/Cargo.toml" % n, '[package]\nname = "c-%s"\nversion = "0.1.0"\nedition = "2021"\n' % n)
        t.write("w/crates/%s/src/lib.rs" % n, LIB)
        t.write("w/crates/%s/tests/it.rs" % n, "#[test]\nfn outside() {\n    assert_eq!(c_%s::add(1, 1), %d);\n}\n" % (n, sum_))
    f = t.path("w/crates/b/tests/it.rs")
    out = t.once("workdir:%s;buildsettle;frame;command:Run the tests;testdump;buildproblemsdump" % t.path("w"), f, size="1400x900")
    t.check("each crate's tests", last(out[:-1]), "c-a (lib): +tests::adds xtests::fails -tests::later | c-a (tests/it.rs): +outside | "
            "c-b (lib): +tests::adds xtests::fails -tests::later | c-b (tests/it.rs): xoutside | here: 2x")
    t.check("a failure's place, though cargo names it from the crate's folder", re.search(r"/w/crates/b/tests/it\.rs:3:5 assertion [^|]*\(outside\)", out[-1]) is not None and re.search(r"/w/crates/a/src/lib\.rs:17:9 assertion [^|]*\(tests::fails\)", out[-1]) is not None, True)


def test_the_borrow_error_as_it_is_written(t):
    # rust-analyzer, with nothing in init.lua: the borrow checker's error.
    # (`cargo check` finds it, and rust-analyzer sends that by itself; then it
    # has blit ask for what it finds itself, which does not have it. It checks
    # twice as it starts, and takes the error back for a moment in between:
    # so it is waited for once more, when the server has nothing left to do.)
    real(t, "rust-analyzer")
    t.init(INIT)
    P = crate(t, BORROW)
    out = lines(t, "lspwait:indexed;problemswait:cannot borrow;lspwait:indexed;problemswait:cannot borrow;problemsdump;lspdump", P + "/src/main.rs")
    t.check("the error, in the Problems tab, and it stays there", any("E 4 cannot borrow `v` as mutable" in l for l in out), True)
    t.check("its server, the crate's", last(out).split(" | ")[0], "rust-analyzer app 1")
    out = lines(t, "lspwait:indexed;problemswait:cannot borrow;vim:4G;key:End;key:Return;text:v.is_emp;key:ctrl+space;compwait:is_empty;compdump", P + "/src/main.rs")
    t.check("a Vec's methods completed", last(out).startswith("is_empty()"), True)
    # Its postfix templates (`.if`, `.match` ...) and blit's: each listed once.
    out = lines(t, "lspwait:indexed;problemswait:cannot borrow;vim:4G;key:End;key:Return;text:v.is_empty();text:.;compwait:match;compdump", P + "/src/main.rs")
    rows = [r.split("  ")[0] for r in last(out).split(" || ")[0].split(" | ")]
    t.check("a template both have: once", [rows.count(n) for n in ("if", "match", "not", "dbg")], [1, 1, 1, 1])
    t.check("one that goes by two names: once", rows.count("ret") + rows.count("return"), 1)
    t.check("one of blit's alone", rows.count("ifn"), 1)
