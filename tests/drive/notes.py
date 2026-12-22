"""Notes: the folder notes.folder names, read into an index in blit's cache
(notesdb.hpp) from the first "Find in notes…" on, and searched by words,
tag: and path: as they are typed, a row for each line found; one chosen
opens there; a note saved in blit, or written by another program while the
box is open, is found at once. The Notes window (`blit --notes`): the one
window from wherever it is opened, its session, what it leaves out, and the
notes made, linked, listed and captured. (The reading and the searching themselves:
tests/notemd_test.cpp and tests/notesdb_test.cpp.)
"""

import datetime
import os
import subprocess
import threading

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"

NOTES = {
    "Compilers.md": "---\ntags: [cs/pl]\n---\n# Compilers\n\nA parser turns tokens into a tree.\n",
    "math/Groups.md": "A group is a set. #math/algebra\n\nIts order divides.\n",
    "Inbox.md": "- [ ] Return the parser book\n",
}


def setup(t):
    d = t.path("My Notes")
    for name, text in NOTES.items():
        path = os.path.join(d, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write(text)
    t.init(INIT + 'blit.opt.notes.folder = "%s"\n' % d)
    return d


def said(out):
    return [l[len("notes "):] for l in out if l.startswith("notes ")]


def test_find(t):
    # The rows: each line found, its note before it; the box says how many
    # notes there are; the one chosen opens at its line and column.
    setup(t)
    find = "command:Find in notes…;noteswait;frame;"
    out = t.once(find + "text:tokens tree;noteswait;frame;finddump;key:Return;settle:5000;frame;tabsdump")
    t.check("the line, after its note", any("Compilers:6   A parser turns tokens into a tree." in l for l in out), True)
    t.check("how many there are", any("3 notes" in l for l in out), True)
    t.check("chosen: opened", "Compilers.md" in out[-1], True)
    out = t.once(find + "text:tag:math ;noteswait;frame;finddump")
    t.check("a tag, and those in it", any("math/Groups:1   A group is a set. #math/algebra" in l for l in out), True)
    t.check("(only those)", any("Compilers:" in l or "Inbox:" in l for l in out), False)
    out = t.once(find + "text:parser;noteswait;frame;finddump")
    t.check("the lines under each other", any("Inbox:1       - [ ]" in l and "Compilers:6   A parser" in l for l in out), True)
    out = t.once(find + "text:path:inbox parser;noteswait;frame;finddump")
    t.check("a path and a word", any("Inbox:1   - [ ] Return the parser book" in l for l in out) and not any("Compilers:" in l for l in out), True)


def test_kept_current(t):
    # A note changed and saved in blit; and one another program writes while
    # the box is open, its row coming by itself.
    d = setup(t)
    out = t.once("notesdump:start;noteswait;text:zebra ;save;noteswait;notesdump:find:zebra;notesdump:status", os.path.join(d, "Inbox.md"))
    t.check("saved: found", said(out)[-2:], ["Inbox:1", "3 notes"])
    out = t.once("notesdump:start;noteswait;notesdump:find:zebra")
    t.check("kept from one run to the next", said(out)[-1:], ["Inbox:1"])
    b = t.blit()
    b("command:Find in notes…;noteswait;text:quagga;noteswait;frame")
    with open(os.path.join(d, "New.md"), "w") as f:
        f.write("One\nA quagga.\n")
    came = drive.wait_for(lambda: any("New:2   A quagga." in l for l in b("noteswait;frame;finddump")))
    t.check("the row of a note just written", came, True)


def test_no_folder(t):
    # No such folder, or one that cannot be: said, nothing made, no box.
    t.init(INIT + 'blit.opt.notes.folder = "%s"\n' % t.path("none"))
    out = t.once("command:Find in notes…;frame;toastdump;notesdump:status")
    t.check("said", any("There is no notes folder " + t.path("none") in l for l in out), True)
    t.check("not made", os.path.exists(t.path("none")), False)
    t.check("no index", said(out)[-1:], ["no index"])
    t.init(INIT + 'blit.opt.notes.folder = "notes"\n')
    out = t.once("command:Find in notes…;frame;toastdump")
    t.check("a relative one", any("notes.folder: notes should be a whole path" in l for l in out), True)


# ---------------------------------------------------------------- the Notes window


def window(t, *args, **kw):
    """The Notes window: `blit --notes`, listening at the test's own socket."""
    t.env["BLIT_INSTANCE_SOCKET"] = t.path("s")
    return t.blit(args=["--notes", *args], **kw)


def handed_over(t, *args):
    """A `blit --notes ARGS` while the window is up: how it ended (0: the
    window has taken it, which it says before a window of its own is made)."""
    return subprocess.run([t.binary, "--offscreen", "800x600", "--shot", t.path("shot.bmp"), "--notes", *args], stdin=subprocess.DEVNULL, capture_output=True, text=True, env=t.env, cwd=t.dir, timeout=60)


def tabs(b):
    return b("settle:5000;frame;dump")[-1]


def read(*path):
    with open(os.path.join(*path)) as f:
        return f.read()


def test_window_from_three_places(t):
    # `blit --notes`, the command in a code window and the start screen all
    # come to the one window there is, with what they were to open.
    d = setup(t)
    b = window(t, d)
    t.check("its title", b("title")[-1], "untitled — Notes (%s)" % d)
    r = handed_over(t, d, os.path.join(d, "Compilers.md"))
    t.check("blit --notes again: handed over, and gone", (r.returncode, os.path.exists(t.path("shot.bmp"))), (0, False))
    t.check("its note opened in the window", "Compilers.md" in tabs(b), True)
    code = t.blit()
    code("command:Open today's note;settle:5000")
    day = datetime.date.today().isoformat() + ".md"
    t.check("a code window's: opened there too", (day in tabs(b), day in tabs(code)), (True, False))
    b("open:%s;frame" % os.path.join(d, "math/Groups.md"))
    start = t.blit()
    t.check("the start screen: the notes opened lately, the last first", start("frame;startdump")[-1].split("q:Quit")[1], " " + " ".join(":" + os.path.join(d, n) for n in ("math/Groups.md", "daily/" + day, "Compilers.md")))
    out = start("text:N;settle:5000;frame;startdump;toastdump")
    t.check("Notes there: no second window started", any("opens the Notes window" in l for l in out), False)
    b.close()


def test_not_open_yet(t):
    # With no Notes window up a code window starts one (a test's only says it
    # would), the folder made first; one that cannot be made is said.
    t.init(INIT + 'blit.opt.notes.folder = "%s"\n' % t.path("New Notes"))
    t.env["BLIT_INSTANCE_SOCKET"] = t.path("s")
    out = t.once("command:Open the notes;settle:5000")
    t.check("started", out[-1:], ["blit: opens the Notes window: " + t.path("New Notes")])
    t.check("its folder made", os.path.isdir(t.path("New Notes")), True)
    t.init(INIT + 'blit.opt.notes.folder = "%s"\n' % t.path("a/b"))
    out = t.once("command:Open the notes;settle:5000;toastdump")
    t.check("no folder to make it in: said", any("There is no notes folder %s, nor the folder it would be in" % t.path("a/b") in l for l in out), True)
    t.check("and nothing made", os.path.exists(t.path("a")), False)
    r = handed_over(t, t.path("a"))
    t.check("blit --notes of no folder", (r.returncode, "there is no folder " + t.path("a") in r.stderr), (1, True))


def test_session(t):
    # Closed, it comes back with its tabs; what it opened is not among the
    # code windows' recent files, nor its session theirs.
    d = setup(t)
    b = window(t, d)
    b("open:%s;open:%s;frame" % (os.path.join(d, "Compilers.md"), os.path.join(d, "math/Groups.md")))
    was = tabs(b)
    b("quit")
    b.close()
    b = window(t, d)
    t.check("its tabs are back", tabs(b), was)
    t.check("(both of them)", ("Compilers.md" in was, "Groups.md" in was), (True, True))
    b.close()
    code = t.blit(d)
    t.check("the folder in a code window: none of them", "Groups.md" in tabs(code), False)
    t.check("nor in its recent files", "Groups.md" in (read(t.path("recent")) if os.path.exists(t.path("recent")) else ""), False)


def test_left_out(t):
    # Building, debugging and boards are not there: tabs, buttons, commands.
    d = setup(t)
    b = window(t, d, size="1800x1400")
    allowed = lambda *names: [b("allows:" + n)[-1] for n in names]
    t.check("commands left out", allowed("Build the project", "Start or continue debugging", "Flash the board", "Show Profile", "Show or hide the Inspector", "Waves: pan left"), ["no"] * 6)
    t.check("and kept", allowed("Show Files", "Show Git", "Show Problems", "New note…", "Split below", "Save"), ["yes"] * 6)
    t.check("a tab it has not, by its key: said", any("The Notes window has no Debug tab" in l for l in b("command:Show Debug;frame;toastdump")), True)
    t.check("the toolbar: nothing to run", "task@" in b("frame;studiodump")[-1], False)
    t.check("the minimap: none", b("lua:blit.opt.editor.minimap = true;open:%s;frame;minimapdump" % os.path.join(d, "Compilers.md"))[-1], "none")
    top = b("leader:;leader:?")[-1]
    t.check("the menu's top keys", [k in top for k in ("n=new note…", "l=link to a note…", "d=today's note", "f=find in notes…", "a=open tasks…", "F=+file", "L=go to line…", "N=+notes")], [True] * 8)
    t.check("no groups for what is left out", [k in top for k in ("+debug", "+run / build", "+hardware", "+profile", "+waves")], [False] * 5)
    b.close()
    top = t.once("leader:;leader:?")[-1]
    t.check("a code window's: as they were, and the notes' group", [k in top for k in ("f=+file", "d=+debug", "l=go to line…", "N=+notes")], [True] * 4)


def test_new_note(t):
    d = setup(t)
    b = window(t, d)
    b("command:New note…;text:classes/COP 4020;key:Return;settle:5000;frame")
    t.check("made, under its name", read(d, "classes/COP 4020.md"), "# COP 4020\n\n")
    t.check("opened, the cursor under the heading", b("text:first line;save;settle;frame;tabsdump")[-1], "COP 4020.md")
    t.check("(typed there)", read(d, "classes/COP 4020.md"), "# COP 4020\n\nfirst line\n")
    b("command:New note…;text:compilers;key:Return;settle:5000;frame" if t.mac else "command:New note…;text:Compilers;key:Return;settle:5000;frame")
    t.check("one there already: left as it is", read(d, "Compilers.md"), NOTES["Compilers.md"])
    t.check("a name out of the folder: said", any("cannot start with a dot" in l for l in b("command:New note…;text:../out;key:Return;settle;frame;toastdump")), True)
    t.check("and not made", os.path.exists(t.path("out.md")), False)


def test_link(t):
    d = setup(t)
    note = os.path.join(d, "Inbox.md")
    b = window(t, d, note)
    box = "command:Insert a link to a note…;noteswait;settle:5000;frame;"
    b("key:End;" + box + "text:groups;key:Return;settle;save;settle")
    t.check("at the cursor", read(note).split("\n")[0], "- [ ] Return the parser book[[Groups]]")
    b("key:Home;key:shift+Right;key:shift+Right;" + box + "text:Compilers;key:Return;settle;save;settle")
    t.check("over what is selected, as its text", "[[Compilers|" in read(note), True)
    b("key:End;" + box + "text:To come;key:Return;settle;save;settle")
    t.check("a note to come", read(note).split("\n")[0].endswith("[[To come]]"), True)
    out = t.once("command:Insert a link to a note…;frame;toastdump", t.write("a.txt", "text\n"))
    t.check("in a file that is no note: said", any("A link to a note goes in a note" in l for l in out), True)


def test_tasks(t):
    d = setup(t)
    with open(os.path.join(d, "Todo.md"), "w") as f:
        f.write("- [x] Done\n- [ ] Old one due:2001-02-03\n- [ ] Far one due:2999-01-01\n")
    b = window(t, d)
    out = b("command:Show the open tasks in notes…;noteswait;settle:5000;frame;finddump")[-1]
    t.check("by due day, those of none last", [out.find(s) >= 0 for s in ("overdue 2001-02-03   Old one", "2999-01-01", "Return the parser book")] + [out.index("Old one") < out.index("Far one") < out.index("Return the parser")], [True] * 4)
    t.check("not those done", "Done" in out, False)
    b("key:Down;key:Return;settle:5000;frame")
    t.check("one chosen: its line", b("statusdump")[-1].startswith("Todo.md | Ln 3"), True)


def test_capture(t):
    # From a code window: the line the cursor is on, with a link back to it,
    # whether the Notes window is up, has Inbox.md open with changes, or not.
    d = setup(t)
    inbox = os.path.join(d, "Inbox.md")
    src = t.write("lab (1)/main.cpp", "int a;\n  int b = 0;\n")
    src = os.path.realpath(t.path("lab (1)/main.cpp"))
    code = t.blit(src)
    here = "- %s ([main.cpp:2](<" + src + "#L2>))\n"
    out = code("key:Down;command:Capture a note…;frame;finddump;key:Return;settle:5000;frame;toastdump")
    t.check("it starts with the line", any("int b = 0;" in l for l in out), True)
    t.check("said", any("Captured in Inbox.md" in l for l in out), True)
    t.check("at the end, with its link", read(inbox), NOTES["Inbox.md"] + here % "int b = 0;")
    b = window(t, d, inbox)
    t.env["BLIT_INSTANCE_SOCKET"] = t.path("s")
    b("text:mine ;frame")  # (a change not saved)
    code = t.blit(src)
    code("key:Down;command:Capture a note…;text:check this")
    asked = threading.Thread(target=lambda: code("key:Return;settle:20000"))
    asked.start()
    while asked.is_alive():
        b("wait:100")
    t.check("the Notes window has it open with changes: not written under them", read(inbox), NOTES["Inbox.md"] + here % "int b = 0;")
    b("save;settle")
    t.check("but put after them, saved with them", read(inbox), "mine " + NOTES["Inbox.md"] + here % "int b = 0;" + here % "check this")
    b.close()
    os.remove(inbox)
    code("command:Capture a note…;text:afresh;key:Return;settle:10000")
    t.check("no Inbox.md: made", read(inbox), "# Inbox\n\n" + here % "afresh")
