#!/usr/bin/env python3
"""Every test there is is one ctest runs: .github/ci/suites.py

A file in tests/drive/ with test_ functions is a suite, and a suite with no
blit_drive_test() line in CMakeLists.txt is never run by anyone (as slurm
and library were, until December 2026). Exit 1, naming them, if any is
missing; also if a line names a suite that has no file, if CMakeLists.txt does
not name a tests/NAME_test file, if a test is turned off there (DISABLED,
WILL_FAIL), and if a driven test skips or returns before it does anything.
"""

import ast
import os
import re
import sys

TOP = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def turned_off(name, text):
    """The driven tests that do nothing: their first statement skips, returns or raises, whatever the machine has."""
    for f in ast.parse(text).body:
        if not isinstance(f, ast.FunctionDef) or not f.name.startswith("test_"):
            continue
        body = [s for s in f.body if not (isinstance(s, ast.Expr) and isinstance(s.value, ast.Constant))]
        s = body[0] if body else ast.Pass()
        skips = isinstance(s, ast.Expr) and isinstance(s.value, ast.Call) and getattr(s.value.func, "attr", "") == "skip"
        if skips or isinstance(s, (ast.Return, ast.Raise, ast.Pass)):
            yield "tests/drive/%s:%d: %s never checks anything" % (name, f.lineno, f.name)


def main():
    off = []
    drive = os.path.join(TOP, "tests", "drive")
    suites = set()
    for name in os.listdir(drive):
        if name.endswith(".py"):
            with open(os.path.join(drive, name)) as f:
                text = f.read()
            if re.search(r"^def test_", text, re.M):
                suites.add(name[:-3])
                off += turned_off(name, text)
    with open(os.path.join(TOP, "CMakeLists.txt")) as f:
        cmake = f.read()
    said = re.sub(r"#[^\n]*", "", cmake)
    for var, each, body in re.findall(r"foreach\((\w+) ([^)]*)\)(.*?)endforeach", said, re.S):
        said += "".join(body.replace("${%s}" % var, x) for x in each.split())
    for name in sorted(os.listdir(os.path.join(TOP, "tests"))):
        if re.search(r"_test\.(cpp|c|py)$", name) and "tests/" + name not in said:
            off.append("tests/%s is not in CMakeLists.txt: ctest never runs it" % name)
    off += ["CMakeLists.txt: a test turned off: " + m.strip() for m in re.findall(r"^.*PROPERTIES[^\n]*\b(?:DISABLED|WILL_FAIL)\b.*$", said, re.M)]
    registered = set(re.findall(r"^\s*blit_drive_test\((\w+)", cmake, re.M))
    missing = sorted(suites - registered)
    stray = sorted(registered - suites)
    for s in missing:
        print("tests/drive/%s.py has no blit_drive_test(%s) in CMakeLists.txt: ctest never runs it" % (s, s))
    for s in stray:
        print("CMakeLists.txt has blit_drive_test(%s), but there is no tests/drive/%s.py" % (s, s))
    for s in off:
        print(s)
    if not missing and not stray and not off:
        print("%d driven suites, each run by ctest" % len(suites))
    return 1 if missing or stray or off else 0


if __name__ == "__main__":
    sys.exit(main())
