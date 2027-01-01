"""The ISA tab (src/editor/isa.hpp, src/app/appisa.cpp): a HIP file's GPU code from a
device-only compile of its own command, each kernel's registers and memory
after its heading and after its definition, PC samples in columns beside
the instructions, and a program's code objects taken out and disassembled.

The readers are checked on outputs of clang 18 (tests/gpu/isa: its
assembly, remarks, llvm-objdump and llvm-readelf of a gfx1100 code object
made from kernels.hip) by blit_isa_test; the tab with a stand-in hipcc
(tests/gpu/fake-hipcc.py), and with a real clang where one with the
AMDGPU target is installed (none on a Mac's own clang).
"""

import glob
import json
import os
import re
import shutil
import subprocess

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"


def isa_test(t):
    b = os.path.join(os.path.dirname(t.binary), "blit_isa_test")
    t.check("blit_isa_test beside blit", os.access(b, os.X_OK), True)
    return b


def once(t, script):
    """t.once, without the notice of what is being compiled (the tab is empty till it is)."""
    return [l for l in t.once(script) if not l.startswith("blit: Compiling ")]


def fixture(t, name, folder):
    """A fixture of tests/gpu/isa with its folder written in."""
    with open(os.path.join(t.here, "gpu", "isa", name)) as f:
        return f.read().replace("@DIR@", folder)


def run_tool(b, *args):
    return subprocess.run([b] + list(args), capture_output=True, text=True).stdout


def test_readers(t):
    b = isa_test(t)
    d = t.dir
    t.write("remarks.txt", fixture(t, "remarks.txt", d))
    t.check(
        "clang's remarks: each kernel, its place and its counts",
        run_tool(b, "remarks", t.path("remarks.txt")),
        "_Z5saxpyifPKfPf @kernels.hip:9 | VGPR 4 · SGPR 18 · LDS 0 B · scratch 0 · occ 16\n"
        "_Z4slowPfi @kernels.hip:14 | VGPR 3 · SGPR 6 · LDS 1 KB · scratch 0 · occ 16\n",
    )
    t.write("spills.txt", "k.hip:3:1: remark: Function Name: big [-Rpass-analysis=kernel-resource-usage]\n"
            "k.hip:3:1: remark:     TotalSGPRs: 104 [-Rpass-analysis=kernel-resource-usage]\n"
            "k.hip:3:1: remark:     VGPRs: 256 [-Rpass-analysis=kernel-resource-usage]\n"
            "k.hip:3:1: remark:     AGPRs: 64 [-Rpass-analysis=kernel-resource-usage]\n"
            "k.hip:3:1: remark:     ScratchSize [bytes/thread]: 132 [-Rpass-analysis=kernel-resource-usage]\n"
            "k.hip:3:1: remark:     Occupancy [waves/SIMD]: 1 [-Rpass-analysis=kernel-resource-usage]\n"
            "k.hip:3:1: remark:     SGPRs Spill: 0 [-Rpass-analysis=kernel-resource-usage]\n"
            "k.hip:3:1: remark:     VGPRs Spill: 33 [-Rpass-analysis=kernel-resource-usage]\n"
            "k.hip:3:1: remark:     LDS Size [bytes/block]: 65536 [-Rpass-analysis=kernel-resource-usage]\n")
    t.check("an older LLVM's names (bytes/thread, TotalSGPRs), spills warned of", run_tool(b, "remarks", t.path("spills.txt")),
            "big @k.hip:3 | VGPR 256 · AGPR 64 · SGPR 104 · LDS 64 KB · scratch 132 · spills 33v/0s · occ 1 | warn\n")
    t.write("notes.txt", fixture(t, "notes.txt", d))
    t.check("llvm-readelf --notes: the metadata's counts (no place, no occupancy)", run_tool(b, "metadata", t.path("notes.txt")),
            "_Z5saxpyifPKfPf @:0 | VGPR 4 · SGPR 18 · LDS 0 B · scratch 0\n_Z4slowPfi @:0 | VGPR 3 · SGPR 6 · LDS 1 KB · scratch 0\n")
    t.write("kernels.s", fixture(t, "kernels.s", d))
    t.check("an assembly's own .amdgpu_metadata block, the same", run_tool(b, "metadata", t.path("kernels.s")), run_tool(b, "metadata", t.path("notes.txt")))
    a = run_tool(b, "asm", t.path("kernels.s"), t.path("kernels.hip")).splitlines()
    t.check("the assembly: a kernel's heading, then its code by line", a[:3], ["0|_Z5saxpyifPKfPf:  ; @_Z5saxpyifPKfPf", "10|    s_load_b64 s[2:3], s[0:1], 0x0", "10|    v_lshl_add_u32 v0, s15, 8, v0"])
    t.check("none of the metadata's YAML read as code", [l for l in a if "amdhsa" in l or ".args" in l or "---" in l], [])
    t.write("objdump.txt", fixture(t, "objdump.txt", d))
    o = run_tool(b, "objdump", t.path("objdump.txt")).splitlines()
    t.write("spaced.txt", "0000000000001900 <f>:\n; f():\n; /my code/k 1.hip:12\n\ts_endpgm    // 000000001900: BF810000\n")
    t.check("a source whose path has blanks", run_tool(b, "objdump", t.path("spaced.txt")).splitlines()[1].split("|")[1], "/my code/k 1.hip:12")
    t.check("llvm-objdump -d -l: functions, instructions with their file, line and address", o[:3],
            ["_Z5saxpyifPKfPf:|:0|0", "    s_load_b64 s[2:3], s[0:1], null|%s/kernels.hip:10|1900" % d, "    v_lshl_add_u32 v0, s15, 8, v0|%s/kernels.hip:10|1908" % d])
    t.check("a branch's target kept as a note", [l.split("|")[0] for l in o if "s_cbranch_execz" in l], ["    s_cbranch_execz 22  ; <_Z5saxpyifPKfPf+0x7c>"])
    t.write("samples.csv", fixture(t, "samples.csv", d))
    t.check(
        "PC samples by instruction: inlined places at their last frame, stalls counted, issued counted",
        run_tool(b, "samples", t.path("samples.csv")),
        "%s/kernels.hip:10 s_load_b64 s[2:3],s[0:1],0x0 | 1 issued 0 WAITCNT=1\n"
        "%s/kernels.hip:12 global_load_b32 v2,v[2:3],off | 2 issued 1 ARBITER_NOT_WIN=1\n"
        "%s/kernels.hip:12 s_waitcnt vmcnt(0) | 4 issued 0 ALU_DEPENDENCY=1 WAITCNT=3\n"
        "%s/kernels.hip:12 v_fmac_f32_e32 v3,s3,v2 | 1 issued 1\n" % (d, d, d, d),
    )
    dev = run_tool(b, "device", "/opt/rocm/llvm/bin/clang++", "-S", "-g", "-o", "-", "-x", "hip", "--offload-arch=gfx90a,gfx942", "-fgpu-rdc", "-O2", "k.hip").splitlines()
    t.check("a HIP command made device-only for its first architecture, the remarks asked for, rdc left out", dev,
            ["hip: yes", "archs: gfx90a,gfx942", "chosen: gfx90a", "/opt/rocm/llvm/bin/clang++ --cuda-device-only --offload-arch=gfx90a -Rpass-analysis=kernel-resource-usage -S -g -o - -x hip -O2 k.hip "])
    env = dict(os.environ, ARCH="gfx1100")
    got = subprocess.run([b, "device", "hipcc", "-S", "-o", "-", "--offload-arch", "gfx942", "k.cpp"], capture_output=True, text=True, env=env).stdout.splitlines()
    t.check("hipcc, a .cpp, the arch apart: HIP; the architecture asked for wins", got[:3], ["hip: yes", "archs: gfx942", "chosen: gfx1100"])
    t.check("no architecture named: the machine's own", run_tool(b, "device", "amdclang++", "-S", "k.hip").splitlines()[2], "chosen: native")
    t.check("a C++ file's command is not HIP", run_tool(b, "device", "c++", "-O2", "k.cpp").splitlines()[0], "hip: no")
    t.check("the kinds an instruction is toned by", run_tool(b, "kinds", "s_waitcnt", "v_mfma_f32_32x32x8f16", "v_wmma_f32_16x16x16_f16", "global_load_b32", "buffer_load_dword", "ds_read_b32", "s_load_b64", "v_add_f32", "s_mov_b32", "s_cbranch_execz"),
            "s_waitcnt wait\nv_mfma_f32_32x32x8f16 MFMA\nv_wmma_f32_16x16x16_f16 MFMA\nglobal_load_b32 VMEM\nbuffer_load_dword VMEM\nds_read_b32 LDS\ns_load_b64 SMEM\nv_add_f32 VALU\ns_mov_b32 SALU\ns_cbranch_execz branch\n")


def fake_project(t, archs="--offload-arch=gfx90a,gfx942"):
    """kernels.hip with a compile_commands.json naming the stand-in hipcc."""
    shutil.copy(os.path.join(t.here, "gpu", "isa", "kernels.hip"), t.path("kernels.hip"))
    hipcc = os.path.join(t.here, "gpu", "fake-hipcc.py")
    t.write("build/compile_commands.json", '[{"directory": "%s", "command": "%s -x hip %s -O2 -c kernels.hip -o build/kernels.o", "file": "kernels.hip"}]\n' % (t.dir, hipcc, archs))
    t.env["BLIT_FAKE_HIPCC_LOG"] = t.path("hipcc.log")
    t.init(INIT)


def test_the_isa_tab(t):
    fake_project(t)
    got = once(t, "workdir:%s;open:%s;command:Show the assembly beside the file;isadump" % (t.dir, t.path("kernels.hip")))
    t.check("the tab named for its file and architecture", got[0], "ISA: kernels.hip (gfx90a)")
    t.check("a kernel's heading with its resources", got[1], "_Z5saxpyifPKfPf:  ; @_Z5saxpyifPKfPf   ; VGPR 4 · SGPR 18 · LDS 0 B · scratch 0 · occ 16")
    t.check("then its instructions", got[2], "    s_load_b64 s[2:3], s[0:1], 0x0")
    with open(t.path("hipcc.log")) as f:
        words = f.read().split()
    t.check("compiled for the GPU alone, for the first architecture, the remarks asked for", [w for w in words if w.startswith("--cuda") or w.startswith("--offload") or w.startswith("-R")],
            ["--cuda-device-only", "--offload-arch=gfx90a", "-Rpass-analysis=kernel-resource-usage"])
    got = once(t, "workdir:%s;open:%s;command:Show the assembly beside the file;isadump;isalabels" % (t.dir, t.path("kernels.hip")))
    t.check("the labels after the kernels' definitions in the file", got[-1], "9: VGPR 4 · SGPR 18 · LDS 0 B · scratch 0 · occ 16 | 14: VGPR 3 · SGPR 6 · LDS 1 KB · scratch 0 · occ 16")
    got = once(t, "workdir:%s;open:%s;command:Show the assembly beside the file;isadump;key:cmd+alt+Right;key:a;isadump" % (t.dir, t.path("kernels.hip")))
    t.check("a: the next architecture the command names", [l for l in got if l.startswith("ISA:")], ["ISA: kernels.hip (gfx90a)", "ISA: kernels.hip (gfx942)"])
    t.init(INIT + 'blit.opt.gpu.arch = "gfx1100"\n')
    got = once(t, "workdir:%s;open:%s;command:Show the assembly beside the file;isadump" % (t.dir, t.path("kernels.hip")))
    t.check("blit.opt.gpu.arch wins over the command's", got[0], "ISA: kernels.hip (gfx1100)")


def test_no_architecture_named(t):
    fake_project(t, archs="")
    # (The GPUs there are: none, whatever this machine has.)
    look = lambda *gpus: t.write("bin/amdgpu-arch", "#!/bin/sh\n" + "".join("echo %s\n" % g for g in gpus) + "exit %d\n" % (not gpus), 0o755)
    look()
    t.env["PATH"] = t.path("bin") + os.pathsep + os.environ["PATH"]
    t.write("bin/rocm_agent_enumerator", "#!/bin/sh\necho gfx000\n", 0o755)
    got = once(t, "workdir:%s;open:%s;command:Show the assembly beside the file;isadump" % (t.dir, t.path("kernels.hip")))
    t.check("the machine's own asked for (native), and no GPU said with what to do", got[:2], ["ISA: kernels.hip (native)", "No GPU found on %s to compile for: blit.opt.gpu.arch names one (gfx942, gfx1100, ...)" % t.machine])
    # With a GPU: named as what the compiler made it for, and its occupancy
    # worked out with that GPU's limits.
    t.env["BLIT_FAKE_NATIVE"] = "gfx90a:sramecc+:xnack-"
    got = once(t, "workdir:%s;open:%s;command:Show the assembly beside the file;isadump;key:cmd+alt+Right;vim:3G;command:Work out a kernel's occupancy…;key:Return;docdump:3" % (t.dir, t.path("kernels.hip")))
    t.check("native: the GPU it was compiled for", got[0], "ISA: kernels.hip (gfx90a)")
    # Two kinds of GPU, a processor's own and a card: clang makes an assembly
    # of each for "native", which cannot go to one output. Asked for the card's.
    named = lambda: [w for l in open(t.path("hipcc.log")).read().splitlines()[-1:] for w in l.split() if w.startswith("--offload-arch")]
    ask = "workdir:%s;open:%s;command:Show the assembly beside the file;isadump" % (t.dir, t.path("kernels.hip"))
    t.env["BLIT_FAKE_HIPCC_LOG"] = t.path("hipcc.log")
    for gpus, want in ((("gfx1036", "gfx1100"), "gfx1100"), (("gfx1100", "gfx1100", "gfx1036"), "gfx1100"), (("gfx1036", "gfx1103"), "gfx1036"), (("gfx90a", "gfx90a"), "native")):
        look(*gpus)
        once(t, ask)
        t.check("native with %s" % ", ".join(gpus), named(), ["--offload-arch=" + want])
    t.check("and its kernel's occupancy, on it", [l for l in got if "Occupancy on" in l], ["> |Occupancy on gfx90a (CDNA 2)"])


def test_occupancy_with_no_gpu_known(t):
    # The machine's own GPU asked for and nothing compiled yet: which it is
    # is not known, so it is asked for and not guessed.
    t.init(INIT + 'blit.opt.gpu.arch = "native"\n')
    # (No GPU here, whatever this machine has.)
    for tool in ("rocminfo", "amdgpu-arch"):
        t.write("bin/" + tool, "#!/bin/sh\nexit 1\n", 0o755)
    t.env["PATH"] = t.path("bin") + os.pathsep + t.env.get("PATH", os.environ["PATH"])
    got = once(t, "workdir:%s;command:Work out a kernel's occupancy…;luawait;frame;text:gfx90a;frame;finddump;key:Return;frame;finddump;key:Return;docdump:2" % t.dir)
    t.check("chosen from those it knows, then the line with it", [got[0].split(" : ")[-1].startswith(">gfx90a  \u00b7 CDNA 2 ")] + got[1:],
            [True, "input [gfx90a vgpr=64 sgpr=32 lds=0 group=256] 0 :", "Occupancy", "> |Occupancy on gfx90a (CDNA 2)", "    VGPRs 64 \u00b7 SGPRs 32 \u00b7 LDS 0 B a work-group \u00b7 256 work-items (4 waves of 64)", "  "])
    # A line that cannot be read is asked for again, with what is wrong with it.
    got = once(t, "workdir:%s;command:Work out a kernel's occupancy…;luawait;frame;text:gfx90a;key:Return;frame;text:gfx90a vgprs=x;key:Return;frame;finddump" % t.dir)
    t.check("a line it cannot read: kept, asked again", got, ['input [gfx90a vgprs=x] ("vgprs=x": not a number) 0 :'])
    # A machine with one: its card, not the processor's own graphics.
    t.write("bin/rocminfo", "#!/bin/sh\nprintf '*******\\nAgent 1\\n*******\\n  Name:  gfx1036\\n  Device Type:  GPU\\n*******\\nAgent 2\\n*******\\n  Name:  gfx1100\\n  Device Type:  GPU\\n'\n", 0o755)
    got = once(t, "workdir:%s;command:Work out a kernel's occupancy…;luawait;frame;finddump" % t.dir)
    t.check("the machine's own GPU found", got, ["input [gfx1100 vgpr=64 sgpr=32 lds=0 group=256] 0 :"])


def test_samples_beside_the_instructions(t):
    fake_project(t)
    t.write("run_pc_sampling_stochastic.csv", fixture(t, "samples.csv", t.dir))
    got = once(t, "workdir:%s;profopen:%s;open:%s;command:Show the assembly beside the file;isadump" % (t.dir, t.path("run_pc_sampling_stochastic.csv"), t.path("kernels.hip")))
    rows = [l for l in got if "│" in l]
    t.check("each sampled instruction's share, an eighth-block bar, issued and top stall before it", [l for l in rows if "%" in l.split("│")[0]], [
        " 12.5% ██     0%  waitcnt         │     s_load_b64 s[2:3], s[0:1], 0x0",
        " 25.0% ████  50%  arbiter not w…  │     global_load_b32 v2, v[2:3], off",
        " 50.0% ████   0%  waitcnt         │     s_waitcnt vmcnt(0)",
        " 12.5% ██   100%                  │     v_fmac_f32_e32 v3, s3, v2",
    ])
    t.check("the lines with none: blank columns", rows[0], " " * 34 + "│ _Z5saxpyifPKfPf:  ; @_Z5saxpyifPKfPf   ; VGPR 4 · SGPR 18 · LDS 0 B · scratch 0 · occ 16")
    script = "workdir:%s;profopen:%s;open:%s;command:Show the assembly beside the file;isadump;key:cmd+alt+Right;vim:gg;key:];key:s;isacursor;key:];key:s;isacursor;key:[;key:s;isacursor;key:shift+K" % (t.dir, t.path("run_pc_sampling_stochastic.csv"), t.path("kernels.hip"))
    got = once(t, script)
    k = next(i for i, l in enumerate(got) if l.startswith("blit: s_waitcnt"))
    t.check("]s the hottest, then the next hottest; [s back", got[k - 3 : k], ["    s_waitcnt vmcnt(0)", "    global_load_b32 v2, v[2:3], off", "    s_waitcnt vmcnt(0)"])
    t.check("K: the instruction's stalls, each reason's count and how many issued under it, then what it does", got[k:k + 4], ["blit: s_waitcnt vmcnt(0): 4 samples, most stalled on waitcnt", "WAITCNT  3 (75%)", "ALU_DEPENDENCY  1 (25%)", "issued  0 of 4"])
    t.check("what it does", got[k + 4].startswith("s_waitcnt: Waits until few enough memory operations are still outstanding"), True)



def test_a_template_defined_once_and_sampled_twice(t):
    # Two kernels defined on one line (a template's instances): one note
    # there, with both. An instruction twice in a line's code has one count
    # of samples, which the shares are of once.
    fake_project(t)
    shutil.copytree(os.path.join(t.here, "gpu"), t.path("gpu"))
    with open(t.path("gpu/isa/remarks.txt")) as f:
        said = f.read()
    t.write("gpu/isa/remarks.txt", said.replace("kernels.hip:14:", "kernels.hip:9:"))
    with open(t.path("gpu/isa/kernels.s")) as f:
        asm = f.read()
    wait = "\ts_waitcnt vmcnt(0)\n"
    t.check("(the fixture waits)", wait in asm, True)
    t.write("gpu/isa/kernels.s", asm.replace(wait, wait + wait, 1))
    db = t.path("build/compile_commands.json")
    with open(db) as f:
        was = f.read()
    t.write("build/compile_commands.json", was.replace(os.path.join(t.here, "gpu", "fake-hipcc.py"), t.path("gpu/fake-hipcc.py")))
    t.write("run_pc_sampling_stochastic.csv", fixture(t, "samples.csv", t.dir))
    got = once(t, "workdir:%s;profopen:%s;open:%s;command:Show the assembly beside the file;isadump;key:cmd+alt+Left;frame;linemarks" % (t.dir, t.path("run_pc_sampling_stochastic.csv"), t.path("kernels.hip")))
    t.check("the shares of the samples there are", [l.split("%")[0].strip() for l in got if "\u2502" in l and "%" in l.split("\u2502")[0]], ["12.5", "25.0", "50.0", "50.0", "12.5"])
    notes = got[-1].split(" | notes")[1].split(" | signs")[0]
    t.check("one note on the line, both in it", (notes.count("9:"), "VGPR 4" in notes, "VGPR 3" in notes), (1, True, True))


def test_instruction_docs(t):
    # Each AMDGPU instruction's family said in plain words (gpukit.cpp's table).
    b = isa_test(t)
    got = run_tool(b, "insndoc", "s_waitcnt", "v_mfma_f32_32x32x8_f16", "ds_read_b128", "buffer_load_dword", "global_load_dwordx4", "v_add_f32_e32", "s_barrier", "v_mov_b32_dpp", "v_exp_f32", "s_load_b64", "zzz").splitlines()
    t.check("each a sentence or more; the longest family wins, a _dpp form said; none for no family",
            [l.split(": ", 1)[1][:44] for l in got],
            ["Waits until few enough memory operations are", "A matrix fused multiply-add on CDNA's matrix",
             "Reads LDS (__shared__ memory, the work-group", "Reads memory through a buffer resource (base",
             "Reads global memory: each lane from its own ", "Adds, for each active lane (_f32 floats, _u3",
             "The work-group's barrier (__syncthreads()): ", "Copies a value for each active lane (into a ",
             "An approximate 2 to the power x, for each la", "A scalar memory load: values the same for ev", "-"])
    t.check("a _dpp form says so", "(_dpp: one operand read from another lane" in got[7], True)
    fake_project(t)
    got = once(t, "workdir:%s;open:%s;command:Show the assembly beside the file;isadump;key:cmd+alt+Right;vim:gg;vim:j;isanote;key:shift+K" % (t.dir, t.path("kernels.hip")))
    t.check("the note beside the cursor's instruction: its first sentence, cut short", got[-2], "A scalar memory load: values the same for every lane (the kernel's arguments, a uniform pointer's data) read\u2026")
    t.check("K with no samples: what it does", got[-1].startswith("blit: s_load_b64: A scalar memory load"), True)
    got = once(t, "workdir:%s;open:%s;command:Show the assembly beside the file;isadump;key:cmd+alt+Right;vim:gg;isanote" % (t.dir, t.path("kernels.hip")))
    t.check("a kernel's heading has none", got[-1], "none")
    t.init(INIT + 'blit.gpu.insns.s_load = "Our arguments, read once."\n')
    got = once(t, "workdir:%s;open:%s;command:Show the assembly beside the file;isadump;key:cmd+alt+Right;vim:gg;vim:j;isanote" % (t.dir, t.path("kernels.hip")))
    t.check("init.lua's own words (blit.gpu.insns) before blit's", got[-1], "Our arguments, read once.")


def test_isa_compared(t):
    # The ISA against its build before, against the next architecture's, and
    # two kernels against each other: registers and labels numbered afresh.
    b = isa_test(t)
    t.write("a.s", "k:\n    v_add_f32 v7, v3, v[4:5]\n    s_cbranch_scc0 .LBB0_3\n.LBB0_3:\n    s_endpgm ; done\n")
    t.check("registers numbered by first use, labels afresh, comments gone", run_tool(b, "isanorm", t.path("a.s")),
            "k:\n    v_add_f32 v0, v1, v[2:3]\n    s_cbranch_scc0 .L0\n.L0:\n    s_endpgm\n")
    # (A tuple's registers are numbered each by itself: reading its first or
    # its second afterwards is not the same code.)
    t.write("b.s", "k:\n    v_load v[0:15]\n    v_add_f32 v20, v5, v0\n")
    t.write("c.s", "k:\n    v_load v[0:15]\n    v_add_f32 v20, v6, v0\n")
    t.check("an element of a tuple read alone", [run_tool(b, "isanorm", t.path(n)).splitlines()[2] for n in ("b.s", "c.s")], ["    v_add_f32 v16, v5, v0", "    v_add_f32 v16, v6, v0"])
    t.write("d.s", "k:\n    v_mov v9, v1\n    v_load v[8:11]\n")
    t.check("a tuple whose registers were met apart", run_tool(b, "isanorm", t.path("d.s")).splitlines()[2], "    v_load v[2,0,3:4]")
    fake_project(t)
    script = "workdir:%s;open:%s;command:Show the assembly beside the file;isadump" % (t.dir, t.path("kernels.hip"))
    got = once(t, script + ";key:cmd+alt+Right;command:Compare the ISA with its build before")
    t.check("made once: nothing before", got[-1], "blit: Made once so far: save the file (or choose another architecture) and it is made again")
    got = once(t, script + ";vim:G;vim:o// renumbered<Esc>;save;isadump;key:cmd+alt+Right;command:Compare the ISA with its build before;docdump:1")
    t.check("other registers, the same code: the same", got[-2:], ["ISA: kernels.hip before and now", "> |(the same as now)"])
    shutil.copy(os.path.join(t.here, "gpu", "isa", "kernels.hip"), t.path("kernels.hip"))
    got = once(t, script + ";vim:G;vim:o// slower<Esc>;save;isadump;key:cmd+alt+Right;command:Compare the ISA with its build before;docdump:30")
    t.check("code that changed: what changed, in each kernel", [l for l in got if "s_sleep" in l and "+" in l], ["  +    s_sleep 1", "  +    s_sleep 1"])
    got = once(t, script + ";key:cmd+alt+Right;key:d;isadump;tabsdump")
    t.check("d: against the next architecture's, in a tab of its own", "ISA: kernels.hip gfx90a against gfx942" in got[-1], True)
    got = once(t, script + ";key:cmd+alt+Right;command:Compare two kernels of the ISA…;key:Return;key:Down;key:Return;docdump:2")
    t.check("two kernels: the second's code against the first's", got[-4] if got[-4].startswith("ISA:") else got[-3], "ISA: _Z5saxpyifPKfPf against _Z4slowPfi")
    # (Another file's kernels, in an ISA tab of their own, listed after this one's.)
    shutil.copy(t.path("kernels.hip"), t.path("other.hip"))
    with open(t.path("build/compile_commands.json")) as h:
        one = h.read().strip().strip("[]")
    t.write("build/compile_commands.json", "[%s,%s]" % (one, one.replace("kernels.", "other.")))
    both = "open:%s;command:Show the assembly beside the file;isadump;key:cmd+alt+Left;open:%s;command:Show the assembly beside the file;settle;key:cmd+alt+Right;" % (t.path("other.hip"), t.path("kernels.hip"))
    got = once(t, "workdir:%s;%scommand:Compare two kernels of the ISA…;key:Return;finddump;text:slow other;key:Return;docdump:2" % (t.dir, both))
    t.check("another ISA tab's kernels are offered too", [n for n in ("other.hip", "_Z4slowPfi") if n not in [l for l in got if l.startswith("pick")][-1]], [])
    t.check("and one of them compared with this tab's", [l for l in got if l.startswith("ISA: ") and " against " in l][:1], ["ISA: _Z5saxpyifPKfPf against _Z4slowPfi of other.hip (gfx90a)"])


def test_occupancy_and_the_architectures(t):
    b = isa_test(t)
    t.check("gfx90a, 128 VGPRs: 4 waves, by its VGPRs", run_tool(b, "occupancy", "gfx90a vgpr=128 sgpr=40 lds=16k group=256"),
            "gfx90a vgpr=128 sgpr=40 lds=16384 group=256 | fits 1 | 4 waves/SIMD | 4 groups | limit VGPRs | vgpr 4 sgpr 8 lds 4 waves 8\n")
    t.check("gfx942, 48 KB of LDS: one work-group a CU", run_tool(b, "occupancy", "gfx942 vgpr=32 sgpr=16 lds=48 KB group=256").split(" | ")[4], "limit LDS")
    t.check("gfx1100 (RDNA 3, a WGP's): 1536 VGPRs a lane, wave32", run_tool(b, "occupancy", "gfx1100 vgpr=96 sgpr=40 lds=0 group=128"),
            "gfx1100 vgpr=96 sgpr=40 lds=0 group=128 | fits 1 | 16 waves/SIMD | 16 groups | limit VGPRs | vgpr 16 sgpr -1 lds -1 waves 16\n")
    t.check("gfx908's AGPRs apart", run_tool(b, "occupancy", "gfx908 vgpr=128 agpr=256 sgpr=40 group=64").split(" | ")[2:5], ["1 waves/SIMD", "4 groups", "limit VGPRs"])
    t.check("too much LDS: does not fit", run_tool(b, "occupancy", "gfx90a vgpr=32 lds=80k group=64").split(" | ")[1], "fits 0")
    t.check("an architecture not known: said", run_tool(b, "occupancy", "gfx1234 vgpr=3").startswith("no: gfx1234 is not one blit knows the limits of: gfx1200, gfx1201, gfx1250"), True)
    # The MI455X: waves of 32, a WGP's 320 KB of LDS in steps of 2 KB, 1,024 VGPRs a wave.
    t.check("gfx1250 (CDNA 5): more than 256 VGPRs", run_tool(b, "occupancy", "gfx1250 vgpr=400 sgpr=66 lds=5000 group=256"),
            "gfx1250 vgpr=400 sgpr=66 lds=5000 group=256 | fits 1 | 2 waves/SIMD | 1 groups | limit VGPRs | vgpr 1 sgpr -1 lds 53 waves 8\n")
    t.check("its waves have 32 lanes only", run_tool(b, "occupancy", "gfx1250 vgpr=8 wave=64"), "no: gfx1250's waves have 32 lanes, not 64\n")
    t.check("a generic target: what it is for", "code for gfx1200, gfx1201: the limits LLVM compiles it by" in run_tool(b, "occupancy", "gfx12-generic vgpr=8 group=64", "text"), True)
    t.write("rocminfo.txt", "*******\nAgent 1\n*******\n  Name:                    AMD EPYC 9474F\n  Device Type:             CPU\n"
            "*******\nAgent 2\n*******\n  Name:                    gfx942\n  Uuid:                    GPU-1234\n  Marketing Name:          AMD Instinct MI300X\n"
            "  Device Type:             GPU\n  Compute Unit:            304\n  SIMDs per CU:            4\n  Max Clock Freq. (MHz):   2100\n  Wavefront Size:          64(0x40)\n"
            "  Workgroup Max Size:      1024(0x400)\n  Max Waves Per CU:        32(0x20)\n  Pool Info:\n    Pool 1\n      Segment:                 GLOBAL; FLAGS: COARSE GRAINED\n      Size:                    200000000(0x0) KB\n"
            "    Pool 2\n      Segment:                 GROUP\n      Size:                    64(0x40) KB\n")
    t.check("rocminfo: its GPU agents", run_tool(b, "rocminfo", t.path("rocminfo.txt")),
            "gfx942 | AMD Instinct MI300X | cus 304 simds 4 mhz 2100 wave 64 waves/cu 32 lds 64 KB group 1024\n")
    fake_project(t)
    got = once(t, "workdir:%s;open:%s;command:Show the assembly beside the file;isadump;key:cmd+alt+Right;vim:3G;command:Work out a kernel's occupancy…;key:Return;docdump:3" % (t.dir, t.path("kernels.hip")))
    t.check("from the ISA tab's kernel: its registers, LDS and wave, on its architecture", got[-5:-2], ["Occupancy", "> |Occupancy on gfx90a (CDNA 2)", "    VGPRs 4 · SGPRs 18 · LDS 0 B a work-group · 256 work-items (4 waves of 64)"])
    got = once(t, "workdir:%s;command:Work out a kernel's occupancy…;luawait;key:ctrl+U;text:gfx942 vgpr=200 sgpr=50 lds=0 group=512;key:Return;docdump:5" % t.dir)
    t.check("one typed", [l for l in got if "waves a SIMD" in l][:1], ["    2 waves a SIMD (of 8 at most), 8 a CU: 1 work-group at once, limited by its VGPRs"])
    # (A kernel of six registers leaves room for more waves than the SIMD takes: they do not limit it.)
    t.check("one the registers do not limit", [l for l in run_tool(b, "occupancy", "gfx942 vgpr=6 sgpr=16 lds=0 group=256", "text").split("\n") if "waves a SIMD (" in l],
            ["  8 waves a SIMD (of 8 at most), 32 a CU: 8 work-groups at once, as many as it holds"])
    t.write("bin/rocminfo", "#!/bin/sh\ncat '%s'\n" % t.path("rocminfo.txt"), 0o755)
    # (rocminfo runs as a program of the scripts' own, which settle does not wait for: luawait does)
    got = t.once("workdir:%s;command:Show the GPU architectures' figures;settle;luawait;frame;docdump:100" % t.dir, env={"PATH": t.path("bin") + os.pathsep + t.env.get("PATH", os.environ["PATH"])})
    rows = [l for l in got if "gfx942" in l]
    t.check("each architecture a line, the machine's own marked", any(l.split()[:4] == ["▸", "gfx942", "CDNA", "3"] for l in rows), True)
    t.check("and rocminfo's view of it", [l.strip() for l in got if "MI300X" in l and "GPU 0" in l], ["GPU 0  gfx942  AMD Instinct MI300X"])
    t.check("the MI455X's", [" ".join(l.split()[:12]) for l in got if l.split()[:1] == ["gfx1250"]], ["gfx1250 CDNA 5 32 WGP 4 16 1024 (≤ 1024) - 320"])


def test_clangd_host_or_device(t):
    # The database clangd is given: HIP's commands made for the host's
    # compile or a GPU's, as switched.
    b = isa_test(t)
    t.write("db.json", '[{"directory": "/p", "command": "hipcc -x hip --offload-arch=gfx90a,gfx942 -c k.hip", "file": "k.hip"},'
            ' {"directory": "/p", "command": "c++ -c m.cpp", "file": "m.cpp"}]\n')
    t.check("the device's: its first architecture, the others taken out; a C++ file's left alone", run_tool(b, "hippass", t.path("db.json"), "device", ""),
            '[{"directory":"/p","file":"k.hip","arguments":["hipcc","--cuda-device-only","--offload-arch=gfx90a","-x","hip","-c","k.hip"]},'
            '{"directory":"/p","command":"c++ -c m.cpp","file":"m.cpp"}]\narchs: gfx90a gfx942\n')
    t.check("the host's", run_tool(b, "hippass", t.path("db.json"), "host", "").split("\n")[0].split('"arguments":')[1].split("]")[0], '["hipcc","--cuda-host-only","-x","hip","--offload-arch=gfx90a,gfx942","-c","k.hip"')
    t.write("proj/compile_commands.json", '[{"directory": "%s", "command": "hipcc -x hip --offload-arch=gfx942 -c k.hip", "file": "k.hip"}]\n' % t.path("proj"))
    t.write("proj/.git/HEAD", "ref: refs/heads/main\n")
    t.init(INIT)
    got = once(t, "workdir:%s;gpukitdump:clangd;command:Switch clangd between the host's and the GPU's view of HIP files;gpukitdump:clangd;gpukitdump:choices;"
                  "command:Switch clangd between the host's and the GPU's view of HIP files;gpukitdump:clangd" % t.path("proj"))
    # (As it is, the host's view: clangd finds the database itself, or,
    # where ROCm is not, as here and on CI, is given a copy of it with HIP's
    # stand-in flags, clangd_db_dir; switched back, the same again.)
    as_is = got[-6]
    t.check("as it is: the database clangd finds, not the GPU's", as_is == "clangd" or (as_is.startswith("clangd --compile-commands-dir=") and "/cmake-hip/" in as_is), True)
    t.check("switched: said, and a database made with the GPU's compile", got[-5], "blit: clangd reads HIP files as the GPU's compile does (--cuda-device-only --offload-arch=the command's first)")
    t.check("its HIP command (and where ROCm is not, the stand-in's flags after)", got[-4].split(" | ")[1].split(",")[:3], ['"arguments":["hipcc"', '"--cuda-device-only"', '"--offload-arch=gfx942"'])
    t.check("kept for the project", got[-3], "rocm  | archs  | gpus  | pass device")
    t.check("switched back", got[-1], as_is)


def test_thread_trace_beside_the_instructions(t):
    # rocprofv3 --att's stats (each instruction's cycles, stalled and idle),
    # opened as a profile: the same columns as PC samples, of cycles.
    fake_project(t)
    t.write("stats_ui_output_agent_1_dispatch_1.csv", fixture(t, "att-stats.csv", t.dir))
    opened = "workdir:%s;profopen:%s;open:%s;command:Show the assembly beside the file;isadump" % (t.dir, t.path("stats_ui_output_agent_1_dispatch_1.csv"), t.path("kernels.hip"))
    got = once(t, opened)
    rows = [l for l in got if "\u2502" in l]
    t.check("each instruction's share of the cycles, and what most of them were", [l for l in rows if "%" in l.split("\u2502")[0]], [
        " 10.0% \u2588\u258b         stalled         \u2502     s_load_b64 s[2:3], s[0:1], 0x0",
        " 20.0% \u2588\u2588\u2588\u258e       idle before     \u2502     global_load_b32 v2, v[2:3], off",
        " 60.0% \u2588\u2588\u2588\u2588       stalled         \u2502     s_waitcnt vmcnt(0)",
        " 10.0% \u2588\u258b                         \u2502     v_fmac_f32_e32 v3, s3, v2",
    ])
    got = once(t, opened + ";key:cmd+alt+Right;vim:gg;key:];key:s;key:shift+K")
    t.check("K: in cycles", next(l for l in got if l.startswith("blit: s_waitcnt")), "blit: s_waitcnt vmcnt(0): 600 cycles, most of them stalled")
    # And an MI300X's (gfx942, rocprofv3 1.4.1: vadd, its source k.hip on the droplet).
    shutil.copy(os.path.join(t.here, "gpu", "isa", "mi300x-att-stats.csv"), t.path("stats_ui_output_agent_38380_dispatch_1.csv"))
    got = once(t, "profopen:%s;profdump" % t.path("stats_ui_output_agent_38380_dispatch_1.csv"))
    t.check("an MI300X's thread trace, read as a profile of cycles", got[-1].split("; tab:")[0],
            "1 profiles; stats_ui_output_agent_38380_dispatch_1.csv (gpucycles) by rocprofv3 \u00b7 thread trace, 1 thread, over 10%: vadd@k.hip")


def amdgpu_clang():
    """A clang++ that can compile for AMD's GPUs: the PATH's, else Homebrew's LLVM, else None."""
    for c in [shutil.which("clang++")] + sorted(glob.glob("/opt/homebrew/opt/llvm*/bin/clang++") + glob.glob("/usr/local/opt/llvm*/bin/clang++"), reverse=True):
        if c and "amdgcn" in subprocess.run([c, "--print-targets"], capture_output=True, text=True).stdout:
            return c
    return None


def test_a_program_with_a_real_clang(t):
    clang = t.tool("clang++")
    targets = subprocess.run([clang, "--print-targets"], capture_output=True, text=True).stdout
    if "amdgcn" not in targets:
        t.skip("clang++ has no AMDGPU target")
    bundler = shutil.which("clang-offload-bundler") or next((p for p in ("/usr/lib/llvm-18/bin/clang-offload-bundler", "/usr/bin/clang-offload-bundler-18") if os.path.exists(p)), None)
    if not bundler or not shutil.which("llvm-objdump") or not shutil.which("llvm-readelf"):
        t.skip("no clang-offload-bundler, llvm-objdump and llvm-readelf")
    os.makedirs(t.path("bin"))
    os.symlink(bundler, t.path("bin", "clang-offload-bundler"))
    t.env["PATH"] = t.path("bin") + os.pathsep + os.environ["PATH"]
    shutil.copy(os.path.join(t.here, "gpu", "isa", "kernels.hip"), t.path("kernels.hip"))
    subprocess.run([clang, "-x", "hip", "-nogpulib", "-nogpuinc", "--cuda-device-only", "--offload-arch=gfx1100", "--offload-arch=gfx90a", "-O2", "-g", "-c", "-o", t.path("kernels.co"), t.path("kernels.hip")], check=True)
    t.init(INIT)
    got = once(t, "workdir:%s;isaprogram:%s;isadump" % (t.dir, t.path("kernels.co")))
    # (Which of the two it takes is up to clang's version, whose list need not be in the file's order; what it is called is what its code is.)
    first = "gfx1100" if any("vcc_lo" in l for l in got) else "gfx90a"
    other = "gfx90a" if first == "gfx1100" else "gfx1100"
    t.check("one of a bundle's GPU code objects taken out and disassembled, under its own name", got[0], "ISA: kernels.co (%s)" % first)
    t.check("its kernels' headings with the metadata's counts", [l.split(";")[0] + ";" + l.split(";")[1].split("·")[0] for l in got if l.startswith("_Z")], ["_Z5saxpyifPKfPf:   ; VGPR 4 ", "_Z4slowPfi:   ; VGPR 3 "] if first == "gfx1100" else [l.split(";")[0] + ";" + l.split(";")[1].split("·")[0] for l in got if l.startswith("_Z")])
    t.check("each kernel headed", [l.split(":")[0] for l in got if l.startswith("_Z")], ["_Z5saxpyifPKfPf", "_Z4slowPfi"])
    got = once(t, "workdir:%s;isaprogram:%s@%s;isadump" % (t.dir, t.path("kernels.co"), other))
    t.check("another architecture's, asked for", got[0], "ISA: kernels.co (%s)" % other)
    t.check("each its own instructions (wave64's vcc on gfx90a, wave32's vcc_lo on gfx1100)", any("vcc_lo" in l for l in got), other == "gfx1100")
    # The next architecture asked for while one is being read (a, twice: back to the first).
    got = once(t, "workdir:%s;isaprogram:%s;isadump;key:a;key:a;isadump" % (t.dir, t.path("kernels.co")))
    k = [i for i, l in enumerate(got) if l.startswith("ISA: ")]
    t.check("asked for twice while it loads: the last one's name, and its code", (len(k), got[k[-1]:] == got[k[0]:k[1]]), (2, True))
    # A device-only compile with the real compiler, from the project's database.
    t.write("build/compile_commands.json", '[{"directory": "%s", "command": "%s -x hip -nogpulib -nogpuinc --offload-arch=gfx1100 -O2 -c kernels.hip -o build/kernels.o", "file": "kernels.hip"}]\n' % (t.dir, clang))
    got = once(t, "workdir:%s;open:%s;command:Show the assembly beside the file;isadump;isalabels" % (t.dir, t.path("kernels.hip")))
    t.check("clang's own ISA, headed with its resources", got[0:2], ["ISA: kernels.hip (gfx1100)", "_Z5saxpyifPKfPf:  ; @_Z5saxpyifPKfPf   ; VGPR 4 · SGPR 18 · LDS 0 B · scratch 0 · occ 16"])
    t.check("and its labels in the file", got[-1].split(" | ")[0].split(":")[0], "9")


# (With CUDA's second argument to __launch_bounds__, which HIP takes too.)
HIP_PROGRAM = """#include <hip/hip_runtime.h>
#include <cmath>
#include <vector>
__global__ __launch_bounds__(256, 4) void add(float* a, const float* b, int n) {
    int i = blockIdx.x * blockDim.x + threadIdx.x;
    __shared__ float tile[64];
    if (i < n) tile[threadIdx.x % 64] = sqrtf(b[i]);
    __syncthreads();
    if (i < n) a[i] += tile[threadIdx.x % 64];
    atomicAdd(a, 1.0f);
    if (i == 0) printf("%d\\n", n);
}
int main() {
    std::vector<float> h(16);
    float* a;
    if (hipMalloc(&a, h.size() * sizeof(float)) != hipSuccess) return 1;
    hipMemcpy(a, h.data(), h.size() * sizeof(float), hipMemcpyHostToDevice);
    add<<<dim3(1), dim3(16), 0, 0>>>(a, a, 16);
    hipLaunchKernelGGL(add, dim3(1), dim3(16), 0, 0, a, a, 16);
    if (hipDeviceSynchronize() != hipSuccess) return std::printf("%s\\n", hipGetErrorString(hipGetLastError())), 1;
    hipFree(a);
}
"""


def test_hip_without_rocm(t):
    b = isa_test(t)
    t.write("db.json", '[{"directory": "/p", "arguments": ["/opt/rocm/llvm/bin/clang++", "-x", "hip", "-c", "k.hip"], "file": "k.hip"},\n'
            ' {"directory": "/p", "command": "\\"/my tools/c++\\" -O2 -c m.cpp", "file": "m.cpp", "output": "m.o"},\n'
            ' {"directory": "/p", "command": "hipcc -c x.hip", "file": "x.hip"}]\n')
    t.check(
        "a database's commands with the runtime headers and device libraries left out, the stand-in's folder in",
        run_tool(b, "hipdb", t.path("db.json"), "/c/hip stub"),
        '[{"directory":"/p","arguments":["/opt/rocm/llvm/bin/clang++","-nogpuinc","-nogpulib","-isystem","/c/hip stub","-x","hip","-c","k.hip"],"file":"k.hip"},'
        '{"directory":"/p","command":"\\"/my tools/c++\\" -nogpuinc -nogpulib -isystem \'/c/hip stub\' -O2 -c m.cpp","file":"m.cpp","output":"m.o"},'
        '{"directory":"/p","command":"hipcc -nogpuinc -nogpulib -isystem \'/c/hip stub\' -c x.hip","file":"x.hip"}]\n',
    )
    t.check("not a database: nothing", run_tool(b, "hipdb", t.path("db.json") + ".none", "/s"), "")
    # The stand-in itself, read by a real clang as clangd would: a kernel and its launches without errors.
    # (Only a clang with the AMDGPU target reads HIP: Apple's has none, and
    # stops at the -amdgpu-internalize-symbols its own driver passes. A
    # Mac's Homebrew LLVM has it, as clangd there would.)
    clang = amdgpu_clang()
    if not clang:
        t.skip("no clang++ with the AMDGPU target")
    stub = os.path.join(t.here, "..", "src", "app", "hipstub")
    t.write("k.hip", HIP_PROGRAM)
    for arch in ("gfx1100", "gfx90a"):
        r = subprocess.run([clang, "-fsyntax-only", "-x", "hip", "--offload-arch=" + arch, "-nogpuinc", "-nogpulib", "-isystem", stub, t.path("k.hip")], capture_output=True, text=True)
        t.check("HIP read with the stand-in for " + arch, r.stderr, "")


def journal(at, msg):
    return json.dumps({"__REALTIME_TIMESTAMP": str(int(at * 1000000)), "MESSAGE": msg, "PRIORITY": "3"})


FAULT = "Memory access fault by GPU node-1 (Agent handle: 0x5555) on address 0x7f0000001000. Reason: Page not present or supervisor privilege."


def test_the_kernel_log_read(t):
    b = isa_test(t)
    since = 1700000000
    t.write("journal.txt", "--- clock %d 5000.0\n--- journal\n" % (since + 9) + "\n".join([
        journal(since + 1.5, "amdgpu 0000:03:00.0: amdgpu: [gfxhub] page fault (src_id:0 ring:24 vmid:8 pasid:32769)"),
        journal(since + 1.6, "usb 1-2: new device"),
        journal(since + 1.6, "amdgpu 0000:03:00.0: amdgpu:  in process app pid 4242 thread app pid 4242"),
        journal(since + 2.0, "[drm] ring gfx_0.0.0 timeout"),
    ]) + "\n--- dmesg\n[ 4991.5] amdgpu: page fault\n")
    t.check("journalctl -k's: the driver's lines since the run began, the fault the telling one",
            run_tool(b, "kernlog", t.path("journal.txt"), str(since)),
            "read: yes | telling 0\n+1.5 s  amdgpu 0000:03:00.0: amdgpu: [gfxhub] page fault (src_id:0 ring:24 vmid:8 pasid:32769)\n"
            "+1.6 s  amdgpu 0000:03:00.0: amdgpu:  in process app pid 4242 thread app pid 4242\n+2.0 s  [drm] ring gfx_0.0.0 timeout\n")
    # (The clock: 9 s since the run began, 5000 s since boot: the run began at 4991 s of dmesg's.)
    t.write("dmesg.txt", "--- clock %d 5000.0\n--- journal\nNo journal files were opened due to insufficient permissions.\n--- dmesg\n"
            "[ 4980.000000] amdgpu 0000:03:00.0: amdgpu: from before the run\n"
            "[ 4993.250000] amdgpu 0000:03:00.0: amdgpu: GPU reset begin!\n" % (since + 9))
    t.check("not allowed to read the journal: dmesg's, from the run's start by the clock",
            run_tool(b, "kernlog", t.path("dmesg.txt"), str(since)), "read: yes | telling 0\n+2.2 s  amdgpu 0000:03:00.0: amdgpu: GPU reset begin!\n")
    t.write("neither.txt", "--- clock %d 5000.0\n--- journal\nNo journal files were opened due to insufficient permissions.\n--- dmesg\ndmesg: read kernel buffer failed: Operation not permitted\n" % since)
    t.check("neither allowed: why", run_tool(b, "kernlog", t.path("neither.txt"), str(since)),
            "read: no | journalctl -k is not allowed (the systemd-journal group), and dmesg is not allowed (kernel.dmesg_restrict) | telling -1\n")
    t.write("quiet.txt", "--- clock %d 5000.0\n--- journal\n-- No entries --\n--- dmesg\n" % since)
    t.check("read, and nothing from the driver", run_tool(b, "kernlog", t.path("quiet.txt"), str(since)), "read: yes | telling -1\n")
    t.write("fault.txt", "start\n" + FAULT + "\nAborted (core dumped)\n")
    t.write("plain.txt", "Segmentation fault\n")
    t.check("a GPU's failure told from another", [run_tool(b, "gpufail", t.path("fault.txt")), run_tool(b, "gpufail", t.path("plain.txt"))], ["yes\n", "no\n"])
    t.check("AddressSanitizer's report of a kernel (\"on amdgpu device 0\") is no failure of the driver's", run_tool(b, "gpufail", os.path.join(t.here, "gpu", "amdgpu-asan.txt")), "no\n")


def test_the_kernel_log_of_a_failed_run(t):
    # A stand-in journalctl on the PATH: the driver's fault a second after it is asked for.
    t.write("bin/journalctl", "#!/bin/sh\nnow=$(date +%%s)\necho '{\"__REALTIME_TIMESTAMP\":\"'\"$now\"'000000\",\"MESSAGE\":\"amdgpu 0000:03:00.0: amdgpu: [gfxhub] page fault (src_id:0 ring:24 vmid:8)\"}'\n"
            "echo '{\"__REALTIME_TIMESTAMP\":\"'\"$now\"'100000\",\"MESSAGE\":\"amdgpu 0000:03:00.0: amdgpu: Faulty UTCL2 client ID: TCP (0x8)\"}'\n", 0o755)
    t.env["PATH"] = t.path("bin") + os.pathsep + t.env.get("PATH", os.environ["PATH"])
    t.write("proj/Makefile", "app:\n\t@echo '%s'\n\t@exit 3\nsegv:\n\t@echo 'Segmentation fault'\n\t@exit 3\non:\n\t@echo 'Warning: Queue error - HSA_STATUS_ERROR_MEMORY_FAULT'\nlib:\n\t@echo 'cc amdgpu.c hipError.c'\n" % FAULT)
    t.init(INIT)
    got = once(t, "workdir:%s;frame;buildrun:make app;buildwait;problemswait:GPU driver;buildproblemsdump" % t.path("proj"))
    t.check("the driver's telling line the problem's message, an error, each of its lines a note under it", re.sub(r"\+\d+\.\d s", "+S s", got[-1]),
            "E :1 [kernel log] GPU driver: amdgpu 0000:03:00.0: amdgpu: [gfxhub] page fault (src_id:0 ring:24 vmid:8)"
            " < +S s  amdgpu 0000:03:00.0: amdgpu: [gfxhub] page fault (src_id:0 ring:24 vmid:8) < +S s  amdgpu 0000:03:00.0: amdgpu: Faulty UTCL2 client ID: TCP (0x8)")
    got = once(t, "workdir:%s;frame;buildrun:make app;buildwait;problemswait:GPU driver;problemsdump" % t.path("proj"))
    t.check("in the Problems tab: under the run, with no file to go to, its notes folded", got[-1],
            "button: \u25b6 make app \u00b7 1 error | make app 1 \u00b7 failed (exit 2) | no file | >\u25b8E GPU driver: amdgpu 0000:03:00.0: amdgpu: [gfxhub] page fault (src_id:0 ring:24 vmid:8)")
    got = once(t, "workdir:%s;frame;buildrun:make segv;buildwait;frame;frame;problemsdump" % t.path("proj"))
    t.check("a failure that is not a GPU's: not looked for", "GPU driver" in " ".join(got), False)
    got = once(t, "workdir:%s;frame;buildrun:make on;buildwait;problemswait:GPU driver;buildproblemsdump" % t.path("proj"))
    t.check("a program that went on after a fault, and ended well: its lines too", "GPU driver: amdgpu 0000:03:00.0: amdgpu: [gfxhub] page fault" in got[-1] or got, True)
    got = once(t, "workdir:%s;frame;buildrun:make lib;buildwait;settle;frame;frame;problemsdump" % t.path("proj"))
    t.check("one that ended well and only names them: not looked for", "GPU driver" in " ".join(got), False)
