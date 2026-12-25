#!/usr/bin/env python3
"""Holds the planner's prediction against a benchmark: sim.cpp converted to
each layout by blit's own edits, compiled with -O2 and run, its cache misses
counted by valgrind's cachegrind with lines of 64 and of 128 bytes, and each
element timed on this machine. By hand (it takes a minute, and valgrind):

    tests/testhome.py tests/datalayout/bench.py build-debug/blit_datalayout_test [c++]

(as the runner's account: docs/development.md)

Prints, for each loop and layout, the lines predicted, those cachegrind
counted and the nanoseconds, an element; ends with 1 where two layouts come
in another order than counted, or as far apart as they are not.
"""

import concurrent.futures
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
LOOPS = ("step", "total", "picked", "highest")
NAMES = ("As written", "Largest fields first", "Used fields first", "Used fields apart", "An array for each field")
GOES = {"highest": 2}  # (it takes one element in two)
HEADS = {"Now": 0, "Largest first": 1, "Used first": 2, "Used apart": 3, "Arrays": 4}  # the page's columns
COUNT = 40000  # elements: each array many times the cache below
TIMED = 1000000


def said(*argv, **env):
    return subprocess.run(argv, check=True, capture_output=True, text=True, env={**os.environ, **env})


def misses(program, loop, line, rounds):
    """The last level's data misses of a run, with a cache of 16 KB."""
    err = said("valgrind", "--tool=cachegrind", "--cache-sim=yes", "--cachegrind-out-file=/dev/null", "--D1=8192,8,%d" % line, "--LL=16384,8,%d" % line, program, str(COUNT), str(rounds), loop).stderr
    return int(re.search(r"LLd misses:\s+([\d,]+)", err).group(1).replace(",", ""))


def main():
    tool, compiler = os.path.abspath(sys.argv[1]), (sys.argv[2:] or ["c++"])[0]
    sources = [os.path.join(HERE, n) for n in ("particle.hpp", "sim.cpp")]
    obj = os.path.join(HERE, "sim-gcc.o")
    with tempfile.TemporaryDirectory() as t:
        programs, answers = {}, {}
        for kind, name in enumerate(NAMES):
            d = os.path.join(t, str(kind))
            os.mkdir(d)
            if kind:
                made = subprocess.run([tool, "--change", str(kind), obj, "Particle", d] + sources, capture_output=True, text=True)
                if "no such layout" in made.stdout:
                    continue
                if made.returncode:
                    sys.exit("%s: %s" % (name, made.stdout + made.stderr))
            else:
                said("cp", *sources, d)
            said("cp", os.path.join(HERE, "main.cpp"), d)
            said(compiler, "-std=c++20", "-O2", "-o", d + "/main", d + "/main.cpp", d + "/sim.cpp")
            programs[name] = d + "/main"
            answers[name] = said(d + "/main").stdout
        if len(set(answers.values())) != 1:
            sys.exit("the layouts do not work out the same: %s" % answers)
        predicted = {}
        for line in (64, 128):
            head = None
            for row in said(tool, "--page", obj, "Particle", str(line), *sources).stdout.splitlines():
                cells = [c.strip(" *") for c in row.split("|")[1:-1]]
                if cells[:1] == ["Loop"]:
                    head = [NAMES[HEADS[c]] for c in cells[1:]]
                m = re.match(r"\[(\w+)\(\)", cells[0]) if cells and head else None
                if m:
                    for name, n in zip(head, cells[1:]):
                        predicted[line, m[1], name] = float(n.replace(",", "")) / 1000
        with concurrent.futures.ThreadPoolExecutor(3) as pool:
            jobs = {(line, loop, name): [pool.submit(misses, p, loop, line, r) for r in (1, 5)] for line in (64, 128) for loop in LOOPS for name, p in programs.items()}
            counted = {k: (b.result() - a.result()) / 4 / COUNT * GOES.get(k[1], 1) for k, (a, b) in jobs.items()}
        took = {(loop, name): min(float(said(p, str(TIMED), "10", loop, TIMED="1").stdout) for _ in range(3)) for loop in LOOPS for name, p in programs.items()}
        wrong = 0
        for line in (64, 128):
            for loop in LOOPS:
                for name in programs:
                    k = (line, loop, name)
                    print("%3d  %-8s %-24s predicted %.3f  counted %.3f%s" % (*k, predicted[k], counted[k], "  %6.2f ns" % took[loop, name] if line == 64 else ""))
                for a in programs:
                    for b in programs:
                        p, c = predicted[line, loop, a] - predicted[line, loop, b], counted[line, loop, a] - counted[line, loop, b]
                        if p < -0.02 and c > -0.01 or abs(p - c) > 0.15:
                            wrong += 1
                            print("     not so: %s and %s" % (a, b))
        print("The order is the one counted, for lines of 64 and of 128 bytes" if not wrong else "%d pairs are in another order" % wrong)
        return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main())
