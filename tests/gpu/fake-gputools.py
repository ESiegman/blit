#!/usr/bin/env python3
"""A stand-in for the tools that write a GPU's code, for
tests/drive/gpucode_tab.py: linked under a tool's name it prints what the real
one printed for the same source (tests/gpu/code), with the folder it was
made in (/w) written as the one it runs in. Its words go to
$BLIT_FAKE_GPU_LOG, a line a run."""
import os
import sys

here = os.path.join(os.path.dirname(os.path.realpath(__file__)), "code")
tool, args = os.path.basename(sys.argv[0]), sys.argv[1:]
log = os.environ.get("BLIT_FAKE_GPU_LOG")
if log:
    with open(log, "a") as f:
        f.write(" ".join([tool] + [os.path.basename(a) if a.startswith("/") else a for a in args]) + "\n")


def said(name):
    with open(os.path.join(here, name)) as f:
        return f.read().replace("/w/", os.getcwd() + "/").replace('"/w"', '"%s"' % os.getcwd())


def out_file():
    return args[args.index("-o") + 1]


arch = next((a[len("-arch="):] for a in args if a.startswith("-arch=")), "sm_80")
if tool == "nvcc":
    source = next(a for a in args if a.endswith(".cu"))
    with open(source) as f:
        if "#error" in f.read():
            sys.exit("%s(1): error: #error directive" % source)
    if "-ptx" in args:
        sys.stdout.write(said("kernels.ptx").replace("sm_80", arch))
    else:
        with open(out_file(), "w") as f:
            f.write("cubin for " + arch)
        sys.stderr.write(said("kernels.ptxas").replace("sm_80", arch))
elif tool == "nvdisasm":
    with open(args[-1]) as f:
        arch = f.read().split()[-1]
    sys.stdout.write(said("kernels.sass").replace("sm_80", arch))
elif tool == "cuobjdump":
    what = args[0]
    kinds = {"elf": "cubin", "ptx": "ptx"}
    if what[2:] in kinds and what[1] == "l":
        for k, a in enumerate(("sm_80", "sm_90")):
            print("%s file    %d: app.%s.%s" % (what[2:].upper(), k + 1, a, kinds[what[2:]]))
    elif what[2:] in kinds and what[1] == "x":
        name = "app" + args[1]
        with open(name, "w") as f:
            f.write(said("kernels.ptx") if what[2:] == "ptx" else "cubin for " + args[1].split(".")[1])
    elif what == "-res-usage":
        sys.stdout.write(said("kernels.usage"))
elif tool == "glslc":
    sys.stdout.write(said("blur.comp.spvasm"))
elif tool == "spirv-dis":
    sys.stdout.write(said("blur.comp.spvasm"))
elif tool == "xcrun":
    with open(out_file(), "w") as f:
        f.write(said("blur.metal.ll"))
elif tool == "llvm-dis":
    sys.stdout.write(said("picture.frag.ll"))
else:
    sys.exit("fake-gputools: no " + tool)
