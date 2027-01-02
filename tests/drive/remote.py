"""Working on another machine's files ("ssh://host/path"), with
tests/fake-ssh.sh standing in for ssh: it runs what blit asks of the host
here, in a home of its own, so blit's agent is copied and started as it
would be there. No real host is ever asked anything.
"""

import glob
import gzip
import os
import re
import shutil
import signal
import socket
import subprocess
import sys
import time
import zipfile

import drive

# The terminal's first line: its key back to the file, in the Mac's symbols there.
DOCK = "\u2303` back to the file" if sys.platform == "darwin" else "Ctrl+` back to the file"

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
GIT = "blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n"
VIM = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
# The end of the file: Cmd+Down on macOS, Ctrl+End elsewhere.
DOCEND = "key:cmd+Down" if sys.platform == "darwin" else "key:cmd+End"
SAVEAS = "command:Save as…;key:ctrl+U;text:"
SHELL = "exec env PS1='$ ' /bin/sh -i"
# A search there with the connection lost waits while it is being made again
# by itself (blit gives a worker up to 30 s, kRemoteWaitMs), then says why:
# findwait waits that long for it.
LOST = 40000


class Later:
    """A step whose script is made when its turn comes (what is before it has
    run), and run with the scripts after it as one, no turn of the main loop
    between them (as a shell suite's one script had them)."""

    def __init__(self, make):
        self.make = make


class There:
    """The machine there (the fake ssh's home there/, its files showing as
    ~/...), the folder work/ in it, and blit's settings for the runs."""

    def __init__(self, t):
        self.t = t
        self.home = t.path("there")
        self.work = os.path.join(self.home, "work")
        self.r = "ssh://box" + self.work
        self.agent = os.path.join(self.home, ".cache", "blit", "blit-agent")
        t.write("there/work/notes.txt", "hello\nworld\n")
        t.write("there/work/src/main.cpp", "int main() {}\n")
        t.write("home/.ssh/config", "Host box\n    HostName example.invalid\nHost *.wild\n    User x\nHost other second\n")
        self.init = t.write("init.lua", INIT)
        self.git = t.write("git.lua", GIT)
        t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": self.home, "BLIT_FAKE_DOWN": t.path("down")})

    def pids(self):
        r = subprocess.run(["pgrep", "-f", self.agent], stdout=subprocess.PIPE, text=True)
        return [int(p) for p in r.stdout.split()]

    def kill_agent(self):
        """blit's agent there killed (as a restart does): a script's step, made when its turn comes."""
        return Later(lambda: "lua:os.execute('kill -9 %s')" % " ".join(str(p) for p in self.pids()))

    def stall(self, on=True):
        """blit's agent there held still, as a link that has stalled is (or
        going again): a script's step, made when its turn comes."""
        return Later(lambda: "lua:os.execute('kill -%s %s')" % ("STOP" if on else "CONT", " ".join(str(p) for p in self.pids())))

    def drop(self):
        """The connection dropped, as a lost link would: blit's agent there
        killed, the host then out of reach (blit would connect again by
        itself at once), and that seen. (Each run starts with it in reach again.)"""
        down = self.t.path("down")
        return Later(lambda: "lua:os.execute('echo refused > %s');lua:os.execute('kill -9 %s');remotelost" % (down, " ".join(str(p) for p in self.pids())))

    def cut(self):
        """The link alone gone, and each try to connect again given up:
        blit's agent there goes on, with the programs it keeps."""
        ends = lambda: subprocess.run(["pgrep", "-f", self.agent + ".* --attach"], stdout=subprocess.PIPE, text=True).stdout.split()
        return Later(lambda: "lua:os.execute('echo Connection timed out > %s');lua:os.execute('kill -9 %s');remotelost" % (self.t.path("down"), " ".join(ends())))

    def back(self):
        return "lua:os.remove('%s')" % self.t.path("down")

    def clean(self, lines):
        return " ;; ".join(l.replace(self.home, "~").replace(self.t.dir, "@") for l in lines)

    def end(self):
        """No agent of this test's left there (where one was, the test failed to end it)."""
        for p in self.pids():
            try:
                os.kill(p, signal.SIGKILL)
            except ProcessLookupError:
                pass


def say(b, script):
    """A script run by a blit: what it printed meanwhile and while it ran, as a shell run's stderr had them."""
    a = b._send({"script": script})
    if "error" in a:
        raise drive.Failed(a["error"])
    return a.get("log", []) + a.get("out", [])


def lines_of(there, steps, file=None, init=None, slow=None, env=None, size="1600x700", keep_down=False):
    """A blit started (on a host that holds each answer `slow` seconds, if
    given), each step run (a script, a Later, or a Python step given the
    blit), the blit quit: every line it printed."""
    t = there.t
    if not keep_down and os.path.exists(t.path("down")):
        os.remove(t.path("down"))
    e = {"BLIT_INIT": init or there.init}
    if slow:
        e["BLIT_FAKE_SLOW"] = str(slow)
    e.update(env or {})
    if isinstance(steps, str):
        steps = [steps]
    b = t.blit(*([file] if file else []), size=size, env=e)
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
    return lines


def run(there, steps, file=None, **kw):
    """What the run printed, its lines joined by " ;; ", the home there written ~ and the test's folder @."""
    return there.clean(lines_of(there, steps, file, **kw))


def slow(there, steps, file=None, slow=0.5, **kw):
    """As run, on a host that holds each answer that long (half a second)."""
    return run(there, steps, file, slow=slow, **kw)


def rows_unplaced(s):
    """A treedump's rows without where they are down the window (the frame's to say), in a line of " ;; " parts."""
    return " ;; ".join(re.sub(r"@[0-9]+", "", p) if p.startswith("tree:") else p for p in s.split(" ;; "))


def check(t, what, got, want):
    # (The status bar's icons beside a branch and another machine are the
    # font's, where it has them: the words are what is compared.)
    t.check(what, rows_unplaced(got.replace("⎇ ", "").replace("⇄ ", "").replace(" ", "")), rows_unplaced(want))


def read(path):
    try:
        with open(path) as f:
            return f.read()
    except OSError:
        return ""


def flat(path):
    """A file's text, its lines ended by spaces (tr '\\n' ' ')."""
    return read(path).replace("\n", " ")


def test_a_file_there(t):
    # Its tab at once, the text when it comes.
    there = There(t)
    r, w = there.r, there.work
    try:
        # (The host held from answering, BLIT_FAKE_DOWN's "hang", until the
        # frame has been seen: on a busy machine the connection was made and
        # the file read before the script's first frame, GitHub's runner
        # 2026-12-04.)
        t.write("down", "hang\n")
        got = run(there, "frame;statusdump", r + "/notes.txt", keep_down=True)
        os.remove(t.path("down"))
        got = re.sub(r"(connecting to box… ).*/(notes\.txt loading…).*", r"\1\2", got, flags=re.S)  # (after the icon, where it has one; and on Linux where the cursor is, too)
        check(t, 'opened: its tab at once, the text on its way', got, 'connecting to box… notes.txt loading…')
        check(t, 'and then here', run(there, "remotewait;frame;statusdump;dump", r + "/notes.txt"), 'box ~/work/notes.txt | Ln 1, Col 1 Spaces: 4 LF Plain text ;; >[notes.txt*]')
        got = run(there, "remotewait;text:X;save;frame;statusdump;remotewait;frame;statusdump", r + "/notes.txt")
        check(t, 'saved there (on a thread: the tab says so meanwhile)', "%s | %s" % (got, flat(w + "/notes.txt")), 'box ~/work/notes.txt saving… | Ln 1, Col 2 Spaces: 4 LF Plain text ;; box ~/work/notes.txt | Ln 1, Col 2 Spaces: 4 LF Plain text | Xhello world ')
        got = run(there, "remotewait;text:new;save;remotewait;frame;statusdump", r + "/fresh.txt")
        check(t, 'one that is not there: made when saved', "%s | %s" % (got, read(w + "/fresh.txt").rstrip("\n")), 'box ~/work/fresh.txt | Ln 1, Col 4 Spaces: 4 LF Plain text | new')
        check(t, 'a save that fails: the bottom line says why, and it is still changed', run(there, "remotewait;text:lost;save;remotewait;frame;statusdump", r + "/nowhere/lost.txt"), 'blit: cannot save ~/work/nowhere/lost.txt: No such file or directory ;; box ~/work/nowhere/lost.txt ● | Ln 1, Col 5 Spaces: 4 LF Plain text')
        check(t, 'a Save as that fails: the tab keeps its name (and is still saved)', run(there, "remotewait;frame;%s%s/nowhere/x.txt;remotewait;findwait;key:Return;remotewait;frame;statusdump;dump" % (SAVEAS, r), r + "/notes.txt"), 'blit: cannot save ~/work/nowhere/x.txt: No such file or directory ;; box ~/work/notes.txt | Ln 1, Col 1 Spaces: 4 LF Plain text ;; >[notes.txt*]')
        check(t, 'and one on this machine: its folder made for it', run(there, "frame;%s%s/nowhere/x.txt;findwait;key:Return;frame;statusdump;dump" % (SAVEAS, w), w + "/notes.txt"), 'blit: Made the folder ~/work/nowhere for it ;; x.txt | Ln 1, Col 1 Spaces: 4 LF Plain text ;; >[x.txt*]')
        got = run(there, "remotewait;frame;%s%s/copy.txt;remotewait;findwait;key:Return;remotewait;frame;statusdump;dump" % (SAVEAS, r), r + "/notes.txt")
        check(t, 'and one that is written: the tab has the new name', "%s | %s" % (got, flat(w + "/copy.txt")), 'box ~/work/copy.txt | Ln 1, Col 1 Spaces: 4 LF Plain text ;; >[copy.txt*] | Xhello world ')
    finally:
        there.end()


def lua_write(path, text):
    """A Lua step writing a file (as another program would), its newlines written \\n."""
    return "lua:local f = io.open('%s', 'w') f:write('%s') f:close()" % (path, text.replace("\n", "\\n"))


def test_a_file_changed_there_under_changes_here(t):
    # The tab keeps them, a notice says so, and the first save asks (Esc: not
    # saved; or compared first, or saved over it). And one changed there with
    # nothing to say so yet (the window not come back to): the save finds it,
    # and asks too.
    there = There(t)
    T, d = there.home, t.dir
    m = T + "/.moved/m.txt"
    mr = "ssh://box" + m
    changed = lua_write(m, "alpha\nTHERE\n")

    def fresh_m():
        t.write(m, "alpha\nbeta\n")

    try:
        fresh_m()
        got = run(there, "remotewait;frame;%s;text:MINE;%s;reload;remotewait;frame;save;remotewait;finddump;key:Escape;frame;statusdump" % (DOCEND, changed), mr)
        check(t, 'changed there under changes here: said, and saving asks', "%s | %s" % (got, flat(m)), 'blit: m.txt changed on disk: its changes here are kept, and saving asks first (Compare with disk shows the two) ;; pick [] (m.txt changed on disk since it was read here) 3 : >Save over it Compare with disk Revert to disk ;; box ~/.moved/m.txt ● | Ln 3, Col 5 Spaces: 4 LF Plain text | alpha THERE ')
        fresh_m()
        check(t, 'and compared with what is there', run(there, "remotewait;frame;%s;text:MINE;%s;reload;remotewait;frame;save;key:Down;key:Return;remotewait;frame;dump;lsptext" % (DOCEND, changed), mr), 'blit: m.txt changed on disk: its changes here are kept, and saving asks first (Compare with disk shows the two) ;; >[m.txt m.txt (against disk, box)*] ;; @@ -1 +1 @@ /  alpha / -THERE / +beta / +MINE')
        fresh_m()
        got = run(there, "remotewait;frame;%s;text:MINE;%s;save;remotewait;finddump;key:Return;remotewait;frame;statusdump" % (DOCEND, changed), mr)
        check(t, 'changed there unseen: the save asks, and saves over it', "%s | %s" % (got, flat(m)), 'pick [] (m.txt changed on disk since it was read here) 3 : >Save over it Compare with disk Revert to disk ;; box ~/.moved/m.txt | Ln 3, Col 5 Spaces: 4 LF Plain text | alpha beta MINE ')
        fresh_m()
        got = run(there, "remotewait;frame;%s;text:MINE;%s;command:Revert to disk;remotewait;frame;lsptext;key:cmd+Z;lsptext" % (DOCEND, changed), mr)
        check(t, 'Revert to disk: what is there now, one step to undo', "%s | %s" % (got, flat(m)), 'blit: m.txt is as it is on disk (undo brings back what it had here) ;; alpha / THERE /  ;; alpha / beta / MINE | alpha THERE ')
        fresh_m()
        got = run(there, "remotewait;frame;%s;text:MINE;%s;save;remotewait;key:Down;key:Down;key:Return;remotewait;frame;lsptext" % (DOCEND, changed), mr)
        check(t, 'and the same as an answer to the save', "%s | %s" % (got, flat(m)), 'blit: m.txt is as it is on disk (undo brings back what it had here) ;; alpha / THERE /  | alpha THERE ')
        fresh_m()
        got = run(there, "remotewait;frame;%s;text:MINE;save;remotewait;text:X;save;remotewait;frame;statusdump" % DOCEND, mr)
        check(t, 'saved twice, nothing changed there: no question', "%s | %s" % (got, flat(m)), 'box ~/.moved/m.txt | Ln 3, Col 6 Spaces: 4 LF Plain text | alpha beta MINEX ')
        fresh_m()
        check(t, "the save's question with another box open: it waits for that one to close", run(there, "remotewait;frame;%s;text:MINE;%s;save;find:names;text:m.;remotewait;frame;finddump;key:Escape;finddump" % (DOCEND, changed), mr), 'names [m.] 1 of 1 : >m.txt ;; pick [] (m.txt changed on disk since it was read here) 3 : >Save over it Compare with disk Revert to disk')
        fresh_m()
        here = d + "/m.txt"
        changed_here = lua_write(here, "alpha\nTHERE\n")
        t.write("m.txt", "alpha\nbeta\n")
        got = run(there, "frame;%s;text:MINE;%s;reload;frame;save;finddump;key:Return;frame;statusdump" % (DOCEND, changed_here), here)
        check(t, 'and the same on this machine', "%s | %s" % (got, flat(here)), 'blit: m.txt changed on disk: its changes here are kept, and saving asks first (Compare with disk shows the two) ;; pick [] (m.txt changed on disk since it was read here) 3 : >Save over it Compare with disk Revert to disk ;; m.txt | Ln 3, Col 5 Spaces: 4 LF Plain text | alpha beta MINE ')
        # Save all with two of them: each is asked about in turn.
        t.write("a.txt", "a\n")
        t.write("b.txt", "b\n")
        two = "frame;text:X;open:%s/b.txt;frame;text:Y;%s;%s;reload;frame" % (d, lua_write(d + "/a.txt", "A2\n"), lua_write(d + "/b.txt", "B2\n"))
        got = run(there, two + ";command:Save all;frame;finddump;key:Return;frame;finddump;key:Return;frame;statusdump", d + "/a.txt")
        check(t, 'Save all with two changed on disk: asked about each', "%s | %s" % (got, flat(d + "/a.txt") + flat(d + "/b.txt")), 'blit: a.txt changed on disk: its changes here are kept, and saving asks first (Compare with disk shows the two) ;; blit: b.txt changed on disk: its changes here are kept, and saving asks first (Compare with disk shows the two) ;; pick [] (a.txt changed on disk since it was read here) 3 : >Save over it Compare with disk Revert to disk ;; pick [] (b.txt changed on disk since it was read here) 3 : >Save over it Compare with disk Revert to disk ;; b.txt | Ln 1, Col 2 Spaces: 4 LF Plain text | Xa Yb ')
        # Closing its tab with Save, or quitting with Save: the save's question is
        # part of that, which goes on once it is answered "Save over it" (and is
        # called off by "Compare with disk", "Revert to disk" or Esc, the tab kept with its changes).
        t.write("m.txt", "alpha\nbeta\n")
        got = run(there, "frame;%s;text:MINE;%s;reload;frame;answer:save;key:cmd+W;finddump;key:Return;frame;finddump;dump" % (DOCEND, changed_here), here)
        check(t, 'closed with Save, then Save over it: saved, and closed', "%s | %s" % (got, flat(here)), 'blit: m.txt changed on disk: its changes here are kept, and saving asks first (Compare with disk shows the two) ;; pick [] (m.txt changed on disk since it was read here) 3 : >Save over it Compare with disk Revert to disk ;; closed ;; >[untitled*] | alpha beta MINE ')
        # Vim's :wq is the same: it closes once saved over what is on disk.
        wq = t.write("wq.lua", VIM)
        t.write("m.txt", "alpha\nbeta\n")
        got = run(there, "frame;vim:GoMINE<Esc>;%s;reload;frame;vim::wq<CR>;finddump;key:Return;frame;finddump;dump" % changed_here, here, init=wq)
        check(t, ':wq, then Save over it: saved, and closed', "%s | %s" % (got, flat(here)), 'blit: m.txt changed on disk: its changes here are kept, and saving asks first (Compare with disk shows the two) ;; pick [] (m.txt changed on disk since it was read here) 3 : >Save over it Compare with disk Revert to disk ;; closed ;; >[untitled*] | alpha beta MINE ')
        t.write("m.txt", "alpha\nbeta\n")
        got = run(there, "frame;%s;text:MINE;%s;reload;frame;answer:save;key:cmd+W;key:Down;key:Return;frame;finddump;dump" % (DOCEND, changed_here), here)
        check(t, 'and with Compare with disk: it stays, beside what is on disk', "%s | %s" % (got, flat(here)), 'blit: m.txt changed on disk: its changes here are kept, and saving asks first (Compare with disk shows the two) ;; closed ;; >[m.txt m.txt (against disk)*] | alpha THERE ')
        t.write("m.txt", "alpha\nbeta\n")
        got = run(there, "frame;%s;text:MINE;%s;reload;frame;answer:save;key:cmd+W;key:Escape;frame;finddump;dump;statusdump;save;key:Return;frame;dump" % (DOCEND, changed_here), here)
        check(t, 'or Esc: it stays (and saving it later does not close it)', "%s | %s" % (got, flat(here)), 'blit: m.txt changed on disk: its changes here are kept, and saving asks first (Compare with disk shows the two) ;; closed ;; >[m.txt*] ;; m.txt ● | Ln 3, Col 5 Spaces: 4 LF Plain text ;; >[m.txt*] | alpha beta MINE ')
        t.write("a.txt", "a\n")
        t.write("b.txt", "b\n")
        got = run(there, two + ";answer:save;quit;finddump;key:Return;frame;finddump;alive;key:Return;frame;finddump;alive", d + "/a.txt")
        check(t, 'quitting with two of them: asked about each, then out', "%s | %s" % (got, flat(d + "/a.txt") + flat(d + "/b.txt")), 'blit: a.txt changed on disk: its changes here are kept, and saving asks first (Compare with disk shows the two) ;; blit: b.txt changed on disk: its changes here are kept, and saving asks first (Compare with disk shows the two) ;; pick [] (a.txt changed on disk since it was read here) 3 : >Save over it Compare with disk Revert to disk ;; pick [] (b.txt changed on disk since it was read here) 3 : >Save over it Compare with disk Revert to disk ;; running ;; closed ;; quitting | Xa Yb ')
        t.write("a.txt", "a\n")
        t.write("b.txt", "b\n")
        got = run(there, two + ";answer:save;quit;key:Escape;frame;finddump;key:Return;frame;finddump;alive", d + "/a.txt")
        check(t, 'and Esc to the first: still asked about the second, but not out', "%s | %s" % (got, flat(d + "/a.txt") + flat(d + "/b.txt")), 'blit: a.txt changed on disk: its changes here are kept, and saving asks first (Compare with disk shows the two) ;; blit: b.txt changed on disk: its changes here are kept, and saving asks first (Compare with disk shows the two) ;; pick [] (b.txt changed on disk since it was read here) 3 : >Save over it Compare with disk Revert to disk ;; closed ;; running | A2 Yb ')
        # And there: the file changed there seen (the window come back to), or
        # found by the save itself while the close or the quit waits for it.
        fresh_m()
        got = run(there, "remotewait;frame;%s;text:MINE;%s;reload;remotewait;frame;answer:save;key:cmd+W;finddump;key:Return;remotewait;frame;finddump;dump" % (DOCEND, changed), mr)
        check(t, 'there: closed with Save, then Save over it', "%s | %s" % (got, flat(m)), 'blit: m.txt changed on disk: its changes here are kept, and saving asks first (Compare with disk shows the two) ;; pick [] (m.txt changed on disk since it was read here) 3 : >Save over it Compare with disk Revert to disk ;; closed ;; >[untitled*] | alpha beta MINE ')
        fresh_m()
        got = run(there, "remotewait;frame;%s;text:MINE;%s;answer:save;key:cmd+W;remotewait;finddump;key:Return;remotewait;frame;finddump;dump" % (DOCEND, changed), mr)
        check(t, 'there, found by the save the close waits for: asked, then closed', "%s | %s" % (got, flat(m)), 'pick [] (m.txt changed on disk since it was read here) 3 : >Save over it Compare with disk Revert to disk ;; closed ;; >[untitled*] | alpha beta MINE ')
        fresh_m()
        got = run(there, "remotewait;frame;%s;text:MINE;%s;answer:save;key:cmd+W;remotewait;key:Escape;remotewait;frame;finddump;dump;statusdump" % (DOCEND, changed), mr)
        check(t, 'and Esc: it stays', "%s | %s" % (got, flat(m)), 'closed ;; >[m.txt*] ;; box ~/.moved/m.txt ● | Ln 3, Col 5 Spaces: 4 LF Plain text | alpha THERE ')
        a, b = T + "/.moved/a.txt", T + "/.moved/b.txt"
        t.write(a, "a\n")
        t.write(b, "b\n")
        got = run(
            there,
            "remotewait;frame;text:X;open:ssh://box%s;remotewait;frame;text:Y;%s;%s;answer:save;quit;remotewait;finddump;key:Return;frame;finddump;alive;key:Return;remotewait;frame;alive"
            % (b, lua_write(a, "A2\n"), lua_write(b, "B2\n")),
            "ssh://box" + a,
        )
        check(t, 'there, quitting with two the saves find changed: asked about each, then out', "%s | %s" % (got, flat(a) + flat(b)), 'pick [] (a.txt changed on disk since it was read here) 3 : >Save over it Compare with disk Revert to disk ;; pick [] (b.txt changed on disk since it was read here) 3 : >Save over it Compare with disk Revert to disk ;; running ;; quitting | Xa Yb ')
    finally:
        there.end()


def test_a_split_whose_file_cannot_be_read(t):
    # Opened in a split of its own, and not to be read: the split goes with
    # its tab, why is said, and the keys go on in one that is there.
    there = There(t)
    try:
        got = run(there, "frame;vim::vsplit ssh://box/dev/null<CR>;frame;dump:tabs;remotewait;frame;dump:tabs;text:Q;frame;lsptext", t.write("a.txt", "a\n"))
        check(t, "a split of what is not a file: gone, and typing goes on", got, "tabs: H([a.txt*] | >[null*])0.50 ;; blit: not a file: ssh://box/dev/null ;; tabs: >[a.txt*] ;; Qa / ")
    finally:
        there.end()


def test_a_slow_host(t):
    # Each answer held half a second: saving goes back to the keys at once,
    # and the file is saved as it was then when the write has been made
    # (typing meanwhile is kept, and is not saved). Closing its tab, or
    # quitting, waits for it, in a box that says so; Esc there calls that off.
    there = There(t)
    T = there.home
    s = T + "/.slow/slow.txt"
    L = "ssh://box" + T + "/.slow"
    try:
        t.write(s, "hello\nworld\n")
        got = slow(there, "remotewait;text:S;clock;save;within:300;frame;statusdump;text:T;frame;statusdump;remotewait;frame;statusdump", L + "/slow.txt")
        check(t, 'a save on a slow host: at once, and saved when written', "%s | %s" % (got, flat(s)), 'within 300 ms ;; box ~/.slow/slow.txt saving… | Ln 1, Col 2 Spaces: 4 LF Plain text ;; box ~/.slow/slow.txt saving… | Ln 1, Col 3 Spaces: 4 LF Plain text ;; box ~/.slow/slow.txt ● | Ln 1, Col 3 Spaces: 4 LF Plain text | Shello world ')
        t.write(s, "hello\nworld\n")
        got = slow(there, "remotewait;text:C;save;clock;key:cmd+W;within:300;finddump;dump;remotewait;finddump;dump", L + "/slow.txt")
        check(t, 'closing it waits for the save', "%s | %s" % (got, flat(s)), 'within 300 ms ;; pick [] 1 : >Close without waiting ;; >[slow.txt*] ;; closed ;; >[untitled*] | Chello world ')
        check(t, 'Esc: it stays', slow(there, "remotewait;text:E;save;key:cmd+W;key:Escape;finddump;remotewait;dump", L + "/slow.txt"), 'closed ;; >[slow.txt*]')
        got = slow(there, "remotewait;text:N;save;key:cmd+W;key:Return;dump;remotewait", L + "/slow.txt")
        check(t, 'closed without waiting: the save goes on', "%s | %s" % (got, flat(s)), '>[untitled*] | NEChello world ')
        got = slow(there, "remotewait;text:Q;save;quit;finddump;alive;remotewait;finddump;alive", L + "/slow.txt")
        check(t, 'quitting waits for it too', "%s | %s" % (got, flat(s)), 'pick [] 1 : >Quit without waiting ;; running ;; closed ;; quitting | QNEChello world ')
        # (The second save once the first has been written there, before
        # its answer is back: not given way to by the first, still waiting.)
        m = T + "/.moved/m.txt"
        t.write(m, "alpha\nbeta\n")
        got = slow(
            there,
            ["remotewait;frame;%s;text:ONE;save" % DOCEND, lambda b: drive.wait_for(lambda: "ONE" in read(m)), "text:TWO;save;remotewait;frame;finddump;statusdump"],
            "ssh://box" + m,
        )
        check(t, "saved again before the first is written: no question (it is blit's own write there)", "%s | %s" % (got, flat(m)), 'closed ;; box ~/.moved/m.txt | Ln 3, Col 7 Spaces: 4 LF Plain text | alpha beta ONETWO ')
    finally:
        there.end()


def test_a_host_that_does_not_answer_beside_one_that_does(t):
    # Files wanted of a machine still being connected to hold up only their
    # own: another machine's come meanwhile, and are saved.
    there = There(t)
    try:
        t.write("down", "hang other\n")
        b = t.blit("ssh://other%s/notes.txt" % there.work, size="1200x700", env={"BLIT_INIT": there.init})
        try:
            b("frame;open:%s/src/main.cpp" % there.r)

            def came():
                return any("int main" in l for l in say(b, "frame;docdump:0"))

            drive.wait_for(came, 15)
            check(t, "the other machine's file is here", "here" if came() else "not", "here")
            b("text:X;save;frame")
            drive.wait_for(lambda: read(there.work + "/src/main.cpp").startswith("X"), 15)
            check(t, "and saved", flat(there.work + "/src/main.cpp"), "Xint main() {} ")
            os.remove(t.path("down"))
            got = there.clean(say(b, "open:ssh://other%s/notes.txt;remotewait;frame;docdump:0" % there.work))
            check(t, "and the first's once it answers", "hello" if "hello" in got else got, "hello")
        finally:
            if os.path.exists(t.path("down")):
                os.remove(t.path("down"))
            b.close()
    finally:
        there.end()


def test_saved_then_saved_as(t):
    # A save still waiting its turn as the text is saved under another name:
    # both are written.
    there = There(t)
    vim = t.write("vim.lua", VIM)
    try:
        got = slow(there, "remotewait;frame;vim:IA<Esc>;save;vim:AB<Esc>;save;vim::w %s/copy.txt<CR>;remotewait;frame;tabsdump" % there.r, there.r + "/notes.txt", slow=0.7, init=vim)
        check(t, "both written", "%s | %s | %s" % (got.split(" ;; ")[-1], flat(there.work + "/notes.txt"), flat(there.work + "/copy.txt")), "copy.txt | AhelloB world  | AhelloB world ")
    finally:
        there.end()


def test_folders_and_unreachable_hosts(t):
    there = There(t)
    r, d = there.r, t.dir
    try:
        check(t, 'a folder: the working directory', run(there, "remotewait;frame;lua:print(blit.workdir())", r), 'blit: ssh://box~/work')
        got = " ;; ".join(lines_of(there, "remotewait;frame;statusdump;remotedump", r + "/notes.txt", env={"BLIT_FAKE_FAIL": "refused"}))
        check(t, 'a host that cannot be reached: why, and the bar says so', got, 'blit: cannot connect to box: ssh: connect to host: refused ;; box: not connected (connect again) untitled | Ln 1, Col 1 Spaces: 4 LF Plain text ;; box: failed: cannot connect to box: ssh: connect to host: refused; ')
        # And once it can be (connected again from the bar, or its command): what was opened is opened.
        t.write("down", "refused\n")
        got = run(there, "remotewait;frame;statusdump;%s;command:Reconnect to the servers that dropped;remotewait;settle;statusdump;dump" % there.back(), r + "/notes.txt", keep_down=True)
        check(t, 'and connected again: opened then', got, 'blit: cannot connect to box: ssh: connect to host: refused ;; box: not connected (connect again) untitled | Ln 1, Col 1 Spaces: 4 LF Plain text ;; box ~/work/notes.txt | Ln 1, Col 1 Spaces: 4 LF Plain text ;; >[notes.txt*]')
        # Unless something else was opened meanwhile: the bar no longer names box, and it is not opened then.
        t.write("here/local.txt", "here\n")
        t.write("down", "refused\n")
        got = run(there, "remotewait;frame;open:%s/here/local.txt;frame;statusdump;%s;command:Reconnect to the servers that dropped;remotewait;frame;dump" % (d, there.back()), r + "/notes.txt", keep_down=True)
        check(t, 'a file here opened meanwhile: box not named, and not opened when it can be', got, 'blit: cannot connect to box: ssh: connect to host: refused ;; local.txt | Ln 1, Col 1 Spaces: 4 LF Plain text ;; >[local.txt*]')
        t.write("down", "refused\n")
        got = run(there, "remotewait;frame;folder:%s/here;frame;statusdump;%s;command:Reconnect to the servers that dropped;remotewait;frame;dump;lua:print(blit.workdir())" % (d, there.back()), r, keep_down=True)
        check(t, 'and a folder here', got, 'blit: cannot connect to box: ssh: connect to host: refused ;; untitled | Ln 1, Col 1 Spaces: 4 LF Plain text ;; >[untitled*] ;; blit: @/here')
    finally:
        there.end()


def test_hosts_ports_the_log_and_programs_there(t):
    # The hosts ssh's config names, the files it includes too (Include), those
    # gone to lately first, each with the folders Recent holds there; a
    # host:port (ssh -p); the remote log; and blit.system on a host.
    there = There(t)
    r, d = there.r, t.dir
    t.write("home/.ssh/config", "Include config.d/*\nHost box\n    HostName example.invalid\nHost *.wild\n    User x\nHost other second\n")
    t.write("home/.ssh/config.d/lab", "Host=lab\n")
    home = {"HOME": d + "/home"}
    try:
        got = run(there, "find:folder;text:ssh://;finddump", env=home)
        check(t, "the hosts, those included too (no folder to take among them, nor one above)", re.sub(r"\[.*ssh://", "[ssh://", got), "folder [ssh://] 4 : >box/ lab/ other/ second/")
        run(there, "remotewait;frame", r, env=home)  # (in Recent, from here on)
        got = run(there, "find:folder;text:ssh://;finddump", env=home)
        check(t, "the host gone to last first, with its folder (those that fit)", re.sub(r"\[.*ssh://", "[ssh://", got), "folder [ssh://] 5 : >box/ box~/work/ lab/ other/ second/")
        args = t.path("args")
        port = "ssh://box:2222" + there.work
        got = run(there, "remotewait;frame;lua:print(blit.workdir());remotelog", port, env={"BLIT_FAKE_ARGS": args})
        said = [l for l in got.split(" ;; ") if "fake-ssh.sh" not in l]
        check(t, "a host:port: ssh -p, and the log", re.sub(r"Darwin \w+|Linux \w+", "SYSTEM", re.sub(r"answered in \d+ ms", "answered in N ms", " ;; ".join(said))),
              "blit: ssh://box:2222~/work ;; box:2222 ;;   connecting to box:2222 ;;   up: blit-agent %s (SYSTEM), level %s, lasting; hello answered in N ms" % (agent_level(t), agent_level(t)))  # (the level protocol.hpp has)
        with open(args) as f:
            check(t, "(ssh given the port, and the host without it)", re.sub(r".* (-p \S+ -- \S+)$", r"\1", f.read().strip().splitlines()[-1]), "-p 2222 -- box")
        script = ("lua:local r = blit.system({'sh', '-c', 'pwd && echo $0 >&2 && exit 3'}, {host = 'box', cwd = '%s'}) print(r.code, r.stdout, r.stderr);"
                  "lua:blit.system({'sh', '-c', 'echo later'}, {host = 'box'}, function(r) print('done', r.code, r.stdout) end);luawait" % there.work)
        got = run(there, "remotewait;" + script, r)
        check(t, "blit.system on a host: waited for (its folder there, what it wrote, its errors, its code), and not", got, "blit: 3\t~/work ;; \tsh ;;  ;; blit: done\t0\tlater ;; ")
    finally:
        there.end()


def test_the_host_table_and_the_projects_environment(t):
    # init.lua's remote.hosts.NAME: every program there started under its
    # wrap with its env, the agent kept in its agent_dir; and the project's
    # environment there (its .blit/env) in what a terminal there runs.
    there = There(t)
    r, w, T = there.r, there.work, there.home
    init = t.write("hosts.lua", INIT + 'blit.opt.remote.hosts.box = { env = { BLIT_HOSTVAR = "from-the-table" }, wrap = { "env", "BLIT_WRAPPED=yes" }, agent_dir = "scratch/agent" }\n')
    t.write(w + "/envrun/.blit/env", "export BLIT_PROJ_THERE=proj\n")
    t.write(w + "/envrun/show", '#!/bin/sh\necho "$BLIT_PROJ_THERE $BLIT_HOSTVAR $BLIT_WRAPPED" >"$HOME/env.txt"\n', 0o755)
    t.write(w + "/envrun/.blit/run.json", '{ "configurations": [ { "name": "show", "program": "show" } ] }\n')
    agents = os.path.join(T, "scratch", "agent")
    try:
        got = run(there, "remotewait;lua:local x = blit.system({'sh', '-c', 'echo $BLIT_HOSTVAR $BLIT_WRAPPED'}, {host = 'box'}) print(x.stdout);remotelog", r, init=init)
        said = [l for l in got.split(" ;; ") if "fake-ssh.sh" not in l and "up:" not in l]
        check(t, "a program there: under the host's wrap, with its env; the log says so", " ;; ".join(said),
              "blit: from-the-table yes ;;  ;; box ;;   the agent kept in scratch/agent ;;   programs started under env BLIT_WRAPPED=yes with 1 variable ;;   connecting to box ;;   copying blit's agent to box")
        t.check("(the agent kept in the host's agent_dir, beside blit's other files there: the Plots tab's)", len([n for n in os.listdir(agents) if n.startswith("blit-agent-") and not n.endswith(("-askpass", "-edit"))]), 1)
        got = run(there, "remotewait;frame;buildrun;buildwait;builddump", r + "/envrun", init=init)
        check(t, "what a terminal there runs: the project's variables there too", "%s | %s" % (got, read(T + "/env.txt").rstrip("\n")), "Run: >show (last: 0) | proj from-the-table yes")
    finally:
        there.end()
        found = subprocess.run(["pgrep", "-f", agents], stdout=subprocess.PIPE, text=True).stdout.split()
        for p in found:  # (the agent kept there: by its pid, as end() does)
            try:
                os.kill(int(p), signal.SIGKILL)
            except ProcessLookupError:
                pass


def test_the_agent_started_under_srun(t):
    # remote.hosts.NAME.via: the agent itself started under those words
    # there (srun --jobid=N --overlap, onto a job's node; env here), and so
    # every program it starts.
    there = There(t)
    r = there.r
    init = t.write("via.lua", INIT + 'blit.opt.remote.hosts.box = { via = { "env", "BLIT_VIA=through" } }\n')
    try:
        got = run(there, "remotewait;lua:local x = blit.system({'sh', '-c', 'echo $BLIT_VIA'}, {host = 'box'}) print(x.stdout);remotelog", r, init=init)
        said = [l for l in got.split(" ;; ") if "fake-ssh.sh" not in l and "up:" not in l and "copying" not in l]
        check(t, "a program there: the agent's environment, as via gave it; the log says so", " ;; ".join(said),
              "blit: through ;;  ;; box ;;   the agent started under env BLIT_VIA=through ;;   connecting to box")
        said = run(there, "frame", init=t.write("via2.lua", INIT + 'blit.opt.remote.hosts.box = { via = "srun" }\n')).split(" ;; ")[0]
        check(t, "not a list: said", said, 'blit: via2.lua:4: remote.hosts.box.via should be a list like ["srun", "--jobid=48211", "--overlap", "--unbuffered"], with no \' in it')
    finally:
        there.end()


def test_no_key_for_the_host(t):
    # ssh's questions come to blit's box, hidden as they are typed. (The
    # password is the test's own, made up here.)
    there = There(t)
    r, w = there.r, there.work
    pw = "not-a-real-password-42"
    env = {"BLIT_FAKE_PASSWORD": pw}
    try:
        check(t, 'a password asked for, and answered', run(there, "remotewait;finddump;text:%s;finddump;key:Return;remotewait;frame;statusdump" % pw, r + "/notes.txt", env=env), 'ask box "tester@box\'s password:" [] ;; ask box "tester@box\'s password:" [**********************] ;; box ~/work/notes.txt | Ln 1, Col 1 Spaces: 4 LF Plain text')
        check(t, 'a wrong one: ssh says so', " ;; ".join(lines_of(there, "remotewait;text:wrong;key:Return;remotewait;frame;finddump", r + "/notes.txt", env=env)), 'blit: cannot connect to box: tester@box: Permission denied, please try again. ;; closed')
        check(t, 'Esc: not connecting', " ;; ".join(lines_of(there, "remotewait;key:Escape;remotewait;frame;finddump", r + "/notes.txt", env=env)), 'blit: cannot connect to box: tester@box: Permission denied (publickey,password). ;; closed')
        got = run(there, "find:folder;text:ssh://box%s/;remotewait;finddump;text:%s;key:Return;remotewait;findwait;finddump" % (w, pw), env=env)
        check(t, 'asked while the box that opens folders is open: that box comes back', re.sub(r"\[[^]]*ssh://", "[ssh://", got), 'ask box "tester@box\'s password:" [] ;; folder [ssh://box~/work/] 3 : >./ ../ src/')
        # A folder a command asks for: once the password is given, that box is back, and the command goes on with what is chosen.
        got = lines_of(there, "command:Compare two folders\u2026;settle;key:ctrl+U;text:ssh://box%s/;remotewait;finddump;text:%s;key:Return;remotewait;findwait;finddump;key:Return;settle;finddump" % (w, pw), env=env)
        t.check("asked while a command's box is open: the command goes on after", [l.split(" ")[0] + ": " + os.path.basename(l.split("]")[0].rstrip("/")) for l in got],
                ["ask: ask box \"tester@box's password:\" [", "folder: work", "folder: there"])
    finally:
        there.end()


def test_programs_there_ask_in_the_box(t):
    # What blit runs there is given blit's agent as its askpass (GIT_ASKPASS,
    # SSH_ASKPASS, SUDO_ASKPASS): a password it asks for comes to blit's box,
    # and the answer goes back to it. Here a git there (a stand-in before the
    # real one on the PATH there) whose fetch asks "$GIT_ASKPASS" for a
    # server's password, as git does; its push asks and then goes without
    # waiting. (The password is the test's own, made up here.)
    there = There(t)
    T, d = there.home, t.dir
    real = shutil.which("git")
    if not real:
        t.skip("no git")
    repo = d + "/askrepo"
    rr = "ssh://box" + repo
    t.write("askrepo/notes.txt", "one\n")
    git(repo, T, "init", "-q", "-b", "main")
    git(repo, T, "add", "-A")
    git(repo, T, "-c", "user.name=t", "-c", "user.email=t@example.invalid", "commit", "-qm", "first")
    git(repo, T, "remote", "add", "origin", "https://box.example/r.git")  # (a push with no remote is not tried)
    asked = t.path("asked")
    t.write("fakebin/git", "#!/bin/sh\n"
            'for a in "$@"; do\n'
            '    case "$a" in\n'
            '    fetch)\n'
            '        pw=$("$GIT_ASKPASS" "Password for \'https://box.example\': ") || { echo "fatal: could not read Password for \'https://box.example\'" >&2; exit 128; }\n'
            '        printf "%s\\n" "$pw" >"$ASKED"; exit 0 ;;\n'
            '    push)\n'
            '        "$GIT_ASKPASS" "Password for \'https://box.example\': " >/dev/null & sleep 1; kill $!; echo "fatal: gave up" >&2; exit 128 ;;\n'
            '    esac\n'
            'done\n'
            'exec "REAL" "$@"\n'.replace("REAL", real), 0o755)
    fake = t.path("fakebin")
    pw = "not-a-real-password-17"
    init = t.write("ask.lua", GIT + 'blit.opt.remote.hosts.box = { env = { PATH = "%s:%s" } }\n' % (fake, os.environ.get("PATH", "/usr/bin:/bin")))
    quick = t.write("askquick.lua", GIT + 'blit.opt.remote.hosts.box = { env = { PATH = "%s:%s" } }\nblit.opt.remote.askpass_timeout = 1\n' % (fake, os.environ.get("PATH", "/usr/bin:/bin")))
    env = {"ASKED": asked}

    def parts(s):  # (the box's lines, and git's note; not what blit says of the disk there filling)
        return [p for p in s.split(" ;; ") if p.startswith(("ask ", "closed", "main ", "askwait", "askgone"))]

    def boxes(s):  # (the program that asks, before its question: the stand-in's name as the system has it, git or sh)
        return re.sub(r'"\w+: Password', '"Password', " ;; ".join(p for p in parts(s) if not p.startswith("main ")))

    def note(s):
        m = re.search(r"note ([^|;]*)", s)
        return m.group(1).strip() if m else "(no note)"

    try:
        got = run(there, "remotewait;panel;frame;gitwait;git:fetch;askwait;finddump;text:%s;finddump;key:Return;gitwait;finddump" % pw, rr, init=init, env=env)
        check(t, "git there asks for a password: in the box, hidden; the answer goes to it", "%s | %s" % (boxes(got), read(asked).strip()),
              'ask box "Password for \'https://box.example\':" [] ;; ask box "Password for \'https://box.example\':" [**********************] ;; closed | %s' % pw)
        got = run(there, "remotewait;panel;frame;gitwait;git:fetch;askwait;key:Escape;gitwait;finddump;gitdump", rr, init=init, env=env)
        check(t, "Esc: git is told nobody answered", "%s | %s" % (boxes(got), note(got)), "closed | Fetch: fatal: could not read Password for 'https://box.example'")
        got = run(there, "remotewait;panel;frame;gitwait;git:fetch;askwait;askgone:8000;finddump;gitwait;gitdump", rr, init=quick, env=env)
        told = "blit: no answer was typed in time" in got  # (what the askpass said, among git's errors)
        check(t, "unanswered (remote.askpass_timeout = 1): given up, the box closes, and git is told why", "%s | %s | %s" % (boxes(got), told, note(got)),
              "closed | True | Fetch: fatal: could not read Password for 'https://box.example'")
        got = run(there, "remotewait;panel;frame;gitwait;git:push;askwait;finddump;askgone:8000;finddump", rr, init=init, env=env)
        check(t, "a program that goes without waiting for the answer: its box closes", boxes(got), 'ask box "Password for \'https://box.example\':" [] ;; closed')
        # (And every program started there has it, sudo -A's too; ssh asks through it with a terminal or not.)
        # (printf, not printenv: the Mac's printenv takes one name.)
        got = run(there, 'remotewait;lua:local x = blit.system({"sh", "-c", [[printf "%s\\n" "$GIT_ASKPASS" "$SSH_ASKPASS" "$SUDO_ASKPASS" "$SSH_ASKPASS_REQUIRE" | sed "s,.*-askpass$,askpass," | tr "\\n" " "]]}, {host = "box"}) print(x.stdout)', there.r)
        check(t, "what a program there is given", next((p for p in got.split(" ;; ") if " left on " not in p), ""), "blit: askpass askpass askpass force ")
        # (With no init.lua at all, what the settings screen wrote is in effect from the start too.)
        t.write("nolua/overrides.conf", "remote.askpass = false\nlsp.enabled = false\n")
        got = run(there, 'remotewait;lua:local x = blit.system({"sh", "-c", [[echo "given:$GIT_ASKPASS"]]}, {host = "box"}) print(x.stdout)', there.r, init=t.path("nolua/init.lua"))
        t.check("the askpass off in overrides.conf, and no init.lua", [p.strip() for p in got.split(" ;; ") if "given:" in p], ["blit: given:"])
    finally:
        there.end()


def test_folders_the_finder_and_the_box_that_opens_files(t):
    there = There(t)
    r, w, d = there.r, there.work, t.dir
    # (What the cases before it left: fresh.txt made there, and notes.txt
    # the file there opened lately.)
    t.write("there/work/fresh.txt", "new\n")
    t.write("recent", "f\t%s/notes.txt\n" % r)
    try:
        check(t, 'blit.fs, there', run(there, "remotewait;lua:local t = blit.fs.list('%s') table.sort(t, function(a, b) return a.name < b.name end) for _, e in ipairs(t) do print(e.name, e.type) end;lua:print(blit.fs.exists('%s/src'), blit.fs.exists('%s/gone'))" % (r, r, r), r), 'blit: fresh.txt\tfile ;; blit: notes.txt\tfile ;; blit: src\tdir ;; blit: dir\tnil')
        check(t, 'files found by name there (the one opened lately first)', run(there, "remotewait;find:names;text:.;findwait;finddump", r), 'names [.] 3 of 3 : >notes.txt fresh.txt src/main.cpp')
        check(t, 'text searched for there, and a line found opened', run(there, "remotewait;find:text;text:main;findwait;finddump;key:Return;remotewait;frame;statusdump", r), 'text [main] 1 of 1 : >src/main.cpp:1:5 ;; box src/main.cpp | Ln 1, Col 5 Spaces: 4 LF C++')
        check(t, 'the connection lost: a search there says so, not that no line has it', run(there, ["remotewait;find:text;text:main;findwait;key:Escape", there.drop(), "find:text;text:main;findwait:%d;finddump" % LOST], r), 'text [main] 0 of 0 : (The connection to box was lost)')
        check(t, 'and a folder there that could not be listed: why, in both', run(there, ["remotewait", there.drop(), "find:names;text:ma;findwait:%d;finddump;key:cmd+shift+F;findwait:%d;finddump" % (LOST, LOST)], r), 'names [ma] 0 of 0 : (The connection to box was lost) ;; text [ma] 0 of 0 : (The connection to box was lost)')
        # (Search everywhere is given the file's whole name: "main" alone
        # finds commands too, MATLAB's among them.)
        check(t, 'and Search everywhere: why, the commands still there; connected again, the files', run(there, ["remotewait", there.drop(), "key:cmd+K;text:reconn;findwait:%d;finddump;%s;key:Return;remotewait;key:cmd+K;text:main.cpp;findwait;finddump" % (LOST, there.back())], r), 'everywhere [reconn] 1 : (The connection to box was lost) Commands: >Reconnect to the servers that dropped ;; everywhere [main.cpp] 1 : Files: >src/main.cpp')
        check(t, 'connected again while it is open: the files come', run(there, ["remotewait", there.drop(), "key:cmd+K;text:main.cpp;findwait:%d;finddump;%s;command:Reconnect to the servers that dropped;remotewait;findwait;finddump" % (LOST, there.back())], r), 'everywhere [main.cpp] 0 : (The connection to box was lost) ;; everywhere [main.cpp] 1 : Files: >src/main.cpp')
        # A host that does not answer when it is connected to again (the link down:
        # ssh waits): Enter just after typing does not wait for the files there.
        # (Once blit has begun connecting again, by itself: the fake ssh's log
        # has the second connection, which hangs.)
        hang = "lua:os.execute('echo hang > %s')" % t.path("down")
        log = t.path("tries")

        def hanging(b):
            drive.wait_for(lambda: len(read(log).splitlines()) >= 2)

        got = " ;; ".join(lines_of(there, ["remotewait", there.drop(), hang, hanging, "key:cmd+K;text:main.cpp;clock;key:Return;within:300;%s;remotewait;findwait;finddump" % there.back()], r, env={"BLIT_FAKE_LOG": log}))
        check(t, 'and Enter in it with no answer from there: no waiting', got, 'within 300 ms ;; everywhere [main.cpp] 1 : Files: >src/main.cpp')
        for box in ("cmd+P", "cmd+shift+F"):
            if os.path.exists(log):
                os.remove(log)
            got = " ;; ".join(lines_of(there, ["remotewait", there.drop(), hang, hanging, "key:%s;text:main;clock;key:Return;within:300;%s" % (box, there.back())], r, env={"BLIT_FAKE_LOG": log}))
            check(t, "and Enter in Go to file or Search in files (%s) with no answer from there: no waiting" % box, got, "within 300 ms")
        check(t, 'the box that opens files, in a folder there', run(there, "remotewait;find:open;remotewait;finddump;text:src/;remotewait;finddump", r), 'open [ssh://box~/work/] 4 : >../ src/ fresh.txt notes.txt ;; open [ssh://box~/work/src/] 2 : >../ main.cpp')
        check(t, 'a folder listed on a slow host: typing goes on, and its files come when they do', slow(there, "remotewait;find:open;remotewait;clock;text:src/;within:300;finddump;text:m;remotewait;finddump", r), 'within 300 ms ;; open [ssh://box~/work/src/] 1 : >../ ;; open [ssh://box~/work/src/m] 1 : >main.cpp')
        got = run(there, "find:folder;text:ssh://;finddump", env={"HOME": d + "/home"})
        check(t, 'ssh:// typed: the hosts ~/.ssh/config names (not its patterns), the one gone to with its folder first', re.sub(r"\[.*ssh://", "[ssh://", got), 'folder [ssh://] 4 : >box/ box~/work/ other/ second/')
        got = run(there, "find:folder;text:ssh://tester@box;finddump;key:Return;remotewait;settle;finddump;key:Return;lua:print(blit.workdir())", env={"HOME": d + "/home"})
        check(t, 'a host it does not name, typed: offered as it is, and Enter goes to its home folder', re.sub(r"\[[^]]*ssh://", "[ssh://", got), 'folder [ssh://tester@box] 1 : >tester@box/ ;; folder [ssh://tester@box/~/] 3 : >./ ../ work/ ;; blit: ssh://tester@box~')
    finally:
        there.end()


def test_a_name_that_is_a_file_there(t):
    # :w NAME does not write over another file there without a "!" (looked for
    # there, as it is saved), and one file there has one tab, however typed.
    there = There(t)
    r, w = there.r, there.work
    vim = t.write("vim.lua", VIM)
    try:
        t.write("there/work/other.txt", "other\n")
        got = run(there, "remotewait;frame;vim:x:w %s/other.txt<CR>;remotewait;settle;frame;tabsdump" % r, r + "/notes.txt", init=vim)
        t.check(":w NAME of a file that is there: said, not written, the tab as it was", ("a file of that name is there already (:w! NAME writes over it)" in got, got.split(" ;; ")[-1], read(w + "/other.txt"), read(w + "/notes.txt")), (True, "notes.txt", "other\n", "hello\nworld\n"))
        got = run(there, "remotewait;frame;vim:x:w %s/new.txt<CR>;remotewait;settle;frame;tabsdump" % r, r + "/notes.txt", init=vim)
        t.check("a new one: written", (got.split(" ;; ")[-1], read(w + "/new.txt")), ("new.txt", "ello\nworld\n"))
        got = run(there, "remotewait;frame;vim:x:w! %s/other.txt<CR>;remotewait;settle;frame;tabsdump" % r, r + "/notes.txt", init=vim)
        t.check("with !: written over", (got.split(" ;; ")[-1], read(w + "/other.txt")), ("other.txt", "ello\nworld\n"))
        got = run(there, "remotewait;frame;vim::e %s/./src/../notes.txt<CR>;remotewait;settle;frame;tabsdump" % r, r + "/notes.txt", init=vim)
        t.check(":e of the file, with ./ and ../ in its name: its own tab", got.split(" ;; ")[-1], "notes.txt")
    finally:
        there.end()


def git(cwd, home, *args):
    subprocess.run(["git"] + list(args), cwd=cwd, env=dict(os.environ, HOME=home), check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def test_git_run_there(t):
    there = There(t)
    T, d = there.home, t.dir
    repo = d + "/repo"
    rr = "ssh://box" + repo
    t.write("repo/notes.txt", "one\ntwo\nthree\n")
    os.makedirs(repo + "/src")
    git(repo, T, "init", "-q", "-b", "main")
    git(repo, T, "add", "-A")
    git(repo, T, "-c", "user.name=t", "-c", "user.email=t@example.invalid", "commit", "-qm", "first")
    try:
        find = "remotewait;panel;frame;gitwait;frame;key:cmd+shift+F;text:one;key:alt+S;findwait;finddump"
        t.check("Search in files, the changed ones, with none changed: no hits, not every file's", run(there, find, rr, init=there.git).split(" ;; ")[-1].rstrip(" :"), "text [one] {changed} 0 of 0")
        # What the repository there leaves out for itself; and a file over 8 MB, counted there.
        t.write("repo/.git/info/exclude", "/local/\n")
        t.write("repo/local/x.txt", "one\n")
        t.write("repo/capture.log", "one\n" * (9 << 18))
        t.check("all of it: neither what info/exclude names nor a large file, which is said", run(there, "remotewait;panel;frame;gitwait;frame;key:cmd+shift+F;text:one;findwait;finddump", rr, init=there.git).split(" ;; ")[-1], "text [one] 1 of 1 : >notes.txt:1:1 (1 file over 8 MB not searched)")
        os.remove(repo + "/capture.log")
        t.write("repo/notes.txt", "one\nTWO\nthree\nfour\n")
        t.check("one changed: its hits", run(there, find, rr, init=there.git).split(" ;; ")[-1], "text [one] {changed} 1 of 1 : >notes.txt:1:1")
        check(t, "git's view of a repository there", run(there, "remotewait;panel;frame;gitwait;frame;open:%s/notes.txt;remotewait;frame;gitwait;frame;gitwait;frame;gitdump" % rr, rr, init=there.git), 'main | changes M:notes.txt | branches *main | commits 1 "first" | lines 2~ 4+')
        check(t, 'a diff there: its tab names the machine', run(there, "remotewait;panel;frame;gitwait;frame;git:diff:notes.txt;gitwait;dump", rr, init=there.git), '>[untitled notes.txt (changes, box)*]')
        check(t, 'a tab closed while a slow blame of it runs: at once (the blame is stopped)', slow(
                there,
                "remotewait;panel;frame;gitwait;frame;open:%s/notes.txt;remotewait;frame;gitwait;frame;gitwait;command:Show or hide who changed each line (git blame);frame;gitbusy;clock;key:cmd+W;within:300;dump" % rr,
                rr,
                init=there.git,
            ), 'within 300 ms ;; >[untitled*]')
        # Another worktree there, opened from the Git tab: git there names it without
        # the host, and the folder opened (and its file in front) is still that host's.
        git(repo, T, "worktree", "add", "-q", "-b", "feature", d + "/repo-feature")
        check(t, 'another worktree there: opened there', run(there, "remotewait;panel;frame;gitwait;frame;open:%s/notes.txt;remotewait;frame;gitwait;git:opentree:%s/repo-feature;gitwait;remotewait;frame;statusdump;lua:print(blit.workdir())" % (rr, d), rr, init=there.git), 'box feature notes.txt | Ln 1, Col 1 Spaces: 4 LF Plain text ;; blit: ssh://box@/repo-feature')
        # A new worktree there: git there is given the path there (beside the
        # repository), and the tree made is then opened there as another is.
        got = run(there, "remotewait;panel;frame;gitwait;frame;open:%s/notes.txt;remotewait;frame;gitwait;git:worktree:topic;gitwait;remotewait;frame;statusdump;lua:print(blit.workdir())" % rr, rr, init=there.git)
        listed = subprocess.run(["git", "worktree", "list", "--porcelain"], cwd=repo, env=dict(os.environ, HOME=T), stdout=subprocess.PIPE, text=True).stdout
        check(t, 'a new worktree there: made there, and opened', "%s | %d" % (got, listed.splitlines().count("worktree %s/repo-topic" % d)), 'box topic notes.txt | Ln 1, Col 1 Spaces: 4 LF Plain text ;; blit: ssh://box@/repo-topic | 1')
        # One git there will not make (its folder is there already): the Git tab
        # says why (not what git said it was doing first), and the folder stays.
        got = run(there, "remotewait;panel;frame;gitwait;frame;git:worktree:feature;gitwait;gitdump;lua:print(blit.workdir())", rr, init=there.git)
        m = re.search(r".* \| note (.*) ;; (blit: ssh:[^ ]*)$", got)
        check(t, 'a new worktree there that git refuses: why, and the folder stays', "%s ;; %s" % m.groups() if m else "", "New worktree: fatal: '@/repo-feature' already exists ;; blit: ssh://box@/repo")
    finally:
        there.end()


def fakelsp(t):
    """The test language server next to blit, or the test is skipped (as the shell suite's cases were left out)."""
    p = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    if not os.access(p, os.X_OK):
        t.skip("no blit_fakelsp next to blit")
    return p


def test_a_language_server_run_there(t):
    # The test one, next to blit.
    there = There(t)
    d = t.dir
    lsp = fakelsp(t)
    try:
        init = t.write("lsp.lua", 'blit.opt.git.enabled = false\nblit.opt.lsp.servers.fake = { command = { "%s", "--utf8" }, languages = { "cpp" }, roots = { "CMakeLists.txt" } }\n' % lsp)
        t.write("proj/CMakeLists.txt", "")
        t.write("proj/src/e.cpp", "int a;\nint b; // an ERROR here\nint c;\nint d; // and a WARN\n")
        check(t, 'its diagnostics, in the file here', run(there, "remotewait;frame;ready;diagwait;frame;text:];text:d;vimdump", "ssh://box%s/proj/src/e.cpp" % d, init=init), 'NORMAL |  | 2:14 | int b; // an ERROR here')
        # A symbol in a file there not open yet, past letters a server counting
        # UTF-16 counts one unit each: the cursor at its name once the file is here.
        init16 = t.write("lsp16.lua", 'blit.opt.git.enabled = false\nblit.opt.lsp.servers.fake = { command = { "%s" }, languages = { "cpp" }, roots = { "CMakeLists.txt" } }\n' % lsp)
        t.write("proj/w.cpp", "/*" + "é" * 10 + "*/ int wide(int n) {\n}\n")
        check(t, 'a symbol in a file not open there yet: at its name', run(there, "remotewait;frame;ready;key:cmd+alt+P;frame;text:wide;frame;lspanswered;frame;key:Return;remotewait;frame;vimdump", "ssh://box%s/proj/src/e.cpp" % d, init=init16), 'NORMAL |  | 1:30 | /*éééééééééé*/ int wide(int n) {')
        # And a reference found there, in a file not open yet (whose line could
        # not be read when it was found): at its name too, once the file is here.
        t.write("proj/src/f.cpp", "int wide;\n")
        f = "ssh://box%s/proj/src/f.cpp" % d
        check(t, 'a reference in a file not open there yet: at its name', run(there, "remotewait;frame;ready;key:Right;key:Right;key:Right;key:Right;key:shift+F12;lspanswered;key:Down;key:Return;remotewait;frame;vimdump", f, init=init16), 'blit: Reference 2 of 2 ;; NORMAL |  | 1:30 | /*éééééééééé*/ int wide(int n) {')
        check(t, 'and again by F4, once it is open', run(there, "remotewait;frame;ready;key:Right;key:Right;key:Right;key:Right;key:shift+F12;lspanswered;key:Down;key:Return;remotewait;frame;settle;key:F4;key:F4;frame;vimdump", f, init=init16), 'blit: Reference 2 of 2 ;; blit: Reference 1 of 2 ;; blit: Reference 2 of 2 ;; NORMAL |  | 1:30 | /*éééééééééé*/ int wide(int n) {')
    finally:
        there.end()


def test_no_server_for_the_language_there(t):
    # Three are named: said once, not once for each. And the connection lost
    # while they are looked for there: that is said (once), not that none is
    # installed.
    there = There(t)
    r, w = there.r, there.work
    t.write("there/work/src/a.cpp", "int a;\n")
    none = "blit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.lsp.servers.clangd = { enabled = false }"
    for n in (1, 2, 3):
        none += '\nblit.opt.lsp.servers.none%d = { command = { "blit-no-such-server-%d" }, languages = { "cpp" } }' % (n, n)
    init = t.write("none.lua", none + "\n")
    try:
        check(t, 'no server there: said once, and in a toast which, and where', run(there, "remotewait;frame;lspsettle;settle;frame;lspsettle", r + "/src/a.cpp", init=init), 'blit: language server: no language server for this file is installed on box ;; blit: No language server for C++: none of blit-no-such-server-1, blit-no-such-server-2 or blit-no-such-server-3 is installed on box (lsp.servers in Settings)')
        check(t, 'and the same with a user named', run(there, "remotewait;frame;lspsettle;settle;frame;lspsettle;settle;frame;lspsettle", "ssh://tester@box%s/src/a.cpp" % w, init=init), 'blit: language server: no language server for this file is installed on tester@box ;; blit: No language server for C++: none of blit-no-such-server-1, blit-no-such-server-2 or blit-no-such-server-3 is installed on tester@box (lsp.servers in Settings)')
        # (The drop while they are looked for there again, "starting": no answer
        # can come, blit's agent held still first. On a host that is only slow
        # the answer could come before the drop.)
        steps = ["remotewait;frame;lspsettle;settle;frame;lspsettle", there.stall(), "command:Restart the language server;lspdumpwait:starting", there.drop(), "lspsettle;settle;lspsettle"]
        got = run(there, steps, r + "/src/a.cpp", init=init)
        check(t, 'the connection lost while one is looked for there: said, once', got.split(" ;; blit: Language servers started again ;; ")[-1], 'blit: language server: the connection to box was lost')
    finally:
        there.end()


def test_the_tree_on_a_slow_host(t):
    # New, rename and the Trash are done on its thread (the keys go on at
    # once), and it shows them when they are done; a file open in a tab goes
    # with its new name, and what fails says why.
    there = There(t)
    T, d = there.home, t.dir
    t.write("there/.tree/a.txt", "a\n")
    t.write("there/.tree/src/main.cpp", "")
    try:
        got = slow(
            there,
            "remotewait;treewait;open:ssh://box%s/.tree/a.txt;remotewait;key:cmd+shift+E;key:Down;key:cmd+N;text:made.txt;clock;key:Return;within:300;treewait;key:cmd+shift+E;key:End;key:F2;key:cmd+A;text:src;key:Return;treewait;frame;statusdump;key:F2;text:b;key:Return;treewait;frame;statusdump;key:Delete;treewait"
            % T,
            "ssh://box%s/.tree" % T,
            slow=0.3,
        )
        tree = T + "/.tree"
        listed = subprocess.run("ls *", shell=True, cwd=tree, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True).stdout.replace("\n", " ")
        trash = subprocess.run(["ls", T + ("/.Trash" if t.mac else "/.local/share/Trash/files")], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True).stdout.rstrip("\n")
        check(t, "the tree's changes there", "%s | %s| %s" % (got, listed, trash), 'within 300 ms ;; blit: "src" is already there ;; box src/made.txt | Ln 1, Col 1 Spaces: 4 LF Plain text ;; box src/made.txt | Ln 1, Col 1 Spaces: 4 LF Plain text | made.txt main.cpp | b.txt')
        # The tree of a folder there, on a slow host: "Listing…" until its names
        # come (not "This folder is empty"), and then what is in it.
        t.write("there/.listed/some/one.txt", "")
        os.makedirs(T + "/.listed/none")
        check(t, 'a folder there on its way: listing, then its files', slow(there, "remotewait;key:cmd+shift+E;frame;treedump;treewait;frame;treedump", "ssh://box%s/.listed/some" % T, slow=0.3), 'tree: (Listing…) ;; tree: one.txt@42')
        check(t, 'and an empty one', slow(there, "remotewait;key:cmd+shift+E;frame;treedump;treewait;frame;treedump", "ssh://box%s/.listed/none" % T, slow=0.3), 'tree: (Listing…) ;; tree: (This folder is empty)')
        # And one that cannot be listed for want of the connection: why, not that it is empty.
        got = " ;; ".join(lines_of(there, ["remotewait;key:cmd+shift+E;treewait;frame;treedump", there.drop(), "workdir:ssh://box%s/.listed/none;treewait;frame;treedump" % T], "ssh://box%s/.listed/some" % T))
        check(t, 'a folder there with no connection: why', got, 'tree: one.txt@42 ;; tree: (The connection to box was lost)')
    finally:
        there.end()


def fields(got):
    """projectdump's fields left out."""
    return re.sub(r" \| [a-z_]+=[^|]* \| at [0-9]+", "", got)


def test_the_new_project_tab_there(t):
    # Making a project there on a slow host: Create goes back to the keys at
    # once (the form says it is creating), the project is made on its thread
    # once what the host has has been looked at, and its main file opens; one
    # that cannot be made says why in the form. What the host has is looked
    # for on a thread too: a Location changed again, a name typed and Enter on
    # the libraries wait for none of it (the search opens when it has come).
    there = There(t)
    T = there.home
    try:
        got = fields(slow(there, "newproject;project:where=ssh://box%s/proj;project:kind=C;project:build=Make;project:git=false;project:name=app;clock;projectcreate;within:300;projectdump;projectwait;projectdump;remotewait;frame;statusdump" % T, slow=0.2))
        got = got.replace(" C (no colours)", " C")  # (whether this machine has C's grammar is not the question here)
        made = []
        for root, _, names in os.walk(T + "/proj/app"):
            made += ["./" + os.path.relpath(os.path.join(root, n), T + "/proj/app") for n in names]
        check(t, 'a project made there: at once, and made', "%s | %s" % (got, "".join(f + " " for f in sorted(made, key=lambda s: s.encode()))), 'within 300 ms ;; kind=C name=app where=ssh://box~/proj git=off | creating ;; kind=C name=app where=ssh://box~/proj git=off | made ssh://box~/proj/app ;; box src/main.c | Ln 1, Col 1 Spaces: 4 LF C | ./Makefile ./README.md ./compile_flags.txt ./include/app/app.h ./src/app.c ./src/main.c ./tests/test_app.c ')
        check(t, 'and one that is there already: the form says so', fields(run(there, "newproject;project:where=ssh://box%s/proj;project:name=app;projectcreate;projectwait;projectdump" % T)), 'kind=C++ name=app where=ssh://box~/proj git=on | error: ssh://box~/proj/app is there already.')
        got = fields(slow(there, "newproject;project:where=ssh://box%s/a;clock;project:where=ssh://box%s/proj;key:Down;text:n;text:b;key:Return;key:Down;key:Down;key:Down;key:Down;key:Down;key:Return;within:300;projectdump;projectwait;projectdump;finddump" % (T, T), slow=0.3))
        got = re.sub(r" \| error: vcpkg is not to be found.*", " | searched", got)
        got = re.sub(r"^(.*) ;; pick \[.*", r"\1 | searched", got)  # (its vcpkg there, or none)
        check(t, 'what the host has, looked for meanwhile: the form goes on', got, 'within 300 ms ;; kind=C++ name=nb where=ssh://box~/proj git=on | looking ;; kind=C++ name=nb where=ssh://box~/proj git=on | searched')
    finally:
        there.end()


def test_streams_held_there_and_here(t):
    # A program there that writes far faster than what reads it here: no more
    # than a few MB of it are held here (the agent stops reading it meanwhile,
    # or, an older agent, the connection is not read), and all of it comes.
    # And one that takes none of what it is sent for a while: no more than a
    # few MB of it are held for it (the agent tells blit to hold the rest, so
    # that what writes to it waits), and all of it comes.
    there = There(t)
    r = there.r
    try:
        check(t, 'a stream nobody reads for a while: held there', run(there, "remotewait;remotestream:67108864", r + "/notes.txt"), 'streamed 67108864 bytes (exit 0), held a few MB at most')
        check(t, 'and from an agent that cannot pause it', " ;; ".join(lines_of(there, "remotewait;remotestream:67108864", r + "/notes.txt", env={"BLIT_AGENT_LEVEL": "1"})), 'streamed 67108864 bytes (exit 0), held a few MB at most')
        check(t, 'a program there that takes no input for a while: held back here', run(there, "remotewait;remotefeed:67108864", r + "/notes.txt"), 'fed 67108864 bytes, it read 67108864 (exit 0), a few MB taken before it read')
    finally:
        there.end()


NARROW = """#!/bin/sh
# tests/fake-ssh.sh, with what blit sends coming to it at $BLIT_NARROW bytes a second.
perl "HERE/fake-narrow.pl" |
    exec "HERE/fake-ssh.sh" "$@"
"""
SLOWBACK = """#!/bin/sh
# tests/fake-ssh.sh, with what comes back from the host coming at $BLIT_NARROW bytes a second.
"HERE/fake-ssh.sh" "$@" | exec perl "HERE/fake-narrow.pl"
"""


def test_a_big_save_there(t):
    # It does not hold up the keys to a terminal there: the file goes in
    # parts, and what is small goes between them. (Over a connection that
    # carries 8 MB a second to the host: the save takes two seconds. The keys
    # are typed once its parts have begun coming there: the agent's file
    # beside it, .big.txt.blit-XXXXXX.)
    there = There(t)
    r, w = there.r, there.work
    narrow = t.write("narrow-ssh.sh", NARROW.replace("HERE", t.here), 0o755)
    big = w + "/big/big.txt"
    t.write(big, "".join("%063d\n" % n for n in range(1, 262145)))
    try:
        got = run(
            there,
            [
                "remotewait;text:X;key:ctrl+`;frame;termwait:$;key:space;key:ctrl+`;frame;save;key:ctrl+`;key:space;frame",
                lambda b: drive.wait_for(lambda: any(n.startswith(".big.txt.blit-") for n in os.listdir(w + "/big"))),
                "clock;text:echo h''i;key:Return;termwait:hi;within:1000;remotewait;frame;statusdump",
            ],
            r + "/big/big.txt",
            env={"BLIT_SSH": narrow, "BLIT_NARROW": "8000000", "BLIT_TERM_SHELL": SHELL},
            init=there.init,
        )
        with open(big, "rb") as f:
            head = f.read(3).decode()
        check(t, 'a big save there: keys to a terminal there go between its parts', "%s | %s %d" % (got.replace(there.t.dir, "@"), head, os.path.getsize(big)), 'blit: big.txt is large (16 MB): no language server and no soft wrap. "Use the language server and soft wrap in this large file" turns them on. ;; within 1000 ms ;; box Terminal: box | | X00 16777217')
        got = run(there, "remotewait;text:Y;save;remotewait;frame;statusdump", r + "/big/big.txt", env={"BLIT_AGENT_LEVEL": "2"})
        with open(big, "rb") as f:
            head = f.read(3).decode()
        check(t, 'and to an agent from before parts: whole', "%s | %s %d" % (got, head, os.path.getsize(big)), 'blit: big.txt is large (16.0 MB): no language server and no soft wrap. "Use the language server and soft wrap in this large file" turns them on. ;; box ~/work/big/big.txt | Ln 1, Col 2 Spaces: 4 LF Plain text | YX0 16777218')
    finally:
        there.end()


def test_a_big_file_read_from_there(t):
    # It comes the same way: in parts of about 1 MB (kReadAt), with what else
    # the connection carries going between them, the status bar saying how
    # much has come, and a click there stopping it. (Over a connection that
    # brings 8 MB a second back from the host: the 20 MB file takes over two
    # seconds.) No frame from the agent is larger than a part.
    there = There(t)
    r, w = there.r, there.work
    back = t.write("slow-ssh.sh", SLOWBACK.replace("HERE", t.here), 0o755)
    t.write(w + "/big/dump.txt", "".join("%063d\n" % n for n in range(1, 327681)))
    t.write(w + "/big/after.txt", "after\n")

    def slowly(script):
        got = run(there, script, r + "/notes.txt", env={"BLIT_SSH": back, "BLIT_NARROW": "8000000", "BLIT_TERM_SHELL": SHELL})
        return re.sub(r"loading [0-9]* of", "loading N of", got)

    try:
        got = slowly(
            "remotewait;key:ctrl+`;frame;termwait:$;key:space;key:ctrl+`;frame;open:%s/big/dump.txt;fetchwait:2000000;frame;statusdump;key:ctrl+`;key:space;frame;clock;text:echo h''i;key:Return;termwait:hi;within:2000;fetchdump;remotewait;key:ctrl+`;%s;frame;statusdump;remoteframes"
            % (r, DOCEND)
        )
        # (Within 2 s, with the fetch still going after (fetchdump): the whole 20 MB
        # takes 2.5 s at this rate, and before parts the terminal waited for all of
        # it, 2.9 s; GitHub's runner answered in 1.1 s, this Mac in 0.2.)
        check(t, 'a big file read from there: in parts, said as it comes, a terminal there answering meanwhile', got, 'box ~/work/big/dump.txt loading N of 20 MB… | Ln 1, Col 1 Spaces: 4 LF Plain text ;; within 2000 ms ;; fetching dump.txt (20 MB) ;; blit: dump.txt is large (20 MB): no language server and no soft wrap. "Use the language server and soft wrap in this large file" turns them on. ;; box ~/work/big/dump.txt | Ln 327681, Col 1 Spaces: 4 LF Plain text ;; box: no frame over 1 MB')
        check(t, 'stopped from the status bar: its tab goes, and the connection goes on', slowly("remotewait;open:%s/big/dump.txt;fetchwait:2000000;frame;statusclick:loading;remotewait;fetchdump;open:%s/big/after.txt;remotewait;frame;dump;statusdump;remoteframes" % (r, r)), 'blit: Stopped reading ssh://box~/work/big/dump.txt ;; nothing fetched ;; >[notes.txt after.txt*] ;; box ~/work/big/after.txt | Ln 1, Col 1 Spaces: 4 LF Plain text ;; box: no frame over 1 MB')
        # (Within 1 s, well short of the 2.5 s the whole file takes: the parts
        # already on their way come first. GitHub's runner, four suites at
        # once, took 0.6 s.)
        check(t, 'and by closing its tab', slowly("remotewait;open:%s/big/dump.txt;fetchwait:2000000;key:cmd+W;clock;remotewait;within:1000;fetchdump;frame;dump" % r), 'within 1000 ms ;; nothing fetched ;; >[notes.txt*]')
        # From an agent before parts (level 4): whole, as before.
        check(t, 'and from an agent before parts: whole', run(there, "remotewait;fetchdump;%s;frame;statusdump" % DOCEND, r + "/big/dump.txt", env={"BLIT_AGENT_LEVEL": "4"}), 'blit: dump.txt is large (20 MB): no language server and no soft wrap. "Use the language server and soft wrap in this large file" turns them on. ;; nothing fetched ;; box ~/work/big/dump.txt | Ln 327681, Col 1 Spaces: 4 LF Plain text')
        # Any large answer comes in parts: a folder of 20,000 names (1.3 MB of them).
        os.makedirs(w + "/many")
        for n in range(1, 20001):
            open("%s/many/%060d" % (w, n), "w").close()
        got = run(there, "remotewait;lua:local f = io.open('%s', 'w') f:write(#blit.fs.list('%s/many')) f:close();remoteframes" % (t.path("count"), r), r + "/notes.txt")
        check(t, "a large answer (a folder's names): in parts", "%s | %s names" % (got, read(t.path("count"))), 'box: no frame over 1 MB | 20000 names')
    finally:
        there.end()


def test_paths_there_and_the_machine_named(t):
    # gf and a click on a path there (Cmd+click in a terminal takes the same
    # way): the file there, or, if it is not there, no new tab but a word.
    there = There(t)
    r, w, d = there.r, there.work, t.dir
    t.write(w + "/links.txt", "src/main.cpp\nmissing.cpp\nmissing.cpp:3\n")
    vim = t.write("vim.lua", VIM)
    try:
        check(t, 'gf on a name there opens the file there', run(there, "remotewait;vim:gf;remotewait;frame;dump", r + "/links.txt", init=vim), '>[links.txt main.cpp*]')
        check(t, 'one that is not there is said so, and leaves no tab', run(there, "remotewait;vim:jgf;remotewait;frame;dump", r + "/links.txt", init=vim), 'blit: No file ssh://box~/work/missing.cpp ;; >[links.txt*]')
        check(t, 'nor does it at a line (as a click on a path:line does)', run(there, "remotewait;vim:2jgf;remotewait;frame;dump", r + "/links.txt", init=vim), 'blit: No file ssh://box~/work/missing.cpp ;; >[links.txt*]')
        os.remove(w + "/links.txt")
        # The status bar names the machine of the tab in front: none for a file
        # here, with the folder there; a terminal's own, with the folder on another.
        t.write("local.txt", "here\n")
        got = run(there, "remotewait;open:%s/local.txt;frame;statusdump" % d, r)
        check(t, 'a file here, the folder there: no machine', re.sub(r"[^ ]*/local\.txt.*", "local.txt", got), 'local.txt')  # (the file's path, and what follows it, as wide as the window allows)
        got = " ;; ".join(lines_of(there, "remotewait;key:ctrl+`;frame;termwait:$;workdir:%s;remotewait;frame;statusdump" % r, "ssh://other" + w, env={"BLIT_TERM_SHELL": SHELL}))
        check(t, "a terminal on one machine, the folder on another: the terminal's", got, 'other Terminal: other |')
    finally:
        there.end()


def nocolours(got):
    """(Whether this machine has C++'s grammar is not the question here.)"""
    return got.replace(" (no colours)", "")


def test_header_and_source_there(t):
    # Looked for there (with no language server to ask): beside it, elsewhere
    # in the project (not in a build folder), or none; on a slow host, the
    # keys go on meanwhile.
    there = There(t)
    r, w = there.r, there.work
    t.write(w + "/sw/a.hpp", "int a();\n")
    t.write(w + "/sw/a.cpp", "int a() { return 1; }\n")
    t.write(w + "/sw/z.hpp", "int z;\n")
    t.write(w + "/sw/include/kernels.hpp", "int k();\n")
    t.write(w + "/sw/src/gpu/kernels.hip", "int k() { return 2; }\n")
    t.write(w + "/sw/build/kernels.cpp", "")
    sw = "command:Switch between header and source;remotewait;frame;statusdump"
    try:
        check(t, 'the other half, there', nocolours(run(there, "remotewait;open:{0}/sw/a.hpp;remotewait;{1};open:{0}/sw/include/kernels.hpp;remotewait;{1};open:{0}/sw/z.hpp;remotewait;{1}".format(r, sw), r + "/sw")), 'box a.cpp | Ln 1, Col 1 Spaces: 4 LF C++ ;; box src/gpu/kernels.hip | Ln 1, Col 1 Spaces: 4 LF HIP ;; blit: No header or source found for z.hpp ;; box z.hpp | Ln 1, Col 1 Spaces: 4 LF C++')
        check(t, 'and on a slow host', nocolours(slow(there, "remotewait;open:%s/sw/include/kernels.hpp;remotewait;clock;command:Switch between header and source;within:300;remotewait;frame;statusdump" % r, r + "/sw")), 'within 300 ms ;; box src/gpu/kernels.hip | Ln 1, Col 1 Spaces: 4 LF HIP')
    finally:
        there.end()


def test_an_imported_module_there(t):
    # "Go to the imported module" on another machine: looked for there, and
    # only what names the module read from here (on a host that holds each
    # answer half a second, the many others would take minutes).
    there = There(t)
    try:
        for i in range(60):
            t.write("there/work/mods/src/f%d.cpp" % i, "int f%d() { return %d; }\n" % (i, i))
        t.write("there/work/mods/src/main.cpp", "import text.lines;\nimport nowhere;\nint main() {}\n")
        t.write("there/work/mods/src/it's text.cppm", "export module text.lines;\n")
        t.write("there/work/mods/src/lines.cpp", "module text.lines;\n")
        t.write("there/work/mods/build/old.cppm", "export module text.lines;\n")
        r = there.r + "/mods"
        go = "command:Go to the imported module;remotewait;settle;frame;statusdump"
        got = nocolours(run(there, "remotewait;workdir:%s;remotewait;%s" % (r, go), r + "/src/main.cpp"))
        check(t, "the interface, there", got.split(" ;; ")[-1].split(" | ")[0], "box src/it's text.cppm")
        got = nocolours(slow(there, "remotewait;workdir:%s;remotewait;%s" % (r, go), r + "/src/main.cpp"))
        check(t, "and on a slow host", got.split(" ;; ")[-1].split(" | ")[0], "box src/it's text.cppm")
        got = run(there, "remotewait;workdir:%s;remotewait;key:Down;%s" % (r, go), r + "/src/main.cpp")
        t.check("one no file there declares", "No unit in the project declares nowhere" in got, True)
    finally:
        there.end()


def test_run_configurations_there(t):
    # The Run button runs the program there, by its path there (not
    # ssh://...), in its folder, after its build.
    there = There(t)
    r, w, T = there.r, there.work, there.home
    t.write(w + "/run/bin/hello", '#!/bin/sh\necho "ran $1 in $(basename "$PWD")" >"$HOME/ran.txt"\n', 0o755)
    t.write(w + "/run/Makefile", "all:\n\ttouch built\n")
    t.write(w + "/run/.blit/run.json", '{ "configurations": [ { "name": "hello", "program": "bin/hello", "args": ["5"] } ] }\n')
    try:
        got = run(there, "remotewait;frame;buildrun;buildwait;builddump", r + "/run")
        check(t, 'a run configuration there: run there', "%s | %s" % (got, read(T + "/ran.txt").rstrip("\n")), 'Run: >hello | Make: make make all compile_commands.json (last: 0) | ran 5 in run')
        t.write(w + "/run/.blit/run.json", '{ "configurations": [ { "name": "hello", "program": "bin/hello", "args": ["6"], "cwd": "bin", "build": "make" } ] }\n')
        got = run(there, "remotewait;frame;buildrun;buildwait;builddump", r + "/run")
        check(t, 'and with its build first, in its own folder', "%s | %s | %s" % (got, read(T + "/ran.txt").rstrip("\n"), "".join(n + " " for n in sorted((n for n in os.listdir(w + "/run") if not n.startswith(".")), key=lambda s: s.encode()))), 'Run: >hello | Make: make make all compile_commands.json (last: 0) | ran 6 in bin | Makefile bin built ')
    finally:
        there.end()


def test_vscode_files_there(t):
    # .vscode's variables are the folder's machine's, its own files' paths there.
    there = There(t)
    r, w, T = there.r, there.work, there.home
    t.write(w + "/vs/.vscode/tasks.json", '{ "tasks": [ { "label": "say", "type": "shell", "command": "echo ${userHome} ${env:HOME} [${env:BLIT_NOT_SET}]" }, { "label": "odd", "type": "shell", "command": "echo ${env:A-B}" } ] }\n')
    t.write(w + "/vs/.vscode/launch.json", '{ "configurations": [ { "name": "Board", "type": "cortex-debug", "request": "launch", "servertype": "external", "gdbTarget": "localhost:3333", "executable": "${workspaceFolder}/app.elf", "svdFile": "${workspaceFolder}/chip.svd" } ] }\n')
    try:
        got = lines_of(there, "remotewait;frame;buildsettle;lua:for _, x in ipairs(blit.build.tasks()) do if x.system == 'VS Code' then print(x.name .. ' | ' .. x.cmd .. ' | ' .. x.program) end end;buildrun:odd;frame", r + "/vs")
        got = [l[len("blit: "):] for l in got if l.startswith("blit: ")]
        t.check("the home and the variables there", [l for l in got if l.startswith("say")], ["say | echo %s %s [] | " % (T, T)])
        t.check("a variable no shell has: said on its row", [l for l in got if "it uses" in l], ["it uses ${env:A-B}, which the folder's machine did not say"])
        t.check("its program, there", [l for l in got if l.startswith("Board")], ["Board | %s/vs/app.elf | %s/vs/app.elf" % (w, r)])
    finally:
        there.end()


PYTEST = """#!/bin/sh
for a in "$@"; do
    case $a in
        --collect-only) printf 'tests/test_a.py::test_one\\ntests/test_a.py::test_two\\n'; exit 0 ;;
        --junitxml=*) out=${a#--junitxml=} ;;
    esac
done
printf '<testsuites><testsuite><testcase classname="tests.test_a" name="test_one" time="0.01"/><testcase classname="tests.test_a" name="test_two" time="0.01"><failure message="1 is not 2">x</failure></testcase></testsuite></testsuites>\\n' >"$out" || exit 1
exit 1
"""
COVERAGE = """#!/bin/sh
case $1 in
    run) shift 3; exec pytest "$@" ;;
    json) while [ $# -gt 0 ]; do [ "$1" = -o ] && out=$2; shift; done
          printf '{"files": {"tests/test_a.py": {"executed_lines": [1, 2, 5, 6], "missing_lines": [3]}}}\\n' >"$out" ;;
esac
"""


def test_lines_sent_to_a_slow_console(t):
    # Lines sent to a Python console whose machine takes longer to answer than
    # the 5 s a console that never asks for pastes is given: kept until it runs.
    there = There(t)
    try:
        t.write(there.work + "/late/.venv/bin/ipython", '#!/bin/sh\nprintf "\\033[?2004hIn [1]: "\nwhile read -r line; do :; done\n', 0o755)
        t.write(there.work + "/late/a.py", "print(6 * 7)\n")
        hung = Later(lambda: there.drop().make().replace("echo refused", "echo hang"))
        late = ["remotewait;pywait;frame", hung, "wait:1000;command:Send the lines to the Python console;command:Open the Python console;frame;wait:5500;termdump;%s;termwait:print(6 * 7);termdump" % there.back()]
        got = run(there, late, there.r + "/late/a.py")
        t.check("connecting to its machine, then with them in its prompt", re.sub(r"@[0-9]+,[0-9]+ [0-9x]+", "@", got), "Connecting to box\u2026 @ ;; In [1]: ^[[200~print(6 * 7)^[[201~ @")
    finally:
        there.end()


def test_python_and_tests_there(t):
    there = There(t)
    r, w, T, d = there.r, there.work, there.home, t.dir
    term = lambda got: re.sub(r" @[0-9,]* [0-9x]*$", "", got)
    try:
        # The Python console in a folder there with a virtual environment: its
        # IPython, by its path there; chosen there, so that opening it waits for
        # nothing on a slow host.
        t.write(w + "/py/.venv/bin/ipython", '#!/bin/sh\nprintf "In [1]: "\nread line\n', 0o755)
        check(t, "the Python console there: the folder's IPython", term(run(there, "remotewait;command:Open the Python console;frame;termwait:In [1];termdump", r + "/py")), 'In [1]:')
        check(t, 'opened at once on a slow host', term(slow(there, "remotewait;clock;command:Open the Python console;within:300;termwait:In [1];termdump", r + "/py")), 'within 300 ms ;; In [1]:')
        # pytest there (a stand-in, on the PATH the host is given: one test that
        # passes, one that fails, and its report where it is told to write it).
        t.write("bin/pytest", PYTEST, 0o755)
        t.write(w + "/py/tests/test_a.py", "def test_one():\n    pass\n\n\ndef test_two():\n    assert 1 == 2\n")
        path = {"PATH": d + "/bin" + os.pathsep + t.env["PATH"]}
        check(t, 'the tests run on a slow host: at once, and how they went', slow(there, "remotewait;testdump;clock;command:Run the tests;within:300;testdump", r + "/py", env=path), 'tests/test_a.py: .test_one .test_two ;; within 300 ms ;; blit: 1 failed, 1 passed ;; tests/test_a.py: +test_one xtest_two')
        # Their reports are written there and read back, not in this machine's temp
        # folder (which the host cannot write in here: on a real host it is not
        # there); and the marks beside the tests in a file there. With coverage too
        # (coverage.py's stand-in: the run through pytest's, and what ran as JSON).
        t.write("bin/coverage", COVERAGE, 0o755)
        os.makedirs(d + "/ro")
        os.chmod(d + "/ro", 0o555)
        reports = lambda: str(sum(1 for n in os.listdir(T + "/.cache/blit") if "blit-tests" in n))
        ro = dict(path, TMPDIR=d + "/ro")
        got = " ;; ".join(lines_of(there, "workdir:%s/py;remotewait;testdump;command:Run the tests;testdump" % r, r + "/py/tests/test_a.py", env=ro))
        check(t, "pytest's report read back from there, and the marks in the file there", "%s | %s" % (got, reports()), 'tests/test_a.py: .test_one .test_two | here: 1. 5. ;; blit: 1 failed, 1 passed ;; tests/test_a.py: +test_one xtest_two | here: 1+ 5x | 0')
        got = " ;; ".join(lines_of(there, "workdir:%s/py;remotewait;command:Run the tests with coverage;testdump;coveragedump" % r, r + "/py/tests/test_a.py", env=ro))
        check(t, "and coverage.py's", "%s | %s" % (got, reports()), 'blit: Looking for the tests… ;; blit: Coverage: 80% of the lines in 1 files ;; tests/test_a.py: +test_one xtest_two | here: 1+ 5x ;; here: ran 1 2 5 6, missed 3 | files: tests/test_a.py=80% | 0')
        # CTest's, in a build folder there (where cmake is, to configure it).
        cmake = shutil.which("cmake")
        if cmake:
            t.write(w + "/ct/CMakeLists.txt", 'cmake_minimum_required(VERSION 3.21)\nproject(ct NONE)\nenable_testing()\nadd_test(NAME passes COMMAND sh -c "exit 0")\nadd_test(NAME fails COMMAND sh -c "exit 1")\n')
            subprocess.run([cmake, "-S", w + "/ct", "-B", w + "/ct/build"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)
            got = " ;; ".join(lines_of(there, "remotewait;testdump;command:Run the tests;testdump", r + "/ct", env={"TMPDIR": d + "/ro"}))
            check(t, "CTest's tests there: found, run, and their report read back", "%s | %s" % (got, reports()), 'build: .passes .fails ;; blit: 1 failed, 1 passed ;; build: +passes xfails | 0')
            # And with GCC's coverage (where there is a GCC): the build folder's
            # compiler read there first, gcov's report read back.
            gcc = None
            for c in ("g++-16", "g++-15", "g++-14", "g++-13", "g++"):
                if shutil.which(c) and "Free Software Foundation" in subprocess.run([c, "--version"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True).stdout:
                    gcc = c
                    break
            if gcc:
                t.write(w + "/cov/CMakeLists.txt", "cmake_minimum_required(VERSION 3.21)\nproject(cov CXX)\nenable_testing()\nadd_executable(run run.cpp)\nadd_test(NAME runs COMMAND run)\n")
                t.write(w + "/cov/run.cpp", "int never() {\n    return 3;\n}\n\nint main() {\n    int sum = 0;\n    for (int i = 0; i < 3; ++i) sum += i;\n    return sum == 3 ? 0 : 1;\n}\n")
                subprocess.run([cmake, "-S", w + "/cov", "-B", w + "/cov/build", "-DCMAKE_CXX_COMPILER=" + gcc, "-DCMAKE_CXX_FLAGS=--coverage"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)
                subprocess.run([cmake, "--build", w + "/cov/build"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)
                out = lines_of(there, "workdir:%s/cov;remotewait;command:Run the tests with coverage;testdump;coveragedump" % r, r + "/cov/run.cpp", env={"TMPDIR": d + "/ro"})
                check(t, "GCC's coverage there", "%s | %s" % (out[-1] if out else "", reports()), 'here: ran 5 6 7 8, missed 1 2 | files: run.cpp=67% | 0')
                # Asked for again on a slow host while the compiler is still being
                # read there: the tests run once, and what ran is shown. (The
                # first ask is reading it from the moment it is made.)
                got = slow(there, "workdir:%s/cov;remotewait;testdump;command:Run the tests with coverage;command:Run the tests with coverage;testdump;coveragedump" % r, r + "/cov/run.cpp", slow=0.3)
                check(t, 'and asked for twice on a slow host: run once', "%s | %s" % (got, reports()), 'build: .runs ;; blit: Coverage: 67% of the lines in 1 files ;; build: +runs ;; here: ran 5 6 7 8, missed 1 2 | files: run.cpp=67% | 0')
    finally:
        if os.path.isdir(d + "/ro"):
            os.chmod(d + "/ro", 0o755)
        there.end()


def test_when_blit_goes(t):
    # All its agent started there goes, and the agent too: a language server
    # whose worker will not end on SIGTERM and holds the server's output open
    # is ended with its process group, killed if it must.
    there = There(t)
    d = t.dir
    lsp = fakelsp(t)
    t.write("srv/CMakeLists.txt", "")
    t.write("srv/a.cpp", "int a;\n")
    t.write("lingers.sh", "#!/bin/sh\ntrap '' TERM\nsleep 600 &\necho $! >\"%s/lingers.pid\"\nexec \"%s\" \"$@\"\n" % (d, lsp), 0o755)
    lingers = t.write("lingers.lua", 'blit.opt.git.enabled = false\nblit.opt.lsp.servers.fake = { command = { "%s" }, languages = { "cpp" }, roots = { "CMakeLists.txt" } }\n' % (d + "/lingers.sh"))
    worker = None
    try:
        run(there, "remotewait;frame;ready", "ssh://box%s/srv/a.cpp" % d, init=lingers)
        w = read(d + "/lingers.pid").strip()
        worker = int(w) if w else None

        def alive():
            up = False
            if worker:
                try:
                    os.kill(worker, 0)
                    up = True
                except OSError:
                    pass
            return "running" if up or there.pids() else "ended"

        drive.wait_for(lambda: alive() == "ended", seconds=6)
        got = "%s %s" % ("a worker" if worker else "", alive())
        check(t, "blit gone: the agent and a language server's stubborn worker end there", got, 'a worker ended')
        # A server that has exited while what it started still holds its
        # output: its pid is kept (not waited for) until that output closes, so
        # that what is sent to its process group cannot reach another program
        # given the pid meanwhile. (Read once the server has exited: a zombie.)
        t.write("leaves.sh", '#!/bin/sh\necho $$ >"%s/leaves.pid"\nsleep 30 &\n' % d, 0o755)
        leaves = t.write("leaves.lua", 'blit.opt.git.enabled = false\nblit.opt.lsp.servers.fake = { command = { "%s" }, languages = { "cpp" }, roots = { "CMakeLists.txt" } }\n' % (d + "/leaves.sh"))

        def stat():
            p = read(d + "/leaves.pid").strip()
            return subprocess.run(["ps", "-o", "stat=", "-p", p], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True).stdout.strip()[:1] if p else ""

        got = run(
            there,
            ["remotewait;frame", lambda b: drive.wait_for(lambda: stat() == "Z"), "lua:print('held ' .. blit.system({ 'sh', '-c', 'ps -o stat= -p $(cat %s/leaves.pid)' }).stdout:sub(1, 1))" % d],
            "ssh://box%s/srv/a.cpp" % d,
            init=leaves,
        )
        leader = int(read(d + "/leaves.pid").strip() or 0)

        def gone():
            try:
                os.kill(leader, 0)
                return False
            except OSError:
                return True

        drive.wait_for(gone, seconds=6)
        check(t, 'a server that exited before its worker: its pid kept until the worker has gone', "%s, %s" % (got, "then gone" if gone() else "still there"), 'blit: held Z, then gone')
    finally:
        if worker:
            try:
                os.kill(worker, signal.SIGKILL)  # (where it failed: none left behind by the test)
            except OSError:
                pass
        there.end()


def test_terminals_there(t):
    # The machine there lost what blit ran (its agent killed: as a restart does):
    # a terminal there says so once connected again, not that its program failed.
    there = There(t)
    r, w, d = there.r, there.work, t.dir
    sh = {"BLIT_TERM_SHELL": SHELL}
    ended = lambda lines: " ;; ".join(re.sub(r" @.*ended", " ended", l) for l in lines)
    try:
        check(t, 'a terminal there whose machine lost it', ended(lines_of(there, ["remotewait;key:ctrl+`;frame;termwait:$", there.kill_agent(), "termend;termdump"], r + "/notes.txt", env=sh)), DOCK + '|$|[connection to box lost] ended -1')
        check(t, 'and one opened just after: why, and no exit code', ended(lines_of(there, ["remotewait", there.drop(), "key:ctrl+`;frame;termend;termdump"], r + "/notes.txt")), DOCK + '|the connection to box was lost ended 1')
        # A terminal on another machine than the folder's: the status bar names the terminal's.
        check(t, 'a terminal on another machine: the bar names its machine', " ;; ".join(lines_of(there, "remotewait;frame;statusdump;term:ssh://other%s;remotewait;termwait:$;frame;statusdump" % w, r, env=sh)), 'box untitled | Ln 1, Col 1 Spaces: 4 LF Plain text ;; other Terminal: other |')
        # A terminal on this machine from a folder there: a shell here, in the
        # home folder (or the folder here opened last), and the bar names no
        # machine for it (nor the folder's, when that could not be reached).
        os.makedirs(d + "/lastlocal")

        def here_term(recent, env=None):
            t.write("recent-term", recent)
            if os.path.exists(d + "/pwd.txt"):
                os.remove(d + "/pwd.txt")
            e = dict(sh, HOME=d + "/home", BLIT_RECENT_FILE=d + "/recent-term")
            e.update(env or {})
            got = " ;; ".join(lines_of(there, "remotewait;frame;command:New terminal on this machine;termwait:$;text:pwd >%s/pwd.txt && echo w''rote;key:Return;termwait:wrote;frame;statusdump;dump" % d, r, env=e, keep_down=True))
            return "%s | %s" % (got, read(d + "/pwd.txt").replace(d, "@").rstrip("\n"))

        check(t, 'a terminal on this machine from a folder there: in the home folder', here_term(""), 'Terminal | ;; V([untitled*] / >[Terminal*])0.70 | @/home')
        check(t, 'or in the folder here opened last', here_term("d\tssh://box%s/src\nd\t%s/gone\nd\t%s/lastlocal\nd\t%s/home\n" % (w, d, d, d)), 'Terminal | ;; V([untitled*] / >[Terminal*])0.70 | @/lastlocal')
        t.write("down", "refused\n")
        got = here_term("", {"BLIT_FAKE_DOWN": d + "/down"})
        check(t, "and with the folder's machine not reached: no machine named", re.sub(r"^blit: cannot connect to box: ssh: connect to host: refused ;; ", "", got), 'Terminal | ;; V([untitled*] / >[Terminal*])0.70 | @/home')
        os.remove(d + "/down")
    finally:
        there.end()


def test_a_build_there(t):
    # Its output's tab names the machine, as a terminal's does.
    there = There(t)
    T = there.home
    t.write(T + "/.mk/Makefile", "all:\n\t@echo built\n")
    mk = "ssh://box%s/.mk" % T
    try:
        check(t, 'a build there: its tab names the machine', run(there, "remotewait;buildsettle;frame;buildpanel;frame;buildrun;buildwait;frame;dump", mk), 'V(>[untitled*] / [make (box)*])0.70')
        check(t, 'one started just after the connection is lost: why, and no exit code', run(there, ["remotewait;buildsettle;frame;buildpanel;frame", there.drop(), "buildrun;buildwait;frame;key:cmd+alt+Down;termend;termdump"], mk), 'the connection to box was lost @1,0 4x64 ended 1')
        # Stopped while the connection is being made: not started once it is.
        t.write(T + "/.stop/Makefile", "all:\n\t@touch ran; echo built\n")
        st, down = "ssh://box%s/.stop" % T, t.path("down")
        hang = Later(lambda: "lua:os.execute('echo hang > %s');lua:os.execute('kill -9 %s');remotelost" % (down, " ".join(str(p) for p in there.pids())))
        got = run(there, ["remotewait;buildsettle;frame;buildpanel;frame", hang, "buildrun;frame;command:Stop the build;frame;" + there.back() + ";buildwait;remotewait;wait:500;frame;key:cmd+alt+Down;termend;termdump"], st)
        t.check('stopped while the machine is being connected to: never started there', ("stopped before it started" in got, os.path.exists(T + "/.stop/ran")), (True, False))
    finally:
        there.end()


def test_local_history_there(t):
    # Kept here, at each save (and, at the first, the text as it was read
    # from there), from the text here; listed, tried out and put back as a
    # file here's, the put back saved there as any edit is. The same path on
    # another host, or on this machine, has a history of its own (each in a
    # folder named by a hash of its whole path).
    there = There(t)
    T, d = there.home, t.dir
    t.env["BLIT_HISTORY_DIR"] = d + "/data"
    t.write(T + "/.hist/h.txt", "one\ntwo\n")
    h = "ssh://box%s/.hist/h.txt" % T
    paths = lambda: "".join(l + " " for l in sorted(read(d + "/data/history/" + n + "/path").replace(T, "~").strip("\n") for n in os.listdir(d + "/data/history")))
    try:
        got = run(there, "remotewait;frame;text:X;save;remotewait;text:Y;save;remotewait;frame;historydump", h)
        check(t, 'a save there: kept in its local history (the text as read, and each save)', "%s | %s" % (got, flat(T + "/.hist/h.txt")), 'sss | XYone two ')
        got = run(there, "remotewait;frame;command:Show the file's local history;frame;key:Down;frame;lsptext;key:Down;frame;key:Return;frame;lsptext;dump:tabs;save;remotewait;frame;statusdump", h)
        check(t, 'tried out, put back, and saved there', "%s | %s" % (got, flat(T + "/.hist/h.txt")), '@@ -1 +1 @@ / -Xone / +XYone /  two ;; one / two /  ;; tabs: >[h.txt*] ;; box ~/.hist/h.txt | Ln 1, Col 1 Spaces: 4 LF Plain text | one two ')
        run2 = run(there, "remotewait;frame;historydump", "ssh://other%s/.hist/h.txt" % T)
        got = run(there, "frame;historydump", T + "/.hist/h.txt")
        odd = sum(1 for n in os.listdir(d + "/data/history") if not re.fullmatch(r"[0-9a-f]{16}", n))
        check(t, "another host's same path, and this machine's: histories of their own", "%s | %s | %s | %d" % (run2, got, paths(), odd), 'none | none | ssh://box~/.hist/h.txt  | 0')
        got = run(there, "remotewait;frame;text:O;save;remotewait;frame;historydump", "ssh://other%s/.hist/h.txt" % T)
        check(t, 'saved from the other host: kept apart', "%s | %s" % (got, paths()), 'ss | ssh://box~/.hist/h.txt ssh://other~/.hist/h.txt ')
        # What another program wrote there, saved over: a version too.
        m = t.write(T + "/.hist/m.txt", "mine\n")
        got = run(there, "remotewait;frame;text:A;save;remotewait;frame;%s;text:B;save;remotewait;frame;key:Return;remotewait;frame;historydump" % lua_write(m, "THERE\n"), "ssh://box" + m)
        kept = sorted(gzip.decompress(open(at, "rb").read()).decode() for at in glob.glob(d + "/data/history/*/*.gz") if read(os.path.dirname(at) + "/path").strip("\n").endswith("/m.txt"))
        check(t, "saved over what another program wrote there: that is kept", "%s | %s | %s" % (got, flat(m), kept), "sssss | ABmine  | ['ABmine\\n', 'ABmine\\n', 'Amine\\n', 'THERE\\n', 'mine\\n']")
        t.write(T + "/.hist/z.txt", "zed\n")
        check(t, 'on a slow host, the first save (the text as read kept with it) asks nothing of the host', slow(there, "remotewait;frame;text:Z;clock;save;within:300;remotewait;frame;historydump", "ssh://box%s/.hist/z.txt" % T), 'within 300 ms ;; ss')
    finally:
        there.end()


def test_a_chip_flow_there(t):
    # The runs left there found and read there: the stages, a failed one's
    # cause, a layout with the kit's cells, and timing by the layout's names.
    there = There(t)
    root, vim = there.home + "/mac", t.write("vim.lua", VIM)
    for name, run_dir in (("timing", "RUN_1"), ("lint", "RUN_2")):
        for part in ("\n" + read(os.path.join(t.here, "asicflow", "librelane-%s.txt" % name))).split("\n==> ")[1:]:
            path, _, text = part.partition("\n")
            at = t.write("%s/runs/%s/%s" % (root, run_dir, path), text.replace("runs/try/", "runs/%s/" % run_dir) + "\n")
            os.utime(at, (time.time() - (600 if name == "timing" else 60),) * 2)
    t.write(root + "/config.yaml", "DESIGN_NAME: mac\nVERILOG_FILES: dir::src/*.v\n")
    t.write(root + "/src/mac.v", "module mac;\n\nassign p = a * bb;\nendmodule\n")
    try:
        show = "remotewait;workdir:ssh://box%s;command:%%s;asicflowwait;frame;" % root
        got = run(there, show % "Show the ASIC flow" + "asicflowdump", "ssh://box%s/src/mac.v" % root, init=vim)
        check(t, "the newest run there", " | ".join(got.split(" | ")[1:3]), "LibreLane \u00b7 mac on sky130A \u00b7 run RUN_2 (1 of 2) | failed at 03 LintErrors: Can't find definition of variable: 'bb'")
        got = run(there, show % "Go to why the ASIC flow failed" + "remotewait;frame;statusdump", "ssh://box%s/config.yaml" % root, init=vim)
        t.check("its cause, in the source there", "mac.v" in got and " Ln 3," in got, True)
        got = run(there, show % "Show the ASIC flow" + "key:[;asicflowwait;frame;vim:G;key:t;frame;timingdump;vim:3G;key:g;key:f;floorplanwait;frame;floorplandump", "ssh://box%s/src/mac.v" % root, init=vim)
        t.check("the run before it: its paths, and one on the layout", ("Timing: mac, 55 STAPostPNR" in got, "p (_1310_/D)" in got, "Floorplan: mac.def" in got and "1 of 3" in got), (True, True, True))
    finally:
        there.end()


def test_a_siliconcompiler_flow_there(t):
    # The other program's, whose runs' files are found by other names: a
    # chip's job and an FPGA's, their packed layout, paths and cause, there.
    there = There(t)
    root, vim = there.home + "/sc", t.write("vim.lua", VIM)
    for name, job, ago in (("chip", "asic", 600), ("fpga-slow", "fpga", 60)):
        for part in ("\n" + read(os.path.join(t.here, "asicflow", "siliconcompiler-%s.txt" % name))).split("\n==> ")[1:]:
            path, _, text = part.partition("\n")
            at = t.write("%s/build/mac/%s/%s" % (root, job, path), text + "\n")
            if path.endswith(".gz"):
                with gzip.open(at, "wt", encoding="utf-8") as f:
                    f.write(text + "\n")
            os.utime(at, (time.time() - ago,) * 2)
    t.write(root + "/mac.v", read(os.path.join(t.here, "asicflow", "siliconcompiler-mac.v")))
    t.write(root + "/make.py", "from siliconcompiler import ASIC\n\n\ndef build():\n    ASIC(1).run()\n")
    try:
        show = "remotewait;workdir:ssh://box%s;command:%%s;asicflowwait;frame;" % root
        got = run(there, show % "Show the ASIC flow" + "asicflowdump", "ssh://box%s/mac.v" % root, init=vim)
        check(t, "the newest job there", " | ".join(got.split(" | ")[1:3]), "SiliconCompiler \u00b7 mac on ice40up5k-sg48 \u00b7 run fpga (1 of 2) | failed at 3 apr: Max frequency for clock 'clk$SB_IO_IN_$glb_clk': 56.31 MHz (FAIL at 200.00 MHz)")
        got = run(there, show % "Go to why the ASIC flow failed" + "remotewait;frame;timingdump", "ssh://box%s/mac.v" % root, init=vim)
        t.check("its cause: the paths of its log there", ("Timing: mac, 3 apr" in got, "Setup \u00b7 3 paths, 1 failing" in got), (True, True))
        got = run(there, show % "Show the ASIC flow" + "key:[;asicflowwait;frame;vim:G;key:f;floorplanwait;frame;floorplandump", "ssh://box%s/mac.v" % root, init=vim)
        t.check("the job before it: its packed layout", "Floorplan: mac.def.gz | SiliconCompiler skywater130, 96 \u00d7 96" in got, True)
    finally:
        there.end()


def test_a_task_that_ends_there(t):
    # Nothing watches the disk there, so what it wrote is looked for then (a
    # moment later, once for all that end meanwhile): the tree lists the file
    # it made, the open file it wrote is read again (or, changed here, kept
    # with a word about it), and the Git tab counts the changes.
    there = There(t)
    T, d = there.home, t.dir
    ran = d + "/ran"
    rr = "ssh://box" + ran
    t.write("ran/notes.txt", "one\n")
    t.write("ran/Makefile", "all:\n\t@echo made >made.txt\n\t@echo two >>notes.txt\n")
    git(ran, T, "init", "-q", "-b", "main")
    git(ran, T, "add", "-A")
    git(ran, T, "-c", "user.name=t", "-c", "user.email=t@example.invalid", "commit", "-qm", "first")
    try:
        check(t, 'a task there that ends: the tree, the open file and git there looked at again', run(there, "remotewait;panel;frame;gitwait;open:%s/notes.txt;remotewait;frame;treewait;treedump;gitdump;buildrun;buildwait;ranwait;remotewait;treewait;gitwait;frame;treedump;lsptext;gitdump" % rr, rr, init=there.git), 'tree: Makefile@42 notes.txt@57 ;; main | branches *main | commits 1 "first" | lines ;; tree: made.txt@42 Makefile@57 notes.txt@73 ;; one / two /  ;; main | changes M:notes.txt ?:made.txt | branches *main | commits 1 "first" | lines 2+')
        os.remove(ran + "/made.txt")
        subprocess.run(["git", "checkout", "-q", "notes.txt"], cwd=ran, check=True)
        # (git there asked again too: its answer waited for, the file's changed line
        # and the two files the task changed counted.)
        check(t, 'and the open file changed here: kept, and said', run(there, "remotewait;panel;frame;gitwait;open:%s/notes.txt;remotewait;frame;text:X;buildrun;buildwait;ranwait;remotewait;gitwait;frame;lsptext;statusdump" % rr, rr, init=there.git), 'blit: notes.txt changed on disk: its changes here are kept, and saving asks first (Compare with disk shows the two) ;; Xone /  ;; box main ~1 2 files changed notes.txt ● | Ln 1, Col 2 Spaces: 4 LF Plain text')
        # The run there kept here, in this machine's own state, with the commit
        # checked out there; listed by a blit started later, run again, compared.
        os.remove(ran + "/made.txt")
        got = lines_of(there, "remotewait;panel;frame;gitwait;command:Show the recent runs;runswait;frame;runsdump;key:shift+R;buildwait;runswait;frame;runsdump;command:What changed since the last commit;runswait;lsptext", rr, init=there.git)
        t.check("runs there: listed, and one run again", ([l.count(" ok") for l in got if l.startswith("runs: build ")][-1:], os.path.exists(ran + "/made.txt")), ([3], True))
        t.check("what changed there: its commit", "`%s`" % subprocess.run(["git", "rev-parse", "HEAD"], cwd=ran, stdout=subprocess.PIPE, text=True).stdout[:10] in got[-1], True)
        t.check("nothing kept there", os.path.exists(ran + "/.blit"), False)
        subprocess.run(["git", "checkout", "-q", "notes.txt"], cwd=ran, check=True)
        check(t, 'two that end together: looked at once', run(there, "remotewait;panel;frame;buildrun;buildwait;buildrun;buildwait;ranwait;ranwait", rr), 'ranwait: nothing ended there')
        t.write("ranhere/Makefile", read(ran + "/Makefile"))
        t.write("ranhere/notes.txt", "one\n")
        check(t, 'one here: left to the watcher', run(there, "panel;frame;buildrun;buildwait;ranwait", d + "/ranhere"), 'ranwait: nothing ended there')
    finally:
        there.end()


def test_watched_there(t):
    # What changes there is heard without asking: by blit's agent there
    # (inotify) on Linux, else (an agent on a Mac) looked at every second
    # (remote.poll = 1): a file made there is in the tree, and the open
    # file written there is read again.
    there = There(t)
    init = t.write("poll.lua", INIT + "blit.opt.remote.poll = 1\n")
    how = "by the agent" if sys.platform.startswith("linux") else "looked at every 1000 ms"
    r = there.r

    def write(b):
        time.sleep(1.5)  # (the watch asked for, or first looked at, before)
        with open(os.path.join(there.work, "new.txt"), "w") as f:
            f.write("new\n")
        with open(os.path.join(there.work, "notes.txt"), "a") as f:
            f.write("there\n")

    try:
        got = run(there, ["remotewait;panel;frame;open:%s/notes.txt;remotewait;treewait;frame;treedump;watchhow" % r, write, "watchwait;remotewait;treewait;frame;treedump;lsptext"], r, init=init)
        check(t, "a file made there, and the open file written there: heard", got, "tree: src/@42 notes.txt@57 ;; watch: %s ;; tree: src/@42 new.txt@57 notes.txt@73 ;; hello / world / there / " % how)
    finally:
        there.end()


def test_a_python_file_there(t):
    # Its project's Python found there (through the agent, on a worker:
    # nothing here waits for it, on a slow host either), named in the status
    # bar, and the Python console started there with it. (The Python, a
    # stand-in answering what blit asks a Python, and saying what it is asked
    # to run.)
    there = There(t)
    r, w, T, d = there.r, there.work, there.home, t.dir
    t.write(w + "/pyr/.venv/bin/python", '#!/bin/sh\nif [ "$1" = -c ]; then printf "3.99.1\\n%%s\\n0\\n" "$0"; exit 0; fi\necho "ran $0" >>"%s"\nexec python3 "$@"\n' % (d + "/ran-there"), 0o755)
    t.write(w + "/pyr/a.py", "x = 1\n")
    try:
        got = slow(there, "remotewait;workdir:%s/pyr;clock;frame;key:Down;frame;within:300;pywait;frame;statusdump;pydump;command:Open the Python console;termwait:>>>" % r, r + "/pyr/a.py")
        check(t, "a Python file there: its project's Python there, found without waiting here; the console there with it", "%s ;; %s" % (got.replace(" (no colours)", ""), read(d + "/ran-there").replace(T, "~").rstrip("\n")), 'within 300 ms ;; box a.py | Python 3.99 (.venv) Ln 2, Col 1 Spaces: 4 LF Python ;; ssh://box~/work/pyr = ssh://box~/work/pyr (.venv) ~/work/pyr/.venv/bin/python 3.99.1 ;; ran ~/work/pyr/.venv/bin/python')
        # The Pythons there to choose from (of them, the project's venv; the
        # others, the PATH's and uv's there, are this machine's).
        t.write(w + "/pyr/.venv/pyvenv.cfg", "home = /usr/bin\n")
        got = run(there, "remotewait;workdir:%s/pyr;frame;pywait;frame;statusclick:Python 3.99;pywait;finddump" % r, r + "/pyr/a.py")
        got = re.sub(r"^blit: [^;]*;; ", "", got)
        got = re.sub(r"^pick [^:]* : ", "", got)
        parts = got.split(" Python ")
        got = "".join((" Python " if i else "") + p for i, p in enumerate(parts) if re.search(r"work/pyr|Automatic", p))
        check(t, 'and the Pythons there to choose from', got, '>✓ Automatic: .venv 3.99.1 Python 3.99.1 · .venv · ~/work/pyr/.venv/bin/python')
        # A language server there for Python files told the project's Python there,
        # once it is up (tests/fake_lsp.cpp asking for it as pyright does).
        lsp = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
        if os.access(lsp, os.X_OK):
            t.write(w + "/pyr/pyproject.toml", '[project]\nname = "pyr"\n')
            pylsp = t.write("pylsp.lua", 'blit.opt.git.enabled = false\nblit.opt.lsp.servers.fakepy = { command = { "%s", "--section", "python.pythonPath", "--configured", "%s" }, languages = { "python" }, roots = { "pyproject.toml" } }\n' % (lsp, d + "/configured"))
            # (What it was told last: asked before the venv was found it is told
            # none first, else the venv's Python at once; which comes first is the
            # machine's speed. Waited for: the venv's.)
            told = lambda: (read(d + "/configured").replace(T, "~").splitlines() or [""])[-1]
            want = 'python.pythonPath = "~/work/pyr/.venv/bin/python"'
            run(there, ["remotewait;frame;ready;pywait", lambda b: drive.wait_for(lambda: told() == want)], r + "/pyr/a.py", init=pylsp)
            check(t, "a server there for Python files: told the project's Python there", told(), 'python.pythonPath = "~/work/pyr/.venv/bin/python"')
            # (And ty, which asks for its settings only as it starts: started again
            # with it, once, not over and over.)
            os.remove(d + "/configured")
            ty = t.write("ty.lua", 'blit.opt.git.enabled = false\nblit.opt.lsp.servers.ty = { command = { "%s", "--once", "--section", "ty.configuration.environment.python", "--configured", "%s" }, languages = { "python" }, roots = { "pyproject.toml" } }\n' % (lsp, d + "/configured"))
            want = 'ty.configuration.environment.python = "~/work/pyr/.venv/bin/python"'
            run(there, ["remotewait;frame;ready;pywait", lambda b: drive.wait_for(lambda: told() == want), "settle;frame;lspsettle"], r + "/pyr/a.py", init=ty)
            check(t, "ty there: started with the project's Python there, no more than once again", "%s, %s" % (told(), len(read(d + "/configured").splitlines()) <= 2), want + ", True")
    finally:
        there.end()


TCP = """import socket, sys, threading
if sys.argv[1] == "free":
    s = socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1]); sys.exit(0)
port = int(sys.argv[2])
if sys.argv[1] == "server":
    s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind(("127.0.0.1", port)); s.listen(8)
    def serve(c):
        while True:
            b = c.recv(65536)
            if not b: break
            c.sendall(b.upper())
        c.close()
    while True:
        c, _ = s.accept(); threading.Thread(target=serve, args=(c,), daemon=True).start()
c = socket.create_connection(("localhost", port), timeout=10); c.sendall(sys.argv[3].encode()); c.shutdown(socket.SHUT_WR)
got = b""
while True:
    b = c.recv(65536)
    if not b: break
    got += b
print(got.decode() or "(nothing)")
"""


def ask(tcp, port, said):
    """A step: TCP's client sends a word to a port while blit runs, what it
    prints written to `said`. (From here, not a script's os.execute: that
    stops what takes over 3 s, script.timeout_ms, as a Python can to start on
    a Mac with 14 suites at once.)"""

    def step(_):
        with open(said, "w") as f:
            subprocess.run([sys.executable, tcp, "client", port, "hello"], stdout=f, stderr=subprocess.STDOUT)

    return step


def test_a_tcp_port_there(t):
    # A TCP port there reached as one here (blit-agent --connect, src/editor/forward.cpp):
    # a server there that gives back what it is sent in capitals; a client here
    # that sends a word, ends its side, and prints what came back.
    there = There(t)
    r, d = there.r, t.dir
    tcp = t.write("tcp.py", TCP)
    free = lambda: subprocess.run([sys.executable, tcp, "free"], stdout=subprocess.PIPE, text=True).stdout.strip()
    there_port, here_port, none_port = free(), free(), free()
    server = subprocess.Popen([sys.executable, tcp, "server", there_port])

    def listening():
        try:
            socket.create_connection(("127.0.0.1", int(there_port)), timeout=1).close()
            return True
        except OSError:
            return False

    def ports(s):
        s = s.replace(there_port, "THERE").replace(here_port, "HERE").replace(none_port, "NONE")
        return re.sub(r"localhost:[0-9][0-9]*", "localhost:ANY", s)

    try:
        drive.wait_for(listening)
        got = run(there, ["remotewait;forward:%s:localhost:%s" % (here_port, there_port), ask(tcp, here_port, d + "/tcp1"), "forwarddump"], r)
        check(t, 'a port there reached at a port here: what is sent there comes back', "%s | %s" % (ports(got), read(d + "/tcp1").rstrip("\n")), 'blit: localhost:HERE here reaches localhost:THERE on box ;; localhost:HERE localhost:THERE on box 0 | HELLO')
        check(t, 'the same number here when it is free; another when not (said)', ports(run(there, "remotewait;forward:%s;forwarddump" % there_port, r)), 'blit: localhost:ANY here reaches localhost:THERE on box (port THERE is in use here) ;; localhost:ANY localhost:THERE on box 0')
        # (Why it ended, said once the agent's word of it has been taken in: settle.)
        got = run(there, ["remotewait;forward:%s:localhost:%s" % (here_port, none_port), ask(tcp, here_port, d + "/tcp2"), "settle;forwarddump"], r)
        check(t, 'nothing listening there: the connection ends, and why is said', "%s | %s" % (ports(got), read(d + "/tcp2").rstrip("\n")), 'blit: localhost:HERE here reaches localhost:NONE on box ;; blit: box: Cannot connect to localhost:NONE: Connection refused ;; localhost:HERE localhost:NONE on box 0 | (nothing)')
        got = run(there, ["remotewait;forward:%s:localhost:%s;command:Stop reaching a port on another machine…;finddump;key:Return;forwarddump" % (here_port, there_port), ask(tcp, here_port, d + "/tcp3")], r)
        last = (read(d + "/tcp3").splitlines() or [""])[-1].split(":")[0]
        check(t, 'stopped: no longer reached', "%s | %s" % (ports(got), last), 'blit: localhost:HERE here reaches localhost:THERE on box ;; pick [] 1 : >localhost:HERE  localhost:THERE on box ;; blit: localhost:HERE no longer reaches localhost:THERE on box ;; no ports reached | ConnectionRefusedError')
        # (A server here on ::1 alone, as many a web tool's: "localhost" is it too.)
        try:
            v6 = socket.socket(socket.AF_INET6, socket.SOCK_STREAM)
            v6.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 1)
            v6.bind(("::1", int(here_port)))
            v6.listen(1)
        except OSError:
            pass  # (no ::1 here)
        else:
            got = run(there, "remotewait;forward:%s:localhost:%s;forwarddump" % (here_port, there_port), r)
            check(t, 'a port that a program here has on ::1 alone: in use', ports(got), 'blit: Cannot reach localhost:THERE on box: port HERE is in use here ;; no ports reached')
            v6.close()
        check(t, 'not a port: said', run(there, "remotewait;forward:a:b;forward:70000", r), 'blit: Not a port: a:b (a port, HOST:PORT, or LOCAL:HOST:PORT; -R for one there reaching one here) ;; blit: Not a port: 70000 (a port, HOST:PORT, or LOCAL:HOST:PORT; -R for one there reaching one here)')
        check(t, 'a project here: nothing to reach', run(there, "command:Reach a port on the project's machine…", d + "/m.txt"), 'blit: The project is on this machine: its ports are reached here as they are')
        got = " ;; ".join(ports(l) for l in lines_of(there, ["remotewait;forward:%s:localhost:%s" % (here_port, there_port), ask(tcp, here_port, os.devnull), "forwarddump"], r, env={"BLIT_AGENT_LEVEL": "5"}))
        check(t, 'an agent from before the pumps: said', got, "blit: localhost:HERE here reaches localhost:THERE on box ;; blit: blit's agent on box is too old to reach a port there ;; localhost:HERE localhost:THERE on box 0")
    finally:
        server.kill()
        server.wait()
        there.end()


def test_a_port_a_terminal_there_printed(t):
    # A server run in a terminal there prints its address: offered, and the
    # button reaches its port and opens the address at the forward's port;
    # Cmd+click on the address does the same.
    there = There(t)
    r = there.r
    tcp = t.write("tcp.py", TCP)
    port = subprocess.run([sys.executable, tcp, "free"], stdout=subprocess.PIPE, text=True).stdout.strip()
    t.write("there/work/serve.sh", "printf 'Jupyter Server is running at:\\n    http://0.0.0.0:%s/lab?token=abc\\n'\n" % port)
    sh = {"BLIT_TERM_SHELL": SHELL}
    try:
        got = run(there, "remotewait;key:ctrl+`;frame;termwait:$;text:x;key:BackSpace;text:sh serve.sh;key:Return;termwait:token;messagewait:printed;toastclick;forwarddump", r + "/notes.txt", env=sh)
        got = [l for l in got.replace(port, "P").split(" ;; ") if "printed" in l or "reach" in l or "opens" in l or "on box 0" in l]
        t.check("offered; the button reaches it and opens it here", got, [
            "blit: http://0.0.0.0:P/lab?token=abc was printed on box", "blit: localhost:P here reaches localhost:P on box", "blit: opens http://localhost:P/lab?token=abc", "localhost:P localhost:P on box 0"])
        got = run(there, "remotewait;key:ctrl+`;frame;termwait:$;text:x;key:BackSpace;text:sh serve.sh;key:Return;termwait:token;termclick:lab?token;forwarddump", r + "/notes.txt", env=sh)
        got = [l for l in got.replace(port, "P").split(" ;; ") if "reach" in l or "opens" in l]
        t.check("Cmd+click on it: the same", got, ["blit: localhost:P here reaches localhost:P on box", "blit: opens http://localhost:P/lab?token=abc"])
    finally:
        there.end()


def test_a_port_here_reached_from_there(t):
    # -R: a port there (the agent listening, blit-agent --accept) whose
    # connections reach a server here; the ports listening there offered;
    # named ports; and ss's and lsof's lines read.
    there = There(t)
    r, d = there.r, t.dir
    tcp = t.write("tcp.py", TCP)
    free = lambda: subprocess.run([sys.executable, tcp, "free"], stdout=subprocess.PIPE, text=True).stdout.strip()
    here_port, there_port = free(), free()
    server = subprocess.Popen([sys.executable, tcp, "server", here_port])

    def ports(s):
        return s.replace(there_port, "THERE").replace(here_port, "HERE")

    try:
        drive.wait_for(lambda: subprocess.run([sys.executable, tcp, "client", here_port, "x"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0)
        got = run(there, ["remotewait;forward:-R %s:localhost:%s;forwardwait" % (there_port, here_port), ask(tcp, there_port, d + "/rtcp1"), "forwarddump"], r)
        check(t, 'a port there reaching one here: what is sent to it there comes back from here', "%s | %s" % (ports(got), read(d + "/rtcp1").rstrip("\n")),
              'blit: localhost:THERE on box reaches localhost:HERE here ;; localhost:THERE on box -> localhost:HERE listening | HELLO')
        got = run(there, "remotewait;forward:-R %s:%s;forwardwait;forward:-R %s:%s;forwardwait;forwarddump" % (there_port, here_port, there_port, free()), r)
        t.check('one there already listening on it: why it cannot, said', re.sub(r"localhost:\d+ here", "localhost:ANY here", ports(got)).split(" ;; ")[0:2],
              ['blit: localhost:THERE on box reaches localhost:HERE here', 'blit: box: Cannot listen on port THERE: Address already in use'])
        got = run(there, "remotewait;forward:-R 0:%s;forwardwait;command:Stop reaching a port on another machine…;finddump;key:Return;forwarddump" % here_port, r)
        check(t, '-R 0: a port that machine gives; and stopped', re.sub(r"localhost:\d+ on box", "localhost:GIVEN on box", ports(got)),
              'blit: localhost:GIVEN on box reaches localhost:HERE here ;; pick [] 1 : >localhost:GIVEN on box  reaches localhost:HERE here ;; blit: localhost:GIVEN on box no longer reaches localhost:HERE here ;; no ports reached')
        check(t, 'not a port: said', run(there, "remotewait;forward:-R x", r), 'blit: Not a port: -R x (-R PORT, -R PORT:PORT HERE, or -R PORT:HOST:PORT)')
        ss = t.write("ss.txt", 'LISTEN 0      4096       127.0.0.1:8888       0.0.0.0:*    users:(("jupyter-lab",pid=1234,fd=5))\n'
                     'LISTEN 0      4096           [::1]:8888          [::]:*    users:(("jupyter-lab",pid=1234,fd=6))\n'
                     'LISTEN 0      128          0.0.0.0:22         0.0.0.0:*\n')
        lsof = t.write("lsof.txt", "COMMAND   PID USER   FD   TYPE             DEVICE SIZE/OFF NODE NAME\n"
                       "Python   4321 me      3u  IPv4 0x1234567890      0t0  TCP 127.0.0.1:6006 (LISTEN)\n"
                       "Google\\x20 999 me     30u  IPv6 0x1234567891      0t0  TCP *:7000 (LISTEN)\n")
        check(t, "ss's and lsof's lines: each port once, where, and its program", run(there, "listening:%s;listening:%s" % (ss, lsof)),
              '22 all | 8888 loopback jupyter-lab ;; 6006 loopback Python | 7000 all Google ')
        named = t.write("named.lua", INIT + 'blit.opt.remote.ports.web = { forward = "-R %s:%s" }\nblit.opt.remote.ports.lab = { host = "other", forward = "8888" }\n' % (there_port, here_port))
        got = run(there, "remotewait;command:Reach a port on the project's machine…;findwait;finddump;text:web;finddump;key:Return;forwardwait;forwarddump", r, init=named)
        said = ports(got).split(" ;; ")
        said[0] = re.sub(r"pick \[\] \d+ : (.*? on box).*", r"pick [] N : \1", said[0])  # (those listening on this machine after them)
        t.check("the box: named ports first, then those listening there; one chosen reached", said,
              ['pick [] N : >lab   8888 on other web   -R THERE:HERE on box', 'pick [web] 1 : >web   -R THERE:HERE on box', 'blit: localhost:THERE on box reaches localhost:HERE here', 'localhost:THERE on box -> localhost:HERE listening'])
        # Kept with the folder's session: the ports reached when blit quit are reached again.
        local = free()
        run(there, "remotewait;forward:%s:localhost:%s;forward:-R %s:%s;forwardwait;frame;quit" % (local, here_port, there_port, here_port), r)
        got = ports(run(there, "remotewait;forwardwait;forwarddump", r)).replace(local, "LOCAL")
        t.check("reached again with the session, each way", got.split(" ;; ")[-1],
                "localhost:LOCAL localhost:HERE on box 0 | localhost:THERE on box -> localhost:HERE listening")
        # s in the Ports tab: a name in overrides.conf, which the box offers.
        got = ports(run(there, "remotewait;forward:%s:localhost:%s;command:Show the ports;frame;docdump:40" % (local, here_port), r)).replace(local, "LOCAL")
        t.check("the Ports tab says what s does", "s: save under a name" in got, True)
        run(there, "remotewait;forward:%s:localhost:%s;command:Show the ports;frame;key:Down;key:s;text:my-web;key:Return;settle" % (local, here_port), r)
        t.check("saved under the name", sorted(l for l in read(t.path("overrides.conf")).replace(local, "LOCAL").replace(here_port, "HERE").splitlines() if "remote.ports" in l),
                ['remote.ports.my-web.forward = "LOCAL:localhost:HERE"', 'remote.ports.my-web.host = "box"'])
    finally:
        server.kill()
        server.wait()
        there.end()


def test_the_machine_there(t):
    # blit.machine: one look at this machine, and at another (its agent's kSample).
    there = There(t)
    r = there.r
    try:
        look = ("lua:local m = blit.machine(%s) print(m.cpu >= 0 and m.cpu <= 100, #m.cores > 0, m.memory.total > 0, m.memory.used <= m.memory.total, "
                "#m.load, m.procs > 0, #m.by_cpu, #m.by_mem, m.by_mem[1].rss >= m.by_mem[2].rss, type(m.by_cpu[1].pid), type(m.by_cpu[1].command))")
        check(t, "this machine", run(there, look % "{most = 3}"), "blit: true\ttrue\ttrue\ttrue\t3\ttrue\t3\t3\ttrue\tnumber\tstring")
        check(t, "another, its agent's look", run(there, "remotewait;" + look % "{host = 'box', most = 2}", r), "blit: true\ttrue\ttrue\ttrue\t3\ttrue\t2\t2\ttrue\tnumber\tstring")
        check(t, "an agent from before it: said", run(there, "remotewait;lua:local ok, e = pcall(blit.machine, {host = 'box'}) print(ok, e)", r, env={"BLIT_AGENT_LEVEL": "8"}),
              "blit: false\tscript:1: blit.machine: blit's agent on box is too old to look at the machine")
    finally:
        there.end()


def test_the_editor_in_a_terminal_there(t):
    # EDITOR in a terminal there is its agent (blit-agent --edit): the file
    # opens here, and the program that ran it goes on once its tab is closed.
    there = There(t)
    r, w = there.r, there.work
    sh = {"BLIT_TERM_SHELL": SHELL}
    t.write(w + "/msg.txt", "the message\n")
    try:
        got = run(there, "remotewait;key:ctrl+`;frame;termwait:$;text:x;key:BackSpace;text:\"$EDITOR\" %s/msg.txt && echo e''dited-$?;key:Return;editwait;remotewait;frame;tabsdump;command:Close the tab;frame;termwait:edited-;frame;tabsdump;termdump" % w, r + "/notes.txt", env=sh)
        said = got.split(" ;; ")
        t.check("the file opened among the files; its tab closed: the editor done, the keyboard back in its terminal", said[:2] + ["edited-0" in said[2]], ["notes.txt | msg.txt", "Terminal: box", True])
    finally:
        there.end()


def test_a_copy_on_another_machine(t):
    # "Save a copy on this machine…" of a file there, and "…on another
    # machine…" of one here: the file as it is on disk, the tab keeping its own.
    there = There(t)
    r, w, d = there.r, there.work, t.dir
    os.makedirs(d + "/home/Downloads", exist_ok=True)
    t.write(w + "/copy.txt", "from there\n")
    t.write(d + "/here.txt", "from here\n")
    home = {"HOME": d + "/home"}
    try:
        got = run(there, "remotewait;open:%s/copy.txt;remotewait;command:Save a copy on this machine…;findwait;finddump;key:Return;remotewait;tabsdump" % r, r, env=home)
        check(t, "one there saved here: in Downloads, under its name", "%s | %s" % (got, read(d + "/home/Downloads/copy.txt").rstrip("\n")),
              "save [~/Downloads/copy.txt] 1 : >+copy.txt ;; blit: Saved a copy of copy.txt as ~/Downloads/copy.txt ;; copy.txt | from there")
        got = run(there, "remotewait;command:Save a copy on another machine…;text:box%s/here-copy.txt;findwait;finddump;key:Return;remotewait;tabsdump" % w, d + "/here.txt", env=home)
        check(t, "one here saved there", "%s | %s" % (got, read(w + "/here-copy.txt").rstrip("\n") if os.path.exists(w + "/here-copy.txt") else "none"),
              "save [ssh://box~/work/here-copy.txt] 1 : >+here-copy.txt ;; blit: Saved a copy of here.txt as ssh://box~/work/here-copy.txt ;; here.txt | from here")
        # The name taken, here and there: asked about, and back with one undo.
        undo = ";remotewait;frame;command:Undo the last change to files;remotewait;settle;frame"
        t.write(d + "/home/Downloads/copy.txt", "mine\n")
        got = run(there, "remotewait;open:%s/copy.txt;remotewait;answer:no;command:Save a copy on this machine…;findwait;key:Return;remotewait;frame;asked" % r, r, env=home)
        check(t, "its name taken here: asked", "%s | %s" % (got, read(d + "/home/Downloads/copy.txt").rstrip("\n")), "copy.txt is there already, and blit has no record of writing it. Write over it? | mine")
        got = run(there, "remotewait;open:%s/copy.txt;remotewait;command:Save a copy on this machine…;findwait;key:Return;remotewait%s" % (r, undo), r, env=home)
        t.check("written over, and back with one undo", ("Saved a copy of copy.txt" in got, read(d + "/home/Downloads/copy.txt"), os.listdir(d + "/home/Downloads")), (True, "mine\n", ["copy.txt"]))
        t.write(w + "/here-copy.txt", "theirs\n")
        got = run(there, "remotewait;command:Save a copy on another machine…;text:box%s/here-copy.txt;findwait;key:Return;asked;remotewait%s" % (w, undo), d + "/here.txt", env=home)
        t.check("its name taken there: asked, written, back with one undo", ("here-copy.txt is there already, and blit has no record of writing it. Write over it?" in got, "Saved a copy of here.txt" in got, read(w + "/here-copy.txt"), [f for f in os.listdir(w) if f.startswith(".blit-")]),
                (True, True, "theirs\n", []))
        check(t, "one here: on this machine already", run(there, "command:Save a copy on this machine…", d + "/here.txt", env=home), "blit: here.txt is on this machine already")
    finally:
        there.end()


def test_the_agent_copied_once(t):
    # The agent was copied there once, into the cache blit keeps in that home.
    there = There(t)
    try:
        run(there, "remotewait", there.r + "/notes.txt")
        run(there, "remotewait", there.r + "/notes.txt")
        # (Only the agents: the first program blit runs there, now on
        # connecting as it looks for ports listening, also makes the Python
        # plots' folders beside them.)
        got = " ".join(re.sub(r"-[0-9a-f]*$", "", n) for n in sorted(os.listdir(there.home + "/.cache/blit")) if n.startswith("blit-agent") and not n.endswith(("-askpass", "-edit")))
        u = os.uname()
        check(t, "the agent, copied once", got, "blit-agent-%s-%s" % (u.sysname, u.machine))
    finally:
        there.end()


def test_old_agents_deleted(t):
    # Agents of other blits in the cache there are deleted as blit connects,
    # once they have gone unused for a day and nothing runs them: a recent
    # one is kept, and so is an old one still running.
    there = There(t)
    cache = there.home + "/.cache/blit"
    os.makedirs(cache, exist_ok=True)
    old, recent, running = (cache + "/blit-agent-Linux-x86_64-%016x" % n for n in (1, 2, 3))
    for f in (old, recent):
        t.write(f, "#!/bin/sh\n", mode=0o755)
    shutil.copy(os.path.realpath(shutil.which("sh")), running)  # (a shell, which runs as itself: sleep may be one of coreutils' many names)
    day_ago = time.time() - 2 * 86400
    os.utime(old, (day_ago, day_ago))
    os.utime(running, (day_ago, day_ago))
    if not os.path.isdir("/proc/self"):
        t.skip("no /proc here: old agents are left alone")
    sleeper = subprocess.Popen([running, "-c", "sleep 60; :"], start_new_session=True)
    try:
        run(there, "remotewait", there.r + "/notes.txt")
        drive.wait_for(lambda: not os.path.exists(old))
        t.check("the old one deleted; the recent one and the running one kept", [os.path.exists(f) for f in (old, recent, running)], [False, True, True])
    finally:
        os.killpg(sleeper.pid, signal.SIGKILL)
        sleeper.wait()
        there.end()


def test_latency_and_host_colours(t):
    # The connection's round trip, measured every few seconds, after the
    # machine's name in the status bar (statusdump leaves it out: it is a
    # time). Each machine's colour: one made from its name, the same each
    # time, or the settings' own; none with remote.host_colors off.
    there = There(t)
    r = there.r
    try:
        got = run(there, "remotewait;latencywait;frame;statustimingdump;statusdump;hostcolorsdump", r + "/notes.txt")
        parts = got.split(" ;; ")
        t.check("the latency after the name", re.sub(r"^\S+ [0-9]+ ms ", "box N ms ", parts[0].replace("⇄ ", "")).split(" |")[0], "box N ms ~/work/notes.txt")
        t.check("statusdump without it", parts[1].replace("⇄ ", "").split(" |")[0], "box ~/work/notes.txt")
        t.check("its own colour, from its name", re.sub(r"#[0-9a-f]{6}", "#C", parts[2]), "box=#C")
        t.check("the same each time", run(there, "remotewait;hostcolorsdump", r + "/notes.txt"), parts[2])
        own = t.write("own.lua", INIT + 'blit.opt.remote.hosts.box.color = "#3a7bd5"\n')
        check(t, "one the settings give", run(there, "remotewait;hostcolorsdump", r + "/notes.txt", init=own), "box=#3a7bd5")
        off = t.write("off.lua", INIT + "blit.opt.remote.host_colors = false\n")
        check(t, "none with remote.host_colors off", run(there, "remotewait;hostcolorsdump", r + "/notes.txt", init=off), "box=none")
    finally:
        there.end()


def test_a_save_while_the_machine_is_away(t):
    # Saved while the connection is down: kept, said, and made once it is
    # back; and one whose file changed there meanwhile is asked about first.
    there = There(t)
    r, w = there.r, there.work
    try:
        got = run(there, ["remotewait", there.drop(), "text:X;save;remotewait;frame;statusdump;remotequeuedump;%s;command:Reconnect to the servers that dropped;remotewait;remotewait;frame;statusdump;remotequeuedump" % there.back()], r + "/notes.txt")
        check(t, "kept while it is away, saved once it is back", "%s | %s" % (got, flat(w + "/notes.txt")),
              "blit: box cannot be reached: notes.txt is saved there once it is back (its changes stay here meanwhile) ;; reconnecting to box… ~/work/notes.txt saved once box is back | Ln 1, Col 2 Spaces: 4 LF Plain text ;; notes.txt ;; blit: box is back: saving notes.txt ;; box ~/work/notes.txt | Ln 1, Col 2 Spaces: 4 LF Plain text ;; none waiting | Xhello world ")
        t.write(w + "/notes.txt", "hello\nworld\n")
        changed = lua_write(w + "/notes.txt", "changed\nthere\n")
        got = run(there, ["remotewait", there.drop(), "text:Y;save;remotewait;%s;%s;command:Reconnect to the servers that dropped;remotewait;remotewait;finddump" % (changed, there.back())], r + "/notes.txt")
        check(t, "changed there meanwhile: asked first", "%s | %s" % (got.split(" ;; ")[-1], flat(w + "/notes.txt")), "pick [] (notes.txt changed on disk since it was read here) 3 : >Save over it Compare with disk Revert to disk | changed there ")
    finally:
        there.end()


def test_no_ssh_on_this_machine(t):
    # Nor docker, for a container: which, said, and on the status bar in place
    # of "not connected".
    there = There(t)
    bare = t.path("bare")
    os.system('. "%s/without.sh" && without "%s" ssh docker' % (t.here, bare))
    env = {"BLIT_SSH": None, "BLIT_DOCKER": None, "PATH": bare, "BLIT_PROGRAM_DIRS": ""}
    try:
        got = " ;; ".join(lines_of(there, "remotewait;frame;statusdump", there.r + "/notes.txt", env=env)[-2:])
        check(t, "no ssh here: said, and on the status bar", got, "blit: ssh is not installed on %s ;; box: ssh is not installed on %s untitled | Ln 1, Col 1 Spaces: 4 LF Plain text" % (t.machine, t.machine))
        got = " ;; ".join(lines_of(there, "remotewait;frame;statusdump", "docker://box%s/notes.txt" % there.work, env=env)[-2:])
        check(t, "no docker here, for a container: docker named (not ssh)", got, "blit: docker is not installed on %s ;; docker:box: docker is not installed on %s untitled | Ln 1, Col 1 Spaces: 4 LF Plain text" % (t.machine, t.machine))
    finally:
        there.end()


def test_quitting_while_connecting(t):
    # Quitting while connecting to a host whose ssh does not hear SIGTERM: blit
    # ends all the same (it waited on that ssh for good). Time is what is tested
    # here: ended within seconds, not when the host comes back.
    there = There(t)
    try:
        t.write("down", "hang\n")
        start = time.time()
        b = t.blit(there.r + "/notes.txt", size="800x600", env={"BLIT_INIT": there.init, "BLIT_FAKE_DEAF": "1"})
        b("frame;frame")
        told = time.time()  # (what a loaded machine takes to start blit is not what is tested)
        b.close()
        took = time.time() - told
        check(t, 'quitting while an ssh that does not hear SIGTERM connects: blit ends all the same', "ended at once" if took <= 10 else "ended after %.1f s (told to %.1f s after its start)" % (took, told - start), 'ended at once')
    finally:
        if os.path.exists(t.path("down")):
            os.remove(t.path("down"))  # (the fake ssh, waiting while it is there, ends)
        there.end()


# What ssh runs, run in a container of another kind of machine instead
# (Docker's own emulation): $1 the platform, $2 the image, then ssh's words.
BOARD_SSH = """#!/bin/sh
platform=$1 image=$2
shift 2
for cmd; do :; done
exec docker run --rm -i --platform "$platform" "$image" /bin/sh -c "$cmd"
"""


def agent_level(t):
    """The agent's level as protocol.hpp has it (kAgentLevel): what blit's agents built from these sources say."""
    with open(os.path.join(t.here, "..", "src", "agent", "protocol.hpp")) as f:
        return re.search(r"kAgentLevel = (\d+);", f.read()).group(1)


def test_the_agents_for_boards(t):
    # blit's agents for a Raspberry Pi's 32-bit system and a RISC-V board,
    # each run where it would be (in Docker, emulated): copied there,
    # started, a file read, a program run. (Only where Docker has a
    # debian:stable-slim image for that processor.)
    if not shutil.which("docker"):
        t.skip("no docker here")
    boards = [("linux/arm/v7", "debian:stable-slim", "armv7l", "armv7"), ("linux/riscv64", "debian:stable-slim", "riscv64", "riscv64")]
    t.init(INIT)
    ran = 0
    for platform, image, machine, name in boards:
        if not os.path.exists(os.path.join(t.here, "..", "agents", "bin", "blit-agent-linux-" + name)):
            continue
        if subprocess.run(["docker", "image", "inspect", "--platform", platform, image], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode != 0:
            continue
        ssh = t.write("ssh-%s.sh" % name, "#!/bin/sh\nexec %s %s %s \"$@\"\n" % (t.write("board-ssh.sh", BOARD_SSH, 0o755), platform, image), 0o755)
        t.env["BLIT_SSH"] = ssh
        look = "lua:print(blit.system({'uname', '-m'}, {host = 'box'}).stdout)"
        out = t.once("remotewait;dump;%s;remotelog" % look, "ssh://box/etc/hostname", size="1200x700", timeout=600)
        up = [l.strip() for l in out if "up: blit-agent" in l]
        t.check("%s: its agent started there" % name, [re.sub(r", level.*", "", l) for l in up], ["up: blit-agent %s (Linux %s)" % (agent_level(t), machine)])
        t.check("%s: a program run there" % name, [l for l in out if l == "blit: " + machine], ["blit: " + machine])
        ran += 1
    if not ran:
        t.skip("no board agents built here, or Docker has not the images to run them in")


def test_forward_agent(t):
    # remote.hosts.NAME.forward_agent: ssh given ForwardAgent=yes for that
    # machine (the ssh agent here answers for git and ssh there); not for one
    # without it.
    there = There(t)
    r = there.r
    args = t.path("args")
    try:
        fwd = t.write("fwd.lua", INIT + "blit.opt.remote.hosts.box.forward_agent = true\nblit.opt.remote.hosts.box.control_master = true\n")
        run(there, "remotewait", r + "/notes.txt", init=fwd, env={"BLIT_FAKE_ARGS": args})
        run(there, "remotewait", r + "/notes.txt", env={"BLIT_FAKE_ARGS": args})
        with open(args) as f:
            said = f.read().strip().splitlines()
        t.check("ForwardAgent=yes for the host that asks for it, and only for it", ["ForwardAgent=yes" in l for l in said], [True, False])
        # (and ~/.ssh/config's ControlMaster not used, unless control_master says so: a stale master would hold up reconnecting)
        t.check("ControlMaster=no unless the host's control_master", ["ControlMaster=no" in l and "ControlPath=none" in l for l in said], [False, True])
    finally:
        there.end()


def test_passwords_kept_in_the_keychain(t):
    # remote.remember_passwords: the password typed for ssh kept by the
    # system (here a stand-in for secret-tool or security, keeping each in a
    # file), and answered from there the next time without asking. blit.secret: the
    # same keychain for scripts. (The password is the test's own, made up.)
    there = There(t)
    r = there.r
    pw = "not-a-real-password-43"
    kept = t.path("kept")
    os.makedirs(kept, exist_ok=True)
    tool = t.write("bin/secret-tool", '#!/bin/sh\n'
                   'cmd=$1; shift; [ "$cmd" = store ] && shift\n'
                   'f="%s/$(printf %%s "$*" | tr -c "A-Za-z0-9" _)"\n'
                   'case $cmd in\n'
                   '  store) cat >"$f" ;;\n'
                   '  lookup) [ -f "$f" ] && cat "$f" ;;\n'
                   '  clear) rm -f "$f" ;;\n'
                   'esac\n' % kept, mode=0o755)
    # (On a Mac, security is the tool: a stand-in for it too, so that the
    # machine's own keychain is not written to. A password is given to
    # `security -i` as a line on its standard input, its words quoted, so
    # that it is not seen in the list of processes.)
    t.write("bin/security", '#!/usr/bin/env python3\n'
            'import os, re, shlex, sys\n'
            'args = sys.argv[1:]\n'
            'if args == ["-i"]:\n'
            '    args = shlex.split(sys.stdin.readline())\n'
            'cmd, key, value = args[0], "", ""\n'
            'for i, a in enumerate(args):\n'
            '    if a == "-a" and i + 1 < len(args): key = args[i + 1]\n'
            '    if a == "-w" and i + 1 < len(args): value = args[i + 1]\n'
            'f = os.path.join(%r, re.sub("[^A-Za-z0-9]", "_", key))\n'
            'if cmd == "add-generic-password":\n'
            '    open(f, "w").write(value)\n'
            'elif cmd == "find-generic-password" and os.path.exists(f):\n'
            '    print(open(f).read())\n'
            'elif cmd == "delete-generic-password" and os.path.exists(f):\n'
            '    os.remove(f)\n'
            'else:\n'
            '    sys.exit(44)\n' % kept, mode=0o755)
    env = {"BLIT_FAKE_PASSWORD": pw, "PATH": os.path.dirname(tool) + ":" + os.environ["PATH"], "BLIT_SECRET_TOOL": None}  # (these stand-ins, not drive.py's)
    init = t.write("keep.lua", INIT + "blit.opt.remote.remember_passwords = true\n")
    try:
        got = run(there, "remotewait;text:%s;key:Return;remotewait;frame;statusdump" % pw, r + "/notes.txt", init=init, env=env)
        check(t, "asked the first time", got, "box ~/work/notes.txt | Ln 1, Col 1 Spaces: 4 LF Plain text")
        t.check("kept", [open(os.path.join(kept, n)).read() for n in os.listdir(kept)], [pw])
        got = run(there, "remotewait;frame;finddump;statusdump", r + "/notes.txt", init=init, env=env)
        check(t, "answered from the keychain the next time: not asked", got, "closed ;; box ~/work/notes.txt | Ln 1, Col 1 Spaces: 4 LF Plain text")
        got = run(there, "lua:print(blit.secret.set('token', 'abc'));lua:print(blit.secret.get('token'));lua:print(blit.secret.delete('token'));lua:print(blit.secret.get('token'))", init=init, env=env)
        check(t, "blit.secret: set, get, delete", got, "blit: true ;; blit: abc ;; blit: true ;; blit: nil")
    finally:
        there.end()


def test_a_locked_keychain(t):
    # The keychain waiting to be unlocked: the window is not held up, the
    # box asks after a few seconds, and whichever answers first is taken.
    there = There(t)
    r = there.r
    pw = "not-a-real-password-44"
    locked = t.write("locked", "")
    tool = t.write("bin/tool", '#!/bin/sh\n[ "$1" = lookup ] || exit 0\nwhile [ -f "%s" ]; do sleep 0.05; done\nprintf %%s %s\n' % (locked, pw), mode=0o755)
    env = {"BLIT_FAKE_PASSWORD": pw, "BLIT_SECRET_TOOL": tool}
    init = t.write("keep.lua", INIT + "blit.opt.remote.remember_passwords = true\n")
    want = "box ~/work/notes.txt | Ln 1, Col 1 Spaces: 4 LF Plain text"
    try:
        got = run(there, "askwait;finddump;text:%s;key:Return;remotewait;frame;statusdump" % pw, r + "/notes.txt", init=init, env=env)
        t.check("asked in the box meanwhile, and answered there", [re.sub(r' "[^"]*"', "", l) for l in got.replace("⇄ ", "").split(" ;; ") if l.startswith(("ask", "box"))], ["ask box []", want])
        got = run(there, "askwait;lua:os.remove('%s');askgone;remotewait;frame;finddump;statusdump" % locked, r + "/notes.txt", init=init, env=env)
        check(t, "unlocked: answered from it, and the box goes", got, "closed ;; " + want)
    finally:
        there.end()


def test_a_table_the_agent_no_longer_has(t):
    # A table read there, sorted, and its agent started again since: opened
    # again as it was, its rows not blank; or, where the file is another now, said in the tab.
    there = There(t)
    r, w = there.r, there.work
    text = "a,b\n" + "".join("%d,%d\n" % (i, i % 7) for i in range(1, 5001))
    t.write(w + "/big.csv", text)
    env = {"BLIT_TABLE_FETCH_MOST": "100"}
    opened = "remotewait;frame;tablewait;frame;tablewait;key:s;tablewait;key:s;tablewait;frame;tablewait"
    again = "%s;command:Reconnect to the servers that dropped;remotewait;key:2;key:5;key:0;key:0;key:shift+G;frame;tablewait;frame;tabledump" % there.back()
    # (As text first, then as the table read there: test_a_stalled_link.)
    show = "command:Show the CSV or TSV file as a table, or as text"
    # (Sorted down, the cursor stays on the first row, at the end: the middle has not been read before.)
    turn = "remotewait;frame;tablewait;%s;remotewait;frame;%s;frame;key:cmd+W;frame;%s;frame;tablewait;frame;tablewait;" % (show, show, show)
    try:
        got = run(there, [turn + opened, there.drop(), again], r + "/big.csv", env=env)
        last = got.split(" ;; ")[-1]
        t.check("sorted down still, its rows there", re.findall(r"(\d+):(\d+),\d+", last)[:1] or got, [("2501", "2501")])
        got = run(there, [turn + opened, there.drop(), lua_write(w + "/big.csv", "a,b\n1,2\n"), again], r + "/big.csv", env=env)
        t.check("another file now: said below its rows", got.split(" ;; ")[-1].split(" | ")[-1], "The file has changed on box: open it again")
    finally:
        there.end()


def test_room_on_the_disk_there(t):
    # As it connects: a disk there nearly full said (df, here a stand-in's
    # answer); one with room enough not.
    there = There(t)
    r = there.r
    df = t.write("df", "Filesystem 1024-blocks Used Available Capacity Mounted on\n"
                       "/dev/sda1 100000000 99200000 800000 99% /home\n"
                       "tmpfs 10000000 1000 9999000 1% /tmp\n")
    try:
        got = run(there, "remotewait;messagewait:left on", r + "/notes.txt", env={"BLIT_FAKE_DF": df})
        t.check("the full one said, the other not", [l for l in got.split(" ;; ") if "left on" in l], ["blit: box: 781.2 MB left on /home (99% full)"])
        # Asked of the machine itself (its own df, here a stand-in first in its PATH).
        t.write("there/bin/df", "#!/bin/sh\n[ \"$1\" = -Pk ] && cat '%s'\n" % df, 0o755)
        t.write("there/.profile", "PATH=$HOME/bin:$PATH\n")
        got = run(there, "remotewait;messagewait:left on", r + "/notes.txt", env={"BLIT_FAKE_DF": ""})
        t.check("as that machine's df says it", [l for l in got.split(" ;; ") if "left on" in l], ["blit: box: 781.2 MB left on /home (99% full)"])
    finally:
        there.end()


def test_the_ports_tab(t):
    # "Show the ports": what is reached from here, and what listens on the
    # project's machine (looked at with ss or lsof there).
    there = There(t)
    r = there.r
    # (An ss there that finds nothing listening: the real one, or lsof, would
    # list whatever else this machine runs, the other suites' servers among them.)
    t.write("quiet/ss", "#!/bin/sh\nexit 0\n", mode=0o755)
    try:
        got = run(there, "remotewait;command:Show the ports;frame;docdump:9", r, env={"PATH": t.path("quiet") + os.pathsep + t.env.get("PATH", os.environ.get("PATH", ""))})
        t.check("the tab: what is reached from here (nothing yet), what listens there", [l.strip(">| ") for l in got.split(" ;; ")[-9:-2]],
                ["Ports", "Reached here", "none (a: reach a port)", "", "Listening on box", "none found yet", ""])
        # One of three stopped from the picker: the tab's rows are the two left,
        # and Delete on a row stops that one.
        three = "remotewait;forward:localhost:7101;forward:localhost:7102;forward:localhost:7103;command:Show the ports;frame;"
        got = run(there, three + "command:Stop reaching a port on another machine…;key:Return;frame;docdump:9;key:Down;key:Delete;forwarddump", r,
                  env={"PATH": t.path("quiet") + os.pathsep + t.env.get("PATH", os.environ.get("PATH", ""))})
        rows = re.findall(r"localhost:\d+  → localhost:(\d+) on box", got)
        t.check("one stopped from the picker: its row gone from the tab", rows, ["7102", "7103"])
        t.check("and Delete stops the port of its own row", re.findall(r"localhost:\d+ localhost:(\d+) on box", got.split(" ;; ")[-1]), ["7103"])
    finally:
        there.end()


# (One run for the three ways of echoing, each begun by Return: the shell
# never echoes between them, so the last echo's time stays the slow one
# measured here. Its "ready MODE:" is the last thing it writes, so that the
# cursor is where it will echo once a wait for it is met.)
SLOW_ECHO = r'''import os, sys, termios, time, tty
old = termios.tcgetattr(0)
tty.setraw(0)
modes = sys.argv[1:]
os.write(1, b"ready " + modes[0].encode() + b":")
try:
    while True:
        c = os.read(0, 1)
        if c in (b"\x03", b""):
            break
        if c == b"\r":
            modes.pop(0)
            if not modes:
                break
            os.write(1, b"\r\nready " + modes[0].encode() + b":")
            continue
        time.sleep(0.4)  # (the slow echo itself: what the test is of)
        if modes[0] == "echo":
            os.write(1, c)
        elif modes[0] == "upper":
            os.write(1, c.upper())
finally:
    termios.tcsetattr(0, termios.TCSADRAIN, old)
    os.write(1, b"\r\nbye\r\n")
'''


def test_the_ports_tab_on_another_project(t):
    # The project on this machine now: the last one's ports are not listed
    # any more, nor asked after; nor once remote.ports_detect is off.
    # (The port is there a moment after the first look, and so said. A look
    # let go of is stopped, maybe before its time is written: moved there whole.)
    there = There(t)
    r = there.r
    asked = t.path("asked")
    t.write("some/ss", """#!/bin/sh\n[ -f '%s' ] || { date +%%s >'%s'.$$ && mv '%s'.$$ '%s'; }\n[ $(($(date +%%s) - $(cat '%s'))) -gt 1 ] || exit 0\necho 'LISTEN 0 128 127.0.0.1:7391 0.0.0.0:* users:(("web",pid=1,fd=3))'\n""" % ((asked,) * 5), mode=0o755)
    env = {"BLIT_FAKE_PORTS": "1", "PATH": t.path("some") + os.pathsep + t.env.get("PATH", os.environ.get("PATH", ""))}
    os.makedirs(t.path("mine"), exist_ok=True)
    tab = "remotewait;command:Show the ports;messagewait:7391;frame;docdump:9;"
    rows = lambda got: ["7391" in p for p in got.split("Reached here")[1:]]
    try:
        for what, step in (("another project", "workdir:%s" % t.path("mine")), ("looked for no more", "lua:blit.opt.remote.ports_detect = false")):
            if os.path.exists(asked):
                os.remove(asked)
            got = run(there, tab + step + ";frame;command:Show the ports;frame;docdump:9", r, env=env)
            t.check(what + ": the ports listed, then not", rows(got) or got, [True, False])
    finally:
        there.end()


def test_predictive_echo(t):
    # A terminal there whose echo is slow (a program that echoes each key
    # 0.4 s late, one after another): once an echo has been seen to take
    # that long, what is typed is shown at once, and goes as its echo comes. An echo that says
    # otherwise stops the guessing until Return; so does none (a password):
    # gone after three times the last echo's time (c's of bc: 0.8 s and the
    # way there and back, on a busy machine well over a second), waited for
    # (termunguessed), as are the echoes.
    there = There(t)
    r = there.r
    t.write("there/work/slow.py", SLOW_ECHO)
    got = run(
        there,
        "remotewait;key:ctrl+`;frame;termwait:$;key:space;text:python3 slow.py echo upper none;key:Return;termwait:ready echo:;"
        "text:a;termpredict;termunguessed;text:bc;termpredict;termunguessed;termpredict;termwait:abc;"
        "key:Return;termwait:ready upper:;text:x;termwait:X;termpredict;text:y;termpredict;"
        "key:Return;termwait:ready none:;text:pw;termpredict;termunguessed;termpredict",
        r + "/notes.txt",
        env={"BLIT_TERM_SHELL": SHELL},
        init=there.init,
    )
    # (How slow the echo was measured depends on the machine: slow, 30 ms
    # or more, which is when guesses are shown; else fast, or not yet known.)
    def speed(p):
        m = re.search(r" echo ([0-9]+)\+ ms$", p)
        return re.sub(r" echo .*$", " echo slow" if m and int(m.group(1)) >= 30 else " echo fast", p)

    said = [speed(p) for p in got.split(" ;; ") if p.startswith("predict:")]
    t.check("guessed (shown once an echo was slow) before the echo; gone as it came; a wrong echo stops it until Return; no echo too", said, [
        "predict:a echo fast",
        "predict:bc (shown) echo slow",
        "predict: none echo slow",
        "predict: none (off until Return) echo slow",
        "predict: none (off until Return) echo slow",
        "predict:pw (shown) echo slow",
        "predict: none (off until Return) echo slow",
    ])


def test_closed_without_waiting(t):
    # "Close without waiting" (or quitting so), and the save then not made:
    # its text comes back in a tab, or is kept until its machine is back,
    # through a quit and a start.
    there = There(t)
    r, w = there.r, there.work
    t.env["BLIT_SNAPSHOT_MS"] = "50"
    shut = "text:N;save;key:cmd+W;key:Return;frame;dump"
    news = lambda lines: there.clean([l for l in lines if " left on " not in l])
    back = "%s;command:Reconnect to the servers that dropped;remotewait;remotewait;frame" % there.back()
    note = w + "/notes.txt"

    def put(text="hello\nworld\n"):
        # (Each part from a start of its own: nothing kept from the one before.)
        shutil.rmtree(t.path("sessions"), ignore_errors=True)
        t.write(note, text)

    try:
        # It cannot be written there: said, and its tab again, with the text.
        os.chmod(note, 0o444)
        os.chmod(w, 0o555)
        got = news(lines_of(there, ["remotewait", shut, "remotewait;remotewait;frame;dump;open:%s/notes.txt;frame;lsptext" % r], r + "/notes.txt", slow=0.3))
        os.chmod(w, 0o755)
        os.chmod(note, 0o644)
        check(t, "not written: said, and its tab opened again with the text", got, ">[untitled*] ;; blit: cannot save ~/work/notes.txt: Permission denied. Its tab is opened again, with the text not saved ;; >[notes.txt*] ;; Nhello / world / ")
        check(t, "(the file there as it was)", flat(note), "hello world ")

        # Its machine out of reach: kept, and saved once it is back.
        put()
        got = news(lines_of(there, ["remotewait;text:N", there.drop(), shut.replace("text:N;", ""), "remotewait;remotequeuedump;%s;remotequeuedump" % back], r + "/notes.txt"))
        check(t, "its machine away: saved once it is back", "%s | %s" % (got, flat(note)),
              ">[untitled*] ;; blit: box cannot be reached: notes.txt is saved there once it is back (its text is kept meanwhile) ;; notes.txt (closed) ;; blit: box is back: saving notes.txt ;; none waiting | Nhello world ")

        # And blit quit meanwhile: there again at the next start, not saved.
        put()
        run(there, ["remotewait;text:Q", there.drop(), "save;key:cmd+W;key:Return;remotewait;frame;quit"], r + "/notes.txt")
        got = news(lines_of(there, "remotewait;remotewait;frame;dump;lsptext", r))
        check(t, "blit quit before that: the text there at the next start", "%s | %s" % (got, flat(note)), "blit: Text blit kept differs from what is on disk: 1 change in 1 file ;; >[notes.txt*] ;; Qhello / world /  | hello world ")

        # Changed there meanwhile: never written over, the text to look over.
        put()
        got = news(lines_of(there, ["remotewait;text:M;%s;save;key:cmd+W;key:Return;frame" % lua_write(note, "changed\nthere\n"), "remotewait;remotewait;frame;dump;command:Review the recovered text;frame;recoverdump"], r + "/notes.txt", slow=0.3))
        check(t, "changed there: not written over, and the text to look over", "%s | %s | %s" % (got.split(" | ")[0], got.split(" |  | ")[1], flat(note)),
              "blit: notes.txt was not saved: it has changed on box since it was read. Its tab is opened again ;; blit: Text blit kept differs from what is on disk: 1 change in 1 file ;; >[notes.txt*] ;; "
              "1 change to look over in 1 recovered file | ssh://box~/work/notes.txt  changed on its machine since: not in its tab yet |   [Accept]  [Discard]  line 1 |      1 - changed |      2 - there |        + Mhello |        + world | changed there ")
    finally:
        os.chmod(w, 0o755)
        there.end()


def test_encodings_there(t):
    # A file there that is not UTF-8: read as what it is, written back so,
    # and read again as another.
    there = There(t)
    r, w = there.r, there.work

    def put(name, data):
        with open(w + "/" + name, "wb") as f:
            f.write(data)

    def raw(name):
        with open(w + "/" + name, "rb") as f:
            return f.read()

    put("u16.txt", "hi\nthere\n".encode("utf-16"))
    put("l1.txt", "caf\u00e9\n".encode("latin-1"))
    try:
        got = run(there, "remotewait;frame;statusdump;lsptext;key:End;text:!;save;remotewait;frame;statusdump", r + "/u16.txt")
        check(t, "UTF-16 there: read as text, and said in the status bar", got, "box ~/work/u16.txt | Ln 1, Col 1 Spaces: 4 UTF-16 LE LF Plain text ;; hi / there /  ;; box ~/work/u16.txt | Ln 1, Col 4 Spaces: 4 UTF-16 LE LF Plain text")
        t.check("and saved as UTF-16", raw("u16.txt"), "hi!\nthere\n".encode("utf-16"))
        got = run(there, ["remotewait;frame", lambda b: put("u16.txt", "new\n".encode("utf-16")), "reload;remotewait;frame;lsptext;statusdump"], r + "/u16.txt")
        check(t, "changed there: read again as what it is", got, "new /  ;; box ~/work/u16.txt | Ln 1, Col 1 Spaces: 4 UTF-16 LE LF Plain text")
        got = run(there, "remotewait;frame;lsptext;command:Change the encoding\u2026;text:Save as UTF-8;key:Return;save;remotewait;frame;statusdump", r + "/l1.txt")
        check(t, "Latin-1 there, saved as UTF-8", "%s | %s" % (got, raw("l1.txt")),
              "blit: l1.txt is not UTF-8: read as Latin-1, and saved so (the status bar changes it) ;; café /  ;; blit: l1.txt will be saved as UTF-8 ;; box ~/work/l1.txt | Ln 1, Col 1 Spaces: 4 LF Plain text | b'caf\\xc3\\xa9\\n'")
        got = run(there, "remotewait;frame;command:Change the encoding\u2026;text:Reopen as Latin-1;finddump;key:Return;remotewait;frame;lsptext;statusdump", r + "/l1.txt")
        check(t, "read again there as Latin-1", got, "pick [Reopen as Latin-1] 1 : >Reopen as Latin-1 ;; cafÃ© /  ;; box ~/work/l1.txt | Ln 1, Col 1 Spaces: 4 Latin-1 LF Plain text")
        put("l1.txt", "caf\u00e9\n".encode("latin-1"))
        got = run(there, "remotewait;frame;text:\u20ac;save;remotewait;frame;statusdump", r + "/l1.txt")
        check(t, "a character it cannot hold: not saved, and said", "%s | %s" % (got, raw("l1.txt")),
              "blit: l1.txt is not UTF-8: read as Latin-1, and saved so (the status bar changes it) ;; blit: 1 character in l1.txt cannot be written in Latin-1: not saved. Change its encoding (in the status bar) to UTF-8, or take them out. ;; "
              "box ~/work/l1.txt ● | Ln 1, Col 2 Spaces: 4 Latin-1 LF Plain text | b'caf\\xe9\\n'")
    finally:
        there.end()


def test_carried_over_what_is_there(t):
    # A download whose name is taken: asked, and never written over unasked.
    there = There(t)
    r, d = there.r, t.dir
    os.makedirs(d + "/home/Downloads")
    t.write("home/Downloads/notes.txt", "mine\n")
    home = {"HOME": d + "/home"}
    load = "remotewait;command:Download from another machine…;key:Return;remotewait;settle;finddump;"
    here = lambda: " ".join("%s=%s" % (n, flat(d + "/home/Downloads/" + n)) for n in sorted(os.listdir(d + "/home/Downloads")))
    try:
        got = run(there, load + "key:Escape;remotewait", r + "/notes.txt", env=home)
        check(t, "a name that is taken: asked first", "%s | %s" % (got, here()), "pick [] 2 : >Keep both: copy it as notes (2).txt Replace it | notes.txt=mine ")
        got = run(there, load + "key:Return;remotewait", r + "/notes.txt", env=home)
        check(t, "both kept", "%s | %s" % (got, here()), "pick [] 2 : >Keep both: copy it as notes (2).txt Replace it ;; blit: Downloaded notes.txt into @/home/Downloads as notes (2).txt | notes (2).txt=hello world  notes.txt=mine ")
        got = run(there, load + "key:Down;key:Return;remotewait", r + "/notes.txt", env=home)
        check(t, "replaced when chosen", "%s | %s" % (got, here()), "pick [] 2 : >Keep both: copy it as notes (3).txt Replace it ;; blit: Downloaded notes.txt into @/home/Downloads | notes (2).txt=hello world  notes.txt=hello world ")
    finally:
        there.end()


def test_a_search_after_its_list_was_let_go(t):
    # The agent keeps the last few lists of files it made, and one started
    # again has none: a search in one it does not have lists the folder there again.
    there = There(t)
    r = there.r
    try:
        got = run(there, ["remotewait;find:text;text:main;findwait;key:Escape", there.kill_agent(), "remotelost;remoteback;find:text;text:hello;findwait;finddump"], r)
        check(t, "by an agent started since", got, "text [hello] 1 of 1 : >notes.txt:1:1")
    finally:
        there.end()


def test_a_stalled_link(t):
    # The link not answering: what waits for it is not waited for by the window.
    there = There(t)
    r, w = there.r, there.work
    t.write(w + "/b.txt", "b\n")
    try:
        got = run(there, "remotewait;lua:local n = {} for i, e in ipairs(blit.fs.list('%s')) do n[i] = e.name end local s = {table.unpack(n)} table.sort(s) print(#n > 1, table.concat(n, ' ') == table.concat(s, ' '));"
                         "lua:print(blit.fs.list('%s/nope')) print(blit.fs.list('%s/b.txt')) print(blit.fs.exists('%s/nope')) print(blit.fs.read('%s/b.txt', 1), blit.fs.read('%s/nope'))" % ((r,) * 6), r + "/b.txt")
        check(t, "a folder there a script lists: by name, and why not", got, "blit: true\ttrue ;; blit: nil\tcannot read ssh://box~/work/nope: there is no such folder ;; blit: nil\tcannot read ssh://box~/work/b.txt: it is not a folder ;; blit: nil ;; blit: b\tnil\tcannot read ssh://box~/work/nope: there is no such file")
        got = run(there, ["remotewait", there.stall(), "lua:blit.opt.script.timeout_ms = 300;clock;lua:print(blit.fs.exists('%s/b.txt'));lua:print(blit.fs.list('%s'));lua:print(blit.fs.read('%s/b.txt'));lua:print(blit.fs.write('%s/c.txt', 'x'));within:5000;lua:blit.opt.script.timeout_ms = 3000" % ((r,) * 4), there.stall(False)], r + "/b.txt")
        check(t, "a script's own call there: no longer than the script may run", got, "blit: nil\tno answer from box ;; blit: nil\tcannot read ssh://box~/work: no answer from box ;; blit: nil\tcannot read ssh://box~/work/b.txt: no answer from box ;; blit: nil\tcannot write ssh://box~/work/c.txt: no answer from the other machine in time (it may be done yet) ;; within 5000 ms")
    finally:
        there.end()
    there = There(t)
    r, w = there.r, there.work
    t.write(w + "/big.csv", "a,b\n" + "".join("%d,%d\n" % (i, i * 2) for i in range(1, 50_001)))
    turn = "command:Show the CSV or TSV file as a table, or as text"  # (its table once more, with its text here already: read there, as one over 64 MB)
    try:
        got = run(there, ["remotewait;frame;tablewait;%s;remotewait;frame;%s;frame;key:cmd+W;frame;%s;frame;tablewait;frame;tablewait" % (turn, turn, turn), there.stall(), "clock;key:cmd+W;within:1000;dump", there.stall(False)], r + "/big.csv", env={"BLIT_TABLE_FETCH_MOST": "100"})
        check(t, "a table read there closed", got, "within 1000 ms ;; >[big.csv*]")
        reach = "command:Reach a port on the project's machine…;key:Escape"
        got = run(there, ["remotewait", there.stall(), "clock;%s;%s;%s;within:1000;alive" % (reach, reach, reach), there.stall(False)], r)
        check(t, "the box of ports opened again as the last list is on its way", got, "within 1000 ms ;; running")
        # Quitting with a terminal there kept, its machine out of reach.
        since = time.monotonic()
        got = there.clean(l for l in lines_of(there, ["remotewait;key:ctrl+`;frame;termwait:$", there.cut(), "frame;alive"], r + "/notes.txt", env={"BLIT_TERM_SHELL": SHELL}))
        check(t, "quit with a terminal kept there, the link gone", "%s | %s" % (got, "soon" if time.monotonic() - since < 60 * drive.SLOWDOWN else "late"), "running | soon")
    finally:
        there.end()


def test_compared_with_what_cannot_be_read(t):
    # "Compare with disk" says why it cannot: the file gone, or a folder now.
    there = There(t)
    r, w = there.r, there.work
    f = w + "/notes.txt"
    try:
        for do, want in (("os.remove('%s')" % f, "there is no file ssh://box~/work/notes.txt any more"),
                         ("os.remove('%s');lua:os.execute('mkdir %s')" % (f, f), "a folder is there now: ssh://box~/work/notes.txt")):
            shutil.rmtree(f, ignore_errors=True)
            t.write(f, "hello\n")
            got = run(there, "remotewait;text:X;lua:%s;command:Compare with disk;remotewait;frame" % do, r + "/notes.txt")
            t.check("compared: " + want, "blit: Not compared: " + want in got or got, True)
    finally:
        there.end()


def test_an_archive_here_as_the_link_is_stalled(t):
    # An archive here taken out here waits for nothing of another machine's.
    there = There(t)
    r = there.r
    os.makedirs(t.path("mine"), exist_ok=True)
    with zipfile.ZipFile(t.path("mine/a.zip"), "w") as z:
        z.writestr("in.txt", "in it\n")
    try:
        got = run(there, ["remotewait;workdir:%s;frame" % t.path("mine"), there.stall(), "extractto:a.zip|%s/out;frame;clock;extractto:a.zip|%s;messagewait:Extracted;within:10000" % (r, t.path("mine/out")), there.stall(False), "archivewait"], r + "/notes.txt")
        t.check("taken out meanwhile", ("within 10000 ms" in got, read(t.path("mine/out/in.txt")), read(there.work + "/out/in.txt")) if "within 10000 ms" in got else got, (True, "in it\n", "in it\n"))
    finally:
        there.end()


def test_a_named_pipe_there(t):
    # A pipe nobody writes to: said to be no file, and nothing waits for it.
    there = There(t)
    r, w = there.r, there.work
    os.mkfifo(w + "/pipe")
    os.mkfifo(w + "/pipe.csv")
    os.mkfifo(w + "/pipe.vcd")
    try:
        got = run(there, "remotewait;open:%s/pipe;remotewait;frame;open:%s/pipe.csv;remotewait;frame;open:%s/pipe.vcd;wavewait;frame;wavedump;open:%s/src/main.cpp;remotewait;frame;dump" % (r, r, r, r), r + "/notes.txt")
        check(t, "each refused, and the next file opened", got, "blit: not a file: ssh://box~/work/pipe ;; blit: not a file: ssh://box~/work/pipe.csv ;; pipe.vcd: cannot show it: it is not a file ;; >[notes.txt pipe.vcd main.cpp*]")
    finally:
        there.end()


def test_a_file_there_saved_by_itself(t):
    # editor.autosave: written there once typing pauses; one changed there
    # meanwhile is not written over, which is said, and nothing is asked.
    there = There(t)
    w = there.work
    init = t.write("autosave.lua", INIT + "\nblit.opt.editor.autosave = 'pause'\nblit.opt.editor.autosave_ms = 150\n")
    try:
        b = t.blit(there.r + "/notes.txt", env={"BLIT_INIT": init})
        b("remotewait;frame;text:X;frame;autosavewait;remotewait;frame")
        t.check("typed, then a pause: written there", read(w + "/notes.txt"), "Xhello\nworld\n")
        t.write("there/work/notes.txt", "another program's\n")
        out = b("text:Y;frame;autosavewait;remotewait;frame;wait:50;finddump")
        t.check("changed there: kept, and said", (read(w + "/notes.txt"), any("changed on disk" in l for l in out)), ("another program's\n", True))
        t.check("and nothing asked", out[-1].startswith("pick"), False)
        out = b("save;remotewait;frame;finddump")
        t.check("a save of one's own asks", "Save over it" in out[-1], True)
        b("key:Escape;frame")
    finally:
        there.end()


# The sudo there: a password asked for ("pw" is right), what it runs then
# allowed to write in a folder its user may not.
SUDO_THERE = """#!/bin/sh
echo "$*" | tr '\\n' ' ' >>"$SUDO_LOG"; echo >>"$SUDO_LOG"
[ "$1" = -n ] && { echo "sudo: a password is required" >&2; exit 1; }
while [ $# -gt 0 ]; do case $1 in -k|-S) shift;; -p) shift 2;; *) break;; esac; done
read -r pw
[ "$pw" = pw ] || { echo "Sorry, try again." >&2; echo "sudo: 1 incorrect password attempt" >&2; exit 1; }
chmod u+w "$SUDO_DIR" "$SUDO_DIR/app.conf"
"$@"
rc=$?
chmod "$SUDO_MODE" "$SUDO_DIR"
exit $rc
"""


def test_saved_with_sudo_there(t):
    # A file there blit's user cannot write: a save refused offers its sudo,
    # whose password is asked in blit's box; one changed there meanwhile is
    # asked about first; the copy it was written from is gone after.
    there = There(t)
    etc = os.path.join(there.home, "etc")
    f = t.write("there/etc/app.conf", "a = 1\n")
    real = t.write("there/etc/real.conf", "r = 1\n")
    os.symlink("real.conf", os.path.join(etc, "link.conf"))
    os.makedirs(t.path("there/tmp"))
    # (A Mac's /etc/profile puts the system's folders first, whose sudo is a real one.)
    t.write("there/.profile", 'PATH="%s:$PATH"\n' % os.path.join(t.here, "fake-host-bin"))
    t.env.update({"BLIT_FAKE_SUDO": t.write("fake-sudo", SUDO_THERE, 0o755), "SUDO_LOG": t.path("sudolog"), "SUDO_DIR": etc, "SUDO_MODE": "555", "TMPDIR": t.path("there/tmp"),
                  "BLIT_SUDO": "/bin/false", "BLIT_HISTORY_DIR": t.path("data")})
    addr = "ssh://box" + f
    box = lambda out: [l for l in out if l.startswith(("pick", "ask"))][-1:]
    said = lambda out: [there.clean([l]) for l in out if l.startswith("blit: ")][-1:]
    os.chmod(f, 0o440)
    os.chmod(etc, 0o555)
    try:
        b = t.blit(addr)
        b("remotewait;frame;%s;text:b = 2;key:Return;frame" % DOCEND)
        if os.geteuid() != 0:  # (root may write anything: nothing refused)
            t.check("a save refused: its machine's sudo offered", box(b("save;remotewait;frame;finddump")),
                    ["pick [] (app.conf cannot be written by this user on box) 2 : >Save with sudo Leave it unsaved"])
            t.check("left unsaved", (read(f), "\u25cf" in b.last("key:Escape;frame;statusdump")), ("a = 1\n", True))
            b("save;remotewait;frame;key:Return;askwait")
        else:
            b("command:Save with sudo;askwait")
        t.check("its password asked, the machine and the file named", ["sudo's password on box, to save app.conf" in l for l in box(b("finddump"))], [True])
        t.check("a wrong one: said, not saved", (said(b("text:no;key:Return;settle;frame")), read(f)), (["blit: Not saved as root (sudo on box): the password was not right"], "a = 1\n"))
        out = b("command:Save with sudo;askwait;text:pw;key:Return;settle;frame")
        t.check("the right one: written there, its mode kept", (said(out), read(f), oct(os.stat(f).st_mode & 0o777)), (["blit: Saved app.conf as root (sudo on box)"], "a = 1\nb = 2\n", "0o640"))
        t.check("the tab saved, and nothing left there", ("\u25cf" in b.last("statusdump"), os.listdir(t.path("there/tmp")), sorted(os.listdir(etc))), (False, [], ["app.conf", "link.conf", "real.conf"]))
        t.check("the password in no argument", " pw" in read(t.path("sudolog")), False)
        # Changed there since: asked first, and both kept in the local history.
        b("text:3;frame")
        os.chmod(f, 0o640)
        with open(f, "w", encoding="utf-8") as g:
            g.write("another program's\n")
        out = b("command:Save with sudo;settle;frame;finddump")
        t.check("changed there: asked first, nothing written", (box(out), read(f)),
                (["pick [] (app.conf changed on disk since it was read here) 3 : >Save over it Compare with disk Revert to disk"], "another program's\n"))
        out = b("key:Return;askwait;text:pw;key:Return;settle;frame")
        t.check("Save over it: written", (said(out), read(f)), (["blit: Saved app.conf as root (sudo on box)"], "a = 1\nb = 2\n3"))
        b("open:ssh://box%s/link.conf;remotewait;frame;%s;text:x;frame" % (etc, DOCEND))
        b("command:Save with sudo;askwait;text:pw;key:Return;settle;frame")
        t.check("a symbolic link: the file it leads to written, the link left", (read(real), os.path.islink(os.path.join(etc, "link.conf"))), ("r = 1\nx", True))
        b.close()
        t.env.pop("BLIT_FAKE_SUDO")
        t.check("a machine whose sudo refuses: why, in its words", said(t.once("remotewait;frame;text:z;command:Save with sudo;settle;frame", addr)),
                ["blit: Not saved as root (sudo on box): sudo: a stand-in: $BLIT_FAKE_SUDO names none"])
    finally:
        os.chmod(etc, 0o755)
        there.end()
