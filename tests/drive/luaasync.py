"""Lua that waits without callbacks (blit.async), through the real key and
text events: tasks that wait for programs, timers, files, builds, web
pages and TCP connections, watches of files and folders, and what ends
them. The web server and the TCP one are this suite's own, on 127.0.0.1.
"""

import functools
import http.server
import json
import os
import re
import shutil
import socketserver
import threading

import drive

OFF = "blit.opt.lsp.enabled = false blit.opt.git.enabled = false "


class Web(http.server.BaseHTTPRequestHandler):
    """/page, /echo (what was asked, as JSON), /moved, /big, /slow (answers
    in a minute, or more in a slow build), anything else 404."""

    protocol_version = "HTTP/1.1"
    asked = []

    def answer(self):
        body = self.rfile.read(int(self.headers.get("Content-Length") or 0))
        path = self.path.split("?")[0]
        Web.asked.append(path)
        code, head, out = 200, {"Content-Type": "text/plain"}, b"the page\n"
        if path == "/echo":
            head = {"Content-Type": "application/json", "X-Two": "a: b"}
            out = json.dumps({"method": self.command, "path": self.path, "body": body.decode(), "type": self.headers.get("Content-Type"), "mine": self.headers.get("X-Mine")}).encode()
        elif path == "/moved":
            code, head = 302, {"Location": "/page"}
        elif path == "/big":
            out = b"x" * 5000
        elif path == "/slow":
            threading.Event().wait(60 * drive.SLOWDOWN)
        elif path != "/page":
            code, out = 404, b"nothing here\n"
        try:
            self.send_response(code)
            for k, v in head.items():
                self.send_header(k, v)
            self.send_header("Content-Length", str(len(out)))
            self.end_headers()
            if self.command != "HEAD":
                self.wfile.write(out)
        except OSError:
            pass  # (the one that asked was stopped)

    do_GET = do_POST = do_PUT = do_HEAD = answer

    def log_message(self, *args):
        pass


class Lines(socketserver.StreamRequestHandler):
    """A line protocol: "hello NAME" is greeted, "bytes" answered with six
    bytes, "bye" with two lines and the end; anything else is said back."""

    def handle(self):
        for line in self.rfile:
            word = line.decode().strip()
            if word == "bye":
                self.wfile.write(b"so long\nand thanks")
                return
            if word == "quiet":
                continue
            self.wfile.write(b"\x00\x01\x02abc" if word == "bytes" else ("hi %s\r\n" % word[6:]).encode() if word.startswith("hello ") else line)


class LinesServer(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True


def serve(server):
    server.daemon_threads = True
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server.server_address[1]


@functools.cache
def ports():
    """The web server's port, the TCP one's, and one that refuses: 1, which
    nobody listens on. (A socket bound and never listening refuses on Linux,
    but a Mac answers nothing there, and the connection times out.)"""
    return serve(http.server.ThreadingHTTPServer(("127.0.0.1", 0), Web)), serve(LinesServer(("127.0.0.1", 0), Lines)), 1


def fresh(t, lua="", plugin=None):
    for d in ("config", "data", "work"):
        shutil.rmtree(t.path(d), ignore_errors=True)
        os.makedirs(t.path(d))
    t.write("work/a.txt", "one\ntwo\nthree\n")
    names = 'local WEB, PORT, SHUT = "http://127.0.0.1:%d", %d, %d ' % ports()
    t.write("config/init.lua", OFF + names + lua)
    t.env.update({"XDG_DATA_HOME": t.path("data"), "no_proxy": "127.0.0.1", "NO_PROXY": "127.0.0.1"})
    t.env["BLIT_INIT"] = t.path("config", "init.lua")
    if plugin is not None:
        t.write("data/blit/plugins/demo/plugin/demo.lua", names + plugin)


def run(t, script="luawait"):
    out = t.once("frame;" + script, t.path("work", "a.txt"), size="1000x600", cwd=t.path("work"))
    keep = [l for l in out if not l.startswith(("stack traceback:", "\t", "guard", "blit: No language server for ", "blit: Unloaded "))]
    return " ; ".join(re.sub(r"^blit: ", "", l).replace(t.dir, "~") for l in keep)


def lua(t, code, script="luawait"):
    fresh(t, code)
    return run(t, script)


# ---------------------------------------------------------------- the whole of it

BUILDS = 'blit.build.add("Here", {detect = "a.txt", tasks = {{name = "Good", cmd = "sh ./good.sh"}, {name = "Long", cmd = "sh ./long.sh"}}})\n'

ALL_THREE = (
    BUILDS
    + """blit.async(function()
  local page = blit.http.get(WEB .. "/page")
  print("page", page.status, blit.trim(page.body))
  blit.async(function() blit.async.sleep(50) blit.fs.write("ready.txt", "now") end)
  print("file", blit.async.file("ready.txt"), blit.fs.read("ready.txt"))
  local b = blit.async.build("Good")
  print("build", b.ok, b.status)
end)
"""
)


def test_page_file_build(t):
    fresh(t, ALL_THREE)
    t.write("work/good.sh", "echo built\n")
    t.check("a page fetched, a file waited for and a build run, in one function with no callback", run(t), "page\t200\tthe page ; file\tready.txt\tnow ; build\ttrue\t0")


def test_build_from_init(t):
    fresh(t, BUILDS + 'blit.on("BuildDone", function(e) print(e.match, e.data.status) end) blit.build.run("Good")\n')
    t.write("work/good.sh", "exit 4\n")
    t.check("blit.build.run in init.lua, before there is a window: run once blit has started", run(t, "buildwait;luawait:50"), "Good\t4")


def test_unloading_cancels_all_three(t):
    plugin = (
        BUILDS
        + """blit.async(function() blit.http.get(WEB .. "/slow", {timeout = 3600000}) print("fetched?") end)
blit.async(function() blit.async.file("never.txt") print("filed?") end)
blit.async(function() blit.async.build("Long") print("built?") end)
blit.async(function()
  local tidy <close> = setmetatable({}, {__close = function() print("tidied") end})
  blit.async.sleep(60000)
end)
"""
    )
    fresh(t, plugin=plugin)
    # The build says it runs, then says so when it is ended.
    t.write("work/long.sh", "echo $$ > pid\ntrap 'echo ended > ended; exit 1' TERM HUP INT\nwhile :; do sleep 0.05; done\n")
    Web.asked.clear()
    got = run(
        t,
        "luawait:1500;lua:print(blit.fs.exists('pid'));lua:blit.plugin.unload('demo');lua:blit.fs.write('never.txt', 'x');luawait;luadump",
    )
    t.check("unloading a plugin cancels its page, its file, its build and its timer", got, "file ; tidied ; lua | maps 0 | commands 9 | handlers 0 | timers 0 | floats 0 | toasts 3")
    t.check("the page had been asked for", "/slow" in Web.asked, True)
    pid = int(open(t.path("work", "pid")).read())
    t.check("the build's program is gone", gone(pid), True)


def gone(pid):
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return True
    return False


# ---------------------------------------------------------------- tasks


def test_waits(t):
    t.check("sleep, and what runs meanwhile", lua(t, "blit.async(function() print(1) blit.async.sleep(30) print(3) end) print(2)"), "1 ; 2 ; 3")
    t.check(
        "a program: its answer, or nil when the time is up",
        lua(
            t,
            'blit.async(function() local r = blit.async.system({"sh", "-c", "cat; exit 3"}, {stdin = "fed"}) print(r.code, r.stdout) print(blit.async.system({"sleep", "20"}, {timeout = 50})) print(blit.async.system({"nothere-at-all"}).code) end)',
        ),
        "3\tfed ; nil\ttimed out ; -1",
    )
    t.check(
        "an event, with a pattern and with a time",
        lua(t, 'blit.async(function() local e = blit.async.event("User", {pattern = "Mine"}) print(e.match, e.data) print(blit.async.event({"User", "BufEnter"}, {timeout = 20})) end) blit.emit("Other", 1) blit.emit("Mine", 2)'),
        "Mine\t2 ; nil\ttimed out",
    )
    t.check(
        "anything that takes a function to call",
        lua(t, 'blit.async(function() print(blit.async.wait(function(done) blit.defer(10, function() done("a", nil, "c") end) end)) print(blit.async.wait(function(done) done(1) done(2) end)) print(blit.async.wait(function() return function() print("off") end end, {timeout = 10})) end)'),
        "a\tnil\tc ; 1 ; off ; nil\ttimed out",
    )
    t.check(
        "a task waited for by another: what it gave, its state",
        lua(t, 'local a = blit.async(function(x) blit.async.sleep(10) return x, "two" end, 7) blit.async(function() print(a:state()) print(a:wait()) print(a:state(), a:wait()) print(blit.async.current():state()) end) print(blit.async.current())'),
        "running ; nil ; 7\ttwo ; done\t7\ttwo ; running",
    )
    t.check(
        "all: several at once, each one's answer in its place",
        lua(t, 'blit.async(function() local r = blit.async.all({function() blit.async.sleep(40) return "slow" end, function() return "quick" end, blit.async(function() return "task" end)}) print(r[1], r[2], r[3], r.n) print(blit.async.all({function() blit.async.sleep(60000) end}, {timeout = 10})) end)'),
        "slow\tquick\ttask\t3 ; nil\ttimed out",
    )
    t.check(
        "a build that is not there, and one that takes too long (it is stopped)",
        lua(t, BUILDS + 'blit.fs.write("long.sh", "exec sleep 60") blit.async(function() print(blit.async.build("Nope")) print(blit.async.build("Long", {timeout = 300})) end)'),
        "nil\tit did not start ; nil\ttimed out",
    )


def test_wrong(t):
    t.check("waiting outside a task: said so, with the line", lua(t, "\nblit.async.sleep(1)"), "init.lua:2: blit.async.sleep: only a task can wait: blit.async(function() ... end)")
    t.check("a task that fails: its line", lua(t, "blit.async(function()\nblit.async.sleep(5)\nlocal x = nil + 1 end) print('on')"), "on ; a task: init.lua:3: attempt to perform arithmetic on a nil value")
    t.check(
        "a task's error goes to the one that waits for it",
        lua(t, 'blit.async(function() local a = blit.async(function() blit.async.sleep(5) error("oh", 0) end) print(pcall(a.wait, a)) print(a:state()) print(pcall(blit.async.all, {function() blit.async.sleep(5) error("no", 0) end, function() blit.async.sleep(60000) end})) end)'),
        "false\toh ; failed ; false\tno",
    )
    t.check("wrong options", lua(t, 'print(pcall(blit.async, 3)) blit.async(function() print(pcall(blit.async.sleep, "x")) print(pcall(blit.async.file, "f", {timeout = -1})) end)'), "false\tblit.async: a function is wanted ; false\tblit.async.sleep: milliseconds, a whole number, are wanted ; false\tblit.async.file: timeout is milliseconds, a whole number")
    t.check("no waiting inside a sort", lua(t, "blit.async(function() print((select(2, pcall(table.sort, {2, 1}, function() blit.async.sleep(1) end)))) end)").endswith("a task cannot wait inside a function that Lua's library calls (a sort's, a gsub's) or a __close"), True)
    got = lua(t, "blit.opt.script.timeout_ms = 100 blit.async(function()\nblit.async.sleep(5)\nwhile true do end end) blit.async(function() blit.async.sleep(20) print('the other one goes on') end)")
    t.check("a task that never ends is stopped, the others go on", ("init.lua:3" in got, "the other one goes on" in got), (True, True))


def test_cancel(t):
    t.check(
        "cancel: what it waits for is called off, its <close> variables closed",
        lua(
            t,
            'local a = blit.async(function() local c <close> = setmetatable({}, {__close = function() print("closed") end}) blit.async.system({"sh", "-c", "sleep 0.3; echo late > late"}) print("no") end) blit.async(function() blit.async.sleep(20) print(a:cancel(), a:state(), a:cancel()) print(a:wait()) blit.async.sleep(500) print(blit.fs.exists("late")) end)',
        ),
        "closed ; true\tcancelled\tfalse ; nil\tcancelled ; nil",
    )
    t.check("a task that cancels itself", lua(t, 'local t = blit.async(function() blit.async.current():cancel() print("no") end) print(t:state())'), "cancelled")
    fresh(t, plugin='blit.command("Go", function() return blit.async(function() blit.async.sleep(60000) end) end) return blit.async(function() blit.async.sleep(60000) end)')
    t.check("a plugin's tasks started later, from its command, go with it too", run(t, "text::Go;key:Return;lua:blit.plugin.unload('demo');luawait:20;luadump"), "lua | maps 0 | commands 9 | handlers 0 | timers 0 | floats 0 | toasts 1")
    fresh(t, plugin="blit.async(function() blit.async.sleep(20) print('from ' .. blit.plugin.name()) end)")
    t.check("a task is its plugin's after a wait too", run(t), "from demo")


# ---------------------------------------------------------------- the network


def test_http(t):
    t.check(
        "post: headers and JSON sent, the answer's headers and JSON read",
        lua(t, 'blit.async(function() local r = blit.http.post(WEB .. "/echo?q=1", {json = {a = {1, 2}}, headers = {["X-Mine"] = "yes"}}) local j = r:json() print(r.status, r.ok, r.headers["x-two"], j.method, j.path, j.body, j.type, j.mine) end)'),
        '200\ttrue\ta: b\tPOST\t/echo?q=1\t{"a":[1,2]}\tapplication/json\tyes',
    )
    t.check(
        "other methods, a page that is not there, one that moved",
        lua(
            t,
            'blit.async(function() print(blit.http.request("PUT", WEB .. "/echo", {body = "@x"}):json().body) print(blit.http.request("HEAD", WEB .. "/page").status) local r = blit.http.get(WEB .. "/no") print(r.status, r.ok, blit.trim(r.body)) r = blit.http.get(WEB .. "/moved") print(r.status, r.url == WEB .. "/page") print(blit.http.get(WEB .. "/moved", {follow = false}).status) end)',
        ),
        "@x ; 200 ; 404\tfalse\tnothing here ; 200\ttrue ; 302",
    )
    got = lua(
        t,
        'blit.async(function() print(blit.http.get(WEB .. "/big", {max_bytes = 1000})) print(blit.http.get(WEB .. "/slow", {timeout = 200})) print(blit.http.get("http://127.0.0.1:" .. SHUT .. "/")) print(pcall(blit.http.get, "file:///etc/passwd")) end)',
    ).split(" ; ")
    t.check("too large, too slow, nobody there, not a web address: each said", [bool(re.search(p, g)) for p, g in zip(("^nil\t.*(large|more than)", "^nil\t.*(time|ms)", "^nil\t.*(connect|refused)", "^false\t.*http"), got)] if len(got) == 4 else got, [True] * 4)
    t.check("with a function to call, as before", lua(t, 'local id = blit.http.get(WEB .. "/page", function(r) print(r.status) end) print(math.type(id)) blit.kill(blit.http.get(WEB .. "/slow", {}, function(r, why) print(r, why ~= nil) end))').split(" ; ")[0], "integer")
    got = lua(t, 'blit.async(function() blit.http.get(WEB:gsub("//", "//me:secret@") .. "/page?token=abc") end)', "luawait;command:Show the network log;lua:print((blit.text(blit.buf()):gsub('\\n', ' ')))")
    t.check("in the network log, without its query or its name and password", ("/page" in got, "secret" in got, "token" in got), (True, False, False))


def test_no_curl(t):
    fresh(t, 'blit.async(function() print(blit.http.get(WEB .. "/page")) print("goes on") end)')
    bin_ = t.path("bin")
    os.makedirs(bin_, exist_ok=True)
    was = t.env.get("PATH")
    t.env["PATH"] = bin_
    got = run(t)
    if was is None:
        del t.env["PATH"]
    else:
        t.env["PATH"] = was
    t.check("no curl: named, and the script goes on", ("curl" in got, got.startswith("nil\t"), got.endswith("goes on")), (True, True, True))


def test_tcp(t):
    t.check(
        "a line, some bytes, what has come, the rest until the other end closes",
        lua(
            t,
            'blit.async(function() local c <close> = blit.tcp.connect("127.0.0.1", PORT) print(c:write("hello you\\n")) print(c:read("line")) c:write("bytes\\n") print(#c:read(3), c:read(3)) c:write("again\\n") print(blit.trim(c:read())) c:write("bye\\n") print(c:read("line")) print(c:read("all")) print(c:read()) print(c:write("x")) end)',
        ),
        "true ; hi you ; 3\tabc ; again ; so long ; and thanks ; nil\tclosed ; nil\tclosed",
    )
    got = lua(
        t,
        'blit.async(function() print(blit.tcp.connect("127.0.0.1", SHUT)) local c = blit.tcp.connect("127.0.0.1", PORT) c:write("quiet\\n") print(c:read("line", {timeout = 30})) c:close() print(c:read()) end)',
    )
    t.check("nobody there, nothing said in time, closed here", got.split(" ; ", 1)[1:] + ["refused" in got.lower()], ["nil\ttimed out ; nil\tclosed", True])
    t.check("a connection with a function to call", lua(t, 'blit.tcp.connect("127.0.0.1", PORT, function(c) blit.async(function() c:write("hello f\\n") print(c:read("line")) end) end)'), "hi f")
    got = lua(t, 'blit.async(function() print(pcall(blit.tcp.connect, "127.0.0.1", 6666)) end)')
    t.check("a debug probe's port waits for the hardware to be armed", ("hardware" in got.lower(), "\ttrue" in got), (True, False))


# ---------------------------------------------------------------- files and folders


def test_watch(t):
    t.check(
        "a folder: what was made, changed and deleted in it, below it too when asked",
        lua(
            t,
            """local function say(list) table.sort(list, function(a, b) return a.path < b.path end) for _, c in ipairs(list) do print(c.type, c.path:match("[^/]*$"), c.dir) end end
blit.fs.mkdir("d/in") blit.fs.write("d/old", "1")
blit.async(function()
  local w <close> = blit.fs.watch("d", {recursive = true})
  blit.async.sleep(300)
  blit.fs.write("d/in/new", "1") say(w:next({timeout = 5000}))
  blit.fs.write("d/old", "longer") say(w:next({timeout = 5000}))
  os.remove("d/old") say(w:next({timeout = 5000}))
  print(w:next({timeout = 20}))
  w:stop() print(w:next())
end)""",
        ),
        "created\tnew\tnil ; changed\told\tnil ; deleted\told\tnil ; nil\ttimed out ; nil\tstopped",
    )
    t.check(
        "one file, with a function to call; stopped, no more calls",
        lua(t, 'local w w = blit.fs.watch("a.txt", function(list) print(#list, list[1].type) w:stop() blit.fs.write("a.txt", "again, longer") end) blit.defer(300, function() blit.fs.write("a.txt", "x") end)', "luawait:1500"),
        "1\tchanged",
    )
    t.check(
        "a file waited for: there already, changed, in a folder that is not there yet",
        lua(
            t,
            'blit.async(function() print(blit.async.file("a.txt", {timeout = 5000})) blit.defer(200, function() blit.fs.write("a.txt", "new text") end) print(blit.async.file("a.txt", {change = true, timeout = 5000})) blit.defer(50, function() blit.fs.mkdir("x/y") blit.fs.write("x/y/z", "1") end) print(blit.async.file("x/y/z", {timeout = 8000})) print(blit.async.file("no", {timeout = 50})) end)',
        ),
        "a.txt ; a.txt ; x/y/z ; nil\ttimed out",
    )
    fresh(t, plugin='blit.fs.watch("a.txt", function() print("told") end)')
    t.check("a plugin's watch goes with it", run(t, "luawait:300;lua:blit.plugin.unload('demo');lua:blit.fs.write('a.txt', 'other');luawait:400"), "")
    got = lua(t, "local n = 0 for i = 1, 300 do local ok, why = pcall(blit.fs.watch, 'a.txt', print) if not ok then print(i, why) break end end", "frame")
    t.check("no more than 256 at once", got.startswith("257\t"), True)


def test_there(t):
    home = t.path("there")
    t.write("there/work/a.txt", "one\n")
    t.write("home/.ssh/config", "Host box\n    HostName example.invalid\n")
    fresh(t, 'blit.async(function() local dir = "ssh://box%s/work" blit.async.system({"sh", "-c", "(sleep 0.5; echo done > %s/work/ready) &"}) print((blit.async.file(dir .. "/ready", {timeout = 20000}) or "never"):sub(1, 10)) end)' % (home, home))
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": home, "BLIT_FAKE_DOWN": t.path("down")})
    out = t.once("frame;remotewait;luawait:8000", "ssh://box%s/work/a.txt" % home, size="1000x600")
    t.check("a file on another machine, over ssh", [l for l in out if "ssh://" in l or "never" in l], ["blit: ssh://box/"])
