#!/usr/bin/env python3
"""blit's agent asked over its own input and output, as ssh carries them,
for what needs no blit: a folder watched on a mount that is slow to answer,
a program looked for on the PATH it is given, a port another program has.
And the hash its releases are named for (src/agent/check.sh --hash).

  tests/agent_test.py build-debug/blit-agent
"""

import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time

from windows_agent import WATCH, Agent, Failed, Got, s, u32

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)
PING = 33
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
    if not sys.platform.startswith("linux") or not shutil.which("cc"):
        return "Linux's, with a C compiler"
    with open(t.agent, "rb") as f:
        built = f.read()
    if b"__asan_init" in built or b"__tsan_init" in built:
        return "not under a sanitizer"
    lib = os.path.join(t.dir, "slow.so")
    with open(lib[:-3] + ".c", "w") as f:
        f.write(SLOW)
    subprocess.run(["cc", "-shared", "-fPIC", "-o", lib, lib[:-3] + ".c", "-ldl"], check=True)
    t.env["LD_PRELOAD"] = lib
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
