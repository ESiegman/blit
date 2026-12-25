"""Notes as a table (src/editor/noteview.hpp, noteoutline.hpp,
src/app/appnotetable.cpp, appnotetableview.cpp): opened by its key, sorted,
filtered, grouped, folded, its columns added, moved and hidden; a cell typed
in, chosen from a list, turned and emptied, each a change to that note's text
and to nothing else, byte for byte, and undone; what a property cannot be
refused; a table kept under a name, opened again in another blit as it was
left; a note's headings with their properties, and tasks, in one; the mouse.
(The reading and each change to a text: tests/noteview_test.cpp.)
"""

import os
import re

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"
NOTES = {
    "Properties.md": "- status: choice (to read, reading, done)\n- printed: date\n- rating: number\n",
    "cs/Paxos.md": "---\ntags: [paper]\nstatus: reading\nrating: 4\nread: no\n---\n# Paxos\n\n- [ ] Finish it due:2026-01-20\n",
    # (Its lines end as Windows has them, and it has no newline at its end.)
    "cs/Raft.md": "---\r\n# mine\r\ntags:   [paper]\r\nstatus: to read   # soon\r\nrating: 3\r\n---\r\n# Raft  \r\n\r\nText  ",
    "cs/Zab.md": "---\ntags: [paper]\nstatus: to read\nrating: 5\nread: yes\n---\nText\n",
    "Rings.md": "# Rings\n\n- [ ] Prove it\n",
}
THESIS = "# Thesis\n\nWords.\n\n## Method\n- state: writing\n- pages: 4\n\nHow.\n\n## Results\n\nWhat.\n"
PAPERS = "leader:NV;frame;text:tag;frame;key:Return;noteswait;frame;text:paper;frame;key:Return;noteswait;frame;"


def setup(t, extra=None, modal=False):
    d = t.path("Notes")
    for name, text in {**NOTES, **(extra or {})}.items():
        path = os.path.join(d, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(text.encode())
    t.init((INIT.replace("modal = false", "modal = true") if modal else INIT) + 'blit.opt.notes.folder = "%s"\n' % d)
    return d


def window(t, d, *files):
    t.env["BLIT_INSTANCE_SOCKET"] = t.path("s")
    b = t.blit(args=["--notes", d, *files], size="1400x1000")
    b("frame;noteswait;frame")
    return b


def every(d):
    """Each note's bytes."""
    out = {}
    for at, _, files in os.walk(d):
        for name in files:
            if not name.endswith(".md"):
                continue  # (blit's own list of recent notes, in "notes" beside it: the same folder where names have no case)
            path = os.path.join(at, name)
            with open(path, "rb") as f:
                out[os.path.relpath(path, d)] = f.read().decode()
    return out


def table(b, script="", arg=None):
    out = b(script + "noteswait;frame;notetabledump" + (":" + arg if arg else ""))
    return next(l[6:] for l in reversed(out) if l.startswith("table "))


def rows(said):
    return said.split(" | ")[2:]


def changed(before, after):
    return sorted(k for k in {**before, **after} if before.get(k) != after.get(k))


def test_seen(t):
    d = setup(t)
    was = every(d)
    b = window(t, d)
    said = table(b, PAPERS)
    t.check("a row for each note, its properties", said, "Notes tag:paper 3 | Note, Tags, Rating, Status, Read | Paxos: #paper, 4, reading, no | >Raft: #paper, 3, to read,  | Zab: #paper, 5, to read, yes".replace("| Paxos", "| ><Paxos>").replace(">Raft", "Raft"))
    b("key:Right;key:Right;")
    t.check("sorted by the column: up", (table(b, "key:s;").split(" | ")[1], [r.lstrip(">").split(":")[0] for r in rows(table(b))]), ("Note, Tags, Rating ^, Status, Read", ["Raft", "Paxos", "Zab"]))
    t.check("the cursor went with its note", ">Paxos: #paper, <4>" in table(b), True)
    t.check("down", [r.lstrip(">").split(":")[0] for r in rows(table(b, "key:s;"))], ["Zab", "Paxos", "Raft"])
    # Filtered: a value from the list, one typed; and taken away.
    t.check("a value typed", [r.lstrip(">").split(":")[0] for r in rows(table(b, "key:f;frame;text:>= 4;frame;key:Return;"))], ["Zab", "Paxos"])
    said = table(b, "key:Right;key:f;frame;text:reading;frame;key:Return;")
    t.check("and one from the list", rows(said), [">Paxos: #paper, 4, <reading>, no"])
    t.check("its query says it", table(b, arg="block"), "notes: tag:paper / where: rating >= 4 / where: status = reading / sort: rating down / show: tags, rating, status, read")
    t.check("one filter away", len(rows(table(b, "key:shift+f;frame;text:status;frame;key:Return;"))), 2)
    t.check("the last one", len(rows(table(b, "key:shift+f;"))), 3)
    # Grouped, folded.
    said = table(b, "key:g;key:b;")
    t.check("grouped", [r for r in rows(said) if "[" in r], ["[to read 2]", "[reading 1]"])
    said = table(b, "key:g;key:g;key:Space;")
    t.check("folded", rows(said), [">[to read 2 folded]", "[reading 1]", "Paxos: #paper, 4, reading, no"])
    said = table(b, "key:Space;key:g;key:b;")
    t.check("neither", "[" in said, False)
    # Its columns.
    said = table(b, "key:g;key:g;key:Home;key:Right;key:-;")
    t.check("one hidden", said.split(" | ")[1], "Note, Rating v, Status, Read")
    said = table(b, "key:shift+l;")
    t.check("moved", said.split(" | ")[1], "Note, Status, Rating v, Read")
    said = table(b, "key:a;noteswait;frame;text:printed;frame;key:Return;")
    t.check("one added", said.split(" | ")[1], "Note, Status, Rating v, Printed, Read")
    t.check("found by its text", ">Paxos: <reading>" in table(b, "key:/;frame;text:readi;frame;key:Return;"), True)
    t.check("and no note is another for all that", changed(was, every(d)), [])
    b.close()


def test_cells(t):
    d = setup(t)
    was = every(d)
    b = window(t, d)
    raft = lambda: every(d)["cs/Raft.md"]
    table(b, PAPERS + "key:j;key:Right;key:Right;")
    said = table(b, "key:Return;")
    t.check("a field with what is there", ">Raft: #paper, {3}" in said, True)
    said = table(b, "key:Backspace;text:4.5;key:Return;")
    t.check("written: shown", ">Raft: #paper, <4.5>" in said, True)
    now = was["cs/Raft.md"].replace("rating: 3", "rating: 4.5")
    t.check("in that note alone", changed(was, every(d)), ["cs/Raft.md"])
    t.check("and of its text only that", raft(), now)
    said = table(b, "key:c;text:lots;key:Return;")
    t.check("what is no number: refused, still typed in", "{lots}" in said, True)
    t.check("and why", "\u201clots\u201d is no number" in "\n".join(b("toastdump")), True)
    t.check("left: nothing written", ("<4.5>" in table(b, "key:Escape;"), raft() == now), (True, True))
    said = table(b, "key:Return;text:abc;key:Escape;")
    t.check("Esc leaves it as it was", ("<4.5>" in said, raft() == now), (True, True))
    # A choice, from its list; the comment beside it stays.
    said = table(b, "key:Right;key:Return;frame;text:done;frame;key:Return;")
    now = now.replace("status: to read", "status: done")
    t.check("a choice", ("<done>" in said, raft()), (True, now))
    # Empty, one it did not have, and a yes and no.
    table(b, "key:Right;key:Return;")
    now = now.replace("rating: 4.5\r\n", "rating: 4.5\r\nread: yes\r\n")
    t.check("one the note did not have", raft(), now)
    table(b, "key:Space;")
    t.check("turned", raft(), now.replace("read: yes", "read: no"))
    said = table(b, "key:x;")
    now = now.replace("read: yes\r\n", "")
    t.check("emptied", ("Raft: #paper, 4.5, done, <>" in said, raft()), (True, now))
    said = table(b, "key:u;")
    t.check("undone", ("<no>" in said, "read: no\r\n" in raft()), (True, True))
    table(b, "key:u;key:u;key:u;key:u;")
    t.check("all of it", changed(was, every(d)), [])
    # Tab writes it and goes on; tags with commas between.
    said = table(b, "key:Home;key:Right;key:Return;text:, consensus;key:Tab;")
    t.check("tags", (">Raft: #paper, #consensus, <3>" in said, raft()), (True, was["cs/Raft.md"].replace("[paper]", "[paper, consensus]")))
    t.check("and no other note", changed(was, every(d)), ["cs/Raft.md"])
    b.close()


def test_open_note(t):
    """A note open with changes not saved: the cell is changed in what is there."""
    d = setup(t)
    b = window(t, d, os.path.join(d, "cs/Zab.md"))
    b("lua:blit.set_cursor(7, 1);text:More ;frame")
    said = table(b, PAPERS + "key:shift+g;key:Right;key:Right;key:c;text:2;key:Return;")
    t.check("shown", ">Zab: #paper, <2>" in said, True)
    out = b("open:%s;settle;frame;docdump:9" % os.path.join(d, "cs/Zab.md"))
    t.check("in its tab, with what was typed there", [l.strip("> ").replace("|", "") for l in out if "rating" in l or "Text" in l], ["rating: 2", "More Text"])
    b("save;settle")
    t.check("saved with it", every(d)["cs/Zab.md"], NOTES["cs/Zab.md"].replace("rating: 5", "rating: 2").replace("Text", "More Text"))
    b.close()


def test_kept(t):
    d = setup(t)
    b = window(t, d)
    table(b, PAPERS + "key:Right;key:Right;key:s;key:s;key:f;frame;text:>= 3;frame;key:Return;")
    said = table(b, "key:w;frame;key:cmd+a;text:Papers;frame;key:Return;")
    t.check("kept", said.startswith("Papers kept 3 | "), True)
    # What is changed after that is kept too.
    table(b, "key:Right;key:g;key:b;noteswait;frame;key:g;key:g;key:Space;")
    left, block = table(b), table(b, arg="block")
    t.check("folded, sorted, grouped", rows(left)[0], ">[to read 2 folded]")
    text = every(d)["Views.md"]
    t.check("a query in a note", ("```query\n" + block.replace(" / ", "\n") + "\n```\n") in text, True)
    b.close()
    b = window(t, d)
    said = table(b, "leader:NV;frame;text:Papers;frame;key:Return;noteswait;frame;key:g;key:g;")
    t.check("opened again by another blit: as it was", said, left)
    t.check("line for line", table(b, arg="block"), block)
    # Changed by hand in Views.md: followed.
    t.write("Notes/Views.md", text.replace("sort: rating down", "sort: rating").replace("folded: \"to read\"\n", "").replace("folded: to read\n", ""))
    t.check("its query changed by another program", drive.wait_for(lambda: "Rating ^" in table(b) and "folded" not in table(b)), True)
    # Another of the same name: asked first.
    table(b, PAPERS)
    said = table(b, "key:w;frame;key:cmd+a;text:papers;frame;key:Return;")
    t.check("another's name is not taken unasked", "\n".join(b("asked;askeddefault")), "There is a table called \u201cPapers\u201d already. Put this one in its place?\nCancel")
    b.close()


def test_outline(t):
    d = setup(t, {"Thesis.md": THESIS})
    was = every(d)
    b = window(t, d, os.path.join(d, "Thesis.md"))
    said = table(b, "leader:NU;noteswait;frame;")
    t.check("a row for each heading", said, "Outline of Thesis 3 | Heading, State, Pages | ><Thesis>: ,  | Method: writing, 4 | Results: , ")
    said = table(b, "key:j;key:j;key:Right;key:Return;text:to do;key:Return;")
    t.check("a heading's first property", (">Results: <to do>, " in said, every(d)["Thesis.md"]), (True, THESIS.replace("## Results\n", "## Results\n- state: to do\n")))
    said = table(b, "key:k;key:Right;key:c;text:12;key:Return;")
    t.check("another's changed", "## Method\n- state: writing\n- pages: 12\n\nHow.\n" in every(d)["Thesis.md"], True)
    t.check("and no other note", changed(was, every(d)), ["Thesis.md"])
    b("key:o;settle;frame")
    t.check("opened there", b("docdump:0")[1:], ["> |## Method"])
    b.close()


def test_tasks(t):
    d = setup(t)
    was = every(d)
    b = window(t, d)
    said = table(b, "leader:NV;frame;text:Open tasks;frame;key:Return;noteswait;frame;")
    t.check("the open tasks", (said.split(" | ")[0], "<Finish it>: " in said, "Prove it: , Rings" in said), ("Tasks 2", True, True))
    table(b, "key:shift+g;key:Right;key:Return;text:2027-03-04;key:Return;")
    t.check("a day given", every(d)["Rings.md"], "# Rings\n\n- [ ] Prove it due:2027-03-04\n")
    table(b, "key:Home;key:Return;text: well;key:Return;")
    t.check("said another way", every(d)["Rings.md"], "# Rings\n\n- [ ] Prove it well due:2027-03-04\n")
    said = table(b, "key:Space;")
    t.check("ticked: gone from the open ones", (every(d)["Rings.md"], said.split(" | ")[0]), ("# Rings\n\n- [x] Prove it well due:2027-03-04\n", "Tasks 1"))
    t.check("that note alone", changed(was, every(d)), ["Rings.md"])
    b.close()


def test_query_and_mouse(t):
    d = setup(t, {"List.md": "# List\n\n```query\nnotes: tag:paper\nwhere: rating >= 4\nshow: rating, status\n```\n"})
    b = window(t, d, os.path.join(d, "List.md"))
    said = table(b, "lua:blit.set_cursor(4, 1);leader:NV;frame;text:cursor;frame;key:Return;noteswait;frame;")
    t.check("the query at the cursor", said, "Notes tag:paper 2 | Note, Rating, Status | ><Paxos>: 4, reading | Zab: 5, to read")
    at = lambda what: table(b, arg=what)
    b("click:%s;release;" % at("head:Rating"))
    t.check("a header clicked: sorted", "Rating ^" in table(b), True)
    said = table(b, "click:%s;release;" % at("cell:Zab,Status"))
    t.check("a cell clicked: chosen", ">Zab: 5, <to read>" in said, True)
    said = table(b, "click:%s,2;release;" % at("cell:Zab,Rating"))
    t.check("clicked twice: typed in", ">Zab: {5}" in said, True)
    said = table(b, "text:0;click:%s;release;" % at("cell:Paxos,Rating"))
    t.check("a click elsewhere writes it", ("Zab: 50" in said, "rating: 50\n" in every(d)["cs/Zab.md"]), (True, True))
    table(b, "key:Right;key:g;key:b;")
    said = table(b, "click:%s;release;" % at("group:reading"))
    t.check("a group's heading: folded", "[reading 1 folded]" in said, True)
    b.close()


def test_vim(t):
    d = setup(t, modal=True)
    b = window(t, d)
    said = table(b, PAPERS + "key:j;key:l;key:l;key:c;text:1;key:Return;key:k;")
    t.check("with modal editing on too", (">Paxos: #paper, <4>" in said, "rating: 1\r\n" in every(d)["cs/Raft.md"]), (True, True))
    b.close()

