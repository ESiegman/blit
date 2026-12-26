"""A split's own text size (src/app/appzoom.cpp): the split with the keyboard
zoomed in or out draws larger or smaller cells (layoutdump's cell for each
split), a click in it lands on the row and column under the mouse, its line
numbers keep to its rows, the folder's session keeps its size, it goes back
to the window's, and blit.pane does the same from Lua. A split in a window
on a display of another scale (windowscale) is drawn at that scale. Through
the real key and mouse events.
"""

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"


def setup(t):
    t.write("work/a.txt", "".join("line %d of a\n" % i for i in range(1, 201)))
    t.write("work/b.txt", "".join("row %d of b\n" % i for i in range(1, 201)))
    t.init(INIT)


def two(t, b):
    """a.txt on the left, b.txt in a split right of it (with the keyboard)."""
    b("frame;key:cmd+\\;open:%s;frame" % t.path("work/b.txt"))


def cells(lines):
    return " ".join("%dx%d" % s.cell for s in drive.Layout(lines).splits)


def test_a_zoomed_split_draws_larger_cells(t):
    setup(t)
    b = t.blit(t.path("work/a.txt"))
    two(t, b)
    t.check("both splits the window's size at first", cells(b("layoutdump")), "16x31 16x31")
    t.check("two points larger: the split with the keyboard alone (cmd+alt+=)", cells(b("key:cmd+alt+=;key:cmd+alt+=;frame;layoutdump")), "16x31 18x36")
    t.check("its size, and the fonts kept (the size it passed through too)", b.last("zoomdump"), "zoom +0=13pt/16x31 *+2=15pt/18x36 fonts 2")
    t.check("smaller than the window's (cmd+alt+-)", cells(b("key:cmd+alt+-;key:cmd+alt+-;key:cmd+alt+-;key:cmd+alt+-;frame;layoutdump")), "16x31 14x26")
    t.check("the other split zoomed too: each its own size", cells(b("key:cmd+alt+Left;key:cmd+alt+=;key:cmd+alt+=;key:cmd+alt+=;frame;layoutdump")), "20x38 14x26")
    t.check("the window's size changed: each split as many points from it", b.last("key:cmd+=;frame;zoomdump"), "zoom *+3=17pt/21x41 -2=12pt/15x29 fonts 2")
    t.check("and back", b.last("key:cmd+0;frame;zoomdump"), "zoom *+3=16pt/20x38 -2=11pt/14x26 fonts 2")


def test_clicks_land_where_they_are_aimed(t):
    setup(t)
    b = t.blit(t.path("work/a.txt"))
    two(t, b)
    lay = drive.Layout(b("key:cmd+alt+=;key:cmd+alt+=;frame;layoutdump"))
    right = lay.splits[1]
    cw, ch = right.cell
    t.check("its cell", "%dx%d" % (cw, ch), "18x36")
    # Column 4 of row 5 (from 0), the middle of its cell, in window points
    # (two pixels a point; the text starts 10 pixels right of the text area:
    # half the window's cell and two).
    x = right.text_x + (10 + 4 * cw + cw // 2) // 2
    y = right.text_y + (5 * ch + ch // 2) // 2
    t.check("a click on the sixth row's fifth column: the caret there", b.last("click:%d,%d;frame;statusdump" % (x, y)).split(" Spaces")[0], "b.txt | Ln 6, Col 5")
    t.check("@ROW,COL in it too (the script's points are its cells)", b.last("click:@9,7;frame;statusdump").split(" Spaces")[0], "b.txt | Ln 10, Col 8")
    t.check("the other split's cells are as they were", b.last("key:cmd+alt+Left;click:@9,7;frame;statusdump").split(" Spaces")[0], "a.txt | Ln 10, Col 8")


def test_its_line_numbers_keep_to_its_rows(t):
    setup(t)
    b = t.blit(t.path("work/a.txt"))
    two(t, b)
    plain = b.last("gutterdump").split()
    zoomed = b.last("key:cmd+alt+=;key:cmd+alt+=;key:cmd+alt+=;key:cmd+alt+=;frame;gutterdump").split()
    t.check("fewer rows of numbers in a zoomed split, from the same first line", (len(zoomed) < len(plain), zoomed[1]), (True, "1"))
    t.check("scrolled: the line at its top", b.last("line:51;frame;gutterdump").split()[1], "51")


def test_back_to_the_windows_size(t):
    setup(t)
    b = t.blit(t.path("work/a.txt"))
    two(t, b)
    b("key:cmd+alt+=;key:cmd+alt+=;frame")
    t.check("Cmd+Option+0: the window's size again", cells(b("key:cmd+alt+0;frame;layoutdump")), "16x31 16x31")
    t.check("its font kept a while, for a split zoomed back to it", b.last("zoomdump"), "zoom +0=13pt/16x31 *+0=13pt/16x31 fonts 2")
    t.check("the command search's command", cells(b("command:Make this split's text bigger;frame;command:Reset this split's text size;frame;layoutdump")), "16x31 16x31")
    t.check("and the \\ menu's (u>)", cells(b("leader:u>;frame;layoutdump")), "16x31 17x33")


def test_from_lua(t):
    setup(t)
    b = t.blit(t.path("work/a.txt"))
    two(t, b)
    t.check("blit.pane.zoom(n) sets it, and says it", b.last("lua:print(blit.pane.zoom(4));frame"), "blit: 4")
    t.check("blit.pane.get()", b.last("lua:local g = blit.pane.get() print(g.zoom, g.size, g.cell.w, g.cell.h)"), "blit: 4\t17.0\t21\t41")
    t.check("blit.pane.zoom() leaves it", b.last("lua:print(blit.pane.zoom())"), "blit: 4")
    t.check("blit.pane.zoom(0): the window's", cells(b("lua:blit.pane.zoom(0);frame;layoutdump")), "16x31 16x31")


def lines(t, script, arg=None):
    """Every line a run printed, ended as session.py's runs are: when the
    script quits, by that (which keeps the session)."""
    b = t.blit(*([arg] if arg else []))
    a = b._send({"script": script})
    if "error" in a:
        raise drive.Failed(a["error"])
    try:
        b.proc.stdin.close()
    except BrokenPipeError:
        pass
    b.proc.wait(timeout=60)
    return [l.replace(t.dir, "~") for l in b.started + a.get("log", []) + a.get("out", [])]


def test_kept_in_the_session(t):
    setup(t)
    W = t.path("work")
    lines(t, "folder:{W};open:{W}/a.txt;key:cmd+\\;open:{W}/b.txt;frame;key:cmd+alt+=;key:cmd+alt+=;key:cmd+alt+=;line:41;frame;quit".format(W=W))
    back = lines(t, "frame;zoomdump;layoutdump;statusdump", W)
    t.check("the folder opened again: the split's size", [l for l in back if l.startswith("zoom ")], ["zoom +0=13pt/16x31 *+3=16pt/20x38 fonts 1"])
    t.check("its cells", cells(back), "16x31 20x38")


def test_a_window_on_a_display_of_another_scale(t):
    # The first window draws at scale 2 (two pixels a point); the second is
    # put on a display of scale 1, then moved to one of scale 2. A split's
    # cell is the BLIT_CELL one (16x31 at 26 pixels) in proportion.
    setup(t)
    b = t.blit(t.path("work/a.txt"), size="1400x800")
    sizes = lambda: b.last("zoomdump").split(" fonts")[0]
    b("open:%s;frame;command:Move the tab to a new window;window:1;windowscale:1;frame" % t.path("work/b.txt"))
    b("key:cmd+alt+=;key:cmd+alt+=;frame")
    t.check("zoomed in the window of scale 1: its 15 points are 15 pixels", sizes(), "zoom +0=13pt/16x31 *+2=15pt/9x18")
    t.check("the first window bigger (Cmd+= there): the other's split stays at its scale", (b("window:0;key:cmd+=;frame"), sizes())[1], "zoom +0=14pt/17x33 *+2=16pt/10x19")
    t.check("Cmd+= in the window of scale 1: the first window's text still at 2", (b("window:1;key:cmd+=;frame"), sizes())[1], "zoom +0=15pt/18x36 *+2=17pt/10x20")
    t.check("the window moved to a display of scale 2: its split drawn again at 2", (b("windowscale:2;frame"), sizes())[1], "zoom +0=15pt/18x36 *+2=17pt/21x41")


def test_no_room_at_the_new_scale(t):
    # Moved to a display so fine that the atlas has no room for its splits'
    # sizes there: each goes back to the window's, and that is said (kept,
    # they would be drawn with a font the atlas has nothing of).
    setup(t)
    b = t.blit(t.path("work/a.txt"), size="1400x800")
    far = t.path("work/b.txt")
    b("open:%s;frame;command:Move the tab to a new window;window:1;windowscale:1;frame" % far)
    larger = lambda n: ";key:cmd+alt+=" * n + ";frame"
    b("frame" + larger(2) + ";key:cmd+\\;open:%s;frame" % far + larger(4) + ";key:cmd+\\;open:%s;frame" % far + larger(7))
    t.check("three splits, each of its own size", b.last("zoomdump"), "zoom +0=13pt/16x31 +2=15pt/9x18 +4=17pt/10x20 *+7=20pt/12x24 fonts 4")
    out = b("windowscale:6;frame;frame;zoomdump")
    t.check("no room: said once, each split at the window's size", (sum("No room in the glyph atlas" in l for l in out), out[-1]), (1, "zoom +0=13pt/16x31 +0=13pt/16x31 +0=13pt/16x31 *+0=13pt/16x31 fonts 0"))


def test_a_window_of_another_scale_closed(t):
    # Its font goes with it, and the first window draws on (its atlas has no
    # page of that font left).
    setup(t)
    b = t.blit(t.path("work/a.txt"), size="1400x800")
    b("open:%s;frame;command:Move the tab to a new window;window:1;windowscale:1;frame;key:cmd+alt+=;frame;windowclose;frame;window:0;frame;key:cmd+=;frame;key:cmd+-;frame" % t.path("work/b.txt"))
    t.check("closed, its tab home, the first window drawn again", b.last("frame;windowdump"), "windows: >0: [a.txt *b.txt]")


def test_a_terminal_zoomed(t):
    setup(t)
    t.env["BLIT_TERM_SHELL"] = "exec env PS1='$ ' %s -i" % ("/bin/dash" if t.mac else "/bin/sh")  # (as tests/drive/term.py has it)
    b = t.blit(t.path("work/a.txt"), size="1200x600")
    size = lambda got: got.split()[-1]  # termdump's ROWSxCOLS
    before = size(b.last("workdir:%s;term;frame;termwait:$;frame;termdump" % t.path("work")))
    after = size(b.last("command:Make this split's text bigger;command:Make this split's text bigger;command:Make this split's text bigger;command:Make this split's text bigger;frame;frame;termdump"))
    rows = lambda s: tuple(int(v) for v in s.split("x"))
    t.check("fewer rows and columns fit the zoomed terminal", (rows(after)[0] < rows(before)[0], rows(after)[1] < rows(before)[1]), (True, True))
    r, c = rows(after)
    t.check("and its program is told so", "%d %d" % (r, c) in b.last("text:stty size;key:Return;termwait:%d %d;termlast:$;termdump" % (r, c)), True)
