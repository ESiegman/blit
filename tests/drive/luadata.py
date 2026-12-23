"""What scripts keep, and data on its way (blit.store, blit.db, blit.buffer,
blit.plot, blit.pipe): values and tables still there in the next run, each
plugin's apart and under its cap; a million samples plotted from the
buffer's own memory; text through chains of functions and programs, what
is saved and pasted too.
"""

import os
import re
import shutil

OFF = "blit.opt.lsp.enabled = false blit.opt.git.enabled = false blit.opt.editor.modal = false "


def fresh(t, lua="", plugin=None, keep=False):
    for d in ("config", "data", "work") + (() if keep else ("state",)):
        shutil.rmtree(t.path(d), ignore_errors=True)
        os.makedirs(t.path(d))
    t.write("work/a.txt", "one\ntwo\nthree\n")
    t.write("config/init.lua", OFF + lua)
    t.env.update({"XDG_DATA_HOME": t.path("data"), "BLIT_INIT": t.path("config", "init.lua"), "BLIT_STATE_DB": t.path("state", "state.db")})
    if plugin is not None:
        t.write("data/blit/plugins/demo/plugin/demo.lua", plugin)


def run(t, script="luawait", size="1000x600"):
    out = t.once("frame;" + script, t.path("work", "a.txt"), size=size, cwd=t.path("work"))
    keep = [l for l in out if not l.startswith(("stack traceback:", "\t", "guard", "blit: No language server for ", "blit: Unloaded "))]
    return " ; ".join(re.sub(r"^blit: ", "", l).replace(t.dir, "~") for l in keep)


def lua(t, code, script="luawait"):
    fresh(t, code)
    return run(t, script)


# ---------------------------------------------------------------- kept


def test_kept(t):
    count = 'local n = blit.store.get("n", 0) + 1 blit.store.set("n", n) print("%s", n, blit.store.get("t") and blit.store.get("t").deep[2]) blit.store.set("t", {deep = {1.5, "x"}}) '
    fresh(t, count % "init", plugin=count % "demo")
    t.check("the first run", run(t), "init\t1\tnil ; demo\t1\tnil")
    fresh(t, count % "init", plugin=(count % "demo") * 2, keep=True)
    t.check("the next: values kept, a plugin's apart from init.lua's", run(t), "init\t2\tx ; demo\t2\tx ; demo\t3\tx")
    t.check("each in a file of its own", sorted(f for f in os.listdir(t.path("state/lua")) + os.listdir(t.path("state/lua/plugins")) if f.endswith(".db")), ["demo.db", "init.db"])
    fresh(t, plugin='blit.command("Tail", function() return blit.store.set("mine", 1) end) blit.command("Say", function() return print(blit.store.get("mine"), blit.store.get("n")) end)', keep=True)
    t.check("a command's last call is its plugin's too", run(t, "text:x;lua:blit.cmd('Tail');lua:blit.cmd('Say');lua:print(blit.store.get('mine'))"), "1\t3 ; nil")
    fresh(t, plugin="", keep=True)
    t.check("a plugin gone and back: what it kept is there", run(t, "lua:blit.plugin.unload('demo')"), "")
    fresh(t, plugin='print(blit.store.get("n"))', keep=True)
    t.check("...", run(t), "3")


def test_store(t):
    t.check(
        "keys, deleting, letting go",
        lua(t, 'local s = blit.store s.set("b", true) s.set("a", {[1.5] = 2}) print(table.concat(s.keys(), " "), s.get("a")[1.5], s.get("b"), s.get("c"), s.get("c", 7)) print(s.delete("a"), s.delete("a")) s.set("b", nil) print(#s.keys(), s.usage().used > 0, s.usage().limit) s.set("x", 1) blit.db.exec("CREATE TABLE t(a)") s.clear() print(#s.keys(), #blit.db.query("PRAGMA table_list(t)"))'),
        "a b\t2\ttrue\tnil\t7 ; true\tfalse ; 0\ttrue\t67108864 ; 0\t0",
    )
    t.check("a value is a copy each time", lua(t, 'local v = {1} blit.store.set("v", v) v[1] = 2 blit.store.get("v")[1] = 3 print(blit.store.get("v")[1])'), "1")
    t.check("a buffer kept", lua(t, 'blit.store.set("b", {at = blit.buffer.new("i16", {1, -2, 3}):slice(2)}) local b = blit.store.get("b").at print(b, b[1], b[2])'), "blit.Buffer i16 x 2\t-2\t3")
    t.check(
        "what cannot be kept is named, with the line",
        lua(t, '\nprint(pcall(blit.store.set, "f", print)) local a = {} a.a = a print(pcall(blit.store.set, "a", a))\nblit.store.set(1, 2)').replace("~/config/", ""),
        "false\tinit.lua:2: blit.store.set: a function cannot be kept (numbers, text, booleans, buffers and tables of them can) ; false\tinit.lua:2: blit.store.set: a table inside itself, or more than 64 deep cannot be kept (numbers, text, booleans, buffers and tables of them can) ; init.lua:3: blit.store.set: a key (text) and its value are wanted",
    )


def test_cap(t):
    fresh(t, "blit.opt.script.storage_mb = 1", plugin='print(pcall(blit.store.set, "big", ("x"):rep(2000000))) blit.store.set("small", 1) print(blit.store.get("big"), blit.store.get("small")) blit.db.exec("CREATE TABLE t(b)") print(pcall(blit.db.exec, "INSERT INTO t VALUES (?)", ("x"):rep(2000000))) print(blit.store.usage().used <= 1048576)')
    got = re.sub(r"\S*demo\.lua", "demo.lua", run(t))
    full = "the plugin demo's storage is full (1 MB: script.storage_mb)"
    t.check("a plugin's storage has a cap, over values and tables alike", got, "false\tdemo.lua:1: blit.store.set: %s ; nil\t1 ; false\tdemo.lua:1: blit.db.exec: %s ; true" % (full, full))


def test_project(t):
    fresh(t, 'print("init", blit.store.get("who")) blit.store.set("who", "init")')
    t.write("work/.blit/init.lua", 'print("project", blit.store.get("who")) blit.store.set("who", "project")')
    run(t, "workdir:%s;frame" % t.path("work"))
    got = run(t, "workdir:%s;frame" % t.path("work"))
    t.check("a project's own init.lua has a store of its own", [l for l in got.split(" ; ") if l.startswith(("init", "project"))], ["init\tinit", "project\tproject"])


# ---------------------------------------------------------------- tables


def test_db(t):
    made = 'local db = blit.db db.exec("CREATE TABLE t(n INTEGER, s TEXT, r REAL)") '
    t.check(
        "rows in, and out by their columns' names",
        lua(t, made + 'print(db.exec("INSERT INTO t VALUES (?, ?, ?), (2, NULL, 0.5)", 1, "one", true)) for _, r in ipairs(db.query("SELECT * FROM t ORDER BY n")) do print(r.n, r.s, r.r) end print(db.row("SELECT s FROM t WHERE n = :n", {n = 1}).s, db.row("SELECT s FROM t WHERE n = 9"), #db.query("SELECT 1 WHERE 0"))'),
        "2\t2 ; 1\tone\t1.0 ; 2\tnil\t0.5 ; one\tnil\t0",
    )
    t.check("columns as buffers; null is not a number", lua(t, made + 'db.exec("INSERT INTO t(n, r) VALUES (1, 0.5), (2, NULL)") local c = db.columns("SELECT n, r FROM t ORDER BY n") print(c.n, c.n[2], c.r[1], c.r[2] ~= c.r[2]) print((select(2, pcall(db.columns, "SELECT \'x\' AS w"))):match("the column.*"))'), "blit.Buffer f64 x 2\t2.0\t0.5\ttrue ; the column w has text in it, and only numbers go in a buffer")
    t.check("the many rows of a series", lua(t, 'local c = blit.db.columns("WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i + 1 FROM n WHERE i < 200000) SELECT i FROM n") print(#c.i, c.i:stats().sum)'), "200000\t20000100000.0")
    t.check(
        "a transaction: all of it or none, one inside another",
        lua(t, made + 'local function n() return db.row("SELECT count(*) AS n FROM t").n end local put = function(v) db.exec("INSERT INTO t(n) VALUES (?)", v) return "gave", v end print(db.transaction(put, 5)) print(n()) print(pcall(db.transaction, function() put(1) error("oh", 0) end)) print(n()) db.transaction(function() put(1) pcall(db.transaction, function() put(2) error("in") end) end) print(n())'),
        "gave\t5 ; 1 ; false\toh ; 1 ; 2",
    )
    got = lua(t, made + 'blit.async(function() print(pcall(db.transaction, function() db.exec("INSERT INTO t(n) VALUES (1)") blit.async.sleep(5) end)) print(db.row("SELECT count(*) AS n FROM t").n) end)')
    t.check("a task that waits inside one: undone, and said", ("a task cannot wait inside one): undone" in got, "blit.db.transaction: undone: it is no longer open" in got, got.endswith("0")), (True, True, True))
    t.check("no other file, and no settings", [w in lua(t, 'print(pcall(blit.db.exec, "%s"))' % sql) for sql, w in (("ATTACH 'x.db' AS x", "not authorized"), ("PRAGMA max_page_count = 9999999", "not authorized"), ("DELETE FROM blit_store", "not authorized"))], [True] * 3)
    t.check("wrong SQL, wrong values: said, with the line", re.sub(r"\S*init\.lua", "init.lua", lua(t, 'print(pcall(blit.db.query, "SELEC 1"))\nprint(pcall(blit.db.query, "SELECT ?", 1, 2))\nblit.db.exec("SELECT ?", print)')), 'false\tinit.lua:1: blit.db.query: near "SELEC": syntax error ; false\tinit.lua:2: blit.db.query: it has 1 value to fill in, and 2 given ; init.lua:3: blit.db.exec: value 1 is a function (numbers, text, booleans, nil and buffers can be given)')
    t.check("SQL that never ends is stopped", "stopped, it took longer than script.timeout_ms" in lua(t, 'blit.opt.script.timeout_ms = 200 blit.defer(10, function() blit.db.row("WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i + 1 FROM n) SELECT max(i) AS m FROM n") end)'), True)
    t.check("an answer too large for the scripts' memory", "does not fit in script.memory_mb (32 MB)" in lua(t, 'blit.opt.script.memory_mb = 32 blit.defer(10, function() blit.db.query("WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i + 1 FROM n WHERE i < 3000000) SELECT i, i AS j FROM n") end)'), True)


# ---------------------------------------------------------------- buffers and plots


def test_buffer(t):
    t.check(
        "numbers put in and read, each of its type",
        lua(t, 'local b = blit.buffer.new("u8", {1, 2, 3}) b[2] = 200 b:push(4, {5, 6}) print(b, #b, b[2], b[7], b[0], b:type()) print(pcall(function() b[1] = 256 end)) print(pcall(function() b[7] = 1 end)) print(pcall(b.push, b, 1, "x")) print(#b, math.type(b[1]), math.type(blit.buffer.new("f32", 2)[1]))').replace("~/config/", ""),
        "blit.Buffer u8 x 6\t6\t200\tnil\tnil\tu8 ; false\tinit.lua:1: buffer: 256 does not fit in u8 ; false\tinit.lua:1: the buffer has 6 numbers, and no place 7 (buffer:push(...) adds more) ; false\tinit.lua:1: buffer:push: numbers are wanted, not a string ; 6\tinteger\tfloat",
    )
    t.check(
        "a slice is the same numbers, a copy its own",
        lua(t, 'local b = blit.buffer.new("i32", {1, 2, 3, 4, 5}) local s, c = b:slice(2, -2), b:copy("f64") s:fill(9, 1, 2) s:slice(3)[1] = 7 print(table.concat(b:table(), " "), #s, table.concat(c:table(2, 3), " ")) print(pcall(s.push, s, 1))').replace("~/config/", ""),
        "1 9 9 7 5\t3\t2.0 3.0 ; false\tinit.lua:1: buffer:push: a slice has the places it has (copy() makes a buffer of its own)",
    )
    t.check(
        "figures, scaling, bytes",
        lua(t, 'local b = blit.buffer.new("f64", {1, 0/0, 3}) local s = b:stats() print(s.count, s.min, s.max, s.mean, s.sum) print(table.concat(blit.buffer.new("i16", "\\1\\0\\255\\255"):scale(2, 1):table(), " ")) print(pcall(function() blit.buffer.new("i8", {100}):scale(2) end)) print(blit.buffer.new("u16", {258}):bytes():byte(1, -1))').replace("~/config/", ""),
        '2\t1.0\t3.0\t2.0\t4.0 ; 3 -1 ; false\tinit.lua:1: buffer:scale: 200 does not fit in i8 (copy("f64") makes one it fits in) ; 2\t1',
    )
    t.check("a file's numbers, some of them, and one that is not there", lua(t, 'blit.fs.write("n.bin", "\\1\\0\\2\\0\\3\\0") print(blit.buffer.read("n.bin", "u16", {offset = 2, count = 1})[1], #blit.buffer.read("n.bin", "u16")) print(blit.buffer.read("no.bin", "u16"))'), "2\t3 ; nil\tthere is no such file")
    t.check(
        "they count toward the scripts' memory, and those let go of make room",
        lua(t, 'blit.opt.script.memory_mb = 32 blit.defer(10, function() for i = 1, 20 do local b = blit.buffer.new("f64", 1000000) end print("on") print(blit.memory().buffers >= 8000000) local all = {} print(pcall(function() for i = 1, 20 do all[i] = blit.buffer.new("f64", 1000000) end end)) end)').replace("~/config/", ""),
        "on ; true ; false\tinit.lua:1: blit.buffer.new: there is no room for it in script.memory_mb (32 MB)",
    )
    t.check("a wrong type", 'a type is wanted: "f64"' in lua(t, 'blit.buffer.new("f16", 1)'), True)


PLOT = "luawait;frame;tablewait;frame;tabledump:plot"
BIG = "1400x900"  # (a plot needs the room)


def plotted(got):
    return re.sub(r" \| last mark at [^|;]*(?= ;|$)", "", got)


def test_plot(t):
    fresh(t, 'blit.on("VimEnter", function() local b = blit.buffer.new("f32", 1000000) for i = 1, 1000000, 1000 do b[i] = i % 7 end KEEP = b local before = blit.memory().buffers T = blit.plot(b, {title = "samples"}) print(blit.memory().buffers - before) end)')
    got = run(t, PLOT + ";lua:print(blit.memory().buffers)", BIG)
    # (How many marks they come to is the machine's fonts': as many as the plot is wide.)
    t.check("a million samples plotted from the buffer's own memory: no copy when plotted, none once drawn", re.sub(r"marks \d+", "marks N", plotted(got)), "0 ; plot line | x row 0..1.2M | y value -1..7 | in place | points 1000000 marks N | cursor row 1 · value 1 ; 4000000")
    t.check("the tab's name", "samples" in run(t, "luawait;frame;tablewait;dump"), True)
    got = run(t, PLOT + ";lua:KEEP[1] = 5;lua:print(blit.memory().buffers, KEEP[1]);lua:blit.plot(KEEP, {doc = T});frame;tablewait;frame;tabledump:plot;lua:collectgarbage() print(blit.memory().buffers)", BIG)
    t.check("written while it is plotted: the plot keeps what it had, until it is drawn again in the same tab", [w in got for w in ("cursor row 1 · value 1 ", "8000000\t5.0", "cursor row 1 · value 5 ")], [True] * 3)
    t.check("...and what nobody reads is let go", got.split(" ; ")[-1], "4000000")
    fresh(t, 'blit.on("VimEnter", function() blit.plot({{"a", blit.buffer.new("i16", {3, 1, 2})}, {"b", blit.buffer.new("f64", {1, 2})}, x = {start = 10, step = 0.5, name = "s"}, title = "two"}) end)')
    t.check("several, along even places, one of them shorter", plotted(run(t, PLOT, BIG)), "plot line | x s 9.8..11.2 | y a b 0.5..3.5 | in place | points 5 marks 5 | cursor row 1 · s 10 · a 3")
    fresh(t, 'blit.on("VimEnter", function() blit.plot(blit.buffer.new("i16", {3, 1, 2, 5}), {x = blit.buffer.new("f64", {1, 2})}) end)')
    t.check("fewer places than numbers", "in place" in run(t, PLOT, BIG), True)
    t.check("before the window is there", "blit.plot: not before the window is there" in lua(t, 'blit.plot(blit.buffer.new("f64", 1))'), True)
    t.check("no buffer", "blit.plot: value is a table, and a buffer is wanted" in lua(t, 'blit.on("VimEnter", function() blit.plot({{"value", {1, 2}}}) end)'), True)


# ---------------------------------------------------------------- pipes


def test_pipe(t):
    t.check(
        "functions and programs, one after another; a step that gives nothing changes nothing",
        lua(t, 'print((blit.pipe("b\\na\\nb\\n", {"sort", "-u"}, function(s) return s:upper() end, function() end):gsub("\\n", "/"))) print(blit.pipe(2, function(v) return v + 1 end, function(v) return {v} end)[1])'),
        "A/B/ ; 3",
    )
    t.check(
        "a pipe by name: its steps by their order; what one tells the next; one that ends it",
        lua(t, 'local P = blit.pipe P.add("p", function(v, c) c.n = (c.n or 0) + 1 return v .. "2" end, {order = 5, name = "two"}) P.add("p", function(v) return v .. "1" end) local id = P.add("p", function(v, c) c.stop = true return v .. "3" .. c.n end, {order = 9}) P.add("p", {"cat"}, {order = 10}) print(P.run("p", "x")) print(#P.list("p"), P.list("p")[2].name, P.list()[4].name) print(P.remove(id), P.remove(id)) print(P.run("p", "x"), P.run("none", 7), P("y", "p"))'),
        "x1231 ; 4\ttwo\tcat ; true\tfalse ; x12\t7\ty12",
    )
    t.check("a buffer goes to a program as its bytes", lua(t, 'print(#blit.pipe(blit.buffer.new("i16", 5), {"cat"}))'), "10")
    got = lua(t, 'print(pcall(blit.pipe, "x", {"no-such-program-here"})) print(pcall(blit.pipe, "x", {"sh", "-c", "echo it broke >&2; exit 3"})) print(pcall(blit.pipe, "x", 5)) print(pcall(blit.pipe, {}, {"cat"}))').split(" ; ")
    t.check("a program that is not there is named, one that fails says why", ["no-such-program-here" in got[0] and got[0].startswith("false"), got[1], "step 1 is a number" in got[2], got[3]], [True, "false\tblit.pipe: sh: it broke", True, "false\tblit.pipe: cat reads text, and was given a table"])
    t.check("in a task a program is waited for, and others go on", lua(t, 'blit.async(function() print(blit.trim(blit.pipe("x", {"sh", "-c", "sleep 0.3; cat"}))) end) print("meanwhile")'), "meanwhile ; x")


def read(t, rel):
    with open(t.path(rel)) as f:
        return f.read()


def test_save(t):
    fresh(t, 'blit.pipe.add("save", function(s, c) print(c.filetype, (c.file:match("[^/]*$")), c.buf == blit.buf()) return s:gsub("[ \\t]+\\n", "\\n") .. "" end) blit.pipe.add("save", {"tr", "a-z", "A-Z"})')
    got = run(t, "text:x  ;save;lsptext;key:cmd+z;lsptext")
    t.check("what is saved goes through the \"save\" pipe", (read(t, "work/a.txt"), got.split(" ; ")[0]), ("X  ONE\nTWO\nTHREE\n", "\ta.txt\ttrue"))
    t.check("a step of its undo", got.split(" ; ")[-2:], ["X  ONE / TWO / THREE / ", "x  one / two / three / "])
    fresh(t, plugin='blit.pipe.add("save", function() error("no") end)')
    got = run(t, "text:x;save;text:y;save;text:z;save;text:w;save;luadump")
    t.check("a step that fails: the text saved as it was; three times, and it is out", (read(t, "work/a.txt"), got.count("the \"save\" pipe: "), "in a row" in got), ("xyzwone\ntwo\nthree\n", 3, True))
    fresh(t, plugin='blit.pipe.add("save", function(s) return s:upper() end) blit.pipe.offer("p", "Offered")')
    run(t, "lua:blit.plugin.unload('demo');text:x;save")
    t.check("a plugin's steps go with it", read(t, "work/a.txt"), "xone\ntwo\nthree\n")


def test_paste(t):
    fresh(t, 'blit.pipe.add("paste", function(s) return (s:gsub("o", "0")) end)')
    t.check("what is pasted goes through the \"paste\" pipe", run(t, "command:Select all;command:Copy;key:cmd+Down;command:Paste;lsptext").split(" ; ")[-1], "one / two / three / 0ne / tw0 / three / ")


def test_offered(t):
    pick = "command:Pipe the selection to\u2026;frame;text:%s;key:Return;luawait;frame"
    offers = 'local P = blit.pipe P.add("sorted", {"sort"}) P.add("sorted", string.upper) P.offer("sorted", "Sorted loud") P.add("len", function(s) local b = blit.buffer.new("f64") for l in s:gmatch("[^\\n]+") do b:push(#l) end return b end) P.offer("len", "Lengths plotted", {to = "plot"}) P.offer("len", "Lengths of lines", {to = "plot"}) P.add("tab", {"wc", "-l"}) P.offer("tab", "Counted", {to = "tab"}) P.add("bad", function() return {} end) P.offer("bad", "Bad one", {to = "tab"}) P.offer("gone", "Gone") P.offer("gone", false) '
    fresh(t, offers)
    got = [run(t, "command:Pipe the selection to\u2026;frame;%sfinddump" % s) for s in ("", "text:Lengths of;frame;")]
    t.check("the pipes offered are in the list, after blit's own", (got[0][:12], got[1]), ("pick [] 12 :", "pick [Lengths of] 1 : >Lengths of lines"))
    t.check("in place of the text", run(t, pick % "Sorted loud" + ";lsptext").split(" ; ")[-1], "ONE / THREE / TWO / ")
    t.check("only the selection", run(t, "key:Down;key:shift+Down;key:shift+Down;" + pick % "Sorted loud" + ";lsptext").split(" ; ")[-1], "one / THREE / TWO / ")
    t.check("a buffer plotted", plotted(run(t, pick % "Lengths" + ";frame;tablewait;frame;tabledump:plot", BIG)), "plot line | x row 0.5..3.5 | y value 2.5..5.5 | in place | points 3 marks 3 | cursor row 1 · value 3")
    t.check("in a tab", run(t, pick % "Counted" + ";dump;lsptext").split(" ; ")[-1].strip(" /"), "3")
    t.check("one that gives no text: said", "Bad one: its last step gave a table, and text or a buffer is wanted" in run(t, pick % "Bad"), True)
