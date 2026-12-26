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

With --issues, each test that passed at once less than 95% of the times it
ran (in 5 runs or more) on a machine gets an issue, labelled flaky, or has
its open one brought up to date ("Flaky: `test` on machine"), so that it is
fixed rather than hidden by the retry; and one of them that is back above
95% gets a comment saying so, once.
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


FLAKY_BELOW = 95.0
FLAKY_RUNS = 5


def said_back(comments):
    """Whether an issue's comments have the one below already (said once, not every morning until it is closed)."""
    return any(c.get("body", "").startswith("Back at ") for c in comments)


def issues(rows, counted):
    """Each flaky test's issue opened or brought up to date (gh, GH_TOKEN with issues: write)."""
    subprocess.call(["gh", "label", "create", "flaky", "--repo", REPO, "--color", "FBCA04", "--description", "A test that passes at once less than 95% of the time"],
                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    open_ = json.loads(subprocess.check_output(["gh", "issue", "list", "--repo", REPO, "--label", "flaky", "--state", "open", "--limit", "200", "--json", "number,title,comments"]))
    by_key = {}
    said = set()
    for i in open_:
        if i["title"].startswith("Flaky: `"):
            by_key[i["title"].split(" (")[0]] = i["number"]
            if said_back(i.get("comments", [])):
                said.add(i["number"])
    flaky_now = set()
    for rate, test, machine, c, total in rows:
        ran = total - c["skip"]
        if rate > 100 or ran < FLAKY_RUNS or rate >= FLAKY_BELOW:
            continue
        key = "Flaky: `%s` on %s" % (test, machine)
        flaky_now.add(key)
        title = "%s (%.0f%% at once over %d runs)" % (key, rate, ran)
        body = ("`%s` passed at once in %.0f%% of main's last %d runs that ran it on %s (flaky, passed only when run again: %d; failed both times: %d). "
                "The retry keeps such runs green, so a race that shows once in a few runs can merge. Made by the pass rates workflow (.github/ci/passrate.py)."
                % (test, rate, ran, machine, c["flaky"], c["fail"]))
        if key in by_key:
            subprocess.call(["gh", "issue", "edit", str(by_key[key]), "--repo", REPO, "--title", title, "--body", body])
        else:
            subprocess.call(["gh", "issue", "create", "--repo", REPO, "--label", "flaky", "--title", title, "--body", body])
    for key, number in by_key.items():
        if key not in flaky_now and number not in said:
            subprocess.call(["gh", "issue", "comment", str(number), "--repo", REPO, "--body",
                             "Back at %.0f%% or more over main's last %d runs (or no longer run): close this once it is fixed." % (FLAKY_BELOW, counted)])


def main(argv):
    file_issues = "--issues" in argv
    argv = [a for a in argv if a != "--issues"]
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
    if file_issues:
        issues(rows, counted)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
