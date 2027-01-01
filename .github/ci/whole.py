#!/usr/bin/env python3
"""Every test of one system run exactly once: .github/ci/whole.py FOLDER LABEL (or --test: itself)

FOLDER has a folder for each machine that ran a part of the tests, with its
ci-results.json (.github/ci/ctest.py): every test its build has, the ones
it was asked to run, and what came of each. (Where one machine ran them all,
GitHub's download-artifact puts the file in FOLDER itself.) Red when a test was asked of no
machine or of two, when one that was asked
for has no result, when one failed, and when there are no results to look at;
and when the machines did not go by one split of the tests (.github/ci/part.py:
the same tests, times and number of parts, each part there once, and what
was run is what the split gives that part). The suites that run programs
under a debugger may be a split of their own, on a machine of their own.
A skip is not a pass: the tests that ran nowhere here are named in the
summary, with how many cases inside suites skipped themselves.
"""

import collections
import glob
import json
import os
import sys
import tempfile


def one_split(docs):
    """What is wrong with how the tests were split over the machines."""
    bad, groups = [], collections.defaultdict(list)
    for d in docs:
        s = d.get("split")
        if not s or s.get("version") != 1:
            bad.append("%s: its results do not say which split of the tests it had a part of" % d.get("label", "?"))
            continue
        groups[s["which"]].append((d["label"], s))
        if sorted(s["tests"]) != sorted(d.get("asked", [])):
            bad.append("%s: it ran other tests than its part of the split" % d["label"])
    for which, had in sorted(groups.items()):
        name = which or "all the tests"
        first = had[0][1]
        differ = [what for what in ("parts", "inventory", "weights", "digest") if len({s[what] for _, s in had}) > 1]
        if differ:
            bad.append("%s: split differently (%s): %s" % (name, ", ".join(differ), "; ".join(
                "%s by split %s (%d parts, inventory %s, weights %s)" % (at, s["digest"], s["parts"], s["inventory"], s["weights"]) for at, s in had)))
            continue
        there = collections.Counter(s["part"] for _, s in had)
        bad += ["%s: part %d of %d: results of %d machines" % (name, i, first["parts"], there[i]) for i in range(1, first["parts"] + 1) if there[i] != 1]
    return bad


def judge(docs):
    """(what is wrong, the summary's lines) of the machines' results."""
    if not docs:
        return ["no results of any machine: nothing shows that a test ran"], []
    bad = []
    asked, known, came = collections.defaultdict(list), set(), {}
    for d in docs:
        label = d.get("label", "?")
        if not d.get("known") or "asked" not in d:
            bad.append("%s: its results do not say which tests there are" % label)
            continue
        known |= set(d["known"])
        for n in d["asked"]:
            asked[n].append(label)
            r = d["tests"].get(n, {}).get("result")
            if r is None:
                bad.append("%s: %s was to run, and has no result" % (label, n))
            else:
                came[n] = r
                if r not in ("pass", "flaky", "skip"):
                    bad.append("%s: %s: %s" % (label, n, r))
    bad += ["%s: run by no machine" % n for n in sorted(known - set(asked))]
    bad += ["%s: run %d times (%s)" % (n, len(at), ", ".join(at)) for n, at in sorted(asked.items()) if len(at) > 1]
    bad += one_split(docs)
    n = collections.Counter(came.values())
    skipped = sorted(t for t, r in came.items() if r == "skip")
    cases = sum(len(r.get("skipped", [])) for d in docs for r in d.get("tests", {}).values())
    said = ["%d tests on %d machines: %d passed, %d only when run again, %d failed, %d skipped whole, and %d cases skipped inside suites." % (
        len(known), len(docs), n["pass"], n["flaky"], n["fail"], n["skip"], cases)]
    splits = {(s["which"], s["digest"], s["parts"], s["inventory"], s["weights"]) for s in (d.get("split") or {} for d in docs) if s.get("version") == 1}
    said += ["Split%s `%s`: %d parts, inventory `%s`, weights `%s`." % (" (%s)" % w if w else "", i, p, inv, wt) for w, i, p, inv, wt in sorted(splits)]
    if skipped:
        said.append("Not tested here (skipped whole): " + ", ".join("`%s`" % t for t in skipped))
    return bad, said


def found(folder):
    """The results' files, of several machines or of the only one."""
    return sorted(glob.glob(os.path.join(folder, "*", "ci-results.json")) + glob.glob(os.path.join(folder, "ci-results.json")))


def main(argv):
    if argv[1:] == ["--test"]:
        return test()
    if len(argv) != 3:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    docs = []
    for f in found(argv[1]):
        with open(f) as o:
            docs.append(json.load(o))
    bad, said = judge(docs)
    lines = ["### Every test once: %s" % argv[2], ""] + said + ([""] + ["- " + b for b in bad] if bad else [])
    print("\n".join(lines))
    for b in bad[:20]:
        print("::error title=Tests (%s)::%s" % (argv[2], b))
    if os.environ.get("GITHUB_STEP_SUMMARY"):
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a") as f:
            f.write("\n".join(lines) + "\n")
    return 1 if bad else 0


def test():
    def d(label, asked, known="abcd", split=(), **results):
        s = {"version": 1, "which": "", "parts": 2, "part": int(label), "inventory": "i", "weights": "w", "digest": "s", "tests": list(asked)}
        return {"label": label, "split": dict(s, **dict(split)), "known": list(known), "asked": list(asked), "tests": {n: {"result": results.get(n, "pass"), "skipped": []} for n in asked if results.get(n) != "none"}}

    old = {"label": "1", "tests": {"a": {"result": "pass"}}}
    failed = 0
    for what, docs, want in (
        ("all, once", [d("1", "ab"), d("2", "cd", c="flaky", d="skip")], []),
        ("one nowhere", [d("1", "ab"), d("2", "c")], ["d: run by no machine"]),
        ("one twice", [d("1", "abc"), d("2", "cd")], ["c: run 2 times (1, 2)"]),
        ("a machine's results lost", [d("1", "ab")], ["c: run by no machine", "d: run by no machine", "all the tests: part 2 of 2: results of 0 machines"]),
        ("no results", [], ["no results"]),
        ("one without a result", [d("1", "ab", b="none"), d("2", "cd")], ["1: b was to run, and has no result"]),
        ("one that failed", [d("1", "ab", b="fail"), d("2", "cd")], ["1: b: fail"]),
        ("only the second build has it", [d("1", "ab", "ab"), d("2", "cd", "abcde")], ["e: run by no machine"]),
        ("results that say too little", [old], ["1: its results do not say", "1: its results do not say which split"]),
        ("times that differ", [d("1", "ab"), d("2", "cd", split={"weights": "v", "digest": "t"})], ["all the tests: split differently (weights, digest)"]),
        ("another number of parts", [d("1", "ab"), d("2", "cd", split={"parts": 3, "digest": "t"})], ["all the tests: split differently (parts, digest)"]),
        ("other tests than its part", [d("1", "ab"), d("2", "cd", split={"tests": ["c"]})], ["2: it ran other tests"]),
        ("results without a split", [d("1", "ab"), dict(d("2", "cd"), split=None)], ["2: its results do not say which split", "all the tests: part 2 of 2"]),
        ("the debugger's apart", [d("1", "abc", split={"which": "nodebugger", "parts": 1}), d("1", "d", split={"which": "debugger", "parts": 1, "weights": "v", "digest": "t"})], []),
    ):
        got = judge(docs)[0]
        if len(got) != len(want) or any(not g.startswith(w) for g, w in zip(got, want)):
            print("whole.py: %s: expected %r, got %r" % (what, want, got), file=sys.stderr)
            failed = 1
    said = " ".join(judge([d("1", "abcd", d="skip", split={"parts": 1})])[1])
    if "3 passed" not in said or "`d`" not in said:
        print("whole.py: a skip is not said: " + said, file=sys.stderr)
        failed = 1
    for what, at in (("several machines'", ["results-1", "results-2"]), ("the only machine's", ["."])):
        with tempfile.TemporaryDirectory() as t:
            for a in at:
                os.makedirs(os.path.join(t, a), exist_ok=True)
                open(os.path.join(t, a, "ci-results.json"), "w").close()
            if len(found(t)) != len(at):
                print("whole.py: %s results: %d files found, not %d" % (what, len(found(t)), len(at)), file=sys.stderr)
                failed = 1
    if not failed:
        print("whole.py: as it should")
    return failed


if __name__ == "__main__":
    sys.exit(main(sys.argv))
