"""Commands looked back on: how often each is run (the command search's
and the menus' order, with what is open, "Show the commands you use most"), the answers blit's questions had
(Up in the box), "Repeat the last command", "Why did this open?", and what
"Show the key conflicts" says of names and chords that are wrong. What is
kept is in a state.db of the test's own.
"""

import os
import re
import sqlite3
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
TEXT = "lua:print(table.concat(blit.lines(0, 1, -1), '|'))"


def setup(t, more=""):
    t.write("work/notes.txt", "alpha\nbeta\ngamma\n")
    t.write("work/other.txt", "beta\n")
    t.init(INIT + more)
    t.env["BLIT_STATE_DB"] = t.path("state/state.db")
    t.env["BLIT_RECENT_FILE"] = t.path("recent/recent")


def lines(t, script, file="work/notes.txt", **kw):
    out = t.once("workdir:%s;%s" % (t.path("work"), script), t.path(file), size="1200x700", **kw)
    return [x.replace(t.dir, "@") for x in out]


def last(t, script, **kw):
    out = lines(t, script, **kw)
    return out[-1] if out else ""


def rows(t, sql):
    db = sqlite3.connect(t.path("state/state.db"))
    try:
        return db.execute(sql).fetchall()
    finally:
        db.close()


def first_command(dump):
    """The row chosen in a finddump of the command search."""
    return dump.split(">", 1)[-1].split(" (", 1)[0]


def test_counts_and_order(t):
    setup(t)
    t.write("recent/commands", "Show Problems\nShow Build\n")
    got = last(t, "key:cmd+shift+p;finddump")
    t.check("the file of commands run lately moved in: first with nothing typed", first_command(got), "Show Problems")
    t.check("and taken away", os.path.exists(t.path("recent/commands")), False)
    pick = "key:cmd+shift+p;text:%s;key:Return;frame"
    got = last(t, (pick % "Show Build") + ";key:cmd+shift+p;finddump")
    t.check("one run from the search: first", first_command(got), "Show Build")
    t.check("across runs", first_command(last(t, "key:cmd+shift+p;finddump")), "Show Build")
    lines(t, "key:cmd+b;key:cmd+b;key:cmd+b")
    t.check("by its key, by the search", rows(t, "SELECT runs, by_key, by_search FROM command_use WHERE title = 'Show or hide the side panel'"), [(3, 3, 0)])
    lines(t, "key:cmd+c;keyof:Go to the next tab")
    t.check("a key another file handles counts too", rows(t, "SELECT runs, by_key FROM command_use WHERE title IN ('Copy', 'Go to the next tab') ORDER BY title"), [(1, 1), (1, 1)])
    lines(t, "lua:blit.run('Show Problems')")
    t.check("a script's run is no key's nor the search's", rows(t, "SELECT runs, by_key, by_search FROM command_use WHERE title = 'Show Problems'"), [(2, 0, 1)])


def titles(dump):
    """The rows of a finddump of the command search, without their keys (the first six)."""
    return dump.split(" : ", 1)[-1].replace(">", "", 1)


def test_the_likeliest_first(t):
    # A board's project (an Arduino sketch): flashing it before commands that
    # have nothing to do with it, used or not; why; the same each time.
    setup(t)
    t.write("fw/fw.ino", "void setup() {}\nvoid loop() {}\n")
    t.write("fw/notes.txt", "a\n")

    def board(script, file="fw/fw.ino"):
        out = t.once("workdir:%s;buildsettle;%s" % (t.path("fw"), script), t.path(file), size="1200x700")
        return [x.replace(t.dir, "@") for x in out]

    search = "key:cmd+shift+p;"
    got = board(search + "finddump;findfoot")
    t.check("nothing run yet: flashing first", titles(got[-2]).startswith("Flash the board"), True)
    t.check("and why", got[-1], "the project has a microcontroller")
    for name in ("Show Problems", "Show Build", "Show Problems"):
        lines(t, "key:cmd+shift+p;text:%s;key:Return;frame" % name)
    got = board(search + "finddump")[-1]
    t.check("above commands run lately that have nothing to do with it", got.index("Flash the board") < got.index("Show Problems") < got.index("Show Build"), True)
    t.check("with another of its files in front too", board(search + "finddump", "fw/notes.txt")[-1].index("Flash the board") < got.index("Show Problems"), True)
    t.check("the same state, the same order", board(search + "finddump")[-1], got)
    out = lines(t, search + "finddump;findfoot")
    t.check("a folder with no board: those run lately", (first_command(out[-2]), out[-1]), ("Show Problems", "the last you picked \u00b7 used 2 times"))
    t.check("something typed: the best match, and why", last(t, search + "text:show build;findfoot"), "matches what is typed \u00b7 picked lately \u00b7 used once")
    setup(t, "blit.opt.editor.likeliest_first = false\n")
    first = board(search + "finddump;findfoot")
    t.check("editor.likeliest_first off: always the same order, whatever is open or was run", (titles(first[-2]), first[-1], "Flash the board" in first[-2], "Show Problems" in first[-2]), (titles(last(t, search + "finddump")), "", False, False))


def test_a_menu_by_use(t):
    # The editor's right-click menu: as written until an item is picked again
    # and again; each group together; "?" says why.
    setup(t)
    menu = "frame;rclick:@1,2;"
    written = "menu editor: >Paste | Select all | - | Add or remove a breakpoint"
    t.check("as written", last(t, menu + "contextdump"), written)
    # The padding above its first item is no item: a click there runs none.
    # (Its corner is where the right click was.)
    t.check("a click on its top edge: nothing run, still open", last(t, menu + "frame;click:@1,2;frame;contextdump"), written)
    for _ in range(2):
        lines(t, menu + "contextpick:Add or remove a breakpoint")
    t.check("picked twice: still", last(t, menu + "contextdump"), written)
    lines(t, menu + "contextpick:Add or remove a breakpoint")
    t.check("three times: first, its group with it", last(t, menu + "contextdump"), "menu editor: >Add or remove a breakpoint | - | Paste | Select all")
    t.check("? says why, and again puts the keys back", lines(t, menu + "key:shift+/;contextdump;key:shift+/;contextdump")[-2:],
            ["menu editor: >Add or remove a breakpoint (used 3 times) | - | Paste (in blit's own order) | Select all (in blit's own order)", "menu editor: >Add or remove a breakpoint | - | Paste | Select all"])
    t.check("counted apart from the commands", rows(t, "SELECT title, runs FROM item_use"), [("editor: Add or remove a breakpoint", 3)])
    t.check("text selected: what is done to it first", last(t, "frame;key:cmd+a;rclick:@1,2;contextdump").split(" | ")[0], "menu editor: >Cut")
    setup(t, "blit.opt.editor.likeliest_first = false\n")
    t.check("editor.likeliest_first off: as written", last(t, menu + "contextdump"), written)
    setup(t)
    lines(t, "command:Forget the command counts and answers")
    t.check("forgotten with the commands' counts", rows(t, "SELECT count(*) FROM item_use"), [(0,)])


def test_the_most_used(t):
    setup(t)
    lines(t, ";".join(["command:Show or hide the side panel"] * 4 + ["key:cmd+b"]))
    out = last(t, "command:Show the commands you use most;frame;" + TEXT)
    key = "Cmd+B" if t.mac else "Ctrl+B"
    t.check("the most used, with its key", "     5  Show or hide the side panel  (" + key in out, True)
    t.check("run from the search though it has a key", "Show or hide the side panel: " + key in out and "4 times from the search, 1 time by its key" in out, True)
    out = last(t, "command:Forget the command counts and answers;command:Show the commands you use most;frame;" + TEXT)
    t.check("forgotten", "side panel" in out, False)
    setup(t, "blit.opt.history.commands = false\n")
    lines(t, "command:Show or hide the side panel")
    t.check("history.commands off: not counted", rows(t, "SELECT count(*) FROM command_use WHERE title = 'Show or hide the side panel'"), [(0,)])


ASK = "command:Open a man page;text:%s;key:Return"


def test_answers(t):
    setup(t)
    lines(t, ASK % "ls" + ";frame;" + ASK % "cat")
    got = [x for x in lines(t, "command:Open a man page;key:Up;finddump;key:Up;finddump;key:Up;finddump;key:Down;finddump;key:Down;finddump") if x.startswith("input")]
    t.check("Up: the answers before, the latest first; Down: back", [g.split("[", 1)[-1].split("]")[0] for g in got], ["cat", "ls", "ls", "cat", ""])
    got = last(t, "command:Open a man page;text:dr;key:Up;key:Down;finddump")
    t.check("what was being typed comes back", "[dr]" in got, True)
    got = last(t, "command:Search the history;key:Up;finddump")
    t.check("another question has none of them", "cat" in got, False)
    setup(t, "blit.opt.history.answers = false\n")
    t.check("history.answers off: none offered", "[]" in last(t, "command:Open a man page;key:Up;finddump"), True)


KEEP = "command:Save perspective as;text:%s;key:Return;frame;"
WRONG = "A perspective's name is a word or a few, with no slash"


def test_a_wrong_answer_keeps_the_line(t):
    """Refused, the line is there as it was, the reason under it, until it is right or given up."""
    setup(t)
    got = lines(t, KEEP % "a/b" + "finddump;findfoot;toastdump")
    t.check("open, with what was typed and why", ("[a/b]" in got[0], "(%s)" % WRONG in got[0]), (True, True))
    t.check("the reason under it, and no message", (WRONG in got[1], any(WRONG in x for x in got[2:])), (True, False))
    got = last(t, KEEP % "a/b" + "text:one;key:Return;frame;finddump;command:Switch perspective;frame;finddump")
    t.check("typed over, and taken", "pick" in got and "one" in got and "a/b" not in got, True)
    got = last(t, KEEP % "a/b" + "key:End;key:BackSpace;key:BackSpace;key:Return;frame;command:Switch perspective;frame;finddump")
    t.check("or changed where it is wrong", " a " in got.replace("(", " ").replace("|", " ").replace(">", " "), True)
    got = lines(t, KEEP % "a/b" + "key:Return;frame;finddump;key:Escape;finddump")
    t.check("refused again, then given up", (WRONG in got[-2], got[-1]), (True, "closed"))


def test_up_after_a_wrong_answer(t):
    setup(t)
    lines(t, KEEP % "one" + KEEP % "two")
    box = lambda script: [g.split("[", 1)[-1].split("]")[0] for g in lines(t, script) if g.startswith("input")]
    t.check("Up brings back the earlier answers in the line kept open", box(KEEP % "a/b" + "key:Up;finddump;key:Up;finddump;key:Down;key:Down;finddump"), ["two", "one", "a/b"])
    t.check("the wrong one is not among them, here or later", box(KEEP % "a/b" + "key:Escape;command:Save perspective as;key:Up;finddump"), ["two"])
    t.check("nor in the file", rows(t, "SELECT answer FROM ask_history WHERE answer = 'a/b'"), [])
    got = last(t, KEEP % "a/b" + "text:three;key:Return;frame;key:cmd+shift+';frame;finddump")
    t.check("the command repeated has the one taken", "[three]" in got, True)


def test_wrong_answers_of_other_kinds(t):
    setup(t)
    got = last(t, "command:Open a packet capture;key:cmd+a;text:%s;key:Return;frame;finddump" % t.path("work/notes.txt"))
    t.check("a file: the box with its path, and why", ("notes.txt" in got.split("(notes")[0], "(notes.txt is not a packet capture (pcap or pcapng))" in got), (True, True))
    got = lines(t, "command:Generate a table or test data;text:nonsense;key:Return;frame;finddump;findfoot")
    t.check("typed in a list: the list, with what was typed", (got[-2].startswith("pick [nonsense]"), "nonsense" in got[-1]), (True, True))
    # One a program has to check: the line again once that has said why, unless another is open by then.
    got = last(t, "command:Try a regular expression (Python's re);text:(a;key:Return;settle;frame;finddump")
    t.check("checked by a program", ("[(a]" in got, "does not compile: missing )" in got), (True, True))
    got = lines(t, "command:Try a regular expression (Python's re);text:(a;key:Return;command:Save perspective as;text:x;settle;frame;finddump;toastdump")
    t.check("another question open by then: left alone, and a message", ("[x]" in got[-2], "does not compile" in got[-1]), (True, True))
    got = lines(t, "command:Try a regular expression (Python's re);text:(a;key:Return;text:x;settle;frame;finddump;toastdump")
    t.check("text typed on in the file: the same", (got[-2], "does not compile" in got[-1]), ("closed", True))


def test_one_forgotten(t):
    """Shift+Delete on an answer, or a search, brought back: that one is gone, here and from the file."""
    setup(t)
    for a in ("ls", "sed", "cat"):
        lines(t, ASK % a)
    box = lambda script: [g.split("[", 1)[-1].split("]")[0] for g in lines(t, script) if g.startswith(("input", "names"))]
    t.check("nothing brought back: nothing to forget", box("command:Open a man page;text:dr;key:shift+Delete;finddump"), ["dr"])
    t.check("the one shown goes, the next older in its place", box("command:Open a man page;key:Up;key:Up;finddump;key:shift+Delete;finddump;key:Up;key:Down;finddump"), ["sed", "ls", "cat"])
    t.check("still gone in another run", box("command:Open a man page;key:Up;finddump;key:Up;finddump;key:Up;finddump"), ["cat", "ls", "ls"])
    t.check("one changed since is not forgotten", box("command:Open a man page;key:Up;text:x;key:shift+Delete;finddump;key:Escape;command:Open a man page;key:Up;finddump"), ["catx", "cat"])
    t.write("alpha.txt", "a\n")
    t.write("beta.txt", "b\n")
    for n in ("alpha", "beta"):
        lines(t, "workdir:%s;key:cmd+P;text:%s;key:Return;frame" % (t.dir, n))
    names = [g.split("[", 1)[-1].split("]")[0] for g in lines(t, "workdir:%s;key:cmd+P;key:alt+Up;finddump;key:shift+Delete;finddump" % t.dir) if "[" in g]
    t.check("a search brought back: the same", names, ["beta", "alpha"])
    t.check("still gone in another run", "[alpha]" in last(t, "workdir:%s;key:cmd+P;key:alt+Up;finddump" % t.dir), True)


def test_secrets_are_not_kept(t):
    setup(t)
    lines(t, "command:Join a shared session;text:127.0.0.1:1#s3cret-token;key:Return;frame")
    lines(t, "command:Open documentation at an address;text:http://127.0.0.1:1/?token=s3cret;key:Return;frame")
    kept = rows(t, "SELECT answer FROM ask_history")
    t.check("a token's question, and an address with a token in it: not kept", [r for r in kept if "s3cret" in r[0]], [])
    with open(t.path("state/state.db"), "rb") as f:
        t.check("nowhere in the file", b"s3cret" in f.read(), False)


def test_repeat(t):
    setup(t, "n = 0 blit.command('Hello', function() n = n + 1 blit.notify('hello ' .. n) end, { title = 'Say hello' })\n")
    t.check("nothing to repeat yet", "No command to repeat yet" in " ".join(lines(t, "key:cmd+';toastdump")), True)
    said = " ".join(lines(t, "command:Say hello;frame;command:Dismiss the messages;key:cmd+';key:cmd+';frame"))
    t.check("the last command again, twice, a message put away between", "hello 3" in said and "hello 4" not in said, True)
    # One with a question: answered as it was.
    got = lines(t, ASK % "ls" + ";frame;key:cmd+';frame;finddump")
    t.check("repeated: its question not shown", got[-1:] == ["closed"], True)
    got = last(t, ASK % "ls" + ";frame;key:cmd+shift+';frame;finddump")
    t.check("the other one: the question, filled in", "[ls]" in got, True)
    got = last(t, ASK % "ls" + ";frame;key:cmd+shift+';key:Escape;key:cmd+shift+';frame;finddump")
    t.check("given up, and asked again: still there", "[ls]" in got, True)


def test_repeat_is_careful(t):
    # A list whose question is whether to delete: shown again, nothing chosen for anyone.
    setup(t)
    keep = "command:Save perspective as;text:%s;key:Return;frame"
    first = keep % "one" + ";" + keep % "two" + ";command:Delete perspective;key:Return;frame"
    got = last(t, first + ";key:cmd+';frame;finddump")
    t.check("the list to delete from is shown, not answered", got.startswith("pick"), True)


def test_repeat_several_rows(t):
    # Several rows of a list, marked: repeated, the same rows (by what they
    # say, wherever they are now); if one is gone,
    # the list again with none marked; never other rows.
    setup(t, "function say(...) for _, m in ipairs({...}) do blit.notify(m) end end\n")
    muted = "lua:io.stderr:write('muted: ' .. table.concat(blit.opt.notify.muted, ',') .. '\\n')"
    unmute = "lua:blit.run('Unmute messages\u2026') blit.feed('%s<CR>');frame;frame;"  # (a script's: not the command repeated)

    def ran(script):  # (what is muted stays so in overrides.conf: each run afresh)
        if os.path.exists(t.path("overrides.conf")):
            os.remove(t.path("overrides.conf"))
        return [x for x in lines(t, script) if x.startswith(("muted: ", "pick", "closed")) or "marked" in x or x == ""]

    three = "lua:say('kind apple', 'kind berry', 'kind cherry');frame;"
    # (The newest is first: cherry, berry, apple. The first two are marked.)
    for how, mark in ("Tab", "key:Tab;key:Tab"), ("the marking key", "key:alt+M;key:alt+M"):
        setup(t, "function say(...) for _, m in ipairs({...}) do blit.notify(m) end end\n")
        two = three + "command:Mute messages like;text:kind;frame;" + mark + ";key:Return;frame;"
        again = two + muted + ";" + unmute % "<Tab><Tab>" + muted + ";lua:say('kind damson', 'kind elder');frame;"
        got = ran(again + "key:cmd+';frame;" + muted + ";finddump")
        t.check("%s: the same two, though others come before them now" % how, (sorted(got[0][7:].split(",")), got[1], sorted(got[2][7:].split(",")), got[3]), (["kind berry", "kind cherry"], "muted: ", ["kind berry", "kind cherry"], "closed"))
        got = ran(again + "key:cmd+shift+';frame;finddump;findfoot;" + muted)
        t.check("%s: asking again: the list, the two marked, nothing done" % how, (got[-3].startswith("pick"), "2 marked" in got[-2], got[-1]), (True, True, "muted: "))
        got = ran(again + "key:cmd+shift+';frame;key:Return;frame;" + muted)
        t.check("%s: and Enter takes them" % how, sorted(got[-1][7:].split(",")), ["kind berry", "kind cherry"])
        got = ran(two + unmute % "" + muted + ";key:cmd+';frame;finddump;findfoot;" + muted)
        t.check("%s: one of them gone: the list, none marked, nothing done" % how, (len(got[0].split(",")), got[-3].startswith("pick"), "marked" in got[-2], got[-1] == got[0]), (1, True, False, True))
    # And where it deletes, nothing is marked for anyone.
    keep = "command:Save perspective as;text:%s;key:Return;frame;"
    got = lines(t, "".join(keep % n for n in ("one", "two", "three", "four")) + "command:Delete perspective;frame;key:Tab;key:Tab;key:Return;frame;key:cmd+';frame;finddump;findfoot")
    t.check("a list to delete from: shown, none marked, the two others still there", (got[-2].startswith("pick [] 2 "), "marked" in got[-1]), (True, False))


def test_why(t):
    setup(t)
    key = "Cmd+B" if t.mac else "Ctrl+B"
    got = " ".join(lines(t, "key:cmd+b;openwhy"))
    t.check("a command's key", 'opened just now: you ran the command "Show or hide the side panel" with %s.' % key in got, True)
    got = " ".join(lines(t, "command:Show the commands you use most;openwhy"))
    t.check("from the command search", 'The tab "Commands used" opened just now: you ran the command "Show the commands you use most" from the command search.' in got, True)
    got = " ".join(lines(t, "lua:blit.open('%s');openwhy" % t.path("work/other.txt")))
    t.check("a script", 'The tab "other.txt" opened just now: Lua you ran opened it' in got, True)
    got = " ".join(lines(t, "openwhy"))
    t.check("the file blit was given", 'The tab "notes.txt" opened' in got and "blit started with it" in got, True)
    setup(t, "blit.opt.panel.open = true\n")
    got = " ".join(lines(t, "openwhy"))
    t.check("the panel at the start, and its setting", "blit started with it. blit.opt.panel.open = false stops that." in got, True)
    got = " ".join(lines(t, "command:Why did this open?;frame;" + TEXT))
    t.check("the command: a tab that says so", 'blit.opt.panel.open = false stops that.' in got, True)


def test_why_right_and_bottom(t):
    # The tool window on the right and the panel along the bottom.
    setup(t)
    t.env["BLIT_TERM_SHELL"] = "exec env PS1='$ ' /bin/sh -i"
    right = "The %s tool window on the right opened just now: "
    got = " ".join(lines(t, "command:Show or hide the Inspector;frame;openwhy"))
    t.check("the right one, by a command", right % "Inspector" + 'you ran the command "Show or hide the Inspector" from the command search.' in got, True)
    got = " ".join(lines(t, "lua:blit.run('Show or hide the Inspector');frame;openwhy"))
    t.check("by a script", right % "Inspector" + "Lua you ran opened it" in got, True)
    probe = drive.Layout(t.once("workdir:%s;frame;layoutdump" % t.path("work"), t.path("work/notes.txt"), size="1200x700"))
    got = " ".join(lines(t, "frame;click:%d,115;release;frame;right:?;openwhy" % (sum(probe.right) // 2)))  # (the strip's second button)
    t.check("by its button in the strip", "right: outline" in got and right % "Outline" + "you clicked." in got, True)
    setup(t, 'blit.panel.add("tools", { side = "right", title = "Tools", rows = { "hammer" } })\n')
    got = " ".join(lines(t, "lua:blit.panel.show('tools');frame;openwhy"))
    t.check("a plugin's own", right % "Tools" + "Lua you ran opened it" in got, True)
    setup(t)
    bottom = "The panel along the bottom opened just now: "
    got = " ".join(lines(t, "keyof:Show or hide the terminal;frame;openwhy"))
    t.check("the bottom one, by its key", bottom + 'you ran the command "Show or hide the terminal" with Ctrl+`.' in got, True)
    got = " ".join(lines(t, "command:Show or hide the terminal;frame;openwhy"))
    t.check("from the search", bottom + 'you ran the command "Show or hide the terminal" from the command search.' in got, True)
    got = " ".join(lines(t, "lua:blit.run('Show or hide the terminal');frame;openwhy"))
    t.check("by a script", bottom + "Lua you ran opened it" in got, True)
    got = " ".join(lines(t, "command:Problems in the drawer;frame;openwhy"))
    t.check("the drawer", 'The drawer opened just now: you ran the command "Problems in the drawer" from the command search.' in got, True)


def test_why_by_itself(t):
    # What blit opens by itself: Problems when a build fails (the session's tabs: tests/drive/session.py).
    setup(t)
    t.write("work/a.c", "int a;\n")
    t.write("work/Makefile", 'errs:\n\t@echo "a.c:1:5: error: bad"; exit 1\n')
    got = " ".join(lines(t, "frame;buildrun:make errs;buildwait;frame;frame;openwhy"))
    t.check("Problems, after a build that failed", "The side panel's Problems tab opened just now: the build ended with errors, and Problems lists them. blit.opt.editor.toolbar = false" in got, True)


def test_wrong_names_and_keys(t):
    setup(t, "\n".join([
        "blit.keys['Show Biuld'] = '<C-S-F9>'",
        "blit.keys['Show Build'] = '<C-S-F8>'",
        "blit.keys['Show Problems'] = '<S-C-F8>'",
        "blit.keys['Show Git'] = 'x'",
        "blit.keys['Compare with another image\u2026'] = '<C-S-F7>'",
        "blit.map('n', '<C-!>', ':w<CR>')",
        "blit.map('n', '<F9>', ':NoSuchThing<CR>')",
        "blit.map('n', '<F10>', ':w<CR>')",
        "blit.map('n', '<F10>', ':wa<CR>')",
        "blit.menu.add('zq', 'Nothing', 'Show Porblems')",
        "blit.notify('the end of init.lua')",
    ]) + "\n")
    all_ = lines(t, "command:Show the key conflicts;frame;" + TEXT)
    t.check("the rest of init.lua still runs", "the end of init.lua" in " ".join(all_), True)
    out = all_[-1]
    for what, want in {
        "a name that is none, with the nearest": 'init.lua:4: blit.keys: no command is called "Show Biuld" (the nearest: "Show Build")',
        "a name it had": '"Compare with another image\u2026" is called "Compare the firmware image with another build\u2026" now',
        "a key with no Ctrl": 'init.lua:7: blit.keys["Show Git"]: "x" has no Ctrl, Alt or Cmd',
        "a chord given twice": 'init.lua:6: <S-C-F8> is given to "Show Problems", and was to "Show Build" at init.lua:5: only the last has it',
        "a chord that never comes": "init.lua:9: blit.map <C-!> never comes",
        "a mapping's command that is none": "init.lua:10: blit.map <F9> types :NoSuchThing, and there is no such command",
        "a mapping made twice": "init.lua:12 over init.lua:11",
        "a menu's": 'init.lua:13: blit.menu.add: no command is called "Show Porblems" (the nearest: "Show Problems")',
    }.items():
        t.check(what, want if want in out else out, want)


def test_key_conflicts_in_problems(t):
    """Each at the line that made it, and kept as init.lua is now once it is saved."""
    setup(t, "\n".join([
        "blit.opt.editor.modal = true",
        "blit.map('n', 'gx', function() end)",
        "blit.map('n', 'gxy', function() end)",
        "blit.map('n', '\\\\q', function() end)",
        "blit.map('n', 'Q', function() end)",
    ]) + "\n")
    init = t.path("init.lua")
    listed = lambda b: [l.strip(" >\u25b8") for l in b.last("frame;problemsdump").split(" | ")[1:]]
    lines_of = lambda l: [re.match(r"W (\d+)", x).group(1) + (" waits" if " waits " in x else " never runs" if "never runs" in x else " over Vim's" if "over Vim's own" in x else " ?") for x in l if x.startswith("W ")]
    b = t.blit(t.path("work/notes.txt"))
    first = next(i for i, l in enumerate(open(init), 1) if "'gx'" in l)
    faults = ["%d waits" % first, "%d never runs" % (first + 2)]
    t.check("nothing is said of them as blit starts", [l for l in listed(b) if "Key conflicts" in l], [])
    b("command:Show the key conflicts;frame")
    got = listed(b)
    t.check("a set of their own, in init.lua", (got[0].startswith("Key conflicts "), got[1].startswith("file ") and got[1].endswith("init.lua")), (True, True))
    t.check("one that waits, one that never runs, one over Vim's key", [x for x in lines_of(got) if " ?" not in x], faults + ["%d over Vim's" % (first + 3)])
    got = b.last("key:F8;frame;lua:print(blit.info().name, (blit.cursor()))").split("\t")
    t.check("F8 goes to the line", got, ["blit: init.lua", str(first)])
    b.close()
    # Saved with a new one, and nothing asked: those that are wrong, not those that are meant.
    b = t.blit(init)
    b("vim:gg/gxy<CR>dd;save;settle;frame")
    t.check("saved: those that wait or never run", lines_of(listed(b)), ["%d never runs" % (first + 1)])
    b("vim:gg/q'<CR>dd;save;settle;frame")
    t.check("put right: gone", [l for l in listed(b) if "Key conflicts" in l], [])


def test_keys_given_as_blit_starts(t):
    # init.lua runs before the commands are made: its blit.keys are given once they are.
    setup(t, "blit.keys['Show Build'] = '<C-S-F8>'\n")
    t.check("the key init.lua gave", "Show Build (Ctrl+Shift+F8)" in last(t, "key:cmd+shift+p;text:show build;finddump"), True)
