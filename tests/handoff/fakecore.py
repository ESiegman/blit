"""Stands in for a processor in an FPGA behind a debug server (OpenOCD's or
hw_server's end of the wire), in tests/drive/handoff.py: gdb's remote protocol,
with memory that keeps what is loaded into it, registers, and breakpoints
that are reached at once: told to go on, it stops at the next one (it runs
no instructions). Every `monitor` command and each stretch of memory written
is a line in the log.

  fakecore.py riscv|arm - LOG            over standard input and output (OpenOCD's `gdb_port pipe`)
  fakecore.py riscv|arm 127.0.0.1:PORT LOG [behind]   ("behind": left running, as xsdb leaves an hw_server)

FAKE_REGISTERS ("0xf8007080=0x30800100 ...") is what some addresses read, whatever is written there.
"""

import os
import select
import socket
import struct
import sys

arch, at, log_path = sys.argv[1:4]
NAMES = {"riscv": ["zero", "ra", "sp", "gp", "tp", "t0", "t1", "t2", "fp", "s1"] + ["a%d" % n for n in range(8)] + ["s%d" % n for n in range(2, 12)] + ["t%d" % n for n in range(3, 7)] + ["pc"],
         "arm": ["r%d" % n for n in range(13)] + ["sp", "lr", "pc", "cpsr"]}[arch]
PC = NAMES.index("pc")
ARCHITECTURE, FEATURE = {"riscv": ("riscv:rv32", "org.gnu.gdb.riscv.cpu"), "arm": ("arm", "org.gnu.gdb.arm.core")}[arch]
XML = ('<?xml version="1.0"?><!DOCTYPE target SYSTEM "gdb-target.dtd"><target><architecture>%s</architecture><feature name="%s">%s</feature></target>'
       % (ARCHITECTURE, FEATURE, "".join('<reg name="%s" bitsize="32" type="%s"/>' % (n, "code_ptr" if n == "pc" else "data_ptr" if n == "sp" else "int") for n in NAMES)))
regs = [0] * len(NAMES)
memory, breaks, written = {}, set(), []
fixed = {}
for word in os.environ.get("FAKE_REGISTERS", "").split():
    a, v = (int(x, 16) for x in word.split("="))
    fixed.update({a + k: b for k, b in enumerate(struct.pack("<I", v))})


def log(line):
    with open(log_path, "a") as f:
        f.write(line + "\n")


if at == "-":
    fin, fout = 0, 1
else:
    host, port = at.rsplit(":", 1)
    listener = socket.socket()
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind((host, int(port)))
    listener.listen(1)
    listener.settimeout(60)
    if sys.argv[4:] == ["behind"]:
        if os.fork():
            os._exit(0)
        os.setsid()
        for fd in (0, 1, 2):
            os.dup2(os.open(os.devnull, os.O_RDWR), fd)
    link = listener.accept()[0]
    fin = fout = link.fileno()


def send(text):
    body = text.encode("latin-1")
    os.write(fout, b"$" + body + b"#%02x" % (sum(body) & 255))


def loaded():
    """What was written since the last word of it, in order, what follows on from what was before it as one stretch."""
    spans = []
    for a, n in written:
        if spans and spans[-1][1] == a:
            spans[-1][1] = a + n
        else:
            spans.append([a, a + n])
    written.clear()
    for a, b in spans:
        log("written 0x%08x to 0x%08x" % (a, b))


def store(a, data):
    written.append((a, len(data)))
    for k, v in enumerate(data):
        memory[a + k] = v


def answer(p):
    global regs
    c = p[:1]
    if p.startswith("qSupported"):
        return "PacketSize=4000;qXfer:features:read+"
    if p.startswith("qXfer:features:read:target.xml:"):
        off, n = (int(x, 16) for x in p.rsplit(":", 1)[1].split(","))
        return ("m" if off + n < len(XML) else "l") + XML[off:off + n]
    if p.startswith("qRcmd,"):
        log("monitor " + bytes.fromhex(p[6:]).decode())
        return "OK"
    if p == "qAttached":
        return "1"
    if p == "?":
        return "S05"
    if c == "g":
        return struct.pack("<%dI" % len(regs), *regs).hex()
    if c == "G":
        regs = list(struct.unpack("<%dI" % len(regs), bytes.fromhex(p[1:])[:4 * len(regs)]))
        return "OK"
    if c == "p":
        n = int(p[1:], 16)
        return struct.pack("<I", regs[n]).hex() if n < len(regs) else "E01"
    if c == "P":
        n, v = p[1:].split("=")
        regs[int(n, 16)] = struct.unpack("<I", bytes.fromhex(v))[0]
        return "OK"
    if c == "m":
        a, n = (int(x, 16) for x in p[1:].split(","))
        return bytes(fixed.get(a + k, memory.get(a + k, 0)) for k in range(n)).hex()
    if c in "MX" and p:
        head, data = p[1:].split(":", 1)
        data = bytes.fromhex(data) if c == "M" else data.encode("latin-1")
        if data:
            store(int(head.split(",")[0], 16), data)
        return "OK"
    if c in "Zz" and p[1:2] in "01":
        a = int(p.split(",")[1], 16)
        breaks.add(a) if c == "Z" else breaks.discard(a)
        return "OK"
    if c == "H":
        return "OK"
    return ""


def go():
    """On to the next breakpoint after this one (the first again past the last), or until gdb says stop."""
    loaded()
    on = sorted(breaks)
    if on:
        regs[PC] = next((a for a in on if a > regs[PC]), on[0])
        log("stopped at a breakpoint")
        return send("S05")


pending = b""
while True:
    if not select.select([fin], [], [], 120)[0]:
        break
    got = os.read(fin, 65536)
    if not got:
        break
    pending += got
    while pending:
        if pending[:1] == b"\x03":
            pending = pending[1:]
            send("T02")
            continue
        start = pending.find(b"$")
        end = pending.find(b"#", start)
        if start < 0:
            pending = b""
            break
        if end < 0 or len(pending) < end + 3:
            break
        raw, pending = pending[start + 1:end], pending[end + 3:]
        body, k = bytearray(), 0
        while k < len(raw):
            if raw[k] == 0x7D:
                body.append(raw[k + 1] ^ 0x20)
                k += 1
            else:
                body.append(raw[k])
            k += 1
        os.write(fout, b"+")
        p = body.decode("latin-1")
        if p[:1] == "c":
            go()
        elif p[:1] in "kD":
            if p[:1] == "D":
                send("OK")
            loaded()
            log("let go of")
            sys.exit(0)
        else:
            send(answer(p))
log("the link closed")
