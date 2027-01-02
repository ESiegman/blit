"""Bazel and Spack with nothing set up. A Bazel workspace's targets in the
Build tab, built, run and debugged; its test targets in the Tests tab, one of
them stopped in; clangd given the commands Bazel would run. A Spack
environment given to the build, a language server and the debugger's program,
the folder's own or one chosen, and what is said when Spack, or what is in it,
is not there. By stand-ins for both (tests/fake-bazel.py, tests/fake-spack.sh).
"""

import json
import os
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import debug  # noqa: E402

TESTS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
INIT = "blit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"
NO_LSP = INIT + "blit.opt.lsp.enabled = false\n"

MAIN = """#include "lib/sums.hpp"
#include <cstdio>

int main(int argc, char** argv) {
    const int total = add(argc, 40);
    std::printf("total %d %s\\n", total, argc > 1 ? argv[1] : "");
    return 0;
}
"""
SUMS_TEST = """#include "lib/sums.hpp"

int main() {
    const int got = add(2, 3);
    return got == 5 ? 0 : 1;
}
"""
BROKEN_TEST = """#include "lib/sums.hpp"
#include <cstdio>

int main() {
    if (add(2, 2) == 5) return 0;
    std::printf("tests/broken_test.cc:5: 2 + 2 is not 5\\n");
    return 1;
}
"""


def workspace(t, init=NO_LSP):
    t.tool("c++")
    t.init(init)
    t.write("w/MODULE.bazel", 'module(name = "sample")\n')
    t.write("w/lib/BUILD.bazel", 'cc_library(name = "sums", srcs = ["sums.cc"], hdrs = ["sums.hpp"])\n')
    t.write("w/lib/sums.hpp", "int add(int a, int b);\n")
    t.write("w/lib/sums.cc", '#include "lib/sums.hpp"\n\nint add(int a, int b) {\n    return a + b;\n}\n')
    t.write("w/src/BUILD.bazel", 'cc_binary(\n    name = "app",\n    srcs = ["main.cc"],\n    args = ["three"],\n    deps = ["//lib:sums"],\n)\n')
    t.write("w/src/main.cc", MAIN)
    t.write("w/tests/BUILD.bazel", "".join('%s(\n    name = "%s",\n    srcs = ["%s"],\n)\n' % r for r in (
        ("cc_test", "broken_test", "broken_test.cc"), ("sh_test", "script_test", "script.sh"), ("cc_test", "sums_test", "sums_test.cc"))))
    t.write("w/tests/sums_test.cc", SUMS_TEST)
    t.write("w/tests/broken_test.cc", BROKEN_TEST)
    t.write("w/tests/script.sh", "#!/bin/sh\nexit 0\n")
    t.write("bin/bazel", '#!/bin/sh\nexec "%s" "%s/fake-bazel.py" "$@"\n' % (sys.executable, TESTS), 0o755)
    t.env.update({"PATH": t.path("bin") + ":" + os.environ["PATH"], "FAKE_LOG": t.path("asked.txt"), "FAKE_BAZEL_BASE": t.path("base")})
    return t.path("w")


def lines(t, root, script, file, **kw):
    return t.once("workdir:%s;buildsettle;frame;%s" % (root, script), root + "/" + file, size="1400x900", **kw)


def last(out):
    out = [l for l in out if not l.startswith("blit: ")]
    return out[-1] if out else ""


def asked(t):
    with open(t.path("asked.txt")) as f:
        return f.read().splitlines()


# ---------------------------------------------------------------- Bazel

def test_bazels_targets(t):
    W = workspace(t)
    got = " ".join(lines(t, W, "builddump", "src/main.cc"))
    for name in ("Build", "Test", "Build a target\u2026", "Run a program\u2026", "Test a target\u2026", "Clean", "Build //src:app (debug)", "Run //src:app"):
        t.check("the Build tab has " + name, name in got, True)
    t.check("Bazel was not run to say so", os.path.exists(t.path("asked.txt")), False)
    out = lines(t, W, "buildrun:Run //src:app;buildwait;builddump:text", "src/main.cc")
    t.check("built for the debugger, then run with its own args", any("total 42 three" in l for l in out), True)
    t.check("as Bazel is asked", asked(t), ["build -c dbg //src:app"])
    out = lines(t, W, "buildrun:Build a target\u2026;settle;luawait;text:lib:sums;key:Return;buildwait", "src/main.cc")
    t.check("one chosen from what Bazel lists", asked(t)[-1], "build //lib:sums")


def test_the_tests_tab(t):
    W = workspace(t)
    got = last(lines(t, W, "command:Run the tests;testdump", "tests/BUILD.bazel"))
    t.check("each target a test, marked where it is written", got, "//tests: xbroken_test +script_test +sums_test | here: 1x 5+ 9+")
    t.check("all of them, whatever fails", [a for a in asked(t) if a.startswith("test ")][0].endswith("--build_tests_only //..."), True)
    got = last(lines(t, W, "command:Run the tests;testdump;command:Show the test's failure;testfailure", "tests/BUILD.bazel"))
    t.check("what a failure printed", "2 + 2 is not 5" in got, True)
    got = last(lines(t, W, "testdump;vim:9G;command:Run the test at the cursor;testdump", "tests/BUILD.bazel"))
    t.check("the one at the cursor alone", (got, asked(t)[-1].split()[-1]), ("//tests: .broken_test .script_test +sums_test | here: 1. 5. 9+", "//tests:sums_test"))
    # One that does not compile: the compiler's words.
    t.write("w/tests/broken_test.cc", "int main() { return undefined_thing; }\n")
    got = last(lines(t, W, "command:Run the tests;testdump;command:Show the test's failure;testfailure", "tests/BUILD.bazel"))
    t.check("one that does not build", "does not build" in got and "undefined_thing" in got, True)


def test_the_debugger(t):
    if not debug.has_debugger():
        t.skip("no debugger")
    W = workspace(t)
    # (Bazel's sources are in /proc/self/cwd, as its programs say.)
    for a in debug.adapters():
        got = last(lines(t, W, a + "buildrun:Run //src:app;buildwait;break:6;key:F5;debugwait:stopped;debugdump", "src/main.cc"))
        t.check(a + "a program stopped in", "main@6" in got and "total=42" in got, True)
        got = last(lines(t, W, a + "testdump;break:5;open:%s/tests/BUILD.bazel;vim:9G;command:Debug the test at the cursor;debugwait:stopped;debugdump" % W, "tests/sums_test.cc"))
        t.check(a + "a test stopped in", "main@5" in got and "got=5" in got, True)
        t.check(a + "nothing built after it", [c for c in asked(t) if c.startswith("build")][-1], "build -c dbg //tests:sums_test")
        got = last(lines(t, W, a + "debug:program=%s/bazel-bin/src/app;break:6;key:F5;debugwait:stopped;debugdump" % W, "src/main.cc"))
        t.check(a + "a program given built with its debug information", "main@6" in got and [c for c in asked(t) if c.startswith("build")][-1] == "build -c dbg //src:app", True)


def fakelsp(t):
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    if not os.access(fake, os.X_OK):
        t.skip("no blit_fakelsp beside blit")
    return fake


def test_clangd_gets_bazels_commands(t):
    # clangd's stand-in keeps how it was started: with no database, then,
    # Bazel asked, with the one made.
    fake = fakelsp(t)
    W = workspace(t, INIT)
    t.write("bin/clangd", '#!/bin/sh\necho "$@" >> "%s"\nexec "%s" --name clangd\n' % (t.path("clangd.txt"), fake), 0o755)
    out = lines(t, W, "lspsettle;bazelwait;lspsettle;cmakedump:db", "src/main.cc")
    made = [l for l in out if l.endswith("/compile_commands.json")]
    t.check("a database made", len(made), 1)
    if not made:
        return
    with open(made[0]) as f:
        db = {os.path.relpath(e["file"], W): e["arguments"] for e in json.load(f)}
    t.check("each source once", sorted(db), ["lib/sums.cc", "src/main.cc", "tests/broken_test.cc", "tests/sums_test.cc"])
    t.check("as Bazel compiles it", db["src/main.cc"], ["/usr/bin/c++", "-DFROM_BAZEL=1", "-iquote", ".", "-iquote", t.path("base") + "/execroot/_main/bazel-out/k8-fastbuild/bin", "-c", W + "/src/main.cc", "-o", "x.o"])
    t.check("the workspace itself left as it was", os.path.exists(W + "/compile_commands.json"), False)
    with open(t.path("clangd.txt")) as f:
        starts = f.read().splitlines()
    t.check("clangd started again with it", "--compile-commands-dir=" + os.path.dirname(made[0]) in starts[-1], True)
    # The next time it is there at once; a BUILD file saved, it is made again.
    before = len([a for a in asked(t) if a.startswith("aquery")])
    lines(t, W, "lspsettle;bazelwait;text:# more;key:ctrl+s;frame;bazelwait", "src/BUILD.bazel")
    t.check("made again as a BUILD file is saved", len([a for a in asked(t) if a.startswith("aquery")]) > before, True)
    # The assembly view and the checkers read the same one.
    out = lines(t, W, "command:Show this file's compile command;docdump", "src/main.cc")
    t.check("a file's command", "FROM_BAZEL" in " ".join(out), True)
    lines(t, W, "command:Write compile_commands.json from Bazel;bazelwait;settle;frame", "src/main.cc")
    t.check("written into the workspace when asked", os.path.exists(W + "/compile_commands.json"), True)


def test_a_folder_not_trusted(t):
    # Bazel runs a workspace's own rules to answer: not until it is trusted.
    fake = fakelsp(t)
    W = workspace(t, INIT)
    t.write("bin/clangd", '#!/bin/sh\nexec "%s" --name clangd\n' % fake, 0o755)
    real = {"BLIT_TRUST_PROJECTS": None}
    out = lines(t, W, "lspsettle;bazelwait;testdump;toastdump", "tests/BUILD.bazel", env=real)
    t.check("nothing asked of Bazel", os.path.exists(t.path("asked.txt")), False)
    t.check("said", any("MODULE.bazel" in l and "is not trusted" in l for l in out), True)


def test_no_bazel(t):
    # Not installed: named, and the rest goes on.
    fake = fakelsp(t)
    W = workspace(t, INIT)
    os.remove(t.path("bin/bazel"))
    if shutil.which("bazel"):
        t.skip("bazel is among the system's own programs")
    t.write("bin/clangd", '#!/bin/sh\nexec "%s" --name clangd\n' % fake, 0o755)
    out = lines(t, W, "lspsettle;bazelwait;command:Run the tests;testdump;builddump", "src/main.cc")
    t.check("said for clangd", any("Bazel is not installed" in l for l in out), True)
    t.check("said for the tests", any("bazel is not installed" in l for l in out), True)
    t.check("its targets still listed", any("Run //src:app" in l for l in out), True)


# ---------------------------------------------------------------- Spack

def project(t, init=NO_LSP, yaml="spack:\n  specs: [greet]\n  view: true\n"):
    t.init(init)
    t.write("p/spack.yaml", yaml)
    t.write("p/main.c", '#include <greet.h>\n#include <stdio.h>\n\nint main(void) {\n    puts(GREETING);\n    return 0;\n}\n')
    t.write("p/Makefile", "app: main.c\n\tcc -g -I$${CMAKE_PREFIX_PATH%%:*}/include -o app main.c\n")
    t.write("spack/bin/spack", open(os.path.join(TESTS, "fake-spack.sh")).read(), 0o755)
    os.makedirs(t.path("envs"), exist_ok=True)
    t.env.update({"SHELL": "/bin/sh", "SPACK_ROOT": t.path("spack"), "FAKE_LOG": t.path("asked.txt"), "FAKE_SPACK_ENVS": t.path("envs")})
    return t.path("p")


def variables(line):
    return dict(v.split("=", 1) for v in line.split(" | ") if "=" in v)


def test_spacks_environment(t):
    t.tool("make")
    P = project(t)
    out = lines(t, P, "projenvdump:%s;settle;toastdump;builddump" % P, "main.c")
    t.check("nothing installed yet: said", any("Nothing of this folder's Spack environment is installed yet" in l for l in out), True)
    t.check("its tasks", all(any(n in l for l in out) for n in ("Install", "Concretize", "Installed packages")), True)
    # Installed from the Build tab: what is started next has it, with no
    # restart. (Spack is not on the PATH here: found by SPACK_ROOT.)
    out = lines(t, P, "projenvdump:%s;buildrun:Install;buildwait;settle;projenvdump:%s;buildrun:make;buildwait;builddump:text" % (P, P), "main.c")
    env = variables([l for l in out if "SPACK_ENV=" in l][-1])
    view = P + "/.spack-env/view"
    t.check("its packages found", (env.get("SPACK_ENV"), env.get("CMAKE_PREFIX_PATH"), env.get("PATH", "").split(":")[0]), (P, view, view + "/bin"))
    t.check("the project builds with them", os.access(P + "/app", os.X_OK), True)
    if debug.has_debugger():
        got = last(lines(t, P, "projenvdump:%s;debug:program=%s/app;break:5;key:F5;debugwait:stopped;debugdump" % (P, P), "main.c"))
        t.check("and its program is debugged", "main@5" in got, True)


def test_spack_for_a_language_server(t):
    fake = fakelsp(t)
    P = project(t, INIT)
    # (A server installed by Spack is found there, and clangd is told of the headers.)
    t.write("bin/clangd", '#!/bin/sh\necho "prefix $CMAKE_PREFIX_PATH" >> "%s"\nexec "%s" --name clangd\n' % (t.path("clangd.txt"), fake), 0o755)
    os.makedirs(P + "/store/greet/include")
    os.makedirs(P + "/.spack-env")
    os.symlink(P + "/store/greet", P + "/.spack-env/view")
    lines(t, P, "projenvdump:%s;lspsettle" % P, "main.c", env={"PATH": t.path("bin") + ":" + os.environ["PATH"]})
    with open(t.path("clangd.txt")) as f:
        t.check("started in it", f.read().splitlines()[-1], "prefix " + P + "/.spack-env/view")


def test_spack_without_a_view(t):
    P = project(t, yaml="spack:\n  specs: [greet]\n  view: false\n")
    os.makedirs(P + "/store/greet/bin")
    env = variables(last(lines(t, P, "projenvdump:%s" % P, "main.c")))
    t.check("its packages loaded one by one", (env.get("SPACK_ENV"), env.get("CMAKE_PREFIX_PATH")), (P, P + "/store/greet"))


def test_a_spack_environment_chosen(t):
    P = project(t)
    t.write("envs/work/spack.yaml", "spack:\n  specs: [greet]\n")
    pick = "command:Choose the Spack environment\u2026;luawait;settle;finddump;text:%s;key:Return;settle;projenvdump:" + P
    out = lines(t, P, pick % "work", "main.c")
    t.check("what there is to choose", [l for l in out if l.startswith("pick ")][-1:] != [] and all(any(n in l for l in out) for n in ("This folder's own (spack.yaml)", "work", "None")), True)
    t.check("the one chosen", variables(last(out)).get("SPACK_ENV"), t.path("envs/work"))
    t.check("kept for the project", variables(last(lines(t, P, "projenvdump:" + P, "main.c"))).get("SPACK_ENV"), t.path("envs/work"))
    out = lines(t, P, pick % "None", "main.c")
    t.check("none", "SPACK_ENV" in last(out), False)


def test_spack_that_fails(t):
    P = project(t, yaml="nonsense\n")
    out = lines(t, P, "projenvdump:%s;settle;toastdump" % P, "main.c")
    t.check("why, in Spack's words", any("cannot be used" in l and "Invalid environment configuration" in l for l in out), True)
    os.remove(t.path("spack/bin/spack"))
    if shutil.which("spack"):
        t.skip("spack is among the system's own programs")
    out = lines(t, P, "projenvdump:%s;settle;toastdump" % P, "main.c")
    t.check("not installed: named", any("spack is not installed on " in l for l in out), True)


def test_spack_waits_for_trust(t):
    P = project(t)
    out = lines(t, P, "projenvdump:%s;settle;toastdump" % P, "main.c", env={"BLIT_TRUST_PROJECTS": None})
    t.check("not activated", os.path.exists(t.path("asked.txt")), False)
    t.check("said", any("spack.yaml" in l and "is not trusted" in l for l in out), True)
