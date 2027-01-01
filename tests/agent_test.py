#!/usr/bin/env python3
"""blit's agent asked over its own input and output, as ssh carries them,
for what needs no blit: a folder watched on a mount that is slow to answer,
a program looked for on the PATH it is given, a port another program has,
a machine at its limits (threads, open files), a connection that has gone.
And the hash its releases are named for (src/agent/check.sh --hash).

  tests/agent_test.py build-debug/blit-agent
"""

import os
import re
import shutil
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import time

from windows_agent import COPY, GREP, KEEP, LIST, MKDIR, READ, SPAWN_PTY, STAT, WALK, WATCH, WRITE, Agent, Failed, Got, s, u32

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)
WRITE_PART = 20
FIRST, LAST, CHECKED = 1, 2, 4  # (kWritePart's parts)
VERSION, NONE = 1, 2  # (FileWant's: the file as it was at a time, or no file)
WRITTEN, READ_ONLY, FAILED, CHANGED, GONE, EXISTS = range(6)  # (SafeWrite's)
READ_AT, TABLE, WAVE, PING = 25, 29, 31, 33
EDIT = 107
ROOT = b"\1"  # (kWatchRoot)

# statfs for a folder whose path has "far" in it: a network file system's
# answer (NFS), after a while; every other as it is.
SLOW = r"""
#define _GNU_SOURCE
#include <dlfcn.h>
#include <string.h>
#include <sys/vfs.h>
#include <unistd.h>
static int slow(const char* path, struct statfs* s) {
    int (*real)(const char*, struct statfs*) = (int (*)(const char*, struct statfs*))dlsym(RTLD_NEXT, "statfs");
    int r = real(path, s);
    if (strstr(path, "far")) sleep(3), s->f_type = 0x6969;
    return r;
}
int statfs(const char* path, struct statfs* s) { return slow(path, s); }
int statfs64(const char* path, struct statfs64* s) { return slow(path, (struct statfs*)s); }
"""

# Looked at (stat) with "hung" in its path: after 3 s. No thread started
# while there is a file $NO_THREADS. The first two to connect to a socket:
# not taken, as by a machine at its limit of open files.
LIMITS = r"""
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
static void wait_for(const char* path) { if (strstr(path, "hung")) sleep(3); }
int stat(const char* path, struct stat* s) {
    int (*real)(const char*, struct stat*) = (int (*)(const char*, struct stat*))dlsym(RTLD_NEXT, "stat");
    return wait_for(path), real(path, s);
}
int stat64(const char* path, struct stat64* s) {
    int (*real)(const char*, struct stat64*) = (int (*)(const char*, struct stat64*))dlsym(RTLD_NEXT, "stat64");
    return wait_for(path), real(path, s);
}
int pthread_create(pthread_t* t, const pthread_attr_t* a, void* (*f)(void*), void* arg) {
    int (*real)(pthread_t*, const pthread_attr_t*, void* (*)(void*), void*) = (int (*)(pthread_t*, const pthread_attr_t*, void* (*)(void*), void*))dlsym(RTLD_NEXT, "pthread_create");
    const char* no = getenv("NO_THREADS");
    return no && access(no, F_OK) == 0 ? EAGAIN : real(t, a, f, arg);
}
int accept(int fd, struct sockaddr* a, socklen_t* n) {
    static int refused[1024];
    int (*real)(int, struct sockaddr*, socklen_t*) = (int (*)(int, struct sockaddr*, socklen_t*))dlsym(RTLD_NEXT, "accept");
    if (getenv("NO_FILES") && fd < 1024 && refused[fd]++ < 2) return errno = EMFILE, -1;
    return real(fd, a, n);
}
"""


class T:
    wine, start = [], None

    def __init__(self, agent, **env):
        self.agent = agent
        self.dir = os.path.realpath(tempfile.mkdtemp(prefix="blit-agent-"))
        self.env = dict(os.environ, HOME=self.dir, **env)
        self.log = open(os.path.join(self.dir, "agent.log"), "w+b")

    def is_(self, what, got, want):
        if got != want:
            raise Failed("%s: %r, not %r" % (what, got, want))


def preloaded(t, source):
    """The agent run with these functions in the system's place ("", or why it cannot be)."""
    if not sys.platform.startswith("linux") or not shutil.which("cc"):
        return "Linux's, with a C compiler"
    with open(t.agent, "rb") as f:
        built = f.read()
    if b"__asan_init" in built or b"__tsan_init" in built:
        return "not under a sanitizer"
    lib = os.path.join(t.dir, "in_its_place.so")
    with open(lib[:-3] + ".c", "w") as f:
        f.write(source)
    subprocess.run(["cc", "-shared", "-fPIC", "-o", lib, lib[:-3] + ".c", "-ldl"], check=True)
    t.env["LD_PRELOAD"] = lib
    return ""


def changed(a):
    """The folders told as changed so far, and those told as polled."""
    heard, polled = set(), set()
    for b in list(a.changed):
        g = Got(b)
        g.u32()
        flags = g.u8()
        (polled if flags & 4 else heard).update(g.str() for _ in range(g.u32()))
    return heard, polled


def test_a_slow_mount(t):
    if why := preloaded(t, SLOW):
        return why
    near, far = os.path.join(t.dir, "near"), os.path.join(t.dir, "far")
    os.mkdir(near), os.mkdir(far)
    a = Agent(t)
    a.send(WATCH, u32(1) + ROOT + s(near))
    a.send(WATCH, u32(2) + ROOT + s(far))
    begun = time.monotonic()
    a.ask(PING)
    if time.monotonic() - begun > 1.5:
        raise Failed("the agent answered nothing while the mount kept it waiting: %.1f s" % (time.monotonic() - begun))
    # (Changed while it is still being asked what it is: heard all the same.)
    open(os.path.join(near, "x"), "w").close()
    a.wait(lambda: near in changed(a)[0], 10)
    a.wait(lambda: far in changed(a)[1], 20)
    a.changed.clear()
    open(os.path.join(far, "y"), "w").close()
    a.wait(lambda: far in changed(a)[0], 20)
    a.end()


def test_two_asked_at_once_one_hung(t):
    # A file on a mount that hangs, and one that does not, asked after
    # together: the second is not behind the first on the one idle thread.
    if why := preloaded(t, LIMITS):
        return why
    a = Agent(t)
    for i in range(3):
        a.ask(STAT, s(t.dir))  # (a thread there and idle)
        time.sleep(0.2)
        both = [(next(a.ids), os.path.join(t.dir, "hung%d" % i)), (next(a.ids), t.dir)]
        begun = time.monotonic()
        a.p.stdin.write(b"".join(struct.pack("<IBI", 5 + len(s(p)), STAT, n) + s(p) for n, p in both))
        a.p.stdin.flush()
        a.wait(lambda: a.replies.get(both[1][0]))
        if time.monotonic() - begun > 1.5:
            raise Failed("answered after the hung one: %.1f s" % (time.monotonic() - begun))
        a.wait(lambda: a.replies.get(both[0][0]))
    a.end()


def test_no_more_threads(t):
    # The machine starts no more threads: what needs one says so (or answers
    # nothing), a save is still written, and the agent goes on.
    if why := preloaded(t, LIMITS):
        return why
    no = t.env["NO_THREADS"] = os.path.join(t.dir, "no-threads")
    f = os.path.join(t.dir, "a.txt")
    with open(f, "w") as h:
        h.write("one\n")
    open(no, "w").close()
    a = Agent(t)
    r = a.ask(MKDIR, s(os.path.join(t.dir, "d")) + b"\0")
    t.is_("a folder made", (r.u8(), "limit" in r.str()), (0, True))
    t.is_("a file read", a.ask(READ, s(f) + struct.pack("<Q", 1000)).u8(), 4)
    for what, op, b in (("stat", STAT, s(f)), ("list", LIST, s(t.dir)), ("walk", WALK, s(t.dir) + b"\0\0" + u32(10) + u32(0)),
                        ("grep", GREP, u32(1) + u32(0) + s("x") + struct.pack("<Q", 10) + u32(1)), ("a table", TABLE, b"\1" + s(f))):
        t.is_(what, a.ask(op, b).b, b"")
    r = a.ask(WRITE, s(f) + s("two\n"))
    t.is_("a save", (r.u8(), r.str()), (1, ""))
    with open(f) as h:
        t.is_("written", h.read(), "two\n")
    a.send(WATCH, u32(1) + ROOT + s(t.dir))
    a.wait(lambda: bool(a.changed))
    t.is_("a folder that cannot be watched: said", a.changed[0][4] & 1, 1)
    os.remove(no)
    t.is_("and once there are: read", a.ask(READ, s(f) + struct.pack("<Q", 1000)).u8(), 0)
    t.is_("its programs", a.run(["echo", "x"])[:2], (0, b"x\n"))
    a.end()


def editing(a, t, then):
    """A program kept running there that waits for blit to close a file."""
    f = os.path.join(t.dir, "message")
    open(f, "w").close()
    p = next(a.ids)
    line = "$EDITOR %s; echo $? >%s.new; mv %s.new %s" % (f, then, then, then)
    a.fine(SPAWN_PTY, u32(p) + s(t.dir) + u32(24) + u32(80) + u32(3) + s("/bin/sh") + s("-c") + s(line) + u32(0) + bytes([KEEP]))
    return a.wait(lambda: next((b for op, b in a.told if op == EDIT), None), 30)


def attached(t, session="test"):
    """The agent that outlives its connection, attached to."""
    t.env["BLIT_AGENT_RUN"] = os.path.join(t.dir, "run")
    return Agent(t, ["--attach"], session)


def test_no_open_files_for_a_moment(t):
    # The sockets blit and its programs find the agent by, as the agent can open no more files
    # for a moment: listened on again, and the program that asks answered.
    if why := preloaded(t, LIMITS):
        return why
    t.env["NO_FILES"] = "1"
    a = attached(t)
    try:
        r = Got(editing(a, t, os.path.join(t.dir, "ended")))
        r.u32()
        t.is_("the file asked for", (r.u32(), r.str()), (1, os.path.join(t.dir, "message")))
    finally:
        os.kill(a.pid, signal.SIGTERM)
        a.end()


def test_blit_come_back_on_another_connection(t):
    # The session taken up again while its last connection is still there:
    # the program that waited on that one is told, and does not wait forever.
    ended = os.path.join(t.dir, "ended")
    a = attached(t)
    try:
        editing(a, t, ended)
        b = attached(t)
        end = time.monotonic() + 20
        while not os.path.exists(ended):
            if time.monotonic() > end:
                raise Failed("the program still waits for the connection that has gone")
            time.sleep(0.05)
        with open(ended) as f:
            t.is_("told so", f.read(), "1\n")
        b.end()
    finally:
        os.kill(a.pid, signal.SIGTERM)
        a.end()


def lanes(t):
    return [f for f in os.listdir(t.env["TMPDIR"]) if f.endswith(".lanes")]


def test_a_dump_never_fetched(t):
    # The lanes read for a blit whose connection goes before it fetches them
    # are let go of with it; and all of them as the agent ends.
    t.env["TMPDIR"] = os.path.join(t.dir, "tmp")
    os.mkdir(t.env["TMPDIR"])
    dump = os.path.join(t.dir, "a.vcd")
    with open(dump, "w") as f:
        f.write("$timescale 1ns $end\n$scope module top $end\n$var wire 1 ! clk $end\n$upscope $end\n$enddefinitions $end\n#0\n0!\n#5\n1!\n")
    a, b = attached(t, "a"), attached(t, "b")
    read = lambda c: c.fine(WAVE, b"\1" + s(dump) + struct.pack("<Q", 1 << 28)).str()
    try:
        first, other = read(a), read(b)
        t.is_("both there", sorted(lanes(t)), sorted(map(os.path.basename, (first, other))))
        a.end()
        end = time.monotonic() + 20
        while lanes(t) != [os.path.basename(other)]:
            if time.monotonic() > end:
                raise Failed("left behind: %s" % lanes(t))
            time.sleep(0.05)
        b.send(24, b"")  # (kStop)
        end = time.monotonic() + 20
        while lanes(t):
            if time.monotonic() > end:
                raise Failed("left behind as it ended: %s" % lanes(t))
            time.sleep(0.05)
        b.end()
    finally:
        if a.p.poll() is None:
            a.end()
        try:
            os.kill(b.pid, signal.SIGTERM)
        except ProcessLookupError:
            pass


def test_a_table_it_does_not_have(t):
    f = os.path.join(t.dir, "a.csv")
    with open(f, "w") as h:
        h.write("a,b\n1,2\n")
    a = Agent(t)
    r = a.ask(TABLE, b"\1" + s(f))
    t.is_("one opened", (r.u8(), r.str(), r.u32(), r.u64()), (1, "", 1, 1))
    rows = lambda n: a.ask(TABLE, b"\2" + u32(n) + struct.pack("<QI", 0, 10)).b
    t.is_("its rows", Got(rows(1)).u32(), 1)
    t.is_("another's", [rows(7), a.ask(TABLE, b"\5" + u32(7) + u32(0)).b], [b"\xff", b"\xff"])
    a.end()


def test_a_watch_ended_as_it_changes(t):
    # The folder let go of as its changes come in the same look (the agent
    # held still until both are there): under a sanitizer, nothing freed is read.
    d = os.path.join(t.dir, "d")
    os.mkdir(d)
    a = Agent(t)
    for i in range(20):
        a.send(WATCH, u32(i + 1) + ROOT + s(d))
        for n in range(200):  # (it begins a moment after it is asked)
            open(os.path.join(d, "heard%d" % n), "w").close()
            try:
                a.wait(lambda: bool(a.changed), 0.3)
                break
            except Failed:
                pass
        os.kill(a.pid, signal.SIGSTOP)
        open(os.path.join(d, "x"), "w").close()
        a.send(WATCH, u32(i + 1) + b"\0" + s(""))
        os.kill(a.pid, signal.SIGCONT)
        a.ask(PING)
        a.changed.clear()
    a.end()


def test_a_copy_there(t):
    a = Agent(t)
    at = lambda n: os.path.join(t.dir, n)
    text = os.urandom(3 << 20) + b"end"
    with open(at("from"), "wb") as h:
        h.write(text)
    os.chmod(at("from"), 0o640)

    def copy(src, dst):
        r = a.ask(COPY, s(at(src)) + s(at(dst)))
        return r.u8(), r.str()

    def got(name):
        with open(at(name), "rb") as h:
            return h.read()

    t.is_("a copy", copy("from", "to"), (1, ""))
    t.is_("whole", got("to") == text, True)
    with open(at("fixed"), "w") as h:
        h.write("fixed")
    os.chmod(at("fixed"), 0o444)
    t.is_("over a read-only file", copy("from", "fixed"), (0, "cannot save %s: it is read-only" % at("fixed")))
    t.is_("which is as it was", got("fixed"), b"fixed")
    os.link(at("from"), at("same"))
    t.is_("over another name of it", copy("from", "same"), (0, "it is the same file"))
    t.is_("whole still", got("from") == text, True)
    os.mkfifo(at("pipe"))
    t.is_("a pipe", copy("pipe", "x"), (0, "it is not a file"))
    t.is_("one not there", copy("none", "x"), (0, "there is no such file"))
    t.is_("nothing made", [n for n in os.listdir(t.dir) if n == "x" or ".blit-" in n], [])
    a.end()


def test_a_save_over_what_it_says(t):
    # kWritePart's kChecked, in one part and in several: what is there looked at as the
    # writing begins and again with the last part in hand, and left as it is if it is another's.
    a = Agent(t)
    f = os.path.join(t.dir, "notes.txt")
    numbers = iter(range(1, 1000))

    def put(text="read\n"):
        if os.path.exists(f):
            os.remove(f)
        with open(f, "w") as h:
            h.write(text)
        os.chmod(f, 0o644)
        return os.stat(f).st_mtime_ns

    def theirs():
        with open(f + ".new", "w") as h:
            h.write("theirs\n")
        os.utime(f + ".new", ns=(1, 1700000000123456789))
        os.rename(f + ".new", f)

    def there():
        try:
            with open(f) as h:
                return h.read()
        except FileNotFoundError:
            return None

    def part(n, flags, text, check=b""):
        return u32(n) + bytes([flags]) + s(f) + check + s(text)

    def save(want, when, meanwhile=None, force=0, parts=1):
        n = next(numbers)
        check = struct.pack("<Bq", want, when) + bytes([force])
        if parts == 1:
            r = a.ask(WRITE_PART, part(n, FIRST | LAST | CHECKED, "mine\n", check))
        else:
            a.send(WRITE_PART, part(n, FIRST | CHECKED, "mi", check))
            a.ask(WRITE, s(f + ".other") + s(""))  # (in order, so the first part has been taken)
            if meanwhile:
                meanwhile()
            r = a.ask(WRITE_PART, part(n, LAST, "ne\n"))
        ok, why, when, how = r.u8(), r.str(), r.i64(), r.u8()
        now = os.stat(f).st_mtime_ns if os.path.exists(f) else 0
        t.is_("%s: said so, and nothing left beside it" % why, (ok, [n for n in os.listdir(t.dir) if ".blit-" in n]), (1 if how == WRITTEN else 0, []))
        if how in (WRITTEN, CHANGED, EXISTS):
            t.is_("the time of what is there", when, now)
        return how, there()

    for parts in (1, 2):
        t.is_("as it was read", save(VERSION, put(), parts=parts), (WRITTEN, "mine\n"))
        t.is_("changed before", save(VERSION, put() - 1, parts=parts), (CHANGED, "read\n"))
        when = put()
        os.remove(f)
        t.is_("gone before", save(VERSION, when, parts=parts), (GONE, None))
        t.is_("none there, as it is to be", save(NONE, 0, parts=parts), (WRITTEN, "mine\n"))
        t.is_("one there, where none is to be", save(NONE, 0, parts=parts), (EXISTS, "mine\n"))
        when = put()
        os.chmod(f, 0o444)
        t.is_("read-only", save(VERSION, when, parts=parts), (READ_ONLY, "read\n"))
        t.is_("read-only, and wanted so", save(VERSION, when, force=1, parts=parts), (WRITTEN, "mine\n"))
    t.is_("changed between its parts", save(VERSION, put(), theirs, parts=2), (CHANGED, "theirs\n"))
    t.is_("gone between its parts", save(VERSION, put(), lambda: os.remove(f), parts=2), (GONE, None))
    t.is_("made read-only between them", save(VERSION, put(), lambda: os.chmod(f, 0o444), parts=2), (READ_ONLY, "read\n"))
    os.remove(f)
    t.is_("one come between them", save(NONE, 0, theirs, parts=2), (EXISTS, "theirs\n"))
    if os.geteuid() != 0:
        when = put()
        os.chmod(f, 0o444)
        os.chmod(t.dir, 0o555)
        try:
            r = a.ask(WRITE_PART, part(next(numbers), FIRST | LAST | CHECKED, "mine\n", struct.pack("<Bq", VERSION, when) + b"\0"))
        finally:
            os.chmod(t.dir, 0o755)
        t.is_("read-only where it could not be written anyway: the system's word", (r.u8(), r.str().endswith("Permission denied"), there()), (0, True, "read\n"))
    a.end()
    # (More than once: the agent of one connection ends with it, and could before the file half written was let go of.)
    for _ in range(20):
        a = Agent(t)
        a.send(WRITE_PART, part(next(numbers), FIRST | CHECKED, "mi", struct.pack("<Bq", VERSION, put()) + b"\0"))
        a.ask(WRITE, s(f + ".other") + s(""))
        a.end()
        t.is_("the connection gone between its parts: as it was", (there(), [n for n in os.listdir(t.dir) if ".blit-" in n]), ("read\n", []))


def test_a_file_that_says_no_size(t):
    # /proc's say 0 bytes: read to their end, whole and in parts.
    f = "/proc/self/limits"
    if not os.path.exists(f):
        return "no /proc"
    a = Agent(t)
    r = a.ask(READ, s(f) + struct.pack("<Q", 1 << 20))
    status, text = r.u8(), r.bytes()
    t.is_("read", (status, text[:5], b"Max open files" in text), (0, b"Limit", True))
    r = a.ask(READ_AT, s(f) + struct.pack("<QQ", 6, 10))
    t.is_("a part", (r.u8(), r.u64(), r.i64() > 0, r.bytes()), (0, len(text), True, text[6:16]))
    r = a.ask(READ_AT, s(f) + struct.pack("<QQ", len(text) + 5, 10))
    t.is_("past its end", (r.u8(), r.u64(), r.i64() > 0, r.bytes()), (0, len(text), True, b""))
    r = a.ask(READ, s(f) + struct.pack("<Q", 10))
    t.is_("more than wanted", r.u8(), 3)
    a.end()


def test_a_terminal_in_a_folder_that_is_gone(t):
    a = Agent(t)
    there = os.path.join(t.dir, "gone")
    r = a.ask(SPAWN_PTY, u32(next(a.ids)) + s(there) + u32(24) + u32(80) + u32(1) + s("/bin/sh") + u32(0) + b"\0")
    t.is_("said", (r.u8(), r.str()), (0, "cannot start /bin/sh in %s: No such file or directory" % there))
    a.end()


def test_a_release_with_an_agent_missing(t):
    # An earlier run made the release and left it unfinished: no
    # agents.cmake with an empty sum is made of it.
    here, there, bin_ = (os.path.join(t.dir, d) for d in ("here", "there", "bin"))
    for d in (here, there, bin_):
        os.mkdir(d)
    sh = lambda name, *args: subprocess.run(["sh", os.path.join(SRC, "src/agent", name), *args], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                                            env=dict(t.env, PATH=bin_ + ":" + os.environ["PATH"], THERE=there))
    source = sh("check.sh", "--hash").stdout.strip()
    names = ["blit-agent-linux-" + a for a in ("x86_64", "aarch64", "armv7", "riscv64")] + ["blit-agent-windows-x86_64.exe", "blit-agent-darwin-arm64", "blit-agent-darwin-x86_64"]
    for d in (here, there):
        for n in names:
            with open(os.path.join(d, n), "w") as f:
                f.write("%s blit-agent-source %s\n" % (n, source))
    with open(os.path.join(bin_, "gh"), "w") as f:
        f.write('#!/bin/sh\n[ "$2" = view ] && exit 0\n[ "$2" = download ] && cp "$THERE"/* "$5"\n')
    os.chmod(os.path.join(bin_, "gh"), 0o755)
    r = sh("publish.sh", here)
    t.is_("all there", (r.returncode, len(re.findall(r'SHA256_\w+ "[0-9a-f]{64}"', r.stdout))), (0, 7))
    t.is_("the Macs' own", re.findall(r"SHA256_(darwin_\w+)", r.stdout), ["darwin_arm64", "darwin_x86_64"])
    os.remove(os.path.join(there, names[2]))
    r = sh("publish.sh", here)
    t.is_("one missing", (r.returncode, r.stdout, "no blit-agent-linux-armv7 in the release agents-" + source in r.stderr), (1, "", True))


def test_a_build_folder_kept_across_a_release(t):
    # cmake/agents.cmake asks the release agents.cmake names, also in a build
    # folder configured when that was another, or with its address in its cache.
    cmake = shutil.which("cmake")
    if not cmake:
        return "no cmake"
    top, build = (os.path.join(t.dir, d) for d in ("top", "build"))
    os.makedirs(os.path.join(top, "src/agent"))
    with open(os.path.join(top, "CMakeLists.txt"), "w") as f:
        f.write('cmake_minimum_required(VERSION 3.28)\nproject(kept NONE)\ninclude("%s")\nmessage(STATUS "asks ${blit_agents_url}")\n' % os.path.join(SRC, "cmake/agents.cmake"))

    def asks(tag, *args):
        with open(os.path.join(top, "src/agent/agents.cmake"), "w") as f:
            f.write('set(BLIT_AGENTS_TAG "%s")\n' % tag)  # (no sums: nothing is fetched)
        r = subprocess.run([cmake, "-G", "Ninja", "-S", top, "-B", build, *args], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=t.env)
        return re.findall("asks (.*)", r.stdout) or r.stderr

    releases = "https://github.com/ESiegman/blit/releases/download/"
    one, two = "agents-0123456789abcdef", "agents-fedcba9876543210"
    t.is_("the first", asks(one), [releases + one])
    t.is_("the next", asks(two), [releases + two])
    t.is_("an old address in the cache", asks(two, "-DBLIT_AGENTS_URL=" + releases + one), [releases + two])
    t.is_("one given", asks(two, "-DBLIT_AGENTS_URL=file:///there"), ["file:///there"])
    t.is_("one given, kept", asks(one), ["file:///there"])


def test_a_name_on_the_path_given(t):
    os.mkdir(os.path.join(t.dir, "bin"))
    tool = os.path.join(t.dir, "bin", "blit-only-there")
    with open(tool, "w") as f:
        f.write("#!/bin/sh\necho found\n")
    os.chmod(tool, 0o755)
    a = Agent(t)
    path = "PATH=" + os.path.dirname(tool) + ":/usr/bin:/bin"
    t.is_("found", a.run(["blit-only-there"], env=[path])[:2], (0, b"found\n"))
    try:
        a.run(["blit-only-there"], env=["PATH=/usr/bin:/bin"])
        raise Failed("a program not there was started")
    except Failed as e:
        t.is_("not there", str(e), "cannot run blit-only-there: No such file or directory")
    a.end()


def test_a_port_in_use_on_one_address(t):
    try:
        held = socket.socket(socket.AF_INET6, socket.SOCK_STREAM)
        held.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 1)
        held.bind(("::1", 0))
        held.listen(1)
    except OSError:
        return "no IPv6 here"
    port = held.getsockname()[1]
    r = subprocess.run([t.agent, "--accept", str(port)], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=t.env, timeout=20)
    t.is_("refused", (r.returncode, r.stderr.decode()), (1, "Cannot listen on port %d: Address already in use\n" % port))
    held.close()


def test_the_hash_of_its_sources(t):
    top = os.path.join(t.dir, "top")
    for d in ("src/agent", "src/agentcore", "src/base", "third_party/sqlite", "third_party/libfst"):
        shutil.copytree(os.path.join(SRC, d), os.path.join(top, d))
    ask = lambda: subprocess.run(["sh", os.path.join(top, "src/agent/check.sh"), "--hash"], stdout=subprocess.PIPE, check=True, text=True).stdout.strip()
    was = ask()
    t.is_("a hash", bool(re.fullmatch("[0-9a-f]{16}", was)), True)
    for f, counts in (("src/agentcore/vfs.cpp", True), ("src/base/common.hpp", True), ("src/base/utf8.hpp", True), ("third_party/sqlite/sqlite3.c", True),
                      ("third_party/libfst/fstapi.c", True), ("src/base/csv.cpp", False), ("src/agent/agents.cmake", False)):
        p = os.path.join(top, f)
        with open(p, "rb") as h:
            text = h.read()
        with open(p, "ab") as h:
            h.write(b"\n")
        t.is_("changed with %s" % f, ask() != was, counts)
        with open(p, "wb") as h:
            h.write(text)


def main():
    agent = os.path.abspath(sys.argv[1])
    bad = 0
    for name, fn in [(n, f) for n, f in globals().items() if n.startswith("test_")]:
        t = T(agent)
        try:
            why = fn(t)
            print("%s %s%s" % ("skipped" if why else "ok     ", name[5:], ": " + why if why else ""))
        except Failed as e:
            bad += 1
            print("FAIL    %s: %s" % (name[5:], e))
        finally:
            t.log.close()
            shutil.rmtree(t.dir, ignore_errors=True)
    return bad


if __name__ == "__main__":
    sys.exit(1 if main() else 0)
