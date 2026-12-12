#!/usr/bin/env python3
"""blit's own sources through clang's warnings: .github/ci/clang.py BUILD_DIR [-j N]

Each file of src/ in BUILD_DIR/compile_commands.json (a GCC build's, as
linux.sh makes it) compiled again by clang++ with -fsyntax-only, against
GCC 16's library (--gcc-install-dir), with GCC's own options left out and
clang's warnings that GCC does not have added: dangling references and
views (-Wdangling, -Wdangling-gsl, -Wreturn-stack-address), unused private
fields and lambda captures, shadowing. Any warning in a file of src/ fails
(third_party's are not looked at): clang finds bugs GCC does not, and the
code is kept clean of them. Prints each warning once, and a count.
"""

import concurrent.futures
import glob
import json
import os
import re
import shlex
import subprocess
import sys

# (GCC's options that clang does not take, or warns of.)
GCC_ONLY = re.compile(
    r"^-(W(duplicated-cond|duplicated-branches|logical-op|useless-cast|null-dereference|vla|no-dangling-reference|no-maybe-uninitialized|no-stringop-overflow|no-array-bounds|no-free-nonheap-object|no-interference-size|no-psabi)|"
    r"fno-semantic-interposition|flto=auto|flto|ffat-lto-objects|fdiagnostics-color=always|fconcepts-diagnostics-depth=.*|fno-fat-lto-objects|mtls-dialect=.*|fcf-protection.*)$"
)
WARNINGS = ["-Wall", "-Wextra", "-Wshadow", "-Wdangling", "-Wdangling-gsl", "-Wreturn-stack-address", "-Wunused-private-field", "-Wunused-lambda-capture",
            "-Wno-unknown-warning-option", "-Wno-missing-field-initializers", "-Wno-c23-extensions", "-Wno-c2y-extensions", "-Wno-unused-command-line-argument"]


def gcc_dir():
    found = sorted(glob.glob("/usr/local/lib/gcc/*/16*"))
    return found[-1] if found else None


def command(entry, top):
    args = entry["arguments"] if "arguments" in entry else shlex.split(entry["command"])
    out = ["clang++"]
    skip = False
    for a in args[1:]:
        if skip:
            skip = False
            continue
        if a == "-o":
            skip = True
            continue
        if a == "-c" or GCC_ONLY.match(a):
            continue
        out.append(a)
    d = gcc_dir()
    if d:
        out.append("--gcc-install-dir=" + d)
    return out + WARNINGS + ["-fsyntax-only", "-ferror-limit=0"]


def main(argv):
    build = os.path.abspath(argv[1]) if len(argv) > 1 else "build-debug"
    jobs = int(argv[argv.index("-j") + 1]) if "-j" in argv else os.cpu_count() or 2
    top = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    src = os.path.join(top, "src") + os.sep
    with open(os.path.join(build, "compile_commands.json")) as f:
        entries = json.load(f)
    seen_files = set()
    todo = []
    for e in entries:
        path = os.path.normpath(os.path.join(e["directory"], e["file"]))
        if not path.startswith(src) or not path.endswith((".cpp", ".cc")) or path in seen_files:
            continue
        seen_files.add(path)
        todo.append((path, e))
    warnings = {}
    errors = []

    def one(item):
        path, e = item
        r = subprocess.run(command(e, top), cwd=e["directory"], capture_output=True, text=True)
        return path, r.returncode, r.stderr

    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        for path, rc, err in pool.map(one, todo):
            for m in re.finditer(r"^(\S+?):(\d+):(\d+): (warning|error): (.*)$", err, re.M):
                where = os.path.normpath(os.path.join(os.path.dirname(path), m.group(1))) if not m.group(1).startswith("/") else m.group(1)
                if not where.startswith(src):
                    continue
                key = "%s:%s:%s: %s: %s" % (os.path.relpath(where, top), m.group(2), m.group(3), m.group(4), m.group(5))
                if m.group(4) == "error":
                    errors.append(key)
                else:
                    warnings[key] = None
            if rc != 0 and not any(path in x for x in errors):
                errors.append("%s: clang++ failed:\n%s" % (os.path.relpath(path, top), "\n".join(err.splitlines()[:20])))
    for w in sorted(warnings):
        print(w)
    for e in sorted(set(errors)):
        print(e)
    print("clang: %d files, %d warnings, %d errors in src/" % (len(todo), len(warnings), len(set(errors))))
    if os.environ.get("GITHUB_STEP_SUMMARY"):
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a") as f:
            f.write("### clang\n\n%d files of src/, %d warnings, %d errors.\n\n" % (len(todo), len(warnings), len(set(errors))))
            if warnings or errors:
                f.write("```\n" + "\n".join(sorted(warnings) + sorted(set(errors))) + "\n```\n")
    return 1 if warnings or errors else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
