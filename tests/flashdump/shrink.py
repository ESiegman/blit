#!/usr/bin/env python3
"""Makes this folder's ELFs and dumps of Espressif's own (README.md):

    shrink.py path/to/esp-coredump

An ELF of esp-coredump's tests is megabytes: only what reading its dump takes
is kept (the symbols, the code and the unwinding of the functions on the
tasks' stacks, the debug information of the files they are in), the rest is
zeros or left out, and its debug sections are compressed. That is another
file, so the dump's SHA-256 of its ELF is made this one's, and the dump's own
checksum anew; nothing else in the dump is touched. Needs pyelftools.
"""
import base64
import hashlib
import re
import struct
import subprocess
import sys
import zlib
from pathlib import Path

from elftools.elf.elffile import ELFFile

HERE = Path(__file__).resolve().parent
KEEP_OBJECTS = ("FreeRTOS_openocd_params",)
AT_REST = {".debug_abbrev", ".debug_str", ".debug_line", ".debug_line_str", ".debug_loc", ".debug_loclists", ".debug_ranges", ".debug_rnglists"}


def on_stacks(expected):
    """The functions in the backtraces esp-coredump's own test expects."""
    text = expected.read_text(errors="replace")
    return set(re.findall(r"^#\d+\s+(?:0x[0-9a-f]+ in )?([A-Za-z_]\w*) \(", text, re.M))


class Kept:
    """The bytes of a section that stay, the rest of it zeros."""

    def __init__(self, data):
        self.data, self.out = data, bytearray(len(data))

    def keep(self, at, end):
        self.out[at:end] = self.data[at:end]


def shrink(source, functions, out):
    elf = ELFFile(source.open("rb"))
    end = "<" if elf.little_endian else ">"
    dwarf = elf.get_dwarf_info()
    sections = {s.name: s for s in elf.iter_sections()}
    kept = {n: Kept(s.data()) for n, s in sections.items() if n in AT_REST}
    code = {i: Kept(s.data()) for i, s in enumerate(elf.iter_sections()) if s["sh_type"] == "SHT_PROGBITS" and s["sh_flags"] & 4}
    ranges = []
    for sym in elf.get_section_by_name(".symtab").iter_symbols():
        if sym["st_info"]["type"] == "STT_FUNC" and sym.name in functions and sym["st_size"]:
            ranges.append((sym["st_value"], sym["st_value"] + sym["st_size"]))
            s = elf.get_section(sym["st_shndx"])
            code[sym["st_shndx"]].keep(sym["st_value"] - s["sh_addr"], ranges[-1][1] - s["sh_addr"])

    # The debug information of the files those functions are in.
    units = set()
    for low, _ in ranges:
        at = dwarf.get_aranges().cu_offset_at_addr(low)
        if at is not None:
            units.add(at)
    info = bytearray()
    raw = sections[".debug_info"].data()
    for at in sorted(units):
        cu = dwarf.get_CU_at(at)
        info += raw[at : at + cu["unit_length"] + 4]
        begin = cu["debug_abbrev_offset"]
        later = [c["debug_abbrev_offset"] for c in dwarf.iter_CUs() if c["debug_abbrev_offset"] > begin]
        kept[".debug_abbrev"].keep(begin, min(later, default=len(kept[".debug_abbrev"].data)))
        line = cu.get_top_DIE().attributes["DW_AT_stmt_list"].value
        kept[".debug_line"].keep(line, line + struct.unpack_from(end + "I", kept[".debug_line"].data, line)[0] + 4)
        for die in cu.iter_DIEs():
            for a in die.attributes.values():
                if a.form in ("DW_FORM_strp", "DW_FORM_line_strp"):
                    s = kept[".debug_str" if a.form == "DW_FORM_strp" else ".debug_line_str"]
                    s.keep(a.raw_value, s.data.index(b"\0", a.raw_value) + 1)
    if ".debug_line_str" in kept:  # (the line tables' own names: few)
        kept[".debug_line_str"].keep(0, len(kept[".debug_line_str"].data))

    # How the kept functions are unwound.
    frame, ids = bytearray(), {}
    raw = sections[".debug_frame"].data()
    for e in dwarf.CFI_entries():
        cie = getattr(e, "cie", None)
        if cie is None or not any(low <= e["initial_location"] < high for low, high in ranges):
            continue
        if cie.offset not in ids:
            ids[cie.offset] = len(frame)
            frame += raw[cie.offset : cie.offset + cie["length"] + 4]
        entry = bytearray(raw[e.offset : e.offset + e["length"] + 4])
        struct.pack_into(end + "I", entry, 4, ids[cie.offset])
        frame += entry

    # The symbols: the functions kept, and what the reader looks up.
    names, table = bytearray(b"\0"), bytearray(16)
    for sym in elf.get_section_by_name(".symtab").iter_symbols():
        i = sym["st_shndx"]
        if not isinstance(i, int) or (sym.name not in KEEP_OBJECTS and not (sym["st_info"]["type"] == "STT_FUNC" and sym.name in functions)):
            continue
        kind = {"STT_FUNC": 2, "STT_OBJECT": 1}.get(sym["st_info"]["type"], 0) | ({"STB_GLOBAL": 1, "STB_WEAK": 2}.get(sym["st_info"]["bind"], 0) << 4)
        table += struct.pack(end + "IIIBBH", len(names), sym["st_value"], sym["st_size"], 0x10 | kind & 15 if kind >> 4 == 0 else kind, 0, i)
        names += sym.name.encode() + b"\0"
        s = elf.get_section(i)
        if sym.name in KEEP_OBJECTS:
            code.setdefault(i, Kept(s.data())).keep(sym["st_value"] - s["sh_addr"], sym["st_value"] - s["sh_addr"] + sym["st_size"])

    # Written again: every section in its place in the table, as those of the program are named by number.
    head = bytearray(elf.stream.seek(0) or elf.stream.read(52))
    body, rows, shstr = bytearray(52), [], bytearray(b"\0")
    new = {".debug_info": bytes(info), ".debug_frame": bytes(frame), ".symtab": bytes(table), ".strtab": bytes(names)}
    for i, s in enumerate(elf.iter_sections()):
        h = dict(s.header)
        kind = {"SHT_NULL": 0, "SHT_PROGBITS": 1, "SHT_SYMTAB": 2, "SHT_STRTAB": 3, "SHT_NOBITS": 8}.get(h["sh_type"], 1)
        flags, link, more, size = h["sh_flags"], h["sh_link"], h["sh_info"], h["sh_size"]
        if h["sh_type"] == "SHT_RISCV_ATTRIBUTES":
            kind = 0x70000003
        data = b""
        if s.name == ".shstrtab":
            pass
        elif s.name in new:
            data = new[s.name]
        elif s.name in kept:
            data = bytes(kept[s.name].out)
        elif h["sh_flags"] & 2 and kind == 1:
            data = bytes(code[i].out) if i in code else b""
            if not any(data):  # (none of it kept: a place with nothing in it)
                data, kind = b"", 8
        elif s.name in (".xtensa.info", ".riscv.attributes"):
            data = s.data()
        if kind == 8:
            data = b""
        elif s.name.startswith(".debug") and data:
            flags |= 0x800
            data = struct.pack(end + "III", 1, len(data), 1) + zlib.compress(data, 9)
            size = len(data)
        else:
            size = len(data)
        body += bytes(-len(body) % 4)
        rows.append([len(shstr) if s.name else 0, kind, flags, h["sh_addr"], len(body), size, link, 1 if kind == 2 else more, h["sh_addralign"], h["sh_entsize"]])
        shstr += s.name.encode() + b"\0" if s.name else b""
        body += data
        if s.name == ".shstrtab":
            last = len(rows) - 1
    rows[last][4], rows[last][5] = len(body), len(shstr)
    body += shstr + bytes(-(len(body) + len(shstr)) % 4)
    struct.pack_into(end + "I", head, 28, 0)  # (no program headers)
    struct.pack_into(end + "I", head, 32, len(body))
    struct.pack_into(end + "HHH", head, 42, 0, 0, 40)
    struct.pack_into(end + "HH", head, 48, len(rows), last)
    body[:52] = head
    for r in rows:
        body += struct.pack(end + "10I", *r)
    out.write_bytes(body)
    return hashlib.sha256(body).hexdigest()


def dump_of(b64):
    """The partition's bytes, of the base64 a board printed of it."""
    return bytearray(b"".join(base64.b64decode(line) for line in b64.read_text().split()))


def renamed(dump, was, now):
    """How much of its ELF's SHA-256 the dump holds, made the shrunk ELF's."""
    n = next((n for n in range(64, 7, -1) if dump.find(was[:n].encode()) >= 0), 0)
    at = dump.find(was[:n].encode())
    dump[at : at + n] = now[:n].encode()
    return n


def main():
    tests = Path(sys.argv[1]) / "tests"
    for name, chip, was in (("esp32", "esp32", "coredump"), ("esp32c3", "esp32c3", "coredump"), ("esp32-tasks", "esp32", "coredump_bin")):
        dump = dump_of(tests / chip / (was + ".b64"))
        total = struct.unpack_from("<I", dump, 0)[0]
        body, mark = dump[: total - 4], bytes(dump[total - 4 : total])
        crc = struct.pack("<I", zlib.crc32(body)) == mark
        size = 4 if crc else 32
        assert crc or hashlib.sha256(dump[: total - 32]).digest() == bytes(dump[total - 32 : total]), "its checksum is of neither kind"
        if was == "coredump":
            source = tests / "test_apps" / "built_apps" / (chip + ".elf")
            now = shrink(source, on_stacks(tests / chip / "expected_output"), HERE / (name + ".elf"))
            assert renamed(dump, hashlib.sha256(source.read_bytes()).hexdigest(), now) >= 8, "it does not name its ELF"
        body = bytes(dump[: total - size])
        (HERE / (name + ".dump")).write_bytes(body + (struct.pack("<I", zlib.crc32(body)) if crc else hashlib.sha256(body).digest()))
        print(name, total, "CRC-32" if crc else "SHA-256")


if __name__ == "__main__":
    main()
