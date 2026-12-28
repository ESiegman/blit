"""A chip for the flash tools' stand-ins (tests/drive/flash.py, boards.py):
what a flash wrote kept in a file ($LOG.chip, else ./chip.json), so that
blit's read-back before a flash it would skip (or write only the changed
sectors of) reads what the chip holds, as each tool prints it.

    fakechip.py write ARGS...     what a flash tool's arguments wrote
    fakechip.py erase             the chip erased
    fakechip.py read TOOL ARGS... the words at the address asked for, as TOOL prints them

Only the first 64 bytes of each run written are kept: blit reads 16."""

import json
import os
import re
import struct
import sys


def state_file():
    log = os.environ.get("LOG")
    return log + ".chip" if log else "chip.json"


def load():
    try:
        with open(state_file()) as f:
            return {int(a): bytes.fromhex(h) for a, h in json.load(f).items()}
    except (OSError, ValueError):
        return {}


def save(mem):
    with open(state_file(), "w") as f:
        json.dump({str(a): h.hex() for a, h in mem.items()}, f)


def elf_loads(data):
    if data[:4] != b"\x7fELF" or data[4] != 1:
        return None
    phoff, = struct.unpack_from("<I", data, 28)
    phentsize, phnum = struct.unpack_from("<HH", data, 42)
    out = []
    for i in range(phnum):
        typ, off, _vaddr, paddr, filesz = struct.unpack_from("<5I", data, phoff + i * phentsize)
        if typ == 1 and filesz:
            out.append((paddr, data[off:off + filesz]))
    return out


def words(args):
    out = []
    for a in args:
        out += a.split()
    return out


def write(args):
    mem = load()
    toks = words(args)
    base = None
    for i, t in enumerate(toks):
        if t in ("--base-address", "-a") and i + 1 < len(toks):
            base = toks[i + 1]
    for i, t in enumerate(toks):
        path, at = t, None
        if "@" in t:
            path, at = t.split("@", 1)
        if not os.path.isfile(path):
            continue
        with open(path, "rb") as f:
            data = f.read()
        loads = elf_loads(data)
        if loads is None:
            if at is None and i + 1 < len(toks) and toks[i + 1].startswith("0x"):
                at = toks[i + 1]
            at = at or base
            if at is None:
                continue
            loads = [(int(at, 16), data)]
        for addr, d in loads:
            mem[addr] = d[:64]
    save(mem)


def read(tool, args):
    # (The last address there: what comes before the read, an STM32H7's
    # debug clock, has some of its own.)
    m = re.findall(r"\b0x([0-9a-fA-F]{8})\b", " ".join(args))
    if not m:
        return 1
    addr = int(m[-1], 16)
    mem = load()
    got = b"\xff" * 16
    for a, d in mem.items():
        if a <= addr and addr + 16 <= a + len(d):
            got = d[addr - a:addr - a + 16]
    ws = ["%08x" % w for w in struct.unpack("<4I", got)]
    if tool == "probe-rs":
        print(" ".join(ws))
    elif tool == "openocd":
        sys.stderr.write("Info : clock speed 1000 kHz\n0x%08x: %s \n" % (addr, " ".join(ws)))
    elif tool == "STM32_Programmer_CLI":
        print("Reading 32-bit memory content\n  Size          : 16 Bytes\n  Address:      : 0x%08X\n\n0x%08X : %s" % (addr, addr, " ".join(w.upper() for w in ws)))
    elif tool == "pyocd":
        print("%08x:  %s    |................|" % (addr, " ".join(ws)))
    return 0


def main():
    what = sys.argv[1]
    if what == "write":
        write(sys.argv[2:])
    elif what == "erase":
        save({})
    elif what == "read":
        return read(sys.argv[2], sys.argv[3:])
    return 0


if __name__ == "__main__":
    sys.exit(main())
