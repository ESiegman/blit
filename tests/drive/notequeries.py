"""Queries and properties in notes (src/editor/notequery.hpp, noteprops.hpp,
src/app/appnotequeries.cpp, appnoteprops.cpp): a ```query block drawn in its
note, in its preview and in its PDF, another as soon as a note it is about
changes, in blit or by another program, saved or not; a row followed to its
note, a task ticked in it; a mistake shown where it is, in the block and
under the text; a query put in by its key. A note's properties listed as
fields, each changed by what it is, one added, given a type and taken out,
and undone; clicked where the note is drawn. (The reading and the answers:
tests/notequery_test.cpp and tests/noteprops_test.cpp.)
"""

import os
import re
import shutil
import subprocess

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"
PAXOS = "---\ntags: [paper]\nstatus: reading\nrating: 4\nread: no\n---\n# Paxos\n\n- [ ] Finish it due:2026-01-20\n"
NOTES = {
    "Properties.md": "- status: choice (to read, reading, done)\n- printed: date\n",
    "cs/Paxos.md": PAXOS,
    "cs/Raft.md": "---\ntags: [paper]\nstatus: to read\nrating: 3\n---\n# Raft\n",
    "Rings.md": "# Rings\n\n- [ ] Prove it\n",
}
LIST = "# Reading\n\n```query\nnotes: tag:paper\nwhere: rating >= 4\nshow: rating, status\n```\n\n```query\ntasks:\nwhere: due\n```\n\nAfter\n"


def setup(t, extra=None):
    d = t.path("Notes")
    for name, text in {**NOTES, **(extra or {})}.items():
        t.write("Notes/" + name, text)
    t.init(INIT + 'blit.opt.notes.folder = "%s"\n' % d)
    return d


def window(t, d, *files, size="1400x1200"):
    t.env["BLIT_INSTANCE_SOCKET"] = t.path("s")
    b = t.blit(args=["--notes", d, *files], size=size)
    b("frame;noteswait;frame")
    return b


def lived(b, script=""):
    """The note's lines as they are drawn, each block's rows one text."""
    out = b(script + "noteswait;frame;notelivedump")
    lines, at = {}, 0
    for l in out:
        m = re.match(r"(\d+)\+\d+: (.*)", l)
        if m:
            at = int(m.group(1))
            lines[at] = m.group(2)
        elif l.startswith("  | ") and at:
            lines[at] += "\n" + l[4:]
    return lines


def at(line, col=1):
    return "lua:blit.set_cursor(%d, %d);" % (line, col)


def flat(s):
    return " ".join(s.replace("\u2502", " ").replace("\u258f", " ").split())


def read(path):
    with open(path) as f:
        return f.read()


def test_live(t):
    d = setup(t, {"List.md": LIST})
    b = window(t, d, os.path.join(d, "List.md"))
    lines = lived(b)
    t.check("a table of the notes", ("1 note" in lines[3], "Paxos 4 reading" in flat(lines[3]), "Raft" in lines[3]), (True, True, False))
    t.check("the tasks", ("1 task" in lines[9], "Finish it" in lines[9], "Paxos" in lines[9]), (True, True, True))
    # By another program.
    t.write("Notes/cs/Raft.md", NOTES["cs/Raft.md"].replace("rating: 3", "rating: 5"))
    t.check("a note changed by another program", drive.wait_for(lambda: "Raft 5 to read" in flat(lived(b)[3])), True)
    os.remove(os.path.join(d, "cs/Raft.md"))
    t.check("and deleted", drive.wait_for(lambda: "Raft" not in lived(b)[3]), True)
    # Typed in another tab, not saved.
    b("open:%s;settle;frame" % os.path.join(d, "Rings.md"))
    b(at(1) + "text:---;key:Return;text:tags: [paper];key:Return;text:rating: 9;key:Return;text:---;key:Return;frame")
    b("open:%s;settle;frame" % os.path.join(d, "List.md"))
    t.check("one not saved yet", "Rings 9" in flat(lived(b)[3]), True)
    t.check("(it is not)", "rating" in read(os.path.join(d, "Rings.md")), False)
    # In the preview: a row opens its note, a box ticks its task there.
    b("mdpreview;frame;mdwait")
    looks = "\n".join(b("mdlooks"))
    tick = re.search(r">(query:tick:[^\s\]|]+)", looks)
    row = re.search(r">(query:open:0:[^\s\]|]+Paxos[^\s\]|]*)", looks)
    t.check("a box and a row to click", (tick is not None, row is not None), (True, True))
    if tick and row:
        b("mdclick:%s;settle;noteswait;frame;mdwait;frame" % tick.group(1))
        t.check("ticked in its note", read(os.path.join(d, "cs/Paxos.md")).split("\n")[8], "- [x] Finish it due:2026-01-20")
        t.check("gone from the list", drive.wait_for(lambda: "0 tasks" in " ".join(b("noteswait;frame;mdwait;mddump"))), True)
        b("mdclick:%s;settle;frame" % row.group(1))
        t.check("a row: its note opened", "Paxos.md" in b("statusdump;tabsdump")[-1], True)
    b.close()


def test_exported(t):
    d = setup(t, {"List.md": LIST})
    b = t.blit(os.path.join(d, "List.md"))
    b("frame;command:Export to PDF;docwait;messagewait:Exported List.pdf;frame")
    pdf = os.path.join(d, "List.pdf")
    t.check("exported", os.path.exists(pdf), True)
    b.close()
    if shutil.which("pdftotext"):  # (else: tests/notequery_test.cpp has its text)
        said = flat(subprocess.run(["pdftotext", "-layout", pdf, "-"], capture_output=True, text=True, timeout=60).stdout)
        t.check("with the rows it has on screen", ("Paxos 4 reading" in said, "Finish it" in said, "notes:" in said), (True, True, False))


def test_mistakes(t):
    d = setup(t, {"List.md": "# List\n\n```query\nnotes:\nwhere: ratng >= 4\n```\n\nAfter\n", "Bad.md": "---\nstatus: finished\nprinted: 1982-07-01\n---\nText\n"})
    b = window(t, d, os.path.join(d, "List.md"))
    said = lived(b)[3]
    t.check("in its place: the line, what is marked, why", ("mistake in line 2" in said, "where: ratng >= 4" in said, re.search(r"^\W*\^{5}\s*$", said, re.M) is not None, "Did you mean rating?" in flat(said)), (True, True, True, True))
    out = b("noteswait;settle;frame;scandump")
    t.check("and under the text", [re.sub(r"^W .*?List", "W List", l) for l in out if l.startswith("W ")], ["W List.md:5:8 No note has a property \u201cratng\u201d. Did you mean rating?"])
    t.check("while the cursor is there: as it is written", lived(b, at(5, 11) + "text:i;frame;")[5], "= where: rating >= 4")
    out = b("%snoteswait;settle;frame;scandump" % at(8))
    t.check("put right: nothing is said", [l for l in out if l.startswith("W ")], [])
    t.check("and it is answered", "1 note" in lived(b)[3], True)
    b.close()
    b = window(t, d, os.path.join(d, "Bad.md"))
    out = b("noteswait;settle;frame;scandump")
    t.check("a value not of its type", [l.split("Bad")[1] for l in out if l.startswith("W ")], [".md:2:9 status: \u201cfinished\u201d is not one to choose: to read, reading or done"])
    out = b(at(2, 17) + "key:Backspace;" * 8 + "text:done;noteswait;settle;frame;scandump")
    t.check("put right", [l for l in out if l.startswith("W ")], [])
    b.close()


def test_insert(t):
    d = setup(t)
    b = window(t, d, os.path.join(d, "Rings.md"))
    b(at(4) + "leader:NQ;frame;text:property;frame;key:Return;noteswait;frame;text:rating;frame;key:Return;frame;save;settle")
    t.check("put in", read(os.path.join(d, "Rings.md")), NOTES["Rings.md"] + "```query\nnotes:\nwhere: rating\nshow: rating, changed\n```\n")
    lines = lived(b)
    t.check("and answered", ("2 notes" in lines[4], "Paxos" in lines[4], "Raft" in lines[4]), (True, True, True))
    b.close()


FIELDS = "command:Edit this note's properties\u2026;noteswait;frame;"


def pick(text):
    return "text:%s;frame;key:Return;noteswait;frame;" % text


def test_fields(t):
    d = setup(t)
    note = os.path.join(d, "cs/Paxos.md")
    b = window(t, d, note)
    front = lambda: read(note).split("---\n")[1]
    out = "\n".join(b(FIELDS + "finddump"))
    t.check("each with what it is", (re.search(r"status +reading +choice \(to read, reading, done\)", out) is not None, re.search(r"rating +4", out) is not None, "Add a property" in out), (True, True, True))
    out = "\n".join(b(pick("status") + "finddump"))
    t.check("a choice from its list", ("\u2713 reading" in out, "to read" in out, "done" in out), (True, True, True))
    b(pick("done") + "key:Escape;save;settle")
    t.check("chosen", front(), "tags: [paper]\nstatus: done\nrating: 4\nread: no\n")
    b("leader:NE;noteswait;frame;" + pick("Add a") + pick("printed") + pick("+1d") + "key:Escape;save;settle")
    t.check("a date by a word, in a new one", re.search(r"^printed: 20\d\d-\d\d-\d\d$", front(), re.M) is not None, True)
    b(FIELDS + pick("rating") + pick("4.5") + "key:Escape;save;settle")
    t.check("a number typed", "rating: 4.5\n" in front(), True)
    b(FIELDS + pick("tags") + pick("consensus") + "key:Escape;save;settle")
    t.check("one more of a list", "tags: [paper, consensus]\n" in front(), True)
    # Its type, for every note; then what is typed is held to it.
    b(FIELDS + pick("rating") + pick("Its type") + pick("A number") + "key:Escape;frame")
    t.check("its type kept", read(os.path.join(d, "Properties.md")), NOTES["Properties.md"] + "- rating: number\n")
    out = "\n".join(b(FIELDS + pick("rating") + pick("lots") + "toastdump"))
    t.check("what is no number: said", "\u201clots\u201d is no number" in out, True)
    b("key:Escape;save;settle")
    t.check("and not put in", "rating: 4.5\n" in front(), True)
    b(FIELDS + pick("read") + pick("Take") + "key:Escape;save;settle")
    t.check("taken out", "read:" in front(), False)
    b("key:cmd+z;save;settle")
    t.check("undone by itself", "read: no\n" in front(), True)
    b.close()


def test_clicked(t):
    d = setup(t, {"Rings.md": "---\nstatus: done\nread: no\n---\n\nText\n"})
    note = os.path.join(d, "Rings.md")
    b = window(t, d, note)
    lines = lived(b, at(6))
    t.check("drawn: a name, a box", (lines[2], lines[3]), ("status: done", "read: \u25a1 no"))
    b("clickat:3,7;release;settle;save;settle")
    t.check("the box turned", "read: yes\n" in read(note), True)
    out = "\n".join(b("clickat:2,2;release;noteswait;frame;finddump"))
    t.check("the name: its field", ("\u2713 done" in out, "to read" in out), (True, True))
    b(pick("reading") + "key:Escape;save;settle")
    t.check("changed there", "status: reading\n" in read(note), True)
    b.close()
