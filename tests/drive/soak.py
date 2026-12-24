"""A soak test's short run (soaking.py has the work, the judge and the long
run): a blit that edits, searches, builds, and opens and closes terminals and
tabs, round after round, holds on to nothing; and leaks planted in it, one
of each kind, are found.
"""

import random

import soaking

ROUNDS = 40


def series(heap=lambda k: 0, own=lambda k: 0, files=lambda k: 0, threads=lambda k: 0, frame=lambda k: 0, rounds=400):
    """A run made up: what each measure does over it, added to a usual one with its usual noise."""
    r = random.Random(7)
    return [
        {
            "round": k + 1,
            "seconds": k * 2.0,
            "heap": 60e6 + r.uniform(-1e5, 1e5) + heap(k),
            "own": 200e6 + r.uniform(-2e6, 2e6) + own(k),
            "files": 40 + r.choice((0, 0, 0, 1)) + files(k),
            "threads": 30 + r.choice((0, 0, 0, 1)) + threads(k),
            "frame": 800 + r.uniform(-60, 60) + frame(k),
        }
        for k in range(rounds)
    ]


def named(found):
    return [f.split(" grew")[0] for f in found]


def test_the_judge(t):
    judge = lambda **kw: named(soaking.judge(series(**kw)))
    t.check("nothing but noise", judge(), [])
    t.check("a little allocated each round", judge(heap=lambda k: 32768 * k), ["memory allocated"])
    t.check("a file left open now and then", judge(files=lambda k: k // 25), ["open files"])
    t.check("a thread now and then", judge(threads=lambda k: k // 40), ["threads"])
    t.check("memory that is not malloc's", judge(own=lambda k: 80000 * k), ["own memory"])
    t.check("frames slower and slower", judge(frame=lambda k: 4 * k), ["a frame's CPU time"])
    t.check("two at once", judge(files=lambda k: k // 5, heap=lambda k: 30000 * k), ["memory allocated", "open files"])
    t.check("too little to be a leak", judge(heap=lambda k: 4096 * k), [])
    t.check("unless told to look closer", named(soaking.judge(series(heap=lambda k: 4096 * k), {"heap": 500000})), ["memory allocated"])
    t.check("a cache that fills and stops", judge(heap=lambda k: 9e6 * (1 - 0.98**k)), [])
    t.check("one step up, halfway", judge(heap=lambda k: 9e6 * (k > 200), files=lambda k: 9 * (k > 200)), [])
    t.check("up and down again", judge(heap=lambda k: 9e6 * ((k // 50) % 2)), [])
    t.check("growth while it warms up only", judge(heap=lambda k: 100000 * min(k, 90)), [])
    t.check("the growth, and its rate", soaking.judge(series(heap=lambda k: 102400 * k))[0].startswith("memory allocated grew steadily: 19."), True)
    t.check("a run too short to say", soaking.judge(series(rounds=20)), ["too short to judge: 20 rounds, of 32 at least"])


def run(t, least=None, **kw):
    """What a run found. What of it is a sanitizer's (it keeps what was freed
    for a while, and takes its own time over a frame) is left out."""
    s = soaking.Soak(t, **kw)
    for _ in range(ROUNDS):
        s.sample()
    found = soaking.judge(s.samples, least)
    print(soaking.table(s.samples, found))
    return [f for f in found if not t.sanitized or named([f])[0] not in ("own memory", "a frame's CPU time")]


def test_a_day_of_work_leaves_nothing_behind(t):
    t.check("nothing grew", run(t), [])


def test_leaks_planted_are_found(t):
    # (Files edited alone: the rest of a round fills caches, for which a run
    # as short as this one has to be told less closely.)
    least = {"heap": 0.5 * soaking.MB, "own": 1000 * soaking.MB}
    found = run(t, least, only=["edit"], plant=["heap 65536", "files 1", "threads 1", "frames 100"])
    want = ["memory allocated", "open files", "threads"] + ([] if t.sanitized else ["a frame's CPU time"])
    t.check("64 KB, a file and a thread kept, and 0.1 ms more a frame, each round", named(found), want)
