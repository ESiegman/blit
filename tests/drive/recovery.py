"""The review of recovered text: blit killed with changes not saved, and
started again. What it brings back differs from the disk: one diff in a tab,
each change, each file or all of them accepted or discarded there; what the
file changed under is kept until it is looked over, however blit ends; what
was discarded can be had back.
"""

import os
import re

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
SHAPES = "circle\nsquare\nstrip\nring\ncube\ncone\n"


def setup(t):
    t.init(INIT)
    t.env["BLIT_RECENT_FILE"] = t.path("recent")
    t.env["BLIT_SNAPSHOT_MS"] = "50"
    t.write("w/shapes.txt", SHAPES)
    t.write("w/notes.txt", "notes\n")
    return t.path("w")


def read(path):
    with open(path) as f:
        return f.read()


def said(lines):
    return [l[6:] for l in lines if l.startswith("blit: ")]


def crash(b):
    b("snapwait")
    b.proc.kill()
    b.proc.wait(timeout=30)


def edited(t, W):
    """Both files changed and not saved, and blit killed: the second and the last line of one, the end of the other's first."""
    b = t.blit(W)
    b("frame;open:{0}/notes.txt;key:End;text: and more;open:{0}/shapes.txt;key:Down;key:End;text:!;key:Down;key:Down;key:Down;key:Down;key:End;text: and a line;key:Return;text:last;frame".format(W))
    crash(b)


def shown(line):
    """The tab's lines but the empty ones, those of its keys and those that did not change."""
    return " | ".join(l for l in line.split(" | ") if l and not l.startswith(("+ the text", "y: accept", "] [: next")) and not re.match(r"^ +\d+   ", l))


def review(b, script=""):
    return shown(b.last(script + "recoverdump"))


def tabs(b):
    return b.last("frame;dump")


def kept_there(t):
    d = t.path("sessions/discarded")
    return sorted(os.listdir(d)) if os.path.isdir(d) else []


BOTH = ("[Accept all]  [Discard all]  3 changes to look over in 2 recovered files"
        " | notes.txt  in its tab, not saved |   [Accept]  [Discard]  line 1 |      1 - notes |        + notes and more"
        " | [Accept]  [Discard]  shapes.txt  in its tab, not saved  2 changes"
        " |   [Accept]  [Discard]  line 2 |      2 - square |        + square!"
        " |   [Accept]  [Discard]  line 6 |      6 - cone |        + cone and a line |        + last")


def in_order(line):
    """The page with its files by name (they come as they were opened)."""
    head, *files = re.split(r" \| (?=(?:\[Accept\]  \[Discard\]  )?\w+\.txt)", line)
    return " | ".join([head] + sorted(files, key=lambda f: "shapes.txt" in f.split(" | ")[0]))


def test_looked_over(t):
    W = setup(t)
    edited(t, W)
    b = t.blit(W, size="1200x800")
    t.check("what differs from the disk, in front", in_order(review(b, "frame;")), BOTH)
    t.check("the files' tabs beside it", all(n in tabs(b) for n in ("notes.txt", "shapes.txt")), True)
    # The whole of one in two columns: on disk, and as blit kept it.
    side = [re.split(r"\s*│\s*", l.strip()) for l in b.last("key:c;frame;lsptext").split(" / ")]
    t.check("c: side by side", ["1 notes", "1 notes and more"] in side, True)
    # One at a time: the second of shapes.txt is found by its line.
    b("open:%s/shapes.txt;command:Review the recovered text;frame" % W)
    page = b.last("recoverdump").split(" | ")
    line = [i for i, l in enumerate(page) if l.endswith("line 2")][0]
    b("frame;clickat:%d,40;key:n;frame" % (line + 1))
    t.check("n: that change alone taken out of its tab", b.last("open:%s/shapes.txt;frame;lsptext" % W), "circle / square / strip / ring / cube / cone and a line / last / ")
    t.check("the disk untouched, the whole text kept for a while", (read(W + "/shapes.txt"), len(kept_there(t))), (SHAPES, 1))
    got = said(b("command:Accept every recovered change;frame"))
    t.check("the rest accepted", got,
            ["Every recovered change is looked over: 2 accepted, 1 discarded. What was accepted is in its tabs, not saved yet. What was discarded is kept for 30 days (Bring back discarded text\u2026)"])
    b("command:Save all;frame")
    t.check("saved", (read(W + "/shapes.txt"), read(W + "/notes.txt")), ("circle\nsquare\nstrip\nring\ncube\ncone and a line\nlast\n", "notes and more\n"))
    # Had back: looked over against the file as it is now.
    # Seen first: its diff against the file now, in a tab that goes with the list.
    before = tabs(b)
    t.check("seen before it is brought back", b.last("command:Bring back discarded text\u2026;frame;lsptext"), "@@ -1 +1 @@ /  circle / -square! / +square /  strip /  ring /  cube")
    t.check("Esc: as it was", b.last("key:Escape;frame;dump"), before)
    t.check("and with its tab closed: against the disk", b.last("open:%s/shapes.txt;frame;key:cmd+w;frame;command:Bring back discarded text\u2026;frame;lsptext;key:Escape;frame" % W), "@@ -1 +1 @@ /  circle / -square! / +square /  strip /  ring /  cube")
    got = b("command:Bring back discarded text\u2026;frame;key:Return;frame;recoverdump")
    t.check("the discarded text back to look over", shown(got[-1]), "1 change to look over in 1 recovered file | shapes.txt  discarded before |   [Accept]  [Discard]  line 2 |      2 - square |        + square!")
    b("key:y;frame")
    t.check("accepted this time", b.last("open:%s/shapes.txt;frame;lsptext" % W), "circle / square! / strip / ring / cube / cone and a line / last / ")
    t.check("nothing more to look over", said(b("command:Review the recovered text;frame"))[0].split(".")[0], "No recovered text to look over")


def test_discarded_and_back(t):
    W = setup(t)
    edited(t, W)
    b = t.blit(W, size="1200x800")
    b("frame;key:shift+n;frame")
    t.check("N: every tab as its file is, with nothing to save", b.last("open:{0}/shapes.txt;frame;statusdump;lsptext;open:{0}/notes.txt;frame;lsptext".format(W)), "notes / ")
    t.check("not marked as changed", "\u25cf" in "".join(b("open:%s/shapes.txt;frame;statusdump" % W)), False)
    t.check("both kept for a while", len(kept_there(t)), 2)
    b("command:Undo the last recovered change;frame")
    t.check("undone: the changes are back in the tabs", b.last("open:%s/notes.txt;frame;lsptext" % W), "notes and more / ")
    t.check("and need no keeping", kept_there(t), [])
    t.check("asked about again", in_order(review(b, "command:Review the recovered text;")), BOTH)
    # By a button; and one edited in its tab meanwhile is read again first.
    page = b.last("recoverdump").split(" | ")
    row = [i for i, l in enumerate(page) if "notes.txt" in l][0] + 2
    b("frame;clickat:%d,5;frame" % row)
    t.check("a click on Accept", "line 1  \u2713 accepted" in b.last("recoverdump"), True)
    b("open:%s/shapes.txt;frame;clickat:4,1;key:End;text:?;command:Review the recovered text;frame" % W)
    t.check("a tab edited since: its changes as they are now", [l for l in review(b).split(" | ") if "+" in l], ["       + square!", "       + ring?", "       + cone and a line", "       + last"])


def test_a_file_changed_since(t):
    W = setup(t)
    edited(t, W)
    t.write("w/shapes.txt", "oval\n" + SHAPES)
    t.write("w/notes.txt", "notes and more\n")
    HELD = "[Accept all]  [Discard all]  3 changes to look over in 1 recovered file | [Accept]  [Discard]  shapes.txt  changed on disk since: not in its tab yet  3 changes"
    b = t.blit(W, size="1200x800")
    t.check("only what differs, the text that is on disk already left out", review(b, "frame;").split(" |   ")[0], HELD)
    t.check("the file's tab has the file as it is", b.last("open:%s/shapes.txt;frame;lsptext" % W), ("oval\n" + SHAPES).replace("\n", " / "))
    # The review closed, and blit quit with "Don't Save": it is still there.
    b("command:Review the recovered text;frame;command:Close the tab;frame;quit")
    b.close()  # (ended: a blit started before then leaves it what it keeps)
    b = t.blit(W, size="1200x800")
    t.check("closed and quit: nothing is lost", review(b, "frame;").split(" |   ")[0], HELD)
    crash(b)
    b = t.blit(W, size="1200x800")
    t.check("nor by another crash", review(b, "frame;").split(" |   ")[0], HELD)
    b("key:n;key:y;frame")  # (the line added there stays; square! goes in)
    t.check("one discarded, one put in the file's tab", b.last("open:%s/shapes.txt;frame;lsptext" % W), "oval / circle / square! / strip / ring / cube / cone / ")
    b("command:Review the recovered text;key:y;frame;command:Save all;frame")
    t.check("the last too, and saved", read(W + "/shapes.txt"), "oval\ncircle\nsquare!\nstrip\nring\ncube\ncone and a line\nlast\n")
    b("snapwait;quit")
    b.close()
    b = t.blit(W)
    t.check("looked over: not brought up again", b.last("frame;recoverdump"), "no recovered text shown")


def test_nothing_to_look_over(t):
    # What was kept is what is on disk (saved as blit ended, say): no review.
    W = setup(t)
    edited(t, W)
    t.write("w/shapes.txt", "circle\nsquare!\nstrip\nring\ncube\ncone and a line\nlast\n")
    t.write("w/notes.txt", "notes and more\n")
    b = t.blit(W)
    t.check("none", b.last("frame;recoverdump"), "no recovered text shown")
    t.check("said when asked for", said(b("command:Review the recovered text;frame;command:Accept every recovered change;frame;command:Bring back discarded text\u2026;frame")),
            ["No recovered text to look over", "No recovered text to look over", "No recovered text was discarded in the last 30 days"])
