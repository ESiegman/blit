"""The ELF reader and address to source (src/core/elf.*, src/core/addrsrc.*), through
blit_elf_test beside blit, against binutils' addr2line:
- the two fixtures in tests/elf, built from its sources by Arm GNU 15.2
  (motor-m0.elf: Cortex-M0+, little-endian, DWARF 5, a build id;
  motor-m0-be-dwarf4-zlib.elf: big-endian, DWARF 4, its debug sections
  compressed with zlib; both with -fdebug-prefix-map=...=/blit-fixture),
  whose answers are written here;
- where arm-none-eabi-gcc and its addr2line are installed: the sources
  built with DWARF 2, 3, 4 and 5, in both byte orders, compressed and not,
  every function and hundreds of addresses in their code answered as
  `addr2line -pfiaC` answers them;
- where this machine's cc makes ELFs (Linux): the same for a host build,
  and for blit itself (ELF64, DWARF 5, C++: names demangled, inlined
  frames, thousands of units);
- each ELF cut short and damaged, read without a fault.
"""

import glob
import itertools
import os
import re
import shutil
import subprocess
import sys


def fixtures(t):
    return os.path.join(t.here, "elf")


def elf_test(t):
    """blit_elf_test, beside blit (None, said as a failure, where it is not)."""
    b = os.path.join(os.path.dirname(t.binary), "blit_elf_test")
    t.check("blit_elf_test beside blit", os.access(b, os.X_OK), True)
    return b if os.access(b, os.X_OK) else None


def out(cmd, stdin=None, err=False):
    """What a command printed (its stderr too where err), its last newlines left off, as $(...) has it."""
    r = subprocess.run(cmd, input=stdin, stdout=subprocess.PIPE, stderr=subprocess.STDOUT if err else subprocess.DEVNULL, text=True)
    return r.stdout.rstrip("\n")


def bar(text):
    """Its lines each followed by "|" (a shell suite's `tr '\\n' '|'`)."""
    return "".join(l + "|" for l in text.split("\n")) if text else ""


def blocks(text):
    """An address's lines together: the lines from one "0x" line to the next."""
    bs = []
    for l in text.split("\n"):
        if l.startswith("0x") or not bs:
            bs.append([])
        bs[-1].append(l)
    return bs


DISCRIMINATOR = re.compile(r" \(discriminator [0-9]+\)")


def same(t, bin_, elf, addr2line, what):
    """Every function and 400 addresses in its code, as addr2line answers them
    (its discriminators aside). An address answered otherwise is asked of
    addr2line again on its own, twice, and its second answer taken: for a C++
    function the debug information gives no linkage name, binutils' first
    answer names the code with the symbol table's function around it (an
    inlined helper's frame named after the function it was inlined into),
    then keeps the debug information's name unless that symbol starts where
    the function's code does, so that what it says depends on what was asked
    before. The reader gives that second answer, whatever was asked before."""
    addrs = out([bin_, "addrs", elf, "400", "7"]) + "\n"
    ours = blocks(out([bin_, "lookup", elf], stdin=addrs))
    theirs = blocks(DISCRIMINATOR.sub("", out([addr2line, "-pfiaC", "-e", elf], stdin=addrs)))
    differ = [o[0].split(":")[0] for o, th in itertools.zip_longest(ours, theirs, fillvalue=[""]) if o != th]
    wrong = []
    for a in differ:
        o = out([bin_, "lookup", elf, a])
        lines = DISCRIMINATOR.sub("", out([addr2line, "-pfiaC", "-e", elf], stdin="%s\n%s\n" % (a, a))).split("\n")
        n, second = 0, []
        for l in lines:
            if l.startswith("0x"):
                n += 1
            if n == 2:
                second.append(l)
        th = "\n".join(second)
        if o != th:
            wrong.append((o, th))
    n = len(addrs.split("\n")) - 1
    name = os.path.basename(addr2line)
    if wrong:
        got = "%d of %d addresses not as %s answers them" % (len(wrong), n, name)
        for o, th in wrong[:3]:
            got += "\n    ours:   %s\n    theirs: %s" % (o, th)
    else:
        got = "all %d addresses as %s answers them" % (n, name)
        if os.environ.get("ELF_SAY"):
            print("%s: %s (%d asked again on their own)" % (what, got, len(differ)))
    t.check(what, got, "all %d addresses as %s answers them" % (n, name))


def damaged(t, bin_, elf, rounds, what):
    r = subprocess.run([bin_, "damage", elf, str(rounds), "3"], stdout=subprocess.DEVNULL)
    t.check("%s cut short and damaged" % what, r.returncode, 0)


def built(t, cmd, cwd, what):
    r = subprocess.run(cmd, cwd=cwd)
    t.check("built: %s" % what, r.returncode, 0)


def test_the_fixtures(t):
    b = elf_test(t)
    if not b:
        return
    F = fixtures(t)
    t.check(
        "the fixture's header, sections, symbols and build id",
        bar(out([b, "info", F + "/motor-m0.elf"])),
        "ELF32 little-endian ARM, type 2, entry 0x803d, 19 sections, 3 segments, 14 symbols, build id f0fc20d25fc8ac728e352efec955db584f2a7aa1|2 units|",
    )
    t.check(
        "its addresses: an inlined function's frame, then the function it was inlined into; nothing outside its sections",
        bar(out([b, "lookup", F + "/motor-m0.elf", "0x8044", "0x8052", "0x8028", "0x0", "0x9999"])),
        "0x00008044: store at /blit-fixture/motor.c:9| (inlined by) pid_step at /blit-fixture/motor.c:15|0x00008052: motor_run at /blit-fixture/motor.c:22|0x00008028: main at /blit-fixture/main.c:14|0x00000000: ?? ??:0|0x00009999: ?? ??:0|",
    )
    t.check(
        "big-endian, DWARF 4, compressed",
        bar(out([b, "info", F + "/motor-m0-be-dwarf4-zlib.elf"])),
        "ELF32 big-endian ARM, type 2, entry 0x8019, 18 sections, 2 segments, 14 symbols, build id none|2 units|",
    )
    t.check(
        "its addresses",
        bar(out([b, "lookup", F + "/motor-m0-be-dwarf4-zlib.elf", "0x8020", "0x802e", "0x8004"])),
        "0x00008020: store at /blit-fixture/motor.c:9| (inlined by) pid_step at /blit-fixture/motor.c:15|0x0000802e: motor_run at /blit-fixture/motor.c:22|0x00008004: main at /blit-fixture/main.c:14|",
    )
    text = t.write("text", "not an ELF\n")
    t.check("a file that is not an ELF", out([b, "info", text], err=True), "%s: not an ELF" % text)
    with open(F + "/motor-m0.elf", "rb") as f:
        cut = t.write("cut", f.read(40))
    t.check("one cut short in its header", out([b, "info", cut], err=True), "%s: not an ELF this reads (its class or byte order)" % cut)
    damaged(t, b, F + "/motor-m0.elf", 3000, "the fixture")
    damaged(t, b, F + "/motor-m0-be-dwarf4-zlib.elf", 3000, "the compressed fixture")


def test_arms_toolchain(t):
    # Arm's toolchain: every DWARF version, both byte orders, compressed or not.
    b = elf_test(t)
    if not b:
        return
    gcc = shutil.which("arm-none-eabi-gcc") or next(iter(sorted(glob.glob(os.path.expanduser("~/.local/opt/arm-gnu-toolchain-*/bin/arm-none-eabi-gcc")))), None)
    if not gcc or not os.access(gcc[: -len("gcc")] + "addr2line", os.X_OK):
        t.skip("no arm-none-eabi-gcc and addr2line here: the reader is not checked against Arm's builds")
    addr2line = gcc[: -len("gcc")] + "addr2line"
    arm = t.path("arm")
    os.makedirs(arm)
    for f in glob.glob(fixtures(t) + "/*.c") + glob.glob(fixtures(t) + "/*.h"):
        shutil.copy(f, arm)
    for v in (2, 3, 4, 5):
        for e in ("little", "big"):
            for z in ("none", "zlib"):
                elf = "%s/m0-%s-dwarf%d-%s.elf" % (arm, e, v, z)
                what = "DWARF %d, %s-endian, compressed: %s" % (v, e, z)
                built(t, [gcc, "-mcpu=cortex-m0plus", "-mthumb", "-m%s-endian" % e, "-O2", "-gdwarf-%d" % v, "-gz=%s" % z, "-nostdlib", "-e", "_start", "main.c", "motor.c", "ring.c", "-o", elf], arm, what)
                same(t, b, elf, addr2line, what)
    # LTO and no debug information: the local functions' FILE symbol has no
    # name (the partition's), a file binutils writes as nothing (" at :?"),
    # the global ones none (" at ??:?").
    built(t, [gcc, "-mcpu=cortex-m0plus", "-mthumb", "-O2", "-flto", "-nostdlib", "-e", "_start", "main.c", "motor.c", "ring.c", "-o", "lto.elf"], arm, "LTO")
    same(t, b, arm + "/lto.elf", addr2line, "LTO, no debug information")


def test_this_machines_compiler(t):
    # This machine's compiler, where it makes ELFs, and blit itself.
    b = elf_test(t)
    if not b:
        return
    if not sys.platform.startswith("linux") or not shutil.which("cc") or not shutil.which("addr2line"):
        t.skip("this machine's programs are not ELFs (or it has no addr2line): blit and a host build are not checked")
    host = t.path("host")
    os.makedirs(host)
    for f in glob.glob(fixtures(t) + "/*.c") + glob.glob(fixtures(t) + "/*.h"):
        shutil.copy(f, host)
    for v in (4, 5):
        elf = "%s/host-dwarf%d.elf" % (host, v)
        built(t, ["cc", "-O2", "-gdwarf-%d" % v, "-nostdlib", "-static", "-no-pie", "-fno-stack-protector", "-e", "_start", "main.c", "motor.c", "ring.c", "-o", elf], host, "this machine's cc, DWARF %d" % v)
        same(t, b, elf, "addr2line", "this machine's cc, DWARF %d" % v)
    # (A sanitizer's build of blit is gigabytes, more than the reader takes
    # (2 GB), and the suite was still at it after an hour: its agent, built
    # the same way. So for a build that counts its lines, ten times slower.)
    if t.slowdown > 1:
        same(t, b, os.path.join(os.path.dirname(t.binary), "blit-agent"), "addr2line", "blit's agent")
    else:
        same(t, b, t.binary, "addr2line", "blit itself")
    damaged(t, b, host + "/host-dwarf5.elf", 2000, "this machine's build")
