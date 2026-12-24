"""Network requests written as text (src/app/appnetpad.cpp): the one at the
cursor of a .http file sent, its answer beside it. HTTP, a WebSocket (over
TLS too), TCP and UDP, each to a server of this suite's own on 127.0.0.1;
secrets from a stand-in for the keychain (tests/fake-secret-tool.sh).
"""

import base64
import hashlib
import http.server
import json
import os
import re
import shutil
import socket
import socketserver
import ssl
import struct
import subprocess
import threading

import drive

ENTER = "key:cmd+Return" if drive.sys.platform == "darwin" else "key:ctrl+Return"
INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
SECRET = "hush/4\"7"


class Web(http.server.BaseHTTPRequestHandler):
    """/echo (what was asked, as JSON), /moved, /bytes, /slow; /chat is a
    WebSocket that says each message back, and closes at "bye"."""

    protocol_version = "HTTP/1.1"

    def answer(self):
        body = self.rfile.read(int(self.headers.get("Content-Length") or 0))
        path = self.path.split("?")[0]
        self.server.asked.append((self.command, self.path, dict(self.headers), body))
        if path == "/chat":
            return self.chat()
        code, head, out = 200, {"Content-Type": "application/json"}, b""
        if path == "/echo":
            out = json.dumps({"method": self.command, "body": body.decode(), "key": self.headers.get("X-Key"), "auth": self.headers.get("Authorization")}).encode()
        elif path == "/moved":
            code, head = 302, {"Location": "/echo"}
        elif path == "/bytes":
            head, out = {"Content-Type": "application/octet-stream"}, bytes(range(20))
        elif path == "/slow":
            self.server.over.wait(60)
        else:
            code, out = 404, b"nothing here\n"
        try:
            self.send_response(code)
            for k, v in head.items():
                self.send_header(k, v)
            self.send_header("Content-Length", str(len(out)))
            self.end_headers()
            self.wfile.write(out)
        except OSError:
            pass  # (the one that asked was stopped)

    do_GET = do_POST = answer

    def chat(self):
        accept = base64.b64encode(hashlib.sha1((self.headers["Sec-WebSocket-Key"] + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()).decode()
        self.close_connection = True
        w = lambda b: (self.wfile.write(b), self.wfile.flush())
        w(("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n" % accept).encode())
        while True:
            head = self.rfile.read(2)
            if len(head) < 2:
                return
            op, n = head[0] & 15, head[1] & 127
            if n == 126:
                n = struct.unpack(">H", self.rfile.read(2))[0]
            mask = self.rfile.read(4)
            data = bytes(c ^ mask[i % 4] for i, c in enumerate(self.rfile.read(n)))
            self.server.asked.append(("ws", op, head[1] >> 7, data))
            if op == 8:
                return w(bytes([0x88, len(data)]) + data)
            if data == b"bye":
                return w(bytes([0x88, 6]) + struct.pack(">H", 1000) + b"done")
            data = b"echo " + data if op == 1 else data[::-1]
            w(bytes([0x80 | op, len(data)]) + data)

    def log_message(self, *args):
        pass


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self, context=None):
        super().__init__(("127.0.0.1", 0), Web)
        self.asked, self.over = [], threading.Event()
        if context:
            self.socket = context.wrap_socket(self.socket, server_side=True)
        threading.Thread(target=self.serve_forever, daemon=True).start()

    port = property(lambda self: self.server_address[1])

    def handle_error(self, request, client_address):
        pass  # (a client that would not take the certificate)

    def stop(self):
        self.over.set()
        self.shutdown()
        self.server_close()


def run(t, script, path, **kw):
    """What was printed: the answer's tab with its times as T. (goto:N in
    the script: the cursor at line N.)"""
    script = re.sub(r"goto:(\d+);", "command:Go to line\u2026;findwait;text:\\1;key:Return;frame;", script)
    out = "\n".join(t.once("frame;" + script, path, **kw))
    out = re.sub(r"\b\d+ ms\b|\b\d+\.\d s\b", "T", out)
    return re.sub(r" +\d+\.\d{3}  ", " T ", out)


def answer(out):
    return out.split("requests:\n", 1)[-1]


def secrets(t, port, scheme="http"):
    return t.path("secrets/request_%s___127.0.0.1_%d_api" % (scheme, port))


def test_http(t):
    t.init(INIT)
    s = Server()
    try:
        f = t.write("api.http", """@host = http://127.0.0.1:%d
### Add
POST {{host}}/echo?x=1
Content-Type: application/json
X-Key: one

{
  "a": [1, 2]
}

### Moved
GET {{host}}/moved

### Bytes
GET {{host}}/bytes

### Not there
GET {{host}}/none
""" % s.port)
        got = answer(run(t, "goto:3;%s;netdump:method;dump" % ENTER, f))
        t.check("a POST: its status, its headers, its body spread over lines", re.sub(r"(?m)^(date|server): .*\n", "", got).split("\nafter")[0],
                "POST http://127.0.0.1:%d/echo\n200 OK   79 bytes   T\ncontent-type: application/json\ncontent-length: 79\n\n{\n  \"method\": \"POST\",\n  \"body\": \"{\\n  \\\"a\\\": [1, 2]\\n}\",\n  \"key\": \"one\",\n  \"auth\": null\n}" % s.port)
        t.check("in short after its line, and the tab beside the file, which keeps the keys", got.split("after its line: ")[1], "200 OK, 79 bytes, T\nH(>[api.http*] | [Reply: api.http*])0.50")
        t.check("the body as it is written", s.asked[0][3].decode(), '{\n  "a": [1, 2]\n}')
        t.check("a redirect followed", "from http://127.0.0.1:%d/echo" % s.port in run(t, "goto:12;%s;netdump:method" % ENTER, f), True)
        t.check("bytes in hex", "00000010  10 11 12 13" in run(t, "goto:15;%s;netdump:00000010" % ENTER, f), True)
        t.check("a 404 is an answer", answer(run(t, "goto:18;%s;netdump:nothing" % ENTER, f)).split("\n")[1], "404 Not Found   13 bytes   T")
        t.check("no request there", "blit: No request at the cursor" in run(t, "goto:1;" + ENTER + ";frame", f), True)
        n = t.write("gone.http", "GET http://127.0.0.1:1/x\n\n### Slow\nGET http://127.0.0.1:%d/slow\n" % s.port)
        t.check("nobody there", "No answer: Failed to connect" in run(t, "%s;netdump:No answer" % ENTER, n), True)
        t.check("stopped", answer(run(t, "goto:4;%s;netdump:Sending;command:Stop the request;netdump:Stopped" % ENTER, n)).split("requests:\n")[-1],
                "GET http://127.0.0.1:%d/slow\nStopped before an answer came\nafter its line: stopped" % s.port)
    finally:
        s.stop()


def test_secrets(t):
    # Asked for the first time, hidden, and kept; read after that; never in
    # a file, an argument or the answer; and for one server only.
    t.init(INIT)
    s, other = Server(), Server()
    try:
        f = t.write("s.http", "@to = http://127.0.0.1:%d\n### A\nPOST {{to}}/echo\nX-Key: {{secret:api}}\nAuthorization: Basic ada {{secret:api}}\n\nsays {{secret:api}}\n\n### B\nGET {{to}}/moved\nX-Key: {{secret:api}}\n\n### C\nGET http://127.0.0.1:%d/echo\nX-Key: {{secret:api}}\n" % (s.port, other.port))
        out = run(t, "goto:3;%s;netdump:?;text:%s;finddump;key:Return;netdump:method;goto:10;%s;netdump:302" % (ENTER, SECRET, ENTER), f)
        t.check("asked for, hidden as it is typed", "*" * len(SECRET) in out and SECRET not in out, True)
        t.check("said", "blit: \"api\" kept in the keychain, for http://127.0.0.1:%d only" % s.port in out, True)
        t.check("in the keychain", open(secrets(t, s.port)).read(), SECRET)
        t.check("sent", (s.asked[0][2]["X-Key"], s.asked[0][2]["Authorization"], s.asked[0][3].decode()),
                (SECRET, "Basic " + base64.b64encode(("ada:" + SECRET).encode()).decode(), "says " + SECRET))
        t.check("the answer says it back: its name is shown", ('"body": "says {{secret:api}}"' in out, '"key": "{{secret:api}}"' in out, '"auth": "Basic {{ada and the password}}"' in out), (True, True, True))
        t.check("no redirect followed with one", [a[1] for a in s.asked], ["/echo", "/moved"])
        out = run(t, "goto:14;%s;netdump:?;finddump;key:Escape;frame" % ENTER, f)
        t.check("another server is not sent it: one of its own is asked for", ("for http://127.0.0.1:%d" % other.port in out, other.asked), (True, []))
        found = [p for d, _, names in os.walk(t.dir) for p in (os.path.join(d, n) for n in names) if os.path.isfile(p) and "/secrets/" not in p and SECRET.encode() in open(p, "rb").read()]
        t.check("in no file", found, [])
        out = run(t, "goto:3;command:Forget a secret for requests\u2026;findwait;key:Return;messagewait:no longer", f)
        t.check("forgotten", os.path.exists(secrets(t, s.port)), False)
    finally:
        s.stop()
        other.stop()


def chat_file(t, name, scheme, port):
    return t.write(name, "WEBSOCKET %s://127.0.0.1:%d/chat\n\none\n=== wait\ntwo\n=== hex\n01 02 03\n=== wait\nbye\n" % (scheme, port))


CHAT = """→ T one
← T echo one
→ T two
→ T 00000000  01 02 03                                          ...
← T echo two
→ T bye
← T 00000000  03 02 01                                          ...
  T closed by the server (1000: done)"""


def lines_of(text):
    """The conversation's lines, in the order of what each side said."""
    return sorted(l.strip() for l in text.split("\n") if re.match(r"[→← ] ?T ", l))


def test_websocket(t):
    t.init(INIT)
    s = Server()
    try:
        f = chat_file(t, "chat.http", "ws", s.port)
        got = answer(run(t, "%s;netdump:closed" % ENTER, f))
        t.check("each message when its turn comes, and the close", lines_of(got), sorted(l.strip() for l in CHAT.split("\n")))
        t.check("masked, text and bytes", [a[1:3] for a in s.asked if a[0] == "ws"], [(1, 1), (1, 1), (2, 1), (1, 1)])
        s.asked.clear()
        g = t.write("open.http", "WEBSOCKET ws://127.0.0.1:%d/chat\n\none\n=== later\nagain\n" % s.port)
        t.check("a separator that is not known", "blit: \"later\" is not read here: after === go wait, hex or text" in run(t, ENTER + ";frame", g), True)
        g = t.write("open.http", "WEBSOCKET ws://127.0.0.1:%d/chat\n\none\n" % s.port)
        got = run(t, "%s;netdump:echo one;goto:3;%s;netdump:open, 2 sent, 2 received;command:Stop the request;netdump:stopped" % (ENTER, ENTER), g)
        t.check("open until it is stopped; a message of it sent again by itself", (len([a for a in s.asked if a[0] == "GET"]), "after its line: stopped" in got), (1, True))
        t.check("a goodbye said", drive.wait_for(lambda: s.asked[-1][:2] == ("ws", 8)), True)
        h = t.write("no.http", "WEBSOCKET ws://127.0.0.1:%d/echo\n" % s.port)
        t.check("a server that opens none", "the server opened no WebSocket: 200 OK" in run(t, "%s;netdump:opened no" % ENTER, h), True)
    finally:
        s.stop()


def test_websocket_over_tls(t):
    # A certificate of the test's own: taken where it is trusted (as curl is
    # told), refused where it is not.
    if not shutil.which("openssl"):
        t.skip("no openssl to make a certificate with")
    t.init(INIT)
    root = t.write("root.conf", "[req]\ndistinguished_name = n\nx509_extensions = e\nprompt = no\n[n]\nCN = Test CA\n[e]\nbasicConstraints = critical,CA:TRUE\nkeyUsage = critical,keyCertSign\nsubjectKeyIdentifier = hash\n")
    leaf = t.write("leaf.conf", "[req]\ndistinguished_name = n\nprompt = no\n[n]\nCN = 127.0.0.1\n[e]\nsubjectAltName = IP:127.0.0.1\nauthorityKeyIdentifier = keyid\n")
    ca, cert, key = t.path("ca.pem"), t.path("cert.pem"), t.path("key.pem")
    for args in (["req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "2", "-config", root, "-keyout", t.path("ca.key"), "-out", ca],
                 ["req", "-new", "-newkey", "rsa:2048", "-nodes", "-config", leaf, "-keyout", key, "-out", t.path("cert.req")],
                 ["x509", "-req", "-in", t.path("cert.req"), "-CA", ca, "-CAkey", t.path("ca.key"), "-set_serial", "2", "-days", "2", "-extfile", leaf, "-extensions", "e", "-out", cert]):
        subprocess.run(["openssl", *args], check=True, capture_output=True)
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(cert, key)
    s = Server(context)
    try:
        f = chat_file(t, "wss.http", "wss", s.port)
        got = answer(run(t, "%s;netdump:closed" % ENTER, f, env={"CURL_CA_BUNDLE": ca}))
        t.check("the same over TLS", lines_of(got), sorted(l.strip() for l in CHAT.split("\n")))
        s.asked.clear()
        got = answer(run(t, "%s;netdump:not sent" % ENTER, f, env={"CURL_CA_BUNDLE": None, "SSL_CERT_FILE": None}))
        t.check("a certificate nobody vouches for", ("certificate" in got.lower() or "ssl" in got.lower(), s.asked), (True, []))
    finally:
        s.stop()


def test_tcp_and_udp(t):
    t.init(INIT)
    seen = []

    class Tcp(socketserver.BaseRequestHandler):
        def handle(self):
            while data := self.request.recv(100):
                seen.append(data)
                self.request.sendall(b"+" + data)
                if data.startswith(b"QUIT"):
                    return

    class Udp(socketserver.BaseRequestHandler):
        def handle(self):
            seen.append(self.request[0])
            if self.request[0] != b"\xff":
                self.request[1].sendto(self.request[0][::-1], self.client_address)

    socketserver.ThreadingTCPServer.daemon_threads = True
    a, b = socketserver.ThreadingTCPServer(("127.0.0.1", 0), Tcp), socketserver.UDPServer(("127.0.0.1", 0), Udp)
    for s in (a, b):
        threading.Thread(target=s.serve_forever, daemon=True).start()
    try:
        p, q = a.server_address[1], b.server_address[1]
        f = t.write("raw.http", "TCP 127.0.0.1:%d\n\nPING\\r\\n\n=== wait\nQUIT\\x21\n\n### B\n# @timeout 300 ms\nUDP 127.0.0.1:%d hex\n\n01 02\n===\n03 04\n\n### C\n# @timeout 300 ms\nUDP 127.0.0.1:%d hex\n\nff\n" % (p, q, q))
        got = answer(run(t, "%s;netdump:closed" % ENTER, f))
        t.check("TCP: text", got, "tcp://127.0.0.1:%d\n\n→ T PING\n← T +PING\n→ T QUIT!\n← T +QUIT!\n T closed by the server\nafter its line: closed by the server" % p)
        t.check("as it was written", seen, [b"PING\r\n", b"QUIT!"])
        del seen[:]
        got = answer(run(t, "goto:9;%s;netdump:nothing more" % ENTER, f))
        t.check("UDP: hex, a datagram each, until nothing more comes", (seen, sorted(re.findall(r"← T 00000000  (\w\w \w\w)", got)), got.split("line: ")[1]), ([b"\1\2", b"\3\4"], ["02 01", "04 03"], "ended: nothing more in T"))
        got = answer(run(t, "goto:17;%s;netdump:no answer" % ENTER, f))
        t.check("no answer", got.split("line: ")[1], "no answer in T")
        with socket.socket() as free:
            free.bind(("127.0.0.1", 0))
            g = t.write("none.http", "TCP 127.0.0.1:%d\n\nx\n" % free.getsockname()[1])
        # (Closed first: a Mac answers nothing for a port that is taken and not listened to.)
        t.check("nobody there", "Connection refused, 1 message not sent" in run(t, "%s;netdump:refused" % ENTER, g), True)
    finally:
        for s in (a, b):
            s.shutdown()
            s.server_close()


def test_the_scratchpad(t):
    t.init(INIT)
    where = t.path("pad")
    out = t.once("frame;command:Open the request scratchpad;frame;text:# mine;key:%s+s;frame;dump" % ("cmd" if drive.sys.platform == "darwin" else "ctrl"), env={"BLIT_SCRATCH_DIR": where})
    t.check("a file, kept", (open(os.path.join(where, "requests.http")).read().startswith("# mine# Network requests"), "requests.http" in out[-1]), (True, True))
