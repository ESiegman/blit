"""More windows than the first: a tab moved to a window of its own and back,
splits in that window, its last tab closed, its close button, and clicks
and keys there going to its own splits.

Off a display a window has no window of the system's: `window:N` makes the
script's events and frames window N's (0 the first, then in the order made),
`windowdump` prints each window's splits and their tabs (the one in front
starred, ">" before the window with the keyboard), and `dump` the chosen
window's arrangement as splits.py prints it.
"""

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n"
SIZE = "1400x800"
NEW = "command:Move the tab to a new window"
HOME = "command:Move the tab to the first window"


def setup(t):
    t.init(INIT)
    for f in "abc":
        t.write("work/%s.txt" % f, "".join("line %d of %s\n" % (i, f) for i in range(100)))
    T = t.path("work")
    return T, "open:%s/b.txt;open:%s/c.txt;frame" % (T, T)


def windows(t, name, script, want, files=("work/a.txt",)):
    out = [l for l in t.once(script + ";windowdump", *[t.path(f) for f in files], size=SIZE) if l.startswith("windows:")]
    t.check(name, out[-1] if out else "", want)


def test_a_tab_in_a_window_of_its_own(t):
    T, three = setup(t)
    windows(t, "the tab in front goes to a new window, which has the keyboard", three + ";" + NEW, "windows: 0: [a.txt *b.txt] | >1: [*c.txt]")
    windows(t, "and back to the first window's split", three + ";%s;frame;%s" % (NEW, HOME), "windows: >0: [a.txt b.txt *c.txt]")
    windows(t, "a second window more, from the first", three + ";%s;window:0;windowfocus;%s" % (NEW, NEW), "windows: 0: [*a.txt] | 1: [*c.txt] | >2: [*b.txt]")
    windows(t, "the first window's only tab stays", NEW, "windows: >0: [*a.txt]")


def test_typing_and_splits_in_another_window(t):
    T, three = setup(t)
    b = t.blit(t.path("work/a.txt"), size=SIZE)
    b(three + ";" + NEW + ";window:1;frame;text:XY;frame")
    t.check("what is typed goes to the window's split", b.last("window:0;views"), "views: [b.txt#2 0:0 line 0 of b] [c.txt#3 0:2 XYline 0 of c]<")
    b("window:1;key:cmd+\\;key:Escape;frame")
    t.check("a split made in the window is the window's", b.last("dump"), "H([c.txt*] | >[untitled*])0.50")
    t.check("the first window's splits as they were", b.last("window:0;dump"), "[a.txt b.txt*]")
    # A click in the first window gives it the keyboard back; one in the
    # other window's split gives that split the keyboard.
    b("window:0;frame")
    lay = drive.Layout(b("layoutdump"))
    b("click:%s;frame" % drive.xy(lay.splits[0].middle()))
    t.check("a click in the first window: its split has the keyboard", b.last("windowdump"), "windows: >0: [a.txt *b.txt] | 1: [*c.txt] [*untitled]")
    b("window:1;frame")
    lay = drive.Layout(b("layoutdump"))
    t.check("the other window's frame has its own splits alone", len(lay.splits), 2)
    b("click:%s;frame" % drive.xy(lay.splits[0].middle()))
    t.check("a click there: that split has the keyboard", b.last("windowdump"), "windows: 0: [a.txt *b.txt] | >1: [*c.txt] [*untitled]")
    got = b.last("text:Q;window:0;views")
    t.check("and keys go to it (where the click put its cursor)", "of cQ]<" in got, True)


def test_closing_another_window(t):
    T, three = setup(t)
    windows(t, "its last tab closed: the window goes, the keyboard back in the first", three + ";%s;window:1;frame;key:cmd+W;frame" % NEW, "windows: >0: [a.txt *b.txt]")
    windows(t, "its close button: its tabs back in the first window", three + ";%s;window:1;key:cmd+T;frame;windowclose;frame" % NEW, "windows: >0: [a.txt b.txt c.txt *untitled]")
    windows(t, "Cmd+Shift+W on its only split: the same", three + ";%s;window:1;frame;key:cmd+shift+W;frame" % NEW, "windows: >0: [a.txt b.txt *c.txt]")
    windows(t, "brought to the front, it takes the keyboard", three + ";%s;window:0;windowfocus;window:1;windowfocus" % NEW, "windows: 0: [a.txt *b.txt] | >1: [*c.txt]")
    windows(t, "and the first window back", three + ";%s;window:1;windowfocus;window:0;windowfocus" % NEW, "windows: >0: [a.txt *b.txt] | 1: [*c.txt]")


def test_quitting_with_files_in_two_windows(t):
    # Quitting from one window asks about the files of every window, and
    # saves them all; so does Save all.
    T, three = setup(t)
    begin = "key:Home;text:A;%s;key:Home;text:B;%s;window:1;frame" % (three.replace("open:%s/b.txt;" % T, ""), NEW)
    out = t.once(begin + ";answer:save;key:cmd+q;asked", t.path("work/a.txt"), size=SIZE)
    t.check("asked about both", out[-1:], ["Save the changes to a.txt and c.txt before quitting?"])
    t.check("and both saved", [open(t.path("work/%s.txt" % f)).readline() for f in "ac"], ["Aline 0 of a\n", "Bline 0 of c\n"])
    out = t.once(begin + ";window:0;frame;answer:dontsave;key:cmd+q;asked", t.path("work/a.txt"), size=SIZE)
    t.check("from the first window too", out[-1:], ["Save the changes to a.txt and c.txt before quitting?"])
    t.once(begin + ";command:Save all;frame", t.path("work/a.txt"), size=SIZE)
    t.check("Save all from one window: both", [open(t.path("work/%s.txt" % f)).readline() for f in "ac"], ["AAline 0 of a\n", "BBline 0 of c\n"])


def test_kept_in_the_session(t):
    # A window of its own is not kept: its tabs come back beside the first
    # window's splits.
    T, three = setup(t)
    out = [l for l in t.once("folder:%s;%s;%s;sessiondump" % (T, three, NEW), t.path("work/a.txt"), size=SIZE) if (l.startswith("file\t") and "c.txt" in l) or l.startswith("H\t")]
    t.check("the other window's tab in the session, beside the first window's", [l.split("\t")[0] for l in out], ["H", "file"])


def test_a_layout_put_in_place(t):
    # A saved layout put in place takes every window's tabs into the first.
    T, three = setup(t)
    windows(t, "the other window's tabs in the first window, arranged as the layout says", "folder:%s;%s;lua:blit.layout.save('two');%s;window:1;lua:blit.layout.restore('two');frame" % (T, three, NEW), "windows: >0: [a.txt b.txt *c.txt]")


def test_a_tab_dragged_out_of_the_window(t):
    T, three = setup(t)
    b = t.blit(t.path("work/a.txt"), size=SIZE)
    b(three)
    lay = drive.Layout(b("layoutdump"))
    tab = lay.splits[0].tab("c.txt")
    b("click:%s;drag:%d,%d;drag:%d,%d;drag:-40,-30;release;frame" % (drive.xy(tab), tab[0] + 10, tab[1] + 10, tab[0] + 40, tab[1] + 60))
    t.check("let go outside the window: a window of its own", b.last("windowdump"), "windows: 0: [a.txt *b.txt] | >1: [*c.txt]")
    b("window:1;frame")
    lay = drive.Layout(b("layoutdump"))
    tab = lay.splits[0].tab("c.txt")
    b("click:%s;drag:%d,%d;drag:-40,-30;release;frame" % (drive.xy(tab), tab[0] + 10, tab[1] + 10))
    t.check("the window's only tab dragged out: the window is what moves, nothing else", b.last("windowdump"), "windows: 0: [a.txt *b.txt] | >1: [*c.txt]")
    b("window:0;frame")
    lay = drive.Layout(b("layoutdump"))
    tab = lay.splits[0].tab("a.txt")
    b("click:%s;drag:%d,%d;drag:%d,%d;release;frame" % (drive.xy(tab), tab[0] + 10, tab[1] + 10, tab[0] + 20, lay.window[1] + 40))
    t.check("out at the bottom: a second window", b.last("windowdump"), "windows: 0: [*b.txt] | 1: [*c.txt] | >2: [*a.txt]")
    b("window:0;frame")
    lay = drive.Layout(b("layoutdump"))
    tab = lay.splits[0].tab("b.txt")
    b("click:%s;drag:%d,%d;drag:-40,-30;release;frame" % (drive.xy(tab), tab[0] + 10, tab[1] + 10))
    t.check("the first window's last tab stays", b.last("windowdump"), "windows: >0: [*b.txt] | 1: [*c.txt] | 2: [*a.txt]")


def test_let_go_where_the_screen_is_not_known(t):
    # As on Wayland: which window the pointer is over is known only with its
    # next motion, once the button is up.
    T, three = setup(t)
    b = t.blit(t.path("work/a.txt"), size=SIZE)
    b(three + ";windowlate:1;" + NEW)
    lay = drive.Layout(b("layoutdump"))
    tab = lay.splits[0].tab("b.txt")
    out = "click:%s;drag:%d,%d;drag:-40,-30;release" % (drive.xy(tab), tab[0] + 10, tab[1] + 10)
    b(out)
    t.check("let go outside the window: nothing yet", b.last("windowdump"), "windows: >0: [a.txt *b.txt] | 1: [*c.txt]")
    b("window:1;mouse:300,300;frame")
    t.check("the pointer comes into another window: into that one", b.last("windowdump"), "windows: 0: [*a.txt] | >1: [c.txt *b.txt]")
    lay = drive.Layout(b("layoutdump"))
    tab = lay.splits[0].tab("c.txt")
    b("click:%s;drag:%d,%d;drag:-40,-30;release;wait:400;frame" % (drive.xy(tab), tab[0] + 10, tab[1] + 10))
    t.check("into none: a window of its own", b.last("windowdump"), "windows: 0: [*a.txt] | 1: [*b.txt] | >2: [*c.txt]")


def test_a_drag_ended_by_another_program(t):
    # The keyboard goes to another program with a tab held: it is let go, and
    # does not follow the mouse once that is back.
    T, three = setup(t)
    b = t.blit(t.path("work/a.txt"), size=SIZE)
    b(three)
    sp = drive.Layout(b("layoutdump")).splits[0]
    a, c = sp.tab("a.txt"), sp.tab("c.txt")
    held = "click:%s;drag:%d,%d" % (drive.xy(c), c[0] - 10, c[1])
    b(held + ";blur;mouse:%s;frame" % drive.xy(a))
    t.check("the tabs as they were", b.last("tabsdump"), "a.txt | b.txt | c.txt")
    b(held + ";drag:%d,%d;release;frame" % (a[0] - 20, a[1]))
    t.check("held all the way: first", b.last("tabsdump"), "c.txt | a.txt | b.txt")


def test_a_tabs_menu(t):
    T, three = setup(t)
    b = t.blit(t.path("work/a.txt"), size=SIZE)
    b(three)
    lay = drive.Layout(b("layoutdump"))
    b("rclick:%s" % drive.xy(lay.splits[0].tab("a.txt")))
    t.check("a right click on a tab: its menu", "Move to a new window" in b.last("contextdump"), True)
    b("contextpick:Move to a new window;frame")
    t.check("chosen: that tab (not the one in front) in a window of its own", b.last("windowdump"), "windows: 0: [*b.txt c.txt] | >1: [*a.txt]")
    b("window:1;frame")
    lay = drive.Layout(b("layoutdump"))
    b("rclick:%s" % drive.xy(lay.splits[0].tab("a.txt")))
    b("contextpick:Move to the first window;frame")
    t.check("and back, from its menu there", b.last("windowdump"), "windows: >0: [b.txt c.txt *a.txt]")
