# GPUs: GPU code from every vendor, ROCm and Triton

Each kernel's GPU code beside its source, AMD's, NVIDIA's, Metal's and SPIR-V, with the registers and memory it takes. For HIP and ROCm: occupancy, the project's GPUs, traces across processes and ranks, rocprof-compute's analysis, memory access checks with Omniprobe. NVIDIA's Nsight Systems and Nsight Compute reports and a cluster's OTF2 traces open too. CUDA programs are debugged with cuda-gdb and checked with compute-sanitizer. Omniprobe, and races between the CPU and the GPU found. CUDA, HIP and SYCL graphs and a frame's command buffers as diagrams, and what the GPUs sent each other over which link.

**Out of the box**, with ROCm installed: clangd reads host and device
code, a HIP project builds from the Build tab, F5 debugs with rocgdb, and
the Profile tab records with rocprofv3. The ISA tab shows the GPU code of
the kernels or shaders in the file, compiled with the file's own command. With the
CUDA toolkit, F5 debugs a CUDA program with cuda-gdb: its
[warps, lanes and registers](debug-and-profile.md#hip-and-cuda-kernels) are
shown as rocgdb's waves are.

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
machine's GPU, which the tab is then named for (with a card beside a
processor's own GPU, the card); on a machine with none
the tab says so and what to set. As with the assembly, it is made again each time the file is saved,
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
- "Follow a Triton kernel through its compile…" (`\dgP`, or `\c3` in a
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
  in steps (8 on the Instinct GPUs from gfx90a to gfx950, 16 on gfx1250),
  so 65 costs as much as 72.
- **LDS**: the bytes of `__shared__` memory a work-group takes.
- **scratch**: bytes of a lane's private memory in VRAM: what did not fit
  in registers (an array indexed at run time, a large local, a spill).
- **spills**: VGPRs and SGPRs spilled (`spills 33v/0s`), each a store and
  a load to scratch where a register would have done.
- **occ**: the occupancy the compiler worked out: the waves a SIMD can
  hold of this kernel, at most 8 (CDNA 2 to 4), 10 (GCN, CDNA 1), 16 (RDNA 2
  and later, CDNA 5) or 20 (RDNA 1). Fewer waves hide less of each other's memory waits.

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
and CDNA 5's `s_wait_*`, `s_barrier`, named barriers), branches and the exec mask (`s_cbranch_execz`,
`s_and_saveexec`), scalar memory and ALU (`s_load`, `s_mov`, `s_cmp`),
the vector ALU (`v_add`, `v_fma`, `v_cndmask`, `v_cmp`, `v_cvt`,
`v_readfirstlane`, `v_mbcnt`, the shifts and bit operations), the
matrix cores (`v_mfma`, `v_smfmac`, `v_wmma`, `v_accvgpr_*`), LDS
(`ds_read`, `ds_write`, their RDNA names `ds_load` and `ds_store`, the
atomics, `ds_bpermute` and `ds_swizzle`), and global, buffer, flat and
scratch memory (`global_load`, `global_store`, `global_atomic`,
`buffer_load`, `buffer_store`, `flat_load`, `scratch_load`), with what
CDNA 5 adds: loads straight to LDS, the tensor data mover, a cluster's
loads. An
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
- **]w** and **[w** the next and the previous thing found in the kernels
  ([below](#deadlocks-spills-and-threads-that-part)), said in full.

### Deadlocks, spills and threads that part

blit reads the code in an ISA tab (AMD's, and NVIDIA's SASS and PTX) and
follows which registers differ between a kernel's threads. It marks three
things there and after the source's lines, while the tab is open:

- **A barrier that some threads never reach**, so that the others wait for
  ever: one inside an `if` that depends on `threadIdx`, in a loop that some
  threads leave earlier, or in a function that only some of them call. A
  barrier that threads can end before, and two halves of a block that each
  wait at a barrier of their own, are marked in words of their own.
- **A line that needs more registers than the kernel has**, so that values
  are kept in memory and read back: how many are wanted there and how many
  there are, and at which lines the values were made. A mark is on those
  lines too. (PTX has registers without end, so spills are in SASS only.)
- **Where a warp's threads part** (AMD: a wave's lanes), in a quieter
  colour: what the condition depends on, and how many instructions the warp
  then takes one after the other. This is often as it should be, so it is
  no warning after the line.

"Check the file's GPU kernels (divergence, barriers, spills)" (`\dgX`)
opens the tab if there is none and lists all of them in the Problems tab,
the lines they depend on as notes under each. The list is made again each
time you save the file. With the ISA tab of a program in front, it checks
the program's kernels.

A branch that all threads of a block take alike (on an argument, or on
`blockIdx`) is not marked. What a value read from memory depends on is
judged by its address alone, so two threads that read different places
count as different even where your data makes them equal. AMD code
compiled with `-O0` keeps its variables in memory, where they cannot be
followed: blit says which kernels it did not check. Code of SPIR-V and
Metal is not the GPU's own yet and is not checked.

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
  its rewrite). The second may be a kernel of any other ISA tab that is
  open: those are listed after this tab's own, each with its tab's name.
- **d** in the tab: against the next architecture's.

### The occupancy calculator

"Work out a kernel's occupancy…" asks for a
line such as `gfx90a vgpr=128 agpr=0 sgpr=40 lds=16k group=256`,
already filled in with the kernel at the cursor of an ISA tab (or of a
HIP file with its labels) and its architecture; any of it can be changed
to ask "what if" (fewer VGPRs, another work-group size, another GPU).
Where the architecture is `native` and nothing is compiled yet to say
which GPU that is, the GPU is chosen from a list first.
Its answer, in an *Occupancy* tab: how many waves a SIMD and work-groups
a CU (a WGP on RDNA and CDNA 5) run at once, which resource limits them (VGPRs,
SGPRs, LDS, the waves themselves, or the barriers a unit has for
work-groups of more than one wave), each resource's own limit and what
it is given (VGPRs and LDS in their steps), then the
most VGPRs that allow each count of waves and the most LDS that allows
each count of work-groups, the kernel's own place in each marked. The
limits are those AMD documents for each architecture and LLVM's AMDGPU
backend uses:

| | waves a SIMD | VGPRs a lane, a SIMD's (a wave's most) | LDS a unit (a work-group's most) |
|---|---|---|---|
| GCN, CDNA 1 | 10, of 64 lanes | 256 (256); gfx908 has 256 AGPRs apart | 64 KB a CU (64 KB; gfx6 32 KB) |
| CDNA 2 and 3 | 8, of 64 | 512 (512), VGPRs and AGPRs together | 64 KB a CU (64 KB) |
| CDNA 4 | 8, of 64 | 512 (512), together | 160 KB a CU (160 KB) |
| CDNA 5 | 16, of 32 | 1,024 (1,024) | 320 KB a WGP (320 KB) |
| RDNA | 16, of 32 or 64; RDNA 1 20 | 1,024 or 1,536 (256); half in waves of 64 | 128 KB a WGP (64 KB); gfx1310 192 KB (192 KB) |

"Show the GPU architectures' figures" lists every AMD architecture that
ROCm's or LLVM's compiler has a name for, gfx600 to gfx1310 and the generic
targets (`gfx11-generic`), with its family, wave size, SIMDs,
waves, registers, LDS and the products that have it. gfx1250 is the
Instinct MI455X and MI450X. Where neither AMD nor LLVM names a product, the
list says so. Above them is rocminfo's view of the project machine's GPUs (compute units, clock,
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
by pass. With a profile open in the Profile tab that has time on any of
those lines, both begin with the hottest: a remark weighs what its line
does, one at a loop's first line what the whole loop does, and the table
has the share in a column of its own. (With none, the counts of a compiler
that had a profile, PGO's, order them.) They are ordered as they are read:
read them again after another profile. Its loops are marked at their lines, too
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
  architecture blit knows (all that ROCm's and LLVM's compilers have), or several typed (`gfx90a;gfx942`). They are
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
  (rocminfo's and nvidia-smi's), all of them, or several typed (`0,2` for
  AMD's, `nvidia:0,2` for NVIDIA's); in the Machine
  tab, **Enter** on a GPU's line chooses it alone, and Enter on it again
  all of them. For AMD's, the runs then have `ROCR_VISIBLE_DEVICES` (ROCm's own
  filter, by the GPUs' numbers on the machine) and `HIP_VISIBLE_DEVICES`
  and `CUDA_VISIBLE_DEVICES` numbering what is left from 0; for NVIDIA's,
  `CUDA_VISIBLE_DEVICES` with nvidia-smi's numbers and
  `CUDA_DEVICE_ORDER=PCI_BUS_ID`, which makes CUDA number them the same
  way. Either way a program that asks for device 0 gets the (first) GPU
  chosen; the Machine tab's GPUs heading says which.

### Memory errors and races

"Check a GPU program for memory errors and races…" (`\dge`) asks for the
program and its arguments (the Debug tab's, else the one the build made)
and runs it under its vendor's checker as a task, on the project's machine.
What it finds is in the [Problems tab](build-and-test.md#building) as it
comes, at the kernel's line, the same error in many threads one row with
how many.

- **CUDA**: `compute-sanitizer` of the CUDA toolkit (on the PATH, in
  `$CUDA_HOME/bin`, `$CUDA_PATH/bin`, `/usr/local/cuda/bin` or
  `/opt/cuda/bin`). A list asks what to check for: *memcheck* (accesses out
  of bounds, misaligned or freed, leaks, failed API calls), *racecheck*
  (threads racing for shared or global memory), *initcheck* (memory read
  before it is written), *synccheck* (barriers some threads never reach).
  Compile with `-lineinfo` (or `-g -G`) for the lines; an error without one
  is a problem with no place.
- **HIP**: AddressSanitizer, which is built into the program:
  `-g -fsanitize=address -shared-libsan` and a target with `xnack+`
  (`--offload-arch=gfx90a:xnack+`). blit runs it with `HSA_XNACK=1` and
  with ROCm's own libraries built so loaded first (`LD_PRELOAD`: the
  runtime and HIP, which is what prints a kernel's report). From ROCm 10 on
  those are packages of AMD's own for each GPU (`amdrocm-asan10.1-gfx942`;
  10.1 has them for gfx942 and gfx950), installed as a ROCm beside the other
  (`/opt/rocm/core-asan-10.1`); before it they are in `/opt/rocm/lib/asan`.
  Installing the packages also points `/opt/rocm`'s links at that ROCm,
  which has no headers: `update-alternatives` sets them back to
  `core-10.1`, and blit finds the others where they are. A program built
  without AddressSanitizer is said to be, with these flags, and a machine
  without the libraries is told which packages have them. AMD's Instinct
  GPUs have such a target (gfx1250 needs no `xnack+`: its compiler takes no
  other form); Radeon RX 6000 and later have none, so nothing
  checks a kernel's memory there.

The same reports are problems wherever a task or a run configuration prints
them, as one that runs `compute-sanitizer` by itself.

### A memory access worked out

**Work out a GPU memory access…** (`\dgB`) says what an array access costs
with nothing run and no GPU needed. With the cursor on one (`tile[col][row]`),
it reads the array's type and memory from its declaration and follows the
names in its index to where they are set, in CUDA, HIP, OpenCL, SYCL, GLSL,
HLSL and Metal. What it found is shown to be changed before it is worked out:

```
nvidia shared float[x * 32 + y] block=32,32 read
```

- the GPU: `nvidia`, `cdna3` (MI100 to MI325X), `cdna4` (MI350), `cdna5`
  (MI455X), `rdna`, `gcn`, `intel`, or an architecture (`gfx942`). It starts as the last one used, else the project's,
  else the machine's own, as ROCm names it (a card before a processor's
  graphics). With none of them it is `nvidia`, but for a `.hip` file, where
  which AMD GPU is asked first;
- `shared` (LDS, SLM, threadgroup memory) or `global`;
- the type (or its bytes) and the index, where `x`, `y` and `z` are the
  thread's place in its block, and `dx`, `dy`, `dz` the block's size;
- `block=` the block's size, `read`, `write`, `atomic` or `swap` (a compare
  and swap), `base=` the array's first byte, and a value for each other name
  (`N=1024`). A name the code does not set is left as `N=?` to fill in.

For shared memory it gives the bank conflicts of each warp (wavefront,
sub-group): the passes more than the least, as NVIDIA's Nsight Compute, AMD's
`SQ_LDS_BANK_CONFLICT` and Omniprobe count them. For global memory it gives
the cache lines and sectors touched and how many would do. Then the stride,
how many lanes want each bank, the changes that would cost less, each worked
out the same way (a row one element longer, padding, x and y turned round), and
what other strides cost on that GPU.

The model gives the counts measured on an MI210, an MI350X and NVIDIA's GPUs
for the patterns published, and those an MI300X's own counter gave for 31
reads, writes and atomics, and for gfx1250 the cycles of the model AMD timed
on one (in its rocjitsu). For RDNA, GCN and Intel only the banks are published;
how they serve accesses over 4 bytes is assumed, and the page says so, as it does for
atomics, which are known for AMD's CDNA alone. For gfx1251, gfx1260 and
gfx1310 nobody has published how LDS serves its lanes: blit says so and gives
no count.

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
lines and runs, and how many were left out: Omniprobe knows no line for an
access of code built without `-g`, and gives up on one through a pointer
whose lanes were in several memories at once. "Open an Omniprobe report of the GPU's memory accesses…"
reads a JSON report written before. Omniprobe lists the Instinct GPUs
(gfx90a, gfx942 and others) and some Radeon ones as its own; blit has run it on an MI300X. It
needs a ROCm it supports: with 7.2 it worked, and with 10.1 it built but
instrumented no kernel, as it does not see the queues ROCm 10's HIP makes. blit
says so when a report is empty.

### Races between the CPU and the GPU

A launch or an asynchronous copy returns at once. A program that then
reads the result, or changes the input for the next step, without waiting
is right only as long as the GPU happens to be fast enough. "Find races
between the CPU and the GPU" (`\dgC`) finds those places in a HIP or CUDA
program: two accesses to memory the two share, one of them a write, with
nothing that makes the later wait for the earlier. The order they came in
on this run does not matter, so a race is found though the run went well.

The program is the Debug tab's (F5's), with its arguments, or the one the
build made. It is built again in a folder of its own, so your own build
stays as it is:

- A **CMake** project is configured once more with the options of the
  build folder it is in, and built there.
- For **anything else** (a Makefile, one line of hipcc or nvcc), blit asks
  for the command that builds it and runs that in a copy of the folder.
  Give one that builds from the start (`make -B`) and that finds its
  compilers on the PATH, as blit puts its own steps in front of them there.

It then runs in a terminal tab, on the project's machine if the project is
on another one. Each race is a problem in the Problems tab, under *Races
between the CPU and the GPU*, at the line that should have waited. Under it
are the other place (where the kernel was launched, and the line in the
kernel that reads or writes) and where the memory was made. The message
names the wait that is missing, by what the two are:

| The two | The wait |
|---|---|
| A kernel, copy or fill, then the CPU | `hipStreamSynchronize` with that stream, or `hipDeviceSynchronize` for the default one; `hipEventSynchronize` where an event was recorded after it already; for a copy, also the copy that waits (`hipMemcpy`) |
| Work on one stream, then on another | An event recorded on the first (`hipEventRecord`), and `hipStreamWaitEvent` on the second |
| A thread that waits, and another that reads | Something between the two threads: a join, a condition variable, an atomic stored with release and loaded with acquire |
| The CPU, then a kernel another thread launches | The same, before the launch |

CUDA's names are given for a CUDA program. A page opens with each race's
two accesses, the calls that led to them, and how much the run did; "Show
the races between the CPU and the GPU" (`\dgV`) opens it again.

Two checkers can look, and "Find races between the CPU and the GPU with…"
(`\dgW`) chooses:

- **blit's recorder** (the first command's) needs nothing installed but the
  compilers the project uses, with their ThreadSanitizer (GCC's libtsan,
  Clang's compiler-rt), on Linux. The CPU's code is compiled with
  ThreadSanitizer, and a file blit links in tells it what the GPU is given,
  each stream as a thread of its own. What a kernel reads and writes is read
  from the compiler's text for the GPU (LLVM IR from hipcc and Clang, PTX
  from nvcc). It counts from the pointer a kernel is given to the end of
  that buffer, so a program where the CPU works on one half of a buffer
  while a kernel works on the other is listed too. Where a kernel's code
  cannot be read, its arguments' types say (a `const` pointer is read,
  another is read and written), and the race is a warning.
- **[Scabbard](https://github.com/LLNL/Scabbard)**, LLNL's, sees each
  address a kernel uses, in HIP programs on AMD GPUs. It needs ROCm 6.1.2 or
  later and a project that builds with `-fgpu-rdc`. blit looks for it in
  `blit.opt.gpu.scabbard_path` (the folder with `libinstr.so`), then
  `$SCABBARD_PATH`, then ROCm's own `scabbard` folder.

Only what the run did is checked, so run the part of the program you have
doubts about. After a race is found on some bytes, later ones on the same
bytes are not, so check again after a fix. Graphs (`hipGraphLaunch`) are
not followed, and the page says so where a program uses one. "Open a report
of races between the CPU and the GPU…" (`\dgE`) reads the report of a run
made elsewhere: `races.jsonl` from the run's folder, or what Scabbard wrote.
Races between the threads of one kernel are another matter: these commands
do not look inside a kernel.
### Precision and repeatability

A kernel's results in half precision, bfloat16 or 8-bit floats can be
compared with those in full
([Results in lower precisions](debug-and-profile.md#results-in-lower-precisions)),
and a program that gives another result each time is run again and again to
find the first kernel whose result changes
([The first step that changes from run to run](debug-and-profile.md#the-first-step-that-changes-from-run-to-run)).

`\dg` in the command menu has these: `R` ROCm, `a` the architectures,
`p` clangd's view, `g` the GPUs, and `o` the occupancy calculator, `s`
the architectures' figures, `i` a program's code, `n` its other form,
`B` a memory access worked out, `c` and `k` the ISA compared, `X` its
deadlocks, spills and divergence, `H` hipify shown first, `F` a
[graphics capture](#graphics-captures), `L` the porting lint, `e` memory
errors and races, `M` Omniprobe's memory accesses (`O`
opens a report), `C` races between the CPU and the GPU (`W` with a
checker you choose, `V` those found, `E` a report opened), `S` a sweep, `l` a value in each lane.

## GPU traces across processes, and GPU memory

"Open a trace…" also reads rocprofv3's CSV output (`--output-format
csv`): any of its files (`PID_kernel_trace.csv`, `…_hip_api_trace.csv`,
`…_hsa_api_trace.csv`, `…_rccl_api_trace.csv`, `…_memory_copy_trace.csv`,
`…_marker_api_trace.csv`, `…_memory_allocation_trace.csv`) opens all of
them in its folder, and those of the other processes of the run in the
folders beside it (rocprofv3's `%hostname%/%pid%`), on one timeline. A
multi-GPU job run as `mpirun -np 8 rocprofv3 --kernel-trace
--hip-runtime-trace --rccl-trace --memory-allocation-trace
--output-format csv -d out -- ./train` is read from any one of its files:

![rocprofv3's trace: HIP calls, markers, kernels on the GPU's queue and copies, one dispatch's fields read out](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/gputrace.png)

- **RCCL collectives**, first: a lane for each process with its RCCL
  calls (`ncclAllReduce`, `ncclAllGather`...), so a rank that comes late
  to a collective, or spends longer in it, stands out against the
  others. What the GPUs copied to each other is [a track for each
  pair](#what-the-gpus-sent-each-other).
- **Each process**: its threads' HIP, RCCL and marker calls, a group for
  each of its GPUs with its queues and their kernels (a kernel's VGPRs,
  SGPRs, LDS, scratch, work-group and grid in its fields), its copies, a
  lane for each direction, and a counter lane for each GPU's memory in
  use (MiB) over time, from its allocations and frees. In a run of one
  process the GPUs and the copies stand beside it, as they do in a rocpd
  database.

What those allocations and copies came to is worked out from any trace that
has them: [GPU memory over a trace](#gpu-memory-over-a-trace).

A trace tab's time cursor can be shared with the other tabs that show
time (waves, other traces, a board's serial and RTT logs): **Align this
tab's time with the shared cursor** or **Link this tab's time cursor (on
or off)**, as [One time cursor across
tabs](embedded.md#one-time-cursor-across-tabs) says.

### GPU memory over a trace

Three commands say the same of a trace whoever wrote it. They need its
allocations and copies recorded:

| Trace | Allocations | Copies |
|---|---|---|
| rocprofv3, as CSV files or a rocpd database | `--memory-allocation-trace` | `--memory-copy-trace` |
| Nsight Systems | `--cuda-memory-usage=true` | `--trace=cuda` |
| PyTorch's profiler, on either | `profile_memory=True` | always there |

With `--hip-trace` (or `--trace=cuda,nvtx`) too, each is named by the call
that made it, and by the marked ranges (ROCTx, NVTX) around that call.

**Show the trace's GPU memory** (`\pM`) plots each GPU's memory in use, with
where the most was, and under it the holes: memory freed between two
blocks still held, all of them together and the largest one. The lines above
say what was never freed and what keeps growing. `t` opens the details
in a tab: the peaks, who keeps growing (a call in `step 3` and in `step 4`
is one place), and each block that was never freed, largest first, with its
address, size and the call that allocated it, and those AMD's profiler says
failed, which hold nothing. `]` and `[` go to the next GPU's
memory and back, where there are several.

An allocator that keeps its memory can fill a hole only with something
smaller, so holes that add up while the largest stays small are memory it
cannot use. PyTorch's traces show that of its own allocator. What `hipFree`
or `cudaFree` gives back to the driver is not lost that way.

**Show the GPU's memory at the trace's cursor as a map** (`\pG`) draws the
blocks and holes by address, as [the live heap
map](debug-and-profile.md#a-live-heap-map) does, with its keys: each block in the
colour of who allocated it, what keeps growing in red. It follows the
trace's cursor, so with the two side by side it changes as you move. `,` and
`.` move the cursor to the change before and after, `m` to where the most
was in use, and `p` shows the next GPU's memory (or the host's).

**Show the trace's copies that could overlap with work** (`\pV`) lists the
copies between the GPU and the host that ran while no kernel did, by the
call that asked for them, with what could be saved at most. A GPU copies
with engines of its own, in both directions, while it computes: the next
step's data can come over while this step runs. The first row opens
all of them as a page, with why each ran alone (the call waits for the copy,
the host's memory is not pinned, the kernels are behind it in its stream,
nothing was launched until it was over) and what to do about it. Any other
row goes to the longest of its copies in the trace. A copy to the GPU is held
against the kernels before it and one from it against those after, so
the figure is the most there is to save: whether they use the same data, only
the program knows.

## What the GPUs sent each other

A trace of a program on several GPUs has a group **GPU links**: a track for
each pair and direction that copied anything, named with the link that joins
the two (`0 → 1 · NVLink ×12`), and under it the GB/s over time,
all copies under way at once added up. A copy's fields say its size, its
speed and how much of the link that is. `f` on the call that started a copy
goes to it there too. (Speeds are in 10⁹ bytes a second, as the links' makers count
them; sizes in units of 1,024.)

**Show what the trace's GPUs sent each other** (`\pD`) draws the whole of
it, or of the range chosen in the trace (`v`): the GPUs, the link between
each two, and what went each way over it, how fast while a copy was under
way and what share of the link that took (red from 80%). Enter on a link
goes to its largest copy in the trace. `t` opens the numbers as a table:
sizes, copies, busy time, mean and peak.

These traces have it:

| | Copies between GPUs | The links' own counters |
|---|---|---|
| Nsight Systems | yes, and unified memory's page migrations | NVLink, with `--gpu-metrics-devices=all` |
| rocprofv3's rocpd database (`--output-format rocpd`) | yes | no |
| rocprof-sys's rocpd database | yes | XGMI, as GB/s |
| rocprofv3's CSV | when, but not how large | no |

A collective library's kernels (NCCL's, RCCL's) write to the other GPU
themselves, with no copy: that shows in the counters alone.

**Which link** joins two GPUs, and what it carries, is taken from the first
of these that says it:

1. The trace: a rocpd database lists each GPU's XGMI and PCIe links.
2. `gpu-links.HOST.txt` or `gpu-links.txt` beside the trace: what NVIDIA's
   or AMD's tool printed on the machine it ran on.
3. The tools themselves, where blit has the trace on the machine it ran on.

For a trace looked at somewhere else, save the links once:

```bash
# NVIDIA
(nvidia-smi topo -m; nvidia-smi nvlink -s;
 nvidia-smi --query-gpu=index,pci.bus_id,pcie.link.gen.max,pcie.link.width.max --format=csv,noheader) > gpu-links.txt
# AMD
amd-smi topology --json > gpu-links.txt
```

The GPUs of a rocprofv3 or rocprof-sys trace have ROCm's numbers, as in the
Machine tab: rocprofiler's own ("Agent 1") count the processors too.

Where none says it, the copies are shown without their link, and the page
says so. The readers were written to the tools' documented output and
their source; amd-smi's was also read on a machine with a card and a
processor's own graphics, not on one with several cards.

## GPU graphs and command buffers

Work that a program hands a GPU as a whole, a graph or command buffers, as a
diagram: what must wait for what, and what may run at the same time.

- **CUDA, HIP and SYCL graphs**: the `.dot` file each prints.
- **A frame's command buffers**: a RenderDoc capture's, Vulkan's (`.rdc`)
  and Direct3D 12's (`.zip.xml`).

**Show a GPU graph or a frame's commands as a diagram…** (`\dgj`) draws the
`.dot` file or the capture in front, or asks for one. In a capture's tabs
`g` does it. A `.dot` of any of the three is drawn this way by **the
preview** too, and again as the file changes. To print one:

```cpp
cudaGraphDebugDotPrint(graph, "graph.dot", cudaGraphDebugDotFlagsVerbose);  // CUDA
hipGraphDebugDotPrint(graph, "graph.dot", hipGraphDebugDotFlagsVerbose);    // HIP
graph.print_graph("graph.dot", true);  // SYCL's command_graph, before finalize()
```

All are drawn the same way: a box for each kernel, copy, fill, draw, wait
and host function, its shape its kind, with its size (a kernel's grid, a
copy's bytes); a frame around each queue and command buffer. The thick
arrows are the longest chain: no GPU runs the graph in fewer steps. A dotted
arrow says what the others already say. Under the name are how many of each
there are, and the most that are equally far from the start, about how many can
run at once. Enter goes into a graph that is a node of another, else to the
node's line in the file, or to the event in the Capture tab; Backspace goes
back out. A graph of more than thirty nodes is drawn as groups to go
into.

A frame's arrows are what the program said: pipeline barriers, events,
semaphores, fences, waits for a queue to be idle, and a render pass's own
dependencies. Two passes with no arrow between them may run
at the same time or in either order, whatever the order they were recorded in.
OpenGL and Direct3D 11 have no command buffers (the driver keeps the order),
and blit says so.

## Nsight Systems traces

"Open a trace…" reads an Nsight Systems recording: the SQLite file that
`nsys export --type sqlite` writes, or the `.nsys-rep` itself (or a
`.qdrep`). NVIDIA's viewer is not needed. The Trace tab shows, by process:

- **Each thread's calls**: CUDA, MPI, OpenMP, OpenACC, the operating
  system's and any other library's nsys traced, each kind named in the
  span at the cursor. A CUDA call is joined to the kernel or copy it
  started: `f` goes from one to the other.
- **NVTX ranges and marks**, nested as they were pushed, with their
  domains and categories.
- **The GPUs**: each stream's kernels (with their grid, work-group and
  memory), copies with their sizes and directions, fills, and page
  faults, and the memory in use over time
  ([more of it](#gpu-memory-over-a-trace)).
- **CPU samples**, each thread's, and the GPU, SoC and network card
  metrics nsys sampled, as counters.

A `.nsys-rep` is in a format that only nsys reads. If an export of it with
the same name is beside it and is no older, blit opens that. Otherwise
blit runs `nsys export` on the machine that has the file (nsys from the
PATH, from CUDA's folder or from Nsight Systems' own) and keeps what it
makes in blit's cache there, so it is made once; exports not opened for two weeks
are deleted. Where nsys is missing, blit says so, and gives the command that
makes the export on a machine that has it.

A report and its export hold the recorded process's whole environment,
passwords and tokens in it included: look before you share one.

### Many ranks

`mpirun -np 8 nsys profile -o run_%q{OMPI_COMM_WORLD_RANK} ./train` writes
a file for each rank. Open any one, and those beside it whose names differ
only in their numbers are read with it, when they were recorded at the
same time, and put on one clock by the time of day each began. So
they line up as well as the machines' own clocks agree (NTP: about a
millisecond; PTP: microseconds). At most 512 are read, those nearest the
one opened first. MPI messages and collectives are joined as in an OTF2
trace, below.

## OTF2 and Score-P traces

"Open a trace…" (or opening the file) reads an OTF2 archive, which Score-P
and other tools write for a cluster's jobs: `traces.otf2`, with
`traces.def` and the folder `traces` beside it. Nothing of OTF2's has to
be installed.

- **Each rank** is a group, with its node's name, and under it its
  threads and GPU streams with their nested calls, and its metrics (PAPI's
  counters, say) as counters. A call's source file and line are the ones
  Score-P recorded, and Enter goes there.
- **One clock.** Each rank's clock runs on its own. Score-P measured how
  far each was from the first rank's at the start and the end of the run (or more
  often), and blit corrects every event by it, as OTF2's own reader does.
- **Messages and collectives.** A send and the receive that got it are
  joined, and so is every rank's part of one `MPI_Allreduce`: `f` follows
  them from rank to rank, and `K` gives the other rank, the size and the
  communicator. The heading counts them.

A rank whose file is missing or damaged is named, and the rest is shown:
a file cut off by a job's time limit is read as far as it goes. Score-P's
profiles (`profile.cubex`) are not traces, and are not read.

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
| `g` | the frame's command buffers [as a diagram](#gpu-graphs-and-command-buffers) |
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

Taking one with Mesa can hang the GPU: an RX 7900 XT with Mesa 26.3 and
Linux 7.3 stopped at the start of its trace, and the driver's reset ended
the desktop that was drawn on it. Save your work first, or take it on a GPU
that draws no screen.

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

![the Compute tab: a rocprof-compute workload's kernels, and the roofline with each kernel's points on it](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/compute.png)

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

### Nsight Compute reports

A `.ncu-rep` opens as a Compute tab too (and a `.ncu-repz`, the same
compressed), without Nsight Compute. Its kernel list has each kernel
profiled with its time, and the blocks are the report's own sections, in
their order, from "GPU Speed Of Light Throughput" on: each metric with its
unit and, where it has one, its description under `K`. A section NVIDIA
or you add shows up as it is. After them:

- **Advice**: what the report's rules said about the kernel, each with the
  speedup it expects. Enter goes to the source line it names, if any.
- **The rooflines** the report holds (each precision's, and the memory
  hierarchy's), drawn as above; `t` shows the next.
- **Source lines**: where the kernel spent its time. The samples Nsight
  Compute took at each instruction are added up by source line, the most
  sampled first, with what its threads waited for there and how often the
  line ran. Enter opens the file at that line: where the report says it
  was, else the file of that name beside the report or in the project. It
  needs the kernel compiled with `-lineinfo` and the report's source
  counters (`--set full`, or `--section SourceCounters`).
- **Every metric**, by its counter's name, those that no section shows
  included.

`b` compares with another report beside it, kernels matched by name, and
`t` leaves only what changed, as above. A report of up to 1 GB opens.

