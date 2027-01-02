"""blit driven by the tests: `blit --offscreen WxH --drive` (src/app/appdrive.cpp).

A test is a function `test_NAME(t)` in a suite (tests/drive/SUITE.py); t is a
Test: a folder of its own, blit's environment for it, the blits it starts
(each a Blit, ended with the test), and its checks. tests/drive/run.py runs a
suite. The standard library only, and Python 3.9 (macOS's own).

    def test_echo(t):
        b = t.blit("a.txt", size="1200x700")
        b("term;frame;termwait:$;text:echo hi;key:Return;termwait:hi;termlast:$")
        t.check("echo", b.one("termdump"), "$ echo hi|hi|$ @2,2 18x74")

A command answers with the lines blit printed while it ran; on a failure the
whole of what each blit was told and said is printed after it.
"""

import glob
import json
import os
import shutil
import signal
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))  # tests/
sys.path.insert(1, HERE)
import testhome  # noqa: E402
SLOW_STEP = 30  # (seconds: a step that took longer is named)
# A build that checks itself as it runs (the nightly's AddressSanitizer
# build says so: BLIT_SANITIZED) is several times slower: the limits the
# suites set on how long something may take are that many times longer
# (and blit's own timed checks, within: and nbspent:, the same, and
# its waits: App::drive_slowdown). So are those of a build that counts its
# lines (BLIT_COVERAGE), which is otherwise as any other.
SANITIZED = bool(os.environ.get("BLIT_SANITIZED"))
SLOWDOWN = 10 if SANITIZED else 20 if os.environ.get("BLIT_COVERAGE") else 1
# How long one answer of blit's may take (a step of a script, its start)
# and one test may take, in seconds, before it is failed and the suite goes
# on (a hang fails its test, not the run): many times what any takes on
# GitHub's machines (the slowest step, about 60 s; the slowest test, about
# 60 s), times SLOWDOWN. BLIT_DRIVE_STEP_TIMEOUT and BLIT_DRIVE_TEST_TIMEOUT
# set them (0: none).
STEP_TIMEOUT = float(os.environ.get("BLIT_DRIVE_STEP_TIMEOUT") or 300) * SLOWDOWN
TEST_TIMEOUT = float(os.environ.get("BLIT_DRIVE_TEST_TIMEOUT") or 600) * SLOWDOWN


def sanitizer_report(pid):
    """What a sanitizer wrote of the blit with this pid, where its reports go
    to files (ASAN_OPTIONS and UBSAN_OPTIONS' log_path, as the nightly sets
    them): the first lines, to say why it ended."""
    out = []
    for var in ("ASAN_OPTIONS", "UBSAN_OPTIONS", "TSAN_OPTIONS"):
        for opt in os.environ.get(var, "").split(":"):
            if opt.startswith("log_path="):
                for f in glob.glob(opt[len("log_path="):] + "*.%d" % pid):
                    try:
                        with open(f, errors="replace") as h:
                            out += h.read().splitlines()[:40]
                    except OSError:
                        pass
    return out


CRASHES = (signal.SIGSEGV, signal.SIGBUS, signal.SIGABRT, signal.SIGILL, signal.SIGFPE)


def crash_report(binary, env, pid):
    """What blit's own handler wrote of the blit with this pid as it crashed
    (BLIT_CRASH_DIR), its frames named by another blit: its lines."""
    out = []
    for f in glob.glob(os.path.join(env.get("BLIT_CRASH_DIR") or os.devnull, "blit-*-%d.crash" % pid)):
        try:
            said = subprocess.run([binary, "--clean", "--offscreen", "400x300", "--shot", f + ".bmp", "--script", "crashread:" + f], capture_output=True, text=True, errors="replace", timeout=60, env=dict(env, BLIT_CRASH_DIR="")).stderr
        except (OSError, subprocess.TimeoutExpired) as e:
            said = str(e)
        if "What was running" not in said:  # (it could not say: as it was written)
            with open(f, errors="replace") as h:
                said += h.read()
        out += [l for l in said.splitlines() if l.strip()][:60]
    return out


_GRAMMARS = None


def installed_grammars(binary):
    """The grammars `blit --grammars` says are installed (or carried), once."""
    global _GRAMMARS
    if _GRAMMARS is None:
        try:
            out = subprocess.run([binary, "--grammars"], capture_output=True, text=True, timeout=60).stdout
        except (OSError, subprocess.SubprocessError):
            out = ""
        _GRAMMARS = {l.split()[0] for l in out.splitlines() if l.startswith("  ") and len(l.split()) > 1 and l.split()[1] == "installed"}
    return _GRAMMARS



# The problem counts' signs are the font's: ✕ and ⚠ where it has them,
# else × and ▲ (appstatus.cpp). The tests read them as the second pair,
# whatever font the machine gives blit (Linux's default is the desktop's,
# or the first good coding font installed).
_SIGNS = {"\u2715 ": "\u00d7 ", "\u26a0 ": "\u25b2 "}


def _plain_signs(v):
    if isinstance(v, str):
        for a, b in _SIGNS.items():
            v = v.replace(a, b)
        return v
    if isinstance(v, list):
        return [_plain_signs(x) for x in v]
    if isinstance(v, dict):
        return {k: _plain_signs(x) for k, x in v.items()}
    return v

class Skip(Exception):
    """A test that cannot run here, and why (a tool not installed)."""


# (Test's SHELL: sh keeping the PATH it was given, -l reading no profile. A
# command is run in this same shell, as sh -c runs it: gdb, starting its
# program through $SHELL, counts the programs started on the way to it.)
LOGIN_SH = """#!/bin/sh
[ "$1" = -l ] && shift
case "$1" in
-c|-lc) c=$2; shift 2; [ $# -gt 0 ] && shift; eval "$c" ;;  # ($0 is the next word, as sh -c has it)
*) exec /bin/sh "$@" ;;
esac
"""


class Failed(Exception):
    """blit gave no answer, or ended."""


class TimedOut(BaseException):
    """A test ran past TEST_TIMEOUT (run.py's alarm). A BaseException, so
    that a test's own `except Exception` does not take it for its own."""


class Blit:
    """One blit, driven: each call runs a script of run_script's verbs."""

    def __init__(self, test, binary, args, env, cwd, size, timeout=None):
        self.test = test
        self.binary, self.env = binary, env
        # (how long one answer may take: a blit that gives none is killed)
        self.timeout = STEP_TIMEOUT if timeout is None else timeout * SLOWDOWN
        self.hung = False
        self.transcript = []  # (what was sent, what came back), in order
        cmd = [binary, "--offscreen", size, "--drive"] + list(args)
        # (What it says outside a script's answers: why it ended, if it does.)
        self.errors = tempfile.TemporaryFile()
        self.proc = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=self.errors, env=env, cwd=cwd, text=True, bufsize=1)
        ready = self._read()
        if not ready.get("ready"):
            raise Failed("blit did not start: %s" % ready.get("error", ready))
        self.started = ready.get("log", [])  # what it printed as it started (init.lua's lines, warnings)
        self.transcript.append(({"started": True}, ready))

    def _kill_hung(self):
        if self.proc.poll() is None:
            self.hung = True
            self.proc.kill()

    def _read(self):
        # (a blit that gives no answer in self.timeout is killed, so that
        # the read ends: the test fails, saying so, and the suite goes on)
        watch = threading.Timer(self.timeout, self._kill_hung) if self.timeout > 0 else None
        if watch:
            watch.daemon = True
            watch.start()
        try:
            line = self.proc.stdout.readline()
        finally:
            if watch:
                watch.cancel()
        if not line:
            if self.hung:
                self.proc.wait()
                raise Failed("blit gave no answer in %.0f s: killed (BLIT_DRIVE_STEP_TIMEOUT)" % self.timeout)
            try:
                code = self.proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                code = None  # (its output closed, and yet it goes on)
            self.errors.seek(0)
            report = sanitizer_report(self.proc.pid) or crash_report(self.binary, self.env, self.proc.pid) or self.errors.read().decode(errors="replace").splitlines()[-40 if SANITIZED else -12:]
            raise Failed("blit ended (exit %s)" % code + "".join("\n      " + l for l in report))
        return _plain_signs(json.loads(line))

    def _send(self, obj):
        if self.proc.poll() is not None:
            raise Failed("blit has ended (exit %s)" % self.proc.returncode)
        self.proc.stdin.write(json.dumps(obj) + "\n")
        self.proc.stdin.flush()
        start = time.time()
        try:
            answer = self._read()
        except Failed as e:
            self.transcript.append((obj, {"error": str(e)}))  # (what it was doing, in the report)
            raise
        took = time.time() - start
        if took > SLOW_STEP:  # (named, as run.py names a slow test: a wait that went to its limit and still passed)
            print("(slow step in %s: %.0f s: %s)" % (self.test.name, took, json.dumps(obj)[:300]), flush=True)
        self.transcript.append((obj, answer))
        return answer

    def __call__(self, script):
        """Runs a script ("verb:arg;verb:arg"): the lines it printed."""
        a = self._send({"script": script})
        if "error" in a:
            raise Failed(a["error"])
        return a.get("out", [])

    def do(self, verb, arg=None):
        o = {"do": verb}
        if arg is not None:
            o["arg"] = arg
        return self._send(o).get("out", [])

    def one(self, script, sep="|"):
        """The script's lines joined by sep (as a shell suite's `tr '\\n' '|'`), "" for none."""
        return sep.join(self(script))

    def last(self, script):
        """The last line the script printed ("" for none)."""
        out = self(script)
        return out[-1] if out else ""

    def state(self):
        return self._send({"state": True})["state"]

    def settle(self, ms=20000):
        """The main loop run until nothing is busy: what still is, if it was not."""
        out = self.do("settle", str(ms))
        return [l for l in out if l.startswith("settle:")]

    def close(self):
        """Told to quit, and waited for: what it keeps as it ends (a wave
        view, a session) is written by then, for the next blit of the test
        to find. (Ending joins its threads, which on a loaded CI machine
        has taken more than the 20 s once waited, and a blit killed then
        had kept nothing; one that hangs is still killed, at the step's
        limit, and said in the transcript.)"""
        crashed = False
        if self.proc.poll() is None:
            try:
                self.proc.stdin.write(json.dumps({"quit": True}) + "\n")
                self.proc.stdin.flush()
                self.proc.wait(timeout=self.timeout if self.timeout > 0 else None)
            except Exception:
                self.transcript.append(({"quit": True}, {"error": "did not end once told to quit: killed"}))
                self.proc.kill()
                self.proc.wait()
            else:
                crashed = -self.proc.returncode in CRASHES
            if crashed:  # (as it quit: its answers were all given, and nothing else would say so)
                report = "blit crashed as it quit (exit %d)" % self.proc.returncode + "".join("\n      " + l for l in crash_report(self.binary, self.env, self.proc.pid))
                self.transcript.append(({"quit": True}, {"error": report}))
        # (Its pipes too: a test that starts many blits keeps them all, and
        # an account may have only 256 files open.)
        for pipe in (self.proc.stdin, self.proc.stdout):
            try:
                pipe.close()
            except OSError:  # (what it was never told, as it had ended)
                pass
        if crashed:
            raise Failed(report)

    def told(self):
        """The transcript, for a failure's report."""
        out = []
        for sent, answer in self.transcript:
            out.append("    > %s" % json.dumps(sent))
            for k in ("log", "out"):
                for l in answer.get(k, []):
                    out.append("      %s %s" % ("." if k == "log" else "|", l))
            if "error" in answer:
                out.append("      ! %s" % answer["error"])
        return "\n".join(out)


class Test:
    """What a test is given: its folder, blit's environment, its checks."""

    def __init__(self, suite, name, binary, printing, part=(1, 1)):
        self.suite = suite
        self.which = part  # (K, N): part K of the suite's N (run.py --part)
        self.name = name
        self.binary = binary
        self.printing = printing
        self.here = HERE
        self.dir = os.path.realpath(tempfile.mkdtemp(prefix="blit-%s-" % suite))
        # (A home of its own beside it, not in it, where a test may list its
        # folder: what a command does for the user, as putting blit on the
        # PATH, is done there.)
        self.home = testhome.furnish(os.path.realpath(tempfile.mkdtemp(prefix="home-")))
        self.commands = os.path.join(self.home, ".local", "bin")
        self.failures = []
        self.blits = []
        self.turn = None  # (alone_recording's lock)
        self.mac = sys.platform == "darwin"
        self.machine = "this Mac" if self.mac else "this machine"
        self.sanitized = SANITIZED  # (a sanitizer's build: drive.py's SANITIZED)
        self.slowdown = SLOWDOWN  # (how many times longer a limit on time is)
        self.write("init.lua", "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n")
        self.env = dict(os.environ)
        self.env.update(
            {
                "HOME": self.home,
                "CFFIXED_USER_HOME": self.home,  # (testhome.py)
                "BLIT_COMMAND_DIR": self.commands,  # (Put the blit command on the PATH: never the machine's /usr/local/bin, where it may write there)
                "BLIT_INIT": self.path("init.lua"),
                "BLIT_RECENT_FILE": self.path("recent"),
                "BLIT_CACHE_DIR": self.path("cache"),
                "BLIT_SYSTEM_INIT": "",  # (no system-wide init.lua: not /etc/xdg/blit's, if this machine has one)
                "BLIT_STATE_DIR": self.path("state"),  # (what blit keeps for a project: src/core/fsio.cpp's project_state, state())
                "BLIT_PRJXRAY_URL": "file://" + self.path("prjxray"),  # (never GitHub's: tests/drive/hdl.py writes one there)
                "BLIT_VIVADO_HOMES": self.path("no-xilinx"),  # (never the machine's own Vivado and Vitis: the tests that want one make it)
                "BLIT_DEVDOCS_URL": "file://" + self.path("devdocs"),  # (never devdocs.io: a command the tests run (keys' every_command) fetches nothing)
                "BLIT_CRASH_DIR": "" if SANITIZED else os.path.join(self.home, "blit-crashes"),  # (a blit that dies says where, in the test's failure; a sanitizer says it itself)
                "BLIT_APPEARANCE": "dark",
                "BLIT_SUDO": "/usr/bin/false",  # (Save with sudo asks no one: never the system's administrator prompt, which outlived the run; desktop.py gives its own)
                "BLIT_NO_OPEN": "1",  # (Reveal in Finder and links said on stderr, never opened: no Finder or browser windows while the suites run)
                "BLIT_REDUCE_MOTION": "0",  # (the desktop not asking for less motion, whatever this machine's accessibility settings say: a Mac's CI runner asks)
                "BLIT_CELL": "16x31",
                "BLIT_FRAME_ROOM": "1",  # (the size asked for is the room inside the toolbar and strips: src/app/app.cpp)
                "BLIT_DOCSETS": "",  # (no docsets but a test's own: not Dash's or Zeal's here)
                "BLIT_PLUGIN_DIR": self.path("data", "blit", "plugins"),  # (the plugins of this test's own, none but where it writes them: not those installed here)
                "BLIT_LOGIN_ENV": "0",  # (no login shell's environment taken, as a desktop's launch would: the test's own, but where a test asks)
                "BLIT_SNAPSHOT_MS": "3600000",  # (no session written by the snapshots' timer, 5 s after a tab opens, where a slow run outlives it: the test's next blit took that one's tabs; session.py's own where it is the test)
                "BLIT_MATLAB_SESSION": "0",  # (no MATLAB kept running for runs, but where a test asks: a Mac's real one is heavy)
                "BLIT_USB_ROOT": self.path("nousb"),  # (no USB devices but a test's own: not a probe or board plugged in here)
                "BLIT_SECRET_TOOL": os.path.join(HERE, "fake-secret-tool.sh"),  # (the keychain a stand-in's, its secrets files here: never this machine's own, nor a prompt from it)
                "BLIT_SECRET_STORE": self.path("secrets"),
                # (Room on every machine's disk, as df would say it: the stand-ins'
                # is this machine's, and past 95% full blit's word of it came
                # among the tests' own.)
                "BLIT_FAKE_DF": self.write("df-room", "Filesystem 1024-blocks Used Available Capacity Mounted on\n/dev/disk1 100000000 1000000 99000000 1% /\n"),
                "BLIT_TRUST_PROJECTS": "0",  # (every folder trusted, as trust.projects = false has it: src/editor/trust.hpp; a test of trust takes it away)
                # (The user's shell, which runs the tasks and builds ($SHELL -lc):
                # /bin/sh with the PATH it is given, as on GitHub's machines,
                # whatever this machine's is. A login zsh or a Mac's sh -l puts
                # path_helper's and the profile's folders, Homebrew's among
                # them, before the tests' stand-ins, and zsh stops at a pattern
                # that matches nothing. A test of the user's shell sets its own.)
                "SHELL": self.write("login-sh", LOGIN_SH, 0o755),
            }
        )
        # (A GPU of its own where the machine has one too: a desktop's small
        # built-in one (a Ryzen's two-unit 610M) is busy all the time with
        # the suites' blits at once, and a program blit starts waits, as it
        # starts, for the GPU to finish what blit gave it (amdgpu's flush of
        # the device's file): a task's printf took a minute. Not where this
        # run names one.)
        self.env.setdefault("BLIT_GPU_PREFER", "discrete")

    def path(self, *parts):
        return os.path.join(self.dir, *parts)

    def state(self, project, what, *parts):
        """Where blit keeps `what` ("bench", "sizes", "waves", ...) of the
        project at `project` (src/core/fsio.cpp's project_state): under this
        test's state folder, projects/<name>-<hash of its path>/what."""
        root = project.rstrip("/") or "/"
        h = 0xCBF29CE484222325
        for b in root.encode():
            h = ((h ^ b) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
        name = os.path.basename(root).replace(" ", "_").replace(":", "_") or "root"
        base = self.path("state", "projects", "%s-%012x" % (name, h & 0xFFFFFFFFFFFF))
        if not os.path.isdir(base):  # (blit's path for it another of its names: the one made for that name)
            made = sorted(glob.glob(self.path("state", "projects", glob.escape(name) + "-*")))
            if len(made) == 1:
                base = made[0]
        return os.path.join(base, what, *parts)

    def keep_views(self):
        """The test's blits keep blit's state, tabs' views among it (src/core/keptviews.hpp), as one with a window does."""
        self.env["BLIT_STATE_DB"] = self.path("state", "state.db")

    def kept_view(self, kind, file, part="", put=None):
        """The view kept of a file's tab ("waves", "table" or "trace"; of a dump, without its extension), None if there is
        none; with `put`, that one kept in its place. (No blit running.)"""
        db = self.path("state", "state.db")
        if not os.path.exists(db):
            return None
        con = sqlite3.connect(db)
        try:
            key = (kind, os.path.realpath(file), part)
            if put is not None:
                con.execute("UPDATE tab_views SET view = ? WHERE kind = ? AND file = ? AND part = ?", (put, *key))
                con.commit()
            row = con.execute("SELECT view FROM tab_views WHERE kind = ? AND file = ? AND part = ?", key).fetchone()
            return row[0] if row else None
        finally:
            con.close()

    def forget_views(self):
        """No tab's view kept. (No blit running.)"""
        for end in ("", "-wal", "-shm"):
            try:
                os.remove(self.path("state", "state.db" + end))
            except FileNotFoundError:
                pass

    def old_wave_view(self, project, dump):
        """Where blits before kept the view of `dump` (its path in the project), a file (src/editor/waveview.cpp's wave_view_path)."""
        stem = os.path.splitext(dump)[0]
        h = 0xCBF29CE484222325
        for b in stem.encode():
            h = ((h ^ b) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
        return self.state(project, "waves", "%s-%012x.json" % (os.path.basename(stem), h & 0xFFFFFFFFFFFF))

    def write(self, rel, text, mode=None):
        p = self.path(rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "w" if isinstance(text, str) else "wb") as f:
            f.write(text)
        if mode is not None:
            os.chmod(p, mode)
        return p

    def init(self, lua):
        """blit's init.lua for this test's blits (its default turns the language servers and git off)."""
        self.write("init.lua", lua)

    def blit(self, *files, size="1200x700", env=None, cwd=None, args=(), timeout=None):
        """A blit for this test, with these files: ended with the test."""
        e = dict(self.env)
        if env:
            for k, v in env.items():
                if v is None:
                    e.pop(k, None)
                else:
                    e[k] = v
        b = Blit(self, self.binary, list(args) + [str(f) for f in files], e, cwd or self.dir, size, timeout)
        self.blits.append(b)
        return b

    def once(self, script, *files, **kw):
        """A blit started, the script run, the blit ended: every line it
        printed, in order (as it started, then the script's), as a shell
        suite's run of --script had them."""
        b = self.blit(*files, **kw)
        try:
            a = b._send({"script": script})
            if "error" in a:
                raise Failed(a["error"])
            return b.started + a.get("log", []) + a.get("out", [])
        finally:
            b.close()

    def check(self, what, got, want):
        if self.printing:
            print("%s\n    %s" % (what, got))
            return
        # (The status bar's "(no colours)" is this machine's: whether a
        # grammar is installed. A check that is not about it reads it as if
        # it were, so that it checks what it is for without the grammars.)
        if got != want and isinstance(want, str) and isinstance(got, str) and "(no colours)" not in want:
            got = got.replace(" (no colours)", "")
        if got != want:
            self.failures.append((what, want, got))

    def part(self, items):
        """This part's share of items, for a test marked @split: every Nth
        from the Kth, so the suite's N parts together go through them all."""
        k, n = self.which
        return list(items)[k - 1 :: n]

    def skip(self, why):
        raise Skip(why)

    def grammar(self, *names):
        """Skipped unless these languages' grammars are installed (`blit
        --install-grammar all`, which fetches them from GitHub): what shows
        a syntax tree (colours, brackets, folds, breadcrumbs, a diff by
        syntax) needs them, and without them that is not what is tested."""
        missing = [n for n in names if n not in installed_grammars(self.binary)]
        if missing:
            raise Skip("no %s grammar (blit --install-grammar %s)" % (" or ".join(missing), ",".join(missing)))

    def tool(self, *names):
        """The first of these programs on the PATH, else the test is skipped."""
        for n in names:
            p = shutil.which(n)
            if p:
                return p
        raise Skip("%s not installed on %s" % (" or ".join(names), self.machine))

    def alone_recording(self):
        """Waits until no other test of this account records with xctrace, and
        keeps the others waiting until this one ends: macOS has one CPU
        profiler for the machine, and of two recordings at once neither gets a
        sample. ctest keeps the suites of one build folder apart (RUN_SERIAL);
        this does it between checkouts. The lock is the kernel's, on the
        account's own temporary folder (not the test's $TMPDIR): it is let go
        when this process ends, however it does. The wait is not counted as
        the test's time."""
        import fcntl  # (not Windows's)

        folder = subprocess.run(["getconf", "DARWIN_USER_TEMP_DIR"], stdout=subprocess.PIPE, text=True, check=True).stdout.strip()
        self.turn = os.open(folder, os.O_RDONLY)  # (not inherited by what the test starts)
        left, start = signal.getitimer(signal.ITIMER_REAL)[0], time.time()
        signal.setitimer(signal.ITIMER_REAL, 0)
        try:
            fcntl.flock(self.turn, fcntl.LOCK_EX)
        finally:
            signal.setitimer(signal.ITIMER_REAL, left)
        if time.time() - start > 5:
            print("(%s waited %.0f s for another checkout's recording)" % (self.name, time.time() - start), flush=True)

    def end(self):
        for b in self.blits:
            try:
                b.close()
            except Failed as e:
                self.failures.append(("blit ends as it is told to", "no crash", str(e)))
        if self.turn is not None:
            os.close(self.turn)
            self.turn = None

    def report(self):
        out = []
        for what, want, got in self.failures:
            out.append("FAIL: %s: %s\n    expected %s\n    got      %s" % (self.name, what, want, got))
        if self.failures:
            for k, b in enumerate(self.blits):
                out.append("  blit %d was told and said:\n%s" % (k + 1, b.told()))
        return "\n".join(out)

    def remove(self):
        shutil.rmtree(self.dir, ignore_errors=True)
        shutil.rmtree(self.home, ignore_errors=True)


def split(f):
    """A test that runs in every part of a suite run in parts (run.py
    --part), each going through its share of the work (t.part), where the
    others are each in one part: for a test that is most of its suite."""
    f.split = True
    return f


def wait_for(cond, seconds=10, step=0.02):
    """For a test's own helpers (a fake device's file there): True once cond is, False at the limit."""
    end = time.time() + seconds
    while time.time() < end:
        if cond():
            return True
        time.sleep(step)
    return cond()


class Layout:
    """Where the frame's parts are, from a script's layoutdump (window
    coordinates, what click: and drag: take), so a test clicks on a tab, a
    split's middle or a minimap wherever the frame puts them.

    window: (w, h); toolbar, strip, right: (from, to); panel: (x0, x1, y0)
    or None; splits: left to right, then top to bottom, each a Split; keys:
    the split with the keyboard."""

    class Split:
        def __init__(self, line):
            import re

            self.keys = line.startswith("*")
            m = re.search(r"split (-?\d+),(-?\d+)-(-?\d+),(-?\d+) text (-?\d+),(-?\d+)", line)
            self.x0, self.y0, self.x1, self.y1, self.text_x, self.text_y = (int(v) for v in m.groups())
            m = re.search(r" bar (\d+)-(\d+)", line)
            self.bar = (int(m.group(1)), int(m.group(2))) if m else None
            self.tabs = {}  # name: (left, right, close mark)
            for name, a, b, c in re.findall(r" (\S+)@(-?\d+)-(-?\d+)~(-?\d+)", line):
                self.tabs[name] = (int(a), int(b), int(c))
            m = re.search(r" \+@(-?\d+)", line)
            self.plus = int(m.group(1)) if m else None
            m = re.search(r" map (-?\d+),(-?\d+)-(-?\d+),(-?\d+)", line)
            self.map = tuple(int(v) for v in m.groups()) if m else None
            m = re.search(r" cell (\d+)x(\d+)", line)
            self.cell = (int(m.group(1)), int(m.group(2))) if m else None  # its text's cell, in pixels

        def bar_y(self):
            return (self.bar[0] + self.bar[1]) // 2

        def tab(self, name):
            """The middle of a tab."""
            a, b, _ = self.tabs[name]
            return ((a + b) // 2, self.bar_y())

        def middle(self):
            return ((self.x0 + self.x1) // 2, (self.text_y + self.y1) // 2)

        def at(self, fx, fy):
            """The point FX of the way across its text and FY of the way down."""
            return (int(self.x0 + fx * (self.x1 - self.x0)), int(self.text_y + fy * (self.y1 - self.text_y)))

    def __init__(self, lines):
        import re

        self.splits = []
        self.panel = None
        self.window = None
        for l in lines:
            if l.startswith("window "):
                m = re.match(r"window (\d+)x(\d+)", l)
                self.window = (int(m.group(1)), int(m.group(2)))
                for k in ("toolbar", "strip", "right"):
                    m = re.search(r"\| %s (\d+)-(\d+)" % k, l)
                    setattr(self, k, (int(m.group(1)), int(m.group(2))))
                m = re.search(r"\| panel (\d+)-(\d+) from (\d+)", l)
                self.panel = tuple(int(v) for v in m.groups()) if m else None
            elif l.startswith("split ") or l.startswith("*split "):
                self.splits.append(Layout.Split(l))
        if self.window is None:
            raise Failed("no layoutdump in %r" % lines[-5:])
        self.splits.sort(key=lambda s: (s.x0, s.y0))
        self.keys = next((s for s in self.splits if s.keys), None)


def xy(p):
    """A point as a script's click: takes it."""
    return "%d,%d" % p
