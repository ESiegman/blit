"""The settings screen: every setting with its value, changed in place and
written into init.lua as lines, through scripted keys.
"""

import os
import re

BASE = "blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\nblit.opt.git.enabled = false"
LIGATURES = "font.ligatures true draw -> != => <= and friends joined, if the font can"
FAMILY = 'font.family "" A family name ("JetBrains Mono") or the path of a font file.'
FEATURES = 'blit.opt.font.features = {\n    "ss01",  -- stylistic set 1\n}'


def setup(t):
    t.write("a.txt", "hello\n")


def init_lines(t):
    with open(t.path("init.lua")) as f:
        return f.read().split("\n")[:-1]


def case(t, name, init, script, line, after=None):
    """init.lua made as INIT, the script run, the settings tab's line under
    the cursor then as LINE (spaces squeezed), and init.lua's lines with
    blit.opt in them as AFTER."""
    t.write("init.lua", init + "\n")
    out = [l for l in t.once(script + ";frame;settingsdump", t.path("a.txt"), size="1200x800") if l.startswith("settings:") or l.startswith("no settings")]
    got = re.sub(r"^settings: [0-9]* items, line: ", "", re.sub(" +", " ", out[-1] if out else ""))
    got = re.sub(r" init\.lua:[0-9]+ \u00b7 | init\.lua:[0-9]+$", " ", got).rstrip() if "where" not in name else got  # (where it was set: test_where_each_was_set)
    keep = [l for l in init_lines(t) if re.search(r"blit\.opt\.", l) and not re.search(r"lsp.enabled = false|editor.modal = false|git.enabled = false", l)]
    told = "".join(re.sub(" +", " ", l) + "|" for l in keep)
    if t.printing:
        print("%s\n    %s\n    %s" % (name, got, told))
        return
    t.check(name, got, line)
    if after is not None:
        t.check(name + " (init.lua)", told, after)


def whole(t, name, want):
    """init.lua after the base's lines, its lines joined by "|"."""
    t.check(name + " (init.lua)", "".join(l + "|" for l in init_lines(t)[3:]), want)


def test_changed_in_place(t):
    setup(t)
    case(t, "it opens on the first setting", BASE, "settingsopen", FAMILY, "")
    case(t, "Enter flips a switch, written into init.lua", BASE, "settingsopen:font.ligatures;key:Return", LIGATURES, "blit.opt.font.ligatures = true|")
    case(t, "flipped back: the line changed, not another added", BASE + "\nblit.opt.font.ligatures = true", "settingsopen:font.ligatures;key:Return", "font.ligatures false draw -> != => <= and friends joined, if the font can", "blit.opt.font.ligatures = false|")
    case(t, "Space only moves: init.lua as it was", BASE + "\nblit.opt.font.size = 16", "settingsopen:font.size;key:Space", "font.size 16 points", "blit.opt.font.size = 16|")
    case(t, "d: back to the default, asked first", BASE + "\nblit.opt.font.size = 16", "settingsopen:font.size;key:d", "font.size 13 points", "-- blit.opt.font.size = 16|")
    case(t, "a setting of a few words: picked from them", BASE, "settingsopen:look.reduce_motion;key:Return;text:off;key:Return",
         'look.reduce_motion "off" "on": nothing moves (no fades, glides or eased scrolling); "system": as the desktop\'s setting is', 'blit.opt.look.reduce_motion = "off"|')
    case(t, "a number typed", BASE, "settingsopen:font.size;key:Return;key:Backspace;key:Backspace;text:16;key:Return", "font.size 16 points", "blit.opt.font.size = 16|")
    case(t, "not a number: nothing written", BASE, "settingsopen:font.size;key:Return;text:x;key:Return", "font.size 13 points", "")
    case(t, "a list typed, with commas", BASE, "settingsopen:font.features;key:Return;text:ss01, zero;key:Return", 'font.features { "ss01", "zero" } OpenType features, for example { "ss01", "zero" }', 'blit.opt.font.features = { "ss01", "zero" }|')
    case(t, "Delete: back to the default, the line commented out", BASE + "\nblit.opt.font.size = 16", "settingsopen:font.size;key:Delete", "font.size 13 points", "-- blit.opt.font.size = 16|")


def test_init_lua_written_by_hand(t):
    # init.lua written by hand, in less usual ways: a table over several lines
    # (all of it changed, or commented out), two settings on one line (the
    # other kept), a setting inside a long comment (which sets nothing).
    setup(t)
    case(
        t,
        "a table over several lines, changed: all of it",
        BASE + "\n" + FEATURES + "\nblit.opt.font.size = 15",
        "settingsopen:font.features;key:Return;key:Backspace;key:Backspace;key:Backspace;key:Backspace;text:zero;key:Return",
        'font.features { "zero" } OpenType features, for example { "ss01", "zero" }',
    )
    whole(t, "a table over several lines, changed", 'blit.opt.font.features = { "zero" }|blit.opt.font.size = 15|')
    case(t, "a table over several lines, back to the default: all of it commented out", BASE + "\n" + FEATURES + "\nblit.opt.font.size = 15", "settingsopen:font.features;key:Delete", 'font.features {} OpenType features, for example { "ss01", "zero" }')
    whole(t, "a table over several lines, commented out", '-- blit.opt.font.features = {|    -- "ss01",  -- stylistic set 1|-- }|blit.opt.font.size = 15|')
    case(t, "two settings on a line: the other kept", BASE + "\nblit.opt.font.size = 16; blit.opt.font.ligatures = true", "settingsopen:font.size;key:Return;key:Backspace;key:Backspace;text:18;key:Return", "font.size 18 points", "blit.opt.font.size = 18; blit.opt.font.ligatures = true|")
    case(
        t,
        "two settings on a line, one back to the default: the other kept, on a line of its own",
        BASE + "\nblit.opt.font.size = 16; blit.opt.font.ligatures = true",
        "settingsopen:font.size;key:Delete;settingsopen:font.ligatures",
        LIGATURES,
        "-- blit.opt.font.size = 16;|blit.opt.font.ligatures = true|",
    )
    case(
        t,
        "a setting inside a long comment: left there, the line added",
        BASE + "\n--[[\nblit.opt.font.size = 20\n]]",
        "settingsopen:font.size;key:Return;key:Backspace;key:Backspace;text:16;key:Return",
        "font.size 16 points",
        "blit.opt.font.size = 20|blit.opt.font.size = 16|",
    )


def test_the_template(t):
    # The template as init.lua: its commented-out line taken in, its comment
    # kept in its column.
    setup(t)
    with open(os.path.join(t.here, "..", "init.example.lua")) as f:
        tmpl = f.read().rstrip("\n")
    case(t, "the template's line taken in, its comment kept", tmpl + "\n" + BASE, "settingsopen:font.ligatures;key:Return", LIGATURES)
    if not t.printing:
        lines = [l for l in init_lines(t) if re.search("font.ligatures", l)]
        t.check("the template line", lines[-1] if lines else "", "blit.opt.font.ligatures = true         -- draw -> != => <= and friends joined, if the font can")
        t.check("the template line: another added", len(lines), 1)


def test_init_lua_open_with_changes(t):
    # init.lua open with changes not saved: the line goes there, not saved.
    setup(t)
    t.write("init.lua", BASE + "\n")
    out = t.once("open:%s;key:cmd+Down;text:-- mine;settingsopen:font.ligatures;key:Return;frame" % t.path("init.lua"), t.path("a.txt"), size="1200x800")
    if not t.printing:
        t.check("init.lua with changes not saved was saved", any("font.ligatures" in l for l in init_lines(t)), False)
        t.check("init.lua with changes not saved: not said (%s)" % " | ".join(out[-3:]), any("changes not saved" in l for l in out), True)
    case(t, "after Enter, the next key is still the next key (a search here)", BASE + "\nblit.opt.editor.modal = true", "settingsopen:font.ligatures;key:Return;text:/font.size;key:Return", "font.size 13 points")
    case(
        t,
        "Enter after :set: init.lua already says so, and is what counts again",
        BASE + "\nblit.opt.editor.modal = true\nblit.opt.font.ligatures = true",
        "vim::set noligatures<CR>;settingsopen:font.ligatures;key:Return",
        LIGATURES,
        "blit.opt.editor.modal = true|blit.opt.font.ligatures = true|",
    )


def test_wherever_a_statement_can_start(t):
    # Wherever a statement can start: inside an if (changed there, or
    # commented out with what follows it on a line of its own), after another
    # statement with nothing between them, and a value as far as Lua's grammar
    # takes it (an expression over lines, a call).
    setup(t)
    to18 = "settingsopen:font.size;key:Return;key:Backspace;key:Backspace;text:18;key:Return"
    case(t, "a setting inside an if, changed: there", BASE + "\nif true then blit.opt.font.size = 16 end", to18, "font.size 18 points")
    whole(t, "a setting inside an if, changed", "if true then blit.opt.font.size = 18 end|")
    case(t, "a setting inside an if, back to the default: commented out", BASE + "\nif true then blit.opt.font.size = 16 end", "settingsopen:font.size;key:Delete", "font.size 13 points")
    whole(t, "a setting inside an if, commented out", "if true then -- blit.opt.font.size = 16|end|")
    two = BASE + "\nblit.opt.font.size = 16 blit.opt.font.ligatures = true"
    case(t, "two statements with nothing between them, one changed: the other kept", two, to18 + ";settingsopen:font.ligatures", LIGATURES)
    whole(t, "two statements with nothing between them, one changed", "blit.opt.font.size = 18 blit.opt.font.ligatures = true|")
    case(t, "two statements with nothing between them, the second back to the default", two, "settingsopen:font.ligatures;key:Delete;settingsopen:font.size", "font.size 16 points")
    whole(t, "two statements with nothing between them, the second commented out", "blit.opt.font.size = 16 -- blit.opt.font.ligatures = true|")
    case(t, "two statements with nothing between them, the first back to the default", two, "settingsopen:font.size;key:Delete;settingsopen:font.ligatures", LIGATURES)
    whole(t, "two statements with nothing between them, the first commented out", "-- blit.opt.font.size = 16|blit.opt.font.ligatures = true|")
    case(t, "an expression over two lines, changed: all of it", BASE + "\nblit.opt.font.size = 10 +\n    6 blit.opt.font.ligatures = true -- mine", to18 + ";settingsopen:font.ligatures", LIGATURES)
    whole(t, "an expression over two lines, changed", "blit.opt.font.size = 18 blit.opt.font.ligatures = true -- mine|")
    case(t, "a call with a table, back to the default", BASE + '\nblit.opt.font.family = string.format("%s", { "x" }) [[x]] blit.opt.font.size = 15', "settingsopen:font.family;key:Delete;settingsopen:font.size", "font.size 15 points")
    whole(t, "a call with a table, commented out", '-- blit.opt.font.family = string.format("%s", { "x" }) [[x]]|blit.opt.font.size = 15|')


def test_set_where_the_screen_cannot_find_it(t):
    # Set where the screen cannot find it (through a table of its own): Delete
    # leaves it, and says why.
    setup(t)
    t.write("init.lua", BASE + "\nlocal font = blit.opt.font\nfont.size = 16\n")
    out = t.once("settingsopen:font.size;key:Delete;frame;settingsdump", t.path("a.txt"), size="1200x800")
    if not t.printing:
        t.check("Delete on a setting set through a table of its own: not said (%s)" % " | ".join(out[-3:]), any("font.size is set in init.lua where the screen cannot change it" in l for l in out), True)
    case(t, "Cmd+, opens it", BASE, "key:cmd+,", FAMILY)


def test_where_each_was_set(t):
    # Where each setting was set, after its value: init.lua's line, or the
    # project's own .blit/init.lua's (run when the working folder is the
    # project's, its settings over init.lua's; taken away when the working
    # folder is another).
    setup(t)
    t.write("init.lua", BASE + "\nblit.opt.font.size = 15\nblit.opt.editor.tab_width = 6\n")
    t.write("proj/.blit/init.lua", "-- the project's\nblit.opt.editor.tab_width = 3\n")
    t.write("other/x.txt", "x\n")
    got = t.once("frame;settingsopen:font.size;frame;settingsdump", t.path("a.txt"), size="1200x800")
    line = re.sub(" +", " ", [l for l in got if l.startswith("settings:")][-1])
    t.check("init.lua's line, after the value", line.split("line: ")[1], "font.size 15 init.lua:4 \u00b7 points")
    got = [l for l in t.once("workdir:%s;frame;settle;lua:print(blit.opt.editor.tab_width);settingsopen:editor.tab_width;frame;settingsdump" % t.path("proj"), t.path("a.txt"), size="1200x800")]
    t.check("the project's .blit/init.lua: run, its setting over init.lua's", got[-2] if len(got) > 1 else "", "blit: 3")
    t.check("and said to be its", re.sub(" +", " ", got[-1]).split("line: ")[1].startswith("editor.tab_width 3 .blit/init.lua:2"), True)
    got = [l for l in t.once("workdir:%s;frame;settle;workdir:%s;frame;settle;lua:print(blit.opt.editor.tab_width)" % (t.path("proj"), t.path("other")), t.path("a.txt"), size="1200x800")]
    t.check("another working folder: the project's settings taken away, init.lua's again", got[-1] if got else "", "blit: 6")


def test_the_layers(t):
    # The system's init.lua (BLIT_SYSTEM_INIT stands in for
    # /etc/xdg/blit/init.lua) before the user's; a project's .blit/local.lua
    # after its .blit/init.lua; each value said to be the layer's that set
    # it, on the screen and by :set NAME?.
    setup(t)
    system = t.write("system/init.lua", "blit.opt.font.size = 17\nblit.opt.editor.tab_width = 5\n")
    t.write("init.lua", BASE + "\nblit.opt.editor.tab_width = 6\n")
    env = {"BLIT_SYSTEM_INIT": system}
    # (Wide enough that the file's path is beside the value, not wrapped
    # under it: a Mac's temporary folder is a long one.)
    got = t.once("frame;settingsopen:font.size;frame;settingsdump", t.path("a.txt"), size="3200x800", env=env)
    line = re.sub(" +", " ", [l for l in got if l.startswith("settings:")][-1])
    t.check("the system's, where the user's sets nothing", line.split("line: ")[1].replace(t.dir, "~"), "font.size 17 system ~/system/init.lua:1 · points")
    t.write("init.lua", "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.tab_width = 6\n")  # (Vim's modes, for :set)
    got = t.once("frame;lua:print(blit.opt.editor.tab_width);text::set editor.tab_width?;key:Return;vimdump", t.path("a.txt"), size="1200x800", env=env)
    t.check("the user's over the system's, and :set says so", [l.replace(t.dir, "~") for l in got[-2:]], ["blit: 6", "NORMAL | editor.tab_width=6 (set in init.lua:3) | 1:1 | hello"])
    t.write("proj/.blit/init.lua", "blit.opt.editor.tab_width = 3\n")
    t.write("proj/.blit/local.lua", "-- mine\nblit.opt.editor.tab_width = 2\n")
    got = t.once("workdir:%s;frame;settle;lua:print(blit.opt.editor.tab_width);text::set editor.tab_width?;key:Return;vimdump" % t.path("proj"), t.path("a.txt"), size="1200x800", env=env)
    t.check("the project's local.lua over its init.lua", got[-2:], ["blit: 2", "NORMAL | editor.tab_width=2 (set in .blit/local.lua:2) | 1:1 | hello"])
