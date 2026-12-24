# Getting started

From installing blit to a C++ program built, run and stopped at a breakpoint, in a few minutes. Keys are given as on a Mac: on Linux, Cmd is Ctrl and Option is Alt.

## 1. Install it

```bash
curl -fsSL https://github.com/ESiegman/blit/releases/latest/download/install.sh | sh
```

The release carries the grammars for syntax colours, so files are coloured
from the start. A blit built from its sources has none: run
`blit --install-grammar all` (it needs a C compiler, `cc`), or press
**Install colours** on the message the first plain file shows.
[Installing blit](install.md) has the other ways to install it.

## 2. The welcome page

Run `blit`. With no file to open, it shows the welcome page:

![the welcome page: New project, Open a folder, Open a file and Connect to a server, recent projects, and templates for C++, HIP, C, Python, Verilog, FPGA, STM32, ESP-IDF and MATLAB](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/welcome.png)

Each item has a letter key (`p` New project, `d` Open a folder, `o` Open a
file, `r` Connect to a server), and the arrows move between them.
[Using it](editing.md#using-it) has the rest.

## 3. A new project

Press `p`, or Enter on the **C++** template. The New project form asks for
a name and a folder, and the C++ kind's choices (program or library, the
C++ standard, libraries from vcpkg, a test framework). Up and Down move,
Left and Right change a choice, and **Cmd+Enter** makes the project. Its
main file opens when it is made. [New projects](build-and-test.md#new-projects)
lists every kind.

## 4. Build and run it

The toolbar along the top has Build, Run, Debug and Stop, and beside them
a menu of tasks and one of targets. **Build** builds the project with its
CMake preset, in a terminal at the bottom. The task menu chooses what
**Run** (Cmd+Shift+B) runs: a build, or the program itself, since CMake's
targets are listed there. Cmd+. stops what runs. A build error is
underlined in the file and listed under Problems; Enter on one goes to its
line. The Build tab (Cmd+Shift+U) has every task. See
[Building](build-and-test.md#building).

## 5. Debug it

Put the cursor on a line in `main` and press **F9**: a red dot marks the
breakpoint. **F5** builds the program and starts it under the debugger
(lldb-dap, or gdb), which stops at the dot. F10 steps over a line, F11
steps into a call, and Shift+F11 steps out. The Debug tab (Cmd+Shift+D)
shows the call stack and the variables. Shift+F5 stops.
See [Debugging](debug-and-profile.md#debugging).

## 6. Finding your way

- **Cmd+;** opens the command menu: every command, grouped by what it is
  for, each with its key. With Vim's keys on (the default), `\` in Normal
  mode opens it too.
- **Cmd+Shift+P** searches every command by its name or its keys.
- **Cmd+K** searches everywhere: files, the project's symbols, commands and
  settings. **Cmd+P** goes to a file, **Cmd+Shift+F** searches the files.
- **Cmd+,** opens the settings. `blit.opt.editor.modal = false` turns off
  Vim's modes, so typing simply types.
- **F1** opens this manual inside blit. [Commands and keys](commands.md)
  lists the keys.

## 7. When something is missing

When a tool blit needs is not installed, the message says which tool and
on which machine, with an **Install** button. The button asks first, then
installs the tool with that machine's package manager. What each kind of
work uses:

| Kind | What blit uses | For |
|---|---|---|
| C and C++ | a compiler (gcc or clang), CMake and Ninja (or Meson, or make), clangd, lldb-dap or gdb | building, the language server, debugging |
| Python | Python (or uv), pyright, basedpyright or ty, Ruff, debugpy, pytest | the language server and lint, debugging, tests |
| TypeScript, JavaScript | Node; TypeScript 7 or vtsls; Vitest or Jest; js-debug | the language server, tests, debugging |
| MATLAB | MATLAB, MathWorks' language server | running, the language server |
| Verilog, SystemVerilog, VHDL | Icarus Verilog or Verilator, slang-server or verible, GHDL or nvc and vhdl_ls, yosys | simulation, the language servers, schematics |
| Veryl, Amaranth, SpinalHDL | Veryl with veryl-ls; Python with amaranth; a JDK, sbt or mill, and metals | building, simulation, the language servers |
| FPGAs | Vivado, or yosys and nextpnr; openFPGALoader | builds and programming the board |
| GPUs (HIP) | ROCm: hipcc or amdclang++, rocgdb, rocprofv3 | building, debugging, profiling |
| GPUs (CUDA) | the CUDA toolkit: cuda-gdb, compute-sanitizer | debugging, memory errors and races |
| Microcontrollers | Arm's GCC, probe-rs or OpenOCD, gdb; ESP-IDF for an ESP32 | building, flashing, debugging the board |

Each kind's page starts with what works out of the box. `blit --doctor`
prints how blit sees the machine (the display, the GPU, the fonts), and
`blit --version` its version: paste both into a bug report.
