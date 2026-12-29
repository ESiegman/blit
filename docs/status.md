# Limits, and what was tried for real

What blit doesn't do yet, and which features have been run against the real tool or board rather than only the test suite's stand-ins.

## Limits

Each item is what blit does not do, in a line or two; the pages linked
have the details.

### Text and fonts

- Monospace fonts only. A character the italic or bold face lacks is
  drawn upright, in the regular face or a fallback font.
- Ligatures form between ASCII characters only, and are not split where
  the cursor sits. The terminal draws none.
- Characters missing from the font fall back to a few system fonts.
  Emoji draw in colour from the system's colour font. blit does not shape
  text beyond ligatures: an Indic conjunct or a syllable written in Hangul
  jamo draws part by part ([Characters and emoji](development.md#characters-and-emoji)).
- Highlighting covers a language inside another only where blit looks for
  one: scripts inside HTML are not coloured. Files over 32 MB
  (`blit.opt.syntax.max_file_mb`) stay plain unless you ask ("Highlight this large
  file anyway", `\uh`).
- A line longer than 4 billion columns does not display correctly.

### Editing and the window

- At most sixteen splits. Tabs and splits are remembered for a folder
  opened to work in (its session), not for files opened on their own.
- Momentum after a touchpad flick is macOS only.
- If another program truncates an open file, the missing part reads as
  blanks.
- Regular expressions are Vim's, less `\z(` and the `\%` items about the
  cursor, the Visual area, marks and display columns. Search in files and
  replacing have limits of their own ([Patterns and their limits](code.md#patterns-and-their-limits)).
- The side panel cuts long names short with "…", and always shows hidden
  files other than `.git` and `.DS_Store`.
- The terminal draws at most 32 text colours and 6 background colours on
  one screen; the rest take the nearest of those
  ([Terminal](editing.md#terminal)).

### Code

- Language servers: underlines and completions show in the split that has
  the keyboard. A snippet in a rename's or a fix's edits goes in as plain
  text. A rename or fix that creates, renames or deletes a file does its
  edits and says what it left undone. Inlay hints are not drawn on the
  cursor's line.
- Tried most with clangd, basedpyright, Ruff and the test server; less
  with lua-language-server, taplo, bash-language-server,
  vscode-json-language-server and verible.
- Git: no editing of a hunk before it is staged. The changed-line marks
  compare with the last commit, not with what is staged.

### Running, debugging, profiling

- Debugging with gdb: the program's output reaches the Debug tab a line at
  a time only where `stdbuf` (coreutils) is installed.
- Profiling: one run at a time. Memory first touched counts pages, not
  allocations ([Profiling](debug-and-profile.md#profiling)).
- Waves: a dump is read into memory, up to `blit.opt.timeline.max_mb` (2048 MB); an
  FST file only once its simulation has closed it. A bus wider than 64
  bits shows in hex only ([Limits of the wave reader](hdl.md#limits-of-the-wave-reader)).

### Another machine

- Over ssh, `docker exec`, `podman exec` or `kubectl exec`, to Linux on
  x86-64, ARM64, 32-bit ARM or RISC-V, or to a Mac; over ssh to Windows
  on x86-64, and through it to its WSL distributions. Files up to 1 GB.
- On a Windows machine: files, search, git, tasks, builds and a terminal,
  but no debugger, profiling, serial ports or USB devices (a WSL
  distribution on it has the debugger:
  [Windows machines](remote.md#windows-machines)).
- A language server's own output there is not kept, and programs a script
  starts run here unless it asks for that machine
  ([Working on another machine](remote.md#working-on-another-machine)).

### Files that aren't code

- Pictures on Linux: PNG, JPEG, GIF and WebP only, with no colour
  profiles. An SVG shows as saved, not as it is typed.
- PDFs are for reading. On Linux a link on a turned page may point a
  little off.
- MATLAB: in a live script (`.mlx`), pictures, controls and tables show as
  marks. In an App Designer app (`.mlapp`) the code is edited, not the
  layout, and this was never tried on an app MATLAB saved: keep a copy of
  yours. A Simulink model (`.slx`) is read, drawn
  and run with `sim` ([Simulink](matlab.md#simulink)), but not edited; an
  `.mdl` model is not read. Its sample times and algebraic loops are worked
  out from the file: what only Simulink knows (a library's or an
  S-function's inside) is said to be possible or left out.

### Scripts

- A mapping's right-hand side is keys or a function (no `<expr>`
  mappings). Marks stay on their line and column when the text around
  them changes.
- A breakpoint in a `blit.debug.view` function does not stop: the debug
  console says so ([Debugging scripts](plugins.md#debugging-scripts)).
- Floating boxes (`blit.ui.float`) never take the keyboard; a script that
  needs keys uses `blit.ui.select`, `blit.ui.input` or a panel
  ([Panels, buttons and the menu](plugins.md#panels-buttons-and-the-menu)).

## Tried against the real thing

The tests run blit against stand-ins: small programs shaped as each tool
answers (OpenOCD, gdb servers, Vivado, Questa, sbatch, MATLAB and the rest)
and simulated boards (QEMU). What is below was also tried with the real
tool or board; anything not in this table has met only its stand-in, and
may differ from it in a way the stand-in does not show.

| What | Tried with | When | What was checked |
|---|---|---|---|
| MATLAB console and runs | MATLAB R2026b on macOS | Dec 2026 | The console's session (`blit_session.m`), errors with their file and line, figures in tabs |
| MATLAB new project | MATLAB R2026b | Dec 2026 | `buildtool test` finds the template's package |
| MAT-files | Files MATLAB R2026b wrote | Dec 2026 | string, datetime, duration, categorical and table values (v7 and v7.3) |
| Measuring cycles | STM32H743 (FK743M5) over ST-LINK | Dec 2026 | blit's count against the chip's own DWT count (26005 against 25997, measured from a `for` line) |
| Flashing over OpenOCD | OpenOCD 0.12.0, STM32H743 over an ST-LINK V2 clone, macOS | Dec 2026 | A flash's progress and result, and the failure when the probe asked for is not there (the replay samples in `tests/progress` are these runs) |
| Flashing over pyOCD | pyOCD 0.46.1, the same board | Dec 2026 | Erase and program progress, and the failure for an unknown probe; an ST-LINK V2's serial number is now given to pyOCD, OpenOCD and STM32CubeProgrammer as its raw bytes, the form they match on |
| MATLAB runs, tests and profiles | MATLAB R2026b Update 1 on macOS | Dec 2026 | Syntax errors and warnings with their place, a test that fails and one that errors (the JUnit report MATLAB writes), the profiler's report (the fixtures in `tests/matlab/real`) |
| New microcontroller projects | arduino-cli 1.6.1 with each board's core, PlatformIO 6.2.0, and Zephyr 4.4.0 with its SDK 1.0.1, on macOS (the WCH boards' PlatformIO projects on Linux: that platform's assembler does not start on a Mac) | Dec 2026 | The project New project makes, built for every board of the table that has the kind: 55 Arduino, 55 PlatformIO and 69 Zephyr boards. The flash commands blit makes for real sketches were compared with the cores' own upload settings, and run as far as a missing board lets them with avrdude 8.0, bossac 1.9.1, teensy_loader_cli 2.2 and wlink 0.1.3. None of these boards has been flashed or debugged by blit, and wchisp, mspdebug and simavr have met only their stand-ins |
| FPGA flash progress | Digilent Basys 3, openFPGALoader | Dec 2026 | A flash's progress and time |
| FPGA builds without Vivado | Digilent Basys 3 (Artix-7 XC7A35T) on Linux: yosys 0.72, openXC7's nextpnr-xilinx of 26 December 2026, GHDL 7.0-dev, openFPGALoader 1.2 | Dec 2026 | A serial echo with block RAM and DSPs, in SystemVerilog, and one in VHDL: built, loaded into SRAM and flash from blit, and answering on the board; the build's timing and use, its floorplan, congestion, timing paths, pins and netlist; errors in each language and in the constraints, each opened at its place. LiteScope in a LiteX SoC on the board: triggers on a value, an edge, a count and a sequence, and the SoC's registers read. A SymbiYosys proof that fails and an eqy check that finds a difference, their waves opened. The packaged yosys's GHDL plugin crashed in the OSS CAD Suite of 26 December and ran in that of 15 December. LiteX's own openXC7 build does not run with the packaged tools (they leave out its chip database generator), so the SoC was built from its Verilog. Gowin parts were not tried |
| New FPGA projects for other boards (iCE40, ECP5, Gowin, Intel, and AMD boards other than the Basys 3) | No board: Icarus Verilog, Verilator and yosys, in the test suite | Each change | For each board: its project's testbench passes, its lint is clean and it synthesises for its part; each loader's command. Built to bitstreams once, in SystemVerilog and in Verilog, for each iCE40, ECP5 and Gowin board and each Artix-7 one that openXC7 has (yosys and nextpnr of the OSS CAD Suite of 27 December 2026, openXC7 of 26 December). The OSS CAD Suite of 26 December has a nextpnr that crashes on Gowin designs. Not tried on the boards themselves, and Quartus was not run |
| ESP-IDF flash progress | ESP32-S3, ESP-IDF 6.1 (`idf.py flash`) | Dec 2026 | Progress, and esptool's fast reflash of only the changed sectors |
| ESP32-S3 | An ESP32-S3 (16 MB flash, 8 MB PSRAM) on its own USB-Serial/JTAG, ESP-IDF 6.1.1, Arduino's ESP32 core 3.3.11, on macOS | Dec 2026 | Building, flashing by esptool and OpenOCD, debugging, registers and tasks at a stop, the flash read back, filesystem partitions, heap traces, crash dumps, eFuses shown, I2C timing. Not tried: Wi-Fi, BLE, SystemView, secure boot and flash encryption, other ESP32 chips |
| Raspberry Pi Pico | An RP2040 over USB with picotool 2.3.1, pico-sdk 2.3.1 and PlatformIO's Arduino core, on macOS | Dec 2026 | Flashing from running firmware and from BOOTSEL, the serial monitor, a crash decoded to its line, the flash read back, flash wear, a LittleFS image, clocks and bus timing against the chip's registers. Not tried: anything that needs an SWD probe, and an RP2350 |
| STM32H743 | The FK743M5 over an ST-LINK V2 clone, with OpenOCD, probe-rs, pyOCD, dfu-util and gdb, on macOS | Dec 2026 | Flashing by each, debugging, RTT, semihosting, FreeRTOS tasks and heap live, fault reports, crash dumps kept in flash, instruction trace (ETM), snapshots, QEMU compared with the board, hardware tests from Lua. Not tried: SWO's data (this probe has no SWO pin), connecting under reset, the serial console |
| Vivado and Vitis on a Basys 3 | Vivado and Vitis 2026.2, AMD's `xsdb` and `hw_server`, openFPGALoader, on Linux | Dec 2026 | Building, reports, pins, timing, floorplan, schematic, the Tcl console, ILA with trigger sequences, VIO, registers over JTAG-to-AXI, SRAM and flash written, a program put in block RAM, a MicroBlaze V debugged, a project imported, HLS and its schedule |
| TypeScript 7.1, Vitest 5.1, Jest 30.5, js-debug 1.151, Node 24 | The real programs, in CI on Linux | Each change | A sample project: its type error and completion, its tests run and debugged, a program's breakpoint and variables, a compiled one by its source map, a worker |
| QEMU boards, gdb, Icarus, Verilator, Yosys | The real programs, in CI on Linux and macOS | Each change | The suites that drive them (they skip where a program is missing) |
| Vendors' netlists | 50 files Vivado (2015 to 2018) and Synplify wrote, from an open-source collection; yosys 0.66's for Xilinx and Lattice | Dec 2026 | They are read, and some cells' connections are as in the file. No Vivado, Radiant or Diamond was run: the netlists of `tests/vendornet` are yosys's logic in those tools' form |
| Equivalence checks | eqy 0.66 with yosys 0.66, SymbiYosys and z3 | Dec 2026 | A changed operator in a counter's design and in an ALU found and opened as waves, by the `sby` and `sat` strategies (`tests/eqy` is these runs); that `sat` proves anything equal before yosys 0.72 |
| Power from a simulation's activity | OpenSTA 3.2.0 with its own gcd example in sky130hd | Dec 2026 | The power with the activity blit writes from the example's VCD is that with the example's own SAIF file. Vivado 2026.2, with a counter's waves: it takes the activity as it takes its own simulator's, the same nets matched |
| Chip flows | LibreLane 3.1 with sky130A and OpenROAD-flow-scripts with nangate45, from their Docker images, on Linux | Dec 2026 | A small multiply-accumulate: runs that end well, that miss their timing, that are too dense or have no room for the power grid, and with errors in the Verilog, each opened at its cause; the DEF layouts, OpenSTA's paths and the router's plan (`tests/asicflow` is these runs, cut down). Other process kits, OpenLane 2's own `openlane` and a flow started on another machine were not run |
| SiliconCompiler | 0.39.1 with sky130 (OpenROAD) and an iCE40 UP5K (nextpnr), from the IIC-OSIC-TOOLS Docker image, on Linux | Dec 2026 | The same multiply-accumulate, started from blit's Run button: a whole chip and a whole FPGA build; ones that are too dense, too slow, with a pin left out, errors in the Verilog, a module missing and a program missing, each opened at its cause (`tests/asicflow` has them, cut down). Its flows for other FPGAs (Vivado, VPR, ECP5), other process kits, and a flow started on another machine were not run |
| Release signatures | SLH-DSA signatures made by OpenSSL 3.5 | Dec 2026 | Good signatures taken; changed files, comments, keys and cut-short signatures refused |
| Several windows | Real SDL windows on Xvfb, in CI on Linux | Each change | Tabs moved out and back, windows closed each way, blit still running |
| Vivado's simulator (xsim) | 2026.2 with the free Basic licence, on Linux | Dec 2026 | Testbenches in SystemVerilog and VHDL, assertions, timing checks, a regression, UVM, AMD's primitives, an imported project with both languages, a new project's `make test`, firmware co-simulated over AXI, Wishbone and APB, an HLS function co-simulated, and SystemVerilog debugged line by line. Its answers are in `tests/buildtools` and `tests/simdebug`. VHDL cannot be debugged in it |
| Testbenches blit writes | Icarus Verilog 13.0, Verilator 5.048, GHDL 6.0, cocotb 2, a UVM 2020-3.1 for Verilator | Dec 2026 | Run as written: cocotb's in all three, UVM's in Verilator, and waves replayed on the design they came from, in each simulator, which fail once it has a bug. The UVM one in Vivado's xsim 2026.2 too, with its own UVM 1.2. The UVM options for Questa, Xcelium and VCS were not run |
| cocotb tests | cocotb 2.1 with Icarus Verilog | Dec 2026 | Tests run, and a breakpoint in the testbench stopped at |
| MEX debugging, MATLAB coverage | MATLAB R2026b on macOS | Dec 2026 | The MEX build, lldb stopping in `mexFunction`, coverage's Cobertura output, a figure's data |
| Jupyter kernels | ipykernel and jupyter_server | Dec 2026 | A kernelspec and a token-protected server, with no kernel left behind |
| Causal profiling | Coz, in CI on Linux | Each change | A two-thread program's busy loop ranked first |
| AMD GPU tools on a Radeon | RX 7900 XT (gfx1100), ROCm 10.1.0, Linux 7.3 with Mesa 26.3 (`tests/drive/realgpu.py`) | Dec 2026 | The kernels' assembly, occupancy and checks; rocprofv3's traces with the GPU's memory and copies, and a sweep; rocgdb's waves, lanes, registers, memory spaces, breakpoints and steps; a running kernel's waves dumped, one that faulted, one that never ends, and all 20 GB of the memory taken; the Machine tab's figures and the GPU a run sees; a Triton kernel's code; live shaders; a RenderDoc capture of a frame it drew. PC sampling, rocprof-compute and Omniprobe do not support it, which is said. The desktop drew on the same GPU |
| AMD GPU tools on an Instinct GPU | One MI300X (gfx942) as a cloud machine gives it, a virtual function in SPX and NPS1; ROCm 10.1.0; blit in CI's container (`tests/drive/realgpu.py`) | Dec 2026 | All the Radeon had but Triton and the live graphics, with waves of 64 lanes and the accumulation registers in rocgdb; also PC samples at their lines, rocprof-compute's counters in the Compute tab, and AddressSanitizer in a kernel. Links between GPUs and partitions could not be tried on one |
| GPU memory accesses | Omniprobe on an MI300X, ROCm 7.2 | Dec 2026 | A strided read and an LDS bank conflict flagged at their lines, a coalesced kernel left clean; a program built without `-g`, whose accesses left out are said. With ROCm 10.1 Omniprobe instruments no kernel |
| Bank conflicts with no run | 18 patterns' published counts, measured on an MI210 and an MI350X; NVIDIA's documented conflicts; `SQ_LDS_BANK_CONFLICT` on an MI300X for 31 accesses (`tests/drive/realgpu.py`) | Dec 2026 | The same counts for each. CDNA 5: the same cycles as AMD's own bank model, timed on a gfx1250, for 13,000 patterns. RDNA, GCN and Intel: the banks as published, compared with no hardware |
| The MI455X (gfx1250) and AMD's other GPUs | No GPU: ROCm 10.2's compiler for all 62 of its targets; figures from AMD's CDNA 5 whitepaper and ISA guide, ROCm's lists and LLVM | Dec 2026 | Kernels compiled for each target, their assembly read and their deadlocks, spills and registers found. Nobody has run blit on an MI455X, nor on any AMD GPU but those named in the rows above: live figures, traces, debugging and sweeps there are untried |
| GPU graphs and command buffers | HIP graphs a program on an RX 7900 XT printed; text as HIP's and SYCL's sources and CUDA's documentation print it; a Vulkan capture made with RenderDoc 1.47; a Direct3D 12 capture in RenderDoc's XML | Dec 2026 | Each read into one format and drawn. CUDA's and SYCL's were not printed by a program on a GPU |
| Traffic between GPUs and their links | Files made to Nsight Systems' and rocpd's schemas; nvidia-smi's documented output and amd-smi's from its source, and as it printed it for an RX 7900 XT beside a processor's graphics | Dec 2026 | Copies, speeds, links and XGMI and NVLink counters read. Nothing was recorded on a machine with several cards |
| NVIDIA GPUs on the bottom row, in the Machine tab and in kernel sweeps | nvidia-smi's documented CSV, and nsys's `cuda_gpu_trace` report as documented, from stand-ins | Dec 2026 | GPUs, processes, a GPU chosen for the runs, and each point's kernel read. Neither tool was run on a GPU |
| Profiles exported | speedscope 1.25.0 | Dec 2026 | Both formats opened there, with each thread's samples and weights; both read back by blit with the same weights |
| cuda-gdb | cuda-gdb 13.5 (CUDA 13), on a core dump written by hand in CUDA's format: 6 warps of an A100 | Dec 2026 | Warps, lanes, registers, values, shared memory and the stop's reason shown. No NVIDIA GPU was used: a live kernel's breakpoints and steps were not run |
| GPU memory checks | compute-sanitizer 2026.4's documented reports; AddressSanitizer reports for AMD GPUs from ROCm's sources, and one of a kernel on an MI300X (ROCm 10.1) | Dec 2026 | Read into Problems. The write past its buffer was found at its line on the MI300X. compute-sanitizer did not run on a GPU, and no Radeon since the RX 6000 can run AddressSanitizer in a kernel |
| Races between the CPU and the GPU | hipcc and Clang 22 with HIP 7.15's headers, nvcc 13.3 with GCC, built by CMake and make; the runtimes were stand-ins, but for HIP's in ROCm 10.1 on an RX 7900 XT. Scabbard's own report writer, given a run's events | Dec 2026 | Four waits missing from a program found in HIP and in CUDA, with both places of each; the same program with every wait in its place clean |
| Fuzzing, deadlocks, TrustZone | clang's libFuzzer, a two-mutex deadlock under the debugger, arm-none-eabi-gcc `-mcmse` | Dec 2026 | A crashing target found, the deadlock shown, the two images built |
| Workflows and vulnerable packages | actionlint 1.7, pip-audit 2.9 against PyPI, act 0.2 | Dec 2026 | Problems found and shown; a workflow run locally with blit's arguments |
| Verilator profiling, FuseSoC | Verilator 5.032 (gprof, `verilator_profcfunc`, `verilator_gantt`), FuseSoC 2.4.7 | Dec 2026 | The profile read; FuseSoC's file lists matched and the configuration built and run |
| C++20 modules, PGO, SPICE | clang 21 with CMake 4.2, GCC's PGO, ngspice 45.2 | Dec 2026 | The modules built, PGO's whole path, a netlist run |
| Compiler definition files | LLVM 22.1.8's RISC-V and MSP430 (`llvm-tblgen` 22), GCC 16.2's riscv and msp430 | Dec 2026 | `ADDI`, `VADD_V`, `ADD16rr`, `add<mode>3` and others followed from their definition to the generated code and back, and expanded |
| Binary messages | Kaitai Struct's compiler 0.11 with its JavaScript runtime, protobuf 7.37 for Python, cbor2 6.3, msgpack 1.2 | Dec 2026 | A PNG, ZIP, ELF, GIF, BMP, JPEG, ICO, WAV, gzip, DER and SQLite file read by Kaitai's own descriptions with the same values; random CBOR and MessagePack the same as those libraries'; a Protocol Buffers message with and without its `.proto` |
| KiCad schematics | kicad-cli 9.0.8, KiCad 9's symbol libraries | Dec 2026 | The nets blit reads match kicad-cli's |
| KiCad linked | KiCad 9.0.8's schematic and PCB editors, on Linux; files saved by KiCad 10.0.6 | Dec 2026 | Nets, parts and pins lit both ways, by its editors' ports and by its API; a signal followed over the KiCad 10 files |
| Devicetrees | Zephyr 4.4's boards, 13 boards and an overlay of Linux 6.12, a tree compiled by dtc 1.7, a build folder made by Zephyr 4.4's CMake | Dec 2026 | Read without a wrong problem; the pins of STM32, nRF, i.MX, Rockchip, Raspberry Pi and others named as their sources name them |
| ABI checks | libabigail 2.4, abi-dumper 1.2, abi-compliance-checker 2.3, on Linux | Dec 2026 | A C++ and a C library compared with an older version by both: functions removed, fields moved, what is only new |
| Rule checks, CERT C and C++ | semgrep 1.190, Opengrep 1.12, ast-grep 0.51, clang-tidy 23.1, cppcheck 2.13, on Linux | Dec 2026 | Findings of all five under their rules, waived by the comment each reads; no network connection opened by any (strace) |
| Lines that lose precision | Herbgrind (Valgrind 3.15) and Verrou 2.7.0, on Linux x86-64 | Dec 2026 | The smaller root of a quadratic: the subtraction that cancels found by both, and the results it spoils led back to it and to the `sqrt` before it (`tests/precision` is these runs) |
| Results in lower precisions | NumPy 2 and ml_dtypes 0.7 | Dec 2026 | Every code of the four 8-bit formats, and values at and around halfway in all six, the same (`tests/numformats` is their table) |
| The first step that changes | PoCL 6.0's OpenCL on a CPU, on Linux x86-64; HIP on an RX 7900 XT, ROCm 10.1 | Dec 2026 | A race between work-items found in its kernel, at the line that launches it (`tests/steps` is that run); in HIP, a kernel that races with itself found at its launch, and three steady ones clean. CUDA only by the test suite's stand-in for its runtime |
| MPI programs by rank | Open MPI 5.0.10 and MPICH 5.0.1, on Linux x86-64, one machine | Dec 2026 | Eight ranks with a slow one: it is named, and the call the others wait in, for C, and Fortran by `mpi` and `mpi_f08`; output split and filtered; a run stopped keeps its record. Not tried: Slurm, Intel MPI, several machines, a real MPI on macOS |
| Formal specifications | Quint 0.35.1, TLC 1.7.4 and 1.8.0, Apalache 0.62.4, Alloy 6.2.0, on Linux | Dec 2026 | The same bug planted in a specification in each language, found by every checker of it, and the errors in a text (`tests/specs` is these runs); TLC's own modules and Alloy's sample models parsed without an error by blit's grammars |
| Recorded runs against a specification | Quint 0.35.1, TLC 1.7.4, Alloy 6.2.0, on Linux | Dec 2026 | A good run and an altered one of a log (all three), a trace (Quint) and a VCD (TLC), whose answers are `tests/specs/said/run-*`; Quint up to 1,000 steps, TLC up to 2,000. The runs were written for the test: no program's or board's own recording yet |
| Mutation testing | mutmut 3.10, a StrykerJS 9 report | Dec 2026 | Surviving mutants shown at their lines |
| Every call on a timeline | uftrace 0.19's recordings, on Linux x86-64; a Fuchsia trace of Fuchsia's own (Perfetto's test data) | Dec 2026 | Every call, depth and time as `uftrace replay` gives them, C++ and C, PIE and not; a 1 GB recording read in 4 seconds. magic-trace's own files not yet: it needs a CPU with Intel PT, so its format is met as its writer's source writes it |
| CPU counters, contended cache lines | LIKWID and perf 7.3 in a virtual machine without counters; perf's c2c reports of an x86-64 and an Arm program, made from written samples (`tests/c2c`) | Dec 2026 | Their lists, refusals and reports read, and the contended fields named. Never counted on a real CPU |
| Memory nodes | Linux with one node | Dec 2026 | Each allocation's pages found on it, and what was never touched. A machine with several nodes was not tried |
| CPU energy | perf 7.0, with and without permission | Dec 2026 | perf's output read (the machine's RAPL counter read 0, so no real figure yet) |

Not yet tried with the real tool: Questa and its WLF
files, Quartus, Slurm, J-Link, STM32CubeProgrammer, Black Magic
Probe, the data of SWO (ITM) on a board, `west flash` and `west debugserver` with a
probe, Lauterbach, Keil and IAR.

Newer features met only stand-ins so far: rr recordings, an RP2350, the PIO tab on a real
board, mpremote, SymbiYosys
counterexamples explained, Bambu, Triton's Proton profiles, rocprofv3 across ranks,
nvc and vhdl_ls, glab and GitLab, Gitea and Forgejo (recorded answers), latexmk, Typst,
sbt and mill (SpinalHDL itself was run without them), metals and veryl-ls, texlab and tinymist, git calling blit as its difftool and mergetool,
CAN tools, predictive echo over a real connection,
imgtool and MCUboot slots, device updates over SMP, SCPI instruments (oscilloscope captures and
supply rails among them), BLE devices, power recordings of any meter but a PPK2, espsecure, cppcheck's MISRA addon, Wokwi, AFL++,
gitleaks, osv-scanner, Bender, BOLT, clangd's module support, mull, Podman
and Kubernetes, and the HDL made from a system of blocks in Vivado (it ran in Icarus
Verilog and Verilator, and Yosys built it).
