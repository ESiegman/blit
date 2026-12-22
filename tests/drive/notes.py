"""Notes: the folder notes.folder names, read into an index in blit's cache
(notesdb.hpp) from the first "Find in notes…" on, and searched by words,
tag: and path: as they are typed, a row for each line found; one chosen
opens there; a note saved in blit, or written by another program while the
box is open, is found at once. (The reading and the searching themselves:
tests/notemd_test.cpp and tests/notesdb_test.cpp.)
"""

import os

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
