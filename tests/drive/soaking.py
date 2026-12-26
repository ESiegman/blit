#!/usr/bin/env python3
"""A soak test: one blit used for minutes or hours, and what it holds on to.

    python3 tests/drive/soaking.py path/to/blit --hours 5 --out DIR
    python3 tests/drive/soaking.py path/to/blit --minutes 10 --only edit,build
    python3 tests/drive/soaking.py --judge DIR/soak.csv

The same round of work is done over and over, as a person's day would have it
(ROUND below): files edited, undone and saved, a language server told of each
change; text and names searched for; a project built, every third time with
an error; a terminal opened and closed; tabs and splits opened and
closed. Each round is checked (the file on disk, the lines found, the
build's result), so a session that has stopped doing its work fails too. A
round ends where it began, with one file open and nothing under way, and
there blit says what it uses (the script verb `usage`, src/app/appsoak.cpp):
the memory allocated and not freed, its own memory resident, its open files,
its threads, and the CPU time a frame takes.

Steady growth in any of them fails the run (grew, below). DIR gets every
sample (soak.csv) and a table of what came of each (soak.md). --plant
"heap 4096" plants a leak of that much a round, to see it found (`plant`,
appsoak.cpp); --only does some of the work alone, to find which part of it
one is in. tests/drive/soak.py has the short run ctest makes; the nightly
workflow has the long one. The standard library only, and Python 3.9.
"""

import argparse
import csv
import ctypes
import os
import random
import re
import statistics
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(1, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import drive  # noqa: E402
import testhome  # noqa: E402

# ---------------------------------------------------------------- the judge

MB = 1 << 20


class Measure:
    """One thing sampled: what it is called, its unit (what a unit is of the
    number blit gives), and the growth over a run that is too small to count:
    `least`, or `share` of what it was."""

    def __init__(self, key, name, unit, per, least, share=0.0):
        self.key, self.name, self.unit, self.per, self.least, self.share = key, name, unit, per, least, share

    def say(self, v):
        v /= self.per
        return ("%.0f" % v if self.unit == "" else "%.2f %s" % (v, self.unit)).strip()


# (heap: what blit keeps up to a limit, such as the layout's undo steps, the
# jumps, words drawn as pictures and SQLite's pages, takes some hundred rounds
# to get there and comes to about 3 MB; over the hours of a long run a leak
# passes that at 0.5 KB a round. own: the allocator keeps pages it may want
# again (few: held_only) and its arenas fill unevenly, so only growth well over
# that is told; it is there for memory that is not malloc's, such as mappings
# and the GPU driver's. frame: a busy machine draws one up to twice as slowly, its caches
# shared, so half as much again and half a millisecond at least.)
MEASURES = [
    Measure("heap", "memory allocated", "MB", MB, 4 * MB),
    Measure("own", "own memory", "MB", MB, 12 * MB),
    Measure("files", "open files", "", 1, 3),
    Measure("threads", "threads", "", 1, 3),
    Measure("frame", "a frame's CPU time", "ms", 1000, 500, share=0.5),
]
WARM = 0.25  # (the share of a run at its start not looked at: caches fill, tables get their size)
BINS = 12
ROUNDS_LEAST = 32  # (the fewest a run can be judged by: two in each bin once warm)


def binned(values):
    """The run once warm, in BINS stretches: the median of each, so that no
    one round (a timer that fell due in it) moves it."""
    v = values[int(len(values) * WARM):]
    return [statistics.median(v[len(v) * i // BINS : len(v) * (i + 1) // BINS]) for i in range(BINS)]


def grew(m, values, least=None):
    """The growth from a run's first third (once warm) to its last if it is
    steady, else None. Steady: nearly every stretch is above those before it
    (Kendall's tau 0.7 or more: one step up gives 0.55 at most), and it had
    not levelled off (a cache filling does): a quarter of it or more came
    after the middle third."""
    b = binned(values)
    first, middle, last = (statistics.median(b[i : i + BINS // 3]) for i in range(0, BINS, BINS // 3))
    grown = last - first
    if grown < max(m.least if least is None else least, m.share * first):
        return None
    pairs = [(b[j] > b[i]) - (b[j] < b[i]) for i in range(BINS) for j in range(i + 1, BINS)]
    if sum(pairs) / len(pairs) < 0.7 or last - middle < grown / 4:
        return None
    return grown


def judge(samples, least=None):
    """What grew, a line each ([]: nothing), of samples as Soak.sample makes
    them. least: {a measure's key: the growth to tell of}, in place of its own."""
    if len(samples) < ROUNDS_LEAST:
        return ["too short to judge: %d rounds, of %d at least" % (len(samples), ROUNDS_LEAST)]
    out = []
    for m in MEASURES:
        values = [s[m.key] for s in samples]
        g = grew(m, values, (least or {}).get(m.key))
        if g is not None:
            rounds = len(samples) * (1 - WARM) * 2 / 3  # (from the first third's middle to the last's)
            hours = (samples[-1]["seconds"] - samples[0]["seconds"]) * (1 - WARM) * 2 / 3 / 3600
            rate = "%.1f KB" % (g / rounds / 1024) if m.unit == "MB" else "%.3f%s" % (g / rounds / m.per, m.unit and " " + m.unit)
            out.append("%s grew steadily: %s more over %d rounds (%s a round, %s an hour)" % (m.name, m.say(g), rounds, rate, m.say(g / hours) if hours > 0 else "?"))
    return out


def table(samples, found):
    """A run as Markdown: each measure when warm, at the end and at its most."""
    took = samples[-1]["seconds"] - samples[0]["seconds"] if samples else 0
    out = ["## Soak test: %d rounds in %.0f minutes" % (len(samples), took / 60), ""]
    if len(samples) >= ROUNDS_LEAST:
        out += ["| | once warm | at the end | at most |", "|---|---:|---:|---:|"]
        for m in MEASURES:
            v = [s[m.key] for s in samples]
            b = binned(v)
            out.append("| %s | %s | %s | %s |" % (m.name, m.say(b[0]), m.say(b[-1]), m.say(max(v))))
        out.append("")
    out += ["- **%s**" % f for f in found] or ["Nothing grew steadily."]
    return "\n".join(out) + "\n"


def read_csv(path):
    with open(path, newline="") as f:
        return [{k: float(v) for k, v in row.items()} for row in csv.DictReader(f)]


# ---------------------------------------------------------------- the work

FILES = 12
LINES = 200
# (Files of C++ and of Markdown; a build that prints a line for each file and,
# when the file `broken` is there, a compiler's error; no compiler needed.)
MAKE = """all:
\t@for f in *.cpp; do echo "compiling $$f"; done
\t@if [ -e broken ]; then echo "part03.cpp:7:5: error: 'missing' was not declared in this scope"; exit 1; fi
\t@echo built
"""
INIT = """blit.opt.git.enabled = false
blit.opt.editor.restore = false
blit.opt.lsp.servers.ruff = { enabled = false }
blit.opt.lsp.servers.soak = { command = { "%s", "--name", "soak" }, languages = { "cpp" }, roots = { "Makefile" } }
blit.opt.lsp.servers.clangd = { enabled = false }
"""


class Broken(Exception):
    """A round that did not do what it should have."""


def held_only():
    """The environment of a blit whose own memory is what it holds. On Linux
    two things add to it that blit asks nothing for, by some 20 MB over a run
    and only in some runs. glibc gives a thread's freed memory back once there
    is enough of it, and what is enough rises to twice the largest block freed
    so far, up to 64 MB: it is given back from 128 KB on instead. And where
    pages of 2 MB are always on (/sys/kernel/mm/transparent_hugepage/enabled;
    Arch's default), the kernel makes one of a stretch of small ones when it
    likes, with all that was set aside there and never touched: not for this
    process and those it starts."""
    if sys.platform != "linux":
        return {}
    ctypes.CDLL(None).prctl(41, *map(ctypes.c_ulong, (1, 0, 0, 0)))  # (PR_SET_THP_DISABLE)
    return {"MALLOC_TRIM_THRESHOLD_": "131072"}


class Soak:
    """A blit at work on a project of its own (in the test t's folder)."""

    def __init__(self, t, only=None, plant=(), seed=1):
        self.t = t
        self.only = [a for a in ROUND if not only or a.__name__ in only]
        self.plant = plant
        self.random = random.Random(seed)
        self.samples = []
        self.round = 0
        self.dir = t.path("project")
        for i in range(FILES):
            t.write("project/part%02d.cpp" % i, "".join("int part%02d_%03d() { return %d; }  // was 1000\n" % (i, k, k) for k in range(1, LINES + 1)))
        t.write("project/notes.md", "# Notes\n\n" + "".join("- point %d, **bold** and `code`\n" % k for k in range(60)))
        t.write("project/README.md", "A project worked on for hours.\n")
        t.write("project/Makefile", MAKE)
        t.init(INIT % os.path.join(os.path.dirname(t.binary), "blit_fakelsp"))
        self.blit = t.blit(self.dir + "/README.md", cwd=self.dir, env={"BLIT_TERM_SHELL": "exec env PS1='$ ' %s -i" % ("/bin/dash" if t.mac else "/bin/sh"), "BLIT_SNAPSHOT_MS": "250", **held_only()})  # (its unsaved text written as it works, not an hour later as in the other suites)
        self.start = time.time()
        self("workdir:%s;frame;settle" % self.dir)

    def __call__(self, script):
        """The script's lines. A wait that ran out, or a verb that says it could not, is a failure."""
        out = self.blit(script)
        del self.blit.transcript[:-60]  # (hours of it are not kept)
        for l in out:
            if re.match(r"(\w+wait|settle|termlast|termend|command|plant)\b.*(: (still|no|not|nothing|the last row))", l):
                raise Broken("%r: %s" % (script[:200], l))
        return out

    def expect(self, what, got, want):
        if want not in got:
            raise Broken("%s: expected %r in %r" % (what, want, got[-600:]))

    # What a round is made of. Each leaves the project the size it was.

    def edit(self):
        """Two files changed, one of the changes undone and done again, saved, closed."""
        for name in self.random.sample(range(FILES), 2):
            line, number = self.random.randint(1, LINES), self.random.randint(1000, 9999)
            path = "%s/part%02d.cpp" % (self.dir, name)
            self("open:%s;frame;vim:%dG$ciw%d<Esc>;frame;vim:%dGoint extra<Esc>;frame;vim:u;frame;vim:<C-r>;vim:u;lspwait" % (path, line, number, self.random.randint(1, LINES)))
            self("save;settle")
            with open(path) as f:
                lines = f.read().splitlines()
            self.expect("%s, line %d, saved" % (path, line), lines[line - 1], "// was %d" % number)
            self.expect("its lines", str(len(lines)), str(LINES))
            self("command:Close the tab;frame")

    def search(self):
        """Text in files, a file by its name, a word in the file."""
        name, line = self.random.randrange(FILES), self.random.randint(1, LINES)
        word = "part%02d_%03d" % (name, line)
        found = self("key:cmd+shift+F;text:%s;findwait;frame;finddump" % word)
        self.expect("searching for %s" % word, found[-1] if found else "", "1 of 1 : >part%02d.cpp:%d:" % (name, line))
        self("key:Return;frame;settle;vim:/return<CR>;frame;command:Close the tab;frame")
        found = self("key:cmd+P;text:part%02d;findwait;frame;finddump" % name)
        self.expect("finding part%02d.cpp" % name, found[-1] if found else "", ">part%02d.cpp" % name)
        self("key:Return;frame;settle;command:Close the tab;frame")

    def build(self):
        """The project built: every third time with an error, listed as a problem."""
        broken = self.round % 3 == 0
        flag = os.path.join(self.dir, "broken")
        if broken:
            open(flag, "w").close()
        elif os.path.exists(flag):
            os.remove(flag)
        out = "\n".join(self("buildrun:make;buildwait;frame;problemsdump;settle"))
        self.expect("a build with%s error" % (" an" if broken else " no"), out, "'missing' was not declared" if broken else "")
        if not broken and "not declared" in out:
            raise Broken("a clean build still has the last one's problem: %r" % out[-600:])

    def terminal(self):
        """A terminal opened, a command's output longer than its screen, and its shell's end, which closes it."""
        self("term;frame;termwait:$")
        self("text:seq 300 && echo do''ne;key:Return;termwait:done;termlast:$;frame;text:exit;key:Return;termend;frame;settle")

    def tabs(self):
        """Every file open at once, a split and its end, then the tabs closed."""
        for i in range(FILES):
            self("open:%s/part%02d.cpp;frame" % (self.dir, i))
        self("open:%s/notes.md;frame;command:Split to the right;frame;text:part03;findwait;key:Return;frame;settle;command:Close the split;frame;settle" % self.dir)
        while len(self.labels()) > 1:
            self("command:Close the tab;frame")

    def labels(self):
        """The tabs open, but the build's output, which keeps its tab for the next build."""
        return [t["label"] for p in self.blit.state()["panes"] for t in p["tabs"] if t["label"] != "make"]

    def sample(self):
        """One round done, and what blit uses at its end."""
        self.round += 1
        for activity in self.only:
            activity(self)
        for leak in self.plant:
            self("plant:" + leak)
        self("frame;settle;lspwait;snapwait;settle")
        if self.labels() != ["README.md"]:
            raise Broken("a round should end with README.md alone open, not %r" % self.labels())
        said = [l for l in self("usage") if l.startswith("usage ")]
        words = said[-1].split()[1:]
        s = {"round": self.round, "seconds": round(time.time() - self.start, 2)}
        s.update({k: float(v) for k, v in zip(words[::2], words[1::2])})
        self.samples.append(s)
        return s


ROUND = [Soak.edit, Soak.search, Soak.build, Soak.terminal, Soak.tabs]


def main(argv):
    p = argparse.ArgumentParser(prog="soaking.py", description="One blit used for hours, and what it holds on to.")
    p.add_argument("blit", nargs="?", help="the blit to run (a Debug build's)")
    p.add_argument("--hours", type=float, default=0)
    p.add_argument("--minutes", type=float, default=0)
    p.add_argument("--rounds", type=int, default=0, help="stop after so many")
    p.add_argument("--only", default="", help="some of: " + ",".join(a.__name__ for a in ROUND))
    p.add_argument("--plant", action="append", default=[], help='a leak each round: "heap BYTES", "files N", "threads N", "frames US"')
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--out", default="", help="a folder for soak.csv and soak.md")
    p.add_argument("--judge", metavar="CSV", help="judge a run kept before")
    a = p.parse_args(argv[1:])
    if a.judge:
        samples = read_csv(a.judge)
        found = judge(samples)
        print(table(samples, found))
        return 1 if found else 0
    if not a.blit or not (a.hours or a.minutes or a.rounds):
        p.error("a blit, and one of --hours, --minutes and --rounds")
    only = [x for x in a.only.split(",") if x]
    if set(only) - {f.__name__ for f in ROUND}:
        p.error("--only: some of " + ",".join(f.__name__ for f in ROUND))
    testhome.ensure(argv)
    out = os.path.abspath(a.out) if a.out else ""
    if out:
        os.makedirs(out, exist_ok=True)
    limit = (a.hours * 60 + a.minutes) * 60 or float("inf")
    t = drive.Test("soak", "long", os.path.abspath(a.blit), False)
    samples, failed = [], ""
    kept = open(os.path.join(out, "soak.csv"), "w", newline="") if out else None
    told = 0.0
    try:
        s = Soak(t, only, a.plant, a.seed)
        samples = s.samples
        rows = csv.DictWriter(kept, ["round", "seconds"] + [m.key for m in MEASURES] + ["resident"]) if kept else None
        if rows:
            rows.writeheader()
        while time.time() - s.start < limit and not (a.rounds and s.round >= a.rounds):
            now = s.sample()
            if rows:
                rows.writerow(now)
                kept.flush()  # (each as it comes: a run that is stopped leaves what it had)
            if time.time() - told > 60:
                told = time.time()
                print("round %d, %.0f min: %s" % (now["round"], now["seconds"] / 60, ", ".join("%s %s" % (m.key, m.say(now[m.key])) for m in MEASURES)), flush=True)
    except (Broken, drive.Failed) as e:
        failed = "round %d: %s" % (len(samples) + 1, e)
        print("\n".join(b.told() for b in t.blits), flush=True)
    finally:
        t.end()
        t.remove()
        if kept:
            kept.close()
    found = ([failed] if failed else []) + (judge(samples) if len(samples) >= ROUNDS_LEAST or not failed else [])
    said = table(samples, found)
    print(said)
    if out:
        with open(os.path.join(out, "soak.md"), "w") as f:
            f.write(said)
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
