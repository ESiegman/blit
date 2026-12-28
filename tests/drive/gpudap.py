"""GPU programs debugged with each vendor's gdb, and checked with its tools.

A test's rocgdb and cuda-gdb play back sessions recorded with the real ones
(tests/gdbsession.py: tests/gpu/rocgdb/mi300x, an MI300X's; tests/gpu/cudagdb,
the real cuda-gdb on a core dump), and everything here is asked of both: the
waves or warps, their lanes, a lane chosen, registers, a value in every lane,
the dispatches or kernels, memory in an address space, the status bar, the
stop at a failed call. Then what is said when one is missing or too old, and
the checkers: a stand-in compute-sanitizer, a program built with
AddressSanitizer for AMD's GPUs, their reports in Problems.

With the real cuda-gdb on the PATH, blit drives that one too, on a core dump
tests/gpu/cudagdb/mkcore.py writes (no NVIDIA GPU is needed).
"""

import os
import re
import shutil
import subprocess
import sys

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"

FULL = "\u2588" * 8


class Vendor:
    """What blit shows of a session, in the vendor's words."""

    def __init__(self, **kw):
        self.__dict__.update(kw)


# (What the last block's threads wrote in seen, their numbers.)
SHARED = "> 0x00000000  |80 00 00 00 81 00 00 00  82 00 00 00 83 00 00 00  ................"

VENDORS = [
    Vendor(
        name="rocgdb", session="rocgdb/mi300x", mark="hipFatBinSegment", api="HIP", source="k.hip", waves="waves",
        heading="GPU waves: 24 GPU waves in 1 dispatch \u00b7 stopped: wave (2,0,0)/0 at k.hip:11 (thread 5)",
        lanes="Lanes of (2,0,0)/0: " + " ".join([FULL] * 8) + "  lane 5 of 64 \u00b7 Enter on a lane: that lane",
        status="wave (2,0,0)/0 lane 5", chosen="wave (2,0,0)/0 lane 9", choose="lane 9",
        stop="catch hiperr", stopped="stopped (breakpoint); threads: 11, #4 shown (8 GPU waves; shown: GPU wave (2,0,0)/0); stack: vadd@11",
        group=["Dispatch 1:1:1 \u00b7 vadd \u00b7 24 waves", "  k.hip:11 \u00b7 24 waves", "  \u25b6 (2,0,0)/0         thread 5"],
        lists=["GPU dispatches", "Dispatches (Enter on one: its waves)", "Agents", "Queues"], only="only dispatch 1:1:1's waves (/ and nothing: all)",
        other="", other_status="wave (2,0,0)/0 lane 5", registers=["Vector registers of wave (2,0,0)/0 \u00b7 64 lanes \u00b7 hex (f: as floats)", "lane  0        1        2", "exec  \u2588        \u2588        \u2588"],
        register="v0    00000200 00000201 00000202",
    ),
    Vendor(
        name="cuda-gdb", session="cudagdb", mark="nvFatBinSegment", api="CUDA", source="vadd.cu", waves="warps",
        heading="GPU warps: 6 GPU warps in 1 kernel \u00b7 stopped: warp (0,0,0)/0 at vadd.cu:10 (device 0 sm 0 warp 0)",
        lanes="Lanes of (0,0,0)/0: " + " ".join([FULL] * 4) + "  lane 5 of 32 \u00b7 Warp Illegal Address in lane 5 \u00b7 Enter on a lane: that lane",
        status="warp (0,0,0)/0 lane 5", chosen="warp (0,0,0)/0 lane 9", choose="cuda device 0 sm 0 warp 0 lane 9",
        stop="set cuda api_failures stop", stopped="stopped (Warp Illegal Address in lane 5); threads: 7, #2 shown (6 GPU warps; shown: GPU warp (0,0,0)/0); stack: vadd@10",
        group=["Kernel 0 \u00b7 vadd \u00b7 6 warps", "  vadd.cu:10 \u00b7 4 warps", "  \u25b6 (0,0,0)/0         device 0 sm 0 warp 0"],
        lists=["GPU kernels", "Kernels (Enter on one: its warps)", "Devices", "SMs"], only="only kernel 0's warps (/ and nothing: all)",
        other="key:Down;key:Down;key:Down;key:Return;debugwait:answers;", other_status="warp (2,0,0)/1 lane 5",
        registers=["Vector registers of warp (2,0,0)/1 \u00b7 32 lanes \u00b7 hex (f: as floats)", "lane  0        1        2", "exec  \u2588        \u2588        \u2588"],
        register="R3    000000a0 000000a1 000000a2",
    ),
]


def setup(t, tools=("rocgdb", "cuda-gdb")):
    """proj/ with each vendor's source and a program that has its GPU code; bin/ first on the PATH, with their gdbs."""
    t.init(INIT)
    os.makedirs(t.path("proj"), exist_ok=True)
    gpu = os.path.join(t.here, "gpu")
    shutil.copy(os.path.join(gpu, "cudagdb", "vadd.cu"), t.path("proj"))
    t.write("proj/k.hip", "".join("// %d\n" % n for n in range(1, 11)) + "    c[i] = a[i] + b[i];\n}\n")
    for v in VENDORS:
        t.write("proj/" + v.name + ".out", "#!/bin/sh\n# ." + v.mark + "\nexit 0\n", 0o755)
        if v.name in tools:
            t.write("bin/" + v.name, '#!/bin/sh\nprintf "%%s\\n" "$@" > "%s"\nexec "%s" "%s" "%s"\n' % (t.path(v.name + ".args"), sys.executable, os.path.join(t.here, "gdbsession.py"), os.path.join(gpu, v.session, "session.txt")), 0o755)
    t.env.update({"PATH": t.path("bin") + os.pathsep + t.env["PATH"], "GDBSESSION_LOG": t.path("log"), "GDBSESSION_DIR": t.path("proj")})


def run(t, v, script):
    """The program started and stopped on the GPU, then the script; what blit printed."""
    if os.path.exists(t.path("log")):
        os.remove(t.path("log"))
    start = "workdir:%s;debug:program=%s;key:F5;debugwait:stopped;debugwait:answers;" % (t.path("proj"), t.path("proj", v.name + ".out"))
    return t.once(start + script, t.path("proj", v.source))


def asked(t):
    with open(t.path("log")) as f:
        return f.read().splitlines()


def shown(got, title):
    """The last results tab of that title, its lines."""
    tabs = [g for g in got if g.startswith(title + ": ")]
    return [l.lstrip(">").rstrip() for l in tabs[-1][len(title) + 2:].split("|")] if tabs else got


def status(got):
    m = re.search(r"(wave|warp) \S+ lane \d+", got[-1])
    return m.group(0) if m else got[-1]


WAVES = "command:Show the GPU's waves;debugwait:answers;"
# (Up to the lanes' row from the first wave of the list, and to the first lane's cell.)
LANES = "key:Up;key:Up;key:Up;key:Up;key:Home;" + "key:Right;" * 20


def test_each_vendors_waves_and_lanes(t):
    """One interface: the same asked of both vendors' debuggers, the same shown, in each one's words."""
    if t.mac:
        t.skip("no GPU's debugger runs on a Mac")
    setup(t)
    for v in VENDORS:
        title = "GPU " + v.waves
        got = run(t, v, "debugdump;" + WAVES + "frame;resultsdump;statusdump")
        tab = shown(got, title)
        t.check(v.name + ": stopped on the GPU, and by what", got[-3].split("; vars")[0], v.stopped)
        t.check(v.name + ": its waves, the one that stopped first", [title + ": " + tab[0], tab[1]], [v.heading, v.lanes])
        t.check(v.name + ": by kernel, then place", tab[3:6], v.group)
        t.check(v.name + ": the status bar has the GPU's focus", status(got), v.status)
        t.check(v.name + ": told to stop at a failed " + v.api + " call before the program starts",
                [asked(t).index("evaluate " + v.stop) < [i for i, l in enumerate(asked(t)) if l.startswith("configurationDone")][0], [l for l in asked(t) if l.startswith("not recorded")]], [True, []])
        # Lane 9's cell: past eight, a space, one more.
        got = run(t, v, WAVES + LANES + "key:Right;" * 10 + "key:Return;debugwait:answers;frame;statusdump")
        t.check(v.name + ": Enter on a lane: that lane", [status(got), v.choose in " ".join(asked(t))], [v.chosen, True])


def test_each_vendors_dispatches(t):
    if t.mac:
        t.skip("no GPU's debugger runs on a Mac")
    setup(t)
    for v in VENDORS:
        got = run(t, v, "command:Show the GPU's dispatches;debugwait:answers;resultsdump;key:Down;key:Return;debugwait:answers;resultsdump")
        t.check(v.name + ": what runs, on what", [l for l in shown(got, v.lists[0]) if l in v.lists], v.lists[1:])
        t.check(v.name + ": Enter on one: its waves alone", shown(got, "GPU " + v.waves)[2], v.only)


def test_each_vendors_registers(t):
    if t.mac:
        t.skip("no GPU's debugger runs on a Mac")
    setup(t)
    for v in VENDORS:
        # (cuda-gdb has a lane's registers at a time: each lane asked, the one that was chosen again after.)
        got = run(t, v, WAVES + v.other + "command:Show the GPU's vector registers;debugwait:answers;debugwait:answers;resultsdump;frame;statusdump")
        rows = shown(got, "GPU vector registers")
        t.check(v.name + ": a lane a column, exec over them", [rows[0]] + [r[:33].rstrip() for r in rows[1:3]] + [r[:32] for r in rows if r.startswith(v.register[:3])][:1], v.registers + [v.register])
        t.check(v.name + ": the lane chosen still is", status(got), v.other_status)


def test_a_value_in_every_warps_lane(t):
    # The last block's second warp: eight lanes took the branch, the others wait.
    if t.mac:
        t.skip("no GPU's debugger runs on a Mac")
    setup(t)
    v = VENDORS[1]
    values = v.other + "command:Show a value in each GPU lane\u2026;text:i;key:Return;debugwait:answers;debugwait:answers;"
    rows = shown(run(t, v, WAVES + values + "resultsdump"), "GPU lanes")
    t.check("each lane's thread and value, none for one not active", rows[:2] + rows[5:11:5], ["Each lane of warp (2,0,0)/1 \u00b7 8 of 32 lanes active \u00b7 7 lanes differ from the most \u00b7 Enter: that lane", "lane  thread     i", "3     (35,0,0)   163", "8     (40,0,0)   -"])
    got = run(t, v, WAVES + values + "key:Home;" + "key:Down;" * 5 + "key:Return;debugwait:answers;frame;statusdump")
    t.check("Enter on lane 3: it is the one shown", status(got), "warp (2,0,0)/1 lane 3")


def test_gpu_memory(t):
    """Memory of a warp, by its address space or a pointer into one, up to where it can be read."""
    if t.mac:
        t.skip("no GPU's debugger runs on a Mac")
    setup(t)
    v = VENDORS[1]
    for what, title, first in (("shared#0x0", "Memory (shared): 0x0", SHARED), ("&seen", "Memory (shared): &seen", SHARED),
                               ("a", "Memory: a (0x7fffb0000000)", "> 0x7fffb0000000  |00 00 00 00 00 00 00 3f  00 00 80 3f 00 00 c0 3f  .......?...?...?")):
        got = run(t, v, WAVES + v.other + "command:Show memory at\u2026;text:%s;key:Return;debugwait:answers;debugwait:answers;frame;tabsdump;docdump:0" % what)
        t.check(what + ": where it is kept, its bytes", [got[-2].split(" | ")[-1].strip(">"), got[-1]], [title, first])
    # (Shared memory's end is where the debugger said it stopped: 256 bytes.)
    got = run(t, v, WAVES + v.other + "command:Show memory at\u2026;text:shared#0x0;key:Return;debugwait:answers;debugwait:answers;" + "key:Down;" * 15 + "docdump:0;key:Down;docdump:0")
    t.check("up to its end, then ??", [got[-3], got[-1]], ["> 0x000000f0  |bc 00 00 00 bd 00 00 00  be 00 00 00 bf 00 00 00  ................", "> 0x00000100  |" + "?? " * 7 + "??  " + "?? " * 8 + " " + " " * 16])
    got = run(t, v, "command:Show memory at\u2026;text:private_lane#0x0;key:Return;debugwait:answers;frame;tabsdump")
    t.check("another vendor's space is not one", "Memory (private_lane)" in got[-1], False)


def test_a_debugger_that_is_missing_or_old(t):
    if t.mac:
        t.skip("no GPU's debugger runs on a Mac")
    setup(t, tools=())
    play = 'exec "%s" "%s" "%s"\n'
    cpu = os.path.join(t.here, "gpu", "gdb", "session.txt")
    for d in ("lldb-dap", "gdb"):
        t.write("bin/" + d, '#!/bin/sh\n[ "$1" = --version ] && echo "GNU gdb (GDB) 16.3" && exit\n' + play % (sys.executable, os.path.join(t.here, "gdbsession.py"), cpu), 0o755)
    for v in VENDORS:
        if real_tool(v.name):
            continue
        got = run(t, v, "debugdump;" + WAVES)
        why = "The program runs %s kernels, but %s is not installed: only its CPU code is debugged" % (v.api, v.name)
        t.check(v.name + " missing: named, the program debugged all the same", got[:2], ["blit: " + why, "stopped (breakpoint); stack: main@1; vars:; output: [" + why + "]"])
        t.check("and no waves to show", got[2:], ["blit: Not debugging a GPU program with rocgdb or cuda-gdb"])
    # A cuda-gdb whose gdb is older than what it is asked through: it says so itself, and goes on.
    t.write("bin/cuda-gdb", '#!/bin/sh\necho "blit-debugger: old cuda-gdb" >&2\n' + play % (sys.executable, os.path.join(t.here, "gdbsession.py"), cpu), 0o755)
    why = "This cuda-gdb is too old for the GPU's warps to be shown (it needs the cuda-gdb of CUDA 13.2 or newer, with Python): only the CPU code's threads are"
    t.check("an old one: what it needs, the program debugged all the same", run(t, VENDORS[1], "debugdump"), ["blit: " + why, "stopped (breakpoint); stack: main@1; vars:; output: [" + why + "]"])


def fake_sanitizer(t):
    """A compute-sanitizer that runs the program, then says what --tool's would have found."""
    reports = os.path.join(t.here, "gpu", "compute-sanitizer")
    t.write("bin/compute-sanitizer",
            '#!/bin/sh\nprintf "%%s\\n" "$*" > "%s"\nwhile [ $# -gt 0 ]; do case "$1" in --tool) tool=$2; shift 2 ;; --*) shift 2 ;; *) break ;; esac; done\n"$@" || exit\ncase $tool in memcheck) cat "%s" ;; *) cat "%s" ;; esac\nexit 1\n'
            % (t.path("sanitizer.args"), os.path.join(reports, "memcheck.txt"), os.path.join(reports, "others.txt")), 0o755)


CHECK = "command:Check a GPU program for memory errors and races\u2026;key:cmd+a;text:%s;key:Return;frame;"


def test_the_checkers(t):
    setup(t)
    fake_sanitizer(t)
    for f in ("vadd.cu", "main.cpp"):
        t.write("proj/src/" + f, "// a line\n" * 40)
    start = "workdir:%s;" % t.path("proj")
    got = t.once(start + CHECK % "./cuda-gdb.out 12" + "settle;finddump;key:Return;buildwait;problemsdump;frame;key:F8;tabsdump", t.path("proj/vadd.cu"))
    t.check("a CUDA program: what compute-sanitizer can check for", [w in got[0] for w in ("memcheck: ", "racecheck: ", "initcheck: ", "synccheck: ")], [True] * 4)
    t.check("the program run under it, its errors in Problems, counted, at the kernels' lines", got[1],
            "button: \u25b6  \u00b7 5 errors | memcheck: ./cuda-gdb.out 12 5 \u00b7 failed (exit 1) | file src/vadd.cu | >\u25b8E 6 Invalid __global__ write of size 4 bytes: out of bounds \u00d72 | \u25b8E 12 Invalid __shared__ read of size 4 bytes: misaligned"
            " | no file | \u25b8E Malloc/Free error encountered : Double free | \u25b8E Leaked 1,024 bytes \u00d72 | file src/main.cpp | \u25b8E 21 Program hit cudaErrorMemoryAllocation (error 2) due to \"out of memory\" on CUDA API call to cudaMalloc.")
    t.check("F8: the first one's line", got[-1].split(" | ")[-1], "src/vadd.cu")
    with open(t.path("sanitizer.args")) as f:
        t.check("what it was asked", f.read(), "--tool memcheck --leak-check full --strip-paths no --error-exitcode 1 ./cuda-gdb.out 12\n")
    got = t.once(start + CHECK % "./cuda-gdb.out" + "settle;key:Down;key:Return;buildwait;problemsdump", t.path("proj/vadd.cu"))
    with open(t.path("sanitizer.args")) as f:
        t.check("racecheck picked", [f.read().split(" --leak")[0].split(" --strip")[0], "racecheck: ./cuda-gdb.out" in got[-1]], ["--tool racecheck", True])
    # AMD's: the program itself, built with AddressSanitizer for the GPU too.
    with open(os.path.join(t.here, "gpu", "amdgpu-asan.txt")) as f:
        t.write("report.txt", f.read().replace("/p/", t.path("proj") + "/"))
    t.write("proj/asan.out", '#!/bin/sh\n# .hipFatBinSegment __asan_init\necho "xnack $HSA_XNACK $ASAN_OPTIONS" > "%s"\nprintf %%s "$LD_PRELOAD" > "%s"\ncat "%s" >&2\nexit 1\n' % (t.path("asan.env"), t.path("asan.preload"), t.path("report.txt")), 0o755)
    # ROCm 10's /opt/rocm (a folder of links into its core-10.1), whose libraries built with AddressSanitizer are a ROCm beside it.
    rt = "lib/llvm/lib/clang/24/lib/linux/libclang_rt.asan-x86_64.so"
    os.makedirs(t.path("opt/rocm/core-10.1/lib"))
    os.makedirs(t.path("opt/rocm/core-asan-9.9/lib"))
    os.symlink("core-10.1/lib", t.path("opt/rocm/lib"))
    env = {"ROCM_PATH": t.path("opt/rocm"), "LD_PRELOAD": None}
    # (Libraries that can be loaded: ld.so says so of any other, in every program's output.)
    if not t.mac:
        t.write("empty.c", "")
        subprocess.check_call(["cc", "-shared", "-fPIC", "-nostdlib", "-o", t.path("empty.so"), t.path("empty.c")])

    def library(path):
        os.makedirs(os.path.dirname(t.path(path)), exist_ok=True)
        shutil.copy(t.path("empty.so"), t.path(path)) if not t.mac else t.write(path, "")
        return os.path.join(os.path.realpath(os.path.dirname(t.path(path))), os.path.basename(path))

    def preloaded():
        with open(t.path("asan.preload")) as f:
            return [os.path.join(os.path.realpath(os.path.dirname(p)), os.path.basename(p)) for p in f.read().split(":")]
    t.write("proj/src/k.hip", "// a line\n" * 40)
    got = t.once(start + CHECK % "./asan.out" + "messagewait:AddressSanitizer", t.path("proj/k.hip"), env=env)
    t.check("no such libraries of ROCm's, which are what reports: said, and which packages have them", got,
            ["blit: Nothing to check the kernels with: ROCm's own libraries built with AddressSanitizer, whose HIP reports what a kernel did, are not there (from ROCm 10 on the packages amdrocm-asan10.1-gfx942 and the like, for gfx942 and gfx950; lib/asan in a ROCm before it) on " + t.machine])
    library("opt/rocm/core-asan-9.9/lib/libamdhip64.so"), library("opt/rocm/core-asan-9.9/" + rt)
    want = [library("opt/rocm/core-asan-10.1/" + rt), library("opt/rocm/core-asan-10.1/lib/libamdhip64.so")]
    got = t.once(start + CHECK % "./asan.out" + "settle;buildwait;settle;problemsdump", t.path("proj/k.hip"), env=env)
    # (Nothing after it: the driver knows nothing of what AddressSanitizer stopped, so the kernel's log is not read for it.)
    t.check("a HIP program built with AddressSanitizer: run, its report's kernel line a problem", re.sub(r"asan.out \d+", "asan.out", got[-1]),
            "button: \u25b6  \u00b7 1 error | AddressSanitizer: ./asan.out \u00b7 failed (exit 1) | file src/k.hip | >\u25b8E 7:10 AddressSanitizer: heap-buffer-overflow: WRITE of size 4")
    with open(t.path("asan.env")) as f:
        # (With what the machine's own ASAN_OPTIONS say after it, as a sanitizer's build of blit is tested with some.)
        t.check("with the page faults its GPU code needs", f.read(), "xnack 1 " + ":".join(o for o in ("detect_leaks=0", t.env.get("ASAN_OPTIONS", os.environ.get("ASAN_OPTIONS", ""))) if o) + "\n")
    if not t.mac:  # (which has no LD_PRELOAD)
        t.check("ROCm's libraries built so loaded first, of the same version: the program's RPATH would find the others", preloaded(), want)
    want = [library("opt/rocm7/" + rt), library("opt/rocm7/lib/asan/libamdhip64.so")]
    t.once(start + CHECK % "./asan.out" + "settle;buildwait;settle", t.path("proj/k.hip"), env=dict(env, ROCM_PATH=t.path("opt/rocm7")))
    if not t.mac:
        t.check("an earlier ROCm's, in its own lib/asan", preloaded(), want)
    got = t.once(start + CHECK % "./rocgdb.out" + "messagewait:AddressSanitizer", t.path("proj/k.hip"))
    t.check("one that is not: how it is built so", got, ["blit: Nothing to check the kernels with: the program is not built with AddressSanitizer (-g -fsanitize=address -shared-libsan, for a target that retries page faults: --offload-arch=gfx90a:xnack+ and the other Instinct GPUs' to gfx950, or gfx1250 as it is; Radeon RX 6000 and later have none)"])
    if real_tool("compute-sanitizer"):
        return
    os.remove(t.path("bin/compute-sanitizer"))
    got = t.once(start + CHECK % "./cuda-gdb.out" + "messagewait:compute-sanitizer", t.path("proj/k.hip"))
    t.check("no compute-sanitizer: named", got, ["blit: Nothing to check the kernels with: compute-sanitizer (the CUDA toolkit's) is not installed on " + t.machine])


def test_a_failed_hip_call(t):
    """What rocgdb stops in is HIP's own function: the project's line is shown, and which call failed, with what."""
    if t.mac:
        t.skip("no GPU's debugger runs on a Mac")
    setup(t)
    gpu = os.path.join(t.here, "gpu")
    shutil.copy(os.path.join(gpu, "real", "full.hip"), t.path("proj"))
    with open(t.path("bin/rocgdb")) as f:
        text = f.read()
    t.write("bin/rocgdb", text.replace(os.path.join(gpu, "rocgdb/mi300x", "session.txt"), os.path.join(gpu, "rocgdb", "hiperr.txt")), 0o755)
    got = t.once("workdir:%s;debug:program=%s;key:F5;debugwait:stopped;debugwait:answers;frame;debugdump;statusdump" % (t.path("proj"), t.path("proj/rocgdb.out")), t.path("proj/k.hip"))
    t.check("a HIP call that failed: which, its error, and the project's line", [got[-2].split("; vars")[0].split(", #")[0], "#1 shown" in got[-2], got[-1].split(" | ")[0].split("/")[-1], "Ln 17" in got[-1]],
            ["stopped (hipMalloc failed: hipErrorOutOfMemory); threads: 3", True, "full.hip", True])


def real_tool(name):
    for d in (name, "/usr/local/cuda/bin/" + name, "/opt/cuda/bin/" + name, "/opt/rocm/bin/" + name):
        if shutil.which(d):
            return shutil.which(d)
    return None


def test_the_real_cuda_gdb(t):
    if t.mac or not real_tool("cuda-gdb") or not shutil.which("cc"):
        t.skip("no cuda-gdb on %s" % t.machine)
    setup(t, tools=())
    gpu = os.path.join(t.here, "gpu", "cudagdb")
    subprocess.run([sys.executable, os.path.join(gpu, "mkcore.py"), os.path.join(gpu, "vadd.cubin"), t.path("proj/vadd.core"), "fault"], check=True)
    t.write("proj/main.c", 'const char mark[] = ".nvFatBinSegment";\nint main(void) { return mark[0] == 0; }\n')
    subprocess.run(["cc", "-g", "-o", t.path("proj/vadd"), t.path("proj/main.c")], check=True)
    v = VENDORS[1]
    start = "workdir:%s;debugcore:%s:%s;debugwait:stopped;debugwait:answers;" % (t.path("proj"), t.path("proj/vadd"), t.path("proj/vadd.core"))
    got = t.once(start + "debugdump;" + WAVES + "frame;resultsdump;statusdump", t.path("proj/vadd.cu"))
    tab = shown(got, "GPU warps")
    t.check("a core dump in the real one: where it stopped, its warps and lanes", [got[-3].split("; vars")[0], "GPU warps: " + tab[0], tab[1], tab[3:6], status(got)], [v.stopped, v.heading, v.lanes, v.group, v.status])
    got = t.once(start + WAVES + v.other + "command:Show the GPU's vector registers;debugwait:answers;debugwait:answers;resultsdump;frame;statusdump", t.path("proj/vadd.cu"))
    t.check("another warp, its registers", [[r[:32] for r in shown(got, "GPU vector registers") if r.startswith("R3 ")], status(got)], [[v.register], v.other_status])
    got = t.once(start + WAVES + v.other + "command:Show memory at\u2026;text:&seen;key:Return;debugwait:answers;debugwait:answers;frame;tabsdump;docdump:0", t.path("proj/vadd.cu"))
    t.check("its block's shared memory", [got[-2].split(" | ")[-1].strip(">"), got[-1]], ["Memory (shared): &seen", SHARED])
    # A program started in it, stopped in its CPU code (there is no GPU to run a kernel).
    got = t.once("workdir:%s;debug:program=%s;break:2;key:F5;debugwait:stopped;debugwait:answers;debugdump;key:F5;debugwait:idle;debugdump" % (t.path("proj"), t.path("proj/vadd")), t.path("proj/main.c"))
    t.check("and a program debugged", [g.split("; vars")[0] for g in got[-2:]], ["stopped (breakpoint); stack: main@2", "idle; output: [exited with code 0]"])
