#!/usr/bin/env python3
"""Records session.txt from the real cuda-gdb, on core dumps that mkcore.py wrote.

record.py SCRIPT PROGRAM CORE > session.txt

SCRIPT: a file with the sh that blit starts a GPU's debugger with, as
`blit_isa_test gpuscript` prints it; PROGRAM: vadd.cu built with nvcc -g -G
(or any file with "nvFatBinSegment" in it: the core has the kernel's code);
CORE: mkcore.py's. cuda-gdb is looked for on the PATH.
"""

import json
import os
import re
import subprocess
import sys


class Dap:
    def __init__(self, script, program):
        env = dict(os.environ, BLIT_DEBUG_PROGRAM=program)
        self.p = subprocess.Popen(["sh", "-c", script], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env)
        self.seq = 0
        self.stopped = None

    def read(self):
        n = 0
        while True:
            line = self.p.stdout.readline()
            if not line:
                sys.exit("cuda-gdb ended: " + self.p.stderr.read().decode())
            if line == b"\r\n":
                break
            n = int(line.split(b":")[1])
        m = json.loads(self.p.stdout.read(n))
        if m["type"] == "event" and m["event"] == "stopped":
            self.stopped = m["body"]
        return m

    def send(self, command, **arguments):
        self.seq += 1
        b = json.dumps(dict(seq=self.seq, type="request", command=command, arguments=arguments)).encode()
        self.p.stdin.write(b"Content-Length: %d\r\n\r\n" % len(b) + b)
        self.p.stdin.flush()
        return self.seq

    def ask(self, command, **arguments):
        n = self.send(command, **arguments)
        while True:
            m = self.read()
            if m["type"] == "response" and m["request_seq"] == n:
                return m


def main():
    script, program, core = open(sys.argv[1]).read(), sys.argv[2], sys.argv[3]
    d = Dap(script, program)
    d.ask("initialize", adapterID="blit", linesStartAt1=True, columnsStartAt1=True)
    d.send("attach", program=program, core=core)
    d.ask("configurationDone")
    while d.stopped is None:
        d.read()
    base = 1 << 40
    first = d.stopped["threadId"]

    def put(key, text):
        print(">>> " + key)
        if text:
            print(text.rstrip("\n"))

    def say(ask, focus="", keep=None, frame=None, console=True):
        more = {} if frame is None else {"frameId": frame}
        r = d.ask("evaluate", expression=ask, context="repl" if console else "watch", **more)
        name = (focus + " | " if focus else "") + ("" if console else "= ") + ask
        if not r["success"]:
            return put(name + " !", r["message"])
        put(name, "\n".join(l for l in r["body"]["result"].split("\n") if keep is None or re.match(keep, l)))

    print("=== says blit-debugger: gdb (cuda-gdb)")
    where = d.ask("evaluate", expression="cuda device sm warp lane", context="repl")["body"]["result"]
    print("=== focus %d:%s" % (first, re.search(r"lane (\d+)", where)[1]))
    print(r"=== lane cuda device (\d+) sm (\d+) warp (\d+)(?: lane (\d+))?")
    print("=== reason " + d.stopped["reason"])
    print("=== thread 0x%x" % base)
    threads = d.ask("threads")["body"]
    put("threads", json.dumps(threads))
    say("cuda device sm warp lane")
    for c in ("info cuda kernels", "info cuda warps device all sm all", "info cuda threads kernel all block all thread all", "info cuda devices", "info cuda sms", "set cuda api_failures stop"):
        say(c)

    def frame(thread):
        b = d.ask("stackTrace", threadId=thread)["body"]
        for f in b["stackFrames"]:
            if "source" in f:
                f["source"]["path"] = "DIR/" + os.path.basename(f["source"]["path"])
        return b

    def shown(focus, thread):
        b = frame(thread)
        put(focus + " | stackTrace", json.dumps(b))
        out = []
        for s in d.ask("scopes", frameId=b["stackFrames"][0]["id"])["body"]["scopes"]:
            if s["name"] in ("Arguments", "Locals"):
                out += d.ask("variables", variablesReference=s["variablesReference"])["body"]["variables"]
        for v in out:
            v["variablesReference"] = 0
        put(focus + " | variables", json.dumps({"variables": out}))
        return b["stackFrames"][0]["id"]

    for t in threads["threads"]:
        if t["id"] < base:
            put("%d | stackTrace" % t["id"], json.dumps(frame(t["id"])))
            continue
        n = t["id"] - base
        warp = (n >> 24, n >> 12 & 0xFFF, n & 0xFFF)
        say("cuda device %d sm %d warp %d" % warp)
        lane = int(re.search(r"lane (\d+)", d.ask("evaluate", expression="cuda device sm warp lane", context="repl")["body"]["result"])[1])
        focus = "%d:%d:%d" % warp + ":%d" % lane
        say("info cuda lanes", focus)
        shown(focus, t["id"])
    # Another lane of the first.
    say("cuda device 0 sm 0 warp 0 lane 9")
    say("info cuda lanes", "0:0:0:9")
    shown("0:0:0:9", base)
    # The warp of the last block, whose lanes are not all at the same line: each lane's registers and values.
    say("cuda device 0 sm 1 warp 1 lane 40")
    for lane in range(32):
        say("cuda device 0 sm 1 warp 1 lane %d" % lane)
        focus = "0:1:1:%d" % lane
        say("info registers general", focus, r"R\d+ ")
        if lane in (3, 9):  # (chosen in a test: the first of them on, the other not)
            say("info cuda lanes", focus)
            shown(focus, base + (1 << 12) + 1)
        say("print i", focus)
        say("print s", focus)
    # Its memory, as blit reads it: shared (256 bytes of it), global, a pointer's space.
    d.ask("evaluate", expression="cuda device 0 sm 1 warp 1 lane 0", context="repl")
    f = frame(base + (1 << 12) + 1)["stackFrames"][0]["id"]
    for e in ("x/4096xb (@shared char*)0x0", "x/256xb (@shared char*)0x0", "x/4096xb (@generic char*)0x7fffb0000000", "x/672xb (@generic char*)0x7fffb0000000", "print &seen", "print a"):
        say(e, "0:1:1", frame=f)
    for e in ("a", "&seen"):
        say(e, "0:1:1", frame=f, console=False)
    d.p.kill()


main()
