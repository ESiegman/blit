# GPUs: GPU code from every vendor, ROCm and Triton

Each kernel's GPU code beside its source, AMD's, NVIDIA's, Metal's and SPIR-V, with the registers and memory it takes. For HIP and ROCm: occupancy, the project's GPUs, traces across processes and ranks, rocprof-compute's analysis, and memory access checks with Omniprobe.

**Out of the box**, with ROCm installed: clangd reads host and device
code, a HIP project builds from the Build tab, F5 debugs with rocgdb, and
the Profile tab records with rocprofv3. The ISA tab shows the GPU code of
the kernels or shaders in the file, compiled with the file's own command.

## The GPU's code beside its source

"Show the assembly beside the file" on a file written for a GPU opens
its **ISA tab**: the GPU's code alone, each kernel under its name with
what it takes. The title says which code it is:

| File | The tab | Made by |
|---|---|---|
| HIP (`.hip`, or a command that compiles HIP) | `ISA`: AMD's instructions | hipcc or amdclang++ |
| CUDA (`.cu`, or a command that compiles CUDA) | `SASS`: NVIDIA's instructions, or `PTX` | nvcc or Clang, read by nvdisasm |
| Metal (`.metal`, `.metallib`) | `AIR`: Metal's intermediate code | Xcode's compiler, or llvm-dis for a library |
| GLSL (`.comp`, `.vert`, `.frag`, `.glsl` and the other stages) | `SPIR-V` | glslc or glslangValidator |
| HLSL (`.hlsl`) | `SPIR-V` | dxc or glslc |
| Slang (`.slang`) | `SPIR-V` | slangc |
| WGSL (`.wgsl`) | `SPIR-V` | naga or tint |
| OpenCL C (`.cl`) | `SPIR-V` | Clang, with llvm-spirv where it is there |
| a SPIR-V module (`.spv`) | `SPIR-V` | spirv-dis |

All of them work the same: made again each time the file is saved, lines
linked both ways, an instruction's note, the keys, and the comparing
below. Where the file's build has a command for it, that one is used, its
options kept. Where a tool is not there, the tab names it, and the other
kinds of code still show.

**f** in the tab, or "Show another form of the GPU code" (`\dgn`), shows
the code's other form where it has one: CUDA's SASS, then its PTX, then
its SASS again.

"Show a program's GPU code (ISA)…" (`\dgi`) does the same for a built
program, an object file or a library, on the machine it is on. Whose GPU
code is in it is found out from the file.

### HIP

A HIP file (a `.hip` file, or one
whose command compiles HIP: `-x hip`, an `--offload-arch`, hipcc or
amdclang++ as its compiler) is compiled for one architecture, named in
the tab's title (`ISA: kernels.hip (gfx90a)`). The file's command is made device-only for it
(`--cuda-device-only --offload-arch=gfx90a -S -g`, its `-fgpu-rdc` left
out) with clang's resource remarks asked for
(`-Rpass-analysis=kernel-resource-usage`); hipcc is looked for in ROCm's
folders too (`$ROCM_PATH/bin`, `/opt/rocm/bin`). The architecture is
`blit.opt.gpu.arch` in init.lua where it names one, else the first of
those chosen to build for (below), else the command's first; a command
that names none is compiled for `native`, clang's own look at the
machine's GPU, and on a machine with none the tab says so and what to
set. As with the assembly, it is made again each time the file is saved,
and its lines and the file's are linked both ways.

Of a built program (or a code object, or a library), the code objects are
listed (`clang-offload-bundler --list`, or the `.hip_fatbin` section's
bundle), the first's (or `blit.opt.gpu.arch`'s) taken out and
disassembled with its source lines (`llvm-objdump -d -l`), its kernels'
counts from its AMDGPU metadata (`llvm-readelf --notes`): what actually
ran, ROCm's LLVM programs found in `/opt/rocm/llvm/bin` when not on the
PATH.

### CUDA

A CUDA file is one named `.cu`, or one whose command compiles CUDA (nvcc,
`-x cuda`, an `--offload-arch=sm_80`). Its command is made to compile for
one GPU alone:

- **SASS**: nvcc's `-cubin` (or Clang's device-only compile), with
  `-lineinfo` and `-res-usage` added, and the cubin read by
  `nvdisasm -c -gi`, which says where each instruction was inlined from.
- **PTX**: nvcc's `-ptx`, or Clang's `-S`.

The architecture is chosen as HIP's is: `blit.opt.gpu.arch` where it
names one of NVIDIA's (`sm_90`), else the first the command names. **a**
goes on to the next (`-gencode`, `-arch`, `--offload-arch`). The setting
can name one of each vendor's (`"gfx942;sm_90"`): each takes its own.
`-dlto` is left out: code optimized at the link has no SASS before it.

A program's SASS and PTX are taken out of it by `cuobjdump`. One that
holds PTX alone, for the driver to compile as it runs, shows that. The
tools are looked for in `$CUDA_HOME/bin`, `$CUDA_PATH/bin`,
`/usr/local/cuda/bin` and `/opt/cuda/bin` too.

### Metal

A `.metal` file is compiled by Xcode's compiler
(`xcrun -sdk macosx metal -S -emit-llvm`) to AIR, the LLVM IR a Metal
library holds; a `.metallib`'s functions are read out of it by
`llvm-dis` (LLVM's own, from Homebrew say), on any machine. Apple has no
tool that lists the instructions its GPUs run, which the driver makes
from the AIR. A kernel's or a shader's heading says what it is given, by
the names in the source (`kernel: %0 data, %1 n`).

### SPIR-V

The stage of a GLSL file is known by its name (`blur.comp`,
`blur.comp.glsl`), else by what is in it, and the entry point of an HLSL
file from its `[numthreads]`, `[shader]` or the meaning its result is
given (`SV_Target`). SPIR-V has no architectures: what a GPU runs is made
from it by the driver. The program's inputs, buffers and images come
first, under `.module`, with their bindings.

### Triton kernels

Triton compiles a kernel on its first call and keeps every stage of the
compile in its cache (`$TRITON_CACHE_DIR`, else `~/.triton/cache`), so
once the program has run, blit can show them, for AMD's and NVIDIA's GPUs
alike:

- "Show a Triton kernel's GPU code…" (`\dgT`) lists the cache's kernels by
  name, GPU, the Python file and line they are written at, and warps: the
  one the cursor is in first, then its file's, then the newest. The one
  chosen opens beside its Python: its AMD ISA, or its SASS, with the same
  kinds, labels and keys as a HIP or CUDA file's.
- "Follow a Triton kernel through its compile…" (`\dgF`, or `\c3` in a
  Python file that imports Triton) puts a third split between the two,
  with a stage of its IR.

`]p` and `[p` in one of those tabs go to the stage after and the one
before, in the same tab; `\dg]` and `\dg[` do so from the Python, and
`\dgt` lists the stages that Triton kept:

| Stage | File | Read by |
| --- | --- | --- |
| IR as written | `.source` | |
| Triton IR | `.ttir` | |
| Gluon IR | `.glir` | |
| TritonGPU IR | `.ttgir` | |
| LLVM IR | `.llir` | |
| ISA (AMD) | `.amdgcn` | |
| Linked ISA (AMD) | `.hsaco` | llvm-objdump |
| PTX (NVIDIA) | `.ptx` | |
| SASS (NVIDIA) | `.cubin` | cuobjdump and nvdisasm |
| SPIR-V (Intel) | `.spv` | spirv-dis |

A line chosen in the Python, or in any stage, lights what it became in
the others, and going to another stage keeps the cursor on the code of the
same Python line, so one line can be followed from the call that was
written to the instructions the GPU runs. A line with nothing left in a
stage is said to have none. NVIDIA's programs come with Triton, and those
are used when none is on the PATH; a tool that is missing is named in the
tab, and the other stages still open. Where the Python file has changed
since the compile, blit says so: its lines may have moved.

The stages were tested with what Triton 3.9 kept of a real compile for a
gfx942 and an sm_80, without either GPU. Triton's profiler, Proton, is read
too: [Profiles of other tools](debug-and-profile.md).

### Each kernel's registers and memory

A kernel's heading in the tab has
its counts after it, and its definition in the file has them as a
label at the end of its line. They are the compiler's own, or a
program's own record of them. A build whose output has them gives the
labels as well when it ends (a compile given
`-Rpass-analysis=kernel-resource-usage` prints AMD's, nvcc's
`-res-usage` NVIDIA's):

```
_Z5saxpyifPKfPf:   ; VGPR 4 · SGPR 18 · LDS 0 B · scratch 0 · occ 16
_Z6spreadPfi:  ; kernel   ; registers 16 · stack 32 B · constants 364 B
blur:  ; kernel: %0 data, %1 n   ; threadgroup 512 B · buffers 2
main:  ; compute   ; work-group 8×8×1 · shared 1 KB · buffers 2
```

AMD's:

- **VGPR**, **AGPR** and **SGPR**: the vector registers (a lane's), the
  accumulation registers MFMA keeps its results in, and the scalar
  registers (the wave's) the kernel takes. Each wave is given its VGPRs
  in steps (8 on gfx90a and later), so 65 costs as much as 72.
- **LDS**: the bytes of `__shared__` memory a work-group takes.
- **scratch**: bytes of a lane's private memory in VRAM: what did not fit
  in registers (an array indexed at run time, a large local, a spill).
- **spills**: VGPRs and SGPRs spilled (`spills 33v/0s`), each a store and
  a load to scratch where a register would have done.
- **occ**: the occupancy the compiler worked out: the waves a SIMD can
  hold of this kernel, at most 8 (CDNA 2 and 3) or 10 (GCN, CDNA 1) or 16
  (RDNA). Fewer waves hide less of each other's memory waits.

NVIDIA's:

- **registers**: the 32-bit registers a thread takes, of 255, and
  **uniform** those a warp shares. PTX's are **virtual registers**, as
  many as the compiler liked: the GPU's own are given out when SASS is
  made of it.
- **shared**: the bytes of `__shared__` memory a block takes.
- **stack** and **local**: bytes of a thread's private memory, which is
  in the GPU's memory: arrays indexed at run time, and calls.
- **spilled**: bytes written there and read back for want of registers.
- **barriers** and **constants**: the barriers it uses, and the bytes of
  constant memory (its arguments are there).

Metal's and SPIR-V's say what the code itself does: the memory a
threadgroup shares, the **work-group** size, and how many **buffers**,
**textures**, **images** and **samplers** it is given. Their registers are
given out by the driver, so no tool says them.

A kernel that spills or uses scratch has its label in the warning's
colour, in the tab and in the file: the **spill warning**, the one to
look at first when a kernel is slower than its arithmetic says. Where
the counts come from a program's metadata there is no occupancy (the
metadata does not say it): the occupancy calculator (below) works it out.

### The instructions

Each instruction is its name and its operands, its
comment quieter. The line the cursor is on has a note beside it saying
what its instruction does, in a sentence (`s_waitcnt`: "Waits until few
enough memory operations are still outstanding…"); **K** says all of it,
with what its family has to say of its forms (`_dpp`: an operand read
from another lane). blit has words for SASS's, PTX's,
SPIR-V's and AIR's instructions, and for the families of CDNA's and RDNA's: waits and barriers (`s_waitcnt` and its counters, RDNA 4's
`s_wait_*`, `s_barrier`), branches and the exec mask (`s_cbranch_execz`,
`s_and_saveexec`), scalar memory and ALU (`s_load`, `s_mov`, `s_cmp`),
the vector ALU (`v_add`, `v_fma`, `v_cndmask`, `v_cmp`, `v_cvt`,
`v_readfirstlane`, `v_mbcnt`, the shifts and bit operations), the
matrix cores (`v_mfma`, `v_smfmac`, `v_wmma`, `v_accvgpr_*`), LDS
(`ds_read`, `ds_write`, their RDNA names `ds_load` and `ds_store`, the
atomics, `ds_bpermute` and `ds_swizzle`), and global, buffer, flat and
scratch memory (`global_load`, `global_store`, `global_atomic`,
`buffer_load`, `buffer_store`, `flat_load`, `scratch_load`). An
instruction of no family it knows gets no note. `blit.gpu.insns` in
init.lua gives words of your own, by the start of the instructions'
names (the longest that fits wins, yours before blit's):

```lua
blit.gpu.insns.v_mfma_f32_32x32x8 = "Our GEMM's inner step: 64 cycles, 4 in flight hide it."
blit.gpu.insns.s_sleep = "The spin-wait in our queue's back-off."
```

**Keys in the tab** (in Vim's Normal mode, or any time without it):

- **t** tones each kind of instruction in a colour of its own: the
  vector ALU, scalar memory, vector memory, LDS, the matrix cores,
  branches and waits (and what the other vendors call those), so that a
  loop's loads and its waits stand out.
- **a** compiles it for the next architecture the file's command names
  (`--offload-arch=gfx90a,gfx942`); for a program, the next of its code
  objects. SPIR-V and AIR have none.
- **f** shows its other form: CUDA's PTX, or SASS again.
- **d** compares it with the next architecture's: a tab of the two as a
  diff, each with its registers numbered afresh (below).
- **K** what the instruction does, and with a profile of PC samples
  shown, its stalls.
- **]s** and **[s** the next and the previous hottest instruction, by PC
  samples.

### PC samples beside the instructions

With a profile of GPU PC samples
open (rocprofv3's, the Profile tab's *GPU PC samples*) or a thread
trace's instruction statistics (`rocprofv3 --att`), each instruction has
columns before it: its share of the samples (and a bar of it), how many
of its samples issued, and the reason most of them stalled
(`waitcnt`, `arbiter not win`, `ALU dependency`). An instruction with a
twentieth of them or more is in the warning's colour. K on one says each
reason's count and how many issued; on a line of no single instruction,
its source line's instructions together.

### Comparing

Two builds of a kernel seldom differ in their registers
alone, and a diff of them as they are is all register names. These
compare the code with each function's registers numbered in the order
they are first used (`v12` becomes `v0`, `s[4:5]` becomes `s[0:1]`), its
local labels likewise, branch offsets and comments left out, so that only
the instructions that changed are marked:

- "Compare the ISA with its build before": the ISA tab in front against
  what it was before it was last made (the file saved since, or other
  options given).
- "Compare two kernels of the ISA…": two of its kernels chosen, the
  second against the first (a template's two instances, or a kernel and
  its rewrite).
- **d** in the tab: against the next architecture's.

### The occupancy calculator

"Work out a kernel's occupancy…" asks for a
line such as `gfx90a vgpr=128 agpr=0 sgpr=40 lds=16k group=256`,
already filled in with the kernel at the cursor of an ISA tab (or of a
HIP file with its labels) and its architecture; any of it can be changed
to ask "what if" (fewer VGPRs, another work-group size, another GPU).
Its answer, in an *Occupancy* tab: how many waves a SIMD and work-groups
a CU (a WGP on RDNA) run at once, which resource limits them (VGPRs,
SGPRs, LDS or the waves themselves), each resource's own limit and what
it is given (VGPRs in their steps, LDS in blocks of 512 bytes), then the
most VGPRs that allow each count of waves and the most LDS that allows
each count of work-groups, the kernel's own place in each marked. The
limits are those AMD documents for each architecture (and LLVM's AMDGPU
backend uses): wave64 and 512 registers a lane, VGPRs and AGPRs
together, from gfx90a on; gfx908's 256 AGPRs apart; RDNA's 1024 or 1536
VGPRs a lane in wave32 (half that in wave64) with SGPRs that do not
limit; LDS 64 KB a CU (160 KB on gfx950, 128 KB a WGP on RDNA). "Show the
GPU architectures' figures" lists each architecture blit knows (gfx906
to gfx950, gfx1030 to gfx1201) with its family, wave size, SIMDs,
waves, registers, LDS and the products that have it, and under them
rocminfo's view of the project machine's GPUs (compute units, clock,
wave size, waves a CU, LDS, the largest work-group), their architectures
marked in the list.

"Run the static analyzer on the file" and "…on the project" (every file
the `compile_commands.json` has) run Clang's (`--analyze`) where the
compiler is Clang, else GCC's (`-fanalyzer`), in the output terminal: its
warnings are problems, each step of the path it found a note under its
warning.

"Read the optimisation remarks…" reads a `-fsave-optimization-record` file,
Clang's (`.opt.yaml`) or GCC's (`.opt-record.json.gz`), or every one in a
build folder (a HIP program's device's among them, by its GPU): what the optimiser did not do (an
inlining it missed, a loop it did not vectorise) as warnings at their
places, its pass as their code; and every remark, done or not, as a table
by pass. Its loops are marked at their lines, too
([Loops left slow](c-cpp.md#loops-left-slow)).

```lua
-- In init.lua: a system of your own (files that say it is there, its tasks).
blit.build.add("Zig", {
  detect = {"build.zig"},              -- or function(root, files) return true end
  tasks = {
    {name = "Build", cmd = "zig build", default = true},
    {name = "Test", cmd = "zig build test"},
    "zig fmt --check .",                -- a command alone is its own name
  },                                    -- or function(root, files) return {...} end
  first = false,                        -- true: before the built-in ones
})
blit.build.remove("Autotools")          -- a built-in one (or your own) not looked for
blit.map("n", "<leader>t", function() blit.build.run("Test") end)
```

`files` is the folder's entries (`{name =, type = "file" | "dir"}`). A
task's `cwd` (relative to the folder) is where it runs, and its
`problems` which of init.lua's patterns (below) its output is read with.
Its `needs`, `service`, `ready` and `watch` are those of
[`.blit/tasks.json`](build-and-test.md#tasks-that-need-others-and-services).

## The project's ROCm and GPUs

blit keeps a few GPU choices for each project (in its cache, by the
project's folder, until changed), and lays the variables they make over
the project's environment (under [Language servers](code.md#language-servers)): its tasks and
builds, Run, Debug and Profile, the tests, its terminals and clangd all
have them.

- **"Choose the project's ROCm…"** lists the ROCm installs on the
  project's machine (`$ROCM_PATH`, `/opt/rocm`, each `/opt/rocm-*`, ROCm
  10's `/opt/rocm/core-*`), each with its version (its `.info/version`,
  else its folder's name) and where a link really goes. The one chosen
  is pinned: `ROCM_PATH`, `HIP_PATH`, `HIPCXX` (its
  `llvm/bin/clang++`, CMake's HIP compiler), its folder first in
  `CMAKE_PREFIX_PATH`, and its `bin` and `llvm/bin` first on the PATH, so
  that its hipcc, clang, rocgdb and rocprofv3 are the ones found. clangd
  is started again with them (clang finds ROCm's device libraries by
  `ROCM_PATH`). *None pinned* takes them away.
- **"Choose the GPU architectures to build for…"** offers the project
  machine's GPUs (rocminfo's agents, else `amdgpu-arch`'s), each
  architecture blit knows, or several typed (`gfx90a;gfx942`). They are
  given each CMake configure the Build tab runs as
  `-DCMAKE_HIP_ARCHITECTURES` and `-DGPU_TARGETS` (ROCm's libraries' own
  name), after its CMake options (so a build configures again with
  them), and builds that are not CMake's as `HIPARCHS`,
  `HIPCC_COMPILE_FLAGS_APPEND` (`--offload-arch=` each, which hipcc adds
  to every compile) and `PYTORCH_ROCM_ARCH`. The first is the ISA tab's
  architecture where `blit.opt.gpu.arch` names none.
- **"Switch clangd between the host's and the GPU's view of HIP files"**:
  clang compiles a HIP file twice, once for the host and once for each
  GPU, and clangd reads it as the host's compile does, so code under
  `#if __HIP_DEVICE_COMPILE__` (or a `__gfx90a__` branch) is greyed out
  and a device builtin's misuse goes unseen. Switched, clangd is given its
  database with each HIP command made the GPU's compile alone
  (`--cuda-device-only --offload-arch=`, the first architecture chosen
  above, else `blit.opt.gpu.arch`, else the command's first), and
  restarted; switched again, the host's. The database is the active CMake
  configuration's, else the project's own `compile_commands.json` (or
  `build/`'s).
- **"Choose the GPUs the runs see…"** lists the project machine's GPUs
  (rocminfo's), all of them, or several typed (`0,2`); in the Machine
  tab, **Enter** on a GPU's line chooses it alone, and Enter on it again
  all of them. The runs then have `ROCR_VISIBLE_DEVICES` (ROCm's own
  filter, by the GPUs' numbers on the machine) and `HIP_VISIBLE_DEVICES`
  and `CUDA_VISIBLE_DEVICES` numbering what is left from 0, so that a
  program that asks for device 0 gets the GPU chosen; the Machine tab's
  GPUs heading says which.

### Memory accesses (Omniprobe)

"Check the GPU kernels' memory
accesses (Omniprobe)…" asks for the program and its arguments (the Debug
tab's, else the one the build made) and runs it under AMD Research's
[Omniprobe](https://github.com/AMDResearch/omniprobe) memory analysis
(`omniprobe -i -a MemoryAnalysis -t json`) as a task, in the program's
folder. Omniprobe swaps each kernel for an instrumented copy that reports
every access's addresses, so the program is built with its pass plugin
(`-fpass-plugin=OMNIPROBE/lib/plugins/libAMDGCNSubmitAddressMessages-rocm.so`)
and `-g`; a program built without it gets no kernel instrumented, and is
said so. As it ends, each line that wastes something is a warning in the
Problems tab under *Omniprobe: memory accesses*, at its line and column: a
global access not coalesced (`uncoalesced`: "it uses 65,536 cache lines
where 2,048 would do (32×)", a strided or scattered index) and an LDS
access with bank conflicts (`bank-conflict`: lanes waiting on the same
bank), the same line in several dispatches of a kernel summed. A report
opens too (the project's state folder, `gpu/memory-accesses.md`): the
findings, the worst first, then each dispatch's accesses with their cache
lines and runs. "Open an Omniprobe report of the GPU's memory accesses…"
reads a JSON report written before. Omniprobe's device code knows AMD's
data-center GPUs (gfx90a, gfx942: an MI200 or MI300), not the Radeon ones,
and needs a ROCm it supports (7.2 ran it; 10.1 instrumented no kernel).

`\dg` in the command menu has these: `R` ROCm, `a` the architectures,
`p` clangd's view, `g` the GPUs, and `o` the occupancy calculator, `s`
the architectures' figures, `i` a program's code, `n` its other form,
`c` and `k` the ISA compared, `H` hipify
shown first, `L` the porting lint, `M` Omniprobe's memory accesses (`O`
opens a report), `S` a sweep, `l` a value in each lane.

## GPU traces across processes, and GPU memory

"Open a trace…" also reads rocprofv3's CSV output (`--output-format
csv`): any of its files (`PID_kernel_trace.csv`, `…_hip_api_trace.csv`,
`…_rccl_api_trace.csv`, `…_memory_copy_trace.csv`,
`…_marker_api_trace.csv`, `…_memory_allocation_trace.csv`) opens all of
them in its folder, and those of the other processes of the run in the
folders beside it (rocprofv3's `%hostname%/%pid%`), on one timeline. A
multi-GPU job run as `mpirun -np 8 rocprofv3 --kernel-trace
--hip-runtime-trace --rccl-trace --memory-allocation-trace
--output-format csv -d out -- ./train` is read from any one of its files:

![rocprofv3's trace: HIP calls, markers, kernels on the GPU's queue and copies, one dispatch's fields read out](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/gputrace.png)

- **RCCL collectives**, first: a lane for each process with its RCCL
  calls (`ncclAllReduce`, `ncclAllGather`...), so a rank that comes late
  to a collective, or spends longer in it, stands out against the
  others. The link traffic between GPUs is not in rocprofv3's CSV, and is
  not shown.
- **Each process**: its threads' HIP, RCCL and marker calls, its GPUs'
  queues with their kernels (a kernel's VGPRs, SGPRs, LDS, scratch,
  work-group and grid in its fields), its copies, and a counter lane for
  each GPU's memory in use (MiB) over time, from its allocations and
  frees.

**Show the trace's GPU memory** (`\pM`) opens what the allocations came
to in the Docs tab: for each process, its allocations and frees, each
GPU's peak in use and what was left at exit, and what was never freed,
largest first, with its address, size, GPU and the call that allocated it
(`hipMalloc`, `hipMallocManaged`..., by its correlation id). (Read from
CSV files written to rocprofv3's documented columns, not from a real
multi-GPU run.)

A trace tab's time cursor can be shared with the other tabs that show
time (waves, other traces, a board's serial and RTT logs): **Align this
tab's time with the shared cursor** or **Link this tab's time cursor (on
or off)**, as [One time cursor across
tabs](embedded.md#one-time-cursor-across-tabs) says.

## The Compute tab

A rocprof-compute analysis database (`rocprof-compute analyze
--output-format db`) opens as its report, in a tab named "Compute:" and
the workload. The heading gives the GPU and its arch, the partition
modes, and ROCm's and rocprof-compute's versions, then the kernels,
dispatches and GPU time. Under it is the kernel list, the most time first:
each kernel's share of the GPU time with a bar, its dispatches, and its
total and mean time, with the least and most when there is room. Its first
row is all kernels, the workload's own values. Under the list are the
report's blocks, each with its tables, in rocprof-compute's order. Each
table's columns are the values the database holds for it (Avg, Min, Max,
Peak, and so on). A Percent of Peak column has a bar. Where the database
holds a value and its peak but no percent of it (rocprof-compute 3.9's
don't), the percent is worked out from them, as rocprof-compute's report
shows it.

| | |
|---|---|
| The kernel list | `j` / `k` choose a kernel, and the blocks follow it; `gg` / `G` the first and last |
| The blocks | Tab or Enter moves between the list and the blocks; `j` / `k` a metric; a number key jumps to that block (`2` speed of light); `]` / `[` the next and previous block |
| Description | `K` on a metric shows its description from the database; `K` again or Esc hides it |
| Memory chart | `3` goes to it; there, `j` / `k` choose a metric or an arrow, Enter goes to its row in block 3's table, `K` shows its description |
| Roofline | `4` goes to it; there, `j` / `k` choose kernels, `l` shows one memory level's points (then the next, then all), `t` the next data type |
| Copy | `y` the metric's row, or the kernel's whole name |
| Compare | `b` compares with another workload; `t`, while compared, shows only the metrics that changed, and again all |
| Tables | Backspace shows the database's tables, as any database's, and Backspace there comes back; `:` asks it in SQL |

Block 3 is the memory chart, drawn from the layout rocprof-compute stores
with the analysis (from its schema 2.4.0): the compute units, the caches,
the fabric and memory as blocks in columns, a block above or below the
grid where the GPU has one (xGMI), the hit rates and utilisations with
bars, and the traffic between them as arrows with their values, coloured
by kind (read, write, atomic). It shows the chosen kernel's values. Block
3's own table follows it. A database without a layout (older ones) shows
block 3 as that table alone.

Block 4 is the roofline, when the analysis has one (`rocprof-compute
profile --roofline`). Both axes are log scales: arithmetic intensity in
FLOPs per byte along the bottom, GFLOP/s up the side (GOP/s for integer
types). The bandwidth ceilings the roofline benchmark measured slope up
to the peaks, and the VALU and MFMA peaks for one data type run flat
(FP32 first, as rocprof-compute draws it). MALL is measured but not
drawn, as in rocprof-compute's own plot. Each kernel has a point at
each memory level (HBM, L2, L1, LDS), coloured by level. The chosen
kernel's points are ringed. Point at a point to see its kernel, level,
intensity and rate on the bottom row; click it to choose that kernel. The
picture is drawn on a thread of its own, at the tab's width and as tall
as the blocks have room for.

The blocks come from the database's metric definitions, so a metric a
newer rocprof-compute adds shows up as it is. A schema version this
reader wasn't written for is named in the heading, and what it knows is
shown. Another machine's database is asked there, as any database is.
The chosen kernel's values are read on a thread of their own.

### Comparing runs

A database of several workloads (`rocprof-compute
analyze -p A -p B`) shows the last, compared with the first as its
baseline, as rocprof-compute compares them. The heading says "against"
the baseline, with its GPU time and the change. The kernel list gives each
kernel's baseline time and the change in place of the least and most,
kernels matched by name ("none" for one the baseline didn't run; the
heading counts those only in the baseline). Each table gains three
columns for its first value column (Avg, or Value): the baseline's value,
the change, and the change in percent. A change under 2% is drawn muted,
and `t` leaves only the metrics that changed (and the blocks that have
any), then all again.

`b` chooses what to compare with: another workload in the database, no
baseline, or a workload folder beside the database (the GPU counters kind
keeps each run's, `profiles/gpu/NAME/workload`), each with its GPU's
arch, "(another GPU)" when it isn't this one's. A folder chosen is
compared by rocprof-compute's `analyze -p THAT -p THIS --output-format db`
on the database's machine, with `blit.gpu.engines`' `analyze` command
there; the database it makes, `THIS-vs-THAT.db` beside the others, opens
in a tab of its own. rocprof-compute compares workload folders, so a
database whose own folder isn't beside it can be compared with its own
workloads only, and blit says so.
