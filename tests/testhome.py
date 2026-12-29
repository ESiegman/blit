#!/usr/bin/env python3
"""Runs one test in a home of its own: tests/testhome.py COMMAND [ARG...]

ctest runs every test through this (CMakeLists.txt). The command gets an
empty home folder, TMPDIR and run folder in one temporary folder, removed
after it, so that nothing it does as "the user" (blit's settings, the blit
command put on the PATH, a shell's history) is done to a real one. The
grammars installed for the user are linked into the home, since the tests
of syntax need them.

A test that leaves, changes or removes a file outside that folder (in the
account's home, the sources, or /tmp) fails, whatever it said itself, and
the files are named. (Tests that ran at the same time are told of the same
file: run alone, the one that did it still fails. What another program only
has in /tmp for a moment is nobody's doing: see left_in_tmp. Nor does a test
fail for a file outside the sources while a command run by hand is at work in
the account, tests/isolated.py run: see by_hand.)

It refuses to run in a person's own account, since a home folder set by
the environment stops an accident, not every one: only as the runner's
account (tests/isolated.py, the way to run them), on GitHub's machines or
in a container. BLIT_TEST_AS_ME=1 runs them anyway:
for a person who decides to, on their own machine; never for an agent.

tests/drive/run.py and the tests that are programs refuse the same when
they are started without this. The standard library only, and Python 3.9
(macOS's own).
"""

import os
import pwd
import resource
import shutil
import signal
import stat
import subprocess
import sys
import tempfile
import time

SRC = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PREFIX = "blt-"  # (a test's temporary folder's name)
OWN_USERS = ("_gitrunner", "gitrunner")  # (.github/ci/runner.sh's)
# What in a home that is only for tests is not looked at: the sources and
# builds of other runs, caches of compilers, tools copied in, and what the
# workflows keep there.
HOME_SKIP = {"trees", "tmp", ".ccache", "handoff", ".local/opt", ".cache/ccache", "Library/Caches/ccache", ".local/share/containers"}
# What in a home that is not only for tests is looked at (GitHub's own
# machines, or BLIT_TEST_AS_ME: other programs write in the rest of it).
HOME_LOOK = (
    "bin", ".local/bin", ".local/share/blit", ".local/state/blit", ".config", ".cache/blit", ".ssh", "Applications", "Dev",
    "Library/Application Support/blit", "Library/Caches/blit",
)
# What programs the tests start keep in /tmp by their own rules: OpenMP's
# list of its copies; and an X server's folder of sockets, its display's lock
# and the keymap it compiles as it starts (Xvfb, tests/xwindows.py: X fixes
# their names). And a here-document of bash 3.2, a Mac's /bin/sh: it writes
# each to /var/tmp/sh-thd-NUMBER, whatever TMPDIR says, and removes it once read.
# And amd-smi's library notes each GPU's partitions there, once after a boot.
TMP_SKIP = ("__KMP_REGISTERED_LIB_", ".X", "server-", "sh-thd-", "rocmsmi_boot_")
TMP_TOPS = tuple(sorted({os.path.realpath("/tmp"), os.path.realpath("/var/tmp")}))
LONGEST = 900  # (seconds a test may take: ctest's --timeout, in .github/ci/ctest.py)


def in_container():
    return os.path.exists("/.dockerenv") or os.path.exists("/run/.containerenv")


def account():
    try:
        return pwd.getpwuid(os.getuid()).pw_name
    except KeyError:  # (a container's user that has no name)
        return str(os.getuid())


def pwd_home():
    try:
        return pwd.getpwuid(os.getuid()).pw_dir
    except KeyError:
        return real_home()


def only_for_tests():
    """Whether this account, or this container, is there to run tests."""
    return account() in OWN_USERS or in_container()


def refused():
    """Why tests may not run here, or None."""
    if only_for_tests() or os.environ.get("GITHUB_ACTIONS") == "true" or os.environ.get("BLIT_TEST_AS_ME") == "1":
        return None
    return (
        "blit's tests do not run in a person's own account (this is %s's): they start blit and dozens of other\n"
        "programs, which could change your files. Run them as the runner's account, from this folder:\n"
        "    tests/isolated.py                 # the tests this branch's change reaches\n"
        "    tests/isolated.py ctest -R find   # some of them\n"
        "    tests/isolated.py all             # every one\n"
        "(docs/development.md, \"Tests run as an account of their own\")" % account()
    )


def ensure(argv):
    """For a test's own script, started by hand: the script run again
    through this file, unless it is already, or a refusal."""
    if os.environ.get("BLIT_TEST_ROOT"):
        return
    os.execv(sys.executable, [sys.executable, os.path.abspath(__file__), sys.executable] + [os.path.abspath(argv[0])] + argv[1:])


def real_home():
    """The account's home, as it was before a test was given its own."""
    return os.environ.get("BLIT_TEST_REAL_HOME") or os.environ.get("HOME") or os.path.expanduser("~")


def furnish(home):
    """A new home folder: empty but for the grammars, links to the account's."""
    data = os.environ.get("BLIT_TEST_REAL_DATA") or os.path.join(real_home(), ".local", "share")
    mine = os.path.join(home, ".local", "share", "blit")
    os.makedirs(mine)
    for d in ("parsers", "queries"):
        there = os.path.join(data, "blit", d)
        if os.path.isdir(there):
            os.symlink(os.path.realpath(there), os.path.join(mine, d))
    return home


def _entry(st, path):
    if stat.S_ISLNK(st.st_mode):
        return ("link", os.readlink(path))
    if stat.S_ISDIR(st.st_mode):
        return ("folder",)
    return ("file", st.st_mtime_ns, st.st_size, st.st_ino)


def _walk(top, skip, seen):
    todo = [""]
    while todo:
        rel = todo.pop()
        try:
            entries = list(os.scandir(os.path.join(top, rel)))
        except OSError:
            continue
        for e in entries:
            r = os.path.join(rel, e.name)
            if skip(r, e.name):
                continue
            try:
                seen[e.path] = _entry(e.stat(follow_symlinks=False), e.path)
                if e.is_dir(follow_symlinks=False):
                    todo.append(r)
            except OSError:
                pass


def snapshot(home):
    """The files a test must leave as they are: path -> what tells a change."""
    seen = {}
    if only_for_tests():
        _walk(home, lambda r, n: r in HOME_SKIP or n == "__pycache__", seen)
    homes = {pwd_home()} - {home} if only_for_tests() else {home}
    for h in homes:  # (the account's own, which a program that asks the system and not $HOME uses, too)
        for d in HOME_LOOK:
            _walk(os.path.join(h, d), lambda r, n: False, seen)
        try:
            for e in os.scandir(h):  # (and a new name in the home itself)
                seen.setdefault(e.path, ("there",))
        except OSError:
            pass
    if only_for_tests() or os.environ.get("GITHUB_ACTIONS") == "true":
        _walk(SRC, lambda r, n: n in (".git", "__pycache__", ".ccache", ".ci-home", "sanitizer-logs") or r.startswith("build") or r.endswith(".tar"), seen)
    for top in TMP_TOPS:
        try:
            entries = list(os.scandir(top))
        except OSError:
            continue
        for e in entries:
            try:
                st = e.stat(follow_symlinks=False)
            except OSError:  # (gone meanwhile: that one alone, not all after it)
                continue
            # (Only this account's, and only names: a folder in use is
            # its maker's. A socket is a program's still running, and
            # its name goes with it.)
            if st.st_uid == os.getuid() and not stat.S_ISSOCK(st.st_mode) and not e.name.startswith((PREFIX,) + TMP_SKIP):
                seen.setdefault(e.path, ("there", st.st_ctime))
    return seen


def left_in_tmp(before, after, started):
    """Both, without what is in /tmp only for a moment, a file of another
    program's (another test's compiler, say) that is seen by chance: one
    made since, and gone when looked for again; one there before that has
    gone, and was so new that a test still running had made it."""
    tmp = lambda p: os.path.dirname(p) in TMP_TOPS
    if any(tmp(p) and p not in before for p in after):
        time.sleep(1)
    after = {p: ("there",) if tmp(p) else v for p, v in after.items() if not tmp(p) or p in before or os.path.lexists(p)}
    before = {p: ("there",) if tmp(p) else v for p, v in before.items() if not tmp(p) or p in after or len(v) < 2 or v[1] < started - LONGEST}
    return before, after


def differences(before, after):
    out = []
    for p in sorted(set(before) | set(after)):
        if before.get(p) != after.get(p):
            out.append("%s %s" % ("made" if p not in before else "removed" if p not in after else "changed", p))
    return out


def by_hand_folder():
    return os.path.join(pwd_home(), "tmp", "by-hand")


def run_by_hand(argv):
    """argv run, and said to be running (and until when it was) to the tests
    that run in the account meanwhile: its exit code. A name for each, PID,
    in a folder that no test looks at, and an empty PID.end when it is over."""
    folder = by_hand_folder()
    os.makedirs(folder, exist_ok=True)
    for e in os.scandir(folder):
        try:
            if e.stat().st_mtime < time.time() - 2 * LONGEST and not (e.name.isdigit() and _runs(int(e.name))):
                os.remove(e.path)
        except OSError:
            pass
    mine = os.path.join(folder, str(os.getpid()))
    if os.path.lexists(mine + ".end"):
        os.remove(mine + ".end")
    with open(mine, "w"):
        pass
    try:
        code = subprocess.call(argv, env=dict(os.environ, BLIT_BY_HAND=str(os.getpid())))
    except OSError as e:
        print("%s: %s" % (argv[0], e.strerror), file=sys.stderr)
        code = 127
    finally:
        with open(mine + ".end", "w"):
            pass
    return code if code >= 0 else 128 - code


def _runs(pid):
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return False
    except OSError:
        pass
    return True


def by_hand(started, folder=None):
    """Whether a command run by hand was at work in this account since then:
    what is new outside a test's folder can be its doing, and nothing tells.
    (Not one that this test is itself part of. One that was killed, so that
    its end is not known, counts if it began since.)"""
    folder = folder or by_hand_folder()
    try:
        names = [n for n in os.listdir(folder) if n.isdigit() and n != os.environ.get("BLIT_BY_HAND")]
    except OSError:
        return False
    for n in names:
        at = os.path.join(folder, n)
        try:
            if _runs(int(n)) and not os.path.exists(at + ".end"):
                return True
            if os.stat(at + ".end" if os.path.exists(at + ".end") else at).st_mtime >= started:
                return True
        except OSError:
            pass
    return False


def temporary():
    """Where the test's folder goes: the account's own temporary folder, or
    /tmp where that one's path is long. A socket's path has at most 103
    bytes on a Mac, whose /private/var/folders/... is 56 of them: the
    folders in it (this one's, tmp, the suite's, run) and the name of the
    agent's socket take up to 61 more, and with no room for that the agent
    ends with its connection. (blit's own agent is in /tmp/blit-UID.)"""
    # (Not tempfile.gettempdir(), which makes a file in /tmp to see that it
    # can: a test that starts or ends at that moment would be told of it.)
    own = os.path.realpath(os.environ.get("TMPDIR") or "/tmp")
    return own if len(own) <= 42 else "/tmp"


def remove(top):
    for d, _, _ in os.walk(top):
        try:
            os.chmod(d, 0o700)
        except OSError:
            pass
    shutil.rmtree(top, ignore_errors=True)


def environment(top):
    """The test's environment: its home and folders, and where the account's
    own compilers are, which their programs would look for in the home."""
    home = real_home()
    env = dict(os.environ)
    data = os.environ.get("XDG_DATA_HOME") or os.path.join(home, ".local", "share")
    for v in ("XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME", "HISTFILE", "ZDOTDIR"):
        env.pop(v, None)
    env.update(BLIT_TEST_ROOT=top, BLIT_TEST_REAL_HOME=home, BLIT_TEST_REAL_DATA=data)
    os.environ.update(BLIT_TEST_REAL_HOME=home, BLIT_TEST_REAL_DATA=data)  # (for furnish)
    for var, name in (("HOME", "home"), ("TMPDIR", "tmp"), ("XDG_RUNTIME_DIR", "run"), ("BLIT_AGENT_RUN", "agent"), ("BLIT_COMMAND_DIR", "bin")):
        env[var] = os.path.join(top, name)
        os.mkdir(env[var], 0o700)
    env["BLIT_SECRET_STORE"] = os.path.join(top, "secrets")
    for var, name in (("CARGO_HOME", ".cargo"), ("RUSTUP_HOME", ".rustup")):
        if os.path.isdir(os.path.join(home, name)):
            env.setdefault(var, os.path.join(home, name))
    # (A Mac program asks the system for its folders, not $HOME: KiCad's made
    # ~/Documents/KiCad in the account's own home. CoreFoundation takes this.)
    env["CFFIXED_USER_HOME"] = env["HOME"]
    furnish(env["HOME"])
    return env


def test():
    """by_hand and run_by_hand themselves."""
    global by_hand_folder
    before = by_hand_folder
    with tempfile.TemporaryDirectory() as d:
        by_hand_folder = lambda: d
        began = time.time() - 1
        got = [by_hand(began)]
        self = [sys.executable, "-c", "import os, sys, time; sys.path.insert(0, %r); import testhome; b = testhome.by_hand; t = time.time() - 1; mine = b(t, %r); del os.environ['BLIT_BY_HAND']; print(mine, b(t, %r)); sys.exit(3)" % (os.path.join(SRC, "tests"), d, d)]
        out = os.path.join(d, "out")
        with open(out, "w") as f:
            keep = os.dup(1)
            os.dup2(f.fileno(), 1)
            try:
                got.append(run_by_hand(self))
            finally:
                os.dup2(keep, 1)
                os.close(keep)
        with open(out) as f:
            got.append(f.read().strip())
        got += [by_hand(began), by_hand(time.time() + 1)]
    by_hand_folder = before
    want = [False, 3, "False True", True, False]  # (none yet; its code; as it runs: not for a test of its own, but for others; since; long over)
    if got != want:
        print("testhome.py: expected %r, got %r" % (want, got), file=sys.stderr)
        return 1
    print("testhome.py: as it should")
    return 0


def main(argv):
    if argv[1:] == ["--test"]:
        return test()
    if len(argv) < 2:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    why = refused()
    if why:
        print(why, file=sys.stderr)
        return 1
    # No core dumps: the tests crash programs on purpose, and what systemd keeps
    # of each (/var/lib/systemd/coredump) is outside the test's folder, for two
    # weeks. The soft limit only; BLIT_TEST_CORES=1 keeps them, to look at one.
    if os.environ.get("BLIT_TEST_CORES") != "1":
        resource.setrlimit(resource.RLIMIT_CORE, (0, resource.getrlimit(resource.RLIMIT_CORE)[1]))
    top = os.path.realpath(tempfile.mkdtemp(prefix=PREFIX, dir=temporary()))
    try:
        env = environment(top)
        home = env["BLIT_TEST_REAL_HOME"]
        before, started = snapshot(home), time.time()
        child = subprocess.Popen(argv[1:], env=env)
        for s in (signal.SIGTERM, signal.SIGINT, signal.SIGHUP):
            signal.signal(s, lambda n, _: child.send_signal(n))
        code = child.wait()
        outside = differences(*left_in_tmp(before, snapshot(home), started))
        if by_hand(started):
            theirs = [l for l in outside if not l.split(" ", 1)[1].startswith(SRC + os.sep)]
            outside = [l for l in outside if l not in theirs]
            if theirs:
                print("(%d files changed outside the test's own folder while a command run by hand, tests/isolated.py run, was at work in this account: not counted)" % len(theirs), flush=True)
    finally:
        remove(top)
    if outside:
        print("FAIL: files outside the test's own folder (this test's doing, or one's that ran at the same time):", flush=True)
        for line in outside[:40]:
            print("    " + line)
        if len(outside) > 40:
            print("    and %d more" % (len(outside) - 40))
        return 1
    if code < 0:  # (ended by a signal: so is this, for ctest to say so)
        sys.stdout.flush()
        signal.signal(-code, signal.SIG_DFL)
        os.kill(os.getpid(), -code)
    return code


if __name__ == "__main__":
    sys.exit(main(sys.argv))
