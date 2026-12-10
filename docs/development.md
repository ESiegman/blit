# Working on blit

## blit's own state

**Show blit's own state** (`\ xs`) opens a tab of what blit is using and
doing: its memory in use (resident), the open tabs and how much text they
hold, terminals, pictures, PDFs, tables, waves and profiles, the memory of
Lua (init.lua and the plugins), the language servers; what is working in
the background; and the slow operations, newest first: anything on the
main thread (a key, a click, a worker's news, drawing a frame, a script)
that took longer than `diag.slow_ms` (100), with what it was and when.
**Stop a background job…** (`\ xj`) stops one of those that can be
stopped: a task or run, a debug session, a profile recording, or the
programs plugins run.

## How it is fast

**Text is never copied.** The file is memory mapped and the document is a
tree of pieces, each a pointer and a length into the mapped file or into an
append-only block of typed text ([src/buffer.hpp](../src/buffer.hpp)). The tree
carries byte and newline counts, so finding a line, inserting and deleting
are O(log n) on any size of file. A 1 GB file opens in 18 ms and its tree
takes 4 MB.

**A frame is one draw call.** The CPU turns the visible text into a grid of
32-bit cells ([src/grid.cpp](../src/grid.cpp)), uploads it, and draws a single
triangle. The fragment shader ([shaders/grid.frag](../shaders/grid.frag)) finds
each pixel's cell, reads the glyph slot, and blends from a glyph atlas. For
ASCII the cell value is the byte itself, so filling the grid is close to a
widening copy: about 1 µs for a full 4K window.

**The looks are paid for only where they show.** Round corners, shadows
and rounded highlights are drawn by the same two shaders, each built more
than once: a view with nothing selected and a box with nothing rounded get
the plain build, which is the shader as it was. Where a selection's
outline turns, and where a lit row starts and ends, is marked in spare bits
of the cells by the CPU, so that no pixel has to look at its neighbours. A
box that casts a shadow is written straight and only the strips of shadow
around it are blended. With the default look a scrolling frame costs 3.8%
more than with square corners and no shadows; with the look switched off
it costs what it did.

**Nothing happens unless something changed.** The loop blocks in the OS
until an event arrives. Idle is zero frames and zero CPU. Scrolling eases
toward its target and stops drawing when it gets there.

**Never more frames than the display shows.** While something is moving,
blit draws one frame per refresh of the monitor the window is on (it asks
again when the window changes monitor) and no more. Normally the window
system does the holding back; where it does not, blit waits out the rest of
the refresh itself. A frame costs well under a millisecond, so the rest of
each refresh the program is asleep.

**A key is on the screen in about 15 ms.** The window has two images to draw
into, not the usual three, so that a frame drawn after a pause (a key typed,
the cursor moved) is shown at the next refresh or the one after, not two
later: 15 against 40 ms from the frame being handed over to it being on
the screen. While the view scrolls it has three again, so that frames drawn
one after another keep the display's pace. And the wait for the display
comes before input is read, not after, so a key typed while something
moves is in the frame drawn next.

**An operation on many lines is a few edits, not one a line.** A `:%s`,
`>`, `<` or `J` over thousands of lines changes them a megabyte at a time
(lines close together in one edit), so that a whole large file is hundreds
of edits and undo records, not millions.

**Undo keeps pieces, not text.** Removed text stays where it was in memory;
undo and redo swap piece lists in and out of the tree.

**Highlighting never runs on the main thread.** A worker thread owns the
tree-sitter parser. After an edit the main thread hands it a snapshot of the
document, which is just a copy of the piece list (the text itself is never
copied, and never changes under the worker). The worker reparses, recolours
the lines on screen first, and sends back a list of style runs. Until that
arrives, a millisecond or so later, the previous colours are kept lined up
with the text. Typing and scrolling cost the same with highlighting on.

**A language server cannot slow the editor down.** Each server is a child
process, and a thread of its own does all the talking to it: starting it,
writing messages, reading and parsing the answers
([src/lsp.cpp](../src/lsp.cpp)). The main thread queues a small message per
edit (under a microsecond) and picks up results that are already parsed,
from every server at once with one lock. A server that takes a second to
answer, or never does, costs nothing; the popup just arrives later or not
at all. The servers are started after the first frame is on screen, so
launch time is the same with or without them. The document in front goes
over as the list of pieces it is made of and is turned into JSON on that
thread, so opening a large file does not copy it on the main thread either
(the other tabs' files are copied once, when they are opened). A column
counted in UTF-16, as most servers want, is counted on from the last one
worked out on the same line, so typing far along a long line does not walk
it from its start at every key. Inlay hints are put between the characters
after the grid is filled, and the servers' colours are laid over
tree-sitter's for the lines on show only, so neither costs the fill
anything.

**Popups are more cell grids.** A completion list is a small grid of cells
drawn by one more triangle, cut to the popup's box, reading its cells from
the same buffer as the text. The text view's shader is untouched by them:
squiggles ride on the "this cell needs more than a glyph" bit the cursor
already used, so a pixel of ordinary text does the same work as before.

**The tab bar and the line numbers are grids too.** Each is one more
triangle over its own strip of the window, and the text view is cut to what
is left, so again no pixel is shaded twice. The tab bar's cells are rebuilt
when a tab changes; the numbers when the top line does. The numbers' grid is
shifted by the same part of a row as the text is scrolled by, which keeps
the two level while scrolling smoothly. A file in a tab that is not in front
costs nothing per frame: its text is a memory-mapped file and a small tree,
and its highlighter is asleep.

**Git costs the editor nothing.** Every `git` runs on one background
thread, which also does the comparing: a document's text is handed over as
its list of pieces (not copied), turned into a number per line and compared
with the committed text's numbers (18 µs for a 1 MB file with twenty
changes). The editor asks one question at a time per document and draws a
frame only when an answer changes something on screen. Idle in a repository
is still zero frames.

**A split is one more text view.** Each split's text is its own grid of
cells in the same buffer, drawn by the same triangle and the same shader as
an unsplit window's, cut to the split's rectangle. Nothing is composited and
no pixel is shaded twice, so four splits draw within a few percent of the
speed of one. What a
frame makes for each split is kept apart (which lines are long, how they are
indented), and each file's colours come from its own worker, so the splits
do not get in each other's way.

**A zoomed split is a page of the same atlas.** A split with a text size
of its own ([Splits](editing.md#splits)) has a font of that size, whose glyphs are
drawn into a page of the one atlas texture below the window's: its first
row starts on a row of its own cells, so its slots, moved by that many
rows, land on it, and the shader, which takes each view's cell size and
slots per row from its uniforms, needs nothing new. The split's grid is
filled in its font; what the rest of blit lays over its text (notes after
lines, its line numbers) is made in the window's font as everywhere and
put in the split's as it is copied in, a character at a time, ASCII as it
is. While no split is zoomed there are no pages: the atlas is the window
font's alone and a frame does no more than it did before.

**Indent lines cost a third of a microsecond.** A line's indentation is read
off the cells the frame has just made (leading spaces are cells holding a
space), not from the text, and a cell that carries a line is flagged with the
"more than a glyph" bit that the cursor and squiggles already use. The
shader's path for ordinary text is unchanged.

**The widest line is found when it is wanted.** Limiting sideways scrolling
needs the width of the widest line in the file. Nothing measures it until
the view is first scrolled sideways; then a small file is measured on the
spot (30 µs for 100 KB) and a big one on a thread of its own (a 1 GB log in
90 ms) while scrolling carries on.

**The side panel is one more grid.** It is drawn like a popup, by one extra
triangle, and the text view is cut to the area beside it, so no pixel is
shaded twice. Its cells are rebuilt only when something it shows changes.
Folders are read on a thread of their own: opening one with ten thousand
entries does not hold up a frame. Closed, the panel costs one comparison a
frame.

**Ligatures stay on the grid.** A ligature font draws `->` as a blank glyph
followed by one wide glyph reaching back over it. blit cuts such a glyph into
cell-wide slices in the atlas, so a cell still shows exactly one slot and the
shader does not change. Only runs of characters the font says can join are
shaped, and each distinct run is shaped once and then served from a cache.

**Long lines stay cheap to edit.** Finding display column N of a line
means walking it from its start; on a minified file, millions of columns
long, that walk would be every frame's and every key's. The grid remembers
a place every 65,536 columns of the long lines it has drawn, and the editor
where it last counted the cursor's column (and a place at least 4 KB
before that). An edit keeps everything before it, so typing at the far end
of a 64 MB line costs what it does on a short one (4.4 ms a key before, now
under 0.3 ms).

**A screen always fits the glyph atlas.** The atlas has 8,191 slots, as
many as a cell can name: a screen of distinct wide characters (CJK) at a
usual size on a 2560-pixel display fits. A frame that runs out starts the
atlas over and is made again; that second time the atlas is held, and a
glyph that still does not fit is drawn as a box, never in a slot another
glyph had earlier in the frame.

**Italic and bold are free in the frame.** Each style has its own block of
128 atlas slots after the regular one, so an ASCII character in style `s` is
slot `byte | s << 7`. The grid already ors a colour into each run of cells;
the style rides in the same value, and the shader does not know styles exist.
The extra faces are loaded on the font thread during startup, which finishes
long before the window is up. A line under or through text is a style too:
its glyphs are the face's with the line drawn over them, in slots of their
own (a space has the line alone, so it runs on between words), looked up as
the run is filled; a cell still shows one slot, and the cell's bits and the
shader are as they were.

## Layout

```
src/buffer.*    piece tree, loading, saving
src/editor.*    cursor, selection, movement, edits, undo
src/scan.hpp    newline and ASCII scanning (portable vector code)
src/config.*    settings: their defaults, checking what init.lua sets, built-in themes
src/font.*      finding fonts, FreeType glyph atlas, italic/bold faces, ligature slices
src/shape.*     HarfBuzz shaping, for ligatures
src/json.*      JSON reader and writer
src/lsp.*       language server client: processes, messages, every open document's sync
src/applsp.cpp  squiggles, completion list, popups, references and the other places a name leads, the outline, project symbols, uses, header/source, rename, formatting, code actions, hints, colours
src/tree.*      the file tree: reading folders in the background, new, rename, trash, icons
src/apppanel.cpp  the side panel: tabs, the tree, the problems list
src/apptabs.cpp   the open files: the tab bar, switching, closing, reordering; line numbers
src/appsplit.cpp  splits: placing them, dividers, dragging tabs, groups and files between them
src/tabbar.hpp    a split's tab bar and line numbers as cells
src/vim.*         modal editing: modes, counts, operators, motions, text objects, registers, marks and jumps, the command line
src/appvim.cpp    keys on their way to Vim, what it asks of the application, the bottom line, search matches, the block selection
src/git.*         git: running it on a thread of its own, reading what it prints, comparing lines
src/appgit.cpp    the Git tab, marks beside changed lines, blame, diff tabs, files read again
src/textbox.hpp text as cells, for popups and the panel
src/grammars.*  fetching and building tree-sitter grammars
src/syntax.*    tree-sitter worker: loading grammars and queries, parsing, highlighting
src/highlight.hpp  style runs, shared between the worker and the renderer
src/match.*     Lua-pattern and regex matchers for query predicates
src/grid.*      visible text -> cell grid
src/render.*    a frame: the cells of each view and box, the uniforms and the draws
src/gpu.h       the GPU interface (C): window or offscreen image, atlas, cells, draws
src/gpu_metal.m the Metal side (Objective-C, built by Apple's clang)
src/gpu_vulkan.cpp  the Vulkan side (Linux): the window's swapchain or an offscreen image, the pipelines and their cache
src/app.*       window, input, scrolling, the frame loop
src/appfx.cpp   looks and motion: radii and shadows, what the mouse is over, fades, the cursor's glide
src/fuzzy.*     the fuzzy matcher: scores a name against the letters typed, and the closer match by words' starts; finding a word with its rarest byte
src/threads.*   work spread over several threads, for code that would rather not include <thread>
src/qos.hpp     how soon a worker thread's work is wanted, told to the scheduler
src/finder.*    the list of files under a folder (.gitignore heeded), names ranked, text searched; on its own threads
src/appfind.cpp the box that finds files and text (and everything, Search everywhere), and the path typed where file dialogs used to be
src/appstatus.cpp  the status bar: the repository, the file, the cursor, problems, the language
src/appstart.cpp   the start screen, and the files and folders opened lately
src/appsession.cpp sessions: each project folder's tabs, splits, cursors and side panel, kept and brought back
src/remote.*       another machine's files over ssh: the connection, starting blit's agent there, its calls
src/remotetable.*  a CSV too large to fetch, read as a table by the agent there (kTable), its rows fetched as they are shown
src/sample.*       one look at a machine: CPUs, memory, swap, load, the busiest processes (built into the agent too: kSample)
src/slurm.*        a batch scheduler's calls (submit, list, cancel, signal, show), Slurm's: sbatch, squeue --json, scancel, scontrol
src/appslurm.cpp   batch jobs submitted from blit, watched while they are in the queue, the Build tab's Jobs section and the status bar's word
src/appremote.cpp  files from another machine in the editor: read on a thread, the tab there at once
src/profile.*      profiles: recording with perf or xctrace (here or on another machine), reading what they record
src/appprofile.cpp the Profile tab, a profile's tab (flame graph, functions), inline performance labels
src/term.*         a terminal's screen: an xterm-compatible parser, colours, the history
src/pty.*          programs under a pseudo-terminal (built into the agent too)
src/appterm.cpp    terminal tabs: the shell (here or remote), drawing, keys, selection, scrollback; the split along the bottom
src/appcommands.cpp every command and its keys: the command search, the keys for what had none
src/dap.*          the Debug Adapter Protocol: the debugger's process (here or remote) and its messages
src/appdebug.cpp   debugging: breakpoints, the session, the Debug tab, the stopped line
src/isa.*, src/appisa.cpp  the ISA tab: a HIP file's or a program's GPU code, its kernels' resources, PC samples beside it
src/gpukit.*, src/appgpukit.cpp  the GPU's smaller tools: instructions in words, ISA comparing, occupancy, the project's ROCm and GPUs, hipify shown first, the porting lint, sweeps
src/omniprobe.*, src/appomniprobe.cpp  Omniprobe's memory analysis: accesses not coalesced, LDS bank conflicts, as problems and a report
src/coz.*, src/appcoz.cpp  causal profiles (Coz): run, read as its viewer reads them, the lines by impact
src/build.*        what a folder builds with: CMake, Meson, make, autotools, Ninja, uv and pip, and their tasks
src/appbuild.cpp   the Build tab, the Run button, the output terminal; the folder looked at on a thread
src/project.*      new projects: the kinds (C++, HIP, C, Python, Verilog, FPGA, STM32, ESP-IDF, MATLAB), their fields, the files and commands they make
src/libraries.*    where libraries are looked up: vcpkg's ports and usage notes, ROCm's packages, pkg-config, PyPI
src/fsio.*         files and small commands, here or on another machine
src/markdown.*     Markdown parsed and laid out as rows of styled cells (blocks, inline styles, tables, lists)
src/diagram.*      Mermaid diagrams as pictures: the drawing (shapes, text), the text measured and drawn from the font's outlines, shapes, arrowheads, curves
src/flowchart.cpp  flowcharts and state diagrams laid out in layers (ranks, crossings, balance, subgraphs as blocks with ports), as drawings; the same layout for other kinds (diagram_layered)
src/classdiagram.cpp  class diagrams and entity relationship diagrams: boxes of members, tables, relations' ends (triangles, diamonds, crow's feet)
src/sequence.cpp   sequence diagrams laid out: participants, lifelines, messages, activations, notes, frames, as drawings
src/pie.cpp        pie charts laid out: wedges, their shares, a legend, as drawings
src/gantt.cpp      Gantt charts (dates read and written, after/until, days left out, the axis's ticks) and timelines, as drawings
src/mindmap.cpp    mindmaps laid out as a balanced tree from the root, as drawings
src/wavedrom.cpp   WaveDrom timing diagrams: WaveJSON read (as its examples write it), its signals' waves as drawings
src/raster.*       the diagrams' rasterizer: exact-area anti-aliased fills, strokes with joins, caps and dashes
src/appmarkdown.cpp the Markdown preview's tab: drawn again as the file changes, following its cursor, links, pictures
src/appimage.cpp   pictures: read on threads of their own and put on the GPU; an image file's tab (zoom, move)
src/picture.h      image files and PDF pages read into pixels (C); src/picture_mac.m does it with macOS's ImageIO and CoreGraphics,
                   src/picture_linux.cpp with libpng, libjpeg-turbo, giflib, libwebp, librsvg loaded when first wanted, and poppler's programs run apart
src/apppdf.cpp     a PDF's tab: pages drawn on a thread of their own as they come into view, zoomed, scrolled
src/agent/         the agent: what it and blit say to one another, the program, its build for Linux (Docker), the builds
src/keymap.*    key mappings: Vim's key notation, the table of mappings, what keys typed so far add up to
src/job.*       programs run in the background for scripts, on threads of their own
src/engine.*    engines run with no terminal tab, here or on another machine: pipes or a pseudo-terminal, lines and JSON lines on the run's thread, a time limit, a cancel, `which` kept per machine
src/buildprogress.cpp  a flash's or an FPGA load's progress read from its engine's output (each engine's shapes as a table), for the Run button and the task's row
src/applua.cpp  scripts: the Lua state, mappings, commands, events, timers, plugins, boxes and messages
src/luaapi.cpp  the functions scripts call (the table `blit`, all of it C++: blit ships no Lua of its own)
src/applua.hpp  what those two share: helpers, the events, the state kept for scripts
src/appbench.cpp  in-app benchmarks, scripted input, screenshots (Debug builds)
src/instance.*     one blit takes the files: a later `blit file` hands them over through a socket (and waits, with -w)
src/appinstance.cpp the files handed over, and folders dropped on the window, opened; the blit command put on the PATH
src/loginpath.*    started from the Dock or a desktop's launcher: the environment a login shell has, kept from the last time
src/cmakeproj.*    CMake's file API: the query blit leaves in a build folder, and its answer read (targets, commands, compilers)
src/appcmake.cpp   the active CMake configuration: chosen, kept, and given to clangd, the tests, the assembly view, Run and the Target row
src/editorconfig.* .editorconfig read: its files up to the root, its sections' globs, a file's properties
src/appeditorconfig.cpp a file's .editorconfig in its tab: indentation and tabs when shown, trimming and a last newline when saved
src/vscode.*       VS Code's tasks.json and launch.json read (JSON with comments), as tasks and run configurations of another tool's
src/trust.*        folders trusted to run another tool's files, remembered
src/appdevdocs.cpp DevDocs' sets: listed and downloaded on request, then read offline (K, the search, their pages)
src/htmldoc.*      the HTML reader: a page parsed with lexbor (third_party/lexbor) and written as the Docs tab's Markdown
src/projenv.*      a project's environment: what its folder adds to a login shell there (.blit/env, direnv, mise), for its servers, debugger and kernel; .env files read
src/pathmap.*      paths printed by a build elsewhere (/build/src/...) mapped to the project's: paths.map, and a guess by their last folders
src/macapp.*       the application around blit on macOS: coming to the front (Objective-C)
res/               blit.app: Info.plist, the icon and the script that draws it (icon.py)
third_party/libfst/ libfst, which reads FST files (compiled in as C, for blit and the Linux agents), at the commit its config.h names
Formula/           the Homebrew formula (this repository is its own tap)
.github/workflows/ tests on every push (macOS), the formula built and installed when it changes, blit.app on the Releases page for a tag
shaders/        GLSL sources (grid: the text; popup: boxes over it; image: pictures), build script, compiled blobs (gen/)
bench/          benchmark tools; see BENCH.md (Debug builds)
tests/          fuzz and unit tests, and a language server that answers predictably (Debug builds)
```

## Shaders and GPU backends

blit draws through a GPU interface of its own (`src/gpu.h`): a window or
an offscreen image, the glyph atlas, the frame's cells, and a list of
draws, each the one triangle that covers the window cut to a rectangle,
through one of eight pipelines, and pictures, each a texture of its own. SDL has the window, the keyboard, the mouse
and input methods.

- **Metal** (macOS, `src/gpu_metal.m`): Objective-C, compiled by Apple's
  clang next to GCC's C++ and reached through a C interface, so the two
  compilers' C++ libraries never meet. The cells are written straight into
  memory the GPU reads (a buffer for each frame under way: two for a
  window, three offscreen), uniforms go into the commands, the atlas is
  copied to only when glyphs are added, and compiled pipelines are kept in
  `~/Library/Caches/blit` (a Metal binary archive), so only the first run
  after the shaders change compiles them. The window's layer is set up as
  SDL_GPU set it (8-bit BGRA in sRGB, three images), and frames are the
  same pixel for pixel.
- **Vulkan** (Linux, `src/gpu_vulkan.cpp`): C++ like the rest, linked to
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

Built and tried on macOS (Apple silicon, Metal) and on Arch Linux (an AMD
GPU on Mesa's RADV, under Wayland).

## Testing

Tests and benchmarks are development tools and exist only in a Debug build.
A Release build has neither them nor the `--bench`, `--shot` and `--script`
options.

```bash
cmake -S . -B build-debug -G Ninja -DCMAKE_CXX_COMPILER=g++-16 -DCMAKE_BUILD_TYPE=Debug
cmake --build build-debug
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
python3 tests/drive/run.py slurm build-debug/blit  # batch jobs against stand-ins for sbatch, squeue, scontrol and scancel: submitted, watched while queued, done, followed, cancelled, an array, #SBATCH too late, a refusal
python3 tests/drive/run.py agent build-debug/blit  # the agent outlives the connection: what it keeps running taken back, connecting again by itself (and its limits), when the agent ends
python3 tests/drive/run.py profile build-debug/blit  # profiling tests/profile/spin.c here and through tests/fake-ssh.sh (skipped with no profiler)
python3 tests/drive/run.py term build-debug/blit  # terminals: a shell's output, size, keys, copy and paste, here and through tests/fake-ssh.sh;
                                                  # the split Ctrl+` shows and hides, and the questions about programs still running
python3 tests/drive/run.py keys build-debug/blit  # the command search, the new keys, Back and Forward through the jumps, and every command run from the search
python3 tests/drive/run.py debug build-debug/blit  # debugging tests/debug/count.c here and through tests/fake-ssh.sh (skipped with no debugger); a .py program and a pytest test under debugpy (blit's copy fetched from a wheel of the tests' own; live with uv's, where it has them)
python3 tests/drive/run.py python build-debug/blit  # the project's Python: each project and subproject's, found again when a venv comes or goes, pinned, chosen and kept, in the status bar, the console's and the language server's (stand-in Pythons)
python3 tests/drive/run.py validation build-debug/blit  # Vulkan's and Metal's validation messages as problems, the spec's statements of VUIDs
python3 tests/drive/run.py lsp build-debug/blit  # language servers against the test server: several at once, Problems across files, references, rename, formatting, code actions, hints, colours
python3 tests/drive/run.py build build-debug/blit  # the Build tab (each kind of folder, init.lua's systems, running), a fake build's problems (F8, Cmd+click) and new projects (a stand-in vcpkg)
python3 tests/drive/run.py problems build-debug/blit  # problems from init.lua's own patterns (the manual's for Questa, Xcelium and UVM) and the tasks that name them, a failed run's, and from SARIF, GCC's JSON and logs
python3 tests/drive/run.py markdown build-debug/blit  # the Markdown preview: tests/markdown/*.md against what they should draw, Mermaid, typing, Cmd+Shift+V, coloured code
python3 tests/drive/run.py notebook build-debug/blit  # a notebook's view: each kind of output, from the command line, following the cursor, clicks, Cmd+Shift+V, broken notebooks; cells run in its kernel: outputs shown and saved, errors, an interrupt, a restart, run all, on another machine (a slow one too), IPython where python3 has it, a long output taken in as it comes, NaN, the terminal's width, the status bar, the picture cache pruned, no process left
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
Docker has the images `src/agent/build.sh` builds them in.

A run with no window of its own (scripted, offscreen, or a benchmark)
neither reads nor writes the list of files and folders opened lately;
`$BLIT_RECENT_FILE` gives it one to use (the tests' scratch file).

`--script` replays input through the real event handlers and `--shot` saves
what the renderer drew, with no window involved.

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
