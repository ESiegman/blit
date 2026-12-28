"""The arrangement of the splits as a whole (applayout.cpp): layout undo and
redo, a split maximized, a split's size locked; and the pulse on the line a
jump lands on (appfx.cpp).

`dump` prints the splits as splits.py says, "=w" or "=h" after one whose
width or height is locked and "!" after the one maximized; `splitsizes`
each split on show with its size in cells, `layoutsteps` how many layout
changes there are to undo and to redo, and `pulsedump` the last jump's
pulse.
"""

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
VIM = INIT.replace("modal = false", "modal = true")
SHELL = "exec env PS1='$ ' /bin/sh -i"
SIZE = "1600x900"
UNDO, REDO, MAX, LOCK = "key:cmd+alt+Z", "key:cmd+alt+shift+Z", "key:cmd+alt+Return", "key:cmd+alt+\\"
PRINTS = ("H(", "V(", ">[", "[", "undo ", "pulse", "no pulse", "views:", "blit: ", "status", "note", "Terminal | ", "no drawer", "termwait: ")


def setup(t, init=INIT):
    t.init(init)
    t.env["BLIT_TERM_SHELL"] = SHELL
    for f in "abcd":
        t.write("work/%s.txt" % f, "".join("line %d of %s\n" % (i, f) for i in range(200)))
    T = t.path("work")
    return T, "open:%s/b.txt;frame;key:cmd+\\;open:%s/c.txt;frame" % (T, T)


def said(t, name, script, want, files=("work/a.txt",), prints=PRINTS, size=SIZE):
    """What the script printed, " ;; " between, against WANT (a list)."""
    out = [l for l in t.once(script, *[t.path(f) for f in files], size=size) if l.startswith(prints)]
    t.check(name, out, want)


TWO = "H([a.txt b.txt*] | >[c.txt*])0.50"


def test_layout_undo(t):
    T, two = setup(t)
    said(t, "a split made, undone (its file stays open) and made again", two + ";dump;layoutsteps;%s;dump;layoutsteps;%s;dump;layoutsteps" % (UNDO, REDO),
         [TWO, "undo 1, redo 0", ">[a.txt b.txt* c.txt]", "undo 0, redo 1", TWO, "undo 1, redo 0"])
    said(t, "nothing to undo: said, nothing done", two + ";%s;%s;dump" % (UNDO, UNDO), ["blit: No layout change to undo", ">[a.txt b.txt* c.txt]"])
    said(t, "a split closed, undone: its tabs in it again", two + ";key:cmd+shift+W;dump;%s;dump" % UNDO, [">[a.txt b.txt c.txt*]", TWO])
    said(t, "a new split's empty file goes with it", "key:cmd+\\;key:Escape;frame;dump;%s;dump" % UNDO, ["H([a.txt*] | >[untitled*])0.50", ">[a.txt*]"])
    three = two + ";key:cmd+shift+\\;open:%s/d.txt;frame" % T
    all3 = "H([a.txt b.txt*] | V([c.txt*] / >[d.txt*])0.50)0.50"
    said(t, "the other splits closed: one step, all of them back", three + ";dump;command:Close the other splits;dump;%s;dump" % UNDO,
         [all3, ">[d.txt c.txt a.txt b.txt*]", all3])
    said(t, "a tab moved to another split, undone", two + ";key:cmd+alt+Left;key:cmd+alt+shift+Right;dump;%s;dump" % UNDO,
         ["H([a.txt*] | >[c.txt b.txt*])0.50", "H([a.txt b.txt*] | >[c.txt*])0.50"])
    said(t, "made the same size, undone; a run of one key is one step", two + ";" + "command:Make the split wider;" * 4 + "dump;layoutsteps;command:Make the splits the same size;dump;%s;dump;%s;dump" % (UNDO, UNDO),
         ["H([a.txt b.txt*] | >[c.txt*])0.30", "undo 2, redo 0", TWO, "H([a.txt b.txt*] | >[c.txt*])0.30", TWO])
    said(t, "opening, choosing and closing tabs are no steps", two + ";open:%s/d.txt;key:cmd+shift+[;key:cmd+W;layoutsteps" % T, ["undo 1, redo 0"])
    said(t, "a new change ends what could be redone", two + ";%s;key:cmd+\\;key:Escape;%s;layoutsteps" % (UNDO, REDO), ["blit: No layout change to redo", "undo 1, redo 0"])


def test_layout_undo_loses_nothing(t):
    T, two = setup(t)
    said(t, "text typed since stays, and its own undo is as it was", two + ";text:XY;%s;views;frame;%s;key:cmd+Z;views" % (UNDO, REDO),
         ["views: [b.txt#2 0:0 line 0 of b]<", "views: [b.txt#2 0:0 line 0 of b] [c.txt#4 0:0 line 0 of c]<"])
    said(t, "a new file with something typed in it stays when its split goes", "key:cmd+\\;key:Escape;text:mine;frame;%s;dump;key:cmd+shift+];views" % UNDO,
         [">[a.txt* untitled]", "views: [untitled#2 0:4 mine]<"])
    said(t, "a split whose file was closed: the file opened again, where it was left",
         two + ";key:Down;key:Down;key:End;key:cmd+W;dump;%s;dump;views" % UNDO,
         [">[a.txt b.txt*]", TWO, "views: [b.txt#2 0:0 line 0 of b] [c.txt#6 2:11 line 2 of c]<"])
    t.write("work/gone.txt", "gone\n")
    said(t, "a file no longer there is not made again", "open:%s/gone.txt;key:cmd+shift+\\;open:%s/b.txt;key:cmd+alt+Up;key:cmd+W;key:cmd+W;lua:os.remove('%s/gone.txt');dump;%s;dump" % (T, T, T, UNDO),
         [">[b.txt*]", "V(>[a.txt*] / [b.txt*])0.50"])
    said(t, "one file in two splits: both show it again", "key:cmd+\\;open:%s/a.txt;key:Down;key:Down;frame;key:cmd+shift+W;dump;%s;dump;views" % (T, UNDO),
         [">[a.txt*]", "H([a.txt*] | >[a.txt*])0.50", "views: [a.txt#1 0:0 line 0 of a] [a.txt#1 0:0 line 0 of a]<"])
    out = t.once(two + ";key:ctrl+`;termwait:$;frame;dump;key:cmd+alt+Up;%s;dump;%s;dump;%s;key:ctrl+`;key:ctrl+`;dump;%s;key:ctrl+`;dump;layoutsteps" % (UNDO, REDO, UNDO, REDO), t.path("work/a.txt"), size=SIZE)
    t.check("the terminals' split stays as it is, shown or hidden", [l for l in out if l.startswith(("V(", "undo", ">["))],
            ["V(H([a.txt b.txt*] | [c.txt*])0.50 / >[Terminal*])0.70", "V(>[a.txt b.txt* c.txt] / [Terminal*])0.70", "V(H([a.txt b.txt*] | >[c.txt*])0.50 / [Terminal*])0.70",
             ">[a.txt b.txt* c.txt]", "V(H([a.txt b.txt*] | [c.txt*])0.50 / >[Terminal*])0.70", "undo 1, redo 0"])


def test_layout_undo_with_terminals_moved(t):
    T, two = setup(t)
    term = "key:ctrl+`;termwait:$;frame;"
    said(t, "the terminal in one split only, whichever of the two it comes back to",
         term + "key:cmd+alt+shift+Left;key:cmd+alt+Right;%s;dump;key:cmd+alt+shift+Down;dump;%s;dump;%s;dump;key:ctrl+`;frame;dump" % (UNDO, UNDO, REDO),
         ["V(>[a.txt*] / [Terminal*])0.70", ">[Terminal a.txt*]", "V(>[a.txt*] / [Terminal*])0.70", ">[Terminal a.txt*]", "V([Terminal a.txt*] / >[Terminal*])0.70"])


def test_a_named_layout_with_the_terminal_on_show(t):
    T, two = setup(t)
    t.once("key:ctrl+`;termwait:$;frame;key:cmd+alt+Up;lua:blit.layout.save('p');quit", t.path("work/a.txt"), size=SIZE)
    said(t, "put in place where there is no terminal yet: one is started, the keyboard in the text",
         "lua:blit.layout.restore('p');frame;dump;key:cmd+alt+Down;termwait:$;dump;%s;dump" % UNDO, ["V(>[a.txt*] / [Terminal*])0.70", "V([a.txt*] / >[Terminal*])0.70", "blit: No layout change to undo", "V([a.txt*] / >[Terminal*])0.70"])


def test_the_keys_from_a_terminal(t):
    T, two = setup(t)
    term = "key:ctrl+`;termwait:$;frame;"
    said(t, "maximize and back, lock and let go: the layout's, not the shell's", term + "%s;dump;%s;dump;%s;dump;%s;dump" % (MAX, MAX, LOCK, LOCK),
         ["V([a.txt*] / >[Terminal*]!)0.70", "V([a.txt*] / >[Terminal*])0.70", "V([a.txt*] / >[Terminal*]=h)0.70", "V([a.txt*] / >[Terminal*])0.70"])
    said(t, "undo and redo", two + ";" + term + "%s;dump;%s;dump" % (UNDO, REDO),
         ["V([a.txt b.txt* c.txt] / >[Terminal*])0.70", "V(H([a.txt b.txt*] | [c.txt*])0.50 / >[Terminal*])0.70"])
    out = t.once(term + "%s;%s;key:ctrl+\\;key:ctrl+N;frame;termdump" % (LOCK, LOCK), t.path("work/a.txt"), size=SIZE)
    t.check("Ctrl+\\ alone, then Ctrl+N, is copy mode still", [" copy " in l for l in out[-1:]], [True])


def test_with_the_drawer_open(t):
    T, two = setup(t)
    D, P = "command:Terminal in the drawer;termwait:$;frame", "command:Problems in the drawer;frame"
    for what, box in (("a terminal", D), ("Problems", P)):
        said(t, "%s in the drawer is no step, and no part of one" % what, "%s;layoutsteps;command:Show or hide the drawer;layoutsteps;dump" % box,
             ["undo 0, redo 0", "undo 0, redo 0", ">[a.txt*]"])
        said(t, "%s there: it is neither maximized nor locked" % what, two + ";" + box + ";%s;%s;command:Show or hide the drawer;dump" % (MAX, LOCK),
             ["blit: A box over the splits cannot be maximized", "blit: A box over the splits has no size to lock", TWO])
        said(t, "%s over a maximized split, which stays so" % what, two + ";%s;dump;" % MAX + box + ";command:Show or hide the drawer;dump",
             ["H([a.txt b.txt*] | >[c.txt*]!)0.50"] * 2)
    said(t, "a tab moved to the split below, twice, as the drawer goes: its box is no split",
         "command:Pin to the reference slot;command:Show or hide the drawer;open:%s/b.txt;key:cmd+alt+shift+Down;key:cmd+alt+shift+Down;frame;drawerdump" % T,
         ["blit: Pinned a.txt to the reference slot", "no drawer"])
    said(t, "undo from the drawer: it goes, its terminal running on, and comes back with it",
         two + ";" + D + ";text:X=kept;key:Return;%s;dump;drawerdump;%s;dump;%s;key:e;text:echo is $X;key:Return;termwait:is kept;drawerdump" % (UNDO, REDO, D),
         [">[a.txt b.txt* c.txt]", "no drawer", TWO, "Terminal | Terminal | keyboard | inside"])


def test_the_keys_in_a_tab_with_its_own(t):
    # (Its Enter opens a row, turns a setting...: Cmd+Option+Enter is not that Enter.)
    T, two = setup(t)
    t.write("work/data.csv", "a,b\n1,2\n")
    t.write("work/data.json", '{"a": {"b": 1}}\n')
    for what, tab in (("a folder's listing", "open:%s" % T), ("the settings", "command:Settings"), ("a table", "open:%s/data.csv" % T),
                      ("a JSON tree", "open:%s/data.json;command:Show as a tree" % T), ("Problems", "command:Show Problems;command:Pin to the reference slot;key:cmd+alt+Right")):
        out = [l for l in t.once(two + ";%s;frame;dump;%s;dump;%s;dump;%s;dump;%s;dump" % (tab, MAX, MAX, LOCK, LOCK), t.path("work/a.txt"), size=SIZE) if l.startswith("H(")]
        front = out[0] if out else ""
        at = front.index("*]", front.index(">[")) + 2 if ">[" in front else 0
        t.check(what + ": maximized and back, locked and let go", out, [front] + [front[:at] + how + front[at:] for how in ("!", "", "=w", "")])


def test_repeated(t):
    T, two = setup(t)
    again = "key:cmd+'"
    said(t, "\"Repeat the last command\" after layout undo, and after maximizing", two + ";key:cmd+shift+W;%s;dump;%s;dump;%s;dump;%s;dump" % (UNDO, again, MAX, again),
         [TWO, ">[a.txt b.txt* c.txt]", "blit: The only split: it has the whole window", ">[a.txt b.txt* c.txt]", "blit: The only split: it has the whole window", ">[a.txt b.txt* c.txt]"])
    said(t, "maximized, and again: back", two + ";%s;dump;%s;dump" % (MAX, again), ["H([a.txt b.txt*] | >[c.txt*]!)0.50", TWO])


def test_the_first_windows_last_split(t):
    T, two = setup(t)
    out = "command:Move the tab to a new window;frame;window:0;windowfocus;"
    said(t, "the slot is all the first window has left: it is a split like any other, and stays",
         "open:%s/b.txt;command:Pin to the reference slot;%skey:cmd+W;frame;command:Close the reference slot;frame;dump;key:cmd+W;key:cmd+W;frame;dump;windowdump" % (T, out),
         ["blit: Pinned b.txt to the reference slot", "blit: Nothing is pinned", ">[b.txt*]", ">[untitled*]", "windows: >0: [*untitled] | 1: [*b.txt]"], prints=PRINTS + ("windows",))
    t.write("work/r.md", "# T\n\ntext\n")
    said(t, "a file moved out of the terminals' split as it hides, and closed (it was soft wrapped there)",
         "key:ctrl+`;termwait:$;open:%s/r.md;key:cmd+alt+shift+Down;frame;dump;key:ctrl+`;key:ctrl+`;frame;dump;key:cmd+W;key:cmd+W;key:ctrl+`;frame;dump" % T,
         ["V([a.txt*] / >[Terminal r.md*])0.70", ">[a.txt r.md*]", "V([untitled*] / >[Terminal*])0.70"])


def test_layout_undo_of_a_drag_and_a_named_layout(t):
    T, two = setup(t)
    lay = drive.Layout(t.once(two + ";frame;layoutdump", t.path("work/a.txt"), size=SIZE))
    L, R = lay.splits
    y, div = L.middle()[1], (L.x1 + R.x0) // 2
    drag = "click:%d,%d;" % (div, y) + "".join("drag:%d,%d;frame;" % (div + 40 * i, y) for i in range(1, 6)) + "release"
    said(t, "a divider dragged is one step", two + ";%s;layoutsteps;%s;dump" % (drag, UNDO), ["undo 2, redo 0", TWO])
    said(t, "a named layout put in place is one step", two + ";lua:blit.layout.save('two');key:cmd+shift+W;key:cmd+\\;key:Escape;key:cmd+shift+\\;key:Escape;lua:blit.layout.restore('two');frame;dump;%s;dump" % UNDO,
         ['blit: Perspective "two" kept', TWO.replace("c.txt*", "c.txt* untitled untitled"), "H([a.txt b.txt c.txt*] | V([untitled*] / >[untitled*])0.50)0.50"])
    said(t, "another window's splits have steps of their own", two + ";command:Move the tab to a new window;frame;window:1;key:cmd+\\;key:Escape;layoutsteps;%s;dump;window:0;windowfocus;layoutsteps;dump" % UNDO,
         ["undo 1, redo 0", ">[c.txt*]", "undo 2, redo 0", ">[a.txt b.txt*]"])


def test_maximized(t):
    T, two = setup(t)
    P = PRINTS + ("a.txt", "b.txt", "c.txt")
    said(t, "the split over the whole area, and back exactly", two + ";command:Make the split wider;splitsizes;%s;dump;splitsizes;layoutsteps;%s;dump;splitsizes" % (MAX, MAX),
         ["b.txt 45x28, c.txt 55x28", "H([a.txt b.txt*] | >[c.txt*]!)0.45", "c.txt 100x28", "undo 2, redo 0", "H([a.txt b.txt*] | >[c.txt*])0.45", "b.txt 45x28, c.txt 55x28"], prints=P)
    said(t, "the status bar says so, and a click there ends it", two + ";%s;frame;statusdump;statusclick:Maximized;dump" % MAX,
         ["c.txt | Maximized Ln 1, Col 1 Spaces: 4 LF Plain text", TWO], prints=("H(", "c.txt"))
    said(t, "going to another split, splitting and closing end it", two + ";%s;key:cmd+alt+Left;dump;%s;key:cmd+shift+\\;key:Escape;dump;%s;key:cmd+shift+W;dump" % (MAX, MAX, MAX),
         ["H(>[a.txt b.txt*] | [c.txt*])0.50", "H(V([a.txt b.txt*] / >[untitled*])0.50 | [c.txt*])0.50", "H(>[a.txt b.txt*] | [c.txt*])0.50"])
    said(t, "no split that way: it stays", two + ";%s;key:cmd+alt+Right;dump" % MAX,
         ["H([a.txt b.txt*] | >[c.txt*]!)0.50"])
    said(t, "a file opened goes in it", two + ";%s;open:%s/d.txt;dump" % (MAX, T),
         ["H([a.txt b.txt*] | >[c.txt d.txt*]!)0.50"])
    said(t, "the only split: nothing to do", MAX + ";dump", ["blit: The only split: it has the whole window", ">[a.txt*]"])


def test_locked(t):
    T, two = setup(t)
    P = PRINTS + ("a.txt", "b.txt", "c.txt")
    said(t, "a width locked, kept as splits come and go and are made the same size",
         two + ";command:Make the split narrower;%s;dump;splitsizes;key:cmd+alt+Left;key:cmd+\\;key:Escape;dump;splitsizes;command:Make the splits the same size;dump;splitsizes" % LOCK,
         ["H([a.txt b.txt*] | >[c.txt*]=w)0.55", "b.txt 55x28, c.txt 45x28", "H(H([a.txt b.txt*] | >[untitled*])0.50 | [c.txt*]=w)0.55", "b.txt 28x28, c.txt 45x28, untitled 28x28",
          "H(H([a.txt b.txt*] | >[untitled*])0.50 | [c.txt*]=w)0.55", "b.txt 28x28, c.txt 45x28, untitled 28x28"], prints=P)
    said(t, "made wider by hand: locked at its new size; unlocked: it stays as it is", two + ";%s;command:Make the split wider;dump;splitsizes;%s;dump;splitsizes" % (LOCK, LOCK),
         ["H([a.txt b.txt*] | >[c.txt*]=w)0.45", "b.txt 45x28, c.txt 55x28", "H([a.txt b.txt*] | >[c.txt*])0.45", "b.txt 45x28, c.txt 55x28"], prints=P)
    said(t, "a height, where that is what is divided", "key:cmd+shift+\\;key:Escape;%s;dump;command:Lock the split's width (on or off);dump;frame;statusdump;statusclick:Height locked;dump" % LOCK,
         ["V([a.txt*] / >[untitled*]=h)0.50", "blit: Nothing is beside this split: its width is the window's", "V([a.txt*] / >[untitled*]=h)0.50", "V([a.txt*] / >[untitled*])0.50"])
    said(t, "locking is a step to undo", two + ";%s;%s;dump" % (LOCK, UNDO), [TWO])
    said(t, "a named layout keeps it", two + ";command:Make the split narrower;%s;splitsizes;lua:blit.layout.save('mine');%s;command:Make the splits the same size;dump;lua:blit.layout.restore('mine');frame;dump;splitsizes" % (LOCK, LOCK),
         ["b.txt 55x28, c.txt 45x28", 'blit: Perspective "mine" kept', TWO, "H([a.txt b.txt*] | >[c.txt*]=w)0.55", "b.txt 55x28, c.txt 45x28"], prints=P)


def test_kept_by_the_session(t):
    T, two = setup(t)
    lock = "H(>[a.txt*] | [b.txt*]%s)%s"
    b = "folder:%s;key:cmd+\\;open:%s/b.txt;command:Make the split narrower;" % (T, T)
    t.once(b + LOCK + ";key:cmd+alt+Left;" + MAX + ";frame;quit", t.path("work/a.txt"), size=SIZE)
    said(t, "maximized as blit quit: every split back, the lock too, its columns kept in a wider window", "folder:%s;frame;dump;splitsizes;layoutsteps" % T,
         ["H(>[a.txt*] | [b.txt*]=w)0.65", "a.txt 85x28, b.txt 45x28", "undo 0, redo 0"], files=(), prints=PRINTS + ("a.txt",), size="2080x900")


def test_vim_keys_and_lua(t):
    T, two = setup(t, VIM)
    said(t, "Ctrl-W u, U, m and a", two + ";key:ctrl+W;text:m;dump;key:ctrl+W;text:m;key:ctrl+W;text:a;dump;key:ctrl+W;text:u;dump;key:ctrl+W;text:u;dump;key:ctrl+W;text:U;dump",
         ["H([a.txt b.txt*] | >[c.txt*]!)0.50", "H([a.txt b.txt*] | >[c.txt*]=w)0.50", TWO, ">[a.txt b.txt* c.txt]", TWO])
    lua = "lua:local p = blit.pane.get() print(p.maximized, p.locked and p.locked.width, p.locked and p.locked.height)"
    said(t, "blit.layout.undo, redo; blit.pane.maximize, lock, get",
         two + ";lua:print(blit.layout.undo(), blit.layout.undo(), blit.layout.redo());dump;lua:print(blit.pane.maximize());%s;lua:print(blit.pane.maximize(false), blit.pane.lock('width'));%s;lua:print(blit.pane.lock(false))" % (lua, lua),
         ["blit: true\tfalse\ttrue", TWO, "blit: true", "blit: true\tfalse\tfalse", "blit: false\ttrue", "blit: false\t50.0\tfalse", "blit: false"])


def test_pulse(t):
    T, two = setup(t, VIM)
    live, long = "motion;", "text:150G;"
    said(t, "a line far off, and a mark come back to: a pulse on each, over in under a second", live + "text:ma;" + long + "pulsedump;text:`a;pulsedump;step:200;pulsedump;step:700;pulsedump;step:16;pulsedump",
         ["pulse 1: a.txt:150 10 moving", "pulse 2: a.txt:1 10 moving", "pulse 2: a.txt:1 7 moving", "pulse 2: a.txt:1 over", "pulse 2: a.txt:1 over"])
    said(t, "a mark on a line in view too", live + "text:majj`a;pulsedump",
         ["pulse 1: a.txt:1 10 moving"])
    said(t, "not for plain motions, a page down, nor G to a line on show", live + "text:jjw;key:ctrl+D;text:5kzt3jM;pulsedump",
         ["no pulse"])
    said(t, "Ctrl-O, to the place jumped from", live + long + "key:ctrl+O;pulsedump",
         ["pulse 2: a.txt:1 10 moving"])
    said(t, "a place in the quickfix list", live + "frame;lua:blit.quickfix.set({{path='%s/b.txt', line=100, col=1, text='x'}}, 't');lua:blit.quickfix.go(1);frame;pulsedump" % T,
         ["pulse 1: b.txt:100 10 moving"])
    said(t, "a result of the search in every file", "workdir:%s;%skey:cmd+shift+F;text:line 77 of c;findwait;key:Return;frame;views;pulsedump" % (T, live),
         ["views: [c.txt#2 77:0 line 77 of c]<", "pulse 1: c.txt:78 10 moving"])
    said(t, "a line gone to by its number", live + "key:cmd+P;text::120;key:Return;frame;pulsedump",
         ["pulse 1: a.txt:120 10 moving"])
    t.init(INIT)
    said(t, "a split's file brought back with it: none", live + two + ";key:Down;key:cmd+W;dump;" + UNDO + ";dump;pulsedump",
         [">[a.txt b.txt*]", TWO, "no pulse"])
    for name, line in (("turned off", "jump_pulse = false"), ("animations off", "animations = false"), ("reduced motion", 'reduce_motion = "on"')):
        t.init(VIM + "blit.opt.look.%s\n" % line)
        said(t, name + ": none", live + long + "pulsedump", ["no pulse"])
