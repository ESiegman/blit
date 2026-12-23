#!/usr/bin/env python3
# A device that boots with MCUboot and answers SMP, for the tests
# (tests/drive/deviceupdate.py): never a real one. Its flash is a folder:
# slot0 and slot1 (images, as imgtool lays them out) and state.json (what
# the slots' trailers say). A reset does what MCUboot's does: a pending
# image is swapped in, on test unless it was made permanent; one on test
# that nobody confirmed is swapped back out.
#
#   tests/fake-mcuboot.py DIR serial LINK       on a pseudo-terminal at LINK, until it is killed,
#                                               taken away while the device resets as a USB port is
#   tests/fake-mcuboot.py DIR ble scan|connect  as blit's Bluetooth helper (blehelper.cpp) would
#                                               speak of it, on its output and input
#
# DIR/heard has a line for each request. Files in DIR change its ways:
# refuse (the bootloader takes no image but the one it runs: another key's).
import base64
import hashlib
import json
import os
import pty
import select
import struct
import sys
import time
import tty

HERE, KIND = sys.argv[1:3]
STARTING = 1.0  # seconds a reset takes
SERVICE, CHAR = "8d53dc1d-1db7-4cd3-868b-8a527460aa84", "da2e7828-fbce-4e01-ae9e-261174997c48"


def at(name):
    return os.path.join(HERE, name)


def heard(line):
    with open(at("heard"), "a") as f:
        f.write(line + "\n")


# ------------------------------------------------------------------- CBOR


def enc(v):
    def head(major, n):
        if n < 24:
            return bytes([major << 5 | n])
        for size, code in ((1, 24), (2, 25), (4, 26)):
            if n < 1 << 8 * size:
                return bytes([major << 5 | code]) + n.to_bytes(size, "big")

    if v is True or v is False:
        return b"\xf5" if v else b"\xf4"
    if isinstance(v, int):
        return head(0, v) if v >= 0 else head(1, -1 - v)
    if isinstance(v, bytes):
        return head(2, len(v)) + v
    if isinstance(v, str):
        return head(3, len(v)) + v.encode()
    if isinstance(v, list):  # (without a length, as TinyCBOR writes one)
        return b"\x9f" + b"".join(enc(x) for x in v) + b"\xff"
    return b"\xbf" + b"".join(enc(k) + enc(x) for k, x in v.items()) + b"\xff"


def dec(b, i=0):
    major, n = b[i] >> 5, b[i] & 31
    i += 1
    if major == 7:
        return {20: False, 21: True}.get(n), i
    if n >= 24:
        size = 1 << (n - 24)
        n, i = int.from_bytes(b[i : i + size], "big"), i + size
    if major == 0:
        return n, i
    if major in (2, 3):
        return (b[i : i + n] if major == 2 else b[i : i + n].decode()), i + n
    out = {}
    for _ in range(n):
        k, i = dec(b, i)
        out[k], i = dec(b, i)
    return out, i


# ----------------------------------------------------------------- MCUboot


def image_of(b):
    """An image's version and the hash in its TLVs."""
    size, ver = struct.unpack_from("<I", b, 12)[0], struct.unpack_from("<BBHI", b, 20)
    p = struct.unpack_from("<H", b, 8)[0] + size + 4
    while True:
        kind, n = struct.unpack_from("<HH", b, p)
        if kind == 0x10:
            return "%d.%d.%d" % ver[:3], b[p + 4 : p + 4 + n]
        p += 4 + n


class Device:
    def __init__(self):
        self.coming = b""
        self.sha = None
        try:
            with open(at("state.json")) as f:
                self.s = json.load(f)
        except OSError:
            self.s = {"pending": False, "permanent": False, "confirmed": True, "up_at": 0}

    def keep(self):
        with open(at("state.json"), "w") as f:
            json.dump(self.s, f)

    def slot(self, n):
        try:
            with open(at("slot%d" % n), "rb") as f:
                return f.read()
        except OSError:
            return b""

    def boot(self):
        s = self.s
        if s["pending"] and os.path.exists(at("refuse")):
            os.unlink(at("slot1"))
            s["pending"] = False
        elif s["pending"] or not s["confirmed"]:
            os.rename(at("slot0"), at("t"))
            os.rename(at("slot1"), at("slot0"))
            os.rename(at("t"), at("slot1"))
            s["confirmed"] = not s["pending"] or s["permanent"]
            s["pending"] = s["permanent"] = False
        heard("booted " + image_of(self.slot(0))[0])
        self.keep()

    def images(self):
        out = []
        for n in (0, 1):
            b = self.slot(n)
            if not b:
                continue
            version, h = image_of(b)
            on = {"bootable": True, "pending": n == 1 and self.s["pending"], "confirmed": self.s["confirmed"] == (n == 0), "active": n == 0, "permanent": n == 1 and self.s["permanent"]}
            out.append({"image": 0, "slot": n, "version": version, "hash": h, **on})
        return {"images": out, "splitStatus": 0}

    def answer(self, op, group, cmd, q):
        """(the answer, whether it resets now)"""
        if (group, cmd) == (0, 6):
            return {"buf_size": 512, "buf_count": 4}, False
        if (group, cmd) == (0, 5):
            heard("reset")
            return {}, True
        if (group, cmd, op) == (1, 0, 0):
            return self.images(), False
        if (group, cmd) == (1, 0):
            h, keep = q.get("hash"), q["confirm"]
            if h is None or h == image_of(self.slot(0))[1]:
                self.s["confirmed"] = True
            else:
                self.s["pending"], self.s["permanent"] = True, keep
            heard("confirm" if keep else "test")
            self.keep()
            return self.images(), False
        if (group, cmd) == (1, 1):
            if q["off"] == 0:
                if self.sha != q["sha"]:
                    self.coming = b""
                self.sha, self.size = q["sha"], q["len"]
            if q["off"] == len(self.coming):
                self.coming += q["data"]
            out = {"off": len(self.coming)}
            if len(self.coming) == self.size:
                out["match"] = hashlib.sha256(self.coming).digest() == self.sha
                with open(at("slot1"), "wb") as f:
                    f.write(self.coming)
                heard("sent " + image_of(self.coming)[0])
                self.coming, self.sha = b"", None
            return out, False
        if (group, cmd) == (1, 5):
            heard("erase slot %d" % q["slot"])
            os.unlink(at("slot1"))
            return {}, False
        return {"rc": 8}, False

    def packet(self, p):
        """A request's bytes to its answer's, and whether it resets now."""
        op, group, seq, cmd = p[0] & 7, p[4] << 8 | p[5], p[6], p[7]
        body, resets = self.answer(op, group, cmd, dec(p[8:])[0])
        b = enc(body)
        return bytes([(p[0] & 0x18) | (op + 1), 0]) + struct.pack(">HHBB", len(b), group, seq, cmd) + b, resets


# ----------------------------------------------------------- a serial port


def crc16(b):
    c = 0
    for x in b:
        c ^= x << 8
        for _ in range(8):
            c = (c << 1 ^ 0x1021 if c & 0x8000 else c << 1) & 0xFFFF
    return c


def lines_of(p):
    b = struct.pack(">H", len(p) + 2) + p + struct.pack(">H", crc16(p))
    return b"".join((b"\x06\x09" if i == 0 else b"\x04\x14") + base64.b64encode(b[i : i + 93]) + b"\r\n" for i in range(0, len(b), 93))


def serial(link):
    d = Device()
    while True:
        master, slave = pty.openpty()
        tty.setraw(slave)
        os.symlink(os.ttyname(slave), link)
        os.write(master, b"*** Booting Zephyr OS build v4.0.0 ***\r\n[00:00:00.010,000] <inf> main: up\r\n")
        text, got, resets = b"", b"", False
        while not resets:
            select.select([master], [], [])
            text += os.read(master, 65536)
            while b"\n" in text and not resets:
                line, text = text.split(b"\n", 1)
                if line[:2] == b"\x06\x09":
                    got = base64.b64decode(line[2:])
                elif line[:2] == b"\x04\x14":
                    got += base64.b64decode(line[2:])
                if len(got) < 2 or len(got) < 2 + (got[0] << 8 | got[1]):
                    continue
                p, got = got[2:], b""
                assert crc16(p) == 0, "a wrong CRC"
                answer, resets = d.packet(p[:-2])
                os.write(master, b"[00:00:01.000,000] <dbg> smp: answered\r\n" + lines_of(answer))
        time.sleep(0.2)
        os.unlink(link)
        os.close(master)
        os.close(slave)
        time.sleep(STARTING)
        d.boot()


# --------------------------------------------------------------- Bluetooth


def ble(what):
    def say(**kw):
        sys.stdout.write(json.dumps(kw) + "\n")
        sys.stdout.flush()

    if what == "scan":
        say(device="C0:FF:EE:00:00:01", name="headphones", rssi=-40, services=[], manufacturer={})
        say(device="C0:FF:EE:00:00:02", name="sensor", rssi=-70, services=[SERVICE], manufacturer={})
        say(done=True)
        return 0
    d = Device()
    if time.time() < d.s["up_at"]:
        say(error="Device with address %s was not found." % sys.argv[4])
        return 2
    if d.s["up_at"]:
        d.s["up_at"] = 0
        d.boot()
    if sys.argv[4].endswith("01"):
        say(connected=sys.argv[4], mtu=185, services=[])
        sys.stdin.readline()
        return 0
    say(connected=sys.argv[4], mtu=185, services=[{"uuid": SERVICE, "handle": 20, "description": "Unknown", "chars": [{"uuid": CHAR, "handle": 21, "description": "Unknown", "properties": ["write-without-response", "notify"], "room": 182}]}])
    got = b""
    for line in sys.stdin:
        w = line.split()
        if w[0] == "quit":
            return 0
        if w[0] == "notify":
            say(notifying=21)
        if w[0] != "writenr":
            continue
        got += bytes.fromhex(w[2])
        say(wrote=21)
        assert len(w[2]) <= 2 * 182, "more than a write takes"
        while len(got) >= 8 and len(got) >= 8 + (got[2] << 8 | got[3]):
            n = 8 + (got[2] << 8 | got[3])
            answer, resets = d.packet(got[:n])
            got = got[n:]
            for i in range(0, len(answer), 182):  # (notified in pieces)
                say(value=21, hex=answer[i : i + 182].hex(), t=time.time())
            if resets:
                d.s["up_at"] = time.time() + STARTING
                d.keep()
                say(disconnected=True)
                return 0
    return 0


if KIND == "serial":
    serial(sys.argv[3])
else:
    sys.exit(ble(sys.argv[3]))
