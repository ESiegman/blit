#!/usr/bin/env python3
"""Which machine runs a tests run's jobs: .github/ci/pick.py mac|arch (or --test: itself)

Prints "self" (the owner's machine with that label, .github/ci/runner.sh) or
"hosted" (GitHub's own). Idle: self. Busy with one run, and no other waits:
this one waits for it, WAIT at most, since a run there is done in about 10
minutes and one of GitHub's in 30 or more. Others waiting already, or it is
offline, or cannot be asked: hosted. It waits here, in a job of GitHub's, and
not in the machine's own queue: a job queued for a machine that has gone to
sleep would stay there for a day.

A push to main is GitHub's always: what was merged passed as the pull
request a moment before, and the next pull request would wait for it here.
Its build also leaves the compiler cache that pull requests start from on
GitHub's machines.

The tests workflow's jobs "mac machine" and "arch machine" run this, with
RUNNERS_TOKEN (may list the runners), GH_TOKEN (may list the runs), OWN
("true" but for a fork's pull request) and OFF (the variable RUNNERS_OFF).
"""

import json
import os
import subprocess
import sys
import time

WAIT = 15 * 60
LOOK = 10  # seconds between looks
CALM = 3   # looks in a row that find it idle, once it was busy: between two jobs of one run it is idle for some 10 seconds


def api(path, token):
    out = subprocess.run(["gh", "api", path], env=dict(os.environ, GH_TOKEN=token), check=True, stdout=subprocess.PIPE, timeout=60).stdout
    return json.loads(out)


def state(runners, label):
    """"idle", "busy" or "offline": the machine with this label, of GitHub's list."""
    mine = [r for r in runners if r["status"] == "online" and label in [l["name"] for l in r["labels"]]]
    return "offline" if not mine else "idle" if any(not r["busy"] for r in mine) else "busy"


def waiting(runs, me, job):
    """Of runs {id: its jobs}, those before run `me` whose job of this name, this script's, still waits."""
    return [i for i, jobs in runs.items() if i < me and any(j["name"] == job and j["status"] != "completed" for j in jobs)]


def pick(look, others, wait=WAIT, clock=time.monotonic, sleep=time.sleep):
    """look() is the machine's state now, others() how many runs wait already. (choice, why)"""
    now = look()
    if now != "busy":
        return ("self", "idle") if now == "idle" else ("hosted", now)
    if n := others():
        return "hosted", "busy, and %d waiting for it already" % n
    print("busy with another run: waiting for it, %d minutes at most" % (wait // 60), file=sys.stderr, flush=True)
    end, calm = clock() + wait, 0
    while clock() < end:
        sleep(LOOK)
        now = look()
        if now == "offline":
            return "hosted", "it went offline"
        calm = calm + 1 if now == "idle" else 0
        if calm == CALM:
            return "self", "idle again"
    return "hosted", "still busy after %d minutes" % (wait // 60)


def test():
    def run(states, others=0):
        at = [0.0]
        seen = iter(states)
        last = [""]

        def look():
            last[0] = next(seen, last[0])
            return last[0]

        def sleep(s):
            at[0] += s
        choice, _ = pick(look, lambda: others, 600, lambda: at[0], sleep)
        return choice, at[0]

    def r(label, status, busy):
        return {"status": status, "busy": busy, "labels": [{"name": "self-hosted"}, {"name": label}]}
    two = [r("mac", "online", True), r("arch", "offline", False)]
    job = {1: [{"name": "mac machine", "status": "in_progress"}], 2: [{"name": "mac machine", "status": "completed"}], 9: [{"name": "mac machine", "status": "in_progress"}]}
    for what, got, want in (
        ("idle", run(["idle"]), ("self", 0)),
        ("offline", run(["offline"]), ("hosted", 0)),
        ("busy, another waiting", run(["busy"], 1), ("hosted", 0)),
        ("busy, then done", run(["busy", "busy", "idle"]), ("self", 40)),
        ("idle between two jobs", run(["busy", "idle", "busy", "idle"]), ("self", 50)),
        ("goes to sleep", run(["busy", "busy", "offline"]), ("hosted", 20)),
        ("busy for good", run(["busy"]), ("hosted", 600)),
        ("states", [state(two, "mac"), state(two, "arch"), state([r("mac", "online", False)], "mac"), state([], "mac")], ["busy", "offline", "idle", "offline"]),
        ("waiting before this one", waiting(job, 5, "mac machine"), [1]),
        ("waiting for the other machine", waiting(job, 5, "arch machine"), []),
    ):
        if got != want:
            print("pick.py: %s: expected %r, got %r" % (what, want, got), file=sys.stderr)
            return 1
    print("pick.py: as it should")
    return 0


def main(argv):
    if argv[1] == "--test":
        return test()
    label = argv[1]
    off = os.environ.get("OFF", "").split()
    repo, token = os.environ.get("GITHUB_REPOSITORY", ""), os.environ.get("RUNNERS_TOKEN", "")

    def others():
        me = int(os.environ["GITHUB_RUN_ID"])
        own = os.environ["GH_TOKEN"]
        runs = api("repos/%s/actions/workflows/tests.yml/runs?status=in_progress&per_page=50" % repo, own)["workflow_runs"]
        return len(waiting({r["id"]: api("repos/%s/actions/runs/%d/jobs?per_page=100" % (repo, r["id"]), own)["jobs"] for r in runs if r["id"] < me}, me, label + " machine"))

    if os.environ.get("GITHUB_EVENT_NAME") == "push":
        choice, why = "hosted", "main's own run: the machine is the pull requests'"
    elif label in off or "all" in off:
        choice, why = "hosted", "turned off by hand (RUNNERS_OFF)"
    elif os.environ.get("OWN") != "true" or not token:
        choice, why = "hosted", "not a run of this repository's own"
    else:
        try:
            choice, why = pick(lambda: state(api("repos/%s/actions/runners?per_page=100" % repo, token)["runners"], label), others)
        except (subprocess.SubprocessError, ValueError, KeyError) as e:
            print("::warning title=Runners::could not ask about %s (%s): GitHub's machines run the jobs" % (label, type(e).__name__), file=sys.stderr)
            choice, why = "hosted", "could not be asked"
    print("%s: %s (%s)" % (label, choice, why), file=sys.stderr)
    print(choice)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
