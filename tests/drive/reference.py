"""Side panel tabs shown as tabs (tool tabs), torn off into a window of
their own and docked back, and the reference slot: what is pinned there,
cycled, gone to and back, unpinned and closed, files opened from it going
to the split the keyboard came from, and the slot kept by the session and
by a layout (appreference.cpp, refslot.hpp).

Off a display a window has no window of the system's (windows.py): a tab
torn off is a window the script chooses with `window:N`, and nothing opens
on the screen. `refdump` prints the slot's tabs (* on show, @ a tool tab,
"<" when it has the keyboard), `tooldump` the tool tab in front.
"""

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
SIZE = "1400x800"
TEAR = "command:Move the side panel tab to a new window"
DOCK = "command:Dock the tool tab in the side panel"
PIN = "command:Pin to the reference slot"


def setup(t):
    t.init(INIT)
    for f in "abcde":
        t.write("work/%s.txt" % f, "".join("line %d of %s\n" % (i, f) for i in range(100)))
    T = t.path("work")
    return T, "open:%s/b.txt;open:%s/c.txt;frame" % (T, T)


def said(t, script, prefix, files=("work/a.txt",)):
    """The last line the run printed that starts with prefix."""
    out = [l for l in t.once(script, *[t.path(f) for f in files], size=SIZE) if l.startswith(prefix)]
    return out[-1] if out else ""


def test_a_side_panel_tab_torn_off_and_docked(t):
    T, three = setup(t)
    t.check("the Problems tab, torn off: a window of its own with the keyboard",
            said(t, three + ";command:Show Problems;" + TEAR + ";windowdump", "windows:"), "windows: 0: [a.txt b.txt *c.txt] | >1: [*Problems]")
    t.check("drawn there as the panel draws it, with the keyboard",
            said(t, three + ";command:Show Problems;" + TEAR + ";windowdump;window:1;frame;tooldump", "tool:"), "tool: Problems 97x26 drawn focus")
    debug = three + ";command:Show Debug;" + TEAR + ";window:1;frame;tooldump;key:j;key:j;tooldump;key:Down;key:k;tooldump"
    t.check("its keys are the tab's: j and k, Down and Up go down and up its list",
            " ;; ".join(l for l in t.once(debug, t.path("work/a.txt"), size=SIZE) if l.startswith("tool:")),
            "tool: Debug 97x26 drawn focus row 3 ;; tool: Debug 97x26 drawn focus row 7 ;; tool: Debug 97x26 drawn focus row 7")
    t.check("torn off again: the same tab, not another",
            said(t, three + ";command:Show Problems;" + TEAR + ";windowdump;window:0;windowfocus;command:Show Problems;" + TEAR + ";windowdump", "windows:"),
            "windows: 0: [a.txt b.txt *c.txt] | >1: [*Problems]")
    t.check("docked: its window goes, the keyboard back in the first window",
            said(t, three + ";command:Show Problems;" + TEAR + ";windowdump;window:1;" + DOCK + ";windowdump", "windows:"), "windows: >0: [a.txt b.txt *c.txt]")
    t.check("the file tree stays in the side panel",
            said(t, three + ";key:cmd+shift+e;" + TEAR + ";windowdump", "windows:"), "windows: >0: [a.txt b.txt *c.txt]")
    t.check("docking a file's tab: nothing", said(t, three + ";" + DOCK + ";windowdump", "windows:"), "windows: >0: [a.txt b.txt *c.txt]")


def test_pinned_to_the_reference_slot(t):
    T, three = setup(t)
    t.check("a file pinned: shown there too, the keyboard where it was", said(t, three + ";" + PIN + ";frame;refdump", "ref:"), "ref: *c.txt")
    t.check("the slot is a split along the right", said(t, three + ";" + PIN + ";frame;dump", "H("), "H(>[a.txt b.txt c.txt*] | [c.txt*])0.66")
    t.check("the side panel's tab, while it has the keyboard: a tool tab there",
            said(t, three + ";" + PIN + ";command:Show Problems;" + PIN + ";frame;refdump", "ref:"), "ref: c.txt *@Problems")
    t.check("pinned again: on show, not twice",
            said(t, three + ";" + PIN + ";command:Show Problems;" + PIN + ";key:Escape;key:cmd+3;" + PIN + ";frame;refdump", "ref:"), "ref: *c.txt @Problems")
    many = three + ";" + PIN + ";command:Show Problems;" + PIN + ";key:Escape;open:%s/d.txt;%s;frame" % (T, PIN)
    t.check("each after the one on show", said(t, many + ";refdump", "ref:"), "ref: c.txt @Problems *d.txt")
    t.check("the next, round the end", said(t, many + ";command:Show the next reference;refdump", "ref:"), "ref: *c.txt @Problems d.txt")
    t.check("the one before", said(t, many + ";command:Show the reference before;refdump", "ref:"), "ref: c.txt *@Problems d.txt")
    t.check("gone to, and back", said(t, many + ";command:Go to the reference slot (or back);refdump", "ref:") + " ;; " +
            said(t, many + ";command:Go to the reference slot (or back);command:Go to the reference slot (or back);refdump", "ref:"),
            "ref: c.txt @Problems *d.txt < ;; ref: c.txt @Problems *d.txt")
    t.check("a file opened from the slot opens where the keyboard came from",
            said(t, many + ";command:Go to the reference slot (or back);open:%s/e.txt;frame;dump" % T, "H("), "H(>[a.txt b.txt c.txt d.txt e.txt*] | [c.txt Problems d.txt*])0.66")
    t.check("and one open there already is gone to there",
            said(t, many + ";command:Go to the reference slot (or back);open:%s/a.txt;frame;dump" % T, "H("), "H(>[a.txt* b.txt c.txt d.txt] | [c.txt Problems d.txt*])0.66")
    t.check("unpinned: the one after it on show", said(t, many + ";command:Show the reference before;command:Unpin the reference;refdump", "ref:"), "ref: c.txt *d.txt")
    t.check("the slot closed: gone, the files open where they were",
            said(t, many + ";command:Close the reference slot;frame;refdump;dump", "ref:") + " ;; " + said(t, many + ";command:Close the reference slot;frame;dump", ">["),
            "ref: none ;; >[a.txt b.txt c.txt d.txt*]")


def test_kept_by_a_layout(t):
    T, three = setup(t)
    pinned = "folder:%s;%s;%s;command:Show Problems;%s;key:Escape;frame" % (T, three, PIN, PIN)
    t.check("a layout kept with the slot, put back after it was closed",
            said(t, pinned + ";lua:blit.layout.save('ref');command:Close the reference slot;frame;lua:blit.layout.restore('ref');frame;refdump", "ref:"), "ref: c.txt *@Problems")
    t.check("a tool tab left open elsewhere goes back to the slot, not twice",
            said(t, pinned + ";lua:blit.layout.save('ref');lua:blit.layout.restore('ref');frame;windowdump", "windows:"), "windows: >0: [a.txt b.txt *c.txt] [c.txt *Problems]")
