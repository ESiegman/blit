# The source's layout

Every module in src/, under its folder, which is the library it is
compiled into, with what its first comment says it is. Written by
`.github/ci/layout.py build-debug` (CI checks it is current): do not edit
it by hand; change the file's first comment instead. docs/development.md
says how the parts fit together.

## src/base

blit_base, below everything: JSON, regular expressions, shell words, strings, CSV, starting programs, the main thread's queue.

- `common.hpp`: What every file of blit uses
- `csv.cpp, csv.hpp`: CSV as RFC 4180 has it (the tools blit reads write it: rocprofv3, rocprof-compute, a trace's tables)
- `json.cpp, json.hpp`: A small JSON reader and writer, for talking to language servers.
- `mainqueue.cpp, mainqueue.hpp`: Work for the main thread, posted from any thread
- `match.cpp, match.hpp`: Two small pattern matchers, used to evaluate predicates in tree-sitter highlight queries (#lua-match? and #match?), and the Lua one for init.lua's patterns f...
- `process.cpp, process.hpp`: The one way blit starts a program (POSIX)
- `shell.cpp, shell.hpp`: Words for sh: the one place blit quotes text for a shell, here or on another machine (commands run with sh -c, over ssh, in a terminal).
- `spawn.hpp`: What every program blit starts is given, as a shell would give it
- `squarify.cpp, squarify.hpp`: The squarified treemap (Bruls, Huizing and van Wijk)
- `strutil.cpp, strutil.hpp`: Small string and path helpers that many files need alike
- `utf8.hpp`: UTF-8 decoded, and Unicode as the layout needs it

## src/agentcore

blit_agentcore: what blit and its agent are both built with, the same objects for both: text storage and its regular expressions, the finder and the job queue it runs on, files read and trashed, programs under a pseudo-terminal, serial ports and their pumps, tables, the wave readers (sources.txt).

- `buffer.cpp, buffer.hpp`: Text storage: a piece tree.
- `finder.cpp, finder.hpp`: Finding files by name and lines by what is in them, under one folder.
- `fuzzy.cpp, fuzzy.hpp`: Fuzzy matching of the kind fzf does
- `jobqueue.cpp, jobqueue.hpp`: One pool of threads for the editor's background work, in place of a thread (or two) of each feature's own
- `pty.cpp, pty.hpp`: Programs run under a pseudo-terminal
- `pump.cpp, pump.hpp`: blit's agent run as a pump
- `qos.hpp`: How soon a thread's work is wanted, told to the system's scheduler
- `regex.cpp, regex.hpp`: Regular expressions as Vim writes them (Neovim's documentation of them: "magic" unless \v, \m, \M or \V in the pattern says otherwise), looked for where the...
- `safewrite.cpp, safewrite.hpp`: A file written safely
- `sample.cpp, sample.hpp`: One look at a machine
- `scan.hpp`: Byte scanning primitives used by the buffer and the renderer.
- `serial.cpp, serial.hpp`: A serial port, through termios alone (no libserialport: it is LGPL-3.0 and adds nothing termios does not give)
- `serial_linux.cpp`: A serial port's speed when termios has no name for it, on Linux
- `table.cpp, table.hpp`: Tables, knowing nothing of the window
- `timeline.cpp, timeline.hpp`: Lanes: what a timeline shows row by row, kept small and asked about one pixel column at a time.
- `u128.hpp`: u128: an unsigned 128-bit integer, for the sums that do not fit in 64 bits (a time scaled by a ratio, a wide value written in decimal).
- `usb.cpp, usb.hpp`: The USB devices plugged into this machine, read natively
- `vfs.cpp, vfs.hpp`: Files and folders on this machine, as blit and its agent both work on them (one of each, for both)
- `wave.cpp, wave.hpp`: Waveforms: a simulation's dump read into lanes (timeline.hpp), with the scopes and variables it declares.
- `wavefst.cpp`: FST files read into lanes through libfst (third_party/libfst, MIT, at a pinned commit)
- `waveila.cpp`: An ILA capture's CSV form (wave.hpp, IlaCsvReader), as Vivado 2026.2's write_hw_ila_data -csv_file writes it
- `wavewire.cpp, wavewire.hpp`: A Wave as bytes, the same on every machine, and back

## src/core

blit_core: editing, settings, files here and on other machines, and the engines that know no window: no SDL, no GPU.

- `addrsrc.cpp, addrsrc.hpp`: Address to source (the embedded design's F7, evaluation 6.22)
- `askhistory.cpp, askhistory.hpp`: The answers given to blit's questions (Status::ask's line to type), kept per question and per command, in blit's state.db (ask_history, blitstate.cpp)
- `base64.hpp`: Base64: kitty's pictures come in it (term.cpp), and the debugger's memory (appdebug.cpp).
- `blitstate.cpp, blitstate.hpp`: blit's own databases (statedb.hpp).
- `boardactions.cpp, boardactions.hpp`: Device actions (milestone 18)
- `buildmatch.cpp, buildmatch.hpp`: init.lua's patterns for a build's output (blit.build.matcher), made once into a table that the thread reading the output runs (buildmatch.cpp)
- `buildmatlab.cpp`: Part of the build's output read for problems (buildscan.hpp)
- `buildprogress.cpp`: Part of the build's output read for problems (buildscan.hpp)
- `buildread.cpp, buildread.hpp`: Problems from a file a tool wrote ("Read the problems from this file", appbuild.cpp)
- `buildscan.cpp, buildscan.hpp`: What a build says is wrong, read from its output as it comes
- `buildtests.cpp`: Part of the build's output read for problems (buildscan.hpp)
- `buildtools.cpp`: Part of the build's output read for problems (buildscan.hpp)
- `buildvalidation.cpp`: Part of the build's output read for problems (buildscan.hpp)
- `calc.cpp, calc.hpp`: Numbers as they are written in code, and a small calculator (appnumber.cpp)
- `casemap.hpp`: Upper and lower case past ASCII
- `commandcheck.cpp, commandcheck.hpp`: What is wrong with a keymap and with the command list itself, beyond two things on one key
- `commanduse.cpp, commanduse.hpp`: How often each command is run, and how
- `compat.hpp`: The few things blit uses from the newest C++ library and compiler (GCC 16's), with stand-ins for an older one, so that clang-based tools (clangd, clang-tidy,...
- `config.cpp, config.hpp`: Settings: the defaults, and what init.lua sets with blit.opt (see init.example.lua for every one).
- `crashscan.cpp, crashscan.hpp`: Crash dumps in a program's output, decoded in place (the embedded design's E7)
- `cxxtext.cpp, cxxtext.hpp`: C and C++ text read and written for the build and the code insight (appclang.cpp, apppanel.cpp, buildscan.cpp)
- `dirchanges.hpp`: What changed in a folder watched (DirWatch::take, watch.hpp; and RemoteWatch's, remotewatch.hpp, which is in a library below the editor's watcher and needs o...
- `dot.cpp, dot.hpp`: Graphviz's DOT (a CMake --graphviz dependency graph, LLVM's -dot-cfg, a project's own .dot or .gv)
- `editor.cpp, editor.hpp`: Cursor, selection, movement, edits and undo on top of a Buffer.
- `elf.cpp, elf.hpp`: ELF files, read natively (the embedded design's F5, evaluation 6.22)
- `elfdiff.cpp, elfdiff.hpp`: Two ELF files compared as a linker's output is (blit --diff a.elf b.elf)
- `encoding.cpp, encoding.hpp`: The encodings a text file may be in, besides UTF-8 (appencoding.cpp)
- `fault.cpp, fault.hpp`: The fault report (the embedded design's E8)
- `filetx.cpp, filetx.hpp`: A change to many files as one transaction
- `filewatch.cpp, filewatch.hpp`: Which files were made, changed or taken away, from the folders a watcher (watch.hpp) says something changed in
- `findmore.cpp, findmore.hpp`: blit's finder (finder.hpp, which its agent has too) with what only blit has
- `fsio.cpp, fsio.hpp`: Files and folders, here or on another machine (ssh://host/path, through blit's agent)
- `fwimage.cpp, fwimage.hpp`: A firmware image read whole (milestone 18, the embedded design's E12)
- `hexrows.cpp, hexrows.hpp`: A file's bytes as rows to read and edit (apphex.cpp's hex view), and C structs laid over them.
- `highlight.hpp`: Style runs for a stretch of the document, as the syntax worker produces them
- `history.cpp, history.hpp`: Local history: a file's text kept as it was at each save and every few minutes of typing, by the file's path, in blit's data folder
- `hwtools.cpp, hwtools.hpp`: Which commands and paths write to hardware
- `ioc.cpp, ioc.hpp`: An STM32CubeMX project (.ioc, milestone 18)
- `isasamples.hpp`: A GPU's PC samples per instruction (isa.hpp reads them; a profile keeps them, profile.hpp)
- `itm.cpp, itm.hpp`: A Cortex-M's SWO trace (M18)
- `job.cpp, job.hpp`: Programs run in the background for scripts (applua.cpp)
- `keymap.cpp, keymap.hpp`: Key mappings: a run of keys that stands for other keys, or for a function of a script's (applua.cpp).
- `matlab.cpp, matlab.hpp`: MATLAB (milestone 25), what more than one part of blit needs of it
- `mca.cpp, mca.hpp`: llvm-mca on an assembly tab's instructions ("Analyze the throughput of the selected instructions")
- `memview.cpp, memview.hpp`: Memory seen as something (milestone 23)
- `missing.cpp, missing.hpp`: A program a feature runs that is not on the machine it runs on, said the same way wherever that feature shows what went wrong
- `netlog.cpp, netlog.hpp`: Every request blit itself makes of the network, kept
- `openmp.cpp, openmp.hpp`: OpenMP in a CPU profile
- `openwhy.cpp, openwhy.hpp`: Why something opened
- `overrides.cpp, overrides.hpp`: overrides.conf, beside init.lua
- `paste.cpp, paste.hpp`: What is done to text as it is pasted (Vim's ]p, p and P, and Cmd+V): its lines moved in or out to an indentation, and prompts copied from a terminal or a REP...
- `pio.cpp, pio.hpp`: The RP2040's and RP2350's PIO
- `profile.cpp, profile.hpp`: Profiling a program: where its time goes, from the system's sampling profiler (perf on Linux, Instruments' Time Profiler through xctrace on macOS), run here...
- `profilematch.cpp, profilematch.hpp`: Which theme and font profiles apply (overrides.hpp's SettingsProfile)
- `remarks.cpp, remarks.hpp`: Optimisation remarks
- `remote.cpp, remote.hpp`: Working on another machine's files, over ssh.
- `remotewatch.cpp, remotewatch.hpp`: A folder on another machine watched for what changes in it, as watch.hpp watches one here
- `rtos.cpp, rtos.hpp`: An RTOS's kernel objects at a board's stop (milestone 18)
- `runfeed.cpp, runfeed.hpp`: The Recent Runs feed (appruns.cpp shows it)
- `sizemap.cpp, sizemap.hpp`: Where a firmware's bytes are (milestone 18's size view, the embedded design's E11)
- `stackdepth.cpp, stackdepth.hpp`: Static stack depth (milestone 18)
- `statedb.cpp, statedb.hpp`: blit's own state kept in SQLite (third_party/sqlite)
- `streamplot.cpp, streamplot.hpp`: The numbers in a device's lines, plotted (M18)
- `term.cpp, term.hpp`: A terminal: the screen a program running under a pseudo-terminal draws on, as an xterm draws it.
- `threads.cpp, threads.hpp`: Work spread over several threads at once, for code that would rather not take in <thread> (a costly header) for it.
- `topology.cpp, topology.hpp`: A machine's CPUs as lstopo draws them
- `undo.cpp`: The undo tree (editor.hpp)
- `vcpkgstate.cpp, vcpkgstate.hpp`: vcpkg in a project (milestone 23)
- `vim.cpp, vim.hpp`: Modal editing, the way Vim and Neovim do it
- `vimpattern.hpp`: A pattern Vim looks for (/, ?, *, :s, and Find with Vim's patterns)
- `waveanalog.cpp, waveanalog.hpp`: A lane drawn as a plot (the wave tab's plots)
- `workspacefile.cpp, workspacefile.hpp`: A workspace as blit keeps it

## src/view

blit_view: what is drawn, as cells and pictures, without a window.

- `emoji_mac.h, emoji_mac.m`: Colour emoji on a Mac (emoji_mac.m)
- `font.cpp, font.hpp`: Monospace glyph atlas.
- `grid.cpp, grid.hpp`: Turns the visible part of the document into a grid of cells for the GPU.
- `shape.cpp, shape.hpp`: Text shaping through HarfBuzz, for ligatures and OpenType font features.

## src/syntax

blit_syntax: tree-sitter, colours, folds and the languages' own knowledge.

- `grammars.cpp, grammars.hpp`: Getting tree-sitter grammars.
- `syntax.cpp, syntax.hpp`: Syntax highlighting with tree-sitter, entirely off the main thread.

## src/lsp

blit_lsp: language servers and what is read from them.

- `cxxmodules.cpp, cxxmodules.hpp`: C++20 modules: each source's module declaration (export module a.b;, module a.b:part;, module a.b; for an implementation unit) and imports (import a.b;, impo...
- `kconfig.cpp, kconfig.hpp`: An ESP-IDF project's Kconfig (M18), as `idf.py confserver` serves it (esp-idf-kconfig's kconfserver, protocol versions 1 to 3)
- `lsp.cpp, lsp.hpp`: Language server client

## src/archive

blit_archive: archives opened as folders.

- `archive.cpp, archive.hpp`: Archives read as folders (the Files tab, a CI run's artefacts)

## src/sign

blit_sign: release signatures.

- `sign.cpp, sign.hpp`: Signatures on blit's releases

## src/gpu

blit_gpu: the GPU (Vulkan, or Metal on a Mac) and pictures read into pixels; on a Mac, the editor's other Objective-C too.

- `gpu.h`: The GPU, as blit uses it
- `gpu_metal.m`: The GPU on Apple's systems
- `gpu_pick.hpp`: Which GPU draws, on a machine with more than one (gpu_vulkan.cpp's pick_device)
- `gpu_vulkan.cpp`: The GPU everywhere but on Apple's systems
- `macapp.h, macapp.m`: The application around blit on macOS (src/gpu/macapp.m), from C and C++.
- `picture.h`: Image files read into pixels
- `picture_linux.cpp`: Image files, SVG and PDF pages on Linux (see picture.h), as picture_mac.m has them from the system's ImageIO, AppKit and PDFKit.
- `picture_mac.m`: Image files read by the system's own ImageIO (see picture.h)
- `spell_mac.m`: Spelling on a Mac: the system's spell checker, in English.
- `watch_mac.m`: The folder watched on a Mac

## src/editor

the editor (blit), but App: the engines, models and views its features use, the renderer and its painters, the tabs' views.

- `a11y.hpp`: What a screen reader is told
- `archmodel.cpp, archmodel.hpp`: A project's shape, read from its files and its history (apparch.cpp shows it)
- `arraycmp.cpp, arraycmp.hpp`: Two arrays compared numerically, as numpy.allclose would and more
- `asm.cpp, asm.hpp`: A file's assembly as its compiler makes it (-S -g), read for showing beside the source
- `asmtab.hpp`: A file's assembly's tab, or a GPU kernel's ISA tab (appasm.cpp, appisa.cpp).
- `atspi.cpp`: Screen readers (macOS: VoiceOver, at the end).
- `benchres.cpp, benchres.hpp`: Benchmark results, read from what the tools write
- `bitfields.cpp, bitfields.hpp`: A number written in the code, split into the named fields of what it is written to (after livelits: Omar et al., PLDI 2021)
- `ble.cpp, ble.hpp`: What blit's BLE helper (appble.cpp's blit_ble.py, through bleak) says, a JSON object a line
- `blockdesign.cpp, blockdesign.hpp`: A Vivado block design (IP Integrator's .bd, JSON since Vivado 2017) read as a diagram tab's page (diagrampage.hpp)
- `boarddebug.cpp, boarddebug.hpp`: A board debugged through a preset
- `boards.cpp, boards.hpp`: The Boards view: the FPGA boards and cables openFPGALoader sees on a machine (--scan-usb, then --detect on each cable it can ask through, run headless throug...
- `build.cpp, build.hpp`: What a folder builds with
- `builds.cpp, builds.hpp`: Building (builds.cpp)
- `buildsdk.cpp`: Firmware's build systems, found natively (answer 27)
- `callorder.cpp, callorder.hpp`: A change reviewed in call order (A3)
- `can.cpp, can.hpp`: CAN bus frames and DBC files (appcan.cpp)
- `cdc.cpp, cdc.hpp`: Clock and reset domains, and the crossings between them (the research notes' A8, after Cummings's synchronizer catalogue, SNUG 2008), from the design as yosy...
- `chart.cpp, chart.hpp`: Charts, drawn as the Markdown preview's diagrams are (diagram.hpp: a drawing in points, painted by blit's own rasterizer, text in the editor's font)
- `classdiagram.cpp`: Class diagrams and entity relationship diagrams
- `cmakeproj.cpp, cmakeproj.hpp`: A CMake build folder as CMake's file API describes it
- `compiledb.cpp, compiledb.hpp`: A compile database made as clangd takes it (appcmake.cpp gives clangd the copy)
- `compute.cpp, compute.hpp`: The Compute tab: a rocprof-compute analysis database (`rocprof-compute analyze --output-format db`, its tables prefixed compute_) shown as rocprof-compute's...
- `configsync.cpp, configsync.hpp`: Whether blit's own configuration is committed and pushed, where it is kept in a git repository (dotfiles)
- `containers.cpp, containers.hpp`: What docker and podman say of their containers, read (appcontainers.cpp asks and shows it)
- `coredumps.cpp, coredumps.hpp`: The cores systemd keeps, as coredumpctl lists them (appcpp.cpp offers to debug one).
- `corereg.cpp, corereg.hpp`: A board's core, decoded (milestone 18)
- `coz.cpp, coz.hpp`: Causal profiles (Coz, Curtsinger and Berger, SOSP 2015)
- `crash.cpp, crash.hpp`: blit's own crashes, kept where only this machine has them (crash.reports, off unless turned on)
- `cython.cpp, cython.hpp`: Cython's annotation (cython -a)
- `dap.cpp, dap.hpp`: A debugger, through the Debug Adapter Protocol
- `datafile.cpp, datafile.hpp`: Data files shown in the table view (tabletabs.hpp) that are not text
- `debugger.cpp, debugger.hpp`: Debugging (debugger.cpp; dap.hpp talks to the debugger)
- `debugtext.cpp, debugtext.hpp`: What a debugger says, read (debugger.cpp asks and shows it)
- `diagram.cpp, diagram.hpp`: Mermaid diagrams drawn as pictures, for the Markdown preview.
- `diagrampage.hpp`: A feature's diagrams, as a diagram tab shows them (appdiagramview.cpp)
- `diagramtab.cpp, diagramtab.hpp`: A diagram tab's picture (appdiagramview.cpp shows it)
- `dired.cpp, dired.hpp`: A folder as text (appdired.cpp)
- `diskuse.cpp, diskuse.hpp`: The disk use of a folder ("Show the disk use")
- `doc.hpp`: A document: what a tab holds (its text and editor, syntax, folds, git's view of it, and the view of its own a tab may draw over the text area).
- `doclib.cpp, doclib.hpp`: The document library (milestone 12)
- `docstub.cpp, docstub.hpp`: Documentation comments written from a function's signature
- `editorconfig.cpp, editorconfig.hpp`: .editorconfig (editorconfig.org's specification, 0.17)
- `embcheck.cpp, embcheck.hpp`: Embedded helpers that know no window (appemb.cpp draws them)
- `energy.cpp, energy.hpp`: Energy per region (the research notes' B2, after Quanto, Fonseca et al., OSDI 2008)
- `engine.cpp, engine.hpp`: Engines: programs blit drives for what it shows natively, run with no terminal tab (a probe picker's listing, the Boards view's, `openFPGALoader --scan-usb`,...
- `espparts.cpp, espparts.hpp`: An ESP32's partition table and NVS (appesp.cpp)
- `filelist.cpp, filelist.hpp`: A Verilog/SystemVerilog file list (`.f`), as simulators and synthesis tools read one
- `findbox.hpp`: The box that finds things (appfind.cpp draws it)
- `flash.cpp, flash.hpp`: Flashing a board, and programming an FPGA
- `flowchart.cpp`: Flowcharts (graph, flowchart) and state diagrams, laid out in layers (Sugiyama's way, as Mermaid's own dagre does)
- `foldercmp.cpp, foldercmp.hpp`: Two folders compared, read (appcompare.cpp runs diff and shows it)
- `folderopts.cpp, folderopts.hpp`: A folder's own language server settings, read from its .blit/init.lua or .blit/local.lua without running them as blit's scripts are
- `folds.cpp, folds.hpp`: What is folded in a document
- `forgeread.cpp, forgeread.hpp`: What the forges answer, read (apppr.cpp, appci.cpp, appissues.cpp and appgitlab.cpp show it)
- `formal.cpp, formal.hpp`: Formal runs (SymbiYosys's .sby files)
- `forward.cpp, forward.hpp`: A TCP port on another machine reached as one on this machine, as ssh -L reaches one, but over blit's own connection to that machine
- `forwardspec.cpp, forwardspec.hpp`: What a forward's ports are, read (forward.cpp makes the forwards, appforward.cpp offers them)
- `fpgapareto.cpp, fpgapareto.hpp`: A sweep of FPGA builds as trade-offs (the research notes' A12)
- `fpgaresults.cpp, fpgaresults.hpp`: What an FPGA build came to (native-fpga.md 6.2)
- `frame.hpp`: What a frame shows, as the painters fill it in
- `fsimage.cpp, fsimage.hpp`: Filesystem images for a board's flash (appfsimage.cpp)
- `fsm.cpp, fsm.hpp`: A state machine yosys found in a module (its fsm_detect and fsm_extract passes: an $fsm cell in the netlist, netlist.hpp), read back
- `fwlibs.cpp, fwlibs.hpp`: Firmware libraries and components (appfwlibs.cpp's "Add a library to the project…")
- `gantt.cpp`: Gantt charts and timelines, laid out along time (a Gantt chart's tasks as bars against a date axis) or along a row of periods (a timeline's, each with its ev...
- `ghactions.cpp, ghactions.hpp`: GitHub Actions workflows written here
- `git.cpp, git.hpp`: Git, by running the `git` program.
- `githunk.hpp`: A file's changes against git, as each document keeps them for its gutter (Doc::hunks)
- `gitpanel.cpp, gitpanel.hpp`: The side panel's Git tab (gitpanel.cpp; git.hpp runs git)
- `gpukit.cpp, gpukit.hpp`: What the GPU's smaller tools work out, without drawing anything (appgpukit.cpp draws them; tests/isa_test.cpp checks them)
- `gpusample.cpp, gpusample.hpp`: The GPU's figures as amd-smi gives them (`amd-smi metric --json`, and `amd-smi process --json`; 27.x's shapes: {"gpu_data": [...]} once, a banner then an arr...
- `gpuwaves.cpp, gpuwaves.hpp`: The GPU's waves as rocgdb lists them (`info threads`), for the Waves view (debugger.cpp)
- `hdlblocks.cpp, hdlblocks.hpp`: An interface-level block diagram of a module (the research notes' A4, after Fuhrmann and von Hanxleden, and ELK's port-constrained layouts)
- `hdlexpr.cpp, hdlexpr.hpp`: A Verilog-style expression of numbers and names, read once and worked out as often as asked, each name's value given by the caller
- `hdlindex.cpp, hdlindex.hpp`: A Verilog/SystemVerilog design's hierarchy, from its sources' text
- `hdllint.cpp, hdllint.hpp`: What an HDL's lint said, read as the Problems tab lists it (apphdlcheck.cpp runs the lint)
- `hdlnet.cpp, hdlnet.hpp`: A signal's drivers and loads through the elaborated design
- `hdlpkg.cpp, hdlpkg.hpp`: HDL package managers' files
- `hdlyosys.cpp, hdlyosys.hpp`: How yosys reads a design's sources, for the schematic, the state machines and the drivers and loads through the design
- `heaptrace.cpp, heaptrace.hpp`: ESP-IDF's heap tracing, read (appheaptrace.cpp)
- `hexdiff.cpp, hexdiff.hpp`: Two files' bytes compared (milestone 24's hex diff)
- `hipify.cpp, hipify.hpp`: HIPIFY's statistics: what `hipify-clang --print-stats` prints after it ports CUDA to HIP ("[HIPIFY] info: file 'x.cu' statistics:", its counts, then its refe...
- `hls.cpp, hls.hpp`: Vitis HLS (C/C++ to RTL)
- `holders.cpp, holders.hpp`: Who holds a device or a port (the Machine tab's "who holds it")
- `htmldoc.cpp, htmldoc.hpp`: The HTML reader: a documentation page's HTML (cppreference's, Sphinx's, Doxygen's, a man page's on man7.org, a notebook's text/html) parsed with lexbor (thir...
- `hungstacks.cpp, hungstacks.hpp`: A paused program's threads, grouped as Visual Studio's Parallel Stacks does (the threads that share the outer part of their stacks in one box, which splits w...
- `ila.cpp, ila.hpp`: An ILA (Vivado's Integrated Logic Analyzer) as the ILA tab shows it
- `imagetabs.cpp, imagetabs.hpp`: The image tabs: each a picture in a tab of its own (imagetabs.cpp), its picture the store's (picturestore.hpp).
- `inspect.cpp, inspect.hpp`: The inspector (milestone 9)
- `install.cpp, install.hpp`: Installing what a feature needs, on the machine it runs on.
- `instance.cpp, instance.hpp`: One blit takes the files
- `irqshare.cpp, irqshare.hpp`: Which interrupts and tasks share which globals (the research notes' A7, after SDRacer, Wang et al., 2023)
- `isa.cpp, isa.hpp`: A GPU kernel's instructions (AMDGPU's ISA) beside its HIP source
- `kernel.cpp, kernel.hpp`: A notebook's kernel: blit's own small Python helper (its text is in kernel.cpp, written to blit's cache folder when it is needed) run with the project's Pyth...
- `kerneltable.cpp, kerneltable.hpp`: A DataFrame in a notebook's kernel, as a table (the DataFrame grid)
- `keymods.hpp`: The keyboard's modifiers as blit uses them on each platform.
- `keyshow.cpp, keyshow.hpp`: The keys shown while presenting
- `kicad.cpp, kicad.hpp`: KiCad schematics (.kicad_sch, KiCad 6 and later: S-expressions)
- `layouthistory.cpp, layouthistory.hpp`: Layout undo and redo
- `lfs.cpp, lfs.hpp`: Git LFS: a pointer file (what a checkout leaves for a file LFS keeps when it was not fetched: "version https://git-lfs.github.com/spec/v1", its oid and size)...
- `libfuzz.cpp, libfuzz.hpp`: A project's own fuzz targets (libFuzzer's LLVMFuzzerTestOneInput, run by libFuzzer or by AFL++'s afl-fuzz)
- `libraries.cpp, libraries.hpp`: The libraries a new project can be made with, and where they are looked up
- `linktab.cpp, linktab.hpp`: A board's stream as a tab (the embedded design's E6)
- `lintwaive.cpp, lintwaive.hpp`: A Verilator warning waived
- `livewatch.cpp, livewatch.hpp`: Live watch (milestone 18, the embedded design's E14)
- `loginpath.cpp, loginpath.hpp`: The PATH a login shell would have, for a blit started from the Finder, the Dock or a desktop file.
- `logread.cpp, logread.hpp`: A log read (applog.cpp shows it)
- `look.cpp, look.hpp`: How every box looks, in one place
- `loopback.cpp, loopback.hpp`: The loopback socket module (evaluation 6.9 item 5; the embedded design's F1)
- `luaapi.cpp, luaapi.hpp`: The functions scripts call, as the files of blit's Lua API share them (src/editor/luaapi*.cpp)
- `luaapi_build.cpp`: blit.build, blit.tests and blit.project
- `luaapi_debug.cpp`: blit.debug: views of a debug session a plugin adds.
- `luaapi_embedded.cpp`: blit.serial and blit.vivado
- `luaapi_fs.cpp`: blit.fs and blit.secret
- `luaapi_git.cpp`: blit.git: the repository's status and branches, as a script reads them.
- `luaapi_layout.cpp`: blit.layout, blit.pane, blit.doc, blit.tree, blit.theme, blit.workspace, blit.perspective and blit.profile
- `luaapi_lsp.cpp`: blit.lsp, blit.diagnostics, blit.quickfix, blit.complete and blit.hover
- `luaapi_panel.cpp`: blit.panel, blit.toolbar, blit.status and blit.menu
- `luaapi_plugin.cpp`: blit.plugin: the plugins, loaded, reloaded and unloaded at run time.
- `luaapi_share.cpp`: blit.share: sharing the editor with others, as a script starts, joins and follows it.
- `luavalues.hpp`: Lua's headers, and small helpers over its stack shared by the scripting's code (src/app/applua.cpp runs the scripts, src/editor/luaapi*.cpp is what they can...
- `markdown.cpp, markdown.hpp`: Markdown, drawn as cells
- `matfile.cpp, matfile.hpp`: MATLAB's MAT-files (.mat) read for the table view (milestone 25)
- `matlabdap.cpp`: blit --matlab-dap: MATLAB's debugger as a debug adapter (the Debug Adapter Protocol, on its standard input and output), for the Debug tab.
- `matlabsession.cpp, matlabsession.hpp`: What a MATLAB kept at its prompt says back (appmatlab.cpp's session, and the debug adapter's own MATLAB, matlabdap.cpp)
- `mcuboot.cpp, mcuboot.hpp`: MCUboot's images and slots (appmcuboot.cpp)
- `memchart.cpp, memchart.hpp`: rocprof-compute's memory chart (report block 3), drawn from its layout
- `mindmap.cpp`: Mindmaps, laid out as a balanced tree from the root, for the Markdown preview's pictures (diagram.hpp).
- `misra.cpp, misra.hpp`: MISRA C checked with cppcheck's misra addon
- `mltbx.cpp, mltbx.hpp`: A MATLAB toolbox packaged (an .mltbx, by MATLAB's own matlab.addons.toolbox.packageToolbox) and what a function needs (the Dependency Analyzer's files and pr...
- `mlx.cpp, mlx.hpp`: MATLAB's live scripts (.mlx), shown read-only as a script
- `mutation.cpp, mutation.hpp`: Mutation testing: the code changed on purpose, one small change at a time, the tests run on each, and the changes no test noticed (the survivors) shown where...
- `nbview.cpp, nbview.hpp`: A notebook drawn as Jupyter shows one, in the rows the Markdown preview draws (markdown.hpp)
- `netlist.cpp, netlist.hpp`: A yosys netlist (`write_json -compat-int`), as the schematic draws it
- `ninjaprogress.cpp, ninjaprogress.hpp`: How far a build has got, read from its output
- `notebook.cpp, notebook.hpp`: A Jupyter notebook (.ipynb) as a script to edit, and back
- `notify.cpp, notify.hpp`: A notification of the system's own, for what ends while blit is behind another window (a task, for now).
- `omniprobe.cpp, omniprobe.hpp`: Omniprobe's memory analysis (AMD Research's omniprobe, -a MemoryAnalysis -t json)
- `packs.cpp, packs.hpp`: CMSIS-Pack (milestone 12)
- `patchfiles.cpp, patchfiles.hpp`: The files a patch changes, read from its text (a unified diff, git's or diff -u's)
- `pathmap.cpp, pathmap.hpp`: Paths printed somewhere else mapped to the project's files
- `pdftabs.cpp, pdftabs.hpp`: The PDF tabs: each a PDF document in a tab of its own (pdftabs.cpp says how it is read, drawn, found in and chosen from).
- `perfhud.cpp, perfhud.hpp`: What the performance HUD shows (appperfhud.cpp draws it), and the last commands, which a crash report of blit's own carries (crash.cpp).
- `pgo.cpp, pgo.hpp`: Profile-guided optimization and BOLT for a CMake project's program
- `picturestore.cpp, picturestore.hpp`: The pictures: image files read on threads of their own (picture.h: the system's reader) and put on the GPU, for an image file's tab, the Markdown preview and...
- `pie.cpp`: Pie charts (pie): a disc cut into wedges, each a slice's share of the whole, its percentage on it where it fits
- `pins.cpp, pins.hpp`: An FPGA design's pins (native-fpga.md 10)
- `plotfiles.cpp, plotfiles.hpp`: A live figure's files read (blit_mpl and blit_session write them beside its picture; appplots.cpp draws and brushes it)
- `probes.cpp, probes.hpp`: What a USB device is, to someone who works on boards
- `profnames.cpp, profnames.hpp`: A profile's function names as the profiler shows them (appprofile.cpp)
- `profread.cpp, profread.hpp`: Profiles made elsewhere, read into blit's (profile.hpp), so that the Profile tab's flame graph, bottom-up, callers and callees, timeline and Compare work on...
- `project.cpp, project.hpp`: New projects: a kind (a CMake project, a Python package ...), the choices it offers (the language standard, what is built, the libraries it uses, tests, pres...
- `projenv.cpp, projenv.hpp`: A project's environment
- `provlog.cpp, provlog.hpp`: The provenance log (appprov.cpp keeps it, the runs table of the project's state.db, blitstate.hpp)
- `pyasync.cpp, pyasync.hpp`: A running Python program's asyncio tasks, as Python 3.14's `python -m asyncio pstree PID` prints them (read from the process without running anything in it)
- `pydeps.cpp, pydeps.hpp`: What a Python project depends on, read from its files (apppytools.cpp shows it)
- `pyimportgraph.cpp, pyimportgraph.hpp`: A Python project's import graph (pydeps' picture, import-linter's contracts)
- `pyimports.cpp, pyimports.hpp`: A Python module renamed (or moved)
- `pyvalue.hpp`: Python that writes a value as a table's CSV, for blit's own questions of a Python that is not its notebook kernel
- `rapl.cpp, rapl.hpp`: CPU energy (RAPL): a program run a few times under `perf stat -a` with the power PMU's energy counters (energy-pkg, -cores, -ram, -gpu, -psys: whichever this...
- `raster.cpp, raster.hpp`: A small anti-aliased rasterizer
- `redact.cpp, redact.hpp`: Secrets hidden on screen
- `refslot.cpp, refslot.hpp`: The reference slot's list (appreference.cpp)
- `regextest.cpp, regextest.hpp`: A regular expression tried against text with Python's own `re` (what the program will run, not an imitation)
- `remotefiles.cpp, remotefiles.hpp`: Files on other machines, read, written and listed off the main thread (remotefiles.cpp; remote.hpp has the connections)
- `remotetable.cpp, remotetable.hpp`: A CSV or TSV file on another machine too large to fetch (more than 64 MB), read as a table by blit's agent there (kTable, protocol.hpp)
- `render.cpp, render.hpp`: The renderer: draws a frame (frame.hpp) as cells and a few draws.
- `report.cpp, report.hpp`: An FPGA tool's report read as what it is
- `rtlfuzz.cpp, rtlfuzz.hpp`: Coverage-guided fuzzing of RTL (RFUZZ, Laeufer et al., ICCAD 2018), with Verilator
- `rtt.cpp, rtt.hpp`: A board's RTT channels, semihosting output and defmt logs (the embedded design's E6)
- `schematic.cpp, schematic.hpp`: A module of a yosys netlist (netlist.hpp) as a schematic
- `scpi.cpp, scpi.hpp`: Bench instruments over SCPI (appscpi.cpp)
- `scripthooks.hpp`: The scripting state as the rest of App sees it
- `scriptitems.hpp`: What a script adds to the window and is told (scriptaccess.hpp, scripthooks.hpp)
- `secboot.cpp, secboot.hpp`: ESP32 secure boot and flash encryption, checked (appsecboot.cpp)
- `secret.cpp, secret.hpp`: Secrets kept by the system rather than in blit's own files
- `secretscan.cpp, secretscan.hpp`: Keys and tokens about to be committed
- `selpipe.cpp, selpipe.hpp`: What "Pipe the selection to…" reads from the text selected (apppipe.cpp)
- `seqtrace.cpp, seqtrace.hpp`: Traces as sequence diagrams
- `sequence.cpp`: Sequence diagrams (sequenceDiagram), laid out as Mermaid lays them out
- `serialtab.cpp, serialtab.hpp`: A serial monitor's tab
- `share.cpp, share.hpp`: Two blits editing the same files (appshare.cpp is the app's side)
- `shellint.cpp, shellint.hpp`: Shell integration: what a terminal tab's login shell is started with so that it marks its prompts, what is typed, each command's output and how it ended (OSC...
- `simprof.cpp, simprof.hpp`: Where a Verilator simulation's time goes
- `simrun.cpp, simrun.hpp`: Simulation runs (native-fpga.md 7)
- `slurm.cpp, slurm.hpp`: Batch jobs: a scheduler's four calls (submit a script, list the jobs, cancel one, where its output goes), so that another scheduler (Flux) is one more class.
- `slx.cpp, slx.hpp`: A Simulink model (.slx) read without Simulink
- `snippet.cpp, snippet.hpp`: Snippets, as language servers write them (and as one's own are written in Lua)
- `spell.cpp, spell.hpp`: Spelling, in English
- `sphinxinv.cpp, sphinxinv.hpp`: A Sphinx inventory read (objects.inv: appdocs.cpp fetches it and opens the page a Python name is on).
- `spice.cpp, spice.hpp`: SPICE: a netlist run by ngspice in batch (its raw file written as text, SPICE_ASCIIRAWFILE=1), the raw file's plots read (each analysis: its variables and po...
- `splittree.cpp, splittree.hpp`: How a window is split, and how much room each split gets
- `sql.cpp, sql.hpp`: SQLite, linked in (third_party/sqlite, compiled as C)
- `streamtab.cpp, streamtab.hpp`: What a monitor tab keeps and draws of a stream of bytes from a device
- `svconfig.cpp, svconfig.hpp`: A SystemVerilog project's simulation configurations (.blit/sim.json)
- `svcov.cpp, svcov.hpp`: Functional coverage (covergroups, their coverpoints, crosses and bins) as the simulators report it, read (appsv.cpp shows it after the sources' coverpoints a...
- `svd.cpp, svd.hpp`: A chip's peripherals from its CMSIS-SVD file
- `svlog.cpp, svlog.hpp`: A simulation's log read (appsv.cpp shows it)
- `svreg.cpp, svreg.hpp`: Register maps (appsv.cpp shows them as a table)
- `svregress.cpp, svregress.hpp`: Regressions (appsv.cpp runs them)
- `svuvm.cpp, svuvm.hpp`: What a SystemVerilog testbench's sources say of UVM and of randomization, read from their text (no elaboration; appsv.cpp shows it)
- `svxtrace.cpp, svxtrace.hpp`: Where an X came from (appsv.cpp asks it from a wave tab)
- `symbolfilter.cpp, symbolfilter.hpp`: The outline filtered by kind and by visibility
- `syntaxdiff.cpp, syntaxdiff.hpp`: A diff by syntax (after GumTree: Falleri et al., ASE 2014)
- `systrace.cpp, systrace.hpp`: System calls on a timeline (G7)
- `sysview.cpp, sysview.hpp`: SEGGER SystemView's recordings
- `tabbar.hpp`: A pane's tab bar and line numbers, as the cells they are drawn from.
- `tabletabs.cpp, tabletabs.hpp`: The table tabs: a CSV or TSV file as a table in a tab of its own (table.hpp has the rows and what is done with them; tabletabs.cpp how they are read on a wor...
- `tclsession.cpp, tclsession.hpp`: A Tcl engine session (native-fpga.md 8.1)
- `termtabs.cpp, termtabs.hpp`: The terminal tabs: each a program under a pseudo-terminal (or on another machine through blit's agent, or a serial port's device, or a board's stream), its s...
- `testpick.cpp, testpick.hpp`: The tests a change touches (pytest-testmon's idea, by the files that depend on each other rather than by the lines a run executed)
- `tests.cpp, tests.hpp`: A project's tests, as its runners list them, and what a run of them reported
- `tex.cpp, tex.hpp`: LaTeX and Typst documents (apptex.cpp)
- `texdata.cpp, texdata.hpp`: Pictures as data (milestone 9)
- `textbox.hpp`: Text as cells: what popups and the side panel are made of.
- `textscan.cpp, textscan.hpp`: What a file's text is like as it opens, found in one pass over its bytes (fed in pieces, as a piece tree gives them)
- `texttransform.cpp, texttransform.hpp`: Text made into other text
- `tfevents.cpp, tfevents.hpp`: TensorBoard's logs read without TensorFlow
- `timebus.cpp, timebus.hpp`: The time-axis bus (G1)
- `timingpaths.cpp, timingpaths.hpp`: An FPGA design's worst timing paths (native-fpga.md 6.3), read from what the tools write
- `todos.cpp, todos.hpp`: The project's TODO, FIXME, XXX, HACK and BUG comments, from `git grep` (or grep -r) output ("path:line:text")
- `tokens.cpp, tokens.hpp`: The tokens of the services blit's tools sign in to (GitHub's for gh, GitLab's for glab, Wokwi's for wokwi-cli), kept in the system's keychain (secret.hpp) un...
- `toolchains.cpp, toolchains.hpp`: The toolchains this machine has, as blit --doctor and "Show the toolchains and PATH" (appdoctor.cpp) report them
- `topdown.cpp, topdown.hpp`: Where a program's pipeline slots went, from `perf stat -j -M ...`
- `tracecsv.cpp`: rocprofv3's CSV output (--output-format csv) as a trace
- `traceindex.cpp, traceindex.hpp`: A trace as the Trace tab shows it (docs/research/blit/native-gpu.md 2.2)
- `traceperfetto.cpp`: A Perfetto trace into a TraceIndex (tracereaders.hpp)
- `tracereaders.cpp, tracereaders.hpp`: Readers into a TraceIndex (traceindex.hpp)
- `tracerocpd.cpp`: rocpd into a TraceIndex (tracereaders.hpp)
- `traceview.cpp, traceview.hpp`: The Trace tab's view of a trace (docs/research/blit/native-gpu.md 4.2)
- `tree.cpp, tree.hpp`: The file tree shown in the side panel
- `triton.cpp, triton.hpp`: Triton's compiled kernels, as its cache keeps them ($TRITON_CACHE_DIR, else ~/.triton/cache)
- `trust.cpp, trust.hpp`: Folders trusted to run their own files
- `trustzone.cpp, trustzone.hpp`: Armv8-M TrustZone's two images (STM32L5, U5, H5; RP2350's Arm cores), checked against each other
- `uipaint.cpp, uipaint.hpp`: The chrome's own painter
- `ulp.cpp, ulp.hpp`: An ESP-IDF project's ULP programs (the ESP32's FSM coprocessor, the S2's and S3's ULP RISC-V, the C6's, C5's and P4's LP core), as its build left them
- `usbdesc.cpp, usbdesc.hpp`: A USB device's descriptors (appusbdesc.cpp)
- `usekind.cpp, usekind.hpp`: What a use of a name does with it, read from its line (writes it, calls it, reads it, only declares it), and the next use of a kind from a place.
- `valgrind.cpp, valgrind.hpp`: Valgrind's report read (apppytools.cpp runs it, the Problems tab lists it)
- `variants.cpp, variants.hpp`: Code variants for experiments (Variolite: Kery, Horvath and Myers, CHI 2017)
- `vhdlindex.cpp`: A VHDL design's entities, architectures and packages read into the same index as Verilog's modules (hdlindex.hpp)
- `vivadomsgs.cpp, vivadomsgs.hpp`: Vivado's messages explained (a table of the common ones, by their IDs: [Synth 8-327], [DRC NSTD-1], [Place 30-574], [Timing 38-282]) and a project's rules fo...
- `vivadoproj.cpp, vivadoproj.hpp`: A Vivado project read (appfpgagen.cpp imports it)
- `vscode.cpp, vscode.hpp`: Another editor's project files, as STM32CubeIDE's VS Code extension, ESP-IDF's and PlatformIO's write them
- `vulnscan.cpp, vulnscan.hpp`: Known-vulnerable packages
- `wake.cpp, wake.hpp`: What wakes the main loop from another thread
- `watch.cpp, watch.hpp`: Folders watched for what changes in them on disk (another program, git, a build)
- `wavecapture.cpp, wavecapture.hpp`: Logic analysers' captures opened as waves
- `wavecompare.cpp, wavecompare.hpp`: Two runs of a design compared (the wave tab's "keep this run to compare")
- `wavedecode.cpp, wavedecode.hpp`: Protocol decoders: a dump's signals read as the transactions they carry, each decoded into a row of its own (a string lane: a box a byte, a beat, a transfer,...
- `wavedrom.cpp`: WaveDrom timing diagrams (a ```wavedrom fence, or a diagram source that is WaveJSON: an object with a "signal" list), drawn as the other diagrams are.
- `waveflow.cpp, waveflow.hpp`: Questions asked of a dump's cycles (wavetabs.cpp asks them, appsv.cpp shows the answers)
- `wavetabs.cpp, wavetabs.hpp`: The wave tabs: each a dump's waves in a tab of its own (wavetabs.cpp says how they are read, painted and kept).
- `wavetile.cpp, wavetile.hpp`: The wave tab's lanes as pictures (wavetabs.cpp places them as PictureDraws)
- `waveview.cpp, waveview.hpp`: What the wave tab lists and how (wavetabs.cpp)
- `wavevirtual.cpp, wavevirtual.hpp`: Virtual signals (WAL's, Klemmer and Große, ASP-DAC 2024)
- `wokwi.cpp, wokwi.hpp`: Wokwi's simulator through wokwi-cli (its "CLI usage" page)
- `workset.cpp, workset.hpp`: A working set per branch (after Mylyn's task context: Kersten and Murphy, FSE 2006)
- `wrap.cpp, wrap.hpp`: Soft wrap: a view's map between its rows and the document's lines when lines longer than the view's width go on in the rows under them, broken after the last...
- `xmltree.cpp, xmltree.hpp`: A small XML tree: elements, their text and attributes, as an SVD file and a CMSIS-Pack's index and description need (svd.cpp, packs.cpp).

## src/app

the editor (blit): App and its features (app*.cpp, one file per feature), and main.cpp.

- `app.cpp, app.hpp`: The application: window, input, scrolling, and the frame loop.
- `appactions.cpp, appactions.hpp`: "Board actions…": what the board can have done to it without a debug session, and its option bytes or eFuses as a table (appactions.cpp)
- `apparch.cpp, apparch.hpp`: "Show the files that change together", "Show the dependency structure matrix" and "Check the architecture against its sketch" (apparch.cpp)
- `apparchive.cpp, apparchive.hpp`: "Extract the archive chosen in Files to…" (apparchive.cpp)
- `apparraycmp.cpp, apparraycmp.hpp`: "Compare two arrays…" (apparraycmp.cpp)
- `appasm.cpp, appasm.hpp`: "Compile to assembly", the ISA tabs and the GPU kit (appasm.cpp, appisa.cpp, appgpukit.cpp)
- `appbench.cpp`: Benchmarks and screenshots that run inside the real app, on the real GPU path.
- `appbenchres.cpp`: Benchmark results in the table view (benchres.hpp)
- `appbigfile.cpp`: A file's text as it opens (textscan.hpp finds it)
- `appbitfields.cpp, appbitfields.hpp`: "Show the bit fields of the number at the cursor" (appbitfields.cpp)
- `appble.cpp, appble.hpp`: "Scan for BLE devices…" (appble.cpp)
- `appblitcrash.cpp, appblitcrash.hpp`: (appblitcrash.cpp): a feature of its own, through the parts of AppCore it takes.
- `appblocks.cpp`: "Show the block diagram" (hdlblocks.hpp)
- `appbuild.cpp`: Building in the app (builds.hpp has the build's state and logic)
- `appcallorder.cpp, appcallorder.hpp`: "Git: Review the changes in call order…" and "Git
- `appcan.cpp, appcan.hpp`: "Watch the CAN bus…", "Open a CAN log…" and "Send a CAN frame…" (appcan.cpp)
- `appcapture.cpp, appcapture.hpp`: "Capture a frame" under a Metal capture preset, and the Capture tab (appcapture.cpp)
- `appchrome.cpp`: The studio frame's sizes and colours, which the rest of the window lays itself out by (the toolbar's height, the strips' widths, the side panel's header, a p...
- `appci.cpp, appci.hpp`: CI runs through gh, with their jobs, logs and artefacts, run again or cancelled (appci.cpp)
- `appclang.cpp, appclang.hpp`: C and C++ with the file's own compile command (appclang.cpp)
- `appclip.cpp`: The clipboard: its history, Linux's PRIMARY selection, and the hand-off at quit
- `appcmake.cpp, appcmake.hpp`: CMake (appcmake.cpp)
- `appcmduse.cpp`: Commands run, looked back on
- `appcommands.cpp, appcommands.hpp`: The command list (every command and its keys) and how each area adds its own commands to it
- `appcommands_code.cpp`: The code's commands: the language servers', C and C++'s (clang, CMake, the compilers' assembly) and the architecture's.
- `appcommands_debug.cpp`: The debugger's commands
- `appcommands_docs.cpp`: The commands of the documentation (man pages, docsets, a PDF; a file's preview: apppreview.cpp) and of the data shown as such (a table, a tree, a log, a pict...
- `appcommands_embedded.cpp`: The boards' commands
- `appcommands_git.cpp`: Git's commands, and its forges' (pull requests, issues, CI)
- `appcommands_gpu.cpp`: The GPU's commands: its code (ISA, hipify), its architectures and ROCm, its dumps, frame capture and parameter sweeps.
- `appcommands_hdl.cpp`: The HDL's and the FPGA's commands
- `appcommands_matlab.cpp`: MATLAB's and Simulink's commands.
- `appcommands_python.cpp`: Python's commands, and a notebook's or a "# %%" file's cells'.
- `appcommands_remote.cpp`: The commands of other machines
- `appcommands_tests.cpp`: The tests' and the profiler's commands, and their side panel tabs.
- `appcompare.cpp, appcompare.hpp`: "Compare two folders…" and git difftool -d's two folders
- `appconfigsync.cpp, appconfigsync.hpp`: Whether blit's configuration is committed and pushed, in the status bar (appconfigsync.cpp; git.config_status)
- `appcontainer.cpp, appcontainer.hpp`: "Open in the dev container" and "Rebuild the dev container" (appcontainer.cpp)
- `appcontainers.cpp, appcontainers.hpp`: "Show the containers" (appcontainers.cpp)
- `appcore.cpp, appcore.hpp`: AppCore: the part of the App a feature talks to, made of interfaces, each in a header of its own and each of one domain
- `appcoz.cpp, appcoz.hpp`: "Profile with Coz: which lines would speed the program up (causal profiling)…" and "Open a Coz profile…" (appcoz.cpp)
- `appcpp.cpp, appcpp.hpp`: C and C++ depth (appcpp.cpp)
- `appcrash.cpp, appcrash.hpp`: What crash dumps in a task's or a run's output are decoded with (appcrash.cpp, over crashscan.hpp)
- `appcxxmodules.cpp, appcxxmodules.hpp`: "Show the C++ module graph" and "Go to the imported module" (appcxxmodules.cpp)
- `appcxxtools.cpp, appcxxtools.hpp`: C and C++ projects' tools around the build (appcxxtools.cpp)
- `appcython.cpp, appcython.hpp`: "Annotate the Cython file (cython -a)" (appcython.cpp)
- `appdebug.cpp, appdebug.hpp`: Debugging in the window (appdebug.cpp, appdebugview.cpp; debugger.hpp has the debugger's own state and logic)
- `appdebugview.cpp`: A debugged program's value in a view of its own
- `appdesktop.cpp, appdesktop.hpp`: Living on a desktop (appdesktopfeature.cpp)
- `appdesktopfeature.cpp`: Living on a desktop (appdesktop.hpp)
- `appdevdocs.cpp, appdevdocs.hpp`: "Download a DevDocs set…" (appdevdocs.cpp)
- `appdiag.cpp, appdiag.hpp`: What blit says about itself (appdiag.cpp)
- `appdiagramview.cpp, appdiagramview.hpp`: The diagram tabs (appdiagramview.cpp)
- `appdired.cpp, appdired.hpp`: "Edit the folder as text" (appdired.cpp, over dired.hpp)
- `appdiskuse.cpp, appdiskuse.hpp`: "Show the disk use" (appdiskuse.cpp)
- `appdoccomment.cpp, appdoccomment.hpp`: "Document the function (Doxygen, docstring or help block)" (appdoccomment.cpp)
- `appdocs.cpp, appdocs.hpp`: The Docs tab (appdocs.cpp)
- `appdocsets.cpp, appdocsets.hpp`: Dash docsets and Zeal's, searched and opened in the Docs tab
- `appdoctor.cpp, appdoctor.hpp`: "Show the toolchains and PATH" (appdoctor.cpp)
- `appdrawer.cpp`: The drawer: a tool (the terminal, Problems, Runs, any of the side panel's tabs that a split's tab can show) called up in a box over the text, and sent away a...
- `appdrive.cpp`: The tests' driver (Debug builds only)
- `appedit.cpp`: Editing comforts: lines moved up and down and copied, brackets and quotes closed as they are typed, and more carets than one.
- `appeditorconfig.cpp, appeditorconfig.hpp`: What .editorconfig files say of a file, read and kept to as it is saved (appeditorconfig.cpp)
- `appemb.cpp, appemb.hpp`: Embedded tools around a board (appemb.cpp, embcheck.hpp)
- `appencoding.cpp, appencoding.hpp`: The encoding a file is in
- `appesp.cpp, appesp.hpp`: ESP-IDF's partition table and NVS (appesp.cpp), filesystem images built, flashed, unpacked and listed (appfsimage.cpp), and secure boot and flash encryption...
- `appexits.cpp, appexits.hpp`: The exits of the function at the cursor lit (appexits.cpp)
- `appfiletx.cpp`: Changes to many files at once, as transactions (FilesUndo, filetx.hpp)
- `appfind.cpp, appfind.hpp`: Finding in the file in front and Search in files (appfindfile.cpp)
- `appfindfile.cpp`: Finding in the file in front (the box's kFindFile: its matches chosen, counted and lit, a terminal's lines searched in place of a file's text) and replacing...
- `appfirmware.cpp, appfirmware.hpp`: ESP-IDF's and PlatformIO's tasks that are blit's own (appfirmware.cpp)
- `appflash.cpp, appflash.hpp`: Flashing the board, and programming an FPGA (appflash.cpp, flash.hpp)
- `appfocus.cpp`: Distraction-free and presentation modes
- `appforward.cpp, appforward.hpp`: Ports forwarded from the project's machine (appforward.cpp)
- `appfpgagen.cpp, appfpgagen.hpp`: "Import a Vivado project (.xpr)…", "Make a clock (MMCM)…" and "Regenerate the IP (.xci)" (appfpgagen.cpp)
- `appfpgamsg.cpp, appfpgamsg.hpp`: "Explain this FPGA message", messages hidden by rule and lint waived (appfpgamsg.cpp, applintwaive.cpp)
- `appfpgaresults.cpp, appfpgaresults.hpp`: An FPGA build's results (appfpgaresults.cpp)
- `appfsimage.cpp`: Filesystem images (fsimage.hpp).
- `appfuzz.cpp, appfuzz.hpp`: "Fuzz the design with coverage (Verilator)…" (appfuzz.cpp)
- `appfwimage.cpp, appfwimage.hpp`: Firmware images: opened, compared, read back from the board, disassembled
- `appfwlibs.cpp, appfwlibs.hpp`: "Add a library to the project…" (appfwlibs.cpp)
- `appfx.cpp`: How things look and move
- `appghactions.cpp, appghactions.hpp`: "CI: Check the workflows (actionlint)" and "CI
- `appgit.cpp, appgit.hpp`: Git in the editor: the Git tab of the side panel (gitpanel.hpp draws it and runs its actions), the marks in the line numbers for lines changed since the last...
- `appgitlab.cpp, appgitlab.hpp`: GitLab through glab: its merge requests and pipelines, their jobs and logs, in tabs (appgitlab.cpp)
- `appgitmore.cpp, appgitmore.hpp`: More of git: the reflog, undoing the last thing git did, fixup commits and autosquash, patches out and in, a branch deleted, stashes, a rebase onto another b...
- `appgpu.cpp, appgpu.hpp`: "Open a GPU dump…", "Dump the GPU's waves" and "Show the GPU machine's report" (appgpu.cpp)
- `appgpukit.cpp`: The GPU's smaller tools (gpukit.hpp works them out)
- `apphdl.cpp, apphdl.hpp`: The HDL design (apphdl.cpp, apphdlwave.cpp, apphdlnet.cpp, appblocks.cpp, apphdlcheck.cpp, appschematic.cpp)
- `apphdlcheck.cpp`: A Verilog or SystemVerilog source checked as it is opened and saved, and its instances made and wired
- `apphdlnet.cpp`: gD, and "Show the drivers and loads of the signal at the cursor", through the elaborated design
- `apphdlpkg.cpp, apphdlpkg.hpp`: "Show the HDL cores (FuseSoC, Bender)", "Make a simulation configuration from a core…" and "Fetch the HDL dependencies (bender, fusesoc)" (apphdlpkg.cpp)
- `apphdlvhdl.cpp, apphdlvhdl.hpp`: "Run this testbench" for a VHDL testbench, an entity with no ports (apphdlvhdl.cpp)
- `apphdlwave.cpp`: The HDL path map between a design's sources and its waves (hdlindex.hpp maps a dump's names to the places that declare them)
- `appheadless.cpp`: blit with no window (blit --headless, --lua, --lua-test)
- `appheaptrace.cpp`: "Show the heap trace (ESP-IDF)" (heaptrace.hpp)
- `apphex.cpp`: The hex editor: "Open the file as hex" shows a file's bytes in a tab of their own, sixteen to a row (offset, the bytes in hex, the same as text), and the byt...
- `apphexdiff.cpp, apphexdiff.hpp`: Two files compared byte by byte (or as notebooks, PDFs, lines) in a tab of their own (apphexdiff.cpp)
- `apphistory.cpp, apphistory.hpp`: Local history (apphistory.cpp, over history.hpp)
- `apphls.cpp, apphls.hpp`: "Run the HLS C simulation", "Run HLS synthesis" and "Run the HLS C/RTL co-simulation" (apphls.cpp)
- `appila.cpp, appila.hpp`: "Show the ILA" and "Show the VIO probes" (appila.cpp)
- `appimage.cpp, appimage.hpp`: Pictures (appimage.cpp)
- `appinstall.cpp, appinstall.hpp`: Installing what a feature found missing, on the machine it was missing from (install.hpp)
- `appinstance.cpp, appinstance.hpp`: One blit takes the files (appinstance.cpp, over instance.hpp)
- `appioc.cpp, appioc.hpp`: A CubeMX project (.ioc) shown as its pins and clocks, its package drawn, and CubeMX's code generated (appioc.cpp)
- `appirqshare.cpp, appirqshare.hpp`: "Show which interrupts and tasks share which globals" (appirqshare.cpp)
- `appisa.cpp`: The ISA tab's own (isa.hpp)
- `appissues.cpp, appissues.hpp`: The repository's GitHub issues, listed, opened, commented on, closed and opened again through gh (appissues.cpp)
- `appjson.cpp, appjson.hpp`: JSON as a tree: "Show as a tree" opens a tab of a JSON file's tree, to fold, filter, copy from and see as a table (appjson.cpp)
- `appkconfig.cpp, appkconfig.hpp`: "Configure the project (Kconfig)" (appkconfig.cpp)
- `appkicad.cpp, appkicad.hpp`: "Show the schematic (KiCad)" and "Check the schematic against the CubeMX pins (KiCad)" (appkicad.cpp, over kicad.hpp)
- `applayout.cpp`: The arrangement of a window's splits as a whole
- `appleader.cpp, appleader.hpp`: The command menu (appleader.cpp)
- `applfs.cpp, applfs.hpp`: "Fetch the Git LFS file", "Fetch the Git LFS files" and "Lock the file (Git LFS)" (applfs.cpp)
- `applibfuzz.cpp, applibfuzz.hpp`: "Fuzz a target…" and "Debug a fuzzing crash…" (applibfuzz.cpp)
- `applibrary.cpp, applibrary.hpp`: The document library (applibrary.cpp, over doclib.hpp)
- `applintwaive.cpp`: "Waive the Verilator warning…" (lintwaive.hpp)
- `applog.cpp, applog.hpp`: The system log's tab
- `applsp.cpp, applsp.hpp`: The language servers' part of the editor (applsp.cpp)
- `applua.cpp, applua.hpp`: What App's scripting code shares (src/app/applua.cpp runs the scripts, src/editor/luaapi*.cpp is what they can call)
- `appmachine.cpp, appmachine.hpp`: The Machine tab: this machine's (or a host's) CPU, memory, swap, free space and busiest processes, and each GPU's, looked at once a second while it is on sho...
- `appmarkdown.cpp, appmarkdown.hpp`: The Markdown preview (appmarkdown.cpp, markdown.cpp, diagram.cpp)
- `appmatlab.cpp, appmatlab.hpp`: The MATLAB kept running, for runs and at its prompt for blit's own MATLAB features (matlab.hpp, matlabsession.hpp)
- `appmatlabui.cpp`: What blit shows of the MATLAB it keeps running (appmatlab.cpp), its workspace kept between them
- `appmca.cpp, appmca.hpp`: "Analyze the throughput of the selected instructions (llvm-mca)" (appmca.cpp)
- `appmcuboot.cpp`: MCUboot (mcuboot.hpp).
- `appmex.cpp, appmex.hpp`: "Debug the MEX file in MATLAB" (appmex.cpp)
- `appminimap.cpp`: The minimap: down the right of a split wide enough for it, the file's lines at a couple of pixels each, each character a pixel in its colour (its syntax colo...
- `appmisra.cpp, appmisra.hpp`: "Check the code against MISRA C (cppcheck)" (appmisra.cpp)
- `appmltbx.cpp, appmltbx.hpp`: "Package the MATLAB toolbox (.mltbx)", "Show what the MATLAB function needs (files and toolboxes)" and "Generate C from the MATLAB function (MATLAB Coder)…"...
- `appmutation.cpp, appmutation.hpp`: "Run mutation testing (mutmut, mull)" and "Show a mutation report" (appmutation.cpp, over mutation.hpp)
- `appnav.cpp`: Getting about the project
- `appnotebook.cpp, appnotebook.hpp`: Jupyter notebooks: an .ipynb opened as the script of its cells, saved back as the notebook, its outputs shown
- `appnumber.cpp, appnumber.hpp`: Numbers: a literal's value in every base, its base cycled, and the calculator (appnumber.cpp)
- `appomniprobe.cpp, appomniprobe.hpp`: "Check the GPU kernels' memory accesses (Omniprobe)…" and "Open an Omniprobe report of the GPU's memory accesses…" (appomniprobe.cpp)
- `apppacks.cpp, apppacks.hpp`: "Find the pack for this chip…" (apppacks.cpp)
- `apppanel.cpp, apppanel.hpp`: The side panel's tabs (the panel itself: apppanel.cpp), and how each area adds its own
- `apppdf.cpp, apppdf.hpp`: PDFs in tabs of their own (apppdf.cpp; pdftabs.hpp has what they show and are asked), and LaTeX and Typst built into them, with SyncTeX's places both ways (a...
- `apppeek.cpp`: Peek: the definition of what the cursor is on, in a box under its line that is a split of its own (its own tab, cursor and scroll, the text editable), floati...
- `appperfhud.cpp`: The performance HUD (perf.hud, "Performance HUD (on or off)", \ xh)
- `apppgo.cpp, apppgo.hpp`: (apppgo.cpp): a feature of its own, through the parts of AppCore it takes.
- `apppins.cpp, apppins.hpp`: "Go to the port's declaration in the RTL", "Show the pins" and "Read the part's pins from Vivado" (apppins.cpp)
- `apppio.cpp, apppio.hpp`: "Show the PIO state machines" (apppio.cpp)
- `apppipe.cpp`: "Pipe the selection to…"
- `appplots.cpp, appplots.hpp`: The Plots tab: what Python processes and MATLAB runs blit starts draw, a figure at a time, with data tips and brushing
- `appplugin.cpp`: What plugins add to the window, and plugins taken out and run again while blit runs.
- `appplugins.hpp`: What plugins add to the window, and plugins taken out and run again while blit runs (appplugin.cpp)
- `appppk2.cpp, appppk2.hpp`: "Record the board's current with a PPK2…", "Stop recording the PPK2" and "Show the energy per region (the PPK2's logic inputs)" (appppk2.cpp)
- `apppr.cpp, apppr.hpp`: Pull requests, through GitHub's own command, gh
- `apppreview.cpp`: A file's preview: beside it, in a split to its right, or in place of it, over the file in its own split and gone again with the same key or Esc.
- `appprobe.cpp, appprobe.hpp`: The debug probes plugged in, found on a thread, and the one a board is debugged with chosen (appprobe.cpp)
- `appprofile.cpp, appprofile.hpp`: "Record a profile", the Profile tab, profiles opened and compared, and traces (appprofile.cpp, apptrace.cpp)
- `appprofiles.cpp`: Theme and font profiles
- `appproj.cpp`: Projection boxes for Python (Lerner, CHI 2020; Babylonian programming's examples, Rauch et al. 2019)
- `appprojbox.hpp`: "Show the values beside the function (projection boxes)" (appproj.cpp)
- `appprojects.cpp, appprojects.hpp`: "Add a folder beside the project…", "Remove a folder added beside the project…" and "Open a folder in a new window…" (appprojects.cpp)
- `appprov.cpp`: Where a file came from (after noWorkflow: Murta et al., IPAW 2014)
- `apppyasync.cpp, apppyasync.hpp`: "Show a Python program's asyncio tasks…" (apppyasync.cpp)
- `apppyconsole.cpp, apppyconsole.hpp`: "Show the Python console's variables" (apppyconsole.cpp)
- `apppyimports.cpp, apppyimports.hpp`: "Show the Python import graph" and "Try a regular expression (Python's re)…" (apppyimports.cpp)
- `apppython.cpp, apppython.hpp`: The project's Python (apppython.cpp)
- `apppytools.cpp, apppytools.hpp`: The Python project's tools (its packages, its builds and wheels, a notebook's outputs kept out of commits), Valgrind's memcheck, and a commit its pre-commit...
- `appqemu.cpp, appqemu.hpp`: "Debug the firmware under QEMU…", "Record the firmware under QEMU" and "Replay a QEMU recording…" (appqemu.cpp)
- `appreference.cpp`: Tool tabs and the reference slot.
- `appremote.cpp, appremote.hpp`: Other machines (appremote.cpp, appremotemore.cpp; remote.hpp has the connections, remotefiles.hpp the threads that read, write and list files there)
- `appremotemore.cpp`: More for working on other machines (appremote.cpp has the files there, the connections followed, and the saves)
- `appreport.cpp, appreport.hpp`: The Report view: an FPGA tool's report read as its sections and tables, "Show the report's tables" (appreport.cpp)
- `appresults.cpp`: Results tabs: what Search in files found, the references, a call hierarchy or the problems, as a tab of the lines they are on, under a heading for each file,...
- `appright.cpp`: The right strip's tool windows, docked as the Inspector is (apptargets.cpp)
- `apprtos.cpp, apprtos.hpp`: "Show the RTOS's tasks and queues" (apprtos.cpp)
- `apprtt.cpp, apprtt.hpp`: A board's RTT channels, semihosting output and SWO trace as tabs (apprtt.cpp, rtt.hpp)
- `appruns.cpp, appruns.hpp`: The Recent Runs feed (appruns.cpp)
- `appschematic.cpp`: A Verilog, SystemVerilog or VHDL design's schematic in a tab of its own (schematic.hpp draws it, netlist.hpp reads yosys's netlist).
- `appscpi.cpp, appscpi.hpp`: "Connect to an instrument (SCPI)…" and "Send the lines to the instrument" (appscpi.cpp)
- `appscratch.cpp, appscratch.hpp`: Scratch buffers kept between sessions (appscratch.cpp)
- `appsecboot.cpp`: "Check secure boot and flash encryption (ESP-IDF)" (secboot.hpp)
- `appsecrets.cpp, appsecrets.hpp`: "Git: Scan the changes for secrets" (appsecrets.cpp)
- `appserial.cpp, appserial.hpp`: Serial monitors (appserial.cpp, serialtab.hpp)
- `appsession.cpp`: Sessions: what was open in each project folder, kept so that opening the folder again brings it back.
- `appsettings.cpp`: The settings screen: a tab of every setting, under the headings init.example.lua groups them by, each with its value, where it was set (init.lua's line, over...
- `appshape.cpp`: The shape of the text, from its syntax tree (the worker's SyntaxStructure, made with the colours)
- `appshare.cpp, appshare.hpp`: Two blits editing the same files (appshare.cpp, over share.hpp)
- `appsim.cpp, appsim.hpp`: "Rerun the simulation on each save (on or off)" and "Open the last run's waves" (appsim.cpp)
- `appsize.cpp, appsize.hpp`: "Show where the bytes are" and "Compare the sizes with an earlier build…" (appsize.cpp)
- `appslurm.cpp, appslurm.hpp`: Batch jobs: "Slurm: Submit the file as a job", the jobs submitted watched and listed in the Build tab, "Dump a batch job's GPU waves" (appslurm.cpp)
- `appslx.cpp, appslx.hpp`: "Show the Simulink model" and "Run the Simulink model (sim)" (appslx.cpp)
- `appsnippet.cpp, appsnippet.hpp`: Snippets (appsnippet.cpp)
- `appsource.cpp`: What App keeps of a source file's tools outside the language servers (theirs are LspFeature's, applsp.cpp)
- `appspell.cpp, appspell.hpp`: Spelling (appspell.cpp, spell.hpp)
- `appspice.cpp, appspice.hpp`: "Run the SPICE netlist (ngspice)" (appspice.cpp, over spice.hpp)
- `appsplit.cpp`: Splits: the window divided into panes, side by side or one above the other, each with its own tabs.
- `appsql.cpp`: A database's query buffer (docs/research/blit/native-general.md 6.2)
- `appstack.cpp, appstack.hpp`: "Show the stack depth" (appstack.cpp)
- `appstart.cpp`: The start screen: what blit shows when it starts with no file to open.
- `appstatus.cpp`: The status bar: a row across the bottom of the window, under the splits and the side panel.
- `appstudio.cpp, appstudio.hpp`: The Pro Studio frame (appstudio.cpp)
- `appsv.cpp, appsv.hpp`: "Choose the simulation configuration…", "Edit the simulation configurations" and "Run the simulation…" (appsv.cpp)
- `appsyntaxdiff.cpp, appsyntaxdiff.hpp`: "Git: Compare the file by its syntax with a commit…" (appsyntaxdiff.cpp)
- `appsystrace.cpp`: System calls on a timeline (G7, systrace.hpp)
- `appsysview.cpp, appsysview.hpp`: "Show the RTOS timeline (SystemView)" and "Restart the SystemView recording" (appsysview.cpp)
- `apptable.cpp, apptable.hpp`: Tables (apptable.cpp; tabletabs.hpp)
- `apptabs.cpp`: The open files: one tab each along the top of the text area, and the line numbers down its left.
- `apptargets.cpp`: Targets and the Inspector, in the Pro Studio frame.
- `apptcl.cpp, apptcl.hpp`: "Open the Tcl console…", "Open the routed checkpoint in the Tcl console" and "Send the lines to the Tcl console" (apptcl.cpp)
- `appterm.cpp, appterm.hpp`: The terminals (appterms.cpp; termtabs.hpp has what they show and are asked)
- `apptermdock.hpp`: The terminals' split, as App keeps it
- `appterms.cpp`: The terminals (appterm.hpp; termtabs.hpp has what they show and are asked)
- `apptest.cpp, apptest.hpp`: Testing: the side panel's Tests tab (apptest.cpp)
- `apptex.cpp`: LaTeX and Typst (tex.hpp)
- `apptimebus.cpp`: The time bus in the app (timebus.hpp)
- `apptiming.cpp`: The Timing tab (native-fpga.md 6.3)
- `apptodos.cpp, apptodos.hpp`: "Show the TODOs" (apptodos.cpp)
- `apptrace.cpp`: The Trace tab (docs/research/blit/native-gpu.md 4)
- `apptransform.cpp, apptransform.hpp`: The names' cases cycled and "Transform the text…" (apptransform.cpp, over texttransform.hpp)
- `apptrustzone.cpp, apptrustzone.hpp`: "Check the TrustZone images (secure and non-secure)…" (apptrustzone.cpp)
- `appulp.cpp, appulp.hpp`: "Show the ULP programs (ESP-IDF)" and "Watch the ULP's variables live" (appulp.cpp, over ulp.hpp)
- `appundo.cpp`: Persistent undo and the undo tree's list (editor.hpp's undo tree).
- `appupdate.cpp, appupdate.hpp`: Updates (blit's releases: checked for, fetched, verified and installed), the About box and the manual
- `appusbdesc.cpp, appusbdesc.hpp`: "Show a USB device's descriptors…" (appusbdesc.cpp)
- `appvalidusage.cpp, appvalidusage.hpp`: "Show the Vulkan spec's statement of the picked problem's VUID" (appvalidusage.cpp)
- `appvariant.cpp, appvariant.hpp`: "Wrap the lines in variants", "Switch the variant", where a build came from and benchmark results kept and compared (appvariant.cpp, appprov.cpp, appbenchres...
- `appvim.cpp, appvim.hpp`: Modal editing in the window (appvimfeature.cpp)
- `appvimfeature.cpp`: Modal editing in the window (appvim.hpp)
- `appvulns.cpp, appvulns.hpp`: "Check the packages for known vulnerabilities" (appvulns.cpp)
- `appwave.cpp`: The wave tabs in the app (wavetabs.hpp has what they show and are asked)
- `appwindows.cpp`: More windows than the first
- `appwokwi.cpp, appwokwi.hpp`: "Simulate the board in Wokwi" and "Run a Wokwi scenario…" (appwokwi.cpp, over wokwi.hpp)
- `appworkbench.cpp`: The workbench's tabs (milestone 24) woken from their workers as one (Wake::kWorkbench)
- `appworkset.cpp, appworkset.hpp`: A working set per branch (workset.hpp)
- `appworkspaces.cpp`: Workspaces and their perspectives.
- `appwrap.cpp`: Soft wrap in the window
- `appzoom.cpp`: A split's own text size
- `boardaccess.hpp`: BoardAccess: the board as the embedded tools see it
- `bufferaccess.hpp`: BufferAccess: the documents open in tabs (doc.hpp) and the file in front.
- `buildaccess.hpp`: BuildAccess: the build as a feature sees it.
- `debugaccess.hpp`: DebugAccess: the debugger as a feature sees it
- `docsaccess.hpp`: DocsAccess: documentation
- `forgeaccess.hpp`: ForgeAccess: the forge the repository's origin is on
- `frameaccess.hpp`: FrameAccess: the frame as a feature draws in it
- `gitaccess.hpp`: GitAccess: git as a feature sees it
- `hdlaccess.hpp`: HdlAccess: the HDL tools as a feature sees them
- `inputaccess.hpp`: InputAccess: where the keys go
- `layoutaccess.hpp`: LayoutAccess: the window's splits and tabs as a feature arranges them
- `lspaccess.hpp`: LspAccess: the language servers as a feature sees them
- `main.cpp`: blit's start: its arguments (files, --version, --drive, --bench...), a blit started apart from the terminal, files handed to a blit already running, then the...
- `matlabaccess.hpp`: MatlabAccess: MATLAB
- `matlabui.hpp`: The MATLAB blit keeps running (appmatlab.cpp) and what blit shows of it (appmatlabui.cpp: the command window, the workspace, the path, figures)
- `notebookaccess.hpp`: NotebookAccess: notebooks and their kernels
- `panelhost.hpp`: PanelHost: what the window shows besides the text being edited.
- `perfaccess.hpp`: PerfAccess: performance work
- `pythonaccess.hpp`: PythonAccess: the project's Python
- `scriptaccess.hpp`: ScriptAccess: init.lua and the plugins
- `sessionaccess.hpp`: SessionAccess: the session's files and window
- `status.hpp`: Status: what the user is told and asked.
- `taskrunner.hpp`: TaskRunner: work done apart from the frame.
- `termaccess.hpp`: TermAccess: the terminals
- `testaccess.hpp`: TestAccess: the tests
- `viewaccess.hpp`: ViewAccess: views of data a feature opens
- `workspace.hpp`: Workspace: where blit is working.

## src/agent

blit-agent, the program blit runs on another machine: its own source, and what blit and it say to one another.

- `blit-agent.cpp`: blit's agent: the part of blit that runs on another machine, so that blit can work on that machine's files as though they were its own.
- `protocol.hpp`: What blit and its agent on another machine say to one another, over the standard input and output of the agent (which ssh carries).

## src/alloc

blit_alloc, the allocation sampler a profile of allocations puts into the program.

- `blit_alloc.c`: blit's allocation sampler, put into a program it profiles (DYLD_INSERT_LIBRARIES on a Mac, LD_PRELOAD on Linux).
