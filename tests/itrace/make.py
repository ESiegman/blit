#!/usr/bin/env python3
"""Makes recorded.txt, the recordings tests/itrace_test.cpp and
tests/drive/itrace.py decode: README.md says when, and with what.

make.py ARM.elf RV.elf RISCV-TRACE-SPEC > recorded.txt

Both programs are run in QEMU, which logs every instruction's address.
From those logs alone, and never through blit's own code: the Micro Trace
Buffer's packets are written here, from Arm's description of them; RISC-V's
by the specification's own encoder model.
"""

import csv
import os
import re
import struct
import subprocess
import sys
import tempfile


def ran(elf, prefix, qemu):
    """What QEMU ran, from the call of work() to that of fill(): (address, size, words of the instruction)."""
    code, at, names = {}, 0, {}
    for l in subprocess.run([prefix + "objdump", "-d", elf], capture_output=True, text=True, check=True).stdout.splitlines():
        m = re.match(r"([0-9a-f]+) <(\w+)>:", l)
        if m:
            names[m[2]] = int(m[1], 16)
        m = re.match(r"\s*([0-9a-f]+):\t([0-9a-f ]+?)\s*\t(.*)", l)
        if m:
            code[int(m[1], 16)] = (len(m[2].replace(" ", "")) // 2, m[3].split(";")[0].split("@")[0].strip())
    with tempfile.TemporaryDirectory() as d:
        try:
            subprocess.run(qemu + ["-nographic", "-monitor", "none", "-serial", "none", "-kernel", elf, "-accel", "tcg,one-insn-per-tb=on", "-d", "exec,nochain", "-D", d + "/log"], timeout=0.5, stdin=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        except subprocess.TimeoutExpired:
            pass
        out = []
        for l in open(d + "/log"):
            m = re.match(r"Trace \d+: 0x\w+ \[\w+/(\w+)/", l)
            if m:
                out.append(int(m[1], 16))
                if out[-1] == names["fill"]:
                    break
            elif l.startswith("Stopped"):
                out.pop()  # (it did not run: it is logged again)
    start = next(i for i, pc in enumerate(out) if "<work>" in code.get(pc, (0, ""))[1])
    return [(pc,) + code[pc] for pc in out[start:]], code


def text(elf, prefix, last):
    """The program's code, up to `last`."""
    out = subprocess.run([prefix + "objdump", "-h", elf], capture_output=True, text=True, check=True).stdout
    m = re.search(r"\.text\s+(\w+)\s+(\w+)\s+\w+\s+(\w+)", out)
    at, off = int(m[2], 16), int(m[3], 16)
    return at, open(elf, "rb").read()[off:off + last - at]


def mtb(steps):
    """Two words each time the program does not go on to the next instruction."""
    out, handling = b"", False
    for i in range(1, len(steps)):
        (pc, size, what), to = steps[i - 1], steps[i][0]
        if to == pc + size and not re.match(r"(svc)\b", what):
            continue
        start = 1 if not out else 0
        if what.startswith("svc"):  # (the exception's source: where the program goes on after it)
            out += struct.pack("<II", pc + size | 1, to | start)
            handling = True
        elif handling and what == "bx\tlr":
            out += struct.pack("<II", pc, 0xFFFFFFF8) + struct.pack("<II", 0xFFFFFFF8, to)
            handling = False
        else:
            out += struct.pack("<II", pc, to | start)
    return out


def etrace(steps, spec):
    """The reference encoder's packets: a header with the length, the payload."""
    flow = os.path.join(spec, "referenceFlow")
    with tempfile.TemporaryDirectory() as d:
        conf = open(flow + "/tests/config_files/i_template.scf").read()
        for name, value in {"iaddress_width_p": 32, "iaddress_lsb_p": 1, "context_width_p": 0, "nocontext_p": 1, "ecause_width_p": 6}.items():
            conf = re.sub(r"(?m)^%s=.*" % name, "%s=%d" % (name, value), conf)
        open(d + "/static", "w").write(conf)
        conf = open(flow + "/tests/config_files/i_template.ucf").read()
        open(d + "/user", "w").write(conf.replace("file-stem = NOT_SET", "file-stem = " + d + "/run").replace("resync-max = 1\n", "resync-max = 8\n"))
        with open(d + "/run_input", "w", newline="") as f:
            w = csv.writer(f)
            w.writerow(["itype_0", "cause", "tval", "priv", "iaddr_0", "context", "ctype", "iretire_0", "ilastsize_0"])
            for i in range(len(steps) - 1):
                (pc, size, what), to = steps[i], steps[i + 1][0]
                name = what.split("\t")[0]
                trap = name == "ecall"
                # (mret as a jump through a register: the model leaves its target
                # out where the privilege stays, which the specification's decoder needs)
                kind = 1 if trap else (5 if to != pc + size else 4) if re.match(r"b(eq|ne|lt|ge|gt|le)", name) else 6 if name in ("jr", "jalr", "ret", "mret") else 0
                w.writerow([kind, 11 if trap else 0, 0, 3, "%x" % pc, 0, 0, 0 if trap else size // 2, size // 4])
        subprocess.run([sys.executable, flow + "/scripts/encoder_model.py", "-c", d + "/static", "-u", d + "/user"], cwd=d, check=True, stdout=sys.stderr)
        return open(d + "/run_input.te_inst_raw", "rb").read(), list(csv.DictReader(open(d + "/run_input.te_inst")))


def espressif(packets):
    """The same packets as an ESP32-P4's encoder lays them out (its technical
    reference manual): each after a byte with its length and two with its
    number; an address on whole bytes, after the bits that say why it is
    there; and 14 zero bytes now and then (each 128 packets; here 16)."""
    out = b""
    for n, p in enumerate(packets):
        bits = []

        def field(name, count):
            v = p[name] if name in p else name
            v = int(v, 16) if name in ("address", "tval") else int(v)
            bits.extend(v >> i & 1 for i in range(count))

        form, sub = int(p["format"]), p["subformat"]
        field("format", 2)
        size = None
        if form == 3:
            field("subformat", 2)
            if sub in "01":
                field("branch", 1)
                field("1", 1)  # (machine mode)
                if sub == "1":
                    field("ecause", 6)
                    field("interrupt", 1)
                    field("thaddr", 1)
                field("address", 31)
                bits += [bits[-1]] * 3
                if sub == "1" and p["interrupt"] == "0":
                    field("tval", 32)
            else:
                field("1", 1)
                field("0", 1)
                field("qual_status", 2)
                field("0", 6)
        else:
            if form == 1:
                count = int(p["branches"])
                field("branches", 5)
                field("branch_map", next(w for w in (1, 3, 7, 15, 31) if w >= (count or 31)))
            if form == 2 or count:
                field("notify", 1)
                field("updiscon", 1)
                bits += [0] * (-len(bits) % 8)
                field("address", 31)
                bits.append(bits[-1])
                size = next(k for k in (8, 16, 24, 32) if len(set(bits[len(bits) - 32 + k - 1:])) == 1)
                bits = bits[:len(bits) - 32 + size]
            else:
                bits += [bits[-1]] * 2
        payload = bytes(sum(b << i for i, b in enumerate(bits[k:k + 8])) for k in range(0, len(bits), 8))
        if not n % 16:
            out += bytes(14)
        out += struct.pack("<BH", len(payload) + 3, n) + payload
    return out


def put(name, data):
    print(name)
    for i in range(0, len(data), 60):
        print("  " + data[i:i + 60].hex())


def said(name, steps):
    """What ran: each stretch, where it was left to go elsewhere."""
    out = [[steps[0][0], 0]]
    for (pc, size, _), (to, _, _) in zip(steps, steps[1:]):
        out[-1][1] = pc + size
        if to != pc + size:
            out.append([to, 0])
    print(name)
    out = ["%x-%x" % (a, b) for a, b in out if b]
    for i in range(0, len(out), 8):
        print("  " + " ".join(out[i:i + 8]))


def main():
    arm, rv, spec = sys.argv[1:4]
    print("# Made by tests/itrace/make.py. Each: its name, then its bytes (or the\n# addresses run) in the lines below it.")
    steps, code = ran(arm, "arm-none-eabi-", ["qemu-system-arm", "-M", "mps2-an385"])
    at, bytes_ = text(arm, "arm-none-eabi-", steps[-1][0])
    put("arm code %x" % at, bytes_)
    said("arm ran", steps)
    put("arm mtb", mtb(steps))
    steps, code = ran(rv, "riscv64-unknown-elf-", ["qemu-system-riscv32", "-M", "sifive_e", "-m", "16K"])
    at, bytes_ = text(rv, "riscv64-unknown-elf-", steps[-1][0])
    put("rv code %x" % at, bytes_)
    said("rv ran", steps)
    raw, packets = etrace(steps, spec)
    put("rv etrace", raw)
    put("rv espressif", espressif(packets))


main()
