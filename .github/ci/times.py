#!/usr/bin/env python3
"""Writes .github/ci/test-seconds.txt from CI runs: .github/ci/times.py [RUNS]

The seconds each test took in the test jobs of the last RUNS runs of the
tests workflow (default 8) that got as far as testing, the median of the
runs it passed in, so one slow run does not move a test to another part.
A test that never passed in them (only skipped, or failed) is left out,
and part.py counts it as the median; so is one the newest of those runs
did not have (a suite since run in parts, or gone). Reads the jobs' logs
with `gh api`, so it needs gh signed in to an account that can read the
repository's Actions.
"""

import json
import os
import re
import statistics
import subprocess
import sys

REPO = "ESiegman/blit"
HERE = os.path.dirname(os.path.abspath(__file__))
PASSED = re.compile(r"Test +#\d+: (\S+) \.+ +Passed +([\d.]+) sec")
RAN = re.compile(r"Test +#\d+: (\S+) \.+")


def gh(path, raw=False):
    out = subprocess.check_output(["gh", "api", path])
    return out.decode("utf-8", "replace") if raw else json.loads(out)


def main(argv):
    want = int(argv[1]) if len(argv) > 1 else 8
    runs = gh("repos/%s/actions/workflows/tests.yml/runs?per_page=50" % REPO)["workflow_runs"]
    seen = {}
    current = None
    used = 0
    for run in runs:
        if used == want:
            break
        jobs = gh("repos/%s/actions/runs/%d/jobs?per_page=50" % (REPO, run["id"]))["jobs"]
        tests = [j for j in jobs if j["name"].startswith("test (") and j["conclusion"] in ("success", "failure")]
        if not tests:
            continue
        used += 1
        names = set()
        for j in tests:
            log = gh("repos/%s/actions/jobs/%d/logs" % (REPO, j["id"]), raw=True)
            names.update(RAN.findall(log))
            for name, s in PASSED.findall(log):
                seen.setdefault(name, []).append(float(s))
        if current is None:
            current = names
        print("run %d (%s, %s)" % (run["id"], run["head_branch"], run["conclusion"]), file=sys.stderr)
    times = {name: statistics.median(s) for name, s in seen.items() if max(s) >= 1 and name in current}
    with open(os.path.join(HERE, "test-seconds.txt"), "w") as f:
        f.write("# Seconds each test took on one of GitHub's macOS machines, four at a time:\n")
        f.write("# the median of the last %d CI runs that tested (.github/ci/times.py). Only\n" % used)
        f.write("# for .github/ci/part.py to split the tests evenly and start the long ones\n")
        f.write("# first: a test not here, or a time gone stale, still runs, in whichever\n")
        f.write("# part is shortest.\n")
        for name in sorted(times):
            f.write("%s %d\n" % (name, round(times[name])))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
