#!/usr/bin/env python3
"""Each test's pass rate over the last runs of the tests workflow on main:
.github/ci/passrate.py [RUNS]

Reads the results-* files the test jobs keep (.github/ci/ctest.py writes
them) from the last RUNS finished runs on main (default 30), and prints a
Markdown table of every test that did not pass every time: how often it
passed at once, passed only when run again (flaky), failed, or skipped, on
each kind of machine. Appended to $GITHUB_STEP_SUMMARY when there is one.
Reads with `gh api`, so it needs gh signed in to an account that can read
the repository's Actions (in CI, GH_TOKEN).
"""

import collections
import io
import json
import os
import subprocess
import sys
import zipfile

REPO = os.environ.get("GITHUB_REPOSITORY", "ESiegman/blit")


def gh(path, raw=False):
    out = subprocess.check_output(["gh", "api", path])
    return out if raw else json.loads(out)


def main(argv):
    want = int(argv[1]) if len(argv) > 1 else 30
    runs = []
    page = 1
    while len(runs) < want and page <= 10:
        got = gh("repos/%s/actions/workflows/tests.yml/runs?branch=main&status=completed&per_page=50&page=%d" % (REPO, page))["workflow_runs"]
        if not got:
            break
        runs += [r for r in got if r["conclusion"] in ("success", "failure")]
        page += 1
    runs = runs[:want]

    # test -> machine -> counts
    seen = collections.defaultdict(lambda: collections.defaultdict(collections.Counter))
    counted = 0
    for r in runs:
        arts = gh("repos/%s/actions/runs/%d/artifacts?per_page=100" % (REPO, r["id"]))["artifacts"]
        mine = [a for a in arts if a["name"].startswith("results-") and not a["expired"]]
        if not mine:
            continue
        counted += 1
        for a in mine:
            try:
                data = zipfile.ZipFile(io.BytesIO(gh("repos/%s/actions/artifacts/%d/zip" % (REPO, a["id"]), raw=True)))
            except (subprocess.CalledProcessError, zipfile.BadZipFile):
                continue
            for name in data.namelist():
                if not name.endswith(".json"):
                    continue
                doc = json.loads(data.read(name))
                machine = doc.get("label", "?").split(" ")[0]
                for test, res in doc.get("tests", {}).items():
                    seen[test][machine][res["result"]] += 1

    rows = []
    for test, machines in seen.items():
        for machine, c in machines.items():
            total = sum(c.values())
            if c["pass"] == total:
                continue
            ran = total - c["skip"]
            rate = 100.0 * c["pass"] / ran if ran else 0.0
            rows.append((rate if ran else 101.0, test, machine, c, total))
    rows.sort(key=lambda r: (r[0], r[1], r[2]))

    lines = ["### Pass rates over the last %d runs on main that kept their results" % counted, ""]
    if not rows:
        lines.append("Every test passed at once every time it ran.")
    else:
        lines += ["| Test | Machine | Passed at once | Flaky | Failed | Skipped | Runs |", "|---|---|---|---|---|---|---|"]
        for rate, test, machine, c, total in rows:
            shown = "%.0f%%" % rate if rate <= 100 else "n/a"
            lines.append("| `%s` | %s | %s | %d | %d | %d | %d |" % (test, machine, shown, c["flaky"], c["fail"], c["skip"], total))
    text = "\n".join(lines) + "\n"
    print(text)
    if os.environ.get("GITHUB_STEP_SUMMARY"):
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a") as f:
            f.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
