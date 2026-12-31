#!/usr/bin/env python3
"""Builds and runs only the tests a change touches: tests/affected.py [BUILD] [options] [-- CTEST_ARG...]

The change is what differs from BASE (--base REF; by default where this
branch left origin/main), committed or not, and the files git does not
track yet. A test is touched when:

  - its program, or a program it starts from the build folder, is built
    from a file that changed (a source, or a header one of its objects
    includes: the build's own record of them, ninja's deps log, so BUILD
    must have been built once);
  - its own script changed (a driven suite's tests/drive/SUITE.py, or
    drive.py and run.py, which every suite runs on), or a file or folder
    its command names (tests/stm32 for ioc), or one its suite names;
  - the build itself changed (a CMakeLists.txt, cmake/): every test.

A driven suite runs blit, and nearly every change to the editor changes
blit, so for those the touched suites are the ones named after a changed
file: src/app/appfind.cpp and appfindfile.cpp touch find, applsp.cpp the
lsp suite, appterms.cpp term, appleader.cpp and appcommands_*.cpp keys (the "app" before the name and a "feature" or
"view" after it left off). --all-drive runs every suite blit runs in instead.

Then it builds only the programs those tests need (cmake --build BUILD
--target ...) and runs them (ctest -R ...), passing on what comes after
--. --list says what it would build and run, and does neither.

    tests/affected.py build-debug               # what this branch changed
    tests/affected.py build-debug --base HEAD   # only what is not committed
    tests/affected.py build-debug --list
    tests/affected.py build-debug -j 8 -- --repeat until-pass:2
"""

import json
import os
import re
import subprocess
import sys

SRC = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DRIVE = os.path.join(SRC, "tests", "drive")
# (what every driven suite runs on: drive.py's Test and Blit, run.py, the stand-in chip)
DRIVE_COMMON = {os.path.join(DRIVE, n) for n in ("drive.py", "run.py", "fakechip.py")} | {os.path.join(SRC, "tests", "testhome.py")}
# (suites whose name is not the name of the files that make what they test)
ALIASES = {"vim": "modal", "vimfeature": "modal", "snippet": "modal", "chrome": "splits", "tabs": "splits"}
# (what a test reads that its command line does not name)
READS = {"docs": ("README.md", "docs", "init.example.lua"), "generate": ("docs/generate.py",), "passrate": (".github/ci/passrate.py",), "manualpages": ("docs", "init.example.lua", "src/app/commanddocs.txt")}


def run(cmd, **kw):
    return subprocess.run(cmd, check=True, capture_output=True, text=True, **kw).stdout


def changed_files(base):
    if base is None:
        for ref in ("origin/main", "main"):
            try:
                base = run(["git", "-C", SRC, "merge-base", "HEAD", ref]).strip()
                break
            except subprocess.CalledProcessError:
                continue
        else:
            base = "HEAD"
    files = run(["git", "-C", SRC, "diff", "--name-only", base]).split()
    # (and new files git does not track yet, of the source tree's own folders, not a scratch one's)
    files += run(["git", "-C", SRC, "ls-files", "--others", "--exclude-standard", "--", "CMakeLists.txt", "cmake", "src", "tests", "shaders", "res", "third_party"]).split()
    return base, {os.path.join(SRC, f) for f in files}


def ctest_tests(build):
    data = json.loads(run(["ctest", "--test-dir", build, "--show-only=json-v1"]))
    tests = []
    for t in data["tests"]:
        props = {p["name"]: p["value"] for p in t.get("properties", [])}
        cmd = t.get("command", [])
        if len(cmd) > 2 and cmd[1] == os.path.join(SRC, "tests", "testhome.py"):  # (what every test runs through)
            cmd = cmd[2:]
        tests.append((t["name"], cmd, "drive" in props.get("LABELS", [])))
    return tests


def ninja_targets(build):
    """The programs the build folder's build.ninja makes in the folder itself."""
    names = set()
    with open(os.path.join(build, "build.ninja"), errors="replace") as f:
        for line in f:
            m = re.match(r"build ([A-Za-z0-9_.+-]+): (CXX|C|OBJCXX)_EXECUTABLE_LINKER", line)
            if m:
                names.add(m.group(1))
    return names


def inputs_of(build, targets):
    """Each target's files: its sources and libraries' sources (ninja -t
    multi-inputs), with the headers each of its objects included (ninja -t
    deps, the build's record of the last compile)."""
    per = {t: set() for t in targets}
    if targets:
        for line in run(["ninja", "-C", build, "-t", "multi-inputs"] + sorted(targets)).splitlines():
            t, _, f = line.partition("\t")
            if t in per and f:
                per[t].add(f)
    deps, obj = {}, None
    for line in run(["ninja", "-C", build, "-t", "deps"]).splitlines():
        if line and not line[0].isspace():
            obj = line.split(":", 1)[0]
            deps[obj] = []
        elif line.strip() and obj is not None:
            deps[obj].append(line.strip())
    out = {}
    for t, files in per.items():
        full = set()
        for f in files:
            full.add(os.path.normpath(f if os.path.isabs(f) else os.path.join(build, f)))
            for h in deps.get(f, ()):
                full.add(os.path.normpath(h if os.path.isabs(h) else os.path.join(build, h)))
        out[t] = full
    return out


def named_after(suite, changed):
    """Whether a changed source file is named after the suite (appfind.cpp, appfindfile.cpp: find)."""
    for f in changed:
        if not f.startswith(os.path.join(SRC, "src") + os.sep):
            continue
        stem = os.path.splitext(os.path.basename(f))[0].lower()
        if stem.startswith("app") and len(stem) > 3:
            stem = stem[3:]
        stem = re.sub(r"(feature|view|box)$", "", stem) or stem
        if stem == "leader" or stem.startswith("commands"):  # (where commands are made: two with one key)
            stem = "keys"
        if ALIASES.get(stem) == suite:
            return True
        if len(stem) >= 3 and len(suite) >= 3 and (stem.startswith(suite) or suite.startswith(stem)):
            return True
    return False


def main(argv):
    args, extra = argv[1:], []
    if "--" in args:
        i = args.index("--")
        args, extra = args[:i], args[i + 1 :]
    if "-h" in args or "--help" in args:
        print(__doc__.strip())
        return 0
    listing = "--list" in args
    all_drive = "--all-drive" in args
    base = args[args.index("--base") + 1] if "--base" in args else None
    jobs = args[args.index("-j") + 1] if "-j" in args else str(max(1, (os.cpu_count() or 2) // 2))
    flags_with_value = {"--base", "-j", "--changed"}
    positional = [a for i, a in enumerate(args) if not a.startswith("-") and (i == 0 or args[i - 1] not in flags_with_value)]
    build = os.path.abspath(positional[0] if positional else os.path.join(SRC, "build-debug"))
    if not os.path.exists(os.path.join(build, "build.ninja")):
        print("affected: %s is not a Ninja build folder (cmake -S . -B %s -G Ninja ...)" % (build, build), file=sys.stderr)
        return 2

    if "--changed" in args:  # (tests/isolated.py's copy of the sources has no git: what differs, by the one it copied)
        with open(args[args.index("--changed") + 1]) as f:
            base, *files = f.read().split("\n")
        changed = {os.path.join(SRC, f) for f in files if f}
    else:
        base, changed = changed_files(base)
    if not changed:
        print("affected: nothing changed since %s" % base[:12])
        return 0
    everything = any(os.path.basename(f) == "CMakeLists.txt" or f.startswith(os.path.join(SRC, "cmake") + os.sep) for f in changed)

    tests = ctest_tests(build)
    programs = ninja_targets(build)
    needs = {}  # test -> the programs it runs
    data = {}  # test -> source files and folders it names
    suite_of = {}
    for name, cmd, drive in tests:
        progs, files = set(), set()
        for a in cmd:
            if a.startswith(build + os.sep) and os.path.relpath(a, build) in programs:
                progs.add(os.path.relpath(a, build))
            elif a.startswith(SRC + os.sep) and os.path.exists(a):
                files.add(a)
        if drive and len(cmd) > 2 and cmd[1].endswith("run.py"):
            suite = cmd[2]
            suite_of[name] = suite
            path = os.path.join(DRIVE, suite + ".py")
            files.add(path)
            try:
                text = open(path, errors="replace").read()
            except OSError:
                text = ""
            # (the build's programs the suite starts beside blit: the test language server, the agent...)
            progs |= {p for p in re.findall(r"[\"']([A-Za-z0-9_.+-]+)[\"']", text) if p in programs}
            # (the folders of tests/ it names: "stm32/", "images")
            for d in os.listdir(os.path.join(SRC, "tests")):
                full = os.path.join(SRC, "tests", d)
                if d != "drive" and os.path.isdir(full) and re.search(r"[\"'/]%s[\"'/]" % re.escape(d), text):
                    files.add(full)
        # (what these read is not on their command lines)
        files |= {os.path.join(SRC, f) for f in READS.get(name, ())}
        needs[name], data[name] = progs, files

    inputs = inputs_of(build, set().union(*needs.values()))
    touched_programs = {p for p, files in inputs.items() if files & changed}

    chosen, why = [], {}
    for name, cmd, drive in tests:
        reason = None
        if everything:
            reason = "the build changed"
        elif any(f in changed or any(c.startswith(f + os.sep) for c in changed) for f in data[name]):
            reason = "its script or data changed"
        elif drive and changed & DRIVE_COMMON:
            reason = "drive.py or run.py changed"
        else:
            hit = needs[name] & touched_programs
            if hit and (not drive or hit - {"blit"}):
                reason = "%s changed" % ", ".join(sorted(hit))
            elif hit and (all_drive or named_after(suite_of.get(name, ""), changed & inputs.get("blit", set()))):
                reason = "blit changed" + ("" if all_drive else ", in a file named after it")
        if reason:
            chosen.append(name)
            why[name] = reason

    others = [n for n, _, d in tests if d and n not in why and "blit" in needs.get(n, ()) and "blit" in touched_programs]
    build_targets = sorted(set().union(*(needs[n] for n in chosen))) if chosen else []
    print("affected: %d files changed since %s" % (len(changed), base[:12]))
    for n in chosen:
        print("  %-28s %s" % (n, why[n]))
    if others:
        print("  (blit changed: %d more driven suites run it, not named after a changed file: --all-drive runs them)" % len(others))
    if not chosen:
        print("affected: no test touched")
        return 0
    if listing:
        print("would build: %s" % " ".join(build_targets))
        return 0
    if build_targets:
        r = subprocess.run(["cmake", "--build", build, "--target"] + build_targets)
        if r.returncode:
            return r.returncode
    regex = "^(%s)$" % "|".join(re.escape(n) for n in chosen)
    return subprocess.run(["ctest", "--test-dir", build, "-R", regex, "-j", jobs, "--output-on-failure"] + extra).returncode


if __name__ == "__main__":
    sys.exit(main(sys.argv))
