"""Workspaces and their perspectives: a named workspace (its folders, its
own settings, its last perspective) kept in blit's state folder, holding
perspectives (layouts by name); a root folder's own workspace until one is
saved; the layouts kept by name before workspaces taken in as perspectives;
blit.layout's names of before still working.
"""

import os
import shutil

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"


def setup(t):
    t.init(INIT)
    t.write("proj/a.txt", "a\n")
    t.write("proj/b.md", "b\n")
    t.write("lib/c.txt", "c\n")
    t.write("other/d.txt", "d\n")


def run(t, script):
    return [l[len("blit: "):] for l in t.once("frame;folder:%s;frame;%s" % (t.path("proj"), script), t.path("proj/a.txt"), size="1200x800") if l.startswith("blit: ")]


def test_perspectives(t):
    setup(t)
    show = "lua:local l = blit.layout.get() print(l.panel.open, l.panel.tab, #blit.bufs(), blit.perspective.current())"
    t.check(
        "kept, changed, put back; the names; blit.layout's names of before",
        run(t, "lua:blit.layout.set({ panel = 'git' });frame;lua:blit.open('%s/b.md');frame;lua:print(blit.perspective.save('mine'));lua:blit.layout.set({ panel = false });lua:blit.close(blit.buf());frame;%s;lua:print(blit.perspective.switch('mine'));frame;%s;lua:print(table.concat(blit.layout.names(), ','), table.concat(blit.perspective.list(), ','))" % (t.path("proj"), show, show)),
        ['Perspective "mine" kept', "true", "false\tgit\t1\tmine", "true", "true\tgit\t2\tmine", "mine\tmine"],
    )
    t.check("one that is not there", run(t, "lua:print(blit.perspective.switch('nothing'))"), ['No perspective called "nothing"', "false"])
    t.check("deleted", run(t, "lua:print(blit.layout.save('a'), blit.perspective.delete('a'), #blit.perspective.list())"), ['Perspective "a" kept', "true\ttrue\t1"])
    folder = os.path.join(t.path("state"), "workspaces", ".folders")
    t.check("in blit's state folder, not the project", os.path.isdir(folder) and not os.path.exists(t.path("proj/.blit")), True)


def test_old_layouts_taken_in(t):
    # The layouts a blit of before kept by name, in its cache by a hash of
    # the folder: the folder's own workspace's perspectives the first time.
    setup(t)
    got = run(t, "lua:print(blit.perspective.save('x'));lua:print(blit.workspace.current().root)")
    root = got[-1]
    h = 1469598103934665603
    for c in root.encode():
        h = ((h ^ c) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    name = "%016x" % h
    mine = os.path.join(t.path("state"), "workspaces", ".folders", name)
    with open(os.path.join(mine, "x.perspective")) as f:
        text = f.read()
    shutil.rmtree(mine)
    t.write("cache/layouts/%s/old one.layout" % name, text)
    t.check("taken in as a perspective, and put in place", run(t, "lua:print(table.concat(blit.perspective.list(), ','), blit.perspective.switch('old one'))")[-1:], ["old one\ttrue"])
    t.check("the old one left where it was", os.path.exists(t.path("cache/layouts/%s/old one.layout" % name)), True)


def test_workspaces(t):
    setup(t)
    lib, proj = t.path("lib"), t.path("proj")
    got = run(t, "command:Add a folder beside the project\u2026;lua:blit.layout.set({ panel = 'files' });lua:print(blit.perspective.save('wide'));lua:blit.workspace.set('editor.tab_width', 3);lua:print(blit.opt.editor.tab_width);lua:print(blit.workspace.save('work'));lua:local w = blit.workspace.current() print(w.name, w.perspective, w.settings['editor.tab_width'], table.concat(blit.workspace.list(), ','))")
    t.check("saved by a name, its own setting in effect", got[-4:], ["3", 'Workspace "work" kept', "true", "work\twide\t3\twork"])
    with open(os.path.join(t.path("state"), "workspaces", "work", "workspace")) as f:
        text = f.read()
    t.check("its file: the root, the perspective, the setting", ("folder\t" in text, "perspective\twide" in text, "set\teditor.tab_width = 3" in text), (True, True, True))
    t.check("its perspectives copied", os.path.exists(os.path.join(t.path("state"), "workspaces", "work", "wide.perspective")), True)
    # Another folder, then the workspace opened: its root, its setting again.
    got = [l[len("blit: "):] for l in t.once("frame;folder:%s;frame;lua:print(blit.opt.editor.tab_width, blit.workspace.current().name);lua:print(blit.workspace.open('work'));frame;lua:local w = blit.workspace.current() print(blit.opt.editor.tab_width, w.name, w.root == '%s')" % (t.path("other"), os.path.realpath(proj)), t.path("other/d.txt"), size="1200x800") if l.startswith("blit: ")]
    t.check("another folder: its own workspace; opened: the named one's root and setting", got[-3:], ["4\tnil", "true", "3\twork\ttrue"])
    # The root folder opened again by itself: worked in as the workspace it last was.
    got = run(t, "lua:local w = blit.workspace.current() print(w.name, blit.opt.editor.tab_width)")
    t.check("the folder again: the workspace it was last", got[-1:], ["work\t3"])
    got = run(t, "lua:blit.workspace.set('editor.tab_width', nil);lua:print(blit.opt.editor.tab_width);lua:print(blit.workspace.delete('work'), #blit.workspace.list(), blit.workspace.current().name)")
    t.check("a setting taken out; deleted: the folder's own again", got[-2:], ["4", "true\t0\tnil"])


def test_where_said(t):
    setup(t)
    out = t.once("frame;folder:%s;frame;lua:blit.workspace.set('editor.tab_width', 5);settingsopen:editor.tab_width;frame;settingsdump" % t.path("proj"), t.path("proj/a.txt"), size="1600x800")
    line = [l for l in out if l.startswith("settings:")]
    t.check("the settings screen says the workspace", "editor.tab_width 5 workspace proj" in " ".join(line[-1].split()) if line else "", True)
    got = run(t, "lua:blit.workspace.set('editor.modal', 'yes')")
    t.check("a value that is wrong: refused", any("editor.modal" in l for l in got), True)


def test_set_by_asking(t):
    # One of a few words is picked from them, as on the settings screen.
    setup(t)
    ask = "frame;folder:%s;frame;command:Set a setting for this workspace\u2026;text:hdl.simulator;key:Return;" % t.path("proj")
    out = t.once(ask + "finddump", t.path("proj/a.txt"))
    t.check("its words, the one now said", ("icarus" in out[-1], "auto  (now)" in out[-1]), (True, True))
    t.check("picked, and in effect", run(t, ask + "text:icarus;key:Return;frame;lua:print(blit.opt.hdl.simulator)")[-1], "icarus")


def test_a_name_that_is_taken(t):
    # Saved by hand under another one's name: asked about first, and left as
    # it was if not; the one worked in is kept again without a word.
    setup(t)
    b = t.blit(t.path("proj/a.txt"), size="1200x800")
    b("frame;folder:%s;frame;lua:blit.workspace.set('editor.tab_width', 3);lua:blit.workspace.save('one');lua:blit.workspace.save('two');lua:blit.workspace.set('editor.tab_width', 5)" % t.path("proj"))
    kept = lambda: open(os.path.join(t.path("state"), "workspaces", "one", "workspace")).read().count("editor.tab_width = 3")
    ask = "command:Save %s as\u2026;key:cmd+A;text:%s;key:Return;frame;asked"
    t.check("the one worked in: not asked about", b.last(ask % ("workspace", "two")), "nothing asked")
    t.check("another's name: asked about", (b.last("answer:no;" + ask % ("workspace", "one")), kept()), ('A workspace "one" is there already. Write over its folders and its settings with those of now?', 1))
    b("answer:yes;" + ask % ("workspace", "one"))
    t.check("written over once agreed to", kept(), 0)
    b("lua:blit.perspective.save('wide');lua:blit.perspective.save('tall')")
    t.check("a perspective's name too", b.last("answer:no;" + ask % ("perspective", "wide")), 'A perspective "wide" is there already. Write over it with the layout of now?')


def test_several_deleted(t):
    # Several workspaces marked: asked about once, all of them named.
    setup(t)
    save = "".join("lua:blit.workspace.save('%s');" % n for n in ("one", "two", "three"))
    got = t.once("frame;folder:%s;frame;%scommand:Delete workspace\u2026;frame;finddump;key:alt+M;key:alt+M;findfoot;key:Return;frame;asked;lua:print(#blit.workspace.list())" % (t.path("proj"), save), size="1200x800")
    t.check("counted", [l for l in got if "marked" in l], ["2 marked"])
    t.check("asked once, by name; the third left", got[-2:], ['Delete the workspaces "one" and "three", their settings and their perspectives? Their folders are not touched.', "blit: 1"])
