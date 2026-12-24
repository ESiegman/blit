#!/usr/bin/env python3
"""AMD RGP profiles for the tests, laid out as Mesa's ac_rgp.c lays them.

    rgp.py FOLDER          writes frame.rgp, queues.rgp and gfx10.rgp there

frame.rgp is a made-up Vulkan frame on RDNA 3: its waves, instructions and
driver's markers are written here token by token, so a test can know every
clock of it. The others have no trace blit reads: queues.rgp has only its
queues' times, gfx10.rgp a trace of a generation whose waves aren't read.

kernel-gfx9.rgp, kernel-gfx11.rgp and kernel-gfx12.rgp are real: the traces
an MI350, an RX 7900 XTX and an RX 9070 XT wrote of one kernel (a matrix
product, 256 by 256), from tinygrad's extra/sqtt/examples (MIT,
THIRD_PARTY_NOTICES.md), their first shader
engines put in a file by profile() below. (Their clock rates are nominal.)
"""

import os
import struct
import sys


def chunk(kind, index, body, minor=0):
    return struct.pack("<BbhHHii", kind, index, 0, minor, 0, 16 + len(body), 0) + body


def asic(name, level, clock, engines, stamps=100_000_000):
    b = struct.pack("<QQQ", 0, clock, 1_250_000_000)
    b += struct.pack("<21i", 0x744C, 0, 1536, 128, engines, 16, 2, 16, 8, 8, 128, 128, 8, 1, level, *[0] * 6)
    b = b.ljust(152 - 16, b"\0") + name.encode().ljust(256, b"\0")
    return chunk(0, 0, (b + struct.pack("<4fQ", 0, 0, 0, 0, stamps)).ljust(752, b"\0"), 5)


def profile(name, level, version, clock, streams, api=1, pipelines=(), code=(), queues=(), submits=(), counters=False):
    """`streams`: (shader engine, traced unit, bytes) each."""
    out = struct.pack("<IIIIi", 0x50303042, 1, 5, 1, 56).ljust(56, b"\0")
    out += chunk(6, 0, struct.pack("<QQ", 0, 0)) + asic(name, level, clock, len(streams))
    out += chunk(3, 0, struct.pack("<IHHIIQIIQ", api, 1, 3, 0, 0, 0, 0, 0, 0), 2)
    if code:
        body = b"".join(struct.pack("<I", len(c)) + c for c in code)
        out += chunk(9, 0, struct.pack("<4I", 32, 0, len(body), len(code)) + body)
    if pipelines:
        out += chunk(11, 0, struct.pack("<4I", 32, 0, 88, len(pipelines)) + b"".join(struct.pack("<QQQ", h, h, h) + n.encode().ljust(64, b"\0") for h, n in pipelines))
    for i, (engine, unit, data) in enumerate(streams):
        out += chunk(1, i, struct.pack("<iIhhi", engine, version, 1, 5, unit), 2)
        out += struct.pack("<BbhHHii", 2, i, 0, 0, 0, 24 + len(data), 0) + struct.pack("<ii", len(out) + 24, len(data)) + data
    if queues or submits:
        body = b"".join(struct.pack("<QQBBHI", i, 0, kind, 0, 0, 0) for i, kind in enumerate(queues))
        events = b"".join(struct.pack("<IIQIIQQQQ", kind, 0, 0, queue, 0, 0, 0, a, b) for kind, queue, a, b in submits)
        out += chunk(5, 0, struct.pack("<4I", len(queues), len(body), len(submits), len(events)) + body + events)
    if counters:
        out += chunk(8, 0, bytes(16))
    return out


class Stream:
    """RDNA 3's tokens, 4 bits at a time."""

    def __init__(self):
        self.bits, self.n = 0, 0
        self.put(0b0010001, 16)  # the header: SIMD 0's instructions

    def put(self, value, nibbles):
        self.bits |= value << self.n
        self.n += 4 * nibbles

    def wait(self, clocks):
        self.put(0b0000001 | clocks << 12, 12)

    def marker(self, *words):
        for i, w in enumerate(words):
            self.put(0b1001 | (0xC342 + i % 2) << 16 | w << 32, 16)

    def start(self, wave, simd=0, unit=0):
        self.put(0b01100 | simd << 8 | unit << 10 | wave << 13, 8)

    def end(self, wave, simd=0, unit=0):
        self.put(0b10101 | simd << 9 | unit << 11 | wave << 15, 5)

    def inst(self, op, wave, after=0):
        self.put(0b010 | after << 4 | wave << 8 | op << 13, 5)

    def vector(self, wave, after=0):
        self.put(0b011 | after << 3 | wave << 7, 3)

    def pause(self, wave, after=0):  # an instruction that needs no unit: s_waitcnt
        self.put(0b1101 | after << 4 | wave << 7, 3)

    def bytes(self):
        return self.bits.to_bytes((self.n + 7) // 8 + 8, "little")


def group(name):
    b = name.encode()
    b += bytes(-len(b) % 4)
    return (5 | 2 << 12, len(name), *struct.unpack(f"<{len(b) // 4}I", b))


def frame():
    s = Stream()
    s.wait(100)
    s.marker(1 | 3 << 4 | 7 << 7, 0, 0, 0)  # command buffer 7
    s.marker(*group("Shadow pass"))
    s.marker(6 | 31 << 7 | 1 << 27)  # vkCmdBeginRenderPass returned
    s.marker(12 | 2 << 4, 0x11112222, 0x33334444)
    s.marker(0 | 2 << 4 | 1 << 7, 0, 0)  # an indexed draw
    s.start(0)
    s.start(1, simd=1)
    s.wait(10)
    s.inst(0x01, 0)  # a scalar load, then what it brings is waited for
    s.pause(0, 2)
    s.wait(50)
    s.vector(0)
    s.vector(0, 1)
    s.inst(0x24, 0, 1)  # a store of memory
    s.wait(20)
    s.end(1, simd=1)
    s.end(0)
    s.marker(6 | 33 << 7)  # vkCmdEndRenderPass
    s.marker(5 | 1 << 12)  # the group's end
    s.marker(3 | 1 << 4 | 7 << 7, 0)
    s.wait(40)
    s.marker(4 | 1 << 4 | 7 << 7 | 1 << 29, 1 << 6 | 2 << 10)  # it waited for pixels; 2 layouts
    s.marker(12 | 2 << 4 | 1 << 7, 0x55556666, 0x77778888)
    s.marker(0 | 5 << 4 | 6 << 7 | 1 << 31, 0, 1, 8, 8, 1)  # a dispatch
    for w in range(4):
        s.start(w, unit=w // 2)
    s.wait(200)
    for w in range(4):
        s.end(w, unit=w // 2)
    s.marker(2 | 2 << 4 | 7 << 7, 0, 0)
    s.wait(5)
    return s.bytes()


NAMES = [(0x3333444411112222, "Shadow map"), (0x7777888855556666, "Blur")]
SUBMITS = [(0, 0, 1000, 251_000), (1, 0, 251_000, 251_100), (0, 1, 100_000, 400_000), (3, 0, 400_000, 400_500)]

if __name__ == "__main__":
    data = frame()
    for name, b in {
        "frame.rgp": profile("NAVI31", 12, 11, 2_500_000_000, [(0, 0, data), (1, 0, data[:-60])], pipelines=NAMES, queues=[1, 2], submits=SUBMITS, counters=True),
        "queues.rgp": profile("VEGA10", 5, 6, 1_500_000_000, [], api=0, queues=[1, 2], submits=SUBMITS),
        "gfx10.rgp": profile("NAVI21", 9, 7, 2_100_000_000, [(0, 0, bytes(64))], queues=[1], submits=SUBMITS[:2]),
    }.items():
        with open(os.path.join(sys.argv[1], name), "wb") as f:
            f.write(b)
