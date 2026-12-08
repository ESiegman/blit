#!/usr/bin/env python3
"""A CI machine's tests, each failure tried once more, and what happened said:
.github/ci/ctest.py BUILD_DIR REGEX LABEL [-j N] [--timeout S] [CTEST_ARG...]

Runs ctest -R REGEX in BUILD_DIR. A test that fails is run once more, alone
in a run of its own: one that passes then is flaky, not failed, and does
not make the step red, but it is said (a warning on the run's page, and in
the summary), so it is fixed rather than forgotten. A suite that skipped
whole (exit 77) and each case a suite skipped (its "SKIP: name: why" lines,
which ctest otherwise shows only for a failure) are listed too, so a
missing tool shows as what it is.

Writes BUILD_DIR/ci-results.json (each test's result: pass, fail, flaky,
skip; its seconds; the cases it skipped), which the run keeps
(results-LABEL) and .github/ci/passrate.py adds up over runs, and appends
the summary to $GITHUB_STEP_SUMMARY when there is one. Exit 1 when a test
failed both times.
"""

import json
import os
import re
import subprocess
import sys
import xml.etree.ElementTree as ET

SKIP_LINE = re.compile(r"^SKIP: (.+)$", re.M)


def run(build, regex, jobs, timeout, junit, extra=()):
    cmd = ["ctest", "--test-dir", build, "-R", regex, "-j", str(jobs), "--timeout", str(timeout), "--output-on-failure", "--output-junit", junit] + list(extra)
    print("+ " + " ".join(cmd), flush=True)
    rc = subprocess.call(cmd)
    return rc, read_junit(junit)


def read_junit(path):
    """Each test's result in a ctest JUnit file: name -> (status, seconds, output)."""
    out = {}
    try:
        root = ET.parse(path).getroot()
    except (OSError, ET.ParseError) as e:
        print("(no JUnit results at %s: %s)" % (path, e), file=sys.stderr)
        return out
    for case in root.iter("testcase"):
        name = case.get("name")
        status = case.get("status", "run")
        if case.find("failure") is not None or status == "fail":
            result = "fail"
        elif case.find("skipped") is not None or status in ("notrun", "disabled"):
            result = "skip"
        else:
            result = "pass"
        text = "".join((e.text or "") for e in case.iter("system-out"))
        try:
            seconds = float(case.get("time", "0"))
        except ValueError:
            seconds = 0.0
        out[name] = (result, seconds, text)
    return out


def main(argv):
    args = argv[1:]
    jobs, timeout = 4, 900
    if "-j" in args:
        i = args.index("-j")
        jobs = int(args[i + 1])
        del args[i : i + 2]
    if "--timeout" in args:
        i = args.index("--timeout")
        timeout = int(args[i + 1])
        del args[i : i + 2]
    if len(args) < 3:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    build, regex, label = args[:3]
    extra = args[3:]  # (more for ctest: -LE drive)
    build = os.path.abspath(build)

    rc, first = run(build, regex, jobs, timeout, os.path.join(build, "ci-first.xml"), extra)
    failed = sorted(n for n, (r, _, _) in first.items() if r == "fail")
    if rc != 0 and not first:
        print("ctest failed before any test ran", file=sys.stderr)
        return 1
    second = {}
    if failed:
        print("\n%d failed: %s. Each run once more, alone." % (len(failed), " ".join(failed)), flush=True)
        _, second = run(build, "^(%s)$" % "|".join(re.escape(n) for n in failed), 1, timeout, os.path.join(build, "ci-retry.xml"), extra)

    results = {}
    for name, (r, seconds, text) in sorted(first.items()):
        if r == "fail":
            again = second.get(name, ("fail", 0.0, ""))[0]
            r = "flaky" if again == "pass" else "fail"
        results[name] = {"result": r, "seconds": round(seconds, 1), "skipped": SKIP_LINE.findall(text)}

    doc = {
        "label": label,
        "sha": os.environ.get("GITHUB_SHA", ""),
        "ref": os.environ.get("GITHUB_REF", ""),
        "run": os.environ.get("GITHUB_RUN_ID", ""),
        "tests": results,
    }
    with open(os.path.join(build, "ci-results.json"), "w") as f:
        json.dump(doc, f, indent=1, sort_keys=True)

    flaky = [n for n, r in results.items() if r["result"] == "flaky"]
    bad = [n for n, r in results.items() if r["result"] == "fail"]
    skipped = [n for n, r in results.items() if r["result"] == "skip"]
    cases = [(n, s) for n, r in results.items() for s in r["skipped"]]
    for n in flaky:
        print("::warning title=Flaky test (%s)::%s failed, then passed when run again" % (label, n))

    lines = ["### Tests: %s" % label, ""]
    counts = {k: sum(1 for r in results.values() if r["result"] == k) for k in ("pass", "flaky", "fail", "skip")}
    lines.append("%d passed, %d flaky (passed when run again), %d failed, %d skipped whole; %d cases skipped inside suites." % (counts["pass"], counts["flaky"], counts["fail"], counts["skip"], len(cases)))
    if bad:
        lines += ["", "**Failed both times:** " + ", ".join("`%s`" % n for n in bad)]
    if flaky:
        lines += ["", "**Flaky:** " + ", ".join("`%s`" % n for n in flaky)]
    if skipped:
        lines += ["", "**Skipped whole:** " + ", ".join("`%s`" % n for n in skipped)]
    if cases:
        lines += ["", "<details><summary>Cases skipped inside suites (%d)</summary>" % len(cases), ""]
        lines += ["- `%s`: %s" % (n, s) for n, s in cases]
        lines += ["", "</details>"]
    summary = "\n".join(lines) + "\n"
    print("\n" + summary)
    if os.environ.get("GITHUB_STEP_SUMMARY"):
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a") as f:
            f.write(summary + "\n")
    return 1 if bad or (rc != 0 and not failed) else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
