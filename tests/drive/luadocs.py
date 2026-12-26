"""Documents that scripts provide (lua://NAME/..., blit.doc.provide) and
marks worked out for the lines on screen (blit.marks.add), through the real
key and text events: two providers of each, what is asked of them as the
text is scrolled and edited, slow ones and ones that never end, what goes
wrong in one, saving, refreshing, closing and quitting while a save is
under way, and a session that brings a document back.
"""

import os
import re
import shutil
import time

import drive

OFF = "blit.opt.lsp.enabled = false blit.opt.git.enabled = false "

# Two kinds of marks: a sign and a note beside each line with TODO in it, in
# every file, and the length of each word "let" after it, in Rust files only.
TODOS = """blit.marks.add("todos", function(c)
  local out = {}
  for i, text in ipairs(c.lines) do
    if text:find("TODO") then out[#out + 1] = { line = c.first + i - 1, sign = "!", sign_ink = "warning", note = "to do" } end
  end
  return out
end)
"""
TYPES = """blit.marks.add("types", { filetypes = "rust", provide = function(c)
  local out = {}
  for i, text in ipairs(c.lines) do
    local _, stop = text:find("let %w+")
    if stop then out[#out + 1] = { line = c.first + i - 1, col = stop + 1, inline = ": u8", inline_ink = "muted" } end
  end
  return out
end })
"""

# Two providers of documents: memos kept in a folder, to edit and save, and
# a report made by a program that takes its time, for reading.
MEMO = """blit.doc.provide("memo", {
  filetype = "markdown",
  load = function(c) return blit.fs.read("memos/" .. c.path) or "" end,
  save = function(c)
    local ok, why = blit.fs.write("memos/" .. c.path, c.text)
    return ok, why
  end,
})
"""
REPORT = """made = 0
blit.doc.provide("report", {
  load = function(c)
    made = made + 1
    local r = blit.async.system({ "sh", "-c", "echo " .. c.path })
    return { lines = { "report " .. made, blit.trim(r.stdout), "the end" }, name = "Report of " .. c.path, filetype = "python" }
  end,
})
"""


def fresh(t, lua="", plugin=None, files=None):
    for d in ("config", "data", "work", "state"):
        shutil.rmtree(t.path(d), ignore_errors=True)
        os.makedirs(t.path(d))
    t.write("work/a.txt", "one\nTODO two\nthree\n")
    t.write("work/memos/first.md", "# First\n\nhello\n")
    for name, text in (files or {}).items():
        t.write("work/" + name, text)
    t.write("config/init.lua", OFF + lua)
    t.env["XDG_DATA_HOME"] = t.path("data")
    t.env["BLIT_INIT"] = t.path("config", "init.lua")
    if plugin is not None:
        t.write("data/blit/plugins/demo/plugin/demo.lua", plugin)


def keep(t, out):
    out = [l for l in out if not l.startswith(("stack traceback:", "\t", "guard", "blit: No language server for ", "blit: Unloaded "))]
    return " ; ".join(re.sub(r"^blit: ", "", l).replace(t.dir, "~") for l in out)


def run(t, script, file="a.txt", size="1000x600"):
    return keep(t, t.once("frame;" + script, t.path("work", file), size=size, cwd=t.path("work")))


def asked(said):
    """(lines, runs) of a marksdump: how many the providers were asked about."""
    m = re.search(r"asked (\d+) lines in (\d+) runs", said)
    return (int(m[1]), int(m[2])) if m else (-1, -1)


def marks(said):
    """A marksdump without what was asked."""
    return re.sub(r" \| shown.*", "", said)


# ---------------------------------------------------------------- marks


def test_marks_of_two_providers(t):
    fresh(t, TODOS + TYPES, files={"m.rs": "fn main() {\n    let a = 1; // TODO\n    let bee = 2;\n}\n"})
    t.check("a sign and a note in every file", marks(run(t, "luawait;frame;marksdump")), "marks 2:[sign][note to do]")
    got = run(t, "luawait;frame;marksdump;signdump", "m.rs")
    t.check("text between characters in Rust files, beside the other's", got.split(" | ")[0], "marks 2:[sign][note to do] 2:[: u8 at 10] 3:[: u8 at 12]")
    t.check("the signs are in the gutter", got.split(" ; ")[-1].split(":")[0], "signs 2")
    got = run(t, "luawait;frame;rowsdump:4", "m.rs")
    t.check("drawn: the text after its character, the note after the line", ("let bee: u8 = 2;" in got, "// TODO   to do" in got), (True, True))


def test_marks_fixed_and_inline(t):
    fresh(t, 'local ns = blit.ns("x") blit.defer(1, function() blit.mark(0, ns, 1, 2, 0, { inline = "<>", inline_ink = "accent" }) blit.mark(0, ns, 3, 1, 3) end)\n')
    got = run(t, "luawait;vim:G;frame;marksdump;rowsdump:3")
    t.check("blit.mark puts text between characters too", ("1:[<> at 2]" in got, "o<>ne" in got), (True, True))
    got = run(t, 'luawait;vim:G;lua:blit.clear_marks(0, blit.ns("x"));frame;rowsdump:1')
    t.check("and it goes with its marks", "one" in got and "<>" not in got, True)


def test_marks_only_on_screen(t):
    big = "".join("line %d%s\n" % (i, " TODO" if i % 10 == 0 else "") for i in range(1, 100001))
    fresh(t, TODOS, files={"big.txt": big})
    b = t.blit(t.path("work", "big.txt"), size="1000x600", cwd=t.path("work"))
    b("frame;luawait;frame")
    first = b.last("marksdump")
    shown = int(re.search(r"shown 1-(\d+)", first)[1])
    t.check("the lines on screen are what it is asked about", (10 < shown < 80, asked(first)[0] == shown), (True, True))
    b("vim:50000G;settle;frame;luawait;frame")
    there = b.last("marksdump")
    t.check("far down, those there", (" 50000:[sign][note to do]" in there, asked(there)[0] < 400), (True, True))
    before = asked(there)
    b("frame;luawait;frame;frame;luawait")
    t.check("nothing is asked again while nothing changes", asked(b.last("marksdump")), before)
    b("vim:xO<Esc>;frame;luawait;frame")
    after = b.last("marksdump")
    t.check("an edit: the marks below move with their lines, and only the lines it changed are asked about", (" 50001:[sign]" in after, asked(after)[0] - before[0] <= 4), (True, True))
    b('lua:blit.marks.refresh("todos");frame;luawait;frame')
    t.check("refreshed: those on screen again", asked(b.last("marksdump"))[0] - asked(after)[0], shown_now(b.last("marksdump")))
    b.close()


def shown_now(said):
    return sum(int(b) - int(a) + 1 for a, b in re.findall(r"(\d+)-(\d+)", said.split("shown")[1].split("|")[0]))


def test_marks_that_look_at_the_whole(t):
    fresh(t, 'runs = 0\nblit.marks.add("count", { whole = true, settle = 40, provide = function(c) runs = runs + 1 return { { line = 1, note = #blit.lines(c.buf, 1, -1) .. " lines" } } end })\n')
    got = run(t, "luawait;frame;marksdump;vim:Gonew<Esc>;frame;wait:200;frame;luawait;frame;marksdump;lua:print(runs)")
    parts = got.split(" ; ")
    t.check("one that looks at the whole file is asked again after an edit anywhere", [marks(p) for p in parts], ["marks 1:[note 3 lines]", "marks 1:[note 4 lines]", "2"])


def quickest(b, script, times=5):
    """The seconds the quickest of a few runs of the script took: a machine
    busy with other tests slows some of them, not all."""
    took = []
    for _ in range(times):
        t0 = time.monotonic()
        b(script)
        took.append(time.monotonic() - t0)
    return min(took)


NEVER = 'blit.marks.add("never", function(c) while true do end end)\n'


def test_a_provider_that_never_ends(t):
    fresh(t, "blit.opt.script.timeout_ms = 300 " + NEVER + TODOS)
    b = t.blit(t.path("work", "a.txt"), size="1000x600", cwd=t.path("work"))
    b("frame")
    t.check("a frame does not wait for it", quickest(b, "frame") < 0.1, True)
    early = b("wait:120;frame")  # (on a busy machine its first stop is said here already)
    t.check("the other's marks are there meanwhile", marks(b.last("marksdump")), "marks 2:[sign][note to do]")
    said = keep(t, early + b("wait:900;frame;vim:ihello<Esc>;frame;wait:900;frame;vim:ihello<Esc>;frame;wait:900;frame;marksdump"))
    t.check("it is stopped for running too long, and turned off after three", (said.count("ran for longer than script.timeout_ms"), "turned off" in said), (3, True))
    b.close()


def test_a_provider_that_waits(t):
    fresh(t, 'blit.marks.add("slow", function(c) while not go do blit.async.sleep(20) end return { { line = c.first, note = "came" } } end)\nblit.marks.add("dead", function(c) blit.async.sleep(600000) end)\n')
    got = run(t, "marksdump;lua:go = true;wait:300;frame;marksdump")
    t.check("one that waits holds nothing up; its marks come when it has them", [marks(p) for p in got.split(" ; ")], ["marks", "marks 1:[note came]"])


def test_marks_that_go_wrong(t):
    fresh(t, 'blit.marks.add("bad", function(c) error("no luck") end)\n')
    got = run(t, "luawait;frame;" + 'lua:blit.marks.refresh();frame;luawait;frame;' * 2 + "marksdump")
    t.check("an error is said, and three in a row turn it off", (got.count("no luck") >= 3, "turned off" in got), (True, True))
    fresh(t, 'blit.marks.add("odd", function(c) return { { line = 1, kind = "nonsense" } } end)\n')
    t.check("a kind there is not", 'unknown kind "nonsense"' in run(t, "wait:200;frame"), True)
    fresh(t, 'blit.marks.add("block", function(c) blit.system({ "sleep", "5" }) end)\n')
    t.check("it may not hold blit up with a program", "blit.async.system(argv) waits without" in run(t, "wait:200;frame"), True)
    fresh(t, 'print(pcall(blit.marks.add, "x"))\n')
    t.check("no function", "what gives them is a function" in run(t, ""), True)


def test_marks_go_with_their_plugin(t):
    fresh(t, plugin=TODOS)
    got = run(t, "luawait;frame;marksdump;text::PlugUnload demo;key:Return;frame;marksdump;text::PlugReload demo;key:Return;frame;luawait;frame;marksdump")
    t.check("unloaded, its marks are gone; loaded again, they are back", [marks(p) for p in got.split(" ; ") if p.startswith("marks")], ["marks 2:[sign][note to do]", "marks", "marks 2:[sign][note to do]"])
    fresh(t, TODOS)
    got = run(t, 'luawait;frame;lua:print(blit.marks.remove("todos"), blit.marks.remove("todos"));frame;marksdump')
    t.check("removed by its id", [marks(p) for p in got.split(" ; ")], ["true\tfalse", "marks"])


def test_a_long_file_at_full_speed(t):
    # 100,000 lines scrolled, a screen a frame, with no provider, with two,
    # and with one that never ends: what a frame costs stays what it was.
    big = "".join("let value%d = %d; // %s\n" % (i, i, "TODO" if i % 7 == 0 else "fine") for i in range(1, 100001))
    cost = {}
    for name, lua in (("none", ""), ("two", TODOS + TYPES), ("never", "blit.opt.script.timeout_ms = 60000 " + NEVER)):
        fresh(t, lua, files={"big.rs": big})
        b = t.blit(t.path("work", "big.rs"), size="1000x600", cwd=t.path("work"))
        b("frame;luawait:50;frame")
        took = []
        for at in range(1000, 100000, 1500):
            # (The main thread's CPU time, both taken in one script: on the
            # clock it also waits for the colours' thread and for whatever
            # else the machine runs, and between two scripts blit's own loop
            # goes on giving the providers their turns.)
            was, now = [float(l.split()[1]) for l in b("cputime;line:%d;frame;cputime" % at) if l.startswith("cputime ")]
            took.append(now - was)
        # (The least: what a provider costs, it costs every time.)
        cost[name] = min(took)
        b.close()
    # (Three slices of 3 ms at most: one after each of the two verbs, and one
    # for the lines that just came on show.)
    said = " ".join("%s %.1f" % (k, v) for k, v in cost.items())
    t.check("a frame costs what it did, and what providers get of it: " + ("within bounds" if max(cost.values()) - cost["none"] <= 12 else said + " ms"), max(cost.values()) - cost["none"] <= 12, True)


# ---------------------------------------------------------------- documents


def test_documents_of_two_providers(t):
    fresh(t, MEMO + REPORT)
    got = run(t, "text::e lua://memo/first.md;key:Return;luawait;frame;scriptdocs;vimdump;tabsdump")
    t.check("opened by its address, with its text, name and language", got, "docs | lua://memo/first.md first.md here markdown ; NORMAL |  | 1:1 | # First ; a.txt | first.md")
    got = run(t, 'lua:blit.open("lua://report/hello");frame;luawait;frame;scriptdocs;lua:print(blit.text(0), blit.info(0).path, blit.doc.address(0), blit.info(0).readonly)')
    t.check(
        "one that waits for a program, for reading",
        got,
        "docs | lua://report/hello Report of hello here read-only python ; report 1\nhello\nthe end\tlua://report/hello\tlua://report/hello\ttrue".replace("\n", " ; "),
    )
    got = run(t, "text::e lua://memo/first.md;key:Return;luawait;text::e a.txt;key:Return;text::e lua://memo/first.md;key:Return;luawait;scriptdocs;tabsdump")
    t.check("opened again: the tab it has", got.split(" ; ")[-1].count("first.md"), 1)
    t.check("an address that is none", "lua://" in run(t, "text::e lua://;key:Return"), True)


def test_saving(t):
    fresh(t, MEMO)
    got = run(t, "text::e lua://memo/first.md;key:Return;luawait;vim:Gonew line<Esc>;scriptdocs;text::w;key:Return;luawait;frame;scriptdocs")
    t.check("changed, then saved by its provider", got, "docs | lua://memo/first.md first.md here changed markdown ; docs | lua://memo/first.md first.md here markdown")
    t.check("what it was given", open(t.path("work", "memos", "first.md")).read(), "# First\n\nhello\nnew line\n")
    fresh(t, MEMO + 'blit.on("BufWritePre", function(e) print("before", e.file) end) blit.on("BufWritePost", function(e) print("after", e.file) end)\n')
    got = run(t, "text::e lua://memo/new.md;key:Return;luawait;text:ix;key:Escape;key:cmd+S;luawait;frame")
    t.check("the events of a save, and Cmd+S", got, "before\tlua://memo/new.md ; after\tlua://memo/new.md")
    fresh(t, 'blit.doc.provide("no", { load = function() return "x" end, save = function() return nil, "the server said no" end })\n')
    got = run(t, "text::e lua://no/a;key:Return;luawait;vim:ihi<Esc>;text::w;key:Return;luawait;frame;scriptdocs")
    t.check("a save that fails says why, and it stays changed", ("a was not saved: the server said no" in got, got.endswith("here changed -") or "here changed" in got), (True, True))
    fresh(t, 'blit.doc.provide("ro", function() return "x" end)\n')
    got = run(t, "text::e lua://ro/a;key:Return;luawait;vim:ihi<Esc>;scriptdocs")
    t.check("with no save it is for reading", ("read-only" in got, "changed" in got), (True, False))


def test_saving_as_a_file(t):
    fresh(t, MEMO)
    got = run(t, "text::e lua://memo/first.md;key:Return;luawait;vim:Gonew line<Esc>;text::w copy.md;key:Return;luawait;frame;scriptdocs;tabsdump;lua:print(blit.info(0).path)")
    t.check("saved under a file's name, it is that file", got, "docs ; a.txt | copy.md ; ~/work/copy.md")
    t.check("with its text", open(t.path("work", "copy.md")).read(), "# First\n\nhello\nnew line\n")
    t.check("the script's is as it was", open(t.path("work", "memos", "first.md")).read(), "# First\n\nhello\n")


SLOW = """blit.doc.provide("slow", {
  load = function(c) return "text" end,
  save = function(c) blit.async.sleep(300) print("saved", c.text) end,
})
"""


def test_closing_while_it_saves(t):
    fresh(t, SLOW)
    got = run(t, "text::e lua://slow/a;key:Return;luawait;vim:ix<Esc>;text::w;key:Return;frame;scriptdocs;text::q;key:Return;finddump;luawait;wait:100;frame;scriptdocs;tabsdump")
    parts = got.split(" ; ")
    t.check("closed while it saves: it waits, and closes once saved", ("saving" in parts[0], "Close without waiting" in parts[1], parts[2:]), (True, True, ["saved\txtext", "docs", "a.txt"]))
    got = run(t, "text::e lua://slow/a;key:Return;luawait;vim:ix<Esc>;text::w;key:Return;frame;text::q;key:Return;key:Return;frame;tabsdump;alive")
    t.check("or closes at once, asked to", got.split(" ; ")[0], "a.txt")
    got = run(t, "text::e lua://slow/a;key:Return;luawait;vim:ix<Esc>;text::wq;key:Return;frame;luawait;wait:100;frame;tabsdump")
    t.check(":wq waits for it too", got, "saved\txtext ; a.txt")


def test_quitting_while_it_saves(t):
    fresh(t, SLOW)
    got = run(t, "text::e lua://slow/a;key:Return;luawait;vim:ix<Esc>;text::w;key:Return;frame;quit;finddump;alive;luawait;wait:100;alive")
    parts = got.split(" ; ")
    t.check("quitting waits for the save", ("Quit without waiting" in parts[0], parts[1:]), (True, ["running", "saved\txtext", "quitting"]))
    got = run(t, "text::e lua://slow/a;key:Return;luawait;vim:ix<Esc>;text::w;key:Return;frame;quit;key:Escape;frame;luawait;wait:100;alive")
    t.check("Esc: it does not quit", got, "saved\txtext ; running")
    got = run(t, "answer:save;text::e lua://slow/a;key:Return;luawait;vim:ix<Esc>;quit;luawait;wait:200;alive")
    t.check("quitting with changes: asked, saved, then it quits", got, "saved\txtext ; quitting")


COUNT = """n = 0
blit.doc.provide("count", {
  load = function(c) return { "one", "two", "three", "count 0" } end,
  refresh = function(c) n = n + 1 return { "zero", "one", "two", "three", "count " .. n } end,
  save = function() end,
})
"""


def test_refreshing(t):
    fresh(t, COUNT)
    got = run(t, "text::e lua://count/a;key:Return;luawait;vim:jj;vimdump;lua:print(blit.doc.refresh());luawait;frame;vimdump;lua:print(blit.text(0))")
    t.check("refreshed: only what changed, the cursor on the line it was on", got, "NORMAL |  | 3:1 | three ; true ; NORMAL |  | 4:1 | three ; zero ; one ; two ; three ; count 1")
    got = run(t, "text::e lua://count/a;key:Return;luawait;vim:xmine<Esc>;command:Refresh the document a script provides;luawait;frame;scriptdocs;text::e!;key:Return;luawait;frame;scriptdocs;lua:print(blit.text(0))")
    t.check("never over changes that are not saved, but with :e!", ("was not refreshed: it has changes that are not saved" in got, "here changed" in got, got.endswith("zero ; one ; two ; three ; count 2")), (True, True, True))
    t.check("the command where it is no such document", "is not a document that a script provides" in run(t, "command:Refresh the document a script provides"), True)


def test_providers_that_come_and_go(t):
    fresh(t, 'blit.command("Give", function() blit.doc.provide("late", { load = function(c) return "here now" end, save = function() end }) end)\nblit.command("Take", function() blit.doc.unprovide("late") end)\n')
    got = run(t, "text::e lua://late/a;key:Return;luawait;frame;vimdump;scriptdocs;text::Give;key:Return;frame;luawait;frame;vimdump;vim:x;text::Take;key:Return;frame;text::w;key:Return;luawait;frame;scriptdocs")
    t.check(
        "none yet: its tab says so, and it is loaded once there is one; none any more: the text stays, and is not saved",
        ("Nothing provides lua://late/a yet" in got, "waiting read-only" in got, "| here now" in got, "nothing provides lua://late/ now" in got, got.endswith("here changed -") or "here changed" in got),
        (True, True, True, True, True),
    )
    fresh(t, 'blit.doc.provide("bad", function(c) error("cannot reach it") end)\nblit.doc.provide("none", function(c) return nil, "no such page" end)\n')
    got = run(t, "text::e lua://bad/a;key:Return;luawait;frame;vimdump;text::e lua://none/a;key:Return;luawait;frame;vimdump")
    t.check("a load that fails: its tab says why", ("could not be loaded" in got and "cannot reach it" in got, "lua://none/a could not be loaded: no such page" in got), (True, True))
    fresh(t, 'blit.opt.script.timeout_ms = 200 blit.doc.provide("never", function(c) while true do end end)\n')
    b = t.blit(t.path("work", "a.txt"), size="1000x600", cwd=t.path("work"))
    # (The main thread's CPU time: on the clock it is also what else the
    # machine runs. Held up, it is all the 200 ms that the load may run for.)
    was, now = [float(l.split()[1]) for l in b("frame;cputime;text::e lua://never/a;key:Return;frame;step:16;frame;key:cmd+shift+[;frame;cputime") if l.startswith("cputime ")]
    t.check("a load that never ends holds nothing up", "at once" if now - was < 200 else "%.0f ms" % (now - was), "at once")
    got = keep(t, b("wait:1500;frame;scriptdocs"))
    t.check("and is stopped", ("script.timeout_ms" in got, "waiting" in got), (True, True))
    b.close()


def test_a_session_brings_it_back(t):
    lua = 'blit.opt.editor.restore = true ' + MEMO
    fresh(t, lua, files={"memos/long.md": "".join("line %d\n" % i for i in range(1, 301))})
    env = {"XDG_STATE_HOME": t.path("state"), "HOME": t.path("state")}
    b = t.blit(t.path("work"), size="1000x600", cwd=t.path("work"), env=env)
    b("frame;open:%s;text::e lua://memo/long.md;key:Return;luawait;frame;vim:200G;settle;frame" % t.path("work", "a.txt"))
    kept = b("sessiondump")
    t.check("its address is in the session", any("lua://memo/long.md" in l for l in kept), True)
    b("quit")
    b.close()
    b = t.blit(t.path("work"), size="1000x600", cwd=t.path("work"), env=env)
    got = keep(t, b("frame;luawait;frame;settle;scriptdocs;vimdump"))
    t.check("and the next blit opens it, where it was", got, "docs | lua://memo/long.md long.md here markdown ; NORMAL |  | 200:1 | line 200")
    b.close()


def test_unsaved_changes_kept_through_a_crash(t):
    lua = "blit.opt.editor.restore = true " + MEMO
    fresh(t, lua)
    env = {"XDG_STATE_HOME": t.path("state"), "HOME": t.path("state"), "BLIT_SNAPSHOT_MS": "50"}
    b = t.blit(t.path("work"), size="1000x600", cwd=t.path("work"), env=env)
    b("frame;text::e lua://memo/first.md;key:Return;luawait;vim:Gomine<Esc>;frame;wait:600")
    b.proc.kill()
    b.proc.wait()
    b = t.blit(t.path("work"), size="1000x600", cwd=t.path("work"), env=env)
    got = keep(t, b("frame;luawait;frame;settle;scriptdocs;lua:print(blit.text(0))"))
    t.check("what was typed and not saved is there again, on the script's text", ("lua://memo/first.md first.md here changed" in got, "hello ; mine" in got), (True, True))
    b.close()
