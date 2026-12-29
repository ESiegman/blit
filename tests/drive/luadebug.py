"""blit's own scripts debugged in the running window: a breakpoint in a
plugin stops it while the window goes on (typing, saving, the Debug tab),
its time limit stands still, and its lines are stepped, its variables read
and set. Then the tab that lists the events the scripts are told of, with
the functions that ran for each. No debugger is needed: it is blit's own.
"""

import os
import re

import drive

HELP = "Enter: the function · h: hide what ran nothing, or show it · p: pause · c: clear"
NOTHING = "Nothing yet: what happens in the window from here on is written here, with the scripts' functions that ran for it"
OFF = "blit.opt.lsp.enabled = false blit.opt.git.enabled = false blit.opt.editor.modal = false "

DEMO = """\
local count = 0
local names = { first = "one", { 1, 2 } }
local function add(n)
  local twice = n * 2
  count = count + twice
  return count
end
blit.command("Add", function()
  local sum = add(20)
  print("sum " .. sum)
end, { title = "Demo add" })
blit.command("Other", function() print("the other ran") end, { title = "Demo other" })
blit.on("BufWritePost", function(e)
  local file = e.file
  print("saved " .. file:match("[^/]+$"))
end)
"""


def fresh(t, plugin=DEMO, init=""):
    t.write("work/a.txt", "one\ntwo\nthree\n")
    t.write("config/init.lua", OFF + "\n" + init)
    t.write("data/blit/plugins/demo/plugin/demo.lua", plugin)
    t.env.update({"XDG_DATA_HOME": t.path("data"), "BLIT_INIT": t.path("config", "init.lua")})


def run(t, script, **kw):
    """What it printed, without the debugger's own notes of how to use it."""
    out = t.once("frame;" + script, t.path("work", "a.txt"), size="1400x900", cwd=t.path("work"), **kw)
    keep = [l for l in out if not l.startswith(("guard", "blit: No language server for ", "blit: The scripts are debugged"))]
    return [re.sub(r"^blit: ", "", l).replace(t.dir, "~") for l in keep]


def demo(t):
    return t.path("data/blit/plugins/demo/plugin/demo.lua")


def at(t, *lines):
    """The plugin opened with breakpoints on those lines, the text file in front again."""
    return "open:%s;%skey:F5;debugwait:answers;open:%s;" % (demo(t), "".join("break:%d;" % n for n in lines), t.path("work/a.txt"))


STOP = "debugwait:stopped;debugwait:answers;"


def test_a_breakpoint_stops_and_the_window_goes_on(t):
    fresh(t, init="blit.opt.script.timeout_ms = 300\n")
    # (wait: longer than the script may run: the time it is stopped is not its own.)
    got = run(t, at(t, 5) + "lua:blit.run('Demo add');" + STOP + "debugdump;open:%s;key:End;text: typed;key:cmd+s;settle;wait:700;key:F5;settle;debugdump" % t.path("work/a.txt"))
    t.check("stopped in the plugin; typed and saved meanwhile; it goes on, not out of time", got, ["stopped (breakpoint); stack: add@5 function at line 8@9; vars: n=20 twice=40 count=0", "sum 40", "saved a.txt", "running"])
    with open(t.path("work/a.txt")) as f:
        t.check("the file was saved while the script was stopped", f.read(), "one typed\ntwo\nthree\n")


def test_the_time_limit_counts_again(t):
    fresh(t, "blit.command('Loop', function()\n  local n = 0\n  while true do n = n + 1 end\nend)\n", init="blit.opt.script.timeout_ms = 300\n")
    # (wait: as above.)
    got = run(t, at(t, 2) + "lua:blit.cmd('Loop');" + STOP + "wait:500;debugdump;key:F5;settle")
    t.check("a script that never ends, stopped for longer than its time: out of time only once it runs again", [l for l in got if not l.startswith(("\t", "stack traceback:"))],
            ["stopped (breakpoint); stack: function at line 1@2 cmd; vars:", ":Loop: plugins/demo/plugin/demo.lua:3: stopped: the plugin demo ran for longer than script.timeout_ms", "script:1: stopped: a script ran for longer than script.timeout_ms"])


def test_steps_variables_and_the_stack(t):
    fresh(t)
    got = run(t, at(t, 9) + "lua:blit.run('Demo add');" + STOP + "key:F7;" + STOP + "key:F10;" + STOP + "debugdump;debugpanel;debugrows:Variables:9;key:shift+F11;" + STOP + "debugdump;key:F10;" + STOP + "debugdump;key:F5;settle")
    t.check("into add, over a line, out, over", got, ["stopped (step); stack: add@5 function at line 8@9; vars: n=20 twice=40 count=0", "Variables | ▾ Locals | n = 20  (number) | twice = 40  (number) | ▾ Upvalues | count = 0  (number) | ▸ Globals | Watch | + Add expression…", "stopped (step); stack: function at line 8@10 run; vars: sum=40 add=function (demo.lua:3)", "sum 40", "stopped (step); stack: function at line 8@11 run; vars: sum=40 add=function (demo.lua:3)"])
    got = run(t, at(t, 5) + "lua:blit.run('Demo add');" + STOP + "debugpanel;debugpick:vars:twice;key:F2;key:ctrl+U;text:7;key:Return;debugwait:answers;key:cmd+shift+y;text:twice + count;key:Return;debugwait:answers;debugdump;key:F5;settle")
    t.check("a variable set, an expression evaluated, and the script goes on with it", got, ["twice + count = 7", "stopped (breakpoint); stack: add@5 function at line 8@9; vars: n=20 twice=7 count=0; output: twice + count = 7", "sum 7"])


def test_conditions_and_logpoints(t):
    fresh(t, "blit.command('Go', function()\n  for k = 1, 5 do\n    local double = k * 2\n    blit.x = double\n  end\nend)\n")
    box = "text:%s;key:Return;"
    got = run(t, "open:%s;breakif:4;frame;" % demo(t) + box % "k == 4" + "frame;key:Return;frame;key:Return;key:F5;debugwait:answers;lua:blit.cmd('Go');" + STOP + "debugbreaks;debugpanel;debugrows:Variables:4;key:F5;settle")
    t.check("only where the condition holds, by the function's own variables", got, ["demo.lua:4 if k == 4; exception error", "Variables | ▾ Locals | k = 4  (number) | double = 8  (number)"])
    got = run(t, "open:%s;breakif:4;frame;key:Return;frame;key:Return;frame;" % demo(t) + box % "double is {double}" + "key:F5;debugwait:answers;lua:blit.cmd('Go');settle;debugpanel;debugrows:Output:9")
    t.check("a log message, which does not stop", got, ["Output | double is 2 | double is 4 | double is 6 | double is 8 | double is 10"])


def test_what_waits_while_one_is_stopped(t):
    fresh(t)
    got = run(t, at(t, 5) + "lua:blit.defer(50, function() print('the timer') end);lua:blit.run('Demo add');" + STOP + "wait:100;command:Demo other;lua:print('typed');vim::Demo<CR>;settle;key:F5;settle;command:Demo other")
    t.check("a command of the scripts' says it did not run; the timer comes after", got, [":Other did not run: the scripts are stopped at demo.lua:5 (F5 lets them go on)", "the script did not run: the scripts are stopped at demo.lua:5 (F5 lets them go on)", "sum 40", "the timer", "the other ran"])
    # Its own file saved while it is stopped: the plugin runs again once it goes on.
    got = run(t, at(t, 5) + "lua:blit.run('Demo add');" + STOP + "open:%s;%s;text:print('new');key:Return;key:cmd+s;settle;debugdump;key:F5;settle;lua:blit.run('Demo add');" % (demo(t), "key:cmd+Up" if t.mac else "key:ctrl+Home") + STOP + "debugdump")
    t.check("the plugin saved while it is stopped: run again after", got, ["stopped (breakpoint); stack: add@5 function at line 8@9; vars: n=20 twice=40 count=0", "sum 40", "new", "Reloaded demo", "saved demo.lua", "stopped (breakpoint); stack: add@6 function at line 9@10; vars: n=20 twice=40 count=0", "script: over while a script of blit's is stopped at demo.lua:6: it goes on", "sum 40"])


def test_a_panel(t):
    fresh(t, "blit.panel.add('demo', { title = 'Demo', render = function()\n  local rows = { 'a row' }\n  return rows\nend })\n")
    got = run(t, at(t, 3) + "lua:blit.panel.show('demo');" + STOP + "frame;debugdump;key:F5;settle;frame")
    t.check("a panel's rows are asked for: stopped there, the window drawn meanwhile", got, ["stopped (breakpoint); stack: function at line 1@3 show; vars: rows={\"a row\"}"])


def test_pause(t):
    fresh(t)
    got = run(t, at(t) + "key:F6;debugwait:answers;lua:blit.run('Demo add');" + STOP + "debugdump;key:F5;settle")
    t.check("Pause: the next line a script runs", got, ["The next line a script runs is stopped at", "stopped (pause); stack: function at line 8@9 run; vars: add=function (demo.lua:3)", "sum 40"])


def test_an_error_stops(t):
    fresh(t, "blit.command('Bad', function()\n  local t = nil\n  return t.x\nend)\n")
    got = run(t, "open:%s;key:F5;debugwait:answers;lua:blit.cmd('Bad');" % demo(t) + STOP + "debugdump;key:F5;settle")
    t.check("stopped where the error is raised, then told as ever", got, ["stopped (exception: plugins/demo/plugin/demo.lua:3: attempt to index a nil value (local 't')); exception: Errors that stop a script; stack: function at line 1@3 cmd; vars: t=nil", ":Bad: plugins/demo/plugin/demo.lua:3: attempt to index a nil value (local 't')", "stack traceback:", "\tplugins/demo/plugin/demo.lua:3: in function <plugins/demo/plugin/demo.lua:1>", "\t[C]: in field 'cmd'", "\tscript:1: in main chunk"])


def test_restart_runs_them_from_the_start(t):
    fresh(t)
    got = run(t, at(t, 1) + "key:cmd+shift+F5;" + STOP + "debugdump;key:F5;settle;lua:blit.run('Demo add')")
    t.check("a line that runs only as the plugin loads", got, ["stopped (breakpoint); stack: demo.lua@1; vars:", "sum 40"])


def test_tasks(t):
    fresh(t, "blit.async(function()\n  local n = 1\n  blit.async.sleep(30)\n  n = n + 1\n  blit.async.sleep(30)\n  print('task ' .. n)\nend)\nblit.async(function() blit.async.sleep(60000) end)\n")
    # (Restarted, so that the task is begun with the breakpoint there.)
    # (The waits: it stops there while blit waits, and what follows is done inside. A debugwait would look for a stop still, after the end.)
    got = run(t, at(t, 4) + "key:cmd+shift+F5;wait:200;" + STOP + "debugdump;key:F10;wait:200;" + STOP + "key:F10;wait:200;" + STOP + "debugdump;debugpanel;debugrows:Threads:4;key:F5;luawait:200")
    # (The task of before the restart may have printed its line by then.)
    if got and got[0] == "task 2":
        del got[0]
    t.check("a task that waits is stepped over its wait", got, ["stopped (breakpoint); threads: 2, #1 shown; stack: function at line 1@4; vars: n=1", "stopped (step); threads: 2, #1 shown; stack: function at line 1@6; vars: n=2", "Threads 2 | ▸ scripts step | a task of demo | Call stack 1", "task 2"])


def test_stopping_the_debugger_and_the_end(t):
    fresh(t)
    got = run(t, at(t, 5) + "lua:blit.run('Demo add');" + STOP + "key:shift+F5;debugwait:idle;settle;lua:blit.run('Demo add')")
    t.check("Stop debugging: the script goes on, and is not stopped again", got, ["sum 40", "sum 80"])
    got = run(t, at(t, 5) + "lua:blit.run('Demo add');" + STOP + "debugdump")
    t.check("the end of what is typed lets it go on", got, ["stopped (breakpoint); stack: add@5 function at line 8@9; vars: n=20 twice=40 count=0", "script: over while a script of blit's is stopped at demo.lua:5: it goes on", "sum 40"])


def test_events(t):
    fresh(t)
    show = "command:Show the scripts' events as they happen;settle;"
    dump = "embdump:scriptevents;"
    out = run(t, "open:%s;" % t.path("work/a.txt") + show + "open:%s;text:x;key:cmd+s;settle;command:Demo add;settle;" % t.path("work/a.txt") + dump)
    got = events(out)
    t.check("each event, what ran for it, and commands", got[:3], ["Script events · 6 rows · in scripts", HELP, ""])
    t.check("each event, what ran for it, and commands: the rows", got[3:], ["BufEnter a.txt nothing ran", "TextChangedI a.txt nothing ran", "CursorMovedI a.txt nothing ran", "BufWritePre a.txt nothing ran", "BufWritePost a.txt", "demo.lua:13 demo", ":Add", "demo.lua:8 demo"])
    # Its keys.
    got = run(t, "open:%s;" % t.path("work/a.txt") + show + "lua:blit.run('Demo add');settle;command:Demo add;settle;key:h;" + dump + "key:c;" + dump + "key:p;command:Demo add;settle;" + dump + "key:p;command:Demo add;settle;key:Return;settle;docdump:0")
    t.check("only what ran, cleared, paused, and the function gone to", [events([l]) if l.startswith("emb: ") else l for l in got], [
        "sum 40", "sum 80",
        ["Script events · 2 rows · in scripts", HELP, "", "a file or a line run", "script", ":Add", "demo.lua:8 demo"],
        ["Script events · 0 rows · in scripts", HELP, "", NOTHING],
        "sum 120",
        ["Script events · 0 rows · in scripts · paused", HELP, "", NOTHING],
        "sum 160", "", '> |blit.command("Add", function()',
    ])


def events(lines):
    """The tab's rows, without the times of day and how long each took."""
    text = [l for l in lines if l.startswith("emb: ")][-1]
    return [re.sub(r"\s+", " ", re.sub(r"\d\d:\d\d:\d\d\.\d+|[\d.]+ (ns|µs|ms|s)\b", "", r)).strip() for r in text[5:].split("|")]
