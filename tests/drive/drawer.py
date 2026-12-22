"""The drawer (appdrawer.cpp): the terminal, or a side panel tab, in a box
over the splits, gone with the same key or Esc, the splits under it where
they were; what is in it kept; the keyboard back after; Esc a program's own
in a terminal; kept by no layout; in a window more too.

`drawerdump` prints the tool, its tab, whether it has the keyboard and
whether its box is inside the splits, or "no drawer".
"""

import re

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
SIZE = "1200x800"
KEY = "key:ctrl+alt+`;frame"
TERM = "command:Show or hide the drawer;frame;termwait:$;frame"  # (a key's own text is dropped after it: a script's text comes with none)
OPEN = "Terminal | Terminal | keyboard | inside"


def setup(t, init=INIT):
    t.init(init)
    t.env["BLIT_TERM_SHELL"] = "exec env PS1='$ ' %s -i" % ("/bin/dash" if t.mac else "/bin/sh")
    t.write("work/a.txt", "".join("line %d\n" % i for i in range(60)))
    t.write("work/b.txt", "bee\n")
    # A program that marks its prompt as a shell does (OSC 133), then waits.
    t.write("work/prompt.sh", "stty -echo\nprintf '\\033]133;A\\007PS> \\033]133;B\\007'\nread x\nprintf '\\033]133;C\\007RAN'\nread x\n")
    # And one that says the byte typed at it.
    t.write("work/keys.py", "import os, tty\ntty.setraw(0)\nos.write(1, b'READY\\r\\n')\nos.write(1, b'GOT %d' % os.read(0, 1)[0])\nos.read(0, 1)\n")
    return t.path("work/a.txt")


def out(t, script, *files):
    return t.once(script, *files, size=SIZE)


def last(t, script, *files):
    got = out(t, script, *files)
    return got[-1] if got else ""


def test_the_terminal_comes_and_goes(t):
    a = setup(t)
    t.check("the terminal in the drawer, with the keyboard", last(t, KEY + ";drawerdump", a), OPEN)
    t.check("the same key: gone, the keyboard back", out(t, TERM + ";" + KEY + ";drawerdump;key:Home;text:X;frame;vimdump", a)[-2:], ["no drawer", out(t, "text:X;frame;vimdump", a)[-1]])
    t.check("what is in it is kept", "kept42" in last(t, TERM + ";text:echo kept$((40+2));key:Return;termwait:kept42;" + KEY + ";" + KEY + ";termdump", a), True)
    t.check("and on show as the split Ctrl+` has", "kept42" in last(t, TERM + ";text:echo kept$((40+2));key:Return;termwait:kept42;" + KEY + ";key:ctrl+`;frame;termdump", a), True)
    got = [re.sub(r"^\*", "", l) for l in out(t, "command:Split to the right;frame;key:Escape;frame;layoutdump;" + TERM + ";layoutdump;" + KEY + ";layoutdump", a) if re.match(r"\*?split ", l)]
    t.check("the splits under it do not move", (len(got), got[:2] == got[2:4] == got[-2:]), (7, True))  # (the drawer is the third in the middle one)


def test_the_split_s_terminal(t):
    a = setup(t)
    dock = "key:ctrl+`;frame;termwait:$"
    t.check("in its split already: the key goes to it there, and back", out(t, dock + ";key:ctrl+`;frame;key:ctrl+`;frame;" + KEY + ";drawerdump;windowdump;text:X;frame;command:Show or hide the drawer;frame;windowdump", a)[-1],
            "windows: >0: [*a.txt] [*Terminal]")
    t.check("Ctrl+` from the drawer hides it, and then shows the split", out(t, TERM + ";key:ctrl+`;frame;drawerdump;windowdump;key:ctrl+`;frame;drawerdump;windowdump", a)[-4:],
            ["no drawer", "windows: >0: [*a.txt]", "no drawer", "windows: >0: [*a.txt] [*Terminal]"])
    t.check("another terminal, in the drawer", last(t, TERM + ";key:ctrl+shift+`;frame;termwait:$;frame;drawerdump", a), OPEN)
    t.check("its shell ended: the drawer gone, another the next time", out(t, TERM + ";text:exit;key:Return;termend;frame;drawerdump;" + TERM + ";drawerdump", a)[-2:], ["no drawer", OPEN])


def test_esc_in_a_terminal(t):
    a = setup(t)
    t.check("Esc is the program's", out(t, TERM + ";text:python3 keys.py;key:Return;termwait:READY;key:Escape;termwait:GOT 27;frame;drawerdump", a)[-1], OPEN)
    t.check("a shell that marks nothing: the shell's", last(t, TERM + ";key:Escape;frame;drawerdump", a), OPEN)
    marked = "exec sh %s" % t.path("work/prompt.sh")
    t.env["BLIT_TERM_SHELL"] = marked
    wait = KEY + ";termwait:PS>;frame"
    t.check("at an empty prompt, by its marks: Esc closes the drawer", last(t, wait + ";key:Escape;frame;drawerdump", a), "no drawer")
    t.check("with a command running: the command's", last(t, wait + ";key:Return;termwait:RAN;key:Escape;frame;drawerdump", a), OPEN)


def test_a_side_panel_tab(t):
    a = setup(t)
    show = "command:Problems in the drawer;frame"
    t.check("Problems in the drawer", last(t, show + ";drawerdump", a), "Problems | Problems | keyboard | inside")
    t.check("Esc closes it", last(t, show + ";key:Escape;frame;drawerdump", a), "no drawer")
    t.check("the same command does", last(t, show + ";" + show + ";drawerdump", a), "no drawer")
    t.check("the key brings the last one back", last(t, show + ";key:Escape;frame;" + KEY + ";drawerdump", a), "Problems | Problems | keyboard | inside")
    t.check("another in its place", last(t, show + ";command:Recent runs in the drawer;frame;drawerdump", a), "Runs | Runs | keyboard | inside")
    t.check("one chosen from the list", last(t, "command:Open a tool in the drawer;text:Tests;key:Return;frame;drawerdump", a), "Tests | Tests | keyboard | inside")
    t.check("Close the tab closes it", last(t, show + ";command:Close the tab;frame;drawerdump", a), "no drawer")
    t.check("a file opened from it: in the split under it, the drawer gone", out(t, show + ";open:%s;frame;drawerdump;windowdump" % t.path("work/b.txt"), a)[-2:], ["no drawer", "windows: >0: [a.txt *b.txt]"])


def test_the_mouse(t):
    a = setup(t)
    lay = drive.Layout(out(t, "command:Split to the right;frame;key:Escape;frame;" + TERM + ";layoutdump", a))
    inside, beside = lay.keys.middle(), (lay.splits[0].x0 + 8, lay.splits[0].y1 - 8)
    show = "command:Split to the right;frame;key:Escape;frame;" + TERM
    t.check("a click in it is its own", last(t, show + ";click:%s;frame;drawerdump" % drive.xy(inside), a), OPEN)
    t.check("a click beside it closes it, and goes to the split there", out(t, show + ";click:%s;frame;drawerdump;layoutdump" % drive.xy(beside), a)[-2].startswith("*split"), True)


def test_kept_by_no_layout(t):
    a = setup(t)
    t.check("a layout applied under it: the drawer gone, no split of it", out(t, "command:Split to the right;frame;key:Escape;frame;" + TERM + ";command:Save the layout as;text:two;key:Return;frame;drawerdump;windowdump", a)[-1].count("Terminal"), 0)


def test_in_another_window(t):
    a = setup(t)
    more = "open:%s;frame;command:Move the tab to a new window;windowdump;window:1;frame" % t.path("work/b.txt")
    t.check("a drawer over that window's splits", out(t, more + ";" + TERM + ";drawerdump;" + KEY + ";drawerdump;windowdump", a)[-3:], [OPEN, "no drawer", "windows: 0: [*a.txt] | >1: [*b.txt]"])
    t.check("the window closed under it: its terminals kept", "kept42" in out(t, more + ";" + TERM + ";text:echo kept$((40+2));key:Return;termwait:kept42;windowclose;window:0;frame;windowdump;" + KEY + ";termdump", a)[-1], True)
    t.check("the terminals' split on show in the first: the keyboard goes there", out(t, "key:ctrl+`;frame;termwait:$;key:ctrl+`;key:ctrl+`;click:300,200;frame;" + more + ";" + KEY + ";windowdump", a)[-1], "windows: >0: [*a.txt] [*Terminal] | 1: [*b.txt]")
