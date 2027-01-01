"""A save on another machine, and what may have become of its file there
meanwhile: changed, deleted, made read-only, its folder shut, the connection
gone (src/editor/remotefiles.cpp, src/agentcore/safewrite.cpp). Each leaves
the file there as it is and the tab's changes in the tab, and asks; no file
is made again there unasked. Through tests/fake-ssh.sh, as remote.py's.

What comes between a save's parts is staged in agent_test.py, and between
its last look and the file's place in safewrite_test.cpp.
"""

import glob
import gzip
import os
import signal
import subprocess

import drive
import remote
from remote import There, read

MOVED = "pick [] (notes.txt changed on disk since it was read here) 3 : >Save over it Compare with disk Revert to disk"
GONE = "pick [] (notes.txt is no longer on box) 2 : >Make it again there Leave it unsaved"
LOCKED = "pick [] (notes.txt is read-only) 2 : >Save anyway Leave it unsaved"
OLD = {"BLIT_AGENT_LEVEL": "19"}  # (the agent before kChecked: looked at from here, a message before the write)
SAVE = "save;remotewait;frame;finddump"


class Note:
    """A blit with the machine's notes.txt ("hello", "world") in front."""

    def __init__(self, t, env=None, init=None, text="hello\nworld\n"):
        self.t, self.there = t, There(t)
        self.path = os.path.join(self.there.work, "notes.txt")
        if text is None:
            os.remove(self.path)
        else:
            t.write("there/work/notes.txt", text)
        e = {"BLIT_INIT": init or self.there.init}
        e.update(env or {})
        self.b = t.blit(self.there.r + "/notes.txt", size="1400x700", env=e)
        self.b("remotewait;frame")

    def __call__(self, script):
        """What a script prints, the home there ~."""
        return [self.there.clean([l]) for l in self.b(script)]

    def box(self, script):
        """The box a script leaves open, as finddump has it ("": none)."""
        return ([l for l in self(script) if l.startswith("pick")] or [""])[-1].rstrip()

    def text(self):
        """The tab's text, and whether it is not saved."""
        out = self("frame;lsptext;statusdump")
        return out[0].replace(" / ", "/").rstrip("/ "), "\u25cf" in out[-1]

    def theirs(self, text):
        """Another program's text there, in a new file as most write one."""
        self.t.write("there/work/other", text)
        os.replace(os.path.join(self.there.work, "other"), self.path)

    def left(self):
        """What is in the folder there but the files the tests put in it."""
        return sorted(n for n in os.listdir(self.there.work) if n not in ("src", "notes.txt"))

    def lose(self):
        """The slow link gone with what it still carried: the perl that holds
        each answer back (fake-ssh.sh) killed, its host then out of reach."""
        with open(self.t.path("down"), "w") as f:
            f.write("refused\n")
        rows = [l.split(None, 2) for l in subprocess.run(["ps", "-axo", "pid=,ppid=,comm="], stdout=subprocess.PIPE, text=True).stdout.splitlines()]
        parent = {int(p): int(up) for p, up, _ in rows}
        held = {int(up): int(p) for p, up, name in rows if os.path.basename(name).startswith("perl")}
        for at in self.there.pids():
            while at > 1 and at not in held:
                at = parent.get(at, 0)
            if at > 1:
                os.kill(held.pop(at), signal.SIGKILL)
        return self("remotelost;remotewait;frame")

    def end(self):
        for p in (self.there.work, self.path):
            if os.path.exists(p):
                os.chmod(p, 0o755 if p == self.there.work else 0o644)
        self.b.close()
        self.there.end()


def each(t, fn):
    """Against the agent as it is, and one from before it looked for itself."""
    for name, env in (("", None), ("an older agent: ", OLD)):
        n = Note(t, env)
        try:
            fn(n, name)
        finally:
            n.end()


def test_saved(t):
    def go(n, of):
        t.check(of + "nothing else there: saved, nothing asked", (n.box("text:X;" + SAVE), read(n.path), n.text()), ("", "Xhello\nworld\n", ("Xhello/world", False)))
        t.check(of + "again, and twice at once", (n.box("text:Y;save;text:Z;" + SAVE), read(n.path), n.text()), ("", "XYZhello\nworld\n", ("XYZhello/world", False)))
        # A file with another name there (a hard link) is written where it is.
        os.link(n.path, os.path.join(n.there.work, "also.txt"))
        t.check(of + "one with two names", (n.box("text:W;" + SAVE), read(n.path), read(os.path.join(n.there.work, "also.txt"))), ("", "XYZWhello\nworld\n", "XYZWhello\nworld\n"))
        t.check(of + "nothing left beside it", n.left(), ["also.txt"])
        os.remove(os.path.join(n.there.work, "also.txt"))

    each(t, go)


def test_deleted_there(t):
    def go(n, of):
        os.remove(n.path)
        t.check(of + "deleted there: asked, and not made again", (n.box("text:X;" + SAVE), os.path.exists(n.path)), (GONE, False))
        t.check(of + "Esc: the text stays here, not saved", (n.box("key:Escape;frame;finddump"), n.text(), os.path.exists(n.path)), ("", ("Xhello/world", True), False))
        t.check(of + "saved again: asked again", (n.box(SAVE), os.path.exists(n.path)), (GONE, False))
        t.check(of + "Leave it unsaved", (n.box("key:Down;key:Return;remotewait;frame;finddump"), n.text(), os.path.exists(n.path)), ("", ("Xhello/world", True), False))
        t.check(of + "Make it again there", (n.box(SAVE), n.box("key:Return;remotewait;frame;finddump"), read(n.path), n.text()), (GONE, "", "Xhello\nworld\n", ("Xhello/world", False)))
        t.check(of + "and saved as ever after that", (n.box("text:Y;" + SAVE), read(n.path)), ("", "XYhello\nworld\n"))
        # Its folder with it: nothing made there either.
        os.rename(n.there.work, n.there.work + "-away")
        try:
            t.check(of + "its folder gone", (n.box("text:Z;" + SAVE), os.path.exists(n.there.work)), (GONE, False))
            n("key:Escape;frame")
        finally:
            os.rename(n.there.work + "-away", n.there.work)

    each(t, go)


def test_come_back_or_come_new(t):
    # A file that was not there when its tab was opened, made by another
    # program since; and one that was deleted, and is there again.
    n = Note(t, text=None)
    try:
        n.theirs("another's\n")
        t.check("a new file, one there by now: asked", (n.box("text:mine;" + SAVE), read(n.path)), (MOVED, "another's\n"))
        t.check("compared with it", [l for l in n("key:Down;key:Return;remotewait;frame;lsptext") if "another" in l], ["@@ -1 +1 @@ / -another's / +mine"])
    finally:
        n.end()
    n = Note(t)
    try:
        os.remove(n.path)
        n.box("text:X;" + SAVE)
        n.theirs("back\n")
        t.check("deleted, then there again: its text is not written over", (n.box("key:Return;remotewait;frame;finddump"), read(n.path)[:1]), ("", "X"))
    finally:
        n.end()


def test_made_read_only(t):
    def go(n, of):
        os.chmod(n.path, 0o444)
        t.check(of + "made read-only there: asked", (n.box("text:X;" + SAVE), read(n.path)), (LOCKED, "hello\nworld\n"))
        t.check(of + "left: the text stays here", (n.box("key:Escape;frame;finddump"), n.text(), read(n.path)), ("", ("Xhello/world", True), "hello\nworld\n"))
        got = n.box(SAVE), n.box("key:Return;remotewait;frame;finddump"), read(n.path), oct(os.stat(n.path).st_mode & 0o777), n.text()
        t.check(of + "Save anyway: written, still read-only", got, (LOCKED, "", "Xhello\nworld\n", "0o444", ("Xhello/world", False)))
        n.theirs("theirs\n")
        os.chmod(n.path, 0o444)
        t.check(of + "changed there and read-only: the change is asked about first", (n.box("text:Y;" + SAVE), read(n.path)), (MOVED, "theirs\n"))
        n("key:Escape;frame")

    each(t, go)


def test_not_to_be_looked_at(t):
    if os.geteuid() == 0:
        return "root may look at anything"

    def go(n, of):
        # Its folder shut: no word of whether the file is there, which is not "deleted".
        os.chmod(n.there.work, 0)
        out = n("text:X;" + SAVE)
        os.chmod(n.there.work, 0o755)
        said = " ".join(l for l in out if l.startswith(("pick", "blit: ")))
        t.check(of + "its folder shut: not taken for deleted", ("no longer" in said, "cannot" in said or "Permission" in said, read(n.path)), (False, True, "hello\nworld\n"))
        t.check(of + "the text stays here", (n("key:Escape;frame"), n.text()), ([], ("Xhello/world", True)))
        t.check(of + "open again: saved", (n.box(SAVE), read(n.path), n.left()), ("", "Xhello\nworld\n", []))

    each(t, go)
    n = Note(t)
    try:
        os.chmod(n.path, 0o444)
        os.chmod(n.there.work, 0o555)
        t.check("one not to be written even so: that machine's sudo offered", n.box("text:X;" + SAVE), "pick [] (notes.txt cannot be written by this user on box) 2 : >Save with sudo Leave it unsaved")
        t.check("the text stays here", (n("key:Escape;frame"), n.text(), read(n.path)), ([], ("Xhello/world", True), "hello\nworld\n"))
    finally:
        n.end()


def test_changed_as_it_is_saved(t):
    # Changed once the save is on its way: the agent there finds it, with no
    # word more from here. Both texts kept: theirs there, this one here; and
    # saved over, theirs in the local history.
    t.env["BLIT_HISTORY_DIR"] = t.path("data")
    n = Note(t)
    try:
        for size, text in (("small", "world\n"), ("large, sent in parts", "world\n" * 200000)):
            n.theirs(text)
            n("reload;remotewait;frame;%s" % n.there.stall().make())
            n("text:X;save")
            n.theirs("theirs\n")
            t.check(size + ": asked, and not written over", (n.box("%s;remotewait;frame;finddump" % n.there.stall(False).make()), read(n.path), n.left()), (MOVED, "theirs\n", []))
            t.check(size + ": both kept", (n("key:Escape;frame"), n.text()[1], read(n.path)), ([], True, "theirs\n"))
            n("command:Revert to disk;remotewait;frame")
        n.theirs("theirs too\n")
        t.check("saved over, once asked", (n.box("key:Home;text:M;" + SAVE), n.box("key:Return;remotewait;frame;finddump"), read(n.path)), (MOVED, "", "Mtheirs\n"))
        n("frame")
        kept = {gzip.decompress(open(at, "rb").read()).decode() for at in glob.glob(t.path("data/history/*/*.gz"))}
        t.check("theirs is in the local history", "theirs too\n" in kept, True)
        n.theirs("Mtheirs\nmore\n")
        t.check("changed there to what is saved: no question", (n.box("%s;text:more;key:Return;%s" % (remote.DOCEND, SAVE)), n.text()), ("", ("Mtheirs/more", False)))
    finally:
        n.end()


def test_the_connection_gone(t):
    n = Note(t)
    back = "%s;command:Reconnect to the servers that dropped;remotewait;remotewait;frame;finddump" % n.there.back()
    try:
        n(n.there.drop().make() + ";text:X;save;remotewait;frame")
        t.check("saved while it is away: once it is back", (read(n.path), n.box(back), read(n.path), n.text()), ("hello\nworld\n", "", "Xhello\nworld\n", ("Xhello/world", False)))
        n(n.there.drop().make() + ";text:Y;save;remotewait;frame")
        os.remove(n.path)
        t.check("deleted there meanwhile: asked, and not made again", (n.box(back), os.path.exists(n.path), n.text()[1]), (GONE, False, True))
        t.check("and made again once that is the answer", (n.box("key:Return;remotewait;frame;finddump"), read(n.path)), ("", "XYhello\nworld\n"))
        n(n.there.drop().make() + ";text:Z;save;remotewait;frame")
        os.chmod(n.path, 0o444)
        t.check("made read-only meanwhile: asked", (n.box(back), read(n.path)), (LOCKED, "XYhello\nworld\n"))
        n("key:Escape;frame")
    finally:
        n.end()

    # Written there, and the connection gone before that was said: the same text
    # there when it is saved again is this save's own, not another program's.
    n = Note(t, {"BLIT_FAKE_SLOW": "1"})
    try:
        n("text:X;save")
        drive.wait_for(lambda: read(n.path) == "Xhello\nworld\n")
        t.check("its answer lost: not taken for saved", "saved there once it is back" in " ".join(n.lose()), True)
        t.check("saved again once it is back: no question", (n.box(back), n.text(), read(n.path)), ("", ("Xhello/world", False), "Xhello\nworld\n"))
    finally:
        n.end()


def test_its_tab_closed_or_blit_quit(t):
    n = Note(t)
    try:
        os.remove(n.path)
        out = n("text:X;answer:save;key:cmd+W;remotewait;frame;finddump")
        t.check("closed with Save, deleted there: asked", ([l.rstrip() for l in out if l.startswith("pick")][-1:], os.path.exists(n.path)), ([GONE], False))
        t.check("Esc: the tab stays", (n("key:Escape;frame"), n.text()), ([], ("Xhello/world", True)))
        n("answer:save;key:cmd+W;remotewait;frame")
        t.check("made again: closed", (n("key:Return;remotewait;frame;dump")[-1], read(n.path)), (">[untitled*]", "Xhello\nworld\n"))
    finally:
        n.end()

    n = Note(t)
    try:
        os.chmod(n.path, 0o444)
        t.check("quit with Save, read-only there: asked, and blit stays", (n.box("text:X;answer:save;quit;remotewait;frame;finddump"), n("alive")[-1]), (LOCKED, "running"))
        t.check("Save anyway: written, and out", (n("key:Return;remotewait;frame;alive")[-1], read(n.path)), ("quitting", "Xhello\nworld\n"))
    finally:
        n.end()

    # Closed without waiting: its tab comes back with the text, and no file is made.
    t.env["BLIT_SNAPSHOT_MS"] = "50"
    n = Note(t, {"BLIT_FAKE_SLOW": "0.3"})
    try:
        os.remove(n.path)
        out = n("text:N;save;key:cmd+W;key:Return;frame;remotewait;remotewait;frame;dump")
        t.check("closed without waiting: said, and its tab again", (out[-1], [l for l in out if "not saved" in l]),
                (">[notes.txt*]", ["blit: notes.txt was not saved: it is no longer on box. Its tab is opened again, with the text not saved"]))
        t.check("with its text, not saved", n.text(), ("Nhello/world", True))
        t.check("and nothing made there", os.path.exists(n.path), False)
    finally:
        n.end()


def test_saved_by_itself(t):
    init = t.write("autosave.lua", remote.INIT + "blit.opt.editor.autosave = 'pause'\nblit.opt.editor.autosave_ms = 150\n")
    wait = "frame;autosavewait;remotewait;frame;wait:50;finddump"
    for what, harm, word in (("deleted there", os.remove, "is no longer on box"), ("read-only there", lambda p: os.chmod(p, 0o444), "is read-only there")):
        n = Note(t, init=init)
        try:
            harm(n.path)
            out = n("text:X;" + wait)
            there = read(n.path) if os.path.exists(n.path) else None
            t.check(what + ": said, nothing asked and nothing written", ([l.startswith("pick") for l in out][-1], [word in l for l in out if l.startswith("blit: ")], there), (False, [True], None if harm is os.remove else "hello\nworld\n"))
            out = n("text:Y;" + wait)
            t.check(what + ": said once", [l for l in out if l.startswith("blit: ")], [])
            t.check(what + ": a save of one's own asks", n.box(SAVE), GONE if harm is os.remove else LOCKED)
            n("key:Escape;frame")
        finally:
            n.end()
