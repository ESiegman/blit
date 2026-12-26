"""The project board (src/app/appkanban.cpp): a project's TODO comments, the
tasks in its Markdown files and in the notes about it as cards, its decision
records beside them; cards chosen and moved by keys, the text each came from
changed and nothing else; read again when that text changes, here or by
another program; two people's moves merged by git. The cards, the moves and
the records themselves: tests/kanban_test.cpp.
"""

import os
import subprocess

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.look.reduce_motion = \"on\"\n"
MAIN = "int a;  // TODO(ada): split this\nint b;\nint c;  /* FIXME: leaks, see ADR-7 */\nconst char* s = \"TODO in a string\";\n"
PLAN = "# Plan\n\n- [ ] Order the parts due:2026-01-20\n- [ ] Draw the board state:doing\n\n## Camera (ADR-9)\n\n- [ ] Try the driver\n"


def project(t, notes=True):
    d = t.path("rover")
    t.write("rover/src/main.cpp", MAIN)
    t.write("rover/PLAN.md", PLAN)
    t.write("rover/docs/adr/0007-use-dma.md", "# 7. Use DMA\n\n## Status\n\nAccepted\n")
    t.write("rover/docs/adr/0009-camera.md", "---\nstatus: proposed\n---\n# Which camera\n")
    t.write("rover/third_party/x.c", "// TODO: theirs\n")
    t.write("rover/.github/pull_request_template.md", "- [ ] Tests pass\n")
    if notes:
        t.write("Notes/projects/rover.md", "- [ ] Book the field\n")
        t.write("Notes/Inbox.md", "- [ ] Buy milk\n- [ ] Ask about motors #rover\n")
    t.init(INIT + 'blit.opt.notes.folder = "%s"\n' % t.path("Notes"))
    return d


def start(t, d, size="2200x1200"):
    b = t.blit(os.path.join(d, "src/main.cpp"), size=size)
    b("workdir:%s;frame;command:Show the project board;settle;kanbanwait;frame" % d)
    return b


def board(b, script=""):
    return dict(c.split(":", 1) for c in b.last(script + "kanbanwait;frame;kanbandump")[len("kanban "):].split(" | "))


def text(*parts):
    with open(os.path.join(*parts)) as f:
        return f.read()


def test_cards(t):
    d = project(t)
    b = start(t, d)
    got = board(b)
    t.check("the columns", list(got), ["To do", "Doing", "Review", "Done", "Decisions"])
    t.check("what is to do: due first, then what is broken; not theirs, nor another note's", got["To do"],
            " >Order the parts @PLAN.md:3; FIXME leaks, see ADR-7 @src/main.cpp:3 ADR-7; Ask about motors #rover @Inbox.md:2; Book the field @projects/rover.md:1; Try the driver @PLAN.md:8 ADR-9; TODO split this @src/main.cpp:1")
    t.check("under way", got["Doing"], " Draw the board @PLAN.md:4")
    t.check("the records, their state and their open cards", got["Decisions"], " ADR-7 Use DMA [Accepted] 1; ADR-9 Which camera [proposed] 1")
    head = b.last("kanbandump:text").split("|")
    t.check("how much there is, and what is left out", (head[0], head[2]), ("kanban rover \u00b7 7 to do \u00b7 0 done", "With the notes' tasks about rover (1 other is left out)"))
    b.close()
    t.init(INIT + 'blit.opt.search.ignore = {"src/"}\nblit.opt.notes.folder = "%s"\n' % t.path("Notes"))
    b = start(t, d)
    got = board(b)
    t.check("nor what search.ignore leaves out", ("src/main.cpp" in got["To do"], "PLAN.md" in got["To do"]), (False, True))
    b.close()
    project(t)
    b = start(t, d)
    t.check("painted", b.last("kanbandump:drawn"), "kanban 5 columns, 9 cards")
    t.check("every note's", "Buy milk" in board(b, "key:n;")["To do"], True)
    t.check("none of them", board(b, "key:n;")["To do"].count("@"), 4)
    b("key:n;kanbanwait")
    t.check("only those about a decision", board(b, "key:/;text:adr-9;key:Return;"), {"To do": " >Try the driver @PLAN.md:8 ADR-9", "Doing": "", "Review": "", "Done": "", "Decisions": " ADR-7 Use DMA [Accepted] 1; ADR-9 Which camera [proposed] 1"})
    t.check("and all again", board(b, "key:Escape;")["To do"].count("@"), 6)
    out = b.last("key:Return;settle;tabsdump")
    t.check("Enter opens its file", "PLAN.md" in out, True)


def test_moved(t):
    # Each move is of the card's own line; one undone; one of a file open
    # with changes not saved is made there, to be saved with them.
    d = project(t)
    b = start(t, d)
    got = board(b, "key:shift+l;")
    t.check("moved, and still chosen", (got["Doing"], text(d, "PLAN.md")), (" >Order the parts @PLAN.md:3; Draw the board @PLAN.md:4", PLAN.replace("01-20\n", "01-20 state:doing\n")))
    board(b, "key:shift+l;")
    got = board(b, "key:shift+l;")
    t.check("done: ticked", (got["Done"], text(d, "PLAN.md")), (" >Order the parts @PLAN.md:3", PLAN.replace("[ ] Order", "[x] Order")))
    got = board(b, "key:u;settle;")
    t.check("undone", (got["Review"], text(d, "PLAN.md")), (" >Order the parts @PLAN.md:3", PLAN.replace("01-20\n", "01-20 state:review\n")))
    board(b, "key:shift+h;")
    board(b, "key:shift+h;")
    t.check("back where it was: the text as it was", text(d, "PLAN.md"), PLAN)
    got = board(b, "key:j;key:m;text:In lab;key:Return;settle;")
    t.check("a column of its own", (list(got), got["In lab"]), (["To do", "Doing", "Review", "In lab", "Done", "Decisions"], " >FIXME leaks, see ADR-7 @src/main.cpp:3 ADR-7"))
    t.check("said in the comment", text(d, "src/main.cpp"), MAIN.replace("ADR-7 */", "ADR-7 state:in-lab */"))
    b("open:%s/src/main.cpp;key:%s;text:int z\\;;key:Return" % (d, "cmd+Up" if t.mac else "cmd+Home"))
    got = board(b, "command:Show the project board;settle;")
    t.check("a file with changes not saved: as it is there", " >FIXME leaks, see ADR-7 @src/main.cpp:4 ADR-7", got["In lab"])
    board(b, "key:shift+l;")
    t.check("moved there, the file not written", text(d, "src/main.cpp"), MAIN.replace("ADR-7 */", "ADR-7 state:in-lab */"))
    b("open:%s/src/main.cpp;save" % d)
    t.check("saved with them", "ADR-7 state:done */" in text(d, "src/main.cpp"), True)
    b("command:Show the TODOs;settle;frame")
    t.check("done: no more a TODO", b.last("qfdump").split(" : ")[0].count("FIXME"), 0)
    got = board(b, "command:Show the project board;settle;key:/;text:field;key:Return;")
    t.check("a note's", got["To do"], " >Book the field @projects/rover.md:1")
    board(b, "key:shift+l;")
    t.check("moved in the note", text(t.path("Notes"), "projects/rover.md"), "- [ ] Book the field state:doing\n")


def test_changed_elsewhere(t):
    # Another program's change comes by itself, the card chosen still chosen;
    # and so does a new file's.
    d = project(t)
    b = start(t, d)
    t.write("rover/PLAN.md", PLAN.replace("01-20\n", "01-20 state:review\n"))
    t.check("moved by another program", drive.wait_for(lambda: board(b)["Review"] == " >Order the parts @PLAN.md:3", 15) and True, True)
    t.write("rover/src/new.py", "# BUG: it stops\n")
    t.check("a comment in a new file", drive.wait_for(lambda: "BUG it stops @src/new.py:1" in board(b)["To do"], 15) and True, True)
    t.write("Notes/projects/rover.md", "- [ ] Book the field\n- [ ] Charge it\n")
    t.check("a task in a note", drive.wait_for(lambda: "Charge it @projects/rover.md:2" in board(b)["To do"], 15) and True, True)


def test_mouse_and_room(t):
    d = project(t)
    b = start(t, d)
    at = b.last("kanbandump:at:0,1")[len("kanban "):]
    t.check("a click chooses", ">FIXME" in board(b, "click:%s;" % at)["To do"], True)
    b("click:%s,2;settle" % at)
    t.check("twice opens it", "main.cpp" in b.last("tabsdump"), True)
    b = start(t, d, size="700x900")
    t.check("a narrow window: the columns it has room for", b.last("kanbandump:drawn").split(" columns")[0] in ("kanban 2", "kanban 3"), True)
    b("key:l;key:l;key:l;key:l;frame")
    t.check("the one chosen among them", b.last("kanbandump:at:4,0") != "kanban not on show", True)


def git(d, *args):
    e = dict(os.environ, GIT_CONFIG_GLOBAL="/dev/null", GIT_AUTHOR_NAME="x", GIT_AUTHOR_EMAIL="x@x.invalid", GIT_COMMITTER_NAME="x", GIT_COMMITTER_EMAIL="x@x.invalid")
    return subprocess.run(["git", "-C", d, *args], env=e, capture_output=True, text=True).returncode


def test_two_people(t):
    # Two clones, a card moved in each: git merges them, and the board has both.
    d = project(t, notes=False)
    for args in (["init", "-q", "-b", "main"], ["add", "-A"], ["commit", "-qm", "start"], ["branch", "theirs"]):
        git(d, *args)
    b = start(t, d)
    board(b, "key:shift+l;")
    t.check("no file but the card's is changed", git(d, "diff", "--quiet", "--", ":!PLAN.md"), 0)
    git(d, "commit", "-qam", "mine")
    git(d, "checkout", "-q", "theirs")
    b.close()
    b = start(t, d)
    got = board(b, "key:/;text:driver;key:Return;")
    t.check("theirs, as it was", got["Doing"] + got["To do"], " >Try the driver @PLAN.md:8 ADR-9")
    board(b, "key:shift+l;")
    git(d, "commit", "-qam", "theirs")
    t.check("merged", git(d, "merge", "-q", "--no-edit", "main"), 0)
    got = board(b, "key:Escape;key:r;")
    t.check("both moved", got["Doing"], " Order the parts @PLAN.md:3; Draw the board @PLAN.md:4; >Try the driver @PLAN.md:8 ADR-9")
