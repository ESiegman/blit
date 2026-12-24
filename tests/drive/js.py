"""JavaScript and TypeScript with no setup: a sample project with one type
error, one failing test and one breakpoint, taken through every step (the
errors in the Problems tab, completion, the tests listed, run, run again and
debugged, a program debugged with its variables), with Vitest and with Jest;
what is not installed said by name; which server is taken. By stand-ins for
Node and what npm installs, so that it runs anywhere; and once more with the
real ones where they are: Node on the PATH, and the folder $BLIT_TEST_JS
names (else /opt/blit-js), with node_modules (vitest, jest, typescript) and
js-debug in it, as the Linux CI image has it.
"""

import json
import os
import re
import shutil
import subprocess

INIT = "blit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"

MATH_TS = """export function add(a: number, b: number): number {
  const sum = a + b;
  return sum;
}
export const wrong: number = "one";
"""
# (Vitest's; Jest's is the same without the import.)
TEST_TS = """import { describe, expect, it, test } from "vitest";
import { add } from "./math";

describe("add", () => {
  it("adds two", () => {
    expect(add(1, 2)).toBe(3);
  });
  it("is wrong", () => {
    expect(add(1, 2)).toBe(4);
  });
  it.each([[1, 2], [3, 4]])("each %i and %i", (a, b) => {
    expect(add(a, b)).toBeGreaterThan(0);
  });
});
test("alone", () => {});
"""
APP_JS = """// Adds two numbers.
const w = 3;
const p = { x: 1, y: "two" };
console.log("sum", w + p.x);
"""

# A stand-in for `vitest` and `jest`: lists the project's test files, and
# "runs" them by their text: a test whose body says toBe(4) fails, a table's
# has two cases, those -t leaves out are skipped; the report is as the real
# one writes it (Vitest 5's, Jest 30's).
RUNNER = r"""#!/usr/bin/env python3
import json, os, re, sys
args = sys.argv[1:]
jest = sys.argv[0].endswith("jest")
with open(os.path.join(os.path.dirname(os.path.abspath(sys.argv[0])), "../../log"), "a") as f:
    f.write(" ".join([os.path.basename(sys.argv[0])] + args) + "\n")
def value(name):
    for i, a in enumerate(args):
        if a == name: return args[i + 1]
        if a.startswith(name + "="): return a[len(name) + 1:]
top = os.getcwd()
every = sorted(os.path.join(d, f) for d, _, fs in os.walk(top) if "node_modules" not in d for f in fs if ".test." in f)
if "--listTests" in args or args[:1] == ["list"]:
    print(json.dumps(every if jest else [{"file": f} for f in every], indent=2))
    sys.exit(0)
names = value("-t")
files = [os.path.join(top, a) for a in args if ".test." in a] or every
results, bad = [], 0
for path in files:
    text, tests, suite = open(path).read(), [], None
    lines = text.split("\n")
    if "BROKEN" in text:
        results.append({"assertionResults": [], "status": "failed", "message": "Cannot find module './nope'", "name": path})
        bad += 1
        continue
    for n, l in enumerate(lines):
        if m := re.match(r'describe\("(.*?)"', l): suite = m.group(1)
        if l.startswith("});"): suite = None
        m = re.match(r'\s*(it|test)(\.each\(.*?\]\))?\("(.*?)", ', l)
        if not m: continue
        for case in (["1 and 2", "3 and 4"] if m.group(2) else [None]):
            title = m.group(3) if case is None else m.group(3).replace("%i and %i", case)
            up = [suite] if suite else []
            t = {"ancestorTitles": up, "title": title, "fullName": " ".join(up + [title]), "status": "passed", "duration": 2, "failureMessages": []}
            if names and not re.search(names, (" " if jest else " > ").join(up + [title])): t["status"] = "pending" if jest else "skipped"
            elif "toBe(4)" in lines[n + 1]:
                bad += 1
                t["status"] = "failed"
                at = lines[n + 1].index("toBe") + 1
                t["failureMessages"] = ["Error: \x1b[2mexpect(\x1b[22m\x1b[31mreceived\x1b[39m\x1b[2m).\x1b[22mtoBe\x1b[2m(\x1b[22m\x1b[32mexpected\x1b[39m\x1b[2m)\x1b[22m\n\nExpected: \x1b[32m4\x1b[39m\nReceived: \x1b[31m3\x1b[39m\n    at Object.<anonymous> (%s:%d:%d)" % (path, n + 2, at)
                                        if jest else "AssertionError: expected 3 to be 4 // Object.is equality\n    at %s:%d:%d\n    at file:///x/node_modules/@vitest/runner/dist/index.js:1:2" % (path, n + 2, at)]
            tests.append(t)
    results.append({"assertionResults": tests, "status": "failed" if bad else "passed", "message": "", "name": path})
report = value("--outputFile" if jest else "--outputFile.json")
if report:
    with open(report, "w") as f: json.dump({"testResults": results}, f)
cov = value("--coverageDirectory" if jest else "--coverage.reportsDirectory")
if cov:
    os.makedirs(cov)
    with open(cov + "/lcov.info", "w") as f: f.write("TN:\nSF:src/math.ts\nDA:2,1\nDA:3,1\nDA:5,0\nend_of_record\n")
sys.exit(1 if bad else 0)
"""


def program(t, name):
    p = os.path.join(os.path.dirname(t.binary), name)
    if not os.access(p, os.X_OK):
        t.skip("no %s" % p)
    return p


def project(t, runner):
    """The sample project, its node_modules a stand-in's."""
    t.init(INIT + "blit.opt.lsp.enabled = false\n")
    P = t.path(runner)
    t.write(runner + "/package.json", json.dumps({"name": "sample", "type": "module", "devDependencies": {runner: "1"}}))
    t.write(runner + "/package-lock.json", "{}")
    t.write(runner + "/tsconfig.json", "{}")
    t.write(runner + "/src/math.ts", MATH_TS)
    t.write(runner + "/src/math.test.ts", TEST_TS if runner == "vitest" else TEST_TS.split("\n", 1)[1])
    t.write(runner + "/src/app.js", APP_JS)
    t.write("%s/node_modules/.bin/%s" % (runner, runner), RUNNER, 0o755)
    t.write("%s/node_modules/%s/package.json" % (runner, runner), "{}")
    t.write("%s/node_modules/%s" % (runner, {"vitest": "vitest/vitest.mjs", "jest": "jest/bin/jest.js"}[runner]), "// the runner's own program\n")
    t.env["HOME"] = t.path("home")
    os.makedirs(t.path("home"), exist_ok=True)
    return P


def node(t):
    """Node, a stand-in that is the debug adapter blit asks for (tests/fake_dap.cpp), and js-debug where an install puts it."""
    dap = program(t, "blit_fakedap")
    t.write("bin/node", '#!/bin/sh\nBLIT_FAKE_DAP_LOG="%s" exec "%s"\n' % (t.path("dap.log"), dap), 0o755)
    t.write("home/.local/share/blit/js-debug/src/dapDebugServer.js", "")
    t.env["PATH"] = t.path("bin") + os.pathsep + t.env["PATH"]


def read(path):
    try:
        with open(path) as f:
            return f.read()
    except OSError:
        return ""


def run(t, P, script, *files, env=None):
    """The lines the script printed, the test's folder written @."""
    return [l.replace(t.dir, "@") for l in t.once("workdir:%s;frame;%s" % (P, script), *files, size="1200x900", env=env)]


def last(lines, keep=lambda l: not l.startswith("blit: ")):
    lines = [l for l in lines if keep(l)]
    return lines[-1] if lines else ""


def tests(t, runner):
    P = project(t, runner)
    f = P + "/src/math.test.ts"
    first = 4 if runner == "vitest" else 3  # (the describe's line)
    head = "src/math.test.ts: "
    log = P + "/log"

    def here(*marks):
        return " | here: " + " ".join("%d%s" % (first + n, m) for n, m in marks)

    t.check(runner + ": the tests listed, by their names in the file, and marked there", last(run(t, P, "testdump", f)),
            head + ".adds two .is wrong .each %i and %i .alone" + here((0, "."), (0, "."), (0, "."), (1, "."), (4, "."), (7, "."), (11, ".")))
    got = run(t, P, "testdump;command:Run the tests;testdump;problemsdump", f)
    t.check(runner + ": all run, each as the report says, a table's cases one test", [l for l in got if l.startswith(head)][-1:],
            [head + "+adds two xis wrong +each %i and %i +alone" + here((0, "+"), (0, "x"), (0, "+"), (1, "+"), (4, "x"), (7, "+"), (11, "+"))])
    t.check(runner + ": and a problem where it failed", "src/math.test.ts" in last(got) and "add > is wrong failed" in last(got), True)
    os.remove(log)
    got = run(t, P, "testdump;vim:%dG;command:Run the test at the cursor;testdump" % (first + 2), f, env={"BLIT_INIT": t.write("vim.lua", INIT.replace("blit.opt.editor.modal = false\n", "") + "blit.opt.lsp.enabled = false\n")})
    t.check(runner + ": the test at the cursor alone", last(got).split(" | ")[0], head + "+adds two .is wrong .each %i and %i .alone")
    words = {"vitest": "vitest run src/math.test.ts -t ^(add( >)? adds two)$ --reporter=default --reporter=json --outputFile.json=REPORT",
             "jest": "jest --json --outputFile=REPORT --testLocationInResults -t ^(add( >)? adds two)$ --runTestsByPath src/math.test.ts"}
    t.check(runner + ": by its file and its whole name", [re.sub(r"(--outputFile[.a-z]*=)\S+", r"\1REPORT", l) for l in read(log).splitlines() if "-t " in l], [words[runner]])
    got = run(t, P, "testdump;command:Run the tests;testdump;command:Run the failed tests again;testdump;command:Show the test's failure;testfailure", f)
    t.check(runner + ": the failure's values, side by side", re.findall(r"expected: +4|received: +3", " ".join(got)), ["expected: 4", "received: 3"])
    got = run(t, P, "testdump;command:Run the tests with coverage;testdump;coveragedump", f)
    t.check(runner + ": with coverage, by its lcov", last(got), "here: none | files: src/math.ts=67%")
    # Debugged: the runner's own program, with that one test, by Node's debugger.
    node(t)
    got = run(t, P, "testdump;vim:%dG;command:Debug the test at the cursor;debugwait:stopped;debugdump" % (first + 1), f)
    t.check(runner + ": the test at the cursor debugged", last(got).split(";")[0], "stopped (breakpoint)")
    asked = [json.loads(l.split(" ", 1)[1]) for l in read(t.path("dap.log")).splitlines() if l.startswith("launch ")]
    t.check(runner + ": through the runner's own program", [(a["type"], a["program"].replace(t.dir, "@"), " ".join(a["args"]), a["cwd"].replace(t.dir, "@")) for a in asked],
            [("pwa-node", "@/vitest/node_modules/vitest/vitest.mjs", "run src/math.test.ts -t ^(add( >)? adds two)$ --testTimeout=0 --hookTimeout=0 --no-file-parallelism", "@/vitest")] if runner == "vitest" else
            [("pwa-node", "@/jest/node_modules/jest/bin/jest.js", "--runInBand --testTimeout=100000000 -t ^(add( >)? adds two)$ --runTestsByPath src/math.test.ts", "@/jest")])


def test_vitest(t):
    tests(t, "vitest")


def test_jest(t):
    tests(t, "jest")


def real(t):
    """The folder with the real packages, where Node is on the PATH too."""
    top = os.environ.get("BLIT_TEST_JS") or "/opt/blit-js"
    if not os.path.isdir(top + "/node_modules/vitest") or not shutil.which("node"):
        t.skip("no Node with Vitest, Jest and TypeScript in %s" % top)
    return top


def sample(t, top, runner):
    """The sample project with the real packages, and js-debug where an install puts it."""
    P = project(t, runner)
    shutil.rmtree(P + "/node_modules")
    os.symlink(top + "/node_modules", P + "/node_modules")
    t.write(runner + "/tsconfig.json", json.dumps({"compilerOptions": {"strict": True, "module": "esnext", "moduleResolution": "bundler", "target": "es2022", "noEmit": True, "types": []}, "include": ["src/math.ts"]}))
    os.makedirs(t.path("home/.local/share/blit"), exist_ok=True)
    if not os.path.exists(t.path("home/.local/share/blit/js-debug")):
        os.symlink(top + "/js-debug", t.path("home/.local/share/blit/js-debug"))
    return P


def scopes(line):
    """What debugdump says of the variables."""
    m = re.search(r"; vars: (.*?)(; |$)", line)
    return m.group(1) if m else ""


def test_errors_and_completion(t):
    # The type error in the Problems tab and completion with nothing in
    # init.lua: the project's own TypeScript where it has a language server
    # (7 on), else vtsls; a stand-in for each (tests/fake_lsp.cpp).
    P = project(t, "vitest")
    init = t.write("lsp.lua", INIT)
    fake = program(t, "blit_fakelsp")
    f = t.write("vitest/src/bad.ts", "const a: number = ERROR;\n")
    os.makedirs(t.path("empty"), exist_ok=True)
    env = {"BLIT_INIT": init, "PATH": t.path("empty") + ":/usr/bin:/bin"}
    show = "lspsettle;problemswait:found ERROR;lspdump;problemsdump;key:cmd+End;text:be;key:ctrl+space;lspwait;frame;compdump"
    t.write("vitest/node_modules/.bin/tsc", '#!/bin/sh\n[ "$*" = "--lsp --stdio" ] && exec "%s" --name tsc\n' % fake, 0o755)
    t.write("vitest/node_modules/.bin/vtsls", '#!/bin/sh\n[ "$*" = --stdio ] && exec "%s" --name vtsls\n' % fake, 0o755)
    for version, server in (("7.1.2", "typescript"), ("5.9.3", "vtsls")):
        t.write("vitest/node_modules/typescript/package.json", json.dumps({"name": "typescript", "version": version}))
        got = run(t, P, show, f, env=env)
        t.check("TypeScript %s: the server" % version, got[0].split(" | ")[0], server + " vitest 1")
        t.check("TypeScript %s: the error in the Problems tab" % version, "file src/bad.ts" in got[1] and "E 1 found ERROR" in got[1], True)
        t.check("TypeScript %s: completion" % version, got[2].split(" | ")[0], "beta  void beta()")
    # Opened by a name from where blit was started (`blit src/bad.ts`), and as blit --info says it.
    for cwd, name in ((P, "src/bad.ts"), (P + "/src", "bad.ts")):
        said = subprocess.run([t.binary, "--info", name], cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, env=dict(t.env, **env)).stdout
        t.check("--info %s: the project's server" % name, re.findall(r"^lsp +(\S+)", said, re.M), ["vtsls"])
        got = subprocess.run([t.binary, "--offscreen", "800x600", "--shot", t.path("x.bmp"), "--script", "lspsettle;lspdump", name], cwd=cwd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True, env=dict(t.env, **env)).stderr
        t.check("blit %s: the same" % name, last(got.strip().splitlines()).split(" ")[0], "vtsls")
    # The folder's own programs wait until it is trusted; with none, what to install by name.
    got = run(t, P, "lspsettle;lspdump", f, env=dict(env, BLIT_TRUST_PROJECTS=None, BLIT_PROGRAM_DIRS="", PATH=t.path("empty")))  # (nor this machine's own, in Homebrew's folder or /usr/bin)
    t.check("not trusted: the folder's own server not run", got[-1].split(" | ")[0], "no servers")
    t.check("none: each one's name", got[0], "blit: No language server for TypeScript: none of tsc, vtsls or typescript-language-server is installed on %s (lsp.servers in Settings)" % t.machine)


def test_a_program_debugged(t):
    # F5 with nothing else said: the file in front run by Node (after its
    # arguments are asked), stopped at the breakpoint with its variables.
    P = project(t, "vitest")
    node(t)
    f = P + "/src/app.js"
    got = run(t, P, "break:4;key:F5;frame;finddump;key:Return;frame;finddump;text:one 'two three';key:Return;debugwait:stopped;debugdump", f)
    t.check("the file in front offered, then its arguments", got[:2], ["pick [] 2 : >src/app.js Another program\u2026", "input [] 0 :"])
    t.check("stopped, with its variables", got[2].split("; output")[0], "stopped (breakpoint); stack: main@1; vars: df=DataFrame total=1")
    said = [l.split(" ", 1) for l in read(t.path("dap.log")).splitlines()]
    a = [json.loads(v) for k, v in said if k == "launch"][0]
    t.check("run by Node in its package's folder, with those arguments", (a["type"], a["program"].replace(t.dir, "@"), a["args"], a["cwd"].replace(t.dir, "@")), ("pwa-node", "@/vitest/src/app.js", ["one", "two three"], "@/vitest"))
    t.check("the breakpoint, and what it does not catch, asked of it", [v.replace(t.dir, "@") for k, v in said if k in ("setBreakpoints", "setExceptionBreakpoints")],
            ['{"source":{"path":"@/vitest/src/app.js"},"breakpoints":[{"line":4}]}', '{"filters":["uncaught"],"filterOptions":[]}'])
    start = "break:4;key:F5;frame;key:Return;frame;key:Return;debugwait:idle;frame;toastdump"
    os.remove(t.path("home/.local/share/blit/js-debug/src/dapDebugServer.js"))
    t.check("no js-debug: said, with Install", run(t, P, start, f)[-1], "js-debug, Node's debugger is not installed on %s [Install]" % t.machine)
    os.makedirs(t.path("empty"), exist_ok=True)
    t.check("no Node: said, with Install", run(t, P, start, f, env={"PATH": t.path("empty")})[-1], "node is not installed on %s [Install]" % t.machine)


def test_not_installed(t):
    P = project(t, "vitest")
    f = P + "/src/math.test.ts"
    os.remove(P + "/node_modules/.bin/vitest")
    listed = "src/math.test.ts: .adds two .is wrong .each %i and %i .alone | here: 4. 4. 4. 5. 8. 11. 15."
    got = run(t, P, "testdump;command:Run the tests;testdump;toastdump", f)
    t.check("the runner: said above the tests, which are listed as they are written", got[0], "Vitest is not installed in vitest: npm install there installs it | " + listed)
    t.check("and run all the same: why nothing ran", got[-1], "Vitest stopped before its tests ran: its output says why")
    os.remove(P + "/package-lock.json")
    t.write("vitest/pnpm-lock.yaml", "")
    t.check("by the package manager the project uses", run(t, P, "testdump", f)[0].split(" | ")[0], "Vitest is not installed in vitest: pnpm install there installs it")
    t.check("what an install of each does", run(t, P, "installplan:js-debug;installplan:tsc;installplan:vtsls", env={"BLIT_INSTALL_MANAGERS": "npm"}),
            ["from Microsoft's js-debug 1.151.0 (MIT, 1.3 MB) from github.com, into ~/.local/share/blit/js-debug | fetch https://github.com/microsoft/vscode-js-debug/releases/download/v1.151.0/js-debug-dap-v1.151.0.tar.gz",
             "from typescript from npm | npm install -g typescript", "from @vtsls/language-server from npm | npm install -g @vtsls/language-server"])


def test_js_debug_installed(t):
    # js-debug fetched (curl a stand-in), checked, unpacked; one whose
    # SHA-256 is not the pinned one is refused, and nothing is left of it.
    project(t, "vitest")
    t.write("bin/curl", '#!/bin/sh\nwhile [ $# -gt 0 ]; do [ "$1" = -o ] && out=$2; shift; done\necho other > "$out"\n', 0o755)
    os.makedirs(t.path("home"), exist_ok=True)
    got = run(t, t.path("vitest"), "missing:js-debug;toastclick;installwait;key:Return;installwait;installdump", env={"PATH": t.path("bin") + ":/usr/bin:/bin"})
    t.check("a js-debug that is not the one blit knows: refused", any("(its SHA-256 differs): not installed" in l for l in got), True)
    t.check("and offered still", got[-1], "js-debug, Node's debugger on %s" % t.machine)
    t.check("nothing of it kept", [f for d, _, fs in os.walk(t.path("home")) for f in fs if "js-debug" in d], [])


def test_not_trusted(t):
    P = project(t, "vitest")
    f = P + "/src/math.test.ts"
    real = {"BLIT_TRUST_PROJECTS": None}
    t.check("a folder not trusted: its tests listed as they are written", run(t, P, "testdump", f, env=real)[-1], "src/math.test.ts: .adds two .is wrong .each %i and %i .alone | here: 4. 4. 4. 5. 8. 11. 15.")
    t.check("with none of its programs run", os.path.exists(P + "/log"), False)
    run(t, P, "testdump", f)
    t.check("trusted: the runner's own list", read(P + "/log"), "vitest list --filesOnly --json\n")


def test_a_file_that_does_not_load(t):
    P = project(t, "jest")
    f = t.write("jest/src/bad.test.ts", 'import "./nope"; // BROKEN\ntest("one", () => {});\n')
    got = run(t, P, "testdump;command:Run the tests;testdump;problemsdump", f)
    t.check("its tests failed", got[2].split(" | ")[0], "src/bad.test.ts: xone")
    t.check("why, at its first line", ">E 1 The test file failed: Cannot find module './nope'" in got[3], True)


def test_the_compilers_errors(t):
    P = project(t, "vitest")
    t.write("vitest/Makefile", "types:\n\t@printf \"src/math.ts(5,14): error TS2322: Type 'string' is not assignable to type 'number'.\\n\"; exit 2\n")
    t.check("tsc's error from a build's output", run(t, P, "buildrun:make types;buildwait;problemsdump", P + "/src/math.ts")[-1],
            "button: \u25b6 make types \u00b7 1 error | make types 1 \u00b7 failed (exit 2) | file src/math.ts | >E 5:14 Type 'string' is not assignable to type 'number'.")


def test_the_real_ones(t):
    # The sample project by the real TypeScript, Vitest, Jest, js-debug and
    # Node: its type error, its failing test and its breakpoint.
    top = real(t)
    ts = sample(t, top, "vitest")
    js = sample(t, top, "jest")
    # (Jest runs TypeScript only through a transform of the project's own: its sample is JavaScript.)
    t.write("jest/package.json", json.dumps({"name": "sample", "devDependencies": {"jest": "1"}}))
    os.remove(js + "/src/math.test.ts")
    t.write("jest/src/math.js", "function add(a, b) {\n  const sum = a + b;\n  return sum;\n}\nmodule.exports = { add };\n")
    t.write("jest/src/math.test.js", 'const { add } = require("./math");\n' + TEST_TS.split("\n", 2)[2])
    for P, f, first, line, failed in ((ts, "math.test.ts", 4, 6, "AssertionError: expected 3 to be 4"), (js, "math.test.js", 3, 5, "Error: expect(received).toBe(expected) // Object.is equality")):
        name = os.path.basename(P)
        path = P + "/src/" + f
        got = run(t, P, "testdump;command:Run the tests;testdump;problemsdump", path)
        t.check(name + ": listed, then run", [l.split(" | ")[0] for l in got if l.startswith("src/")], ["src/%s: .adds two .is wrong .each %%i and %%i .alone" % f, "src/%s: +adds two xis wrong +each %%i and %%i +alone" % f])
        t.check(name + ": its failure where the test says it", ">E %d:23 add > is wrong failed: %s" % (first + 5, failed.split(" // ")[0]) in last(got), True)
        got = run(t, P, "testdump;break:%d;command:Debug the test at the cursor;debugwait:stopped;debugdump;open:%s;break:3;debugwait:answers;key:F5;debugwait:stopped;debugdump;key:F5;debugwait:idle" % (line, P + "/src/math." + f[-2:]), path)
        t.check(name + ": the test debugged, stopped at its breakpoint", re.findall(r"(stopped \(breakpoint\)); stack: .*?@(\d+)", got[1]), [("stopped (breakpoint)", str(line))])
        t.check(name + ": then in the file it tests, with its variables", set("a=1 b=2 sum=3".split()) <= set(scopes(got[2]).split()), True)
    got = run(t, ts, "break:4;key:F5;frame;key:Return;frame;key:Return;debugwait:stopped;debugdump;key:F5;debugoutwait:sum 4;debugwait:idle;debugdump", ts + "/src/app.js")
    t.check("a program debugged: its breakpoint", got[0].split(";")[0], "stopped (breakpoint)")
    t.check("and its variables", scopes(got[0]), "p={x: 1, y: 'two'} this=undefined w=3")
    t.check("then its output", "sum 4" in got[-1], True)
    # TypeScript, its types stripped by Node, and a function's variables.
    t.write("vitest/src/run.ts", 'import { add } from "./math.ts";\nconst n: number = add(1, 2);\nconsole.log("n", n);\n')
    got = run(t, ts, "break:2;open:%s;key:F5;frame;key:Return;frame;key:Return;debugwait:stopped;debugdump;frame;debuginline" % (ts + "/src/run.ts"), ts + "/src/math.ts")
    t.check("the values beside the code: its variables, not its functions", "sum = " in got[-1] or "a = 1, b = 2" in got[-1] and "\u0192" not in got[-1], True)
    got.pop()
    t.check("a TypeScript program: a function's variables", (re.findall(r"stack: (\S+) (\S+);", got[-1]), set("a=1 b=2 sum=3".split()) & set(scopes(got[-1]).split())), ([("add@2", "<anonymous>@2")], {"a=1", "b=2"}))
    got = run(t, ts, "problemswait:>E 5;problemsdump;key:cmd+End;text:wro;key:ctrl+space;lspwait;frame;compdump", ts + "/src/math.ts", env={"BLIT_INIT": t.write("lsp.lua", INIT)})
    t.check("the type error, with nothing set up", got[0].split(" | ")[2:], ["file src/math.ts", ">E 5 Type 'string' is not assignable to type 'number'."])
    t.check("and completion", got[1].split(" | ")[0], "wrong")


def test_the_real_debugger_further(t):
    # What a program is built to and starts: JavaScript compiled from
    # TypeScript stops in the TypeScript, and a worker is a session beside.
    top = real(t)
    P = sample(t, top, "vitest")
    t.write("vitest/src/built.ts", "interface Pair {\n  a: number;\n}\nexport function twice(p: Pair): number {\n  const n = p.a * 2;\n  return n;\n}\nconsole.log(twice({ a: 4 }));\n")
    subprocess.run([shutil.which("node"), top + "/node_modules/typescript/bin/tsc", "--ignoreConfig", "--sourceMap", "--module", "nodenext", "--target", "es2022", "--outDir", P + "/dist", P + "/src/built.ts"], check=True, stdout=subprocess.DEVNULL)
    got = run(t, P, "break:6;debug:program=%s;key:F5;debugwait:stopped;debugdump" % (P + "/dist/built.js"), P + "/src/built.ts")
    t.check("compiled, by its source map: the TypeScript's line", re.findall(r"^stopped.*stack: (\S+)", got[0]), ["twice@6"])
    t.check("and its variables", "n=8" in scopes(got[0]).split(), True)
    t.write("vitest/src/pool.js", 'import { Worker } from "node:worker_threads";\nnew Worker(new URL("./work.js", import.meta.url)).on("message", (m) => console.log("got", m));\n')
    t.write("vitest/src/work.js", 'import { parentPort } from "node:worker_threads";\nconst half = 21;\nparentPort.postMessage(half * 2);\n')
    got = run(t, P, "break:3;debug:program=%s;key:F5;debugwait:stopped;debugdump;key:F5;debugoutwait:got 42;debugdump" % (P + "/src/pool.js"), P + "/src/work.js")
    t.check("a worker: stopped in it, its session beside the program's", (got[0].startswith("sessions: *"), re.findall(r"; stopped \(breakpoint\); stack: \S+@(\d+)", got[0])), (True, ["3"]))
    t.check("and its variables", "half=21" in scopes(got[0]).split(), True)
    t.check("then what it sent", "got 42" in got[-1], True)
