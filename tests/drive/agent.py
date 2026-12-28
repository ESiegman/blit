"""blit's agent on another machine outlives the connection: a terminal, a
task, a cell keep running while the connection is down, and are taken back
(with what they wrote meanwhile) when blit connects again, which it does by
itself; and the agent ends once nothing holds it. tests/fake-ssh.sh stands
in for ssh, as in tests/drive/remote.py: what ssh runs (blit-agent
--attach) is killed to cut the connection, the agent itself (--serve) is
left.
"""

import os
import re
import signal
import subprocess
import sys
import time

import drive

# The terminal's first line: its key back to the file, in the Mac's symbols there.
DOCK = "\u2303` back to the file" if sys.platform == "darwin" else "Ctrl+` back to the file"

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
# The end of the file: Cmd+Down on macOS, Ctrl+End elsewhere.
DOCEND = "key:cmd+Down" if sys.platform == "darwin" else "key:cmd+End"
# A terminal there, its prompt come. (Ctrl+` with the text it brings, as a
# real key does: the terminal drops that text, where a scripted key alone
# would leave it to drop the first text typed.)
TERM = "remotewait;key:ctrl+`;text:`;frame;termwait:$"


class There:
    """The machine there (the fake ssh's home), its agent, and the files the cases leave."""

    def __init__(self, t):
        self.t = t
        self.home = t.path("there")
        self.work = os.path.join(self.home, "work")
        self.agent = os.path.join(self.home, ".cache", "blit", "blit-agent")
        self.r = "ssh://box" + self.work
        os.makedirs(self.work)
        os.makedirs(t.path("run"))
        os.chmod(t.path("run"), 0o700)
        t.write(os.path.join(self.work, "notes.txt"), "hello\nworld\n")
        t.init(INIT)
        # (BLIT_AGENT_RUN: the agent's socket in a folder of the test's own;
        # and the agent waits 4 s idle, not 10 min: longer than connecting
        # again takes here.)
        t.env.update(
            {
                "BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"),
                "BLIT_FAKE_HOME": self.home,
                "BLIT_FAKE_DOWN": t.path("down"),
                "BLIT_FAKE_LOG": t.path("tries"),
                "BLIT_AGENT_RUN": t.path("run"),
                "BLIT_AGENT_IDLE": "4",
                # (BLIT_TEST_SH: another shell for its terminals, dash say, whose jobs a hangup does not reach as bash's do.
                # On a Mac, dash: its /bin/sh is bash 3.2, which may print "sh: child setpgid (...): Operation not
                # permitted" over the line a case reads.)
                "BLIT_TERM_SHELL": "exec env PS1='$ ' %s -i" % os.environ.get("BLIT_TEST_SH", "/bin/dash" if t.mac and os.path.exists("/bin/dash") else "/bin/sh"),
            }
        )

    def pids(self, what=""):
        """The agent's processes there (those whose command line has `what` after its name)."""
        r = subprocess.run(["pgrep", "-f", self.agent + (".*" + what if what else "")], stdout=subprocess.PIPE, text=True)
        return [int(p) for p in r.stdout.split()]

    def kill(self, pids):
        for p in pids:
            try:
                os.kill(p, signal.SIGKILL)
            except ProcessLookupError:
                pass

    def serving(self):
        return "serving" if self.pids("--serve") else "gone"

    def ends_within(self, seconds):
        """Whether the agent has ended within that many seconds (the time it takes is what is tested)."""
        drive.wait_for(lambda: not self.pids("--serve"), seconds=seconds, step=0.1)
        return self.serving()

    def cut(self):
        """The connection cut, as a lost link cuts it: what ssh ran there killed (the agent goes on), and that seen."""
        return Later(lambda: "lua:os.execute('kill -9 %s');remotelost" % " ".join(str(p) for p in self.pids("--attach")))

    def tries(self):
        """How many connections were begun (the fake ssh's log)."""
        try:
            with open(self.t.path("tries")) as f:
                return str(len(f.readlines()))
        except OSError:
            return ""

    def down(self, why):
        """The host out of reach meanwhile (why: what ssh says)."""
        return "lua:os.execute('echo \"%s\" > %s')" % (why, self.t.path("down"))

    def back(self):
        return "lua:os.remove('%s')" % self.t.path("down")

    def settle(self):
        """Each case ends with no agent left: blit quit, and nothing was kept."""
        self.ends_within(5)
        self.kill(self.pids())
        for f in os.listdir(self.t.dir):
            if f.startswith("k"):
                os.remove(self.t.path(f))

    def k(self, n):
        return self.t.path("k%s" % n)

    def has(self, n):
        return os.path.exists(self.k(n))

    def read(self, n):
        try:
            with open(self.k(n)) as f:
                return f.read()
        except OSError:
            return ""


def say(b, script):
    """A script run by a blit: what it printed meanwhile and while it ran, as a shell run's stderr had them."""
    a = b._send({"script": script})
    if "error" in a:
        raise drive.Failed(a["error"])
    return a.get("log", []) + a.get("out", [])


def clean(there, lines):
    """The lines joined by " ;; ", the home there written ~ and the test's folder @, a terminal's place and size left out."""
    out = []
    for l in lines:
        l = l.replace(there.home, "~").replace(there.t.dir, "@")
        l = re.sub(r" @[0-9,]* [0-9x]*( ended)", r"\1", l)
        l = re.sub(r" @[0-9,]* [0-9x]*$", "", l)
        l = re.sub("^" + re.escape(DOCK) + r"\|", "", l)
        out.append(l)
    return " ;; ".join(out)


class Later:
    """A step whose script is made when its turn comes (what is before it has
    run), and run with the scripts after it as one, no turn of the main loop
    between them (as a shell suite's one script had them)."""

    def __init__(self, make):
        self.make = make


def run(there, steps, file=None, size="1600x700", env=None):
    """A blit started, each step run (a script, a Later, or a Python step
    given the blit), the blit quit: what it printed."""
    t = there.t
    for f in ("down", "tries"):
        if os.path.exists(t.path(f)):
            os.remove(t.path(f))
    b = t.blit(*([file] if file else []), size=size, env=env)
    lines = list(b.started)
    pending = []

    def flush():
        if pending:
            lines.extend(say(b, ";".join(pending)))
            pending.clear()

    try:
        for s in steps:
            if isinstance(s, Later):
                flush()
                pending.append(s.make())
            elif isinstance(s, str):
                pending.append(s)
            else:
                flush()
                s(b)
        flush()
    finally:
        b.close()
    return clean(there, lines)


def check(t, what, got, want):
    # (The status bar's icons beside a branch and another machine are the
    # font's, where it has them: the words are what is compared.)
    t.check(what, got.replace("⎇ ", "").replace("⇄ ", "").replace(" ", ""), want)


def test_the_agent_outlives_the_connection(t):
    there = There(t)
    # (Each case's program ends while the connection is down, and nothing then
    # holds the agent but its idle time: the suite's 4 s would end it before
    # blit is back when connecting again is slow, the machine busy. Here it
    # waits as it does for anyone; each case's agent is ended by its pid.)
    t.env["BLIT_AGENT_IDLE"] = "600"
    try:
        # Cut, and connected again by itself, it is the same agent, and a
        # terminal there is the same shell, with what it wrote meanwhile.
        k = {}
        got = run(
            there,
            [
                TERM,
                lambda b: k.update(serving1=there.pids("--serve")),
                "text:echo $$ > %s;key:Return;termlast:$;text:sleep 1 && echo AF''TER;key:Return;termwait:sleep 1 && echo AF''TER" % there.k(2),
                there.cut(),
                "remoteback;termwait:AFTER;termlast:$;text:echo $$ > %s;key:Return" % there.k(3),
                lambda b: drive.wait_for(lambda: there.read(3).strip() != ""),
                lambda b: k.update(serving4=there.pids("--serve")),
                "frame;statusdump",
            ],
            there.r + "/notes.txt",
        )
        same_agent = "same agent" if k["serving1"] and k["serving1"] == k["serving4"] else "another agent"
        same_shell = "same shell" if there.read(2) and there.read(2) == there.read(3) else "another shell"
        check(t, "cut and back by itself: the same agent, the same shell, what it wrote meanwhile", "%s | %s | %s" % (got, same_agent, same_shell), "box Terminal: box | | same agent | same shell")
        there.settle()

        # A program that ended while the connection was down: how it ended.
        got = run(there, [TERM + ";text:sleep 1 && exit 3;key:Return;termwait:sleep 1 && exit 3", there.cut(), "remoteback;termend;termdump"], there.r + "/notes.txt")
        # (bash says "exit" as it ends; dash does not.)
        check(t, "a terminal whose shell ended while away: its exit code, once back", got.replace("|exit|", "|"), "$ sleep 1 && exit 3|[exited with code 3] ended 3")
        there.settle()

        # A task (a build) runs on while away: its output, read for problems
        # once back. (It says it has begun in a file, .began, before its
        # second of work: the connection is cut once it has.)
        mk = os.path.join(there.work, "mk")
        t.write(os.path.join(mk, "Makefile"), 'all:\n\t@touch .began\n\t@sleep 1\n\t@echo "x.c:2:5: error: boom" && false\n')
        t.write(os.path.join(mk, "x.c"), "int x;\nint y;\n")
        got = run(
            there,
            ["remotewait;frame;buildrun", lambda b: drive.wait_for(lambda: os.path.exists(os.path.join(mk, ".began"))), there.cut(), "remoteback;buildwait;problemsdump"],
            there.r + "/mk",
        )
        check(t, "a task that ran on while away: its problems once back", got, "button: ▶ make · 1 error | make 1 · failed (exit 2) | file x.c | >E 2:5 boom")
        there.settle()

        # A cell running when the connection went: the kernel goes on there, and
        # what the cell wrote meanwhile comes once back. (Python there: plain python3.)
        t.write(
            os.path.join(there.work, "k.ipynb"),
            '{"cells": [{"cell_type": "code", "execution_count": null, "metadata": {}, "outputs": [], "source": ["import time\\n", "print(\\"EARLY\\", flush=True)\\n", "time.sleep(2)\\n", "print(\\"LATE\\")"]}], "metadata": {}, "nbformat": 4, "nbformat_minor": 5}\n',
        )
        modal = t.write("modal.lua", "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n")
        got = run(
            there,
            ["open:%s/k.ipynb;remotewait;mdwait;vim:2G;key:shift+Return;nbwait:started" % there.r, there.cut(), "frame;statusdump;remoteback;nbwait;nbdump"],
            size="2400x1500",
            env={"BLIT_INIT": modal},
        )
        kept = [re.sub(r"^(?:[0-9]+: *[0-9.]+ s \| )?[0-9]*: *", "", re.sub(r"^.*(kernel waiting for box).*$", r"\1", l)) for l in got.split(" ;; ") if re.search(r"kernel|LATE", l)]
        check(t, "a cell running when the connection went: its output once back", " ;; ".join(kept), "kernel waiting for box ;; LATE")
    finally:
        there.settle()


def test_connecting_again(t):
    there = There(t)
    notes = there.r + "/notes.txt"
    try:
        # At once, then waiting longer each time, and no more than four
        # connections begun in 30 s (the first one counts: a firewall counts
        # it). (12 s with the main thread held: time itself is what is tested.)
        got = run(there, ["remotewait;" + there.down("refused"), there.cut(), "lua:blit.opt.script.timeout_ms = 60000;lua:os.execute('sleep 12');frame;statusdump;%s;remoteback;frame;statusdump" % there.back()], notes)
        check(
            t,
            "down: made again by itself, but no more than four in 30 s",
            "%s | %s begun" % (got, there.tries()),
            "reconnecting to box… ~/work/notes.txt | Ln 1, Col 1 Spaces: 4 LF Plain text ;; box ~/work/notes.txt | Ln 1, Col 1 Spaces: 4 LF Plain text | 5 begun",
        )
        there.settle()

        # Refused (the key, a second factor): not tried again by itself; by
        # hand it is. (4 s of nothing tried: time itself is what is tested.)
        got = run(
            there,
            [
                "remotewait;" + there.down("tester@box: Permission denied (publickey)."),
                there.cut(),
                "lua:blit.opt.script.timeout_ms = 60000;lua:os.execute('sleep 4');frame;statusdump;lua:os.execute('wc -l < %s > %s');%s;command:Reconnect to the servers that dropped;remotewait;frame;statusdump"
                % (t.path("tries"), there.k(5), there.back()),
            ],
            notes,
        )
        check(
            t,
            "refused: not tried again by itself (by hand it is)",
            "%s | %s begun, then %s" % (got, there.read(5).replace(" ", "").strip(), there.tries()),
            "box: not connected (connect again) ~/work/notes.txt | Ln 1, Col 1 Spaces: 4 LF Plain text ;; box ~/work/notes.txt | Ln 1, Col 1 Spaces: 4 LF Plain text | 2 begun, then 3",
        )
        there.settle()

        # Its window to the front: one being made again by itself is tried
        # now (by itself, the next try would be seconds away yet). (4 s held
        # first, for the tries to space out: the second, 2.5 s after the
        # drop, over by then rather than under way as the window comes to the
        # front; then back within the second: how soon is what is tested.)
        got = run(there, ["remotewait;" + there.down("refused"), there.cut(), "lua:blit.opt.script.timeout_ms = 60000;lua:os.execute('sleep 4');%s;focus;remoteback:1000;remotewait;frame;statusdump" % there.back()], notes)
        check(t, "the window to the front: tried at once", got, "box ~/work/notes.txt | Ln 1, Col 1 Spaces: 4 LF Plain text")
        there.settle()

        # A save just after the connection went waits for it to come back, and goes.
        got = run(there, ["remotewait;frame;%s;text:SAVED" % DOCEND, there.cut(), "clock;save;within:300;remoteback;remotewait;frame;statusdump"], notes)
        with open(os.path.join(there.work, "notes.txt")) as f:
            saved = f.read().replace("\n", " ")
        check(t, "a save just after a drop: saved once back", "%s | %s" % (got, saved), "within 300 ms ;; box ~/work/notes.txt | Ln 3, Col 6 Spaces: 4 LF Plain text | hello world SAVED ")
        t.write(os.path.join(there.work, "notes.txt"), "hello\nworld\n")
    finally:
        there.settle()


def test_when_the_agent_ends(t):
    there = There(t)
    notes = there.r + "/notes.txt"
    try:
        # Nothing working and nobody attached: after the idle time (4 s
        # here). blit killed (as a crash would), nothing working (2 s on it
        # still serves: the idle time is what is tested):
        b = t.blit(notes, size="800x600")
        b("remotewait")
        drive.wait_for(lambda: there.pids("--serve"), seconds=4)
        b.proc.kill()
        b.proc.wait()
        first = there.serving()
        time.sleep(2)
        got = "%s, then %s, then %s" % (first, there.serving(), there.ends_within(6))
        check(t, "blit gone, nothing working: the agent ends after the idle time", got, "serving, then serving, then gone")
        there.settle()

        # Something working (a program in front of a terminal's shell) holds
        # it: blit killed once the agent says the program is working. (A
        # second on, it still serves; it ends after the program does.)
        b = t.blit(notes, size="800x600")
        b(TERM + ";text:sleep 5 && touch %s;key:Return;remoteworking" % there.k(6))
        b.proc.kill()
        b.proc.wait()
        time.sleep(1)
        first = there.serving()
        drive.wait_for(lambda: there.has(6), seconds=10)
        got = "%s, then %s | %s" % (first, there.ends_within(7), "it ran to its end" if there.has(6) else "it was ended")
        check(t, "blit gone, something working: the agent waits for it, then ends", got, "serving, then gone | it ran to its end")
        there.settle()

        # Quitting with nothing working: the agent ends at once (within the second).
        got = run(there, [TERM + ";quit;asked"], notes)
        check(t, "quit, nothing working: nothing asked, and the agent ends at once", "%s | %s" % (got, there.ends_within(1)), "nothing asked | gone")
        there.settle()

        # A serial port there (blit-agent --serial, its pump: not kept, and not
        # work): quitting asks nothing, and the agent and the pump end at once.
        k = {}
        got = run(
            there,
            [
                "remotewait;serial:ssh://box%s/no-port;frame" % t.dir,
                lambda b: k.update(pump=drive.wait_for(lambda: there.pids("--serial"))),
                "quit;asked",
            ],
            notes,
        )
        got = "%s | %s | %s | %s" % (got, "pumping" if k["pump"] else "no pump", there.ends_within(1), "pump left" if there.pids("--serial") else "pump gone")
        check(t, "quit with a serial tab there: nothing asked, the agent and its pump end at once", got, "nothing asked | pumping | gone | pump gone")
        there.settle()

        # Quitting with a job: asked; kept, it runs on, and the agent ends after it.
        got = run(there, [TERM + ";text:sleep 2 && touch %s;key:Return;remoteworking;answer:keep;quit;asked" % there.k(7)], notes)
        got = "%s | %s | %s | %s" % (got, there.serving(), there.ends_within(8), "it ran to its end" if there.has(7) else "it was ended")
        check(t, "quit with a job, kept: it runs to its end, then the agent ends", got, "1 job is running on box: keep it running, or end it? | serving | gone | it ran to its end")
        there.settle()
        # (Ended: 2 s on, it has not written its file. Time is what is tested.)
        got = run(there, [TERM + ";text:sleep 2 && touch %s;key:Return;remoteworking;answer:end;quit;asked" % there.k(7)], notes)
        gone = there.ends_within(3)
        time.sleep(2)
        got = "%s | %s | %s" % (got, gone, "it ran to its end" if there.has(7) else "it was ended")
        check(t, "and ended: it ends, and the agent at once", got, "1 job is running on box: keep it running, or end it? | gone | it was ended")
        there.settle()

        # Stopped by hand: everything it runs ends, and it is not made again
        # by itself. (2 s of nothing made again: time is what is tested.)
        got = run(there, [TERM + ";command:Stop the agent on the server;asked;termend;lua:blit.opt.script.timeout_ms = 60000;lua:os.execute('sleep 2');settle;termdump;statusdump"], notes)
        got = "%s | %s | %s begun" % (got, there.serving(), there.tries())
        check(
            t,
            "the agent stopped by hand: what it ran ends, and it is not made again",
            got,
            "blit: blit's agent on box was stopped ;; Stop blit's agent on box? Everything it runs there ends, for every blit. Notebooks' kernels go on. ;; $|[connection to box lost] ended -1 ;; box: agent stopped (connect again) Terminal: box | | gone | 1 begun",
        )
    finally:
        there.settle()


def test_no_lasting_agent(t):
    # Where no socket can be made (a folder others can enter), the agent is the
    # connection's own, as before: what it ran goes with the connection.
    there = There(t)
    os.chmod(t.path("run"), 0o755)
    try:
        got = run(there, [TERM, there.cut(), "termend;termdump"], there.r + "/notes.txt")
        check(t, "no lasting agent: a terminal goes with the connection", got, "$|[connection to box lost] ended -1")
        # And an answer larger than the pipe to ssh takes at once still comes (what
        # waits to go goes as there is room in its output, not its input's).
        t.write(os.path.join(there.work, "large.txt"), "".join("%063d\n" % n for n in range(1, 65537)))
        got = run(there, ["remotewait;%s;frame;statusdump" % DOCEND], there.r + "/large.txt")
        check(t, "no lasting agent: a large file comes whole", got, "box ~/work/large.txt | Ln 65537, Col 1 Spaces: 4 LF Plain text")
    finally:
        os.chmod(t.path("run"), 0o700)
        there.settle()
