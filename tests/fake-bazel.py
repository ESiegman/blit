#!/usr/bin/env python3
"""A stand-in for Bazel, for the driven tests: it reads the sample's targets
from a table, builds them with this machine's C++ compiler the way Bazel does
(in a folder of its own, the sources named from /proc/self/cwd), and answers
info, query, aquery, build, run and test as Bazel 8 did when what it printed
was recorded (tests/bazel). What it was asked is a line each of $FAKE_LOG."""

import json
import os
import subprocess
import sys

HERE = os.getcwd()
BASE = os.environ["FAKE_BAZEL_BASE"]
ROOT = BASE + "/execroot/_main"
TARGETS = {
    "//lib:sums": ("cc_library", ["lib/sums.cc"]),
    "//src:app": ("cc_binary", ["src/main.cc", "lib/sums.cc"]),
    "//tests:broken_test": ("cc_test", ["tests/broken_test.cc", "lib/sums.cc"]),
    "//tests:script_test": ("sh_test", ["tests/script.sh"]),
    "//tests:sums_test": ("cc_test", ["tests/sums_test.cc", "lib/sums.cc"]),
}
args = sys.argv[1:]
with open(os.environ["FAKE_LOG"], "a") as f:
    f.write(" ".join(args) + "\n")
MODE = "k8-dbg" if "dbg" in args else "k8-fastbuild"
BIN = "%s/bazel-out/%s/bin" % (ROOT, MODE)


def link(name, to):
    if os.path.islink(name):
        os.unlink(name)
    os.symlink(to, name)


def build(label):
    """What the compiler said; its program at bazel-bin/PACKAGE/NAME."""
    kind, sources = TARGETS[label]
    out = "%s/%s" % (BIN, label[2:].replace(":", "/"))
    os.makedirs(os.path.dirname(out), exist_ok=True)
    link("bazel-out", ROOT + "/bazel-out")
    link("bazel-bin", BIN)
    if kind == "sh_test":
        with open(out, "w") as f:
            f.write(open(sources[0]).read())
        os.chmod(out, 0o755)
        return ""
    flags = ["-g", "-O0", "-iquote", ".", "-fdebug-prefix-map=%s=/proc/self/cwd" % HERE]
    r = subprocess.run(["c++", *flags, *(["-fsyntax-only"] if kind == "cc_library" else ["-o", out]), *sources], capture_output=True, text=True)
    return r.stderr if r.returncode else ""


def chosen(kind=""):
    named = [a for a in args[1:] if a.startswith("//")]
    if not named or "//..." in named:
        return [t for t in TARGETS if kind in TARGETS[t][0]]
    return named


def event(**e):
    return json.dumps(e, separators=(",", ":")) + "\n"


def run_tests():
    events, bad = "", False
    report = [a.split("=", 1)[1] for a in args if a.startswith("--build_event_json_file=")]
    for t in chosen("_test"):
        said = build(t)
        if said:
            text = "ERROR: %s/tests/BUILD.bazel:3:8: Compiling %s failed: (Exit 1): gcc failed: error executing CppCompile command (from target %s) /usr/bin/gcc\n%s" % (HERE, TARGETS[t][1][0], t, said)
            events += event(id={"progress": {}}, progress={"stderr": text})
            events += event(id={"targetCompleted": {"label": t}}, completed={"failureDetail": {"message": "gcc failed: error executing CppCompile command (from target %s) /usr/bin/gcc" % t}})
            print(text)
            bad = True
            continue
        r = subprocess.run([BIN + "/" + t[2:].replace(":", "/")], capture_output=True, text=True)
        ok = r.returncode == 0
        bad = bad or not ok
        events += event(id={"testSummary": {"label": t}}, testSummary={"overallStatus": "PASSED" if ok else "FAILED", "totalRunDurationMillis": "12"})
        if not ok:
            text = "%s Test output for %s:\n%s%s\n" % ("=" * 20, t, r.stdout, "=" * 80)
            events += event(id={"progress": {}}, progress={"stdout": text})
            print(text)
        print("%-60s %s in 0.0s" % (t, "PASSED" if ok else "FAILED"))
    if report:
        with open(report[0], "w") as f:
            f.write(events)
    return 3 if bad else 0


def query():
    if "--output=label" in args:
        kind = "_binary" if "_binary" in args[1] else "_test" if "tests(" in args[1] else ""
        print("\n".join(t for t in TARGETS if kind in TARGETS[t][0]))
        return 0
    print('<?xml version="1.1" encoding="UTF-8" standalone="no"?>\n<query version="2">')
    at = 1
    for t in TARGETS:
        kind, sources = TARGETS[t]
        if not kind.endswith("_test"):
            continue
        print('    <rule class="%s" location="%s/tests/BUILD.bazel:%d:8" name="%s">' % (kind, os.path.realpath(HERE), at, t))
        print('        <list name="srcs">\n            <label value="//tests:%s"/>\n        </list>\n    </rule>' % os.path.basename(sources[0]))
        at += 4
    print("</query>")
    return 0


def aquery():
    actions = []
    for t in TARGETS:
        kind, sources = TARGETS[t]
        if kind != "sh_test":
            actions.append({"configurationId": 1, "arguments": ["/usr/bin/c++", "-DFROM_BAZEL=1", "-MD", "-MF", "x.d", "-iquote", ".", "-iquote", "bazel-out/k8-fastbuild/bin", "-c", sources[0], "-o", "x.o"]})
    print(json.dumps({"actions": actions, "configuration": [{"id": 1, "mnemonic": "k8-fastbuild"}]}))
    return 0


def main():
    what = args[0] if args else ""
    if what == "info":
        if "bazel-bin" in args:
            print(BIN)
        else:
            print("output_base: %s\nexecution_root: %s" % (BASE, ROOT))
        return 0
    if what == "query":
        return query()
    if what == "aquery":
        return aquery()
    if what == "test":
        return run_tests()
    if what in ("build", "run"):
        for t in [t for t in chosen() if "..." in args or not t.endswith("broken_test")]:
            if said := build(t):
                print("ERROR: %s: %s" % (t, said))
                return 1
        print("INFO: Build completed successfully, 4 total actions")
        return subprocess.run([BIN + "/" + chosen()[0][2:].replace(":", "/")]).returncode if what == "run" else 0
    return 0


sys.exit(main())
