"""Terminals that outlive blit (src/core/termkeep.hpp, terminal.keep): a
build and a shell carried on through a quit, a crash and an update of blit,
joined again with the folder, with what they had written; the list of those
kept, and ending one; one left idle ending by itself. BLIT_TERM_KEEP=1 has a
driven run keep its terminals, as a window's are. Nothing here outlives its
test: `done` ends what is left.
"""

import os
import shutil
import signal
import subprocess
import time

import drive

PROMPT = "exec env PS1='$ ' %s -i"

# A build that says it started, waits for a file, then ends with an error on a
# line of a source; run by its own name, so that the front program is known.
BUILD = """#!/bin/sh
echo "compiling one"
echo $$ > pid
while [ ! -e go ]; do sleep 0.05; done
echo "src/a.c:2:5: error: 'oops' undeclared"
echo "compiled all"
echo finished > done
exit 3
"""


def setup(t, more=""):
    """work/ with a build in it, a plain sh as the shell, and a session kept."""
    t.write("work/build.sh", BUILD, mode=0o755)
    t.write("work/src/a.c", "int a;\nint b = oops;\n")
    t.write("work/Makefile", "all:\n\t@./build.sh\n")
    t.write("other/x.txt", "x\n")
    t.env["BLIT_TERM_KEEP"] = "1"
    t.env["BLIT_TERM_SHELL"] = PROMPT % ("/bin/dash" if t.mac else "/bin/sh")
    t.env["INPUTRC"] = t.write("inputrc", "set enable-bracketed-paste off\n")
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n" + more)


def quits(b, script=""):
    """The script run, then blit quit as Cmd+Q does it, which keeps the session, and waited for."""
    out = b((script + ";" if script else "") + "quit")
    try:
        b.proc.stdin.close()
    except BrokenPipeError:
        pass
    b.proc.wait(timeout=60 * b.test.slowdown)
    return out


def crashes(b):
    os.kill(b.proc.pid, signal.SIGKILL)
    b.proc.wait()


def alive(pid):
    """Whether a process is there and is not one that has ended (a zombie)."""
    said = subprocess.run(["ps", "-o", "stat=", "-p", str(pid)], capture_output=True, text=True).stdout.strip()
    return bool(said) and not said.startswith("Z")


def pid_of(t, rel):
    drive.wait_for(lambda: os.path.exists(t.path(rel)) and open(t.path(rel)).read().strip(), 20 * t.slowdown)
    return int(open(t.path(rel)).read())


def keepers(t, what="terminals", state="state"):
    """The sockets of the terminals (or the "kernels") kept: in blit's state folder, or where its name is too long for them (keep_dir in keepwire.cpp)."""
    d = t.path(*state.split("/"), what)
    if len(d.encode()) + 18 >= (104 if t.mac else 108):
        h = 2166136261
        for c in d.encode():
            h = ((h ^ c) * 16777619) & 0xFFFFFFFF
        d = os.path.join(os.environ["TMPDIR"], "%s-%08x" % (what, h))
    return sorted(os.listdir(d)) if os.path.isdir(d) else []


def none_left(t, seconds=15):
    return drive.wait_for(lambda: not keepers(t), seconds * t.slowdown)


def done(t):
    """Every terminal still kept ended, through the list."""
    if not keepers(t):
        return
    b = t.blit()
    b("lua:blit.opt.editor.restore = false;command:Show the kept terminals;keptwait;frame")
    for _ in range(len(keepers(t))):
        b(row(2) + ";key:Delete;frame")
    b.close()
    none_left(t)


def row(n):
    """The list's cursor put on its line n (from 1)."""
    return ";".join(["key:Up"] * 20 + ["key:Down"] * (n - 1))


def said(b):
    """The list as it is now, a row to a line."""
    return [l.strip(">| ") for l in b("command:Show the kept terminals;keptwait;frame;" + row(1) + ";docdump:40")][1:]


def test_a_build_carries_on_through_a_quit(t):
    setup(t)
    W = t.path("work")
    try:
        b = t.blit(size="1200x700")
        b("folder:%s;open:%s/src/a.c;frame;buildrun;frame" % (W, W))
        pid = pid_of(t, "work/pid")
        t.check("quitting: nothing asked, the build goes on", quits(b, "key:cmd+Q;asked"), ["nothing asked"])
        t.check("the build still runs", alive(pid), True)
        t.write("work/go", "")
        t.check("and ends with no blit there", drive.wait_for(lambda: os.path.exists(t.path("work/done")), 20 * t.slowdown), True)
        b = t.blit(size="1200x700")
        b("folder:%s;frame" % W)
        t.check("the folder opened again: the build's tab is back", "[make*]" in b.last("dump"), True)
        got = b.last("key:ctrl+`;frame;termwait:compiled all;termend;termtext")
        t.check("all it wrote, before and since", [l in got for l in ("compiling one", "src/a.c:2:5: error: 'oops' undeclared", "compiled all")], [True] * 3)
        t.check("and how it ended", "|[failed with 2 after " in got, True)
        t.check("its problem in the Problems tab", "'oops' undeclared" in "\n".join(b("problemswait:oops;problemsdump")), True)
        b.close()
        t.check("seen, it is kept no more", none_left(t), True)
    finally:
        done(t)


def test_a_shell_and_a_build_through_a_crash(t):
    # blit killed, as a crash or the system would: no session was written.
    setup(t)
    W = t.path("work")
    try:
        b = t.blit(size="1200x700")
        b("folder:%s;open:%s/src/a.c;frame;key:ctrl+`;frame;termwait:$;key:space;text:cd src && keep=mine && echo set;key:Return;termwait:set;termlast:$;key:ctrl+`;frame;buildrun;frame" % (W, W))
        pid = pid_of(t, "work/pid")
        crashes(b)
        t.check("the build still runs", alive(pid), True)
        b = t.blit(size="1000x700")
        b("folder:%s;frame" % W)
        t.check("both are back, in the split they were in", b.last("dump").split("/ ")[-1].split("]")[0], "[Terminal make*")
        b("key:ctrl+`;frame;termwait:compiling one")
        t.write("work/go", "")
        t.check("the build's end comes to its tab", "compiled all" in b.last("termwait:compiled all;termend;termtext"), True)
        got = b.last("command:Go to the previous tab;frame;termwait:set;text:echo $keep ${PWD##*/};key:Return;termwait:mine src;termlast:$;termtext")
        t.check("the shell is the one it was: its history, its variables, its folder", [l in got.split("|") for l in ("set", "mine src")], [True, True])
        t.check("a tab closed ends its shell", (b("text:exit;key:Return;termend;frame"), none_left(t))[1], True)
        b.close()
    finally:
        done(t)


def test_through_an_update(t):
    # A blit replaced while it runs, as an update does it (a new file in the
    # old one's place), then quit: what it runs is the old one's, and a
    # terminal it opens after is the new one's to keep.
    setup(t)
    W = t.path("work")
    was, now = t.path("app", "blit"), t.path("app", "new")
    os.makedirs(t.path("app"))
    shutil.copy2(t.binary, was)
    shutil.copy2(t.binary, now)
    built, t.binary = t.binary, was
    try:
        b = t.blit(size="1200x700")
        b("folder:%s;open:%s/src/a.c;frame;buildrun;frame" % (W, W))
        pid = pid_of(t, "work/pid")
        os.rename(now, was)
        got = b.last("key:ctrl+shift+`;frame;termwait:$;key:space;text:echo after;key:Return;termwait:after;termlast:$;termtext")
        t.check("a terminal opened by one replaced since", "after" in got.split("|"), True)
        t.check("both are kept", len(keepers(t)), 2)
        quits(b)
        t.check("the build still runs", alive(pid), True)
        b = t.blit(size="1200x700")
        b("folder:%s;frame;key:ctrl+`;frame" % W)
        t.check("the new one has both", sorted(b.last("dump").split("/ ")[-1].replace(">", "").split("]")[0].strip("[").replace("*", "").split()), ["Terminal", "make"])
        b.close()
    finally:
        done(t)
        t.binary = built


def test_the_list(t):
    setup(t)
    W, O = t.path("work"), t.path("other")
    try:
        b = t.blit(size="1200x700")
        b("folder:%s;frame;key:ctrl+`;frame;termwait:$" % O)
        quits(b)
        b = t.blit(size="1200x700")
        b("folder:%s;open:%s/src/a.c;frame;buildrun;frame" % (W, W))
        pid = pid_of(t, "work/pid")
        rows = said(b)
        t.check("each kept terminal under where it is", [l for l in rows if not l.startswith(("make", "sh", "/bin", "dash"))],
                ["Not open in any window", "", "Open in this window", "", "Enter: open it here, or go to its tab   Delete: end it   r: look again"])
        t.check("the shell left with another folder, idle", "at its prompt, ends in 23 h" in rows[1] or "at its prompt, ends in 24 h" in rows[1], True)
        t.check("the build open here, running", rows[4].startswith("make") and "running for" in rows[4], True)
        t.check("Enter on one here: its tab", b.last(row(5) + ";key:Return;frame;dump").count(">[make*"), 1)
        t.check("Enter on one left: joined here", "$" in b.last("command:Show the kept terminals;keptwait;frame;" + row(2) + ";key:Return;frame;termwait:$;termtext"), True)
        t.check("and it is listed as here", "Not open in any window none" in " ".join(said(b)), True)
        got = b(row(6) + ";key:Delete;frame;asked")[-1]
        t.check("Delete on one that runs: asked first, then ended", got.endswith('is still running. End it?') and drive.wait_for(lambda: not alive(pid), 10 * t.slowdown), True)
        b.close()
    finally:
        done(t)


def test_what_ends_one(t):
    # An idle shell with no blit ends after terminal.keep_idle; a build that
    # runs does not. With terminal.keep off, everything ends with blit.
    setup(t, "blit.opt.terminal.keep_idle = 0.0003\n")
    W = t.path("work")
    try:
        b = t.blit(size="1200x700")
        b("folder:%s;frame;buildrun;key:ctrl+shift+`;frame;termwait:$" % W)
        pid = pid_of(t, "work/pid")
        t.check("two are kept", len(keepers(t)), 2)
        quits(b)
        t.check("the shell, idle, ends", drive.wait_for(lambda: len(keepers(t)) == 1, 20 * t.slowdown), True)
        time.sleep(1.5)
        t.check("the build that runs does not", (alive(pid), len(keepers(t))), (True, 1))
        t.write("work/go", "")
        t.check("until it is done, and has been for as long", none_left(t, 20), True)
        os.remove(t.path("work/go"))
        os.remove(t.path("work/pid"))
        t.init("blit.opt.lsp.enabled = false\nblit.opt.terminal.keep = false\n")
        b = t.blit(size="1200x700")
        b("folder:%s;frame;buildrun" % W)
        pid = pid_of(t, "work/pid")
        t.check("terminal.keep = false: nothing kept, and quitting asks", (keepers(t), quits(b, "key:cmd+Q;asked")[-1]), ([], "1 program is still running in a terminal. Quit and end it?"))
        t.check("and the build ends", drive.wait_for(lambda: not alive(pid), 10 * t.slowdown), True)
    finally:
        done(t)
