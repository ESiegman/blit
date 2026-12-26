#!/usr/bin/env python3
"""Stops what a job left running on the owner's machine: .github/ci/leftovers.py DIR... (or --test: itself)

A job that is cancelled ends in the middle: a program it started in the
background, or a test's in a session of its own, runs on, and the machine is
not thrown away after the job as GitHub's are. The last step of a job, which
runs for a cancelled one too, stops the programs of this account whose
current folder is in one of DIR (the job's sources, its temporary files), but
for this one and those it was started by, and removes the containers with the
label blit-ci. The same account's tests started by hand (tests/isolated.py)
are in other folders, and run on. The standard library only.
"""

import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time

# Other programs' too: never a job's own.
SHARED = ("/", "/tmp", "/private/tmp", "/var/tmp", "/private/var/tmp")


def said(*command):
    return subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, universal_newlines=True, errors="replace").stdout


def folders(text):
    """{pid: current folder}, of `lsof -Fpn`'s output."""
    out, pid = {}, 0
    for line in text.splitlines():
        if line[:1] == "p":
            pid = int(line[1:])
        elif line[:1] == "n" and pid:
            out[pid] = line[1:]
    return out


def parents(text):
    """{pid: its parent}, of `ps -o pid=,ppid=`'s output."""
    return {int(p): int(q) for p, q in (line.split() for line in text.splitlines() if line.strip())}


def inside(path, dirs):
    return any(path == d or path.startswith(d + "/") for d in dirs)


def chosen(cwd, parent, dirs, me):
    """The pids to stop: those in one of dirs, but for me and what started me."""
    own = set()
    while me and me not in own:
        own.add(me)
        me = parent.get(me, 0)
    return sorted(p for p, d in cwd.items() if p not in own and inside(d, dirs))


def running():
    """{pid: current folder} of this account's programs."""
    if os.path.isdir("/proc/self"):
        out = {}
        for p in os.listdir("/proc"):
            try:
                if p.isdigit() and os.stat("/proc/" + p).st_uid == os.getuid():
                    out[int(p)] = os.readlink("/proc/%s/cwd" % p)
            except OSError:
                pass  # (ended meanwhile, or not to be looked at)
        return out
    return folders(said("lsof", "-a", "-u", str(os.getuid()), "-d", "cwd", "-n", "-P", "-Fpn"))


def stop(dirs):
    """Stops them, asked first and then made to. What each was, a line each."""
    dirs = [d for d in (os.path.realpath(d) for d in dirs if d) if d not in SHARED]
    out = []
    for sig in (signal.SIGTERM, signal.SIGKILL):
        pids = chosen(running(), parents(said("ps", "-A", "-o", "pid=,ppid=")), dirs, os.getpid())
        for p in pids:
            what = said("ps", "-o", "command=", "-p", str(p)).strip()
            try:
                os.kill(p, sig)
            except OSError:
                continue
            out.append("%s %d: %s" % ("stopped" if sig == signal.SIGTERM else "killed", p, what[:120]))
        if not pids:
            break
        time.sleep(2)
    return out


def containers():
    if not shutil.which("docker"):
        return []
    ids = said("docker", "ps", "-aq", "--filter", "label=blit-ci").split()
    if ids:
        said("docker", "rm", "-f", *ids)
    return ["removed the container " + i for i in ids]


def test():
    cwd = folders("p10\nfcwd\nn/w/src\np11\nfcwd\nn/w/src/a b\np12\nfcwd\nn/w/srcs\np13\nfcwd\nn/home/x\np14\nfcwd\nn/w/src\n")
    parent = parents("   10     1\n   11 10\n 14 9\n 9 1\n")
    for what, got, want in (
        ("folders", cwd, {10: "/w/src", 11: "/w/src/a b", 12: "/w/srcs", 13: "/home/x", 14: "/w/src"}),
        ("parents", parent, {10: 1, 11: 10, 14: 9, 9: 1}),
        ("the job's, not what started this", chosen(cwd, parent, ["/w/src"], 14), [10, 11]),
        ("no folder", chosen(cwd, parent, [], 14), []),
    ):
        if got != want:
            print("leftovers.py: %s: expected %r, got %r" % (what, want, got), file=sys.stderr)
            return 1
    # For real: a loop in a session of its own that does not end when asked, and one in another folder.
    with tempfile.TemporaryDirectory() as a, tempfile.TemporaryDirectory() as b:
        loop = ["sh", "-c", "trap '' TERM; while :; do sleep 0.2; done"]
        left = subprocess.Popen(loop, cwd=a, start_new_session=True)
        other = subprocess.Popen(loop, cwd=b, start_new_session=True)
        try:
            time.sleep(0.5)
            lines = stop([a])
            ended = left.wait(5) == -signal.SIGKILL
            runs = other.poll() is None
        finally:
            for p in (left, other):
                if p.poll() is None:
                    p.kill()
                    p.wait()
        if not ended or not runs or not any(l.startswith("killed %d:" % left.pid) for l in lines):
            print("leftovers.py: ended %r, the other runs %r, said %r" % (ended, runs, lines), file=sys.stderr)
            return 1
    print("leftovers.py: as it should")
    return 0


def main(argv):
    if argv[1:] == ["--test"]:
        return test()
    for line in stop(argv[1:]) + containers():
        print(line)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
