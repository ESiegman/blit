# blit's documentation

Everything blit does, one page for each kind of work.
The [README](../README.md) is the tour; [Getting started](getting-started.md)
takes a first project from install to a breakpoint.

- [Getting started](getting-started.md): install, the welcome page, a new C++ project built, run and debugged, finding your way, what each kind of work needs.
- [Installing blit](install.md): the installer, the Releases page, building from source, updates and signed releases, uninstalling, where blit keeps its files and its environment variables, Linux desktops.
- [Editing and the window](editing.md): the start screen and sessions, Vim's modes, the window, tabs, splits, local history and undo, scrolling, looks, terminals.
- [Commands and keys](commands.md): the everyday keys, keys on Linux, the command menu, help inside blit, the command line, and every command with what it does.
- [Code](code.md): language servers, syntax highlighting, the side panel, finding files and text, the project's shape.
- [Git](git.md): the Git tab, diffs, history, merges, rebases and pull requests.
- [Another machine, a container](remote.md): ssh and container workspaces, dev containers, Distrobox, Lima, OrbStack and Nix shells, throwaway containers, sharing a session, the network.
- [Building, running and testing](build-and-test.md): the Build tab, problems from tool output, tasks and run configurations, tests, new projects.
- [Debugging and profiling](debug-and-profile.md): the debugger, recordings and replay, the Profile tab.
- [C and C++](c-cpp.md): clangd, CMake, C++20 modules, PGO and BOLT, the assembly beside the file, MISRA C, CERT and the project's own rules.
- [Compilers' definition files](compilers.md): LLVM's TableGen and GCC's machine descriptions, an instruction followed to its generated code and back.
- [Python and notebooks](python.md): the project's Python and packages, the Python console, the Plots tab, notebooks.
- [TypeScript and JavaScript](typescript.md): the language server, Vitest and Jest, and debugging Node programs.
- [Rust](rust.md): Cargo's tasks and tests, rust-analyzer, Rust's types in the debugger.
- [Compilers' test suites](compiler-tests.md): lit with FileCheck and DejaGnu, a failed check beside the output it did not match.
- [Hardware from Lua, and hardware tests](hardware-tests.md): a script that flashes, stimulates and measures a board, run on every board you have.
- [MATLAB](matlab.md): MATLAB's tasks, checker's fixes, hints from arguments blocks, command window, figures, MEX files and Simulink.
- [Verilog, SystemVerilog and VHDL](hdl.md): HDL tests and formal runs, schematics, waves, verification.
- [Formal specifications](specifications.md): a design in Quint, TLA+ or Alloy checked, the steps that break it, those steps as a diagram.
- [Recorded runs against a specification](recorded-runs.md): a log, a trace or waves held against it, and the first event it does not allow.
- [FPGAs](fpga.md): build results, utilization by module and by commit, HLS and its schedules, the Tcl console, a new program in a finished bitstream, memory files as rows, the Timing, Pins and ILA tabs, block designs, an AXI system made from its blocks, software for a processor in the design.
- [Chips (ASIC flows)](asic.md): LibreLane, OpenROAD-flow-scripts and SiliconCompiler runs, each stage's result, why one failed, a layout, its congestion and its timing paths.
- [GPUs](gpu.md): GPU code beside its source from AMD, NVIDIA, Metal and SPIR-V, ROCm, GPU traces, a cluster's OTF2 traces, NVIDIA's Nsight reports, GPU graphs and the traffic between GPUs, RenderDoc captures, AMD GPU profiles and the Compute tab.
- [Embedded](embedded.md): ESP-IDF and PlatformIO, probes, flashing, board debugging, RTOS, the serial monitor, RTT and SWO, and more.
- [Binaries](binaries.md): a program, library, object file, archive or firmware image opened: its sections, bytes, symbols, sizes and instructions, two compared, a library's ABI checked against an older build, what is packed inside, checksums and a parts list (SBOM).
- [Files that aren't code](files.md): Markdown, pictures, shaders run live, sound, PDFs, LaTeX and Typst, tables and data files, the workbench.
- [Notes](notes.md): a folder of Markdown notes, shown finished as they are edited, what is written in them, and finding in all of them.
- [Settings and plugins](plugins.md): settings, init.lua, and what scripts and plugins can do.
- [The Lua API](lua.md): every function and value scripts have, with what each takes, gives and does.
- [Architecture guide](architecture.md): a map of the source for agents and new contributors: the hard rules CI enforces, where to find things, how to add a command, setting, feature or test.
- [Working on blit](development.md): blit's own state, how it is built, its layout, GPU backends, testing.
- [Limits, and what was tried for real](status.md): what blit doesn't do yet, and which tools it has been run against.
