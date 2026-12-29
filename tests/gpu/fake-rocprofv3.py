"""A stand-in for ROCm's rocprofv3, for blit's tests (tests/drive/gpurecord.py):
the program run, and what rocprofv3 1.4.1 writes for it in the format it
writes (its kernel trace's columns as one recorded on an RX 7900 XT, its PC
samples' as its tool library names them): a rocpd database
(NAME_results.db), or CSV (NAME_kernel_trace.csv, and
NAME_pc_sampling_stochastic.csv or _host_trap.csv). The test's switches,
from the environment:

  GPU_FAKE_LOG      a file each run's words are added to, a line each
  GPU_FAKE_PCS      the PC sampling methods this "GPU" can: "stochastic",
                    "host_trap", or "none" (as rocprofv3 refuses the rest)
  GPU_FAKE_NO_BETA  set: a later rocprofv3 that does not know
                    --pc-sampling-beta-enabled
  GPU_FAKE_SHORT    set: the kernels were over before the first PC sample,
                    so there is no file of samples; "nothing": nor of kernels
"""

import os
import sqlite3
import subprocess
import sys

args = sys.argv[1:]
if os.environ.get("GPU_FAKE_LOG"):
    with open(os.environ["GPU_FAKE_LOG"], "a") as f:
        f.write("rocprofv3 " + " ".join(args) + (" FOO=" + os.environ["FOO"] if os.environ.get("FOO") else "") + "\n")
if "--" not in args:
    sys.exit("rocprofv3: error: the program to run comes after --")
cut = args.index("--")
opts, program = args[:cut], args[cut + 1 :]


def opt(name, default=None):
    return opts[opts.index(name) + 1] if name in opts else default


if os.environ.get("GPU_FAKE_NO_BETA") and "--pc-sampling-beta-enabled" in opts:
    sys.stderr.write("usage: rocprofv3 [options] -- <application> [application options]\nrocprofv3: error: unrecognized arguments: --pc-sampling-beta-enabled\n")
    sys.exit(2)
method = opt("--pc-sampling-method")
if method and method not in os.environ.get("GPU_FAKE_PCS", "stochastic host_trap").split():
    sys.stderr.write(
        "E1201 18:41:27.624904  437223 tool.cpp:2508] Given PC sampling configuration is not supported on any of the agents."
        "See supported configurations with 'rocprofv3-avail info --pc-sampling'\n"
    )
    sys.exit(1)

out_dir, name = opt("-d", "."), opt("-o", "run")
os.makedirs(out_dir, exist_ok=True)
code = subprocess.call(program)
short = os.environ.get("GPU_FAKE_SHORT")
if short == "nothing":
    sys.stderr.write("rocprofv3: no kernel was dispatched\n")
    opts = ["--output-format", "none"]
if short:  # (what 1.4.1 says after a run, whatever came of it)
    sys.stderr.write("E1228 17:19:06.904421    1678 output_stream.cpp:112] Opened result file: run_agent_info.csv\n")
sys.stderr.write("W1201 18:41:27.551255  437207 simple_timer.cpp:55] [rocprofv3] tool finalization ::     0.014832 sec\n")
base = os.path.join(out_dir, name)
source = os.path.join(os.path.dirname(os.path.abspath(program[-1] if program[0] == "env" else program[0])), "saxpy.hip")
if program[0] == "env":  # (the program is the first word env does not take as NAME=value)
    source = os.path.join(os.path.dirname(os.path.abspath(next(w for w in program[1:] if "=" not in w))), "saxpy.hip")

FILL, SAXPY = "__amd_rocclr_fillBufferUnAligned", "saxpy(float, float const*, float*, int)"
if "rocpd" in opt("--output-format", "rocpd"):
    db = sqlite3.connect(base + "_results.db")
    for q in (
        "CREATE TABLE rocpd_metadata (id INTEGER PRIMARY KEY, tag TEXT, value TEXT)",
        "INSERT INTO rocpd_metadata VALUES (1, 'schema_version', '3.0.4'), (5, 'schema_creation_time', '2026-12-01 18:41:27')",
        "CREATE TABLE processes (command TEXT, hostname TEXT, start INTEGER)",
        "CREATE TABLE rocpd_info_agent (type TEXT, absolute_index INTEGER, name TEXT, product_name TEXT)",
        "INSERT INTO rocpd_info_agent VALUES ('CPU', 0, 'AMD Ryzen 9 9950X3D 16-Core Processor', 'AMD Ryzen 9 9950X3D 16-Core Processor'), ('GPU', 1, 'gfx1100', 'AMD Radeon RX 7900 XT')",
        "CREATE TABLE kernels (name TEXT, start INTEGER, \"end\" INTEGER, agent_abs_index INTEGER, queue TEXT)",
        "CREATE TABLE memory_copies (name TEXT, start INTEGER, \"end\" INTEGER)",
    ):
        db.execute(q)
    db.execute("INSERT INTO processes VALUES (?, 'archlinux', 1)", (" ".join(program[program.index(next(w for w in program if "=" not in w and w != "env")) :]),))
    for k in ((FILL, 1_000_000, 1_011_240), (SAXPY, 1_200_000, 1_227_159), (SAXPY, 1_300_000, 1_327_000), (SAXPY, 1_400_000, 1_427_000)):
        db.execute("INSERT INTO kernels VALUES (?, ?, ?, 1, 'Queue 1')", k)
    db.execute("INSERT INTO memory_copies VALUES ('MEMORY_COPY_HOST_TO_DEVICE', 100000, 140000)")
    db.commit()
    db.close()
if "csv" in opt("--output-format", ""):
    with open(base + "_kernel_trace.csv", "w") as f:
        f.write(
            '"Kind","Agent_Id","Queue_Id","Stream_Id","Thread_Id","Dispatch_Id","Kernel_Id","Kernel_Name","Correlation_Id","Start_Timestamp","End_Timestamp",'
            '"LDS_Block_Size","Scratch_Size","VGPR_Count","Accum_VGPR_Count","SGPR_Count","Workgroup_Size_X","Workgroup_Size_Y","Workgroup_Size_Z","Grid_Size_X","Grid_Size_Y","Grid_Size_Z"\n'
        )
        f.write('"KERNEL_DISPATCH","Agent 1",1,0,438249,1,2,"%s",1,29309699549260,29309699560500,0,0,8,0,128,256,1,1,10752,1,1\n' % FILL)
        f.write('"KERNEL_DISPATCH","Agent 1",1,0,438249,2,19,"%s",2,29309699802268,29309699829427,0,0,8,0,128,256,1,1,1048576,1,1\n' % SAXPY)
    if method and not short:
        stochastic = method == "stochastic"
        cols = ["Sample_Timestamp", "Exec_Mask", "Dispatch_Id", "Instruction", "Instruction_Comment", "Correlation_Id"]
        if stochastic:
            cols += ["Wave_Issued_Instruction", "Instruction_Type", "Stall_Reason", "Wave_Count"]
        rows = [(1, "s_mov_b32 s0, 0", "")] * 2 + [(2, "global_load_b32 v1, v[2:3], off", "%s:2" % source)] * 2 + [(2, "v_fmac_f32_e32 v1, s0, v2", "%s:3" % source)] * 3 \
            + [(2, "s_waitcnt lgkmcnt(0)", "/opt/rocm/include/hip/amd_detail/amd_hip_runtime.h:251 -> /opt/rocm/include/hip/amd_detail/amd_hip_runtime.h:305 -> %s:3" % source)] * 3  # (inlined, as an MI300X writes it)
        with open(base + "_pc_sampling_%s.csv" % method, "w") as f:
            f.write(",".join('"%s"' % c for c in cols) + "\n")
            for n, (dispatch, inst, where) in enumerate(rows):
                cells = [str(29309699803000 + n * 1000), "0xffffffff", str(dispatch), '"%s"' % inst, '"%s"' % where, str(dispatch)]
                if stochastic:
                    cells += ["0", '"VALU"', '"WAITCNT"', "4"]
                f.write(",".join(cells) + "\n")
sys.exit(code)
