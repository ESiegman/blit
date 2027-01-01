#!/usr/bin/env python3
"""The tests one CI machine runs: .github/ci/part.py BUILD_DIR PART PARTS [debugger|nodebugger]
The same split for every machine: .github/ci/part.py --pin BUILD_DIR PARTS [debugger|nodebugger]
(or --test: itself)

Every test ctest knows in BUILD_DIR goes to exactly one of PARTS parts, the
longest first, each to the part that would end soonest (by this kind of
machine's .github/ci/test-seconds-macos.txt or test-seconds-linux.txt, or
the pass rates workflow's latest, which the build job leaves in the build
folder; a test not there counts as the median). The parts together are
every test, whatever was added since the times were written. Prints the
regular expression for ctest -R that is part PART (from 1), and writes the
times into the build folder's CTestCostData.txt, so ctest starts the long
ones first.

--pin works the split out once, in the job that builds, and writes it to
BUILD_DIR/test-split.json, which goes with the build: every machine then
takes its part from there, whatever times it finds, and so does one run
again. A machine whose build has other tests than the split, or that is one
of another number of parts, fails. With no such file (the nightly, a run by
hand) the split is worked out on the spot, the same for the same tests and
times. Either way BUILD_DIR/test-part.json says which split the part is of:
the digests of the tests there are (inventory), of their times (weights) and
of the whole split. ctest.py puts it in the results, and whole.py is red
when the machines' differ.

With debugger, only the suites that run programs under lldb; with
nodebugger, every test but those. (The Mac's own runner is a daemon, and
macOS lets a program debug another only with a password or a user at the
screen, so those suites go to GitHub's Macs when it runs the rest. So do
boards, faults and rtoslive, which debug a board in QEMU: they need Arm's
compiler, which the Mac's own runner has not, and skipped there.)
"""

import hashlib
import json
import os
import re
import statistics
import subprocess
import sys
import tempfile

KIND = "macos" if sys.platform == "darwin" else "linux"
JOBS = 3.5  # (how many at once a machine's -j 4 is worth, on its 3 cores)
DEBUGGER = re.compile(r"build|rust|cosimdebug|spackbazel|debug(:\d+/\d+)?|boards|faults|rtoslive")


VERSION = 1  # (of test-split.json and test-part.json)


def digest(what):
    return hashlib.sha256(json.dumps(what, sort_keys=True).encode()).hexdigest()[:16]


def inventory(build):
    """Every test ctest has in the build: [name, whether it runs alone]."""
    shown = json.loads(subprocess.check_output(["ctest", "--test-dir", build, "--show-only=json-v1"]))
    tests = []
    for t in shown["tests"]:
        props = {p["name"]: p["value"] for p in t.get("properties", [])}
        tests.append([t["name"], bool(props.get("RUN_SERIAL"))])
    return sorted(tests)


def times(build):
    """The seconds of each test: the build folder's, or else the sources'."""
    seconds = {}
    latest = os.path.join(build, "test-seconds-%s.txt" % KIND)
    with open(latest if os.path.exists(latest) else os.path.join(os.path.dirname(os.path.abspath(__file__)), os.path.basename(latest))) as f:
        for line in f:
            if line.strip() and not line.startswith("#"):
                name, s = line.split()
                seconds[name] = float(s)
    return seconds


def ends(g):
    """When a part ends: when its longest test does, or when what runs
    alongside has had its share of the machine, whichever is later, and then
    the tests that run alone (RUN_SERIAL) one after another."""
    return max(g["longest"], g["together"] / JOBS) + g["alone"]


def split(tests, seconds, parts, which):
    """The whole split, as test-split.json has it."""
    median = statistics.median(seconds.values()) if seconds else 60.0
    mine = [t for t in tests if not which or bool(DEBUGGER.fullmatch(t[0])) == (which == "debugger")]
    cost = {name: seconds.get(name, median) for name, _ in mine}
    groups = [{"names": [], "together": 0.0, "longest": 0.0, "alone": 0.0} for _ in range(parts)]

    def more(g, name, serial):
        if serial:
            return dict(g, names=g["names"] + [name], alone=g["alone"] + cost[name])
        return dict(g, names=g["names"] + [name], together=g["together"] + cost[name], longest=max(g["longest"], cost[name]))

    for name, serial in sorted(mine, key=lambda t: (-cost[t[0]], t[0])):
        i = min(range(parts), key=lambda i: (ends(more(groups[i], name, serial)), i))
        groups[i] = more(groups[i], name, serial)
    doc = {
        "version": VERSION,
        "kind": KIND,
        "which": which,
        "parts": parts,
        "inventory": digest(tests),
        "weights": digest(cost),
        "tests": tests,
        "seconds": cost,
        "split": [{"tests": sorted(g["names"]), "about": round(ends(g))} for g in groups],
    }
    doc["digest"] = digest(doc)
    return doc


def pinned(path, tests, parts, which):
    """The split the build job wrote, and why it is not one for this machine (or "")."""
    with open(path) as f:
        doc = json.load(f)
    if doc.get("version") != VERSION:
        return doc, "it is of version %s, not %d" % (doc.get("version"), VERSION)
    if doc.get("digest") != digest({k: v for k, v in doc.items() if k != "digest"}):
        return doc, "it was changed since it was written"
    if (doc["kind"], doc["which"], doc["parts"]) != (KIND, which, parts):
        return doc, "pinned for %d parts of %s's %s tests, not %d of %s's %s" % (doc["parts"], doc["kind"], doc["which"] or "all", parts, KIND, which or "all")
    if doc["tests"] != tests:
        other = sorted({n for n, alone in doc["tests"] if [n, alone] not in tests} | {n for n, alone in tests if [n, alone] not in doc["tests"]})
        return doc, "the build here has other tests, or others that run alone: " + " ".join(other)
    return doc, ""


def main(argv):
    args = argv[1:]
    if args == ["--test"]:
        return test()
    pin = args[:1] == ["--pin"]
    if pin:
        args = args[1:]
    if len(args) not in ((2, 3) if pin else (3, 4)):
        print(__doc__.strip(), file=sys.stderr)
        return 2
    build = args[0]
    part, parts = (0, int(args[1])) if pin else (int(args[1]), int(args[2]))
    which = "".join(args[2:] if pin else args[3:])
    path = os.path.join(build, "test-split.json")
    tests = inventory(build)
    shared = not pin and os.path.exists(path)
    if shared:
        doc, wrong = pinned(path, tests, parts, which)
        if wrong:
            print("::error title=Test split::%s: %s" % (path, wrong), file=sys.stderr)
            return 1
    else:
        doc = split(tests, times(build), parts, which)

    for i, g in enumerate(doc["split"], 1):
        print("part %d: about %.0f s: %s" % (i, g["about"], " ".join(g["tests"])), file=sys.stderr)
    print("split %s of %d parts (%s): inventory %s, weights %s" % (doc["digest"], parts, "pinned by the build" if shared else "worked out here", doc["inventory"], doc["weights"]), file=sys.stderr)
    if pin:
        with open(path, "w") as f:
            json.dump(doc, f, indent=1, sort_keys=True)
        return 0
    mine = doc["split"][part - 1]["tests"]
    if not mine:
        print("part %d has no tests" % part, file=sys.stderr)
        return 1

    said = {k: doc[k] for k in ("version", "kind", "which", "parts", "inventory", "weights", "digest")}
    with open(os.path.join(build, "test-part.json"), "w") as f:
        json.dump(dict(said, part=part, pinned=shared, tests=mine), f, indent=1, sort_keys=True)
    tmp = os.path.join(build, "Testing", "Temporary")
    os.makedirs(tmp, exist_ok=True)
    with open(os.path.join(tmp, "CTestCostData.txt"), "w") as f:
        for name, seconds in doc["seconds"].items():
            f.write("%s 1 %g\n" % (name, seconds))
        f.write("---\n")
    print("^(%s)$" % "|".join(mine))
    return 0


def test():
    """Itself: eight machines and a small build of made-up tests, each run for real through ctest.py and added up by whole.py."""
    import whole

    here = os.path.dirname(os.path.abspath(__file__))
    alone = ("t03", "t10", "t17", "t24")
    # (A test leaves a file while it runs; one that runs alone fails when it sees another's.)
    cmake = ["cmake_minimum_required(VERSION 3.20)", "project(x NONE)", "enable_testing()"]
    for i in range(1, 33):
        n = "t%02d" % i
        if n in alone:
            cmake += ['add_test(NAME %s COMMAND sh -c "! ls | grep -q running-")' % n, "set_tests_properties(%s PROPERTIES RUN_SERIAL TRUE)" % n]
        else:
            cmake += ['add_test(NAME %s COMMAND sh -c "touch running-%s; sleep 0.1; rm running-%s")' % (n, n, n)]
    env = {k: v for k, v in os.environ.items() if k not in ("GITHUB_STEP_SUMMARY", "BLIT_CI_EXPECT")}
    bad = []

    def check(what, got, want):
        if got != want:
            bad.append("%s: expected %r, got %r" % (what, want, got))

    def sh(*args):
        return subprocess.run([sys.executable] + list(args), env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, universal_newlines=True)

    with tempfile.TemporaryDirectory(prefix="part-test-") as top:
        with open(os.path.join(top, "CMakeLists.txt"), "w") as f:
            f.write("\n".join(cmake) + "\n")
        build = os.path.join(top, "b")
        subprocess.run(["cmake", "-S", top, "-B", build], check=True, stdout=subprocess.DEVNULL)

        def weigh(**other):
            with open(os.path.join(build, "test-seconds-%s.txt" % KIND), "w") as f:
                for i in range(1, 33):
                    f.write("t%02d %d\n" % (i, other.get("t%02d" % i, 10 * i)))

        def part(i, parts=8, *which):
            return sh(os.path.join(here, "part.py"), build, str(i), str(parts), *which)

        def machines(pin, changed):
            """What eight machines ran; the last four find one time changed when `changed`."""
            weigh()
            if os.path.exists(os.path.join(build, "test-split.json")):
                os.remove(os.path.join(build, "test-split.json"))
            if pin:
                p = sh(os.path.join(here, "part.py"), "--pin", build, "8")
                check("pinned", p.returncode, 0)
            docs, regexes = [], []
            for i in range(1, 9):
                if changed and i == 5:
                    weigh(t32=1)
                p = part(i)
                check("part %d's exit" % i, p.returncode, 0)
                regexes.append(p.stdout.strip())
                p = sh(os.path.join(here, "ctest.py"), build, p.stdout.strip(), "made up %d/8" % i, "-j", "8")
                check("part %d's tests" % i, p.returncode, 0)
                with open(os.path.join(build, "ci-results.json")) as f:
                    docs.append(json.load(f))
            return docs, regexes

        docs, first = machines(True, True)
        ran = sorted(n for d in docs for n in d["tests"])
        check("pinned, a time changed between machines: each test", ran, ["t%02d" % i for i in range(1, 33)])
        check("pinned, a time changed between machines: added up", whole.judge(docs)[0], [])
        check("one machine again", part(3).stdout.strip(), first[2])

        # What the build pinned is for its own tests and number of machines only.
        check("other parts than pinned", (part(1, 4).returncode, "pinned for 8 parts" in part(1, 4).stderr), (1, True))
        check("other suites than pinned", part(1, 8, "debugger").returncode, 1)
        with open(os.path.join(top, "CMakeLists.txt"), "a") as f:
            f.write("set_tests_properties(t01 PROPERTIES RUN_SERIAL TRUE)\n")
        subprocess.run(["cmake", "-S", top, "-B", build], check=True, stdout=subprocess.DEVNULL)
        p = part(1)
        check("a test that now runs alone", (p.returncode, "t01" in p.stderr), (1, True))
        with open(os.path.join(top, "CMakeLists.txt"), "w") as f:
            f.write("\n".join(cmake) + "\n")
        subprocess.run(["cmake", "-S", top, "-B", build], check=True, stdout=subprocess.DEVNULL)

        # Not pinned (the nightly, by hand): the same times give the same split, and others are found out.
        docs, same = machines(False, False)
        check("not pinned, the same times", (same, whole.judge(docs)[0]), (first, []))
        docs, other = machines(False, True)
        said = whole.judge(docs)[0]
        check("not pinned, a time changed: another split", other == first, False)
        check("not pinned, a time changed: said", any("split differently" in b and "weights" in b for b in said), True)
    for b in bad:
        print("part.py: " + b, file=sys.stderr)
    if not bad:
        print("part.py: as it should")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
