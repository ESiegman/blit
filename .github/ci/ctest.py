#!/usr/bin/env python3
"""A CI machine's tests, each failure tried once more, and what happened said:
.github/ci/ctest.py BUILD_DIR REGEX LABEL [-j N] [--timeout S] [CTEST_ARG...] (or --test: itself)

Runs ctest -R REGEX in BUILD_DIR. A test that fails is run once more, alone
in a run of its own (a driven suite only its cases that failed, named in
BLIT_DRIVE_ONLY for tests/drive/run.py, not the whole suite again): one that
passes then is flaky, not failed, and does not make the step red, but it is
said (a warning on the run's page, and in the summary), so it is fixed
rather than forgotten. A suite that skipped
whole (exit 77) and each case a suite skipped (its "SKIP: name: why" lines,
which ctest otherwise shows only for a failure) are listed too, so a
missing tool shows as what it is. BLIT_CI_EXPECT lists, between |, what
a case's reason for skipping may not say on this machine ("no perf|no
GHDL": the tools its image has): a case skipped for one of them fails the
step, so a tool gone from the image turns red rather than quietly skipping.

Writes BUILD_DIR/ci-results.json (each test's result: pass, fail, flaky,
skip; its seconds; the cases it skipped), which the run keeps
(results-LABEL) and .github/ci/passrate.py adds up over runs, and appends
the summary to $GITHUB_STEP_SUMMARY when there is one. A test that never
started (its program is not there), is disabled, or has no result at all
has failed. The results also name every test the build has and those asked
for here, and which split of the tests that is (BUILD_DIR/test-part.json,
.github/ci/part.py's, when it is there), for .github/ci/whole.py to add up
the machines. Exit 1 when a
test failed both times.
"""

import json
import os
import re
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

SKIP_LINE = re.compile(r"^SKIP: (.+)$", re.M)
FAIL_LINE = re.compile(r"^FAIL: ([A-Za-z0-9_]+): ", re.M)


def run(build, regex, jobs, timeout, junit, extra=(), env=None):
    cmd = ["ctest", "--test-dir", build, "-R", regex, "-j", str(jobs), "--timeout", str(timeout), "--output-on-failure", "--output-junit", junit] + list(extra)
    print("+ " + " ".join(cmd), flush=True)
    rc = subprocess.call(cmd, env=env)
    return rc, read_junit(junit)


def failed_cases(name, text):
    """The cases of a driven suite that failed, as tests/drive/run.py's
    BLIT_DRIVE_ONLY names them ("suite:case"; a suite in parts is its
    suite's name), from its "FAIL: case: ..." lines. None where it said none
    (it crashed, or ran out of time): run whole again."""
    cases = sorted(set(FAIL_LINE.findall(text)))
    return ["%s:%s" % (name.split(":")[0], c) for c in cases] or None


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
        status, why = case.get("status", "run"), ""
        if case.find("failure") is not None or status == "fail":
            result = "fail"
        elif status == "disabled":
            result, why = "fail", "It is disabled."
        elif case.find("skipped") is not None or status == "notrun":
            # (a test that says it skips, by its exit status, and one ctest could not start: both "notrun")
            note = case.find("skipped").get("message", "") if case.find("skipped") is not None else ""
            result, why = ("skip", "") if note.startswith("SKIP_") else ("fail", "It did not run: " + note)
        else:
            result = "pass"
        text = "".join((e.text or "") for e in case.iter("system-out"))
        try:
            seconds = float(case.get("time", "0"))
        except ValueError:
            seconds = 0.0
        if why:
            print("%s: %s" % (name, why), flush=True)
        out[name] = (result, seconds, text or why)
    return out


def names(build, args=()):
    """The tests ctest has in the build, or those these arguments choose."""
    shown = json.loads(subprocess.check_output(["ctest", "--test-dir", build, "--show-only=json-v1"] + list(args)))
    return sorted(t["name"] for t in shown["tests"])


def split_of(build):
    """Which split of the tests this machine's part is of, as part.py wrote it, or None."""
    try:
        with open(os.path.join(build, "test-part.json")) as f:
            return json.load(f)
    except FileNotFoundError:
        return None


def main(argv):
    args = argv[1:]
    if args == ["--test"]:
        return test()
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
    known, asked = names(build), names(build, ["-R", regex] + extra)

    rc, first = run(build, regex, jobs, timeout, os.path.join(build, "ci-first.xml"), extra)
    failed = sorted(n for n, (r, _, _) in first.items() if r == "fail")
    if rc != 0 and not first:
        print("ctest failed before any test ran", file=sys.stderr)
        return 1
    for n in asked:
        if n not in first:
            print("%s: ctest gave no result" % n, flush=True)
            first[n] = ("fail", 0.0, "ctest gave no result")
    second = {}
    if failed:
        print("\n%d failed: %s. Each run once more, alone." % (len(failed), " ".join(failed)), flush=True)
        # (A suite's cases that failed, not the whole suite: its other cases passed.)
        only = []
        for n in failed:
            cases = failed_cases(n, first[n][2])
            if cases:
                only += cases
        env = dict(os.environ)
        if only:
            env["BLIT_DRIVE_ONLY"] = ",".join(only)
            print("(only the cases that failed: %s)" % env["BLIT_DRIVE_ONLY"], flush=True)
        _, second = run(build, "^(%s)$" % "|".join(re.escape(n) for n in failed), 1, timeout, os.path.join(build, "ci-retry.xml"), extra, env)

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
        "known": known,
        "asked": asked,
        "split": split_of(build),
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
    expect = [e for e in os.environ.get("BLIT_CI_EXPECT", "").split("|") if e]
    unexpected = [(n, c) for n, c in cases if any(e in c for e in expect)]
    for n, c in unexpected:
        print("::error title=Skipped (%s)::%s: %s (a tool this machine is meant to have: BLIT_CI_EXPECT)" % (label, n, c))

    lines = ["### Tests: %s" % label, ""]
    counts = {k: sum(1 for r in results.values() if r["result"] == k) for k in ("pass", "flaky", "fail", "skip")}
    lines.append("%d passed, %d flaky (passed when run again), %d failed, %d skipped whole; %d cases skipped inside suites." % (counts["pass"], counts["flaky"], counts["fail"], counts["skip"], len(cases)))
    if bad:
        lines += ["", "**Failed both times:** " + ", ".join("`%s`" % n for n in bad)]
    if flaky:
        lines += ["", "**Flaky:** " + ", ".join("`%s`" % n for n in flaky)]
    if unexpected:
        lines += ["", "**Skipped for want of a tool this machine is meant to have:** " + ", ".join("`%s` (%s)" % nc for nc in unexpected)]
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
    return 1 if bad or unexpected or (rc != 0 and not failed) else 0


def test():
    """Itself, on a small build of made-up tests."""
    cmake = """cmake_minimum_required(VERSION 3.20)
project(x NONE)
enable_testing()
add_test(NAME good COMMAND true)
add_test(NAME bad COMMAND false)
add_test(NAME gone COMMAND /no/such/program)
add_test(NAME skips COMMAND sh -c "echo 'SKIP: one: no tool'; exit 77")
add_test(NAME flaky COMMAND sh -c "test -e again || { touch again; exit 1; }")
add_test(NAME off COMMAND true)
set_tests_properties(skips PROPERTIES SKIP_RETURN_CODE 77)
set_tests_properties(off PROPERTIES DISABLED TRUE)
"""
    failed = 0
    with tempfile.TemporaryDirectory(prefix="ctest-test-") as top:
        with open(os.path.join(top, "CMakeLists.txt"), "w") as f:
            f.write(cmake)
        build = os.path.join(top, "b")
        subprocess.run(["cmake", "-S", top, "-B", build], check=True, stdout=subprocess.DEVNULL)
        env = {k: v for k, v in os.environ.items() if k not in ("GITHUB_STEP_SUMMARY", "BLIT_CI_EXPECT")}
        for regex, expect, code, want in (
            (".", "", 1, {"good": "pass", "bad": "fail", "gone": "fail", "skips": "skip", "flaky": "flaky", "off": "fail"}),
            ("^(good|skips|flaky)$", "", 0, {"good": "pass", "skips": "skip", "flaky": "flaky"}),
            ("^(flaky|gone)$", "", 1, {"flaky": "flaky", "gone": "fail"}),
            ("^skips$", "no tool", 1, {"skips": "skip"}),
        ):
            for d, _, fs in os.walk(top):
                if "again" in fs:
                    os.remove(os.path.join(d, "again"))
            p = subprocess.run([sys.executable, os.path.abspath(__file__), build, regex, "made up"], env=dict(env, BLIT_CI_EXPECT=expect), stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            with open(os.path.join(build, "ci-results.json")) as f:
                doc = json.load(f)
            got = {n: r["result"] for n, r in doc["tests"].items()}
            if p.returncode != code or got != want or doc["asked"] != sorted(want) or len(doc["known"]) != 6:
                print("ctest.py: %s: expected %d %r, got %d %r\n%s" % (regex, code, want, p.returncode, got, p.stdout.decode()), file=sys.stderr)
                failed = 1
    if not failed:
        print("ctest.py: as it should")
    return failed


if __name__ == "__main__":
    sys.exit(main(sys.argv))
