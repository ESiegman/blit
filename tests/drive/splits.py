"""Tabs and splits, driven the way a person drives them: scripted mouse and
key events through the real event handlers, drawing into a texture, with
the arrangement that results printed and compared with what it should be.

A split is printed as its tabs in brackets, the one in front starred, the
split with the keyboard marked ">"; H(.. | ..) is two side by side and
V(.. / ..) one above the other, each followed by the first one's share.

The mouse positions below are for a 16 x 31 pixel cell (the default font
at 13 pt on macOS). With another cell size the test is skipped (exit 77).
"""

import subprocess
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n"
SHELL = "exec env PS1='$ ' /bin/sh -i"


def setup(t):
    """Four files of 200 lines in work/, and the cell size the positions are for."""
    t.init(INIT)
    t.env["BLIT_TERM_SHELL"] = SHELL
    for f in "abcd":
        t.write("work/%s.txt" % f, "".join("line %d of %s\n" % (i, f) for i in range(200)))
    info = subprocess.run([t.binary, "--offscreen", "1600x900", "--info", t.path("work/a.txt")], env=t.env, cwd=t.dir, capture_output=True, text=True).stdout
    if "cell 16 x 31 px" not in info:
        t.skip("the cell size here is not the one the mouse positions were written for")
    T = t.path("work")
    two = "open:%s/b.txt;key:cmd+\\;open:%s/c.txt;frame" % (T, T)
    return T, two, "key:cmd+B;panel;" + two


def dump(t, name, script, want):
    """The last line the script's "dump" prints."""
    out = t.once(script + ";dump", t.path("work/a.txt"), size="1600x900")
    t.check(name, out[-1] if out else "", want)


def views(t, name, script, want):
    """The last line the script's "views" prints (each split's file in
    front, its document, the split's own cursor as line:column, and that
    line)."""
    out = [l for l in t.once(script + ";views", t.path("work/a.txt"), size="1600x900") if l.startswith("views:")]
    t.check(name, out[-1] if out else "", want)


def test_dragging_tabs_and_splits(t):
    T, two, panel = setup(t)
    dump(t, "the starting point", two, "H([a.txt b.txt*] | >[c.txt*])0.50")
    dump(t, "a tab to the right edge of the other split: a new split there", two + ";click:136,12;drag:300,100;drag:760,250;release", "H([a.txt*] | H([c.txt*] | >[b.txt*])0.50)0.50")
    dump(t, "a tab into the middle of the other split: among its tabs", two + ";click:136,12;drag:300,100;drag:600,250;release", "H([a.txt*] | >[c.txt b.txt*])0.50")
    dump(t, "a tab onto the other split's bar, before its first tab", two + ";click:136,12;drag:300,100;drag:420,12;release", "H([a.txt*] | >[b.txt* c.txt])0.50")
    dump(t, "a tab to the bottom edge of its own split", two + ";click:136,12;drag:136,200;drag:200,430;release", "H(V([a.txt*] / >[b.txt*])0.50 | [c.txt*])0.50")
    dump(t, "a split's only tab to the far edge of the other: the split moves", two + ";click:440,12;drag:440,100;drag:20,250;release", "H(>[c.txt*] | [a.txt b.txt*])0.50")
    dump(t, "a split's only tab into the other's middle: the split goes", two + ";click:440,12;drag:440,100;drag:200,250;release", ">[a.txt b.txt c.txt*]")
    dump(t, "a tab let go over the middle of its own split: nothing", two + ";click:136,12;drag:136,200;drag:200,250;release", "H(>[a.txt b.txt*] | [c.txt*])0.50")
    dump(t, "a tab dragged out and Esc pressed: nothing", two + ";click:136,12;drag:300,100;drag:760,250;key:Escape;release", "H(>[a.txt b.txt*] | [c.txt*])0.50")
    dump(t, "a group, by the empty part of its bar, to the bottom of the other", two + ";click:350,12;drag:350,100;drag:600,430;release", "V([c.txt*] / >[a.txt b.txt*])0.50")
    dump(t, "a group into the middle of the other: the tabs join it", two + ";click:350,12;drag:350,100;drag:600,250;release", ">[c.txt a.txt b.txt*]")
    dump(t, "a tab moved along its own bar", two + ";click:40,12;drag:180,12;release", "H(>[b.txt a.txt*] | [c.txt*])0.50")
    dump(t, "closing a split's last tab closes the split", two + ";key:cmd+W", ">[a.txt b.txt*]")
    dump(t, "a split below, and the keyboard moved up, left and back", two + ";key:cmd+shift+\\;key:Escape;key:cmd+alt+Up;key:cmd+alt+Left;key:cmd+alt+Right", "H([a.txt b.txt*] | V([c.txt*] / >[untitled*])0.50)0.50")
    dump(t, "the divider dragged", two + ";click:400,200;drag:600,200;release", "H([a.txt b.txt*] | >[c.txt*])0.75")
    dump(t, "the wheel scrolls the split under the mouse, not the one with the keyboard", two + ";mouse:200,200;wheel:-5", "H([a.txt b.txt*]@16 | >[c.txt*])0.50")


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
    dump(t, "a file from the tree to the bottom edge of a split: a new split with it", panel + ";click:60,90;drag:300,300;drag:660,430;release", "H([a.txt b.txt*] | V([c.txt*] / >[d.txt*])0.50)0.50")
    dump(t, "a file from the tree into the middle of a split", panel + ";click:60,90;drag:300,250;drag:400,250;release", "H(>[a.txt b.txt d.txt*] | [c.txt*])0.50")
    dump(t, "a file from the tree onto a tab bar", panel + ";click:60,90;drag:300,100;drag:600,12;release", "H([a.txt b.txt*] | >[c.txt d.txt*])0.50")
    dump(t, "a click on a file in the tree opens it where the keyboard is", panel + ";click:60,90;release", "H([a.txt b.txt*] | >[c.txt d.txt*])0.50")
    dump(t, "a file dragged within the panel: nothing", panel + ";click:60,90;drag:80,110;release", "H([a.txt b.txt*] | >[c.txt*])0.50")
    dump(t, "a file open in another split, dropped on an edge: a new split shows it too", panel + ";click:60,59;drag:300,300;drag:660,430;release", "H([a.txt b.txt*] | V([c.txt*] / >[b.txt*])0.50)0.50")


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
