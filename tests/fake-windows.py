#!/usr/bin/env python3
"""Stands in for a Windows machine behind ssh (fake-ssh.sh runs it for the
command blit gives PowerShell there: BLIT_FAKE_WINDOWS names the folder that
is its C:). It says and takes the lines of windowshost.cpp's bootstrap, keeps
the agent it is given (blit's own of this system, in a tests' build) and runs
it, and each path that crosses goes through it: "/C:/x" is that folder's x to
the agent, and what the agent says of a file there is said as "/C:/x". Its
programs are the scripts in the folder's bin (powershell, wsl.exe, cl).
"""

import base64
import hashlib
import os
import struct
import subprocess
import sys
import threading

ROOT = os.path.realpath(os.environ["BLIT_FAKE_WINDOWS"])
HOME = "/Users/me"
CACHE = HOME + "/AppData/Local/blit"
SPAWN, WHICH, REPLY = 13, 16, 100
C, HERE = b"/C:/", ROOT.encode() + b"/"


def line(f):
    out = b""
    while not out.endswith(b"\n"):
        c = f.read(1)
        if not c:
            sys.exit(1)
        out += c
    return out[:-1].decode()


def say(text):
    sys.stdout.buffer.write(text.encode() + b"\n")
    sys.stdout.buffer.flush()


def mapped(b, was, to):
    """Each string of a message (its length, then its bytes) with `was` in it, with `to` there instead."""
    out, done, at = b"", 0, 0
    while (at := b.find(was, max(at, done))) >= 0:
        for start in [at - 4, *range(done, at - 4)]:
            n = struct.unpack_from("<I", b, start)[0]
            if start >= done and at - start - 4 + len(was) <= n <= len(b) - start - 4 and (start + 4 == at or 32 <= b[start + 4] < 127):
                text = b[start + 4:start + 4 + n].replace(was, to)
                out += b[done:start] + struct.pack("<I", len(text)) + text
                done = start + 4 + n
                break
        else:
            at += 1
    return out + b[done:]


def frames(f, to, change):
    """The frames of one way (their length, what they are, a number, a body), each changed as it passes."""
    while len(head := f.read(9)) == 9:
        n, op, i = struct.unpack("<IBI", head)
        b = change(op, f.read(n - 5))
        try:
            to.write(struct.pack("<IBI", len(b) + 5, op, i) + b)
            to.flush()
        except OSError:
            break


def main():
    # What blit sends is the script for PowerShell, as -EncodedCommand has it.
    script = base64.b64decode(sys.argv[1].split()[-1]).decode("utf-16-le")
    if "BLIT-START" not in script:
        sys.exit("the script is not blit's")
    os.makedirs(ROOT + CACHE, exist_ok=True)
    say("BLIT-DIR /C:" + CACHE)
    say("BLIT Windows x86_64")
    f = sys.stdin.buffer
    name = line(f).split()
    agent = ROOT + CACHE + "/" + name[0]
    if len(name) > 1 and os.path.exists(agent):
        os.remove(agent)
    if os.path.exists(agent):
        say("BLIT-HAVE")
    else:
        say("BLIT-NEED")
        n, want = line(f).split()
        body = f.read(int(n))
        if hashlib.sha256(body).hexdigest() != want.lower():
            sys.exit("blit: the copy was cut short")
        with open(agent, "wb") as h:
            h.write(body)
        os.chmod(agent, 0o755)
    say("BLIT-START")
    # (With no SHELL a Mac's sh, which is bash, takes the account's own: a test account's is /usr/bin/false.)
    env = dict(os.environ, HOME=ROOT + HOME, PATH=ROOT + "/bin:" + os.environ["PATH"], SHELL="/bin/sh")
    env.pop("ENV", None)
    p = subprocess.Popen([agent, "--attach"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, env=env)

    def there(op, b):
        b = mapped(b, C, HERE)
        if op == SPAWN and b"--apart" in b:  # (the Windows agent's alone: a script does it here)
            mine, script = agent.encode(), (ROOT + "/bin/apart").encode()
            b = b.replace(struct.pack("<I", len(mine)) + mine, struct.pack("<I", len(script)) + script, 1)
        if op == WHICH and b"/" not in b[4:]:  # (the scripts alone are that machine's: this one may have a real pwsh)
            path = ROOT.encode() + b"/bin/" + b[4:]
            b = struct.pack("<I", len(path)) + path
        return b

    first = [True]

    def back(op, b):
        if op == REPLY and first[0]:  # (the hello's)
            first[0] = False
            for of in (b"Linux x86_64", b"Linux aarch64", b"Darwin arm64", b"Darwin x86_64"):
                b = b.replace(struct.pack("<I", len(of)) + of, struct.pack("<I", 14) + b"Windows x86_64")
        return mapped(b, HERE, C) if op == REPLY or op > 103 else b

    threading.Thread(target=lambda: (frames(f, p.stdin, there), p.kill()), daemon=True).start()
    frames(p.stdout, sys.stdout.buffer, back)
    p.kill()


if __name__ == "__main__":
    main()
