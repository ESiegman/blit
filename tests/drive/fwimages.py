"""Firmware images (src/core/fwimage.*, src/editor/binimage.cpp) in the binary
inspector: an ELF, Intel HEX, S-records, UF2 and an ESP32 app image opened
as their address ranges (an ELF's sections and symbols in their tabs);
Enter on one shows its bytes; "Compare the firmware image with another
build..." lists where two differ. The flash read back is boards.py's
(QEMU), the inspector's own tabs binaries.py's.

The ELF is built here by arm-none-eabi-gcc, its HEX and S-records by
arm-none-eabi-objcopy (skipped, saying so, where they are not); the UF2
and the ESP image are written here byte by byte.
"""

import os
import re
import shutil
import struct
import subprocess
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
# The page's first line, by the machine's key for it.
TOP = "key:cmd+Up;" if sys.platform == "darwin" else "key:ctrl+Home;"

LD = """MEMORY {
  FLASH (rx) : ORIGIN = 0x08000000, LENGTH = 512K
  RAM (rwx) : ORIGIN = 0x20000000, LENGTH = 128K
}
ENTRY(Reset_Handler)
SECTIONS {
  .text : { *(.text*) *(.rodata*) } > FLASH
  .data : { *(.data*) } > RAM AT > FLASH
  .bss (NOLOAD) : { *(.bss*) *(COMMON) } > RAM
}
"""

MAIN = """int counter = 0x11223344;
static int buf[8];
const unsigned char table[64] = {1, 2, 3, 4};
int main(void) { buf[counter & 7] = table[counter & 3]; return buf[1]; }
void Reset_Handler(void) { main(); for (;;) {} }
"""


def setup(t):
    cc, objcopy = shutil.which("arm-none-eabi-gcc"), shutil.which("arm-none-eabi-objcopy")
    if not cc or not objcopy:
        t.skip("no arm-none-eabi-gcc and arm-none-eabi-objcopy (Arm's GNU toolchain)")
    t.init(INIT)
    t.env["HOME"] = t.path("home")
    os.makedirs(t.path("home"), exist_ok=True)
    t.write("fw/fw.ld", LD)
    t.write("fw/main.c", MAIN)
    p = t.path("fw")
    r = subprocess.run([cc, "-mcpu=cortex-m4", "-mthumb", "-O1", "-nostdlib", "-Wl,--no-warn-rwx-segments", "-Wl,--build-id=none", "-T", "fw.ld", "-o", "fw.elf", "main.c"], cwd=p, capture_output=True, text=True)
    if r.returncode:
        raise RuntimeError("main.c did not build: " + r.stderr)
    for fmt, out in (("ihex", "fw.hex"), ("srec", "fw.srec"), ("binary", "fw.bin")):
        subprocess.run([objcopy, "-O", fmt, "fw.elf", out], cwd=p, check=True)
    # (A UF2 of fw.bin at 0x08000000, 256 bytes a block, the family RP2040's.)
    data = open(os.path.join(p, "fw.bin"), "rb").read()
    blocks = [data[i:i + 256] for i in range(0, len(data), 256)]
    with open(os.path.join(p, "fw.uf2"), "wb") as f:
        for n, b in enumerate(blocks):
            f.write(struct.pack("<IIIIIIII", 0x0A324655, 0x9E5D5157, 0x2000, 0x08000000 + n * 256, len(b), n, len(blocks), 0xE48BFF56) + b.ljust(476, b"\0") + struct.pack("<I", 0x0AB16F30))
    # (An ESP32-S3 app image: its header, the extended one, two segments.)
    seg1, seg2 = b"\xaa" * 32, b"\x55" * 16
    head = bytes([0xE9, 2, 2, 0x20]) + struct.pack("<I", 0x40375000) + bytes([0xEE, 0, 0, 0]) + struct.pack("<H", 9) + bytes(10)
    with open(os.path.join(p, "app.bin"), "wb") as f:
        f.write(head + struct.pack("<II", 0x3C020000, len(seg1)) + seg1 + struct.pack("<II", 0x40374000, len(seg2)) + seg2 + bytes(15) + b"\x00")
    return p


def page(b):
    """The inspector's page in front, under its tabs and keys."""
    return b.one("bindump").split("|")[3:]


def hashed(s):
    return re.sub(r"\b\d+(\.\d+)? (B|KB)\b", "#", s)


def test_the_images(t):
    p = setup(t)
    b = t.blit(p + "/main.c", size="1600x900", cwd=p)
    try:
        b("workdir:" + p)
        b("open:" + p + "/fw.elf;settle")
        lines = page(b)
        t.check("the ELF: its kind and entry", re.sub(r" \u00b7 [\d.]+ KB file", "", hashed(lines[0])), "fw.elf \u00b7 ELF \u00b7 executable \u00b7 ARM \u00b7 # in memory \u00b7 # file \u00b7 entry 0x08000" + lines[0][-3:])
        t.check("its CPU, instruction set and floats (.ARM.attributes)", re.search(r" \u00b7 (Cortex-M4|Armv7E-M), Thumb-2, soft-float$", lines[1]) is not None, True)
        elf_range = lines[lines.index("Ranges  1") + 1]
        t.check("its range: .text and .data's load copy as one", re.fullmatch(r"  0x08000000\u20130x080000[0-9a-f]{2}  \d+ B", elf_range) is not None, True)
        b("key:2;settle;frame")
        lines = page(b)
        t.check("its sections", [re.sub(r" +", " ", hashed(l)).split(" #")[0] + re.search(r" B +([\w-]+)", l).group(1) for l in lines if re.match(r"  \.(text|data|bss) ", l)], [" .text 0x08000000code", " .data 0x20000000data", " .bss 0x20000004zeroed"])
        # (Enter on .data: its bytes where it runs, the counter's 0x11223344 little-endian.)
        n = [i for i, l in enumerate(lines) if l.startswith("  .data ")][0]
        b(TOP + "key:Down;" * (n + 3) + "key:Return;frame")
        t.check(".data's bytes", [l for l in page(b) if l.startswith("20000000  ")], ["20000000  44 33 22 11" + " " * 39 + "\u00a6D3\".\u00a6  counter"])
        b("key:4;settle;frame")
        t.check("its symbols, biggest first", [l.split()[0] for l in page(b) if " object " in l or " function " in l], ["table", "main", "buf", "Reset_Handler", "counter"])
        for name, kind, extra in (("fw.hex", "Intel HEX", ""), ("fw.srec", "S-record", "header \"fw.srec\" \u00b7 3 data records"), ("fw.uf2", "UF2", "family RP2040 (0xe48bff56) \u00b7 1 blocks")):
            b("open:" + p + "/" + name + ";settle")
            lines = page(b)
            t.check(name + ": its one range, the ELF's", [lines[0].split(" \u00b7 ")[:2], lines[lines.index("Ranges  1") + 1]], [[name, kind], elf_range])
            if extra:
                t.check(name + ": what its header says", re.sub(r"\d+ data records", "3 data records", lines[1]), extra)
        b("open:" + p + "/app.bin;settle")
        lines = page(b)
        t.check("an ESP image: its header and segments", lines[:2] + lines[lines.index("Ranges  2"):][:3],
                ["app.bin \u00b7 ESP image \u00b7 firmware image \u00b7 48 B in memory \u00b7 104 B file \u00b7 entry 0x40375000", "ESP32-S3 \u00b7 flash DIO, 4 MB \u00b7 2 segments", "Ranges  2",
                 "  0x3c020000\u20130x3c02001f  32 B  DROM", "  0x40374000\u20130x4037400f  16 B  IRAM"])
        # (Compared: the ELF with its HEX, the same; with a HEX one byte of which differs.)
        # (changed.hex written first: the box that picks the other image lists
        # the folder's files as the watch has seen them.)
        hexl = open(os.path.join(p, "fw.hex")).read().split("\n")
        rec = bytearray.fromhex(hexl[1][1:])
        rec[4] ^= 0xFF
        rec[-1] = (-sum(rec[:-1])) & 0xFF
        hexl[1] = ":" + rec.hex().upper()
        t.write("fw/changed.hex", "\n".join(hexl))
        b("open:" + p + "/fw.elf;settle;command:Compare the firmware image with another build…;settle;frame;key:ctrl+U;text:" + p + "/fw.hex;key:Return;settle")
        lines = page(b)
        t.check("fw.elf with fw.hex: the same", (lines[0], hashed(lines[-1])), ("fw.elf \u21c4 fw.hex: the same", "Bytes in memory  the same (# in 1 range)"))
        b("command:Compare the firmware image with another build\u2026;settle;frame;key:ctrl+U;text:" + p + "/changed.hex;key:Return;settle")
        lines = page(b)
        t.check("fw.elf with a changed HEX: one byte", [lines[0]] + [hashed(l) for l in lines[-2:]], ["fw.elf \u21c4 changed.hex", "Bytes in memory  1 difference", "  \u25b8 0x08000000  #  differ  " + lines[-1].split("  ")[-1]])
        b(("key:cmd+Down" if t.mac else "key:ctrl+End") + ";key:Return;frame")  # (the last row: Cmd+Down on a Mac)
        both = [l.strip() for l in page(b)]
        t.check("Enter on it: both images there", "fw.elf" in both and "changed.hex" in both, True)
        # (Not an image: a .hex of text opens as text.)
        t.write("fw/notes.hex", "not a record\n")
        b("open:" + p + "/notes.hex;settle")
        t.check("a .hex that is not Intel HEX: its text", b.one("fwdump"), "not a record|")
        # (A broken record: said, with its line.)
        hexl[2] = hexl[2][:-2] + ("00" if hexl[2][-2:] != "00" else "01")
        t.write("fw/broken.hex", "\n".join(hexl))
        b("open:" + p + "/broken.hex;settle")
        t.check("a record whose checksum is wrong", b.one("fwdump"), "broken.hex: line 3: its checksum is wrong")
    finally:
        b.close()


def test_an_elfs_symbols(t):
    # tests/elf's Cortex-M0+ ELF (DWARF 5, its sources' paths mapped to
    # /blit-fixture): its CPU and floats in its header; Enter on a function
    # goes to its source (beside the ELF, as the path it was built at is not
    # here); x shows its bytes; d its instructions, where an objdump for Arm is.
    t.init(INIT)
    p = t.path("m")
    os.makedirs(p)
    for f in ("motor-m0.elf", "motor.c", "main.c", "motor.h"):
        shutil.copy(os.path.join(t.here, "elf", f), p)
    b = t.blit(p + "/main.c", size="1600x900", cwd=p)
    try:
        b("workdir:" + p)
        b("open:" + p + "/motor-m0.elf;settle")
        t.check("its CPU, instruction set and floats", page(b)[1].split(" \u00b7 ")[1], "Armv6S-M, Thumb, soft-float")
        b("key:4;settle;frame")
        n = [i for i, l in enumerate(page(b)) if l.startswith("  motor_run ")][0]
        go = TOP + "key:Down;" * (n + 3)
        b(go + "key:Return;settle;frame")
        t.check("Enter on a function: its source", re.search(r"^motor\.c \|.* Ln 20,", b.one("statusdump")) is not None, True)
        b("key:ctrl+w;frame;open:" + p + "/motor-m0.elf;settle;" + go + "key:x;frame")
        t.check("x: its bytes", any(re.match(r"0000804[0-9a-f]  .*\u00a6 .*motor_run", l) for l in page(b)), True)
        if shutil.which("arm-none-eabi-objdump") or shutil.which("llvm-objdump"):
            b("key:4;frame;" + go + "key:d;settle;frame")
            got = b.one("bindump")
            t.check("d: its instructions", "<motor_run>:" in got and "motor.c:20" in got, True)
    finally:
        b.close()
