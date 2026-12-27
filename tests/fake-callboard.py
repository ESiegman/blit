#!/usr/bin/env python3
# A board that makes the logic's hardware calls, for the tests
# (tests/drive/hostlogicrun.py): it plays a recorded session
# (tests/hostlogic/*.session, made by "blit_hostlogic_test live" on an
# emulated Arm and RISC-V board), each call answered with what that board
# gave, in the time it took there. Two ways to it:
#
#   tests/fake-callboard.py SESSION LOG serial LINK [BAUD]
#     a pseudo-terminal linked at LINK, its bytes as slow as BAUD has them
#   tests/fake-callboard.py SESSION LOG gdb PORTFILE ELF
#   tests/fake-callboard.py SESSION LOG openocd PORTFILE ELF
#     a gdb server's or OpenOCD's Tcl port (its number written to PORTFILE),
#     the mailbox in the board's memory where the ELF has it
#
# LOG is told "call HEX" for each call carried out, "begun" each time the
# port or the server is opened, and "refused" for an access to the memory of
# a processor that runs. A line "another" on stdin: from now on the board is
# one whose program was built with another header; "same": it is not.
import json
import os
import re
import select
import socket
import struct
import sys
import threading
import time

import fakeport

session, log, way, where = sys.argv[1:5]
rest = sys.argv[5:]
lines = [json.loads(line) for line in open(session)]
hello = next(bytes.fromhex(told) for _, asked, told in lines if asked == "00")
calls = [(us, bytes.fromhex(asked), bytes.fromhex(told)) for us, asked, told in lines if asked != "00"]
at = 0
another = False


def say(text):
    with open(log, "a") as f:
        f.write(text + "\n")


def answer(body):
    """What the board gives for a question's bytes: its status and the rest."""
    global at
    if body == b"\0":
        return hello[:1] + bytes([hello[1] ^ 1]) + hello[2:] if another else hello
    if body[:1] == b"\1":
        return b"\0" + body[1:]
    say("call " + body.hex())
    # (The next such call of the session, going round; else the function's last one.)
    n = len(calls)
    order = [(at + i) % n for i in range(n)]
    found = next((i for i in order if calls[i][1] == body), None)
    if found is None:
        found = next((i for i in order if calls[i][1][0] == body[0] and len(calls[i][1]) == len(body)), None)
    if found is None:
        return b"\1"
    at = found + 1
    time.sleep(calls[found][0] / 1e6)
    return calls[found][2]


def commands():
    global another
    for line in sys.stdin:
        another = line.strip() == "another"


# ---- over a serial port


def crc(b):
    c = 0xFFFF
    for x in b:
        c ^= x << 8
        for _ in range(8):
            c = (c << 1 ^ 0x1021) & 0xFFFF if c & 0x8000 else c << 1 & 0xFFFF
    return c


def frame(b):
    b += struct.pack(">H", crc(b))
    out = bytearray(b"\0")
    parts = b.split(b"\0")
    for k, part in enumerate(parts):
        while len(part) >= 254:
            out += b"\xff" + part[:254]
            part = part[254:]
            if not part and k == len(parts) - 1:
                return bytes(out) + b"\0"
        out += bytes([len(part) + 1]) + part
    return bytes(out) + b"\0"


def unframe(b):
    out = bytearray()
    i = 0
    while i < len(b):
        n = b[i]
        out += b[i + 1 : i + n]
        i += n
        if n < 255 and i < len(b):
            out += b"\0"
    return bytes(out[:-2]) if len(out) > 3 and crc(out[:-2]) == struct.unpack(">H", out[-2:])[0] else None


def serial():
    baud = int(rest[0]) if rest else 0
    master, _ = fakeport.plug(where)
    came, last, told = b"", None, b""
    while True:
        came += os.read(master, 4096)
        while b"\0" in came:
            one, came = came.split(b"\0", 1)
            body = unframe(one) if one else None
            if body is None:
                continue
            if body[1:] == b"\0":
                say("begun")
            if body[0] != last or body[1:] == b"\0":
                last, told = body[0], frame(body[:1] + answer(body[1:]))
            if baud:
                time.sleep((len(one) + 2 + len(told)) * 10 / baud)
            os.write(master, told)


# ---- through its memory


def symbol(path, name):
    """Where a 32-bit little-endian ELF has a symbol."""
    e = open(path, "rb").read()
    shoff, shsize, shnum = struct.unpack_from("<I", e, 32)[0], *struct.unpack_from("<HH", e, 46)
    heads = [struct.unpack_from("<10I", e, shoff + i * shsize) for i in range(shnum)]
    for h in heads:
        if h[1] == 2:  # (SHT_SYMTAB)
            names = heads[h[6]][4]
            for i in range(h[4], h[4] + h[5], 16):
                n, value = struct.unpack_from("<II", e, i)
                if e[names + n : e.index(b"\0", names + n)] == name:
                    return value
    raise SystemExit(path + " has no " + name.decode())


class Memory:
    """The mailbox (blit_board.h's struct), and the board's loop that serves it."""

    def __init__(self, base):
        room, k, shift = 0, 1, 0  # (hello: the layer's number, the room, a pointer's size)
        numbers = []
        for b in hello[1:]:
            room |= (b & 127) << shift
            shift += 7
            if not b & 128:
                numbers.append(room)
                room, shift = 0, 0
        self.room = (numbers[1] + 15) & ~7
        self.base = base
        self.bytes = bytearray(b"blit board 1".ljust(16, b"\0") + struct.pack("<II", self.room, 0) + bytes(self.room) + bytes(4) + bytes(self.room))
        self.runs = True
        self.lock = threading.Lock()
        threading.Thread(target=self.serve, daemon=True).start()

    def serve(self):
        tell = 24 + self.room
        while True:
            time.sleep(0.0001)
            with self.lock:
                asked = struct.unpack_from("<I", self.bytes, 20)[0]
                told = struct.unpack_from("<I", self.bytes, tell)[0]
                if not self.runs or asked >> 16 == told >> 16:
                    continue
                body = bytes(self.bytes[24 : 24 + (asked & 0xFFFF)])
            got = body[:1] + answer(body[1:])
            with self.lock:
                self.bytes[tell + 4 : tell + 4 + len(got)] = got
                struct.pack_into("<I", self.bytes, tell, asked & 0xFFFF0000 | len(got))

    def read(self, address, n):
        i = address - self.base
        return bytes(self.bytes[i : i + n]) if 0 <= i <= len(self.bytes) - n else None

    def write(self, address, b):
        i = address - self.base
        if not 0 <= i <= len(self.bytes) - len(b):
            return False
        self.bytes[i : i + len(b)] = b
        return True


def gdb(conn, m):
    def put(body):
        conn.sendall(b"$" + body + b"#%02x" % (sum(body) & 255))

    came = b""
    m.runs = False  # (a server stops the processor for whoever attaches)
    while True:
        got = conn.recv(4096)
        if not got:
            return
        came += got
        while came:
            if came[:1] == b"\3":
                came = came[1:]
                m.runs = False
                put(b"T02thread:01;")
                continue
            if came[:1] != b"$":
                came = came[1:]
                continue
            end = came.find(b"#")
            if end < 0 or end + 3 > len(came):
                break
            body, came = came[1:end], came[end + 3 :]
            conn.sendall(b"+")
            with m.lock:
                if body == b"c":
                    m.runs = True
                elif body == b"?":
                    put(b"T05thread:01;")
                elif body == b"D":
                    m.runs = True
                    put(b"OK")
                elif body[:1] in b"mM" and m.runs:
                    say("refused")
                    put(b"E01")
                elif body[:1] == b"m":
                    a, n = (int(x, 16) for x in body[1:].split(b","))
                    b = m.read(a, n)
                    put(b"E14" if b is None else b.hex().encode())
                elif body[:1] == b"M":
                    head, data = body[1:].split(b":")
                    put(b"OK" if m.write(int(head.split(b",")[0], 16), bytes.fromhex(data.decode())) else b"E14")
                else:
                    put(b"")


def openocd(conn, m):
    came = b""
    while True:
        got = conn.recv(4096)
        if not got:
            return
        came += got
        while b"\x1a" in came:
            line, came = came.split(b"\x1a", 1)
            asked = re.fullmatch(r'set blit_l .*; debug_level -2; catch \{(.*)\} blit_r; set blit_r "blit: \$blit_r"', line.decode())  # (live_tcl_ask, src/editor/livewatch.cpp)
            words = (asked.group(1) if asked else line.decode()).replace("{", " ").replace("}", " ").split()
            told = ""
            with m.lock:
                if words[:1] == ["read_memory"] and words[2] == "32":
                    b = m.read(int(words[1], 0), 4 * int(words[3]))
                    told = "failed to read memory" if b is None else " ".join("0x%x" % v for v in struct.unpack("<%dI" % (len(b) // 4), b))
                elif words[:1] == ["write_memory"] and words[2] == "32":
                    if not m.write(int(words[1], 0), b"".join(struct.pack("<I", int(w, 0)) for w in words[3:])):
                        told = "failed to write memory"
            conn.sendall((("blit: " if asked else "") + told).encode() + b"\x1a")


def server(talk):
    m = Memory(symbol(rest[0], b"blit_board_box"))
    s = socket.create_server(("127.0.0.1", 0))
    with open(where + ".new", "w") as f:
        f.write(str(s.getsockname()[1]))
    os.rename(where + ".new", where)
    while True:
        conn, _ = s.accept()
        conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        say("begun")
        try:
            talk(conn, m)
        except (BrokenPipeError, ConnectionResetError):
            pass
        m.runs = True
        conn.close()


threading.Thread(target=commands, daemon=True).start()
if way == "serial":
    serial()
else:
    server({"gdb": gdb, "openocd": openocd}[way])
