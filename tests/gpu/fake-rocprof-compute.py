"""A stand-in for ROCm's rocprof-compute, for blit's tests
(tests/drive/gpurecord.py): `profile --output-directory W -- program`
runs the program and leaves a workload in W; `analyze -p W --output-format
db --output-name N` writes N.db in the folder it runs in, an analysis
database as tests/drive/compute.py makes one. The test's switches, from
the environment:

  GPU_FAKE_LOG   a file each run's words are added to, a line each
  GPU_FAKE_ARCH  a GPU rocprof-compute does not profile ("gfx1100"): it
                 says so, as 3.9.0 does
"""

import os
import subprocess
import sys

args = sys.argv[1:]
if os.environ.get("GPU_FAKE_LOG"):
    with open(os.environ["GPU_FAKE_LOG"], "a") as f:
        f.write("rocprof-compute " + " ".join(args) + (" FOO=" + os.environ["FOO"] if os.environ.get("FOO") else "") + "\n")


def opt(name):
    return args[args.index(name) + 1] if name in args else None


print("\x1b[32mINFO\x1b[0m rocprof-compute version: 3.9.0")
if args[0] == "profile":
    arch = os.environ.get("GPU_FAKE_ARCH")
    if arch:
        print("\x1b[33mWARNING\x1b[0m \x1b[33mDetected GPU architecture: %s is currently NOT supported by the profile mode.\x1b[0m" % arch)
        print("   \x1b[32mINFO\x1b[0m Supported architectures: ['gfx908', 'gfx90a', 'gfx940', 'gfx941', 'gfx942', 'gfx950']")
        print("  \x1b[31mERROR\x1b[0m \x1b[31mCannot find a supported arch in rocminfo.\x1b[0m")
        sys.exit(1)
    work = opt("--output-directory")
    os.makedirs(work, exist_ok=True)
    with open(os.path.join(work, "pmc_perf.csv"), "w") as f:
        f.write("Dispatch_ID,Kernel_Name\n0,saxpy\n")
    sys.exit(subprocess.call(args[args.index("--") + 1 :]))
if args[0] == "analyze":
    if not os.path.exists(os.path.join(opt("-p"), "pmc_perf.csv")):
        print("  \x1b[31mERROR\x1b[0m No workload in %s" % opt("-p"))
        sys.exit(1)
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "drive"))
    import compute

    compute.make_analysis(opt("--output-name") + ".db")
    sys.exit(0)
sys.exit("rocprof-compute: no such mode " + args[0])
