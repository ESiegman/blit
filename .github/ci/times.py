#!/usr/bin/env python3
"""Writes .github/ci/test-seconds-macos.txt and test-seconds-linux.txt from
CI runs: .github/ci/times.py [RUNS] [OUT_DIR]

The seconds each test took in the test jobs (the Mac's, and Linux's) of the
last RUNS runs of the tests workflow (default 8) that got as far as testing,
each kind of machine its own, the median of the
runs it passed in, so one slow run does not move a test to another part.
A test that never passed in them (only skipped, or failed) is left out,
and part.py counts it as the median; so is one the newest of those runs
did not have (a suite since run in parts, or gone). Reads the jobs' logs
with `gh api`, so it needs gh signed in to an account that can read the
repository's Actions. The pass rates workflow runs it each morning and
keeps the files (its "test-seconds" artifact), which the build jobs of the
tests workflow fetch and split the tests by (part.py); the files kept in the
sources are what they go by when there is none, and the test timings
workflow (.github/workflows/times.yml) writes those again each week and
pushes them to the branch test-timings when they changed, for a pull
request, so they do not go stale.
"""

import json
import os
import re
import statistics
import subprocess
import sys
import time

REPO = os.environ.get("GITHUB_REPOSITORY", "ESiegman/blit")
# (Each kind of machine: what its test jobs' names start with, and its name.)
KINDS = (("test (", "macos", "macOS"), ("linux test (", "linux", "Linux"))
HERE = os.path.dirname(os.path.abspath(__file__))
PASSED = re.compile(r"Test +#\d+: (\S+) \.+ +Passed +([\d.]+) sec")
RAN = re.compile(r"Test +#\d+: (\S+) \.+")


def gh(path, raw=False):
    # (A job's log has the colours of what it ran in it: a newer gh
    # refuses to print terminal escape sequences unless told it may, and
    # the read fails, every one of them, so the pass rates job ran out of
    # its time retrying. An older gh does not know the flag, and needs none.)
    flags = ["--allow-escape-sequences"] if raw and _gh_allows_escapes() else []
    out = subprocess.check_output(["gh", "api"] + flags + [path])
    return out.decode("utf-8", "replace") if raw else json.loads(out)


_allows = None


def _gh_allows_escapes():
    global _allows
    if _allows is None:
        h = subprocess.run(["gh", "api", "--help"], capture_output=True, text=True)
        _allows = "--allow-escape-sequences" in h.stdout + h.stderr
    return _allows


def job_log(job):
    """A job's log, or None when GitHub can't give it after a few tries: its
    log can be gone, or not ready for a while after the job ends."""
    for attempt in range(3):
        try:
            return gh("repos/%s/actions/jobs/%d/logs" % (REPO, job), raw=True)
        except subprocess.CalledProcessError:
            time.sleep(5 * (attempt + 1))
    print("job %d: its log could not be read, so its times are left out" % job, file=sys.stderr)
    return None


def main(argv):
    want = int(argv[1]) if len(argv) > 1 else 8
    out_dir = argv[2] if len(argv) > 2 else HERE
    runs = gh("repos/%s/actions/workflows/tests.yml/runs?per_page=50" % REPO)["workflow_runs"]
    for prefix, kind, shown in KINDS:
        seen = {}
        current = None
        used = 0
        for run in runs:
            if used == want:
                break
            jobs = gh("repos/%s/actions/runs/%d/jobs?per_page=50" % (REPO, run["id"]))["jobs"]
            tests = [j for j in jobs if j["name"].startswith(prefix) and j["conclusion"] in ("success", "failure")]
            if not tests:
                continue
            used += 1
            names = set()
            for j in tests:
                log = job_log(j["id"])
                if log is None:
                    continue
                names.update(RAN.findall(log))
                for name, s in PASSED.findall(log):
                    seen.setdefault(name, []).append(float(s))
            if current is None:
                current = names
            print("%s: run %d (%s, %s)" % (kind, run["id"], run["head_branch"], run["conclusion"]), file=sys.stderr)
        times = {name: statistics.median(s) for name, s in seen.items() if max(s) >= 1 and name in (current or set())}
        if not times:
            print("%s: no times found: its file is left as it is" % kind, file=sys.stderr)
            continue
        with open(os.path.join(out_dir, "test-seconds-%s.txt" % kind), "w") as f:
            f.write("# Seconds each test took on one of GitHub's %s machines, four at a time:\n" % shown)
            f.write("# the median of the last %d CI runs that tested (.github/ci/times.py). Only\n" % used)
            f.write("# for .github/ci/part.py to split the tests evenly and start the long ones\n")
            f.write("# first: a test not here, or a time gone stale, still runs, in whichever\n")
            f.write("# part is shortest.\n")
            for name in sorted(times):
                f.write("%s %d\n" % (name, round(times[name])))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
