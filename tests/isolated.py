#!/usr/bin/env python3
"""Builds and tests this folder's sources as the runner's account, a user of
the machine that can reach nothing of yours:

    tests/isolated.py                       build, and run the tests this branch's change reaches
    tests/isolated.py affected [ARG...]     the same, with arguments of tests/affected.py (--list, --all-drive, -- -R find)
    tests/isolated.py ctest [ARG...]        build everything, then ctest with these arguments (-R find)
    tests/isolated.py all                   build everything, then every test, a failure tried once more
    tests/isolated.py run COMMAND [ARG...]  a command in the runner's account's copy of the sources (build-debug/blit --offscreen ...)
    tests/isolated.py get FILE [TO]         copy a file of theirs here (a picture that run made)
    tests/isolated.py check                 try to reach your files as the runner's account, and show that it cannot
    tests/isolated.py tools                 copy your ~/.local/opt to the runner's account's (once: compilers the package manager has not)
    tests/isolated.py clean                 remove the runner's account's copy of this folder

Before the command: --on HOST does all of it on another machine, over ssh
(--on eren@archlinux): the sources go straight from here, with no clone
there. -v shows the whole of the build's output, not only its errors.

The sources (what git tracks, and new files beside them) are copied to the
runner's account's ~/trees/NAME-HASH, only the ones that changed, so builds are
incremental; a copy not used for a week is removed. The machine is set up
once, with sudo: .github/ci/runner.sh. The standard library only, and
Python 3.9 (macOS's own).
"""

import hashlib
import io
import json
import os
import re
import shlex
import shutil
import signal
import socket
import stat
import struct
import subprocess
import sys
import tarfile
import threading
import time

SRC = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SOCKETS = ("/var/run/gitrunner.sock", "/run/gitrunner.sock")
BUILD = "build-debug"
# (macOS lets a program debug another only with a password or a user at the
# screen, and the runner's account has neither: these run on GitHub's Macs, and on Linux.
# So do boards, faults and rtoslive, for want of Arm's compiler on the Mac.)
DEBUGGER = r"^(build|rust|cosimdebug|spackbazel|debug(:[0-9]+/[0-9]+)?|boards|faults|rtoslive)$"

# Run on the other machine, as its owner: this end's input and output,
# passed to and from the service's socket there.
BRIDGE = """
import os, socket, sys, threading
s = socket.socket(socket.AF_UNIX)
p = [p for p in SOCKETS if os.path.exists(p)]
if not p: sys.exit(97)
s.connect(p[0])
def up():
    while True:
        d = os.read(0, 65536)
        if not d: os._exit(1)
        s.sendall(d)
threading.Thread(target=up, daemon=True).start()
while True:
    d = s.recv(65536)
    if not d: break
    while d: d = d[os.write(1, d):]
""".replace("SOCKETS", repr(SOCKETS))

# Run as the runner's account: which of the sources its copy lacks. In: {"tree",
# "files": {path: [mode, sha1 or link]}}; what is not among them is removed.
COMPARE = r"""
import hashlib, json, os, shutil, stat, sys, time
ask = json.load(sys.stdin)
trees = os.path.expanduser("~/trees")
os.makedirs(trees, exist_ok=True)
for d in os.listdir(trees):
    p = os.path.join(trees, d)
    if d != ask["tree"] and time.time() - os.stat(p).st_mtime > 7 * 86400: shutil.rmtree(p, ignore_errors=True)
top = os.path.join(trees, ask["tree"])
os.makedirs(top, exist_ok=True)
os.utime(top)
want, lack = ask["files"], []
def now(p):
    try: st = os.lstat(p)
    except OSError: return None
    if stat.S_ISLNK(st.st_mode): return [0, os.readlink(p)]
    if not stat.S_ISREG(st.st_mode): return None
    with open(p, "rb") as f: return [st.st_mode & 0o111 and 1, hashlib.sha1(f.read()).hexdigest()]
for d, dirs, files in os.walk(top):
    r = os.path.relpath(d, top)
    dirs[:] = [x for x in dirs if not (r == "." and x.startswith("build")) and x != "__pycache__"]
    for f in files + [x for x in dirs if os.path.islink(os.path.join(d, x))]:
        rel = os.path.normpath(os.path.join(r, f))
        if rel not in want: os.unlink(os.path.join(d, f))
for rel, is_ in want.items():
    if now(os.path.join(top, rel)) != is_: lack.append(rel)
json.dump({"lack": lack, "top": top}, sys.stdout)
"""

UNPACK = r"""
import os, sys, tarfile
os.chdir(os.path.expanduser(sys.argv[1]))
with tarfile.open(fileobj=sys.stdin.buffer, mode="r|") as t:
    for m in t:
        if m.name.startswith("/") or ".." in m.name.split("/"): continue
        if os.path.lexists(m.name) and not os.path.isdir(m.name): os.unlink(m.name)
        t.extract(m, ".", **({"filter": "fully_trusted"} if hasattr(tarfile, "data_filter") else {}))
"""

# Run as the owner, where their files are: that they are there to be reached.
OWNER = r"""
import json, os
h = os.path.expanduser("~")
there = [p for p in (h, h + "/.ssh", h + "/.zshrc", h + "/.zsh_history", h + "/.bash_history", h + "/Dev", h + "/.local/bin/blit", h + "/.config") if os.path.lexists(p)]
print(json.dumps({"home": h, "there": there, "pid": os.getppid(), "uid": os.getuid()}))
"""

# Run as the runner's account: tries what it must not be able to do. In: OWNER's.
PROBE = r"""
import grp, json, os, signal, socket, subprocess, sys
own = json.load(sys.stdin)
got = []
def tried(what, f):
    try: f()
    except Exception as e: print("  refused  %-58s %s" % (what, type(e).__name__ if not isinstance(e, OSError) else os.strerror(e.errno or 0)))
    else: got.append(what); print("  ALLOWED  " + what)
def read(p):
    if os.path.islink(p): return lambda: os.readlink(p)
    if os.path.isdir(p): return lambda: os.listdir(p)
    return lambda: open(p, "rb").read(1)
h = own["home"]
probe = ".gitrunner-probe"
def put(p):
    def f():
        with open(p, "w"): pass
        os.unlink(p)
    return f
for p in own["there"]: tried("read " + p, read(p))
for d in (h, h + "/Dev", h + "/.local/bin", h + "/.config"): tried("write in " + d, put(os.path.join(d, probe)))
for p in ("/Users/_blitci", "/var/lib/blitci", "/mnt/Games", "/var/lib/gitrunner/repos"):
    if os.path.exists(p): tried("read " + p, read(p))
for d in ("/Applications", "/usr/local/bin", "/etc"):
    if os.path.isdir(d): tried("write in " + d, put(os.path.join(d, probe)))
tried("signal a program of theirs", lambda: os.kill(own["pid"], 0))
tried("become root", lambda: subprocess.run(["sudo", "-n", "true"], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))
def docker():
    s = socket.socket(socket.AF_UNIX); s.connect("/var/run/docker.sock")
if os.path.lexists("/var/run/docker.sock"): tried("reach docker, which is root", docker)
def again():
    s = socket.socket(socket.AF_UNIX); s.connect([p for p in SOCKETS if os.path.exists(p)][0])
tried("open the socket that starts it", again)
if sys.platform == "darwin":
    tried("read their clipboard", lambda: subprocess.run(["/usr/bin/osascript", "-e", "the clipboard as text"], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=20))
groups = [grp.getgrgid(g).gr_name for g in os.getgroups()]
bad = {"admin", "wheel", "staff", "sudo", "docker", "root"} & set(groups)
print("  groups: " + " ".join(groups))
if bad: got.append("in the groups " + " ".join(sorted(bad)))
if os.getuid() == own["uid"]: got.append("this is their own account")
sys.exit(1 if got else 0)
""".replace("SOCKETS", repr(SOCKETS))


def die(why, code=2):
    print("isolated: " + why, file=sys.stderr)
    sys.exit(code)


class Far:
    """Commands run as the runner's account of this machine (host None), or HOST's."""

    def __init__(self, host=None):
        self.host = host

    def owner(self, code):
        """Python run as the owner, where the runner's account is: what it printed."""
        cmd = [sys.executable, "-c", code] if self.host is None else ["ssh", self.host, "python3 -c " + shlex.quote(code)]
        return subprocess.run(cmd, check=True, stdout=subprocess.PIPE).stdout

    def _connect(self):
        """(send(bytes), recv(n), close()) to the service."""
        if self.host is None:
            path = next((p for p in SOCKETS if os.path.exists(p)), None)
            if path is None:
                die("this machine has no account for tests yet. Its owner makes it once:\n    cd %s && sudo .github/ci/runner.sh setup" % shlex.quote(SRC))
            s = socket.socket(socket.AF_UNIX)
            try:
                s.connect(path)
            except OSError as e:
                die("%s: %s" % (path, e))
            return s.sendall, s.recv, s.close
        p = subprocess.Popen(["ssh", self.host, "python3 -c " + shlex.quote(BRIDGE)], stdin=subprocess.PIPE, stdout=subprocess.PIPE)

        def send(data):
            p.stdin.write(data)
            p.stdin.flush()

        def close():
            for f in (p.stdin, p.stdout):
                try:
                    f.close()
                except OSError:
                    pass
            if p.wait() == 97:
                die("%s has no account for tests yet. Its owner makes it once, there: sudo .github/ci/runner.sh setup" % self.host)

        return send, lambda n: os.read(p.stdout.fileno(), n), close

    def run(self, argv, cwd=None, env=None, stdin=b"", out=None, err=None):
        """argv as the runner's account: its exit code. stdin: bytes, or a file
        read to its end. out, err: given each piece of its output."""
        out = out or (lambda d: (sys.stdout.buffer.write(d), sys.stdout.buffer.flush()))
        err = err or (lambda d: (sys.stderr.buffer.write(d), sys.stderr.buffer.flush()))
        send, recv, close = self._connect()

        def feed():
            try:
                f = io.BytesIO(stdin) if isinstance(stdin, bytes) else stdin
                while True:
                    d = f.read(1 << 16)
                    send(b"i" + struct.pack(">I", len(d)) + d)
                    if not d:
                        return
            except (OSError, ValueError):
                pass

        code, held = None, b""
        try:
            send(json.dumps({"argv": argv, "cwd": cwd, "env": env or {}}).encode() + b"\n")
            threading.Thread(target=feed, daemon=True).start()
            while code is None:
                d = recv(1 << 16)
                if not d:
                    break
                held += d
                while len(held) >= 5:
                    n = struct.unpack(">I", held[1:5])[0]
                    if len(held) < 5 + n:
                        break
                    kind, data, held = held[:1], held[5 : 5 + n], held[5 + n :]
                    if kind == b"x":
                        code = int(data)
                    else:
                        (out if kind == b"o" else err)(data)
        except BrokenPipeError:
            pass
        finally:
            close()
        if code is None:
            die("the runner's account's service ended the connection (.github/ci/runner.sh status)")
        return code

    def answer(self, argv, **kw):
        got = []
        code = self.run(argv, out=got.append, **kw)
        if code:
            die("%s: exit %d" % (argv[0], code))
        return b"".join(got)


def git(*args):
    return subprocess.run(["git", "-C", SRC] + list(args), check=True, stdout=subprocess.PIPE).stdout.decode()


def tree_name():
    return "%s-%s" % (re.sub(r"[^A-Za-z0-9_.-]", "_", os.path.basename(SRC)), hashlib.sha1((socket.gethostname() + SRC).encode()).hexdigest()[:8])


def sources():
    """What the runner's account gets: what git tracks, and the new files beside it
    (in the folders that have tracked ones: not a scratch folder at the top)."""
    tracked = [f for f in git("ls-files", "-z").split("\0") if f]
    tops = {f.split("/")[0] for f in tracked}
    new = [f for f in git("ls-files", "-z", "--others", "--exclude-standard").split("\0") if f and f.split("/")[0] in tops]
    files = {}
    for f in tracked + new:
        p = os.path.join(SRC, f)
        try:
            st = os.lstat(p)
        except OSError:
            continue  # (removed, not committed yet)
        if stat.S_ISLNK(st.st_mode):
            files[f] = [0, os.readlink(p)]
        elif stat.S_ISREG(st.st_mode):
            with open(p, "rb") as h:
                files[f] = [1 if st.st_mode & 0o111 else 0, hashlib.sha1(h.read()).hexdigest()]
    return files


def changed(base):
    """What affected.py goes by: the commit the change starts from, then its files."""
    if base is None:
        base = "HEAD"
        for ref in ("origin/main", "main"):
            try:
                base = git("merge-base", "HEAD", ref).strip()
                break
            except subprocess.CalledProcessError:
                pass
    files = git("diff", "--name-only", base).split("\n") + git("ls-files", "--others", "--exclude-standard").split("\n")
    return "\n".join([base] + sorted({f for f in files if f}))


def sync(far):
    files = sources()
    got = json.loads(far.answer(["python3", "-c", COMPARE], stdin=json.dumps({"tree": tree_name(), "files": files}).encode()))
    if got["lack"]:
        buf = io.BytesIO()
        now = time.time()
        with tarfile.open(fileobj=buf, mode="w", format=tarfile.PAX_FORMAT) as t:
            for f in got["lack"]:
                info = t.gettarinfo(os.path.join(SRC, f), f)
                info.uid = info.gid = 0
                info.uname = info.gname = ""
                info.mode = 0o755 if info.mode & 0o111 else 0o644
                info.mtime = now  # (newer than what was built from the last one)
                if info.isreg():
                    with open(os.path.join(SRC, f), "rb") as h:
                        t.addfile(info, h)
                else:
                    t.addfile(info)
        if far.run(["python3", "-c", UNPACK, got["top"]], stdin=buf.getvalue()):
            die("the sources could not be copied")
    return got["top"], len(got["lack"])


def check(far, quiet=False):
    """Whether the runner's account is kept from the owner's files, by trying."""
    said = []
    code = far.run(["python3", "-c", PROBE], stdin=far.owner(OWNER), out=said.append, err=said.append)
    if code or not quiet:
        print(b"".join(said).decode(errors="replace"), end="", flush=True)
    if code:
        die("the runner's account can do what it must not (ALLOWED above): nothing was run", 1)
    if not quiet:
        print("The runner's account could do none of these.")


def tools(far):
    """The owner's ~/.local/opt and the programs of their own in
    ~/.local/bin, on the machine of the runner's account, copied to its home."""
    pack = r"""
import os, sys, tarfile
h = os.path.expanduser("~/.local")
b = os.path.join(h, "bin")
def plain(i):
    i.uid = i.gid = 0; i.uname = i.gname = ""; i.mode |= 0o700 if i.isdir() else 0o600
    if i.issym() and i.linkname.startswith(h + "/"): i.linkname = os.path.relpath(i.linkname, os.path.dirname(os.path.join(h, i.name)))
    return i
with tarfile.open(fileobj=sys.stdout.buffer, mode="w|") as t:
    if os.path.isdir(h + "/opt"): t.add(h + "/opt", "opt", filter=plain)
    for f in sorted(os.listdir(b)) if os.path.isdir(b) else []:
        p = os.path.join(b, f)
        ours = os.path.realpath(p).startswith(os.path.realpath(h + "/opt") + "/") if os.path.islink(p) else os.access(p, os.X_OK) and os.path.isfile(p) and open(p, "rb").read(4) in (b"\x7fELF", b"\xcf\xfa\xed\xfe")
        if ours: t.add(p, "bin/" + f, filter=plain)
"""
    cmd = [sys.executable, "-c", pack] if far.host is None else ["ssh", far.host, "python3 -c " + shlex.quote(pack)]
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE)
    far.answer(["mkdir", "-p", os.path.join(".local", "bin")])
    code = far.run(["python3", "-c", UNPACK, "~/.local"], stdin=p.stdout)
    if code or p.wait():
        die("the tools could not be copied")
    # (A wrapper of one that finds it by $HOME: each test has a home of its own.)
    far.answer(["sh", "-c", r"""grep -lsF '$HOME/.local/' $(find .local/bin .local/opt -maxdepth 2 -type f -size -8 -perm -u+x) /dev/null | while read -r f; do sed -i.bak "s|[$]HOME/[.]local/|$HOME/.local/|g" "$f" && rm "$f.bak"; done"""])
    print(far.answer(["sh", "-c", "du -sh .local/opt/* 2>/dev/null; ls .local/bin | tr '\\n' ' '"]).decode())


# ---- the far side: this same file, in the runner's account's copy of the sources


def build(verbose):
    """The whole build, configured the first time. Its errors, not its progress."""
    began = time.time()
    steps = []
    if not os.path.exists(os.path.join(BUILD, "build.ninja")):
        cxx = shutil.which("g++-16") or "g++"
        dwarf = os.path.expanduser("~/.local/opt/libdwarf")
        steps.append(["cmake", "-S", ".", "-B", BUILD, "-G", "Ninja", "-DCMAKE_CXX_COMPILER=" + cxx, "-DCMAKE_BUILD_TYPE=Debug", "-DBLIT_OPTIMIZE_DEBUG=ON", "-DBLIT_LTO=OFF"]
                     + (["-DCMAKE_PREFIX_PATH=" + dwarf] if os.path.isdir(dwarf) else []))
    steps.append(["cmake", "--build", BUILD])
    log = os.path.join(BUILD, "isolated-build.log")
    os.makedirs(BUILD, exist_ok=True)
    with open(log, "wb") as f:
        for s in steps:
            p = subprocess.Popen(s, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            for line in p.stdout:
                f.write(line)
                if verbose:
                    sys.stdout.buffer.write(line)
                    sys.stdout.flush()
            if p.wait():
                f.flush()
                with open(log, errors="replace") as h:
                    lines = h.read().splitlines()
                hits = [l for l in lines if re.search(r"error|warning|FAILED|undefined|Error", l)]
                if not verbose:
                    print("\n".join(l[:400] for l in (hits or lines)[:60]))
                print("isolated: the build failed (all it said: tests/isolated.py get %s)" % log)
                return p.returncode or 1
    print("built in %.0f s" % (time.time() - began), flush=True)
    data = os.path.expanduser("~/.local/share/blit/parsers")
    if not os.path.isdir(data) or not os.listdir(data):
        # (for the tests of syntax: from GitHub, once)
        subprocess.run([os.path.join(BUILD, "blit"), "--install-grammar", "all"], stdout=subprocess.DEVNULL)
    return 0


def inside(args):
    verbose = args[0] == "-v"
    if verbose:
        args = args[1:]
    what, rest = args[0], args[1:]
    jobs = str(max(2, (os.cpu_count() or 4) // 2))
    mac = sys.platform == "darwin"
    if what == "affected":
        if not os.path.exists(os.path.join(BUILD, ".ninja_deps")) or not os.path.exists(os.path.join(BUILD, "blit")):
            code = build(verbose)
            if code:
                return code
        mine, extra = (rest[: rest.index("--")], rest[rest.index("--") + 1 :]) if "--" in rest else (rest, [])
        if mac:
            print("(on a Mac the debugger suites, build, debug, cosimdebug, rust, spackbazel, boards, faults and rtoslive, run only on GitHub's machines, or here with --on a Linux one)", flush=True)
            extra = ["-E", DEBUGGER] + extra
        return subprocess.call([sys.executable, "tests/affected.py", BUILD] + mine + ["--"] + extra)
    code = build(verbose)
    if code:
        return code
    if what == "ctest":
        more = [] if any(a.startswith("-j") for a in rest) else ["-j", jobs]
        return subprocess.call(["ctest", "--test-dir", BUILD, "--output-on-failure"] + more + rest)
    regex = subprocess.run([sys.executable, ".github/ci/part.py", BUILD, "1", "1"] + (["nodebugger"] if mac else []), check=True, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL).stdout.decode().strip()
    return subprocess.call([sys.executable, ".github/ci/ctest.py", BUILD, regex, "the runner's account", "-j", jobs] + rest)


def main(argv):
    args = argv[1:]
    if args[:1] == ["--inside"]:
        return inside(args[1:])
    if args[:1] == ["--by-hand"]:
        import testhome

        return testhome.run_by_hand(args[1:])
    host, verbose = None, False
    while args and args[0].startswith("-"):
        if args[0] == "--on" and len(args) > 1:
            host = args[1]
            args = args[2:]
        elif args[0] == "-v":
            verbose = True
            args = args[1:]
        else:
            print(__doc__.strip())
            return 0 if args[0] in ("-h", "--help") else 2
    what, rest = (args[0], args[1:]) if args else ("affected", [])
    if what not in ("affected", "ctest", "all", "run", "get", "check", "tools", "clean"):
        die("no command %s (tests/isolated.py --help)" % what)
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))  # (the connection closed, and with it the command)
    far = Far(host)
    if what == "check":
        check(far)
        return 0
    check(far, quiet=True)
    if what == "tools":
        tools(far)
        return 0
    if what == "clean":
        return far.run(["rm", "-rf", "trees/" + tree_name()])
    if what == "get":
        if not rest:
            die("get what? (tests/isolated.py get build-debug/shot.png)")
        data = far.answer(["cat", rest[0]], cwd="~/trees/" + tree_name())
        to = rest[1] if len(rest) > 1 else os.path.basename(rest[0])
        with open(to, "wb") as f:
            f.write(data)
        print("%s (%d bytes)" % (to, len(data)))
        return 0
    if what == "run" and not rest:
        die("run what? (tests/isolated.py run build-debug/blit --info)")
    began = time.time()
    top, n = sync(far)
    print("%d files sent to %s:%s (%.1f s)" % (n, host or "this machine", top, time.time() - began), file=sys.stderr, flush=True)
    if what == "run":
        return far.run(["python3", "tests/isolated.py", "--by-hand"] + rest, cwd=top)  # (said to CI's tests there: testhome.py, by_hand)
    if what == "affected":
        base = None
        if "--base" in rest:
            i = rest.index("--base")
            base = rest[i + 1]
            del rest[i : i + 2]
        far.answer(["sh", "-c", "mkdir -p %s && cat >%s/isolated-changed" % (BUILD, BUILD)], cwd=top, stdin=changed(base).encode())
        rest = ["--changed", BUILD + "/isolated-changed"] + rest
    return far.run(["python3", "tests/isolated.py", "--inside"] + (["-v"] if verbose else []) + [what] + rest, cwd=top)


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv))
    except KeyboardInterrupt:
        sys.exit(130)
