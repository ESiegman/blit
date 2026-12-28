"""A stand-in for ROCm's rocprof-compute, for blit's tests
(tests/drive/gpurecord.py): `profile --output-directory W -- program`
runs the program and leaves a workload in W; `analyze -p W --output-format
db --output-name N` writes N.db in the folder it runs in, an analysis
database as tests/drive/compute.py makes one (with `-p A -p B`, one of both
workloads, A the baseline). The test's switches, from
the environment:

  GPU_FAKE_LOG   a file each run's words are added to, a line each
  GPU_FAKE_ARCH  a GPU rocprof-compute does not profile ("gfx1100"): it
                 says so, as 3.9.0 does
  GPU_FAKE_BARE  set: `analyze` has none of its Python packages, as where
                 only ROCm's own package of it is installed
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
    with open(os.path.join(work, "sysinfo.csv"), "w") as f:  # (some of its columns, as 3.9.0 writes them)
        f.write("workload_path,command,gpu_model,gpu_arch,compute_partition\n%s,%s,MI300X_A1,%s,SPX\n" % (work, " ".join(args[args.index("--") + 1 :]), os.environ.get("GPU_FAKE_WORKLOAD_ARCH", "gfx942")))
    sys.exit(subprocess.call(args[args.index("--") + 1 :]))
if args[0] == "analyze" and os.environ.get("GPU_FAKE_BARE"):
    print("  \x1b[31mERROR\x1b[0m The 'plotext==5.3.2' package was not found in the current execution environment.")
    sys.exit(1)
if args[0] == "analyze":
    paths = [args[i + 1] for i, a in enumerate(args) if a == "-p"]
    for p in paths:
        if not os.path.exists(os.path.join(p, "pmc_perf.csv")):
            print("  \x1b[31mERROR\x1b[0m No workload in %s" % p)
            sys.exit(1)
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "drive"))
    import compute

    out = opt("--output-name") + ".db"
    if len(paths) == 1:
        compute.make_analysis(out, name=os.path.normpath(paths[0]).split("/")[-2])
    else:  # (`-p A -p B`: one database of both, each named as rocprof-compute names it, its folder's parent)
        names = [os.path.normpath(p).split("/")[-2] for p in paths]
        compute.make_compared(out, names[0], names[1])
    print("\x1b[33mWARNING\x1b[0m Created file: " + out)
    sys.exit(0)
sys.exit("rocprof-compute: no such mode " + args[0])
