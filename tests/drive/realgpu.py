"""blit's GPU features on a real AMD GPU, with ROCm's own tools: skipped
unless REAL_ARCH names the GPU's architecture. One at a time, on Linux:

    REAL_ARCH=gfx1100 python3 tests/drive/run.py realgpu build-debug/blit
    REAL_ARCH=gfx942 python3 tests/drive/run.py realgpu build-debug/blit --print -k sweep

--print shows all that blit showed, checked or not. The others:

    REAL_GPU=1             the GPU by ROCm's number (else 0)
    REAL_TRITON=FOLDER     a venv with PyTorch for ROCm and Triton
    REAL_RDC=FILE          a frame of tests/graphics/frame.c on the GPU
                           (tests/gpu/real/capture.sh takes one)
    REAL_FAULT=1           a kernel that writes through a null pointer, one that
                           never ends, and all the GPU's memory taken, too: one
                           that draws the desktop may be reset, or slow

The other kernels are short. The programs are in tests/gpu/real.
"""

import difflib
import os
import re
import shutil
import subprocess

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
ROCM = os.environ.get("ROCM_PATH", "/opt/rocm")
ARCH = os.environ.get("REAL_ARCH", "")
# What each of the debugger's lists has.
DEBUGGED = {"Show the GPU's waves": r"256 GPU waves in 1 dispatch|128 GPU waves in 1 dispatch", "Show the GPU's vector registers": r"v\d+ +\w{8} ", "Show the GPU's dispatches": r"tiles\(float const\*, float\*, int\)"}
# (A Radeon: no PC sampling, and rocprof-compute knows none.)
RADEON = ARCH.startswith(("gfx10", "gfx11", "gfx12"))


def needs_leave(t):
    needs_gpu(t)
    if os.environ.get("REAL_FAULT") != "1":
        t.skip("no REAL_FAULT=1: a GPU that draws the desktop may be reset, or slow")


def needs_gpu(t):
    if not ARCH:
        t.skip("no REAL_ARCH: the architecture of a real AMD GPU to run on (gfx1100)")


def project(t, *make, init=INIT):
    needs_gpu(t)
    p = t.path("proj")
    shutil.copytree(os.path.join(t.here, "gpu", "real"), p)
    t.init(init)
    t.env["ROCR_VISIBLE_DEVICES"] = os.environ.get("REAL_GPU", "0")
    t.write("proj/compile_commands.json", '[{"directory": "%s", "command": "%s/bin/hipcc -g -O2 --offload-arch=%s -c waves.hip", "file": "waves.hip"}]\n' % (p, ROCM, ARCH))
    for target in make:
        r = subprocess.run(["make", "-C", p, "ARCH=" + ARCH, target], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        t.check("make " + target, r.returncode and r.stdout, 0)
    return p


def show(t, what, lines, *wants, most=400):
    """What blit showed: each of `wants` in it (a regular expression), and printed with --print."""
    if t.printing:
        print("==== " + what)
        for l in lines[:most]:
            print("  | " + l[:1500])
        return
    text = "\n".join(lines)
    for want in wants:
        if not re.search(want, text):
            t.check(what, text[-6000:], want)


def once(t, script, *files, **kw):
    kw.setdefault("size", "1600x1000")
    kw.setdefault("timeout", 180)
    return t.once(script, *files, **kw)


def test_isa(t):
    p = project(t, "waves")
    at = "workdir:%s;open:%s/waves.hip;command:Show the assembly beside the file;isadump" % (p, p)
    show(t, "isa", once(t, at + ";isalabels;kernelsfound"), r"ISA: (waves\.hip|saxpy) \(%s" % ARCH, r"VGPR \d+ · SGPR \d+", most=60)
    show(t, "program", once(t, "workdir:%s;open:%s/waves.hip;command:Show a program's GPU code (ISA)\u2026;key:ctrl+U;text:%s/waves;key:Return;isadump" % (p, p, p)), r"ISA: waves \(%s" % ARCH, most=40)
    show(t, "occupancy", once(t, at + ";key:cmd+alt+Right;vim:3G;command:Work out a kernel's occupancy\u2026;frame;finddump;key:Return;docdump:40")[-45:], r"\(%s vgpr=\d+ sgpr=\d+ lds=0 group=256 wave=\d+: " % ARCH)


def test_native(t):
    p = project(t)
    os.remove(p + "/compile_commands.json")
    show(t, "native", once(t, "workdir:%s;open:%s/waves.hip;command:Show the assembly beside the file;isadump" % (p, p)), r"VGPR \d+ · SGPR \d+", most=12)


def test_kernelcheck(t):
    p = project(t)
    show(t, "check", once(t, "workdir:%s;open:%s/waves.hip;command:Check the file's GPU kernels (divergence, barriers, spills);isadump;kernelsfound;problemsdump" % (p, p))[-12:], r"lanes part by threadIdx")


def test_figures(t):
    needs_gpu(t)
    show(t, "figures", once(t, "command:Show the GPU architectures' figures;settle;frame;docdump:60"), r"This machine .*as rocminfo says it", r"GPU \d+  %s " % ARCH)
    show(t, "rocm", once(t, "command:Choose the project's ROCm\u2026;luawait;settle;frame;finddump"), r"ROCm \d+\.\d")
    show(t, "archs", once(t, "command:Choose the GPU architectures to build for\u2026;luawait;settle;frame;finddump"), r"This machine's GPUs: .*%s" % ARCH)
    show(t, "gpus", once(t, "command:Choose the GPUs the runs see\u2026;luawait;settle;frame;finddump"), r"GPU \d+  · %s " % ARCH)
    show(t, "machine", once(t, "command:Show the machine;machinewait:2;frame;machinedump:gpu"), r"GPUs  · amd-smi", r"VRAM")
    show(t, "report", once(t, "command:Show the GPU machine's report;settle;frame;docdump:60"), r"ROCm +\d+\.\d", r"Agents .*%s" % ARCH, r"amd-smi static")


def test_trace(t):
    p = project(t, "waves")
    show(t, "trace", once(t, "workdir:%s;profpanel;prof:program=%s/waves;profkind;profkind:next;profkind:next;prof:kind=gputrace;prof:args=65536 3;profrecord;profwait;frame;profdump;tabsdump" % (p, p)), r"GPU time: waves", r"\(%s\).*over 10%%: .*saxpy" % ARCH)


def test_samples(t):
    p = project(t, "waves")
    show(t, "samples", once(t, "workdir:%s;profpanel;prof:program=%s/waves;prof:kind=gpusamples;profrecord;profwait;frame;profdump" % (p, p)), r"cannot sample the PCs of the GPU: ." if RADEON else r"1 profiles")


def test_counters(t):
    p = project(t, "waves")
    show(t, "counters", once(t, "workdir:%s;profpanel;prof:program=%s/waves;prof:kind=gpucounters;profrecord;profwait;frame;profdump;tabsdump" % (p, p)), r"%s is currently NOT supported" % ARCH if RADEON else r"1 profiles")


def test_sweep(t):
    p = project(t, "waves")
    got = once(t, "workdir:%s;command:Sweep a GPU kernel over parameters\u2026;text:BLOCK=64..256*2 : ./waves 65536 3 {BLOCK};key:Return;key:Return;sweepwait;gpukitdump:sweep;settle;frame;tabsdump;docdump:10" % p)
    show(t, "sweep", got, r"3 of 3 points run")
    for l in got:
        if l.startswith("done "):
            show(t, "csv", open(l.split(" ", 2)[2]).read().splitlines(), r"256,[\d.]+,\"\w+\(.*\)\",3,.*,\d+ waves/SIMD \(\w+\),0")


def test_graph(t):
    p = project(t, "graph")
    show(t, "run", subprocess.run(["./graph"], cwd=p, env=t.env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True).stdout.splitlines())
    for f in ("graph.dot", "graph-plain.dot"):
        show(t, f, once(t, "workdir:%s;open:%s/%s;command:Show a GPU graph or a frame's commands as a diagram\u2026;command:Go to the split on the right;diagramwait;frame;diagramtab" % (p, p, f)), r"3 kernels, 2 copies \(32 KB\)\. The longest chain is 4 of 5")


def test_steps(t):
    p = project(t, "waves", "unsteady")
    for what in ("./waves 65536 3", "./unsteady"):
        b = t.blit(p + "/unsteady.hip", cwd=p, size="1500x1000", timeout=240)
        b("workdir:%s;frame" % p)
        keys = "key:ctrl+U;text:%s;key:Return;"
        out = b("command:Find the first step whose result changes\u2026;" + keys % what + keys % 5 + "buildwait;settle:90000;command:Show the first step whose result changes;embwait:steps=Repeatability  %s;embdump:steps;problemsdump" % what)
        show(t, "steps " + what, "\n".join(out).replace("|", "\n").splitlines(), r"gave the same results in all 5 runs" if "waves" in what else r"The first result that changes is gather's \(step 2 of 2\)", most=80)


def test_races(t):
    p = project(t)
    for f in ("race.hip", "correct.hip", "check.h"):
        shutil.copy(os.path.join(t.here, "gpurace", f), p)
    for name in ("race", "correct"):
        t.write("proj/Makefile", "app: %s.hip\n\thipcc -g -O2 --offload-arch=%s -o $@ $<\n" % (name, ARCH))
        env = {"PATH": ROCM + "/bin:" + os.environ["PATH"]}
        r = subprocess.run(["make", "-B"], cwd=p, env=dict(os.environ, **env), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        show(t, "build", r.stdout.splitlines()[-5:])
        r = subprocess.run(["./app"], cwd=p, env=dict(t.env), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=60)
        show(t, "run", r.stdout.splitlines()[-8:] + ["exit %s" % r.returncode])
        out = once(t, "workdir:%s;panel;frame;debug:program=%s/app;command:Find races between the CPU and the GPU;settle;frame;key:ctrl+U;text:make -B;key:Return;buildwait:300000;messagewait:between the CPU and the GPU in app;mdwait;docdump:70;buildproblemsdump" % (p, p), env=env)
        show(t, "races " + name, "\n".join(out).replace(" | ", "\n").splitlines(), r"4 races between the CPU and the GPU in app" if name == "race" else r"No races between the CPU and the GPU in app", most=140)


def test_debug(t):
    p = project(t, "slow")
    b = t.blit(p + "/waves.hip", cwd=p, size="1700x1000", timeout=300)
    b("workdir:%s;debug:program=%s/slow;debug:args=8192 1;frame" % (p, p))
    line = next(i + 1 for i, l in enumerate(open(p + "/waves.hip")) if "tile[col][row] =" in l)
    out = b("command:Go to line\u2026;findwait;text:%d;key:Return;frame;key:F9;key:F5;debugwait:stopped;debugwait:answers;debugdump" % line)
    show(t, "stopped", out, r"stopped \(breakpoint\).*GPU wave \(\d+,0,0\)/\d.*tiles@%d" % line)
    for what in ("Show the GPU's waves", "Show the GPU's vector registers", "Show the GPU's dispatches"):
        show(t, what, "\n".join(b("command:%s;debugwait:answers;debugwait:answers;frame;resultsdump;statusdump" % what)).replace("|", "\n").splitlines(), DEBUGGED[what], most=45)
    show(t, "values", "\n".join(b("command:Show a value in each GPU lane\u2026;text:i;key:Return;debugwait:answers;debugwait:answers;resultsdump")).replace("|", "\n").splitlines(), r"\[31,0,0\] +31", most=45)
    for at in ("local#0x0", "&tile", "y", "private_lane#0x0"):
        show(t, "memory " + at, b("command:Show memory at\u2026;text:%s;key:Return;debugwait:answers;debugwait:answers;frame;tabsdump;docdump:4" % at), r"Memory.*: ", r"0x\w+ +\|(\w\w ){8}")
    show(t, "step", b("key:F10;debugwait:stopped;debugwait:answers;debugdump;key:F10;debugwait:stopped;debugwait:answers;debugdump;statusdump"), r"stopped \((breakpoint|step)")
    show(t, "end", b("key:shift+F5;settle;frame;debugdump"), r"^idle")


def test_triton(t):
    needs_gpu(t)
    venv = os.environ.get("REAL_TRITON")
    if not venv:
        t.skip("no REAL_TRITON: a venv with PyTorch and Triton")
    p = project(t)
    cache = t.path("tcache")
    env = dict(t.env, LD_LIBRARY_PATH=ROCM + "/lib:" + ROCM + "/lib/rocm_sysdeps/lib", TRITON_CACHE_DIR=cache)
    r = subprocess.run([venv + "/bin/python", "kernel.py"], cwd=p, env=env, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    show(t, "run", r.stdout.splitlines())
    env = {"TRITON_CACHE_DIR": cache}
    at = "workdir:%s;open:%s/kernel.py;" % (p, p)
    show(t, "list", once(t, at + "command:Show a Triton kernel's GPU code\u2026;settle;luawait;frame;finddump", env=env), r"saxpy · %s · kernel\.py:8" % ARCH, most=12)
    show(t, "isa", once(t, at + "command:Show a Triton kernel's GPU code\u2026;settle;luawait;frame;key:Return;settle;frame;isadump;tabsdump", env=env), r"ISA: (waves\.hip|saxpy) \(%s" % ARCH, r"VGPR \d+ · SGPR \d+", most=60)
    show(t, "compile", once(t, at + "command:Follow a Triton kernel through its compile\u2026;settle;luawait;frame;key:Return;settle;frame;tabsdump;docdump:12", env=env), r"# A Triton kernel run on the GPU", most=40)


def test_capture(t):
    needs_gpu(t)
    rdc = os.environ.get("REAL_RDC")
    if not rdc:
        t.skip("no REAL_RDC: a frame of tests/graphics/frame.c captured by tests/gpu/real/capture.sh")
    pages = {}
    for name, f in (("real", rdc), ("software's", os.path.join(t.here, "graphics", "frame.rdc"))):
        os.makedirs(t.path(name), exist_ok=True)
        shutil.copy(f, t.path(name, "frame.rdc"))
        b = t.blit(t.write("a.txt", "text\n"), size="1700x1000", timeout=60)
        said = b("open:" + t.path(name, "frame.rdc") + ";graphicswait;key:z;key:shift+R;graphicswait;graphicsdump")
        for _ in range(5):
            said += b("key:];graphicswait;graphicsdump")
        said += b("graphicsdump:Checker  ;key:Return;graphicswait;graphicsdump")
        # (What each GPU's driver names or numbers its own way: the resources' numbers.)
        pages[name] = [re.sub(r"\b\d+\b", "#", l.strip()) for page in said for l in page.split("|")]
    show(t, "real", pages["real"], r"Vulkan, captured with RenderDoc", r"Picture of the frame", most=40)
    show(t, "against the software renderer's", [l for l in difflib.unified_diff(pages["software's"], pages["real"], lineterm="", n=0) if not l.startswith("@@")], most=120)


def test_pins(t):
    # The GPU a run sees, chosen on the Machine tab's line: only asked for (rocminfo), nothing run on it.
    needs_gpu(t)
    t.write("proj/Makefile", "show:\n\t@echo \"gpus=$$ROCR_VISIBLE_DEVICES\"; %s/bin/rocminfo | grep -E '^ *Name: *gfx'\n" % ROCM)
    p = t.path("proj")
    t.env.pop("ROCR_VISIBLE_DEVICES", None)
    for n in "01":
        got = once(t, "workdir:%s;command:Show the machine;machinewait:2;frame;machinedump:gpuline:%s;key:Return;machinedump:gpu;buildrun:make show;buildwait;builddump:text;machinedump:gpuline:%s" % (p, n, n))
        show(t, "GPU " + n, "\n".join(got).replace(" | ", "\n").splitlines(), r"The runs see GPU %s alone \(ROCR_VISIBLE_DEVICES=%s\)" % (n, n), r"gpus=%s" % n, r"Name: +gfx", most=30)


def test_memory(t):
    p = project(t, "waves", "graph")
    for prog in ("./waves 1048576 5", "./graph"):
        name = prog.split()[0][2:]
        r = subprocess.run([ROCM + "/bin/rocprofv3", "--runtime-trace", "--output-format", "rocpd", "-d", "run", "-o", name, "--"] + prog.split(), cwd=p, env=t.env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=60)
        show(t, "recorded", [l for l in r.stdout.splitlines() if "wrong" in l or "right" in l], r"right|: 0 wrong")
        path = next(os.path.join(d, f) for d, _, fs in os.walk(p + "/run") for f in fs if f.startswith(name) and f.endswith(".db"))
        at = "workdir:%s;frame;command:Open a trace\u2026;key:ctrl+U;text:%s;key:Return;tracewait;frame;" % (p, path)
        show(t, "trace", once(t, at + "tracedump"), r"\(%s\) +rocpd" % ARCH, r"GPU 0 · ", most=40)
        show(t, "memory", once(t, at + "command:Show the trace's GPU memory;settle;frame;diagramwait;key:t;frame;docdump:60"), r"Most in use", r"GPU 0 +\d", most=60)
        show(t, "copies", once(t, at + "command:Show the trace's copies that could overlap with work;settle;frame;finddump;key:Return;settle;frame;docdump:40"), r"GPU 0: 4 copies of 16\.0 MiB" if name == "waves" else "", most=60)
        show(t, "map", once(t, at + "command:Show the GPU's memory at the trace's cursor as a map;settle;frame;key:m;settle;frame;statusdump;tabsdump"), r"GPU memory map", most=20)


def test_checkers(t):
    # What this card or machine has nothing for is to be said, and how to get it.
    p = project(t, "waves")
    keys = "key:cmd+a;text:./waves 1024 1;key:Return;frame;settle;"
    show(t, "memory errors", once(t, "workdir:%s;command:Check a GPU program for memory errors and races\u2026;%sbuildwait;frame;problemsdump" % (p, keys)), r"not built with AddressSanitizer")
    show(t, "omniprobe", once(t, "workdir:%s;panel;frame;command:Check the GPU kernels' memory accesses (Omniprobe)\u2026;%sbuildwait;frame;problemsdump" % (p, keys)), r"needs Omniprobe")
    line = next(i + 1 for i, l in enumerate(open(p + "/waves.hip")) if "tile[col][row] =" in l)
    show(t, "an access", once(t, "workdir:%s;open:%s/waves.hip;command:Go to line\u2026;findwait;text:%d:5;key:Return;frame;command:Work out a GPU memory access\u2026;luawait;frame;finddump;key:Return;settle;frame;docdump:60" % (p, p, line)), r"input \[gfx\d\w+ ", r"(LDS|Local memory).*conflict|[Bb]ank conflicts", most=60)


def test_dump(t):
    # A running program's waves, written by rocr-debug-agent on SIGQUIT.
    p = project(t, "hold")
    os.remove(p + "/Makefile")  # (the Build tab's first row the environment)
    t.write("proj/.blit/run.json", '{ "environments": { "dumps": { "capture": "rocm" } }, "configurations": [ { "name": "hold", "program": "hold" } ] }\n')
    choose = "workdir:%s;frame;runconfdump;command:Show Build;frame;key:Home;frame;key:Return;frame" % p
    show(t, "dump", once(t, choose + ";buildrun:hold;wait:3000;command:Dump the GPU's waves;settle:20000;problemswait:hold;frame;docdump:40;problemsdump", env={"HSA_TOOLS_LIB": None}), r"4 waves in hold\.txt \(rocr-debug-agent\)", r"hold\.hip:\d+ · \d waves", most=70)


def test_fault(t):
    # A kernel that writes through a null pointer, run with rocr-debug-agent: the run fails, its dump opens at the line.
    needs_leave(t)
    p = project(t, "fault")
    os.remove(p + "/Makefile")
    t.write("proj/.blit/run.json", '{ "environments": { "dumps": { "capture": "rocm" } }, "configurations": [ { "name": "fault", "program": "fault" } ] }\n')
    line = next(i + 1 for i, l in enumerate(open(p + "/fault.hip")) if "// (faults)" in l)
    choose = "workdir:%s;frame;runconfdump;command:Show Build;frame;key:Home;frame;key:Return;frame" % p
    show(t, "fault", once(t, choose + ";buildrun:fault;buildwait;problemswait:MEMORY_VIOLATION;frame;docdump:12;problemsdump", env={"HSA_TOOLS_LIB": None}),
         r"GPU dump: fault\.txt", r"MEMORY_VIOLATION in fault\(", r"E (%d|%d) " % (line, line + 1))  # (the GPU tells of it late: the wave may be past the store)


def test_hang(t):
    # A kernel that never ends (hours of turns): its waves dumped, then Stop, and the GPU is free again.
    needs_leave(t)
    p = project(t, "hold", "waves")
    os.remove(p + "/Makefile")
    t.write("proj/.blit/run.json", '{ "environments": { "dumps": { "capture": "rocm" } }, "configurations": [ { "name": "hang", "program": "hold", "args": ["1000000000"] } ] }\n')
    choose = "workdir:%s;frame;runconfdump;command:Show Build;frame;key:Home;frame;key:Return;frame" % p
    show(t, "hang", once(t, choose + ";buildrun:hang;wait:3000;command:Dump the GPU's waves;problemswait:hold;frame;docdump:8;command:Stop the build;buildwait;frame;builddump", env={"HSA_TOOLS_LIB": None}),
         r"4 waves in hang\.txt \(rocr-debug-agent\)")
    r = subprocess.run(["pgrep", "-x", "hold"], stdout=subprocess.PIPE, text=True)
    t.check("the program is gone", r.stdout, "")
    r = subprocess.run(["./waves", "65536", "1"], cwd=p, env=t.env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=60)
    show(t, "a kernel after it", r.stdout.splitlines(), r": 0 wrong")


def test_full(t):
    # The GPU's memory taken until hipMalloc fails: the debugger stops at the call, and a trace shows how much it was.
    needs_leave(t)
    p = project(t, "full")
    line = next(i + 1 for i, l in enumerate(open(p + "/full.hip")) if "(fails, once it is full)" in l)
    b = t.blit(p + "/full.hip", cwd=p, size="1700x1000", timeout=120)
    b("workdir:%s;debug:program=%s/full;frame" % (p, p))
    show(t, "stopped", b("key:F5;debugwait:stopped;debugwait:answers;debugdump;statusdump"), r"hipMalloc failed: hipErrorOutOfMemory", r"full\.hip \| Ln %d," % line)
    b("key:shift+F5;settle;frame")
    r = subprocess.run([ROCM + "/bin/rocprofv3", "--runtime-trace", "--output-format", "rocpd", "-d", "run", "-o", "full", "--", "./full"], cwd=p, env=t.env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=120)
    show(t, "run", [l for l in r.stdout.splitlines() if "full at" in l], r"hipErrorOutOfMemory, the kernels: hipSuccess")
    path = next(os.path.join(d, f) for d, _, fs in os.walk(p + "/run") for f in fs if f.endswith(".db"))
    show(t, "memory", once(t, "workdir:%s;frame;command:Open a trace\u2026;key:ctrl+U;text:%s;key:Return;tracewait;frame;command:Show the trace's GPU memory;settle;frame;diagramwait;key:t;frame;docdump:22" % (p, path)), r"GPU 0 +[\d.]+ GiB", r"Allocations that failed \(1\)")
