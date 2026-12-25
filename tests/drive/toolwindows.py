"""The right strip's tool windows (appright.cpp), docked beside the text as
the Inspector is: the Outline (the file's symbols, the cursor's marked and
followed), History and Messages; each shown and hidden by its button.
"""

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
