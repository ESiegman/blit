"""The GPU's figures (src/editor/gpusample.hpp, src/app/appgpu.cpp): amd-smi 27.x's
JSON read (tests/gpu/smi: an RX 7900 XT beside an APU that says "N/A" of its
usage), the driver's own sysfs files, and the status bar's GPU word with
blit.opt.gpu.status, asked for only while a run is live. And a rocr-debug-agent
dump opened (tests/gpu/rocgdb/debug-agent-dump.txt): its waves grouped, each
group a problem, Enter going to the place or the wave's block.
"""

import glob
import os
import re
import shutil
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
    # A Ryzen 9950X3D beside an RX 7900 XT: card0 is the processor's own GPU, which is ROCm's GPU 1.
    cards = "/sys/class/drm/card0 3 26214400 536870912 0000:0e:00.0\n/sys/class/drm/card1 43 4294967296 21458059264 0000:03:00.0\n"
    t.write("two.txt", cards + "kfd 0 0 0 0\nkfd 10 100306 3584 0\nkfd 2 110000 768 0\n")
    short = lambda text: [l.split(" mem ")[0] + l.split("vram", 1)[1].split(" MB")[0] for l in text.splitlines() if l.startswith("gpu ")]
    t.check("numbered in ROCm's order, not the cards'", short(run_tool(b, "sysfs", t.path("two.txt"))), ["gpu 0 @0: busy 43 4096/20464", "gpu 1 @0: busy 3 25/512"])
    t.write("one.txt", cards + "kfd 0 0 0 0\nkfd 1 110000 768 0\n")
    t.check("a card ROCm does not see: after its own", short(run_tool(b, "sysfs", t.path("one.txt"))), ["gpu 0 @0: busy 43 4096/20464", "gpu 1 @0: busy 3 25/512"])
    t.write("nokfd.txt", cards + "kfd 0 0 0 0\n")
    t.check("no ROCm driver: the cards' own order", short(run_tool(b, "sysfs", t.path("nokfd.txt"))), ["gpu 0 @0: busy 3 25/512", "gpu 1 @0: busy 43 4096/20464"])


def test_the_status_word(t):
    # A run that lasts a few seconds, the driver's files a folder of the test's.
    sysfs(t, 81, 65 << 30, 192 << 30)
    t.write("proj/Makefile", "long:\n\t@sleep 6\nshort:\n\t@true\n")
    env = {"BLIT_GPU_SYSFS": t.path("drm")}
    t.init(INIT + "blit.opt.gpu.status = true\n")
    got = t.once("workdir:%s;frame;buildrun:make long;gpuwait;frame;statusdump" % t.path("proj"), env=env)
    t.check("a run live: the GPU's busy and VRAM in the status bar", "GPU 80% 65/192 GB" in got[-1], True)
    got = t.once("workdir:%s;frame;buildrun:make short;buildwait;gpuwait;frame;statusdump" % t.path("proj"), env=env)
    t.check("none live: no word", "GPU" in got[-1], False)
    t.init(INIT)
    got = t.once("workdir:%s;frame;buildrun:make long;gpuwait;frame;statusdump" % t.path("proj"), env=env)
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
    with open(rocgdb(t, "info-threads.txt")) as f:
        t.write("whole.txt", f.read().replace(" at k.hip:", " at /work/proj/src/k.hip:"))
    got = run_tool(b, "waves", t.path("whole.txt"), "", "/work/proj").splitlines()
    t.check("a whole path: shown from the project's folder", got[0], "6|7 GPU waves in 1 dispatch · stopped: wave (0,0,0)/0 at src/k.hip:8 (thread 6)")
    # A dispatch's number typed without its last colon: 1:1:1 is not 1:1:10.
    with open(rocgdb(t, "info-threads.txt")) as f:
        text = f.read()
    t.write("ten.txt", text + "".join(l.replace("Wave 1:1:1:", "Wave 1:1:10:").replace("*", " ") + "\n" for l in text.splitlines() if "Wave 1:1:1:7" in l).replace("  12 ", "  13 "))
    t.check("the waves of two dispatches; of one alone", [[l.split("|", 1)[1] for l in run_tool(b, "waves", t.path("ten.txt"), f).splitlines() if "Dispatch" in l or "only " in l] for f in ("", "1:1:1", "1:1:10")],
            [["Dispatch 1:1:1 · vadd · 7 waves", "Dispatch 1:1:10 · vadd · 1 wave"], ["only dispatch 1:1:1's waves (/ and nothing: all)", "Dispatch 1:1:1 · vadd · 7 waves"],
             ["only dispatch 1:1:10's waves (/ and nothing: all)", "Dispatch 1:1:10 · vadd · 1 wave"]])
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
    t.check("and one of a kernel still running, asked for with SIGQUIT", run_tool(b, "dump", rocgdb(t, "debug-agent-running.txt")).splitlines()[:1],
            ["wave_4 pc 0x7fd00ad69c58 kernel hold(unsigned int*, unsigned long) reason  at /work/hold.hip:12 exec ffffffff lines 90"])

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
    pick = "workdir:%s;frame;command:Open a GPU dump…;key:ctrl+U;text:%s;key:Return;settle;frame" % (t.path("proj"), t.path("proj/dump.txt"))
    got = [l for l in t.once(pick + ";docdump:6") if not l.startswith("blit: ")]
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
    # One of more than 64 MB (a hole before the dump's text): its end is read, and that said.
    with open(t.path("proj/dump.txt"), "wb") as f:
        f.seek(70 << 20)
        f.write(b"\n" + dump.encode())
    got = [l for l in t.once(pick + ";docdump:6") if not l.startswith("blit: ")]
    t.check("a dump of 70 MB: its last 64 MB, said", got[1:4], ["> |2 waves in dump.txt (rocr-debug-agent; its last 64 MB only) \u00b7 Enter: a group's place, a wave's registers", "  ",
                                                          "  bad(float*, int) \u00b7 MEMORY_VIOLATION \u00b7 k_fault.hip:11 \u00b7 2 waves"])


# A kernel that hangs, as rocr-debug-agent would have it: the agent's
# library mapped, and on SIGQUIT the waves written to its --output.
HANG = """#!/usr/bin/env python3
import mmap, os, shutil, signal, sys, time
m = mmap.mmap(os.open(os.environ["HSA_TOOLS_LIB"], os.O_RDONLY), 0, prot=mmap.PROT_READ)
out = os.environ["ROCM_DEBUG_AGENT_OPTIONS"].split("=", 1)[1]
signal.signal(signal.SIGQUIT, lambda *a: shutil.copy("none.txt" if "idle" in sys.argv else "dump.txt", out))
print("hanging", flush=True)
while True:  # (deliberate: a program that hangs, until the debug agent's SIGQUIT)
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
            '[ "$1" = ok ] && exit 0\ncp ${2:-dump.txt} "${ROCM_DEBUG_AGENT_OPTIONS#--output=}"\n[ "$1" = on ] && exit 0\nexit 134\n', mode=0o755)
    t.write("proj/hang", HANG, mode=0o755)
    # (What the agent writes on a machine with an RX 7900 XT and the processor's graphics, no kernel running.)
    t.write("proj/none.txt", "rocm-dbgapi: warning: os_agent_id 44197 (`Device 1002:13c0.c9'): architecture gfx1036 not supported.\n\n")
    t.write("proj/.blit/run.json", '{ "environments": { "dumps": { "capture": "rocm", "ROCM_PATH": "%s/rocm" } },\n' % p +
            '  "configurations": [ { "name": "fault", "program": "fault" }, { "name": "fine", "program": "fault", "args": ["ok"] }, { "name": "on", "program": "fault", "args": ["on"] }, { "name": "ran", "program": "fault", "args": ["on", "ran.txt"] }, { "name": "hang", "program": "hang" }, { "name": "idle", "program": "hang", "args": ["idle"] }, { "name": "own", "program": "own", "env": { "ROCM_DEBUG_AGENT_OPTIONS": "--all --output=%s/mine.txt" } } ] }\n' % p)
    t.write("proj/own", "#!/bin/sh\necho here\nexec sleep 60\n", mode=0o755)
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
    # ROCm 10 gives a fault to the program as an error: one that does not look ends well.
    got = t.once(choose + ";buildrun:on;buildwait;problemswait:MEMORY_VIOLATION;problemsdump", env=env)
    t.check("a program that went on after its fault: its dump opened", got[-1].split(" | ")[-3:], ["GPU dump: on.txt 1", "file k_fault.hip", ">E 11 MEMORY_VIOLATION in bad(float*, int): 2 waves"])
    shutil.copy(rocgdb(t, "debug-agent-running.txt"), p + "/ran.txt")
    got = t.once(choose + ";buildrun:ran;buildwait;settle;frame;frame;docdump:0", env=env)
    t.check("the waves of one asked for as it ran, which then ended well: not opened again", (got[-2] != "GPU dump: ran.txt", os.path.exists(t.state(p, "gpu-dumps", "ran.txt"))), (True, True))
    got = t.once(choose + ";key:Return;frame;buildrun;buildwait;frame;frame;docdump:0", env=env)
    t.check("without the preset: no agent", open(p + "/seen.txt").read(), "lib: \nopts: \n")
    # "Dump the GPU's waves": a hung run sent SIGQUIT, its dump opened. (Its
    # process's maps say the agent is loaded: Linux's /proc.)
    got = t.once(choose + ";command:Dump the GPU's waves;settle;frame", env=env)
    t.check("not running: said", [l for l in got if l.startswith("blit: ")][-1:], ["blit: The program is not running: Run it first, in ROCm's environment"])
    got = t.once(choose + ";key:Return;frame;buildrun:own;key:cmd+alt+Down;termwait:here;key:cmd+alt+Up;command:Dump the GPU's waves;settle;frame", env=env)
    t.check("a run with its own agent's options, not the preset's: what is needed said", [l for l in got if l.startswith("blit: ")][-1:],
            ['blit: A running program\'s waves are dumped only under the Build tab\'s environment "capture": "rocm": this run has a ROCM_DEBUG_AGENT_OPTIONS of its own'])
    if t.mac:
        return t.skip("Dump the GPU's waves: /proc is Linux's")
    got = t.once(choose + ";buildrun:hang;key:cmd+alt+Down;termwait:hanging;key:cmd+alt+Up;command:Dump the GPU's waves;problemswait:MEMORY_VIOLATION;problemsdump", env=env)
    t.check("a hung run's waves: its dump opened, its places problems", got[-1].split(" | ")[-3:], ["GPU dump: hang.txt 1", "file k_fault.hip", ">E 11 MEMORY_VIOLATION in bad(float*, int): 2 waves"])
    got = t.once(choose + ";buildrun:idle;key:cmd+alt+Down;termwait:hanging;key:cmd+alt+Up;command:Dump the GPU's waves;messagewait:No waves;frame", env=env)
    t.check("no kernel on the GPU just then: said", any("No waves to dump: no kernel was on the GPU just then" in l for l in got) or got, True)


def test_hipify_statistics(t):
    # A task that runs hipify-clang --print-stats: its statistics in a tab,
    # references by API, kind and name, those not converted first; its
    # warnings (clang's lines) problems.
    p = t.path("port")
    os.makedirs(p, exist_ok=True)
    t.write("port/intro.cu", "".join("line %d\n" % i for i in range(1, 60)))
    t.write("port/stats.txt", open(os.path.join(t.here, "gpu", "hipify-stats.txt")).read())
    t.write("port/Makefile", "port:\n\t@echo \"intro.cu:42:5: warning: CUDA identifier is unsupported in HIP.\"\n\t@cat stats.txt\n")
    got = t.once("workdir:%s;frame;buildrun:make port;buildwait;settle;frame;docdump:16" % p)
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
    # (A slow machine has looked more than twice by then: a bar for each look, alike.)
    steady = lambda said: [re.sub("([\u2581\u2587\u2588])\\1+$", "\\1", l) for l in said.split(" | ")]
    got = t.once("command:Show the machine;machinewait:2;frame;machinedump:gpu", env={"PATH": t.path("bin") + os.pathsep + t.env["PATH"]})
    t.check("amd-smi's: each GPU's figures, then the processes", steady(got[-1]), [
        "GPUs  \u00b7 amd-smi  \u00b7 Enter on one: the project's runs see it alone",
        "GPU 0    \u258e\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7\u00b7   1%   \u2581",
        "         868 MB of 20.0 GB VRAM  \u00b7 memory 0% busy  \u00b7 26 W  \u00b7 38 \u00b0C",
        "GPU 1    " + "\u00b7" * 24 + "  N/A   \u2581",
        "         25 MB of 512 MB VRAM  \u00b7 42 \u00b0C",
        "On the GPUs",
        "     PID  GPU        VRAM   CU  COMMAND",
        "    1783    0    145.0 MB    0  /home/u/.local/share/uv/python/cpython-3.12.16-linux-x86_64-gnu/bin/python3.12",
    ])
    # A card that says how much memory it has, not how much is used: N/A, not 0.
    with open(fixture(t, "metric.json")) as f:
        said = f.read().replace('"used_vram": {', '"used_vram": "N/A", "not_asked": {', 1)
    t.write("bin2/amd-smi", '#!/bin/sh\ncase "$1" in metric) cat "%s";; process) cat "%s";; esac\n' % (t.write("na.json", said), fixture(t, "process.json")), mode=0o755)
    got = t.once("command:Show the machine;machinewait:2;frame;machinedump:gpu", env={"PATH": t.path("bin2") + os.pathsep + t.env["PATH"]})
    t.check("what is in use not known: N/A", [l.split("  \u00b7")[0].strip() for l in got[-1].split(" | ") if "VRAM  \u00b7" in l], ["N/A of 20.0 GB VRAM", "25 MB of 512 MB VRAM"])
    got = t.once("command:Show the machine;machinewait:2;frame;machinedump:go:1783", env={"PATH": t.path("bin") + os.pathsep + t.env["PATH"]})
    t.check("a GPU process's line is its, for K", got[-1], "on 1783")
    sysfs(t, 81, 65 << 30, 192 << 30)
    path = os.pathsep.join(p for p in t.env["PATH"].split(os.pathsep) if not os.path.exists(os.path.join(p, "amd-smi")))
    got = t.once("command:Show the machine;machinewait:2;frame;machinedump:gpu", env={"BLIT_GPU_SYSFS": t.path("drm"), "PATH": path})
    t.check("the driver's files: busy and VRAM", steady(got[-1]), [
        "GPUs  \u00b7 the driver's files (amd-smi is not there): busy and VRAM only  \u00b7 Enter on one: the project's runs see it alone",
        "GPU 0    " + "\u2588" * 19 + "\u258c" + "\u00b7" * 4 + "  81%   \u2587",
        "         65 GB of 192 GB VRAM",
    ])
    # Two cards, whose order is not ROCm's: each line's GPU is ROCm's, and a card it does not see is no choice.
    for card, at, total in (("card0", "0000:0e:00.0", 512 << 20), ("card1", "0000:03:00.0", 20 << 30), ("card2", "0000:41:00.0", 8 << 30)):
        for name, v in (("gpu_busy_percent", "5"), ("mem_info_vram_used", 1 << 20), ("mem_info_vram_total", total), ("uevent", "DRIVER=amdgpu\nPCI_SLOT_NAME=" + at)):
            t.write("drm2/%s/device/%s" % (card, name), "%s\n" % v)
    for node, gfx, place in ((0, 0, 0), (1, 110000, 768), (2, 100306, 3584)):
        t.write("drm2/kfd/%d/properties" % node, "simd_count 1\ngfx_target_version %d\nlocation_id %d\ndomain 0\n" % (gfx, place))
    env = {"BLIT_GPU_SYSFS": t.path("drm2"), "PATH": path}
    got = t.once("command:Show the machine;machinewait:2;frame;machinedump:gpu", env=env)
    t.check("the cards in ROCm's order", [" ".join(l.split()[3:5] if "VRAM" in l else l.split()[:2]) for l in got[-1].split(" | ")[1:7]],
            ["GPU 0", "20 GB", "GPU 1", "512 MB", "GPU 2", "8 GB"])
    got = t.once("workdir:%s;command:Show the machine;machinewait:2;frame;machinedump:gpuline:0;key:Return;gpukitdump:choices;machinedump:gpuline:2;key:Return;gpukitdump:choices" % os.path.dirname(t.write("pick/Makefile", "all:\n")), env=env)
    t.check("Enter on a card ROCm does not see: the choice stays", [l.split(" | ")[2] for l in got if l.startswith("rocm ")], ["gpus 0", "gpus 0"])


# nvidia-smi's CSV, as its --help-query-gpu names the fields: a PCIe card, and
# one that does not say its power, its memory's temperature nor its use.
NVIDIA_GPUS = """index, uuid, name, utilization.gpu [%], utilization.memory [%], memory.used [MiB], memory.total [MiB], power.draw [W], temperature.gpu, temperature.memory, clocks.current.graphics [MHz]
0, GPU-aaaa, NVIDIA H100 PCIe, 62, 30, 40960, 81559, 212.35, 51, 60, 1755
1, GPU-bbbb, NVIDIA T400 4GB, [N/A], [N/A], 12, 4096, [Not Supported], 38, N/A, 420
"""
NVIDIA_PROCS = """gpu_uuid, pid, used_gpu_memory [MiB], process_name
GPU-aaaa, 4242, 40000, /usr/bin/python3
GPU-bbbb, 4243, [N/A], /opt/a, b/app
"""


def fake_nvidia_smi(t, where="bin", fields=True):
    """nvidia-smi: its GPUs, its processes. Not fields: a driver too old for temperature.memory."""
    t.write("nv-gpus.csv", NVIDIA_GPUS)
    t.write("nv-procs.csv", NVIDIA_PROCS)
    old = "" if fields else '*temperature.memory*) echo \'Field "temperature.memory" is not a valid field to query.\'; exit 2;; '
    t.write(where + "/nvidia-smi", '#!/bin/sh\ncase "$1" in %s--query-gpu=*) cat "%s";; --query-compute-apps=*) cat "%s";; esac\n' % (old, t.path("nv-gpus.csv"), t.path("nv-procs.csv")), mode=0o755)


def without(t, *tools):
    """The PATH with no such programs of the machine's own on it."""
    return os.pathsep.join(p for p in t.env["PATH"].split(os.pathsep) if not any(os.path.exists(os.path.join(p, x)) for x in tools))


def test_nvidias_figures_read(t):
    b = tool(t)
    t.write("look.txt", "\n@@blit-gpus amd\nblit-sysfs\n/sys/class/drm/card1 43 4294967296 21458059264\n\n@@blit-gpus nvidia\n"
            'Field "temperature.memory" is not a valid field to query.\n' + NVIDIA_GPUS + NVIDIA_PROCS)
    t.check("both makers' GPUs, what is not said not known, a name with a comma whole", run_tool(b, "look", t.path("look.txt")),
            "from sysfs nvidia-smi\n"
            "amd 0 : busy 43 mem -1 vram 4096/20464 MB power -1 W temp -1 mem -1 C clock -1\n"
            "nvidia 0 NVIDIA H100 PCIe: busy 62 mem 30 vram 40960/81559 MB power 212.35 W temp 51 mem 60 C clock 1755\n"
            "nvidia 1 NVIDIA T400 4GB: busy -1 mem -1 vram 12/4096 MB power -1 W temp 38 mem -1 C clock 420\n"
            "on nvidia 0 pid 4242 /usr/bin/python3 vram 41943040000\n"
            "on nvidia 1 pid 4243 /opt/a, b/app vram 0\n"
            "word: GPU 60% 44/100 GB\n")
    t.write("none.txt", "\n@@blit-gpus amd\nblit-sysfs\n\n@@blit-gpus nvidia\nNVIDIA-SMI has failed because it couldn't communicate with the NVIDIA driver.\n")
    t.check("no driver: no GPUs, no word", run_tool(b, "look", t.path("none.txt")), "from\nword: \n")


def test_the_machine_tabs_nvidia_gpus(t):
    # nvidia-smi in amd-smi's place: the same section, and Enter on a GPU
    # the one CUDA sees; with both makers' there, each its own numbers.
    fake_nvidia_smi(t)
    t.write("proj/.git/HEAD", "ref: refs/heads/main\n")
    t.write("proj/Makefile", "show:\n\t@echo \"gpus=$$CUDA_DEVICE_ORDER/$$CUDA_VISIBLE_DEVICES/$$ROCR_VISIBLE_DEVICES\"\n")
    t.init(INIT)
    env = {"PATH": t.path("bin") + os.pathsep + without(t, "amd-smi", "nvidia-smi"), "BLIT_GPU_SYSFS": t.path("nodrm"), "BLIT_ROCM_OPT": t.path("no-opt")}  # (no AMD GPU, nor the machine's own ROCm to see one)
    show = "workdir:%s;command:Show the machine;machinewait:2;frame;" % t.path("proj")
    got = t.once(show + "machinedump:gpu", env=env)[-1].split(" | ")
    t.check("the heading, each GPU by its name with its figures", [got[0], got[2], got[4]], [
        "GPUs  \u00b7 nvidia-smi  \u00b7 Enter on one: the project's runs see it alone",
        "         NVIDIA H100 PCIe  \u00b7 40 GB of 79.6 GB VRAM  \u00b7 memory 30% busy  \u00b7 212 W  \u00b7 51 \u00b0C  \u00b7 1755 MHz",
        "         NVIDIA T400 4GB  \u00b7 12 MB of 4 GB VRAM  \u00b7 38 \u00b0C  \u00b7 420 MHz"])
    t.check("the processes on them", got[-2:], ["    4242    0     39.1 GB       /usr/bin/python3", "    4243    1         0 B       /opt/a, b/app"])
    fake_nvidia_smi(t, "old", fields=False)
    got = t.once(show + "machinedump:gpu", env=dict(env, PATH=t.path("old") + os.pathsep + without(t, "amd-smi", "nvidia-smi")))
    t.check("a driver too old for a field: asked again without it", "nvidia-smi" in got[-1] and "62%" in got[-1], True)
    got = t.once(show + "machinedump:gpuline:1;key:Return;gpukitdump:choices;machinedump:gpu;buildrun:make show;buildwait;builddump:text", env=env)
    t.check("Enter: said", [l for l in got if l.startswith("blit: The runs see")], ["blit: The runs see NVIDIA GPU 1 alone (CUDA_VISIBLE_DEVICES=1): Run, Debug, Profile, the tests and terminals"])
    t.check("the heading says so", [l for l in got if l.startswith("GPUs")][0].split(" | ")[0], "GPUs  \u00b7 nvidia-smi  \u00b7 the project's runs see NVIDIA GPU 1 (Enter on it again: all)")
    t.check("a run sees it alone, by nvidia-smi's number", next(l for l in got if "gpus=" in l).strip("|").split("|")[0], "gpus=PCI_BUS_ID/1/")
    # The list, where a number typed alone is NVIDIA's (no other is there).
    got = t.once("workdir:%s;command:Choose the GPUs the runs see\u2026;luawait;settle;frame;text:Several;key:Return;text:0,1;key:Return;gpukitdump:choices" % t.path("proj"), env=dict(env, ROCM_PATH=t.path("norocm")))
    t.check("typed", got[-1], "rocm  | archs  | gpus nvidia:0,1 | pass ")
    got = t.once("workdir:%s;command:Choose the GPUs the runs see\u2026;luawait;settle;frame;text:H100;key:Return;gpukitdump:choices" % t.path("proj"), env=dict(env, ROCM_PATH=t.path("norocm")))
    t.check("chosen by its name", got[-1], "rocm  | archs  | gpus nvidia:0 | pass ")
    # Both makers'.
    t.write("both/amd-smi", '#!/bin/sh\ncase "$1" in metric) cat "%s";; process) cat "%s";; esac\n' % (fixture(t, "metric.json"), fixture(t, "process.json")), mode=0o755)
    got = t.once(show + "machinedump:gpu", env=dict(env, PATH=t.path("both") + os.pathsep + env["PATH"]))[-1].split(" | ")
    t.check("both: the heading, and whose GPU each process is on", [got[0].split("  \u00b7 ")[1:3]] + [l.split()[1:3] for l in got[-3:]], [["amd-smi", "nvidia-smi"], ["amd", "0"], ["nvidia", "0"], ["nvidia", "1"]])


def test_the_status_word_of_an_nvidia_gpu(t):
    fake_nvidia_smi(t)
    t.write("proj/.git/HEAD", "ref: refs/heads/main\n")
    t.write("proj/Makefile", "long:\n\t@sleep 30\n")
    t.init(INIT + "blit.opt.gpu.status = true\n")
    env = {"PATH": t.path("bin") + os.pathsep + without(t, "amd-smi", "nvidia-smi"), "BLIT_GPU_SYSFS": t.path("nodrm")}
    got = t.once("workdir:%s;frame;buildrun:make long;gpuwait;frame;statusdump" % t.path("proj"), env=env)
    t.check("a run live: the busiest GPU, and both's memory", "GPU 60% 40/80 GB" in got[-1], True)


FAKE_NSYS = r"""#!/bin/sh
# nsys: `profile ... -o OUT sh -c ...` runs the program and writes a report, with
# words of its own; `stats` prints cuda_gpu_trace's CSV of it.
echo "$*" | head -n 1 >>"$FAKE_NSYS_LOG"
case "$1" in
profile)
    while [ "$1" != sh ]; do [ "$1" = -o ] && out=$2; shift; done
    echo "Collecting data... 777"
    "$@"
    echo "$BLOCK" >"$out.nsys-rep"
    echo "Generated: $out.nsys-rep" ;;
stats)
    for f in "$@"; do :; done
    b=$(cat "$f")
    echo "Start (ns),Duration (ns),CorrId,GrdX,GrdY,GrdZ,BlkX,BlkY,BlkZ,Reg/Trd,StcSMem,DymSMem,Bytes,Throughput,SrcMemKd,DstMemKd,Device,Ctx,GreenCtx,Strm,Name"
    echo "1,${b}000,5,64,1,1,$b,1,1,24,2048,0,,,,,NVIDIA H100 PCIe (0),1,,7,void tile<$b>(float *)" ;;
esac
"""


def test_a_kernel_tuning_sweep_on_nvidia(t):
    # The same sweep under nsys, where rocprofv3 is not there: NVIDIA's counts
    # in its own words, the program's output and exit status its own.
    p = t.path("proj")
    t.write("proj/.git/HEAD", "ref: refs/heads/main\n")
    t.write("proj/run.sh", 'echo "rate $1"; echo note >&2; [ "$1" != 256 ] || exit 3\n')
    t.write("bin/nsys", FAKE_NSYS, 0o755)
    t.init(INIT)
    env = {"PATH": t.path("bin") + os.pathsep + without(t, "rocprofv3", "nsys"), "FAKE_NSYS_LOG": t.path("nsys.log"), "ROCM_PATH": t.path("norocm")}
    got = t.once("workdir:%s;command:Sweep a GPU kernel over parameters\u2026;text:BLOCK=64..256*2 : sh run.sh {BLOCK};key:Return;text:(%%d+);key:Return;sweepwait;gpukitdump:sweep;settle;frame" % p, env=env)
    done = [l for l in got if l.startswith("done ")]
    csv = open(done[0].split(" ", 2)[2]).read().splitlines()
    t.check("its columns", csv[0], "BLOCK,seconds,metric,kernel,dispatches,gpu_ms,registers,shared,block,status")
    t.check("each point: the program's number (not nsys's), its kernel, its own exit status", [l.split(",")[2:] for l in csv[1:]],
            [["64", "void tile<64>(float *)", "1", "0.0640", "24", "2048", "64", "0"],
             ["128", "void tile<128>(float *)", "1", "0.1280", "24", "2048", "128", "0"],
             ["256", "void tile<256>(float *)", "1", "0.2560", "24", "2048", "256", "3"]])
    t.check("each run recorded, then its kernels asked for", [l.split()[0] for l in open(t.path("nsys.log")).read().splitlines()], ["profile", "stats"] * 3)
    env["PATH"] = without(t, "rocprofv3", "nsys")
    if any(glob.glob(g) for g in ("/usr/local/cuda/bin/nsys", "/opt/nvidia/nsight-systems*/*/bin/nsys")):
        return
    got = t.once("workdir:%s;command:Sweep a GPU kernel over parameters\u2026;text:BLOCK=64 : sh run.sh {BLOCK};key:Return;key:Return;sweepwait;gpukitdump:sweep;settle;frame" % p, env=env)
    csv = open([l for l in got if l.startswith("done ")][0].split(" ", 2)[2]).read().splitlines()
    t.check("neither tool there: not run", csv[1].split(",")[-1], "127")


def test_the_gpu_machines_report(t):
    # "Show the GPU machine's report": ROCm's version, the GPU agents
    # (rocminfo's gfx names, counted), amd-smi's version, then its static
    # report, bad pages and ECC counts, and the driver's lines in the
    # kernel's log, in a tab.
    t.write("rocm/.info/version", "7.14.0-25\n")
    t.write("rocm/bin/hipcc", "", 0o755)
    t.write("bin/rocminfo", "#!/bin/sh\necho '  Name:                    AMD EPYC 9474F'\necho '  Name:                    gfx942'\necho '  Name:                    gfx942'\n", mode=0o755)
    t.write("bin/amd-smi", '#!/bin/sh\ncase "$1" in version) echo "AMDSMI Tool: 27.1.0+abc | AMDSMI Library version: 26.1.0 | ROCm version: 7.14.0";; '
            'static) printf "GPU: 0\\n    ASIC:\\n        MARKET_NAME: AMD Instinct MI300X VF\\n";; bad-pages) echo "GPU: 0";; metric) printf "GPU: 0\\n    ECC:\\n        TOTAL_CORRECTABLE_COUNT: 0\\n";; esac\n', mode=0o755)
    t.init(INIT)
    got = t.once("command:Show the GPU machine's report;settle;frame;docdump:14", env={"PATH": t.path("bin") + os.pathsep + t.env["PATH"], "ROCM_PATH": t.path("rocm")})
    i = next(k for k, l in enumerate(got) if l.startswith("GPU report: "))
    t.check("ROCm, the agents counted, amd-smi's version, then its reports", got[i + 1:i + 15], [
        "> |GPU machine: " + got[i + 1].split("GPU machine: ", 1)[-1],
        "  ROCm      7.14.0-25  \u00b7 " + t.path("rocm"),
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
    # No ROCM_PATH and no "rocm" among the installs: the newest of them.
    for v in ("7.2.0", "10.0.0", "9.1.0"):
        t.write("opt/rocm-%s/bin/hipcc" % v, "", 0o755)
    env = {"PATH": t.path("bin") + os.pathsep + t.env["PATH"], "ROCM_PATH": None, "BLIT_ROCM_OPT": t.path("opt")}
    got = t.once("command:Show the GPU machine's report;settle;frame;docdump:2", env=env)
    t.check("the newest install, by its number", [l for l in got if l.startswith("  ROCm ")], ["  ROCm      10.0.0  \u00b7 " + t.path("opt/rocm-10.0.0")])
    # One pinned for the project is the project's, in the report as in its builds.
    p = t.path("proj")
    t.write("proj/.git/HEAD", "ref: refs/heads/main\n")
    got = t.once("workdir:%s;command:Choose the project's ROCm\u2026;luawait;settle;frame;text:7.2;key:Return;gpukitdump:choices;command:Show the GPU machine's report;settle;frame;docdump:2" % p, env=env)
    t.check("the one the project is given", [l for l in got if l.startswith("  ROCm ")], ["  ROCm      7.2.0  \u00b7 " + t.path("opt/rocm-7.2.0")])


def test_the_projects_rocm_and_architectures(t):
    # ROCm's installs under /opt (here the test's), one pinned for the
    # project: its variables over the project's environment (what its
    # builds, runs, debugger and clangd have); the GPU architectures to
    # build for, given CMake's configure and other builds' variables.
    b = tool(t)
    t.write("out.txt", "blit-rocm\t/opt/rocm\t6.2.0-62000\t/opt/rocm-6.2.0\nblit-rocm\t/opt/rocm-7.0.1\t\t/opt/rocm-7.0.1\nnot ours\n")
    t.check("the installs script's lines read: a version from .info, else the folder's name", run_tool(b, "installs", t.path("out.txt")),
            "/opt/rocm | 6.2.0-62000 | /opt/rocm-6.2.0\n/opt/rocm-7.0.1 | 7.0.1 | /opt/rocm-7.0.1\n")
    # ROCm 10's /opt/rocm: links into its core-10.1, which has the version, and beside it others of its parts.
    t.write("ten/rocm/core-10.1/bin/hipcc", "", 0o755)
    t.write("ten/rocm/core-10.1/.info/version", "10.1.0\n")
    os.symlink("core-10.1/bin", t.path("ten/rocm/bin"))
    t.write("proj/.git/HEAD", "ref: refs/heads/main\n")
    t.init(INIT)
    got = t.once("workdir:%s;command:Choose the project's ROCm…;luawait;settle;frame;finddump" % t.path("proj"), env={"BLIT_ROCM_OPT": t.path("ten"), "ROCM_PATH": None})
    t.check("ROCm 10's: its version, and which it is", got[-1].split(" : ")[-1], ">None pinned: whatever the PATH and ROCM_PATH find  (chosen) ROCm 10.1.0  · %s/rocm → %s/rocm/core-10.1 ROCm 10.1.0  · %s/rocm/core-10.1" % ((t.path("ten"),) * 3))
    opt = t.path("opt")
    t.write("opt/rocm-6.2.0/bin/hipcc", "", 0o755)
    t.write("opt/rocm-6.2.0/.info/version", "6.2.0-62000\n")
    t.write("opt/rocm-7.0.1/bin/hipcc", "", 0o755)
    p = t.path("proj")
    t.write("proj/.git/HEAD", "ref: refs/heads/main\n")
    t.write("proj/Makefile", "show:\n\t@echo \"rocm=$$ROCM_PATH hip=$$HIP_PATH path=$$PATH archs=$$HIPARCHS flags=$$HIPCC_COMPILE_FLAGS_APPEND gpus=$$ROCR_VISIBLE_DEVICES/$$HIP_VISIBLE_DEVICES\"\n")
    t.init(INIT)
    env = {"BLIT_ROCM_OPT": opt, "ROCM_PATH": None}
    got = t.once("workdir:%s;command:Choose the project's ROCm…;luawait;settle;frame;finddump" % p, env=env)
    t.check("each install, its version, none pinned first", got[-1].split(" : ")[-1],
            ">None pinned: whatever the PATH and ROCM_PATH find  (chosen) ROCm 6.2.0-62000  · %s/rocm-6.2.0 ROCm 7.0.1  · %s/rocm-7.0.1" % (opt, opt))
    r = "%s/rocm-6.2.0" % opt
    got = t.once("workdir:%s;command:Choose the project's ROCm…;luawait;settle;frame;key:Down;key:Return;gpukitdump:choices;"
                 "command:Choose the GPU architectures to build for…;luawait;settle;frame;text:Several;key:Return;text:gfx90a, gfx942;key:Return;gpukitdump:choices;"
                 "buildrun:make show;buildwait;builddump:text" % p, env=env)
    t.check("pinned, said", [l for l in got if l.startswith("blit: ROCm: ")], ["blit: ROCm: %s for the project's builds, runs, debugger and clangd (ROCM_PATH, HIP_PATH, HIPCXX, CMAKE_PREFIX_PATH, PATH)" % r])
    t.check("the architectures, kept with it", [l for l in got if l.startswith("rocm ")][-1], "rocm %s | archs gfx90a;gfx942 | gpus  | pass " % r)
    out = next(l for l in got if "rocm=" in l).strip("|").split("|")[0]
    t.check("a task's run has them: ROCm's folders first on the PATH", out.split(" path=")[0], "rocm=%s hip=%s" % (r, r))
    t.check("its bin and llvm/bin first", out.split(" path=")[1].startswith("%s/bin:%s/llvm/bin:" % (r, r)), True)
    t.check("the architectures for builds that are not CMake's configure", out.split(" archs=")[1], "gfx90a;gfx942 flags=--offload-arch=gfx90a --offload-arch=gfx942 gpus=/")
    # A CMake project's configure is given them as CMake's own variables.
    if not shutil.which("cmake"):
        return t.skip("no cmake")
    t.write("cm/.git/HEAD", "ref: refs/heads/main\n")
    t.write("cm/CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\nproject(p LANGUAGES NONE)\n")
    cm = t.path("cm")
    got = t.once("workdir:%s;command:Choose the GPU architectures to build for…;luawait;settle;frame;text:Several;key:Return;text:gfx942;key:Return;buildsettle;buildrun:Configure;buildwait;builddump:text" % cm, env=env)
    t.check("CMake given -DCMAKE_HIP_ARCHITECTURES and -DGPU_TARGETS (this one not using them, says so)", "not used by the project:|    CMAKE_HIP_ARCHITECTURES|    GPU_TARGETS" in got[-1], True)


def test_the_gpus_the_runs_see(t):
    # Enter on a GPU in the Machine tab: the project's runs see it alone
    # (ROCR_VISIBLE_DEVICES, and HIP's and CUDA's numbers after it).
    t.write("bin/amd-smi", '#!/bin/sh\ncase "$1" in metric) cat "%s";; process) cat "%s";; esac\n' % (fixture(t, "metric.json"), fixture(t, "process.json")), mode=0o755)
    p = t.path("proj")
    t.write("proj/.git/HEAD", "ref: refs/heads/main\n")
    t.write("proj/Makefile", "show:\n\t@echo \"gpus=$$ROCR_VISIBLE_DEVICES/$$HIP_VISIBLE_DEVICES/$$CUDA_VISIBLE_DEVICES\"\n")
    t.init(INIT)
    env = {"PATH": t.path("bin") + os.pathsep + t.env["PATH"]}
    got = t.once("workdir:%s;command:Show the machine;machinewait:2;frame;machinedump:gpuline:1;key:Return;gpukitdump:choices;machinedump:gpu;buildrun:make show;buildwait;builddump:text" % p, env=env)
    t.check("said", [l for l in got if l.startswith("blit: The runs see")], ["blit: The runs see GPU 1 alone (ROCR_VISIBLE_DEVICES=1): Run, Debug, Profile, the tests and terminals"])
    t.check("kept for the project", [l for l in got if l.startswith("rocm ")], ["rocm  | archs  | gpus 1 | pass "])
    t.check("the Machine tab says so", [l for l in got if l.startswith("GPUs")][0].split(" | ")[0], "GPUs  · amd-smi  · the project's runs see GPU 1 (Enter on it again: all)")
    t.check("a run sees it alone, numbered 0 by HIP", next(l for l in got if "gpus=" in l).strip("|").split("|")[0], "gpus=1/0/0")
    got = t.once("workdir:%s;command:Show the machine;machinewait:2;frame;machinedump:gpuline:1;key:Return;gpukitdump:choices" % p, env=env)
    t.check("Enter again: every GPU", got[-1], "rocm  | archs  | gpus  | pass ")


def test_hipify_shown_first(t):
    # hipify's port (a stand-in hipify-perl) as a diff, a applying it; the
    # CUDA-isms it leaves (a warp of 32) problems.
    t.write("bin/hipify-perl", "#!/bin/sh\nsed 's/cudaMalloc/hipMalloc/g; s/cuda_runtime.h/hip\\/hip_runtime.h/' \"$1\"\n", 0o755)
    p = t.path("port")
    t.write("port/.git/HEAD", "ref: refs/heads/main\n")
    t.write("port/k.cu", "#include <cuda_runtime.h>\n__global__ void k(float* a) {\n  float v = __shfl_down_sync(0xffffffff, a[0], 1, 32);\n  a[threadIdx.x] = v;\n}\nint main() { float* a; cudaMalloc(&a, 4); }\n")
    t.init(INIT)
    env = {"PATH": t.path("bin") + os.pathsep + t.env["PATH"]}
    # (hipify runs as a program of the scripts' own, which settle does not wait for: luawait does)
    script = "workdir:%s;open:%s;command:Port the file from CUDA (hipify, shown first);settle;luawait;frame" % (p, t.path("port/k.cu"))
    got = t.once(script + ";docdump:12", env=env)
    t.check("the port as a diff against the file, what is left said", next(l for l in got if "hipify's port" in l).split("  \u00b7 ")[:2], ["  hipify's port of k.cu", "a: apply it to the file \u00b7 w: write it beside it as .hip"])
    t.check("CUDA's names made HIP's", [l.strip() for l in got if l.strip().startswith("+")], ["+#include <hip/hip_runtime.h>", "+int main() { float* a; hipMalloc(&a, 4); }"])
    t.check("the file not changed yet", open(t.path("port/k.cu")).read().startswith("#include <cuda_runtime.h>"), True)
    got = t.once(script + ";key:a;problemswait:warp;frame;docdump:1;problemsdump", env=env)
    t.check("a: applied to the file's text (not saved)", [l for l in got if "hip_runtime" in l][:1], ["> |#include <hip/hip_runtime.h>"])
    changed = t.once(script + ";key:ctrl+Tab;vim:gg;vim:O// mine<Esc>;key:ctrl+Tab;key:a;frame;tabsdump;docdump:1", env=env)
    t.check("the file changed since: not applied over it", [l for l in changed if "hipify ported" in l], ["blit: k.cu has changed since hipify ported it: port it again to apply that"])
    t.check("what it leaves: problems", "W 3:" in got[-1] and "__shfl_down_sync with a width of 32" in got[-1] and "a mask of 32 lanes" in got[-1], True)
    t.write("port/ok.hip", "__global__ void k(float* a) { a[threadIdx.x % warpSize] = 1; }\n")
    got = t.once("workdir:%s;open:%s;command:Look for CUDA's assumptions in the file (porting lint)" % (p, t.path("port/ok.hip")), env=env)
    t.check("none: said", got[-1], "blit: No CUDA-isms in ok.hip: no warp of 32 assumed")
    # (Not where ROCm is installed: blit looks in /opt/rocm/bin too, and finds its hipify there.)
    if not any(os.path.exists("/opt/rocm/bin/" + h) for h in ("hipify-perl", "hipify-clang")):
        got = t.once("workdir:%s;open:%s;command:Port the file from CUDA (hipify, shown first);settle;luawait" % (p, t.path("port/ok.hip")), env={"PATH": "/usr/bin:/bin"})
        t.check("no hipify: said", [l for l in got if "hipify" in l][-1].startswith("blit: hipify-perl is not installed"), True)


def test_a_parameter_sweep(t):
    # A command over a grid of variables, each run's time and a number read
    # from its output, then the table as CSV, opened.
    b = tool(t)
    t.check("the grid: a range doubling, values listed", run_tool(b, "sweep", "BLOCK=64..256*2 N=1,2 : ./bench -b {BLOCK} -n {N}"),
            "64,1 | ./bench -b 64 -n 1\n64,2 | ./bench -b 64 -n 2\n128,1 | ./bench -b 128 -n 1\n128,2 | ./bench -b 128 -n 2\n256,1 | ./bench -b 256 -n 1\n256,2 | ./bench -b 256 -n 2\n")
    t.check("no command: said", run_tool(b, "sweep", "N=1,2"), "no: No command: the parameters, then \" : \", then the command (BLOCK=64,128 N=1000,10000 : ./bench -n {N})\n")
    lines = lambda *a: run_tool(b, "sweep", *a).splitlines()
    got = lines("N=1..5000 : x {N}")
    t.check("a long range: all of it", [len(got), got[-1]], [5000, "5000 | x 5000"])
    t.check("the most, and one more", [len(lines("N=1..10000 : x")), lines("N=1..10001 : x")], [10000, ["no: N has more than 10,000 values: a sweep has at most 10,000 points"]])
    t.check("points past counting", lines(" ".join("%s=1..2048" % c for c in "ABCDEF") + " : x"), ["no: More than 10,000 points: a sweep has at most that many"])
    t.check("a value that is its own name in braces", lines("N={N},2 : echo {N}{N}"), ["{N} | echo {N}{N}", "2 | echo 22"])
    t.write("said.txt", "9$ a run\n87%\n50% done\n")
    t.check("a pattern that ends in a percent at the end, one in a dollar", [lines("N=1 : x", t.path("said.txt"), pat)[-1] for pat in ("%d+%%$", "%d+%$")], ["metric: 87%", "metric: 9$"])
    p = t.path("proj")
    t.write("proj/.git/HEAD", "ref: refs/heads/main\n")
    t.init(INIT)
    # Where its table can't be kept: said, and it is over all the same.
    t.write("proj/.blit/sweeps", "a file, not a folder\n")
    got = t.once("workdir:%s;command:Sweep a command over parameters…;text:N=1,2 : echo {N};key:Return;key:Return;sweepwait;gpukitdump:sweep;settle;frame;docdump:4" % p)
    t.check("a sweep whose table can't be written: over, and why said", got[:4],
            ["blit: The sweep's table could not be written: Not a directory", "done 2 ", "Sweep", "> |Sweep: echo {N}  \u00b7 2 of 2 points"])
    os.remove(t.path("proj/.blit/sweeps"))
    got = t.once("workdir:%s;command:Sweep a command over parameters…;text:N=1,2,3 M=x : echo \"rate {N}$N $M\";key:Return;text:rate (%%d+);key:Return;sweepwait;gpukitdump:sweep;settle;frame;tabsdump" % p)
    done = [l for l in got if l.startswith("done ")]
    t.check("each point run", done[:1] and done[0].split(" ")[:2], ["done", "3"])
    csv = open(done[0].split(" ", 2)[2]).read().splitlines()
    t.check("its table: the parameters, the time, the number read, the status", [l.split(",")[0:2] + l.split(",")[3:] for l in csv], [["N", "M", "metric", "status"], ["1", "x", "11", "0"], ["2", "x", "22", "0"], ["3", "x", "33", "0"]])
    t.check("kept in .blit/sweeps and opened", done[0].split(" ", 2)[2].startswith(p + "/.blit/sweeps/sweep-") and "Sweep" in got[-1], True)


PNR = """#!/bin/sh
# A stand-in for nextpnr: its utilisation and Fmax for width $1.
case "$1" in 1) lc=100; f=150 ;; 2) lc=200; f=140 ;; 3) lc=150; f=200 ;; *) lc=300; f=180 ;; esac
printf 'Info: Device utilisation:\\n'
printf 'Info: \\t         ICESTORM_LC:     %d/   1280     8%%\\n' $lc
printf 'Info: \\t        ICESTORM_RAM:       0/     16     0%%\\n'
printf '\\n'
printf "Info: Max frequency for clock 'clk': %d.00 MHz (PASS at 12.00 MHz)\\n" $f
"""


def test_a_sweep_of_fpga_builds(t):
    # A sweep whose runs print nextpnr's utilisation and Fmax: their
    # trade-offs, the front (W=1: fewest LUTs; W=3: fastest) marked, each
    # point's results written, the table plotted as a scatter.
    p = t.path("proj")
    t.write("proj/.git/HEAD", "ref: refs/heads/main\n")
    t.write("proj/pnr.sh", PNR, mode=0o755)
    t.init(INIT)
    got = t.once("workdir:%s;command:Sweep a command over parameters\u2026;text:W=1..4 : ./pnr.sh {W};key:Return;text:;key:Return;sweepwait;settle;frame;paretodump;tabsdump" % p)
    t.check("said, and the front: W=1 and W=3", got[:2], ["blit: Sweep: 4 FPGA builds, 2 on the front; the trade-offs in pareto.md", "pareto: kinds: LUT BRAM | timing: Fmax (MHz) | front: 1 3"])
    t.check("the report, then the table, opened", got[-1].split(" | ")[-2:], ["pareto.md", "pareto.csv"])
    found = glob.glob(p + "/.blit/sweeps/sweep-*/pareto.csv")
    t.check("the table: each point's use and Fmax, the front's Fmax a column of its own",
            open(found[0]).read().splitlines() if found else [],
            ["W,LUT,BRAM,Fmax (MHz),front: Fmax (MHz),front", "1,100,0,150,150,1", "2,200,0,140,,0", "3,150,0,200,200,1", "4,300,0,180,,0"])
    md = open(glob.glob(p + "/.blit/sweeps/sweep-*/pareto.md")[0]).read()
    rows = [re.sub(r"\]\([^)]*/(point-\d\.md)\)", r"](\1)", l) for l in md.splitlines() if l.startswith("| ") and "W" not in l]
    t.check("the report: the front first, each point's results linked",
            rows,
            ["| \u2605 | 1 | 100 | 0 | 150 | [results](point-1.md) |", "| \u2605 | 3 | 150 | 0 | 200 | [results](point-3.md) |",
             "|  | 2 | 200 | 0 | 140 | [results](point-2.md) |", "|  | 4 | 300 | 0 | 180 | [results](point-4.md) |"])
    t.check("a point's results written", "150" in open(glob.glob(p + "/.blit/sweeps/sweep-*/point-1.md")[0]).read(), True)


def test_a_value_in_each_lane(t):
    # "Show a value in each GPU lane…"'s grid: a lane a line, the values
    # that differ from most lanes' marked, the lanes not active with none.
    b = tool(t)
    t.write("lanes.txt", "0 A [0,0,0] $1 = 5|$2 = 1.5\n1 A [1,0,0] $3 = 5|$4 = 2.5\n2 I [2,0,0] \n3 A [3,0,0] $5 = 7|$6 = 1.5\n")
    t.check("gdb's $N = taken off; the odd ones out marked (<>); an inactive lane's -", run_tool(b, "lanegrid", "i; x[(i; j)]", t.path("lanes.txt")),
            "lane  work-item  i     x[(i; j)]\n0     [0,0,0]    5     1.5\n1     [1,0,0]    5     2.5 <2.5>\n2     [2,0,0]    -     -\n3     [3,0,0]    7     1.5 <7>\n")


FAKE_ROCPROFV3 = r"""#!/bin/sh
# rocprofv3 --kernel-trace --output-format csv -d DIR -o NAME -- CMD...: the
# command run, and a kernel_trace.csv written as ROCm 7's rocprofv3 writes
# it: one kernel, its VGPRs half the work-group's size ($BLOCK).
d=. o=run
echo "$*" >> "${FAKE_RP_LOG:-/dev/null}"
while [ $# -gt 0 ]; do
  case $1 in -d) d=$2; shift 2 ;; -o) o=$2; shift 2 ;; --) shift; break ;; *) shift ;; esac
done
"$@"; s=$?
mkdir -p "$d"
{
  echo '"Kind","Agent_Id","Queue_Id","Stream_Id","Thread_Id","Dispatch_Id","Kernel_Id","Kernel_Name","Correlation_Id","Start_Timestamp","End_Timestamp","LDS_Block_Size","Scratch_Size","VGPR_Count","Accum_VGPR_Count","SGPR_Count","Workgroup_Size_X","Workgroup_Size_Y","Workgroup_Size_Z","Grid_Size_X","Grid_Size_Y","Grid_Size_Z"'
  echo "\"KERNEL_DISPATCH\",\"Agent 2\",\"1\",\"0\",\"7\",\"1\",\"3\",\"void tile<$BLOCK>(float*)\",\"1\",\"1000\",\"$((1000 + BLOCK * 1000))\",\"0\",\"0\",\"$((BLOCK / 2))\",\"0\",\"24\",\"$BLOCK\",\"1\",\"1\",\"65536\",\"1\",\"1\""
} > "$d/${o}_kernel_trace.csv"
exit $s
"""


def test_a_kernel_tuning_sweep(t):
    # A sweep whose runs have their kernels traced (rocprofv3, a stand-in
    # here): each point's busiest kernel, its GPU time, registers, LDS,
    # work-group and occupancy (gfx942's) beside the time, in the tab and
    # in the CSV.
    p = t.path("proj")
    t.write("proj/.git/HEAD", "ref: refs/heads/main\n")
    t.write("bin/rocprofv3", FAKE_ROCPROFV3, 0o755)
    t.init(INIT + 'blit.opt.gpu.arch = "gfx942"\n')
    env = {"PATH": t.path("bin") + ":" + os.environ["PATH"], "FAKE_RP_LOG": t.path("rp.log")}
    got = t.once("workdir:%s;command:Sweep a GPU kernel over parameters…;text:BLOCK=64..256*2 : echo ran {BLOCK};key:Return;key:Return;sweepwait;gpukitdump:sweep;settle;frame;tabsdump" % p, env=env)
    done = [l for l in got if l.startswith("done ")]
    t.check("each point run", done[:1] and done[0].split(" ")[:2], ["done", "3"])
    t.check("each run under rocprofv3", open(t.path("rp.log")).read().count("--kernel-trace --output-format csv"), 3)
    csv = open(done[0].split(" ", 2)[2]).read().splitlines()
    t.check("its columns", csv[0], "BLOCK,seconds,kernel,dispatches,gpu_ms,vgprs,agprs,sgprs,lds,scratch,workgroup,occupancy,status")
    rows = [l.split(",") for l in csv[1:]]
    t.check("each point's kernel: GPU ms, VGPRs, work-group, occupancy", [[r[0], r[2], r[4], r[5], r[10], r[11], r[12]] for r in rows],
            [["64", "void tile<64>(float*)", "0.0640", "32", "64", "8 waves/SIMD (full)", "0"],
             ["128", "void tile<128>(float*)", "0.1280", "64", "128", "8 waves/SIMD (VGPRs)", "0"],
             ["256", "void tile<256>(float*)", "0.2560", "128", "256", "4 waves/SIMD (VGPRs)", "0"]])


def test_a_memory_access_worked_out(t):
    # "Work out a GPU memory access\u2026": the access at the cursor, its array's
    # type and memory, the names in its index followed; what it costs, and
    # what the code does not say asked for.
    code = ("#define N 32\n"
            "__global__ void transpose(const float* in, float* out, int pitch) {\n"
            "    __shared__ float tile[N][N];\n"
            "    const int row = threadIdx.y, col = threadIdx.x;\n"
            "    tile[row][col] = in[row * pitch + col];\n"
            "    __syncthreads();\n"
            "    out[row * N + col] = tile[col][row];\n"
            "}\n")
    t.write("proj/transpose.cu", code)
    ask = "workdir:%s;frame;command:Go to line\u2026;findwait;text:%%d:%%d;key:Return;frame;command:Work out a GPU memory access\u2026;frame;" % t.path("proj")
    # (Read down its columns; a row's 32 threads are a warp's.)
    out = t.once(ask % (7, 32) + "key:End;text: block=32,32;key:Return;frame;tabsdump;docdump:60", t.path("proj/transpose.cu"))
    page = "\n".join(out)
    t.check("the access, from the code", "Shared memory \u00b7 float[x * 32 + y] \u00b7 read \u00b7 NVIDIA" in page or page, True)
    t.check("its conflicts", "Bank conflicts: 992 passes more than the 32 needed in the block's 32 warps, 31 in each." in page or page, True)
    t.check("what would cost less", "one element of padding after every 32 (i + i / 32): no conflicts" in page or page, True)
    # What the code does not say is asked for.
    out = t.once(ask % (5, 26) + "key:Return;frame;finddump;key:End;key:Backspace;text:1024;key:Return;frame;docdump:60", t.path("proj/transpose.cu"))
    t.check("a name with no value: asked for again", any("read pitch=?]" in l for l in out) or out, True)
    t.check("then worked out: a row is a warp's, lines whole", any("Global memory \u00b7 float[y * pitch + x] \u00b7 read \u00b7 NVIDIA" in l for l in out) or out, True)
    # HIP code is for an AMD GPU: the machine's own, as ROCm names it (a card before a processor's graphics).
    t.write("proj/tiles.hip", "__global__ void f(const float* in, float* out) {\n    __shared__ float tile[256];\n    out[threadIdx.x] = tile[threadIdx.x * 32];\n}\n")
    env = {"PATH": t.path("bin") + os.pathsep + t.env.get("PATH", os.environ["PATH"])}
    hip = (ask % (3, 28)).replace("access\u2026;", "access\u2026;luawait;") + "finddump;"
    t.write("bin/rocminfo", "#!/bin/sh\nprintf '*******\\nAgent 1\\n*******\\n  Name:  gfx1036\\n  Device Type:  GPU\\n*******\\nAgent 2\\n*******\\n  Name:  gfx1100\\n  Device Type:  GPU\\n'\n", mode=0o755)
    out = t.once(hip, t.path("proj/tiles.hip"), env=env)
    t.check("a HIP file: on this machine's GPU", any("gfx1100 shared float[x * 32]" in l for l in out) or out, True)
    # And asked for where ROCm names none.
    for tool in ("rocminfo", "amdgpu-arch"):
        t.write("bin/" + tool, "#!/bin/sh\nexit 1\n", mode=0o755)
    out = t.once(hip + "text:RDNA;frame;key:Return;frame;finddump", t.path("proj/tiles.hip"), env=env)
    t.check("no GPU here: which one is asked", [w for w in ("AMD CDNA 1 to 3", "AMD CDNA 4", "AMD CDNA 5", "AMD RDNA", "NVIDIA") if any(w in l for l in out)], ["AMD CDNA 1 to 3", "AMD CDNA 4", "AMD CDNA 5", "AMD RDNA"])
    t.check("and that one's access", any("rdna shared float[x * 32]" in l for l in out) or out, True)


def test_two_arrays_compared(t):
    # A result against a reference (.npy and .csv), with numpy's tolerance:
    # how many differ, the largest and where, the worst listed; for two
    # dimensions, the difference as a picture too.
    import struct
    p = t.path("proj")
    t.write("proj/.git/HEAD", "ref: refs/heads/main\n")

    def npy(path, shape, vals):
        h = "{'descr': '<f4', 'fortran_order': False, 'shape': (%s), }" % ("%d," % shape[0] if len(shape) == 1 else ", ".join(str(n) for n in shape))
        h += " " * ((64 - (10 + len(h) + 1) % 64) % 64) + "\n"
        with open(t.path(path), "wb") as f:
            f.write(b"\x93NUMPY\x01\x00" + struct.pack("<H", len(h)) + h.encode() + struct.pack("<%df" % len(vals), *vals))

    ref = [float(i) for i in range(12)]
    got = list(ref)
    got[5] += 0.5
    got[9] += 1e-7
    npy("proj/gpu.npy", (12,), got)
    npy("proj/gpu2.npy", (3, 4), got)
    t.write("proj/cpu.txt", "\n".join(str(v) for v in ref) + "\n")
    t.write("proj/cpu.csv", "\n".join(",".join(str(v) for v in ref[r * 4:r * 4 + 4]) for r in range(3)) + "\n")
    t.init(INIT)
    ask = "workdir:%s;command:Compare two arrays…;key:ctrl+U;text:%s;key:Return;key:ctrl+U;text:%s;key:Return;key:ctrl+U;key:Return;settle;frame;"
    out = t.once(ask % (p, t.path("proj/gpu.npy"), t.path("proj/cpu.txt")) + "vim:gg;docdump:60")
    text = "\n".join(out)
    t.check("said: one of twelve differs", "1 of 12 values differ" in text, True)
    t.check("the largest, at its index, with both values", any("0.5" in l and "[5]" in l and "5.5" in l for l in out), True)
    out = t.once(ask % (p, t.path("proj/gpu2.npy"), t.path("proj/cpu.csv")) + "tabsdump")
    t.check("two dimensions: the difference as a picture, opened", any("Compare: gpu2.npy" in l and "gpu2.npy-against-cpu.csv.npy" in l for l in out), True)


def omniprobe_json(src):
    """Omniprobe's memory analysis (-t json), as it wrote it on an MI300X
    (gfx942) for three kernels: one coalesced, one strided (each lane 32
    ints from the next), one whose LDS accesses all land on one bank."""
    import json

    def glob_(line, col, kind, isa, needed, used):
        return {"source_file": src, "line": line, "column": col, "memory_space": "global", "access_type": kind, "execution_count": 1024, "ir_bytes": 4, "isa_bytes": 4,
                "isa_instruction": isa, "cache_lines_needed": needed, "cache_lines_used": used, "excess_cache_lines": used - needed, "bank_conflicts": 0}

    def lds(line, col, kind, isa, conflicts):
        return {"source_file": src, "line": line, "column": col, "memory_space": "lds", "access_type": kind, "execution_count": 1024, "ir_bytes": 4, "isa_bytes": 4,
                "isa_instruction": isa, "excess_cache_lines": 0, "bank_conflicts": conflicts, "serialized_lanes": 0}

    meta = {"version": "1.0", "timestamp": "2026-12-09T02:48:11Z", "gpu_info": {"architecture": "gfx942", "cache_line_size": 128}}

    def dispatch(n, kernel, accesses):
        return {"kernel": kernel, "dispatch_id": n, "kernel_dispatch": 1, "accesses": accesses, "unanalyzed_flat_accesses": 0, "unattributed_accesses": 0, "merged_lds_accesses": 0, "metadata": meta}

    return json.dumps([
        dispatch(1, "coalesced(int*, int const*, unsigned long) [clone .kd]", [glob_(6, 14, "read", "global_load_dword", 2048, 2048), glob_(6, 12, "write", "global_store_dword", 2048, 2048)]),
        dispatch(2, "strided(int*, int const*, unsigned long) [clone .kd]", [glob_(11, 23, "read", "global_load_dword", 2048, 65536), glob_(11, 12, "write", "global_store_dword", 2048, 2048)]),
        dispatch(3, "lds_conflict(int*) [clone .kd]", [lds(17, 15, "write", "ds_write_b32", 63488), lds(20, 23, "read", "ds_read_b32", 63488)]),
    ], indent=2)


FAKE_OMNIPROBE = r"""#!/bin/sh
# omniprobe -i -a MemoryAnalysis -t json -o FILE -- PROGRAM...
while [ "$1" != "--" ]; do [ "$1" = -o ] && { shift; o=$1; }; shift; done
shift; "$@" || exit 3
cat "$(dirname "$0")/out.json" > "$o"
"""


def test_a_program_run_under_omniprobe(t):
    # "Check the GPU kernels' memory accesses (Omniprobe)…", with a stand-in
    # for Omniprobe: its report read as the run ends; none written said.
    t.init(INIT)
    P = t.path("proj")
    t.write("proj/mem.hip", "// three kernels\n")
    t.write("fakebin/omniprobe", FAKE_OMNIPROBE, mode=0o755)
    t.write("fakebin/out.json", omniprobe_json(P + "/mem.hip"))
    env = {"PATH": t.path("fakebin") + os.pathsep + t.env["PATH"]}
    run = "workdir:%s;panel;frame;command:Check the GPU kernels' memory accesses (Omniprobe)…;key:ctrl+U;text:%s;key:Return;buildwait;messagewait:%s;settle;problemsdump"
    out = t.once(run % (P, "/usr/bin/env true", "Omniprobe: 3"), size="1600x900", env=env)
    t.check("read as it ends", "blit: Omniprobe: 3 dispatches checked; 1 access not coalesced, 2 LDS accesses with bank conflicts" in out or out, True)
    t.check("in the Problems tab", "W 11:23 strided: this read is not coalesced" in out[-1] or out[-1], True)
    out = t.once(run % (P, "/usr/bin/env false", "Omniprobe wrote"), size="1600x900", env=env)
    t.check("no report", "blit: Omniprobe wrote no report (the run failed: see its output)" in out or out, True)


def test_omniprobe_memory_accesses(t):
    # "Open an Omniprobe report…": Omniprobe's JSON (as an MI300X wrote it)
    # read; the strided read and the LDS accesses as warnings at their lines
    # in the Problems tab, the coalesced kernel not; the report with each.
    # (Omniprobe itself runs only on an AMD GPU: tests/drive/realgpu.py has it.)
    t.init(INIT)
    P = t.path("proj")
    t.write("proj/mem.hip", "// three kernels\n")
    t.write("proj/out.json", omniprobe_json(P + "/mem.hip"))
    out = t.once("workdir:%s;panel;frame;command:Open an Omniprobe report of the GPU's memory accesses…;key:ctrl+U;text:%s;key:Return;messagewait:Omniprobe;mdwait;docdump:40;problemsdump" % (P, P + "/out.json"), size="1600x900")
    t.check("said", [l for l in out if l.startswith("blit: Omniprobe") and "(omniprobe)" not in l], ["blit: Omniprobe: 3 dispatches checked; 1 access not coalesced, 2 LDS accesses with bank conflicts"])
    body = [re.sub(r"\]\([^)]*\)", "]", l.strip("| >").rstrip()) for l in out]
    t.check("what it checked", [l for l in body if "instrumented" in l], ["3 kernel dispatches instrumented, 6 accesses analyzed on gfx942 (128-byte cache lines)."])
    t.check("the findings, the worst first", [l for l in body if l.startswith("[mem.hip")], [
        "[mem.hip:11:23] | strided | global read (global\\_load\\_dword) | 65,536 / 2,048 | — | 1,024",
        "[mem.hip:17:15] | lds\\_conflict | lds write (ds\\_write\\_b32) | — | 63,488 | 1,024",
        "[mem.hip:20:23] | lds\\_conflict | lds read (ds\\_read\\_b32) | — | 63,488 | 1,024",
    ])
    probs = out[-1]
    t.check("in the Problems tab, at their lines", [w in probs for w in (
        "W 11:23 strided: this read is not coalesced: it uses 65,536 cache lines where 2,048 would do (32×, 63,488 more)",
        "W 17:15 lds_conflict: this LDS write has 63,488 bank conflicts",
        "W 20:23 lds_conflict: this LDS read has 63,488 bank conflicts",
    )], [True, True, True])
    t.check("the coalesced kernel's lines not among them", " 6:" in probs, False)
    t.write("proj/none.json", "[]")
    out = t.once("workdir:%s;panel;frame;command:Open an Omniprobe report of the GPU's memory accesses…;key:ctrl+U;text:%s;key:Return;messagewait:Omniprobe;settle" % (P, P + "/none.json"))
    t.check("none instrumented: said how to build for it", [l for l in out if l.startswith("blit: Omniprobe") and "(omniprobe)" not in l], ["blit: Omniprobe instrumented no kernel: build the program with its pass plugin (libAMDGCNSubmitAddressMessages-rocm.so) and -g, and with ROCm 7 (it does not see the queues of ROCm 10's HIP)"])
    # One built without -g: what has no line is left out, and that is said.
    t.write("proj/nog.json", omniprobe_json("<unknown source file>").replace('"unattributed_accesses": 0', '"unattributed_accesses": 3072'))
    out = t.once("workdir:%s;panel;frame;command:Open an Omniprobe report of the GPU's memory accesses…;key:ctrl+U;text:%s;key:Return;messagewait:Omniprobe;settle;problemsdump" % (P, P + "/nog.json"), size="1600x900")
    t.check("no lines: said how to have them", [l for l in out if l.startswith("blit: Omniprobe") and "(omniprobe)" not in l],
            ["blit: Omniprobe: 3 dispatches checked; 1 access not coalesced, 2 LDS accesses with bank conflicts. Some of the program's accesses have no line and are left out: build it with -g"])
    t.check("and those findings under no file, not one of that name", ["no file | " in out[-1], "unknown source" in out[-1]], [True, False])
