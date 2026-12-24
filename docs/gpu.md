# GPUs: HIP, ROCm and Triton

HIP and ROCm: each kernel's GPU code beside the source with its registers and occupancy, the project's GPUs, traces across processes and ranks, rocprof-compute's analysis, and memory access checks with Omniprobe.

**Out of the box**, with ROCm installed: clangd reads host and device
code, a HIP project builds from the Build tab, F5 debugs with rocgdb, and
the Profile tab records with rocprofv3. The ISA tab shows the GPU code of
the kernels in the file, compiled with the file's own command.

## The ISA beside a HIP file

"Show the assembly beside the file" on a HIP file (a `.hip` file, or one
whose command compiles HIP: `-x hip`, an `--offload-arch`, hipcc or
amdclang++ as its compiler) opens its **ISA tab**: the GPU's code alone,
for one architecture, named in the tab's title (`ISA: kernels.hip
(gfx90a)`). The file's command is made device-only for it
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

"Show a program's GPU code (ISA)…" does the same for a built program (or
a code object, or a library), on the machine it is on: its code objects
listed (`clang-offload-bundler --list`, or the `.hip_fatbin` section's
bundle), the first's (or `blit.opt.gpu.arch`'s) taken out and
disassembled with its source lines (`llvm-objdump -d -l`), its kernels'
counts from its AMDGPU metadata (`llvm-readelf --notes`): what actually
ran, ROCm's LLVM programs found in `/opt/rocm/llvm/bin` when not on the
PATH.

### Triton kernels

"Show a Triton kernel's GPU code…" (`\dgT`) lists
the kernels in Triton's cache (`$TRITON_CACHE_DIR`, else
`~/.triton/cache`), newest first, by name, architecture, the Python file
and line they were written at, and warps. The one chosen opens as an ISA
tab beside its Python file: Triton's AMDGCN assembly (the `.amdgcn` it
keeps), each instruction tied to the Python line it came from (its
`.loc`), with the same kinds, labels and keys as a HIP file's. Triton
compiles a kernel on its first call, so the program has to have run
once. A kernel compiled for an NVIDIA GPU (its PTX) is said to be one.
(Tested with a cache written as Triton 3 writes it on ROCm, not with
Triton itself.)

### Each kernel's registers and memory

A kernel's heading in the tab has
its counts after it, and its definition in the HIP file has them as a
label at the end of its line (the remarks of the device-only compile, or
of a build whose output has them: a compile given
`-Rpass-analysis=kernel-resource-usage` prints them, and the build's
are read when it ends):

```
_Z5saxpyifPKfPf:   ; VGPR 4 · SGPR 18 · LDS 0 B · scratch 0 · occ 16
```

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
from another lane). blit has words for the families of CDNA's and RDNA's
instructions: waits and barriers (`s_waitcnt` and its counters, RDNA 4's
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
  branches and waits, so that a loop's loads and its waits stand out.
- **a** compiles it for the next architecture the file's command names
  (`--offload-arch=gfx90a,gfx942`); for a program, the next of its code
  objects.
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
the architectures' figures, `c` and `k` the ISA compared, `H` hipify
shown first, `F` a [graphics capture](#graphics-captures), `L` the porting lint, `M` Omniprobe's memory accesses (`O`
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

## Graphics captures

A RenderDoc capture (`.rdc`) opened in blit, from the file tree, `blit
frame.rdc` or **Open a graphics capture…** (`\dgF`), is a Capture tab with
a State tab beside it. Nothing of it is run again, so it needs no GPU, no
driver and no RenderDoc: a capture made on a Windows machine with one GPU
opens on a Mac with another.

The **Capture tab** has the frame's draws, dispatches, clears and copies,
numbered in the order the GPU was given them, in their command buffers,
render passes and the groups the program named, with what each was of
(`36 indices × 2 instances`), and every resource by kind with its name and
size. The **State tab** follows the cursor there:

- **At a draw or a dispatch**: the call and its parameters; what it draws
  into; the pipeline with its shaders; the vertex and index buffers; the
  descriptor sets, textures and constants it reads; the blending, depth
  and other settings; and the calls since the event before it. Pictures of
  the targets and of the textures are under them.
- **At a resource**: how it was made, what it held as the frame started,
  its picture, and each event that uses it. Enter on one goes there.

In both:

| Key | |
|---|---|
| Enter | open or shut the line; on a resource's or an event's name in the State tab, go to it |
| `za` `zo` `zc`, `zR` `zM` | open or shut a line, all of them |
| `]` `[` | the next, the previous draw or dispatch |
| Backspace | in the State tab: back to what was shown before |
| `p`, or Enter on a picture | the picture alone, in a tab of its own: a PNG, or an array of numbers where it is of floats |
| `m`, `f` | the picture's next level, its next layer or face |
| `s` | the shader on the line: its GLSL, the source kept in its SPIR-V, else SPIR-V Tools' disassembly (`spirv-dis`), else its bytes |
| `a` | the AMD profile taken with the capture ([below](#amds-gpu-profiles-rgp)) |
| `yy` | copy the line's value |

What a capture has depends on its API:

| | Draws, passes, groups | State | Pictures |
|---|---|---|---|
| Vulkan, OpenGL | yes | yes | yes |
| Direct3D 11 and 12, as `.rdc` | the calls' names alone | no | no |
| Direct3D 11 and 12, as `.zip.xml` | yes | yes | yes |

RenderDoc's own XML export has every API's parameters: `renderdoccmd
convert -f frame.rdc -o frame.zip.xml -c zip.xml` writes it with a
`frame.zip` of the buffers, and blit opens the `.zip.xml` (keep the two
together).

A picture is what the capture holds: what each resource had **as the frame
started**, or what the program gave it before that. What a target looks
like after a given draw is not in the file. It takes the draws being run
again on a GPU, which RenderDoc does. A resource whose
contents RenderDoc left out, because the frame fills it before it reads it,
says so. Pictures in ASTC, ETC2 and several-plane video formats are not
read, and are named.

## AMD's GPU profiles (RGP)

A Radeon GPU Profiler file (`.rgp`), as AMD's Radeon Developer Panel or
Mesa (`MESA_VK_TRACE=rgp`) writes one, opens in the Trace tab, from the
file tree or with "Open a trace…". So does an `.rdc` that RenderDoc took a
profile with. It is read without a GPU and without AMD's tools.

- **The frame**: its command buffers, its render passes and the program's
  own groups, the pipelines as they were bound, each draw and dispatch from
  when the GPU was given it until its last wave ended, and the barriers
  with what each waited for and which caches it emptied.
- **Each shader engine**: how many waves were at work at once, and a lane
  to each SIMD with its waves. A wave is put down to the last draw or
  dispatch the GPU had been given when it started.
- **The traced waves' instructions**: a profile taken with instruction
  timing has every instruction of the waves on one SIMD (in Mesa,
  `RADV_THREAD_TRACE_INSTRUCTION_TIMING`, on unless it is turned off). Each
  of those waves has a lane: when it issued a vector, scalar, memory or
  other instruction, and where it stood waiting between two of them.

Times are in the shader's clocks. **Show where the GPU's waves waited**
(`\pW`) opens a page of them: the clocks spent issuing and waiting after
each kind of instruction, the longest draws and dispatches with their
pipelines and waves, each shader engine, and the queues' submissions.

The waves of gfx9 (Vega, and the MI series), gfx11 (RDNA 3) and gfx12
(RDNA 4) are read. Of a profile of another generation, RDNA 1 and 2 among
them, the queues' submissions are shown, and it says which it is. A file's
performance counters are named, not shown.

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
