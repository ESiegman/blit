"""What a plugin shows and fills in: a picker with a preview of the row
chosen (blit.ui.select's preview), plots in a panel's rows, snippets whose
body and stops Lua works out (blit.snippet's fill); and the sample plugin
that has all three (examples/plugins/modules).
"""

import os
import re
import shutil

OFF = "blit.opt.lsp.enabled = false blit.opt.git.enabled = false blit.opt.editor.modal = false "
WIDE, NARROW = "2800x1000", "1400x800"  # (as in finding.py: a box with the preview beside the rows, and one with it under them)
REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def fresh(t, lua="", file="a.txt", text="one\ntwo\nthree\n"):
    for d in ("config", "data", "work"):
        shutil.rmtree(t.path(d), ignore_errors=True)
        os.makedirs(t.path(d))
    t.file = file
    t.write("work/" + file, text)
    t.write("config/init.lua", OFF + lua)
    t.env.update({"BLIT_FRAME_ROOM": "0", "XDG_DATA_HOME": t.path("data"), "BLIT_INIT": t.path("config", "init.lua")})


def run(t, script, size=WIDE):
    out = t.once("frame;" + script, t.path("work", t.file), size=size, cwd=t.path("work"))
    keep = [l for l in out if not l.startswith(("stack traceback:", "\t", "guard", "blit: No language server for ", "blit: Unloaded "))]
    return " ; ".join(re.sub(r"^blit: ", "", l).replace(t.dir, "~").replace(t.dir.lstrip("/"), "~") for l in keep)


# ---------------------------------------------------------------- a picker's preview


PICK = """
local items = { { n = "apple", f = "%s" }, { n = "banana", t = { "a yellow", "fruit" } }, { n = "cherry" }, { n = "damson", t = 5 }, { n = "elder" } }
blit.command("Pick", function()
  blit.ui.select(items, { prompt = "Fruit", format = function(x) return x.n end, preview = function(x, i, done)
    ASKED = (ASKED or "") .. i
    if x.f then return { file = x.f, line = 2 } end
    if x.n == "elder" then LATER = done return end
    return x.t
  end }, function(x) print(x and x.n or "nothing", ASKED) end)
end)
"""


def test_preview(t):
    fresh(t, PICK % "a.txt")
    got = run(t, "lua:blit.cmd('Pick');findpreview;key:Down;findpreview;key:Down;findpreview;key:Down;findpreview;key:Return").split(" ; ")
    got = [re.sub(r"^beside \d+/\d+ ", "", g) for g in got]
    t.check("a file from a line, a list of lines, nothing, and what is no preview", got, [
        "~/work/a.txt:2 plain: 1 one | >2 two | 3 three",
        "(text) plain: 1 a yellow | 2 fruit",
        "nothing",
        "(The preview is a number: text, a list of lines or a table is wanted)",
        "damson\t1234",
    ])
    t.check("beside the rows where there is room, under them where there is not", [run(t, "lua:blit.cmd('Pick');findpreview", s).split(" ")[0] for s in (WIDE, NARROW)], ["beside", "under"])
    fresh(t, PICK % "a.txt" + "blit.opt.search.preview = false")
    t.check("no preview where previews are turned off", run(t, "lua:blit.cmd('Pick');findpreview"), "no preview")
    fresh(t, PICK % "gone.txt")
    t.check("a file that is not there says so", run(t, "lua:blit.cmd('Pick');findpreview").split("txt")[1], ":2 (Not read: No such file or directory)")


def test_preview_later(t):
    fresh(t, PICK % "a.txt")
    end = "lua:blit.cmd('Pick');" + "key:Down;" * 4 + "findpreview;"
    t.check("given later (done): shown when it comes", re.sub(r"beside \S+ ", "", run(t, end + "lua:LATER('came late');findpreview")), "nothing ; (text) plain: 1 came late")
    t.check("...and dropped when another row has been chosen since", re.sub(r"beside \S+ ", "", run(t, end + "key:Up;lua:LATER('came late');findpreview")), "nothing ; (The preview is a number: text, a list of lines or a table is wanted)")
    t.check("...or the picker has shut", run(t, end + "key:Escape;lua:LATER('came late');finddump").split(" ; ")[1:], ["nothing\t12345", "closed"])


def test_preview_typed(t):
    fresh(t, PICK % "a.txt")
    t.check("typing asks for the row it puts first, once", re.sub(r"beside \S+ ", "", run(t, "lua:blit.cmd('Pick');text:ban;findpreview;findpreview;text:zz;findpreview;key:Escape")), "(text) plain: 1 a yellow | 2 fruit ; (text) plain: 1 a yellow | 2 fruit ; nothing ; nothing\t12")
    fresh(t, 'blit.command("P", function() blit.ui.select({"x", "y"}, { preview = function(x) return { text = "int main() { return 0; }", filetype = "cpp" } end }, print) end)')
    got = run(t, "lua:blit.cmd('P');findpreview")
    t.check("text in a language is coloured (where its grammar is installed)", re.sub(r" (coloured|plain):", ":", re.sub(r"beside \S+ ", "", got)), "(text): 1 int main() { return 0; }")


def test_preview_fails(t):
    fresh(t, 'blit.command("P", function() blit.ui.select({"x", "y"}, { preview = function(x) N = (N or 0) + 1 error("oh " .. x) end }, function(x) print(x, N) end) end)')
    got = run(t, "lua:blit.cmd('P');findpreview;key:Down;findpreview;key:Return").split(" ; ")
    t.check("one that fails says so, is not called again, and the picker goes on", ["oh x" in got[0], "The preview's function failed" in got[1], got[-1]], [True, True, "y\t1"])
    fresh(t, 'blit.ui.select({"x"}, { preview = 5 }, print)')
    t.check("a preview that is no function", run(t, ""), "init.lua:1: blit.ui.select: preview is a function")
    fresh(t, 'blit.command("P", function() blit.ui.select({"x"}, { preview = function(x) while true do end end }, print) end)')
    t.check("one that never ends is stopped, in the time a key's handler has", "script.input_timeout_ms" in run(t, "lua:blit.cmd('P');findpreview"), True)


# ---------------------------------------------------------------- plots in a panel


PLOTS = """
local b = blit.buffer.new("f64", { 1, 4, 2, 8 })
blit.panel.add("p", { title = "P", side = "%s", rows = {
  "first", { text = "Load", detail = "now", plot = b, height = 6 },
  { plot = { { "a", b }, { "b", blit.buffer.new("u8", { 1, 2 }) }, x = { start = 0, step = 0.5, name = "s" }, title = "two" } },
  { plot = b, height = 5 }, { text = "wrong", plot = { 1, 2 } }, "last" },
  open = function(r, i) print("open " .. i) if r.plot then blit.plot(r.plot) end end })
blit.on("VimEnter", function() blit.panel.show("p", { focus = true }) end)
"""
SAID = ("P] | >first | Load (now)[plot: value, 4 points, 6 lines] | two[plot: a, b over s, 4 points, 8 lines] | [plot: value, 4 points, 5 lines]"
        " | wrong[no plot: its plot: series 1 is a number, and a buffer is wanted (blit.buffer.new(\"f64\", {numbers}))] | last")


def test_plots(t):
    for side in ("left", "right"):
        fresh(t, PLOTS % side)
        got = run(t, "settle;paneldump:p;key:End;key:Up;key:Up;key:Return;settle;tabledump:plot")
        t.check(side + ": what each row plots", got.split(" ; ")[0], "p %s shown [%s" % (side, SAID))
        t.check(side + ": a row that is only a plot is chosen and opened, and what it plots is what blit.plot takes", got.split(" ; ")[1:2] + [w in got for w in ("plot line", "points 4")], ["open 4", True, True])


def test_plot_small(t):
    fresh(t, 'blit.panel.add("t", { title = "T", rows = { { plot = blit.buffer.new("f64", 5), height = 3 } } }) blit.on("VimEnter", function() blit.panel.show("t") end)')
    t.check("a place too small for one says so", run(t, "settle;paneldump:t", "500x600"), "t left shown [T] | >[plot: value, 5 points, 3 lines: too small to plot in]")


def test_plots_drawn(t):
    """(The pictures themselves: the panel with a plot and without are not the same pixels, and the plot follows its numbers.)"""
    shots = []
    for i, tail in enumerate(("", "b[1] = 9 blit.panel.refresh('q')")):
        fresh(t, 'b = blit.buffer.new("f64", { 1, 4, 2, 8 }) blit.panel.add("q", { title = "Q", render = function() return { { plot = b } } end }) blit.on("VimEnter", function() blit.panel.show("q") end)')
        shot = t.path("q%d.bmp" % i)
        run(t, "settle;" + ("lua:%s;settle;" % tail if tail else "") + "shotnow:" + shot, "1400x900")
        with open(shot, "rb") as f:
            shots.append(f.read())
    t.check("a refresh draws the plot of what the buffer has now", shots[0] == shots[1], False)
    fresh(t, 'blit.panel.add("q", { title = "Q", rows = { { plot = blit.buffer.new("f64", 5) } } }) blit.on("VimEnter", function() blit.panel.show("q") end)')
    t.check("a panel taken away takes its plots with it", run(t, "settle;lua:blit.panel.remove('q');settle;paneldump:q"), "no panel q")


def test_plot_scroll(t):
    fresh(t, 'local r = {} for i = 1, 9 do r[i] = { text = "r" .. i, plot = blit.buffer.new("f64", { 1, i }), height = 10 } end blit.panel.add("s", { title = "S", rows = r, open = function(_, i) print("open " .. i) end }) blit.on("VimEnter", function() blit.panel.show("s", { focus = true }) end)')
    got = run(t, "key:End;key:Return;key:PageUp;key:Return;key:Home;key:PageDown;key:Return", "1400x900").split(" ; ")
    t.check("the page keys go by what fits, tall rows counted whole", [got[0], got[1] < got[0], got[2] > "open 1"], ["open 9", True, True])


# ---------------------------------------------------------------- snippets


SNIP = """
blit.snippet("call", "${1:name}(${2:args})$0;", { fill = {
  [2] = function(c)
    if c.stops[1] == "two" then return "${1:a}, ${2:b}" end
    if c.stops[1] == "none" then return "" end
    if c.stops[1] == "cash" then return c.plain("$x}") end
    if c.stops[1] == "wrong" then return {} end
    if c.stops[1] == "oops" then error("no such call") end
  end } })
blit.snippet("both", "$1 = $2; $2", { fill = { [2] = function(c) return c.stops[1]:upper() end } })
blit.snippet("at", function(c) return c.trigger .. " " .. c.line .. ":" .. c.col .. " " .. c.filetype .. " ${1:x}" end)
blit.snippet("not", function() return nil end)
blit.snippet("end", "<${1:x}>$0", { fill = { [0] = function(c) return "</" .. c.stops[1] .. " ${1:y}>" end } })
"""


def snip(t, script):
    return run(t, script + ";lua:print((blit.text(0):gsub('\\n', '/')))").split(" ; ")


def test_snippets(t):
    fresh(t, SNIP, text="\n")
    tab = ";key:Tab;"
    t.check("a stop filled in from another: stops of its own, gone through, then on", snip(t, "text:call" + tab + "text:two" + tab + "snippetdump;text:x" + tab + "text:y" + tab + "snippetdump;text:!"),
            ["[1:5-1:6] 1:8-1:9 1:9-1:9", "no snippet", "two(x, y)!;/"])
    t.check("one with nothing to go there is passed over", snip(t, "text:call" + tab + "text:none" + tab + "text:!"), ["none()!;/"])
    t.check("one it knows nothing of keeps its placeholder", snip(t, "text:call" + tab + "text:other" + tab + "text:z"), ["other(z);/"])
    t.check("plain text stays plain", snip(t, "text:call" + tab + "text:cash" + tab), ["cash($x});/"])
    t.check("in each of a stop's places", snip(t, "text:both" + tab + "text:ab" + tab + "snippetdump;text:q"), ["1:1-1:3 [1:6-1:8,1:10-1:12] 1:12-1:12", "ab = q; q/"])
    t.check("the last stop's, a snippet of its own", snip(t, "text:end" + tab + "text:b" + tab + "text:c" + tab + "text:."), ["<b></b c>./"])
    got = snip(t, "text:call" + tab + "text:oops" + tab + "text:z")
    t.check("a function that fails says so, and the placeholder stays", ["no such call" in got[0], got[-1]], [True, "oops(z);/"])
    t.check("...or gives what is no text", snip(t, "text:call" + tab + "text:wrong" + tab + "text:z"), ["the snippet call: its function gave a table, and text is wanted", "wrong(z);/"])


def test_snippets_back(t):
    fresh(t, SNIP, text="\n")
    tab, back = ";key:Tab;", ";key:shift+Tab;"
    t.check("back to change what it was made from: made again", snip(t, "text:both" + tab + "text:ab" + tab + "key:shift+Tab;text:cd" + tab + "key:Tab"), ["cd = CD; CD/"])
    t.check("the same again: what was typed in it is kept", snip(t, "text:call" + tab + "text:two" + tab + "text:x" + back + "key:Tab;key:Tab;text:!"), ["two(x, b)!;/"])


def test_snippet_bodies(t):
    fresh(t, SNIP, text="\n")
    tab = ";key:Tab;"
    t.check("a body worked out where it goes in", snip(t, "key:Down;text:at" + tab + "text:!"), ["/at 2:1  !"])
    t.check("a function that gives none: nothing put in", snip(t, "text:not" + tab), ["not/"])
    fresh(t, SNIP + "blit.snippet('ls', function() return 'L$0' end, { lang = 'cpp' }) blit.snippet('ls2', 'M${1:x}', { lang = 'cpp', fill = { [1] = function() return 'N' end } })", file="a.cpp", text="\n")
    t.check("chosen among the completions", snip(t, "text:ls2;key:ctrl+space;settle;key:Return"), ["MN/"])
    t.check("a body's function too", snip(t, "text:l;key:ctrl+space;settle;text:s;key:Return"), ["L/"])
    t.check("from the list of them", snip(t, "lua:blit.run('Insert a snippet');text:ls2;key:Return"), ["MN/"])
    fresh(t, 'blit.snippet("a", "$1", { fill = { x = 1 } })')
    t.check("fill is functions by stop", run(t, ""), "init.lua:1: blit.snippet: fill is a table of functions, by the number of the stop each fills in")
    fresh(t, 'blit.snippet("a", 5 == 5)')
    t.check("a body is text or a function", "init.lua:1: blit.snippet: its body is wanted" in run(t, ""), True)
    fresh(t, 'blit.snippet("a", function() blit.set_lines(0, 1, 1, { "changed" }) return "x" end)', text="\n")
    t.check("one that changes the file itself: not put in over what it did", snip(t, "text:a;key:Tab")[0], "The snippet was not put in: its function changed the file")


# ---------------------------------------------------------------- the sample


def sample(t, file, text="\n"):
    fresh(t, "", file, text)
    shutil.copytree(os.path.join(REPO, "examples/plugins/modules"), t.path("data/blit/plugins/modules"))
    shutil.copytree(os.path.join(REPO, "examples/plugins/modules/tests/design"), t.path("work"), dirs_exist_ok=True)


def test_sample(t):
    sample(t, "new.sv")
    work = "workdir:%s;" % t.path("work")
    got = run(t, work + "lua:blit.cmd('Modules');findpreview;text:uart;findpreview;key:Return;lua:print(blit.info().name, blit.cursor())").split(" ; ")
    t.check("its picker: the source of the module chosen beside the list, and Enter goes there", [re.sub(r"beside \S+ ", "", re.sub(r" (coloured|plain):.*", "", g)) for g in got],
            ["~/work/blinky.v:3", "~/work/uart_tx.vhd:5", "uart_tx.vhd\t5\t1"])
    got = run(t, work + "lua:blit.panel.show('modules', {focus = true});settle;paneldump:modules;key:Return;settle;tabledump:plot")
    t.check("its panel: a plot over the list, opened in a tab with Enter", [w in got for w in ("[plot: ports, parameters over module, 4 points, 9 lines]", "| 1  fifo (8 ports)", "plot line", "points 8")], [True] * 4)
    t.check("its snippet: the ports copied from the module named", snip(t, work + "text:inst;key:Tab;text:top;key:Tab;text:dut;key:Tab;text:c;key:Tab;key:Tab"), ["top dut (/    .clk(c),/    .led(led)/);/"])
    got = run(t, work + "lua:blit.open('blinky.v');key:cmd+Home;text:module extra(input a);endmodule ;key:cmd+S;settle;lua:blit.cmd('Modules');text:extra;finddump")
    t.check("a module written is there once its file is saved", "extra  blinky.v" in got, True)
