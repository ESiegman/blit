"""The GPU's figures (src/gpusample.hpp, src/appgpu.cpp): amd-smi 27.x's
JSON read (tests/gpu/smi: an RX 7900 XT beside an APU that says "N/A" of its
usage), the driver's own sysfs files, and the status bar's GPU word with
blit.opt.gpu.status, asked for only while a run is live. And a rocr-debug-agent
dump opened (tests/gpu/rocgdb/debug-agent-dump.txt): its waves grouped, each
group a problem, Enter going to the place or the wave's block.
"""

import os
import subprocess

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"


def tool(t):
    b = os.path.join(os.path.dirname(t.binary), "blit_isa_test")
    t.check("blit_isa_test beside blit", os.access(b, os.X_OK), True)
    return b


def run_tool(b, *args):
    return subprocess.run([b] + list(args), capture_output=True, text=True).stdout


def fixture(t, name):
    return os.path.join(t.here, "gpu", "smi", name)


def test_amd_smi_read(t):
    b = tool(t)
    t.check(
        "metric --json: each GPU's figures, an APU's N/A as none; the word the busiest card's busy and the cards' VRAM",
        run_tool(b, "smi", fixture(t, "metric.json")),
        "gpu 0 @0: busy 1 mem 0 vram 868/20464 MB power 26 W edge 28 hotspot 38 mem 48 C clock -1\n"
        "gpu 1 @0: busy -1 mem -1 vram 25/512 MB power -1 W edge 42 hotspot -1 mem -1 C clock -1\n"
        "word: GPU 0% 1/20 GB\n",
    )
    t.check(
        "-w: past its banner, the last look (an array of its own, with its time), not the repeat after it",
        run_tool(b, "smi", fixture(t, "watch.txt")),
        "gpu 0 @1796343952: busy 37 mem 0 vram 4100/20464 MB power 212 W edge 28 hotspot 38 mem 48 C clock -1\n"
        "gpu 1 @1796343952: busy -1 mem -1 vram 25/512 MB power -1 W edge 42 hotspot -1 mem -1 C clock -1\n"
        "word: GPU 35% 4/20 GB\n",
    )
    t.check("process --json: each process on a GPU, none for one without",
            run_tool(b, "smiproc", fixture(t, "process.json")),
            "gpu 0 pid 1783 /home/u/.local/share/uv/python/cpython-3.12.16-linux-x86_64-gnu/bin/python3.12 vram 152076000 cu 0\n")
    t.check("an MI300X VF's (amd-smi 27.1): no edge temperature, 192 GB", run_tool(b, "smi", fixture(t, "mi300x-metric.json")),
            "gpu 0 @0: busy 7 mem 0 vram 285/196288 MB power 208 W edge -1 hotspot 37 mem 33 C clock 693\nword: GPU 5% 0/192 GB\n")
    t.check("and no process seen: none", run_tool(b, "smiproc", fixture(t, "mi300x-process.json")), "")
    t.write("cut.txt", open(fixture(t, "watch.txt")).read()[:3000])
    t.check("a look cut short: none", run_tool(b, "smi", t.path("cut.txt")), "none\n")


def sysfs(t, busy, used, total):
    for name, v in (("gpu_busy_percent", busy), ("mem_info_vram_used", used), ("mem_info_vram_total", total)):
        t.write("drm/card1/device/" + name, "%d\n" % v)


def test_sysfs_read(t):
    b = tool(t)
    t.write("out.txt", "/sys/class/drm/card1 43 4294967296 21458059264\n/sys/class/drm/card2 0 26214400 536870912\nnot a card\n")
    t.check("the driver's files: busy and VRAM, a card a line", run_tool(b, "sysfs", t.path("out.txt")),
            "gpu 0 @0: busy 43 mem -1 vram 4096/20464 MB power -1 W edge -1 hotspot -1 mem -1 C clock -1\n"
            "gpu 1 @0: busy 0 mem -1 vram 25/512 MB power -1 W edge -1 hotspot -1 mem -1 C clock -1\n"
            "word: GPU 45% 4/20 GB\n")


def test_the_status_word(t):
    # A run that lasts a few seconds, the driver's files a folder of the test's.
    sysfs(t, 81, 65 << 30, 192 << 30)
    t.write("proj/Makefile", "long:\n\t@sleep 6\nshort:\n\t@true\n")
    env = {"BLIT_GPU_SYSFS": t.path("drm")}
    t.init(INIT + "blit.opt.gpu.status = true\n")
    got = t.once("workdir:%s;frame;buildrun:make long;wait:2500;frame;statusdump" % t.path("proj"), env=env)
    t.check("a run live: the GPU's busy and VRAM in the status bar", "GPU 80% 65/192 GB" in got[-1], True)
    got = t.once("workdir:%s;frame;buildrun:make short;buildwait;wait:2500;frame;statusdump" % t.path("proj"), env=env)
    t.check("none live: no word", "GPU" in got[-1], False)
    t.init(INIT)
    got = t.once("workdir:%s;frame;buildrun:make long;wait:2500;frame;statusdump" % t.path("proj"), env=env)
    t.check("gpu.status off (the default): no word", "GPU" in got[-1], False)


def rocgdb(t, name):
    return os.path.join(t.here, "gpu", "rocgdb", name)


def test_rocgdb_read(t):
    # rocgdb 10.1's own words (tests/gpu/rocgdb: an RX 7900 XT, wave32).
    b = tool(t)
    got = run_tool(b, "waves", rocgdb(t, "info-threads.txt")).splitlines()
    t.check("info threads: its waves grouped, the program's threads not among them", got[:5],
            ["6|7 GPU waves in 1 dispatch · stopped: wave (0,0,0)/0 at k.hip:8 (thread 6)", "0|", "6|Dispatch 1:1:1 · vadd · 7 waves", "6|  k.hip:8 · 7 waves", "6|  ▶ (0,0,0)/0         thread 6"])
    t.check("each wave a line, with its thread", got[-1], "12|    (3,0,0)/0         thread 12")
    lanes = run_tool(b, "lanes", rocgdb(t, "info-lanes-partial.txt")).splitlines()
    t.check("info lanes: active and not, the current one", [lanes[0], lanes[7], lanes[8], len(lanes)], ["*0 A [0,0,0]", "7 A [7,0,0]", "8 I [8,0,0]", 32])
    t.check("exec as the lane row: eight to a group", run_tool(b, "lanecells", "0xff", "32").splitlines()[0], "████████ ········ ········ ········")
    t.check("gdb's numbers: hex, decimal, and a string none", [run_tool(b, "number", "$1 = 0xffffffff").strip(), run_tool(b, "number", "$3 = 32").strip(), run_tool(b, "number", '$4 = "(0,0,0)/0"').strip()],
            ["4294967295", "32", "-1"])
    t.check("info registers vector: each lane's value, <repeats N times> spelled out", run_tool(b, "vregs", rocgdb(t, "info-registers-vector.txt")),
            "v0 32: 0 1 2 3 4 5 .. 1f\nv1 32: c8 c8 c8 c8 c8 c8 .. c8\nv2 32: 20000 20000 20000 20000 20000 20000 .. 20000\nv3 32: 0 1 2 3 3 3 .. 3\nv4 32: 3f800000 3f800000 3f800000 3f800000 3f800000 3f800000 .. 40000000\n")
    t.check("rocr-debug-agent's dump: each wave once (the later block of one written twice), why it stopped and where",
            run_tool(b, "dump", rocgdb(t, "debug-agent-dump.txt")),
            "wave_7 pc 0x7f044899df10 kernel bad(float*, int) reason MEMORY_VIOLATION at /tmp/blit-m20/k_fault.hip:11 exec ffffffff lines 52\n"
            "wave_6 pc 0x7f044899df10 kernel bad(float*, int) reason MEMORY_VIOLATION at /tmp/blit-m20/k_fault.hip:11 exec ffffffff lines 52\n")

    # And an MI300X's (tests/gpu/rocgdb/mi300x: gfx942, wave64, rocgdb 16.3).
    m = lambda name: os.path.join(t.here, "gpu", "rocgdb", "mi300x", name)
    got = run_tool(b, "waves", m("info-threads.txt")).splitlines()
    t.check("an MI300X's waves: the first one stopped", got[0], "5|24 GPU waves in 1 dispatch \u00b7 stopped: wave (2,0,0)/0 at k.hip:11 (thread 5)")
    t.check("a core file's waves (no quotes around the host threads' names)", run_tool(b, "waves", m("core-session.txt")).splitlines()[0],
            "6|2 GPU waves in 1 dispatch \u00b7 stopped: wave (1,0,0)/0 at fault.hip:6 (thread 6)")
    lanes = run_tool(b, "lanes", m("info-lanes.txt")).splitlines()
    t.check("wave64's lanes", [len(lanes), lanes[5], lanes[63]], [64, "*5 A [5,0,0]", "63 A [63,0,0]"])
    t.check("$exec of a whole wave64: all 64 bits, not none", [run_tool(b, "number", "$1 = 0xffffffffffffffff").strip(), run_tool(b, "number", "$1 = 18446744073709551615").strip()],
            ["18446744073709551615", "18446744073709551615"])
    t.check("wave64's vector registers", run_tool(b, "vregs", m("info-registers-vector.txt")).splitlines()[:2], ["v0 64: 200 201 202 203 204 205 .. 23f", "v1 64: 0 0 0 0 0 0 .. 0"])
    t.check("an MI300X's dump: exec after pc on its line", run_tool(b, "dump", m("debug-agent-dump.txt")).splitlines(), [
        "wave_2 pc 0x7b5835689e54 kernel bad(float*, int) reason MEMORY_VIOLATION at /root/m20/fault.hip:6 exec ffffffffffffffff lines 83",
        "wave_1 pc 0x7b5835689e54 kernel bad(float*, int) reason MEMORY_VIOLATION at /root/m20/fault.hip:6 exec ffffffffffffffff lines 92"])


def test_a_dump_opened(t):
    os.makedirs(t.path("proj"), exist_ok=True)
    t.write("proj/k_fault.hip", "".join("line %d\n" % i for i in range(1, 30)))
    dump = open(os.path.join(t.here, "gpu", "rocgdb", "debug-agent-dump.txt")).read().replace("/tmp/blit-m20/", t.path("proj") + "/")
    t.write("proj/dump.txt", dump)
    t.init(INIT)
    pick = "workdir:%s;frame;command:Open a GPU dump…;key:ctrl+U;text:%s;key:Return;frame" % (t.path("proj"), t.path("proj/dump.txt"))
    got = t.once(pick + ";docdump:6")
    t.check("the tab named for its file", got[0], "GPU dump: dump.txt")
    t.check("a heading, then the waves grouped by kernel, why and where, then each wave's block", got[1:8], [
        "> |2 waves in dump.txt (rocr-debug-agent) \u00b7 Enter: a group's place, a wave's registers",
        "  ",
        "  bad(float*, int) \u00b7 MEMORY_VIOLATION \u00b7 k_fault.hip:11 \u00b7 2 waves",
        "    wave_7  pc 0x7f044899df10  exec ffffffff",
        "    wave_6  pc 0x7f044899df10  exec ffffffff",
        "  ",
        "  wave_7: pc=0x7f044899df10 (kernel_code_entry=0x7f044899dc00 <bad(float*, int)>, kernargs=0x7f0438a00080) (stopped, reason: MEMORY_VIOLATION)",
    ])
    got = t.once(pick + ";problemsdump")
    t.check("each group a problem at its place, under the dump", got[-1].split(" | ")[1:], ["GPU dump: dump.txt 1", "file k_fault.hip", ">E 11 MEMORY_VIOLATION in bad(float*, int): 2 waves"])
    got = t.once(pick + ";key:Down;key:Down;key:Return;frame;docdump:0")
    t.check("Enter on a group: its place", got[-1], "> |line 11")
    got = t.once(pick + ";key:Down;key:Down;key:Down;key:Return;frame;docdump:0")
    t.check("Enter on a wave: its block", got[-1], "> |wave_7: pc=0x7f044899df10 (kernel_code_entry=0x7f044899dc00 <bad(float*, int)>, kernargs=0x7f0438a00080) (stopped, reason: MEMORY_VIOLATION)")


# A kernel that hangs, as rocr-debug-agent would have it: the agent's
# library mapped, and on SIGQUIT the waves written to its --output.
HANG = """#!/usr/bin/env python3
import mmap, os, shutil, signal, time
m = mmap.mmap(os.open(os.environ["HSA_TOOLS_LIB"], os.O_RDONLY), 0, prot=mmap.PROT_READ)
out = os.environ["ROCM_DEBUG_AGENT_OPTIONS"].split("=", 1)[1]
signal.signal(signal.SIGQUIT, lambda *a: shutil.copy("dump.txt", out))
print("hanging", flush=True)
while True:
    time.sleep(0.1)
"""


def test_a_run_with_the_debug_agent(t):
    # run.json's "capture": "rocm": Run runs the program with rocr-debug-agent
    # (HSA_TOOLS_LIB, found under ROCM_PATH; ROCM_DEBUG_AGENT_OPTIONS's
    # --output a file of the configuration's in the gpu-dumps blit keeps for
    # the project, in its state folder), and when the
    # run fails, the dump it wrote is opened, its places problems. (The
    # program here writes the MI300X dump itself, as the agent would.)
    p = t.path("proj")
    os.makedirs(p + "/rocm/lib", exist_ok=True)
    t.write("proj/rocm/lib/librocm-debug-agent.so.2", "an agent\n")
    t.write("proj/k_fault.hip", "".join("line %d\n" % i for i in range(1, 30)))
    dump = open(os.path.join(t.here, "gpu", "rocgdb", "debug-agent-dump.txt")).read().replace("/tmp/blit-m20/", p + "/")
    t.write("proj/dump.txt", dump)
    t.write("proj/fault", '#!/bin/sh\necho "lib: $HSA_TOOLS_LIB" > seen.txt\necho "opts: $ROCM_DEBUG_AGENT_OPTIONS" >> seen.txt\n'
            '[ "$1" = ok ] && exit 0\ncp dump.txt "${ROCM_DEBUG_AGENT_OPTIONS#--output=}"\nexit 134\n', mode=0o755)
    t.write("proj/hang", HANG, mode=0o755)
    t.write("proj/.blit/run.json", '{ "environments": { "dumps": { "capture": "rocm", "ROCM_PATH": "%s/rocm" } },\n' % p +
            '  "configurations": [ { "name": "fault", "program": "fault" }, { "name": "fine", "program": "fault", "args": ["ok"] }, { "name": "hang", "program": "hang" } ] }\n')
    env = {"HSA_TOOLS_LIB": None}  # (ROCM_PATH the environment's: a login shell's profile may set its own, as Arch's ROCm does)
    choose = "workdir:%s;frame;runconfdump;command:Show Build;frame;key:Home;frame;key:Return;frame" % p
    got = t.once(choose + ";buildrun;buildwait;problemswait:MEMORY_VIOLATION;frame;docdump:3", env=env)
    t.check("the program ran with the agent and its file", open(p + "/seen.txt").read(),
            "lib: %s/rocm/lib/librocm-debug-agent.so.2\nopts: --output=%s\n" % (p, t.state(p, "gpu-dumps", "fault.txt")))
    t.check("the run failed: its dump opened", got[-5:-3], ["GPU dump: fault.txt", "> |2 waves in fault.txt (rocr-debug-agent) · Enter: a group's place, a wave's registers"])
    got = t.once(choose + ";buildrun;buildwait;problemswait:MEMORY_VIOLATION;problemsdump", env=env)
    t.check("its places problems", got[-1].split(" | ")[-3:], ["GPU dump: fault.txt 1", "file k_fault.hip", ">E 11 MEMORY_VIOLATION in bad(float*, int): 2 waves"])
    os.remove(t.state(p, "gpu-dumps", "fault.txt"))
    got = t.once(choose + ";buildrun:fine;buildwait;frame;frame;docdump:0", env=env)
    t.check("a run that did not fail: none opened", got[-2] != "GPU dump: fine.txt" and not os.path.exists(t.state(p, "gpu-dumps", "fine.txt")), True)
    got = t.once(choose + ";key:Return;frame;buildrun;buildwait;frame;frame;docdump:0", env=env)
    t.check("without the preset: no agent", open(p + "/seen.txt").read(), "lib: \nopts: \n")
    # "Dump the GPU's waves": a hung run sent SIGQUIT, its dump opened. (Its
    # process's maps say the agent is loaded: Linux's /proc.)
    got = t.once(choose + ";command:Dump the GPU's waves;wait:1500;frame", env=env)
    t.check("not running: said", [l for l in got if l.startswith("blit: ")][-1:], ["blit: The program is not running: Run it first, in ROCm's environment"])
    if t.mac:
        return t.skip("Dump the GPU's waves: /proc is Linux's")
    got = t.once(choose + ";buildrun:hang;key:cmd+alt+Down;termwait:hanging;key:cmd+alt+Up;command:Dump the GPU's waves;problemswait:MEMORY_VIOLATION;problemsdump", env=env)
    t.check("a hung run's waves: its dump opened, its places problems", got[-1].split(" | ")[-3:], ["GPU dump: hang.txt 1", "file k_fault.hip", ">E 11 MEMORY_VIOLATION in bad(float*, int): 2 waves"])


def test_hipify_statistics(t):
    # A task that runs hipify-clang --print-stats: its statistics in a tab,
    # references by API, kind and name, those not converted first; its
    # warnings (clang's lines) problems.
    p = t.path("port")
    os.makedirs(p, exist_ok=True)
    t.write("port/intro.cu", "".join("line %d\n" % i for i in range(1, 60)))
    t.write("port/stats.txt", open(os.path.join(t.here, "gpu", "hipify-stats.txt")).read())
    t.write("port/Makefile", "port:\n\t@echo \"intro.cu:42:5: warning: CUDA identifier is unsupported in HIP.\"\n\t@cat stats.txt\n")
    got = t.once("workdir:%s;frame;buildrun:make port;buildwait;wait:300;frame;docdump:16" % p)
    t.check("the tab: a summary, each file, then by API and by kind, those not converted first", got[-17:], [
        "> |HIPIFY: 40 references converted, 1 not (97.6%) in 1 file",
        "    intro.cu: 40 converted, 1 not (97.6%); 34 of 174 lines changed",
        "  ",
        "  By API                            converted  not converted",
        "    CUDA RT API                            39              1",
        "    CUDA Driver API                         1               ",
        "  ",
        "  By kind                           converted  not converted",
        "    graph                                   0              1",
        "    memory                                 16               ",
        "    event                                   9               ",
        "    numeric_literal                         7               ",
        "    error                                   2               ",
        "    device                                  2               ",
        "    type                                    2               ",
        "    thread                                  1               ",
        "    include_cuda_main_header                1               ",
    ])
    t.check("named HIPIFY statistics", "HIPIFY statistics" in got, True)
    got = t.once("workdir:%s;frame;buildrun:make port;buildwait;frame;problemsdump" % p)
    t.check("its warning a problem", "W 42:5 CUDA identifier is unsupported in HIP." in got[-1], True)


def test_the_machine_tabs_gpus(t):
    # The Machine tab's GPU section: amd-smi's figures and the processes on
    # the GPUs (the RX 7900 XT's JSON); where there is no amd-smi, the
    # driver's files: busy and VRAM.
    t.write("bin/amd-smi", '#!/bin/sh\ncase "$1" in metric) cat "%s";; process) cat "%s";; esac\n' % (fixture(t, "metric.json"), fixture(t, "process.json")), mode=0o755)
    t.init(INIT)
    got = t.once("command:Show the machine;machinewait:2;frame;machinedump:gpu", env={"PATH": t.path("bin") + os.pathsep + t.env["PATH"]})
    t.check("amd-smi's: each GPU's figures, then the processes", got[-1].split(" | "), [
        "GPUs  \u00b7 amd-smi",
        "GPU 0    \u258f\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7   1%   \u2581",
        "         868 MB of 20.0 GB VRAM  \u00b7 memory 0% busy  \u00b7 26 W  \u00b7 38 \u00b0C",
        "GPU 1    " + "\u00b7" * 24 + "  N/A   \u2581",
        "         25 MB of 512 MB VRAM  \u00b7 42 \u00b0C",
        "On the GPUs",
        "     PID  GPU        VRAM   CU  COMMAND",
        "    1783    0      145 MB    0  /home/u/.local/share/uv/python/cpython-3.12.16-linux-x86_64-gnu/bin/python3.12",
    ])
    got = t.once("command:Show the machine;machinewait:2;frame;machinedump:go:1783", env={"PATH": t.path("bin") + os.pathsep + t.env["PATH"]})
    t.check("a GPU process's line is its, for K", got[-1], "on 1783")
    sysfs(t, 81, 65 << 30, 192 << 30)
    path = os.pathsep.join(p for p in t.env["PATH"].split(os.pathsep) if not os.path.exists(os.path.join(p, "amd-smi")))
    got = t.once("command:Show the machine;machinewait:2;frame;machinedump:gpu", env={"BLIT_GPU_SYSFS": t.path("drm"), "PATH": path})
    t.check("the driver's files: busy and VRAM", got[-1].split(" | "), [
        "GPUs  \u00b7 the driver's files (amd-smi is not there): busy and VRAM only",
        "GPU 0    " + "\u2588" * 19 + "\u258d" + "\u00b7" * 4 + "  81%   \u2587",
        "         65.0 GB of 192.0 GB VRAM",
    ])


def test_the_gpu_machines_report(t):
    # "Show the GPU machine's report": ROCm's version, the GPU agents
    # (rocminfo's gfx names, counted), amd-smi's version, then its static
    # report, bad pages and ECC counts, and the driver's lines in the
    # kernel's log, in a tab.
    t.write("rocm/.info/version", "7.14.0-25\n")
    t.write("bin/rocminfo", "#!/bin/sh\necho '  Name:                    AMD EPYC 9474F'\necho '  Name:                    gfx942'\necho '  Name:                    gfx942'\n", mode=0o755)
    t.write("bin/amd-smi", '#!/bin/sh\ncase "$1" in version) echo "AMDSMI Tool: 27.1.0+abc | AMDSMI Library version: 26.1.0 | ROCm version: 7.14.0";; '
            'static) printf "GPU: 0\\n    ASIC:\\n        MARKET_NAME: AMD Instinct MI300X VF\\n";; bad-pages) echo "GPU: 0";; metric) printf "GPU: 0\\n    ECC:\\n        TOTAL_CORRECTABLE_COUNT: 0\\n";; esac\n', mode=0o755)
    t.init(INIT)
    got = t.once("command:Show the GPU machine's report;wait:2000;frame;docdump:14", env={"PATH": t.path("bin") + os.pathsep + t.env["PATH"], "ROCM_PATH": t.path("rocm")})
    i = next(k for k, l in enumerate(got) if l.startswith("GPU report: "))
    t.check("ROCm, the agents counted, amd-smi's version, then its reports", got[i + 1:i + 15], [
        "> |GPU machine: " + got[i + 1].split("GPU machine: ", 1)[-1],
        "  ROCm      7.14.0-25",
        "  Agents    gfx942 × 2",
        "  amd-smi   AMDSMI Tool: 27.1.0+abc | AMDSMI Library version: 26.1.0 | ROCm version: 7.14.0",
        "  ",
        "  Devices (amd-smi static)",
        "    GPU: 0",
        "        ASIC:",
        "            MARKET_NAME: AMD Instinct MI300X VF",
        "  ",
        "  Bad pages (amd-smi bad-pages)",
        "    GPU: 0",
        "  ",
        "  Errors corrected and not (amd-smi metric --ecc)",
    ])
