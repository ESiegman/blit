"""The ISA tab (src/isa.hpp, src/appisa.cpp): a HIP file's GPU code from a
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
    got = once(t, "workdir:%s;open:%s;command:Show the assembly beside the file;isadump" % (t.dir, t.path("kernels.hip")))
    t.check("the machine's own asked for (native), and no GPU said with what to do", got[:2], ["ISA: kernels.hip (native)", "No GPU found on %s to compile for: blit.opt.gpu.arch names one (gfx942, gfx1100, ...)" % t.machine])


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
    t.check("K: the instruction's stalls, each reason's count and how many issued under it", got[k:], ["blit: s_waitcnt vmcnt(0): 4 samples, most stalled on waitcnt", "WAITCNT  3 (75%)", "ALU_DEPENDENCY  1 (25%)", "issued  0 of 4"])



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
    listed = subprocess.run([bundler, "--list", "--type=o", "--input=" + t.path("kernels.co")], capture_output=True, text=True).stdout.split()
    first = [l.split("--")[-1] for l in listed if "amdgcn" in l][0]
    other = "gfx90a" if first == "gfx1100" else "gfx1100"
    t.init(INIT)
    got = once(t, "workdir:%s;isaprogram:%s;isadump" % (t.dir, t.path("kernels.co")))
    t.check("a bundle's first GPU code object taken out and disassembled", got[0], "ISA: kernels.co (%s)" % first)
    t.check("its kernels' headings with the metadata's counts", [l.split(";")[0] + ";" + l.split(";")[1].split("·")[0] for l in got if l.startswith("_Z")], ["_Z5saxpyifPKfPf:   ; VGPR 4 ", "_Z4slowPfi:   ; VGPR 3 "] if first == "gfx1100" else [l.split(";")[0] + ";" + l.split(";")[1].split("·")[0] for l in got if l.startswith("_Z")])
    t.check("each kernel headed", [l.split(":")[0] for l in got if l.startswith("_Z")], ["_Z5saxpyifPKfPf", "_Z4slowPfi"])
    got = once(t, "workdir:%s;isaprogram:%s@%s;isadump" % (t.dir, t.path("kernels.co"), other))
    t.check("another architecture's, asked for", got[0], "ISA: kernels.co (%s)" % other)
    t.check("each its own instructions (wave64's vcc on gfx90a, wave32's vcc_lo on gfx1100)", any("vcc_lo" in l for l in got), other == "gfx1100")
    # A device-only compile with the real compiler, from the project's database.
    t.write("build/compile_commands.json", '[{"directory": "%s", "command": "%s -x hip -nogpulib -nogpuinc --offload-arch=gfx1100 -O2 -c kernels.hip -o build/kernels.o", "file": "kernels.hip"}]\n' % (t.dir, clang))
    got = once(t, "workdir:%s;open:%s;command:Show the assembly beside the file;isadump;isalabels" % (t.dir, t.path("kernels.hip")))
    t.check("clang's own ISA, headed with its resources", got[0:2], ["ISA: kernels.hip (gfx1100)", "_Z5saxpyifPKfPf:  ; @_Z5saxpyifPKfPf   ; VGPR 4 · SGPR 18 · LDS 0 B · scratch 0 · occ 16"])
    t.check("and its labels in the file", got[-1].split(" | ")[0].split(":")[0], "9")


HIP_PROGRAM = """#include <hip/hip_runtime.h>
#include <cmath>
#include <vector>
__global__ void add(float* a, const float* b, int n) {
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
    stub = os.path.join(t.here, "..", "src", "hipstub")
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


def test_the_kernel_log_of_a_failed_run(t):
    # A stand-in journalctl on the PATH: the driver's fault a second after it is asked for.
    t.write("bin/journalctl", "#!/bin/sh\nnow=$(date +%%s)\necho '{\"__REALTIME_TIMESTAMP\":\"'\"$now\"'000000\",\"MESSAGE\":\"amdgpu 0000:03:00.0: amdgpu: [gfxhub] page fault (src_id:0 ring:24 vmid:8)\"}'\n"
            "echo '{\"__REALTIME_TIMESTAMP\":\"'\"$now\"'100000\",\"MESSAGE\":\"amdgpu 0000:03:00.0: amdgpu: Faulty UTCL2 client ID: TCP (0x8)\"}'\n", 0o755)
    t.env["PATH"] = t.path("bin") + os.pathsep + t.env.get("PATH", os.environ["PATH"])
    t.write("proj/Makefile", "app:\n\t@echo '%s'\n\t@exit 3\nsegv:\n\t@echo 'Segmentation fault'\n\t@exit 3\n" % FAULT)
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
