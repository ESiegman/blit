"""Tabs and splits, driven the way a person drives them: scripted mouse and
key events through the real event handlers, drawing into a texture, with
the arrangement that results printed and compared with what it should be.

A split is printed as its tabs in brackets, the one in front starred, the
split with the keyboard marked ">"; H(.. | ..) is two side by side and
V(.. / ..) one above the other, each followed by the first one's share.

Where to press and let go is read from the frame (layoutdump, treedump),
so the tests hold for any font and frame.
"""

import re
import sys

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n"
SHELL = "exec env PS1='$ ' /bin/sh -i"
SIZE = "1600x900"


def setup(t):
    """Four files of 200 lines in work/."""
    t.init(INIT)
    t.env["BLIT_TERM_SHELL"] = SHELL
    for f in "abcd":
        t.write("work/%s.txt" % f, "".join("line %d of %s\n" % (i, f) for i in range(200)))
    T = t.path("work")
    two = "open:%s/b.txt;key:cmd+\\;open:%s/c.txt;frame" % (T, T)
    return T, two, "key:cmd+B;panel;" + two


def layout(t, script):
    """The frame once SCRIPT has run, and the tree's rows (name: the middle of the row, down)."""
    out = t.once("workdir:%s;%s;frame;frame;layoutdump;treedump" % (t.path("work"), script), t.path("work/a.txt"), size=SIZE)
    tree = {}
    for l in out:
        if l.startswith("tree:"):
            for name, y in re.findall(r" [>*]*([^ @]+)@(\d+)", l):
                tree[name] = int(y)
    return drive.Layout(out), tree


def dump(t, name, script, want):
    """The last line the script's "dump" prints."""
    out = t.once(script + ";dump", t.path("work/a.txt"), size=SIZE)
    got = out[-1] if out else ""
    if hasattr(want, "pattern"):  # (a pattern: what it got if that does not fit it)
        got, want = (want.pattern if re.fullmatch(want, got) else got), want.pattern
    t.check(name, got, want)


def views(t, name, script, want):
    """The last line the script's "views" prints (each split's file in
    front, its document, the split's own cursor as line:column, and that
    line)."""
    out = [l for l in t.once(script + ";views", t.path("work/a.txt"), size=SIZE) if l.startswith("views:")]
    t.check(name, out[-1] if out else "", want)


def test_dragging_tabs_and_splits(t):
    T, two, panel = setup(t)
    dump(t, "the starting point", two, "H([a.txt b.txt*] | >[c.txt*])0.50")
    lay, _ = layout(t, two)
    L, R = lay.splits
    xy = drive.xy
    away = xy(L.at(0.5, 0.3))  # (a drag begun: off the bar, over the split's text)
    b, c = xy(L.tab("b.txt")), xy(R.tab("c.txt"))
    dump(t, "a tab to the right edge of the other split: a new split there", two + ";click:%s;drag:%s;drag:%s;release" % (b, away, xy(R.at(0.97, 0.5))), "H([a.txt*] | H([c.txt*] | >[b.txt*])0.50)0.50")
    dump(t, "a tab into the middle of the other split: among its tabs", two + ";click:%s;drag:%s;drag:%s;release" % (b, away, xy(R.middle())), "H([a.txt*] | >[c.txt b.txt*])0.50")
    first = (R.tabs["c.txt"][0] + 4, R.bar_y())
    dump(t, "a tab onto the other split's bar, before its first tab", two + ";click:%s;drag:%s;drag:%s;release" % (b, away, xy(first)), "H([a.txt*] | >[b.txt* c.txt])0.50")
    dump(t, "a tab to the bottom edge of its own split", two + ";click:%s;drag:%s;drag:%s;release" % (b, xy(L.at(0.3, 0.5)), xy(L.at(0.4, 0.97))), "H(V([a.txt*] / >[b.txt*])0.50 | [c.txt*])0.50")
    dump(t, "a split's only tab to the far edge of the other: the split moves", two + ";click:%s;drag:%s;drag:%s;release" % (c, xy(R.at(0.2, 0.3)), xy(L.at(0.03, 0.5))), "H(>[c.txt*] | [a.txt b.txt*])0.50")
    dump(t, "a split's only tab into the other's middle: the split goes", two + ";click:%s;drag:%s;drag:%s;release" % (c, xy(R.at(0.2, 0.3)), xy(L.middle())), ">[a.txt b.txt c.txt*]")
    dump(t, "a tab let go over the middle of its own split: nothing", two + ";click:%s;drag:%s;drag:%s;release" % (b, xy(L.at(0.3, 0.5)), xy(L.middle())), "H(>[a.txt b.txt*] | [c.txt*])0.50")
    dump(t, "a tab dragged out and Esc pressed: nothing", two + ";click:%s;drag:%s;drag:%s;key:Escape;release" % (b, away, xy(R.at(0.97, 0.5))), "H(>[a.txt b.txt*] | [c.txt*])0.50")
    empty = xy(((L.plus + L.x1) // 2 + 8, L.bar_y()))  # (the bar past its "+")
    dump(t, "a group, by the empty part of its bar, to the bottom of the other", two + ";click:%s;drag:%s;drag:%s;release" % (empty, away, xy(R.at(0.5, 0.97))), "V([c.txt*] / >[a.txt b.txt*])0.50")
    dump(t, "a group into the middle of the other: the tabs join it", two + ";click:%s;drag:%s;drag:%s;release" % (empty, away, xy(R.middle())), ">[c.txt a.txt b.txt*]")
    past = xy((L.tabs["b.txt"][1] - 4, L.bar_y()))
    dump(t, "a tab moved along its own bar", two + ";click:%s;drag:%s;release" % (xy(L.tab("a.txt")), past), "H(>[b.txt a.txt*] | [c.txt*])0.50")
    # The divider between them, dragged half way to the right edge; the wheel.
    y = L.middle()[1]
    div, to = (L.x1 + R.x0) // 2, (L.x1 + R.x0) // 2 + (R.x1 - L.x0) // 4
    dump(t, "the divider dragged", two + ";click:%d,%d;drag:%d,%d;release" % (div, y, to, y), re.compile(r"H\(\[a.txt b.txt\*\] \| >\[c.txt\*\]\)0\.7[4-6]"))
    dump(t, "the wheel scrolls the split under the mouse, not the one with the keyboard", two + ";mouse:%s;wheel:-5" % xy(L.middle()), re.compile(r"H\(\[a.txt b.txt\*\]@[1-9][0-9]* \| >\[c.txt\*\]\)0.50"))


def test_sixteen_splits_at_most(t):
    # Sixteen splits at most (each Cmd+\ opens Go to file for its split; the
    # next one shuts that box and splits again).
    setup(t)
    out = t.once("key:cmd+shift+\\;" * 17 + "key:Escape;frame;dump", t.path("work/a.txt"), size="1600x900")
    got = (out[-1] if out else "").count("[")
    if t.printing:
        print("a seventeenth split is not made\n    %s splits" % got)
    else:
        t.check("a seventeenth split is not made", "%s splits" % got, "16 splits")


def test_files_from_the_tree(t):
    T, two, panel = setup(t)
    lay, tree = layout(t, panel)
    L, R = lay.splits
    xy = drive.xy
    x = lay.panel[0] + 40
    d, b = "%d,%d" % (x, tree["d.txt"]), "%d,%d" % (x, tree["b.txt"])
    away = xy(L.at(0.3, 0.4))
    dump(t, "a file from the tree to the bottom edge of a split: a new split with it", panel + ";click:%s;drag:%s;drag:%s;release" % (d, away, xy(R.at(0.6, 0.97))), "H([a.txt b.txt*] | V([c.txt*] / >[d.txt*])0.50)0.50")
    dump(t, "a file from the tree into the middle of a split", panel + ";click:%s;drag:%s;drag:%s;release" % (d, away, xy(L.middle())), "H(>[a.txt b.txt d.txt*] | [c.txt*])0.50")
    dump(t, "a file from the tree onto a tab bar", panel + ";click:%s;drag:%s;drag:%d,%d;release" % (d, away, (R.plus + R.x1) // 2, R.bar_y()), "H([a.txt b.txt*] | >[c.txt d.txt*])0.50")
    dump(t, "a click on a file in the tree opens it where the keyboard is", panel + ";click:%s;release" % d, "H([a.txt b.txt*] | >[c.txt d.txt*])0.50")
    dump(t, "a file dragged within the panel: nothing", panel + ";click:%s;drag:%d,%d;release" % (d, x + 20, tree["d.txt"] + 20), "H([a.txt b.txt*] | >[c.txt*])0.50")
    dump(t, "a file open in another split, dropped on an edge: a new split shows it too", panel + ";click:%s;drag:%s;drag:%s;release" % (b, away, xy(R.at(0.6, 0.97))), "H([a.txt b.txt*] | V([c.txt*] / >[b.txt*])0.50)0.50")


def test_go_to_file_for_a_new_split(t):
    # Cmd+\ opens Go to file for the new split: what is chosen opens in it.
    T, two, panel = setup(t)
    dump(t, "Cmd+\\: Go to file for the new split, and the file chosen opens there", "workdir:%s;%s;key:cmd+\\;text:d.txt;findwait;key:Return" % (T, two), "H([a.txt b.txt*] | H([c.txt*] | >[d.txt*])0.50)0.50")
    dump(t, "Esc leaves the new split with a new file", two + ";key:cmd+\\;key:Escape", "H([a.txt b.txt*] | H([c.txt*] | >[untitled*])0.50)0.50")
    dump(t, "a file open in another split: the new one shows it too", "workdir:%s;%s;key:cmd+\\;text:a.txt;findwait;key:Return" % (T, two), "H([a.txt b.txt*] | H([c.txt*] | >[a.txt*])0.50)0.50")
    dump(t, "Cmd+\\ again while the box is open: another split", two + ";key:cmd+\\;key:cmd+shift+\\;key:Escape", "H([a.txt b.txt*] | H([c.txt*] | V([untitled*] / >[untitled*])0.50)0.50)0.50")


def test_closing_a_split(t):
    # Cmd+Shift+W closes a split: its tabs join the one beside it.
    T, two, panel = setup(t)
    dump(t, "Cmd+Shift+W: the split goes, its tabs join the one beside it", two + ";key:cmd+shift+W", ">[a.txt b.txt c.txt*]")
    dump(t, "from the left split: its tabs after the right one's, the one in front still in front", two + ";key:cmd+alt+Left;key:cmd+1;key:cmd+shift+W", ">[c.txt a.txt* b.txt]")
    dump(t, "a new file with nothing in it goes with the split", two + ";key:cmd+\\;key:Escape;key:cmd+shift+W", "H([a.txt b.txt*] | >[c.txt*])0.50")
    dump(t, "one with something typed in it does not", two + ";key:cmd+\\;key:Escape;text:x;key:cmd+shift+W", "H([a.txt b.txt*] | >[c.txt untitled*])0.50")
    dump(t, "the last split: its tabs close (unsaved ones asked about), a new file left", two + ";key:cmd+shift+W;text:x;key:cmd+shift+W", ">[untitled*]")
    dump(t, "the terminals' split (Ctrl+`): hidden, its programs still running", two + ";key:ctrl+`;frame;key:cmd+shift+W", "H([a.txt b.txt*] | >[c.txt*])0.50")


def test_closing_the_last_split_under_a_box(t):
    # A box over the splits (the drawer) is none to give the tabs to: the last
    # split closes its tabs, though the box is there still (it goes with the
    # next frame).
    T, two, panel = setup(t)
    lay = drive.Layout(t.once("frame;layoutdump", t.path("work/a.txt"), size=SIZE))
    beside = "click:%d,%d;release;" % (lay.splits[0].x0 + 3, (lay.splits[0].y0 + lay.splits[0].y1) // 2)
    out = t.once("command:Problems in the drawer;frame;drawerdump;" + beside + "key:cmd+shift+W;frame;windowdump", t.path("work/a.txt"), size=SIZE)
    t.check("its tab closed", out[-2:], ["Problems | Problems | keyboard | inside", "windows: >0: [*untitled]"])


def test_one_file_in_two_splits(t):
    # One file in two splits: the same text in both, each with its own place.
    T, two, panel = setup(t)
    self_ = "workdir:%s;key:cmd+\\;text:a.txt;findwait;key:Return" % T
    dump(t, "a file split beside itself: two views of it", self_, "H([a.txt*] | >[a.txt*])0.50")
    views(t, "what is typed in one shows in the other; each has its own cursor", self_ + ";text:XY;key:cmd+alt+Left;key:Down;key:Down", "views: [a.txt#1 2:2 line 2 of a]< [a.txt#1 0:2 XYline 0 of a]")
    views(t, "a line put in above the other's cursor moves it along with its line", "workdir:%s;key:Down;key:Down;key:End;%s;key:Up;key:Up;key:Home;key:Return" % (T, self_), "views: [a.txt#1 3:11 line 2 of a] [a.txt#1 1:0 line 0 of a]<")
    views(t, "undone in one: the other keeps its place in the text", self_ + ";text:XY;key:cmd+alt+Left;key:Down;key:cmd+alt+Right;key:cmd+Z", "views: [a.txt#1 1:2 line 1 of a] [a.txt#1 0:0 line 0 of a]<")
    views(t, "one view of a changed file closed: nothing asked, the other keeps the text", self_ + ";text:XY;key:cmd+W;asked", "views: [a.txt#1 0:2 XYline 0 of a]<")
    dump(t, "and its split goes with it", self_ + ";text:XY;key:cmd+W;asked", ">[a.txt*]")
    dump(t, "Cmd+Shift+W into a split that shows it already: one tab there", self_ + ";open:%s/b.txt;key:cmd+shift+W" % T, ">[a.txt b.txt*]")
    dump(t, "the other split's other tabs stay when its view of the file is closed", self_ + ";open:%s/b.txt;key:cmd+alt+Left;key:cmd+W" % T, ">[a.txt b.txt*]")


def test_tabs(t):
    setup(t)
    dump(t, "tabs: new, next, close, and the last one closed leaves a new file", "key:cmd+T;key:cmd+T;key:ctrl+Tab;key:cmd+W;key:cmd+W;key:cmd+W", ">[untitled*]")
    # (In a terminal Ctrl+W is the program's where Ctrl is the editor's key: Ctrl+F4 closes the tab there.)
    close = "cmd+W" if sys.platform == "darwin" else "ctrl+F4"
    dump(t, "Cmd+W on that empty file, and on a last terminal tab: blit stays, an empty file left", "key:cmd+W;key:cmd+W;key:cmd+W;term;key:%s;key:%s" % (close, close), ">[untitled*]")


def test_closed_tabs_opened_again(t):
    # "Reopen the closed tab" (Cmd+Shift+T): the file closed last, in its
    # split and at its place, its cursor where it was; then the one before.
    T, two, _ = setup(t)
    abc = "open:%s/b.txt;open:%s/c.txt" % (T, T)
    again = "command:Reopen the closed tab"
    dump(t, "a tab closed, open again at its place", abc + ";key:cmd+shift+[;key:cmd+W;%s" % again, ">[a.txt b.txt* c.txt]")
    dump(t, "by its keys, twice: the one before it", abc + ";key:cmd+W;key:cmd+W;key:cmd+shift+T;key:cmd+shift+T", ">[a.txt b.txt c.txt*]")
    views(t, "its cursor where it was", "key:Down;key:Down;key:Right;key:cmd+T;key:ctrl+Tab;key:cmd+W;" + again, "views: [a.txt#3 2:1 line 2 of a]<")
    dump(t, "one opened by hand meanwhile is passed over", abc + ";key:cmd+W;key:cmd+W;open:%s/b.txt;%s;%s" % (T, again, again), ">[a.txt b.txt c.txt*]")
    dump(t, "in the split it was in", two + ";open:%s/d.txt;key:cmd+W;key:cmd+alt+Left;%s" % (T, again), "H([a.txt b.txt*] | >[c.txt d.txt*])0.50")
    out = t.once("%s;open:%s/b.txt;key:cmd+W;lua:os.remove('%s/b.txt');%s;dump" % (again, T, T, again), t.path("work/a.txt"), size=SIZE)
    t.check("none closed, and one that is no longer there: said", [l.replace(t.dir, "~") for l in out], ["blit: No closed file to open again", "blit: ~/work/b.txt is no longer there: not opened again", ">[a.txt*]"])
    t.write("work/b.txt", "b\n")
    t.write("other/z.txt", "z\n")
    out = t.once("folder:%s;open:%s/a.txt;open:%s/b.txt;key:cmd+W;folder:%s;frame;%s;dump" % (T, T, T, t.path("other"), again), size=SIZE, env={"BLIT_STATE_DIR": t.path("state")})
    t.check("the last folder's are not opened in another's", out[-2:], ["blit: No closed file to open again", ">[untitled*]"])


def test_closing_several_tabs(t):
    # "Close the other tabs", "Close all tabs": each asked about as closing
    # it alone would; Cancel keeps it and the rest.
    T, two, _ = setup(t)
    abc = "open:%s/b.txt;open:%s/c.txt" % (T, T)
    others, every = "command:Close the other tabs", "command:Close all tabs"
    dump(t, "the others", abc + ";key:cmd+shift+[;" + others, ">[b.txt*]")
    dump(t, "the others, of this split alone", two + ";open:%s/d.txt;%s" % (T, others), "H([a.txt b.txt*] | >[d.txt*])0.50")
    dump(t, "all, of every split", two + ";" + every, ">[untitled*]")
    dump(t, "with one changed, Cancel: it and those after it stay", abc + ";key:cmd+shift+[;text:X;key:cmd+shift+];answer:cancel;" + every, ">[b.txt* c.txt]")
    out = t.once(abc + ";key:cmd+shift+[;text:X;key:cmd+shift+];answer:save;%s;dump" % others, t.path("work/a.txt"), size=SIZE)
    with open(t.path("work/b.txt")) as f:
        t.check("answered Save: saved and closed, the one kept in front", (out[-1:], f.readline()), ([">[c.txt*]"], "Xline 0 of b\n"))
    # A file changed on disk waits for the answer to its save; the rest go
    # on once it is given, and stay where it is called off.
    f = t.path("work/b.txt")
    asks = abc + ";key:cmd+shift+[;text:MINE;lua:local f = io.open('%s', 'w') f:write('there\\n') f:close();answer:save;%s;frame;" % (f, every)
    dump(t, "one that asks whether to save over what is on disk: the rest wait", asks, re.compile(r">\[b\.txt\* c\.txt\]"))
    dump(t, "Save over it: they go on", asks + "key:Return;frame", ">[untitled*]")
    dump(t, "called off: they stay", asks + "key:Escape;frame;frame;key:cmd+T;key:cmd+W", re.compile(r">\[b\.txt\*? c\.txt\*?\]"))
    dump(t, "the terminals along the bottom stay (the only split then, as after closing the last tab above them)", abc + ";key:ctrl+`;frame;termwait:$;key:cmd+alt+Up;" + every, ">[Terminal*]")
    lay, _ = layout(t, abc)
    x, y = lay.splits[0].tab("b.txt")
    out = t.once("workdir:%s;%s;frame;frame;rclick:%d,%d;frame;contextdump" % (T, abc, x, y), t.path("work/a.txt"), size=SIZE)
    t.check("and on a tab's menu", [w in out[-1] for w in ("Close the tab", "Close the other tabs", "Close all tabs", "Reopen the closed tab")], [True] * 4)
