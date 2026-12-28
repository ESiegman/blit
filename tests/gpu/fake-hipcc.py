#!/usr/bin/env python3
"""A stand-in for ROCm's hipcc (or amdclang++) for tests/drive/isa.py: its
words are written to $BLIT_FAKE_HIPCC_LOG; a device-only compile to
assembly (--cuda-device-only -S) prints isa/kernels.s, made for the source
and with the wavefront size of the GPU it is given, and the resource remarks clang 18 printed for it; an
--offload-arch=native compile fails as clang does on a machine with no GPU,
or is for $BLIT_FAKE_NATIVE.
A source with "// renumbered" in it gets its VGPRs numbered ten higher (the
same code, other registers), one with "// slower" an s_sleep before each
s_endpgm."""
import os
import re
import sys

here = os.path.dirname(os.path.abspath(__file__))
args = sys.argv[1:]
log = os.environ.get("BLIT_FAKE_HIPCC_LOG")
if log:
    with open(log, "a") as f:
        f.write(" ".join(args) + "\n")
native = os.environ.get("BLIT_FAKE_NATIVE")
if "--offload-arch=native" in args and not native:
    sys.stderr.write("clang++: error: cannot determine amdgcn architecture: amdgpu-arch: no GPU found; consider passing it via '--offload-arch'\n")
    sys.exit(1)
if "--cuda-device-only" not in args or "-S" not in args:
    sys.stderr.write("fake-hipcc: only a device-only compile to assembly\n")
    sys.exit(2)
source = next(a for a in reversed(args) if a.endswith(".hip"))
source = os.path.abspath(source)
folder = os.path.dirname(source)
with open(source) as f:
    said = f.read()
with open(os.path.join(here, "isa", "kernels.s")) as f:
    asm = f.read().replace("@DIR@", folder).replace('"kernels.hip"', '"%s"' % os.path.basename(source))
if native:
    asm = asm.replace("amdgcn-amd-amdhsa--gfx1100", "amdgcn-amd-amdhsa--" + native)
if (native or next((a[15:] for a in args if a.startswith("--offload-arch=")), "")).startswith("gfx9"):
    asm = asm.replace(".wavefront_size: 32", ".wavefront_size: 64")  # (these GPUs' only)
if "// renumbered" in said:
    asm = re.sub(r"\bv\[(\d+):(\d+)\]", lambda m: "v[%d:%d]" % (int(m.group(1)) + 10, int(m.group(2)) + 10), asm)
    asm = re.sub(r"(?<![\w.])v(\d+)\b", lambda m: "v%d" % (int(m.group(1)) + 10), asm)
if "// slower" in said:
    asm = asm.replace("\ts_endpgm", "\ts_sleep 1\n\ts_endpgm")
sys.stdout.write(asm)
with open(os.path.join(here, "isa", "remarks.txt")) as f:
    sys.stderr.write(f.read().replace("kernels.hip", source))
