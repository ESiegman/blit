# Working on blit

For working on blit itself: what it keeps where, how the source is laid out, the GPU backends, and the tests and CI.

On this page:

- [blit's own state](#blits-own-state): [The performance HUD](#the-performance-hud) · [Which line drew it](#which-line-drew-it)
- [Layout](#layout): [Domains](#domains) · [The reference pages](#the-reference-pages)
- [Shaders and GPU backends](#shaders-and-gpu-backends): [Characters and emoji](#characters-and-emoji)
- [Testing](#testing): [Soak tests](#soak-tests) · [Tests run as an account of their own](#tests-run-as-an-account-of-their-own) · [Building and testing on any Linux](#building-and-testing-on-any-linux)
- [CI and releases](#ci-and-releases): [Vendored code](#vendored-code) · [Caching](#caching) · [Own runners](#own-runners) · [Signing a release](#signing-a-release) · [Mac signing](#mac-signing)

## blit's own state

**Show blit's own state** (`\ xs`) opens a tab of what blit is using and
doing: its memory in use (resident), the open tabs and how much text they
hold, terminals, pictures, PDFs, tables, waves and profiles, the memory of
Lua (init.lua and the plugins), the language servers; what is working in
the background; and the slow operations, newest first: anything on the
main thread (a key, a click, a worker's news, drawing a frame, a script)
that took longer than `blit.opt.diag.slow_ms` (100), with what it was and when.
What works in the background is one list (src/base/runningjobs.hpp): a
job says its name, how far it is and how it is stopped once, where it
starts (`TaskRunner::job` with `JobFacts`, or `running_jobs().begin`).
**Stop a background job…** (`\ xj`) stops one of those that can be
stopped, that one alone: a task or run, a check, a recording, a
download, or a program of a plugin's. **Show the work under way** (`\ xw`, or a click on
the status bar's progress) lists what is under way now over everything
said, each at its time (see [the status bar](editing.md#tabs-line-numbers-indent-lines-the-status-bar)).

### The performance HUD

**Performance HUD (on or off)** (`\ xh`), or `blit.opt.perf.hud = true`
in init.lua, puts a box over the window's top right, in the theme's
colours, with:

- the frames drawn in the last second, and the frame times over the last
  240 frames: the last, the average, the 99th percentile and the most (a
  frame's time is the main thread's work since the frame before: the
  input, the timers, the layout and drawing; not the wait for the display
  or for something to happen);
- a graph of those frames, a bar each, against the display's budget (a
  line: 6.9 ms at 144 Hz), amber over it and red over twice it;
- the display's rate as measured, and how many of the last 240 frames
  drawn while something moved missed their refresh (see
  [frame pacing](#frame-pacing));
- each subsystem's share of a frame, its last and its average in ms: the
  input (keys, the mouse, a worker's news), the terminals, the language
  servers, Lua (plugins' timers and events), files and git, the layout,
  the text made into cells, the glyphs put in the atlas, handing the frame
  to the GPU, and what is none of them; and the wait for the display;
- the memory: resident, the most it has been, blit's own (without files'
  pages mapped), and the parts blit knows the size of: the open text, Lua,
  the glyph atlas, the terminals' screens and the lines they keep, the
  pictures on the GPU (read twice a second).

The subsystems are timed only while the HUD is on; off, each costs a test
of one flag. While it is on it is drawn again twice a second, so its
figures (and its frames a second) move while nothing else does.

The last 64 commands run (by their keys, the command search, a script or
a plugin) and chords pressed (with Cmd, Ctrl or Alt, a function key, Esc)
are kept, whether the HUD is on or not, for a crash report of blit's own
(`blit.opt.crash.reports`, [When blit crashes](install.md#when-blit-crashes)): its
handler writes them with the last frame's time and the memory, each with
how long before the crash it ran.

### Which line drew it

In a Debug build, **Inspect blit's interface (on or off)** (`\ xI`) says
of anything in blit's own window which source line drew it and which one
takes a click on it. These are often two: a box drawn over a button is what
is seen, and the click may still be the button's. What is under the mouse is
outlined in the accent, the region a click there is for in the warning's
colour, and a box in a corner away from it has:

- what is drawn there (a split's text, a box of cells, words of one, a
  label, an icon, a fill, a picture), with its file, line and function, its
  bounds and what of them shows once it is clipped, what it is in and how
  far from its edges, its padding;
- its font and size, the cell's glyph slot, character and ink, its colour
  and the theme's name for it;
- its pipeline, which of the frame's draws it is, and how often it changed;
- what a click there is for, with the line that says so, its bounds and what
  of them shows;
- what else is drawn there, over or under it, and how many draws cover the
  pixel.

A click holds the place instead of clicking (with Alt it is an ordinary
click, to open a menu and look at that). While a place is held:

| Key | What it does |
| --- | --- |
| Up, Down | the thing over or under, where more than one is drawn |
| Return | opens the line that drew it |
| Shift+Return | opens the line of the region a click is for |
| `p` | its padding, or its distances from the edges of what it is in, in pixels |
| `a` | the edges beside it that line up with its own, and in red those that miss by a few pixels |
| `o` | overdraw: each place drawn more than once, from blue (twice) to red (five times or more) |
| `h` | click regions with nothing drawn in them (amber) or all covered by something else (red) |
| `r` | what the last frame that changed anything changed |
| Esc | lets the place go; once more, turns the inspector off |

It looks at the frame before the one it is drawn in, and leaves itself out.

How it knows: a painter's line is taken by itself, as the default argument
of the call that paints (src/editor/paintsite.hpp); a helper that paints for
others takes a `PaintSite` last and hands it on, so that the line is its
caller's. A new control says where its clicks go with one line beside its
painting, `paint_hit(fd, part, rect, "button", "Build")`
(src/editor/paintnote.hpp); `part` is one of `PaintPart`, which is in the
order `App::handle_event` offers a click. The renderer puts both in an index
(src/view/paintindex.hpp) before the frame is sorted and batched into draws,
and only while the inspector is on. A Release build has none of it:
`PaintSite` is an empty type there and the frame has no place for an index
(tests/paintrelease_test.cpp). Only blit's own window can be inspected.

### Frame pacing

Frames are timed to the display's refreshes (src/editor/framepace.hpp, which
is played displays of 60 to 144 Hz and one of a varying rate by
tests/framepace_test.cpp):

- While something moves (a scroll, the cursor's glide), a frame is drawn for
  each refresh, and what moves goes a whole refresh's worth in each, however
  unevenly the main loop wakes.
- When all that moves is a fade (the scroll thumb going, the pulse on a line
  jumped to), about 60 frames a second are drawn: every second refresh at
  120 Hz, every fourth at 240 Hz. A key typed meanwhile does not wait for it.
- When nothing moves, none are.
- The rate is the one the system gives until the frames' times on the screen
  say otherwise: 59.94 Hz, a compositor that shows every other frame, or a
  display that follows the frames (variable refresh), where the motion goes
  by the clock instead.
- On a Mac the window's display link says when the refreshes are. It asks a
  ProMotion display for its full rate while something moves and for about 60
  during a fade, and rests otherwise, so that the display can slow down. The
  first refreshes it tells of after a rest can be some milliseconds wrong:
  they are moved to the ones frames were last shown at.
- How frames reach the screen there goes by the display's rate
  (App::apply_present_mode): with vsync at about 60 Hz, "immediate" on
  faster ones, where vsync leaves out every second refresh.

The times on the screen come from Metal's presented handlers, from
VK_KHR_present_wait, or, without that, from when the swapchain has an image
free again.

`blit --bench pace FILE` scrolls a window for four seconds, with rests, and
prints what came of it: `display_hz`, the rate measured; `shown`, the frames
whose time is known; `dropped`, the refreshes that had no new frame, and
`dropped_at_start`, those of a scroll's first frames; `begun_to_shown_ms`, how
long a frame takes to be on the screen. `--bench idle`
counts the frames an idle window draws. `tests/framerate.py BLIT --strict
--seconds 5` runs both at 60 and 120 Hz, in windows of display servers of its
own (Weston, Xvfb), and fails if one frame is dropped. That is for a machine
with nothing else to do: as a test in ctest it allows a few.

## Layout

The sources are in a folder for each library they are compiled into, from
the bottom up, each with its CMakeLists.txt (which lists its sources one to
a line, and which the top CMakeLists.txt adds with add_subdirectory):

```
src/base/     blit_base: JSON, patterns, shell words, strings, paths, addresses, CSV, starting programs, the main thread's queue
src/agentcore/ blit_agentcore: what blit and its agent are both built with (text storage, the finder, files, ptys, serial ports, the wave readers)
src/core/     blit_core: editing, settings, files here and on other machines, the engines that know no window
src/view/     blit_view: what is drawn, as cells, without a window (fonts, shaping, the grid)
src/syntax/   blit_syntax: tree-sitter and colours
src/lsp/      blit_lsp: the language server client
src/archive/  blit_archive: archives read as folders
src/sign/     blit_sign: release signatures
src/gpu/      blit_gpu: the GPU (Vulkan; Metal on a Mac) and pictures read into pixels; on a Mac, the editor's other Objective-C
src/editor/   the editor (blit) but App: the engines, models and views its features use, the renderer, the tabs' views
src/app/      the editor (blit): App, its features (app*.cpp) and main.cpp
src/agent/    blit-agent, which runs on another machine: its source, its protocol, its builds for Linux, Windows and Macs (build.sh, check.sh; windows/ has what Windows does otherwise)
src/alloc/    blit_alloc, the allocation sampler a profile puts into the program
agents/bin/   the agents src/agent/build.sh builds here (not in git: a configure fetches a release's, cmake/agents.cmake)
```

The editor's files are split by one rule: App and its features, the files
named app* (each feature's app*.cpp and its header) and main.cpp, are in
src/app; every other file compiled into the editor is in src/editor. A file
compiled only on another system (a .m, a *_mac or *_linux file) or a
header with no .cpp is with the library that uses it or, when several
libraries do, with the one below them all (src/core/highlight.hpp, which
blit_view and blit_syntax both include). The agent is built from its own
source and blit_agentcore (src/agentcore: the finder, the terminal's
pseudo-terminal, the wave readers...), the same objects blit_core links;
src/agentcore/sources.txt lists them for CMake, the agent's Linux build
(src/agent/build.sh) and its sources' hash (check.sh) alike, and none of
them knows it is in the agent (what only blit's finder does, another
machine's folders and Vim's patterns, it is given: src/core/findmore.cpp). Each library's include directories are its own folder and those
of the libraries below it (the editor's: src/app and src/editor as well),
so `#include "x.hpp"` finds a header in any of them, and a header of a
library above cannot be included at all; `.github/ci/layers.py` checks the
includes against the libraries' links, and that each source is in its
library's folder.

[layout.md](layout.md) lists every module in src/, under its folder,
with what its first comment says it is (written by
`.github/ci/layout.py build-debug`, and checked current in CI). The main
ones:

```
src/agentcore/buffer.*          piece tree, loading, saving
src/core/editor.*           cursor, selection, movement, edits, undo
src/agentcore/scan.hpp          newline and ASCII scanning (portable vector code)
src/core/config.*           settings: their defaults, checking what init.lua sets, built-in themes
src/view/font.*             finding fonts, FreeType glyph atlas, italic/bold faces, ligature slices
src/view/shape.*            HarfBuzz shaping, for ligatures
src/base/json.*             JSON reader and writer
src/lsp/lsp.*               language server client: processes, messages, every open document's sync
src/app/applsp.cpp          squiggles, completion list, popups, references and the other places a name leads, the outline, project symbols, uses, header/source, rename, formatting, code actions, hints, colours
src/editor/tree.*           the file tree: reading folders in the background, new, rename, trash, icons
src/app/apppanel.cpp        the side panel: tabs, the tree, the problems list
src/app/apptabs.cpp         the open files: the tab bar, switching, closing, reordering; line numbers
src/app/appsplit.cpp        splits: placing them, dividers, dragging tabs, groups and files between them
src/editor/splittree.*      the tree of splits and the sizes in it, those locked too
src/editor/layouthistory.*  layout undo: the arrangement's steps, and what going back to one comes to
src/app/applayout.cpp       layout undo and redo, a split maximized, a split's size locked
src/editor/tabbar.hpp       a split's tab bar and line numbers as cells
src/core/vim.*              modal editing: modes, counts, operators, motions, text objects, registers, marks and jumps, the command line
src/app/appvim.cpp          keys on their way to Vim, what it asks of the application, the bottom line, search matches, the block selection
src/app/appmacros.cpp       a recorded macro's keys as text in a tab, saved back
src/editor/bookmarks.*      bookmarks: a line found again in a changed text, a place followed through edits, their table in state.db
src/app/appbookmarks.cpp    bookmarks followed in open files, their tab in the side panel and the drawer
src/editor/git.*            git: running it on a thread of its own, reading what it prints, comparing lines
src/app/appgit.cpp          the Git tab, marks beside changed lines, blame, diff tabs, files read again
src/editor/textbox.hpp      text as cells, for popups and the panel
src/syntax/grammars.*       fetching and building tree-sitter grammars
src/syntax/owngrammars.*    the grammars that are part of blit (gccmd/: GCC's machine descriptions; sql/: SQL; http/: network requests), with their queries
src/syntax/syntax.*         tree-sitter worker: loading grammars and queries, parsing, highlighting
src/core/highlight.hpp      style runs, shared between the worker and the renderer
src/base/match.*            Lua patterns, for query predicates and a build's output
src/agentcore/commonregex.* regular expressions as most tools write them, run by Vim's engine (src/agentcore/regex.*)
src/view/grid.*             visible text -> cell grid
src/view/gridshown.cpp      rows of it that show something else than their line's text (a note's lines drawn)
src/editor/render.*         a frame: the cells of each view and box, the uniforms and the draws
src/editor/frame.hpp        what a frame shows (views, popups, pictures, theme) as plain data, for the painters: render.hpp is the GPU's, which few files need
src/base/paths.*            the home folder and ~, programs on PATH, and where package managers put them
src/base/process.*          starting programs, the one way: argv, environment, folder, pipes close-on-exec, default signals, a time limit and a stop (CI: .github/ci/greps.py)
src/core/compat.hpp         stand-ins for the newest compiler and library (function_ref, #embed), so that clang tools on an older system can read the code
src/gpu/gpu.h               the GPU interface (C): window or offscreen image, atlas, cells, draws
src/gpu/gpu_metal.m         the Metal side (Objective-C, built by Apple's clang)
src/gpu/gpu_vulkan.cpp      the Vulkan side (Linux): the window's swapchain or an offscreen image, the pipelines and their cache
src/app/app.*               window, input, scrolling, the frame loop
src/app/appfx.cpp           looks and motion: radii and shadows, what the mouse is over, fades, the cursor's glide
src/agentcore/fuzzy.*           the fuzzy matcher: scores a name against the letters typed, and the closer match by words' starts; finding a word with its rarest byte
src/core/threads.*          work spread over several threads, for code that would rather not include <thread>
src/agentcore/qos.hpp           how soon a worker thread's work is wanted, told to the scheduler
src/agentcore/finder.*          the list of files under a folder (.gitignore heeded), names ranked, text searched; on its own threads
src/core/findmore.*         what only blit's finder does: another machine's folders (walked and searched by its agent), the session's other folders, Vim's patterns
src/agentcore/vfs.*             files read whole or in part, folders made, the freedesktop trash, folders polled: one way for blit and its agent
src/app/appfind.cpp         the box that finds files and text (and everything, Search everywhere), and the path typed where file dialogs used to be
src/app/appstatus.cpp       the status bar: the repository, the file, the cursor, problems, the language
src/app/appstart.cpp        the start screen, and the files and folders opened lately
src/app/appsession.cpp      sessions: each project folder's tabs, splits, cursors and side panel, kept and brought back
src/core/remote.*           another machine's files over ssh: the connection, starting blit's agent there, its calls
src/editor/remotetable.*    a CSV too large to fetch, read as a table by the agent there (kTable), its rows fetched as they are shown
src/agentcore/sample.*          one look at a machine: CPUs, memory, swap, load, the busiest processes (built into the agent too: kSample)
src/editor/slurm.*          a batch scheduler's calls (submit, list, cancel, signal, show), Slurm's: sbatch, squeue --json, scancel, scontrol, sacct
src/editor/condor.*         the same for HTCondor: condor_submit, condor_q -json, condor_rm, condor_history
src/editor/jobrows.*        a batch job's row in the Build tab, and its keys
src/app/appslurm.cpp        every batch job of the user's: submitted, listed in the Build tab, watched while it is in the queue, its log, cancel and node, and the status bar's word
src/app/appremote.cpp       files from another machine in the editor: read on a thread, the tab there at once
src/core/profile.*          profiles: recording with perf or xctrace (here or on another machine), reading what they record
src/app/appprofile.cpp      the Profile tab, a profile's tab (flame graph, functions), inline performance labels
src/editor/profwrite.*       a profile written as speedscope's JSON or collapsed stacks, for other viewers
src/core/term.*             a terminal's screen: an xterm-compatible parser, colours, the history
src/core/termkeep.*         terminals that outlive blit: the process each one's program runs under (`blit --keep-terminal`), started, joined, ended
src/agentcore/kernelkeep.*  kernels that outlive blit: the process each runs under (`blit --keep-kernel`, or the agent there), what its cells gave held for the blit that joins, the cells still to run
src/agentcore/keepwire.*    what blit and those that keep something for it say to each other: named fields, sockets in a folder only the user can enter
src/agentcore/treemem.*     the memory a program and all it started use, now and at most
src/app/appkeptkernels.cpp  a file opened joined to the kernel it had, and the list of those kept
src/core/keptoutput.*       what a kept terminal wrote last, in the sizes it had, for the blit that joins it
src/agentcore/pty.*             programs under a pseudo-terminal (built into the agent too)
src/app/appterm.cpp         terminal tabs: the shell (here or remote), drawing, keys, selection, scrollback; the split along the bottom
src/app/appcommands.cpp     the command list: each area's commands gathered, the command search, the keys for what had none
src/app/appcommands_*.cpp   the commands of the areas that are features of their own (git, the debugger, the boards, the HDL...)
src/editor/dap.*            the Debug Adapter Protocol: the debugger's process (here or remote) and its messages
src/app/appdebug.cpp        debugging: breakpoints, the session, the Debug tab, the stopped line
src/editor/gpucode.*        GPU code from any vendor: the interface each one's adapter fills in (`GpuVendor`), and what they share: a listing's text, a kernel's resources
src/editor/gpuamd.cpp, gpunvidia.cpp, gpumetal.cpp, gpuspirv.cpp  the adapters: AMD's ISA, CUDA's SASS and PTX, Metal's AIR, SPIR-V from five shading languages
src/editor/gpuflow.*,       src/app/appkernelcheck.cpp  what a kernel's code says of its threads: where they part, barriers some never reach, the lines whose values are spilled; gpuamdflow.cpp and gpunvidiaflow.cpp say what each instruction does
src/editor/isa.*,           src/app/appisa.cpp  AMD's assembly, remarks and samples read; the ISA tab: a file's or a program's GPU code, its kernels' resources, PC samples beside it
src/editor/gpukit.*,        src/app/appgpukit.cpp  the GPU's smaller tools: instructions in words, ISA comparing, occupancy, the project's ROCm and GPUs, hipify shown first, the porting lint, sweeps
src/editor/bankpattern.*    what a GPU memory access costs with nothing run: bank conflicts, lines, the changes that cost less
src/editor/gpumemory.*, gpucopies.*  a trace's GPU memory (peaks, holes, leaks) and its copies that could overlap with work, from any vendor's trace
src/editor/gpugraph.*, gpugraphdot.cpp, gfxcommands.*  CUDA, HIP and SYCL graphs and a frame's command buffers, read into one format and drawn
src/editor/gpulinks.*       what GPUs sent each other in a trace, over which link (nvidia-smi's and amd-smi's text), and how much of it that took
src/editor/omniprobe.*,     src/app/appomniprobe.cpp  Omniprobe's memory analysis: accesses not coalesced, LDS bank conflicts, as problems and a report
src/editor/gpurace*.*,      src/app/appgpurace.cpp  races between the CPU and the GPU: the program built again with a checker (src/editor/gpurace/, or Scabbard) and run, its report as problems and a page
src/editor/coz.*,           src/app/appcoz.cpp  causal profiles (Coz): run, read as its viewer reads them, the lines by impact
src/editor/cmdbench*.*,      src/app/appcmdbench.cpp  commands benchmarked: timed in turn (blit --bench-commands), outliers and noise, the order, against earlier commits
src/editor/build.*          what a folder builds with: CMake, Meson, make, autotools, Ninja, uv and pip, and their tasks
src/app/appbuild.cpp        the Build tab, the Run button, the output terminal; the folder looked at on a thread
src/editor/project.*        new projects: the kinds (C++, HIP, C, Python, Verilog, FPGA, STM32, ESP-IDF, Arduino, PlatformIO, Zephyr, MATLAB), their fields, the files and commands they make
src/editor/libraries.*      where libraries are looked up: vcpkg's ports and usage notes, ROCm's packages, pkg-config, PyPI
src/core/fsio.*             files and small commands, here or on another machine
src/editor/markdown.*       Markdown parsed and laid out as rows of styled cells (blocks, inline styles, tables, lists)
src/editor/diagram.*        Mermaid diagrams as pictures: the drawing (shapes, text), the text measured and drawn from the font's outlines, shapes, arrowheads, curves
src/editor/flowchart.cpp    flowcharts and state diagrams laid out in layers (ranks, crossings, balance, subgraphs as blocks with ports), as drawings; the same layout for other kinds (diagram_layered)
src/editor/classdiagram.cpp  class diagrams and entity relationship diagrams: boxes of members, tables, relations' ends (triangles, diamonds, crow's feet)
src/editor/sequence.cpp     sequence diagrams laid out: participants, lifelines, messages, activations, notes, frames, as drawings
src/editor/pie.cpp          pie charts laid out: wedges, their shares, a legend, as drawings
src/editor/gantt.cpp        Gantt charts (dates read and written, after/until, days left out, the axis's ticks) and timelines, as drawings
src/editor/mindmap.cpp      mindmaps laid out as a balanced tree from the root, as drawings
src/editor/wavedrom.cpp     WaveDrom timing diagrams: the signals' waves, points, arrows and constraints as drawings
src/editor/timingcheck.*    WaveJSON read (as its examples write it), and its named constraints read and checked against the waves
src/editor/statemachine.*   a Mermaid state diagram as a machine: stepped by its events, checked for what is unreachable or missing
src/editor/diagramlang.*    the diagram languages (Mermaid, WaveDrom, PlantUML, D2, C4, blit's own blocks): their fences, files and readers, each saying its diagrams again as Mermaid with the line each statement is from and what is left out
src/editor/diagramsay.hpp   what those readers share: statements with their lines, words as labels, a flowchart built up node by node
src/editor/plantuml*.cpp    PlantUML read: what its kinds share and which kind it is (plantuml.cpp), then sequence and state, class and component, activity, and mindmap, work breakdown and Gantt
src/editor/d2*.cpp, c4.cpp  D2 read (its maps in d2parse.cpp), and C4's macros
src/editor/diagramtab.*,    src/app/appdiagramview.cpp  diagram tabs: a feature's diagrams (diagrampage.hpp) laid out with their words, a node lit, painted on a thread into a picture tab
src/editor/irgraph.*        a compiler's IR as diagrams: a function's control flow, its dominator tree, a file's calls, large ones in groups
src/editor/hlssched*.cpp    HLS schedules: Vitis HLS's and Bambu's read into one model (hlsschedule.hpp), what holds each operation and loop back, lines worked out from the source, drawn
src/editor/sysblocks.*      systems of blocks (.blocks): their text read and checked, the canvas's edits as changes to it; sysblocksdraw.cpp lays them out on a grid, routes the wires and draws them
src/app/appsyscanvas.*      the canvas: its keys and the mouse, over the diagram tab that follows the file
src/editor/diagramsave.*    a diagram as a PNG's or an SVG's bytes
src/editor/mathdraw.*       TeX's math as pictures: a formula tidied and checked, laid out by MicroTeX (third_party/microtex), painted, placed among a preview's cells
src/editor/raster.*         the rasterizer of diagrams and math: exact-area anti-aliased fills, strokes with joins, caps and dashes
src/editor/memmap.*,        memmapld.cpp, memmapdraw.cpp, src/app/appmemmap.cpp  a chip's memory map: its text read and laid out, a linker script and a C header written, a script read back in, drawn as a diagram
src/editor/queuemodel.*,    queuesim.cpp, queuepage.cpp, queuemeasure.*, queuewaves.cpp, queuetrace.cpp, src/app/appqueues.cpp  a model of queues: its text read and answered by formula or a simulation, drawn as a diagram, a run's waves or trace set beside it
src/editor/notemd.*         a note's Markdown read: links, tags, front matter, tasks, math, callouts, cells, each with its place in the text
src/editor/notefiles.*      the notes blit makes and writes in: a new note's file by the name typed, today's, a captured line, links and tasks as rows
src/editor/notetemplate.*   a new note from a template, filled in; the daily notes' days, before and after
src/editor/kanban.*         the project board's cards and columns, and a move as an edit of the card's own line; todos.* reads the comments, decisions.* the records (docs/adr)
src/editor/notetasks.*      the Tasks tab's rows, by when tasks are due, by day or by note; what waits for what, and loops of it; a task ticked in its note
src/editor/noterepeat.*     the day a task that repeats is due again
src/editor/noteplan.*       the tasks laid out on days and hours, and the change to a line that puts one at another time
src/editor/noterefile.*     a task or section moved to another note: what goes with it, where it is put, the links that follow
src/editor/notelinks.*      links between notes: the note one names, names completed after [[, mentions without one, the edits a move asks for, the Links and Tags tabs' rows
src/editor/notelive.*       a note's lines drawn as they mean, for where it is edited, each character with its column in the text; the blocks drawn as one
src/editor/noteprops.*      a note's properties: their types (Properties.md, or guessed), a value read and checked, dates by words, the change that puts one in or takes it out
src/editor/notequery.*      ```query blocks: read, a mistake said with its columns, answered from what the index has, written as Markdown with its links
src/editor/notequeryrun.*   one asked of the notes' index, with the text of open notes not saved yet; the mistakes in a note's blocks and front matter
src/editor/noteoutline.*    a note's headings with the properties in the list right under each: read, one put in or taken out
src/editor/noteview.*       a query as a table to work in: its lines changed by its keys, those kept in Views.md, its rows, a cell changed where its note says it
src/editor/notelists.*      a note's lists by the keys: an item in or out a level, up or down, a new one, numbers counted again
src/editor/notefolders.*    several folders of notes: a note's place in them, which may link to which, what a link names, the list as it is kept
src/editor/sqldb.*          the databases SQL runs on, an adapter each: tables listed, statements checked without being run, run; sqltext.* reads the SQL
src/editor/notehealth.*     the notes checked: broken links, notes nothing links to, unused pictures, near tags, empty notes; the fixes as edits, the list as text
src/editor/notesdb.*        every note in one SQLite full-text index: the folder looked through, what changed read again, searched by words, tag: and path:
src/editor/notesall.*       the indexes of every folder of notes asked as one, with what each may see of the others
src/editor/notesindex.*     that index kept current off the main thread (the folder watched, blit's own saves), and asked
src/app/appnotes.cpp        "Find in notes…" and the notes' other commands, the notes folder's index started when first asked for, the Notes window opened or handed to
src/app/appnotefolders.cpp  the folders of notes open, the list of them kept, what each is allowed ("Notes folders…")
src/app/appnotelinks.cpp    links between notes: completed, followed (the note made), peeked at, rewritten when a note moves; the Links and Tags tabs
src/app/appkanban.*         the project board: TODO comments and tasks as cards in columns, decision records beside them
src/app/appnotelive.cpp     a note shown finished as it is edited: which lines are drawn, their rows, the clicks on them, the keys of lists and tables
src/app/appnoteresults.cpp  a note's live results: read again as their project or file changes, put into a note, frozen at a run
src/app/appnotequeries.cpp  a note's queries: answered again when a note or the day changes, a row followed, a task ticked, their mistakes in Problems
src/app/appnoteprops.cpp    "Edit this note's properties…": the fields, each changed by its type
src/app/appnotetable.cpp    "Show notes as a table…": a tab for each, asked again as notes change, its keys, its cells changed in their notes
src/app/appnotetableview.cpp  that table painted, and the mouse on it
src/app/appnotehealth.cpp   "Check the notes for problems": its tab, and the fixes handed to the preview of changes
src/app/appnotetasks.cpp    the Notes window's Tasks tab: every note's tasks, drawn, ticked in their notes
src/editor/noteshere.*      the notes about where the cursor is: what a note has to say to be listed, the rows, those hidden
src/app/appnoteshere.cpp    the side panel's Notes tab: the cursor followed, the index asked once it is at rest
src/app/appnoteplan.cpp     the time grid's tab: a day or a week of tasks, painted, moved by keys and the mouse
src/app/appnotemove.cpp     a task or section moved to another note or the archive: where to asked, every note changed as one
src/app/appmarkdown.cpp     the Markdown preview's tab: drawn again as the file changes, following its cursor, links, pictures
src/app/appimage.cpp        pictures: read on threads of their own and put on the GPU; an image file's tab (zoom, move)
src/gpu/picture.h           image files and PDF pages read into pixels (C); src/gpu/picture_mac.m does it with macOS's ImageIO and CoreGraphics,
                            src/gpu/picture_linux.cpp with libpng, libjpeg-turbo, giflib, libwebp, librsvg loaded when first wanted, and poppler's programs run apart
src/app/apppdf.cpp          a PDF's tab: pages drawn on a thread of their own as they come into view, zoomed, scrolled
src/agent/                  the agent: what it and blit say to one another, the program, its build for Linux and Windows (Docker) and for Macs (on one), its check, its release (publish.sh) and the release it names (agents.cmake)
src/core/keymap.*           key mappings: Vim's key notation, the table of mappings, what keys typed so far add up to
src/core/job.*              programs run in the background for scripts, on threads of their own
src/editor/engine.*         engines run with no terminal tab, here or on another machine: pipes or a pseudo-terminal, lines and JSON lines on the run's thread, a time limit, a cancel, `which` kept per machine
src/core/buildprogress.cpp  a flash's or an FPGA load's progress read from its engine's output (each engine's shapes as a table), for the Run button and the task's row
src/app/applua.cpp          scripts: the Lua state, mappings, commands, events, timers, plugins, boxes and messages
src/editor/luaapi.cpp       the functions scripts call (the table `blit`, all of it C++: blit ships no Lua of its own)
src/app/applua.hpp          what App's Lua code shares: the App a state is of, the API put into one
src/editor/luavalues.hpp    Lua's headers and helpers over its stack (nothing of App's)
src/editor/scripthooks.hpp  the scripts' state and events as the rest of App sees them (no Lua)
src/app/appbench.cpp        in-app benchmarks, scripted input, screenshots (Debug builds)
src/editor/instance.*       one blit takes the files: a later `blit file` hands them over through a socket (and waits, with -w)
src/app/appinstance.cpp     the files handed over, and folders dropped on the window, opened; the blit command put on the PATH
src/editor/loginpath.*      started from the Dock or a desktop's launcher: the environment a login shell has, kept from the last time
src/editor/cmakeproj.*      CMake's file API: the query blit leaves in a build folder, and its answer read (targets, commands, compilers)
src/app/appcmake.cpp        the active CMake configuration: chosen, kept, and given to clangd, the tests, the assembly view, Run and the Target row
src/editor/editorconfig.*   .editorconfig read: its files up to the root, its sections' globs, a file's properties
src/app/appeditorconfig.cpp  a file's .editorconfig in its tab: indentation and tabs when shown, trimming and a last newline when saved
src/editor/loosefile.*      a C, C++ or Python file of no project: the command that builds and runs it
src/editor/testresults.*    how each test went, kept in state.db for the next run
src/editor/taskfiles.*      just's recipes and pixi's tasks read, as the Build tab's
src/editor/taskplan.*       what a task needs run first, in order, and the services it waits for
src/editor/servicewait.*    a service asked until it answers: a port, a URL, a command, a file
src/editor/taskwatch.*      the files a task is run again for: globs, and a burst of saves told of once
src/editor/cleanenv.*       a build in a clean environment: the copy, its shell script, why it failed
src/editor/vscode.*         VS Code's tasks.json and launch.json read (JSON with comments), as tasks and run configurations of another tool's
src/editor/trust.*          folders trusted (by the user alone) to run their own files, remembered with a hash of .blit/init.lua and .blit/env
src/app/appdevdocs.cpp      DevDocs' sets: listed and downloaded on request, then read offline (K, the search, their pages)
src/editor/htmldoc.*        the HTML reader: a page parsed with lexbor (third_party/lexbor) and written as the Docs tab's Markdown
src/editor/bazel*.*         Bazel: BUILD files' targets, the Build tab's tasks, aquery's answer as a compile database; its tests listed, run and read
src/app/appbazel.cpp        Bazel asked how a workspace's files are compiled, for clangd, and again as its BUILD files are saved
src/editor/spack.*          a Spack environment activated for a project, and its tasks; src/app/appspack.cpp: the one chosen
src/editor/projenv.*        a project's environment: what its folder adds to a login shell there (.blit/env, Spack, direnv, mise), for its servers, debugger and kernel; .env files read
src/editor/compdefs*.*      compiler definition files (TableGen, GCC's .md): their entries read, the names they come to, the code generated from them
src/app/appcompdefs.cpp     what is asked of them from the text: generated code and back, a definition, what one expands to
src/editor/pathmap.*        paths printed by a build elsewhere (/build/src/...) mapped to the project's: paths.map, and a guess by their last folders
src/gpu/macapp.*            the application around blit on macOS: coming to the front (Objective-C)
res/                        blit.app: Info.plist, the icon and the script that draws it (icon.py)
third_party/libfst/         libfst, which reads FST files (compiled in as C, for blit and the Linux agents), at the commit its config.h names
.github/workflows/          tests on every push and pull request (macOS and Linux), the nightly sanitizer, fuzz and release-build runs, the Linux agents built from their sources, the release for a tag
shaders/                    GLSL sources (grid: the text; popup: boxes over it; image: pictures), build script, compiled blobs (gen/)
bench/                      benchmark tools (Debug builds)
tests/                      fuzz and unit tests, and a language server that answers predictably (Debug builds)
```

The app*.cpp files are App's features, one file per feature. Many of
them are classes of their own: each owns its state and its methods, and
reaches the rest of blit only through the parts of AppCore
(src/app/appcore.hpp) it takes, which App lends them (App::Lent, src/app/appcore.cpp): what the user is told, the
settings, the folders worked in and git's repository, the file in front
(its path, text, cursor, selection, an edit to it), the documents
themselves (src/editor/doc.hpp's Doc, which App keeps in its splits' tabs and a
feature includes without app.hpp: the one in front, one by its tab's
number, every one open, a new tab to fill in and show), running a command, a
run configuration's or a program on a machine, opening a page, a file, a
report, a table, the waves or a picture, a feature's own view in a tab
(read-only coloured text it fills, and the keys pressed in it), asking
for a choice, a line, a file or a folder, the build's problems and the
quickfix list, the board being debugged (stopped, its memory, its
debugger's console, its SVD), work on a worker thread and the main
thread's queue. Its header (src/app/appulp.hpp, src/app/appesp.hpp,
src/app/appstack.hpp...) does not include app.hpp, so a change to App
rebuilds none of them, and none of them can read or write another
feature's state. App holds them together (App::Features, made when one
is first asked for), each behind an accessor named for it (ulp(), esp(),
stack_depth()...), which the commands, the key handlers and the
wake-ups call.

AppCore itself is made of narrow interfaces, each in a header of its own
in src/app, and declares nothing else: BufferAccess (bufferaccess.hpp: the
documents open and the file in front), PanelHost (panelhost.hpp: a
feature's own tabs, the Problems and quickfix lists, the side panel),
TaskRunner (taskrunner.hpp: a command in a terminal tab, a program on a
machine, work on a worker and the main thread's queue), Status (status.hpp:
what the user is told and asked), Workspace (workspace.hpp: the settings
and the folders worked in), BuildAccess (buildaccess.hpp: the build's
targets, run configurations and runs), and one per domain: GitAccess (git
as last read and run), ForgeAccess (the pull requests and runs of
origin's server: a ForgeServer, forgeserver.hpp, for GitHub or for a Gitea
or a Forgejo, and GitLab's own tabs), DebugAccess (the debugger and its views), BoardAccess (the board: its
probe, flashing, serial ports, RTT), DeviceAccess (who has each probe,
cable and port, one owner at a time), HdlAccess (Vivado, the design's index,
simulations, the waves), LspAccess (the language servers), PythonAccess,
NotebookAccess and MatlabAccess, ScriptAccess (init.lua and the plugins),
DocsAccess (the Docs tab, Markdown), TestAccess (the tests and coverage),
PerfAccess (profiles, coz, the GPU kit), TermAccess (the terminals), and
what App's core lends: FrameAccess (the frame as a feature draws in it),
LayoutAccess (the splits and tabs), InputAccess (where the keys go, Vim,
the find box), SessionAccess (saving, the session's files) and ViewAccess
(tables, pictures, results tabs, files compared). A feature takes just the
interfaces it needs (its constructor names them, and App::Features hands
it the same Lent for each), so no feature's header includes appcore.hpp
or app.hpp, and a change to AppCore's other parts rebuilds none of it. An
interface's header forward-declares the types it names, so it includes
little more than the standard headers.

What is App's own is its core (the windows, splits and tabs, the
documents and their editing, Vim, the find box, the command list, the
frame, the session) and what registers the areas (their commands, side
panel tabs and Lua tables): the APP list of .github/ci/domains.py.

### Domains

Inside the editor (src/app and src/editor, one library) every file is in
one domain: git, forge, debug, devices, embedded, fpga, gpu, perf,
python, notebook, matlab, tests, docs, views, terminal, remote, build,
runs, setup, scripts, lsp, editor, data and traces, with ui (the frame,
the look, documents as cells) and AppCore's interfaces under them all.
src/editor holds each domain's logic (its models, parsers, protocols and
the tabs they draw) and src/app its features. A domain includes
only its own headers and those of the domains it rests on, in two tiers:
the logic on that of the domains LOGIC_USES names (debug's on build's,
devices', gpu's and python's, say), and the features on all of the logic
and on the features of the domains FEATURE_USES names; each tier is in
order, so neither has a cycle. A feature's header includes, of src/app,
only AppCore's interfaces (a feature's insides in a header of their own,
like MatlabFeature::MatlabUi in matlabui.hpp, may include its feature's
header), src/editor includes nothing of src/app but for the Lua API's
files (ScriptApi is App's friend), and only App's own files include
App's. A feature that reads Lua's values (the plugins') uses
luavalues.hpp, Lua's helpers with nothing of App's in them; one that needs
App's scripting calls it through ScriptAccess (a script's view of a
debugged value is script_debug_view). `.github/ci/domains.py` checks all
of it in CI; an include let be would go in its EXCEPTIONS, with why, and
there are none. A new file goes into a
domain's list there; a new include across domains is an edge of one of the
two tables, or a sign that what is included belongs lower down.

Text a tool or a protocol answers (git's porcelain, gdb's and lldb's
tables, DAP's answers, a lint's lines, a Vivado project, gh's and glab's
JSON, docker's, coredumpctl's, a log's lines) is read in src/editor, by a
function that takes the text and returns what it says (hdllint.hpp,
debugtext.hpp, forgeread.hpp, containers.hpp, logread.hpp and the like),
and the feature that shows it calls that function: the reading is tested
on its own (tests/NAME_test.cpp, a program of its own each), and the
feature's file is left with the drawing and the commands.

Each area adds its own commands to the command search, in a block at the
end of its file (src/app/appcommands.hpp):

```cpp
BLIT_COMMANDS(Splits, 610) {
    cmds.own("Close the other splits", {}, [this] { split_only(); });
    cmds.sent("Split to the right", {key(SDLK_BACKSLASH, kP)});
    cmds.own("Lock the split's width (on or off)", {}, [this] { split_lock(kLockWidth); }).state = [this] { return pane_ && pane_->lock.cols > 0 ? 1 : 0; };
}
```

The block is a member of App, so what a command runs is written as App's
own code is. `cmds.own` adds one whose keys App handles (and what it runs),
`cmds.sent` one whose keys another part of blit already handles (the search
runs it by sending them), and `cmds.in_cells`, `cmds.in_term` and `cmds.tab`
a cell's, a terminal's and a side panel tab's. Each gives the command back,
so what it needs to be offered (`.needs |= kNeedMcu`) and whether what it
turns on is on (`.state`) are said where it is added, and a name it had
before beside it (`cmds.renamed("Toggle soft wrap", "Soft wrap (on or
off)")`). The number places the area among the others in the command
search's list (src/app/appcommands.cpp's commands_create runs them in
that order). A feature of its own does not include app.hpp, so its
commands go in the App file of its area, src/app/appcommands_git.cpp,
appcommands_embedded.cpp and the like; a new command goes in the block of
its area, and a new area is a block of its own in its file.

The side panel's tabs are added the same way, each by its area, in a
block at the end of its file (src/app/apppanel.hpp):

```cpp
BLIT_PANEL(Git, 300) {
    tab.icon = 0xE725;  // (a branch, in a Nerd Font)
    tab.mark = "G";
    tab.gen = [this] { return std::array<u64, 2>{git().gen(), 0}; };
    tab.key_first = [this](const SDL_KeyboardEvent& k) { return git().panel_key(k); };
    tab.draw = [this](PanelDraw& d) { git().panel_draw(d.box, d.focus); };
}
```

The block fills in the tab's App::PanelTab: what its tab shrinks to (an
icon, else a mark) and its hooks, each optional: `shown` (made the tab
shown), `key_first` and `key` (before and after the panel's own keys),
`text`, `click`, `wheel`, `draw` (into the panel's cells, with the
helpers App::PanelDraw gives), `gen` (drawn again when what it returns
changes), `program` (it offers the program the build made), `palette`
and `paint` (drawn over the panel, in pixels). The Name is the tab's name
as its tab shows it and a session keeps it. App::panel_create runs the
blocks in the order of their numbers, and a tab's number
(App::panel_tab(), as AppCore and blit.layout know it) is its place in
that order, so a new tab goes after Targets (800). Files and Problems are
at the end of src/app/apppanel.cpp; a feature of its own registers its
tab in the App file of its area (Git's in appcommands_git.cpp). A
plugin's tab (blit.panel) is not one of these: it comes after them all.

Lua's API is split by area the same way. The table `blit` and its own
functions (kTop), blit.opt and blit.ui are in src/editor/luaapi.cpp;
each area's tables are in a file of its own, src/editor/luaapi_git.cpp,
luaapi_lsp.cpp and the like, as a specialization of ScriptApi::Area (a
member of ScriptApi, App's friend, so its functions reach App as before),
registered at the end of the file (src/editor/luaapi.hpp):

```cpp
namespace { struct GitLua; }
template <> struct ScriptApi::Area<GitLua> : ScriptApi {
    static int git_on(lua_State* L) { ... }
};
namespace {
using Api = ScriptApi::Area<GitLua>;
const luaL_Reg kGit[] = {{"on", api<Api::git_on>}, {nullptr, nullptr}};
const LuaDocs kGitDocs{
    "What the Git tab knows.",
    {
        {"on", "fun(fn: fun(e: blit.Event)): integer",
         "Calls a function whenever git's status is read again."},
    }};
}
BLIT_LUA(git, 2400, kGit, kGitDocs)
```

open_api puts every table into `blit` as blit.NAME in the order of their
numbers, and lua_meta_text lists them the same way for lua-language-server,
with the types and words of their LuaDocs, which [The Lua API](lua.md) is
written from too ([the reference pages](#the-reference-pages)).
What more than one area's functions use (app(L), ui(L), owner(L), the
JSON helpers) is ScriptApi's own, in luaapi.hpp. A new function goes in
its area's table and in its LuaDocs; a new table is a BLIT_LUA line in its
area's file.

A feature is moved out of App the same way each time: its methods become
the class's (named without the feature's prefix: todos_show is
TodosFeature::show), the fields only it uses become its own, what it
asked of App it asks of AppCore, through the fewest of its interfaces
that have it, and App::Features and an accessor are added beside the
others. AppCore grows only by a narrow call that a feature truly needs,
said in a comment of what it does, not how App does it, and in the
interface it belongs to if it belongs to one. Work a worker hands to the
main thread goes through App::main_ (src/base/mainqueue.hpp),
TaskRunner::job, or a feature's own inbox.

### The reference pages

Three pages of the manual are written from the program, so that they
cannot fall behind it: [every command](commands.md#every-command) with its
keys, [the Lua API](lua.md), and [init.example.lua](../init.example.lua),
which lists every setting. `blit --clean --reference`, in a Debug build,
prints what the program has as JSON (src/app/appmanual.cpp), and
`docs/generate.py` writes the pages from it:

```bash
tests/isolated.py run build-debug/blit --clean --reference | docs/generate.py -
docs/generate.py build-debug/blit    # in a container of its own, where blit may run as you
```

The descriptions are beside what they describe, or in a file that git
merges by the line:

- a command's in src/app/commanddocs.txt, `Title -- What it does.` a line,
  by the alphabet (as `sort` puts them with `LC_ALL=C`);
- a setting's in src/core/settingdocs.cpp, which the settings screen and
  lua-language-server show too;
- a Lua function's in the `LuaDocs` of its area, src/editor/luaapi_AREA.cpp,
  with its type; a method of what a function gives has its words after its
  type on the `---@field` line.

The ctest `manualpages` (`docs/generate.py BLIT --check`) fails when a
command, setting or function has no description, when a description is of
something that is gone, and when a page is not what would be written. The
keys are those of a blit with no init.lua, on a Mac and elsewhere, whatever
the machine it runs on. tests/generate_test.py tests the script itself.

## Shaders and GPU backends

blit draws through a GPU interface of its own (`src/gpu/gpu.h`): a window or
an offscreen image, the glyph atlas, the frame's cells, and a list of
draws, each the one triangle that covers the window cut to a rectangle,
through one of eight pipelines, and pictures, each a texture of its own. SDL has the window, the keyboard, the mouse
and input methods.

The glyph atlas (`src/view/font.hpp`) is a grid of cell-sized slots. When
it fills, it lets go of the rows of slots least recently used, a quarter
of them at a time and never one a glyph of the frame being made is in, so
the glyphs on screen keep their slots and only the new ones are drawn and
copied; the frame is then made again. It starts over only when the frame
needs about all of it.

- **Metal** (macOS, `src/gpu/gpu_metal.m`): Objective-C, compiled by Apple's
  clang next to GCC's C++ and reached through a C interface, so the two
  compilers' C++ libraries never meet. The cells are written straight into
  memory the GPU reads (a buffer for each frame under way: two for a
  window, three offscreen), uniforms go into the commands, the atlas is
  copied to only when glyphs are added, and macOS keeps the compiled shaders
  and pipelines in its own cache, so only the first run after the shaders
  change compiles them. (blit keeps no `MTLBinaryArchive`: macOS leaves half
  a megabyte in `com.apple.gpuarchiver` for each one, and never removes it.)
  The window's layer is set up as
  SDL_GPU set it (8-bit BGRA in sRGB, three images), and frames are the
  same pixel for pixel.
- **Vulkan** (Linux, `src/gpu/gpu_vulkan.cpp`): C++ like the rest, linked to
  the Vulkan loader, the window's surface made through SDL. The same shapes
  as Metal's: a frame's cells are written where the GPU reads them (memory
  both see, cached for the CPU, which reads them back while making them),
  its uniforms go into a buffer of their own (one block per draw, picked by
  an offset), the atlas is copied to only when glyphs are added, pictures
  are images with their mipmaps, and compiled pipelines are kept in
  `~/.cache/blit` (a pipeline cache's data, under `$XDG_CACHE_HOME` if it
  is set), so only the first run after the shaders or the driver change
  compiles them. The window's images are 8-bit BGRA written as the shaders
  give them; FIFO is vsync and the other modes are the driver's IMMEDIATE
  and MAILBOX. Fewer images under way (`blit_gpu_set_images`) does not make
  the swapchain again: a frame is begun once the one before it (or the one
  before that) has reached the screen (`VK_KHR_present_wait`; without it,
  three images always). A frame not drawn after all keeps its image for the
  next, since Vulkan has no giving one back. Offscreen (the tests) is
  RGBA.

The shaders are written once in Vulkan GLSL. `shaders/build.sh` compiles
them to SPIR-V (for Vulkan) and cross-compiles that to MSL (for Metal),
and, with Xcode's Metal compiler (found in `/Applications/Xcode.app` even
when the Command Line Tools are the active developer folder), compiles the
MSL into Metal libraries (`.metallib`). A build embeds those when they are
there, as they are in `shaders/gen`, and the MSL otherwise, which blit then
compiles when it starts. The two fragment shaders are each
built more than once from the one source: the text's as it stands, with
`BLIT_FX` (round corners on what is selected) and with `BLIT_DIM` as well
(dimming); the boxes' as it stands and with `BLIT_FX` (round corners,
shadows, rounded highlights). A view or a box is drawn by the build that
does no more than it asks for, because on a shader this small every
operation a pixel does not need can be measured in the frame rate. The
picture shader is one pipeline blended over what is there and one written
straight, for a picture with nothing see-through: the GPU then leaves out
the pixels under it, which blending would have it draw. The
results are checked in and baked into the binary with `#embed`, so a
normal build needs no shader tools.

What the text and the boxes' shaders share (their bindings, the uniform
block, reading a cell and its glyph, the rounded-box distance) is in
`shaders/include/`, which `build.sh` puts in where a shader says
`#include "include/….glsl"`. `build.sh` uses glslangValidator and
spirv-cross at the versions `shaders/tools.sh` names (fetched and built
once into `~/.cache/blit/shader-tools`), since other versions give other
bytes; `shaders/build.sh --check` regenerates the SPIR-V and MSL into a
temporary folder and fails if `shaders/gen` differs, and CI's `shaders`
workflow runs it on every change to `shaders/`. After changing a shader,
run `shaders/build.sh` on a Mac with Xcode (so the `.metallib` files are
made again too) and commit `shaders/gen` with it.

Built and tried on macOS (Apple silicon, Metal) and on Arch Linux (an AMD
GPU on Mesa's RADV, under Wayland).

### Characters and emoji

A character is what Unicode says one is to the eye (Unicode 18.0's
rules): a letter with its accents, an emoji with its skin tone or
variation selector, a sequence joined by zero-width joiners, a flag, a
Hangul syllable written in jamo, an Indic conjunct (consonants joined by a
virama), or a prepended sign with what follows it. The arrows, Backspace,
Delete and Vim's commands take it whole. It takes the cells Unicode's
widths say: an accent none (drawn over its letter, lifted clear of a
capital), an emoji two.

The tables behind that, in `src/base/utf8.hpp`, are written by
`.github/ci/unicode_tables.py` from Unicode's own files (`--check` says
whether they still match; CI's `unicode` workflow runs it when they
change). For a new Unicode version, follow the steps at the top of that
script. The rules that are code are held against the tables by the test
`unicodetables`.

Emoji come from the system's colour font: Apple Color Emoji on a Mac, the
one fontconfig names for emoji elsewhere (such as Noto Color Emoji). Past
U+1F000 the colour font is asked first; an older pictograph (a heart, an
aeroplane) stays text where a font has it. The text shader draws them from
a colour atlas of their own, the glyph atlas's last rows, so an emoji costs
no more than a letter. A sequence (a family joined by zero-width joiners,
an emoji with a skin tone, a flag) draws as the one picture the colour
font has of it, in its first emoji's two cells: shaped by CoreText on a
Mac, and by HarfBuzz with the colour font on Linux. One the font has no
single picture of, or one that starts with a character one cell wide (as
the rainbow flag does), draws as its first emoji.

## Testing

Tests and benchmarks are development tools and exist only in a Debug build.
A Release build has neither them nor the `--bench`, `--shot` and `--script`
options.

On the owner's machines the tests run as an account of their own, with one
command (`tests/isolated.py`, [below](#tests-run-as-an-account-of-their-own)).
What it runs there, and what you run in a container or on a machine set
aside for it:

```bash
cmake -S . -B build-debug -G Ninja -DCMAKE_CXX_COMPILER=g++-16 -DCMAKE_BUILD_TYPE=Debug -DBLIT_OPTIMIZE_DEBUG=ON -DBLIT_LTO=OFF
cmake --build build-debug
./build-debug/blit --install-grammar all  # the grammars the suites' syntax cases need (fetched from GitHub)
ctest --test-dir build-debug  # random edits and undo against a model, settings,
                              # token styles, pattern matchers, highlighting kept
                              # up to date across edits against highlighting
                              # from scratch, JSON, and the language server
                              # client against a test server (its copy of the
                              # document must match after random edits, in both
                              # column encodings and both ways of sending changes)
./build-debug/blit --offscreen 1400x440 --shot out.bmp \
    --script 'key:End;text:hello;key:shift+Home' file.txt
python3 tests/drive/run.py splits build-debug/blit  # tabs and splits, by scripted mouse and keys (also run by ctest)
python3 tests/drive/run.py arrange build-debug/blit  # layout undo, a split maximized, sizes locked, the pulse on a jump's line
python3 tests/drive/run.py picking build-debug/blit  # the find box's filters and several rows marked
python3 tests/drive/run.py drawer build-debug/blit  # a tool over the text, and what closes it
python3 tests/drive/run.py preview build-debug/blit  # a file's preview in place of it, and back
python3 tests/drive/run.py git build-debug/blit  # git end to end, in scratch repositories with a "server" beside them
python3 tests/drive/run.py modal build-debug/blit  # modal editing through the real key and text events
python3 tests/drive/run.py look build-debug/blit  # the looks and the motion: frames compared pixel for pixel
python3 tests/drive/run.py status build-debug/blit  # the status bar's parts and clicks, a language with no colours and getting its grammar (a curl that fails), the window's title
python3 tests/drive/run.py langs build-debug/blit  # which language a file is, a grammar's parser alias, filenames, comment and name, a server's language_id; the built-in languages' names, comments, servers and colours (where installed)
python3 tests/drive/run.py find build-debug/blit  # finding files and text, opening, saving and choosing a folder by a typed path; finding and replacing in the file and in files (one open, others not, and through tests/fake-ssh.sh)
python3 tests/drive/run.py lua build-debug/blit  # scripts: settings, mappings, commands, events, programs, pickers, plugins
python3 tests/drive/run.py start build-debug/blit  # the start screen and the list of what was opened lately (a scratch one)
python3 tests/drive/run.py session build-debug/blit  # sessions: kept on quit and when the folder changes, brought back by each way of opening a folder, with each file's chosen language
python3 tests/drive/run.py remote build-debug/blit  # another machine's files, git and language server, through tests/fake-ssh.sh (BLIT_FAKE_SLOW=SECONDS makes it a slow host; BLIT_AGENT_LEVEL=1 acts as an old agent)
python3 tests/drive/run.py remotesaves build-debug/blit  # a save there whose file was changed, deleted or made read-only meanwhile, or whose connection went (BLIT_AGENT_LEVEL=19: with an agent that cannot look for itself)
python3 tests/drive/run.py windowsmachine build-debug/blit  # a Windows machine (tests/fake-windows.py behind tests/fake-ssh.sh, a folder its C:), its PowerShell terminal, MSVC's errors, and its WSL distributions
python3 tests/drive/run.py slurm build-debug/blit  # batch jobs against stand-ins for sbatch, squeue, scontrol, sacct and scancel: submitted, watched while queued, done, followed, cancelled, an array, #SBATCH too late, a refusal
python3 tests/drive/run.py batchjobs build-debug/blit  # every batch job, the same tests on stand-ins for Slurm and for HTCondor: submitted, listed when submitted elsewhere, its log, cancel and node, several in one row, none to list
python3 tests/drive/run.py agent build-debug/blit  # the agent outlives the connection: what it keeps running taken back, connecting again by itself (and its limits), when the agent ends
python3 tests/drive/run.py profile build-debug/blit  # profiling tests/profile/spin.c here and through tests/fake-ssh.sh (skipped with no profiler)
python3 tests/drive/run.py term build-debug/blit  # terminals: a shell's output, size, keys, copy and paste, here and through tests/fake-ssh.sh;
                                                  # the split Ctrl+` shows and hides, and the questions about programs still running
python3 tests/drive/run.py kept build-debug/blit  # terminals that outlive blit: a build and a shell through a quit, a kill -9 and an update, joined again; the list of them; one left idle ending
python3 tests/drive/run.py keptkernels build-debug/blit  # kernels that outlive blit: a notebook, a script and a note joined to theirs after a quit, a kill -9 and over the ssh stand-in, their output meanwhile, the list; each cell's time and memory
python3 tests/drive/run.py keys build-debug/blit  # the command search, the new keys, Back and Forward through the jumps, and every command run from the search
python3 tests/drive/run.py debug build-debug/blit  # debugging tests/debug/count.c here and through tests/fake-ssh.sh (skipped with no debugger); a .py program and a pytest test under debugpy (blit's copy fetched from a wheel of the tests' own; live with uv's, where it has them)
python3 tests/drive/run.py python build-debug/blit  # the project's Python: each project and subproject's, found again when a venv comes or goes, pinned, chosen and kept, in the status bar, the console's and the language server's (stand-in Pythons)
python3 tests/drive/run.py validation build-debug/blit  # Vulkan's and Metal's validation messages as problems, the spec's statements of VUIDs
python3 tests/drive/run.py lsp build-debug/blit  # language servers against the test server: several at once, Problems across files, references, rename, formatting, code actions, hints, colours
python3 tests/drive/run.py spackbazel build-debug/blit  # Bazel workspaces and Spack environments with nothing set up: targets, tests, clangd, the debugger (stand-ins for both)
python3 tests/drive/run.py build build-debug/blit  # the Build tab (each kind of folder, init.lua's systems, running), a fake build's problems (F8, Cmd+click) and new projects (a stand-in vcpkg)
python3 tests/drive/run.py problems build-debug/blit  # problems from init.lua's own patterns (the manual's for Questa, Xcelium and UVM) and the tasks that name them, a failed run's, and from SARIF, GCC's JSON and logs
python3 tests/drive/run.py markdown build-debug/blit  # the Markdown preview: tests/markdown/*.md against what they should draw, Mermaid, typing, Cmd+Shift+V, coloured code
python3 tests/drive/run.py alldocs build-debug/blit  # "Search the documentation…": every source's answers in one list, one left out, each opened, on another machine
python3 tests/drive/run.py notes build-debug/blit  # "Find in notes…": rows as they are typed, one opened at its line, a note saved here or written by another program found; the Notes window opened from each place, its session, what it leaves out, notes made, linked and captured; the notes checked, their fixes looked over, made and undone
python3 tests/drive/run.py notebook build-debug/blit  # a notebook's view: each kind of output, from the command line, following the cursor, clicks, Cmd+Shift+V, broken notebooks; cells run in its kernel: outputs shown and saved, errors, an interrupt, a restart, run all, on another machine (a slow one too), IPython where python3 has it, a long output taken in as it comes, NaN, the terminal's width, the status bar, the picture cache pruned, no process left
python3 tests/drive/run.py soak build-debug/blit  # a day's work over and over: its memory, open files, threads and frame times do not grow, and a leak planted is found
python3 tests/drive/run.py unicode build-debug/blit  # characters made of several code points: the cursor over them, their widths, accents drawn over their letter
python3 tests/drive/run.py images build-debug/blit  # pictures and PDFs (tests/images): the tabs, their pixels, zoom, pages, too large, broken, changed, over ssh, in the preview
```

On Linux the suites run the same way. They pin the cell to the 16 x 31
pixels macOS's own font has at 13 pt (`BLIT_CELL`, which CMakeLists.txt
sets for them there), so that a machine's fonts do not move their mouse
positions and rows; where blit reads no pictures (`blit --info` says
"none") the picture and PDF cases say they are skipped; profiling uses `perf` and
debugging `gdb` (14 or later) or `lldb-dap`. A case that names a command's
keys asks blit for them (`keyof:Close the tab` in a script presses the
command's key that works there and then), or says which a Mac has and
which the rest.

The tests never connect to a real host: `$BLIT_SSH` names the program used
in place of `ssh`, and `tests/fake-ssh.sh` runs what blit asks of "the
host" on this machine, in a scratch home, so the agent is copied and
started as it would be there. The 32-bit ARM and RISC-V agents are run
where they would be, in containers of those kinds Docker emulates, when
Docker has a `debian:stable-slim` image for each.

A Windows machine is stood in for the same way: with `$BLIT_FAKE_WINDOWS`
naming a folder, `tests/fake-ssh.sh` has `tests/fake-windows.py` answer as
PowerShell would, the folder as its `C:`, and a build with tests offers its
own agent as the Windows one (`BLIT_AGENT_STANDIN`). The Windows agent
itself is asked everything blit asks of it by `tests/windows_agent.py
blit-agent-windows-x86_64.exe`, on Windows or under Wine (`--all`: nothing
may be skipped); `--ssh HOST` has it copied and started through sshd as blit does
it, and `--wsl NAME` runs the Linux agent in a distribution, which builds and
debugs a CMake project there. The **agents** workflow runs all three on
GitHub's Windows.
The agent here is asked in the same way by `tests/agent_test.py` (`ctest -R
agentdirect`) what the program's own tests cannot stage: a mount slow to
answer, a program found on the `PATH` it is given, a port in use on `::1`.

A run with no window of its own (scripted, offscreen, or a benchmark)
neither reads nor writes the list of files and folders opened lately;
`$BLIT_RECENT_FILE` gives it one to use (the tests' scratch file). Nor
does it touch the system's clipboard: it has one of its own, so that the
suites can run beside the user, and several at once.

A driven test runs in a scratch home with the user's shell (`$SHELL`, which
runs the tasks and builds) a plain `/bin/sh` that keeps the PATH it is given,
so that the stand-ins the suites put first on it are the ones run, whatever
this machine's shell, profile or `path_helper` would put before them. A test
of the user's own shell sets one.

Only what a change can reach, built and tested:

```bash
tests/affected.py build-debug               # the tests whose programs or suites the change since main reaches
tests/affected.py build-debug --list        # which they are, and the targets built for them; nothing run
tests/affected.py build-debug --base HEAD~  # since another commit (default: where the branch left origin/main)
tests/affected.py build-debug --all-drive   # every driven suite when blit itself changed (default: those named after the files changed)
tests/affected.py build-debug -j 8 -- --repeat until-pass:2  # what follows -- goes to ctest
```

It reads which files changed (committed, staged, not yet, and new files
under the sources and tests) and finds, through the build's own record
(`ninja -t deps`, `ninja -t multi-inputs`), which test programs they are
compiled into; a driven suite is in when its .py, a program it names or a
folder of tests/ it uses changed, or blit did and the suite is named after
a file changed (`src/app/appterm*.cpp`: term). A change to a CMakeLists.txt
or to the harness itself (tests/drive/drive.py, run.py, fakechip.py) runs
them all.

A test that hangs fails instead of holding the run: ctest gives each test
`BLIT_TEST_TIMEOUT` seconds (`-DBLIT_TEST_TIMEOUT=300`, a driven suite four
times that, three times again under a sanitizer or coverage; the TIMEOUT
property wins over `ctest --timeout`), a driven test's blit that gives no
answer to a step in `BLIT_DRIVE_STEP_TIMEOUT` seconds (300) is killed and
the step fails, and a driven test still running after
`BLIT_DRIVE_TEST_TIMEOUT` seconds (600; 0: no limit) fails and the suite
goes on to the next (ten times each in a sanitizer's build, `BLIT_SANITIZED`,
twenty in one that counts its lines, `BLIT_COVERAGE`).

A new MATLAB project's `buildtool` is run only with
`BLIT_TEST_MATLAB=/path/to/matlab`: a MATLAB with no licence for the account
the tests run as waits for a sign-in.

Builds go through ccache where it is installed (`-DBLIT_CCACHE=OFF` not):
CMake finds it on the PATH or in `~/.local/bin` and, from ccache 4.8, tells
it the folder to take paths from (so that worktrees share a cache) and,
with `-DBLIT_PCH=ON`, the sloppiness precompiled headers need. A launcher
of your own (`-DCMAKE_CXX_COMPILER_LAUNCHER=...`) is used instead.
ccache does not see the files a source embeds (`#embed`), so CMake gives
each such source a sum of them (`cmake/embedsums.cmake`).

`--script` replays input through the real event handlers and `--shot` saves
what the renderer drew, with no window involved.

`-DBLIT_PCH=ON` precompiles `src/app/app.hpp` for the files that include it,
themselves or through another header, for a faster full build. `-DBLIT_WERROR=ON` makes
a warning in blit's own code an error, as the Linux build in tests.yml
does. The editor's files that a test program, `blit_fuzz` or
`blit_bench` also uses are compiled once, as the editor's, into
`blit_shared`, which those programs link (the end of CMakeLists.txt).

`-DBLIT_OPTIMIZE_DEBUG=ON` compiles the Debug build with a release's
optimization, as every CI job does: an unoptimized build is slow enough
for the suites' timed checks to fail. Without the grammars (no network,
or GitHub down), the cases that need a language's syntax tree skip and
say "no c grammar"; the rest run.

The GPU suites run against stand-ins for ROCm's tools. `realgpu` runs blit
with the real ones on a real AMD GPU, and is skipped unless `REAL_ARCH`
names its architecture (`tests/drive/realgpu.py` has the other settings;
about a minute on an RX 7900 XT, and some minutes on an MI300X, whose
counters take two). AddressSanitizer
needs ROCm's packages built with it, and Omniprobe its own folder in
`REAL_PROBE` (and in `REAL_PROBE_ROCM` a ROCm it works with):

```bash
REAL_ARCH=gfx942 python3 tests/drive/run.py realgpu build-debug/blit
```

### Soak tests

A soak test uses one blit for a long time and fails if anything it holds
grows steadily. `tests/drive/soaking.py` does the same round of work over
and over: files edited, undone and saved, with a language server told of
each change; text and names searched for; a project built, every third time
with an error; a terminal opened and closed; a dozen tabs and a split opened
and closed. Each round checks that the work was done and ends with one file
open, and there it samples:

- the memory allocated and not freed (the allocator's own count, which shows
  a leak of a few KB long before the resident memory moves);
- blit's own memory (resident, without files' pages mapped);
- open files and threads;
- the CPU time the main thread takes to draw a frame.

The first quarter of a run is left out, as caches fill in it. Growth after
that fails the run when it is steady: a single step up, or a cache that
fills and stops, is not told as a leak.

ctest's `soak` is the short run (40 rounds), and another with a slow leak of
each kind planted, to see each found. The longer a run, the slower the leak
it finds: what blit keeps up to a limit fills in the first few hundred
rounds, so growth under 4 MB of allocated memory is never told. The nightly workflow has the long one, whose
every round is kept with it (`soak.csv`). It runs on GitHub's Linux
machines; setting the repository variable `SOAK_ON` to `arch` moves it to
the Arch box's runner, which then tests no pull request for those hours
(they go to GitHub's). By hand:

```bash
tests/isolated.py run python3 tests/drive/soaking.py build-debug/blit --hours 5 --out ../soak  # on your own machine, as the runner's account
python3 tests/drive/soaking.py build-debug/blit --minutes 5 --only edit,search  # part of the work, to find where a leak is (also build, terminal, tabs)
python3 tests/drive/soaking.py --judge soak.csv                                  # a run kept before, judged again
```

`--out` names a folder outside the sources. `--plant "heap 4096"` plants a
leak of that many bytes a round (also `files`, `threads`, and `frames` in
microseconds).

### Tests run as an account of their own

blit's tests start shells, write settings, install commands and end
processes: a mistake in one, run as you, is made to your files. So they do
not run in a person's account. `tests/isolated.py` copies this folder's
sources to the machine's runner account ([Own runners](#own-runners)), which
can open nothing of yours, and builds and tests them there:

```bash
tests/isolated.py                          # build, and the tests this branch's change reaches (tests/affected.py)
tests/isolated.py affected --list          # with affected.py's arguments
tests/isolated.py ctest -R find            # build everything, then ctest with these arguments
tests/isolated.py all                      # every test
tests/isolated.py run build-debug/blit --offscreen 1400x440 --shot out.bmp README.md
tests/isolated.py get out.bmp              # a file from there to here
tests/isolated.py check                    # tries to reach your files as that account: each try must fail
tests/isolated.py --on eren@archlinux all  # any of these on another machine, over ssh, this folder's sources
```

Only changed files are copied and each folder (worktree) has a copy and a
build of its own there, so builds are incremental and several can run at
once, beside a CI job too. Ctrl+C ends everything the command started.
`check` also runs quietly before each command, which stops if the account
can reach anything of yours. The debugger suites (build, debug, cosimdebug, rust, spackbazel,
boards, faults and rtoslive) are left out on a Mac, where they run on GitHub's.

Each test has a home of its own as well (`tests/testhome.py`, which
CMakeLists.txt puts before every test's command): a new folder that is its
`$HOME`, `$TMPDIR` and `$XDG_RUNTIME_DIR`, removed with it. A test that
leaves a file anywhere else (the account's home, the sources, /tmp) fails,
and names it. (What is in /tmp only for a moment is another program's, a
compiler's say, and is not counted. Nor is a file outside the sources that
changes while a command of `tests/isolated.py run` is at work in the same
account, which can be that command's.) A C++ test names its scratch files with `scratch_name`
(`tests/scratch.hpp`), and a new driven test needs nothing: `self.home` is
its own. No core dumps are kept either, since the tests crash programs on
purpose and systemd holds on to each for two weeks (`BLIT_TEST_CORES=1` keeps
them, to look at one).

Run in anyone else's account, a test says so and exits: `testhome.py`, and
`tests/guard.c` in each test program started without it, allow the runner's
account, a container and GitHub's machines. `BLIT_TEST_AS_ME=1` runs them in
yours all the same, for a machine with nothing to lose.

### Building and testing on any Linux

blit needs GCC 16 and SDL3, which
most distributions do not ship yet. The CI image has everything the
suites drive (`.github/ci/linux.Dockerfile`); pull it (it is tagged with
a hash of that file, as `.github/actions/linux-image` computes it) or
build it once (about 15 minutes), then build and test in it:

```bash
docker build -t blit-ci -f .github/ci/linux.Dockerfile .github/ci   # or: docker pull ghcr.io/esiegman/blit-ci:TAG && docker tag ... blit-ci
docker run --rm -u "$(id -u):$(id -g)" -v "$PWD:/src" -w /src blit-ci .github/ci/linux.sh build
docker run --rm -u "$(id -u):$(id -g)" -v "$PWD:/src" -w /src --cap-add SYS_PTRACE --security-opt seccomp=unconfined \
    blit-ci .github/ci/linux.sh test 1 1      # every test (part 1 of 1); "test 2 4" is the second quarter
```

`linux.sh build` configures `build-debug` as CI does
(`-DBLIT_OPTIMIZE_DEBUG=ON -DBLIT_LTO=OFF`) and installs the grammars.

A Debug build can check itself as it runs. Configured with
`-DBLIT_SANITIZE=ON` it is built with AddressSanitizer (memory read or
written out of bounds, or after it was freed), UndefinedBehaviorSanitizer
(overflows and the like, each of which stops it) and libstdc++'s checks
(an index past a vector's end); `blit_fuzz` and the suites run on it as on
any other build, a few times more slowly:

```bash
cmake -S . -B build-san -G Ninja -DCMAKE_CXX_COMPILER=g++-16 -DCMAKE_BUILD_TYPE=Debug -DBLIT_LTO=OFF -DBLIT_SANITIZE=ON
cmake --build build-san
(cd build-san && ctest -j3)
```

A plain Debug build is unoptimized, so its benchmark numbers mean nothing.
The benchmarks are run from a Debug build that is compiled exactly like a
release, in `build-bench/`:

```bash
cmake -S . -B build-bench -G Ninja -DCMAKE_CXX_COMPILER=g++-16 -DCMAKE_BUILD_TYPE=Debug -DBLIT_OPTIMIZE_DEBUG=ON
cmake --build build-bench
bench/run.sh my-label
```

`bench/profile.sh SCENARIO FILE` runs one of the in-app benchmarks under
macOS's `sample` and prints where the main thread's time went, function by
function.

Do not add `-g` to that build. With GCC on macOS, `-g` together with
link-time optimization makes the link run `dsymutil`, which on these programs
does not finish and takes all the memory the machine has.

## CI and releases

The workflows in `.github/workflows/` run on GitHub Actions:

- **tests** (every push to main and every pull request): one Mac build, then
  the suites split across four Macs at once, each part about as long as the
  others (`.github/ci/part.py`, from the last runs' times). The build job
  works the split out once and sends it with the build
  (`test-split.json`), so every part goes by the same one, and so does a
  part run again. Linux builds and
  runs them in a container made from `.github/ci/linux.Dockerfile`, with the
  real tools in it (Icarus, Verilator, yosys, QEMU, gdb, perf, rr, GHDL
  and more; a case skipped for want of one of them is red,
  `BLIT_CI_EXPECT`). Every file of `src/` is compiled again by clang for
  its warnings (`.github/ci/clang.py`; any is red). The installer is
  tried on both. A pull request's new push cancels its last run. A test
  that fails is run again, a driven suite only its cases that failed, and
  one that passes then is flaky: a warning, not red. The `macos` and `linux`
  checks are red too when a test was run by no machine, or never started, or
  when the machines did not go by the same split
  (`.github/ci/whole.py`), and the `suites` check holds a pull request
  against main (`.github/ci/change.py`: what is gone and no commit says is
  meant, and what must not be public).
  Main takes only pull requests whose `macos`, `linux` and `suites` passed.
  [Which to run yourself, and when](architecture.md#ci-checks-you-will-hit).
- **nightly** (on main): every test under AddressSanitizer and
  UndefinedBehaviorSanitizer (at -O1, with asserts; `BLIT_SANITIZED` tells
  the suites, which give their timed checks more time, and a test program
  multiplies its limits by `kSlowdown`, `tests/slowdown.hpp`), every test
  but the driven suites under ThreadSanitizer, each libFuzzer target in `fuzz/` for a few
  minutes (an input that crashed one before is kept in `fuzz/corpus`, and
  every build's ctest replays those too: `fuzzreplay-NAME`), the
  release's own Linux build (Release with LTO, in AlmaLinux 9) and packages,
  for x86-64 and ARM64, started on the systems it names, an LTO build driven through the pixel suites, a
  comparison of speed, a session's memory and the program's size with the
  last green night, a [soak test](#soak-tests) of four and
  a half hours, and on Sundays a coverage report.
  Nothing here gates a merge, but a red night opens an issue (labelled
  `nightly`) or adds to the open one.
- **pass rates** (each morning): every test's pass rate over main's last 30
  runs, to show which suites are flaky; a suite under 95% gets an issue
  (labelled `flaky`). It also writes each test's seconds per OS
  (`test-seconds-linux.txt`, `test-seconds-macos.txt`), which the next
  runs split the parts by.
- **test timings** (Mondays): the same times, for the copies kept in
  `.github/ci/`, pushed to the branch `test-timings` when they changed; a
  pull request from it is opened by hand.
- **agents** (a change to the agents' sources): the agents built for
  Linux on x86_64, aarch64, armv7 and riscv64 (QEMU for the last three) and
  for Windows on x86_64 (MinGW-w64), and for Macs, arm64 and x86_64, on a
  Mac; each is started, Windows's on a Windows machine
  (`tests/windows_agent.py`). They are not kept in git: `src/agent/agents.cmake` names a
  GitHub release, `agents-HASH` (the hash of the sources they were built
  from, SQLite, libfst and the headers of `src/base` they use among them, `src/agent/check.sh --hash`), with each one's SHA-256, and a
  configure fetches them into the build folder's `agents/`
  (`cmake/agents.cmake`; `BLIT_FETCH_AGENTS`, `BLIT_REQUIRE_AGENTS` (as
  releases build), `BLIT_AGENTS_URL`). Ones built here by
  `src/agent/build.sh`, in `agents/bin`, are taken over them. On main, when
  agents.cmake names agents built from other sources, the ones built are
  published as that release (`src/agent/publish.sh`) and a branch that
  names them in agents.cmake is pushed, for a pull request. A fetch that fails leaves blit
  without that agent (a warning); a sum that differs stops the configure.
- **release** (a version tag such as `v1.2.3`, or by hand): `blit.app`, the
  AppImage, the tarball and the Linux packages, with the installer, on the
  Releases page. Its Linux half is `.github/workflows/linux.yml`, which the
  nightly runs too: built for x86-64 and ARM64 on GitHub's own machines of
  each (`packaging/linux/build.sh`), packaged (`package.sh`: deb, rpm, the
  AUR's PKGBUILD; `flatpak.sh`), and each file installed, started and
  removed on the systems it is for (`tests/packages/test.sh`). A tag
  such as `v1.3.0-rc.1` makes a pre-release, for the preview channel. What a
  release changes is written by hand in `packaging/notes/TAG.md`
  (`packaging/notes/v1.0.0.md`), which goes above the install instructions on
  its page; its links to the docs name the tag, so that they stay as they were.
- **vendored** (Mondays): what `third_party/` keeps, asked of OSV for
  advisories at the version kept, and checked for newer releases
  (`.github/ci/vendored.py`); an advisory opens an issue.

### Vendored code

Each library in `third_party/` has a `VERSION` file:
the version or commit, where it came from, its sum, and what was kept or
left out. To update one, copy the new release over it as that file says,
write the new version, URL and sum there and in `THIRD_PARTY_NOTICES.md`,
and add the library to `.github/ci/vendored.py` if it is new.

The actions they use are pinned by commit (Dependabot proposes newer
ones), and each job has only the permissions it needs: in the release,
only the publishing job can write.

### Caching

Builds go through ccache, kept between runs (a pull request
starts from its own last run's, or else main's, and saves its own; an
entry a newer one replaced is deleted, `.github/ci/ccache-prune.sh`, so
the cache holds main's latest and one for each open pull request), so a
run compiles only what changed. The tree-sitter
grammars are kept the same way and built again only when their list
changes. The Linux image is kept in the GitHub Container Registry, tagged
with a hash of its Dockerfile, so it is built once per version of the
Dockerfile and every run after pulls it
(`.github/actions/linux-image`). To rebuild it with newer packages and
nothing else changed, edit the Dockerfile; a comment is enough.

### Own runners

The owner's Mac and Arch box run the tests workflow's jobs when they are
online, as self-hosted runners (labels `mac` and `arch`): the macOS jobs go
to the Mac, built once and tested in one part, and the Linux ones to the
Arch box. The workflow's first two jobs ask GitHub about each
(`.github/ci/pick.py`, with the `RUNNERS_TOKEN` secret, a fine-grained token
that can only read the repository's administration). A machine that is busy
with one run is waited for, 15 minutes at most: a run there takes about 10
minutes, one on GitHub's machines 30 or more. Where another run waits for it
already, or it is asleep or cannot be asked, GitHub's machines run the jobs,
as they do for a fork's pull request and for main's own run after a merge
(the same files passed as the pull request, and the next pull request would
wait for it): only a run by hand or a pull request from the repository's own
branches goes to the owner's.

`.github/ci/runner.sh` sets a machine up, and is not only for blit: one
account (`_gitrunner` on macOS, `gitrunner` on Linux) runs the jobs of every
repository added to it, and the tests started by hand
([above](#tests-run-as-an-account-of-their-own)). It is a background
account, with no password, no login shell and no place on the login screen,
in no group of anyone's, and no other account is changed. GitHub shares a
runner between repositories only within an organization, so each has a
registration, a service and a home of its own there; ccache and grammars
stay in that home between runs. Jobs run at nice 5, and tests started by
hand at nice 10, in another home, so that the two can run at once. Those
come through a socket that only the owner can open (`runner/serve.py`), not
through sudo. On Linux the services cannot see `/home` or `/mnt`, and
containers are rootless Podman. On the Mac the tools are Homebrew's,
installed by hand: the jobs install nothing there.

The last step of each job there stops what it left running, for a
cancelled one too (`.github/ci/leftovers.py`): the account's programs
started in the job's own folders, and its containers. Tests started by hand
run on.
The packed builds that one job hands to the next are kept for the last
three runs and those of the last four hours: to run an older run's tests
again, run all its jobs.

A fork's pull request can change the workflow it runs, so the machine looks
at each job itself before it starts (`runner/job-started.sh`, which root
owns): it runs a push, a run by hand, a schedule, or a pull request from the
repository's own branches, and ends anything else. `add` refuses a public
repository unless told `--public`. Repositories added to one machine share
the account, so add only ones you trust alike.

The suites that run programs under lldb (build, debug, cosimdebug, rust and spackbazel) still go to one of
GitHub's Macs, which builds for them alongside (`build-debugger`,
`test-debugger`; the other tests do not wait for it): macOS lets one program
debug another only with a password or a user at the screen, and the account
has neither. So do the suites that debug a board in QEMU (boards, faults and
rtoslive): they need Arm's compiler, which the Mac's runner has not.

```bash
sudo .github/ci/runner.sh add OWNER/REPO     # run its jobs here (gh signed in as its owner); makes the account the first time
sudo .github/ci/runner.sh remove OWNER/REPO
sudo .github/ci/runner.sh setup              # the account and the tests' service only, or bring them up to date
sudo .github/ci/runner.sh pause              # take no jobs for now (resume to start again)
sudo .github/ci/runner.sh uninstall          # every registration, the account and its files
.github/ci/runner.sh status
gh variable set RUNNERS_OFF -b all           # or mac, or arch: off by hand, from anywhere
gh variable delete RUNNERS_OFF               # on again
```

### Signing a release

With `packaging/release-key.pub` in the sources,
the release workflow leaves the release a draft. `packaging/sign.sh` signs
its files with minisign 2.0's SLH-DSA key, whose secret half is never on
GitHub, and publishes it. A released blit installs only files signed by
that key ([Installing blit](install.md) has what it checks). Before it
signs, `sign.sh` checks each file's build provenance (`gh attestation
verify`: attested by this repository's release workflow, from the commit
the tag names) as well as its SHA-256, and it refuses a release whose
existing signatures are not good for its files (a release workflow run
again over it) unless told `--resign`. The release workflow will not
upload over a published release unless run by hand with `force`.

### Publishing the Linux packages

The release attaches the packages and publishes them nowhere else. What each
place would need, all of it an account or a key of the owner's:

- **AUR**: an account on aur.archlinux.org with an SSH key, and the name
  `blit-bin` free there. `blit-VERSION-aur.tar.gz` has the two files of its
  git repository (`PKGBUILD`, `.SRCINFO`): clone
  `ssh://aur@aur.archlinux.org/blit-bin.git`, copy them in, commit, push.
  Do it once the release is published, since they fetch its tarballs.
- **Flathub**: a pull request to `flathub/flathub` with a manifest. Flathub
  builds free software from its sources with no network, so
  `packaging/linux/flatpak/` (which takes the release's tarball) would need
  GCC 16, the grammars and the agents as listed sources; its reviewers
  ask for a reason for each wide permission (`--filesystem=host`,
  `--talk-name=org.freedesktop.Flatpak`), and `res/blit.metainfo.xml.in`
  for screenshots.
- **An apt or dnf repository**, so that `apt upgrade` and `dnf upgrade` find
  new versions: a GPG key that signs its index (and each rpm), and a place
  that serves the files, such as GitHub Pages; or a hosted one (COPR, the
  openSUSE Build Service), which builds from the sources.

### Mac signing

Mac releases are signed ad hoc, which is the normal path
and needs no setup. Only for a repository with an Apple Developer account
(this one has none), the release workflow signs blit.app with a Developer
ID and has Apple notarize it when these secrets exist (Settings, Secrets
and variables, Actions):

- `MACOS_CERTIFICATE`: a "Developer ID Application" certificate with its
  private key, exported from Keychain Access as .p12, in base64
  (`base64 -i cert.p12 | pbcopy`).
- `MACOS_CERTIFICATE_PWD`: that .p12's password.
- `MACOS_SIGNING_IDENTITY`: the certificate's name,
  `Developer ID Application: NAME (TEAMID)`.
- `APPLE_API_KEY`: an App Store Connect API key (.p8, Users and Access,
  Integrations, with the Developer role) in base64; `APPLE_API_KEY_ID`
  and `APPLE_API_ISSUER`: its key ID and issuer ID.

The app is built for macOS 14 and later (`MACOSX_DEPLOYMENT_TARGET`), with
SDL3 and FreeType built from their sources for it.
