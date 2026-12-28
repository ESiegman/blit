# blit

blit is a fast IDE that draws its own window on the GPU. It is written in
C++26, with no browser, no Electron and no JVM underneath, and it knows
hardware as well as it knows code: the same window that debugs a C++ program
also flashes a microcontroller, reads an FPGA's timing report and shows a GPU
kernel's instructions.

![A C++ file found with a few letters, a line written with completion, the program built, and stopped at a breakpoint with its values beside the code](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/tour.webp)

**Who it is for.** People who write C, C++, Rust, Python, TypeScript or
MATLAB, and people whose projects reach past the CPU: firmware, Verilog and
VHDL, FPGAs, chips and GPU kernels. It has Vim's modes, and works without
them too.

**What it is not.** There is no AI in it, no account and no telemetry. It is
also a young, mostly vibe-coded project that exists for the fun of the idea.
Only some of its code was checked by hand, so expect bugs, and keep your work
in Git.

## Install

On an Apple silicon Mac with macOS 14 or later, or Linux on x86-64 or ARM64:

```bash
curl -fsSL https://github.com/ESiegman/blit/releases/latest/download/install.sh | sh
```

This puts `blit.app` in Applications on a Mac, or blit in `~/.local/opt/blit`
on Linux, and the `blit` command on your PATH. blit then keeps itself up to
date, and installs only releases signed with its key. `blit --uninstall` takes
it out again.

There are also deb, rpm, Arch and Flatpak packages, an AppImage and a tarball.
[Installing blit](docs/install.md) covers those, and building from source.

## Start

```bash
blit .                  # work in this folder
blit src/main.cpp:42    # open a file at a line
blit ssh://host/path    # work in a folder on another machine
```

There is nothing to configure first. blit looks at the folder and finds its
build system, its tests and its language servers. When a tool is missing, blit
names it and offers to install it.

Four keys are enough for the first day. On Linux, Ctrl takes Cmd's place
(Ctrl+Shift+K for the search).

| Key | What it does |
|---|---|
| Cmd+K | Search everything: files, symbols, commands and settings |
| Cmd+; | The command menu: every command, with the keys that run it |
| Cmd+Shift+B | Build or run the chosen task |
| F5 | Debug |

You start in Vim's Normal mode, so press `i` to type. To have no modes at all,
put `blit.opt.editor.modal = false` in `~/.config/blit/init.lua`.
[Getting started](docs/getting-started.md) takes a first project from here to
a breakpoint.

![The command menu: its groups, then the Git keys](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/menu.webp)

## What it can do

### One project, every target

blit finds what a project is for and gives each target its own build, run and
debug buttons. This one has a program for this computer, firmware for an
STM32, a design for a Basys 3 and a GPU kernel.

![The Targets tab with a card for each: the program, the STM32, the Basys 3 and the HIP kernel. The Inspector lists the FPGA design's ports and the pins they are on](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/targets.png)

### Code

- [C and C++](docs/c-cpp.md) with CMake, Meson or make, [Rust](docs/rust.md),
  [Python and notebooks](docs/python.md),
  [TypeScript and JavaScript](docs/typescript.md) and [MATLAB](docs/matlab.md).
- [Build and test](docs/build-and-test.md) from the same window, with errors
  and failed tests shown at their lines.
- [Debug](docs/debug-and-profile.md) with values shown beside the code, and
  profile with flame graphs. On Linux, a recorded run can be stepped backwards.
- See [the assembly, or each compiler pass](docs/c-cpp.md#the-assembly-beside-the-file),
  beside the source it came from.
- [Git](docs/git.md) with staging by line, a history graph, merges, rebases and
  pull requests.

![A C++ file and its assembly side by side, with the instructions of the cursor's line lit](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/asm.png)

### Chips and boards

- [Firmware](docs/embedded.md) for STM32, ESP32, RP2040 and many more: flash,
  debug on the chip, watch RTOS tasks, and read a crash down to its line.
- [Verilog, SystemVerilog and VHDL](docs/hdl.md): simulate, prove, and ask the
  waves why a signal has the value it has.
- [FPGAs](docs/fpga.md) with Vivado or the open-source tools: timing, pins, the
  floorplan and a logic analyzer. [Chip flows](docs/asic.md) with LibreLane and
  OpenROAD.
- [New projects](docs/build-and-test.md#new-projects) for
  [63 FPGA boards](docs/fpga.md#the-boards-blit-knows) and
  [95 microcontroller boards](docs/embedded.md#the-microcontroller-boards-blit-knows),
  with pins, clocks and flash tool filled in.

![A UART receiver's waves, and beside them why its state changed: the conditions that held, the line that set it and the values it read](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/why.png)

![A board stopped in a fault handler: the fault explained, the line that caused it, and the registers at that moment](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/fault.png)

### GPUs

- [GPU code beside its source](docs/gpu.md) for AMD, NVIDIA, Metal and SPIR-V,
  with what each kernel uses of the hardware.
- Traces and profiles from AMD's and NVIDIA's own tools, and checks for races
  and memory errors.

![A HIP kernel and its instructions, with the registers it uses and where its samples fell](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/isa.png)

### Everything around the code

- [Other machines](docs/remote.md): a folder over SSH, in a container or in
  WSL opens like a local one. Nothing has to be installed there first.
- [Notes](docs/notes.md) in Markdown, shown finished as you write, with code
  that runs in place.
- [Files that aren't code](docs/files.md): PDFs, tables, SQL, pictures,
  diagrams, packet captures and [binaries](docs/binaries.md).
- [Plugins and settings](docs/plugins.md) in Lua. Save a plugin and it reloads
  at once.

![A note with a formula, a checklist and a Python cell, the plot it made under it](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/cells.png)

## What has been tried on real hardware

blit's tests run against simulators and stand-ins, which is not the same as a
board on a desk. These were used for real:

- **Boards:** a Basys 3 (with Vivado and with the open-source tools), an
  ESP32-S3, a Raspberry Pi Pico and an STM32H743.
- **GPUs:** AMD's. Which cards, and which tools on each, is in
  [the table](docs/status.md#tried-against-the-real-thing).

Projects for the other boards were built or simulated, but never loaded onto
one. No NVIDIA tool was run on an NVIDIA GPU.
[Limits, and what was tried for real](docs/status.md) has the whole list, and
what blit can't do yet. If something doesn't work with your hardware, please
[open an issue](https://github.com/ESiegman/blit/issues).

## More

- [All the documentation](docs/README.md), also inside blit with F1.
- [Commands and keys](docs/commands.md), [every setting](init.example.lua) and
  [the Lua API](docs/lua.md).
- [Working on blit](docs/development.md): how it is built and tested.

## License

blit is free software under the [GNU General Public License, version 3 or
later](LICENSE), with one added term ([NOTICE](NOTICE)): forks and modified
versions keep the line "Based on blit by Eren Siegman" and say what they
changed. The libraries the releases carry keep their own licenses, listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
