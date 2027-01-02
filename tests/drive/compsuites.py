"""Compilers' test suites in the Tests tab: lit's tests (FileCheck's checks)
and DejaGnu's (GCC's directives) found by the project's builds, listed, run,
run again until they fail, and a check that failed opened at its line with the
expected and the actual text beside it. By stand-ins for lit, runtest and a
compiler that say what the real ones said (tests/suites: lit 22, GCC 16 for
x86-64 and RISC-V); once more with the real ones where they are.
"""

import os
import re
import shutil
import stat

INIT = "blit.opt.git.enabled = false\nblit.opt.editor.restore = false\nblit.opt.lsp.enabled = false\n"

# A stand-in for lit: the tests recorded, those whose files are there; a
# file with FIXED in it passes.
LIT = r"""#!/usr/bin/env python3
import json, os, sys
top = "@TOP@"
args = sys.argv[1:]
with open(top + "/lit.log", "a") as f: f.write(" ".join(args).replace(top, "@") + "\n")
def recorded(name): return open("@DATA@/lit/" + name).read().replace("@SRC@", top)
if "--show-tests" in args:
    lines = recorded("list.txt").splitlines()
    print("\n".join(l for l in lines if not l.startswith("  Tiny :: ") or os.path.exists(top + "/test/" + l.split(" :: ")[1])))
    extra = [f for f in sorted(os.listdir(top + "/test/Opt")) if f.startswith("new")]
    for f in extra: print("  Tiny :: Opt/" + f)
    sys.exit(0)
report = args[args.index("-o") + 1]
files = []
for a in args[args.index("-o") + 2:]:
    files += open(a[1:]).read().split() if a.startswith("@") else [a]
every = json.loads(recorded("report.json"))
tests, bad = [], 0
for t in every["tests"] + [{"name": "Tiny :: Opt/" + f, "code": "PASS", "elapsed": 0.01, "output": ""} for f in os.listdir(top + "/test/Opt") if f.startswith("new")]:
    path = top + "/test/" + t["name"].split(" :: ")[1]
    if not os.path.exists(path) or not any(path == f or path.startswith(f.rstrip("/") + "/") for f in files): continue
    if t["code"] == "FAIL" and "FIXED" in open(path).read(): t["code"], t["output"] = "PASS", ""
    bad += t["code"] == "FAIL"
    tests.append(t)
for n, t in enumerate(tests): print("%s: %s (%d of %d)" % (t["code"], t["name"], n + 1, len(tests)))
print("\nTotal Discovered Tests: %d\n  Passed: %d (0%%)\n  Failed: %d (0%%)" % (len(tests), sum(t["code"] == "PASS" for t in tests), bad))
with open(report, "w") as f: json.dump(dict(every, tests=tests), f)
sys.exit(1 if bad else 0)
"""

# A stand-in for DejaGnu's runtest: the recorded log's lines of the files
# asked for ("dg.exp='gcc.dg/a.c gcc.dg/b.c'"; nothing asked: all of them).
RUNTEST = r"""#!/usr/bin/env python3
import os, re, sys
src, build = open("../../src").read().strip(), os.getcwd()
with open("../../runtest.log", "a") as f: f.write(" ".join(sys.argv[1:]) + "\n")
asked = [w for a in sys.argv[3:] for w in a.split("=", 1)[-1].split()] if len(sys.argv) > 3 else None
print("\t\t=== gcc tests ===\n", flush=True)
cur, out, pend, tail, past, over = None, [], [], [], False, False
def wanted(name): return asked is None or name in asked or os.path.basename(name) in asked
for l in open("@DATA@/gcc/" + open("../../kind").read().strip() + ".log"):
    l = l.replace("@SRC@", src).replace("@BUILD@", build)
    if l.startswith("\t\t=== gcc Summary"): over = True
    if over or l.startswith("\t\t===") or re.match(r"Running .*\.exp \.\.\.", l):
        if cur and wanted(cur): out += tail
        out += [l]
        cur, pend, tail, past = None, [], [], False
        continue
    m = re.match(r"(PASS|FAIL|XPASS|XFAIL|UNRESOLVED|UNSUPPORTED): (\S+)", l)
    if m:
        if cur and wanted(cur): out += tail
        cur = m.group(2)
        if wanted(cur): out += pend + [l]
        if wanted(cur) and m.group(1) not in ("PASS", "XFAIL", "UNSUPPORTED"): print(l, end="", flush=True)
        pend, tail, past = [], [], False
        continue
    past = past or l.startswith(("Executing on ", "Setting ", "spawn "))
    (pend if past else tail).append(l)
with open("gcc.log", "w") as f: f.writelines(out)
"""

MAKEFILE = """srcdir = @SRC@
lang_checks = check-gcc
site.exp:
\t@echo 'set srcdir "@SRC@"' > site.exp
\t@echo 'set srcdir "$${srcdir}/testsuite"' >> site.exp
check-gcc: site.exp
\t-@mkdir -p testsuite/gcc; cd testsuite/gcc && runtest --tool gcc $(RUNTESTFLAGS)
"""

ADD3_S = "\t.file\t\"add3.c\"\n\t.text\n\t.globl\tadd3\nadd3:\n.LFB0:\n\taddiw\ta0,a0,3\n\tret\n"

LIT_TESTS = "Tiny :: CodeGen/MSP430: %sadd.ll | Tiny :: CodeGen/RISCV: %sadd.ll | Tiny :: Opt: %scrash.test %sfold.ll %sok.ll %sun.ll %sxf.ll"
NOT_RUN = LIT_TESTS % (("." ,) * 7)
RUN = LIT_TESTS % ("x", "x", "x", "x", "+", "-", "+")


def base(t):
    """The project's folder, with only the stand-ins and the system's own programs to run."""
    t.init(INIT)
    P = t.path("comp")
    os.makedirs(P, exist_ok=True)
    t.env["HOME"] = t.path("home")
    os.makedirs(t.path("home"), exist_ok=True)
    os.makedirs(t.path("bin"), exist_ok=True)
    t.env["PATH"] = t.path("bin") + ":/usr/bin:/bin"
    return P


def lit_project(t):
    P = base(t)
    data = os.path.join(t.here, "suites")
    shutil.copytree(data + "/lit/test", P + "/test")
    os.rename(P + "/test/lit.cfg.py.in", P + "/test/lit.cfg.py")
    t.write("bin/lit", LIT.replace("@TOP@", P).replace("@DATA@", data), 0o755)
    return P


def gcc_project(t, *kinds):
    """GCC's testsuite, and a build beside it for each of the kinds."""
    P = base(t)
    data = os.path.join(t.here, "suites")
    shutil.copytree(data + "/gcc/testsuite", P + "/gcc/testsuite")
    t.write("bin/runtest", RUNTEST.replace("@DATA@", data), 0o755)
    t.write("bin/riscv64-linux-gnu-gcc-16", "#!/bin/sh\nprintf '%s' '" + ADD3_S.replace("\\", "\\\\") + "' > add3.s\n", 0o755)
    for k in kinds:
        t.write("comp-%s/config.status" % k, "#!/bin/sh\nsrcdir='../comp'\n")
        t.write("comp-%s/gcc/Makefile" % k, MAKEFILE.replace("@SRC@", P + "/gcc"))
        t.write("comp-%s/gcc/kind" % k, k + "\n")
        t.write("comp-%s/gcc/src" % k, P + "/gcc\n")
    return P


def run(t, P, script, *files, **kw):
    kw.setdefault("size", "1500x900")
    return [l.replace(t.dir, "@") for l in t.once("workdir:%s;frame;%s" % (P, script), *files, **kw)]


def last(lines):
    lines = [l for l in lines if not l.startswith("blit: ")]
    return lines[-1] if lines else ""


def read(path):
    try:
        with open(path) as f:
            return f.read()
    except OSError:
        return ""


def test_lit(t):
    P = lit_project(t)
    add = P + "/test/CodeGen/RISCV/add.ll"
    t.check("lit's tests, by suite and folder; the file's mark at its RUN line", last(run(t, P, "testdump", add)), NOT_RUN + " | here: 1.")
    got = run(t, P, "testdump;command:Run the tests;testdump;problemsdump", add)
    t.check("all run, and a mark at the check that failed", [l for l in got if l.startswith("Tiny")][-1:], [RUN + " | here: 1x 10x"])
    said = got[-1]
    t.check("each check that failed a problem at its line", [w in said for w in ("Checks that failed 4", "test/CodeGen/RISCV/add.ll", "E 10 RV64: expected string not found in input: addi a0, a0, 3", "E 5 CHECK-NEXT:", "E 2 RUN:")], [True] * 5)
    t.check("and once", said.count("RV64"), 1)
    os.remove(P + "/lit.log")
    got = run(t, P, "testdump;command:Run the test at the cursor;testdump;command:Show the test's failure;testfailure;viewtop;dump", add)
    t.check("the file in front alone", [re.sub(r"-o \S+", "-o R", l) for l in read(P + "/lit.log").splitlines() if "-o" in l], ["-v -o R  @/test/CodeGen/RISCV/add.ll".replace("  ", " ")])
    t.check("the check's page: the line wanted right above the one that is there", re.search(r"expected  addi a0, a0, 3 \|  11  actual     addiw a0, a0, 3", " ".join(got)) is not None, True)
    t.check("and the file at the check's line beside it", got[-2:], ["top 1, cursor 10", "V(H(>[add.ll*] | [Check: add.ll*])0.50 / [add.ll*])0.70"])


def test_lit_again(t):
    # The failed ones again once fixed, a file written since, and many runs of one.
    P = lit_project(t)
    f = P + "/test/Opt/fold.ll"
    b = t.blit(f, size="1500x900")
    b("workdir:%s;frame;testdump;command:Run the tests;testdump" % P)
    for d, _, names in os.walk(P + "/test"):
        for n in names:
            if n in ("add.ll", "fold.ll"):
                with open(os.path.join(d, n), "a") as out:
                    out.write("; FIXED\n")
    got = b("command:Run the failed tests again;testdump;problemsdump")
    t.check("the failed ones again: what passes now has no problem", (last(got[:-1]).split(" | here")[0], "add.ll" in got[-1], "crash.test" in got[-1]), (LIT_TESTS % ("+", "+", "x", "+", "+", "-", "+"), False, True))
    new = t.write("comp/test/Opt/new.ll", "; RUN: true\n")
    got = b("open:%s;command:Run the test at the cursor;testdump" % new)
    t.check("a test written since they were listed is found, and run", "+new.ll" in last(got), True)
    got = b("command:Run the test many times…;key:Return;testdump")
    t.check("many times, by its own runner", [l for l in got if "runs passed" in l][-1:], ["blit: new.ll: 100 runs passed"])


def test_dejagnu(t):
    P = gcc_project(t, "riscv")
    add = P + "/gcc/testsuite/gcc.target/riscv/add3.c"
    groups = "gcc.c-torture/execute: %splain.c | gcc.dg: %sok.c %srun1.c %srun2.c %sunsup.c %swarn1.c | gcc.dg/tree-ssa: %sfold1.c | gcc.target/i386: %slea.c | gcc.target/riscv: %sadd3.c %sbody.c"
    t.check("DejaGnu's tests, by folder, from a build beside the sources", last(run(t, P, "testdump", add)), groups % (("." ,) * 10) + " | here: 1.")
    got = run(t, P, "testdump;command:Run the tests;testdump", add)
    t.check("all run; those the target's scripts leave out, skipped", last(got), groups % ("x", "+", "x", "x", "-", "x", "x", "-", "x", "x") + " | here: 1x 10x 11x")
    log = P + "-riscv/gcc/runtest.log"
    os.remove(log)
    got = run(t, P, "testdump;command:Run the test at the cursor;testdump;command:Show the test's failure;testfailure;viewtop;dump;command:Show Tests;frame;key:/;text:add3;key:Return;frame;key:v;testfailure", add)
    t.check("the file in front alone, by its script", read(log), "--tool gcc riscv.exp=gcc.target/riscv/add3.c\n")
    pages = [l for l in got if "scan-assembler" in l and "actual" in l]
    t.check("the scan that failed, over the assembler made again", [w in pages[0] for w in ("scan-assembler-times at add3.c:10", "1 of 2 checks that failed", "found 0 times, 1 wanted", "With -O0, -O1", "expected  \\taddi\\ta0,a0,3 |   6  actual    \taddiw\ta0,a0,3")] if pages else got, [True] * 5)
    t.check("the file at the directive's line", "top 1, cursor 10" in got, True)
    t.check("beside the page", "V(H(>[add3.c*] | [Check: add3.c*])0.50 / [add3.c*])0.70" in got, True)
    t.check("v in the Tests tab, the next check", "scan-assembler-not at add3.c:11" in pages[-1] and "not wanted  \taddiw\t" in pages[-1] if pages else got, True)


def test_directives(t):
    # What each kind of directive wanted, and what there was.
    P = gcc_project(t, "x86")
    dg = P + "/gcc/testsuite/gcc.dg/"
    show = "testdump;command:Run the test at the cursor;testdump;command:Show the test's failure;testfailure"
    t.check("dg-output", "expected  value 42 |   1  actual    value 41" in last(run(t, P, show, dg + "run1.c")), True)
    page = last(run(t, P, show, dg + "warn1.c"))
    t.check("dg-warning", re.search(r"dg-warning at warn1.c:4 .*expected  unused variable \|   4  actual .*warning: unused parameter 'unused'", page) is not None, True)
    page = last(run(t, P, show.replace("command:Show", "vim:13G;command:Show"), dg + "warn1.c"))
    t.check("the one at the cursor", "dg-warning at warn1.c:13" in page and "actual    nothing like it" in page, True)


def test_two_builds(t):
    # Two builds of one source tree: each with its own.
    P = gcc_project(t, "riscv", "x86")
    add = P + "/gcc/testsuite/gcc.target/riscv/add3.c"
    got = last(run(t, P, "testdump;command:Run the test at the cursor;testdump", add))
    t.check("the file run in both: failed on one target, not one of the other's", [g for g in got.split(" | ") if g.startswith("gcc.target/riscv")], ["gcc.target/riscv: xadd3.c .body.c", "gcc.target/riscv (comp-x86): -add3.c .body.c"])
    t.write("comp/.blit/init.lua", "")
    t.init(INIT + 'blit.opt.compiler.builds = { "%s" }\n' % t.path("else"))
    shutil.copytree(t.path("comp-x86"), t.path("else"))
    os.remove(t.path("else/config.status"))
    got = last(run(t, P, "testdump", add))
    t.check("and a build elsewhere, by compiler.builds", "gcc.target/riscv (else): .add3.c .body.c" in got, True)


def test_in_the_build_tab(t):
    # `make check` run as a task: its lines mark the tests listed as they come, and count.
    P = gcc_project(t, "riscv")
    t.write("comp/Makefile", "check:\n\tcd ../comp-riscv/gcc && $(MAKE) check-gcc\n")
    got = run(t, P, "testdump;buildrun:make check;buildwait;testdump", P + "/gcc/testsuite/gcc.dg/run1.c")
    t.check("a task's output's results are the tests'", [g for g in last(got).split(" | ") if g.startswith("gcc.target/riscv")], ["gcc.target/riscv: xadd3.c xbody.c"])


def test_not_there(t):
    P = lit_project(t)
    f = P + "/test/Opt/fold.ll"
    os.remove(t.path("bin/lit"))
    os.makedirs(t.path("tools"), exist_ok=True)
    for tool in ("sh", "find", "sed", "awk", "sort", "head", "grep", "cat", "env", "uname", "git", "ls", "dirname", "basename", "tr", "python3"):
        if shutil.which(tool):
            os.symlink(shutil.which(tool), t.path("tools", tool))
    got = last(run(t, P, "testdump", f, env={"PATH": t.path("tools")}))
    if "Tiny" not in got:  # (a machine with a distribution's lit in /usr/lib/llvm-*)
        t.check("lit not installed: said by name", got, "No tests found: lit is not installed on %s" % t.machine)
    P = gcc_project(t, "riscv")
    os.remove(t.path("bin/runtest"))
    if not shutil.which("runtest", path="/usr/bin:/bin"):
        t.check("nor DejaGnu", "runtest is not installed on %s" % t.machine in last(run(t, P, "testdump", f)), True)


def test_not_trusted(t):
    P = lit_project(t)
    got = run(t, P, "testdump", P + "/test/Opt/fold.ll", env={"BLIT_TRUST_PROJECTS": None})
    t.check("a folder not trusted: none of its programs run to list them", ("listed once this folder is trusted" in got[-1], read(P + "/lit.log")), (True, ""))


def test_real_lit(t):
    # The real lit, opt, llc and FileCheck, where a distribution has them.
    P = lit_project(t)
    os.remove(t.path("bin/lit"))
    found = sorted(d for d in ("/usr/lib/llvm-%d/bin" % n for n in range(18, 40)) if all(os.access(d + "/" + p, os.X_OK) for p in ("opt", "llc", "FileCheck")))
    lit = shutil.which("lit") or (found and os.access(found[-1] + "/lit", os.X_OK) and found[-1] + "/lit")
    if not found or not lit:
        t.skip("no lit with opt, llc and FileCheck")
    t.env["PATH"] += ":" + found[-1]
    f = P + "/test/Opt/fold.ll"
    got = run(t, P, "testdump;command:Run the tests;testdump;command:Show the test's failure;testfailure", f)
    t.check("real lit: how each went", [l for l in got if l.startswith("Tiny")][-1:], [RUN + " | here: 1x 5x"])
    t.check("real lit: expected and actual", "shl i32 %a, 2 |   5  actual     %r = shl i32 %a, 3" in last(got), True)
