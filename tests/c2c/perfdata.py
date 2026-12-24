#!/usr/bin/env python3
"""Writes a perf.data as `perf c2c record` leaves one, its samples made up:
perfdata.py ARCH OUT PROGRAM PATH BASE LINES

PROGRAM's own code and variables are what the samples name (LINES: its
`objdump --dwarf=decodedline`), as if it were PATH, loaded BASE bytes on from
where it was linked. (A machine that a test runs on rarely samples memory
accesses, and never the same ones twice.)"""

import random
import re
import struct
import subprocess
import sys

arch, out, program, path, base, lines = sys.argv[1:7]
base = int(base, 16)
arm = arch == "aarch64"
rnd = random.Random(4)
SAMPLE = 1 << 0 | 1 << 1 | 1 << 2 | 1 << 3 | 1 << 7 | 1 << 8 | 1 << 14 | 1 << 15 | 1 << 16
PID, PRODUCER, CONSUMER = 4242, 4243, 4244

at = {}  # (a file's line: its instructions)
for l in open(lines):
    m = re.match(r"(\S+)\s+(\d+)\s+(0x[0-9a-f]+)", l)
    if m:
        at.setdefault((m[1].rsplit("/", 1)[-1], int(m[2])), []).append(int(m[3], 16))
symbols = {w[2]: int(w[0], 16) for w in (l.split() for l in subprocess.check_output(["nm", program], text=True).splitlines()) if len(w) == 3}


def line_of(name, text):
    for n, l in enumerate(open(name), 1):
        if text in l:
            return n
    sys.exit(f"{name} has no {text}")


def code(name, text, function=""):
    """Where the code of a line of source is, its first instruction and the one
    that stores (one instruction does both on x86). What a header's function
    was inlined to may name the header's lines alone: `function`'s, then."""
    a = sorted(at.get((name, line_of(name, text)), ()))
    if not a:
        start = next(v for n, v in symbols.items() if function in n)
        end = min((v for v in symbols.values() if v > start), default=1 << 62)
        a = sorted(v for (n, _), l in at.items() if n == "atomic_base.h" for v in l if start <= v < end)
    return base + a[0], base + a[-1 if arm else 0]


def event(kind, misc, body):
    return struct.pack("<IHH", kind, misc, 8 + len(body)) + body


def padded(s):
    b = s.encode() + b"\0"
    return b.ljust((len(b) + 7) // 8 * 8, b"\0")


def text(s):
    b = s.encode() + b"\0"
    b = b.ljust((len(b) + 63) // 64 * 64, b"\0")
    return struct.pack("<I", len(b)) + b


def attr(config):
    a = struct.pack("<IIQQQQQ", 4, 136, config, 4000, SAMPLE, 0, 1 << 8 | 1 << 9 | 1 << 10 | 1 << 23 | 3 << 15)
    return a.ljust(136, b"\0")


data = bytearray(event(3, 2, struct.pack("<II", PID, PID) + padded("ring")))
elf = open(program, "rb").read()
phoff, phentsize, phnum = struct.unpack_from("<Q", elf, 32)[0], *struct.unpack_from("<HH", elf, 54)
for k in range(phnum):
    kind, flags, offset, vaddr, _, filesz, _, _ = struct.unpack_from("<IIQQQQQQ", elf, phoff + k * phentsize)
    if kind == 1 and filesz:
        start = vaddr & ~0xFFF
        size = (vaddr + filesz + 0xFFF & ~0xFFF) - start
        prot = (1 if flags & 4 else 0) | (2 if flags & 2 else 0) | (4 if flags & 1 else 0)
        data += event(10, 2, struct.pack("<IIQQQIIQQII", PID, PID, base + start, size, offset & ~0xFFF, 0, 0, 0, 0, prot, 2) + padded(path))
for t in (PRODUCER, CONSUMER):
    data += event(7, 0, struct.pack("<IIIIQ", PID, PID, t, PID, 1000)) + event(3, 0, struct.pack("<II", PID, t) + padded("ring"))

L1, L3, REMOTE, HIT, MISS = 8, 64, 0x400, 2, 4
clock = 0


def sample(ip, thread, cpu, addr, source, weight, event_id):
    global clock, data
    clock += rnd.randrange(1000, 9000)
    data += event(9, 2, struct.pack("<QQIIQQIIQQQ", event_id, ip, PID, thread, 2000 + clock, addr, cpu, 0, 4000, weight, source))


def access(op, level, snoop, peer=0):
    return op | level << 5 | snoop << 19 | 1 << 24 | 2 << 26 | peer << 38


def waits(ip, thread, cpu, addr, n, far=False):
    """Loads that found the line changed in another CPU's cache."""
    for _ in range(n):
        level = (REMOTE if far else L3) | HIT
        sample(ip, thread, cpu, addr, access(2, level, 2, 2) if arm else access(2, level, 16), rnd.randrange(80, 240) + 150 * far, 1)


def stores(ip, thread, cpu, addr, n):
    for _ in range(n):
        sample(ip, thread, cpu, addr, access(4, L1 | (MISS if rnd.random() < 0.3 else HIT), 1), 0, 2)


ring, queue, value = 0x1C5E2C0, 0x1C5F300, 0x1C5F400
stats = base + symbols["stats"]
push, pushed = code("ring.cpp", "ring->head =")
pop, popped = code("ring.hpp", "void pop()")
sent, _ = code("ring.cpp", "each[0].sent", "produce")
taken, _ = code("ring.cpp", "each[1].sent", "consume")
drain, drained = code("ring.cpp", "queue->tail =")
either, _ = code("ring.cpp", "->value +")
waits(push, PRODUCER, 2, ring, 310)
waits(pop, CONSUMER, 5, ring + 8, 285)
waits(pop, CONSUMER, 13, ring + 8, 40, True)
stores(pushed, PRODUCER, 2, ring, 620)
stores(popped, CONSUMER, 5, ring + 8, 590)
waits(sent, PRODUCER, 2, stats + 8, 120)
stores(sent, PRODUCER, 2, stats + 8, 240)
waits(taken, CONSUMER, 5, stats + 24, 131)
stores(taken, CONSUMER, 5, stats + 24, 233)
waits(drain, PRODUCER, 2, queue + 8, 40)
waits(drain, CONSUMER, 5, queue + 8, 35)
stores(drained, PRODUCER, 2, queue + 8, 60)
stores(drained, CONSUMER, 5, queue + 8, 55)
waits(either, CONSUMER, 5, value, 12)
stores(pushed, PRODUCER, 2, value + 32, 9)

ids_at = 104 + 2 * (136 + 16)
data_at = ids_at + 16
kinds = [(0x1CD, "cpu/mem-loads,ldlat=30/P"), (0x82D0, "cpu/mem-stores/P")] if not arm else [(0x1CD, "arm_spe_0/ts_enable=1,pa_enable=1,load_filter=1,min_latency=30/"), (0x82D0, "arm_spe_0/ts_enable=1,pa_enable=1,store_filter=1/")]
attrs = b"".join(attr(c) + struct.pack("<QQ", ids_at + 8 * k, 8) for k, (c, _) in enumerate(kinds))
names = struct.pack("<II", 2, 136) + b"".join(attr(c) + struct.pack("<I", 1) + text(name) + struct.pack("<Q", k + 1) for k, (c, name) in enumerate(kinds))
features = {3: text("host"), 4: text("7.1.0"), 5: text("7.1.0"), 6: text(arch), 7: struct.pack("<II", 16, 16), 8: text("A CPU"), 12: names,
            14: struct.pack("<I", 2) + b"".join(struct.pack("<IQQ", n, 1 << 24, 1 << 23) + text(c) for n, c in ((0, "0-7"), (1, "8-15")))}
bits = [0] * 4
for f in features:
    bits[f // 64] |= 1 << f % 64
body_at = data_at + len(data) + 16 * len(features)
sections = body = b""
for f in sorted(features):
    sections += struct.pack("<QQ", body_at + len(body), len(features[f]))
    body += features[f]
header = b"PERFILE2" + struct.pack("<QQQQQQQQ", 104, 152, 104, 2 * 152, data_at, len(data), 0, 0) + struct.pack("<4Q", *bits)
open(out, "wb").write(header + attrs + struct.pack("<QQ", 1, 2) + data + sections + body)
