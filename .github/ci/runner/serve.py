#!/usr/bin/env python3
"""Runs one command as the runner's account: the far end of tests/isolated.py.

runner.sh installs a copy of this, root's, that launchd (macOS) or systemd
(Linux) starts as the account for each connection to a socket only the
machine's owner can open. So what the owner starts can run programs as the
account, and nothing here can run one as the owner, or as root: there is
no sudo rule.

The connection is file descriptor 0. In: a line of JSON, {"argv": [...],
"cwd": "~/...", "env": {...}}, then frames, a letter, four bytes of length
(big-endian) and the data: i, the command's standard input (an empty one
ends it). Out: frames o and e, its output and its errors, then x, its exit
code. The connection closed before that ends the command and all it started.

The standard library only, and Python 3.9 (macOS's own).
"""

import json
import os
import signal
import socket
import struct
import subprocess
import sys
import threading
import time
import uuid

MARK = "GITRUNNER_RUN"  # (in the environment of all a command starts, to find what outlived it)


def left_over(mark, session):
    """The processes still running that this command started: those of its
    session, those with the mark in their environment, wherever they went (a
    daemon's setsid, another parent; macOS shows no environment of its own
    programs), and what any of them started."""
    want, found, parent = "%s=%s" % (MARK, mark), set(), {}
    if sys.platform == "darwin":
        ps = subprocess.run(["/bin/ps", "-xEww", "-o", "pid=", "-o", "ppid=", "-o", "command="], capture_output=True).stdout
        for line in ps.decode("utf-8", "replace").splitlines():
            f = line.split(None, 2)
            if len(f) > 1 and f[0].isdigit() and f[1].isdigit():
                parent[int(f[0])] = int(f[1])
                if len(f) > 2 and want in f[2]:
                    found.add(int(f[0]))
    else:
        for pid in filter(str.isdigit, os.listdir("/proc")):
            try:
                with open("/proc/%s/stat" % pid) as f:
                    parent[int(pid)] = int(f.read().rpartition(")")[2].split()[1])
                with open("/proc/%s/environ" % pid, "rb") as f:
                    if want.encode() in f.read().split(b"\0"):
                        found.add(int(pid))
            except (OSError, ValueError, IndexError):
                pass
    for pid in parent:
        try:
            if os.getsid(pid) == session:
                found.add(pid)
        except OSError:
            pass
    more = True
    while more:
        more = {p for p, up in parent.items() if up in found} - found
        found |= more
    return found - {os.getpid()}


def end_all(mark, session):
    for sig, wait in ((signal.SIGTERM, 3.0), (signal.SIGKILL, 1.0)):
        for p in left_over(mark, session):
            try:
                os.kill(p, sig)
            except OSError:
                pass
        until = time.time() + wait
        while time.time() < until:
            if not left_over(mark, session):
                return
            time.sleep(0.1)


def main():
    conn = socket.socket(fileno=os.dup(0))
    conn.setblocking(True)
    null = os.open(os.devnull, os.O_RDWR)
    for fd in (0, 1):
        os.dup2(null, fd)
    into = conn.makefile("rb")
    line = into.readline()
    if not line:
        return 0
    ask = json.loads(line)
    lock = threading.Lock()

    def send(kind, data):
        with lock:
            conn.sendall(kind + struct.pack(">I", len(data)) + data)

    mark = uuid.uuid4().hex
    env = dict(os.environ)
    for k in ("LISTEN_FDS", "LISTEN_PID", "LISTEN_FDNAMES", "LAUNCH_DAEMON_SOCKET_NAME"):
        env.pop(k, None)
    env.update(ask.get("env") or {})
    env[MARK] = mark
    try:
        child = subprocess.Popen(
            ask["argv"], cwd=os.path.expanduser(ask.get("cwd") or "~"), env=env, start_new_session=True,
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        )
    except OSError as e:
        send(b"e", ("runner: %s\n" % e).encode())
        send(b"x", b"127")
        return 0

    def feed():
        while True:
            head = into.read(5)
            if len(head) < 5:  # (the client gone: so is its command)
                end_all(mark, child.pid)
                os._exit(1)
            data = into.read(struct.unpack(">I", head[1:])[0])
            try:
                if data:
                    child.stdin.write(data)
                    child.stdin.flush()
                else:
                    child.stdin.close()
            except (OSError, ValueError):
                pass  # (it does not read its input: the rest is dropped)

    def drain(pipe, kind):
        while True:
            data = os.read(pipe.fileno(), 65536)
            if not data:
                return
            try:
                send(kind, data)
            except OSError:
                return

    threading.Thread(target=feed, daemon=True).start()
    drains = [threading.Thread(target=drain, args=a, daemon=True) for a in ((child.stdout, b"o"), (child.stderr, b"e"))]
    for t in drains:
        t.start()
    code = child.wait()
    # (what it left running holds its output open, and would outlive the run)
    for t in drains:
        t.join(0.5)
    end_all(mark, child.pid)
    for t in drains:
        t.join(60)  # (a slow client still reading)
    try:
        send(b"x", str(code if code >= 0 else 128 - code).encode())
    except OSError:
        pass
    os._exit(0)


if __name__ == "__main__":
    sys.exit(main())
