#!/usr/bin/env python3
"""A stand-in for a browser of Chrome's family with no window, asked over a
pipe (--remote-debugging-pipe: JSON read from descriptor 3, answered on 4,
each ended by a zero byte): as much as blit_web asks. A plot's picture is
grey, of the size asked for. What it was started with and the pages it was
given go to FAKE_BROWSER_LOG."""
import base64
import json
import os
import re
import struct
import sys
import zlib


def png(w, h):
    def part(k, d):
        return struct.pack(">I", len(d)) + k + d + struct.pack(">I", zlib.crc32(k + d) & 0xffffffff)
    return base64.b64encode(b"\x89PNG\r\n\x1a\n" + part(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
                            part(b"IDAT", zlib.compress((b"\0" + b"\xa0" * (w * 3)) * h)) + part(b"IEND", b"")).decode()


log = open(os.environ["FAKE_BROWSER_LOG"], "a")
log.write(" ".join(sys.argv[1:]) + "\n")
asked, answer = os.fdopen(3, "rb", buffering=0), os.fdopen(4, "wb", buffering=0)
buf, scale = b"", 1
while True:
    got = asked.read(1 << 20)
    if not got:
        break
    buf += got
    while b"\0" in buf:
        line, buf = buf.split(b"\0", 1)
        m = json.loads(line)
        p, r = m["params"], {}
        if m["method"] == "Target.createTarget":
            r = {"targetId": "T"}
        elif m["method"] == "Target.attachToTarget":
            r = {"sessionId": "S"}
        elif m["method"] == "Emulation.setDeviceMetricsOverride":
            scale = p["deviceScaleFactor"]
        elif m["method"] == "Runtime.evaluate" and p["expression"].startswith("document.open()"):
            log.write("page " + re.sub(r"\s+", " ", p["expression"])[:200] + "\n")
        elif m["method"] == "Runtime.evaluate":
            size = re.search(r"width: (\d+), height: (\d+), scale: ([\d.]+)", p["expression"])
            r = {"result": {"value": "data:image/png;base64," + png(int(int(size[1]) * float(size[3])), int(int(size[2]) * float(size[3]))) if size else [8, 8, 600, 400]}}
        elif m["method"] == "Page.captureScreenshot":
            r = {"data": png(int(p["clip"]["width"] * scale), int(p["clip"]["height"] * scale))}
        log.flush()
        answer.write(json.dumps({"id": m["id"], "result": r}).encode() + b"\0")
