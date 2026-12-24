#!/usr/bin/env python3
"""The tests' HIP programs as CUDA's: port.py race.hip race.cu
(what hipify does the other way, for the few names these use)."""
import re
import sys


def ported(text):
    text = text.replace("hip/hip_runtime.h", "cuda_runtime.h").replace("hipHostFree", "cudaFreeHost").replace("hipHostMalloc", "cudaHostAlloc")
    text = re.sub(r"\b(\w+)\.cu is this file for CUDA: tests/gpurace/port.py writes it", r"\1.hip as tests/gpurace/port.py writes it for CUDA", text)
    return re.sub(r"\bhip(?=[A-Z])", "cuda", text)


if __name__ == "__main__":
    with open(sys.argv[1]) as f, open(sys.argv[2], "w") as out:
        out.write(ported(f.read()))
