"""Several folders of notes open at once: one added beside the notes folder
from its commands, allowed nothing until it is said to: no name of another
folder's notes offered, followed, embedded or listed in one of it, and no
language server or formatter started for it (the test server stands in for
Python's, and says so by a file it makes). Found together, each note named
with its folder; tasks and tags of them all; a note moved from one to the
other with its links and those to it; the Notes window's Files tab and a
code window with the same list. (The rules themselves: tests/notefolders_test.cpp,
tests/notelinks_test.cpp and tests/notesdb_test.cpp.) No git looked for code with for a shared note, no result of a project shown in
it or kept beside it; problems fixed, tasks moved and archived, cards asked
over both.
"""

import os
import sys

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"

MINE = {
    "Diary.md": "# Diary\n\nPrivate yurt plans. [[Papers:Groups]]\n- [ ] Buy a yurt due:2026-01-02\n",
    "math/Rings.md": "# Rings\n\nSee [[Diary]], [[Papers:Groups#Order|orders]] and [d](../Diary.md).\n#mine\n",
}
SHARED = {
    "Groups.md": "# Groups\n\nA yurt too. [[Notes:Diary]] and [[Lemma]].\n\n![[Notes:Diary]]\n\n## Order\n",
    "x/Lemma.md": "Of [[Groups]], as in the Diary.\n- [ ] Prove it\n#theirs\n",
}


def folder(t, name, notes):
    d = t.path(name)
    for n, text in notes.items():
        os.makedirs(os.path.dirname(os.path.join(d, n)), exist_ok=True)
        with open(os.path.join(d, n), "w") as f:
            f.write(text)
    return d


def setup(t, extra=INIT):
    mine, shared = folder(t, "Notes", MINE), folder(t, "Shared/Papers", SHARED)
    t.init(extra + 'blit.opt.notes.folder = "%s"\n' % mine)
    return mine, shared


def kept(t, *lines):
    """The list as the commands keep it: path, name and what it is allowed."""
    t.write("cache/notes-folders", "".join("%s\t%s\t%s\n" % l for l in lines))


def window(t, *args, **kw):
    t.env["BLIT_INSTANCE_SOCKET"] = t.path("s")
    return t.blit(args=["--notes", *args], **kw)


def dumped(b, what):
    return [l[len("notes "):] for l in b("noteswait;frame;notesdump:" + what) if l.startswith("notes ")][-1]


def read(*path):
    with open(os.path.join(*path)) as f:
        return f.read()


def toast(b, script=""):
    return " ".join(b(script + "frame;toastdump"))


def allow(b, name, what):
    """"Notes folders…": the folder chosen, then what is to change."""
    return b("command:Notes folders…;frame;text:%s;frame;key:Return;frame;finddump;text:%s;frame;key:Return;settle;noteswait;frame;toastdump" % (name, what))


def test_a_folder_that_is_not_there(t):
    # blit cannot start: it says why, to who drives it too.
    try:
        said = "started: %r" % window(t, t.path("nowhere")).started
    except drive.Failed as e:
        said = str(e)
    t.check("why it did not start", said, "blit did not start: --notes: there is no folder " + t.path("nowhere"))


def test_added(t):
    # Added by its two questions, allowed nothing; a folder that cannot be
    # is said; kept from one run to the next; taken out again.
    mine, shared = setup(t)
    b = window(t, mine)
    t.check("one folder at first", dumped(b, "folders"), "Notes %s runs, links" % mine)
    out = b("command:Add a folder of notes…;frame;key:cmd+A;text:%s;key:Return;settle;frame;key:Return;settle;frame;finddump;key:Return;settle;noteswait;frame;toastdump" % shared)
    t.check("its name asked, its own to start", any("Papers" in l for l in out), True)
    t.check("said to be allowed nothing", any("Papers is open beside Notes. Its notes may not run anything" in l for l in out), True)
    both = "Notes %s runs, links | Papers %s may not run or link" % (mine, shared)
    t.check("both open", dumped(b, "folders"), both)
    tree = " ".join(b("key:cmd+shift+E;panel;treewait;frame;treedump"))
    t.check("in the Files tab", ("Diary.md" in tree, "Papers" in tree), (True, True))
    ask = lambda path: toast(b, "command:Add a folder of notes…;frame;key:cmd+A;text:%s;key:Return;settle;frame;key:Return;settle;frame;finddump;key:Escape;" % path)
    t.check("the same again", "is open already, as Papers" in ask(shared), True)
    t.check("one in it", "is in Papers already" in ask(os.path.join(shared, "x")), True)
    t.check("one round it", "has the folder" in ask(t.dir), True)
    b.close()
    b = t.blit()
    t.check("the next run's, a code window", dumped(b, "folders"), both)
    out = b("command:Notes folders…;frame;finddump")
    t.check("listed", [any(n in l for l in out) for n in ("Notes · ", "Papers · ", "Add a folder…")], [True] * 3)
    b("key:Escape;frame")
    allow(b, "Papers", "take it out")
    t.check("taken out: one again", dumped(b, "folders"), "Notes %s runs, links" % mine)
    t.check("its files as they were", read(shared, "Groups.md"), SHARED["Groups.md"])


def test_found(t):
    # Searched together, each row with its folder; one of them by folder:;
    # opened from there. The tasks and tags of both.
    mine, shared = setup(t)
    kept(t, (shared, "Papers", "beside"))
    b = window(t, mine, size="1600x1000")
    b("notesdump:start;noteswait")
    t.check("how many", dumped(b, "status"), "4 notes in 2 folders")
    out = b("command:Find in notes…;noteswait;frame;text:yurt;noteswait;frame;finddump")
    t.check("each with its folder", (any("Notes:Diary:3" in l for l in out), any("Papers:Groups:3" in l for l in out)), (True, True))
    out = b("text: folder:pap;noteswait;frame;finddump;key:Return;settle:5000;frame;statusdump")
    t.check("folder: one of them", (any("Notes:Diary:" in l for l in out), any("Papers:Groups:3" in l for l in out)), (False, True))
    t.check("chosen: opened", "Groups.md" in out[-1], True)
    b("command:Show the open tasks in notes…;frame")
    tasks = dumped(b, "tasks")
    t.check("the tasks of both", ("Buy a yurt @Diary.md" in tasks, "Prove it @Papers:x/Lemma.md" in tasks), (True, True))
    b("command:Show the notes' tags;frame;noteswait;frame")
    t.check("and the tags", dumped(b, "tags"), "#mine 1 | #theirs 1")


def test_parts_completed(t):
    # The headings and blocks of a note in another folder of notes, after
    # [[FOLDER:NAME#; none where the note may not link there.
    mine, shared = setup(t)
    kept(t, (shared, "Papers", "beside"))
    with open(os.path.join(shared, "Proof.md"), "w") as f:
        f.write("# Proof\n\n## By induction\n\nThe base case. ^base\n")
    diary = os.path.join(mine, "Diary.md")
    b = window(t, mine, diary, size="1600x1000")
    b("notesdump:start;noteswait")
    out = b("key:cmd+A;text:[;text:[;text:Papers:Proof;noteswait;compwait:Proof;text:#;compwait:By induction;compdump")[-1]
    t.check("its headings", ("By induction" in out, "base" in out), (True, False))
    out = b("text:^;compwait:base;compdump")[-1]
    t.check("its blocks", ("^base" in out, "By induction" in out), (True, False))
    b("key:Return;save;settle")
    t.check("taken", read(diary).rstrip("\n"), "[[Papers:Proof#^base]]")
    b("open:%s;frame" % os.path.join(shared, "Proof.md"))
    out = b("key:cmd+A;text:[[Notes:Diary#;noteswait;frame;compdump")[-1]
    t.check("of a folder it may not link to: none", out, "no completions")


def test_cannot_see(t):
    # A note of a folder that may not link out: no name of another folder's
    # is offered, nor followed, shown or listed; then it is let.
    mine, shared = setup(t)
    kept(t, (shared, "Papers", "beside"))
    groups = os.path.join(shared, "Groups.md")
    b = window(t, mine, groups, size="1600x1000")
    b("notesdump:start;noteswait")
    row = b("lua:blit.set_cursor(7, 9);key:Return;text:[;text:[;noteswait;compwait:Lemma;compdump")[-1]
    t.check("[[: its own notes only", ("Lemma" in row, "Diary" in row, "Rings" in row), (True, False, False))
    b("key:Escape;key:cmd+A;text:[[Notes:Diary]] and [[Lemma]];save;settle;frame")
    out = toast(b, "lua:blit.set_cursor(1, 5);command:Follow the link to a note;noteswait;settle;")
    t.check("a link there: not followed, and why", "Papers may not link to Notes" in out, True)
    b("key:cmd+A;text:![[Notes:Diary]];save;settle;frame")
    shown = " ".join(b("mdpreview;frame;noteswait;mdwait;mddump"))
    t.check("an embed: not shown", ("Private yurt" in shown, "Papers may not link to Notes" in shown), (False, True))
    b("mdpreview;frame;command:Show the links to this note;frame;noteswait;frame")
    links = dumped(b, "links")
    t.check("the Links tab: its own folder's, none of the others'", ("Papers:x/Lemma" in links, "Notes:" in links), (True, False))
    said = " ".join(allow(b, "Papers", "let its notes link"))
    t.check("let", "The notes in Papers may link to the other folders" in said, True)
    came = drive.wait_for(lambda: "Notes:math/Rings" in dumped(b, "links"))
    t.check("now they are listed", came, True)
    b("open:%s;frame;key:cmd+A;text:[[Notes:Diary]];save;settle;noteswait" % groups)
    out = b("lua:blit.set_cursor(1, 5);command:Follow the link to a note;noteswait;settle:5000;frame;statusdump")[-1]
    t.check("and followed", "Diary.md" in out, True)
    allow(b, "Papers", "stop its notes linking")
    out = toast(b, "open:%s;frame;lua:blit.set_cursor(1, 5);command:Follow the link to a note;noteswait;settle;" % groups)
    t.check("stopped again", "Papers may not link to Notes" in out, True)


def test_links_named(t):
    # From the notes folder, which may: names of both, a link that says the
    # other's folder.
    mine, shared = setup(t)
    kept(t, (shared, "Papers", "beside"))
    diary = os.path.join(mine, "Diary.md")
    b = window(t, mine, diary)
    b("notesdump:start;noteswait")
    b("key:cmd+A;text:[;text:[;text:lem;noteswait;compwait:Lemma;key:Return;save;settle;frame")
    t.check("taken: with its folder", read(diary), "[[Papers:Lemma]]\n")
    out = b("lua:blit.set_cursor(1, 5);command:Follow the link to a note;noteswait;settle:5000;frame;statusdump")[-1]
    t.check("followed", "Lemma.md" in out, True)
    b("open:%s;frame;key:cmd+A;text:[[Papers:new/One]];save;settle;lua:blit.set_cursor(1, 5);command:Follow the link to a note;noteswait;settle:5000;frame" % diary)
    t.check("one there is not: made in that folder", os.path.exists(os.path.join(shared, "new/One.md")), True)
    b("command:New note…;frame;text:Papers:Two;key:Return;settle:5000;frame")
    t.check("a new note by its folder's name", os.path.exists(os.path.join(shared, "Two.md")), True)


def test_moved_between(t):
    # A note renamed into the other folder: links to it say where it is, its
    # own go on to where they went; one undo has all back. Then a folder of
    # notes dragged there in Files does the same.
    mine, shared = setup(t)
    kept(t, (shared, "Papers", "beside"))
    diary, rings = os.path.join(mine, "Diary.md"), os.path.join(mine, "math/Rings.md")
    b = window(t, mine, diary)
    b("notesdump:start;noteswait")
    out = b("command:Rename or move this note…;frame;key:cmd+A;text:Papers:kept/Diary;key:Return;noteswait;settle:20000;noteswait;frame;toastdump")
    now = os.path.join(shared, "kept/Diary.md")
    t.check("moved", (os.path.exists(diary), os.path.exists(now)), (False, True))
    t.check("links to it name its folder", read(rings), "# Rings\n\nSee [[Papers:Diary]], [[Papers:Groups#Order|orders]] and [d](../../Shared/Papers/kept/Diary.md).\n#mine\n")
    t.check("its own link, to a note of the folder it is in now", read(now).split("\n")[2], "Private yurt plans. [[Papers:Groups]]")
    b("command:Undo the last change to files;remotewait;settle;noteswait;frame")
    t.check("one undo: all back", (read(diary), read(rings)), (MINE["Diary.md"], MINE["math/Rings.md"]))
    b("open:%s;frame;command:Rename or move this note…;frame;key:cmd+A;text:Papers:Rings;key:Return;noteswait;settle:20000;noteswait;frame" % rings)
    moved = read(shared, "Rings.md").split("\n")[2]
    t.check("one with links to those it left", moved, "See [[Notes:Diary]], [[Papers:Groups#Order|orders]] and [d](../../Notes/Diary.md).")
    said = toast(b)
    t.check("said that they wait", "2 links go nowhere until its folder may link to the others" in said, True)


def server(t, extra=""):
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    return ('blit.opt.lsp.servers.fakepy = { command = { "%s", "--name", "py", "--words", "--utf8" }, languages = { "python" }, roots = { ".root" } }\n' % fake
            + 'blit.opt.format.programs = { markdown = { "sh", "-c", "touch %s; cat" } }\n' % t.path("formatted")
            + "blit.opt.git.enabled = false\nblit.opt.editor.restore = false\nblit.opt.editor.modal = false\nblit.opt.lsp.servers.ruff = { enabled = false }\nblit.opt.lsp.servers.marksman = { enabled = false }\n" + extra)


def test_runs_nothing(t):
    # The cells of a folder that may not run have no server, its notes no
    # formatter, by itself or as a Notes window of its own; let, they do; and
    # stopped, no more. The notes folder's do as ever.
    mine, shared = setup(t, server(t))
    cell = "# Cells\n\n```python\nlantern = 1\n```\n"
    for d in (mine, shared):
        with open(os.path.join(d, "Cells.md"), "w") as f:
            f.write(cell)
    kept(t, (shared, "Papers", "beside"))
    theirs = os.path.join(shared, "Cells.md")
    b = window(t, mine, os.path.join(mine, "Cells.md"))
    # (The servers up, each with how many notes it has.)
    servers = lambda path: b("open:%s;frame;lspsettle;lspdump" % path)[-1].split(" | ")[0]
    t.check("the notes folder's cells have their server", servers(os.path.join(mine, "Cells.md")), "fakepy Notes 1")
    t.check("the shared one's have none", servers(theirs), "fakepy Notes 1")
    out = toast(b, "command:Format the file, or the selected lines;settle;")
    t.check("nor a formatter, and why", (os.path.exists(t.path("formatted")), "The notes in Papers may not run anything yet" in out), (False, True))
    asked = " ".join(b("command:Notes folders…;frame;text:Papers;frame;key:Return;frame;text:let its notes run;frame;key:Return;frame;asked"))
    t.check("asked first, with what it means", "Let the notes in Papers run?" in asked and "run as you" in asked, True)
    came = drive.wait_for(lambda: servers(theirs) == "fakepy Notes 1; fakepy Papers 1")
    t.check("let: they have", came, True)
    b("command:Format the file, or the selected lines;settle;frame")
    t.check("and the formatter runs", drive.wait_for(lambda: os.path.exists(t.path("formatted"))), True)
    allow(b, "Papers", "stop its notes running")
    t.check("stopped: none again", drive.wait_for(lambda: servers(theirs) == "fakepy Notes 1"), True)
    b.close()
    b = window(t, shared, theirs)
    t.check("nor in a window of its own", servers(theirs), "no servers")
    t.check("which has it alone", dumped(b, "folders"), "Papers %s may not run or link" % shared)
    out = toast(b, "command:Add a folder of notes…;")
    t.check("and is not added to", "This window has Papers by itself" in out, True)


def test_another_window(t):
    # What one window changes, another goes by.
    mine, shared = setup(t)
    kept(t, (shared, "Papers", "beside"))
    b, code = window(t, mine), t.blit()
    b("notesdump:start;noteswait")
    allow(code, "Papers", "let its notes link")
    t.check("allowed there: here too", drive.wait_for(lambda: dumped(b, "folders").endswith("links, may not run")), True)
    allow(code, "Papers", "take it out")
    t.check("and taken out", drive.wait_for(lambda: dumped(b, "status") == "2 notes"), True)


def test_code_looked_for(t):
    # The code a comment was moved from is looked for with git, by the link
    # in the note: not for a note of a folder that may not run anything,
    # which goes to the line the link says.
    mine, shared = setup(t)
    kept(t, (shared, "Papers", "beside"))
    t.write("bin/git", '#!/bin/sh\necho "$@" >> "%s"\nexit 1\n' % t.path("gitran"), mode=0o755)
    t.env["PATH"] = t.path("bin") + ":" + t.env.get("PATH", os.environ["PATH"])
    src = os.path.realpath(t.write("lab/lexer.c", "int a;\nint b;\nint c;\n"))
    for d in (mine, shared):
        with open(os.path.join(d, "Code.md"), "w") as f:
            f.write("[lexer.c](<%s#L2&note=k3f9ab>)\n" % src)
    b = window(t, mine)
    follow = lambda d: b("open:%s;settle;frame;lua:blit.set_cursor(1, 3);command:Follow the link to a note;noteswait;settle:5000;frame;toastdump;statusdump" % os.path.join(d, "Code.md"))
    out = follow(shared)
    t.check("the shared note's: the line as it was, and why", ("lexer.c" in out[-1] and "Ln 2," in out[-1], any("The notes in Papers may not run anything yet" in l for l in out)), (True, True))
    t.check("nothing run", os.path.exists(t.path("gitran")), False)
    out = follow(mine)
    t.check("the notes folder's: there too", "lexer.c" in out[-1] and "Ln 2," in out[-1], True)
    t.check("git asked", os.path.exists(t.path("gitran")), True)
    b.close()


def test_results_stay(t):
    # A result a shared note asks for of a project here is neither shown in
    # it nor kept in its folder, which others may have; the notes folder's
    # is; and the shared one's, once it may link out.
    mine, shared = setup(t)
    kept(t, (shared, "Papers", "beside"))
    csv = t.write("lab/load.csv", "time,temp\n0,20\n1,22\n2,21\n")
    for d in (mine, shared):
        with open(os.path.join(d, "Lab.md"), "w") as f:
            f.write("```result\nplot: %s\nx: time\ny: temp\n```\n" % csv)
    saved = lambda d: os.path.isdir(os.path.join(d, "attachments/results"))
    text = lambda out: " ".join(" ".join(out).replace("\u258f", " ").split())  # (one text, the frame at its edge left out)
    b = window(t, mine, os.path.join(shared, "Lab.md"), size="1500x900")
    got = text(b("frame;mdpreview;frame;mdwait;mddump"))
    t.check("not shown, and why", ("3 rows" in got, "Papers may not show what is outside it" in got), (False, True))
    t.check("nothing of it in the shared folder", saved(shared), False)
    allow(b, "Papers", "let its notes link")
    t.check("let: shown", drive.wait_for(lambda: "temp over time, 3 rows" in text(b("settle;frame;mdwait;mddump"))), True)
    t.check("and kept beside the notes", drive.wait_for(lambda: saved(shared)), True)
    b.close()
    t.check("the notes folder's", "temp over time, 3 rows" in text(t.once("frame;mdpreview;frame;mdwait;mddump", os.path.join(mine, "Lab.md"), args=["--notes", mine], size="1500x900")), True)
    t.check("kept in it", saved(mine), True)


def test_checked_and_moved(t):
    # The other things done to notes, over both folders: problems listed and
    # fixed with their folder's name, a task moved from one to the other, one
    # archived in its own, cards asked with whose they are.
    mine, shared = setup(t)
    kept(t, (shared, "Papers", "beside"))
    with open(os.path.join(mine, "math/Rings.md"), "w") as f:
        f.write("# Rings\n\n[[Papers:Gruops]] [[Diary]]\n")
    with open(os.path.join(shared, "x/Lemma.md"), "a") as f:
        f.write("\nQ: What is a lemma?\nA: A small theorem.\n")
    was = read(shared, "Groups.md")
    b = window(t, mine, size="1800x1200")
    b("notesdump:start;noteswait")
    check = lambda script: [" ".join(l.split()) for l in b(script + "lsptext")[-1].split(" / ")]
    lines = check("command:Check the notes for problems;noteswait;settle:5000;frame;")
    t.check("one shut out: told of, nothing to tick", "[ ] Papers:Groups:3 [[Notes:Diary]] Papers may not link to Notes \u2192 only by hand" in lines, True)
    t.check("one misspelt: the other folder's note", any("Notes:math/Rings:3 [[Papers:Gruops]] no such note \u2192 link to Papers:Groups" in l for l in lines), True)
    b("lua:blit.set_cursor(%d, 6);frame;" % [i for i, l in enumerate(lines, 1) if "Papers:Gruops" in l][0] + "key:f;settle:5000;frame;%s;remotewait;settle:5000;noteswait;frame" % ("key:cmd+Return" if sys.platform == "darwin" else "key:ctrl+Return"))
    t.check("put right", (read(mine, "math/Rings.md"), read(shared, "Groups.md")), ("# Rings\n\n[[Papers:Groups]] [[Diary]]\n", was))

    wait = "noteswait;settle:20000;noteswait;frame;"
    out = b("open:%s;settle:5000;frame;lua:blit.set_cursor(4, 3);command:Move the task or section to another note\u2026;noteswait;frame;finddump;text:Lemma;frame;key:Return;" % os.path.join(mine, "Diary.md") + wait + "toastdump")
    t.check("where to: every folder's", any("Papers:x/Lemma" in l for l in out), True)
    t.check("moved to the other folder", ("Buy a yurt" in read(mine, "Diary.md"), "- [ ] Buy a yurt" in read(shared, "x/Lemma.md")), (False, True))
    b("open:%s;settle:5000;frame;lua:blit.set_cursor(2, 3);command:Archive the task or section;" % os.path.join(shared, "x/Lemma.md") + wait)
    t.check("archived in its own folder", ("- [ ] Prove it" in read(shared, "archive/x/Lemma archive.md"), os.path.exists(os.path.join(mine, "archive"))), (True, False))

    page = " ".join(b("command:Review the cards in notes;noteswait;frame;mdwait;mddump"))
    t.check("a card, and whose", ("What is a lemma?" in page, "Papers:Lemma" in page), (True, True))
    b("key:Space;frame;key:3;noteswait;settle;frame")
    t.check("its history in the notes folder, not with those shared", (os.path.exists(os.path.join(mine, "cards.log")), os.path.exists(os.path.join(shared, "cards.log"))), (True, False))
    b.close()
