# blit


* Note: This is a fairly completly vibe coded project that only exists for the fun of the idea, basically its just a highly opinionated IDE to match the speed of something like NeoVim with the features of a JetBrains IDE. I have only manually verified some of the code and cannot say for certain it wont be buggy in some way.

A code editor drawn by its own GPU renderer, for C++, C, HIP and Python
(and the CMake, Markdown, shell and the rest around them): Vim's modes,
language servers, Git, a debugger and a profiler, all built in and all in
C++, on macOS (Metal) and Linux (Vulkan). Every change to it is measured
before it stays; [BENCH.md](BENCH.md) has the numbers.

![blit on a small C++ project: the files, the code, and the README's preview beside it](docs/media/hero.png)

The window is a toolbar (the project and branch, what the build is doing,
the task and target, Build, Run, Debug and Search everywhere), a strip of
tools down each side (the project's files, its targets, Git, problems,
builds, the debugger, tests and the profiler on the left; the inspector,
the outline, local history and messages on the right) and the splits
between them, all in the theme's colours. What it offers follows the code:
a board, an FPGA or a GPU target shows up when the project has that kind
of code, and its commands once its tools are here.

## Code that knows what it is

clangd, pyright and any other language server, several at once (each file
to the server of its language and project): completions with their types,
problems underlined with their messages, parameter names and deduced types
between the code, colours from the server over tree-sitter's, rename across
files, references, implementations, the file's outline, the project's
symbols, header and source, formatting and fixes. And from the syntax
tree alone, for any language with a grammar: folding, breadcrumbs, sticky
scroll, brackets coloured by depth, and the selection grown node by node.

![completions from clangd, a problem underlined, inlay hints and the server's colours](docs/media/lsp.png)

Peek a definition in a box under the line, without leaving it; follow the
calls to a function and from it, a type's supertypes and subtypes; see how
many references each definition has, after its line.

<img src="docs/media/peek.png" alt="the definition of step() peeked under the line that calls it" width="49%"> <img src="docs/media/calls.png" alt="the calls to step(), as a tree" width="49%">

## Vim, as Neovim has it

Normal, Insert, Replace, Visual, Visual Line and Visual Block, the command
line, registers, macros, marks, text objects and dot-repeat, with Neovim's
keys. Search and `:s` take Vim's own regular expressions, back-references
and look-around included. Or switch the modes off and edit as anywhere else.
Either way: more carets than one (the next match, every match, a column),
each taking the command, and snippets with tab stops, the servers' and
your own.

<img src="docs/media/vimdot.gif" alt="a word changed, then the change repeated with n and ." width="49%"> <img src="docs/media/carets.gif" alt="the next matches added to the carets, all changed at once" width="49%">

Long lines wrap where you want them to, a minimap runs down the right of a
wide split, and the words of comments, strings and prose are spell-checked.

## Find anything

Go to file narrows the project's files as letters are typed; Search in files
reads a gigabyte for a word it does not have in about 5 ms; replace across
files is one undo step a file.

<img src="docs/media/find.gif" alt="Go to file narrowing as letters are typed" width="49%"> <img src="docs/media/search.png" alt="Search in files: the lines that have both words" width="49%">

## Splits, tabs and terminals

Sixteen splits, each with its own tabs, dragged where they should go; the
side panel's tree, problems, Git, profile and debugger; terminals that speak
xterm, with the mouse, re-wrapping on resize, and sixel and kitty pictures.
The tree keeps up with whatever else changes the folder, and files are
moved by dragging them onto a folder.

![three splits and a terminal](docs/media/splits.png)

<img src="docs/media/splitdrag.gif" alt="a tab dragged to the right edge, becoming a split of its own" width="49%"> <img src="docs/media/tree.gif" alt="files made and removed by another program appearing in the tree, then one dragged into a folder" width="49%">

## Git

The changed lines beside the text, blame, a Git tab for everything else:
stage a hunk or the lines chosen, diffs in one column or two, branches,
History as a graph, searched, a file's or some lines' history, conflicts
merged three ways, interactive rebase, stash, cherry-pick, tags, a file
against any revision, worktrees and submodules, and pull requests through
gh. And without Git: each file's local history, its text at every save.

<img src="docs/media/git.png" alt="the Git tab and a diff in two columns" width="49%"> <img src="docs/media/history.png" alt="a file's local history, one version against the text now" width="49%">

## A debugger and a profiler

F5 runs the program under lldb-dap, gdb or debugpy, or attaches to one
running, or opens a core file: breakpoints with conditions, hit counts and
log messages that move with their lines, breakpoints on a function or on a
variable's writes, a watch list, every thread's stack, the values in the
code, the disassembly stepped an instruction at a time, and memory read
and written. A recording with xctrace or perf becomes a flame graph, by
thread if you like, bottom-up, along a timeline, or compared with another,
and each line's cost beside the code; blit's own sampler records every
allocation and what leaked.

<img src="docs/media/debug.png" alt="stopped at a breakpoint: the stack, the variables, the line in front" width="49%"> <img src="docs/media/profile.png" alt="a flame graph of the demo program, and its functions by time" width="49%">

## Notebooks and the assembly

Jupyter notebooks open as Python with their cells and outputs, run cell by
cell in a Python console; a C or C++ file's assembly sits beside it, each
line's instructions lit as the cursor comes to the line.

<img src="docs/media/notebook.png" alt="a notebook: its cells and their outputs" width="49%"> <img src="docs/media/asm.png" alt="a file's assembly beside it" width="49%">

## Markdown, pictures and PDFs

A preview drawn as the file is typed, with Mermaid diagrams, tables and
coloured code; pictures in tabs of their own, animations and SVG too; PDFs
with their text to choose, copy and search, their links and outline.

<img src="docs/media/markdown.png" alt="a Markdown preview with a sequence diagram, a table, coloured code and a pie" width="49%"> <img src="docs/media/pdf.png" alt="a PDF with what Cmd+F found" width="49%">

## Another machine's files

`blit ssh://host/path` works on a file or a folder somewhere else as if it
were here: its tree, saves, Search in files, terminals, builds, the
debugger and the profiler all run there, through a small agent blit
carries and starts over ssh. `docker://container/path` does the same in a
container, and "Open in the dev container" makes one from the folder's
devcontainer.json.

## Make it yours

Settings, keys, commands and plugins in `~/.config/blit/init.lua` (Lua 5.5;
blit itself ships no Lua), or changed on a settings screen that writes
them there; distraction-free and presentation modes; themes previewed as
the list is walked, a
command search with every command and its keys, Search everywhere (files,
symbols, commands and settings in one box), and new projects (CMake,
Meson, uv, with tests and libraries) from a form.

<img src="docs/media/settings.gif" alt="the settings screen: relative numbers turned off, then a theme picked" width="49%"> <img src="docs/media/focus.gif" alt="distraction-free mode, then presentation mode" width="49%">
<img src="docs/media/theme.gif" alt="Choose a theme: each put on as the list comes to it" width="49%"> <img src="docs/media/commands.png" alt="the command search" width="49%">
<img src="docs/media/start.png" alt="the start screen" width="49%"> <img src="docs/media/newproject.png" alt="the New project form" width="49%">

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

## Get it

- **The installer**, on an Apple silicon Mac or x86-64 Linux (Arch
  included):

  ```bash
  curl -fsSL https://github.com/ESiegman/blit/releases/latest/download/install.sh | sh
  ```

  blit.app in Applications, or `~/.local/opt/blit` with its menu entry on
  Linux, and the `blit` command on the PATH. blit then updates itself from
  each new release, in the background, the new one starting next time;
  `blit --uninstall` takes it out again (`--purge`: its settings and data
  too). [The manual](docs/manual.md#getting-it) has the details.
- **[Releases](https://github.com/ESiegman/blit/releases)**: blit.app for
  Apple silicon Macs, and an AppImage and a tarball for x86-64 Linux.
  blit.app and the AppImage update themselves too.
- **Homebrew**: `brew tap ESiegman/blit https://github.com/ESiegman/blit`
  and `brew install --HEAD ESiegman/blit/blit`.
- **From source**, with GCC 16, CMake and Ninja:

  ```bash
  cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=g++-16   # g++ on Linux
  cmake --build build
  ./build/blit path/to/file
  ```

  On macOS `brew install sdl3 freetype gcc`; on Linux SDL3, FreeType,
  fontconfig and the Vulkan loader from the system. Lua, tree-sitter,
  HarfBuzz and the rest are in `third_party` and compiled in.
  [The manual](docs/manual.md#getting-it) has the details.

## More

- [docs/manual.md](docs/manual.md): every feature and every key, section by
  section.
- [BENCH.md](BENCH.md): every speed decision, with its numbers.
- [docs/media/make.sh](docs/media/make.sh) makes every picture above from a
  Debug build, on the demo project beside it.

## License

blit is free software under the [GNU General Public License, version 3 or
later](LICENSE), with one added term ([NOTICE](NOTICE)): forks and modified
versions keep the line "Based on blit by Eren Siegman" and say what they
changed. The libraries the releases carry keep their own licenses, listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
