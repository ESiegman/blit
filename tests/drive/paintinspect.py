"""The inspector of blit's own interface (appuiinspect.cpp, paintindex.hpp;
Debug builds): for a pixel of an offscreen frame, what is seen there and what
a click there is for, told apart where controls overlap, each with the source
line that says so, its bounds and what of them shows. The lines given are
read in the source, and the click is then made. And its keys, its overlays,
what it leaves out, and that it keeps nothing while it is off.
"""

import os
import re

# (Boxes do not fade in: one half faded in hides nothing yet.)
QUIET = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.look.animations = false\n"
HUD = "command:Performance HUD (on or off)"
ON = "command:Inspect blit's interface (on or off)"
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


class Hit:
    """A click region of a `uiinspect:hits`."""

    def __init__(self, line):
        state, what, self.detail, bounds, self.at = [f.strip() for f in line[4:].split(" | ")]
        self.state = state
        self.part, self.name = what.split(": ", 1)
        self.x0, self.y0, self.x1, self.y1 = (int(v) for v in bounds.split(","))


def hits(out):
    return [Hit(l) for l in out if l.startswith("hit ")]


def find(out, name, detail=None):
    got = [h for h in hits(out) if h.name == name and (detail is None or h.detail.startswith(detail))]
    return got[0] if got else None


def index(out):
    """`uiinspect:index`, as its names and their numbers."""
    words = [l for l in out if l.startswith("index ")][-1].split()
    got = {"w": int(words[1].split("x")[0]), "h": int(words[1].split("x")[1])}
    for k, v in zip(words[2::2], words[3::2]):
        got[k] = float(v) if re.fullmatch(r"[\d.]+", v) else v
    return got


class Answer:
    """What is said of a pixel: of what is drawn and of the click, the line of
    the source, the bounds and what of them shows (None: all of it)."""

    def __init__(self, out):
        self.lines = out
        at = [i for i, l in enumerate(out) if l.startswith("drawn: ")][-1]
        click = [i for i, l in enumerate(out) if l.startswith("click: ")][-1]
        self.drawn, self.click = out[at][7:], out[click][7:]
        self.drawn_bounds, self.drawn_shown = self.rects(out[at + 1])
        self.click_bounds, self.click_shown = self.rects(out[click + 1])
        self.under = [l for l in out if l.startswith("under: ")]

    @staticmethod
    def rects(line):
        got = re.match(r"  bounds (\d+|-\d+),(-?\d+) (\d+)x(\d+), shown (?:whole|(-?\d+),(-?\d+) (\d+)x(\d+))", line)
        if not got:
            return None, None
        n = [int(v) if v else None for v in got.groups()]
        return tuple(n[:4]), None if n[4] is None else tuple(n[4:])


def source(said):
    """The line of blit's source an answer names."""
    got = re.search(r"  (src/\S+\.[ch]pp):(\d+) ", said + " ")
    if not got:
        return None, ""
    with open(os.path.join(ROOT, got.group(1)), encoding="utf-8") as f:
        return got.group(1), f.read().split("\n")[int(got.group(2)) - 1]


def inside(a, b):
    """Whether the rectangle x y w h is in another."""
    return a[0] >= b[0] and a[1] >= b[1] and a[0] + a[2] <= b[0] + b[2] and a[1] + a[3] <= b[1] + b[3]


def test_what_is_seen_and_what_a_click_is_for(t):
    """The performance HUD lies over the tab bar and takes no click: in a
    window too low for it, over a tab that runs past the tab bar's end, both
    what is seen and what is clicked are cut short."""
    t.init(QUIET + "blit.opt.perf.hud = true\n")
    names = ["a-note-with-a-long-name-%d.txt" % i for i in range(1, 6)]
    for n in names:
        t.write(n, "hello from " + n + "\n")
    b = t.blit(*[t.path(n) for n in names], size="1200x420")
    b("frame;open:%s;frame;%s;frame;frame" % (t.path(names[0]), ON))
    out = b("perfdump;uiinspect:index;uiinspect:hits;title")
    density = index(out)["density"]
    hud = [l for l in out if l.startswith("hud on")][0].split()
    hx, hy = (int(v) for v in hud[hud.index("box") + 1].split(","))
    hw, hh = (int(v) for v in hud[hud.index("box") + 2].split("x"))
    bar = find(out, "tab bar")
    cut = [h for h in hits(out) if h.name == "tab" and h.x0 < bar.x1 < h.x1]
    t.check("a tab runs past the end of the tab bar", len(cut), 1)
    if not cut:
        return
    tab = cut[0]
    t.check("it is not the tab on show", tab.detail in names and tab.detail not in out[-1], True)
    # A pixel in both, where the HUD has no words.
    a = None
    for y in range(max(tab.y0, hy) + 2, min(tab.y1, hy + hh) - 2, 3):
        for x in range(max(tab.x0, hx) + 4, min(tab.x1, hx + hw, bar.x1) - 4, 24):
            where = "%g,%g" % (x / density, y / density)
            if a is None or not a.drawn.startswith("box"):
                a, at = Answer(b("uiinspect:at " + where)), where
    t.check("the HUD is over the tab", a is not None, True)
    if a is None:
        return
    file, line = source(a.drawn)
    t.check("seen: the HUD's box", (a.drawn.startswith("box"), file), (True, "src/app/appperfhud.cpp"))
    t.check("its line takes the box's place in the frame", "popups[" in line, True)
    t.check("its bounds", a.drawn_bounds, (hx, hy, hw, hh))
    t.check("and what shows of them: to the window's bottom", a.drawn_shown, (hx, hy, hw, index(out)["h"] - hy))
    file, line = source(a.click)
    t.check("clicked: the tab", a.click.startswith('tab bar: tab "%s"' % tab.detail), True)
    t.check("its line says so", (file, "paint_hit(" in line and '"tab"' in line), ("src/app/apptabs.cpp", True))
    t.check("its bounds", a.click_bounds, (tab.x0, tab.y0, tab.x1 - tab.x0, tab.y1 - tab.y0))
    t.check("and what shows of them: to the tab bar's end", a.click_shown, (tab.x0, tab.y0, bar.x1 - tab.x0, tab.y1 - tab.y0))
    t.check("the tab bar is said to be under the HUD", any("src/app/apptabs.cpp" in l for l in a.under), True)
    # And the click, made: what it was said to be for.
    out = b("click:%s,1,alt;frame;title;uiinspect:index" % at)
    t.check("the click goes to that tab", tab.detail in "\n".join(out), True)
    t.check("(and, with Alt, holds nothing)", index(out)["held"], "no")


def test_a_box_is_told_word_by_word(t):
    """The words of the HUD's box are each the line's that wrote them, with
    their font, glyph, ink and place among the draws."""
    t.init(QUIET + "blit.opt.perf.hud = true\n")
    t.write("notes.txt", "hello there\n" * 50)
    b = t.blit(t.path("notes.txt"))
    b("frame;%s;frame;frame" % ON)
    out = b("perfdump;uiinspect:index")
    density = index(out)["density"]
    hud = [l for l in out if l.startswith("hud on")][0].split()
    hx, hy = (int(v) for v in hud[hud.index("box") + 1].split(","))
    found = None
    for dy in range(8, 80, 6):  # (its heading: down from its top edge)
        a = Answer(b("uiinspect:at %g,%g" % ((hx + 60) / density, (hy + dy) / density)))
        if a.drawn.startswith("words"):
            found = a
            break
    t.check("words of the box", found is not None, True)
    if found is None:
        return
    said = "\n".join(found.lines)
    t.check("the heading", found.drawn.startswith('words "Performance'), True)
    t.check("by the line that wrote them", ("put(" in source(found.drawn)[1], source(found.drawn)[0]), (True, "src/app/appperfhud.cpp"))
    t.check("in the box", "in a box of src/app/appperfhud.cpp:" in said, True)
    t.check("the cell: its slot, character and ink", re.search(r"cell row 0, column \d+: slot \d+ '\w' U\+00\w\w, ink \d+ \(", said) is not None, True)
    t.check("the font and its size", re.search(r"  font \S.* [\d.]+ px", said) is not None, True)
    t.check("the colour, by the theme's name", re.search(r"  colour #[0-9a-f]{6} \((Theme|UiChrome)::", said) is not None, True)
    draw = re.search(r"  pipeline (BLIT_PIPE_\w+), draw (\d+)(?: to \d+)? of (\d+), over (\d+) box", said)
    t.check("the pipeline and the draw", draw is not None and 1 <= int(draw.group(2)) <= int(draw.group(3)), True)
    t.check("under them their own box, then what the box is over", [l.split("  ")[-1].split(":")[0] == "src/app/appperfhud.cpp" for l in found.under[:2]], [True, False])
    t.check("how many draws cover it", int([l for l in found.lines if l.startswith("draws here: ")][0].split()[-1]) >= 2, True)


def test_a_click_holds_the_place(t):
    t.init(QUIET)
    t.write("notes.txt", "hello there\n")
    b = t.blit(t.path("notes.txt"))
    out = b("frame;%s;frame;frame;uiinspect:index;uiinspect:hits;tabsdump" % ON)
    density, tabs = index(out)["density"], out[-1]
    plus = find(out, "new tab")
    where = "%g,%g" % ((plus.x0 + plus.x1) / 2 / density, (plus.y0 + plus.y1) / 2 / density)
    out = b("mouse:%s;frame;click:%s;release;frame;tabsdump;uiinspect:index;uiinspect:box" % (where, where))
    t.check("no new tab: the click is the inspector's", tabs in out, True)
    t.check("the place is held", index(out)["held"], "yes")
    t.check("its answer", Answer(out).click.startswith("tab bar: new tab"), True)
    out = b("mouse:5,5;frame;uiinspect:box")
    t.check("and stays as the mouse goes on", Answer(out).click.startswith("tab bar: new tab"), True)
    top = Answer(out)
    a = Answer(b("key:Down;frame;uiinspect:box"))
    t.check("Down: what is under it", (a.drawn != top.drawn, a.drawn in top.under[0] if top.under else None), (True, True))
    a = Answer(b("key:Up;frame;uiinspect:box"))
    t.check("Up: back", a.drawn, top.drawn)
    t.check("its keys type nothing", b("key:p;text:p;frame;clickat:1,1;uiinspect:marks")[-1].startswith("marks "), True)
    out = b("key:Escape;frame;uiinspect:index")
    t.check("Esc lets go", index(out)["held"], "no")
    t.check("the text is as it was", b("command:Select all;seldump")[-1].strip("[ /]"), "hello there")
    out = b("key:Escape;frame;uiinspect:index")
    t.check("Esc again: off, and nothing is kept", out[-1], "off")
    out = b("click:%s;frame;tabsdump" % where)
    t.check("a click is the interface's again", out[-1] != tabs, True)


def test_return_opens_the_line(t):
    t.init(QUIET)
    t.write("notes.txt", "hello there\n")
    for keys, what in (("key:Return", "drawn"), ("key:shift+Return", "click")):
        b = t.blit(t.path("notes.txt"))
        out = b("frame;%s;frame;frame;uiinspect:index;uiinspect:hits" % ON)
        density = index(out)["density"]
        tab = find(out, "tab", "notes.txt")
        where = "%g,%g" % ((tab.x0 + 40) / density, (tab.y0 + tab.y1) / 2 / density)
        a = Answer(b("click:%s;release;frame;uiinspect:box" % where))
        said = a.drawn if what == "drawn" else a.click
        file, _ = source(said)
        line = re.search(r":(\d+) ", said + " ").group(1)
        t.check("%s: a line is known" % what, file is not None, True)
        out = b("%s;frame;frame;title;statusdump" % keys)
        t.check("%s: its file is opened" % what, os.path.basename(file or "?") in "\n".join(out), True)
        t.check("%s: at the line" % what, "Ln %s," % line in "\n".join(out), True)
        b.close()


def test_overlays(t):
    t.init(QUIET)
    t.write("notes.txt", "hello there\n" * 50)
    b = t.blit(t.path("notes.txt"))
    out = b("frame;%s;frame;frame;uiinspect:index;uiinspect:hits" % ON)
    density = index(out)["density"]
    tab = find(out, "tab", "notes.txt")
    b("click:%g,%g;release;frame;frame" % ((tab.x0 + 40) / density, (tab.y0 + tab.y1) / 2 / density))

    def marks():
        words = b("frame;frame;uiinspect:marks")[-1].split(" ", 2)
        return int(words[1]), words[2] if len(words) > 2 else ""

    plain = marks()
    t.check("none at first: the two outlines alone", (plain[0], plain[1]), (8, ""))
    for key, name in (("p", "padding"), ("a", "alignment"), ("o", "overdraw")):
        b("key:" + key)
        on = marks()
        t.check("%s: drawn" % name, (on[0] > plain[0], on[1]), (True, "shown: " + name))
        b("key:" + key)
        t.check("%s: gone again" % name, marks(), plain)
    b("key:h")
    t.check("unseen targets: counted", re.fullmatch(r"shown: unseen targets \(\d+ with nothing drawn, \d+ covered\)", marks()[1]) is not None, True)
    b("key:h;key:Escape")


def test_covered_targets(t):
    """A control under something else is said to be covered: the breadcrumbs
    once the command search lies over them."""
    t.init(QUIET)
    t.write("notes.txt", "hello there\n")
    b = t.blit(t.path("notes.txt"), size="1000x700")
    before = hits(b("frame;%s;frame;frame;uiinspect:hits" % ON))
    t.check("each control is seen before", [(h.part, h.name, h.state) for h in before if h.state not in ("seen", "area")], [])
    after = hits(b("command:Command search;frame;frame;uiinspect:hits"))
    t.check("the breadcrumbs are covered under the command search", [h.state for h in after if h.part == "breadcrumbs" and h.name == "folder"], ["covered", "covered"])
    top = [h for h in after if h.part == "find box"]
    t.check("its own rows are seen", len(top) > 0 and all(h.state == "seen" for h in top if h.name == "row"), True)


def test_a_tab_that_draws_itself(t):
    """A table's tab takes its clicks itself: said so, and not as text."""
    t.init(QUIET)
    t.write("beds.csv", "bed,plant\n1,tomato\n2,bean\n")
    b = t.blit(t.path("beds.csv"))
    out = b("tablewait;frame;%s;frame;frame;uiinspect:index;uiinspect:hits" % ON)
    density, view = index(out)["density"], find(out, "the tab's own view")
    t.check("its ground", (view is not None, find(out, "text")), (True, None))
    if view is None:
        return
    a = Answer(b("uiinspect:at %g,%g" % ((view.x0 + view.x1) / 2 / density, (view.y0 + view.y1) / 2 / density)))
    t.check("a click there", a.click.split(":")[0], "tab")
    t.check("drawn by the table's painter", source(a.drawn)[0], "src/editor/tabletabs.cpp")


def test_redraws(t):
    t.init(QUIET)
    t.write("notes.txt", "hello there\n")
    b = t.blit(t.path("notes.txt"))
    b("frame;%s;frame;frame;frame" % ON)
    out = b("text:x;frame;uiinspect:changed")
    got = [l for l in out if l.startswith("changed ") and l != "changed end"]
    t.check("a character typed: the text is drawn anew", any("App::layout_pane" in l for l in got), True)
    t.check("the strips of buttons are not", [l for l in got if "src/app/appstudio.cpp:707" in l], [])


def test_it_leaves_itself_out(t):
    t.init(QUIET)
    t.write("notes.txt", "hello there\n")
    b = t.blit(t.path("notes.txt"))
    out = b("frame;%s;mouse:60,30;frame;frame;frame;uiinspect:index" % ON)
    at = index(out)
    for x in range(20, int(at["w"] / at["density"]), 90):  # (its box is in the corner away from the mouse)
        said = "\n".join(b("uiinspect:at %d,%d" % (x, at["h"] / at["density"] - 60)))
        t.check("nothing of its own at %d" % x, "appuiinspect" in said, False)
