#!/usr/bin/env python3
"""The coverage report's summary as Markdown: .github/ci/coverage.py SUMMARY_JSON

SUMMARY_JSON is gcovr's --json-summary. Prints the share of lines the tests
ran in all of src/, then the files that matter most first (debugger.cpp and
vim.cpp, the largest), then the 25 largest files the tests run least of: where
a test would find the most that nothing checks.
"""

import json
import sys

FIRST = ("src/editor/debugger.cpp", "src/core/vim.cpp")


def main(argv):
    with open(argv[1]) as f:
        doc = json.load(f)
    files = [(f["filename"], f["line_total"], f["line_covered"]) for f in doc["files"] if f["line_total"]]
    total = sum(t for _, t, _ in files)
    covered = sum(c for _, _, c in files)
    pct = lambda c, t: 100.0 * c / t if t else 0.0
    out = ["### Coverage", "", "%.1f%% of src/'s %d lines run by the tests (%d files)." % (pct(covered, total), total, len(files)), ""]
    out += ["| File | Lines | Run | |", "|---|---:|---:|---:|"]
    by = {n: (t, c) for n, t, c in files}
    for n in FIRST:
        if n in by:
            t, c = by[n]
            out.append("| `%s` | %d | %d | %.0f%% |" % (n, t, c, pct(c, t)))
    out += ["", "The largest files the tests run least of:", "", "| File | Lines | Not run | |", "|---|---:|---:|---:|"]
    worst = sorted(files, key=lambda f: -(f[1] - f[2]))[:25]
    for n, t, c in worst:
        out.append("| `%s` | %d | %d | %.0f%% |" % (n, t, t - c, pct(c, t)))
    print("\n".join(out) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
