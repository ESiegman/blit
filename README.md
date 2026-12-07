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
Verilog and SystemVerilog on a Basys 3, HIP on AMD GPUs, STM32 and ESP32
firmware, often on another machine over SSH. Every change to it is measured
before it stays; [BENCH.md](BENCH.md) has the numbers.

![blit with a C++ project, an STM32 board, a Basys 3 and HIP kernels as targets, and the Inspector showing a SystemVerilog module's ports and pins](docs/media/targets.png)

- [Install](#install)
- [What it is for](#what-it-is-for)
- [The window](#the-window)
- [Editing](#editing)
- [Code intelligence](#code-intelligence)
- [Finding things](#finding-things)
- [Git](#git)
- [Building, debugging and profiling](#building-debugging-and-profiling)
- [Another machine, a container](#another-machine-a-container)
- [Files that aren't code](#files-that-arent-code)
- [Plugins in Lua](#plugins-in-lua)
- [Keys](#keys)
- [Fast](#fast)
- [Building from source](#building-from-source)
- [License](#license)

## Install

On an Apple silicon Mac or x86-64 Linux (Arch included):

```bash
curl -fsSL https://github.com/ESiegman/blit/releases/latest/download/install.sh | sh
```

The installer fetches the latest release, checks its SHA-256 against the
checksum published beside it, and puts it where you alone can write:

- **macOS:** `blit.app` in `/Applications` (or `~/Applications`). Because
  curl fetched it, it carries no quarantine flag and opens without
  Gatekeeper's question.
- **Linux:** `~/.local/opt/blit`, with an entry in the applications menu.
  It tells you which system libraries are missing (on Arch, the `pacman`
  line for them: `vulkan-icd-loader`, `fontconfig`, `freetype2` and your
  GPU's Vulkan driver).

Either way the `blit` command is linked into `/usr/local/bin`, or
`~/.local/bin` if that isn't writable. Options go after `sh -s --`:
`--version v0.3.0` for a specific release, `--dir` and `--bin` for other
folders, `--no-menu` to skip the Linux menu entry, and `--system` (as root,
on Linux) to install for every user in `/opt/blit`.

**Updates.** An installed blit checks GitHub for a newer release when it
starts and once a day while it runs. When there is one, it downloads it in
the background, verifies the checksum and swaps it in; the new version is
the one that starts next time. Nothing waits on it. "Check for updates" in
the command search checks right away. `blit.opt.updates.auto = false` asks
before installing, and `blit.opt.updates.check = false` stops checking.

**Uninstalling.**

```bash
blit --uninstall            # the app, the blit command and the menu entry
blit --uninstall --purge    # and your settings, grammars, plugins and history
```

Without a working blit, the installer does the same:
`curl -fsSL https://github.com/ESiegman/blit/releases/latest/download/install.sh | sh -s -- --uninstall`.

**Other ways to get it:**

- **[Releases](https://github.com/ESiegman/blit/releases):** `blit.app` for
  Apple silicon, and an AppImage and a tarball for x86-64 Linux (glibc 2.38
  or newer: Ubuntu 24.04, Fedora 39, Debian 13 and later). The AppImage and
  `blit.app` update themselves too.
- **Homebrew** (builds `main` from source):
  `brew tap ESiegman/blit https://github.com/ESiegman/blit` and then
  `brew install --HEAD ESiegman/blit/blit`.
- **From source:** see [Building from source](#building-from-source).

Then `blit file`, `blit src/main.cpp:42`, or `blit .` for a folder. With
a blit already running, the file opens as a tab in its window. `blit -w`
waits for the tab to close (`git config --global core.editor "blit -w"`),
and `make 2>&1 | blit -` reads stdin into a new tab.

## What it is for

Each kind of project gets its own build tasks, language server, debugger,
target and templates, with nothing to set up when the tools are installed.
When a tool is missing, blit names it and the machine it is missing on, and
offers an **Install** button that goes through that machine's package
manager (pacman, apt, dnf, zypper, apk, Homebrew, or uv for Python tools)
after asking you.

| Workload | What blit does with it |
|---|---|
| **C and C++** | CMake (with presets), Meson and make found and run from the Build tab; clangd with the right compiler driver; CTest, GoogleTest, Catch2 and doctest in the Tests tab; lldb-dap or gdb; the compiler's assembly beside the file, linked line by line; Clang's or GCC's static analyzer; optimisation remarks as warnings; pybind11 and nanobind bindings that jump between C++ and Python. |
| **Python** | One Python per project (uv, `.venv`, conda, or one you choose) used by everything: pyright or basedpyright with Ruff, debugpy, pytest and coverage, a Python console, Jupyter notebooks run cell by cell, figures in a Plots tab, and profiles from Tachyon, py-spy, memray or cProfile. |
| **MATLAB** | MathWorks' language server; `buildtool`, Run the file and `runtests` as Build tab tasks; a MATLAB kept warm in the background so a run starts at once; figures in the Plots tab; `.mlx` and MAT-files readable. |
| **Verilog and SystemVerilog** | slang-server with verible beside it; Icarus Verilog and Verilator, with their messages as problems; simulation dumps (VCD, FST) as waves, read at about 600 MB/s; schematics and state machines drawn from yosys; SymbiYosys formal runs, VUnit and SVUnit tests, a failing assertion opening its counterexample's waves. |
| **FPGA (Basys 3 and others)** | Vivado (non-project mode), yosys and nextpnr builds read into timing (WNS, TNS, fmax) and resource use; a Timing tab of worst paths; a Pins tab from `.xdc`, `.pcf` and friends; a Vivado Tcl console that stays open; the ILA tab; programming with openFPGALoader or Vivado, to SRAM or flash. |
| **HIP and ROCm** | HIP projects from a template that knows your GPUs; clangd for host and device; rocgdb; rocprofv3 traces and GPU PC sampling; rocprof-compute counters in a Compute tab; the ISA tab with each kernel's registers, occupancy limits and hot instructions; GPU fault dumps from rocr-debug-agent. CUDA, GLSL, HLSL, WGSL, Slang and Metal files get colours and servers too. |
| **Embedded (STM32, ESP-IDF)** | Probes and boards found over USB (ST-LINK, J-Link, CMSIS-DAP, Black Magic, ESP USB-JTAG, RP2040 and RP2350, Digilent); flashing with probe-rs, esptool, J-Link, picotool, dfu-util or openFPGALoader; F5 builds, flashes and stops at `main`; a fault report that decodes Cortex-M faults; FreeRTOS tasks and queues; RTT, semihosting, defmt and SWO; a serial monitor; where the bytes are (sizes and a treemap from the linker map); stack depth; STM32CubeMX `.ioc` pins and clocks; ESP-IDF's Kconfig; PlatformIO; Nordic PPK2 power traces. |
| **Remote and containers** | `blit ssh://host/path` and `docker://container/path` open a folder elsewhere, with the tree, search, Git, language servers, builds, the debugger and the profiler all running there, through a small agent blit carries over. "Open in the dev container" builds one from `devcontainer.json`. |

New projects of each kind (C++, C, HIP, Python, Verilog, FPGA on a Basys 3,
STM32, ESP-IDF, MATLAB) come from a form on the start screen, locally or on
another machine.

## The window

The window has a toolbar along the top (the project and branch, what the
build is doing, the task and target, Build, Run, Debug and Stop, and Search
everywhere), a strip of tools down each side, and splits in between, all
drawn in the theme's colours.

- **Left strip:** Project, Targets, Git, Problems, Build, Debug, Tests and
  Profile, each with its own count or lamp, plus Terminal, Serial and
  Console at the foot. Plugins add their own tabs here.
- **Right strip:** the Inspector (the symbol under the cursor, an HDL
  module's ports and pins, a peripheral's registers), the Outline, local
  History, and Messages.
- **Targets follow the code.** A target appears when its kind of code is in
  the folder (an `.ioc` or STM32 sources, an ESP-IDF `sdkconfig`, HDL with
  constraints, `.hip` or `.cu` files), and says "Not set up" with a button
  that sets it up when its tools are missing.
- **The command menu.** `\` in Normal mode opens a menu of keys grouped by
  purpose (`f` files, `g` Git, `c` code, `r` run and build, `d` debug, `h`
  hardware, `s` search, `t` terminals, and more). It shows what each next
  key does, so you learn the keys by using them.
- **Sessions.** Reopening a folder brings back its tabs, splits, cursors,
  breakpoints, chosen Python and Vim registers and marks. Unsaved changes
  are snapshotted every few seconds and survive a crash.
- Distraction-free and presentation modes; themes previewed as you scroll
  through them (blit-dark, blit-light, Rosé Pine, Graphite, Paper, or your
  own); `blit.opt.editor.toolbar = false` for a plainer frame.

![stopped at a breakpoint: the Debug tab, values beside the code, and the build output](docs/media/debug.png)

## Editing

**Vim, as Neovim has it.** Normal, Insert, Replace, Visual, Visual Line and
Visual Block, the command line, registers, macros, marks, text objects and
dot-repeat, with Neovim's default keys. Search and `:s` use Vim's own
regular expressions, back-references and look-around included. Or set
`blit.opt.editor.modal = false` and edit as in any other editor.

Either way you get multiple carets (the next match, every match, a column),
jump labels, snippets with tab stops, folding, sticky scroll, brackets
coloured by depth, the selection grown node by node from the syntax tree,
soft wrap, a minimap, spell-checking of comments and strings, and a local
history of every file, saved on every save.

<img src="docs/media/vimdot.gif" alt="a word changed, then the change repeated with n and ." width="49%"> <img src="docs/media/carets.gif" alt="the next matches added to the carets, all changed at once" width="49%">

Up to sixteen splits, each with its own tabs, dragged where you want them.
Terminals speak xterm, with the mouse, re-wrapping on resize, and sixel and
kitty images. A new shell gets the project's environment (direnv, mise,
`.env`, the CMake preset's).

<img src="docs/media/splitdrag.gif" alt="a tab dragged to the right edge, becoming a split of its own" width="49%"> <img src="docs/media/tree.gif" alt="files made and removed by another program appearing in the tree, then one dragged into a folder" width="49%">

## Code intelligence

Any number of language servers at once, each file sent to the server of its
language and project: completions with types, problems underlined,
inlay hints, semantic colours over tree-sitter's, rename across files,
references, implementations, call and type hierarchies, peek definition,
code lenses with reference counts, formatting and fixes. Servers known out
of the box include clangd, pyright, basedpyright, Ruff, slang-server,
verible, MathWorks' MATLAB server, neocmakelsp, taplo, marksman,
lua-language-server and the shader language servers; any other can be added
in `init.lua`.

<img src="docs/media/lsp.png" alt="completions from clangd, a problem underlined, inlay hints and the server's colours" width="49%"> <img src="docs/media/peek.png" alt="the definition of step() peeked under the line that calls it" width="49%">

Syntax colours come from tree-sitter grammars that blit fetches and
compiles when asked (`blit --install-grammar all`): C, C++, Python, CMake,
Make, JSON, TOML, YAML, Markdown, shell, Lua, SystemVerilog, Tcl and XDC,
GLSL, HLSL, WGSL, Slang, CUDA, assembly, linker scripts, devicetree,
Kconfig and MATLAB.

## Finding things

Go to file narrows as you type. Search in files reads a gigabyte for a word
it doesn't contain in about 5 ms, with whole words, globs and scopes;
replacing across files is one undo step per file. Search everywhere
(Cmd+K) looks through files, symbols, commands and settings in one box,
and the command search (Cmd+Shift+P) finds every command by its name or its
keys. Results can go to a quickfix list (`]q`, `:cnext`).

<img src="docs/media/find.gif" alt="Go to file narrowing as letters are typed" width="49%"> <img src="docs/media/search.png" alt="Search in files: the lines that have both words" width="49%">

## Git

Changed lines in the gutter, blame, and a Git tab for the rest: stage a
hunk or chosen lines, diffs in one column or two, branches, history as a
searchable graph (with pickaxe), a file's or a range of lines' history,
three-way conflict merges, interactive rebase, stash, cherry-pick, tags,
worktrees, submodules, and pull requests through `gh`.

<img src="docs/media/git.png" alt="the Git tab and a diff in two columns" width="49%"> <img src="docs/media/history.png" alt="a file's local history, one version against the text now" width="49%">

## Building, debugging and profiling

**Build.** The Build tab finds the folder's tasks (CMake, Meson, make,
Cargo-style systems you add in Lua, ESP-IDF, PlatformIO, MATLAB, VS Code's
`tasks.json` and `launch.json`) and reads their output into problems. Run
configurations live in `.blit/run.json`.

**Debug.** F5 builds, then runs the program under lldb-dap, gdb, rocgdb or
debugpy, attaches to a running process, or opens a core file: breakpoints
with conditions, hit counts and log messages, function and data
breakpoints, watches, every thread's stack, values shown in the code,
disassembly stepped an instruction at a time, and memory read and written.
On a board the same F5 flashes it first and stops at `main`.

**Profile.** The Profile tab records with perf on Linux or xctrace on macOS
(or Python's own profilers, or rocprofv3 for a HIP program) and shows a
flame graph, by thread, bottom-up, on a timeline, or compared with another
recording, with each line's cost beside the code.

<img src="docs/media/profile.png" alt="a flame graph of the demo program, and its functions by time" width="49%"> <img src="docs/media/asm.png" alt="a file's assembly beside it" width="49%">

## Another machine, a container

```bash
blit ssh://devbox/home/me/project      # a folder there becomes the project
blit docker://dev/work                 # a running container
```

The host is anything `ssh` accepts (a `~/.ssh/config` name, `user@host`,
a port after a colon). blit copies a small agent of its own over and runs
everything there: the file tree, saves, Search in files, Git, language
servers, terminals, builds, the debugger and the profiler. Nothing needs
installing on the remote machine first. The start screen's "Connect to a
server…" lists the hosts in `~/.ssh/config`. A container on another machine
is `docker://name@host/path`, and "Open in the dev container" builds and
opens one from the folder's `devcontainer.json`.

## Files that aren't code

- **Markdown** previewed as you type, with Mermaid diagrams, tables and
  coloured code.
- **Jupyter notebooks** as Python with their cells and outputs, run in a
  Python console.
- **Pictures** (PNG, JPEG, GIF, WebP, SVG, EXR), with an inspector for
  pictures as data.
- **PDFs** with selectable, searchable text, links and outline.
- **Waves** from VCD and FST dumps; **tables** from CSV, SQLite, Parquet,
  HDF5 and MAT-files; **FPGA reports** read into sections and sortable
  tables; **firmware images** (ELF, HEX, S-records, UF2) by address range.

<img src="docs/media/markdown.png" alt="a Markdown preview with a sequence diagram, a table, coloured code and a pie" width="49%"> <img src="docs/media/notebook.png" alt="a notebook: its cells and their outputs" width="49%">

## Plugins in Lua

Settings, keys, commands and plugins live in `~/.config/blit/init.lua`
(Lua 5.5, built in). A project can have its own `.blit/init.lua`, which
runs only once you trust the folder. With no Lua files at all, there is no
Lua in the process and it costs nothing. [init.example.lua](init.example.lua)
lists every setting with its default.

```lua
-- ~/.config/blit/init.lua
blit.opt.font.size = 14
blit.opt.keys.leader = " "

blit.map("i", "jk", "<Esc>")
blit.map("n", "<leader>w", ":w<CR>")

blit.command("Upper", function(a)            -- :Upper, :'<,'>Upper
  local lines = blit.lines(0, a.line1, a.line2)
  for i, l in ipairs(lines) do lines[i] = l:upper() end
  blit.set_lines(0, a.line1, a.line2, lines)
end, { range = true })

blit.plug("someone/a-plugin")                -- :PlugInstall fetches it
```

The API covers mappings, commands, Neovim-style events, buffers, timers,
background programs (on this machine or a remote one), pickers and floating
boxes, marks and gutter signs, completion and hover sources, build systems,
test runners and project templates, themes, layouts, the quickfix list,
right-click menus, file-tree decorations, and the UI itself: **side panel
tabs and right-strip tool windows**, toolbar buttons, status bar items and
command menu keys.

**Hot reload.** Saving one of a plugin's files in blit reloads that plugin,
and only it. Everything the plugin made (mappings, panels, timers, running
programs, menu items) is removed first, so nothing is left over, and a
panel that was showing comes back at the row you had chosen. State that
should survive a reload goes in `blit.plugin.state()`.
`:PlugLoad ~/Dev/my-plugin` loads a plugin you're working on from anywhere.

### Example: a droplets panel

A plugin is a folder in `~/.local/share/blit/plugins/` with `plugin/*.lua`
to run. This one lists DigitalOcean droplets through `doctl` in a tab of
the side panel, with keys to refresh and destroy, and a command menu entry
(`\ D d`) to toggle it:

```lua
-- ~/.local/share/blit/plugins/droplets/plugin/droplets.lua
local st = blit.plugin.state({ droplets = {} })   -- kept across reloads

local function refresh()
  blit.system({ "doctl", "compute", "droplet", "list",
                "--format", "ID,Name,PublicIPv4,Status", "--no-header" }, {}, function(r)
    if r.code ~= 0 then return blit.notify("doctl: " .. r.stderr, "error") end
    st.droplets = {}
    for line in r.stdout:gmatch("[^\n]+") do
      local id, name, ip, status = line:match("^(%S+)%s+(%S+)%s+(%S+)%s+(%S+)")
      if id then st.droplets[#st.droplets + 1] = { id = id, name = name, ip = ip, status = status } end
    end
    blit.panel.refresh("droplets")
    blit.panel.badge("droplets", #st.droplets > 0 and tostring(#st.droplets) or nil)
  end)
end

blit.panel.add("droplets", {
  title = "Droplets", icon = "server", empty = "No droplets",
  render = function()
    local rows = {}
    for _, d in ipairs(st.droplets) do
      rows[#rows + 1] = { text = d.name, detail = d.status, icon = "server",
                          detail_ink = d.status == "active" and "added" or "warning", droplet = d }
      rows[#rows + 1] = { text = d.ip, indent = 1, ink = "muted", droplet = d }
    end
    return rows
  end,
  open = function(row) blit.notify("ssh root@" .. row.droplet.ip) end,
  keys = {
    { "r", refresh, "refresh" },
    { "x", function(row)
        blit.ui.select({ "No, keep it", "Yes, destroy " .. row.droplet.name }, { prompt = "Destroy?" },
          function(_, i)
            if i ~= 2 then return end
            blit.system({ "doctl", "compute", "droplet", "delete", row.droplet.id, "--force" }, {}, refresh)
          end)
      end, "destroy" },
  },
  actions = { { icon = "refresh", tip = "Refresh", run = refresh } },
  on_show = refresh,
})

blit.menu.group("D", "droplets")
blit.menu.add("Dd", "show droplets", function() blit.panel.toggle("droplets") end)
```

A fuller version of this plugin (creating MI300X droplets, cost so far, an
SSH readiness check, a status bar item) looks like this:

![a Droplets tab in blit's left strip, listing one MI300X droplet with its address, uptime and cost](docs/media/plugin.png)

The manual's [Scripts and plugins](docs/manual.md#scripts-and-plugins)
section has the whole API.

## Keys

Keys are a Mac's; on Linux, Ctrl is the editor's key where Cmd is here,
except that with Vim's modes on, a Ctrl key Vim knows is Vim's (the editor's
command moves to Ctrl+Shift or Alt; the manual's
[Keys without Cmd](docs/manual.md#keys-without-cmd) has the list).

| | |
|---|---|
| Command search; look up what keys do | Cmd+Shift+P; then Option+K |
| Search everywhere | Cmd+K |
| Go to file / Search in files | Cmd+P / Cmd+Shift+F |
| The command menu | `\` in Normal mode |
| Side panel / file tree | Cmd+B / Cmd+Shift+E |
| Terminal along the bottom | Ctrl+\` |
| Build tab; run its task; stop | Cmd+Shift+U; Cmd+Shift+B; Cmd+. |
| Debug; breakpoint; step over, into, out | F5; F9; F10, F7, Shift+F11 |
| Flash the board | Cmd+Ctrl+B (`gB` in Normal mode) |
| Definition; peek; references; rename | F12; Option+Shift+F12; Shift+F12; F2 |
| Next problem | F8 |
| Back / forward through jumps | Ctrl+- / Ctrl+Shift+- (Vim's Ctrl-O / Ctrl-I) |
| Split right / down | Cmd+\\ / Cmd+Shift+\\ |
| Markdown preview, notebook view | Cmd+Shift+V |
| Settings | Cmd+, |

"Show the key conflicts" (`\ s K`) lists every mapping that shadows
another. [docs/manual.md](docs/manual.md) has every key, section by section.

## Fast

Measured on an M5 Pro MacBook (and, where it says so, a Ryzen 9 9950X3D with
a Radeon RX 7900 XT on Linux); [BENCH.md](BENCH.md) has how, and every
round since the first.

| | |
|---|---:|
| Frames a second scrolling at 2560×1600, drawing every frame | 17,800 to 20,700 (Linux: 25,500 to 26,900) |
| CPU per frame | 43 µs |
| A key, from the event to the frame on its way to the screen | 247 µs |
| The visible text made into cells, a whole 4K frame | 1.2 µs |
| Typing at the far end of a 64 MB line | under 0.3 ms a key |
| Opening a 1 GB file | 17.7 ms |
| Search in files, a word not there, 1 GB | about 5 ms |
| Launch to the first frame | 114 ms (Linux: 25 ms) |
| Idle | no frames, 0.04% of a core |

Language servers, Git, builds, profilers and flash tools all run as
separate processes or on their own threads, so none of them can hold up
typing. [How it is fast](docs/manual.md#how-it-is-fast) explains the design.

## Building from source

blit builds with GCC 16 (C++26), CMake and Ninja:

```bash
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=g++-16   # g++ on Linux
cmake --build build
./build/blit path/to/file
./build/blit --install-grammar all                         # syntax colours
```

- **macOS:** `brew install sdl3 freetype gcc`, plus Apple's Command Line
  Tools (`xcode-select --install`) for the Metal shaders. The build makes a
  `blit.app` too; `cmake --install build --prefix /Applications` installs
  it.
- **Linux:** SDL3, FreeType, fontconfig, the Vulkan loader and a Vulkan
  driver, and libpng, libjpeg-turbo, giflib and libwebp for pictures
  (librsvg for SVG, poppler's tools for PDFs). On Arch:
  `pacman -S gcc cmake ninja sdl3 freetype2 fontconfig vulkan-icd-loader vulkan-radeon libpng libjpeg-turbo giflib libwebp librsvg poppler`
  (`vulkan-intel` for Intel).

Lua 5.5, tree-sitter, HarfBuzz, Hunspell, SQLite and the rest are vendored
in `third_party` at pinned versions and compiled in. A Release build is the
editor alone; the tests and benchmarks are built in a Debug build (see the
manual's [Testing](docs/manual.md#testing)).

## More

- [docs/manual.md](docs/manual.md): every feature and every key.
- [BENCH.md](BENCH.md): every speed decision, with its numbers.
- [init.example.lua](init.example.lua): every setting, with its default.
- [docs/media/make.sh](docs/media/make.sh) makes most of the pictures here
  from a Debug build, on the demo project beside it.

## License

blit is free software under the [GNU General Public License, version 3 or
later](LICENSE), with one added term ([NOTICE](NOTICE)): forks and modified
versions keep the line "Based on blit by Eren Siegman" and say what they
changed. The libraries the releases carry keep their own licenses, listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
