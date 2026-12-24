#!/usr/bin/env python3
"""A gdb of a GPU's vendor played back from a session recorded with the real one.

gdbsession.py SESSION [gdb's arguments]: speaks the Debug Adapter Protocol, as
gdb -i dap does, and answers what the recording has. A test's rocgdb or
cuda-gdb is a line of sh that runs it.

A session file is a list of answers, each under what was asked:

    >>> info cuda kernels               a command (DAP's evaluate, in the console)
    >>> 0:1:1:3 | info registers        one asked with that in focus
    >>> stackTrace                      a request: its body, as JSON
    >>> info lanes < info-lanes.txt     what it said is another recording of the folder
    >>> set x !                         one it refused, and why

The focus is what the last command that has "focus" under "=== " says: the
file's first lines, "=== NAME VALUE", describe the debugger:

    === says blit-debugger: gdb (NAME)   (what the shell would have said)
    === focus N                          the thread it stops in, and its lane after a colon
    === lane PATTERN                     the command that chooses a lane (a regular expression: its groups are the focus)
    === thread BASE                      a thread's focus is its number from BASE: device, SM and warp in 24, 12 and 12 bits

A frame's id says the focus it was asked in, and asking with one goes back to
it, as gdb's own does. What is not in the recording is refused as gdb refuses
a command it does not know, and written to $GDBSESSION_LOG with everything
asked.
"""

import json
import os
import re
import sys


def load(path):
    head, answers, key, text = {}, {}, None, []
    folder = os.path.dirname(os.path.abspath(path))

    def done():
        if key is not None and key not in answers:
            answers[key] = (True, "\n".join(text) + ("\n" if text else ""))

    for line in open(path, encoding="utf-8").read().split("\n"):
        if line.startswith("=== "):
            name, _, value = line[4:].partition(" ")
            head[name] = value
        elif line.startswith(">>> "):
            done()
            focus, bar, ask = line[4:].partition(" | ")
            if not bar:
                focus, ask = "", focus
            key, text = (focus, ask), []
            m = re.match(r"(.*) < (\S+)$", ask)
            if m:
                key = (focus, m[1])
                answers[key] = (True, open(os.path.join(folder, m[2]), encoding="utf-8").read())
        else:
            text.append(line)
    if text and text[-1] == "":
        text.pop()
    done()
    return head, answers


class Session:
    def __init__(self, path):
        self.head, self.answers = load(path)
        self.base = int(self.head.get("thread", "0"), 0)
        self.thread, _, lane = self.head["focus"].partition(":")
        self.thread, self.lane = int(self.thread, 0), int(lane or 0)
        self.stopped = self.thread
        self.frames = {}
        self.refs = {}
        self.seq = 0
        self.log = open(os.environ["GDBSESSION_LOG"], "a") if os.environ.get("GDBSESSION_LOG") else None

    def focus(self, lane=True):
        if self.base and self.thread >= self.base:
            n = self.thread - self.base
            f = "%d:%d:%d" % (n >> 24, n >> 12 & 0xFFF, n & 0xFFF)
        else:
            f = str(self.thread)
        return f + (":%d" % self.lane if lane else "")

    def choose(self, m):
        g = [int(x) for x in m.groups() if x is not None]
        thread, lane = self.thread, self.lane
        if len(g) >= 3:
            thread = self.base + (g[0] << 24) + (g[1] << 12) + g[2]
            lane = g[3] if len(g) > 3 else lane  # (the same lane of another warp)
        else:
            lane = g[0]
        self.thread, self.lane = thread, lane

    def answer(self, ask):
        """The answer recorded: with this very lane in focus, this thread, or any."""
        for f in (self.focus(), self.focus(False), ""):
            if (f, ask) in self.answers:
                return self.answers[(f, ask)]
            if (f, ask + " !") in self.answers:
                return False, self.answers[(f, ask + " !")][1].strip()
        return None

    def send(self, **m):
        self.seq += 1
        b = json.dumps(dict(m, seq=self.seq)).encode()
        sys.stdout.buffer.write(b"Content-Length: %d\r\n\r\n" % len(b) + b)
        sys.stdout.buffer.flush()

    def event(self, name, body):
        self.send(type="event", event=name, body=body)

    def reply(self, r, body=None, why=None):
        m = dict(type="response", request_seq=r["seq"], command=r["command"], success=why is None)
        if why is not None:
            m["message"] = why
        if body is not None:
            m["body"] = body
        self.send(**m)

    def evaluate(self, r, a):
        ask = a["expression"]
        if a.get("frameId") in self.frames:
            self.thread, self.lane = self.frames[a["frameId"]]
        if a.get("context") != "repl":
            ask = "= " + ask
        m = re.match(self.head["lane"] + "$", ask)
        said = self.answer(ask)
        if m and not said:
            self.choose(m)
            said = (True, "[Switching focus]\n")
        elif said and said[0] and m:
            self.choose(m)
        if self.log and not said:
            self.log.write("not recorded: %s | %s\n" % (self.focus(), ask))
        if not said:
            return self.reply(r, why='Undefined command: "%s".  Try "help".' % ask.split(" ")[0])
        if not said[0]:
            return self.reply(r, why=said[1])
        self.reply(r, {"result": said[1].rstrip("\n") if a.get("context") != "repl" else said[1], "variablesReference": 0})

    def body(self, ask):
        said = self.answer(ask)
        return json.loads(said[1]) if said else None

    def serve(self):
        while True:
            n = 0
            while True:
                line = sys.stdin.buffer.readline()
                if not line:
                    return
                if line in (b"\r\n", b"\n"):
                    break
                n = int(line.split(b":")[1])
            r = json.loads(sys.stdin.buffer.read(n))
            c, a = r["command"], r.get("arguments") or {}
            if self.log:
                self.log.write("%s %s\n" % (c, json.dumps(a) if c != "evaluate" else ("[%s] " % a["frameId"] if "frameId" in a else "") + a["expression"]))
                self.log.flush()
            if c == "initialize":
                self.reply(r, {"supportsConfigurationDoneRequest": True, "supportsReadMemoryRequest": True, "supportsFunctionBreakpoints": True})
                self.event("initialized", {})
            elif c in ("launch", "attach"):
                self.reply(r)
                self.event("stopped", {"reason": self.head.get("reason", "breakpoint"), "threadId": self.stopped, "allThreadsStopped": True})
            elif c in ("setBreakpoints", "setFunctionBreakpoints", "setInstructionBreakpoints"):
                self.reply(r, {"breakpoints": [{"id": i + 1, "verified": True} for i, _ in enumerate(a.get("breakpoints", []))]})
            elif c == "threads":
                self.reply(r, self.body("threads"))
            elif c == "stackTrace":
                if a["threadId"] != self.thread:
                    self.thread, self.lane = a["threadId"], self.lane if self.base else 0  # (rocgdb: each wave its own)
                b = self.body("stackTrace") or {"stackFrames": []}
                for f in b["stackFrames"]:
                    f["id"] = len(self.frames) + 1
                    self.frames[f["id"]] = (self.thread, self.lane)
                    where = f.get("source", {}).get("path", "")
                    if where.startswith("DIR/"):
                        f["source"]["path"] = os.path.join(os.environ.get("GDBSESSION_DIR", os.getcwd()), where[4:])
                self.reply(r, b)
            elif c == "scopes":
                self.thread, self.lane = self.frames[a["frameId"]]
                self.refs[a["frameId"]] = self.frames[a["frameId"]]
                self.reply(r, {"scopes": [{"name": "Locals", "presentationHint": "locals", "variablesReference": a["frameId"], "expensive": False}]})
            elif c == "variables":
                self.thread, self.lane = self.refs.get(a["variablesReference"], (self.thread, self.lane))
                self.reply(r, self.body("variables") or {"variables": []})
            elif c == "evaluate":
                self.evaluate(r, a)
            elif c == "readMemory":
                self.reply(r, why="Cannot access memory at address " + a["memoryReference"])
            elif c == "disconnect":
                self.reply(r)
                return
            else:
                self.reply(r, {})


if __name__ == "__main__":
    s = Session(sys.argv[1])
    sys.stderr.write(s.head["says"] + "\n") if s.head.get("says") else None
    sys.stderr.flush()
    s.serve()
