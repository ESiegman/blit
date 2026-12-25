# blit

> **Note:** This is a fairly completely vibe-coded project that exists for
> the fun of the idea: a highly opinionated IDE with the speed of something
> like Neovim and the features of a JetBrains IDE. I have only verified some
> of the code by hand and can't say for certain it won't be buggy in some way.

blit is a fast, native, bespoke IDE. It is written in C++26 and draws its
own window on the GPU (Metal on macOS, Vulkan on Linux), with no browser,
no Electron and no JVM underneath. Vim's modes, language servers, Git, a
debugger, a profiler and terminals are all built in, and the tools it
offers follow the code in front of it: a board, an FPGA or a GPU target
shows up when the project has that kind of code.

It is made for one person's actual work: C and C++, Python, MATLAB,
Verilog, SystemVerilog and VHDL on a Basys 3, HIP on AMD GPUs, STM32, ESP32
and RP2040 firmware, often on another machine over SSH.

https://github.com/user-attachments/assets/dd4e35dd-b817-4fee-9f48-7951fa0520fe

![blit with a C++ project, an STM32 board, a Basys 3 and HIP kernels as targets, and the Inspector showing a SystemVerilog module's ports and pins](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/targets.png)

- [Install](#install)
- [What it does for each kind of work](#what-it-does-for-each-kind-of-work)
- [Getting around](#getting-around)
- [Experimental](#experimental)
- [Plugins in Lua](#plugins-in-lua)
- [Documentation](#documentation)
- [License](#license)

## Install

On an Apple silicon Mac, or Linux on x86-64 or ARM64 (Arch included):

```bash
curl -fsSL https://github.com/ESiegman/blit/releases/latest/download/install.sh | sh
```

The installer checks the release against its published SHA-256, and
against its signature by the release key (minisign key ID
`0ACB72C84297816A`) where minisign 2.0 is installed, and puts
`blit.app` in `/Applications` on a Mac, or `~/.local/opt/blit` on Linux,
with the `blit` command on the PATH. blit then updates itself in the
background, and installs only releases signed with its release key.
`blit --uninstall` takes it out again. [Installing blit](docs/install.md)
has the options, the Linux packages (deb, rpm, AUR, Flatpak), the AppImage
and the tarball, and building from source.

The release carries the grammars for syntax colours. A blit built from
its sources has none until `blit --install-grammar all` (which needs a C
compiler, `cc`), or until you press **Install colours** on the message the
first file without colours shows.

[Getting started](docs/getting-started.md) takes a first project from
here to a breakpoint. Or: `blit file`, `blit src/main.cpp:42`, or `blit .`
for a folder. With
a blit already running, the file opens as a tab in its window. `blit -w`
waits for the tab to close (`git config --global core.editor "blit -w"`),
and `make 2>&1 | blit -` reads stdin into a new tab.

## What it does for each kind of work

Each kind of project gets its own build tasks, language server, debugger,
target and templates, with nothing to set up when the tools are installed.
When a tool is missing, blit names it and the machine it is missing on, and
offers an **Install** button that goes through that machine's package
manager after asking you. New projects of each kind come from a form on
the start screen, locally or on another machine.

| Kind of work | What blit does with it |
|---|---|
| [**C and C++**](docs/c-cpp.md) | CMake (with presets), Meson and make from the Build tab; clangd with the right compiler driver; CTest, GoogleTest, Catch2 and doctest; lldb-dap or gdb; the compiler's assembly, LLVM IR, MLIR, GIMPLE, RTL or syntax tree beside the file, linked line by line; the IR after every pass, and which pass changed a line; lambdas, range loops and conversions written out plainly, and why a concept failed; a struct's data layouts compared by the cache lines its loops bring in, and the code converted to one; C++20 modules; profile-guided optimization and BOLT; static analysis, MISRA C and CERT C and C++ checks, and the project's own semgrep and ast-grep rules; fuzzing with libFuzzer or AFL++. |
| [**Python**](docs/python.md) | One Python per project (uv, `.venv`, conda, or one you choose) used by everything: pyright, basedpyright or ty with Ruff, debugpy, pytest and coverage, a Python console, notebooks run cell by cell on a Jupyter kernel, values as tables, figures in a Plots tab, and profiles from py-spy, memray or cProfile. |
| [**TypeScript and JavaScript**](docs/typescript.md) | Colours, errors and completions from the project's own TypeScript; Vitest and Jest tests listed, run, covered and debugged from the Tests tab; Node programs debugged with breakpoints and variables |
| [**MATLAB**](docs/matlab.md) | MathWorks' language server; `buildtool`, Run the file and `runtests` as Build tab tasks; a MATLAB kept warm in the background; its checker's fixes, and hints from `arguments` blocks; figures with data tips in the Plots tab; MEX files debugged with lldb; coverage; Simulink models read. |
| [**Verilog, SystemVerilog and VHDL**](docs/hdl.md) | slang-server, verible and vhdl_ls; Veryl, Amaranth and SpinalHDL designs worked on in their own source, from errors to waves; Icarus, Verilator, nvc and Questa runs with their messages as problems; waves read fast, with protocol decoders, translators in Python and Lua, models plotted over signals, virtual signals and "why does this signal have this value"; schematics, block diagrams and clock domain crossings from yosys; SymbiYosys formal runs; cocotb, VUnit and UVM tests; FuseSoC and Bender cores. |
| [**FPGAs**](docs/fpga.md) | Vivado, yosys and nextpnr builds read into timing and resource use, by module and by commit; Timing, Pins and ILA tabs; VIO; Vitis HLS, and why a loop takes the cycles it does (Vitis HLS's and Bambu's schedules); block designs; an AXI interconnect, wrappers and a C header made from a text file of masters, slaves and addresses; bare-metal software for a processor in the design, from its hardware handoff (`.xsa`, LiteX's `csr.json`); a Vivado Tcl console that stays open; a rebuilt program put in a finished bitstream's block RAM and loaded in seconds; memory files as rows with their instructions; sweeps of builds over their settings; programming with openFPGALoader or Vivado. |
| [**Chips (ASIC flows)**](docs/asic.md) | LibreLane, OpenROAD-flow-scripts and SiliconCompiler runs as Build tab tasks; each stage's time and result in one tab, followed as it runs; a failed stage opened at its cause (the source line, the setting, the failing paths, the congestion); DEF layouts by module and congestion; OpenSTA's paths. |
| [**GPUs**](docs/gpu.md) | clangd for host and device; rocgdb and cuda-gdb, with waves and lanes; compute-sanitizer and AddressSanitizer in Problems; rocprofv3 traces across processes and ranks; AMD's ISA, CUDA's SASS and PTX, Metal's AIR and SPIR-V beside the source with each kernel's registers and memory; rocprof-compute's analysis; NVIDIA's Nsight Systems and Nsight Compute reports; a cluster's OTF2 traces on one clock; memory access checks with Omniprobe; races between the CPU and the GPU, with the missing wait named; Triton kernels followed from a Python line through every stage to AMD's and NVIDIA's instructions; kernel sweeps; RenderDoc captures and AMD RGP profiles without the GPU. CUDA, GLSL, HLSL, WGSL, Slang and Metal files get colours and servers too. |
| [**Embedded**](docs/embedded.md) | Probes and boards found over USB; flashing with probe-rs, OpenOCD, pyOCD, esptool, J-Link, picotool or dfu-util; the flash drawn and checked before it is written; F5 builds, flashes and stops at `main`; registers live beside the source that uses them; fault reports; RTOS tasks, live, and a SystemView timeline; instruction traces from the chip (MTB, ETM, RISC-V E-Trace) as source lines, a timeline and coverage; RTT, SWO (what they dropped is said) and a serial monitor; an application's logic run here with its hardware calls made on the board; ESP-IDF, PlatformIO, Arduino and MicroPython; RP2040 PIO; STM32CubeMX and devicetree pins checked against a KiCad schematic, and an overlay's pin clashes shown at their line; simulated boards made from a devicetree (Renode, QEMU), with sensors, buttons and faults from a script; the same program on a simulator and on the board compared, register by register; power traces; MCUboot, CAN, BLE, USB descriptors and SCPI bench instruments. |
| [**Another machine, a container**](docs/remote.md) | `blit ssh://host/path`, `docker://`, `podman://`, `k8s://`, `slurm://` and `wsl://` open a folder elsewhere, through a machine in between too, with the tree, search, Git, language servers, builds, the debugger and the profiler all running there through a small agent blit carries over. Dev containers from `devcontainer.json`; Distrobox, Lima, OrbStack and Nix shells; and a throwaway container to try a problem in. |
| [**Debugging and profiling**](docs/debug-and-profile.md) | Breakpoints of every kind, watches, disassembly and memory; recordings to run backwards and ask where a value came from (rr); flame graphs from perf or xctrace; causal profiles with Coz; energy from RAPL; parameter sweeps. |
| [**Notes**](docs/notes.md) | A folder of Markdown notes in a window of their own, shown finished as you edit them (headings, links, math, tables and pictures in place), their code run where it is with its outputs saved under it, checklists run as runbooks a step at a time, searched as you type by words, tags and folders, with properties to fill in and queries that list the notes and tasks that match, with a line captured from code in two keys. |
| [**Binaries**](docs/binaries.md) | ELF and Mach-O programs, libraries and object files, archives and firmware images in one inspector: sections coloured by how random they are, bytes with C structs laid over them, symbols with the library or object each is from, sizes by region, section, source file, symbol or template with what changed since another build, instructions, the types, variables and line tables of the debug information, two builds compared, what breaks a library's ABI since a commit, the filesystems and archives inside opened down to their files, checksums worked out and checked, and a parts list as SPDX or CycloneDX. |
| [**Files that aren't code**](docs/files.md) | Markdown with Mermaid, citations and export to PDF and HTML, LaTeX and Typst, PDFs, pictures, shaders run live with their inputs as sliders, sound files as a waveform and a spectrogram, tables from CSV, SQLite, Parquet, NetCDF, HDF5, Zarr and MAT-files, SQL run on SQLite and PostgreSQL, packet captures (pcap, pcapng), and HTTP, WebSocket, TCP and UDP requests written as text and sent. |

### C and C++

<img src="https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/build.png" alt="a CMake build that failed: its output, the problems in the side panel, and the error under its word in the file" width="49%"> <img src="https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/asm.png" alt="a file's assembly beside it, the cursor line's instructions lit" width="49%">

### Python

<img src="https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/python.png" alt="a script sent to the Python console, and its matplotlib figure in the Plots tab" width="49%"> <img src="https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/notebook.png" alt="a Jupyter notebook: its cells and their outputs" width="49%">

### Verilog, SystemVerilog and FPGAs

<img src="https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/hdlsim.gif" alt="a SystemVerilog design and its test bench simulated with Icarus Verilog from the Build tab, its dump opening as waves" width="49%"> <img src="https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/fpga.png" alt="the Timing tab with the worst path opened into its hops, and the Pins tab with each port's pin, I/O standard and bank" width="49%">

### HIP and ROCm

<img src="https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/isa.png" alt="a HIP file and its ISA beside it: each kernel's VGPRs, SGPRs and LDS, and where its PC samples fell, by instruction" width="49%"> <img src="https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/compute.png" alt="rocprof-compute's analysis of an MI300X run: the kernels by share of GPU time, and the roofline" width="49%">

### Embedded

<img src="https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/flash.gif" alt="F5 on a board: the firmware built, flashed through its ST-LINK with a progress bar, then run to main and stopped there" width="49%"> <img src="https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/fault.png" alt="a board stopped in a fault handler: the fault report with the status registers decoded, the stacked frame and the faulting line" width="49%">

## Getting around

**The command menu.** Every command blit has is in one menu, opened with
Cmd+; in any mode (Ctrl+; on Linux), with `\` in Vim's Normal mode, or
with the toolbar's menu button. Its keys are grouped by what they are for
(`f` files, `g` Git, `c` code, `r` run and build, `d` debug, `h` hardware,
and more), and it shows what each next key does, so you learn the keys by
using them. On a Mac the menu bar is built from it. Search everywhere
(Cmd+K) finds files, symbols, commands and settings in one box.

**Editing.** Vim's modes as Neovim has them, or none
(`blit.opt.editor.modal = false`). Multiple carets, an undo tree kept
across sessions, up to sixteen splits, tabs torn off into windows of their
own, and terminals with Vim's motions over their history.
[Editing and the window](docs/editing.md) has the rest.

**Code and Git.** Any number of language servers at once, tree-sitter
colours, and Search in files across a whole tree
([Code](docs/code.md)). Git is built in: staging hunks or lines, history
as a graph, three-way merges, interactive rebase, GitHub, GitLab, Gitea
and Forgejo, and blit as Git's difftool and mergetool ([Git](docs/git.md)).

<img src="https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/cmdmenu.png" alt="the command menu, opened with Cmd+; in Insert mode: its groups and keys" width="49%"> <img src="https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/everywhere.png" alt="Search everywhere: files, symbols and commands under their headings" width="49%">

Keys are a Mac's; on Linux, Ctrl takes Cmd's place, and with Vim's modes
on, a Ctrl key Vim knows stays Vim's
([Keys without Cmd](docs/commands.md#keys-without-cmd)).

| | |
|---|---|
| The command menu | Cmd+; (or `\` in Normal mode) |
| Command search; Search everywhere | Cmd+Shift+P; Cmd+K |
| Go to file / Search in files | Cmd+P / Cmd+Shift+F |
| Side panel; terminal | Cmd+B; Ctrl+\` |
| Build; run the task; stop | Cmd+Shift+U; Cmd+Shift+B; Cmd+. |
| Debug; breakpoint; step over, into, out | F5; F9; F10, F7, Shift+F11 |
| Definition; references; rename | F12; Shift+F12; F2 |
| Settings | Cmd+, |

[Commands and keys](docs/commands.md) has the everyday keys and links to each tool's own.

## Experimental

These are newer, and most have only been tried against the test suite's
stand-ins for the real tools. [Limits](docs/status.md) says which have met
the real thing.

- [Recordings you can question](docs/debug-and-profile.md#recording-and-replay-rr):
  run backwards under rr, ask where a value came from, a logpoint over the
  whole run, rr's chaos mode until it fails, stop at the first NaN, find
  the lines that lose precision (Herbgrind, Verrou), find the first GPU kernel
  whose result changes from run to run, or name the MPI rank the others wait
  for.
- [Waves that answer questions](docs/hdl.md#questions-the-waves-answer-x-sources-why-this-value-virtual-signals-pipelines):
  where an X comes from, why a signal has its value, virtual signals,
  valid/ready throughput, pipeline diagrams, failed assertions explained.
- [Causal profiling with Coz](docs/debug-and-profile.md#causal-profiling-coz):
  which line would speed the program up most if it were faster.
- [Races between the CPU and the GPU](docs/gpu.md#races-between-the-cpu-and-the-gpu):
  HIP and CUDA, both places and the missing wait.
- [GPU memory accesses with Omniprobe](docs/gpu.md#memory-accesses-omniprobe):
  uncoalesced reads and LDS bank conflicts at their lines.
- [GPU memory errors and races](docs/gpu.md#memory-errors-and-races):
  compute-sanitizer's and AddressSanitizer's reports at the kernels' lines.
- [Graphics captures](docs/gpu.md#graphics-captures): a RenderDoc capture's
  draws, state and pictures, on a machine without the GPU.
- [Fuzzing a design](docs/hdl.md#fuzzing-a-design-verilator): coverage-guided
  fuzzing of RTL with Verilator.
- [Tests that locate the fault](docs/build-and-test.md#locate-the-fault), and
  [mutation testing](docs/build-and-test.md#mutation-testing) with mutmut,
  mull or Stryker reports.
- [Stressing a test](docs/build-and-test.md#stress-a-test): run a thousand
  times, many at once, for the seeds that fail, each run again or debugged
  with a key.

<img src="https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/causal.png" alt="a causal profile from Coz: the lines ranked by how much faster the program would go" width="49%"> <img src="https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/decoder.png" alt="a UART line decoded under its signal in the waves" width="49%">

## Plugins in Lua

Settings, keys, commands and plugins live in `~/.config/blit/init.lua`
(Lua 5.5, built in). With no Lua files at all, there is no Lua in the
process. Saving a plugin's file reloads that plugin, and only it.

```lua
-- ~/.config/blit/init.lua
blit.opt.font.size = 14
blit.map("i", "jk", "<Esc>")

blit.command("Upper", function(a)            -- :Upper, :'<,'>Upper
  local lines = blit.lines(0, a.line1, a.line2)
  for i, l in ipairs(lines) do lines[i] = l:upper() end
  blit.set_lines(0, a.line1, a.line2, lines)
end, { range = true })
```

Plugins can add side panel tabs, toolbar buttons, status bar items,
command menu keys, build systems, test runners and more.
[Settings and plugins](docs/plugins.md) shows how, with a worked example,
[The Lua API](docs/lua.md) lists every function, and
[init.example.lua](init.example.lua) lists every setting with its default.

## Documentation

[docs/](docs/README.md) has a page for each kind of work and every
feature; [Getting started](docs/getting-started.md) is the place to begin. [docs/media/make.sh](docs/media/make.sh) makes every
picture here from a Debug build, and [docs/media/publish.sh](docs/media/publish.sh)
puts them on the `gh-pages` branch, where the pages show them from.

## License

blit is free software under the [GNU General Public License, version 3 or
later](LICENSE), with one added term ([NOTICE](NOTICE)): forks and modified
versions keep the line "Based on blit by Eren Siegman" and say what they
changed. The libraries the releases carry keep their own licenses, listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
