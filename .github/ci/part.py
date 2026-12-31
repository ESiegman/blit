#!/usr/bin/env python3
"""The tests one CI machine runs: .github/ci/part.py BUILD_DIR PART PARTS [debugger|nodebugger]

Every test ctest knows in BUILD_DIR goes to exactly one of PARTS parts, the
longest first, each to the part that would end soonest (by this kind of
machine's .github/ci/test-seconds-macos.txt or test-seconds-linux.txt, or
the pass rates workflow's latest, which the build job leaves in the build
folder for every part alike; a test not there counts as the median). The
same on every machine, so the parts together are every test, whatever was
added since the times were written. Prints the regular expression for
ctest -R that is part PART (from 1), and writes the times into the build
folder's CTestCostData.txt, so ctest starts the long ones first.

With debugger, only the suites that run programs under lldb; with
nodebugger, every test but those. (The Mac's own runner is a daemon, and
macOS lets a program debug another only with a password or a user at the
screen, so those suites go to GitHub's Macs when it runs the rest. So do
boards, faults and rtoslive, which debug a board in QEMU: they need Arm's
compiler, which the Mac's own runner has not, and skipped there.)
"""

import json
import os
import re
import statistics
import subprocess
import sys

JOBS = 3.5  # (how many at once a machine's -j 4 is worth, on its 3 cores)
DEBUGGER = re.compile(r"build|rust|cosimdebug|spackbazel|debug(:\d+/\d+)?|boards|faults|rtoslive")


def main(argv):
    build, part, parts = argv[1], int(argv[2]), int(argv[3])
    shown = json.loads(subprocess.check_output(["ctest", "--test-dir", build, "--show-only=json-v1"]))
    tests = []
    for t in shown["tests"]:
        props = {p["name"]: p["value"] for p in t.get("properties", [])}
        tests.append((t["name"], bool(props.get("RUN_SERIAL"))))
    which = argv[4] if len(argv) > 4 else ""
    if which:
        tests = [t for t in tests if bool(DEBUGGER.fullmatch(t[0])) == (which == "debugger")]
    seconds = {}
    kind = "macos" if sys.platform == "darwin" else "linux"
    latest = os.path.join(build, "test-seconds-%s.txt" % kind)
    with open(latest if os.path.exists(latest) else os.path.join(os.path.dirname(os.path.abspath(__file__)), os.path.basename(latest))) as f:
        for line in f:
            if line.strip() and not line.startswith("#"):
                name, s = line.split()
                seconds[name] = float(s)
    median = statistics.median(seconds.values()) if seconds else 60.0
    cost = {name: seconds.get(name, median) for name, _ in tests}

    # A part ends when its longest test does, or when what runs alongside
    # has had its share of the machine, whichever is later, and then the
    # tests that run alone (RUN_SERIAL) one after another.
    groups = [{"names": [], "together": 0.0, "longest": 0.0, "alone": 0.0} for _ in range(parts)]

    def ends(g, name=None, serial=False):
        together, longest, alone = g["together"], g["longest"], g["alone"]
        if name is not None:
            if serial:
                alone += cost[name]
            else:
                together += cost[name]
                longest = max(longest, cost[name])
        return max(longest, together / JOBS) + alone

    for name, serial in sorted(tests, key=lambda t: (-cost[t[0]], t[0])):
        g = min(groups, key=lambda g: (ends(g, name, serial), groups.index(g)))
        g["names"].append(name)
        if serial:
            g["alone"] += cost[name]
        else:
            g["together"] += cost[name]
            g["longest"] = max(g["longest"], cost[name])

    for i, g in enumerate(groups, 1):
        print("part %d: about %.0f s: %s" % (i, ends(g), " ".join(sorted(g["names"]))), file=sys.stderr)
    mine = groups[part - 1]["names"]
    if not mine:
        print("part %d has no tests" % part, file=sys.stderr)
        return 1

    tmp = os.path.join(build, "Testing", "Temporary")
    os.makedirs(tmp, exist_ok=True)
    with open(os.path.join(tmp, "CTestCostData.txt"), "w") as f:
        for name, _ in tests:
            f.write("%s 1 %g\n" % (name, cost[name]))
        f.write("---\n")
    print("^(%s)$" % "|".join(sorted(mine)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
