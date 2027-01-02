"""Scripts in Lua, through the real key and text events: init.lua's
settings, mappings in each mode, commands, events, timers, programs, the
documents, pickers and boxes, plugins (one installed with :PlugInstall
from a repository in a scratch folder, never from the network), starting
again when init.lua is saved, and scripts that fail or never end.
"""

import filecmp
import json
import os
import re
import shutil
import subprocess

import drive


def fresh(t):
    """The settings file's folder (init.lua, lua/ and plugin/), blit's data
    folder (plugins/ is in it) and the work folder, made again; init.lua's
    start as every case's."""
    t.C, t.D, t.W = t.path("config"), t.path("data"), t.path("work")
    t.P = os.path.join(t.D, "blit", "plugins")
    for d in (t.W, t.C, t.D):
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(d)
    t.write("work/a.txt", "one\ntwo\nthree\n")
    t.write("work/b.md", "# notes\n")
    t.env["BLIT_INIT"] = os.path.join(t.C, "init.lua")
    t.env["XDG_DATA_HOME"] = t.D
    settings(t)


def settings(t, extra=""):
    """What every init.lua here starts with, then the case's own Lua: on the
    same line as the case's first, so that the case's lines keep their
    numbers (errors say them)."""
    t.base = "blit.opt.lsp.enabled = false blit.opt.git.enabled = false %s " % extra


def init(t, lua):
    t.write("config/init.lua", t.base + lua)


def run(t, script, shot=None):
    """What the run said (messages, without "blit: " and without tracebacks,
    and dumps), one after another with " ; " between. (Not that a language
    server for a file is not installed: whether it is depends on the
    machine; tests/drive/lsp.py tests that warning.)"""
    if shot:
        script += ";settle;shotnow:" + shot
    out = t.once("frame;" + script, os.path.join(t.W, "a.txt"), size="1000x600")
    keep = [l for l in out if not (l.startswith("stack traceback:") or l.startswith("\t") or l.startswith("guard") or l.startswith("blit: No language server for "))]
    return " ; ".join(re.sub(r"^blit: ", "", l).replace(t.dir, "~") for l in keep)


# ---------------------------------------------------------------- settings


def test_settings(t):
    fresh(t)
    t.check("no init.lua, no plugins: no Lua at all", run(t, "luadump"), "no scripts")
    fresh(t)
    t.check(":lua makes a Lua state when there is none", run(t, "text::lua print(1 + 1);key:Return;luadump"), "2 ; lua | maps 0 | commands 9 | handlers 0 | timers 0 | floats 0 | toasts 1")
    fresh(t)
    init(t, 'blit.opt.editor.tab_width = 2\nblit.opt["font.size"] = 20\nblit.opt.font.features = { "ss01", "zero" }\n')
    t.check("settings from init.lua", run(t, "lua:print(blit.opt.editor.tab_width, blit.opt.font.size, table.concat(blit.opt.font.features, ','))"), "2\t20\tss01,zero")
    fresh(t)
    init(
        t,
        'blit.opt.lsp.servers.mine = { command = { "mine-ls" }, languages = { "cpp" } }\nblit.opt.themes.night = { background = "#000000", syntax = { keyword = "#ff0000 bold" } }\nblit.opt.theme = "night"\nprint(blit.opt.theme.dark, blit.opt.editor.nonsense)\n',
    )
    t.check("tables of settings: a server, a theme", run(t, ""), "night\tnil")
    fresh(t)
    init(t, 'blit.opt.editor.tab_width = "wide"\n')
    t.check("no number at all: in no range", re.sub(r"\(.*?\)", "()", run(t, "lua:local ok, why = pcall(function() blit.opt.look.ui_scale = 0/0 end) print(ok, blit.opt.look.ui_scale)")).split(" ; ")[-1], "false\t1")
    fresh(t)
    init(t, 'blit.opt.editor.tab_width = "wide"\n')
    t.check("a wrong setting: an error that says where", run(t, "lua:print(blit.opt.editor.tab_width)"), "init.lua:1: editor.tab_width should be a number from 1 to 32 ; 4")
    fresh(t)
    init(t, "blit.opt.editor.nope = 1\n")
    t.check("an unknown setting", run(t, ""), "init.lua:1: unknown setting editor.nope")
    fresh(t)
    t.check(":set, with the settings file's names and Vim's", run(t, "text::set tab_width=3 nolsp.enabled;key:Return;text::set ts? ligatures?;key:Return;vimdump"), "NORMAL | editor.tab_width=3  font.ligatures=false | 1:1 | one")
    fresh(t)
    t.check(":set nornu: Vim's name for relative numbers", run(t, "text::set nornu;key:Return;text::set rnu?;key:Return;vimdump"), "NORMAL | editor.relative_numbers=false | 1:1 | one")
    fresh(t)
    t.check(":set with a name that is no setting's", run(t, "text::set nonsense=1;key:Return;vimdump"), "NORMAL | E518: Unknown option: nonsense | 1:1 | one")
    fresh(t)
    got = run(t, "text::set tab_w;key:Tab;vimdump;text:=;key:Tab;vimdump;key:Return;text::set ts?;key:Return;vimdump").replace(" | 1:1 | one", "")
    t.check(":set and Tab: the name completed, then what it is now; Enter sets it", got, "COMMAND | :set tab_width ; COMMAND | :set tab_width=4 ; NORMAL | editor.tab_width=4")
    fresh(t)
    got = run(t, "text::set tab;key:Tab;key:Tab;vimdump;key:shift+Tab;vimdump;key:Escape;text::set noli;key:Tab;vimdump").replace(" | 1:1 | one", "")
    t.check("Tab again: the next name that fits, Shift+Tab the one before; no before a switch", got, "COMMAND | :set tab_width ; COMMAND | :set tab_bar ; COMMAND | :set noligatures")
    fresh(t)
    got = run(t, "text::set ligatures=;key:Tab;vimdump;key:Tab;vimdump;key:Escape;text::set dark=rose-pine-;key:Tab;vimdump;key:Tab;vimdump;key:Tab;vimdump").replace(" | 1:1 | one", "")
    t.check(
        "values: true or false for a switch, the themes' names for a theme",
        got,
        "COMMAND | :set ligatures=true ; COMMAND | :set ligatures=false ; COMMAND | :set dark=rose-pine-dawn ; COMMAND | :set dark=rose-pine-moon ; COMMAND | :set dark=rose-pine-dawn",
    )


def test_choosing_a_theme(t):
    # Every theme in a list; each is put on as the choice comes to it, Esc puts
    # the one there was back, Enter keeps it: written into overrides.conf
    # beside init.lua (as the settings screen writes), which wins over
    # init.lua's line; init.lua is left as it was.
    fresh(t)
    t.check(
        "the list, the one in use chosen; each put on as it is come to, Esc puts it back",
        run(t, "command:Choose a theme;finddump;key:Down;key:Down;lua:print(blit.opt.theme.dark);key:Escape;lua:print(blit.opt.theme.dark)"),
        "pick [] 9 : >blit-dark blit-light graphite high-contrast-dark high-contrast-light paper ; graphite ; blit-dark",
    )
    fresh(t)
    init(t, '\n  blit.opt.theme.dark = "blit-light" -- for now\n')
    was = open(os.path.join(t.C, "init.lua")).read()
    t.check(
        "Enter: put on, over init.lua's line, and kept in overrides.conf",
        run(t, "command:Choose a theme;key:Down;key:Return;frame;dump;lua:print(blit.opt.theme.dark)"),
        ">[a.txt*] ; graphite",
    )
    with open(os.path.join(t.C, "overrides.conf")) as f:
        lines = [l.rstrip("\n") for l in f if l.strip() and not l.startswith("#")]
    t.check("its line in overrides.conf", lines, ['theme.dark = "graphite"'])
    t.check("init.lua as it was", open(os.path.join(t.C, "init.lua")).read(), was)
    t.check("and again at the next start", run(t, "lua:print(blit.opt.theme.dark)"), "graphite")


def test_helpers(t):
    # blit's helpers, settings set by tables
    fresh(t)
    t.check(
        "blit.inspect: a list, names, a key that is not a name, a cycle, a depth",
        run(t, "lua:print(blit.inspect({ 1, 'two', x = true, [3.5] = { y = 'z' } }));lua:local t = {} t.self = t print(blit.inspect(t));lua:print(blit.inspect({ a = { b = { c = 1 } } }, 2))"),
        '{ 1, "two", [3.5] = { y = "z" }, x = true } ; { self = <cycle> } ; { a = { b = {...} } }',
    )
    t.check(
        "blit.inspect: on lines of their own when one would be long",
        run(t, "lua:print(blit.inspect({ alpha = 'aaaaaaaaaaaaaaaa', beta = 'bbbbbbbbbbbbbbbbbbbb', gamma = { 'cccccccccccccccccccc' } }))"),
        '{ ;   alpha = "aaaaaaaaaaaaaaaa", ;   beta = "bbbbbbbbbbbbbbbbbbbb", ;   gamma = { "cccccccccccccccccccc" } ; }',
    )
    t.check(
        "blit.split (white space, plain text, a pattern) and blit.trim",
        run(t, "lua:print(table.concat(blit.split(' a  b c '), '|'));lua:print(table.concat(blit.split('a.b..c', '.', true), '|'));lua:print(table.concat(blit.split('k1=v1,k2=v2', '[=,]'), '|'));lua:print('[' .. blit.trim('  hi there ') .. ']')"),
        "|a|b|c| ; a|b||c ; k1|v1|k2|v2 ; [hi there]",
    )
    t.check("print: each as tostring writes it, tabs between", run(t, "lua:print(1, nil, true, setmetatable({}, { __tostring = function() return 'T' end }))"), "1\tnil\ttrue\tT")
    init(t, 'blit.opt.font = { size = 18, ligatures = false }\nblit.opt.editor = { tab_width = "wide" }\n')
    t.check("blit.opt: a table of fields sets each; an error in one says where", run(t, "lua:print(blit.opt.font.size, blit.opt.font.ligatures)"), "init.lua:2: editor.tab_width should be a number from 1 to 32 ; 18\tfalse")


def test_keys(t):
    fresh(t)
    init(t, 'blit.opt.keys.leader = " "\nblit.map("n", "<leader>w", function() print("w with count " .. blit.count()) end)\nblit.map("i", "jk", "<Esc>")\n')
    t.check("a leader mapping with a count, and jk for Esc", run(t, "text: w;text:3 w;text:ihijk;vimdump"), "w with count 0 ; w with count 3 ; NORMAL |  | 1:2 | hione")
    t.check("the leader waiting for the rest shows on the bottom line, as Vim's own keys do", run(t, "lua:blit.opt.keys.timeout_ms = 60000;text:3 ;frame;vimline;text:w;frame;vimline"), " | 3<Space> ; w with count 3 ;  | ")  # (a long wait: a slow machine's frames are not the time running out)
    t.check("in Insert mode too", run(t, "text:ij;frame;vimline"), " | j")
    # (luawait:1100 here and below: the time a mapping's first key waits for
    # the rest, a second, is what is tested.)
    t.check("the first key of a mapping goes in after the time has passed", run(t, "text:ij;luawait:1100;vimdump"), "INSERT | -- INSERT -- | 1:2 | jone")
    t.check("and when the next key is not the mapping's", run(t, "text:ijx;vimdump"), "INSERT | -- INSERT -- | 1:3 | jxone")
    fresh(t)
    init(t, 'blit.map("n", "X", "dd")\nblit.map("n", "Y", "X", { remap = true })\nblit.map("n", "Z", "X")\n')
    t.check("remap: keys that are mappings; not: Vim's own", run(t, "text:Y;lua:print(blit.info().lines);text:llZ;vimdump"), "2 ; NORMAL |  | 1:2 | to")
    fresh(t)
    init(t, 'blit.map("n", "g1", function() print("g1") end)\nblit.map("n", "g12", function() print("g12") end)\n')
    t.check("a mapping that is the start of a longer one", run(t, "text:g12;text:g1;luawait:1100;text:g1x;vimdump"), "g12 ; g1 ; g1 ; NORMAL |  | 1:1 | ne")
    fresh(t)
    init(
        t,
        'blit.map("n", "<D-k>", function() print("cmd k") end)\nblit.map("n", "<C-j>", function() print("ctrl j") end)\nblit.map("n", "<F5>", function() print("f5") end)\nblit.map("n", "<S-Tab>", function() print("shift tab") end)\n',
    )
    t.check("Cmd, Ctrl, a function key, Shift with Tab", run(t, "key:gui+K;key:ctrl+J;key:F5;key:shift+Tab"), "cmd k ; ctrl j ; f5 ; shift tab")
    fresh(t)
    init(t, 'blit.map("i", "<M-j>", function() print("alt j") end)\n')
    t.check("Option and a letter: what it types goes with it", run(t, "text:i;key:alt+J;text:∆;vimdump"), "alt j ; INSERT | -- INSERT -- | 1:1 | one")
    fresh(t)
    init(t, 'blit.map("n", "Q", "dd")\nblit.unmap("n", "Q")\nblit.map("x", "<leader>y", function() print(blit.selection()) end)\nblit.map("o", "q", "w")\n')
    t.check("unmap; Visual mode; an operator waiting", run(t, "text:Q;text:ve y;key:Escape;text:0dq;vimdump"), "one\t1\t1\t1\t4 ; NORMAL |  | 1:1 | ")
    fresh(t)
    t.check(
        ":nnoremap and :nmap",
        run(t, "text::nnoremap Q dd;key:Return;text:Q;text::nmap;key:Return;luadump;vimdump"),
        "lua | maps 1 | commands 9 | handlers 0 | timers 0 | floats 1 [n      Q              dd] | toasts 0 ; NORMAL |  | 1:1 | two",
    )
    fresh(t)
    settings(t, "blit.opt.editor.modal = false")
    init(t, 'blit.map("i", "<D-k>", function() print("cmd k, no modes") end)\nblit.map("i", "ab", "X")\n')
    t.check("without Vim's modes the Insert mode mappings are the ones", run(t, "key:gui+K;text:ab;text:a;luawait:1100;lua:print(blit.lines(0, 1, 1)[1])"), "cmd k, no modes ; Xaone")
    fresh(t)
    init(t, 'blit.map("n", "<leader>h", function() blit.feed("ihi<Esc>") blit.normal("j") end)\n')
    t.check("blit.feed and blit.normal", run(t, "text: h;vimdump"), "NORMAL |  | 2:2 | two")


def test_commands(t):
    fresh(t)
    init(
        t,
        'blit.command("Hello", function(a) print("Hello " .. a.args .. " " .. #a.fargs .. " " .. tostring(a.bang)) end, { bang = true })\nblit.command("Quiet", function() end, { nargs = 0 })\nblit.command("Second", "2d")\n',
    )
    t.check(
        "a command: its arguments, !, nargs; one that is a command line",
        run(t, "text::Hello! a  b;key:Return;text::Quiet x;key:Return;vimdump;text::Second;key:Return;lua:print(blit.lines(0)[2])"),
        "Hello a  b 2 true ; NORMAL | E471: Quiet takes no arguments | 1:1 | one ; three",
    )
    t.check(
        "! where none is allowed; a command nobody has",
        run(t, "text::Quiet!;key:Return;vimdump;text::Nothing;key:Return;vimdump"),
        "NORMAL | E477: No ! allowed | 1:1 | one ; NORMAL | E492: Not an editor command: Nothing | 1:1 | one",
    )
    # blit.run: by a name the command had, in any case; no name is none's.
    t.check("a command run by a name it had", run(t, "lua:print(blit.run('Stop when a HIP call fails (on or off)'));lua:print(blit.run('no such command'))"), "A HIP or CUDA call that fails no longer stops the program ; true ; false")
    t.check("no name: refused", run(t, "lua:print(pcall(blit.run, ''))"), "false\tscript:1: blit.run: a command's name is wanted")
    t.check(":= and :lua =", run(t, "text::=1 + 2;key:Return;text::lua =blit.opt.editor.tab_width;key:Return;lua:blit.cmd('Nothing')"), "3 ; 4 ; script:1: E492: Not an editor command: Nothing")
    fresh(t)
    s = t.write("work/s.lua", 'print("from a file " .. blit.buf())\n')
    t.check(":luafile and :source", run(t, "text::luafile %s;key:Return;text::source %s;key:Return" % (s, s)), "from a file 1 ; from a file 1")


def test_events(t):
    fresh(t)
    init(
        t,
        'blit.on("BufEnter", function(e) print("enter " .. e.file:match("[^/]+$")) end)\nblit.on("BufLeave", function(e) print("leave " .. e.file:match("[^/]+$")) end)\n'
        'blit.on("FileType", function(e) print("filetype " .. e.match) end)\nblit.on("BufEnter", { pattern = "*.md" }, function() print("a markdown file") end)\n',
    )
    t.check("BufEnter, BufLeave, FileType, a pattern", run(t, "text::e %s/b.md;key:Return" % t.W), "filetype  ; enter a.txt ; filetype markdown ; leave a.txt ; enter b.md ; a markdown file")
    fresh(t)
    init(
        t,
        'blit.on("ModeChanged", function(e) print(e.match) end)\nblit.on("InsertLeave", function() print("left insert") end)\nblit.on("TextChanged", function() print("changed") end)\n'
        'local id = blit.on("CursorMoved", function() print("moved") end)\nblit.on("CursorMoved", { once = true }, function() print("moved once") blit.off(id) end)\n',
    )
    t.check("modes, Insert mode left, text changed, the cursor, once, off", run(t, "text:ihi;key:Escape;text:j;text:j"), "n:i ; i:n ; left insert ; changed ; moved ; moved once")
    fresh(t)
    init(t, 'blit.on("BufWritePre", function(e) blit.set_lines(e.buf, 1, 1, { "ONE" }) blit.cmd("w") end)\nblit.on("BufWritePost", function(e) print("written " .. e.file:match("[^/]+$")) end)\n')
    got = run(t, "text::w;key:Return")
    with open(os.path.join(t.W, "a.txt")) as f:
        first = f.readline().rstrip("\n")
    t.check("BufWritePre changes the text first (and a save it makes fires nothing)", "%s / %s" % (got, first), "written a.txt / ONE")
    fresh(t)
    init(t, 'local g = blit.group("mine")\nblit.on("User", { pattern = "Ping", group = g }, function(e) print("ping " .. e.data.n) end)\nblit.on("User", { pattern = "Pong" }, function() print("pong") end)\n')
    t.check("User events, and a group cleared", run(t, "lua:blit.emit('Ping', { n = 1 }) blit.emit('Pong') blit.group('mine') blit.emit('Ping', { n = 2 })"), "ping 1 ; pong")
    t.check("no group's name: refused, and every handler kept", run(t, "lua:print(pcall(blit.off, '')) print(pcall(blit.group, '')) blit.emit('Pong')"),
            "false\tscript:1: blit.off: a handler's number or a group's name is wanted ; false\tscript:1: blit.group: a group's name is wanted ; pong")
    fresh(t)
    init(t, 'blit.on("BufEnter", { pattern = "src/*.c" }, function(e) print("a path: " .. e.file:match("[^/]*$")) end)\nblit.on("BufEnter", { pattern = "*" }, function(e) print("any: " .. e.file:match("[^/]*$")) end)\n')
    t.write("work/src/m.c", "int x;\n")
    t.check("a buffer with no file has no path a pattern can match", run(t, "text::enew;key:Return;frame;text::e %s/src/m.c;key:Return" % t.W), "any: a.txt ; any:  ; a path: m.c ; any: m.c")
    fresh(t)
    init(t, 'blit.on("Nonsense", function() end)\n')
    t.check("an event that is not one", run(t, ""), 'init.lua:1: blit.on: unknown event "Nonsense"')


def test_timers_and_programs(t):
    fresh(t)
    init(
        t,
        'local n = 0\nblit.defer(30, function() print("deferred") end)\nblit.schedule(function() print("scheduled") end)\nlocal t\n'
        't = blit.every(10, function() n = n + 1 if n == 3 then blit.stop(t) print("every, 3 times") end end)\n',
    )
    # (The message waited for: luawait ends with the last timer that does not repeat.)
    t.check("defer, schedule, every and stop", run(t, "messagewait:every, 3 times"), "scheduled ; deferred ; every, 3 times")
    fresh(t)
    init(
        t,
        """local said = {}
local function done(what) said[#said + 1] = what if #said == 3 then table.sort(said) print(table.concat(said, " | ")) end end
blit.system({ "sh", "-c", "printf out; printf err >&2; exit 3" }, {}, function(r) done(r.code .. " " .. r.stdout .. " " .. r.stderr) end)
local parts = {}
blit.system({ "sh", "-c", "echo a; sleep 0.05; echo b" }, { stdout = function(s) parts[#parts + 1] = s end }, function(r)
  done("streamed " .. table.concat(parts):gsub("\\n", " ") .. "exit " .. r.code)
end)
local r = blit.system({ "cat" }, { stdin = "fed in" })
print("waited " .. r.code .. " " .. r.stdout)
local id = blit.system({ "sleep", "5" }, {}, function(r2) done("killed " .. r2.code) end)
blit.kill(id)
""",
    )
    t.check("programs: their output, as it comes, waited for, killed", run(t, "luawait"), "waited 0 fed in ; 3 out err | killed 143 | streamed a b exit 0")
    fresh(t)
    init(t, 'local was = os.time()\nblit.system({ "sleep", "20" }, { timeout = 100 }, function(r) print("ended " .. r.code .. " " .. tostring(os.time() - was < 10)) end)\n'
            'blit.system({ "echo", "in time" }, { timeout = 60000 }, function(r) print(r.stdout:gsub("\\n", "") .. "") end)\n')
    t.check("in the background, with a timeout: stopped then", sorted(run(t, "luawait").split(" ; ")), ["ended 143 true", "in time"])
    fresh(t)
    init(t, 'blit.opt.script.timeout_ms = 200\nblit.system({ "sleep", "5" })\n')
    t.check("a program waited for longer than it may be", run(t, ""), "init.lua:2: blit.system: sleep did not finish in time (it was stopped)")
    fresh(t)
    init(t, 'local r = blit.system({ "sh", "-c", "pwd" }, { cwd = "/nonexistent/dir" })\nprint(r.code .. " " .. r.stderr)\nr = blit.system({ "sh", "-c", "pwd" }, { cwd = "ssh://box/home" })\nprint(r.code .. " " .. r.stderr)\n')
    t.check(
        "a folder that is not there: the folder blamed, not the program",
        run(t, "luawait"),
        "-1 cannot run sh in /nonexistent/dir: no such folder ; -1 cannot run sh in ssh://box/home: no such folder here (programs are run on this machine)",
    )
    fresh(t)
    init(t, 'local r = blit.system({ "nothere-at-all", "x" })\nprint(r.code .. " " .. r.stderr)\n')
    t.check("a program that is not installed: said so, naming the machine", run(t, "luawait"), "-1 nothere-at-all is not installed on %s" % t.machine)
    fresh(t)
    init(t, 'local r = blit.system({ "sh", "-c", "yes | head -1" })\nprint(r.code .. " " .. (r.stdout:gsub("\\n", "")) .. " [" .. r.stderr .. "]")\n')
    t.check("its signals as a shell gives them (blit ignores SIGPIPE, the program does not): a pipe's reader gone ends the writer quietly", run(t, "luawait"), "0 y []")
    fresh(t)
    init(
        t,
        """blit.system({ "sh", "-c", "echo boom >&2; exit 3" }, { show = true })
blit.system({ "sh", "-c", "exit 4" })
local kept = {}
for _, m in ipairs(blit.messages()) do if m:find("exited") then kept[#kept + 1] = (m:gsub("\\n", "|")) end end
print(table.concat(kept, " / "))
""",
    )
    t.check(
        "a program that fails: kept for :messages; with show, a toast with what it said",
        run(t, "luawait"),
        "init.lua: sh exited with code 3: ; boom ; init.lua: sh exited with code 3:|boom / init.lua: sh exited with code 4",
    )


def test_the_documents(t):
    fresh(t)
    init(
        t,
        """blit.map("n", "<leader>t", function()
  blit.set_lines(0, 2, 2, { "TWO", "two and a half" })
  blit.set_lines(0, 1, 0, { "zero" })
  blit.set_lines(0, -1, -1, {})
  blit.set_lines(0, 5, 4, { "last" })
  print((blit.text():gsub("\\n", "|")))
  local i = blit.info()
  print(i.name, i.lines, i.modified, i.language)
end)
""",
    )
    t.check(
        "set_lines: replace, before, take away, after; one undo step",
        run(t, "text: t;text:u;lua:print((blit.text():gsub('\\n', '|')))"),
        "zero|one|TWO|two and a half|last| ; a.txt\t5\ttrue\t ; one|two|three|",
    )
    fresh(t)
    t.check(
        "the cursor, lines that are not there, another file",
        run(t, "lua:blit.set_cursor(2, 3) print(blit.cursor());lua:print(blit.lines(0, 9, 9)[1], #blit.lines(0, 2, 3), blit.lines(0, -2, -2)[1]);lua:local b = blit.open('%s/b.md') print(#blit.bufs(), blit.info(b).language, blit.buf() == b)" % t.W),
        "2\t3 ; nil\t2\ttwo ; 2\tmarkdown\ttrue",
    )
    fresh(t)
    t.check(
        "set_lines changes only what differs: the cursor stays; the same lines again are no change",
        run(t, "lua:blit.set_cursor(3, 4);lua:blit.set_lines(0, 1, 3, { 'one', 'TWO', 'three' }) print(blit.cursor());lua:blit.set_lines(0, 1, 3, { 'one', 'TWO', 'three' }) blit.cmd('w') blit.set_lines(0, 1, -1, { 'one', 'TWO', 'three' }) print(blit.info().modified)"),
        "3\t4 ; false",
    )
    fresh(t)
    t.check(
        "lines and buffers that are not there",
        run(t, "lua:blit.set_cursor(9);lua:blit.set_lines(0, 7, 7, {});lua:blit.info(99)"),
        "script:1: blit.set_cursor: there is no line 9 ; script:1: blit.set_lines: lines 7 to 7 are not in a text of 3 lines ; script:1: blit.info: no such buffer",
    )


def test_lines_of_a_crlf_text(t):
    # Lines put in with the text's own line break, and taken out with the
    # whole of it.
    fresh(t)
    init(t, "")
    show = "print((blit.text():gsub('\\r', '<'):gsub('\\n', '>')))"

    def put(lua):
        with open(os.path.join(t.W, "a.txt"), "wb") as f:
            f.write(b"one\r\ntwo\r\nthree")
        return run(t, "lua:%s %s" % (lua, show))

    t.check("in place of a line", put("blit.set_lines(0, 2, 2, { 'TWO', 'and a half' })"), "one<>TWO<>and a half<>three")
    t.check("before a line, and after the last", put("blit.set_lines(0, 1, 0, { 'zero', 'half' }) blit.set_lines(0, 6, 5, { 'four' })"), "zero<>half<>one<>two<>three<>four")
    t.check("the last lines taken away, with the break before them", put("blit.set_lines(0, 2, 3, {})"), "one")
    t.check("lines as they came from a CRLF program", put("blit.set_lines(0, 1, 2, { 'ONE\\r', 'TWO\\r' })"), "ONE<>TWO<>three")


def test_a_character_changed_whole(t):
    # é for è: they share their first byte. A language server is told of
    # whole characters, so its copy stays the text's (blit_fakelsp says its
    # hash of it in a diagnostic at the start).
    fresh(t)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    t.base = 'blit.opt.git.enabled = false blit.opt.lsp.servers.fake = { command = { "%s" }, languages = { "cpp" } } blit.opt.lsp.servers.clangd = { enabled = false } ' % fake
    init(t, "")
    t.write("work/a.cpp", "caf\u00e9 \U0001f600 end\n")

    def said(script):
        out = t.once("workdir:%s;frame;diagwait;%sproblemsdump" % (t.W, script), os.path.join(t.W, "a.cpp"), size="1000x600")
        return re.findall(r"text:([0-9a-f]+)", out[-1])[:1]

    changed = said("lua:blit.set_lines(0, 1, 1, { 'caf\u00e8 \U0001f601 end' });diagwait;")
    t.write("work/a.cpp", "caf\u00e8 \U0001f601 end\n")
    t.check("the server's copy as the text is", (changed, len(changed)), (said(""), 1))


def test_what_a_reload_leaves(t):
    # What init.lua gave the build, the tests and new projects goes with it:
    # after :Reload there is only what it gives now.
    fresh(t)
    init(t, 'blit.build.add("Mine", { detect = function() return true end, tasks = function() return { "echo mine" } end })\nblit.build.remove("Make")\n'
            'blit.tests.add("Checks", { detect = "*.chk", list = "true", run = "true {junit}" })\n')
    asked = "lua:print(table.concat(blit.build.systems(), ','), table.concat(blit.tests.runners(), ','), #blit.build.tasks())"
    before = run(t, asked)
    t.check("as init.lua has it", ("Mine" in before, ",Make," in before, "Checks" in before), (True, False, True))
    anew = "lua:local f = io.open('%s/init.lua', 'w') f:write('print(\\'anew\\')') f:close();text::Reload;key:Return;settle;" % t.C
    after = run(t, anew + asked)
    t.check("after a :Reload without them", ("anew" in after, "Mine" in after, ",Make," in after, "Checks" in after), (True, False, True, False))


def test_a_plugin_that_kept_failing(t):
    # Ten errors and it is unloaded: its handlers, and only its.
    fresh(t)
    init(t, "")
    on = 'blit.on("CursorMoved", function() %s end)\n'
    t.write("data/blit/plugins/bad/plugin/bad.lua", (on % 'error("boom")') * 4)
    t.write("data/blit/plugins/good/plugin/good.lua", "".join(on % ("seen_%d = (seen_%d or 0) + 1" % (i, i)) for i in range(3)))
    got = run(t, ";".join(["key:Down;frame", "key:Up;frame"] * 3) + ";lua:seen_0 = 0 seen_1 = 0 seen_2 = 0;key:Down;frame;lua:print('seen', seen_0, seen_1, seen_2);luadump")
    t.check("said", "The plugin bad kept failing" in got, True)
    t.check("the other plugin's all still there, and called", got.split(" ; ")[-2:], ["seen\t1\t1\t1", re.sub("handlers [0-9]+", "handlers 3", got.split(" ; ")[-1])])


def test_pickers_and_boxes(t):
    fresh(t)
    init(
        t,
        """blit.map("n", "<leader>p", function()
  blit.ui.select({ { n = "apple" }, { n = "banana" }, { n = "cherry" } }, { prompt = "Fruit", format = function(x) return x.n end },
    function(item, i) print(item and (item.n .. " " .. i) or "nothing") end)
end)
blit.map("n", "<leader>i", function()
  blit.ui.input({ prompt = "Name", default = "ab" }, function(s) print("typed " .. tostring(s)) end)
end)
""",
    )
    t.check(
        "select (items of any kind), Esc, input, a picker another box replaced",
        run(t, "text: p;text:an;finddump;key:Return;text: p;key:Escape;text: i;text:c;key:Return;text: i;key:cmd+P;key:Escape"),
        "pick [an] 1 : >banana ; banana 2 ; nothing ; typed abc ; typed nil",
    )
    fresh(t)
    init(
        t,
        """blit.map("n", "<leader>f", function()
  blit.ui.float("a box\\nof two lines", { title = "Box" })
  blit.ui.float({ "stays" }, { close = "never", at = "top-right" })
  blit.ui.float({ "goes" }, { timeout = 50, at = "center" })
end)
""",
    )
    t.check(
        "boxes: shut by Esc, never, by the clock",
        run(t, "text: f;luadump;key:Escape;luadump;lua:blit.ui.close(1);luadump"),
        "lua | maps 1 | commands 9 | handlers 0 | timers 0 | floats 3 [a box] [stays] [goes] | toasts 0 ; lua | maps 1 | commands 9 | handlers 0 | timers 0 | floats 1 [stays] | toasts 0 ; lua | maps 1 | commands 9 | handlers 0 | timers 0 | floats 1 [stays] | toasts 0",
    )
    fresh(t)
    init(t, 'blit.ui.float({ "goes" }, { timeout = 30, close = "never" })\nblit.ui.float({ "moves" }, { close = "move" })\n')
    # (luawait:80: past the box's 30 ms, which is what is tested.)
    t.check("a box with a time, and one that goes when the cursor moves", run(t, "luawait:80;text:j;luadump"), "lua | maps 0 | commands 9 | handlers 0 | timers 0 | floats 0 | toasts 0")
    fresh(t)
    init(
        t,
        """blit.on("VimEnter", function()
  local ns = blit.ns("mine")
  blit.mark(0, ns, 1, 1, 3, { kind = "error", note = "a note" })
  blit.mark(0, ns, 2, 1, 2)
  blit.mark(0, blit.ns("other"), 3, 1, 1, { kind = "hint" })
  blit.clear_marks(0, ns)
end)
blit.ui.status("on the right")
blit.notify("a warning", "warn")
blit.notify("an error", "error")
""",
    )
    t.check("marks, the bottom line, messages", run(t, "luadump"), "a warning ; an error ; lua | maps 0 | commands 9 | handlers 1 | timers 0 | floats 0 | toasts 2")
    fresh(t)
    init(t, 'blit.ui.status("on the right")\n')
    t.check("blit.ui.status: in the status bar (kept over the indentation, where there is not room for all)", run(t, "workdir:%s;frame;statusdump" % t.W), "NORMAL a.txt | on the right Ln 1, Col 1 Spaces: 4 LF Plain text")
    # Marks put in out of order are drawn as the same marks put in in order.
    fresh(t)
    in_order, shot = t.path("in_order.bmp"), t.path("shot.bmp")
    init(
        t,
        """blit.on("VimEnter", function()
  local ns = blit.ns("mine")
  blit.mark(0, ns, 1, 1, 3, { kind = "error", note = "first" })
  blit.mark(0, ns, 2, 1, 2, { kind = "match" })
  blit.mark(0, ns, 3, 2, 4, { kind = "hint", note = "third" })
end)
""",
    )
    run(t, "", shot=in_order)
    init(
        t,
        """blit.on("VimEnter", function()
  local ns = blit.ns("mine")
  blit.mark(0, ns, 3, 2, 4, { kind = "hint", note = "third" })
  blit.mark(0, ns, 2, 1, 2, { kind = "match" })
  blit.mark(0, ns, 1, 1, 3, { kind = "error", note = "first" })
end)
""",
    )
    run(t, "", shot=shot)
    t.check("marks put in out of order are drawn the same", "same" if filecmp.cmp(shot, in_order, shallow=False) else "different", "same")
    init(t, 'blit.on("VimEnter", function() blit.mark(0, blit.ns("x"), 1, 1, 3, { kind = "error" }) end)\n')
    run(t, "", shot=shot)
    t.check("(and other marks are drawn differently)", "same" if filecmp.cmp(shot, in_order, shallow=False) else "different", "different")
    fresh(t)
    init(t, 'blit.on("VimEnter", function() blit.mark(0, blit.ns("x"), 1, 1, 1, { kind = "wobbly" }) end)\n')
    t.check("a mark of a kind there is not", run(t, ""), 'VimEnter: init.lua:1: blit.mark: unknown kind "wobbly" (match, select, error, warning, info, hint)')
    fresh(t)
    init(t, 'blit.cmd("2")\nblit.open("%s/b.md")\nblit.on("VimEnter", function() print(blit.info().name, #blit.bufs()) end)\n' % t.W)
    t.check("init.lua opening a file and running a command: once blit has started", run(t, "text::bn;key:Return;vimdump"), "b.md\t2 ; NORMAL |  | 2:1 | two")


def test_two_plugins_of_one_name(t):
    fresh(t)
    init(t, 'print(blit.plug("alice/fmt"))\nprint(blit.plug("https://github.com/alice/fmt"))\nprint(pcall(blit.plug, "bob/fmt"))\nprint(blit.plug({ "bob/fmt", name = "bobfmt" }))\n')
    t.check("the second refused, the same one again and one with a name of its own not", run(t, ""),
            'fmt ; fmt ; false\tinit.lua:3: blit.plug: https://github.com/alice/fmt and https://github.com/bob/fmt.git are both called "fmt": give one a name of its own, { "bob/fmt", name = "..." } ; bobfmt')


def test_a_projects_helper_files(t):
    # The secrets of a project's .blit/init.lua are its folder's, whichever
    # of its files asks: one it loads, one that loads in turn, a function of
    # theirs called later. What it requires of the user's own is the user's.
    fresh(t)
    t.write("config/lua/mine.lua", 'return function() return blit.secret.get("k") or "none" end\n')
    init(t, 'blit.secret.set("k", "the user\'s")\nprint("user " .. require("mine")())\n')
    t.write("work/lib/deep.lua", 'return { get = function() return blit.secret.get("k") or "none" end }\n')
    t.write("work/.blit/helper.lua", 'package.path = %r .. package.path\nprint("helper " .. (blit.secret.get("k") or "none"))\nblit.secret.set("k", "the project\'s")\ndeep = require("deep")\nblit.on("User", function() print("later " .. blit.secret.get("k")) end)\n' % (t.W + "/lib/?.lua;"))
    t.write("work/.blit/init.lua", 'dofile(%r)\nprint("own " .. blit.secret.get("k"), "deep " .. deep.get(), "mine " .. require("mine")())\n' % (t.W + "/.blit/helper.lua"))
    got = run(t, "workdir:%s;frame;lua:blit.emit('x') print('user ' .. blit.secret.get('k'))" % t.W)
    t.check("each its own", got, "user the user's ; helper none ; own the project's\tdeep the project's\tmine the user's ; later the project's ; user the user's")


def test_the_settings_a_language_server_is_told_of(t):
    # The file lua-language-server is given names every open section of
    # blit.opt (their names are the user's own), so none is flagged.
    fresh(t)
    t.base = 'blit.opt.git.enabled = false blit.opt.lsp.servers["lua-language-server"] = { command = { "%s" }, languages = { "lua" } } ' % os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    init(t, "")
    t.once("workdir:%s;frame;diagwait" % t.C, os.path.join(t.C, "init.lua"), size="1000x600")
    with open(t.path("cache/lua-meta/blit.lua")) as f:
        told = f.read()
    names = "map|forges|forge_urls|servers|hosts|ports|styles|grammars|programs|themes"
    t.check("each, with what it holds", sorted(set(re.findall(r"---@field (%s) (table<.*)" % names, told))),
            [("forge_urls", "table<string, string>"), ("forges", "table<string, string>"), ("grammars", "table<string, table>"), ("hosts", "table<string, table>"),
             ("map", "table<string, string>"), ("ports", "table<string, table>"), ("programs", "table<string, string|string[]>"), ("servers", "table<string, table>"),
             ("styles", "table<string, string>"), ("themes", "table<string, table>")])


def test_reading_files(t):
    fresh(t)
    init(t, "")
    with open(os.path.join(t.W, "big"), "wb") as f:
        f.truncate((16 << 20) + 5)
    got = run(t, "lua:print(blit.fs.read('%s/big')) print(#blit.fs.read('%s/big', 1 << 25), #blit.fs.read('%s/big', 10));lua:print(blit.fs.list('%s/nope')) print(blit.fs.list('%s/a.txt')) print(#blit.fs.list('%s'), blit.fs.exists('%s/nope'))" % ((t.W,) * 7))
    t.check("too large to read whole: said, not cut; a folder not there", got,
            "nil\tcannot read ~/work/big: it is larger than 16 MB (blit.fs.read(path, most) reads more, or the start of it) ; 16777221\t10 ; "
            "nil\tcannot read ~/work/nope: there is no such folder ; nil\tcannot read ~/work/a.txt: it is not a folder ; 3\tnil")


def test_a_message_with_no_spaces(t):
    # In the usual frame too a path or Japanese goes on over several lines,
    # and one longer than a message has room for says so.
    fresh(t)
    def high(text):
        got = run(t, "lua:blit.notify(%s);frame;toastboxes" % text)
        box = re.search(r": box \S+ (\d+)x(\d+) close .* button (\S+)", got)
        return (int(box.group(2)), box.group(3)) if box else got
    one, button = high("'short'")
    t.check("short: no button", button, "none")
    t.check("a long path, Japanese: more than a line", [high(s)[0] > one + 10 for s in ("'/home/me/' .. ('projects/'):rep(20)", "('\u65e5\u672c\u8a9e'):rep(40)")], [True, True])
    t.check("cut: a button for all of it", high("('\u65e5\u672c\u8a9e'):rep(400)")[1] != "none", True)


def test_modules_and_plugins(t):
    fresh(t)
    t.write("config/lua/mine/init.lua", 'return { hi = function() return "module" end }\n')
    t.write("config/plugin/after.lua", 'print("config plugin/ ran after init.lua: " .. tostring(INIT_DONE))\n')
    t.write("data/blit/plugins/thing/lua/thing.lua", 'return { setup = function(o) print("thing set up with " .. o.x) end }\n')
    t.write("data/blit/plugins/thing/plugin/go.lua", 'print("the plugin ran")\n')
    init(t, 'print(require("mine").hi())\nrequire("thing").setup({ x = 7 })\nINIT_DONE = true\n')
    t.check("require from lua/, a plugin's modules, plugin/ files after init.lua", run(t, ""), "module ; thing set up with 7 ; config plugin/ ran after init.lua: true ; the plugin ran")
    # A link in plugins/ to a folder since removed (and one in a folder
    # blit.fs.list reads): left out, not a crash, the other plugins loaded.
    os.symlink(t.path("gone"), os.path.join(t.P, "dangling"))
    t.write("work/list/real.txt", "x\n")
    os.symlink(t.path("gone"), t.path("work", "list", "dangling"))
    init(t, 'require("thing").setup({ x = 8 })\nfor _, e in ipairs(blit.fs.list(%r)) do print(e.name .. " " .. e.type) end\nINIT_DONE = true\n' % t.path("work", "list"))
    t.check("a link to nothing in plugins/ and in blit.fs.list: left out", run(t, ""), "thing set up with 8 ; real.txt file ; config plugin/ ran after init.lua: true ; the plugin ran")
    fresh(t)
    R, src = t.path("repo.git"), t.path("src")

    def git(*args):
        subprocess.run(["git"] + list(args), check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    git("init", "--quiet", "--bare", R)
    git("init", "--quiet", src)
    t.write("src/plugin/p.lua", 'print("installed and loaded")\n')
    git("-C", src, "add", "-A")
    git("-C", src, "-c", "user.name=test", "-c", "user.email=test@example.invalid", "commit", "--quiet", "-m", "one")
    git("-C", src, "push", "--quiet", R, "HEAD:refs/heads/main")
    git("--git-dir=" + R, "symbolic-ref", "HEAD", "refs/heads/main")
    init(t, 'blit.plug("%s")\n' % R)
    got = run(t, "text::PlugList;key:Return;luadump;key:Escape;text::PlugInstall;key:Return;luawait;text::PlugInstall;key:Return")
    got += " / " + "\n".join(sorted(os.listdir(t.P)))
    t.check(
        ":PlugList, :PlugInstall (from a folder), and once it is there",
        re.sub(r"\b[0-9a-f]{7}\b", "HASH", got),
        "lua | maps 0 | commands 9 | handlers 0 | timers 0 | floats 1 [- repo  ~/repo.git] | toasts 0 ; installed and loaded ; Installed repo (HASH, locked) ; Every plugin named with blit.plug() is installed / repo",
    )
    # plugins.lock, beside init.lua: the commit installed. :PlugUpdate pulls a
    # newer one and locks it; :PlugRestore goes back to the one locked; a
    # new machine's :PlugInstall fetches the one locked, not the newest.
    def head(d):
        return subprocess.run(["git", "-C", d, "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip()

    def locked():
        with open(t.path("config", "plugins.lock")) as f:
            return json.load(f)["repo"]["commit"]

    one = head(src)
    t.check("plugins.lock: the commit installed, and from where", (locked(), json.load(open(t.path("config", "plugins.lock")))["repo"]["url"]), (one, R))
    t.write("src/plugin/p.lua", 'print("the second")\n')
    git("-C", src, "-c", "user.name=test", "-c", "user.email=test@example.invalid", "commit", "--quiet", "-am", "two")
    git("-C", src, "push", "--quiet", R, "HEAD:refs/heads/main")
    two = head(src)
    got = run(t, "text::PlugUpdate;key:Return;luawait")
    t.check(":PlugUpdate: pulled, what changed said, locked", (got.split(" ; ")[-1], locked(), head(os.path.join(t.P, "repo"))), ("repo: %s to %s (locked)" % (one[:7], two[:7]), two, two))
    lock = t.path("config", "plugins.lock")
    with open(lock) as f:
        text = f.read()
    with open(lock, "w") as f:
        f.write(text.replace(two, one))
    got = run(t, "text::PlugRestore;key:Return;luawait")
    t.check(":PlugRestore: back at the commit locked", (got.split(" ; ")[-1], head(os.path.join(t.P, "repo"))), ("repo: at %s, as plugins.lock has it (:Reload uses it)" % one[:7], one))
    shutil.rmtree(os.path.join(t.P, "repo"))
    got = run(t, "text::PlugInstall;key:Return;luawait")
    t.check("a new machine: :PlugInstall at the commit locked, not the newest", (got.split(" ; ")[-1], head(os.path.join(t.P, "repo"))),
            ("Installed repo at %s, as plugins.lock has it (%s, locked)" % (one[:7], one[:7]), one))
    # At a commit and on no branch, as that leaves it: :PlugUpdate still
    # brings it to its branch's newest, and says so once it is there.
    repo = os.path.join(t.P, "repo")
    update = lambda: run(t, "text::PlugUpdate;key:Return;luawait").split(" ; ")[-1]
    t.check("then :PlugUpdate: to the newest", (update(), locked(), head(repo)), ("repo: %s to %s (locked)" % (one[:7], two[:7]), two, two))
    t.check("and again", update(), "repo: up to date")
    # A rev that is a tag stays; one that is a branch moves with it.
    git("-C", src, "tag", "v1", one)
    git("-C", src, "push", "--quiet", R, "v1", two + ":refs/heads/dev")
    shutil.rmtree(repo)
    init(t, 'blit.plug({ "%s", rev = "v1" })\n' % R)
    run(t, "text::PlugInstall;key:Return;luawait")
    t.check("a rev that is a tag: stays, and says so", (update(), head(repo)), ("repo: stays at v1, as blit.plug() names it", one))
    init(t, 'blit.plug({ "%s", rev = "dev" })\n' % R)
    t.check("one that is a branch: where that is now", (update(), head(repo)), ("repo: %s to %s (locked)" % (one[:7], two[:7]), two))
    # Commits made in its folder are not left behind.
    git("-C", repo, "-c", "user.name=test", "-c", "user.email=test@example.invalid", "commit", "--quiet", "--allow-empty", "-m", "mine")
    mine = head(repo)
    t.check("commits of its own: stays, and says why", (update(), head(repo)), ("repo: not updated: its folder has commits its remote does not", mine))
    # A rev that is not there: nothing left behind at another commit, for the next start to run.
    shutil.rmtree(repo)
    init(t, 'blit.plug({ "%s", rev = "v9" })\n' % R)
    got = run(t, "text::PlugInstall;key:Return;luawait")
    t.check("a rev that cannot be checked out: not installed, and said", ("repo: not installed, v9 cannot be checked out" in got, os.path.exists(repo), "the second" in run(t, "")), (True, False, False))
    # A plugins.lock with a merge's marks in it: said, and left as it is.
    with open(lock) as f:
        text = f.read()
    marked = "<<<<<<< ours\n" + text + "=======\n" + text + ">>>>>>> theirs\n"
    with open(lock, "w") as f:
        f.write(marked)
    init(t, 'blit.plug("%s")\n' % R)
    got = [run(t, "text::%s;key:Return;luawait" % c) for c in ("PlugInstall", "PlugUpdate", "PlugRestore")]
    with open(lock) as f:
        t.check("a plugins.lock that is not JSON: said by each, nothing fetched, the file as it was",
                ([("plugins.lock is not JSON" in g, "left as it is" in g) for g in got], os.path.exists(repo), f.read() == marked), ([(True, True)] * 3, False, True))
    with open(lock, "w") as f:
        f.write(text)
    run(t, "text::PlugInstall;key:Return;luawait")
    # Named once, however often init.lua is read again; twice in it: the last.
    init(t, 'blit.plug("%s")\nblit.plug({ "%s", rev = "dev" })\n' % (R, R))
    listed = lambda script: re.search(r"floats 1 \[(.*?)\]", run(t, script + "text::PlugList;key:Return;luadump")).group(1)
    t.check("listed once, also after :Reload", (listed("").count("repo  "), listed("text::Reload;key:Return;luawait;").count("repo  ")), (1, 1))
    # One alone brought up to date; a name that is none of them is said.
    git("-C", src, "-c", "user.name=test", "-c", "user.email=test@example.invalid", "commit", "--quiet", "--allow-empty", "-m", "three")
    git("-C", src, "push", "--quiet", R, "HEAD:refs/heads/main", "HEAD:refs/heads/dev")
    shutil.copytree(repo, os.path.join(t.P, "other"))
    three = head(src)
    was = head(repo)
    got = run(t, "text::PlugUpdate other;key:Return;luawait")
    t.check(":PlugUpdate NAME: that one alone", (head(os.path.join(t.P, "other")), head(repo), "repo:" in got), (three, was, False))
    os.makedirs(os.path.join(t.P, "byhand", "plugin"))
    t.check("one that is not there, one not from git", [run(t, "text::PlugUpdate %s;key:Return;luawait" % n).split(" ; ")[-1] for n in ("nosuch", "byhand")],
            ["No plugin nosuch", "byhand is not updated: its folder is not a git repository"])
    # :PlugClean: what no blit.plug() names goes to the Trash, and from plugins.lock.
    init(t, 'blit.plug("%s")\nerror("stop")\n' % R)
    t.check(":PlugClean where init.lua failed: nothing", ("init.lua stopped at an error" in run(t, "text::PlugClean;key:Return;luawait"), sorted(os.listdir(t.P))), (True, ["byhand", "other", "repo"]))
    init(t, 'blit.plug("%s")\n' % R)
    t.check("the list says which", re.findall(r"(\w+)  \(not named", run(t, "text::PlugList;key:Return;floatdump")), ["byhand", "other"])
    trash = t.path("trash")
    os.makedirs(trash)
    t.env["BLIT_TRASH_DIR"] = trash
    clean = lambda script="": run(t, script + "text::PlugClean;key:Return;luawait;asked")
    clean("answer:no;")
    t.check("answered no: all there still", sorted(os.listdir(t.P)), ["byhand", "other", "repo"])
    got = clean()
    t.check("asked, naming each", "Move 2 plugins to the Trash?" in got and "byhand (not from git: put there by hand)" in got, True)
    with open(lock) as f:
        t.check("in the Trash, and out of plugins.lock", (sorted(os.listdir(t.P)), sorted(os.listdir(trash)), sorted(json.load(f))), (["repo"], ["byhand", "other"], ["repo"]))
    t.check("nothing left to do", clean().count("Every plugin there is named with blit.plug()"), 1)
    del t.env["BLIT_TRASH_DIR"]


# ---------------------------------------------------------------- the UI plugins make


DEMO = """local st = blit.plugin.state({ runs = 0 })
st.runs = st.runs + 1
blit.panel.add("demo", {
  title = "Demo", icon = "server", subtitle = "run " .. st.runs,
  render = function()
    return { { text = "Machines", heading = true }, { text = "alpha", detail = "up", icon = "server" }, { text = "beta", detail = "off" }, "gamma" }
  end,
  keys = { { "d", function(row, i) print("d on " .. row.text .. " " .. i) end, "delete" } },
  open = function(row, i) print("open " .. (type(row) == "table" and row.text or row) .. " " .. i) end,
  menu = function(row, i) return { { "Reboot", function(r) print("reboot " .. r.text) end }, { label = "Stop", run = function(r) print("stop " .. r.text) end } } end,
  on_show = function() print("shown") end,
  on_hide = function() print("hidden") end,
})
blit.toolbar.add("demo", { icon = "server", text = "Demo", tip = "The demo", run = function() print("toolbar " .. tostring(blit.panel.toggle("demo"))) end })
blit.status.add("demo", { text = "demo " .. st.runs, ink = "accent", run = function() print("status clicked") end })
blit.menu.group("x", "demo")
blit.menu.add("xd", "demo panel", function() blit.panel.toggle("demo") end)
blit.command("DemoShow", function() blit.panel.show("demo") end, { title = "Show the demo" })
blit.map("n", "<leader>dd", function() print("mapped") end)
blit.every(100000, function() end)
blit.on("BufEnter", function() end)
blit.plugin.on_unload(function() print("unloading " .. blit.plugin.name()) end)
"""


def demo(t, body=DEMO):
    t.write("data/blit/plugins/demo/plugin/demo.lua", body)


def test_panels(t):
    fresh(t)
    demo(t)
    t.check(
        "a plugin's panel: a tab of the side panel, its rows from render, Enter and a key on the row chosen",
        run(t, "lua:blit.panel.show('demo', {focus = true});paneldump:demo;key:Down;key:Return;text:d;paneldump:demo"),
        "shown ; demo left shown [Demo] | run 1 | #Machines | >alpha (up) | beta (off) | gamma ; open beta 3 ; d on beta 3 ; demo left shown [Demo] | run 1 | #Machines | alpha (up) | >beta (off) | gamma",
    )
    fresh(t)
    demo(t)
    t.check(
        "its menu (m): what it gives, in a picker; the one chosen called with the row",
        run(t, "lua:blit.panel.show('demo', {focus = true});text:m;text:Stop;key:Return"),
        "shown ; stop alpha",
    )
    fresh(t)
    demo(t)
    t.check(
        "set, select, selected, badge, hide; PanelShow and PanelHide",
        run(
            t,
            "lua:blit.on('PanelShow', function(e) print('PanelShow ' .. e.match) end);lua:blit.panel.show('demo');"
            "lua:blit.panel.set('demo', {subtitle = 'two', rows = {'one', {text = 'two', ink = 'error'}}});lua:blit.panel.select('demo', 2);"
            "lua:local r, i = blit.panel.selected('demo') print(r.text, i);lua:blit.panel.badge('demo', 3);uidump;lua:blit.panel.hide('demo');lua:print(blit.panel.visible('demo'))",
        ),
        "shown ; PanelShow demo ; two\t2 ; panels: demo@demo(left,shown,badge=3) | toolbar: demo@demo | status: demo=demo 1 | menu: x=+demo xd=demo panel | plugins: demo ; hidden ; false",
    )
    fresh(t)
    demo(t)
    t.check(
        "j and k move in it, Esc leaves it; blit.run finds a command by its title",
        run(t, "lua:blit.run('Show the demo');key:Escape;lua:blit.panel.show('demo', {focus = true});key:j;key:j;key:k;key:Return;key:Escape;text:j;vimdump"),
        "shown ; open beta 3 ; NORMAL |  | 2:1 | two",
    )
    fresh(t)
    init(t, 'blit.panel.add("tools", { side = "right", title = "Tools", rows = { "hammer", "saw" }, open = function(row) print("use " .. row) end })\n')
    t.check(
        "a panel on the right: a tool window of the right strip",
        run(t, "lua:blit.panel.show('tools', {focus = true});paneldump:tools;key:Down;key:Return;right:?"),
        "tools right shown [Tools] | >hammer | saw ; use saw ; right: tools right shown [Tools] | hammer | >saw",
    )
    fresh(t)
    init(t, 'blit.panel.add("x", { title = "X" })\nblit.panel.add("x", { side = "middle" })\n')
    t.check("a panel's side is left or right", run(t, ""), 'init.lua:2: blit.panel.add: side is "left" (a tab of the side panel) or "right" (a tool window)')


def test_a_panel_named_past_ascii(t):
    # With no icon its button has the title's first letter, whole: the same
    # frame as with that letter given as its icon.
    for i, icon in enumerate(("", ', icon = "\u00dc"')):
        fresh(t)
        init(t, 'blit.panel.add("p", { title = "\u00dcbersicht", rows = { "one" }%s })\n' % icon)
        run(t, "", shot=t.path("strip%d.bmp" % i))
    t.check("its button", filecmp.cmp(t.path("strip0.bmp"), t.path("strip1.bmp"), shallow=False), True)


def test_a_menu_key_under_a_command(t):
    # "gm" is a command of blit's: a plugin's "gmq" can never be typed.
    # Said as the menu opens, once, and among the key conflicts.
    fresh(t)
    init(t, 'blit.menu.add("gmq", "mine", function() end)\nblit.menu.add("x\u00f6", "also mine", function() print("ran") end)\n')
    got = run(t, "leader:;key:Escape;leader:;key:Escape;command:Show the key conflicts;lua:print(blit.text(blit.buf()))")
    t.check("said once as the menu opens", got.count("The command menu's gmq, a plugin's \"mine\", can never run: gm is already \"merge conflicts\""), 1)
    t.check("in the key conflicts", "\\ gmq  a plugin's \"mine\" can never run: \\ gm is already \"merge conflicts\"" in got, True)
    t.check("a key past ASCII is one key: listed, and run", (" \u00f6=also mine" in run(t, "leader:x;leader:?"), run(t, "leader:x\u00f6").split(" ; ")[-1]), (True, "ran"))
    t.check("one that is not there, whole in what is said", run(t, "leader:x\u00e4").split(" ; ")[-1], "Nothing under \\ x \u00e4")


def test_toolbar_status_and_menu(t):
    fresh(t)
    demo(t)
    got = " ; ".join(t.once("frame;statusdump", size="1000x600"))
    t.check("a status item on the start screen too", "demo 1" in got, True)
    fresh(t)
    demo(t)
    t.check(
        "a status item: a click calls its function",
        run(t, "statusclick:demo 1"),
        "status clicked",
    )
    fresh(t)
    demo(t)
    t.check(
        "the command menu: a plugin's group and key",
        run(t, "leader:x;leader:?;leader:d;paneldump:demo"),
        "\\x: x=problems n=next problem p=previous problem t=as a buffer r=read from file\u2026 C=MISRA C (cppcheck) R=the project's rules X=MISRA C, this file P=the rules, this file E=CERT C and C++ e=CERT, this file K=contracts, thread rules i=contracts, this file W=waive finding\u2026 A=accepted findings a=accept secret, advisory\u2026 O=older waivers into one v=vulnerable packages q=as quickfix list m=messages M=mute messages like… s=blit's own state h=performance HUD I=inspect blit's interface j=stop a job… N=network log l=language servers S=stop a server… f=files not read T=toolchains and PATH y=copy problem V=errors / + warnings / all F=this file's / every file's H=hide problem's rule U=show every problem b=merge build + LSP g=system log L=file as a log G=regex, each engine… u=unmute messages\u2026 c=dismiss messages o=press message's button w=work under way k=+packet capture d=demo panel ; shown ; demo left shown [Demo] | run 1 | #Machines | >alpha (up) | beta (off) | gamma",
    )
    fresh(t)
    demo(t)
    t.check("a command's title in the command search", run(t, "command:Show the demo;paneldump:demo"), "shown ; demo left shown [Demo] | run 1 | #Machines | >alpha (up) | beta (off) | gamma")
    fresh(t)
    demo(t)
    t.check(
        "toolbar, status and menu taken away by remove",
        run(t, "lua:blit.toolbar.remove('demo') blit.status.remove('demo') blit.menu.remove('xd') blit.menu.remove('x') blit.panel.remove('demo');uidump"),
        "panels: | toolbar: | status: | menu: | plugins: demo",
    )


def test_theme(t):
    fresh(t)
    init(
        t,
        'blit.theme.add("midnight", { background = "#000010", accent = "#ff8800", syntax = { keyword = "#c678dd" } })\n'
        'blit.on("ColorScheme", function(e) print("ColorScheme " .. e.match) end)\n',
    )
    t.check(
        "a theme added, used, and its colours read; ColorScheme when it changes",
        run(t, "lua:blit.theme.use('midnight');lua:local c = blit.theme.colors() print(blit.theme.name(), c.background, c.accent, c.syntax.keyword)"),
        "ColorScheme midnight ; midnight\t#000010\t#ff8800\t#c678dd",
    )
    fresh(t)
    t.check("using a theme there is not", run(t, "lua:blit.theme.use('nope')"), 'script:1: blit.theme.use: no theme "nope"')


def test_plugin_reload(t):
    fresh(t)
    demo(t)
    t.check(
        "reloaded: everything it made taken out, made again; its state kept, its panel on show again",
        run(t, "lua:blit.panel.show('demo');uidump;text::PlugReload demo;key:Return;uidump;paneldump:demo;luadump"),
        "shown ; panels: demo@demo(left,shown) | toolbar: demo@demo | status: demo=demo 1 | menu: x=+demo xd=demo panel | plugins: demo ; unloading demo ; shown ; Reloaded demo ; "
        "panels: demo@demo(left,shown) | toolbar: demo@demo | status: demo=demo 2 | menu: x=+demo xd=demo panel | plugins: demo ; demo left shown [Demo] | run 2 | #Machines | >alpha (up) | beta (off) | gamma ; "
        "lua | maps 1 | commands 10 | handlers 1 | timers 1 | floats 0 | toasts 3",
    )
    fresh(t)
    demo(t)
    t.check(
        "unloaded: nothing of it left (maps, commands, handlers, timers, panel, buttons)",
        run(t, "lua:blit.panel.show('demo');text::PlugUnload demo;key:Return;uidump;luadump"),
        "shown ; unloading demo ; Unloaded demo ; panels: | toolbar: | status: | menu: | plugins: demo(out) ; lua | maps 0 | commands 9 | handlers 0 | timers 0 | floats 0 | toasts 3",
    )
    fresh(t)
    demo(t)
    t.check(
        "loaded again by name after it was taken out",
        run(t, "text::PlugUnload demo;key:Return;text::PlugLoad demo;key:Return;uidump"),
        "unloading demo ; Unloaded demo ; Loaded demo ; panels: demo@demo(left) | toolbar: demo@demo | status: demo=demo 2 | menu: x=+demo xd=demo panel | plugins: demo",
    )
    fresh(t)
    demo(t)
    path = os.path.join(t.P, "demo", "plugin", "demo.lua")
    t.check(
        "a plugin's file saved: that plugin run again",
        run(t, "text::e %s;key:Return;text:Go-- more;key:Escape;text::w;key:Return;uidump" % path),
        "unloading demo ; Reloaded demo ; panels: demo@demo(left) | toolbar: demo@demo | status: demo=demo 2 | menu: x=+demo xd=demo panel | plugins: demo",
    )
    fresh(t)
    t.write("dev/mine/plugin/m.lua", 'blit.status.add("m", "from " .. blit.plugin.name())\n')
    t.check(
        "a plugin loaded from its folder",
        run(t, "text::PlugLoad %s/dev/mine;key:Return;uidump;lua:print(blit.plugin.list()[1].name, blit.plugin.list()[1].by_path)" % t.dir),
        "Loaded mine ; panels: | toolbar: | status: m=from mine | menu: | plugins: mine ; mine\ttrue",
    )
    fresh(t)
    # (One that loads many others as it goes: the list its name was in has moved by the time it is said.)
    t.write("data/blit/plugins/a-plugin-with-a-long-name/plugin/a.lua",
            'local st = blit.plugin.state({})\nif st.again then for i = 1, 40 do blit.plugin.load("%s/dev/more" .. i) end end\nst.again = true\n' % t.dir)
    for i in range(1, 41):
        t.write("dev/more%d/plugin/m.lua" % i, "\n")
    got = run(t, "text::PlugLoad a-plugin-with-a-long-name;key:Return")
    t.check("loaded again while it loads others", got.split(" ; ")[-1], "Reloaded a-plugin-with-a-long-name")
    fresh(t)
    demo(t, 'blit.panel.add("bad", { title = "Bad", render = function() error("oops") end })\n')
    t.check("a render function that fails: said, and the panel stays", run(t, "lua:blit.panel.show('bad');paneldump:bad"), "bad: render: plugins/demo/plugin/demo.lua:1: oops ; bad left shown [Bad]")


def test_starting_again_and_failing(t):
    fresh(t)
    init(t, 'print("init.lua ran")\n')
    t.check("saving init.lua runs it again (and says so), and so does :Reload", run(t, "text::e %s/init.lua;key:Return;text::w;key:Return;text::Reload;key:Return" % t.C), "init.lua ran ; init.lua ran ; Settings applied ; init.lua ran")
    fresh(t)
    init(t, "blit.opt.editor.tab_width = 2\n")
    t.check(
        "init.lua saved with a line that is wrong: that line, and nothing applied said",
        run(t, "text::e %s/init.lua;key:Return;vim:oblit.opt.editor.tabbar = false<Esc>;text::w;key:Return;lua:print(blit.opt.editor.tab_width)" % t.C),
        "init.lua:2: unknown setting editor.tabbar (did you mean editor.tab_bar?) ; init.lua failed: what was set up before stays ; 2",
    )
    fresh(t)
    init(t, 'print("before"\n')
    t.check("init.lua that does not parse", run(t, "text::lua print('still here');key:Return"), "init.lua:2: ')' expected (to close '(' at line 1) near <eof> ; still here")
    fresh(t)
    settings(t, "blit.opt.script.timeout_ms = 200")
    init(t, 'blit.map("n", "L", function() print("mapped anyway") end)\nwhile true do end\n')
    t.check("init.lua that never ends is stopped", run(t, "text:L"), "init.lua:2: stopped: a script ran for longer than script.timeout_ms ; mapped anyway")
    fresh(t)
    init(t, 'blit.map("n", "E", function() error("on purpose") end)\nblit.map("n", "R", function() blit.feed("R", true) end)\n')
    t.check(
        "a mapping that fails, one that types itself",
        run(t, "text:E;text:R;text::messages;key:Return;luadump"),
        "mapping E: init.lua:1: on purpose ; mapping R: init.lua:2: blit.feed: mappings that type mappings, more than 20 deep ; lua | maps 2 | commands 9 | handlers 0 | timers 0 | floats 1 [mapping E: init.lua:1: on purpose] | toasts 2",
    )
    fresh(t)
    t.check(
        "Vim's own errors are kept for :messages too",
        run(t, "text::frobnicate;key:Return;text:/zzz;key:Return;lua:print(table.concat(blit.messages(), ' / '));text::messages;key:Return;luadump"),
        "E492: Not an editor command: frobnicate / E486: Pattern not found: zzz ; lua | maps 0 | commands 9 | handlers 0 | timers 0 | floats 1 [E492: Not an editor command: frobnicate] | toasts 1",
    )


def test_odd_commands_and_lines(t):
    # Commands named like :map commands, <args> in what a command runs, a
    # command that runs itself, lines counted as Vim does (a final newline is no
    # line of its own, and stays), a wrong argument that fails cleanly, and a
    # script that catches its own timeout.
    fresh(t)
    init(t, 'blit.opt.script.timeout_ms = 300\nblit.command("Heatmap", function() print("hot") end)\nblit.command("Say", "lua print(\'<args>\')", { nargs = "*" })\nblit.command("Again", "Again")\n')
    got = re.sub(r"\t.*E169.*", "\tE169", run(t, "lua:blit.cmd('Heatmap');lua:blit.cmd('Say <args>');lua:print(pcall(blit.cmd, 'Again'))"))
    t.check("a command named like a mapping, <args> in its argument, one that runs itself", got, "hot ; <args> ; false\tE169")
    fresh(t)
    t.check("lines as Vim counts them; the final newline kept", run(t, "lua:print(blit.info(0).lines, #blit.lines(0, 1, -1));lua:blit.set_lines(0, 2, -1, { 'x' });lua:print((blit.text(0):gsub(string.char(10), '|')))"), "3\t3 ; one|x|")
    fresh(t)
    t.check("a wrong argument fails, it does not crash", run(t, "lua:print((pcall(blit.fs.read, '%s/a.txt', 'many')))" % t.W), "false")
    fresh(t)
    t.write("config/init.lua", "blit.opt.lsp.enabled = false blit.opt.script.timeout_ms = 300\n")
    got = re.sub(r".*stopped: .*script.timeout_ms", "stopped", run(t, "lua:while true do pcall(function() while true do end end) end;lua:print('after')"))
    t.check("a script that catches its own timeout is stopped all the same", got, "stopped ; after")
    fresh(t)
    t.check("blit.run: a command by its name, whole or its start; false for none", run(t, "lua:print(blit.run('Unfold every block'), blit.run('Unfold every'), blit.run('No such command'))"), "true\ttrue\tfalse")


def test_the_harness(t):
    # On a Mac, run by the harness: what the system writes to the error output
    # itself (AppKit's log lines; here a program started from Lua, as another
    # would) is not among blit's lines, which still are.
    if not t.mac:
        t.skip("only checked on a Mac (where the system writes its own lines)")
    fresh(t)
    t.check("the harness: the system's own lines left out, blit's kept", run(t, "lua:os.execute('echo the-system-says >&2');lua:print('blit says')"), "blit says")


def test_signs(t):
    fresh(t)
    lua = (
        "lua:bm = blit.ns('bookmarks') blit.mark(0, bm, 2, 1, 0, { sign = '*', sign_ink = 'accent' }) blit.mark(0, bm, 3, 1, 0, { sign = 'x', sign_ink = 'error', note = 'beside it' });"
        "lua:blit.on('SignClick', 'bookmarks', function(e) print('clicked ' .. e.data.line .. ' ' .. e.match) end);"
    )
    t.check(
        "a mark's sign beside its line (its ink a theme's), and a click on it: SignClick with the line",
        run(t, lua + "frame;signdump;breakclick:2;lua:blit.clear_marks(0, bm);frame;signdump"),
        "signs 2:29 3:24 ; clicked 2 bookmarks ; signs",
    )
    fresh(t)
    t.write("fold.txt", "one\ntwo\n  in\n  in\nfive\n")
    folded = lua + "key:Down;keyof:Fold the block at the cursor;frame;folddump;breakclick:2;frame;folddump"
    got = [l for l in t.once(folded, t.path("fold.txt"), size="1000x600") if l.startswith(("folds", "clicked"))]
    t.check("a fold's mark drawn over a sign: the click is the fold's, which opens", [l.split(" | ")[0] for l in got], ["folds 2-4", "folds none"])
    fresh(t)
    t.check("an ink that is not a theme's is an error", run(t, "lua:print(pcall(blit.mark, 0, blit.ns('x'), 1, 1, 0, { sign = '*', sign_ink = 'pink' }))"), 'false\tscript:1: blit.mark: unknown ink "pink"')
    fresh(t)
    demo(t, "local ns = blit.ns('demo') blit.on('BufEnter', function() blit.mark(0, ns, 1, 1, 0, { sign = '+' }) end)\n")
    t.check("a plugin's signs go with it when it is unloaded", run(t, "frame;signdump;lua:blit.plugin.unload('demo');frame;signdump"), "signs 1:29 ; Unloaded demo ; signs")


def tree_row(t, name):
    """Where the file tree's row of that file is, in the window (the tree shown)."""
    out = t.once("command:Show or hide the side panel;panel;frame;layoutdump;treedump", os.path.join(t.W, "a.txt"), size="1000x600")
    lay = drive.Layout(out)
    tree = [l for l in out if l.startswith("tree:")]
    m = re.search(r" %s@([0-9]+)" % re.escape(name), tree[-1] if tree else "")
    return (lay.panel[0] + 60, int(m.group(1)) if m else 0)


def test_context_menus(t):
    fresh(t)
    lua = (
        "lua:blit.menu.context('editor', 'shout', { label = 'Shout', run = function(c) print('shout ' .. c.line .. ' ' .. c.col .. ' ' .. c.file:match('[^/]+$') .. ' ' .. (c.selection and c.selection:sub(1, 3) or 'none')) end });"
        "lua:blit.menu.context('editor', 'never', { label = 'Never', run = function() end, when = function(c) return false end });"
    )
    t.check(
        "the editor's right-click menu: blit's items, then a plugin's (those whose when says so), called with where it was opened",
        run(t, lua + "frame;rclick:@1,2;contextdump;contextpick:Shout;contextdump"),
        "menu editor: >Paste | Select all | - | Add or remove a breakpoint | - | Shout ; shout 2 3 a.txt none ; no menu",
    )
    fresh(t)
    t.check(
        "its keys: Up from the first goes round to the last, Enter runs it; the selection is the item's",
        run(t, lua + "frame;text:V;rclick:@0,0;key:Up;key:Return"),
        "shout 1 1 a.txt one",
    )
    fresh(t)
    t.check("Esc shuts it, and the key types nothing", run(t, lua + "frame;rclick:@0,0;key:Escape;contextdump;vimdump"), "no menu ; NORMAL |  | 1:1 | one")
    fresh(t)
    demo(t, "blit.menu.context('tree', 'size', { label = 'Show its size', run = function(c) print('size ' .. c.path:match('[^/]+$') .. ' ' .. tostring(c.dir)) end, when = function(c) return not c.dir end })\n")
    t.check(
        "the file tree's menu (Shift+F10): its own items, then a plugin's for a file, with the path",
        run(t, "command:Show or hide the side panel;panel;rclick:%d,%d;contextdump;contextpick:Show its size" % tree_row(t, "a.txt")),
        "menu tree: >New file | New folder | Rename | Duplicate | Move to Trash | Copy the path | Copy the path in the project | Make it the project folder | Go to the parent folder | Choose a folder… | Refresh | Extract to… | Search in this folder | Reveal in the file manager | Open with the system's app | - | Show its size ; size a.txt false",
    )
    fresh(t)
    demo(t, "blit.menu.context('editor', 'x', { label = 'X', run = function() end })\n")
    t.check("a plugin's items go with it", run(t, "uidump;lua:blit.plugin.unload('demo');uidump"), "panels: | toolbar: | status: | menu: | context: editor/x=X | plugins: demo ; Unloaded demo ; panels: | toolbar: | status: | menu: | plugins: demo(out)")
    fresh(t)
    t.check("a menu that is not there is an error", run(t, "lua:print(pcall(blit.menu.context, 'nowhere', 'x', { label = 'X', run = print }))"), 'false\tscript:1: blit.menu.context: which menu: "editor" or "tree"')


def test_tree(t):
    fresh(t)
    demo(t, "blit.tree.decorate('a.txt', { text = 'up', ink = 'added', name_ink = 'muted' }) blit.tree.decorate('b.md', { text = '3' })\n")
    t.check(
        "a plugin's words beside files in the tree (from the project's folder), taken away one at a time, and with the plugin",
        run(t, "command:Show or hide the side panel;panel;frame;treemarks;lua:blit.tree.decorate('b.md', nil);frame;treemarks;lua:blit.plugin.unload('demo');frame;treemarks"),
        "marks: a.txt{up} b.md{3} ; marks: a.txt{up} b.md ; Unloaded demo ; marks: a.txt b.md",
    )
    t.check("strong and bold, as blit.mark takes them; what is no ink", run(t, "lua:blit.tree.decorate('a.txt', { text = 'x', ink = 'strong', name_ink = 'bold' }) print(pcall(blit.tree.decorate, 'a.txt', { ink = 'loud' }))"),
            'false\tscript:1: blit.tree.decorate: unknown ink "loud"')
    fresh(t)
    t.check(
        "the tree's folder, and the row chosen",
        run(t, "command:Show or hide the side panel;panel;click:%d,%d;release;lua:print(blit.tree.root() == '%s', blit.tree.selected():match('[^/]+$'))" % (tree_row(t, "b.md") + (os.path.realpath(t.W),))),
        "true\tb.md",
    )


def test_documents(t):
    fresh(t)
    t.check(
        "a plugin's document: its name, for reading, in front; its own key; filled by the plugin all the same",
        run(t, "lua:d = blit.doc.new({ name = 'Report', lines = { 'one', 'two' }, keys = { { 'x', function() print('x in report') end } } });"
               "lua:print(blit.info(d).name, blit.info(d).readonly, blit.buf() == d);text:x;lua:blit.set_lines(d, 1, -1, { 'three' });lua:print(blit.lines(d, 1, -1)[1])"),
        "Report\ttrue\ttrue ; x in report ; three",
    )
    fresh(t)
    t.check(
        "made behind (focus = false), its keys are its alone: x in the file in front is Vim's",
        run(t, "lua:d = blit.doc.new({ name = 'Report', focus = false, where = 'bottom', keys = { { 'x', function() print('x in report') end } } });text:x;vimdump;lua:print(blit.doc.show(d), blit.buf() == d)"),
        "NORMAL |  | 1:1 | ne ; true\ttrue",
    )
    fresh(t)
    demo(t, "blit.on('VimEnter', function() blit.doc.new({ name = 'Mine', where = 'right' }) end)\n")
    t.check("a plugin's documents shut when it is unloaded", run(t, "frame;lua:print(#blit.bufs());lua:blit.plugin.unload('demo');lua:print(#blit.bufs())"), "2 ; Unloaded demo ; 1")


def test_complete_and_hover(t):
    fresh(t)
    lua = (
        "lua:blit.complete.add('animals', function(c) return { 'zebra', { label = 'zeal', detail = 'from ' .. c.word } } end);"
        "lua:blit.complete.add('later', function(c, done) done({ 'zero' }) end);"
        "lua:blit.complete.add('py', { filetypes = { 'python' }, provide = function() return { 'zzpython' } end });"
    )
    t.check(
        "a plugin's completions with the words (Ctrl+Space): what it gives back, or gives to done; not those for other languages",
        run(t, lua + "text:o;text:ze;key:ctrl+space;frame;compdump;key:Return;key:Escape;vimdump"),
        "zeal  from ze | zero | zebra ; NORMAL |  | 2:4 | zeal",
    )
    fresh(t)
    lua = "lua:blit.hover.add('words', function(c) return { c.word .. ' at ' .. c.line .. ':' .. c.col, { text = 'from a plugin', ink = 'muted' } } end);"
    t.check("a plugin's words in the hover box (Cmd+I, with no language server)", run(t, lua + "text:w;command:Show what this is;frame;hoverdump:text"), "two at 2:1 / from a plugin")
    fresh(t)
    lua = "lua:blit.hover.add('x', function(c) return { 'still here' } end);lua:blit.complete.add('x', function() error('broken') end);"
    got = run(t, lua + "text:o;text:t;" + "key:ctrl+space;frame;key:Escape;text:a;" * 4 + "key:Escape;text:gg;command:Show what this is;frame;hoverdump:text")
    t.check("a completion source that keeps failing is turned off, the hover source of its name is not", ("its completion source x failed 3 times in a row" in got, "still here" in got.split(" ; ")[-1]), (True, True))
    fresh(t)
    demo(t, "blit.hover.add('h', function() return 'x' end) blit.complete.add('c', function() return { 'x' } end)\n")
    t.check("and they go with the plugin", run(t, "lua:blit.plugin.unload('demo');lua:print(blit.hover.remove('h'), blit.complete.remove('c'))"), "Unloaded demo ; false\tfalse")


def test_layout(t):
    fresh(t)
    show = "lua:local l = blit.layout.get() print(l.panel.open, l.panel.tab, l.panel.width, l.right, l.dock, l.splits)"
    t.check(
        "the layout read and changed: the side panel at a tab and its width, a tool on the right, the dock along the bottom",
        run(t, show + ";lua:blit.layout.set({ panel = 'git', width = 40, right = 'outline' });frame;" + show + ";lua:blit.layout.set({ panel = false, right = false, dock = true });frame;" + show
            + ";lua:blit.layout.set({ dock = false });frame;" + show),
        "false\tfiles\t32\tfalse\tfalse\t1 ; true\tgit\t40\toutline\tfalse\t1 ; false\tgit\t40\tfalse\ttrue\t1 ; false\tgit\t40\tfalse\tfalse\t1",
    )
    fresh(t)
    demo(t)
    t.check("a plugin's panel by its id", run(t, "lua:blit.layout.set({ panel = 'demo' });lua:print(blit.layout.get().panel.tab)"), "shown ; demo")
    fresh(t)
    t.check("a tab that is not there is an error", run(t, "lua:print(pcall(blit.layout.set, { panel = 'nowhere' }))"), 'false\tscript:1: blit.layout.set: no tab "nowhere" in the side panel')


def test_key_contexts(t):
    # A mapping with a context: only where the keyboard is there (a
    # terminal tab, the side panel's tab by name, a plugin's panel by its id),
    # beside the text's mapping of the same keys.
    fresh(t)
    init(
        t,
        'blit.map("n", "<C-y>", function() print("ctrl y in the text") end)\n'
        'blit.map("n", "<C-y>", function() print("ctrl y in the terminal") end, { context = "terminal" })\n'
        'blit.map("n", "<C-y>", function() print("ctrl y in the files") end, { context = "tree" })\n',
    )
    t.check(
        "each where it is, the text's left as it was",
        run(t, "key:ctrl+Y;key:ctrl+`;settle;key:ctrl+Y;key:ctrl+`;command:Show Files;panel;key:ctrl+Y;lua:local n = {} for _, m in ipairs(blit.maps()) do n[#n + 1] = m.context end table.sort(n) print(table.concat(n, ','))"),
        "ctrl y in the text ; ctrl y in the terminal ; ctrl y in the files ; files,terminal",
    )
    fresh(t)
    t.check("a buffer's own, in a context: there, and not in another tab of it",
            run(t, "key:ctrl+`;settle;lua:blit.map('n', '<C-y>', function() print('this terminal') end, { context = 'terminal', buffer = blit.buf() });key:ctrl+Y;command:New terminal;settle;key:ctrl+Y;lua:print('end')"),
            "this terminal ; end")
    fresh(t)
    t.check("a context that is no name", run(t, "lua:print(pcall(blit.map, 'n', 'x', 'y', { context = 'no way' }))"), 'false\tscript:1: blit.map: a context is a name ("terminal", "files", "git", a panel\'s id)')
    fresh(t)
    init(t, 'blit.map("n", "<C-y>", function() print("terminal") end, { context = "terminal" })\nblit.unmap("n", "<C-y>", { context = "terminal" })\n')
    t.check("unmapped by its context", run(t, "lua:print(#blit.maps())"), "0")


def test_key_conflicts(t):
    # "Show the key conflicts": a mapping made over another's, one that is the
    # start of a longer one, one over a command's chord or a Vim key.
    fresh(t)
    demo(t, 'blit.map("n", "Q", function() end, { desc = "the plugin\'s Q" })\n')
    save = "<D-s>" if t.mac else "<C-s>"  # (Save's chord: Cmd+S on a Mac, Ctrl+S elsewhere)
    init(t, 'blit.opt.keys.leader = " "\nblit.map("n", "gx", function() end)\nblit.map("n", "gxy", function() end)\nblit.map("n", "%s", function() end)\nblit.map("n", "w", "b")\n' % save)
    out = run(t, "lua:blit.map('n', 'Q', function() end);command:Show the key conflicts;lua:print(blit.info().name);lua:print(blit.text(blit.buf()))")
    t.check("in a tab", out.split(" ; ")[0], "Key conflicts")
    text = out.split(" ; ", 1)[1] if " ; " in out else out
    t.check("one over a plugin's", "Q (n)  init.lua over plugin demo (it was: the plugin's Q)" in text, True)
    t.check("a mapping that waits for a longer one", "gx (n, init.lua) waits 1000 ms for gxy (init.lua)" in text, True)
    t.check("one over blit's command", re.search(re.escape(save) + r' \(n, init\.lua: [^)]*\) over blit\'s [^:]*S: "Save"', text) is not None, True)
    t.check("one over Vim's own key", re.search(r"\bw \(Normal mode, init\.lua: b\) over Vim's own w", text) is not None, True)


def test_named_layouts(t):
    # blit.layout.save and the rest: the workspace's perspectives, by their
    # names of before.
    fresh(t)
    show = "lua:local l = blit.layout.get() print(l.panel.open, l.panel.tab, #blit.bufs())"
    t.check(
        "kept by name, changed, put back; the names",
        run(t, "lua:blit.layout.set({ panel = 'git' });frame;lua:blit.open('%s/b.md');frame;lua:print(blit.layout.save('mine'));lua:blit.layout.set({ panel = false });lua:blit.close(blit.buf());frame;%s;lua:print(blit.layout.restore('mine'));frame;%s;lua:print(table.concat(blit.layout.names(), ','))" % (t.W, show, show)),
        'Perspective "mine" kept ; true ; false\tgit\t1 ; true ; true\tgit\t2 ; mine',
    )
    t.check("one that is not there", run(t, "lua:print(blit.layout.restore('nothing'))"), 'No perspective called "nothing" ; false')
    t.check("forgotten", run(t, "lua:print(blit.layout.save('a'), blit.layout.delete('a'), #blit.layout.names())"), 'Perspective "a" kept ; true\ttrue\t0')


def test_a_plugin_that_never_ends(t):
    fresh(t)
    settings(t, "blit.opt.script.timeout_ms = 200")
    demo(t, 'blit.map("n", "L", function() while true do end end)\n')
    t.check("stopped, and the plugin named", run(t, "text:L;lua:print('still here')"), "mapping L: plugins/demo/plugin/demo.lua:1: stopped: the plugin demo ran for longer than script.timeout_ms ; still here")
    # A hook that runs a slow command through Lua's own os.execute or
    # io.popen: stopped as blit.system's would be, not waited for as long as
    # it takes (typing frozen); what finishes in time answers as Lua's do.
    fresh(t)
    settings(t, "blit.opt.script.timeout_ms = 300")
    demo(t, 'blit.map("n", "L", function() os.execute("sleep 30") end)\nblit.map("n", "P", function() print(io.popen("sleep 30; echo late"):read("a")) end)\n')
    t.check(
        "os.execute and io.popen in a hook: stopped in time",
        run(t, "text:L;text:P;lua:print(os.execute('exit 3'));lua:print(os.execute('true'));lua:local f = io.popen('echo hi && echo there') print(f:read('l'), f:read('l'), f:close());lua:print(io.popen('echo x && exit 4'):close()) print(io.close(io.popen('exit 5'))) print(io.type(io.popen('true')))"),
        "mapping L: plugins/demo/plugin/demo.lua:1: os.execute: sleep 30 did not finish in time (it was stopped) ; "
        "mapping P: plugins/demo/plugin/demo.lua:2: io.popen: sleep 30; echo late did not finish in time (it was stopped) ; nil\texit\t3 ; true\texit\t0 ; hi\tthere\ttrue\texit\t0 ; nil\texit\t4 ; nil\texit\t5 ; file",
    )


def test_a_note_after_a_long_line(t):
    # A note after a line too long for the split (a mark's, as the debugger's
    # values, a wave's and a fault's are drawn): cut at the split's edge,
    # never moved back over the line's text; after a short line, after it.
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n")
    t.write("long.txt", "a" * 400 + "\n")
    out = t.once("frame;rowsdump:1", t.path("long.txt"), size="700x400")
    width = len(out[-1].split(" |")[1]) if out and " |" in out[-1] else 40  # (the gutter's and the text's cells)
    near = "b" * (width - 1 - 4)  # (ending four cells before the edge: its note, three cells past it, does not fit)
    t.write("long.txt", "a" * 400 + "\n" + near + "\nshort\n")
    out = t.once(
        "frame;lua:local ns = blit.ns('n') for l = 1, 3 do blit.mark(0, ns, l, 1, 1, { note = 'NOTE' }) end;frame;rowsdump:3",
        t.path("long.txt"),
        size="700x400",
    )
    rows = out[-1].split(" |")[1:] if out else []
    rows += [""] * (3 - len(rows))
    t.check("past the edge: the line's text as it is, no note over it", rows[0], " " + "a" * (width - 1))
    t.check("near the edge: the text whole, the note a cell after it, cut at the edge", rows[1], " " + near + " " + "NOTE"[: width - 1 - len(near) - 1])
    t.check("after a short line: three cells after it", rows[2], " short   NOTE")


def test_slow_and_failing_scripts(t):
    # A handler on the way of typing gets script.input_timeout_ms, not the
    # whole script.timeout_ms; a repeating timer that keeps failing is
    # stopped after three failures in a row; debug.sethook cannot take the
    # watchdog away.
    fresh(t)
    settings(t, "blit.opt.script.input_timeout_ms = 50")
    init(t, 'blit.on("CursorMoved", function() local t0 = os.clock() while os.clock() - t0 < 2 do end end)\n')
    got = run(t, "key:Down;frame;lua:print('typed on')")
    t.check("a slow CursorMoved handler: stopped at script.input_timeout_ms", "ran for longer than script.input_timeout_ms" in got and got.endswith("typed on"), True)
    fresh(t)
    init(t, 'blit.every(10, function() error("boom") end)\n')
    got = run(t, "luawait:200")
    t.check("a failing repeating timer: said three times, then turned off", (got.count("boom"), "a repeating timer (blit.every) failed 3 times in a row: turned off" in got), (3, True))
    fresh(t)
    init(t, "")
    t.check("debug.sethook is refused", "debug.sethook is not available in blit" in run(t, "lua:debug.sethook()"), True)


def test_a_script_that_takes_too_much_memory(t):
    # A plugin that keeps growing a table is stopped at script.memory_mb,
    # named, and blit carries on; blit.memory says what Lua holds.
    fresh(t)
    settings(t, "blit.opt.script.memory_mb = 32")
    init(t, "")
    demo(t, 'blit.map("n", "L", function() local t = {} for i = 1, 1e9 do t[i] = ("x"):rep(100) .. i end end)\n')
    t.check(
        "stopped, the plugin named, blit still there",
        run(t, "text:L;lua:print('still here');lua:local m = blit.memory() print(m.limit == 32 * 1024 * 1024, m.peak > 24 * 1024 * 1024, m.used < m.limit)"),
        "mapping L: stopped: the plugin demo used more than script.memory_mb (32 MB) ; still here ; true\ttrue\ttrue",
    )
    # A script's own pcall catches it, as Lua's own "not enough memory".
    t.check(
        "caught by the script's pcall",
        run(t, "lua:local ok, e = pcall(function() local t = {} for i = 1, 1e9 do t[i] = ('y'):rep(100) .. i end end) print(ok, e)"),
        "false\tnot enough memory",
    )


def test_hardware_for_scripts(t):
    # A script may not run a flasher (openocd here, a stand-in) until the
    # user arms hardware for scripts; only the user can arm it.
    fresh(t)
    t.write("bin/openocd", '#!/bin/sh\necho "openocd ran $*"\n', 0o755)
    t.env["PATH"] = t.path("bin") + os.pathsep + t.env["PATH"]
    init(t, "")
    got = run(t, "lua:print(pcall(blit.system, {'openocd', '-f', 'x.cfg'}))")
    t.check("not armed: refused, and the user told", ("A script tried to run openocd: hardware is not armed for scripts" in got, "blit.system: openocd writes to hardware, and hardware is not armed for scripts" in got), (True, True))
    got = run(t, "lua:print(pcall(os.execute, 'openocd -f x.cfg'))")
    t.check("os.execute too", "os.execute: openocd writes to hardware" in got, True)
    got = run(t, "lua:print(pcall(blit.fs.write, '/dev/ttyFAKE0', 'x'))")
    t.check("a device written with blit.fs.write too", "blit.fs.write: /dev/ttyFAKE0 is a device, and hardware is not armed for scripts" in got, True)
    t.check("anything else runs", run(t, "lua:print(blit.system({'echo', 'hi'}).stdout)"), "hi ; ")
    got = run(t, "lua:blit.run('Arm hardware for scripts');lua:print(blit.hardware.armed())")
    t.check("a script cannot arm it", got, "A script tried to arm hardware for scripts: only you can, with Arm hardware for scripts ; false\t0")
    got = run(t, "command:Arm hardware for scripts;lua:local on, left = blit.hardware.armed() print(on, left > 590);lua:print(blit.system({'openocd', '-f', 'x.cfg'}).stdout);frame;statusdump")
    t.check("armed by the user: the script's openocd runs", "true\ttrue ; openocd ran -f x.cfg" in got, True)
    t.check("and the bottom line says so", "hardware armed 10 min" in got, True)
    got = run(t, "command:Arm hardware for scripts;command:Disarm hardware for scripts;lua:print(blit.hardware.armed())")
    t.check("disarmed", got.endswith("Hardware disarmed for scripts ; false\t0"), True)


def test_version_git_and_diagnostics(t):
    # blit.version and blit.has, for a plugin that must work with an older
    # blit; blit.git (nil with git off); and a linter's problems put in the
    # Problems tab with blit.diagnostics.set.
    fresh(t)
    init(t, "")
    got = run(t, "lua:print(type(blit.version), blit.has('lsp.request'), blit.has('GitStatus'), blit.has('nope.x'), blit.has('version>=0.0.0'), blit.git.status())")
    t.check("version, has, and no git status with git off", got, "string\ttrue\ttrue\tfalse\ttrue\tnil")
    got = run(t, "lua:local ns = blit.ns('lint') blit.diagnostics.set(ns, {{ path = 'a.txt', line = 2, col = 1, severity = 2, message = 'two is odd' }}, 'lint');frame;scandump")
    t.check("a linter's problem in the Problems tab", "two is odd" in got and "a.txt:2:1" in got, True)
    got = run(t, "lua:local ns = blit.ns('lint') blit.diagnostics.set(ns, {{ path = 'a.txt', line = 2, message = 'x' }}) blit.diagnostics.clear(ns);frame;scandump")
    t.check("and cleared", "a.txt:2" in got, False)


def test_every_area_s_table_and_tab(t):
    # Each area adds its own table to `blit` (BLIT_LUA, in its luaapi_*.cpp)
    # and its own tab to the side panel (BLIT_PANEL): every one is there,
    # blit.layout knows each tab by its name, and Ctrl+Tab goes through them
    # in the bar's order (a tab's number is its place there).
    fresh(t)
    init(t, "")
    tables = ["ui", "fs", "build", "project", "tests", "panel", "toolbar", "status", "menu", "theme", "plugin", "tree", "doc",
              "complete", "hover", "layout", "quickfix", "secret", "serial", "debug", "vivado", "pane", "share", "git", "lsp", "diagnostics", "async", "http", "tcp", "store", "db", "buffer", "pipe"]
    names = ", ".join("'%s'" % n for n in tables)
    got = run(t, "lua:local gone = {} for _, n in ipairs({%s}) do local k = 0 for _, f in pairs(type(blit[n]) == 'table' and blit[n] or {}) do if type(f) == 'function' then k = k + 1 end end if k == 0 then gone[#gone + 1] = n end end print('missing:' .. table.concat(gone, ' '))" % names)
    t.check("every area's table, with its functions", got, "missing:")
    tabs = ["files", "problems", "git", "profile", "debug", "build", "tests", "targets", "runs", "bookmarks", "notes"]
    got = run(t, "lua:local out = {} for _, n in ipairs({%s}) do blit.layout.set({panel = n}) out[#out + 1] = blit.layout.get().panel.tab end print(table.concat(out, ' '))" % ", ".join("'%s'" % n for n in tabs))
    t.check("every area's tab, by its name", got, " ".join(tabs))
    step = "key:ctrl+Tab;lua:print(blit.layout.get().panel.tab)"
    got = run(t, "key:cmd+shift+e;lua:print(blit.layout.get().panel.tab);" + ";".join([step] * len(tabs)))
    t.check("in the bar's order", got, " ; ".join(tabs + ["files"]))


def test_clean_start(t):
    # blit --clean runs no init.lua and no plugins (to get out of one that
    # breaks blit), and says so.
    fresh(t)
    init(t, 'print("init ran")\n')
    demo(t, 'print("plugin ran")\n')
    out = t.once("frame", os.path.join(t.W, "a.txt"), size="1000x600", args=["--clean"])
    t.check("neither ran, and the start says why", (any("ran" in l and "--clean" not in l for l in out), any("Started with --clean" in l for l in out)), (False, True))


def test_fs_edit(t):
    # blit.fs.edit: several files' texts set at once, all or none (a file not
    # there made; an open one's in its tab, saved or not as it was), one
    # change to files that "Undo the last change to files" takes back.
    fresh(t)
    a, b, c = (os.path.join(t.W, n) for n in ("a.txt", "b.md", "new/c.txt"))
    got = run(t, "lua:print(blit.fs.edit({[%r] = 'ONE\\n', [%r] = '# NOTES\\n', [%r] = 'made\\n'}, 'the rename'));"
                 "lua:print(blit.lines(0, 1, 1)[1], (blit.fs.read(%r):gsub('\\n', '|')), (blit.fs.read(%r):gsub('\\n', '|')));"
                 "command:Undo the last change to files;"
                 "lua:print(blit.lines(0, 1, 1)[1], (blit.fs.read(%r):gsub('\\n', '|')), blit.fs.read(%r) == nil)" % (a, b, c, b, c, b, c))
    t.check("done, the open file in its tab; undone whole", got,
            "true ; ONE\t# NOTES|\tmade| ; Undone: the rename: 2 files changed and 1 file made ; one\t# notes|\ttrue")
    got = run(t, "lua:print(pcall(blit.fs.edit, {[%r] = 'ONE\\n', [%r] = 5}));lua:print(pcall(blit.fs.edit, {{path = %r, text = 'ONE\\n'}, {path = %r}}));lua:print(blit.lines(0, 1, 1)[1])" % (a, b, a, b))
    t.check("one said wrong: refused, and none changed", got, "false\tscript:1: blit.fs.edit: the text for %s is not a string ; false\tscript:1: blit.fs.edit: number 2 in the list is not { path = ..., text = ... }, both strings ; one" % b.replace(t.dir, "~"))
    os.chmod(b, 0o444)
    try:
        got = run(t, "lua:print(blit.fs.edit({[%r] = 'ONE\\n', [%r] = 'x\\n'}));lua:print(blit.lines(0, 1, 1)[1])" % (a, b))
    finally:
        os.chmod(b, 0o644)
    t.check("one that cannot be written: none is", got, "nil\tnothing changed, as 1 file cannot be changed: b.md (read-only) ; one")
