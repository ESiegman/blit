"""The settings screen: every setting with its value, changed in place and
written into overrides.conf beside init.lua (read as data, never run; it
wins over init.lua, which is never rewritten), through scripted keys.
"""

import os
import re

BASE = "blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\nblit.opt.git.enabled = false"
LIGATURES = "font.ligatures true draw -> != => <= and friends joined, if the font can"
FAMILY = "font.family \"\" a monospace family's name, or a font file's path; empty: the system's own"
FEATURES = 'blit.opt.font.features = {\n    "ss01",  -- stylistic set 1\n}'


def setup(t):
    t.write("a.txt", "hello\n")


def init_lines(t):
    with open(t.path("init.lua")) as f:
        return f.read().split("\n")[:-1]


def override_lines(t):
    """overrides.conf's settings (not its comments or blank lines), joined by "|"."""
    path = t.path("overrides.conf")
    if not os.path.exists(path):
        return ""
    with open(path) as f:
        return "".join(l.rstrip("\n") + "|" for l in f if l.strip() and not l.startswith("#"))


def case(t, name, init, script, line, after=None, overrides=None):
    """init.lua made as INIT and overrides.conf as OVERRIDES (none: not
    there), the script run, the settings tab's line under the cursor then as
    LINE (spaces squeezed, where it was set left out), and overrides.conf's
    settings as AFTER. init.lua is never changed."""
    t.write("init.lua", init + "\n")
    path = t.path("overrides.conf")
    if overrides is None:
        if os.path.exists(path):
            os.remove(path)
    else:
        t.write("overrides.conf", overrides)
    out = [l for l in t.once(script + ";frame;settingsdump", t.path("a.txt"), size="1200x800") if l.startswith("settings:") or l.startswith("no settings")]
    got = re.sub(r"^settings: [0-9]* items, line: ", "", re.sub(" +", " ", out[-1] if out else ""))
    got = re.sub(r" (init\.lua|overrides\.conf):[0-9]+ \u00b7 | (init\.lua|overrides\.conf):[0-9]+$", " ", got).rstrip()
    told = override_lines(t)
    if t.printing:
        print("%s\n    %s\n    %s" % (name, got, told))
        return
    t.check(name, got, line)
    if after is not None:
        t.check(name + " (overrides.conf)", told, after)
    t.check(name + " (init.lua as it was)", "\n".join(init_lines(t)), init)


def test_changed_in_place(t):
    setup(t)
    case(t, "it opens on the first setting", BASE, "settingsopen", FAMILY, "")
    case(t, "Enter flips a switch, written into overrides.conf", BASE, "settingsopen:font.ligatures;key:Return", LIGATURES, "font.ligatures = true|")
    case(t, "flipped back over init.lua's: overrides.conf wins", BASE + "\nblit.opt.font.ligatures = true", "settingsopen:font.ligatures;key:Return", "font.ligatures false draw -> != => <= and friends joined, if the font can", "font.ligatures = false|")
    case(t, "flipped again: its line changed, not another added", BASE, "settingsopen:font.ligatures;key:Return", LIGATURES, "font.ligatures = true|", overrides="font.ligatures = false\n")
    case(t, "Space only moves", BASE + "\nblit.opt.font.size = 16", "settingsopen:font.size;key:Space", "font.size 16 the text's size, in points", "")
    case(t, "d: its line taken out, asked first", BASE, "settingsopen:font.size;key:d", "font.size 13 the text's size, in points", "", overrides="font.size = 16\n")
    case(t, "Delete: the same", BASE, "settingsopen:font.size;key:Delete", "font.size 13 the text's size, in points", "", overrides="font.size = 16\n")
    case(t, "Delete with init.lua's under it: init.lua's again", BASE + "\nblit.opt.font.size = 15", "settingsopen:font.size;key:Delete", "font.size 15 the text's size, in points", "", overrides="font.size = 16\n")
    case(t, "Delete with no line of its own: nothing changed", BASE + "\nblit.opt.font.size = 15", "settingsopen:font.size;key:Delete", "font.size 15 the text's size, in points", "")
    case(t, "a setting of a few words: picked from them", BASE, "settingsopen:look.reduce_motion;key:Return;text:off;key:Return",
         'look.reduce_motion "off" "on": nothing moves (no fades, glides or eased scrolling); "system": as the desktop\'s setting is', 'look.reduce_motion = "off"|')
    out = t.once("settingsopen:editor.clipboard;key:Return;finddump", t.path("a.txt"), size="1200x800")
    t.check("one of a few words that may be none: that one is offered by a name", ("(none)" in out[-1], "unnamedplus" in out[-1]), (True, True))
    case(t, "and written as none", BASE + "\nblit.opt.editor.clipboard = \"unnamed\"", "settingsopen:editor.clipboard;key:Return;text:(none);key:Return", 'editor.clipboard "" "unnamedplus": y, d and p with no register use the system clipboard (Vim\'s clipboard); "unnamed": "* (PRIMARY on Linux)', 'editor.clipboard = ""|')
    case(t, "a number typed", BASE, "settingsopen:font.size;key:Return;key:Backspace;key:Backspace;text:16;key:Return", "font.size 16 the text's size, in points", "font.size = 16|")
    case(t, "not a number: nothing written", BASE, "settingsopen:font.size;key:Return;text:x;key:Return", "font.size 13 the text's size, in points", "")
    case(t, "a list typed, with commas", BASE, "settingsopen:font.features;key:Return;text:ss01, zero;key:Return", 'font.features { "ss01", "zero" } OpenType features, for example { "ss01", "zero" }', 'font.features = { "ss01", "zero" }|')
    case(t, "kept in order of their keys, a comment of the user's kept", BASE, "settingsopen:font.size;key:Return;key:Backspace;key:Backspace;text:16;key:Return", "font.size 16 the text's size, in points",
         "editor.tab_width = 3|font.size = 16|look.rounding = 2|", overrides="# mine\neditor.tab_width = 3\nlook.rounding = 2\n")
    if not t.printing:
        with open(t.path("overrides.conf")) as f:
            t.check("the user's comment kept", f.read().startswith("# mine\n"), True)


def test_init_lua_left_alone(t):
    # init.lua written by hand, in less usual ways (a table over lines, two
    # settings on a line, a setting in a long comment): never rewritten; the
    # screen's change is overrides.conf's, which wins.
    setup(t)
    case(t, "a table over several lines: overrides.conf's wins", BASE + "\n" + FEATURES + "\nblit.opt.font.size = 15",
         "settingsopen:font.features;key:Return;key:Backspace;key:Backspace;key:Backspace;key:Backspace;text:zero;key:Return",
         'font.features { "zero" } OpenType features, for example { "ss01", "zero" }', 'font.features = { "zero" }|')
    case(t, "two settings on a line, one changed", BASE + "\nblit.opt.font.size = 16; blit.opt.font.ligatures = true",
         "settingsopen:font.size;key:Return;key:Backspace;key:Backspace;text:18;key:Return;settingsopen:font.size", "font.size 18 the text's size, in points", "font.size = 18|")
    case(t, "a setting inside a long comment: nothing", BASE + "\n--[[\nblit.opt.font.size = 20\n]]", "settingsopen:font.size", "font.size 13 the text's size, in points", "")


def test_where_it_comes_from(t):
    # Where the value comes from, beside it: overrides.conf's line over
    # init.lua's; with init.lua's under it, said when it is taken out.
    setup(t)
    t.write("init.lua", BASE + "\nblit.opt.font.size = 15\n")
    t.write("overrides.conf", "# mine\nfont.size = 17\n")
    out = t.once("frame;settingsopen:font.size;frame;settingsdump;key:Delete;frame;settingsdump", t.path("a.txt"), size="1200x800")
    lines = [re.sub(" +", " ", l).split("line: ")[1] for l in out if l.startswith("settings:")]
    t.check("overrides.conf's line, after the value", lines[0] if lines else "", "font.size 17 overrides.conf:2 \u00b7 the text's size, in points")
    t.check("taken out: init.lua's again", lines[-1] if lines else "", "font.size 15 init.lua:4 \u00b7 the text's size, in points")
    t.check("and said", any("font.size is still set in init.lua:4 (15)" in l for l in out), True)


def test_overrides_read_as_data(t):
    # overrides.conf read at the start (no init.lua at all), its lines that are
    # wrong said with their numbers, and read again when it changes on disk.
    setup(t)
    if os.path.exists(t.path("init.lua")):
        os.remove(t.path("init.lua"))
    t.write("overrides.conf", "font.size = 19\nthis is wrong\neditor.tab_width = four\nos.exit(1)\n")
    out = t.once("frame;lua:print(blit.opt.font.size)", t.path("a.txt"), size="1200x800")
    t.check("its setting, with no init.lua", out[-1] if out else "", "blit: 19")
    t.check("a line that is not key = value, by number", any("overrides.conf:2: a line that is not key = value" in l for l in out), True)
    t.check("a value that is not one", any("overrides.conf:3: editor.tab_width: not a value" in l for l in out), True)
    t.check("Lua is not run", any("overrides.conf:4: a line that is not key = value" in l for l in out), True)
    t.write("init.lua", BASE + "\nblit.opt.font.size = 14\n")
    path = t.path("overrides.conf")
    out = t.once("frame;lua:print(blit.opt.font.size);lua:local f = io.open('%s', 'w') f:write('font.size = 21\\n') f:close();focus;lua:print(blit.opt.font.size)" % path, t.path("a.txt"), size="1200x800")
    t.check("over init.lua's; changed on disk, read again", out[-2:], ["blit: 19", "blit: 21"])


def test_overrides_open_with_changes(t):
    # overrides.conf open with changes not saved: the line goes there, not saved.
    setup(t)
    t.write("init.lua", BASE + "\n")
    t.write("overrides.conf", "# mine\n")
    out = t.once("open:%s;key:cmd+Down;text:\n# more;settingsopen:font.ligatures;key:Return;frame" % t.path("overrides.conf"), t.path("a.txt"), size="1200x800")
    if not t.printing:
        t.check("not saved", override_lines(t), "")
        t.check("and said (%s)" % " | ".join(out[-3:]), any("overrides.conf has changes not saved" in l for l in out), True)


def test_o_opens_its_line(t):
    # o: overrides.conf at the setting's value where it has a line, else
    # init.lua at its.
    setup(t)
    t.write("init.lua", BASE + "\nblit.opt.editor.tab_width = 6\n")
    t.write("overrides.conf", "# mine\n\nfont.size = 17\n")
    show = "lua:local i = blit.info(0) print(i.name, blit.cursor())"
    out = t.once("settingsopen:font.size;key:o;frame;%s;settingsopen:editor.tab_width;key:o;frame;%s" % (show, show), t.path("a.txt"), size="1200x800")
    t.check("overrides.conf's line, else init.lua's", [l for l in out if l.startswith("blit: ")][-2:], ["blit: overrides.conf\t3\t13", "blit: init.lua\t4\t30"])


def test_set_where_the_screen_cannot_find_it(t):
    # Set in init.lua through a table of its own: Delete changes nothing, and
    # says where it is set.
    setup(t)
    t.write("init.lua", BASE + "\nlocal font = blit.opt.font\nfont.size = 16\n")
    out = t.once("settingsopen:font.size;key:Delete;frame;settingsdump", t.path("a.txt"), size="1200x800")
    if not t.printing:
        t.check("Delete on a setting init.lua sets: said (%s)" % " | ".join(out[-3:]), any("font.size has no line in overrides.conf; it is set in init.lua:5" in l for l in out), True)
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
    t.check("init.lua's line, after the value", line.split("line: ")[1], "font.size 15 init.lua:4 \u00b7 the text's size, in points")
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
    t.check("the system's, where the user's sets nothing", line.split("line: ")[1].replace(t.dir, "~"), "font.size 17 system ~/system/init.lua:1 · the text's size, in points")
    t.write("init.lua", "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.tab_width = 6\n")  # (Vim's modes, for :set)
    got = t.once("frame;lua:print(blit.opt.editor.tab_width);text::set editor.tab_width?;key:Return;vimdump", t.path("a.txt"), size="1200x800", env=env)
    t.check("the user's over the system's, and :set says so", [l.replace(t.dir, "~") for l in got[-2:]], ["blit: 6", "NORMAL | editor.tab_width=6 (set in init.lua:3) | 1:1 | hello"])
    t.write("proj/.blit/init.lua", "blit.opt.editor.tab_width = 3\n")
    t.write("proj/.blit/local.lua", "-- mine\nblit.opt.editor.tab_width = 2\n")
    got = t.once("workdir:%s;frame;settle;lua:print(blit.opt.editor.tab_width);text::set editor.tab_width?;key:Return;vimdump" % t.path("proj"), t.path("a.txt"), size="1200x800", env=env)
    t.check("the project's local.lua over its init.lua", got[-2:], ["blit: 2", "NORMAL | editor.tab_width=2 (set in .blit/local.lua:2) | 1:1 | hello"])


def squeezed(out):
    """Each settingsdump's line, its spaces squeezed."""
    return [re.sub(" +", " ", l).split("line: ", 1)[1] for l in out if l.startswith("settings:")]


def page(t, script, size="3600x800", file="a.txt", env=None):
    """The settings tab's text after SCRIPT, its lines with the spaces squeezed."""
    out = t.once(script + ";frame;lua:print(blit.text(blit.buf()))", t.path(file), size=size, env=env)
    text = "\n".join(out)
    return [re.sub(" +", " ", l).strip() for l in text[text.rindex("Enter changes the setting"):].split("\n")]


def test_only_what_is_changed(t):
    # C: the settings a file sets, or not at their defaults, each with where
    # it is set, under their headings alone; C again: every one. The cursor
    # stays on its setting where that is still shown.
    setup(t)
    t.write("init.lua", BASE + "\nblit.opt.font.size = 15\n")
    t.write("overrides.conf", "font.ligatures = true\n")
    got = page(t, "settingsopen:font.size;key:c")
    keys = [l.split(" ")[0] for l in got if re.match(r"[a-z_]+\.[a-z_.]+ ", l)]
    t.check("the changed ones, and no others", sorted(keys), ["editor.modal", "font.ligatures", "font.size", "git.enabled", "lsp.enabled"])
    t.check("each with where it is set", ([l for l in got if l.startswith("font.size ")][0].startswith("font.size 15 init.lua:4 \u00b7 "), [l for l in got if l.startswith("font.ligatures ")][0].startswith("font.ligatures true overrides.conf:1 \u00b7 ")), (True, True))
    t.check("how many, said", "Only what is changed: 5 settings." in got, True)
    t.check("no heading with nothing under it", "The theme" in got, False)
    out = t.once("settingsopen:font.size;key:c;frame;settingsdump;key:c;frame;settingsdump;settingsopen:font.style;key:c;frame;settingsdump;key:c;frame;settingsopen:theme.dark;settingsdump", t.path("a.txt"), size="1600x800")
    lines = [l.split(" ")[0] for l in squeezed(out)]
    t.check("the cursor on its setting, or the first there is", lines, ["font.size", "font.size", "font.size", "theme.dark"])
    t.write("init.lua", "")
    os.remove(t.path("overrides.conf"))
    t.check("nothing changed: said", "Nothing is changed: every setting is at its default." in page(t, "settingsopen;key:c"), True)


def test_editorconfig_named(t):
    # A setting the .editorconfig of the file last in front wins over: its
    # row says what it is for that file, and where that is said.
    setup(t)
    t.write("init.lua", BASE + "\nblit.opt.editor.tab_width = 6\n")
    t.write("ec/.editorconfig", "root = true\n[*]\nindent_style = space\nindent_size = 2\nmax_line_length = 90\n")
    t.write("ec/src/a.c", "int a;\n")
    t.write("ec/plain/.editorconfig", "root = true\n")
    t.write("ec/plain/b.c", "int b;\n")
    keys = ("editor.tab_width", "editor.indent_width", "editor.ruler", "editor.final_newline")
    dumps = ";".join("settingsopen:%s;frame;settingsdump" % k for k in keys)
    tab, indent, ruler, newline = squeezed(t.once("frame;" + dumps, t.path("ec/src/a.c"), size="1600x800"))
    t.check("tab width, its setting's own value and source after it", tab.startswith("editor.tab_width 6 ../.editorconfig:4 makes it 2 for a.c \u00b7 init.lua:4 \u00b7 "), True)
    t.check("indent", indent.startswith("editor.indent_width 0 ../.editorconfig:4 makes it 2 for a.c \u00b7 "), True)
    t.check("ruler", ruler.startswith("editor.ruler 0 ../.editorconfig:5 makes it 90 for a.c \u00b7 "), True)
    t.check("one it does not say: no mark", "editorconfig" in newline.split("\u00b7")[0], False)
    # (As "blit a.c" in its folder opens it: a path that is not whole.)
    near = squeezed(t.once("frame;settingsopen:editor.ruler;frame;settingsdump", "a.c", cwd=t.path("ec/src"), size="1600x800"))[0]
    t.check("opened by its name alone: the same", near.startswith("editor.ruler 0 ../.editorconfig:5 makes it 90 for a.c \u00b7 "), True)
    got = page(t, "frame;settingsopen;key:c", file="ec/src/a.c")
    t.check("shown among what is changed", any(l.startswith("editor.ruler 0 ../.editorconfig:5") for l in got), True)
    out = squeezed(t.once("frame;settingsopen:editor.ruler;frame;settingsdump;open:%s;frame;settingsopen:editor.ruler;frame;settingsdump" % t.path("ec/plain/b.c"), t.path("ec/src/a.c"), size="1600x800"))
    t.check("another file in front: its own", ["editorconfig" in l.split("\u00b7")[0] for l in out], [True, False])
    # It still wins once a setting has changed (the tabs' width was put to the setting's).
    # (Down from after a tab: to the column as wide as the tab is.)
    t.write("ec/tabs/.editorconfig", "root = true\n[*]\ntab_width = 3\n")
    t.write("ec/tabs/c.c", "\tint c;\n            int d;\n")
    down = "command:Go to line\u2026;text:1;key:Return;frame;key:Right;key:Down;lua:print((select(2, blit.cursor())))"
    got = t.once("frame;%s;settingsopen:font.ligatures;key:Return;open:%s;frame;%s" % (down, t.path("ec/tabs/c.c"), down), t.path("ec/tabs/c.c"), size="1600x800")
    got = [l for l in got if l.startswith("blit: ")]
    t.check("before and after the change, a tab as wide as it says", got[-1], got[0])
    t.check("which is not the setting's", got[0] in ("blit: 3", "blit: 4"), True)


def test_theme_rows_preview(t):
    # Enter on a theme's row: the picker that tries each theme as the choice
    # comes to it, set to that row's mode, the one in use chosen and said so.
    # Esc puts back what was there; Enter writes that row's setting.
    setup(t)
    t.write("init.lua", BASE + "\n")
    show = "lua:print(blit.opt.theme.dark, blit.opt.theme.light, blit.theme.name())"
    got = [l[6:] if l.startswith("blit: ") else l for l in t.once(
        "settingsopen:theme.light;key:Return;%s;finddump;key:Down;%s;key:Escape;%s;settingsopen:theme.dark;key:Return;finddump;key:Down;%s;key:Escape;%s" % ((show,) * 5),
        t.path("a.txt"), size="1200x800", env={"BLIT_APPEARANCE": "dark"}) if not l.startswith("settings")]
    t.check("the light row: shown in light mode's theme at once", got[0], "blit-dark\tblit-light\tblit-light")
    t.check("the one in use chosen", ">blit-light" in got[1], True)
    t.check("the next tried", got[2], "blit-dark\tgraphite\tgraphite")
    t.check("Esc: what was there, in dark mode again", got[3], "blit-dark\tblit-light\tblit-dark")
    t.check("the dark row's own", ">blit-dark" in got[4], True)
    t.check("its next, tried", got[5], "blit-light\tblit-light\tblit-light")
    t.check("Esc there", got[6], "blit-dark\tblit-light\tblit-dark")
    got = t.once("settingsopen:theme.light;key:Return;key:Down;key:Return;frame;%s" % show, t.path("a.txt"), size="1200x800", env={"BLIT_APPEARANCE": "dark"})
    t.check("Enter: that row's setting, the other mode's theme still on show", got[-1], "blit: blit-dark\tgraphite\tblit-dark")
    t.check("written", override_lines(t), 'theme.light = "graphite"|')


def test_font_picker(t):
    # Enter on font.family, and "Choose a font…": the families installed
    # (tests/font_test.cpp: monospace ones alone), each tried as the choice
    # comes to it. Esc puts back what was there; Enter writes it.
    setup(t)
    if os.path.exists(t.path("overrides.conf")):
        os.remove(t.path("overrides.conf"))
    t.write("init.lua", BASE + "\n")
    wait = "settle;fontdump"
    got = [l for l in t.once("fontdump;settingsopen:font.family;key:Return;%s;finddump;key:Down;fontdump;key:Down;fontdump;key:Escape;fontdump;lua:print(blit.opt.font.family)" % wait, t.path("a.txt"), size="1200x800")]
    fonts = [l[6:] for l in got if l.startswith("font: ")]
    own = fonts[0]
    t.check("the system's own chosen first, and still in use", (">The system's own monospace font" in "".join(got), fonts[1]), (True, own))
    squash = lambda s: re.sub("[^a-z0-9]", "", s.lower())
    listed = [l for l in got if l.startswith("pick ")][0]
    t.check("each tried as it is come to (%s)" % listed, squash(fonts[2]) in squash(listed), True)
    t.check("another by the next (but where one alone is installed)", fonts[3] != fonts[2] or "pick [] 2 " in listed, True)
    t.check("Esc: the font there was, nothing written", (fonts[4], got[-1], override_lines(t)), (own, "blit: ", ""))
    got = t.once("command:Choose a font\u2026;settle;finddump;key:Down;fontdump;key:Return;frame;fontdump;lua:print(blit.opt.font.family)", t.path("a.txt"), size="1200x800")
    tried, kept = [l[6:] for l in got if l.startswith("font: ")]
    t.check("Enter keeps the one tried", (kept, squash(got[-1][6:])), (tried, squash(tried)))
    t.check("written", override_lines(t), 'font.family = "%s"|' % got[-1][6:])
    got = t.once("settingsopen:font.family;key:Return;settle;finddump;text:zzqqzz;key:Return;frame;finddump;key:Escape;fontdump;lua:print(blit.opt.font.family)", t.path("a.txt"), size="1200x800")
    t.check("opened again: the one in use chosen", ">" + got[-1][6:] in got[0], True)
    t.check("a name typed that none has: refused, the line kept", "font not found: zzqqzz" in " ".join(got) and override_lines(t) == 'font.family = "%s"|' % got[-1][6:], True)
