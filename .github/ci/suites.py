#!/usr/bin/env python3
"""Every driven suite is one ctest runs: .github/ci/suites.py

A file in tests/drive/ with test_ functions is a suite, and a suite with no
blit_drive_test() line in CMakeLists.txt is never run by anyone (as slurm
and library were, until December 2026). Exit 1, naming them, if any is
missing; also if a line names a suite that has no file.
"""

import os
import re
import sys

TOP = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def main():
    drive = os.path.join(TOP, "tests", "drive")
    suites = set()
    for name in os.listdir(drive):
        if name.endswith(".py"):
            with open(os.path.join(drive, name)) as f:
                if re.search(r"^def test_", f.read(), re.M):
                    suites.add(name[:-3])
    with open(os.path.join(TOP, "CMakeLists.txt")) as f:
        cmake = f.read()
    registered = set(re.findall(r"^\s*blit_drive_test\((\w+)", cmake, re.M))
    missing = sorted(suites - registered)
    stray = sorted(registered - suites)
    for s in missing:
        print("tests/drive/%s.py has no blit_drive_test(%s) in CMakeLists.txt: ctest never runs it" % (s, s))
    for s in stray:
        print("CMakeLists.txt has blit_drive_test(%s), but there is no tests/drive/%s.py" % (s, s))
    if not missing and not stray:
        print("%d driven suites, each run by ctest" % len(suites))
    return 1 if missing or stray else 0


if __name__ == "__main__":
    sys.exit(main())
