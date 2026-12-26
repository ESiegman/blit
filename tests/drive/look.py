"""The looks: rounded boxes, shadows, what lights up under the mouse, and the
motion. Frames are drawn into a texture by scripted runs and compared
pixel for pixel:
  - the same script gives the same frame twice (nothing depends on the clock);
  - the [look] settings change the frame, and switching them off changes it back
    to one that no longer depends on them;
  - a frame drawn with things in motion, once they have arrived, is the
    frame drawn without motion;
  - the mouse over a tab or a row of the side panel changes the frame, and
    leaving changes it back;
  - a theme tried in Choose a theme changes it, and Esc changes it back.

(A frame is taken once nothing is still being made for it, the minimap's
tiles among them: settle. One taken while things move is taken as it is.)
"""

import filecmp
import os
import re

import drive

BASE = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.panel.open = true\n"
MAP = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
# (A window wide enough for a minimap: 80 columns and more.)
MAPSIZE = "1600x700"


def setup(t):
    a = "".join("line %d of the file, long enough to be scrolled sideways a little way and back again\n" % i for i in range(120))
    for rel in ("work/a.txt", "work/b.txt", "work/sub/c.txt"):
        t.write(rel, a)
    t.write("default.lua", BASE)
    t.write("square.lua", BASE + "blit.opt.look.rounding = 0\nblit.opt.look.shadows = false\n")
    t.write("still.lua", BASE + "blit.opt.look.rounding = 0\nblit.opt.look.shadows = false\nblit.opt.look.animations = false\nblit.opt.look.cursor_glide_ms = 0\n")
    t.write("finer.lua", BASE + "blit.opt.look.rounding = 1\n")
    t.write("rounder.lua", BASE + "blit.opt.look.rounding = 9\n")
    t.write("map.lua", MAP)


def shot(t, name, config, script, settle=True, size="1300x700"):
    """The frame the script ends on, as NAME.bmp."""
    p = t.path(name + ".bmp")
    end = "frame;settle;frame" if settle else "frame"
    t.once("workdir:%s;panel;%s;%s;shotnow:%s" % (t.path("work"), script, end, p), t.path("work/a.txt"), size=size, env={"BLIT_INIT": t.path(config + ".lua")})
    if not (os.path.exists(p) and os.path.getsize(p) > 0):
        t.check("no frame for " + name, False, True)


def where(t, config, script, file="work/a.txt", size="1300x700"):
    """Where the frame's parts are once SCRIPT has run (drive.Layout), and
    the tree's rows: name, the middle of the row down the window."""
    out = t.once("workdir:%s;panel;%s;frame;frame;layoutdump;treedump" % (t.path("work"), script), t.path(file), size=size, env={"BLIT_INIT": t.path(config + ".lua")})
    tree = {}
    for l in out:
        if l.startswith("tree:"):
            for name, y in re.findall(r" [>*]*([^ @]+)@(\d+)", l):
                tree[name] = int(y)
    return drive.Layout(out), tree


def same(t, a, b, what):
    t.check(what, filecmp.cmp(t.path(a + ".bmp"), t.path(b + ".bmp"), shallow=False), True)


def differ(t, a, b, what):
    t.check(what, filecmp.cmp(t.path(a + ".bmp"), t.path(b + ".bmp"), shallow=False), False)


def changed(a, b):
    """How many bytes of two frames of one size differ."""
    with open(a, "rb") as f, open(b, "rb") as g:
        return sum(x != y for x, y in zip(f.read(), g.read()))


def test_the_settings(t):
    # A scene with most of it in: two tabs, a selection, the view scrolled both ways, a menu open.
    setup(t)
    scene = "open:%s;vim:8jwvjje;line:5;col:3;rclick:60,120" % t.path("work/b.txt")
    shot(t, "one", "default", scene)
    shot(t, "two", "default", scene)
    same(t, "one", "two", "the same script gave two different frames")
    shot(t, "square", "square", scene)
    differ(t, "one", "square", "rounding = 0 and shadows = false changed nothing")
    shot(t, "still", "still", scene)
    same(t, "square", "still", "with nothing moving, animations and cursor_glide_ms changed a scripted frame")
    shot(t, "finer", "finer", scene)
    differ(t, "one", "finer", "a finer rounding changed nothing")
    # (The frame's boxes are rounded 3 points at most: a larger rounding is the default's.)
    shot(t, "rounder", "rounder", scene)
    same(t, "one", "rounder", "a rounding past the frame's most changed the frame")
    # The command menu, the run chooser and a tooltip too: with neither, no shadow is drawn round them.
    at = [l for l in t.once("workdir:%s;panel;frame;frame;studiodump" % t.path("work"), t.path("work/a.txt"), size="2000x700", env={"BLIT_INIT": t.path("default.lua")}) if " | commands@" in l][-1]
    spot = lambda name: at.split(" | %s@" % name)[1].split(" |")[0]
    for config in ("default", "square"):
        shot(t, "none-" + config, config, "frame", size="2000x700")
    for name, does in (("the command menu", "leader:g"), ("the run chooser", "click:" + spot("task")), ("a tooltip", "mouse:" + spot("commands"))):
        drawn = []
        for config in ("default", "square"):
            shot(t, "box-" + config, config, does, size="2000x700")
            drawn.append(changed(t.path("box-%s.bmp" % config), t.path("none-%s.bmp" % config)))
        t.check(name + ": on show, and smaller by its shadow without one", (drawn[1] > 1000, drawn[0] - drawn[1] > 300), (True, True))
    # Motion: the cursor glides and the menu fades in; once they are there the frame is the one drawn without.
    shot(t, "moved", "default", "motion;%s;frame;step:1000;step:1000" % scene)
    same(t, "one", "moved", "a frame drawn after the motion had finished differs from one drawn without motion")
    # (Taken as it is, 8 ms in: what moves is not let go on.)
    shot(t, "moving", "default", "motion;frame;%s;frame;step:8" % scene, settle=False)
    differ(t, "one", "moving", "a frame drawn 8 ms into the motion is already the finished one")


def test_under_the_mouse(t):
    # What the mouse is over lights up, and goes out again.
    setup(t)
    plain = "open:%s;frame" % t.path("work/b.txt")
    lay, tree = where(t, "default", plain)
    tab = drive.xy(lay.splits[0].tab("a.txt"))  # (the tab not in front)
    row = "%d,%d" % (lay.panel[0] + 40, tree["sub/"])
    away = drive.xy(lay.splits[0].middle())
    shot(t, "rest", "default", plain)
    shot(t, "tab", "default", plain + ";mouse:" + tab)
    differ(t, "rest", "tab", "the mouse over a tab changed nothing")
    shot(t, "row", "default", plain + ";mouse:" + row)
    differ(t, "rest", "row", "the mouse over a row of the side panel changed nothing")
    differ(t, "tab", "row", "the mouse over a tab and over a row gave the same frame")
    shot(t, "left", "default", plain + ";mouse:%s;mouse:%s;mouse:%s" % (tab, row, away))
    same(t, "rest", "left", "the frame did not go back to what it was when the mouse left the tab and the row")
    # With square corners too: a tab, a row.
    shot(t, "sq_rest", "square", plain)
    for what, at in (("tab", tab), ("row", row)):
        shot(t, "sq_" + what, "square", plain + ";mouse:" + at)
        differ(t, "sq_rest", "sq_" + what, "with look.rounding 0, the mouse over a %s changed nothing" % what)
    # Choose a theme: the one the choice comes to is put on at once, and Esc
    # puts back the frame there was.
    shot(t, "trying", "default", plain + ";command:Choose a theme;key:Down;key:Down;frame")
    differ(t, "rest", "trying", "the theme the choice came to was not put on")
    shot(t, "tried", "default", plain + ";command:Choose a theme;key:Down;key:Down;frame;key:Escape")
    same(t, "rest", "tried", "Esc did not put the theme there was back")


def test_line_numbers(t):
    # Line numbers: Vim's relative ones by default, every line its own with them off.
    setup(t)
    t.write("absolute.lua", BASE + "blit.opt.editor.relative_numbers = false\n")
    shot(t, "rel_far", "default", "vim:5j")
    shot(t, "rel_near", "default", "vim:6j;vim:k")
    same(t, "rel_far", "rel_near", "relative numbers depend on how the cursor got to its line")
    shot(t, "abs_far", "absolute", "vim:5j")
    differ(t, "rel_far", "abs_far", "relative_numbers = false changed nothing")
    shot(t, "abs_top", "absolute", "vim:gg")
    shot(t, "rel_top", "default", "vim:gg")
    differ(t, "abs_top", "rel_top", "relative numbers look the same as absolute ones (the cursor's line's number stands at the left)")


def minimap_files(t):
    t.write("work/long.cpp", "".join("int line_%d = %d;\n" % (i, i) for i in range(3000)))
    long_ = "this line goes on so that it wraps onto rows of its own in the view, more than once where the view is narrow enough for that"
    t.write("work/wrap.txt", "".join("%d %s %s\n" % (i, long_, long_) for i in range(1, 2001)))
    fold = "int f() {\n" + "".join("    int a_%d = %d;\n" % (i, i) for i in range(2000)) + "}\n" + "".join("int b_%d = %d;\n" % (i, i) for i in range(1000))
    t.write("work/fold.cpp", fold)
    t.write(
        "work/wrap.cpp",
        "".join(
            ("int long_%d = %d; // a comment long enough to go on into the rows under it when wrapped, further than any split is wide, and on past that\n" % (i, i)) if i < 1000 else ("int line_%d = %d;\n" % (i, i))
            for i in range(3000)
        ),
    )
    t.write("nomap.lua", MAP + "blit.opt.editor.minimap = false\n")
    t.write("flat.lua", MAP + "blit.opt.editor.modal = true\n")
    t.write("wrap.lua", MAP + "blit.opt.editor.modal = true\nblit.opt.editor.soft_wrap = true\n")


def mm(t, config, size, script):
    """The minimap's dump once it is made (the last line), and the frame then as CONFIG-mm.bmp."""
    out = t.once("workdir:%s;frame;%s;settle;minimapdump;frame;settle;frame;shotnow:%s" % (t.path("work"), script, t.path(config + "-mm.bmp")), t.path("work/long.cpp"), size=size, env={"BLIT_INIT": t.path(config + ".lua")})
    return out[-1] if out else ""


def wm(t, config, script):
    """The lines the minimap's box spans, in wrap.txt."""
    out = t.once("workdir:%s;frame;%s;frame;settle;frame;minimapdump" % (t.path("work"), script), t.path("work/wrap.txt"), size=MAPSIZE, env={"BLIT_INIT": t.path(config + ".lua")})
    return re.sub(r".* box ", "", out[-1] if out else "")


def mmbox(t, file, script):
    """The lines the minimap's box spans."""
    out = t.once("workdir:%s;frame;%s;frame;minimapdump" % (t.path("work"), script), t.path("work", file), size=MAPSIZE, env={"BLIT_INIT": t.path("map.lua")})
    return re.sub(r".* box ", "", out[-1] if out else "")


def map_x(t):
    """The middle of the minimap, across."""
    lay, _ = where(t, "map", "", file="work/long.cpp", size=MAPSIZE)
    m = lay.splits[0].map if lay.splits else None
    t.check("a minimap to click on", m is not None, True)
    return (m[0] + m[2]) // 2 if m else 0


def lines_of(box):
    a, b = box.split("-")
    return int(a), int(b)


def test_the_minimap(t):
    # The minimap: down the right of a split wide enough for it (not of a
    # narrow one, nor with editor.minimap off); a click on it scrolls there.
    setup(t)
    minimap_files(t)
    got = mm(t, "map", MAPSIZE, "")
    t.check("a wide split's minimap", "ok" if re.match(r"top 0 tiles [1-9]", got) else got, "ok")
    os.replace(t.path("map-mm.bmp"), t.path("mapone.bmp"))
    t.check("a narrow split has none", mm(t, "map", "700x700", ""), "none")
    got = mm(t, "nomap", MAPSIZE, "")
    os.replace(t.path("nomap-mm.bmp"), t.path("maptwo.bmp"))
    t.check("editor.minimap = false", got, "none")
    x = map_x(t)
    got = mm(t, "map", MAPSIZE, "click:%d,200;frame" % x)
    t.check("a click on the minimap scrolled nothing", "scrolled" if not got.startswith("top 0 ") else got, "scrolled")
    # A file that wraps (its lines take rows of their own): the view's box over
    # the lines on show, at the end too; a click goes to the line clicked, as
    # it does where nothing wraps.
    got = wm(t, "wrap", "vim:G")
    t.check("the minimap's box at the end of a file that wraps", "ok" if re.fullmatch(r"19[0-9][0-9]-(1999|200[01])", got) else got, "ok")
    flat, wrapped = wm(t, "flat", "click:%d,200;release" % x), wm(t, "wrap", "click:%d,200;release" % x)
    a, b = sum(lines_of(flat)) // 2, sum(lines_of(wrapped)) // 2
    t.check("a click on the minimap of a file that wraps: lines %s, not about those of %s" % (wrapped, flat), abs(a - b) <= 3, True)
    differ(t, "mapone", "maptwo", "the minimap drew nothing")
    # The view's box on it, with lines folded away or wrapped (the view scrolls
    # by rows, the minimap is in lines): at the end of the file at its end, and
    # a click puts the view over the line clicked on.
    got = mmbox(t, "fold.cpp", "command:Fold every block;frame;vim:G")
    t.check("the minimap's box at the end of a file with a fold", "ok" if re.fullmatch(r"29[89][0-9]-300[0-9]", got) else got, "ok")
    got = mmbox(t, "wrap.cpp", "command:Soft wrap (on or off);frame;vim:G")
    t.check("the minimap's box at the end of a wrapped file", "ok" if re.fullmatch(r"29[89][0-9]-300[0-9]", got) else got, "ok")
    got = mmbox(t, "wrap.cpp", "command:Soft wrap (on or off);frame;vim:500G")
    t.check("the minimap's box over line 500 of a wrapped file", "ok" if re.fullmatch(r"49[0-9]-5[01][0-9]", got) else got, "ok")


def test_the_minimap_of_two_places(t):
    # A long file in two splits, far apart in it: the tiles of the minimap
    # drawn for one are there still when the other's are, not made again each frame.
    setup(t)
    minimap_files(t)
    t.write("work/far.cpp", "".join("int line_%d = %d;\n" % (i, i) for i in range(60000)))
    tiles = lambda script: [int(n) for n in re.findall(r"tiles (\d+)", " ".join(t.once("workdir:%s;frame;%s;frame;settle;frame;minimapdump" % (t.path("work"), script), t.path("work/far.cpp"), size="3600x900", env={"BLIT_INIT": t.path("flat.lua")})[-2:]))]
    one, end = tiles("frame"), tiles("vim:G")
    both = tiles("key:cmd+\\;open:%s;frame;vim:G" % t.path("work/far.cpp"))
    t.check("the first place's tile; gone to the other, both; and with a split at each, both", (one, end, both), ([1], [2], [2, 2]))


def mmshot(t, config, name, file, script):
    t.once("workdir:%s;frame;frame;%s;frame;frame;settle;frame;shotnow:%s" % (t.path("work"), script, t.path(name + ".bmp")), t.path("work", file), size=MAPSIZE, env={"BLIT_INIT": t.path(config + ".lua")})


def test_the_minimap_drawn_again(t):
    # Drawn again when what it is drawn with changes: a theme put on whose
    # background is the one there was and whose text is another colour, and
    # another tab width (with the indent lines of a file indented with tabs
    # a tab apart). Each frame the same as one that started that way.
    setup(t)
    minimap_files(t)
    twins = 'blit.opt.themes.twin = { background = "#1c1d21", foreground = "#ff2020" }\nblit.opt.themes.plain = { background = "#1c1d21" }\n'
    t.write("plain.lua", MAP + twins + 'blit.opt.theme = "plain"\n')
    t.write("twin.lua", MAP + twins + 'blit.opt.theme = "twin"\n')
    t.write("tab8.lua", MAP + "blit.opt.editor.tab_width = 8\n")
    t.write("work/tabs.cpp", "".join("int f_%d() {\n\treturn %d;\n}\n" % (i, i) for i in range(300)))
    mmshot(t, "twin", "twin", "long.cpp", "")
    mmshot(t, "plain", "retheme", "long.cpp", "lua:blit.opt.theme = 'twin'")
    same(t, "twin", "retheme", "the minimap kept the colours of the theme there was")
    mmshot(t, "tab8", "tab8", "tabs.cpp", "")
    mmshot(t, "map", "retab", "tabs.cpp", "lua:blit.opt.editor.tab_width = 8")
    same(t, "tab8", "retab", "a tab width set while running is drawn otherwise than one set from the start (the minimap, the indent lines)")
    # The view scrolled to the end of a long line keeps it out from under the
    # minimap: two lines that differ only in their last character, each at
    # the end of it, draw two different frames.
    long_ = "abcdefghij" * 30
    for end in "ZQ":
        t.write("end%s/w/t.txt" % end, "short\n%sXY%s\nshort\n" % (long_, end))
        t.once("workdir:%s;frame;vim:j$;frame;frame;frame;settle;frame;shotnow:%s" % (t.path("end%s/w" % end), t.path("end%s.bmp" % end)), t.path("end%s/w/t.txt" % end), size=MAPSIZE, env={"BLIT_INIT": t.path("map.lua")})
    differ(t, "endZ", "endQ", "the end of a long line, with the cursor on it, was under the minimap")

    # (Two clicks some way apart: the box lands as many lines apart as in a
    # file with nothing wrapped.)
    x = map_x(t)

    def apart(file, script):
        a, b = mmbox(t, file, script + ";click:%d,200" % x), mmbox(t, file, script + ";click:%d,260" % x)
        return lines_of(b)[0] - lines_of(a)[0]

    want = apart("long.cpp", "frame")
    got = apart("wrap.cpp", "command:Soft wrap (on or off);frame;vim:500G;frame")
    t.check("clicks on the minimap of a wrapped file land %d lines apart, not %d" % (got, want), want - 1 <= got <= want + 1, True)


def test_the_font_made_again(t):
    # The font made again (here for other features, at the same size): what
    # was kept of the old one's glyphs is made again, the tab bar's too. (Other
    # characters in the text first take the new font's slots in another order.)
    setup(t)
    t.write("zero.lua", MAP + 'blit.opt.font.features = { "zero" }\n')
    t.write("work/glyphs.cpp", "int x = 0; // café 漢字 → ✓\n")
    g = t.path("work/glyphs.cpp")
    t.once("workdir:%s;frame;frame;frame;settle;frame;shotnow:%s" % (t.path("work"), t.path("zero.bmp")), g, size="1300x500", env={"BLIT_INIT": t.path("zero.lua")})
    t.once("workdir:%s;frame;frame;lua:blit.opt.font.features = { 'zero' };frame;frame;frame;settle;frame;shotnow:%s" % (t.path("work"), t.path("rezero.bmp")), g, size="1300x500", env={"BLIT_INIT": t.path("map.lua")})
    same(t, "zero", "rezero", "after the font was made again, the frame differs from one drawn with that font from the start")


def test_distraction_free_and_presentation(t):
    # Distraction-free and presentation modes: the chrome gone (and back), the
    # text larger for showing.
    setup(t)
    minimap_files(t)
    out = t.once(
        "workdir:%s;frame;focusdump;command:Distraction-free mode (on or off);focusdump;command:Presentation mode (on or off);focusdump;command:Presentation mode (on or off);focusdump" % t.path("work"),
        t.path("work/long.cpp"),
        size="1300x700",
        env={"BLIT_INIT": t.path("map.lua")},
    )
    got = ""
    for l in out[-4:]:
        for pat, rep in ((r" tabs [1-9][0-9]*", " tabs N"), (r" status [1-9][0-9]*", " status N"), (r" gutter [1-9][0-9]*", " gutter N"), (r" crumbs [1-9][0-9]*", " crumbs N"), (r" tabs N status N gutter N panel [0-9]* crumbs N", " chrome")):
            l = re.sub(pat, rep, l, count=1)
        got += l + "#"
    want = "off | 13pt | chrome#distraction-free | 13pt | tabs 0 status 0 gutter 0 panel 0 crumbs 0#presentation | 21pt | tabs 0 status 0 gutter 0 panel 0 crumbs 0#off | 13pt | chrome#"
    t.check("distraction-free and presentation modes", got, want)
    # Shown at the size it has already: left as it is, not put back to the settings' size.
    t.write("same.lua", MAP + "blit.opt.look.presentation_size = 14\n")
    out = t.once("workdir:%s;frame;command:Make the text bigger;focusdump;command:Presentation mode (on or off);focusdump;command:Presentation mode (on or off);focusdump" % t.path("work"),
                 t.path("work/long.cpp"), size="1300x700", env={"BLIT_INIT": t.path("same.lua")})
    t.check("presenting at the size it is", [" ".join(l.split(" | ")[:2]) for l in out[-3:]], ["off 14pt", "presentation 14pt", "off 14pt"])
    # The side panel asked for in either (a tab's command, or showing it): the
    # mode left, the panel there (not given the keyboard unseen).
    out = t.once(
        "workdir:%s;frame;command:Presentation mode (on or off);command:Show Problems;focusdump;command:Distraction-free mode (on or off);command:Show or hide the side panel;focusdump" % t.path("work"),
        t.path("work/long.cpp"),
        size="1300x700",
        env={"BLIT_INIT": t.path("map.lua")},
    )
    got = "".join(re.sub(r" ([a-z]*) [1-9][0-9]*", r" \1 N", l) + "#" for l in out[-2:])
    t.check("the side panel asked for in those modes", got, "off | 13pt | tabs N status N gutter N panel N crumbs N#off | 13pt | tabs N status N gutter N panel N crumbs N#")


def present(t, script, extra="", file=None, env=None):
    """What a run printed after presentation mode came on ("blit: " left off)."""
    t.write("show.lua", MAP + "blit.opt.editor.modal = true\n" + extra)
    e = {"BLIT_INIT": t.path("show.lua")}
    e.update(env or {})
    out = t.once("workdir:%s;frame;command:Presentation mode (on or off);%s" % (t.path("work"), script), file or t.path("work/a.txt"), size="1300x700", env=e)
    return [re.sub(r"^blit: ", "", l) for l in out]


def test_keys_shown_while_presenting(t):
    setup(t)
    up = "key:u;text:u;"
    check = lambda what, script, want, **kw: t.check(what, present(t, script + ";keysdump", **kw)[-1], want)
    check("nothing pressed", "frame", "no keys")
    check("Vim's keys apart, repeats counted", "key:j;text:j;key:j;text:j;key:j;text:j;key:d;text:d;key:d;text:d", "j ×3 d ×2")
    check("typed text together, and a chord", "text:i;text:hello all;key:Escape;key:ctrl+D", "i hello all Esc Ctrl+D")
    check("Shift alone is no key", "key:Left Shift;key:shift+g;text:G", "G")
    check("the command menu's", "text:\\;" + up + "frame", "\\ u")
    check("the setting off", "key:j;text:j", "no keys", extra="blit.opt.look.presentation_keys = false\n")
    check("left again: gone", "text:j;command:Presentation mode (on or off)", "no keys")
    out = t.once("workdir:%s;frame;text:j;keysdump" % t.path("work"), t.path("work/a.txt"), size="1300x700", env={"BLIT_INIT": t.path("show.lua")})
    t.check("not presenting: none", out[-1], "no keys")
    # Gone after a while, and then nothing more is drawn.
    out = present(t, "text:j;keysdump;wait:3000;keysdump;frame;settle;imageframes:600")
    t.check("faded", [out[-3], out[-2]], ["j", "no keys"])
    t.check("and idle after", out[-1].startswith("0 frames drawn"), True)


def test_no_secret_shown_while_presenting(t):
    setup(t)
    # A token typed into the box that hides it: neither the letters nor how many.
    out = present(t, "command:Keep a token in the keychain\u2026;key:Return;wait:2500;text:hunter2;key:Backspace;keysdump;key:Escape")
    t.check("a token's letters", out[-1], "no keys")
    # A terminal: a program in it may ask for a password.
    out = present(t, "command:New terminal;wait:2500;key:h;text:h;text:unter2;key:Return;key:ctrl+C;keysdump")
    t.check("a terminal's keys", out[-1], "no keys")
    # But a box over the terminal, and the command menu, are blit's.
    out = present(t, "command:New terminal;wait:2500;command:Command search;text:abc;keysdump")
    t.check("a box over a terminal", out[-1], "abc")


def test_messages_held_while_presenting(t):
    setup(t)
    show = "command:Presentation mode (on or off)"
    out = present(t, "lua:blit.defer(50, function() blit.notify('by itself') end);wait:300;toastdump;command:Say it;toastdump;messagewait:by itself;%s;toastdump" % show, extra="blit.command('Say', function() blit.notify('asked') end, { title = 'Say it' })\n")
    t.check("held, what is asked shown, and how many said on leaving", [l for l in out if "messages were" in l or "message was" in l][-1:], ["asked | 1 message was held while presenting [Show]"])
    t.check("not on show meanwhile", "by itself" in " ".join(l for l in out if " | " in l), False)
    out = present(t, "lua:blit.defer(50, function() blit.notify('by itself') end);wait:300;toastdump", extra="blit.opt.look.presentation_quiet = false\n")
    t.check("the setting off: shown", out[-1], "by itself")
    out = present(t, show + ";toastdump")
    t.check("nothing held: nothing said", "held" in out[-1], False)
