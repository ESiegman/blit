"""The command surface's own help and views: the manual and the keys from
inside blit, About blit and `--version`; reports blit writes read as
reports (no line numbers, mode or Ln, Col); the editor's right-click menu
made of what can be done there; the interface's size (look.ui_scale)
apart from the text's.
"""

import re
import subprocess

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"


def setup(t):
    t.write("a.txt", "one two three\nfour five\n")
    t.write("c.c", "int x;\nint y;\n")
    t.init(INIT)


def run(t, script, file="a.txt", **kw):
    out = t.once(script, t.path(file), size="1200x700", **kw)
    return [l.replace(t.dir, "@") for l in out if not l.startswith("[")]


def last(t, script, file="a.txt", **kw):
    out = [l for l in run(t, script, file, **kw) if not l.startswith("blit: ")]
    return out[-1] if out else ""


def test_version(t):
    out = subprocess.run([t.binary, "--version"], capture_output=True, text=True, timeout=20)
    t.check("blit --version: its version, system, processor and compiler", bool(re.match(r"blit [0-9][^ ]*( \(Debug build\))? · (Linux|macOS)", out.stdout)), True)


def test_help(t):
    setup(t)
    t.check("Show the keys: a tab of every command's keys", last(t, "command:Show the keys;frame;dump"), ">[a.txt Keys*]")
    keys = " ".join(run(t, "command:Show the keys;frame;lua:print(table.concat(blit.lines(0, 1, -1), '|'))"))
    t.check("...Go to line among them", "Go to line" in keys, True)
    t.check("Open the manual: its first page, in the preview", "manual.md" in last(t, "command:Open the manual;frame;dump"), True)
    t.check(":help git: the manual's git page", "git.md" in last(t, "lua:blit.cmd('help git');frame;dump"), True)
    about = " ".join(run(t, "command:About blit;frame;toastdump"))
    t.check("About blit: what this blit is, with a button to copy it", "blit " in about and "[Copy]" in about, True)


def test_reports(t):
    setup(t)
    status = last(t, "command:Show the keys;frame;statusdump")
    t.check("a report: no mode, no Ln, Col, no language; said to be a report", ("NORMAL" in status, "Ln " in status, "Plain text" in status, status.endswith("| Report")), (False, False, False, True))
    t.check("...and no line numbers", last(t, "command:Show the keys;frame;gutterdump"), "gutter none")


def test_right_click(t):
    setup(t)
    menu = last(t, "frame;rclick:300,150;contextdump")
    t.check("a plain text file with no server: no language server's items", "Go to the definition" in menu or "Rename" in menu, False)
    t.check("...its own: paste, select all, a breakpoint", all(w in menu for w in ("Paste", "Select all", "Add or remove a breakpoint")), True)
    t.check("in C: commenting the lines", "Comment or uncomment the lines" in last(t, "frame;rclick:300,150;contextdump", file="c.c"), True)


def test_a_long_name_in_a_narrow_window(t):
    # The project's name and its branch are cut before the toolbar's buttons.
    setup(t)
    d = t.path("a-project-with-a-rather-long-name-of-its-own")
    t.write("a-project-with-a-rather-long-name-of-its-own/a.txt", "one\n")
    named = []
    for w in range(650, 1351, 100):
        out = [l for l in t.once("workdir:%s;frame;frame;studiodump" % d, d + "/a.txt", size="%dx700" % w) if " | room " in l]
        if not out:
            continue  # (no room for a few letters of the name: it is left out)
        named.append(w)
        room = int(out[-1].split(" | room ")[1].split(" ")[0])
        t.check("%d wide: %d points between the name and Build" % (w, room), room >= 0, True)
    t.check("the name is there once there is room for it (%s)" % named, named == list(range(named[0], 1351, 100)) if named else False, True)
    t.check("from 1050 wide at the latest", bool(named) and named[0] <= 1050, True)


def test_interface_size(t):
    setup(t)
    small = last(t, "lua:blit.notify('hello there');frame;toastboxes")
    big = last(t, "lua:blit.opt.look.ui_scale = 1.5;lua:blit.notify('hello there');frame;toastboxes")
    h = lambda s: int(re.search(r"box \d+,\d+ \d+x(\d+)", s).group(1)) if re.search(r"box \d+,\d+ \d+x(\d+)", s) else 0
    t.check("look.ui_scale 1.5: the messages half as big again (%s / %s)" % (small, big), 1.35 <= h(big) / max(1, h(small)) <= 1.65, True)
    def bar(ui):
        s = drive.Layout(run(t, "lua:blit.opt.look.ui_scale = %s;frame;layoutdump" % ui)).splits[0]
        return s.bar[1] - s.bar[0]
    t.check("the tab bar as high as its \"+\" at 2 (%d points)" % bar(2), bar(2) >= 44, True)
    # (What is around the words grows with them: the first tab's distance from the split's edge.)
    def edge(ui):
        l = [l for l in run(t, "lua:blit.opt.look.ui_scale = %s;frame;layoutdump" % ui) if "split " in l][0]
        return int(re.search(r"tabs .*?@(-?\d+)-", l).group(1)) - int(re.search(r"split (\d+),", l).group(1))
    t.check("the space at the bars' ends twice as wide at 2 (%d / %d)" % (edge(1), edge(2)), edge(1) > 0 and edge(2) == 2 * edge(1), True)
    # (A list's rows are the text's: its words grow until they fill one.)
    def words(ui):
        said = last(t, "lua:blit.opt.look.ui_scale = %s;key:cmd+shift+P;frame;studiodump" % ui)
        return tuple(int(n) for n in re.search(r" \| words (\d+) in (\d+)", said).groups())
    (small, _), (big, row) = words(1), words(2)
    t.check("a list's words no higher than their rows at 2 (%d, %d in %d)" % (small, big, row), small <= big <= row, True)
    crumbs = lambda ui: int(last(t, "lua:blit.opt.look.ui_scale = %s;frame;focusdump" % ui).split()[-1])
    one, two = crumbs(1), crumbs(2)
    t.check("the path bar as high as its words at 2 (%d / %d)" % (one, two), two > one, True)
    t.check("Make the interface bigger: said, and kept for the run", any("The interface at 110%" in l for l in run(t, "command:Make the interface bigger;frame")), True)
    t.check("the setting checked", any("look.ui_scale should be" in l for l in run(t, "lua:blit.opt.look.ui_scale = 9;frame")), True)
