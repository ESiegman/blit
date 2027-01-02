"""The right strip's tool windows (appright.cpp), docked beside the text as
the Inspector is: the Outline (the file's symbols, the cursor's marked and
followed), History and Messages; each shown and hidden by its button.
"""

import os
import re
import time

MD = "# Intro\n\ntext\n\n## Setup\n\nmore\n\n## Use\n\nend\n"


def run(t, script):
    t.write("notes.md", MD)
    out = t.once("frame;%s" % script, t.path("notes.md"), size="1400x900")
    return [l for l in out if not l.startswith("[") and not l.startswith("blit:")]


def test_outline(t):
    out = run(t, "right:outline;outlinewait;frame;right:?")
    t.check("a Markdown file's headings, nested", out[-4:], ["right: outline (the file)", "> Intro", "    Setup", "    Use"])
    out = run(t, "right:outline;outlinewait;frame;key:shift+g;text:G;outlinewait;frame;right:?")
    t.check("the cursor's section marked as it moves", out[-1], ">   Use")
    out = run(t, "right:outline;outlinewait;frame;right:outline;right:?")
    t.check("its button again: hidden", out[-1], "right: none")


def test_inspector_at_rest(t):
    # The Inspector asks the language servers about the symbol the cursor
    # rests on; with none to ask, blit has nothing to wake for (it once drew
    # again and again).
    t.write("ins/a.txt", "a word\n")
    out = t.once("workdir:%s;command:Show or hide the Inspector;frame;key:Right;frame;wait:500;frame;tickdump:inspector" % t.path("ins"), t.path("ins/a.txt"), size="2400x1400")  # (in a narrow window the Inspector is not shown)
    t.check("no server for the file: it waits for nothing", out[-1], "-1")


def test_history_follows_saves(t):
    # History lists the file's versions again as blit writes one (a save),
    # with no timer reading the folder every two seconds.
    t.init("blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n")
    t.write("h.txt", "one\n")
    script = "frame;right:history;frame;right:?;text:X;frame;frame;save;historydump;settle;frame;right:?;text:Y;frame;save;historydump;settle;frame;right:?"
    out = [l for l in t.once(script, t.path("h.txt"), size="1400x900", env={"BLIT_HISTORY_DIR": t.path("data")}) if l.startswith("right:")]
    t.check("none, then the text before the first save and the save, then the next save", out, ["right: history 0", "right: history 2", "right: history 3"])


def test_history_of_the_tab_in_front(t):
    # A tab with no text of its own (a table) has no versions: the list of
    # the file that was in front goes, and nothing of it is put back there.
    t.init("blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n")
    t.write("h.txt", "one\n")
    t.write("t.csv", "a,b\n1,2\n")
    script = "frame;right:history;text:X;frame;save;historydump;settle;frame;right:?;open:%s;frame;wait:100;frame;right:?;key:cmd+W;frame;wait:100;frame;right:?" % t.path("t.csv")
    out = [l for l in t.once(script, t.path("h.txt"), size="1400x900", env={"BLIT_HISTORY_DIR": t.path("data")}) if l.startswith("right:")]
    t.check("the file's, none, the file's again", out, ["right: history 2", "right: history 0", "right: history 2"])


def past(lines):
    """The docked History's rows as the last dump has them: the chosen one
    marked, each its kind, its clock and its lines since; and the diff."""
    at = max(i for i, l in enumerate(lines) if l.startswith("right: history"))
    rows = [l.split(" | ") for l in lines[at + 1:] if l[:2] in ("  ", "> ")]
    return rows, "".join(l[2:] for l in lines[at + 1:] if l.startswith("= "))


def test_history_is_one_list(t):
    # Undo states, saved versions and discarded text in one list by time, each
    # with its clock to the second, its lines in and out since and its diff.
    t.init("blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n")
    f = t.write("h.txt", "one\ntwo\n")
    now = int(time.time())
    real = os.path.realpath(f)
    t.write("sessions/discarded/%d-1-1" % (now - 3600), "blit discarded\t%d\t%s\none\nlost\ntwo\n" % (now - 3600, real))
    t.write("sessions/discarded/%d-1-2" % (now - 3500), "blit discarded\t%d\t%s\nnot this file's\n" % (now - 3500, t.path("other.txt")))
    b = t.blit(f, size="1400x2400", env={"BLIT_HISTORY_DIR": t.path("data")})  # (tall: only the rows on show are counted)
    b("frame;right:history;frame;frame")
    rows, diff = past(b("historydump;right:?"))
    t.check("a discarded text of this file, before anything is done to it", ([r[0] for r in rows], rows[0][2], diff), (["> recovered, discarded"], "+0 \u22121", "@@ -1 +1 @@ /  one / -lost /  two / "))
    # Three saves within a minute, and a change not saved.
    for text in ("a", "b;key:Return;text:b", "c;key:Return;text:c;key:Return;text:c"):
        b("text:%s;save;frame;wait:1100;frame" % text)
    b("text:d;frame")
    rows, diff = past(b("historydump;frame;historydump;right:?"))
    kinds = [r[0][2:] for r in rows]
    t.check("the change not saved, the saves, the text before them, what was discarded", (kinds[0].startswith("undo step "), kinds[0].endswith(", now"), [k for k in kinds if not k.startswith("undo step")]),
            (True, True, ["saved", "saved", "saved", "saved", "recovered, discarded"]))
    saves = [r for r in rows if r[0][2:] == "saved"]
    t.check("each clock to the second", all(re.fullmatch(r"\w+ \d+ \w+ \d\d:\d\d:\d\d", r[1]) for r in saves), True)
    t.check("the three saves at three times", len({r[1] for r in saves[:3]}), 3)
    t.check("and told apart by their lines since", [r[2] for r in saves[:3]], ["+1 \u22121", "+3 \u22121", "+4 \u22121"])
    t.check("the newest is the text now", rows[0][2], "as now")
    t.check("the one before it chosen, its diff shown", (rows[1][0][:2], "+cd" in diff and "-cone" in diff), ("> ", True))
    # Edited: the list and the diff follow, the row chosen kept.
    rows, diff = past(b("right:focus;frame;key:Down;key:Down;frame;right:focus;frame;historydump;right:?"))
    chosen = [r for r in rows if r[0].startswith(">")]
    b("key:Escape;frame;text:e;frame")
    rows, after = past(b("historydump;frame;historydump;right:?"))
    t.check("typed in since: the same row chosen, its diff of the text as it is now", ([r[:2] for r in rows if r[0].startswith(">")] == [r[:2] for r in chosen], "+cde" in after, "+cde" in diff), (True, True, False))
    b.close()


def test_history_goes_back_in_one_step(t):
    # Whichever store a text is from, going to it is one undo step, and is so
    # while text is being inserted too.
    f = t.write("h.txt", "one\n")
    real = os.path.realpath(f)
    when = int(time.time()) - 3600
    t.write("sessions/discarded/%d-1-1" % when, "blit discarded\t%d\t%s\nlost\n" % (when, real))
    for modal in ("false", "true"):
        t.init("blit.opt.lsp.enabled = false\nblit.opt.editor.modal = %s\n" % modal)
        t.write("h.txt", "one\n")
        b = t.blit(f, size="1400x900", env={"BLIT_HISTORY_DIR": t.path("data-" + modal)})
        undo = "key:Escape;text:u" if modal == "true" else "key:cmd+z"
        b("frame;%stext:x;save;frame;key:Return;text:y;key:Return;text:z;frame;right:history;frame" % ("text:i;" if modal == "true" else ""))
        want = b.last("lsptext")
        rows, _ = past(b("historydump;frame;historydump;right:?"))
        for kind, text in (("recovered, discarded", "lost / "), ("saved", "xone / ")):
            at = [r[0][2:] for r in rows].index(kind)
            b("right:focus;" + "key:Up;" * len(rows) + "key:Down;" * at + "frame;key:r;key:Escape;frame")
            t.check("modal %s: %s put back" % (modal, kind), b.last("lsptext"), text)
            b(undo + ";frame")
            t.check("modal %s: one undo, and the text is as it was" % modal, b.last("lsptext"), want)
            if modal == "true":
                b("text:A;frame")  # (inserting again, as it was)
            rows, _ = past(b("historydump;frame;historydump;right:?"))
        b.close()


def test_history_of_a_tab_with_no_file(t):
    # Its undo states are its past.
    t.init("blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n")
    b = t.blit(size="1400x900", env={"BLIT_HISTORY_DIR": t.path("data")})
    b("key:cmd+n;frame;text:a;key:Return;text:b;frame;right:history;frame;frame")
    rows, _ = past(b("historydump;right:?"))
    t.check("the states", (rows[0][0][2:].endswith(", now"), rows[-1][0][2:], rows[-1][1], rows[-1][2]), (True, "as opened", "", "+2 \u22120"))
    b.close()


def test_messages(t):
    out = run(t, 'lua:blit.notify("one thing", "warn");lua:blit.notify("another");right:messages;frame;right:?')
    t.check("the messages kept, live", out[-1], "right: messages 2")


def test_messages_of_one_level(t):
    # Up and Down go over the messages on show: with a level chosen, that
    # level's, each once and none that is not there.
    say = "".join("lua:blit.notify('%s', '%s');" % m for m in (("warn 1", "warn"), ("info 2", "info"), ("info 3", "info"), ("warn 4", "warn"), ("info 5", "info"), ("warn 6", "warn")))
    out = run(t, say + "right:messages;frame;right:level:1;right:focus;frame;key:Down;right:?;key:Down;right:?;key:Down;right:?;key:Down;right:?;key:Up;right:?")
    t.check("the warnings, one after another", [l.split(" | >")[-1] for l in out if l.startswith("right: messages")], ["warn 1", "warn 4", "warn 6", "warn 6", "warn 4"])


DEEP = "# Intro\n\n## Setup\n\n### Tools\n\n### Board\n\n## Use\n\nend\n"


def test_outline_nested_and_folded(t):
    # Symbols nest by depth; one with children folds (its children hidden,
    # "+" after it) and opens again.
    t.write("deep.md", DEEP)
    once = lambda script: [l for l in t.once("frame;right:outline;outlinewait;frame;%s;right:?" % script, t.path("deep.md"), size="1400x900") if not l.startswith(("[", "blit:"))]
    out = once("")
    t.check("nested by depth", out[-6:], ["right: outline (the file)", "> Intro", "    Setup", "      Tools", "      Board", "    Use"])
    out = once("right:fold:Setup")
    t.check("Setup folded: its children hidden", out[-4:], ["right: outline (the file)", "> Intro", "    Setup +", "    Use"])
    out = once("right:fold:Setup;right:fold:Setup")
    t.check("and opened again", out[-5:], ["> Intro", "    Setup", "      Tools", "      Board", "    Use"])


def test_serial_dock(t):
    # Serial with no run configuration's board: a picker docked along the
    # bottom (the ports plugged in, the speed), and hidden again.
    t.write("notes.md", MD)
    out = t.once("frame;serialdock;frame;settle;frame;serialdock:?;serialdock;frame;serialdock:?", t.path("notes.md"), size="1400x900")
    out = [l for l in out if l.startswith("serial dock:")]
    import re

    t.check("the picker docked", "ok" if out and re.fullmatch(r"serial dock: \d+ ports, 115200(, looking)?", out[0]) else out, "ok")
    t.check("and hidden again", out[-1:], ["serial dock: closed"])
