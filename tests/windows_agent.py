#!/usr/bin/env python3
"""blit's Windows agent (src/agent/windows) asked for what blit asks it,
over its own input and output, as ssh carries them. The agents workflow
runs it on a Windows machine of GitHub's; under Wine it runs what Wine has.

  tests/windows_agent.py AGENT.exe [NAME...]                  on Windows
  tests/windows_agent.py --wine wine AGENT.exe [NAME...]      elsewhere

NAME: those cases alone. What is not there to try (no Visual Studio, no
Git for Windows) is said and counted as skipped, unless --all is given:
then it is a failure. More on Windows, each on what the workflow sets up:

  --ssh HOST                  the agent copied and started there through ssh,
                              in the words of src/core/windowshost.cpp
                              (AGENT.exe after it)
  --wsl DISTRIBUTION AGENT    the Linux agent run in a WSL distribution, with
                              g++, gdb and CMake there: a CMake project built
                              and debugged
"""

import base64
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time

HELLO, STAT, READ, WRITE, LIST, MKDIR, CREATE, RENAME, TRASH, REALPATH, WALK, GREP, SPAWN, STDIN, KILL, WHICH, SPAWN_PTY, RESIZE = range(1, 19)
WRITE_PART = 20
RESUME, GOODBYE, QUERY, WATCH, SAMPLE, SNAPSHOT, UNTRASH, COPY = 21, 23, 26, 27, 28, 35, 36, 37
REPLY, OUTPUT, EXIT, PART, CHANGED = 100, 101, 102, 105, 106
QUIET, KEEP, WORK = 1, 2, 4


class Failed(Exception):
    pass


class Skipped(Exception):
    pass


def s(v):
    v = v if isinstance(v, bytes) else v.encode()
    return struct.pack("<I", len(v)) + v


def u32(v):
    return struct.pack("<I", v)


class Got:
    """A reply's bytes, read from the front."""

    def __init__(self, b):
        self.b = b

    def take(self, n):
        if len(self.b) < n:
            raise Failed("a reply cut short")
        v, self.b = self.b[:n], self.b[n:]
        return v

    def u8(self):
        return self.take(1)[0]

    def u32(self):
        return struct.unpack("<I", self.take(4))[0]

    def u64(self):
        return struct.unpack("<Q", self.take(8))[0]

    def i64(self):
        return struct.unpack("<q", self.take(8))[0]

    def bytes(self):
        return self.take(self.u32())

    def str(self):
        return self.bytes().decode()


class Agent:
    def __init__(self, t, args=(), session="test", level=8):
        self.p = (t.start or self.here)(t, args)
        self.cv = threading.Condition()
        self.replies, self.parts, self.out, self.exits, self.changed = {}, {}, {}, {}, []
        self.told = []  # what else it sends (kEdit, kAsk...): (op, bytes)
        self.gone = False
        self.ids = iter(range(1, 1 << 30))
        threading.Thread(target=self.read, daemon=True).start()
        r = self.ask(HELLO, u32(2) + u32(level) + s(session) + u32(20) + u32(60))
        self.version, self.home, self.system, self.pid = r.str(), r.str(), r.str(), r.u32()
        self.lasting = r.u8()

    @staticmethod
    def here(t, args):
        return subprocess.Popen(t.wine + [t.agent, *args], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=t.log, env=t.env)

    def read(self):
        f = self.p.stdout
        while True:
            head = f.read(9)
            if len(head) < 9:
                break
            n, op, i = struct.unpack("<IBI", head)
            b = f.read(n - 5)
            with self.cv:
                if op == REPLY:
                    self.replies[i] = b
                elif op == PART:
                    self.parts[i] = self.parts.get(i, b"") + b[1:]
                    if b[0]:
                        self.replies[i] = Got(self.parts.pop(i)).b
                elif op == OUTPUT:
                    p, stream = struct.unpack("<IB", b[:5])
                    self.out[p, stream] = self.out.get((p, stream), b"") + Got(b[5:]).bytes()
                elif op == EXIT:
                    p, st = struct.unpack("<Ii", b)
                    self.exits[p] = st
                elif op == CHANGED:
                    self.changed.append(b)
                else:
                    self.told.append((op, b))
                self.cv.notify_all()
        with self.cv:
            self.gone = True
            self.cv.notify_all()

    def wait(self, what, seconds=60):
        end = time.monotonic() + seconds
        with self.cv:
            while True:
                v = what()
                if v is not None and v is not False:
                    return v
                if self.gone:
                    raise Failed("the agent went")
                left = end - time.monotonic()
                if left <= 0:
                    raise Failed("no answer in %d s" % seconds)
                self.cv.wait(left)

    def send(self, op, b):
        i = next(self.ids)
        self.p.stdin.write(struct.pack("<IBI", 5 + len(b), op, i) + b)
        self.p.stdin.flush()
        return i

    def ask(self, op, b=b"", seconds=60):
        i = self.send(op, b)
        return Got(self.wait(lambda: self.replies.pop(i, None), seconds))

    def fine(self, op, b):
        """Asked for something answered u8 ok, str error."""
        r = self.ask(op, b)
        ok, err = r.u8(), r.str()
        if not ok:
            raise Failed(err)
        return r

    def program(self, argv, cwd="", env=(), flags=0, pty=None):
        p = next(self.ids)
        b = u32(p) + s(cwd)
        if pty:
            b += u32(pty[0]) + u32(pty[1])
        b += u32(len(argv)) + b"".join(map(s, argv)) + u32(len(env)) + b"".join(map(s, env)) + bytes([flags])
        self.fine(SPAWN_PTY if pty else SPAWN, b)
        return p

    def run(self, argv, cwd="", env=(), stdin=None, seconds=60):
        """(status, output, errors)"""
        p = self.program(argv, cwd, env)
        if stdin:
            self.send(STDIN, u32(p) + s(stdin))
        self.send(STDIN, u32(p) + s(b""))
        st = self.wait(lambda: self.exits.pop(p, None), seconds)
        return st, self.out.pop((p, 1), b""), self.out.pop((p, 2), b"")

    def end(self):
        try:
            self.p.stdin.close()
        except OSError:
            pass
        self.p.wait(20)


class T:
    def __init__(self, wine, agent, strict, start=None):
        self.wine, self.agent, self.strict, self.start = wine, os.path.abspath(agent), strict, start
        self.env = dict(os.environ)
        self.dir = os.path.realpath(tempfile.mkdtemp(prefix="blit agent "))  # (a space in it, as a name there has)
        self.log = open(os.path.join(self.dir, "agent.log"), "w+b")
        self.a = Agent(self)

    def path(self, *names):
        """As blit writes it: /C:/x."""
        p = os.path.join(self.dir, *names)
        return "/Z:" + p if self.wine else "/" + p.replace("\\", "/")

    def need(self, what, there):
        if there:
            return
        if self.strict:
            raise Failed("no %s here" % what)
        raise Skipped("no %s here" % what)

    def sh(self):
        r = self.a.ask(WHICH, s("sh")).str()
        self.need("Git for Windows", r)
        return r

    def is_(self, got, want):
        if got != want:
            raise Failed("%r, not %r" % (got, want))


def test_hello(t):
    t.is_(t.a.version.split()[0], "blit-agent")
    t.is_(t.a.system, "Windows x86_64" if os.environ.get("PROCESSOR_ARCHITECTURE") != "ARM64" else "Windows aarch64")
    if not re.match(r"^/[A-Z]:/[^\\]+$", t.a.home):
        raise Failed("home is %r" % t.a.home)


def test_files(t):
    a = t.a
    text = "one\r\ntwo\u00e9\r\n".encode()
    f = t.path("a \u00e9 file.txt")
    r = a.fine(WRITE, s(f) + s(text))
    with open(os.path.join(t.dir, "a \u00e9 file.txt"), "rb") as h:
        t.is_(h.read(), text)
    r = a.ask(READ, s(f) + struct.pack("<Q", 1 << 20))
    t.is_((r.u8(), r.bytes()), (0, text))
    r = a.ask(STAT, s(f))
    t.is_((r.u8(), r.u64()), (1, len(text)))
    if abs(r.i64() / 1e9 - time.time()) > 120:
        raise Failed("its time is not now")
    # (The same, written as Windows writes a path, and in another case.)
    back = f.lstrip("/").replace("/", "\\")
    t.is_(a.ask(STAT, s(back)).u8(), 1)
    t.is_(a.ask(STAT, s(t.path("none"))).u8(), 0)
    t.is_(a.ask(STAT, s(t.path())).u8(), 2)
    a.fine(WRITE, s(f) + s(b"again\n"))  # (over the one there)
    t.is_(a.ask(STAT, s(f)).u8(), 1)
    a.fine(MKDIR, s(t.path("deep", "er")) + b"\1")
    a.fine(CREATE, s(t.path("deep", "er", "new.cpp")))
    if a.ask(CREATE, s(t.path("deep", "er", "new.cpp"))).u8():
        raise Failed("a file made over one there")
    a.fine(RENAME, s(t.path("deep", "er", "new.cpp")) + s(t.path("deep", "er", "main.cpp")))
    r = a.ask(LIST, s(t.path("deep", "er")))
    t.is_((r.u8(), r.u32(), r.str(), r.u8()), (1, 1, "main.cpp", 1))
    r = a.ask(REALPATH, s(t.path("deep", ".", "er", "..", "er", "main.cpp")))
    t.is_((r.u8(), r.str()), (1, t.path("deep", "er", "main.cpp")))


def test_a_read_only_file(t):
    f = os.path.join(t.dir, "kept.txt")
    with open(f, "w") as h:
        h.write("kept\n")
    os.chmod(f, 0o444)
    r = t.a.ask(STAT, s(t.path("kept.txt")))
    r.take(17)
    t.is_(r.u32() & 0o222, 0)  # (what blit goes by, to ask first)
    t.a.fine(WRITE, s(t.path("kept.txt")) + s(b"changed\n"))
    with open(f) as h:
        t.is_(h.read(), "changed\n")
    t.is_(os.stat(f).st_mode & 0o222, 0)
    os.chmod(f, 0o666)


def test_a_save_over_what_it_says(t):
    # (kWritePart's kChecked: the file as it was at a time (1), or none (2), and how it went:
    # 0 written, 1 read-only, 3 changed, 4 gone, 5 one there.)
    f, name = t.path("save.txt"), os.path.join(t.dir, "save.txt")
    number = iter(range(1, 100))

    def save(want, when, force=0):
        r = t.a.ask(WRITE_PART, u32(next(number)) + b"\7" + s(f) + struct.pack("<BqB", want, when, force) + s(b"mine\n"))
        ok, _, now, how = r.u8(), r.str(), r.i64(), r.u8()
        t.is_(ok, 1 if how == 0 else 0)
        return how, now

    how, when = save(2, 0)
    t.is_(how, 0)
    t.is_(save(2, 0), (5, when))
    how, when = save(1, when)
    t.is_(how, 0)
    with open(name, "w") as h:
        h.write("theirs\n")
    os.utime(name, (1700000000, 1700000000))
    how, now = save(1, when)
    t.is_((how, now // 1000000000), (3, 1700000000))
    with open(name) as h:
        t.is_(h.read(), "theirs\n")
    os.chmod(name, 0o444)
    t.is_(save(1, now)[0], 1)
    how, when = save(1, now, 1)
    t.is_(how, 0)
    with open(name) as h:
        t.is_(h.read(), "mine\n")
    os.chmod(name, 0o666)
    os.remove(name)
    t.is_(save(1, when)[0], 4)
    t.is_(os.path.exists(name), False)


def test_a_long_path(t):
    deep = ["a long folder name of some forty characters"] * 7
    a = t.a
    a.fine(MKDIR, s(t.path(*deep)) + b"\1")
    a.fine(WRITE, s(t.path(*deep, "x.txt")) + s(b"x"))
    t.is_(a.ask(STAT, s(t.path(*deep, "x.txt"))).u8(), 1)


def test_the_drives(t):
    r = t.a.ask(LIST, s("/"))
    ok, n = r.u8(), r.u32()
    names = [(r.str(), r.u8()) for _ in range(n)]
    if not ok or ("C:", 2) not in names:
        raise Failed("the drives are %r" % names)


def tree(t):
    for name, text in {
        "proj/main.cpp": "int main() {\r\n    return needle();\r\n}\r\n",
        "proj/sub/other.cpp": "// a needle\r\n",
        "proj/.gitignore": "out/\r\n",
        "proj/out/made.cpp": "needle\r\n",
    }.items():
        f = os.path.join(t.dir, *name.split("/"))
        os.makedirs(os.path.dirname(f), exist_ok=True)
        with open(f, "w", newline="") as h:
            h.write(text)


def test_search(t):
    tree(t)
    r = t.a.ask(WALK, s(t.path("proj")) + b"\1\0" + u32(1000) + u32(0))
    walk, cut, n = r.u32(), r.u8(), r.u32()
    files = sorted((r.str(), i) for i in range(n))
    t.is_([f for f, _ in files], ["main.cpp", "sub/other.cpp"])
    r = t.a.ask(GREP, u32(walk) + u32(0) + s("needle") + struct.pack("<QI", 1 << 20, 100))
    r.u8()
    hits = sorted((r.u32(), r.u32(), r.u32(), r.str()) for _ in range(r.u32()))
    by = dict((i, f) for f, i in files)
    t.is_(sorted((by[f], line + 1, text.strip()) for f, line, _, text in hits), [("main.cpp", 2, "return needle();"), ("sub/other.cpp", 1, "// a needle")])


def test_programs(t):
    a = t.a
    st, out, err = a.run(["cmd", "/c", "echo hello & echo wrong 1>&2 & exit 3"])
    t.is_((st, out.strip(), err.strip()), (3, b"hello", b"wrong"))
    st, out, err = a.run(["cmd", "/c", "cd"], cwd=t.path())
    t.is_((st, out.strip().decode().lower()), (0, t.path()[1:].replace("/", "\\").lower()))
    st, out, err = a.run(["cmd", "/c", "echo %BLIT_X%"], env=["BLIT_X=a b"])
    t.is_(out.strip(), b"a b")
    r = a.ask(SPAWN, u32(9999) + s("") + u32(1) + s("no-such-program") + u32(0) + b"\0")
    t.is_(r.u8(), 0)
    # (A batch file, as many tools there are; and one that is stopped.)
    with open(os.path.join(t.dir, "say it.bat"), "w", newline="") as h:
        h.write("@echo off\r\necho [%~1] [%~2]\r\n")
    st, out, err = a.run([t.path("say it.bat"), "a b", "c"])
    t.is_((st, out.strip()), (0, b"[a b] [c]"))
    p = a.program(["cmd", "/c", "ping -n 60 127.0.0.1 >nul"])
    a.send(KILL, u32(p) + struct.pack("<i", 15))
    a.wait(lambda: a.exits.pop(p, None) is not None, 10)


def test_what_it_types_in(t):
    st, out, _ = t.a.run(["findstr", "b"], stdin=b"abc\r\nd\r\nb\r\n")
    t.is_((st, out.split()), (0, [b"abc", b"b"]))


def test_much_output(t):
    with open(os.path.join(t.dir, "much.txt"), "wb") as h:
        h.write(b"0123456789abcde\n" * 200000)
    st, out, _ = t.a.run(["cmd", "/c", "type much.txt"], cwd=t.path())
    t.is_((st, len(out)), (0, 3200000))


def test_a_shell(t):
    """What blit writes for sh there: Git for Windows's."""
    t.sh()
    st, out, err = t.a.run(["sh", "-c", 'cd "$1" && printf "%s\\n" "$2" > "x y" && cat "x y" && uname -s | cut -c1-5', "sh", t.path(), "it's \"so\" $HOME"])
    t.is_((st, out.decode().splitlines(), err), (0, ["it's \"so\" $HOME", "MINGW"], b""))
    # A build's line, as blit writes it: the PATH in Windows's own order, a folder of the project's before it.
    os.makedirs(os.path.join(t.dir, "to ols"), exist_ok=True)
    with open(os.path.join(t.dir, "to ols", "mine"), "w", newline="\n") as h:
        h.write("#!/bin/sh\necho mine \"$1\"\n")
    st, out, err = t.a.run(["/bin/sh", "-c", 'exec "${SHELL:-/bin/sh}" -lc "$1"', "sh",
                            "export PATH='%s':\"$PATH\"; mine '%s'; shopt -q login_shell && echo login; command -v find" % (t.path("to ols"), t.path("x y"))])
    t.is_((st, out.decode().splitlines()[0], b"login" in out, err), (0, "mine " + t.path("x y")[1:], False, b""))


def test_sqlite(t):
    import sqlite3

    c = sqlite3.connect(os.path.join(t.dir, "d.db"))
    c.execute("create table x(a, b)")
    c.execute("insert into x values (1, 'two')")
    c.commit()
    c.close()
    r = t.a.ask(QUERY, s(t.path("d.db")) + s("select * from x") + struct.pack("<Q", 10))
    st, err = r.u8(), r.str()
    t.is_((st, err), (0, ""))
    r.u8()
    t.is_([r.str() for _ in range(r.u32())], ["a", "b"])
    t.is_((r.u64(), r.str(), r.str()), (1, "1", "two"))


def test_the_machine(t):
    r = t.a.ask(SAMPLE, u32(5))
    ok, err = r.u8(), r.str()
    if not ok:
        raise Failed(err)
    if len(r.bytes()) < 100:
        raise Failed("no figures")


def test_the_recycle_bin(t):
    if t.wine:
        raise Skipped("Wine's shell does not say where it puts what it deletes")
    a = t.a
    with open(os.path.join(t.dir, "gone.txt"), "w") as h:
        h.write("gone\n")
    r = a.fine(TRASH, s(t.path("gone.txt")))
    where = r.str()
    if "$Recycle.Bin" not in where and "$RECYCLE.BIN" not in where:
        raise Failed("it went to %r" % where)
    t.is_(os.path.exists(os.path.join(t.dir, "gone.txt")), False)
    a.fine(UNTRASH, s(where) + s(t.path("gone.txt")))
    with open(os.path.join(t.dir, "gone.txt")) as h:
        t.is_(h.read(), "gone\n")


def test_a_terminal(t):
    if t.wine:
        raise Skipped("Wine's console draws nothing here")
    a = t.a
    p = a.program(["powershell", "-NoLogo", "-NoProfile"], cwd=t.path(), pty=(24, 80))
    seen = lambda: a.out.get((p, 1), b"").decode("utf-8", "replace")
    a.wait(lambda: "PS " in seen(), 60)
    a.send(STDIN, u32(p) + s("echo ('ty' + 'ped')\r"))
    a.wait(lambda: "typed" in seen(), 30)
    a.send(RESIZE, u32(p) + u32(30) + u32(100))
    a.send(STDIN, u32(p) + s("echo \"$([Console]::WindowWidth) wide\"\r"))
    a.wait(lambda: "100 wide" in seen(), 30)
    a.send(STDIN, u32(p) + s("exit 4\r"))
    t.is_(a.wait(lambda: a.exits.get(p), 30), 4)


def test_it_outlives_the_connection(t):
    """A program kept running while no blit is there, taken back by the next."""
    env, t.env = t.env, dict(t.env, BLIT_AGENT_RUN=(lambda p: "Z:" + p if t.wine else p)(os.path.join(tempfile.gettempdir(), "blit-run-%d" % os.getpid())))
    try:
        a = Agent(t, ["--attach"], session="kept")
        t.need("lasting agent", a.lasting)
        p = a.program(["cmd", "/c", "echo first & ping -n 7 127.0.0.1 >nul & echo second & exit 5"], cwd=t.path(), flags=KEEP | WORK)
        a.wait(lambda: b"first" in a.out.get((p, 1), b""))
        had = len(a.out[p, 1])
        a.p.kill()
        a.p.wait()
        time.sleep(1)
        b = Agent(t, ["--attach"], session="kept")
        t.is_(b.pid, a.pid)
        r = b.ask(RESUME, u32(1) + u32(p) + struct.pack("<QQ", had, 0))
        t.is_((r.u32(), r.u32(), r.u8()), (1, p, 1))
        t.is_(b.wait(lambda: b.exits.get(p)), 5)
        t.is_(b.out[p, 1].strip(), b"second")
        b.ask(GOODBYE, b"\0")
        b.end()
    finally:
        t.env = env


CMAKE = """cmake_minimum_required(VERSION 3.20)
project(hi CXX)
add_executable(hi main.cpp)
"""


def test_a_build_with_msvc(t):
    """A CMake project configured, built and run, in the environment of Visual Studio's own prompt, which the agent gives a build."""
    if t.wine:
        raise Skipped("no Visual Studio under Wine")
    a = t.a
    t.need("CMake", a.ask(WHICH, s("cmake")).str())
    d = os.path.join(t.dir, "hi there")
    os.makedirs(d)
    with open(os.path.join(d, "CMakeLists.txt"), "w") as h:
        h.write(CMAKE)
    with open(os.path.join(d, "main.cpp"), "w", newline="") as h:
        h.write('#include <cstdio>\r\nint main() {\r\n    std::printf("built by %d\\n", _MSC_VER / 100);\r\n}\r\n')
    at = t.path("hi there")
    st, out, err = a.run(["cmake", "-S", at, "-B", at + "/build", "-DCMAKE_BUILD_TYPE=Debug", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON"], cwd=at, seconds=300)
    t.need("Visual Studio", b"No CMAKE_CXX_COMPILER" not in err)
    t.is_((st, err if st else b""), (0, b""))
    if b"MSVC" not in out:
        raise Failed("not MSVC: %r" % out)
    st, out, err = a.run(["cmake", "--build", at + "/build", "--config", "Debug"], cwd=at, seconds=300)
    t.is_((st, out if st else b""), (0, b""))
    exe = next(os.path.join(r, f) for r, _, fs in os.walk(os.path.join(d, "build")) for f in fs if f == "hi.exe")
    st, out, _ = a.run(["/" + exe.replace("\\", "/")])
    t.is_((st, out.strip()), (0, b"built by 19"))
    with open(os.path.join(d, "main.cpp"), "a", newline="") as h:
        h.write("int wrong = missing;\r\n")
    st, out, err = a.run(["cmake", "--build", at + "/build", "--config", "Debug"], cwd=at, seconds=300)
    if not st or b"error C2065" not in out:
        raise Failed("the error is not told: %d %r" % (st, out))
    print("      as MSVC says it: " + next(l for l in out.decode("utf-8", "replace").splitlines() if "C2065" in l).strip())


def alone(case, t):
    try:
        case(t)
        print("ok    " + case.__name__)
    except Exception:
        t.log.seek(0)
        print(t.log.read().decode("utf-8", "replace"))
        raise
    finally:
        t.a.end()


# ---------------------------------------------------------------- through ssh

def bootstrap(host):
    """The agent started on `host` as blit does it: src/core/windowshost.cpp's script, the agent copied when it asks."""
    def start(t, args):
        text = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "core", "windowshost.cpp"), encoding="utf-8").read()
        parts = re.search(r"kScript =\n(.*?);\n\n", text, re.S).group(1)
        script = "".join(json.loads(l.strip()) for l in parts.splitlines()).replace("@DIR@", "$env:LOCALAPPDATA+'\\blit test'")
        command = re.search(r'return "(powershell [^"]*-EncodedCommand )"', text).group(1)
        p = subprocess.Popen(["ssh", "-T", "-o", "BatchMode=yes", "-o", "StrictHostKeyChecking=accept-new", host,
                              command + base64.b64encode(script.encode("utf-16-le")).decode()], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=t.log, bufsize=0)

        def line():
            got = b""
            while not got.endswith(b"\n"):
                c = p.stdout.read(1)
                if not c:
                    t.log.seek(0)
                    raise Failed("ssh ended (%s): %r, %r" % (p.wait(), got, t.log.read()))
                got += c
            return got[:-1].decode()

        said = [line(), line()]
        body = open(t.agent, "rb").read()
        p.stdin.write(b"blit-agent-windows-x86_64-%s.exe\n" % hashlib.sha256(body).hexdigest()[:16].encode())
        said.append(line())
        if said[-1] == "BLIT-NEED":
            p.stdin.write(b"%d %s\n" % (len(body), hashlib.sha256(body).hexdigest().encode()))
            left = memoryview(body)
            while left:
                left = left[p.stdin.write(left):]
        said.append(line())
        t.said = said
        p.stdout = os.fdopen(os.dup(p.stdout.fileno()), "rb")
        return p
    return start


def over_ssh(t):
    """Copied, then found there; and a lasting agent, which the second connection comes back to."""
    t.is_(t.said[1:], ["BLIT Windows x86_64", "BLIT-NEED", "BLIT-START"])
    a = t.a
    t.need("lasting agent", a.lasting)
    st, out, _ = a.run(["cmd", "/c", "echo %USERNAME%"])
    t.is_((st, out.strip().decode()), (0, os.environ["USERNAME"]))
    a.p.kill()
    a.p.wait()
    t.a = Agent(t)
    t.is_(t.said[2:], ["BLIT-HAVE", "BLIT-START"])
    t.is_(t.a.pid, a.pid)


# ---------------------------------------------------------------- in WSL

def in_wsl(distro, linux):
    """The Linux agent as src/core/hops.cpp's wsl row runs one."""
    def start(t, args):
        at = subprocess.run(["wsl.exe", "-d", distro, "--exec", "wslpath", "-a", os.path.abspath(linux).replace("\\", "/")], capture_output=True, text=True).stdout.strip()
        return subprocess.Popen(["wsl.exe", "-d", distro, "--exec", "/bin/sh", "-c", 'exec "$0" "$@"', at, *args], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=t.log)
    return start


def wsl_builds_and_debugs(t):
    a = t.a
    if "Linux" not in a.system:
        raise Failed("it is %r" % a.system)
    script = r"""set -e; rm -rf "$1"; mkdir -p "$1"; cd "$1"; printf '%s' "$2" > CMakeLists.txt
printf '#include <cstdio>\nint main() {\n    int seven = 7;\n    std::printf("built in WSL %%d\\n", seven);\n}\n' > main.cpp
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug; cmake --build build; ./build/hi"""
    at = a.home + "/blit agent test"
    st, out, err = a.run(["/bin/sh", "-c", script, "sh", at, CMAKE], seconds=300)
    t.is_((st, out.strip().splitlines()[-1:], err if st else b""), (0, [b"built in WSL 7"], b""))
    # gdb, spoken to as blit's debugger does (the Debug Adapter Protocol): stopped at a line, a variable read, and to the end.
    p = a.program(["gdb", "-q", "-i", "dap"], cwd=at)
    seq = iter(range(1, 100))

    def told(want):
        b, all_ = a.out.get((p, 1), b""), []
        while (m := re.match(rb"\s*(?:[^\n]*\n)*?Content-Length: (\d+)\r\n\r\n", b)) and len(b) >= m.end() + int(m.group(1)):
            all_.append(json.loads(b[m.end():m.end() + int(m.group(1))]))
            b = b[m.end() + int(m.group(1)):]
        return next((x for x in all_ if want(x)), None)

    def ask(command, wait=True, **arguments):
        n = next(seq)
        b = json.dumps({"seq": n, "type": "request", "command": command, "arguments": arguments}).encode()
        a.send(STDIN, u32(p) + s(b"Content-Length: %d\r\n\r\n%s" % (len(b), b)))
        if wait:
            r = a.wait(lambda: told(lambda x: x["type"] == "response" and x["request_seq"] == n), 60)
            if not r["success"]:
                raise Failed("%s: %r" % (command, r))
            return r.get("body")

    event = lambda name: a.wait(lambda: told(lambda x: x["type"] == "event" and x["event"] == name), 60).get("body", {})
    ask("initialize", adapterID="gdb", linesStartAt1=True, columnsStartAt1=True)
    event("initialized")
    ask("evaluate", expression='file "%s/build/hi"' % at, context="repl")
    ask("setBreakpoints", source={"path": at + "/main.cpp"}, breakpoints=[{"line": 4}])
    ask("launch", wait=False, cwd=at)
    ask("configurationDone")
    stopped = event("stopped")
    frame = ask("stackTrace", threadId=stopped["threadId"])["stackFrames"][0]
    t.is_((frame["line"], frame["source"]["path"]), (4, at + "/main.cpp"))
    t.is_(ask("evaluate", expression="seven", frameId=frame["id"])["result"], "7")
    ask("continue", threadId=stopped["threadId"])
    t.is_(event("exited")["exitCode"], 0)
    ask("disconnect", wait=False)
    a.run(["rm", "-rf", at])


def main(args):
    wine, strict = [], False
    if args[:1] == ["--ssh"]:
        return alone(over_ssh, T([], args[2], True, bootstrap(args[1])))
    if args[:1] == ["--wsl"]:
        return alone(wsl_builds_and_debugs, T([], args[2], True, in_wsl(args[1], args[2])))
    while args and args[0].startswith("--"):
        o = args.pop(0)
        if o == "--wine":
            wine = args.pop(0).split()
        elif o == "--all":
            strict = True
        else:
            sys.exit("what is %s?" % o)
    if not args:
        sys.exit(__doc__)
    t = T(wine, args[0], strict)
    failed = []
    for name, case in list(globals().items()):
        if not name.startswith("test_") or (args[1:] and name[5:] not in args[1:]):
            continue
        began = time.monotonic()
        try:
            case(t)
            print("ok    %s (%.1f s)" % (name[5:], time.monotonic() - began))
        except Skipped as e:
            print("skip  %s: %s" % (name[5:], e))
        except Exception as e:
            failed.append(name[5:])
            print("FAIL  %s: %s: %s" % (name[5:], type(e).__name__, e))
            if t.a.gone:
                t.a = Agent(t)
        sys.stdout.flush()
    t.a.end()
    t.log.seek(0)
    said = t.log.read().decode("utf-8", "replace").strip()
    if said and failed:
        print("the agent said:\n" + said)
    t.log.close()
    shutil.rmtree(t.dir, ignore_errors=True)
    sys.exit("failed: " + ", ".join(failed) if failed else 0)


if __name__ == "__main__":
    main(sys.argv[1:])
