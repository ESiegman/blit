"""Claude Code and other agents: Claude Code's IDE integration as Claude
Code's side sees it (the lock file read, a WebSocket connected with its
token, MCP's tools listed and called: the files open, the problems, the
selection as it changes, a proposed change shown as a diff that a accepts
and r rejects, a shell's CLAUDE_CODE_SSE_PORT), the questions an agent may
ask through --remote-query and `blit --mcp`, and ghost text from a language
server's textDocument/inlineCompletion (tests/fake_lsp.cpp --inline).
"""

import base64
import glob
import hashlib
import json
import os
import socket
import stat
import struct
import subprocess
import time

GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"


def fake_lsp(t):
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    if not os.access(fake, os.X_OK):
        raise RuntimeError("no %s" % fake)
    return fake


def setup(t, more=""):
    t.write("work/.root", "")
    t.write("work/a.cpp", "int main() {\n    UNUSED;\n    return 0;\n}\n")
    t.env["CLAUDE_CONFIG_DIR"] = t.path("claude")
    t.env["BLIT_INSTANCE_SOCKET"] = t.path("sock")
    t.init(
        "blit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"
        "blit.opt.lsp.servers.ruff = { enabled = false }\n"
        'blit.opt.lsp.servers.fakec = { command = { "%s", "--name", "c", "--inline" }, languages = { "cpp" }, roots = { ".root" } }\n' % fake_lsp(t) + more
    )


class Ws:
    """Claude Code's side of the connection: a WebSocket client, masked as a client's frames are."""

    def __init__(self, port, token):
        self.s = socket.create_connection(("127.0.0.1", port), timeout=5)
        key = base64.b64encode(os.urandom(16)).decode()
        req = "GET / HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Protocol: mcp\r\n" % (port, key)
        if token is not None:
            req += "x-claude-code-ide-authorization: %s\r\n" % token
        self.s.sendall((req + "\r\n").encode())
        self.buf = b""
        while b"\r\n\r\n" not in self.buf:
            d = self.s.recv(4096)
            if not d:
                break
            self.buf += d
        head, _, self.buf = self.buf.partition(b"\r\n\r\n")
        lines = head.decode().split("\r\n")
        self.status = lines[0]
        self.headers = dict((l.split(":", 1)[0].lower(), l.split(":", 1)[1].strip()) for l in lines[1:] if ":" in l)
        self.accept_ok = self.headers.get("sec-websocket-accept") == base64.b64encode(hashlib.sha1((key + GUID).encode()).digest()).decode()
        self.notes = []

    def send(self, obj):
        payload = json.dumps(obj).encode()
        mask = os.urandom(4)
        n = len(payload)
        head = bytes([0x81]) + (bytes([0x80 | n]) if n < 126 else bytes([0x80 | 126]) + struct.pack(">H", n) if n < 65536 else bytes([0x80 | 127]) + struct.pack(">Q", n))
        self.s.sendall(head + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(payload)))

    def frame(self, wait):
        """The next whole frame (op, payload), or None within `wait` seconds."""
        self.s.settimeout(wait)
        try:
            while True:
                if len(self.buf) >= 2:
                    n = self.buf[1] & 0x7F
                    at = 2
                    if n == 126 and len(self.buf) >= 4:
                        n, at = struct.unpack(">H", self.buf[2:4])[0], 4
                    elif n == 127 and len(self.buf) >= 10:
                        n, at = struct.unpack(">Q", self.buf[2:10])[0], 10
                    if n < 126 or at > 2:
                        if len(self.buf) >= at + n:
                            op, payload = self.buf[0] & 0x0F, self.buf[at:at + n]
                            self.buf = self.buf[at + n:]
                            return op, payload
                d = self.s.recv(65536)
                if not d:
                    return None
                self.buf += d
        except socket.timeout:
            return None

    def wait_for(self, b, want, limit=15):
        """Turns of blit's main loop until a message `want` is true of comes (notifications kept)."""
        end = time.time() + limit
        while time.time() < end:
            f = self.frame(0.05)
            if f is None:
                b("wait:30")
                continue
            if f[0] != 1:
                continue
            m = json.loads(f[1])
            if want(m):
                return m
            if "id" not in m:
                self.notes.append(m)
        return None

    def call(self, b, n, method, params=None):
        self.send({"jsonrpc": "2.0", "id": n, "method": method, "params": params or {}})
        return self.wait_for(b, lambda m: m.get("id") == n)

    def tool(self, b, n, name, args=None):
        m = self.call(b, n, "tools/call", {"name": name, "arguments": args or {}})
        content = (m or {}).get("result", {}).get("content", [])
        return [c.get("text") for c in content]


def lock(t):
    locks = glob.glob(t.path("claude", "ide", "*.lock"))
    return locks[0] if len(locks) == 1 else None


def test_claude_code(t):
    setup(t, "blit.opt.agents.claude_code = true\n")
    work = t.path("work")
    b = t.blit(t.path("work/a.cpp"), cwd=work)
    b("workdir:%s;frame;wait:200" % work)
    path = lock(t)
    t.check("one lock file, in $CLAUDE_CONFIG_DIR/ide", path is not None, True)
    if path is None:
        return
    t.check("it and its folder: this account's alone", (oct(os.stat(path).st_mode & 0o777), oct(os.stat(os.path.dirname(path)).st_mode & 0o777)), ("0o600", "0o700"))
    info = json.load(open(path))
    t.check(
        "what it says: blit, over ws, a 128-bit token, the folder worked in",
        (info.get("ideName"), info.get("transport"), len(info.get("authToken", "")), work in info.get("workspaceFolders", [])),
        ("blit", "ws", 32, True),
    )
    port, token = int(os.path.basename(path)[:-5]), info["authToken"]

    # (No token, or another: refused before it is a WebSocket.)
    t.check("no token: refused", Ws(port, None).status, "HTTP/1.1 401 Unauthorized")
    t.check("another token: refused", Ws(port, "0" * 32).status, "HTTP/1.1 401 Unauthorized")
    t.check("nobody connected", b.one("idedump").split(" clients ")[1].split(" ")[0], "0")

    c = Ws(port, token)
    t.check("the token: a WebSocket, its accept key right, the subprotocol named", (c.status, c.accept_ok, c.headers.get("sec-websocket-protocol")), ("HTTP/1.1 101 Switching Protocols", True, "mcp"))
    init = c.call(b, 1, "initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "claude-code", "version": "2"}})
    t.check("initialize: blit, with tools", ((init or {}).get("result", {}).get("serverInfo", {}).get("name"), "tools" in (init or {}).get("result", {}).get("capabilities", {})), ("blit", True))
    c.send({"jsonrpc": "2.0", "method": "notifications/initialized"})
    c.send({"jsonrpc": "2.0", "method": "ide_connected", "params": {"pid": os.getpid()}})
    tools = c.call(b, 2, "tools/list")
    names = sorted(x["name"] for x in (tools or {}).get("result", {}).get("tools", []))
    t.check(
        "the tools VS Code's extension offers",
        names,
        sorted(["openFile", "openDiff", "getCurrentSelection", "getLatestSelection", "getOpenEditors", "getWorkspaceFolders", "getDiagnostics", "checkDocumentDirty", "saveDocument", "close_tab", "closeAllDiffTabs"]),
    )
    t.check("connected, and said", b.one("idedump").split(" clients ")[1].split(" ")[0], "1")

    editors = json.loads(c.tool(b, 3, "getOpenEditors")[0])
    t.check("getOpenEditors: the file, in front, saved", [(x["fileName"], x["isActive"], x["isDirty"], x["languageId"]) for x in editors["tabs"]], [(t.path("work/a.cpp"), True, False, "cpp")])
    folders = json.loads(c.tool(b, 4, "getWorkspaceFolders")[0])
    t.check("getWorkspaceFolders: the folder worked in", (folders.get("success"), folders.get("rootPath")), (True, work))

    # The problems (the fake server's, on UNUSED's line).
    diags = []
    for k in range(40):
        diags = json.loads(c.tool(b, 100 + k, "getDiagnostics")[0])
        if diags:
            break
        b("wait:100")
    flat = [(d["uri"], x["message"], x["severity"], x["range"]["start"]["line"]) for d in diags for x in d["diagnostics"]]
    t.check("getDiagnostics: the language server's problem, its line from 0", ("file://" + t.path("work/a.cpp"), "Expression value is unused", "Warning", 1) in flat or flat, True)
    only = json.loads(c.tool(b, 5, "getDiagnostics", {"uri": "file://" + t.path("work/other.cpp")})[0])
    t.check("getDiagnostics of another file: none", only, [])

    # The selection: asked for, and told as it changes.
    sel = json.loads(c.tool(b, 6, "getCurrentSelection")[0])
    t.check("getCurrentSelection: the cursor, empty", (sel.get("success"), sel.get("filePath"), sel["selection"]["start"], sel["selection"]["isEmpty"]), (True, t.path("work/a.cpp"), {"line": 0, "character": 0}, True))
    c.notes.clear()
    b("key:down;key:shift+end;frame")
    note = c.wait_for(b, lambda m: m.get("method") == "selection_changed" and not m["params"]["selection"]["isEmpty"])
    t.check(
        "selection_changed: the line selected, bytes from 0, the end just after",
        note and (note["params"]["text"], note["params"]["selection"]["start"], note["params"]["selection"]["end"], note["params"]["fileUrl"]),
        ("    UNUSED;", {"line": 1, "character": 0}, {"line": 1, "character": 11}, "file://" + t.path("work/a.cpp")),
    )
    latest = json.loads(c.tool(b, 7, "getLatestSelection")[0])
    t.check("getLatestSelection: the same", latest.get("text"), "    UNUSED;")
    b("key:right;text:x;frame")
    dirty = json.loads(c.tool(b, 8, "checkDocumentDirty", {"filePath": t.path("work/a.cpp")})[0])
    t.check("checkDocumentDirty: typed in", (dirty.get("success"), dirty.get("isDirty")), (True, True))
    saved = json.loads(c.tool(b, 9, "saveDocument", {"filePath": t.path("work/a.cpp")})[0])
    t.check("saveDocument: saved", (saved.get("success"), open(t.path("work/a.cpp")).read().splitlines()[1]), (True, "    UNUSED;x"))
    t.check("not open: said", json.loads(c.tool(b, 10, "checkDocumentDirty", {"filePath": t.path("work/none.cpp")})[0]), {"success": False, "message": "Document not open: " + t.path("work/none.cpp")})

    # openDiff: answered only once the change is accepted (a) or rejected (r), or its tab closed.
    proposal = "int main() {\n    return 1;\n}\n"
    def diff(n, name, file="a.cpp"):
        c.send({"jsonrpc": "2.0", "id": n, "method": "tools/call", "params": {"name": "openDiff", "arguments": {
            "old_file_path": t.path("work", file), "new_file_path": t.path("work", file), "new_file_contents": proposal, "tab_name": name}}})
        for _ in range(100):
            if "%s waiting" % file in b.one("idedump"):
                return True
            b("wait:30")
        return False
    t.check("openDiff: a diff tab, waiting", diff(20, "✻ [Claude Code] a.cpp (1) ⧉"), True)
    t.check("no answer yet", c.frame(0.3), None)
    t.check("the diff shows the change", "+    return 1;" in b.one("docdump:40"), True)
    b("key:a")
    m = c.wait_for(b, lambda m: m.get("id") == 20)
    t.check("a: FILE_SAVED, with the text to write", [x["text"] for x in m["result"]["content"]] if m else m, ["FILE_SAVED", proposal])
    t.check("accepted", "a.cpp accepted" in b.one("idedump"), True)
    t.check("close_tab: TAB_CLOSED, and gone", (c.tool(b, 21, "close_tab", {"tab_name": "✻ [Claude Code] a.cpp (1) ⧉"}), "a.cpp" in b.one("idedump")), (["TAB_CLOSED"], False))
    diff(22, "two")
    b("key:r")
    m = c.wait_for(b, lambda m: m.get("id") == 22)
    t.check("r: DIFF_REJECTED", [x["text"] for x in m["result"]["content"]] if m else m, ["DIFF_REJECTED"])
    t.check("closeAllDiffTabs", c.tool(b, 23, "closeAllDiffTabs"), ["CLOSED_1_DIFF_TABS"])
    diff(24, "three")
    b("command:Close the tab")
    m = c.wait_for(b, lambda m: m.get("id") == 24)
    t.check("the tab closed: DIFF_REJECTED", [x["text"] for x in m["result"]["content"]] if m else m, ["DIFF_REJECTED"])
    t.check("a new file: shown as one, and accepted", diff(25, "four", "new.cpp") and "a new file" in b.one("docdump:40"), True)
    b("command:Accept the change Claude Code proposed")
    m = c.wait_for(b, lambda m: m.get("id") == 25)
    t.check("...by the command", [x["text"] for x in m["result"]["content"]][0] if m else m, "FILE_SAVED")
    t.check("an unknown method", (c.call(b, 26, "frobnicate") or {}).get("error", {}).get("code"), -32601)

    # A shell of blit's: `claude` there finds this blit.
    out = b.one("term:%s;text:echo port=$CLAUDE_CODE_SSE_PORT ide=$ENABLE_IDE_INTEGRATION;key:Return;termwait:ide=true;termtext" % work)
    t.check("a terminal's shell: CLAUDE_CODE_SSE_PORT and ENABLE_IDE_INTEGRATION", "port=%d ide=true" % port in out, True)

    # Gone: its diffs with it; blit gone: its lock file with it.
    diff(27, "five")
    c.s.close()
    for _ in range(100):
        if b.one("idedump").endswith("clients 0"):
            break
        b("wait:30")
    t.check("a connection gone: its diff tabs closed", b.one("idedump").split(" clients ")[1], "0")
    b.close()
    t.check("blit gone: the lock file too", glob.glob(t.path("claude", "ide", "*.lock")), [])


def test_claude_code_off(t):
    setup(t, "blit.opt.agents.claude_code = false\n")
    b = t.blit(t.path("work/a.cpp"), cwd=t.path("work"))
    b("frame;wait:100")
    t.check("off: no server, no lock file", (b.one("idedump"), glob.glob(t.path("claude", "ide", "*"))), ("off", []))
    out = b.one("term:%s;text:echo port=[$CLAUDE_CODE_SSE_PORT];key:Return;termwait:port=[];termtext" % t.path("work"))
    t.check("...and nothing in a shell's environment", "port=[]" in out, True)


def test_claude_code_there(t):
    """A folder on another machine (tests/fake-ssh.sh standing in for ssh):
    the lock file is written there, by blit's agent, its port one the agent
    listens on and passes back to blit, and paths are that machine's."""
    setup(t, "blit.opt.agents.claude_code = true\nblit.opt.lsp.enabled = false\n")
    home = t.path("there")
    t.write("there/work/b.txt", "far\n")
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": home})
    work = os.path.join(home, "work")
    b = t.blit(cwd=t.path("work"))
    try:
        b("folder:ssh://box%s;remotewait;open:ssh://box%s/b.txt;remotewait;frame" % (work, work))
        there = None
        end = time.time() + 20
        while there is None and time.time() < end:
            for p in glob.glob(t.path("claude", "ide", "*.lock")):
                info = json.load(open(p))
                if work in info.get("workspaceFolders", []):
                    there = (p, info)
            b("wait:50")
        t.check("a lock file for the folder there, with its path there", there is not None, True)
        if there is None:
            return
        p, info = there
        t.check("written by the agent there, as this account's alone", (info.get("pid") != os.getpid(), oct(os.stat(p).st_mode & 0o777)), (True, "0o600"))
        port = int(os.path.basename(p)[:-5])
        t.check("refused without the token, there too", Ws(port, None).status, "HTTP/1.1 401 Unauthorized")
        c = Ws(port, info["authToken"])
        t.check("connected through the agent", c.status, "HTTP/1.1 101 Switching Protocols")
        c.call(b, 1, "initialize", {"protocolVersion": "2025-06-18", "capabilities": {}})
        editors = json.loads((c.tool(b, 2, "getOpenEditors") or ["{}"])[0])
        t.check("getOpenEditors: the file, as a path there", [x["fileName"] for x in editors.get("tabs", [])], [os.path.join(work, "b.txt")])
        t.check("connected, and counted", b.one("idedump").split(" clients ")[1].split(" ")[0], "1")
        b.close()
        left = [q for q in glob.glob(t.path("claude", "ide", "*.lock")) if work in json.load(open(q)).get("workspaceFolders", [])]
        t.check("blit gone: the lock file there too", left, [])
    finally:
        b.close()
        subprocess.run(["pkill", "-9", "-f", os.path.join(home, ".cache", "blit", "blit-agent")])


def ask(t, b, args):
    p = subprocess.Popen([t.binary] + args, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=t.env, text=True)
    end = time.time() + 30
    while p.poll() is None and time.time() < end:
        b("wait:50")
    if p.poll() is None:
        p.kill()
    out = p.stdout.read()
    p.wait()
    return p.returncode, out.strip()


def test_agent_queries(t):
    setup(t)
    b = t.blit(t.path("work/a.cpp"), cwd=t.path("work"))
    b("workdir:%s;frame;wait:200" % t.path("work"))
    for _ in range(40):
        rc, out = ask(t, b, ["--remote-query", "problems"])
        files = json.loads(out).get("files", []) if rc == 0 else []
        if files:
            break
        b("wait:100")
    t.check("problems: the language server's, by file", [(f["uri"], "Expression value is unused" in [x["message"] for x in f["diagnostics"]]) for f in files], [("file://" + t.path("work/a.cpp"), True)])
    rc, out = ask(t, b, ["--remote-query", "debug"])
    t.check("debug: no session, idle", (rc, json.loads(out).get("state")), (0, "idle"))
    rc, out = ask(t, b, ["--remote-query", "fault"])
    t.check("fault: none", (rc, json.loads(out).get("ok")), (0, True))
    rc, out = ask(t, b, ["--remote-query", "waves:100"])
    t.check("waves: none open, said", (rc, json.loads(out).get("note")), (0, "no wave tab is open"))
    rc, out = ask(t, b, ["--remote-query", "weather"])
    t.check("an unknown one: the list", (rc, "problems, debug, fault" in out), (1, True))

    # blit --mcp: those questions as an MCP server's tools, on stdin and stdout.
    p = subprocess.Popen([t.binary, "--mcp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=t.env, text=True, bufsize=1)

    def mcp(n, method, params=None):
        p.stdin.write(json.dumps({"jsonrpc": "2.0", "id": n, "method": method, "params": params or {}}) + "\n")
        p.stdin.flush()
        import threading
        got = []
        r = threading.Thread(target=lambda: got.append(p.stdout.readline()))
        r.start()
        end = time.time() + 20
        while r.is_alive() and time.time() < end:
            b("wait:50")
        r.join(5)
        return json.loads(got[0]) if got and got[0] else None

    init = mcp(1, "initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "test"}})
    t.check("--mcp: initialize", ((init or {}).get("result", {}).get("serverInfo", {}).get("name")), "blit")
    tools = [x["name"] for x in (mcp(2, "tools/list") or {}).get("result", {}).get("tools", [])]
    t.check("its tools: read only (no command tool without --mcp-commands)", ("blit_debug_state" in tools, "blit_fault_report" in tools, "blit_waves" in tools, "blit_run_command" in tools), (True, True, True, False))
    r = mcp(3, "tools/call", {"name": "blit_problems", "arguments": {}})
    text = (r or {}).get("result", {}).get("content", [{}])[0].get("text", "{}")
    t.check("a tool called: the running blit's answer", "Expression value is unused" in text, True)
    p.stdin.close()
    p.wait(10)


def test_ghost_text(t):
    setup(t, "blit.opt.lsp.completion = false\n")  # (the completion list, open, would have Tab first)
    b = t.blit(t.path("work/a.cpp"), cwd=t.path("work"))
    b("workdir:%s;frame;lspwait" % t.path("work"))
    b("key:down;key:down;key:end;key:Return;text:foo;frame")
    t.check("asked for as typing pauses: the first suggestion, of two", b.one("ghostdump"), "_ghost(1, 2); (1/2)")
    b("key:alt+]")
    t.check("Alt+] the next (a snippet: its placeholders' text)", b.one("ghostdump"), "other(x) { } (2/2)")
    b("key:alt+[;key:Tab")
    t.check("Tab takes it: what it replaces too", "foo_ghost(1, 2);|" in b.one("docdump:2"), True)
    t.check("and it is gone", b.one("ghostdump"), "none")
    b("text:z;frame")
    t.check("typed again: asked again (the word typed is what it replaces: the rest shown)", b.one("ghostdump"), "_ghost(1, 2); (1/2)")
    b("key:Escape")
    t.check("Esc lets it go", b.one("ghostdump"), "none")
    b("text:q;frame")
    b.one("ghostdump")
    b("key:left")
    t.check("the cursor moved: gone", b.one("ghostdump"), "none")


def test_ghost_text_off(t):
    setup(t, 'blit.opt.lsp.inline_completion = false\n')
    b = t.blit(t.path("work/a.cpp"), cwd=t.path("work"))
    b("workdir:%s;frame;lspwait" % t.path("work"))
    b("key:down;key:end;key:Return;text:foo;frame;wait:400")
    t.check("off: none asked for", b.one("ghostdump"), "none")
