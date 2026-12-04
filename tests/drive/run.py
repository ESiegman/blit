#!/usr/bin/env python3
"""Runs a driven suite: tests/drive/run.py SUITE path/to/blit [--print] [-k TEXT] [--repeat N]

Each test_ function of tests/drive/SUITE.py, in the order written, each with a
folder and blits of its own (drive.Test). --print shows what each check got
instead of checking it; -k runs only the tests whose names have TEXT in them;
--repeat runs the suite N times (a flake shows itself). Exit 0 when all
passed, 1 when any failed, 77 when every test was skipped.
"""

import importlib.util
import os
import sys
import time
import traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402

# What the tests start fetches nothing: a debugger told of a debuginfod
# server (Arch's login profile sets DEBUGINFOD_URLS) downloads the C
# library's debug information, which puts its own frames in the stacks the
# debug suite checks, and waits on the network.
os.environ.pop("DEBUGINFOD_URLS", None)


def main(argv):
    if len(argv) < 3:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    suite, binary = argv[1], os.path.abspath(argv[2])
    printing = "--print" in argv
    only = argv[argv.index("-k") + 1] if "-k" in argv else None
    repeat = int(argv[argv.index("--repeat") + 1]) if "--repeat" in argv else 1
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), suite + ".py")
    spec = importlib.util.spec_from_file_location("suite_" + suite, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    tests = sorted(
        ((name, f) for name, f in vars(mod).items() if name.startswith("test_") and callable(f)),
        key=lambda nf: nf[1].__code__.co_firstlineno,
    )
    if only:
        tests = [(n, f) for n, f in tests if only in n]
    failed = ran = skipped = 0
    for round_ in range(repeat):
        for name, f in tests:
            t = drive.Test(suite, name[5:], binary, printing)
            start = time.time()
            try:
                f(t)
                ran += 1
            except drive.Skip as e:
                skipped += 1
                print("SKIP: %s: %s" % (t.name, e))
            except Exception:
                t.failures.append(("raised", "no exception", traceback.format_exc().strip().replace("\n", "\n    ")))
                ran += 1
            finally:
                t.end()
            if t.failures:
                failed += 1
                print(t.report())
            elapsed = time.time() - start
            if elapsed > 60:
                print("(slow: %s took %.0f s)" % (t.name, elapsed))
            t.remove()
    if printing:
        return 0
    if failed:
        print("%s: %d of %d failed" % (suite, failed, ran))
        return 1
    if ran == 0 and skipped:
        return 77
    print("%s: all passed" % suite)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
