#!/usr/bin/env python3
"""Runs a driven suite: tests/drive/run.py SUITE path/to/blit [--print] [-k TEXT] [--repeat N] [--part K/N]

Each test_ function of tests/drive/SUITE.py, in the order written, each with a
folder and blits of its own (drive.Test). --print shows what each check got
instead of checking it; -k runs only the tests whose names have TEXT in them;
--repeat runs the suite N times (a flake shows itself). --part K/N runs part K
of N: every Nth test from the Kth, and in every part a test marked
@drive.split, on its share of what it goes through (t.part). The N parts
together are the whole suite, so a long one can run as N tests at once
(CMakeLists.txt's blit_drive_test(SUITE PARTS N)). Exit 0 when all passed, 1
when any failed, 77 when every test was skipped. BLIT_DRIVE_ONLY
("suite:case,suite:case", from .github/ci/ctest.py when it runs again the
cases that failed) runs only the cases it names of this suite, where it
names any.
"""

import importlib.util
import os
import signal
import sys
import time
import traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(1, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import drive  # noqa: E402
import testhome  # noqa: E402

# What the tests start fetches nothing: a debugger told of a debuginfod
# server (Arch's login profile sets DEBUGINFOD_URLS) downloads the C
# library's debug information, which puts its own frames in the stacks the
# debug suite checks, and waits on the network.
os.environ.pop("DEBUGINFOD_URLS", None)


def _timed_out(signum, frame):
    raise drive.TimedOut()


def main(argv):
    if len(argv) < 3:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    testhome.ensure(argv)
    suite, binary = argv[1], os.path.abspath(argv[2])
    printing = "--print" in argv
    only = argv[argv.index("-k") + 1] if "-k" in argv else None
    repeat = int(argv[argv.index("--repeat") + 1]) if "--repeat" in argv else 1
    part = tuple(int(x) for x in argv[argv.index("--part") + 1].split("/")) if "--part" in argv else (1, 1)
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
    whole = [nf for nf in tests if not getattr(nf[1], "split", False)]
    tests = [nf for nf in tests if getattr(nf[1], "split", False) or whole.index(nf) % part[1] == part[0] - 1]
    # (after the part is chosen: the part's own cases that failed, or all
    # of it where none of them are named, as when it crashed)
    named = [x.split(":", 1)[1] for x in os.environ.get("BLIT_DRIVE_ONLY", "").split(",") if x.startswith(suite + ":")]
    tests = [nf for nf in tests if nf[0][5:] in named] or tests
    failed = ran = skipped = 0
    # (a test that runs past drive.TEST_TIMEOUT fails, and the suite goes on)
    limit = drive.TEST_TIMEOUT if hasattr(signal, "SIGALRM") and not printing else 0
    if limit:
        signal.signal(signal.SIGALRM, _timed_out)
    for round_ in range(repeat):
        for name, f in tests:
            t = drive.Test(suite, name[5:], binary, printing, part)
            start = time.time()
            try:
                if limit:
                    signal.setitimer(signal.ITIMER_REAL, limit)
                f(t)
                ran += 1
            except drive.Skip as e:
                skipped += 1
                print("SKIP: %s: %s" % (t.name, e))
            except drive.TimedOut:
                t.failures.append(("ran to its end", "within %.0f s (BLIT_DRIVE_TEST_TIMEOUT)" % limit, "still running: stopped, at\n    " + traceback.format_exc().strip().replace("\n", "\n    ")))
                ran += 1
            except Exception:
                t.failures.append(("raised", "no exception", traceback.format_exc().strip().replace("\n", "\n    ")))
                ran += 1
            finally:
                if limit:
                    signal.setitimer(signal.ITIMER_REAL, 0)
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
