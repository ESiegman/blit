#!/usr/bin/env python3
"""A stand-in for the compilers and listers of AMD's and NVIDIA's GPU code,
for tests/drive/kernelcheck.py: linked under a tool's name it prints what the
real one printed for tests/gpu/flow/checks.hip, the folder it was made in
(/w) written as the one it runs in. A source with "// put right" in it gives
one small kernel with nothing to find, one with "// unoptimized" the kernel
as clang -O0 leaves it (its variables, and the lanes' masks, in memory)."""
import os
import re
import sys

here = os.path.join(os.path.dirname(os.path.realpath(__file__)), "flow")
tool, args = os.path.basename(sys.argv[0]), sys.argv[1:]
FINE = """\t.file\t0 "/w" "checks.hip"
_Z4finePf:
\t.loc\t0 8 1 ; checks.hip:8:1
\ts_load_dwordx2 s[0:1], s[4:5], 0x0
\ts_barrier
\ts_endpgm
"""
SLOW = """\t.file\t0 "/w" "checks.hip"
_Z4finePf:
\t.loc\t0 8 1 ; checks.hip:8:1
\tbuffer_load_dword v1, off, s[0:3], s33 ; 4-byte Folded Reload
\tv_readlane_b32 s4, v1, 0
\tv_readlane_b32 s5, v1, 1
\ts_and_saveexec_b64 s[6:7], s[4:5]
\ts_cbranch_execz .LBB0_2
\ts_barrier
.LBB0_2:
\ts_or_b64 exec, exec, s[6:7]
\ts_endpgm
"""


def said(name, source="checks.hip"):
    with open(os.path.join(here, name)) as f:
        return f.read().replace("/w/", os.getcwd() + "/").replace('"/w"', '"%s"' % os.getcwd()).replace("checks.hip", source)


def part(name, which):
    """A program's listing, its notes or its places."""
    return re.split(r"^--- \w+\n", said(name), flags=re.M)[which]


if tool in ("hipcc", "nvcc"):
    source = next(a for a in args if a.endswith((".hip", ".cu")))
    with open(source) as f:
        text = f.read()
    source = os.path.basename(source)
    if tool == "hipcc":
        small = FINE if "// put right" in text else SLOW if "// unoptimized" in text else ""
        sys.stdout.write(small.replace("/w", os.getcwd()) or said("gfx90a.s", source))
        sys.stderr.write("" if small else said("gfx90a.err", source))
    elif "-ptx" in args:
        sys.stdout.write(said("checks.ptx", source))
    else:
        with open(args[args.index("-o") + 1], "w") as f:
            f.write(source)
        sys.stderr.write(said("sm_90.err", source))
elif tool == "nvdisasm":
    with open(args[-1]) as f:
        sys.stdout.write(said("sm_90.sass", f.read()))
elif tool == "llvm-objdump":
    sys.stdout.write(part("gfx90a.program", 0))
elif tool == "llvm-readelf":
    sys.stdout.write(part("gfx90a.program", 1))
elif tool == "llvm-symbolizer":
    asked = {int(a, 16) for a in sys.stdin.read().split()}
    sys.stdout.write("\n\n".join(p for p in part("gfx90a.program", 2).split("\n\n") if p.startswith("0x") and int(p.split("\n")[0], 16) in asked) + "\n")
elif tool == "xcrun":
    with open(args[args.index("-o") + 1], "w") as f, open(os.path.join(here, "..", "code", "blur.metal.ll")) as g:
        f.write(g.read())
else:
    sys.exit("fake-kernelcheck: no " + tool)
