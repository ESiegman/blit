"""Stand-ins for hipcc and nvcc (`standin.py hipcc ARGUMENTS...`), for the race
checker's driven tests: the host's half of a file with kernels is written out
as C++ (a stub for each kernel, a call for each launch, as the real compilers
do) and compiled by the machine's own C++ compiler, ThreadSanitizer and all;
the GPU's half, asked for as text, is what the real compiler made of
tests/gpurace/race.hip and race.cu (recorded/). Scabbard's pass, when it is
linked in, is a program's end that writes the report recorded from it.
"""

import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SOURCES = (".hip", ".cu", ".cpp")


def recorded(name):
    with open(os.path.join(HERE, "recorded", name), encoding="utf-8") as f:
        return f.read()


def host_half(path, device):
    """A file's host half: as many lines, each where it was."""
    with open(path, encoding="utf-8") as f:
        text = f.read()
    names = {}

    def kernel(m):
        name, params, body = m.group(1), m.group(2), m.group(3)
        found = re.search(r"\b_Z\d+%s\w+" % name, device)
        names[name] = found.group(0) if found else name
        own = [re.search(r"(\w+)$", p.strip()).group(1) for p in params.split(",")]
        stub = "void %s(%s) { void* args[] = {%s}; gpu_launch(reinterpret_cast<const void*>(&%s), args); }" % (name, params, ", ".join("(void*)&" + p for p in own), name)
        return stub + "\n" * body.count("\n")

    text = re.sub(r"__global__ void (\w+)\(([^)]*)\) \{(.*?\n)\}", kernel, text, flags=re.S)
    text = re.sub(r"(\w+)<<<(.*?)>>>\(((?:[^();]|\([^)]*\))*)\);", r"(gpu_given(\2), \1(\3));", text)
    for name, mangled in names.items():
        text += 'static gpu_kernel gpu_of_%s(reinterpret_cast<const void*>(&%s), "%s");\n' % (name, name, mangled)
    return '#line 1 "%s"\n%s' % (path, text)


def main():
    nvcc = sys.argv[1] == "nvcc"
    args = sys.argv[2:]
    device = recorded("race.cu.ptx" if nvcc else "race.hip.ll")
    if "--version" in args:
        print("nvcc: NVIDIA (R) Cuda compiler driver (a stand-in)" if nvcc else "HIP version: 7.2.0 (a stand-in)")
        return 0
    given, i, kernels = [], 0, []
    out = ""
    while i < len(args):
        a = args[i]
        if a == "-Xcompiler":
            i += 1
            given += args[i].split(",")
        elif a == "-Xlinker":
            i += 1
            given.append("-Wl," + args[i])
        elif a in ("-x", "-gencode"):
            i += 1
        elif a == "-o":
            i += 1
            out = args[i]
        elif a.endswith(SOURCES) and not a.startswith("-"):
            kernels.append(a)
        elif not a.startswith(("--offload-arch", "-Wno-option-ignored", "-fgpu-rdc", "-foffload-lto", "-fpass-plugin", "-lrtl", "-ldefaultStream", "--cuda-device-only", "-emit-llvm", "-ptx", "-lineinfo", "-allow")):
            given.append(a)
        i += 1
    if "--cuda-device-only" in args or "-ptx" in args:
        with open(kernels[0], encoding="utf-8") as f:
            if "BLIT_NO_DEVICE_TEXT" in f.read():
                return 1
        with open(out, "w", encoding="utf-8") as f:
            source = os.path.abspath(kernels[0])
            f.write(device.replace('"race.hip", directory: "/p"', '"%s", directory: "/"' % source).replace("/p/race.cu", source))
        return 0
    link = "-c" not in given
    if link:
        given += ["-L" + os.environ["STANDIN_GPU"], "-Wl,-rpath," + os.environ["STANDIN_GPU"], "-lcudart" if nvcc else "-lamdhip64", "-lpthread"]
    with tempfile.TemporaryDirectory() as tmp:
        files = []
        for path in kernels:
            with open(path, encoding="utf-8") as f:
                has = "_runtime.h" in f.read()
            if not has:  # (one with nothing of the GPU's, CMake's probes among them)
                files.append(path)
                continue
            files.append(os.path.join(tmp, "%d.cpp" % len(files)))
            with open(files[-1], "w", encoding="utf-8") as f:
                f.write(host_half(path, device))
        if link and "-lrtl" in args:
            files.append(os.path.join(HERE, "scabbard.cpp"))
            given.append('-DREPORT="%s"' % os.path.join(HERE, "recorded", os.environ.get("STANDIN_REPORT", "scabbard.txt")))
        own = ["-I" + os.path.join(HERE, "include")] + ["-I" + os.path.dirname(os.path.abspath(k)) for k in kernels]
        return subprocess.call([os.environ.get("STANDIN_CXX", "c++"), "-std=c++17", "-w"] + own + files + given + (["-o", out] if out else []))


sys.exit(main())
