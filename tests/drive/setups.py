"""What a project's files, a machine's file and a temporary session set up
in Lua, tracked by whose it is: switching from project A to B and back
leaves nothing of A's behind in B and runs nothing twice, what A's had
covered is there again, a reload that fails keeps what there was, and
another machine's folder runs no Lua of its own (the user's own file for
that machine does, tests/fake-ssh.sh standing in for ssh).
"""

import os
import re
import shutil
import socket

import drive
import lua
import remote

# What the user's own init.lua sets up, and a dump of it all: each mapping
# with what it says, and what the plugins' dumps list.
OWN = """
blit.map("n", "gx", function() print("own gx") end, { desc = "own" })
blit.command("Deploy", function() print("own Deploy") end)
blit.on("User", { pattern = "ping", group = "pings" }, function() print("own ping") end)
blit.panel.add("notes", { title = "Notes", rows = { "own row" } })
blit.toolbar.add("go", { text = "Go", run = function() print("own go") end })
blit.toolbar.add("end", { text = "End", run = function() end })
blit.status.add("who", "own")
blit.menu.add("xx", "Own item", function() end)
blit.menu.context("editor", "it", { label = "Own context", run = function() end })
blit.snippet("sn", "own")
blit.build.add("mine", { detect = "a.txt", tasks = { { name = "Build", cmd = "true" } } })
blit.opt.editor.tab_width = 6
"""
DUMP = (
    "lua:local m = {} for _, k in ipairs(blit.maps()) do m[#m + 1] = k.mode .. ' ' .. k.lhs .. ' ' .. k.desc end table.sort(m) "
    "print('maps', table.concat(m, ', '), 'tab', blit.opt.editor.tab_width, 'systems', table.concat(blit.build.systems(), ',') ) "
    ";luadump;uidump"
)
A = """
aonly = (aonly or 0) + 1
blit.map("n", "gx", function() print("A gx") end, { desc = "A's" })
blit.map("n", "ga", function() print("A ga") end, { desc = "A only" })
blit.command("Deploy", function() print("A Deploy") end)
blit.command("OnlyA", function() print("A OnlyA") end)
blit.group("pings")
blit.on("User", { pattern = "ping", group = "pings" }, function() print("A ping") end)
blit.on("User", { pattern = "ping" }, function() print("A ping 2") end)
blit.panel.add("notes", { title = "A's notes", rows = { "A row" } })
blit.panel.add("a", { title = "A", rows = { "A row" } })
blit.toolbar.add("go", { text = "A goes", run = function() print("A go") end })
blit.status.add("who", "A")
blit.status.add("a", "only A")
blit.menu.add("xx", "A's item", function() end)
blit.menu.remove("xy")
blit.menu.context("editor", "it", { label = "A's context", run = function() end })
blit.snippet("sn", "A")
blit.build.remove("mine")
blit.build.add("aonly", { detect = "a.txt", tasks = { { name = "Build", cmd = "true" } } })
blit.every(20, function() ticks = (ticks or 0) + 1 end)
blit.opt.editor.tab_width = 3
"""


def dirs(t):
    """Two projects, A with files of its own, and B with none."""
    lua.fresh(t)
    lua.init(t, OWN)
    t.write("A/a.txt", "a\n")
    t.write("B/b.txt", "b\n")
    t.write("A/.blit/init.lua", A)


def to(t, name):
    return "workdir:%s;frame;settle;" % t.path(name)


def cut(out, start):
    """The dumps in what a run said, after the first `start` of them."""
    return [l for l in out.split(" ; ") if l.startswith(("maps", "lua |", "panels:"))][start:]


# ---------------------------------------------------------------- projects


def test_a_to_b_to_a(t):
    dirs(t)
    got = lua.run(t, to(t, "B") + DUMP + ";" + to(t, "A") + DUMP + ";" + to(t, "B") + DUMP + ";" + to(t, "A") + DUMP + ";" + to(t, "B") + DUMP)
    d = [re.sub(r" \| toasts \d+", "", l) for l in cut(got, 0)]
    t.check("five looks, three lines each", len(d), 15)
    if len(d) != 15:
        return
    t.check("in B before A: the user's own alone", d[0], "maps\tn gx own\ttab\t6\tsystems\t%s" % d[0].split("\t")[-1])
    t.check("in A: its mappings over the user's", d[3].startswith("maps\tn ga A only, n gx A's\ttab\t3\t"), True)
    t.check("and its panel, buttons, items", (" go@~/A/.blit/init.lua" in d[5], "who=A" in d[5], "a=only A" in d[5], "xx=A's item" in d[5], "editor/it=A's context" in d[5]), (True, True, True, True, True))
    t.check("its build system, and the one it took away", ("aonly" in d[3], "mine" in d[3].split("systems")[1]), (True, False))
    t.check("B after A: as it was before (mappings, settings, systems)", d[6], d[0])
    t.check("... (commands, handlers, timers)", d[7], d[1])
    t.check("... (panels, buttons where they were, items, menu keys)", d[8], d[2])
    t.check("A again: as it was the first time", d[9:12], d[3:6])
    t.check("B again: as it was", d[12:15], d[0:3])


def test_nothing_runs_twice(t):
    dirs(t)
    keys = "lua:blit.emit('ping');text:gx;text::Deploy;key:Return;"
    got = lua.run(t, to(t, "A") + to(t, "B") + to(t, "A") + keys + to(t, "B") + "lua:print('in B');" + keys + "text:ga;text::OnlyA;key:Return;vimdump;text:;key:Escape")
    a, _, b = got.partition("in B ; ")
    t.check("A, the second time there: each runs once, and not the user's it covers", a, "A ping ; A ping 2 ; A gx ; A Deploy ; ")
    t.check("B: the user's own, once, and nothing of A's", b, "own ping ; own gx ; own Deploy ; NORMAL | E492: Not an editor command: OnlyA | 1:1 | one")
    dirs(t)
    got = lua.run(t, to(t, "A") + "wait:200;lua:print(aonly);" + to(t, "B") + "lua:print(ticks > 0) was = ticks;wait:200;lua:print(ticks == was, aonly)")
    t.check("A's timer ran in A, and not in B; A's own global went too", got, "1 ; true ; true\tnil")


def test_what_a_had_under_way_stops(t):
    dirs(t)
    t.write("A/.blit/init.lua", """
blit.system({ "sh", "-c", "sleep 1.5; echo late" }, { text = true }, function(r) print("A heard " .. r.stdout) end)
blit.async(function() blit.async.sleep(1500) print("A's task went on") end)
blit.defer(1500, function() print("A's timer went on") end)
blit.defer(1, function() blit.map("n", "gl", function() end, { desc = "made later" }) end)
""")
    got = lua.run(t, to(t, "A") + "wait:60;" + DUMP + ";" + to(t, "B") + "lua:print('in B');" + DUMP + ";wait:1900;lua:print('end')")
    t.check("a mapping a timer of A's made is A's too", [("made later" in l) for l in cut(got, 0) if l.startswith("maps")], [True, False])
    t.check("programs, tasks and timers stop with it", [w for w in ("heard", "went on") if w in got.partition("in B")[2]], [])  # (a slow machine may end one before it is in B)
    t.check("and blit goes on", got.endswith("end"), True)


def test_through_other_files(t):
    # A's file loads one of its own, one of the user's and a plugin's
    # function: what they set up for it is A's, and a plugin it loads goes.
    dirs(t)
    t.write("A/.blit/init.lua", """
dofile(%r)
require("shared")
require("kit").setup("gk")
blit.plugin.load(%r)
""" % (t.path("A/.blit/more.lua"), t.path("dev/extra")))
    t.write("A/.blit/more.lua", 'blit.map("n", "gm", function() end, { desc = "its other file" })\n')
    t.write("config/lua/shared.lua", 'blit.map("n", "gs", function() end, { desc = "shared" })\n')
    t.write("data/blit/plugins/kit/lua/kit.lua", """
local M = {}
function M.setup(k)
  blit.map("n", k, function() end, { desc = "kit's" })
  blit.on("User", { pattern = "ping" }, function() blit.map("n", "gz", function() end, { desc = "kit's, later" }) end)
end
return M
""")
    t.write("data/blit/plugins/kit/plugin/kit.lua", 'blit.map("n", "gK", function() end, { desc = "kit itself" })\n')
    t.write("dev/extra/plugin/x.lua", 'blit.map("n", "ge", function() end, { desc = "extra" })\n')
    look = "lua:blit.emit('ping');" + DUMP + ";"
    got = [l.split("\t")[1] for l in cut(lua.run(t, to(t, "B") + look + to(t, "A") + look + to(t, "B") + look + to(t, "A") + look), 0) if l.startswith("maps")]
    own, all_ = "n gK kit itself, n gx own", "n gK kit itself, n ge extra, n gk kit's, n gm its other file, n gs shared, n gx own, n gz kit's, later"
    t.check("B, A, B, A", got, [own, all_, own, all_])


def test_private_over_the_projects(t):
    dirs(t)
    t.write("A/.blit/local.lua", 'blit.map("n", "gx", function() print("mine gx") end, { desc = "mine" })\nblit.opt.editor.tab_width = 2\n')
    got = lua.run(t, to(t, "A") + "text:gx;" + DUMP + ";lua:for _, s in ipairs(blit.setup.list()) do print(s.name, s.kind, s.keys) end;" + to(t, "B") + "text:gx;" + DUMP)
    t.check("local.lua over init.lua over the user's, one of them run", got.startswith("mine gx ; maps\tn ga A only, n gx mine\ttab\t2\t"), True)
    t.check("the setups in effect, lowest first", [l for l in got.split(" ; ") if "\tproject\t" in l or "\tprivate\t" in l], ["~/A/.blit/init.lua\tproject\t1", "~/A/.blit/local.lua\tprivate\t1"])
    t.check("B: both gone", "own gx ; maps\tn gx own\ttab\t6\t" in got, True)


def test_changed_from_lua(t):
    # The working folder changed by a script: done once it has returned.
    dirs(t)
    got = lua.run(t, to(t, "A") + "lua:blit.set_workdir('%s') print('back');frame;settle;%s;text:gx" % (t.path("B"), DUMP))
    t.check("back, then B's", (got.startswith("back ; "), cut(got, 0)[0].startswith("maps\tn gx own\ttab\t6\t"), got.endswith("own gx")), (True, True, True))


def test_the_rest_it_can_set_up(t):
    # Every other kind of thing there is to register, over the user's own or not.
    dirs(t)
    own = """
blit.keys["Show Build"] = "<C-S-y>"
blit.snippet("s2", "own two")
blit.tests.add("mine", { detect = "a.txt", list = "true", run = "true {name} {junit}" })
blit.project.add("Kit", { create = function() end })
blit.build.matcher("m", { pattern = "^(.+):(\\\\d+): own (.+)$", file = 1, line = 2, message = 3 })
blit.vivado.explain("Synth 8-327", "own words", "own why")
blit.serial.decoder("d", function() return {}, 0 end)
blit.tree.decorate("%s", { text = "own" })
blit.plug({ "someone/p", name = "p" })
blit.profile{ name = "always", from = "00:00", to = "23:59", set = { font = { size = 15 } } }
"""
    own = own.replace("%s", t.path("work/a.txt"))
    t.write("A/.blit/init.lua", """
blit.keys["Show Build"] = "<C-S-u>"
blit.keys["Show Tests"] = "<C-S-y>"
blit.tests.remove("mine")
blit.tests.add("its", { detect = "a.txt", list = "true", run = "true {name} {junit}" })
blit.project.add("Kit", { description = "A's", create = function() end })
blit.project.remove("Python")
blit.vivado.explain("Synth 8-327", "A's words", "A's why")
blit.vivado.explain("Own 1-1", "A's own", "why")
blit.tree.decorate("%s", { text = "A" })
blit.plug({ "someone/q", name = "q" })
blit.cmd("set look.ui_scale=1.5")
blit.theme.add("mist", { background = "#101010" })
blit.profile{ name = "always-a", from = "00:00", to = "23:59", set = { font = { size = 17 } } }
blit.pipe.add("x", { "cat" }, { name = "its step" })
blit.complete.add("words", function() return {} end)
blit.hover.add("words", function() end)
blit.marks.add("m", function() return {} end)
blit.doc.provide("kept", { load = function() return "text" end })
""" % t.path("work/a.txt"))
    lua.init(t, OWN + own)
    look = (
        "lua:local m = blit.vivado.messages() print('the rest', m['Synth 8-327'].says, m['Own 1-1'] ~= nil, blit.opt.look.ui_scale, blit.opt.font.size, table.concat(blit.profile.active(), ','), "
        "#blit.pipe.list(), table.concat(blit.theme.list(), ','), table.concat(blit.tests.runners(), ','));luadump;text::PlugList;key:Return;frame;floatdump;text:j;frame;"
    )
    got = lua.run(t, to(t, "B") + look + to(t, "A") + look + to(t, "B") + look + "text:;key:Escape")
    rest = [l for l in got.split(" ; ") if l.startswith(("the rest", "lua |", "Plugins ("))]
    rest = [re.sub(r" \| floats .*", "", l) for l in rest]
    t.check("B after A is as it was", rest[6:9], rest[0:3])
    t.check("the user's own in B", rest[0].split("\t")[1:6], ["own words", "false", "1", "15", "always"])
    t.check("A's over them there", rest[3].split("\t")[1:7], ["A's words", "true", "1.5", "17", "always,always-a", "1"])
    t.check("a theme of A's is in A alone", [("mist" in l) for l in rest if l.startswith("the rest")], [False, True, False])
    t.check("its test runner for the user's", [l.split(",")[-1] for l in rest if l.startswith("the rest")], ["mine", "its", "mine"])
    t.check("the plugins named", [("/p.git" in l, "/q.git" in l) for l in rest if l.startswith("Plugins (")], [(True, False), (True, True), (True, False)])


def test_a_commands_keys(t):
    dirs(t)
    lua.init(t, 'blit.keys["Show Build"] = "<C-S-y>"\n')
    t.write("A/.blit/init.lua", 'blit.keys["Show Build"] = "<C-S-u>"\nblit.keys["Show Tests"] = "<C-S-y>"\n')
    keys = lambda out: sorted(l for l in out if l.startswith(("Show Build\t", "Show Tests\t")))
    b = t.blit(t.path("work/a.txt"), size="1000x600")
    at = lambda p: keys(b(to(t, p) + "commands"))
    first = at("B")
    a = at("A")
    t.check("a command's keys: A's in A, the user's again in B", (a != first, at("B") == first, at("A") == a), (True, True, True))


def test_on_leave(t):
    dirs(t)
    t.write("A/.blit/init.lua", 'blit.setup.on_leave(function() print("leaving, maps", #blit.maps()) end)\nblit.map("n", "ga", function() end)\n')
    got = lua.run(t, to(t, "A") + to(t, "B") + "lua:print('in B', #blit.maps());lua:print(pcall(blit.setup.on_leave, function() end))")
    t.check("called once, before it goes", got.split(" ; ")[:2], ["leaving, maps\t2", "in B\t1"])
    t.check("from no setup: refused, with why", "called from no project's" in got, True)


def test_trust_is_the_users(t):
    # By whatever way a project's file tries, it cannot turn trust off.
    for how in ('blit.opt.trust.projects = false', 'blit.cmd("set trust.projects=false")', 'blit.defer(1, function() blit.cmd("set trust.projects=false") end)',
                'blit.plugin.load("%s")' % t.path("dev/off")):
        dirs(t)
        t.write("dev/off/plugin/x.lua", "blit.opt.trust.projects = false\n")
        t.write("A/.blit/init.lua", how + "\n")
        got = lua.run(t, "lua:blit.opt.trust.projects = true;" + to(t, "A") + "wait:60;lua:print(blit.opt.trust.projects)")
        t.check(how.split("(")[0] + ": refused", ("trust.projects is yours to set" in got, got.endswith("true")), (True, True))


def test_an_untrusted_folder(t):
    dirs(t)
    t.env["BLIT_TRUST_PROJECTS"] = ""
    del t.env["BLIT_TRUST_PROJECTS"]
    t.write("A/.blit/local.lua", 'print("RAN")\n')
    got = lua.run(t, to(t, "B") + DUMP + ";" + to(t, "A") + DUMP)
    d = cut(got, 0)
    t.check("a folder not trusted sets up nothing", ("RAN" in got, d[3].split("\tsystems")[0], d[5]), (False, d[0].split("\tsystems")[0], d[2]))


def test_functions_others_share(t):
    # A function of a plugin's that the user and A both map: once A is left,
    # what it makes is the plugin's, and one of A's own that a plugin kept
    # makes nothing that stays.
    dirs(t)
    t.write("data/blit/plugins/kit/lua/kit.lua", """
local M = { kept = {} }
function M.open() blit.map("n", "gz", function() end, { desc = "opened" }) end
function M.keep(f) M.kept[#M.kept + 1] = f end
return M
""")
    t.write("data/blit/plugins/kit/plugin/kit.lua", "\n")
    lua.init(t, 'blit.map("n", "gk", require("kit").open, { desc = "open" })\n')
    t.write("A/.blit/init.lua", 'local kit = require("kit")\nblit.map("n", "gk", kit.open, { desc = "A opens" })\nkit.keep(function() blit.map("n", "gq", function() end, { desc = "stray" }) end)\n')
    got = lua.run(t, to(t, "A") + to(t, "B") + "text:gk;frame;" + DUMP + ";lua:require('kit').kept[1]();frame;" + DUMP)
    maps = [l.split("\t")[1] for l in cut(got, 0) if l.startswith("maps")]
    t.check("the plugin's function for the user, then A's kept one", maps, ["n gk open, n gz opened"] * 2)


# ---------------------------------------------------------------- reloads


def saved(path, keys):
    """A file opened in blit, changed with Vim's keys and saved."""
    return "text::e %s;key:Return;vim:%s;text::w;key:Return;settle;" % (path, keys)


def test_a_broken_reload_of_a_projects(t):
    f = ".blit/init.lua"
    for name, line, says in (("does not parse", "blit.map(", "unexpected symbol"), ("fails as it runs", 'error("on purpose")', "on purpose")):
        dirs(t)
        t.write("A/" + f, 'blit.map("n", "ga", function() print("first") end)\nblit.on("User", { pattern = "ping" }, function() print("heard") end)\n')
        got = lua.run(t, to(t, "A") + saved(t.path("A", f), "ggOblit.map(\"n\", \"gb\", function() print(\"half\") end)<Esc>Go" + line + "<Esc>") + "lua:print('then');text:ga;text:gb;key:Escape;lua:blit.emit('ping')")
        said, _, then = got.partition("then ; ")
        t.check("one that %s: said" % name, (bool(re.search(says, said)), "what it had set up stays" in said), (True, True))
        t.check("and what it had set up stays, once, with nothing of the new", then, "first ; own ping ; heard")
        got = lua.run(t, to(t, "A") + "text::e %s;key:Return;vim:Gddo-- right<Esc>;text::w;key:Return;settle;" % t.path("A", f) + "text:gb;key:Escape")
        t.check("still broken, started again: what it could set up, as init.lua's is", "half" in got or "expected" in got or "unexpected" in got, True)


def test_a_good_reload_of_a_projects(t):
    dirs(t)
    t.write("A/.blit/init.lua", 'blit.map("n", "ga", function() print("first") end)\nblit.on("User", { pattern = "ping" }, function() print("heard") end)\n')
    got = lua.run(t, to(t, "A") + saved(t.path("A/.blit/init.lua"), 'ggO-- a line<Esc>jfa:s/"ga"/"gb"/<CR>') + "text:gb;key:Escape;text:ga;key:Escape;lua:blit.emit('ping');" + to(t, "B") + "lua:blit.emit('ping')")
    t.check("the new mapping, the old one gone, its handler once; in B none", got, "Settings applied ; first ; own ping ; heard ; own ping")


def test_a_broken_reload_of_the_users(t):
    for name, line in (("does not parse", "blit.map("), ("fails as it runs", 'error("on purpose")')):
        lua.fresh(t)
        t.write("config/lua/part.lua", 'return "part one"\n')
        lua.init(t, 'local p = require("part")\nblit.map("n", "gx", function() print(p) end)\nblit.opt.editor.tab_width = 6\n')
        script = "lua:local f = io.open('%s', 'w') f:write('return \"part two\"') f:close();" % t.path("config/lua/part.lua")
        got = lua.run(t, script + saved(t.C + "/init.lua", "Go" + line + "<Esc>") + "lua:print('then', blit.opt.editor.tab_width);text:gx")
        t.check("init.lua that %s: what was set up before stays" % name, (got.count("what was set up before stays"), got.split(" ; ")[-2:]), (1, ["then\t6", "part one"]))
    lua.fresh(t)
    lua.init(t, "\n")
    t.write("data/blit/plugins/p/plugin/p.lua", 'blit.map("n", "gp", function() print("p one") end)\n')
    got = lua.run(t, saved(t.P + "/p/plugin/p.lua", 'Goerror("broken")<Esc>') + "text:gp;text::PlugReload p;key:Return;text:gp")
    t.check("a plugin's the same", (got.count("p one"), "broken" in got, "what it had set up stays" in got), (2, True, True))


def test_changed_elsewhere(t):
    # A project's file changed by another program: run again as the window is
    # in front again; one no longer as it was trusted waits, and what it had
    # set up stays until it is.
    said = lambda got: [l for l in got.split(" ; ") if l in ("one", "two")]
    one, two = ('blit.map("n", "ga", function() print("%s") end)\n' % w for w in ("one", "two"))
    change = "wait:20;lua:local f = io.open('%s', 'w') f:write([[%s]]) f:close();focus;settle;" % (t.path("A/.blit/init.lua"), two.strip())
    dirs(t)
    t.write("A/.blit/init.lua", one)
    t.check("run again", said(lua.run(t, to(t, "A") + "text:ga;" + change + "text:ga")), ["one", "two"])
    dirs(t)
    del t.env["BLIT_TRUST_PROJECTS"]
    t.write("A/.blit/init.lua", one)
    trust, untrust = "command:Trust this folder;settle;", "command:Stop trusting this folder;settle;"
    got = lua.run(t, to(t, "A") + "text:ga;key:Escape;" + trust + "text:ga;" + change + "text:ga;" + trust + "text:ga")
    t.check("trusted, then changed: the one trusted stays until the new one is", said(got), ["one", "one", "two"])
    # (Trusted from the run before. init.lua broken meanwhile: the folder's goes all the same.)
    broken = "lua:local f = io.open('%s', 'a') f:write('blit.map(') f:close();" % t.path("config/init.lua")
    got = lua.run(t, to(t, "A") + "text:ga;" + broken + untrust + DUMP)
    t.check("no longer trusted: all it set up gone, with init.lua not to be run again too", (said(got), cut(got, 0)[0].startswith("maps\tn gx own\t")), (["two"], True))


# ---------------------------------------------------------------- machines


def test_this_machines_file(t):
    dirs(t)
    name = socket.gethostname().split(".")[0]
    t.write("config/machines/%s.lua" % name, 'blit.map("n", "gh", function() print("here") end, { desc = "here" })\nblit.opt.editor.tab_width = 5\n')
    t.write("config/machines/elsewhere.lua", 'print("not this one")\n')
    got = lua.run(t, to(t, "B") + "text:gh;" + DUMP + ";" + to(t, "A") + DUMP + ";text::set tab_width?;key:Return;vimdump")
    t.check("this machine's file over init.lua, another's not run", (got.startswith("here ; maps\tn gh here, n gx own\ttab\t5\t"), "not this one" in got), (True, False))
    t.check("a project's over it", "maps\tn ga A only, n gh here, n gx A's\ttab\t3\t" in got, True)


def test_another_machines_folder(t):
    # Nothing of a folder on another machine runs, trusted or not; the
    # user's own file for that machine, kept here, does, and goes with it.
    dirs(t)
    there = remote.There(t)
    t.env["BLIT_INIT"] = os.path.join(t.C, "init.lua")
    os.makedirs(os.path.join(there.work, ".blit"))
    for f in ("init.lua", "local.lua"):
        t.write("there/work/.blit/" + f, 'print("RAN THERE") blit.map("n", "gr", function() end)\n')
    env = dict(t.env)
    go = "workdir:%s;frame;settle:20000;" % there.r
    for trusted in (None, "0"):
        got = lua_run(t, go + DUMP, dict(env, BLIT_TRUST_PROJECTS=trusted))
        t.check("its Lua does not run (%s)" % ("trust.projects off" if trusted else "not trusted"), ("RAN THERE" in got, "maps\tn gx own\ttab\t6" in got), (False, True))
    t.write("config/machines/Box.lua", 'blit.map("n", "gx", function() print("on box") end, { desc = "box" })\nblit.opt.editor.tab_width = 7\n')
    got = lua_run(t, go + DUMP + ";text:gx;" + to(t, "B") + DUMP + ";text:gx", dict(env, BLIT_TRUST_PROJECTS=None))
    maps = [l for l in cut(got, 0) if l.startswith("maps")]
    t.check("the user's own file for that machine: over theirs there, gone here", [m.split("\tsystems")[0] for m in maps], ["maps\tn gx box\ttab\t7", "maps\tn gx own\ttab\t6"])
    t.check("one function of each run", [l for l in got.split(" ; ") if l in ("on box", "own gx")], ["on box", "own gx"])
    there.end()


def lua_run(t, script, env):
    out = t.once("frame;" + script, os.path.join(t.W, "a.txt"), size="1000x600", env=env)
    return " ; ".join(re.sub(r"^blit: ", "", l).replace(t.dir, "~") for l in out if not l.startswith(("stack traceback:", "\t")))


# ---------------------------------------------------------------- a temporary session


def test_a_temporary_session(t):
    dirs(t)
    begin, over = "command:Start a temporary session;", "command:End the temporary session;"
    make = "text::lua blit.map('n', 'gx', function() print('for now') end, { desc = 'temp' });key:Return;text::nmap gt ix;key:Return;text::set tab_width=8;key:Return;text::command Deploy lua print('now');key:Return;"
    got = lua.run(t, DUMP + ";" + begin + make + "text:gx;" + DUMP + ";" + over + "text:gx;" + DUMP)
    d = [re.sub(r" \| toasts \d+", "", l) for l in cut(got, 0)]
    t.check("while it is on: what was made in it", d[3].split("\tsystems")[0], "maps\tn gt , n gx temp\ttab\t8")
    t.check("once it ends: as it was", d[6:], d[:3])
    t.check("its mapping, then the user's", [l for l in got.split(" ; ") if l in ("for now", "own gx")], ["for now", "own gx"])
    got = lua.run(t, to(t, "A") + begin + make + to(t, "B") + "text:gx;" + DUMP + ";" + over + "text:gx;" + DUMP)
    d = cut(got, 0)
    t.check("begun in A, ended in B: over B's there, and nothing of A's after", ([l.split("\tsystems")[0] for l in d if l.startswith("maps")], [l for l in got.split(" ; ") if l.endswith("gx") or l == "for now"]),
            (["maps\tn gt , n gx temp\ttab\t8", "maps\tn gx own\ttab\t6"], ["for now", "own gx"]))


def test_what_each_set_up(t):
    dirs(t)
    t.write("A/.blit/local.lua", 'blit.map("n", "gx", function() end, { desc = "mine" })\nblit.opt.editor.tab_width = 2\n')
    b = t.blit(t.path("work/a.txt"), size="1000x600")
    b("frame;" + to(t, "A") + "command:Show what each file set up")
    said = b("lua:print(blit.text(blit.buf()))")
    text = "\n".join(said).replace(t.dir, "~")
    t.check("the winner and what it is over", ("gx (n)  mine, over ~/A/.blit/init.lua's" in text, "editor.tab_width = 3, under .blit/local.lua:2" in text, "editor.tab_width = 2" in text), (True, True, True))
