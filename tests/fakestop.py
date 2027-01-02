#!/usr/bin/env python3
"""A debug adapter for a program that is stopped already, and never runs: two
threads, variables, registers and an exception, all made up, with made-up
secrets where real ones are found (tests/drive/debugbundle.py).
fakestop.py SOURCE [die|memory]: the stack's file; die: it goes as its variables
are asked for; memory: it has some to be read, each byte its address's lowest."""

import base64
import json
import sys

SRC, DIE, MEMORY = sys.argv[1], sys.argv[2:] == ["die"], sys.argv[2:] == ["memory"]
out = sys.stdout.buffer
seq = 0

# (reference: name, value, type, reference of its members)
VARS = {
    1: [("count", "3", "int", 0), ("wifi_pass", '0x8010 "correct-horse-42"', "const char *", 0), ("line", '"join correct-horse-42 now"', "char [32]", 3), ("cfg", "{...}", "struct cfg", 4), ("path", '0x9000 "%s"' % SRC, "char *", 0)],
    2: [("r0", "0x72726f63", "", 0), ("r1", "0x00000003", "", 0), ("sp", "0x20001f00", "", 0), ("pc", "0x08000104", "", 0)],
    3: [("[%d]" % i, "%d '%s'" % (ord(c), c), "char", 0) for i, c in enumerate("join correct-horse-42 now")],
    4: [("retries", "5", "int", 0), ("aes_key", "{0x2b, 0x7e, 0x15, 0x16}", "u8 [4]", 0), ("next", "0x0", "struct cfg *", 0)],
    5: [("ticks", "120", "long", 0)],
}


def send(m):
    global seq
    seq += 1
    m["seq"] = seq
    b = json.dumps(m).encode()
    out.write(b"Content-Length: %d\r\n\r\n" % len(b) + b)
    out.flush()


def frame(i, name, line, path=SRC):
    f = {"id": i, "name": name, "line": line, "column": 1, "instructionPointerReference": hex(0x08000100 + 4 * i)}
    if path:
        f["source"] = {"name": path.split("/")[-1], "path": path}
    return f


STACKS = {1: [frame(1, "read_sensor", 6), frame(2, "main", 11), frame(3, "Reset_Handler", 0, None)], 2: [frame(4, "idle", 11)]}


def body(cmd, a):
    if cmd == "initialize":
        return {"supportsConfigurationDoneRequest": True, "supportsExceptionInfoRequest": True, "supportsReadMemoryRequest": MEMORY}
    if cmd == "threads":
        return {"threads": [{"id": 1, "name": "sensor"}, {"id": 2, "name": "idle"}]}
    if cmd == "stackTrace":
        s = STACKS[a["threadId"]]
        return {"stackFrames": s[a.get("startFrame", 0):], "totalFrames": len(s)}
    if cmd == "scopes":
        if a["frameId"] == 1:
            return {"scopes": [{"name": "Locals", "presentationHint": "locals", "variablesReference": 1, "expensive": False}, {"name": "Registers", "presentationHint": "registers", "variablesReference": 2, "expensive": False}]}
        return {"scopes": [{"name": "Locals", "presentationHint": "locals", "variablesReference": 5, "expensive": False}]}
    if cmd == "variables":
        if DIE and a["variablesReference"] == 4:
            sys.exit(0)
        v = [{"name": n, "value": x, "type": t, "variablesReference": r, "evaluateName": n} for n, x, t, r in VARS[a["variablesReference"]]]
        n = a.get("count", 0)
        return {"variables": v[a.get("start", 0):][: n or None]}
    if cmd == "exceptionInfo":
        return {"exceptionId": "Bus fault", "breakMode": "always", "description": "Bus fault reading 0x50000000"}
    if cmd in ("setBreakpoints", "setFunctionBreakpoints"):
        return {"breakpoints": [{"verified": True} for _ in a.get("breakpoints", [])]}
    if cmd == "evaluate":
        return {"result": a["expression"], "variablesReference": 0, "memoryReference": a["expression"]} if MEMORY and a["expression"].startswith("0x") else None
    if cmd == "readMemory":
        at = int(a["memoryReference"], 16) + a.get("offset", 0)
        return {"address": hex(at), "data": base64.b64encode(bytes((at + i) & 255 for i in range(a["count"]))).decode()}
    return {}


while True:
    n = 0
    while True:
        h = sys.stdin.buffer.readline()
        if not h:
            sys.exit(0)
        if h.lower().startswith(b"content-length:"):
            n = int(h.split(b":")[1])
        if h.strip() == b"":
            break
    r = json.loads(sys.stdin.buffer.read(n))
    if r.get("type") != "request":
        continue
    b = body(r["command"], r.get("arguments") or {})
    send({"type": "response", "request_seq": r["seq"], "command": r["command"], "success": b is not None, "body": b or {}})
    if r["command"] in ("launch", "attach"):
        send({"type": "event", "event": "initialized", "body": {}})
    if r["command"] == "configurationDone":
        send({"type": "event", "event": "stopped", "body": {"reason": "exception", "threadId": 1, "allThreadsStopped": True}})
    if r["command"] == "disconnect":
        sys.exit(0)
