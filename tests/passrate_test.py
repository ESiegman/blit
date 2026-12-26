#!/usr/bin/env python3
"""The pass rates workflow's issues (.github/ci/passrate.py), with gh stood
in for: a test that is steady again is said to be on its issue once, not
every morning until somebody closes it. Nothing is asked of GitHub.
"""

import json
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".github", "ci"))
sys.dont_write_bytecode = True
import passrate  # noqa: E402


def commented(comments):
    """The numbers of the issues commented on, for one open issue with these comments, of a test no longer flaky."""
    got = []
    issue = {"number": 7, "title": "Flaky: `find` on Linux (90% at once over 20 runs)", "comments": [{"body": b} for b in comments]}

    def call(args, **_):
        if args[:3] == ["gh", "issue", "comment"]:
            got.append(args[3])
        return 0

    passrate.subprocess = type("Gh", (), {"call": staticmethod(call), "check_output": staticmethod(lambda *a, **k: json.dumps([issue])), "DEVNULL": None})
    passrate.issues([], 30)
    return got


failed = 0
for what, comments, want in (
    ("the first morning it is steady", [], ["7"]),
    ("other comments only", ["Seen again on my machine"], ["7"]),
    ("said already", ["Seen again", "Back at 95% or more over main's last 30 runs (or no longer run): close this once it is fixed."], []),
):
    got = commented(comments)
    if got != want:
        failed += 1
        print("FAIL: %s\n    expected %r\n    got      %r" % (what, want, got))
if not failed:
    print("passrate_test: ok")
sys.exit(1 if failed else 0)
