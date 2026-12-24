"""Notes: the folder notes.folder names, read into an index in blit's cache
(notesdb.hpp) from the first "Find in notes…" on, and searched by words,
tag: and path: as they are typed, a row for each line found; one chosen
opens there; a note saved in blit, or written by another program while the
box is open, is found at once. The Notes window (`blit --notes`): the one
window from wherever it is opened, its session, what it leaves out, and the
notes made (from templates, a day's), linked and captured, and their tasks
listed and ticked, those that repeat moved on to their next day, those that
need another left out until it is done; tasks placed on the time grid by keys
and the mouse, tasks and sections moved to other notes and to the archive. Links between notes: names completed
after [[, a link followed (its note made, if there is none), peeked at and
its uses listed, the Links and Tags tabs, and a note renamed with every link
to it. Notes and sections embedded in others and pictures, drawn in the
preview, and what is pasted and dropped into a note. (The reading, the
searching, the links' edits and the embeds themselves: tests/notemd_test.cpp,
tests/notesdb_test.cpp, tests/notelinks_test.cpp, tests/noteplan_test.cpp,
tests/noterefile_test.cpp and tests/noteembed_test.cpp.)
"""

import datetime
import os
import re
import struct
import subprocess
import threading
import zlib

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
    t.check("the menu's top keys", [k in top for k in ("n=new note…", "l=link to a note…", "d=today's note", "[=daily note before", "]=daily note after", "f=find in notes…", "a=open tasks…", "F=+file", "L=go to line…", "N=+notes")], [True] * 10)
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


def test_tasks_from_code(t):
    # A code window's: a list to choose from.
    d = setup(t)
    with open(os.path.join(d, "Todo.md"), "w") as f:
        f.write("- [x] Done\n- [ ] Old one due:2001-02-03\n- [ ] Far one due:2999-01-01 id:far\n- [ ] Not yet needs:far\n- [ ] Round id:r needs:r\n")
    b = t.blit()
    out = b("command:Show the open tasks in notes…;noteswait;settle:5000;frame;finddump")[-1]
    t.check("by due day, those of none last", [out.find(s) >= 0 for s in ("overdue 2001-02-03   Old one", "2999-01-01", "Return the parser book")] + [out.index("Old one") < out.index("Far one") < out.index("Return the parser")], [True] * 4)
    t.check("not those done, nor one that waits", ("Done" in out, "Not yet" in out), (False, False))
    t.check("a loop is said", "Round   (In a loop: r needs r)" in out, True)
    b("key:Down;key:Return;settle:5000;frame")
    t.check("one chosen: its line", b("statusdump")[-1].startswith("Todo.md | Ln 3"), True)


def test_tasks_tab(t):
    # The Notes window's Tasks tab: what is overdue first; one ticked there is
    # ticked in its note, and stays until the tab is shown again.
    d = setup(t)
    todo = os.path.join(d, "Todo.md")
    text = "# Todo\n\n- [x] Done\n- [ ] Far one due:2999-01-01\n- [ ] Old one due:2001-02-03\n"
    with open(todo, "w") as f:
        f.write(text)
    os.makedirs(os.path.join(d, "templates"))
    with open(os.path.join(d, "templates/daily.md"), "w") as f:
        f.write("- [ ] Plan the day\n")
    b = window(t, d)
    rows = lambda script="": said(b(script + "noteswait;frame;notesdump:tasks"))[-1]
    old, far, book = "Old one @Todo.md:5", "Far one @Todo.md:4", "Return the parser book @Inbox.md:1"
    t.check("overdue first, no due date last, no template's", rows("command:Show the open tasks in notes…;"), "Overdue 1 | >[ ] %s | Later 1 | [ ] %s | No due date 1 | [ ] %s" % (old, far, book))
    t.check("ticked: it stays, ticked", rows("key:Space;"), "Overdue 0 | >[x] %s | Later 1 | [ ] %s | No due date 1 | [ ] %s" % (old, far, book))
    t.check("in its note", read(todo), text.replace("[ ] Old", "[x] Old"))
    t.check("again: not done after all", (rows("key:Space;").split(" | ")[1], read(todo)), (">[ ] " + old, text))
    t.check("down, past the heading", rows("key:Down;").split(" | ")[3], ">[ ] " + far)
    rows("key:Space;")
    t.check("shown again: only those open", rows("command:Show Files;command:Show the open tasks in notes…;"), "Overdue 1 | [ ] %s | No due date 1 | >[ ] %s" % (old, book))
    t.check("d: those done too", rows("key:d;").count("[x]"), 2)
    rows("key:d;")
    info = subprocess.run([t.binary, "--offscreen", "1000x700", "--info"], env=t.env, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, timeout=60).stdout
    scale, cw, ch = (float(v) for v in re.search(r"at scale ([0-9.]+), cell ([0-9]+) x ([0-9]+) px", info).groups())
    x, _, y = drive.Layout(b("frame;layoutdump")).panel
    at = "%d,%d" % (x + 2.5 * cw / scale, y + 4.75 * ch / scale)  # (its first task's circle, under its heading, on the fifth row)
    t.check("a click on its circle ticks it", (rows("click:%s;" % at).split(" | ")[1], "[x] Old one" in read(todo)), (">[x] " + old, True))
    rows("click:%s;" % at)
    with open(os.path.join(d, "Inbox.md"), "a") as f:
        f.write("- [ ] Written elsewhere due:2001-01-01\n")
    t.check("a task another program writes comes by itself", drive.wait_for(lambda: "[ ] Written elsewhere @Inbox.md:2" in rows()), True)
    b("key:Home;key:Return;settle:5000;frame")
    t.check("Enter: the note, at its line", b("statusdump")[-1].startswith("Inbox.md | Ln 2"), True)


def test_tasks_not_saved(t):
    # A note with changes not saved: its tasks as they are in its tab, and
    # one ticked there, to be saved with them.
    d = setup(t)
    inbox = os.path.join(d, "Inbox.md")
    b = window(t, d, inbox)
    rows = lambda script="": said(b(script + "noteswait;frame;notesdump:tasks"))[-1]
    b("key:Return;key:Up;text:- [ ] Typed due:2001-01-01;frame")
    t.check("as typed", rows("command:Show the open tasks in notes…;"), "Overdue 1 | >[ ] Typed @Inbox.md:1 | No due date 1 | [ ] Return the parser book @Inbox.md:2")
    rows("key:End;key:Space;")
    t.check("ticked: the file not written under it", read(inbox), NOTES["Inbox.md"])
    b("key:Escape;save;settle")
    t.check("saved with the rest", read(inbox), "- [ ] Typed due:2001-01-01\n- [x] Return the parser book\n")


def test_tasks_repeat(t):
    # One that repeats, ticked: moved on in its note, and shown ticked where
    # it was until the tab is shown again; the same key puts it back.
    d = setup(t)
    todo, inbox = os.path.join(d, "Todo.md"), os.path.join(d, "Inbox.md")
    today = datetime.date.today()
    day = lambda n: (today + datetime.timedelta(days=n)).isoformat()
    text = "- [ ] Scales every:day due:%s streak:4\n- [ ] Water after:3days due:%s\n" % (day(0), day(-9))
    with open(todo, "w") as f:
        f.write(text)
    b = window(t, d)
    rows = lambda script="": said(b(script + "noteswait;frame;notesdump:tasks"))[-1]
    book = "No due date 1 | [ ] Return the parser book @Inbox.md:1"
    t.check("under their days, how the one chosen repeats", rows("command:Show the open tasks in notes…;"), "Overdue 1 | >[ ] Water @Todo.md:2 | Today 1 | [ ] Scales @Todo.md:1 | %s | (Repeats 3 days after it is done)" % book)
    ticked = rows("key:Space;")
    now = read(todo)
    if day(0) != datetime.date.today().isoformat():  # (not over midnight)
        return
    t.check("ticked where it was, with the day it comes back", ticked.split(" | ")[:2], ["Overdue 0", ">[x] Water @Todo.md:2 again " + day(3)])
    t.check("moved on in its note, from today", now, text.replace("due:" + day(-9), "due:%s done:%s" % (day(3), day(0))))
    t.check("the same key: as it was", (rows("key:Space;").split(" | ")[1], read(todo)), (">[ ] Water @Todo.md:2", text))
    out = b("key:Down;key:Space;noteswait;frame;toastdump")
    t.check("a habit: counted", read(todo).splitlines()[0], "- [ ] Scales every:day due:%s streak:5 done:%s" % (day(1), day(0)))
    t.check("and said", any("5 in a row" in l for l in out), True)
    t.check("shown again: on its next day", "Next 7 days 1 | [ ] Scales @Todo.md:1 |" in rows("command:Show Files;command:Show the open tasks in notes…;").replace(">", ""), True)

    # From the note itself, as one change; and in a tab not saved.
    b("open:%s;settle:5000;frame;lua:blit.set_cursor(1, 8);command:Tick the task on this line;frame" % inbox)
    t.check("an ordinary one ticked in its text", b("save;settle") is not None and read(inbox), "- [x] Return the parser book\n")
    b("open:%s;settle:5000;frame;lua:blit.set_cursor(2, 1);command:Tick the task on this line;frame;save;settle" % todo)
    t.check("one that repeats, moved on", read(todo).splitlines()[1], "- [ ] Water after:3days due:%s done:%s" % (day(3), day(0)))
    b("command:Undo;save;settle")
    t.check("undone in one step", read(todo).splitlines()[1], text.splitlines()[1])


def test_tasks_wait(t):
    # One that needs another is not listed until that one is done; a loop is
    # said; efforts are added up by when tasks are due, by day and by note.
    d = setup(t)
    with open(os.path.join(d, "Compilers.md"), "w") as f:
        f.write("- [ ] Write the lexer id:lexer effort:2h due:2999-01-01\n- [ ] Write the parser needs:lexer effort:1h30m\n")
    with open(os.path.join(d, "Lab.md"), "w") as f:
        f.write("- [ ] Wire it id:wire needs:test\n- [ ] Test it id:test needs:wire\n- [ ] Report needs:reprot effort:45m due:2999-01-01\n")
    b = window(t, d)
    rows = lambda script="": said(b(script + "noteswait;frame;notesdump:tasks"))[-1]
    lexer, parser, book, report = "[ ] Write the lexer @Compilers.md:1", "[ ] Write the parser @Compilers.md:2", "[ ] Return the parser book @Inbox.md:1", "[ ] Report @Lab.md:3"
    loop = "In a loop 2 | >[ ] Wire it @Lab.md:1 | [ ] Test it @Lab.md:2"
    said_loop = "(In a loop: wire needs test needs wire)"
    t.check("a loop first, and said; what waits not there", rows("command:Show the open tasks in notes…;"), " | ".join([loop, "Later 2 2h 45m", lexer, report, "No due date 1", book, said_loop]))
    t.check("an id no task has: said", rows("key:Down;key:Down;key:Down;").endswith("(No task has id:reprot)"), True)
    t.check("w: those that wait too", rows("key:Home;key:w;"), " | ".join([loop, "Later 2 2h 45m", lexer, report, "No due date 1", book, "Waiting 1 1h 30m", parser, said_loop]))
    t.check("h: a heading a day", "Tue Jan 1 2999 2 2h 45m | " + lexer in rows("key:h;"), True)
    t.check("h: a heading a note", rows("key:h;"), " | ".join([loop, "Compilers 2 3h 30m", lexer, parser, "Inbox 1", book, "Lab 1 45m", report, said_loop]))
    t.check("done: what waited for it is there", rows("key:w;key:h;key:Down;key:Down;key:Space;"), " | ".join([loop.replace(">", ""), "Later 1 45m", ">" + lexer.replace("[ ]", "[x]"), report, "No due date 2 1h 30m", parser, book]))


def test_time_grid(t):
    # The tasks on a grid of days and hours: placed, moved, made longer and
    # ticked by keys, each a change to the note that one undo takes back.
    d = setup(t)
    todo = os.path.join(d, "Todo.md")
    today = datetime.date.today()
    monday = today - datetime.timedelta(days=today.weekday())
    day = lambda n: (monday + datetime.timedelta(days=n)).isoformat()
    text = "- [ ] Read at:%sT14:00 effort:1h30m due:%s\n- [ ] Call at:%sT14:30\n- [ ] Pack due:%s\n- [ ] Write effort:45m\n" % (day(7), day(9), day(7), day(8))
    with open(todo, "w") as f:
        f.write(text)
    b = window(t, d, size="1700x1000")
    plan = lambda script="": [l[len("plan "):] for l in b(script + "settle;remotewait;noteswait;frame;plandump") if l.startswith("plan ")][-1]
    b("command:Show the tasks on a time grid;settle;frame;noteswait;frame")
    if today != datetime.date.today():  # (not over midnight)
        return
    t.check("this week: nothing in it, what has no day beside it", plan(), "%s 7 | to plan: Return the parser book @Inbox; Write @Todo;" % day(0))
    week = plan("key:];key:Home;")
    t.check("the week after: two at once side by side, one of no time", sorted(week.replace(">", "").split(" | ")[1:4]), ["Mon 14:00 to 15:30 1/2 Read @Todo", "Mon 14:30 to 15:00 2/2 Call @Todo", "Tue Pack @Todo"])
    line = lambda n: read(todo).splitlines()[n]
    b("key:v;key:v;")  # (a day and back: the same week)
    t.check("and back to it from a day", plan().startswith(day(7) + " 7"), True)
    now = plan("key:End;key:Home;" + "key:Up;" * 4)
    t.check("the first of the day is chosen", ">Read" in now, True)
    plan("key:shift+Down;")
    t.check("a quarter of an hour later", line(0), "- [ ] Read at:%sT14:15 effort:1h30m due:%s" % (day(7), day(9)))
    plan("key:shift+Right;key:shift+Right;")
    t.check("two days on, the day it is due: only the time is written", line(0), "- [ ] Read at:14:15 effort:1h30m due:%s" % day(9))
    plan("key:+;")
    t.check("longer", line(0), "- [ ] Read at:14:15 effort:1h45m due:%s" % day(9))
    plan("key:u;key:u;key:u;")
    t.check("one undo each", line(0), "- [ ] Read at:%sT14:15 effort:1h30m due:%s" % (day(7), day(9)))
    plan("key:u;")
    t.check("as it was", read(todo), text)
    out = b("key:u;frame;toastdump")
    t.check("no further back than what was done here", (read(todo), any("left to undo" in l for l in out)), (text, True))
    now = plan("key:Tab;key:Down;")
    t.check("the list has the keys", ">Write" in now, True)
    now = plan("key:shift+Left;")
    t.check("placed on the day chosen, in its first free time", ("Mon 09:00 to 09:45 >Write" in now, line(3)), (True, "- [ ] Write effort:45m at:%sT09:00" % day(7)))
    now = plan("key:Space;")
    t.check("ticked", (line(3), "[x] Write" in now), ("- [x] Write effort:45m at:%sT09:00" % day(7), True))
    t.check("d: those done hidden", "Write" in plan("key:d;"), False)
    plan("key:d;key:u;")
    t.check("the tick undone", line(3).startswith("- [ ] Write"), True)
    b("key:Return;settle:5000;frame")
    t.check("Enter: its note", "Todo.md" in b("statusdump")[-1], True)
    b.close()


def test_time_grid_mouse(t):
    # The same by the mouse, in a note open with changes not saved: dragged
    # to another time, longer by its lower edge, off the grid and onto it.
    d = setup(t)
    todo = os.path.join(d, "Todo.md")
    today = datetime.date.today()
    monday = today - datetime.timedelta(days=today.weekday())
    day = lambda n: (monday + datetime.timedelta(days=n)).isoformat()
    text = "- [ ] Read at:%sT14:00 effort:1h\n- [ ] Write effort:45m\n" % day(7)
    with open(todo, "w") as f:
        f.write(text)
    b = window(t, d, todo, size="2800x1400")
    at = lambda what: [l[len("plan "):] for l in b("frame;plandump:" + what) if l.startswith("plan ")][-1]
    b("command:Show the tasks on a time grid;settle;frame;noteswait;frame;key:];settle;noteswait;frame")
    if today != datetime.date.today():
        return
    line = lambda n: read(todo).splitlines()[n]
    wait = "settle;remotewait;noteswait;frame"

    def drag(what, to):
        b("click:%s;drag:%s;drag:%s;frame" % (at(what), at(to), at(to)))
        b("release;" + wait)

    drag("task:Read", "at:2,14:00")
    moved = line(0)
    t.check("dragged two days on, held where it was taken", re.fullmatch(r"- \[ \] Read at:%sT1[34]:\d\d effort:1h" % day(9), moved) is not None or moved, True)
    drag("end:Read", "at:2,17:00")
    start = int(moved.split("T")[1][:2]) * 60 + int(moved.split("T")[1][3:5])
    long = 17 * 60 - start
    t.check("its lower edge: longer", line(0).split("effort:")[1], ("%dh" % (long // 60) if long // 60 else "") + ("%dm" % (long % 60) if long % 60 else ""))
    drag("task:Write", "at:4,10:00")
    t.check("from the list onto a day", line(1).startswith("- [ ] Write effort:45m at:%sT" % day(11)), True)
    drag("task:Write", "list")
    t.check("and back: no day", line(1), "- [ ] Write effort:45m")
    drag("task:Read", "at:1,-")
    t.check("over the hours: a day and no time", " at:%s " % day(8) in line(0), True)
    b("click:%s;release;%s" % (at("tick:Read"), wait))
    t.check("its circle ticks it", line(0).startswith("- [x] Read"), True)
    b("click:%s;drag:%s;frame;key:Escape;release;%s" % (at("task:Write"), at("at:3,12:00"), wait))
    t.check("Escape: left where it was", line(1), "- [ ] Write effort:45m")
    b("key:u;" + wait)
    t.check("one undo", line(0).startswith("- [ ] Read"), True)
    b("open:%s;settle:5000;frame;key:cmd+End;text:mine;frame" % todo)
    b("command:Show the tasks on a time grid;settle;noteswait;frame;key:t;key:];%s" % wait)
    was = read(todo)
    drag("task:Write", "at:0,10:00")
    t.check("a note not saved: changed in its tab", read(todo), was)
    b("open:%s;settle:5000;frame;save;settle" % todo)
    t.check("and saved with the rest", (" at:%sT" % day(7) in line(1), read(todo).splitlines()[-1] == "mine"), (True, True))
    b.close()


REFILE = {
    "Inbox.md": "# Inbox\n\n- [ ] Read [[Groups]] id:read effort:1h\n  - see [the rings](math/Rings.md)\n- [ ] Other\n",
    "Compilers.md": "# Compilers\n\nTop.\n\n## Parsing\n\nTokens, see [r](math/Rings.md).\n\n### LR\n\nTables.\n\n## Codegen\n\n- [ ] Emit\n",
    "math/Groups.md": "# Groups\n\n[[Compilers#Parsing]] and [[Compilers#LR|LR]], [[Compilers]]\n",
    "math/Rings.md": "# Rings\n\n## Ideals\n",
}


def test_refile(t):
    # A task and a section moved to another note and to the archive, with
    # what they link to and the links to them; each undone as one, and what
    # is archived still found.
    d = t.path("My Notes")
    for name, text in REFILE.items():
        os.makedirs(os.path.dirname(os.path.join(d, name)), exist_ok=True)
        with open(os.path.join(d, name), "w") as f:
            f.write(text)
    t.init(INIT + 'blit.opt.notes.folder = "%s"\n' % d)
    inbox, comp, rings, archive = (os.path.join(d, n) for n in ("Inbox.md", "Compilers.md", "math/Rings.md", "archive/Compilers archive.md"))
    whole = lambda: {n: read(d, n) for n in REFILE}
    wait = "noteswait;settle:20000;noteswait;frame"
    undo = "command:Undo the last change to files;remotewait;settle;noteswait;frame"
    b = window(t, d, inbox, size="1600x1000")
    b("notesdump:start;noteswait;frame")

    # The task at the cursor, under a heading of another note.
    b("lua:blit.set_cursor(3, 3);command:Move the task or section to another note…;noteswait;frame;text:Rings;frame;key:Return;settle;frame;text:Ideals;frame;key:Return;" + wait)
    t.check("gone from its note, with the lines under it", read(inbox), "# Inbox\n\n- [ ] Other\n")
    now = read(rings)
    t.check("under the heading, its links as they were meant", ("## Ideals\n\n- [ ] Read [[Groups]] id:read effort:1h\n  - see " in now, "(math/Rings.md)" in now or "(Rings.md)" in now), (True, True))
    b(undo)
    t.check("one undo: both notes", whole(), REFILE)

    # A section, to a note made for it.
    b("open:%s;settle:5000;frame;lua:blit.set_cursor(7, 1);command:Move the task or section to another note…;noteswait;frame;text:classes/Parsers;frame;key:Return;" % comp + wait)
    made = os.path.join(d, "classes/Parsers.md")
    t.check("a new note, with it", (read(made).startswith("# Parsers\n"), "Tables.\n" in read(made)), (True, True))
    t.check("the links to it and to what is in it follow", read(d, "math/Groups.md"), "# Groups\n\n[[Parsers#Parsing]] and [[Parsers#LR|LR]], [[Compilers]]\n")
    t.check("the rest stays", read(comp), "# Compilers\n\nTop.\n\n## Codegen\n\n- [ ] Emit\n")
    b(undo)
    t.check("one undo: the note made is gone, the rest as it was", (os.path.exists(made), whole()), (False, REFILE))

    # Archived: out of the lists, and still found.
    b("open:%s;settle:5000;frame;lua:blit.set_cursor(15, 1);command:Archive the task or section;" % comp + wait)
    t.check("in the archive's note", ("- [ ] Emit" in read(archive), "Emit" in read(comp)), (True, False))
    rows = lambda script="": said(b(script + "noteswait;frame;notesdump:tasks"))[-1]
    t.check("not among the tasks", "Emit" in rows("command:Show the open tasks in notes…;"), False)
    t.check("d: there with those done", "[ ] Emit @archive/Compilers archive.md" in rows("key:d;"), True)
    rows("key:d;")
    out = b("command:Find in notes…;noteswait;frame;text:Emit path:archive;noteswait;frame;finddump;key:Escape;frame")
    t.check("found", any("Compilers archive" in l and "Emit" in l for l in out), True)
    b("command:Show the open tasks in notes…;noteswait;frame")
    b(undo)
    t.check("one undo", (os.path.exists(archive), whole()), (False, REFILE))

    # From the Tasks tab, by its keys.
    rows("command:Show the open tasks in notes…;key:Home;")
    chosen = re.search(r">\[ \] (\w+)", rows()).group(1)
    b("key:a;" + wait)
    t.check("a: the one chosen is archived", any(chosen in read(d, "archive", n) for n in os.listdir(os.path.join(d, "archive"))), True)
    t.check("and out of the list", chosen in rows(), False)
    b(undo)
    t.check("and back", whole(), REFILE)
    b.close()


def test_daily(t):
    # A day's note, from its template; the one before and after, days with
    # none passed over; after the last, the next day's made.
    d = setup(t)
    today = datetime.date.today()
    name = lambda days: (today + datetime.timedelta(days=days)).isoformat()
    os.makedirs(os.path.join(d, "templates"))
    os.makedirs(os.path.join(d, "daily"))
    with open(os.path.join(d, "templates/daily.md"), "w") as f:
        f.write("# {{date}}\n\n- [ ] {{cursor}}\n\n{{title}} is a {{weekday}}\n")
    with open(os.path.join(d, "daily/%s.md" % name(-4)), "w") as f:
        f.write("Four days ago\n")
    b = window(t, d)
    front = lambda script: b(script + ";settle:5000;frame;statusdump")[-1].split(" | ")[0].removeprefix("daily/")
    front("command:Open today's note")
    b("text:plan;save;settle")
    if name(0) == datetime.date.today().isoformat():  # (not over midnight)
        t.check("today's, filled in, the cursor where it says", read(d, "daily/%s.md" % name(0)), "# %s\n\n- [ ] plan\n\n%s is a %s\n" % (name(0), name(0), today.strftime("%A")))
        t.check("before it: the last there is", front("command:Open the daily note before"), name(-4) + ".md")
        t.check("before that: none, said", any("There is no daily note before " + name(-4) in l for l in b("command:Open the daily note before;settle;frame;toastdump")), True)
        t.check("after it: today's", front("command:Open the daily note after"), name(0) + ".md")
        t.check("after today: tomorrow's, made", front("command:Open the daily note after"), name(1) + ".md")
        t.check("for its day", read(d, "daily/%s.md" % name(1)).split("\n")[0], "# " + name(1))


def test_templates(t):
    d = setup(t)
    b = window(t, d)
    t.check("none yet: said", any("There are no templates yet" in l for l in b("command:New note from a template…;settle;frame;toastdump")), True)
    os.makedirs(os.path.join(d, "templates"))
    with open(os.path.join(d, "templates/note.md"), "w") as f:
        f.write("---\ndate: {{date}}\n---\n# {{title}}\n\n{{cursor}}\n\nSee also\n")
    with open(os.path.join(d, "templates/Reading.md"), "w") as f:
        f.write("# Reading: {{title}}\n")
    b("command:New note…;text:classes/Parsing;key:Return;settle:5000;frame;text:here;save;settle")
    lines = read(d, "classes/Parsing.md").split("\n")
    t.check("New note: the template note's", (lines[1][:8], lines[3:]), ("date: 20", ["# Parsing", "", "here", "", "See also", ""]))
    b("command:New note from a template…;settle;frame;text:read;key:Return;settle;frame;text:SICP;key:Return;settle:5000;frame")
    t.check("another, chosen", read(d, "SICP.md"), "# Reading: SICP\n")
    b("open:%s;settle:5000;frame;text:[[To come]];key:Left;key:Left;key:Left;command:Follow the link to a note;noteswait;settle:5000;frame;text:there;save;settle" % os.path.join(d, "Compilers.md"))
    t.check("a note a followed link makes: the template note's too", read(d, "To come.md").split("\n")[3:6], ["# To come", "", "there"])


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


# ---------------------------------------------------------------- links between notes

LINKED = {
    "Compilers.md": "---\naliases: [COP 4020]\ntags: [cs/pl]\n---\n# Compilers\n\n## Parsing\n\nSee [[Groups]].\n",
    "math/Groups.md": "# Groups\n\nUsed by [[Compilers#Parsing|the class]] and [it](../Compilers.md).\n",
    "Inbox.md": "- [[Nobody yet]]\n- read on compilers\n",
    "math/Rings.md": "# Rings\n\n#math/algebra\n",
}


def linked(t):
    d = t.path("My Notes")
    for name, text in LINKED.items():
        os.makedirs(os.path.dirname(os.path.join(d, name)), exist_ok=True)
        with open(os.path.join(d, name), "w") as f:
            f.write(text)
    t.init(INIT + 'blit.opt.notes.folder = "%s"\n' % d)
    return d


def test_link_completed(t):
    # [[ lists the notes, the last changed first; typed on, those that match,
    # by their other names too; what is taken has its ]].
    d = linked(t)
    note = os.path.join(d, "Inbox.md")
    b = window(t, d, note)
    b("notesdump:start;noteswait")
    out = b("text:[;text:[;noteswait;compwait:Rings;compdump")[-1]
    t.check("every name", [n in out for n in ("Compilers", "Groups", "Inbox", "Rings")], [True] * 4)
    out = b("text:c;text:o;text:p;text: ;text:4;frame;compdump")[-1]
    t.check("another name, a space in it", ("COP 4020" in out, "Rings" in out), (True, False))
    b("key:Return;save;settle")
    t.check("taken: its note, and that name shown", read(note).split("\n")[0], "[[Compilers|COP 4020]]- [[Nobody yet]]")
    b("key:Home;text:[;text:[;text:gro;compwait:Groups;key:Return;text: ;save;settle;frame")
    t.check("a name", read(note).split("\n")[0], "[[Groups]] [[Compilers|COP 4020]]- [[Nobody yet]]")
    out = b("key:Left;key:Left;key:Left;key:Backspace;key:Backspace;text:p;compwait:Groups;compdump;key:Return;save;settle;frame")
    t.check("changed inside its ]]", read(note).split("\n")[0], "[[Groups]] [[Compilers|COP 4020]]- [[Nobody yet]]")
    out = b("key:End;text:[;text:[;text:zzzz;frame;compdump")[-1]
    t.check("no such note: no list", "zzzz" in out or "Groups" in out, False)
    out = t.once("notesdump:start;noteswait;text:[;text:[;noteswait;frame;compdump", t.write("a.md", "\n"))[-1]
    t.check("a file that is no note: none", "Groups" in out, False)


def test_link_followed(t):
    # Followed by each of its keys, to its note, a heading there, or a note
    # made for it; peeked at in a box.
    d = linked(t)
    groups = os.path.join(d, "math/Groups.md")
    b = window(t, d, groups)
    at = "open:%s;frame;lua:blit.set_cursor(3, 14);" % groups
    for how in ("command:Follow the link to a note", "key:F12", "leader:Ng"):
        out = b(at + how + ";noteswait;settle:5000;frame;statusdump")[-1]
        t.check("%s: its note, at the heading" % how, "Compilers.md" in out and "Ln 7" in out, True)
    out = b(at + "lua:blit.set_cursor(3, 50);command:Follow the link to a note;noteswait;settle:5000;frame;statusdump")[-1]
    t.check("a Markdown link", "Compilers.md" in out and "Ln 1," in out, True)
    out = b(at + "command:Peek at the linked note;noteswait;settle:5000;frame;peekdump")[-1]
    t.check("peeked at, where one is", "Compilers.md:7" in out, True)
    b("key:Escape;frame")
    out = b(at + "lua:blit.set_cursor(1, 1);command:Follow the link to a note;frame;toastdump")
    t.check("no link there: said", any("There is no link under the cursor" in l for l in out), True)
    inbox = os.path.join(d, "Inbox.md")
    b("open:%s;frame;lua:blit.set_cursor(1, 6);command:Peek at the linked note;noteswait;settle:5000" % inbox)
    t.check("a peek makes nothing", os.path.exists(os.path.join(d, "Nobody yet.md")), False)
    b("command:Follow the link to a note;noteswait;settle:5000;frame;text:new;save;settle")
    t.check("no such note: made, and gone to", read(d, "Nobody yet.md"), "# Nobody yet\n\nnew\n")
    out = t.once("command:Follow the link to a note;frame;toastdump", t.write("a.txt", "[[Groups]]\n"))
    t.check("in a file that is no note: said", any("Links are followed in a note" in l for l in out), True)


def test_links_tab(t):
    # The outline, what links here and what only mentions it; a mention made a link.
    d = linked(t)
    b = window(t, d, os.path.join(d, "Compilers.md"), size="1600x1000")
    show = "command:Show the links to this note;frame;noteswait;frame;"
    rows = b(show + "notesdump:links")[-1]
    t.check("its three parts", rows, "notes Outline 2 | Compilers |   Parsing | Links here 1 | math/Groups |   Used by [[Compilers#Parsing|the class]] and [it](../Compilers.md). | Mentioned, not linked 1 | Inbox |   - read on compilers")
    b("key:End;key:l;noteswait;settle:5000;frame")
    t.check("l: the mention is a link, as it was written", read(d, "Inbox.md"), "- [[Nobody yet]]\n- read on [[compilers]]\n")
    came = drive.wait_for(lambda: "Mentioned, not linked 0" in b("noteswait;frame;notesdump:links")[-1])
    t.check("and is listed as one", (came, "Links here 2" in b("notesdump:links")[-1]), (True, True))
    out = b("key:Home;key:Down;key:Down;key:Return;settle;frame;statusdump")[-1]
    t.check("a heading chosen: gone to", "Compilers.md" in out and "Ln 7" in out, True)
    rows = b("open:%s;frame;noteswait;frame;notesdump:links" % os.path.join(d, "math/Rings.md"))[-1]
    t.check("another note in front: its own", rows, "notes Outline 1 | Rings | Links here 0 | Mentioned, not linked 0")
    # In a code window: listed as places are.
    out = t.once("notesdump:start;noteswait;command:Show the links to this note;noteswait;settle:5000;frame;qfdump", os.path.join(d, "Compilers.md"))
    t.check("a code window: a list of places", any("Links to Compilers" in l for l in out), True)


def test_tags_tab(t):
    d = linked(t)
    b = window(t, d, os.path.join(d, "Compilers.md"), size="1600x1000")
    rows = b("command:Show the notes' tags;frame;noteswait;frame;notesdump:tags")[-1]
    t.check("every tag, and its notes", rows, "notes #cs 1 | #math 1")
    rows = b("key:Down;key:Right;key:Down;key:Right;notesdump:tags")[-1]
    t.check("opened, as a tree", rows, "notes #cs 1 | #math 1 |   algebra 1 |     math/Rings")
    out = b("key:Down;key:Return;settle:5000;frame;statusdump")[-1]
    t.check("a note chosen: where the tag is", "Rings.md" in out and "Ln 3" in out, True)
    out = t.once("notesdump:start;noteswait;command:Show the notes' tags;noteswait;frame;finddump;key:Return;settle:2000;noteswait;frame;finddump")
    t.check("a code window: chosen from a list, then found", (any("#math" in l for l in out), any("Compilers:3" in l for l in out)), (True, True))


def test_renamed(t):
    # A note with 50 links to it, in notes shut, open and open with changes:
    # renamed, none is broken; one undo has it all back.
    d = linked(t)
    for i in range(10):
        with open(os.path.join(d, "n%d.md" % i), "w") as f:
            f.write("[[Compilers]] [[compilers#Parsing|p]]\n[c](Compilers.md) ![[Compilers]] [[COP 4020]]\n")
    was = {n: read(d, n) for n in ["n%d.md" % i for i in range(10)] + list(LINKED)}
    b = window(t, d, os.path.join(d, "n1.md"))
    b("key:End;text: mine;open:%s;frame" % os.path.join(d, "Compilers.md"))
    b("command:Rename or move this note…;key:cmd+A;text:classes/PL one;key:Return;noteswait;settle:20000;frame")
    t.check("moved", (os.path.exists(os.path.join(d, "Compilers.md")), os.path.exists(os.path.join(d, "classes/PL one.md"))), (False, True))
    now = "[[PL one]] [[PL one#Parsing|p]]\n[c](classes/PL%20one.md) ![[PL one]] [[COP 4020]]\n"
    t.check("every link to it follows", [read(d, "n%d.md" % i) for i in range(10) if i != 1], [now] * 9)
    t.check("in the one open with changes too", b("open:%s;frame;lsptext" % os.path.join(d, "n1.md"))[-1].startswith("[[PL one]] [[PL one#Parsing|p]] mine / [c](classes/PL%20one.md)"), True)
    t.check("and those in its folder", read(d, "math/Groups.md"), "# Groups\n\nUsed by [[PL one#Parsing|the class]] and [it](../classes/PL%20one.md).\n")
    b("command:Undo the last change to files;remotewait;settle;noteswait;frame")
    t.check("one undo: the note and every link", {n: read(d, n) for n in was if n != "n1.md"}, {n: x for n, x in was.items() if n != "n1.md"})
    b.close()


def test_moved_folder(t):
    # A folder moved in blit's file tree: links by path into it follow, and
    # those of its notes out of it.
    d = linked(t)
    b = window(t, d, os.path.join(d, "Inbox.md"))
    with open(os.path.join(d, "By path.md"), "w") as f:
        f.write("[[math/Groups]] [r](math/Rings.md)\n")
    b("notesdump:start;noteswait")
    b("key:cmd+shift+E;panel;text:math;key:F2;key:cmd+A;text:algebra;key:Return;treewait;settle;noteswait;settle:5000;noteswait;frame")
    t.check("links into it", read(d, "By path.md"), "[[algebra/Groups]] [r](algebra/Rings.md)\n")
    t.check("and out of it, as they were right", read(d, "algebra/Groups.md"), LINKED["math/Groups.md"])


# ---------------------------------------------------------------- pictures and embeds

SHOW = "frame;mdpreview;frame;mdwait;mddump"
GIF = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "images", "anim.gif")


def pictured(out):
    """The pictures of a preview's dump: each one's name and its columns."""
    return [(m.group(1).split("/")[-1], int(m.group(2))) for l in out for m in re.finditer(r"picture: (\S+) (\d+)x\d+", l)]


def test_embeds(t):
    # Another note, a section, a note that embeds this one: drawn in the
    # preview; as the other is typed in, before it is saved; its links gone to.
    d = linked(t)
    note = os.path.join(d, "Inbox.md")
    write = lambda name, text: open(os.path.join(d, name), "w").write(text)
    write("Inbox.md", "Mine\n\n![[Rings]] ends\n\n![[Compilers#Parsing]]\n\n![[Loop]]\n\n![[Nobody]]\n")
    write("Loop.md", "round ![[Inbox]]\n")
    b = window(t, d, note, size="1600x1000")
    out = b(SHOW)
    text = " / ".join(l.strip() for l in out if l.strip()).replace("▏ itself", "itself").replace(" / itself", " itself").replace(" / note)", " note)")
    t.check("a note, in its frame", "▏ Rings / ▏ / ▏ #math/algebra" in text and "ends" in text, True)
    t.check("a section", "▏ Compilers › Parsing / ▏ / ▏ See Groups." in text, True)
    t.check("one that embeds this one ends", "round Inbox (it embeds itself)" in text, True)
    t.check("one there is not", "Nobody (there is no such note)" in text, True)
    b("open:%s;frame;key:cmd+A;text:typed only;frame;open:%s;frame" % (os.path.join(d, "math/Rings.md"), note))
    t.check("what is typed there, not saved", any("▏ typed only" in l for l in b("mdwait;mddump")), True)
    out = b("mdclick:note:Compilers.md#Parsing;noteswait;settle:5000;frame;statusdump")[-1]
    t.check("its name clicked: gone to", "Compilers.md" in out and "Ln 7" in out, True)
    write("math/Groups.md", "Written by another program.\n")
    b("open:%s;frame;key:cmd+A;text:![[Groups]];" % note + SHOW)
    write("math/Groups.md", "Written again.\n")
    came = drive.wait_for(lambda: any("Written again." in l for l in b("noteswait;frame;mdwait;mddump")))
    t.check("changed by another program: followed", came, True)
    b.close()


def test_pictures_put(t):
    # A picture pasted and one dropped are kept in attachments, and drawn
    # where they were put, a GIF's frames too; a PDF is a link; the note
    # moved, they are all still there.
    d = linked(t)
    note = os.path.join(d, "math/Rings.md")
    with open(note, "w") as f:
        f.write("One two\n\nLast\n")
    b = window(t, d, note, size="1600x1000")
    b("dropfile:%s|1|4;docwait;frame;" % GIF + "key:Down;" * 5 + "clippicture:%s;key:cmd+V;docwait;frame;save;settle" % PNG(t))
    t.check("where they were put", read(note), "One![[anim.gif]] two\n\nLast\n![[Rings-1.png]]\n")
    t.check("kept in attachments", sorted(os.listdir(os.path.join(d, "attachments"))), ["Rings-1.png", "anim.gif"])
    out = b(SHOW)
    t.check("both drawn", [n for n, _ in pictured(out)], ["anim.gif", "Rings-1.png"])
    t.check("the sentence round one", [l.strip() for l in out if l.strip() in ("One", "two")], ["One", "two"])
    drew = re.search(r"(\d+) frames drawn", " ".join(b("imageframes:1200")))
    t.check("the GIF moves (about 9 frames in 1.2 s)", int(drew.group(1)) >= 3 if drew else "none", True)
    paper = t.write("from/a paper.pdf", "%PDF-1.4\n")
    b("open:%s;frame;dropfile:%s|3|5;docwait;dropfile:%s|3|1;docwait;frame;save;settle" % (note, paper, os.path.join(d, "Compilers.md")))
    t.check("a PDF and a note: links", read(note).split("\n")[2], "[[Compilers]]Last[a paper.pdf](%s)" % paper.replace(" ", "%20"))
    with open(os.path.join(d, "math/here.png"), "wb") as f, open(PNG(t), "rb") as g:
        f.write(g.read())
    b("frame;key:cmd+A;text:![[here.png|40]] ![[Rings-1.png|400]];save;settle;frame")
    wide = pictured(b("mdwait;mddump"))
    t.check("as wide as they say", (len(wide), wide[1][1] > 3 * wide[0][1]) if len(wide) == 2 else wide, (2, True))
    b("noteswait;command:Rename or move this note…;key:cmd+A;text:classes/deep/Rings;key:Return;noteswait;settle:20000;frame")
    moved = os.path.join(d, "classes/deep/Rings.md")
    t.check("moved: the one that was beside it by its path", read(moved), "![[math/here.png|40]] ![[Rings-1.png|400]]\n")
    t.check("and both drawn", [n for n, _ in pictured(b("open:%s;frame;" % moved + SHOW))], ["here.png", "Rings-1.png"])
    b.close()


def PNG(t):
    """A picture of one colour, 500 by 20."""
    path = t.path("from/one.png")
    if not os.path.exists(path):
        part = lambda k, data: struct.pack(">I", len(data)) + k + data + struct.pack(">I", zlib.crc32(k + data))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(b"\x89PNG\r\n\x1a\n" + part(b"IHDR", struct.pack(">IIBBBBB", 500, 20, 8, 2, 0, 0, 0)) + part(b"IDAT", zlib.compress((b"\0" + b"\x28\x5a\xc8" * 500) * 20)) + part(b"IEND", b""))
    return path
