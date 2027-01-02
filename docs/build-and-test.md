# Building, running and testing

The Build tab runs the folder's tasks and reads what they print into problems. Run configurations, tests (with fault location, mutation testing and fuzzing) and new projects are here too. Each kind of work has a page of its own for what is particular to it.

On this page:

- [Building](#building): [Where a file came from](#where-a-file-came-from) · [Builds in the Tcl console's Vivado](#builds-in-the-tcl-consoles-vivado) · [Bazel](#bazel) · [Spack environments](#spack-environments) · [Patterns of your own](#patterns-of-your-own) · [Problems from a file](#problems-from-a-file) · [The folder's own tasks](#the-folders-own-tasks) · [Tasks that need others, and services](#tasks-that-need-others-and-services) · [Run a task again when files change](#run-a-task-again-when-files-change) · [Build in a clean environment](#build-in-a-clean-environment) · [just and pixi](#just-and-pixi) · [Run configurations](#run-configurations) · [Another editor's tasks and launch configurations](#another-editors-tasks-and-launch-configurations)
- [Tests](#tests): [Go's tests](#gos-tests) · [A file's tests, and a class's](#a-files-tests-and-a-classs) · [A failure as a diff](#a-failure-as-a-diff) · [Expected files](#expected-files) · [In the tab](#in-the-tab) · [Run a test many times](#run-a-test-many-times) · [Locate the fault](#locate-the-fault) · [The lines only one test runs](#the-lines-only-one-test-runs) · [Property-based tests](#property-based-tests) · [Reduce a failure](#reduce-a-failure) · [Mutation testing](#mutation-testing) · [Fuzzing](#fuzzing)
- [New projects](#new-projects): [Verilog without a board](#verilog-without-a-board) · [The boards' kinds](#the-boards-kinds) · [Libraries are looked up, not ticked from a list of a few](#libraries-are-looked-up-not-ticked-from-a-list-of-a-few) · [vcpkg in a project](#vcpkg-in-a-project)

## Building

![a CMake build that failed: its output, the problems in the side panel, and the error under its word in the file](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/build.png)

The side panel's **Build** tab (Cmd+Shift+U) lists what the working
folder builds with, found from its files: CMake (its presets, and each
folder it was configured in: `build*`, `cmake-build-*`, `out`), Meson,
make (with its targets), autotools and Ninja for C, C++ and HIP,
[ESP-IDF and PlatformIO](embedded.md#esp-idf-and-platformio) for firmware, and uv
or pip for Python (its `.venv`, `pytest` when there are tests, `python -m`
for a package with a `__main__`, and `uv run --script` for a script with
PEP 723's `# /// script` block, which names its own dependencies; one
with no environment of its own has [a task that makes it](python.md#the-projects-packages)), and
[Cargo](rust.md#building-and-running) for Rust, [Bazel](#bazel) for any
language its rules have, the [Spack environment](#spack-environments) all of
them run in, and the tasks of two task
runners, [just and pixi](#just-and-pixi). Other languages' build systems are
init.lua's to add, with `blit.build.add` (below). A build preset whose
folder has not been configured yet (a fresh clone) configures it first
(`cmake --preset debug && cmake --build --preset debug`). Its folder may
be outside the project (an absolute `binaryDir`), and its configure
preset may be the other presets file's; one whose `binaryDir` has a macro
blit cannot know (`$env{}`, `$penv{}`) is built alone.
A make project also has a `compile_commands.json` task, for clangd:
`compiledb -n make` (make's dry run: nothing is built) where compiledb is
installed, else Bear watching a build of everything (`bear -- make -B`);
with neither, it says so.

A folder with source files at its top and none of those (nor tasks or run
configurations of its own, nor some other build's `compile_commands.json`)
has one task, **Run the file**: the C, C++ or Python file in front, saved,
then compiled and run (with another kind of file in front, the only one there is, or one
from a list). C goes to `cc -Wall -g`, C++ to `c++ -std=gnu++20 -Wall -g`
(`$CC` and `$CXX` name others), with the flags in the folder's
`compile_flags.txt`, which clangd reads too, instead where it has one;
Python to the folder's `.venv` or `venv`, else `python3` (`uv run
--script` for a script that names its dependencies). The program is put in
blit's own state folder, not beside the file, and what the compiler says is
in the Problems tab as any build's is. `blit.build.remove("File")` takes the
task away.

Each task is a command run by the shell. Enter runs the one chosen; Space
makes it the one the **Run button** on the toolbar runs
(`▶ Build (debug)`, or `■ Stop` while it runs; the toolbar names [the
machine too](editing.md#where-a-run-takes-place)), and **Cmd+Shift+B** runs
that one from anywhere. Only Space (and a folder's first run, when none is
chosen yet) changes what the button runs: a task run with Enter, a
configure blit runs for a CMake configuration, or the tests' build leave
it as it was. A configuration whose program is for another machine (a
board's firmware) is never run here: one with a `board` is flashed and its
console opened. The output is in a terminal tab in the
[terminals' split](editing.md#terminal) below the text (brought back if Ctrl+\` hid
it), used again by the next run (a run still going there is ended), and the
keyboard stays where it was. When it ends the tab says how, and
the folder is looked at again (a configure makes a build folder, whose
tasks then show). Each task's row says how its last run went ("running…",
"done", "failed: exited with code 2"), with what its output said it came
to (below: "done · 12 passed, 1 failed, 2 skipped").

When a run fails and its first problem has scrolled off the top of the
output, the output is scrolled back to show the line that says it, two
rows below the top. The output's end is a scroll away (or a key typed to
the terminal). The terminals' split opens at 30% of the space it is put
under; `blit.opt.terminal.split_height` sets that, as a share (`0.5`) or a number
of rows (`20`). A height you set by dragging or "Make the split
taller" is kept for the next runs.

**Stop** (`■ Stop`, or Cmd+.) ends the run's program as Ctrl+C in a
terminal would (a tool's own way to stop, which lets go of a probe), and
a second Stop kills one that will not end. Its tab stays, with what it
wrote and the problems found in it, and says `[stopped after 4.21 s]`;
its row says "stopped", and a run that was stopped is not a failure.
With several runs going, **Stop a running task…** (`\rq`) lists them and
stops the one you pick; Delete on the row of a running long task stops
that one.

When a run ends while blit is behind another window, the system says so
in a notification: the task's name, and "Done in 3.24 s" or "Failed with
exit code 2 after 3.24 s · 3 errors". On macOS blit.app's own (the first
one asks for leave to show them, as the system does); a blit that is no
app bundle (one run from its build folder) hands it to `osascript`. On
Linux freedesktop's Notify over D-Bus, through `gdbus` (or else
`notify-send`), found on PATH. Where there is none of those, blit says
so once, in its own window. `blit.opt.build.notify = false` stops
them. A click on the notification brings blit to the front with the run's
tab (on Linux through the notification's default action, which gdbus
listens for; on macOS through blit.app's notification centre). A profile
recording that ends behind another window says so too, once it has run for
`blit.opt.notify.job_seconds` (10; 0 turns these off).

### Where a file came from

Each run of a task or a script from blit, in
a folder on this machine, is kept if it wrote any of the project's files.
Those are the files changed while it ran, leaving out build folders and
dot folders. Each run is kept with its command, the git commit (and
whether the tree had changes not committed), and the variants its scripts
had active. It also keeps a hash of each file it read and each file it
wrote. What it read is the scripts it ran, the files its command names
(but those it wrote, as `app` in `gcc -o app main.c`), and the files named
in quotes in those scripts' text. The last thousand
runs are kept in the project's state folder. "Where did this file come
from?" (`\` n W), on a figure, a CSV or any other file, opens a report.
It names the run that last wrote the file, and says whether the file is
still as that run left it. It lists what that run read, and whether each
file is the same now or has changed. Against the run before that wrote
the file, it shows what differs: the command, the commit, the variants,
each input's hash, and the file's own. When only the file differs, what
it depends on is something blit does not see. `blit.opt.build.provenance
= false` keeps no runs.

### Recent runs

Every run from blit is kept as it ends in the project's state folder,
whether it went well, failed or was stopped: builds, flashes, simulations,
benchmarks, tests and other tasks, and also sweeps, MPI runs, regressions of
a simulation, hardware tests, a test
[run many times](#run-a-test-many-times), checks (of precision, in each number format,
for the first step whose result changes, and against a specification), and
the Profile tab's recordings and counts (`perf stat`, top-down, energy, the
counters' views). A project on another machine has its
runs kept too, on this machine: nothing is written there. (Those in a
throwaway container are not kept.) Each is kept
with its kind, its command, the git commit and branch checked out, when
it started, how long it took, how it ended (its errors and warnings
counted) and the last 64 KB of its output. A sweep is one entry, with its
table as the output: it failed if one of its points did. A check failed if
it found something. The last 2,000 runs are kept, and those you pin.
"Show the recent runs" (`\` r i) opens the side panel's Runs tab, which
lists them newest first: a mark for how each ended, its kind, its name,
and on the right how long it took, its commit and how long ago it ended.
Enter, or a double click, opens a run's output: its own tab while that is
still open, else the output kept, under a heading that says what ran,
where, at which commit and how it ended.

The values of a run configuration's environment are not kept, as one may be
a secret: a run has the names of its variables and the configuration's name,
and its command shows `TOKEN=…`. Run again, it takes the values the
configuration has then. If the configuration is gone or no longer sets one of
them, blit says so and does not run it. (What a program itself writes to its
output is kept as it is.)

**/**, or "Filter the recent runs…" (`\` r /), filters the list, in the
[filter language](files.md#filters) of blit's other lists:
`status == failed and commit == HEAD` lists what failed at the commit
checked out. A run has these fields:

| Field | What it is compared with |
|---|---|
| `status` | `ok`, `failed` or `stopped`, or the number it exited with (`status == 139`) |
| `kind` | `build`, `flash`, `sim`, `bench`, `test`, `sweep`, `mpi`, `check`, `profile` or `run` |
| `name`, `command`, `branch`, `folder` | text: `command contains --release`, `branch ~ ^fix/` |
| `commit` | `HEAD`, or the first letters of a commit's hash, 4 or more |
| `took`, `age` | a length of time: `took > 10m`, `age < 2h`, `age < 7d` |
| `errors`, `warnings` | a number |
| `pinned` | on its own: `pinned`, `not pinned` |

A word on its own is looked for in the name, the command, the branch, the
kind and how the run ended. **t** chooses one kind from a list that says how
many runs there are of each. (A task's own `"kind"` in tasks.json is used
where it has one; `gpu-profile` is a profile.) **r** reads the list again.

**Shift+R** runs the chosen one again: the same command, in the folder it
ran in, whatever its task says now (the Build tab runs the task as it is).
Tests are run again the same way, by the names they had. A sweep is run
again over the same points, a check with the same checker and number of
runs, and a recording with the same kind and settings, which the Profile
tab then shows. A regression runs the same jobs with their seeds, and
hardware tests ask for hardware to be armed, as they do in the Tests tab. A
process the profiler was attached to cannot be recorded again. A command
longer than 32 KB is not kept, and the runs of an older blit that were no
task's have none: those say so.

#### The files runs made

Some runs keep files beside their entry: a sweep its table (and the
trade-offs of FPGA builds), an MPI run its whole output by rank, a
recording its profile, a live heap map its map, a count its table or report,
a comparison of number formats its page, and a regression its jobs. **o** opens them, also after a
restart: the table as a table, the output by rank again, the profile in the
Profile tab's view, the regression in its dashboard.

The files of a project's runs take 2 GB at most (`blit.opt.build.results_mb`; 0
keeps none). When more come, the oldest run's are deleted first. **p** pins
a run, or unpins it: a pinned run stays in the list, and its files are never
deleted to make room. If the pinned runs' files leave too little room for a
new run's, blit says that those were not kept, and it warns when they take
more than the limit (after you lower it). The line under the list says how
much is kept and how much of that is pinned. A run whose files have gone
stays in the list with its command, its commit, its output's end, and the
names and sizes of the files it had.

The programs a project's builds make are kept too, one a commit, to compare
a later build with: see [An earlier build](binaries.md#an-earlier-build).

**Shift+X**, or "Clean up the files of finished runs…" (`\` r -), deletes
files when you ask: those that belong to no run (left
by a blit that ended while it wrote them), those of runs more than 30 days
old, or those of every run. It says how much each choice frees, asks before
it deletes, and leaves the pinned runs' files.

### What changed since a commit

Numbers are kept at each commit as well, the last 50,000 of them: each
build's time, warnings and errors, and the size of the program a build
that went well made (that size outside git too); each task's time when it goes well; each memory
region's bytes used when the size view reads a firmware ("Show where the
bytes are"); an FPGA build's resources, its worst slacks, each clock's
fastest frequency and its power (as its Results tab reads them);
each benchmark's result as benchmark results are kept; the joules a run of
a program took ([measured with RAPL](debug-and-profile.md#energy)) and
those of each pass of a board's code ([measured with a
PPK2](embedded.md#energy-per-region)); and the share of the project's
lines that ran, each time all the tests are run with coverage. "What changed since
the last commit" (`\` r D) sets the commit
checked out against the commit kept before it. It opens a page with each
number that changed at both commits, its change in percent and whether that is better
or worse; those that are new or gone; those that moved by no more than the
noise, in one line; how many stayed the same; and the tasks whose outcome changed (one
that went well and now fails, or the other way round, and those run for
the first time). "What changed since a commit…" (`\` r G) lists the other
commits kept, with their branch, their runs and when, to set the commit
checked out against the one you choose. In the Runs tab, **d** and **D**
do the same.
The commit is read from git's own files, so nothing is run for it, on
another machine either. The size of a program made there is not kept.

#### When a number has changed

Two runs of the same program never take exactly as long, so a number that
differs has not always changed. One rule decides it for every comparison by
commit: "What changed", [benchmark
results](files.md#benchmark-results), [commands
benchmarked](debug-and-profile.md#benchmarking-commands), the files that got [slower to
compile](#what-makes-the-build-slow) and an [FPGA's
trend](fpga.md#utilization-and-timing-by-commit).

- **Each run's number is known** (at least five at both commits): a
  Mann-Whitney U test has to say that they differ (p under 0.05), and their
  medians have to be at least 2% apart, and twice what either's runs
  usually vary by.
- **Their spread is known** (fewer runs, or a tool that gives only the
  spread): the change has to be more than twice the two means' error, and
  more than 1%.
- **Neither is known**: the change has to reach a limit for its kind.

| Number | Limit |
| --- | --- |
| A benchmark | more than 2% |
| Any other time, as a build's | 1.3 times as long, and 0.2 seconds |
| An FPGA's slack | 0.05 ns |
| An FPGA's resource | 2%, and at least one |
| A clock's frequency, power | 2% |
| Joules | 5% |
| The share of lines that ran | 0.1 points |
| Bytes, warnings, errors | any difference |

A slack that met timing and no longer does (or the other way round) is
always a change, however small it is and however much its runs vary.

### What makes the build slow

"Find what makes the build slow" (`\` p f) reads the last build Ninja ran
in the project's folder (the build folder built last, if there are
several; if there is none, it asks for the build folder) and opens a page that says where its time went. The lines at the
top name the slowest header, how long the critical path is, the file that
got slower and the change that would save the most. The page opens at
once, and is made again when the headers have been timed, which takes
about a minute at most.

**Headers.** Each header the project's files include, with how many files
read it, how long it takes on its own (without the headers it includes),
with them, and its own time in all of those files. Where the build ran
Clang with `-ftime-trace`, those are the times Clang wrote. Otherwise blit
runs the build's own compiler on each header alone, with the flags of a
file that includes it, and takes off the compiler's own start. That works
the same with GCC and Clang. The headers that bring the most text to the most
files are timed first, and the page says how many were left out when the
time ran out, and which do not compile by themselves. What a precompiled
header brings to a file counts for nothing there.

**Critical path.** The longest chain of steps in the last build that each
wait for the one before, from Ninja's log and its graph (`ninja -t
query`), with how long each took and how long it waited for a free job. No
number of jobs builds the project faster than that chain.

**Slowest files.** The ten that take the longest to compile. With Clang's
traces, how long reading each took and how long making its code did.

**Slower than before.** Each build run from blit keeps how long every
file took to compile at the commit checked out, the last 200,000 of those
times. A file is listed when it takes at least 1.3 times as long, and
0.2 seconds more, at every commit since one than at those before it. The
page gives both times and that commit. A build that was slower for every
file alike (a busier machine, a new compiler) does not list them all: the
page says so in one line.

**Precompiled headers** and **unity builds.** For each of the three
targets that take the longest (of three files or more), what each would
save, in time spent compiling and on the clock. A precompiled header is
made in blit's cache of the headers most of the target's files read, and
timed as it is made and as it is loaded. For a unity build, eight of the
target's files at a time, the headers of its first eight files are timed
apart and together. The page shows the lines that turn it on with CMake or
Meson, and says when a target has it already or would save too little, or
that the compiler refused the precompiled header it made, and why.

It needs `ninja` (CMake's own, or the one on the PATH). Nothing is written
in the build folder.

What the build prints is read for problems as it comes, on the terminal's
own reading thread (nothing per frame): GCC's and Clang's
`path:line:col: error: message` (and `warning`, `fatal error`; Clang's
message wrapped to the terminal's width onto the lines under it is
joined, but not the source line above the carets, which without line
numbers looks the same), CMake's
`CMake Error at path:line (command):` with the paragraph under it (one in
a file outside the project, as a module of CMake's own, is placed at the
first frame of its `Call Stack` in the project, saying where it was), make's
`path:line: *** message`, Python's tracebacks (the innermost frame in a
file of the program's own, with the exception) and its warnings, and
pytest's `path.py:line: AssertionError`, and the sanitizers' reports
(below). Colours are no matter, nor
Ninja's progress line written over itself; the same problem twice (a
header's, from each file that includes it) is one. A relative path is
taken from the folder the task runs in, or one make or Ninja says it
entered, or one `make -C` was told to go into: the one the file is in.
They fill the run's group in the side panel's Problems tab (above), F8
goes through them (and every other open run's), the status bar counts
all the open runs', and the Run button says how many its last run has:
`▶ Build (debug) · 3 errors` (warnings, when there are no errors). While
it runs, how far its steps have got by its own count, Ninja's `[412/1290]`
(as `cmake --build` and `meson compile` print it) or CMake's Makefiles'
`[ 42%]`, is on the Run button (`■ Stop 412/1290`) and in the status
bar's progress (`⟳ Build (debug) 412/1290`). A run
that failed with no error in its output says so instead: `▶ make · failed
(exit 2)` on the Run button (with its warnings' count, if it has some),
`make · failed (exit 2)` over "no problem found in its output" in the
Problems tab (with warnings, "no error found in its output", over them),
and "make failed with exit code 2: no problem found in its output" from
F8, which then has nowhere to go; never "No problems" under a red button.
One whose program the shell could not find (its exit code 127) names it
instead: `▶ Build · failed (cmake is not installed)`, "cmake is not
installed on this Mac" (or on the host the folder is on) under its
heading in the Problems tab, "Build failed: cmake is not installed on
this Mac" from F8 and at the end of its tab, and "cmake is not installed"
on its row; a program behind `nice`, `env`, `timeout`, `taskset` or
`time` is named the same way. A file that is not there is said as that
(`failed (build/inventory is not there (not built yet?))`), and one that
cannot be run (126) as that (`failed (run.py cannot be run (not
executable; ...))`). A task or a run on this machine also finds the
programs blit finds by itself where they are installed though the PATH has
not got them (MATLAB in `/Applications`, Vivado in `/tools/Xilinx`): their
folders go after its PATH. On another machine, `~/.local/bin`,
`~/.cargo/bin` and the like go after the login shell's PATH there where
it has not got them. In the text they are marked as
the language server's problems are, in the split with the keyboard: a
wavy underline in the colour of the kind, from the column the tool gave
over the word there (the line's text, where it gave no column), and the
cursor's line's first error in words after it (the server's, where the
server has one on that line; `blit.opt.lsp.inline_diagnostics = false`
leaves the words out). A mark moves with its line as lines are put in or
taken out above it, and goes once its own line is changed: what the build
said of it no longer stands. A run's marks go with its problems: when
its tab is closed, or it runs again (and the next run in the shared
terminal closes the last one's tab). A compiler's notes (`note:`), the include chain before
its problem (`In file included from c.h:2`, GCC's lines of `from` under
it, Clang's a line each) and GCC's instantiation context (`In
instantiation of ...`, `required from here`) are that problem's notes, in
the Problems tab under it (where a chain comes just before a note, it is
the note's, and so the problem's). Validation messages (below) with no
place are listed under **No file**; one whose file is nowhere (Metal's
run-time `program_source` with no `.metal` file to be, below) is listed
and counted, and F8 says it without going anywhere. **Cmd+click**
on a `path:line` (or `path:line:col`, or Python's `File "path", line N`)
in any terminal tab opens the file there, in a split with text: a
relative path from the shell's folder, the folders the build went into,
or the one the terminal started in. A file that is not there is said so
("No file NAME"; on another machine, when its answer comes) and opens no
tab. While a wave tab is open, a simulation time there (`@ 306500000`,
`93.00 ns`) sets its cursor instead (Waves, below). Cmd+R in the
tab looks again by hand; with nothing found the tab says so, and how to
add a system (below). On another
machine (`ssh://`) the folder is looked at, and the tasks run, there.

A sanitizer's report, in a build's output or a run's, is a problem too:
AddressSanitizer's, LeakSanitizer's, ThreadSanitizer's and
MemorySanitizer's (`==4242==ERROR: AddressSanitizer: heap-buffer-overflow`)
at the first frame of its stack in the program's own files (not the
system's or the compiler's), saying what was wrong and what was read or
written ("READ of size 4"); each leak of a leak report is one of its own.
Every frame of its stacks is a note of it, under the line over each stack
("READ of size 4 thread T0", "allocated by thread T0 here"): a
ThreadSanitizer data race is one problem, with both accesses' stacks (and
where each thread was made). UndefinedBehaviorSanitizer's `path:line:col: runtime error:` lines are
read as they come. Each frame of a stack is a `path:line` to Cmd+click. A
bare file name in none of the folders tried (macOS's ASan symbolises with
`atos`, into `ring.cpp:16`) is the project's one file of that name, from
a list of the folder's files made on the reading thread the first time
one is needed (none when several have it).

A GPU checker's report is one the same way: NVIDIA's `compute-sanitizer`
(memcheck, racecheck, initcheck, synccheck) and AddressSanitizer on AMD's
GPUs, each at the kernel's line, with the thread, the address and the
frames as its notes; an error many threads made is one row, counted
(`×128`). A race has both accesses' lines. "Check a GPU program for memory
errors and races…" [runs one](gpu.md#memory-errors-and-races).

A program a task, a run configuration or a terminal's build runs may
print **validation** messages, and each is a problem too. Vulkan's (on
Linux) come from the Khronos validation layer
(`VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation`), as it prints them
(`Validation Error: [ VUID-vkCmdDraw-None-08606 ] ...` with the message on
the lines under it; before layer 1.3.290 all on one line; after a
messenger's own words, as `validation layer: `) or as JSON
(`VK_LAYER_MESSAGE_FORMAT_JSON=1`). An error is an error, a warning or a
performance warning a warning; information is left out. The layer knows
the call, not where in the program it was made, so a Vulkan message has
no place in a file: it is listed under **No file**, without a line. GPU-assisted
validation (`VK_LAYER_GPUAV_ENABLE=1`) names the shader's own line when
the shader was built with debug info (`glslangValidator -g`): the problem
is at that line. Metal's (on the Mac) are its API validation's
(`MTL_DEBUG_LAYER=1`: the failed assertion, or with
`MTL_DEBUG_LAYER_ERROR_MODE=nslog` each logged one) and its shader
validation's (`MTL_SHADER_VALIDATION=1` with
`MTL_SHADER_VALIDATION_REPORT_TO_STDERR=1`, at the first frame of the GPU
stack). The same message again, as one said every frame (its objects'
handles aside), is the one row, its count at the row's end (`×120`), and
counted once on the Run button. Enter (or a click) on a Vulkan message's row
shows the spec's own statement of its VUID in a read-only tab: the VUID,
its command, the statement, and where it was read from. **Show the Vulkan
spec's statement of the picked problem's VUID** does the same for the row
picked, one with a place (a shader's line, where Enter goes) included.
Statements are read from Vulkan-Headers' `registry/validusage.json`: the
system's (`/usr/share/vulkan/registry`, `/usr/local` or `/opt/homebrew`'s,
`$VULKAN_SDK`'s, the newest `~/VulkanSDK`'s), else a copy of Vulkan-Headers'
own (tag v1.4.363) fetched once, the first time one is asked for, into
blit's data folder (`~/.local/share/blit/vulkan`); `BLIT_VALIDUSAGE` names
another file. Where the copy cannot be had blit says why: curl's own
words (a host it could not find, the server's status), or `curl is not
installed on this Mac`. It is indexed once, on a thread of its own, and statements
read from it there. Metal's messages have no such file: their row is what
there is.

The other tools a build runs are read too, each problem with the tool's
own code for it where it gives one (shown in brackets) and the other
places it names as notes:

- **Linkers and assemblers.** GNU ld's `undefined reference`, `multiple
  definition` (the first definition a note) and its other errors and
  warnings, at the source line the debug information names, else the
  object's source (CMake's `CMakeFiles/app.dir/src/a.c.o` is `src/a.c`; a
  bare `a.c` the project's one file of that name) with the function; macOS's
  ld's `Undefined symbols` and `duplicate symbol` listings, a problem for
  each symbol. collect2's `ld returned 1 exit status` and Clang's `linker
  command failed` are a problem only when no line of the linker's was. GNU
  as's `a.s:5: Error:` and `Warning:`.
- **HDL tools.** Verilator's `%Warning-WIDTH: a.v:3:5:` (code `WIDTH`; its
  `In instance` and other locations notes), Yosys's `a.v:3: ERROR:` and
  `Warning:`, Icarus's `syntax error`, `sorry:` and `error:`, vvp's
  `ERROR:`, `WARNING:` and `FATAL: a.v:12:` (from `$error`, `$warning`,
  `$fatal`), verible-verilog-lint's lines (its rule the code), Vivado's
  `ERROR: [Synth 8-439] message [path:line]` and `CRITICAL WARNING` (as
  warnings), nextpnr's `ERROR:` and `Warning:` (an `(on line 3)` at that line
  of the pin file its command named: `--pcf`, `--lpf`, `--pdc`, `--cst`, or
  `-o xdc=FILE` of nextpnr-xilinx; a port with no pin, or with one the chip
  has not got, at the file's first), GHDL's `a.vhd:17:16:error:` and
  `:warning:`, and as it simulates an assertion's or a report's of severity
  warning or more, with its time (`(at 800ns)`).
- **Languages that write Verilog.** Veryl's diagrams (`Error:
  undefined_identifier`, `╭─[a.veryl:16:22]`, its other labels and `help:`
  notes) and its failed tests, scalac's and SpinalHDL's errors through sbt or
  mill (SpinalHDL's at your own code's first line in the stack), and
  Amaranth's Python tracebacks
  ([Veryl, Amaranth and SpinalHDL](hdl.md#veryl-amaranth-and-spinalhdl)).
- **Shader compilers.** glslang's `ERROR: a.frag:12: 'x' : message`, qsb's
  (glslang's, with no file: the one its command named), spirv-val's `error:
  line 12:` (its VUID the code, the instruction a note, the module its
  command named), Metal's run-time `program_source:12:5:` (the `.metal`
  file a command named, or the project's one `.metal` file), slangc's
  `a.slang(12): error 30015:`, DXC's and FXC's MSVC form `a.hlsl(12,5):
  error X3000:`, naga's diagrams (`┌─ a.wgsl:12:5` under the message, its `=`
  lines notes) and tint's `a.wgsl:12:5 error:` with its notes.
- **Python's tools.** Ruff's concise, full and pylint forms (its rules as
  warnings, `invalid-syntax` as errors), `ruff format --check`, pyright's
  `path:line:col - error:` (its rule the code, a message's lines joined) and
  pre-commit's failed hooks: the files a fixing hook fixed, and the
  `path:line:` lines a hook printed.

What names no file at all is listed under the tool's name (`ld`, `yosys`,
`nextpnr`, `vivado`): ld's `cannot find -lfoo`, Yosys's `ERROR:` with no
place (taken only after Yosys's banner or command, as a bare `ERROR:` line
is anybody's). Yosys's warnings that name no place are not listed. The
commands named are those make echoes, or Ninja shows under `FAILED:`.

A test framework's output is read too, from a task that runs a test
program: GoogleTest's (`path:line: Failure` and the expectation under it),
Catch2's (v3: `path:line: FAILED:` with the expression and its expansion),
doctest's (`path:line: ERROR: CHECK( x ) is NOT correct!` with its values,
and `path(line):` as it writes it for MSVC) and Unity's
(`path:line:test:FAIL: message`). Each failure is a problem at its place,
the test's name and what its framework said under it in the message
("Math.Breaks: Expected equality of these values: add(1, 2); Which is: 3;
4"). Each test's result goes to the [Tests tab](#tests) as it comes, and
their count (GoogleTest's `[  PASSED  ] 1 test.`, Catch2's and doctest's
`test cases: 3 | 1 passed | 1 failed | 1 skipped`, Unity's `3 Tests 1
Failures 1 Ignored`; CTest's own count when it ran them, theirs not added
to it) is what the run came to: "1 passed, 1 failed, 1 skipped".

So are sizes and timing. size's table (`text data bss dec hex filename`,
GNU's or arm-none-eabi's: the last file's row, or `-t`'s totals) comes to
"text 4 KB, data 4 B, bss 3 KB"; the linker's `--print-memory-usage`
table, where there is one, to "FLASH 4.1 KB / 256 KB (1.6%), RAM 3 KB /
64 KB (4.7%)". Each size says how much it grew or shrank since the same
task's last run that printed it ("+120 B"): kept in memory for the
session, so a run's first after blit starts has nothing to set itself
against. nextpnr's `Max frequency for clock 'clk': 122.73 MHz (PASS at
12.00 MHz)` (the last of its two, after routing) comes to "clk 122.7 MHz,
slack +75.19 ns" ("250.0 MHz, 200.0 asked, slack unknown" when its worst
path is between opposite edges), and Vivado's timing summary (its `WNS(ns) TNS(ns) ...`
table) to "WNS -0.842 ns, TNS -12.375 ns, WHS +0.124 ns". Timing that is
not met is a problem: nextpnr's clock that failed ("Timing not met: clock
'clk' at 122.73 MHz, 400.00 MHz asked for (slack -5.65 ns)"), an error
where nextpnr stopped for it (its `ERROR: Max frequency ...`), a warning
where it was let fail (`--timing-allow-fail`); Vivado's `Timing
constraints are not met.`, a warning, with its worst slack. Neither names a
place in the design: it is at the constraints file the output named
(Vivado's `Parsing XDC File [path]`, not an IP's own; nextpnr's `--sdc`,
`--pre-pack` or its pin file, as make echoes its command), else under the
tool's name, a file that is nowhere (as Metal's `program_source` above).
What a run came to shows on its task's row, and after the Run button's
words where that leaves the tabs beside it room (`▶ make test · 2 errors ·
1 passed, 1 failed`); it goes when the task runs again, and comes back as
the new run's output says it.

A task that flashes a board or programs an FPGA shows how far it has got
while it runs, read from the tool's output as it comes, the bar it is
redrawing in place included: OpenOCD's `program` (and Espressif's
`program_esp`), probe-rs's download, J-Link Commander's `loadfile`,
esptool's write-flash (each file of ESP-IDF's under way again from 0%),
openFPGALoader's loads into SRAM and flash, picotool's `load` (`Reboot ✓
· Program 52%` when `-f` rebooted the board into BOOTSEL first) and blit's
own copy of a `.uf2` to a boot ROM's volume, dfu-util's download, pyOCD's
`load`, STM32CubeProgrammer's (its lines saying the download is complete
and verified: its bar is not read), iceprog and ecpprog (into SRAM, or
the flash written and read back), avrdude, bossac, teensy_loader_cli (which
waits for the board's button) and mspdebug, and
Vivado's hardware manager (its steps: `Connect ✓ · Load`, and into the
FPGA's flash `Load ✓ · Erase ✓ · Program`, then `Boot`). The Run button reads the stage under way, its percent
and the bytes where the tool prints them (`■ Program 62% 12.0/22.0 KB`;
a click still stops it), and the task's row the stages done before it
(`Erase ✓ · Program 62% 25.0 KB`); both are drawn again only when the
stage or its percent changes. Where the side panel is too narrow for
the whole row, the stage under way and its percent stay: the stages done
are counted first (`flash · ✓ 2 · Program 62%`), then left out, then the
kind of work, then the stage's bytes. After, what it came to is kept on the row
and the button: `Flashed 40.2 KB in 1.83 s, verified` (the tool's own time
where it says one), `Loaded into SRAM in 2.14 s`, `Unchanged, verified`
(the tool found all of it there already, as Espressif's OpenOCD says), or,
for a failed or stopped one, where it stopped (`stopped in Program at
38%`). (The button has a third of the window at most: when
the whole does not fit, it has it without the time, `Flashed 40.2 KB,
verified`, else the words before the time, `Flashed 40.2 KB`.) A failure is a problem with the tool's own words
(`OpenOCD init failed: open failed`, `JTAG init failed with: unable to
open ftdi device`), placed at the program's name; where the tool goes on
after it (picotool's devices it saw, and its advice), that is a note on
the problem. Lattice's pgrcmd prints nothing documented: its return code
is said in Lattice's words after it (`pgrcmd: cable not detected (return
code -5)`). Whose output it is
comes from the task's command (or the command make echoes), and from the
tool's own first lines.

A Vivado build (batch or Tcl mode, `synth_design` to `write_bitstream`)
shows its stages the same way: `Synth`, `Opt`, `Place`, `Phys opt`,
`Route` and `Bitstream`, each begun at its `Command: ...` line and done at
its "completed successfully". The percent is the step under way among
the stage's (synthesis's `Start ...` steps, about 19; the other commands'
`Phase N ...`, Place's 5, Route's about 10), and the task's row has that
step's name after it: `Synth ✓ · Opt ✓ · Place 20% (Global Placement)`.
A build's `ERROR:` lines are problems at their file and line (the HDL
tools' reading), not at the program's name.

### Builds in the Tcl console's Vivado

Vivado takes half a minute or
more to start. While the [Tcl console](fpga.md#the-tcl-console) runs Vivado on
this machine, a task's `vivado -mode batch -source build.tcl` (written
in the task or run by its Makefile) is sourced in that session, which
has Vivado loaded already: what it had open is closed first (as a fresh
Vivado has nothing open), the script is sourced in the task's folder with
its `-tclargs` as `argv`, and the session goes back to its folder after.
The build's log comes in the task's terminal as it is printed (its first
line says the session builds it), with its progress, problems and results
as for any build, and an error in the script fails the task (exit 1). The
console says that a task's build is running in it; while one does, what
is typed there waits behind it. The task's command finds Vivado through a
stand-in `vivado` that blit puts first on its PATH: anything other than
a batch run with `-source` is the real vivado's, as is a build the session
does not take within five seconds. `blit.opt.fpga.warm_build` says when:
`"auto"` (the default) while a Vivado session runs, `"always"` also
starting one for a task whose command or Makefile names `vivado`, and
`"never"`. A task on another machine always runs its own Vivado.

Under **CMake** the tab has two rows of its own. **Build type**: Enter goes
from the project's own (what the build folder was configured with) to
Debug, Release, RelWithDebInfo, MinSizeRel and round. **Target**: Enter
lists the build folder's targets, as CMake's `help` target has them
(CMake's own, and one for each file, left out; with Ninja, whose `help`
has phony names alone, the executables `ninja -t targets` adds); the first, "all", builds
everything. CMake's tasks run with them: a configure is given
`-DCMAKE_BUILD_TYPE`, a build `--target` (and, with a type chosen, is
configured first, so that the folder has that type), and each task's row
shows its command as it will run. A preset's tasks keep the preset's
build type; a preset's build is given the target
(`cmake --build --preset debug --target app`). The targets are listed on
a thread of their own (on another machine, a round trip), and the
picker opens once they are.

**Meson** has the same two rows: its build types (`debug`,
`debugoptimized`, `release`, `minsize`, `plain`), and the targets it
described when it set the build folder up. A set up is given
`--buildtype`; a folder that is there is told it first
(`meson configure build --buildtype=release && meson compile -C build app`).
A target whose name another has too is listed as `meson compile` wants it,
by its folder (`./app`, `sub/app`).

**Build the target of the file in front** (Command search) builds the one
CMake or Meson target the file is compiled in, once, and leaves the Target
row as it was. For a header no target names, it is the target of the source
of its name (`geo.h`: `geo.cpp`'s). A file in several targets asks which. A
CMake folder that has not yet said what is in its targets is configured
again first, as it was.

**Choose the CMake configuration…** (Command search) makes one of the
project's build folders its active configuration: a configure preset (as
`cmake --list-presets` lists them, else as the presets files name them)
or a folder it was configured in. blit leaves a query of its own in that
folder for CMake's file API (`.cmake/api/v1/query/client-blit`), which
CMake answers at each configure; a folder configured before the query was
there is configured again at once, with its Configure task, so that it
does. From the answer, and kept per project until another is chosen:
clangd is given the folder's `compile_commands.json` (one written from
the answer into blit's cache when the folder exports none) and
`--query-driver` for its compilers, so a cross compiler's own headers and
target are clangd's too; the test list has that folder's CTest tests
alone; the assembly view takes that folder's commands first; each of its
executables has a **Run NAME** task under CMake, which F5 debugs (not one
made by a project outside it, such as the Pico SDK's boot stage 2 or what
FetchContent fetched); and the
Target row lists its targets from the answer, without running anything.

### Bazel

A folder with `MODULE.bazel`, `WORKSPACE.bazel` or `WORKSPACE` is a Bazel
workspace, and nothing in it has to be set up for blit. Its Build tab has:

- **Build** (`bazel build //...`), **Test** and **Clean**;
- **Build a target…**, **Run a program…** and **Test a target…**, which ask
  Bazel for the workspace's targets, those that macros make too, and run the
  one chosen;
- a row for each program its `BUILD` files write out, up to 40, read from
  the files themselves without starting Bazel. **Run //src:app** builds a C++,
  Rust or Swift program with `-c dbg` and runs it from `bazel-bin` with its
  target's `args`. F5 debugs it, and a breakpoint set in the source stops it
  (the paths Bazel compiles with are turned back into the workspace's). Another
  language's program is run by `bazel run`.

The [Tests tab](#tests) lists each test target, by package,
as `bazel query` gives them. Running them all is `bazel test //...`, which runs
again only what a change reaches and leaves out tests tagged `manual`; one
chosen runs by itself, `manual` or not. A failed test shows what it printed, and
one that does not build the compiler's own errors. The marks beside the text are
at each test's rule in its `BUILD` file, and at each `TEST()` of a C++ source,
which stands for the whole target. A test of a native program is debugged as
any other.

clangd needs each file's compile command, which Bazel keeps to itself. When a
C or C++ file of the workspace is first opened, blit asks for them
(`bazel aquery`: nothing is built) and keeps a `compile_commands.json` in its own
cache; it asks again when a `BUILD` file, a `.bzl` file, `MODULE.bazel` or
`.bazelrc` is saved in blit. The assembly view and the checkers read the same one. A header that
a rule generates is there once it has been built. A workspace with a
`compile_commands.json` of its own keeps it, as does one with a CMake configuration
chosen. "Write compile_commands.json from Bazel" (`\rZ`) writes one into the
workspace, for other programs or for a workspace on another machine.

To answer any of this Bazel runs the workspace's own rules, so blit asks it nothing
until the folder is [trusted](plugins.md#trusting-a-folder). Without Bazel
installed the targets are still listed, and the Tests tab says what is missing.

### Spack environments

A folder with a `spack.yaml` has its [Spack](https://spack.io) environment
active in all that blit starts there, once the folder is
[trusted](plugins.md#trusting-a-folder): builds, runs, tests, terminals, language servers and
the debugger. CMake finds its packages (`CMAKE_PREFIX_PATH`), its programs are
on the PATH, and clangd reads its headers for a file that no
`compile_commands.json` names. An environment with no view (`view: false`)
has its packages loaded one by one.

`spack` itself is taken from the PATH, else from `SPACK_ROOT`, `~/spack`,
`~/Dev/spack`, `~/src/spack` or `/opt/spack`; its shell support need not be set
up. The Build tab's **Install**, **Concretize** and **Installed packages** run it
on the folder's environment. Once something is installed, the language
servers start again with it. Where Spack is not found, the
environment has an error or nothing in it is installed yet, a message says so.

"Choose the Spack environment…" (`\rY`) takes one of Spack's named environments
for the project instead (those of `spack env list`), or none; it is remembered.
On another machine all of this is that machine's Spack.

### Patterns of your own

A tool whose messages blit does not read is init.lua's to describe, with
`blit.build.matcher(name, spec)`: a [Lua pattern](https://www.lua.org/manual/5.4/manual.html#6.4.1)
for its lines, and which of the pattern's captures (by number, from 1)
are the problem's `file`, `line`, `col`, `severity`, `message` and
`code` (the tool's own name for it). `file` may instead be the one file
every problem is in (for a tool that names none), and `severity` how bad
each is (`"error"`, the default, or `"warning"`); a captured severity is
an error when it says error, fatal or fail (or is `E` or `F`), a warning
when it says warn (or is `W`), and anything else (`Note`, `UVM_INFO`) is
no problem at all, so that the line is left to the next pattern. With no
`message` the line is the message. `next` is a pattern for the lines
after the first that go on with it (as many as 16): what they capture
fills in what the first did not (a simulator's message, with its file
and line on the line under it), and their `message` goes after the
first's; a problem no line gave a file to is none. The patterns are
made ready once, when init.lua runs (a pattern that is not one is said
so there), and run on the thread that reads the output, before the
built-in kinds, in the order they were given; a line taken by one is
read no further. A line without the pattern's plain text (`"** "`
below, or `UVM_`) costs a search for that text, so a pattern with some is
cheap. A task's output is read with all of them, unless the task names
some (`problems = {"questa", "uvm"}`, in `blit.build.add` or
`.blit/run.json`) or none at all (`problems = "none"`: nothing in its
output is a problem, the built-in kinds' included).

These are for the commercial simulators, which blit does not read itself:

```lua
-- Questa and ModelSim: "** Error: tb.sv(12): (vlog-2730) Undefined variable: 'x'."
-- (also "** Error (suppressible):", and "# ** Error:" in vsim's transcript)
blit.build.matcher("questa", {
  pattern = "^#? ?%*%* (%a+)[^:]*: ([^:(]+)%((%d+)%): (.*)$",
  severity = 1, file = 2, line = 3, message = 4,
})
-- Its run-time messages, the place on the line under them:
-- "# ** Error: Assertion error." then "#    Time: 50 ns ... File: tb.sv Line: 12"
blit.build.matcher("questa-run", {
  pattern = "^# %*%* (%a+): (.*)$", severity = 1, message = 2,
  next = {pattern = "^#%s+Time: .- File: (.-) Line: (%d+)", file = 1, line = 2},
})
-- Xcelium: "xmvlog: *E,UNDIDN (./tb.sv,12|5): 'x': undeclared identifier [12.5(IEEE)]."
blit.build.matcher("xcelium", {
  pattern = "^%w+: %*(%u),(%w+) %(([^,]+),(%d+)|?(%d*)%): (.*)$",
  severity = 1, code = 2, file = 3, line = 4, col = 5, message = 6,
})
-- UVM (any simulator): "UVM_ERROR ./tb.sv(42) @ 100: uvm_test_top.env [SCBD] got 3, expected 4"
blit.build.matcher("uvm", {
  pattern = "UVM_(%u+) ([^%s%(]+)%((%d+)%) @ [^:]*: [^%[]*%[([^%]]+)%] (.*)$",
  severity = 1, file = 2, line = 3, code = 4, message = 5,
})
```

#### Porting CUDA

A task that runs `hipify-clang --print-stats` has its
statistics in a *HIPIFY statistics* tab when it ends (the one tab, filled
again by the next such run): references converted and not, for each file
and all of them, then by API, by kind and by name, those not converted
first. What hipify-clang could not convert it says as clang's warnings,
which are problems at their places as any compiler's are.

"Port the file from CUDA (hipify, shown first)" ports the file in front
with hipify-perl (else hipify-clang) on its machine, and shows what it
would make of it as a diff against the file, in a *HIPIFY* tab, before
anything is changed; in that tab **a** applies it to the file (one change,
which undo takes back as one; not once the file has changed since it was
ported, which is said) and **w** writes it beside the file as
`NAME.hip` and opens that. Either way the result is linted. The file must
be saved first, as hipify reads it from disk.

hipify converts names; it leaves what CUDA's code assumes of the
hardware, which on AMD's GPUs is wrong without a word: a warp is 32
lanes, where a CDNA wavefront is 64. "Look for CUDA's assumptions in the
file (porting lint)" finds them in the file in front, as warnings in the
Problems tab under *Porting lint*, each with its code:

| code | what | why it is wrong on a wave64 GPU |
| --- | --- | --- |
| `warp-32` | `__shfl*(…, 32)` with a width of 32; `WARP_SIZE 32`; `warpSize == 32` | shuffles within each half of the wave; the wave is not 32 |
| `lane-mask` | `0xffffffff` as a `*_sync` or ballot mask | leaves lanes 32 to 63 out; HIP's masks are 64 bits |
| `lane-math` | `threadIdx.x % 32`, `& 31`, `/ 32`, `>> 5` | the lane and the warp's number for a warp of 32 (`% warpSize`, `__lane_id()`) |
| `mask-32bit` | `unsigned int m = __activemask()` (or `__ballot`) | the mask is 64 bits: its top half is lost |
| `popc-32` | `__popc` or `__ffs` of a mask | count 32 bits of it (`__popcll`, `__ffsll`) |
| `compute-capability` | `prop.major`, `prop.minor` | the GPU's own version (9.0 for gfx90a), not a CUDA compute capability (`gcnArchName`) |
| `cuda-arch` | `__CUDA_ARCH__ >= 700` | not defined for AMD's GPUs: the branch is left out (`__HIP_DEVICE_COMPILE__`) |

Comments are left out; each kind is said once a line.

### Problems from a file

**Read the problems from this file…** (in the command search) reads a
file a tool wrote into the Problems tab, as a group of its own under the
file's name after the open runs' (the box that opens files starts at the file in front,
so a SARIF file open in a tab is Enter away; the file is read on a
thread of its own, here or on another machine). It may be:

- **SARIF 2.1** (`g++ -fdiagnostics-format=sarif-file`,
  `clang --analyze --analyzer-output sarif`, Verilator's
  `--diagnostics-sarif`, cppcheck, clang-tidy): each result at its first
  location, its rule as its code, its level as how bad (a `note` result
  is a note of the one before it, as GCC writes them), and its related
  locations (GCC's include chain among them) and code flows (the
  analyzer's path) as its notes. A relative path is from its
  `originalUriBaseIds` folder when the file is there, else from the
  folder of the file read (one made on another machine, or in CI).
- **GCC's JSON diagnostics** (`-fdiagnostics-format=json` and
  `json-file`, GCC 15 and before): each diagnostic, its option as its
  code, its children (and a `note` after it) as its notes; paths from
  the file's folder. A build's log of them (an array for each file
  compiled, make's lines between) is read too.
- **a macOS crash report** (`.ips`): the crash at the program's own
  frame, as an error, why it crashed (the exception, the signal, the
  address) as its message, and the crashed thread's frames as its notes.
- **a folder**: every SARIF file and optimisation record in it, at once.
- **anything else**, a log (a run in tmux, a CI step's, a Vivado log),
  read as a build's output is, from the log's folder.

The bottom line says what it was read as and how many it had. Another
file read, or the next run, takes their place.

### The folder's own tasks

Commands of the project's own (flash the board, program the FPGA, run
the simulation) live beside it in `.blit/tasks.json`, read with the rest
when the folder is looked at (Cmd+R in the Build tab looks again). In a
session of several folders, the Build tab shows the tasks of the folder
the file in front is in, and says whose they are on its first line
([Several folders in one session](editing.md#several-folders-in-one-session)). They
are the Build tab's first tasks, under **Tasks**:

```json
{ "tasks": [
  { "label": "Flash", "command": "esptool.py --chip esp32s3 write_flash 0x0",
    "args": ["build/app.bin"], "kind": "flash" },
  { "label": "Program", "command": "openFPGALoader -b basys3",
    "args": ["build/${fileBasenameNoExtension}.bit"], "kind": "program" },
  { "label": "Simulate", "command": "make sim TOP=${word}", "cwd": "sim",
    "env": { "SEED": "7" }, "long": true, "kind": "simulation" }
] }
```

(A list of tasks alone, as Zed writes it, is read too.)

- `label` and `command` are needed: the command is a line for the shell,
  as written.
- `args`: words put after it, each one word whatever is in it (quoted as
  it needs).
- `cwd`: the folder it runs in, from the project's; `env`: its
  environment, on top of blit's; `problems`: the patterns its output is
  read with, as a task's (above).
- `long`: see below.
- `needs`, `service`, `ready`:
  [what runs first](#tasks-that-need-others-and-services); `watch`:
  [the files it is run again for](#run-a-task-again-when-files-change).
- `kind`: the kind of work it is: `flash`, `program` (an FPGA),
  `synthesis`, `simulation` or `gpu-profile`, shown on its row before its
  command (and given to `BuildStart` and `BuildDone`). A task whose
  command runs Verilator (`verilator --binary`, or the program it built,
  `obj_dir/Vtop`), Icarus (`iverilog`, `vvp`), SymbiYosys (`sby`),
  Vivado's xsim (`xvlog`, `xelab`, `xsim`), Questa (`vsim`), VCS (`vcs`,
  `simv`), Xcelium (`xrun`), GHDL or nvc (their runs) is a `simulation` without
  saying so; as a run of one ends, the waves it
  wrote open (see [Waves](hdl.md#waves)).

A file that is not JSON, a task without its `label` or `command`, or a
`kind` that is none of those is said, as for `run.json`.

**Variables** in a command or its arguments are put in as it runs:
`${file}` (the file in front, or, with a terminal in front, the first
split's file), `${fileDirname}`, `${fileBasename}`,
`${fileBasenameNoExtension}`, `${line}` (the cursor's, from 1), `${word}`
(the word at the cursor), `${selection}` (what is selected; empty when
nothing is) and `${workdir}` (the project's folder). In a project on
another machine the paths are the ones there. Each is quoted for the
shell as the place it is in needs: bare, it is one word (a name with
spaces or quotes in it stays whole); inside `'...'` or `"..."` it is
part of that string. `\${file}` and names that are not these
(`${HOME}`) are left for the shell.

**A long task** (`"long": true`: a simulation, a synthesis, a GPU
profile) has an output tab of its own beside the other runs' terminal:
the next run does not end it or take its place, its row keeps
saying how it goes, and its problems keep their group in the Problems
tab. While it runs the Run button and its row show its time
(`■ Stop Simulate 1:23`, "running… 1:23"), drawn again when a line comes
or once a second while blit is in front (nothing ticks behind another
window). Once it has run more than 10 s, anything that would end
it asks first: Stop, running it again (its last run's tab goes with
it), closing its tab or quitting.

**Events** for init.lua: `BuildStart` as a task of the Build tab starts,
`BuildDone` as it ends. The pattern is matched against the task's name,
and `e.data` has `name`, `kind` and `command`, and for `BuildDone` also
`status` (the exit code; -1 for a run whose tab was closed while it ran,
which ends it with no code to give), `errors`, `warnings`, `stopped` and
`seconds`:

```lua
blit.on("BuildDone", { pattern = "Flash" }, function(e)
  if e.data.status == 0 then blit.notify("Flashed in " .. string.format("%.1f s", e.data.seconds)) end
end)
```

### Tasks that need others, and services

`"needs"` names the tasks that run before this one, in order, each with
what it needs itself; if one fails, the rest do not run. A task that two
others need runs once. A **service** is a task that goes on running
(a server, a database, a simulator that listens): what needs it does not
wait for its end but for its answer.

```json
{ "tasks": [
  { "label": "Migrate", "command": "./migrate.sh", "needs": ["Database"] },
  { "label": "Database", "command": "postgres -D data", "service": true,
    "ready": { "port": 5432 } },
  { "label": "Server", "command": "python3 -m http.server 8080",
    "ready": { "url": "http://localhost:8080/", "timeout": 20 } },
  { "label": "Test", "command": "pytest tests/api", "needs": ["Migrate", "Server"] }
] }
```

`"ready"` says when a service answers (a task with a `ready` is a service
without saying so). All that it names must hold:

- `port`: something accepts connections on that port of the machine.
- `url`: a request to it succeeds (asked with `curl`; its certificate is
  not checked).
- `command`: a line for the shell, run again and again, ends well
  (`pg_isready`).
- `output`: a regular expression that a line of its output matches.
- `file`: that file exists.
- `timeout`: how many seconds it has (60).

A service with no `ready` counts as ready as soon as it has started.

Running **Test** above starts the database, waits for its port, runs
Migrate, starts the server, waits for its answer, and then runs the tests.
The services' rows say "starting…" and "ready" with their time, the
task's row "waits for Server", and the Run button "■ Server, then Test".
A service has an output tab of its own, as a long task has, and is left
running: the next task that needs it uses it as it is. One whose port
answers already (you started it in a terminal) is used too, and blit says
so. If a service ends or does not answer in time, blit says which and why,
and what needs it is not started. Stop, or another task run meanwhile,
calls the waiting off. Stop ends a service without asking first, however
long it has run.

A run configuration (below) takes `"needs"` too, so that F5 or Profile
starts the server its program talks to. On another machine the services
run, and are asked, there.

### Run a task again when files change

**Rerun a task when files change…** (`\rA`) asks which task, then which
files: globs apart by blanks, `**/*.py` for the file in front's kind unless
the task has a `"watch"` list of its own:

```json
{ "label": "Test", "command": "pytest -q", "watch": ["src/**/*.py", "tests/", "!src/gen/"] }
```

`*` is any part of a name, `**/` any folders, `{c,h}` either, a folder's
name all that is in it, and a glob after `!` leaves files out. From then
on the task runs once each time one of them changes, whoever changed it
(blit, a formatter, git). Saves that come together (Save all, a branch
switched) are one run, a quarter of a second after the last of them; files
that change while the task runs give one more run after it. A service is
started afresh instead. A file written again with the text it last
ran for is no change.

Its row says "reruns on" and the globs. **Stop rerunning a task when files
change…** (`\rX`) ends it, and so does quitting. A task that itself writes
a new version of a file it is watched by would never rest: after five runs
in a row that set themselves off, blit stops it and says which file it was.
Folders that tools fill (`.git`, `node_modules`, `.venv`, `target` and such)
are not watched unless a glob names them.

### Build in a clean environment

A build can work only because of your shell: a program in `~/bin`, a
`CPATH` in a `.zshrc`, a file from an earlier build that git ignores. **Build
in a clean environment** (`\rk`) builds what the Run button builds the way
another machine would, and **Run a task in a clean environment…** (`\rK`)
does it for any task, a test for example:

- The project is copied to a temporary folder without what git ignores, with
  your files as they are now, saved but not committed. (With no git, without
  build folders and object files.) The copy is removed after the run, and
  your project is not touched.
- The PATH is the system's own, with `/usr/local/bin` and Homebrew's folder.
- Of your shell's variables only the few that every program expects are
  there (`HOME`, `LANG`, `TERM`, the proxies'), and those the project itself
  sets: `.blit/env`, direnv's and mise's.
- The build starts from nothing: a CMake or Meson project is configured
  first, and the tasks it needs run in the copy too. Its services are
  started as usual.

When it fails, blit says what was hidden, where it can tell: "gentool is in
~/bin, which only your shell puts on the PATH", "config.h is in your
project, but git ignores it", or "MY_SDK is set only in your shell, and
Makefile:12 names it". Its problems are at your project's
files. What the project does need from outside goes into
`.blit/tasks.json`, for everyone who builds it:

```json
{ "clean": { "path": ["~/arm-gcc/bin", "tools"], "keep": ["LM_LICENSE_FILE"] },
  "tasks": [ ... ] }
```

`path` lists folders put before the system's PATH (from the project's folder,
or whole), and `keep` the variables taken from your shell. This is a check for
hidden needs, not a sandbox: programs can still read your home folder.

### just and pixi

A `justfile`'s recipes are listed under **just**, with those of its imports
and its modules (`docs::serve`), without the private ones and those of
another system. A recipe with a parameter that has no default asks for it,
and what you type is split as a shell splits it. A
[pixi](https://pixi.sh) project's tasks (`pixi.toml`, or `[tool.pixi]` in
`pyproject.toml`) are listed under **pixi**. One that only one environment
has runs in it (`pixi run -e lint lint`), and one that several have asks
which. Both are run by the tool itself, so what a recipe depends on runs as
it always does. The rows are there without `just` or `pixi` installed;
running one then says what is missing. Any other task can name one in its
`needs`.

### Run configurations

What to run, with what, lives beside the project in `.blit/run.json`
(made with one to fill in by "Edit the run configurations"; saving it
reads it again):

```json
{ "configurations": [
  { "name": "orbits", "program": "build/orbits",
    "args": ["--steps", "100"],
    "env": { "ORBITS_LOG": "debug" },
    "cwd": ".",
    "build": "Build" }
] }
```

A Python module is run as `python -m` runs it: `"module": "pkg.tool"` in
place of `program` (under F5, debugpy's `-m`). It, and a `.py` file, run with
the [project's Python](python.md#the-projects-python), the one F5 and the
tests have.

`program` and `cwd` are from the project's folder, or whole paths (in a
project on another machine, ones there, and it runs there). `${file}` and
the rest of the [file in front's names](#the-folders-own-tasks) may stand in
them, in `args` and in `env`, for Run and for F5. `args` may also be one
line (`"--steps 100"`), split as a shell splits it. A number or `true` in
`args` or `env` is given as it is written; a `null`, a list or an object
has no text, and is left out and said. `build`, a task of
the Build tab's to run first, may be left out; `needs`, other tasks to run
before it, or [services](#tasks-that-need-others-and-services) to wait for;
`problems` names the
patterns its output is read with, as a task's (above); `crash`, a
firmware's own panic format (see "Crash dumps decoded").
`envFile` names a file of variables (`.env`'s lines: `NAME=value`,
`export`, `#` comments, quoted values) from the project's folder, read
each time the configurations are, under `env` (which wins); one that is
not there is a problem in `.blit/run.json`. VS Code's `launch.json` may
have one too.

**Run with arguments…** (in the command search, `\ra`) runs the
configuration chosen with other arguments, once: it lists those it was run
with last (the configuration's own among them) and "New arguments…", which
asks for a line of them (split as a shell splits it). Its `build` runs
first, as for Run. The last twelve of each configuration's are kept in the
folder's session.

They are the Build tab's first tasks, under **Run**, and the first is the
Run button's: Cmd+Shift+B runs its `build` task, then, if that went well,
the program, in the output terminal. The one chosen is also what
**Debug** (F5) and **Profile** run, with its arguments, folder and
environment (given to the debugger, which the program inherits; to perf
through `env`, to Instruments with `--env`), and the environment the
tests run with.

How F5 debugs it is its `debug`, where it has one (all of it may be left
out):

```json
{ "name": "orbits", "program": "build/orbits", "build": "Build",
  "debug": {
    "adapter": "gdb",
    "arguments": { "stopAtBeginningOfMainSubprogram": true },
    "after": ["set print pretty on"],
    "console": "terminal" } }
```

- `adapter`: the debugger. `"lldb-dap"` or `"gdb"` (`gdb -i dap`, 14 or
  later) for that one, wherever the machine has it; `"debugpy"`; or a
  command line of your own, run by the shell as written
  (`"arm-none-eabi-gdb -i dap"`, or a list of its words). Left out: the
  machine's own, as above.
- `request`: `"launch"` (the default: blit starts the program) or
  `"attach"` (to what `arguments` name: a process, a gdb server; Shift+F5
  then lets it go rather than ending it).
- `arguments`: laid over what blit sends the debugger for the
  configuration (`program`, `args`, `cwd`, and `env`: an object for gdb and
  debugpy, a list of `NAME=value` for lldb-dap), in the debugger's own
  names: yours take the place of blit's, and an object yours and blit's
  both have is merged member by member. So `"stopOnEntry": true` for
  lldb-dap, `"stopAtBeginningOfMainSubprogram": true` for gdb,
  `"justMyCode": false` for debugpy, lldb-dap's `"initCommands"`.
- `after`: commands for the debugger once the session has started (for a
  launch, before the breakpoints are set and the program runs; for an
  attach, once it is attached, to the target it names too, so that
  `monitor ...` and `load` reach the gdb server), each run as if typed at
  its console (DAP's `evaluate`, in its `repl` context): lldb's
  `settings set ...`, gdb's `set ...`, `monitor ...`. What each says, or
  why it could not, is among what the program printed.
- `console`: where the program's input and output go: `"terminal"`, a
  terminal tab; `"debug"`, the Debug tab. Left out: a terminal for a
  program that reads what is typed to it, the Debug tab for others.

A board on a gdb server (OpenOCD's, on port 3333), flashed and halted as
the session starts:

```json
{ "name": "blinky", "program": "build/blinky.elf", "build": "Build",
  "debug": {
    "adapter": "arm-none-eabi-gdb -i dap",
    "request": "attach",
    "arguments": { "target": "localhost:3333" },
    "after": ["monitor reset halt", "load"] } }
```

(gdb's `attach` connects to its `target` as `target remote` would. With
lldb-dap, the same board is `"arguments": { "gdb-remote-port": 3333 }`,
or `"attachCommands": ["gdb-remote 3333"]`. A configuration with a
`board` needs none of this: its [preset](embedded.md#debugging-the-board) says it.)

#### Environments

Sets of variables kept once, beside the
configurations, and laid over whichever configuration runs, so that
validation, a HUD or a trace is a choice rather than a copy of each
configuration:

```json
{ "environments": {
    "validation": { "VK_INSTANCE_LAYERS": "VK_LAYER_KHRONOS_validation",
                    "VK_LAYER_ENABLES": "VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT" },
    "hud": { "MTL_HUD_ENABLED": "1" },
    "frames": { "capture": "metal" } },
  "configurations": [ ... ] }
```

The Build tab's **Environment** row, under Run, chooses one (Enter: none,
then each in turn). Its variables go after the configuration's own `env`
(one of the same name takes its place, as `env` would) for what the Run
button runs, Debug, Profile and the tests. One kind is a capture preset,
`"capture": "metal"`: the program runs with `MTL_CAPTURE_ENABLED=1`, and
*Capture a frame* (Command search) takes one of it, as it runs from the
Run button, with Xcode's `gpucapture` (`gpucapture start -p PID -o
FILE`), into `captures/NAME-DATE-TIME.gputrace` in [the folder blit keeps for the project](install.md#where-blit-keeps-things), and says where.
The program must be using a Metal device; on a Mac only.

The other, `"capture": "rocm"`, is for a HIP program on an AMD GPU: the
Run button runs it with ROCm's rocr-debug-agent (`HSA_TOOLS_LIB` names
`librocm-debug-agent.so.2`, looked for under `$ROCM_PATH/lib` (the
environment's own `ROCM_PATH`, if it sets one),
`/opt/rocm*/lib` and `/opt/rocm/core-*/lib` on the machine it runs on,
after any tools already named), which writes every wave of a GPU fault to
`gpu-dumps/NAME.txt` in [the folder blit keeps for the project](install.md#where-blit-keeps-things) (`.blit/gpu-dumps` of the
project on another machine). When the run fails, or
goes on after a fault (with core dumps off, `ulimit -c 0`, ROCm 10 does not
end it: the next HIP call has the error), that dump opens as a *GPU
dump* tab, as *Open a GPU dump…* would: the waves grouped by kernel,
reason and place, each group a problem at its line (F8). (A GPU tells of a
bad access late: the wave can be a line or two past it.) Of a dump of
more than 64 MB the end is read, as the tab says. For a kernel
that hangs instead, *Dump the GPU's waves* (Command search) sends the
running program SIGQUIT, on which the agent writes every wave there, and
opens that dump the same way (on Linux, where the agent is); if no kernel
was on the GPU at that moment, that is said. Debug runs
without it, since rocgdb does the agent's work there. A configuration
whose own `env` runs the agent (`HSA_TOOLS_LIB`, and
`ROCM_DEBUG_AGENT_OPTIONS` with `--output=FILE`) has its dump opened the
same way.

### Another editor's tasks and launch configurations

A folder with VS Code's `.vscode/tasks.json` or `.vscode/launch.json` (as
STM32Cube's, ESP-IDF's and PlatformIO's extensions write them) has them
in the Build tab too, under **VS Code**: each task a task (a shell task's
command as a line, a process's words quoted, `options.cwd` and
`options.env`, all of its `dependsOn` run first, one with no command of its own being
just those; one with `isBackground`
is a [service](#tasks-that-need-others-and-services), ready once a line
matches its problem matcher's `endsPattern`), and each launch
configuration a run configuration F5 debugs: `cppdbg` with gdb (its
`miDebuggerPath`, `-i dap`; a `miDebuggerServerAddress` is a target
attached to, `setupCommands` run once it has; `MIMode: lldb` is
lldb-dap), `lldb` (lldb-dap), `debugpy` and `python` (a `program`, or a
`module` run with `python -m`), and `cortex-debug`
against an `external` server (`gdbTarget`, `gdbPath`, its `svdFile` for
the Peripherals tab); its `preLaunchTask` runs first. One that attaches
goes to its `processId` (or a debugpy's `connect`), its `program` named
too. They are read as VS
Code reads them: comments and trailing commas, the platform's own part
(`osx`, `linux`) over the rest, `${workspaceFolder}`,
`${workspaceFolderBasename}`, `${userHome}`, `${env:NAME}` filled in (the
last two from the machine the folder is on), and
`${file}` and the rest of the file in front's at run time. A task that
names `${input:...}` or `${command:...}`, or a configuration of a
debugger blit has not or with no program, says so on its row and is not run.

They are not yours, so none runs before the folder is trusted: the first
time one is run, debugged, profiled, or built before something that needs
the build, blit asks. The box shows what it runs, and names what else
trusting the folder lets run (its hooks, its `.gdbinit`). Until then a
terminal does not have their variables either
([The shell's environment](editing.md#the-shells-environment)). blit remembers
the answer for that folder (and those in it) on that machine, in its cache
(`trusted-folders`). A folder's `.blit/tasks.json` and
`.blit/run.json` wait the same way until the folder is trusted (see
Trusting a folder in plugins.md).

## Tests

The side panel's **Tests** tab lists the project's tests, found on a
thread: CTest's in every build folder that has been configured (the
project's own folders, and one level into `build*`, `cmake-build*` and
`out`, as a preset's `build/debug`; so the
GoogleTest, Catch2 and doctest tests registered with it too:
`ctest --show-only=json-v1`), and pytest's (`--collect-only`; `-m
pytest` of the [project's Python](python.md#the-projects-python), so its
`.venv`'s or `uv run`'s; with none, the `pytest` on the PATH, else
`python3 -m pytest`), Rust's ([cargo test or
nextest](rust.md#tests)), [Go's](#gos-tests), [Bazel's test targets](#bazel), and [Vitest's and Jest's](typescript.md#vitest-and-jest)
(each package's own runner, from its `node_modules`), and a compiler's
[lit, FileCheck and DejaGnu suites](compiler-tests.md), and [hardware
tests](hardware-tests.md) (`*.hw.lua`), once for each board. A Build tab task that runs the tests (`make
test`, `make check`, `npm test`: one whose name ends in "test", "tests"
or "check", not CMake's or Python's, whose runners list theirs) is an
entry of its own, under "Build tab": running it runs the task, and it is
marked by how the task ended. A GoogleTest, Catch2 or doctest program
that CMake builds and no `add_test()` runs is asked for its tests too,
where its name or a source's has "test" or "spec" in it. They are
grouped by build folder and by file, each with how its last run went: a
tick, a cross with the failure's message before its name (a long name is cut to
make room for it) and its time after, a dash for one skipped, a dot
for one not run. Where none are found, the tab says what pytest (or the
Python) last said. Where a build folder has been configured and ctest is
not installed, the tab says so (`ctest is not installed on this Mac`),
above pytest's tests when it found some.

Where the project's Python has no pytest, its **unittest** tests are
listed instead, under a heading that ends in "(unittest)": those in
`test*.py` files, looked for by unittest's own loader. They run with that
Python alone, one, some or all, are marked as each ends, debugged, and
run with coverage, as pytest's are. A file that cannot be imported is
said, with why. What pytest itself does (fixtures shown as a graph,
replayed properties, `blit.opt.python.pytest_args`) needs pytest.

![the Tests tab: pytest's tests run, one failing, with what it said](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/tests.png)

Enter, or a double click, runs the test chosen (on a file of the coverage, it opens the file), **a** all of them,
**f** the failed ones again, **v** shows its failure (below), **o** opens the file at the line it failed at, **u** runs
it many times, until it fails ([below](#run-a-test-many-times)),
**r** replays a property-based test's
[failing case](#replay-a-propertys-failing-case),
**e** reviews the [expected files](#expected-files) the failed ones no longer agree with, **w** shows its waves (below), **d** debugs a CTest test (its own command,
as CTest has it), a Rust or Go test (its program built first), a pytest test (under debugpy: see
[Debugging](debug-and-profile.md#debugging)) or a Vitest or Jest test (under js-debug), **c** runs them all with coverage, **v** shows a
failed test's values in a tab of their own (for a matlab.unittest
comparison such as `verifyEqual`: the elements that differ, as its failure
table lists them or as found from the Actual and Expected values, then
those values, then what the report said; for another, what its report
said, whole), and Cmd+R looks for them again. The commands "Run the tests", "Run the failed tests again",
"Run the test at the cursor" and "Debug the test at the cursor" do the
same from anywhere. "Run the tests in this file" (`\ r I`) and "Run the
tests in this class" (`\ r Q`) run every test of the file in front, or of
the class the cursor is in ([below](#a-files-tests-and-a-classs)). "Run the tests the change touches" (`\ r g`) runs only
those that what changed since the last commit reaches: the files git
says changed (and new source files), a C or C++ source's own header with
it, every file that includes or imports one of those however indirectly,
and the tests defined in them. A change to `core.py` runs the tests whose
files import a module that imports it, and none of the others. A run goes to the output terminal, where its output
shows, after the folder's build where it has one (as F5's: below), and
only if that went well; each runner writes a JUnit report, read when it ends (a module
pytest could not collect, which stops its run, is said, with why). Where
a test is defined (`TEST(A, B)`, `TEST_F`, `TEST_CASE("x")`, `SCENARIO`;
`describe`, `it` and `test` with a name; `def test_x`, in a `Test` class or not: each its own, though a module and
its class have one of the same name) its mark beside the line number
shows how it went (an open triangle, not run yet), and a click on it runs
it; the bug after it debugs it (as does Option-click on the first). A
parametrised test's mark is all its cases' (GoogleTest's `TEST_P` and
`TYPED_TEST`, Catch2's `TEMPLATE_TEST_CASE` too), a cross if one failed,
and they all run, or are debugged in one go. A GoogleTest, Catch2 or
doctest test written since its program was built, or whose program never
was, has both buttons as well: the folder is built first, then that test
is looked for and run. Two programs with a test of the same name are told
apart by the sources CMake says each is made from. The test at the cursor is the one defined nearest above it
("No test here" if that is not one the runner has). A run
asked for before the tests are found runs once they are; opening a file
with tests in it looks for them. In a project on another machine they
are found and run there, and the reports are written in blit's cache
there and read back (on a thread) when the run ends.

How each test went is kept in blit's state, for each project and each of
its build folders, and is there again when the project is opened next: the
marks, the failures and what they said, as the last run left them (nothing
is run to check that they still hold). The results of the last 100,000
tests are kept, 32 MB of them. Only a test that nothing but a task's output
names is not: running the task lists it again.

pytest's results come as each test ends, not only when the run does: blit
gives pytest a small plugin of its own (`-p`, written to blit's cache, and
on another machine there) that says each test's outcome to the terminal
as it ends, so the tab's marks and the marks beside the line numbers move
while the run goes on, and a failure is put at the line it failed at
(its assertion's, in the test's file) in the file and in the Problems
tab, with its message. In the tab a test class's tests, and a
parametrised test's cases, are a level in under it, each case with its
own mark. "Test on each save" (again: no longer) runs them again
whenever a file in the project is saved: those that failed in the last
run, else all that it ran. `blit.opt.python.pytest_args` adds words of
your own to each pytest run (`"-x --tb=short"`, `"-k 'not slow'"`, `"-p
xdist -n 4"`), after blit's and before the tests' ids; a test debugged
(**d** in the tab, "Debug the test at the cursor") gets them too, after
blit's `-x -q`.

### Go's tests

A folder with a `go.mod` has its tests listed by package, with
`go test -list`: each `Test`, `Example` and `Fuzz` function (a fuzz test
runs its seeds). In a workspace (`go.work`) they are those of all its
modules. They run with `go test -v -count=1`, and are marked once their
package is done. A failed one shows what it logged, and what its subtests
did, by their names; each of those lines is a problem at its place, and so
is a panic at the first line of yours in its trace. A benchmark is not a
test here. **d** builds the package's test program with no optimisation, in
Go's own build cache, and runs that test alone in the debugger. What a
Build tab task prints of `go test` is read the same way.

### A file's tests, and a class's

"Run the tests in this file" runs what the file in front defines, and no
other file's. "Run the tests in this class" runs the innermost class around
the cursor that has tests. What that is depends on the runner:

| Tests | The class |
|---|---|
| pytest, unittest | the Python class, with the tests it has from a base and its nested classes' |
| GoogleTest | the suite of the test at or above the cursor, or the fixture the cursor is in |
| Catch2, doctest | the fixture (`TEST_CASE_METHOD`, `TEST_CASE_FIXTURE`) |
| Go | a testify suite: on one of its methods or its type, the test in that file that calls `suite.Run` with it. Go has no classes of its own |
| Cargo | the module, `mod tests` say |
| Vitest, Jest | the `describe` |

Where there is none, blit says so and runs nothing. Tests written since
they were last listed are looked for first, a C++ library's once their
program is built.

### A failure as a diff

**v** on a failed test, or "Show the test's
failure" (`\` r F: the failed test at the cursor, else the one chosen,
else the first), opens a tab with the two values its assertion compared,
as its report says them: pytest's `assert L == R`, unittest's `X != Y`,
Jest's "Expected" and "Received", Vitest's "expected X to be Y",
GoogleTest's "Expected equality of these values" (each expression and
what it is) and its older "Actual / Expected", Rust's `left:` and
`right:`, Catch2's "with expansion",
numpy.testing's `x:` and `y:`, pandas' `[left]` and `[right]`. Two short
values are each on a line, under each other, the part where they differ
lit; longer ones, or values over several lines (a long list or dict a line
an item), are a line diff, `-` the first's and `+` the second's. The
failure's whole text (the traceback, what the test printed) is below.

"Go to the line where the test failed" (`\` r O: of the same test "Show the
test's failure" would show), and **o** in the Tests tab for the one chosen,
open the file there: at the line a pytest test's own file stopped at, a
Vitest or Jest test's, a check's of a compiler's suite, else at the first
place in what the test printed that is a file (GoogleTest's `file:line:
Failure`, an assertion's).

### Expected files

A test that compares what it made with a file (a golden file, a snapshot)
fails when the output changes, rightly or not. **e** in the Tests tab, or
"Review the changed expected files" (`\` r E e), shows every such change as
one diff in a tab, and nothing is written until you accept it:

- **y** accepts the change the cursor is on (on a file's heading, all of
  the file's), **n** rejects it, and the cursor goes to the next one;
  **Y** and **N** decide all that are left. The `[Accept]` and `[Reject]`
  beside each change, each file and at the top do the same.
- **u** takes the last decision back, as often as there are any.
- **]** and **[** go to the next change and the one before, Enter to its
  place in the expected file, and **r** runs those tests again.

In a snapshot file (syrupy's, Jest's, Vitest's) a change is one test's
snapshot, by its name; in any other file, each run of lines that differ. A
file that does not exist yet, one the tests no longer write, and one that is
not text are each one change. A file that something else has changed since is
left alone, and said.

The changes come from two places. What a test left beside its expected file
is one: `x.received.txt` for `x.approved.txt`, insta's `x.snap.new`,
`x.txt.actual`, an `actual/` folder beside `expected/`. It takes the expected
file's place when accepted, and is taken away once all of its changes are
decided. The other is the failed tests, run once more and told to write their
expected files; the files are then put back as they were (also when the run
is stopped) and what they became is the diff. How they are told:

- pytest: the option its own `--help` names for it (`--snapshot-update` of
  syrupy and pytest-snapshot, `--force-regen` of pytest-regressions, a
  `conftest.py`'s `--update-golden`).
- Any other test, and pytest too: an environment variable the project's own
  code reads, such as `UPDATE_GOLDEN` or `REGENERATE_SNAPSHOTS`, set to 1.
- Vitest and Jest: `-u`. Rust's insta: `INSTA_UPDATE`.
- `blit.opt.test.golden_update` says it where none of these is found:
  `"RENEW=yes"` is a variable, `"--rewrite"` an option of pytest's or of a
  test program's.

Files count as expected ones by their folder (`golden`, `__snapshots__`,
`expected`, `testdata`, `approved`, `baseline`, `reference`, `fixtures` and
the like), by their name (`*.golden`, `*.expected`, `*.snap`, `*.approved.*`)
or by being in git: a tracked file such a run changes is put back and shown
too. `blit.opt.test.golden_files = {"tests/data/*.txt"}` adds more.

### In the tab

Up and Down go through the tests and their headings
(a build folder, a file, a class): Enter on a heading runs every test
under it, Left shuts it and Right opens it again. / shows only the
tests whose name has what is typed, Shift+F only those that failed,
Shift+N only those not run, Shift+P only those that passed, Shift+L only the
[flaky](#run-a-test-many-times) ones (again: all). Shift+S lists the slowest first,
in one list with each test's time before it and its file after (again: under
their files). That order, one of those filters and what is typed go together:
the slowest flaky tests with "sync" in their name. Esc shows them all again. s stops a run
under way (again: kills it), and one run is had at a time. CTest runs
its tests at once, as many as the machine has cores
(`CTEST_PARALLEL_LEVEL` where it is set; `blit.opt.test.jobs = 1` runs
them one at a time). A run of several runners (CTest and pytest, say)
fails if any of them failed, not only the last. A CTest test is debugged
in its `ENVIRONMENT` (and `ENVIRONMENT_MODIFICATION`), past a launcher
(valgrind, env, timeout) in front of its program.

![tests run from the Tests tab, the failure in Problems, and Enter going to the line where it failed](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/testrun.webp)

### Run a test many times

A test that fails once in a while (a race, a deadlock, a test that depends
on its order) is found by running it again and again. **u** in the Tests
tab, or "Run the test many times…" (`\` r u), does that to the test at the
cursor (or the one chosen in the tab). One question asks how:

| Way | What it is for |
|---|---|
| One at a time | the test as it runs alone |
| Many at once | sooner: the runs take turns on the cores, and wait for each other |
| Under rr | each run recorded, its threads scheduled at random (rr's chaos mode), and the failing one's recording kept to replay. A C or C++ program's own tests or CTest's, on Linux, on this machine |

The way used last is the first in the list, and each says beside it what it
would do. To change that, type it instead of choosing a row, for example
`20 runs, 8 at once, count every failure`:

| Part | What it sets |
|---|---|
| `1000 runs` | how many times the test is run |
| `one at a time`, `1 a core`, or `8 at once` | how many run beside each other; more than one a core makes them wait for each other |
| `under rr` | each run is recorded |
| `4 busy` | processes that only load the machine while the tests run |
| `60 s each`, or `2 min each` | a run still going after so long is stopped, and has failed (a deadlock) |
| `stop at first failure`, or `count every failure` | when to stop |

A part left out is as the list has it for that way (but for the busy
processes: none, unless the line has them). Before any answer,
`blit.opt.test.max_runs` (100) is how many runs one at a time and under rr
make, and `blit.opt.test.stress_runs` (1000) and `stress_jobs` (0: one a
core) are for many at once. `stress_seconds` (60) is the longest any run may
take, or ten times what the test last took where that is more.

With no test there, the same question is asked of the program F5 debugs; with
both, the program is the list's last row.

Each run has a seed, the next number after the run before it. GoogleTest,
Catch2, doctest, Vitest and Jest are given it as their own argument,
proptest and Python's hash order in the environment, and pytest through a
small plugin of blit's that seeds `random`, NumPy, Hypothesis and
pytest-randomly. A test that draws its own numbers can read
`BLIT_TEST_SEED`.

Each run also has a temporary folder to itself (`TMPDIR`, `TMP`, `TEMP`,
`TEST_TMPDIR`, and pytest's `tmp_path`), taken away as soon as the run
ends. A CTest test is run by ctest on a copy of its entry, so its
properties (`WILL_FAIL`, `PASS_REGULAR_EXPRESSION`, `ENVIRONMENT`…) judge
it as always. Its fixtures are set up once before all the runs and
cleared up after them. One that CTest runs alone (`RUN_SERIAL`,
`RESOURCE_LOCK`) is offered one at a time first.

Some tests only their own runner can run, in one folder: an HDL runner's, a
formal run, a compiler's suite, tests of several programs chosen together.
Those are run one at a time alone, without a seed of their own, and the
list says why. A test on a board has nothing to ask: it is run
`max_runs` times, one after another, until it fails.

The runs are counted in a tab as they end: how many failed, that as a
rate, and the range the true rate is in with 95% certainty. Under it are
the failures, one group for each cause, each with its seed and its run. Two
are of one cause if they name the same line and say the same but for paths,
hexadecimal numbers, times and other numbers, the rule that
[regressions](hdl.md#regressions) group by too. On a failure's line:

| Key | |
|---|---|
| Enter | run that seed once more, its output in the terminal; the line then says whether it failed again |
| x | run that seed as many times as before: how often it alone fails |
| d | debug the test with that seed |
| v | show what that run said |
| r | replay its recording in the debugger (a run under rr; the first five failures' are kept) |

**s** stops the runs, **a** runs it all again, and **e** asks how first. A seed
fixes what the test draws, not what the threads do, so a race may need
several runs of its seed: that is what **x** is for.

All of it is one of the [recent runs](#recent-runs), with every failure's
seed and output and rr's recordings, and stays there after blit is closed.
There, **o** opens this tab again as it was, with its keys, and Shift+R makes
the same runs again with the same seeds. The recordings count toward
`blit.opt.build.results_mb`; one there is no room for stays in blit's cache,
where "Replay an rr recording" lists it. (A recording holds all that the
program had in memory, its environment with it.) A test that failed in some of its
runs and passed in others is marked *flaky* in the Tests tab, as is one that
passed after failing with nothing saved in between.

Stopping, by **s**, by the first failure or by closing blit, ends every
process the runs started, those in a session of their own included. On
another machine the runs, their folders and their processes are there. A
test only a task can run is not run many times: blit says why.

#### On-target tests and other reports

"Read test results from a JUnit
report…" reads a JUnit XML file into the tab, listing its tests under the
file's name. Examples are the report from `pio test
--junit-output-path`, Zephyr's twister, or a board's test runner. blit
remembers the report and reads it again after any task's run that
changes it, so a task that runs the tests on the board updates the
marks. Twister's own report (`twister-out/twister_report.xml` in the
folder) is read whenever a run writes it, without being asked.
Running such a test from the tab says what wrote the report, since blit
cannot run those tests itself.

#### Coverage

"Run the tests with coverage" runs them, then reads what
they ran. For C and C++ that is GCC's gcov, over a build folder built
with `--coverage` (`-DCMAKE_CXX_FLAGS=--coverage`; its old `.gcda` files
are cleared first, and the gcov is the one beside the compiler CMake
chose; with Clang, Apple's included, a build with
`-fprofile-instr-generate -fcoverage-mapping` has each test's profile
merged with `llvm-profdata` and exported as lcov with `llvm-cov`, from the
PATH or else Xcode's, and one built with `--coverage` is read through
LLVM's gcov's text); for Python, coverage.py, with the same Python as pytest
(and the run configuration's environment). Lines that ran have green
numbers and lines that did not red, while the file is as it was then; the
Tests tab lists each file's share, Enter opening it, and "Show or hide
coverage" switches it. On another machine the build folder's compiler is
read there first, and a run asked for while that is on its way is not
started again.

![pytest's coverage: lines the tests ran in green, those they did not in red, and each file's share](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/coverage.png)

MATLAB's tests run with coverage through matlab.unittest's
`CodeCoveragePlugin`, over the folder the tests are in (or the one above
it, where that is `tests` or `test`), written as Cobertura's XML; the test
files themselves, which it counts as code, are left out.

"Load coverage from a file…" shows coverage made elsewhere (in CI, by
another tool) as a run's is: an lcov tracefile, Cobertura's XML
(coverage.py's `coverage xml`, gcovr's `--cobertura`, MATLAB's), gcov's
JSON or its text (`.gcov`), or coverage.py's JSON, here or on another
machine, the project's own files of it.

### Locate the fault

"Locate the fault (each test alone, with coverage)"
(`\` r L) runs each test that coverage can be read for, one at a time:
CTest's, pytest's, and a test program's own. It reads what each one ran.
Each line then gets an Ochiai score, *ef* / √(*F* × (*ef* + *ep*)). Here
*ef* and *ep* are the failing and passing tests that ran the line, and *F*
is all the failing ones. A line that only the failing tests ran scores
1.00. A line that every test ran scores less. The line numbers show the
result as a heat: red for the most suspect lines, amber and blue for less.
A "Most suspect lines" tab lists the top ten, each with its score and how
many failing and passing tests ran it, and the Tests tab lists the files
they are in. It says how many tests it used. More than 200 are not run:
those that failed last come first, and it says how many it left out. The
build needs coverage, as for "Run the tests with coverage". A fault that
one test alone shows, as when every test runs the same lines, gets no
clear answer. More tests, each covering less, give a sharper one. **s** in
the Tests tab stops all of it: the rest are not run, and nothing is scored.

### The lines only one test runs

"Show the lines only this test runs…"
(`\` r o) takes the test at the cursor (or the one chosen in the Tests
tab). It asks what to compare that test with: another test, or all the
others. Each test runs alone with coverage. The lines the first test ran
and the others did not are numbered in the accent colour and listed in a
tab. Those lines are its feature's own code, a place to start reading
when changing what it tests.

### Property-based tests

A pytest run from the Tests tab sets
`HYPOTHESIS_EXPERIMENTAL_OBSERVABILITY`, so Hypothesis writes each test
case it tries to `.hypothesis/observed/` in the project. Afterwards blit
reads the cases from that run. Beside each property in the Tests tab, it
shows how many cases ran, how many differed, and how many gave up (an
`assume()` or a filter turned them away). "Show the property-based tests'
statistics" (`\` r h) opens a report. It lists each property's cases by
phase, and its `event()`s as a histogram with each one's share of the
cases. It also lists each `target()`'s highest value, and how often each
`assume()` held. It warns when more than a tenth of the cases gave up, or
when fewer than nine in ten differ, since a strategy like that tests less
than it seems to. `blit.opt.test.hypothesis_stats = false` leaves
observability off. On another machine, the run's time is this machine's
clock, so a clock far off there can miss cases.

### Replay a property's failing case

When a property-based test fails, its library prints the case it failed
on. blit reads that case from Hypothesis (Python) and RapidCheck (C++).
"Show the test's failure" lists it above the output.

"Replay the property's failing case" (`\` r p r), or **r** in the Tests
tab, runs the test at the cursor on that case alone, which fails the same
way every time. blit says whether it failed as before, failed in another
way, or passes now. Since one case says nothing about the others, a test
whose case passes is shown as not run. With several failing cases, blit
asks which. "Debug the property's failing case" (`\` r p d), or **Shift+R**,
runs the same case under the debugger.

Under pytest, blit's plugin turns on Hypothesis's `print_blob`, so each
failure ends with the exact case (`@reproduce_failure(...)`). Where the
output has only a seed, the replay uses that seed. A case can be replayed
only by the version of Hypothesis that found it, and only while the test
still draws the same data. If not, blit says so. For RapidCheck, blit sets
`RC_PARAMS` to what the program printed, or to its seed.

"Save the failing case as an example" (`\` r p e) writes a Hypothesis case
above the test's `@given` as an `@example`, so every later run tries it
first. It adds the imports it needs, and one undo takes it all back. It
refuses, with the reason, a case that is not code, such as an object
printed by its address, data drawn while the test runs, or the steps of a
state machine. RapidCheck has no way to keep a case beside its property.

### The tests' fixtures

"Show the tests' fixtures" (`\` r y) draws what the tests need set up
first: a box for each fixture, with an arrow to each fixture that needs
it. A box shows the fixture's scope, how many tests use it, and what it
cost in the last run from the Tests tab. A red box took a fifth or more of
the time spent on fixtures, and an amber one a twentieth. A fixture's cost
is its own setup and teardown, without the fixtures it needs. Before any
run, the graph is there without costs.

Choosing a box says which files use the fixture, and Enter goes to where
it is written. **t** opens a table of all fixtures. Below the table, blit
names the costly fixtures that were set up many times, and how much a
wider scope could save. The graph is drawn again after each run.

It covers pytest's fixtures, including those of plugins and `conftest.py`
files, and CTest's (`FIXTURES_SETUP`, `FIXTURES_CLEANUP` and
`FIXTURES_REQUIRED`). Under pytest-xdist each worker sets up its own
fixtures, and their costs are added up.

### Reduce a failure

"Reduce this failure…" (`\` r z) makes the file in
front as small as it can be while a command still fails the same way. It
first asks for the command, filled in from the failed test: its pytest
node, or its CTest test after a build. It then asks for text the output
must have, filled in from the test's message (with none, any failure
counts). blit writes an interestingness script from the two. A candidate
counts if the command exits with an error and its output has the text.
The reduction runs in a terminal. A C or C++ file uses C-Vise and a
SystemVerilog file uses sv-bugpoint, where they are installed. Anything
else, or where they are not installed, uses delta debugging over the
file's lines (ddmin). Each candidate is written over the file and tried.
The file is put back as it was however the run ends, even when it is
stopped. What is left is written beside it as FILE.reduced and shown
against the original in a "Reduced" tab. When the file as it is doesn't
fail that way, it says so and reduces nothing. It works on this machine's
files only.

A CTest test that is a GoogleTest, Catch2 or doctest program (registered
whole, with `add_test`) is listed as its own tests, as the program lists
them (`--gtest_list_tests`, `--list-tests`, `--list-test-cases`); each
runs alone by the program's own filter, and the program's JUnit report
says how each went.

A task of the [Build tab](#building)'s that runs a GoogleTest, Catch2,
doctest or Unity program (or CTest) marks its tests here as its output
says how each went: the folder's CTest test of that name, or one listed
under the task's name and its framework ("make test (GoogleTest)") if no
runner here has it. Catch2 and doctest name only the tests that failed or
were skipped, unless told to say more (Catch2's `--durations yes` names
each, doctest's `-s` each assertion's). Running one of those (Enter, a
click on its mark) runs its task again; with tests of the runners here,
they run and it is left out.

### Mutation testing

"Run mutation testing (mutmut, mull)" (`\ r m`)
changes the code on purpose, one small change at a time, runs the tests
on each change, and shows which changes no test noticed. Coverage only
says a line ran; a surviving change means the tests ran that line without
checking what it does. In a Python project (one with a `pyproject.toml`,
`setup.cfg` or `setup.py`), it runs `mutmut run` in a terminal: the mutmut
installed for the project's Python, else the one on the PATH or in
`.venv`/`venv`. Configure mutmut as usual, under
`[tool.mutmut]`. Elsewhere, it runs mull's `mull-runner` on the run
configuration's program, which must be a test built with mull's compiler
plugin (`clang -fpass-plugin=mull-ir-frontend-N`); mull writes an Elements
report. Each surviving change becomes a warning on its line, showing what
the line was changed to. A change no test reaches at all becomes a note.
A page scores the tests (the share of changes they caught) and gives each
survivor's change, the tests that ran its code, and per-file counts. "Show
a mutation report (Stryker, mull)" (`\ r M`) opens any
mutation-testing-elements JSON the same way: the one in front, or
Stryker's `reports/mutation/mutation.json`. (Tested with mutmut 3.10 and
a StrykerJS report; mull itself was not run here, only the schema it
writes was read.)

### Fuzzing

"Fuzz a target…" (`\ C F`) lists the project's fuzz targets: the
programs in its build folders (`build*`, `cmake-build-*`, `out`) that
have libFuzzer's entry point, `LLVMFuzzerTestOneInput`, built with
`-fsanitize=fuzzer` (libFuzzer) or with AFL++'s `afl-clang-fast` (run by
`afl-fuzz`). It asks how long to fuzz the one picked (seconds, or with a
unit: `10 min`, `2 h`; 0: until it is stopped) and runs it in a terminal. Its corpus is the project's
(`fuzz/corpus/NAME`, or one it has already under `fuzz/NAME/corpus`,
`corpus/NAME` or `NAME_corpus`), so each run starts where the last left
off; `fuzz/seeds/NAME`, if there is one, is read as well and never
written. What crashed it is kept in `fuzz/crashes/NAME` (AFL++'s whole
output in `fuzz/afl/NAME`). A sanitizer's report goes into Problems as
any run's does. When it ends, a page says how many runs it made, how far
its coverage grew and when, and lists each input that crashed it, leaked,
or ran out of time or memory. "Debug a fuzzing crash…" (`\ C G`) lists
those inputs and runs the target on the one picked in the debugger.

## New projects

The start screen's **New project** tab (`p`, or Ctrl+Tab) makes a project
from a form; once the start screen has gone, Cmd+Option+N (or "New
project…" in the command search) brings it back in a tab of its own. The
form has its kind, name, location (any folder, or `ssh://host/...` to
make it on another machine), whether it is a git repository, and the
kind's own choices. Up and Down move, Left and Right (or Space) change a
choice or a switch, Enter types into a line or looks up libraries, and
Cmd+Enter (or Enter on Create) makes it. Under the chosen row, set in a
little, is what that row is for (a kind's description, what a choice
does). Under the form it says which
files it writes and what it runs once they are written. Creating happens on
a thread: Create says *Creating…*, the form keeps answering, and the main
file opens when the project is made; one that cannot be made says why on
the form's bottom line. On another machine a Libraries row says
*Looking…* until what the machine has has come, and Enter there opens the
search when it does.

![the New project form](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/newproject.png)

| Kind | What it is | Its choices |
|---|---|---|
| C++ | CMake | program or library (static, shared, header-only), standard, libraries from vcpkg, tests (CTest, Catch2, GoogleTest, doctest: from vcpkg, or fetched by CMake where vcpkg is not installed), warnings, sanitizers, release tuning, link-time optimization, OpenMP, a Python module of the library (pybind11 or nanobind, fetched by CMake), generator, presets, install rules (`find_package(NAME CONFIG)` finds it once installed), clangd, clang-tidy, clang-format |
| HIP | CMake with `LANGUAGES HIP` | program or library, GPU targets (those of the machine's GPUs, from `rocm_agent_enumerator`), standard, ROCm libraries (those installed), host libraries from vcpkg, GPU tests (skipped where there is no GPU), sanitizers, a rocprofv3 script for a program |
| C | CMake, Meson or make | program or library, standard, libraries from vcpkg (CMake) or pkg-config, tests, warnings, sanitizers, hardening |
| Python | uv or pip | application, library or script (PEP 723), Python version, layout, build backend, dependencies and dev dependencies from PyPI, a command, pytest or unittest, Ruff, a type checker |
| Verilog | RTL and a testbench, no board: make | SystemVerilog or Verilog, Icarus Verilog, Verilator or Vivado's xsim (run in `build/`), waves (a VCD), Verilator's lint |
| FPGA | a board of AMD's, Lattice's, Gowin's or Intel's, its toolchain, make | the board ([63 of them](fpga.md#the-boards-blit-knows)), for an Artix-7 what builds it (Vivado, or yosys and nextpnr, which have no XC7A15T), its peripherals (switches, LEDs, buttons, the 7-segment display, the USB-UART, VGA, a Pmod port: those it has), SystemVerilog or Verilog, a testbench run by Icarus Verilog, Verilator or Vivado's xsim, Verilator's lint |
| STM32 | STM32H743 firmware, CMake with Arm's GCC | the LED's pin, flashed through the DFU boot ROM (dfu-util) or an ST-LINK (probe-rs), clangd |
| ESP-IDF | Espressif's IDF | the chip (ESP32-S3, ESP32, ESP32-C3, ESP32-C6), clangd |
| Arduino | a sketch, arduino-cli | the board ([those Arduino's cores have](embedded.md#the-microcontroller-boards-blit-knows)), clangd |
| PlatformIO | Arduino's libraries, built by PlatformIO | the board (those PlatformIO has), clangd |
| Zephyr | a Zephyr application, west | the board (Zephyr's name for it), clangd |
| MATLAB | a package, `buildtool` | tests (`functiontests`), code checks, a run configuration |
| FreeRTOS | FreeRTOS on QEMU's mps2-an385 (a Cortex-M3), CMake with Arm's GCC, the kernel fetched by CMake | two tasks and a queue, debugged under QEMU with the Kernel view and the fault report (no board needed), clangd |

Headers go in `include/NAME/`, sources in `src/`; a program is a library
of what it does and a small `main`, so its tests have something to link.
Flags are a target's own (never global), and a CMake project has presets
(debug with the sanitizers, release, and ci with warnings as errors; a
HIP project's release comes first, the one it configures, builds with the
Run button and points `.clangd` at).
Once the files are written blit runs `git init` and the configure (or
the venv, or `uv add`) in the Build tab's output terminal, opens the main
file, and makes the folder the working folder.

### Verilog without a board

A Verilog project is a counter in `rtl/`
and its testbench in `tb/` (it counts, holds, wraps and resets, and says
`PASS`, or each check that failed), a Makefile (`make` runs the
testbench, `make lint` Verilator's lint) and a **Simulate** task in
`.blit/tasks.json` of kind `simulation`, so the VCD the testbench writes
opens in a wave tab as it ends.

### The boards' kinds

An FPGA project is for the board chosen, and its
top module has a port for each of the board's peripherals ticked (a
peripheral the board has not got is not offered): the switches on the
LEDs, the last blinking once a second (buttons flip their switches'
LEDs, or are on the LEDs where there are no switches); the seconds
counted in hex on the 7-segment display, a digit at a time; what comes
in on the USB-UART sent back out; colour bars on VGA (640x480 at 60
Hz); the seconds on a Pmod port's eight pins (JA, the Zybo's JB). LEDs
and buttons that are on at 0 are turned round in the top, so 1 is on in
the design. The Board row steps with Left and Right; Enter, or typing,
searches the boards by name or part.

The board's pins are in the kind of file its toolchain reads, as its maker's
own files have them, each with its voltage, and with the clock's
frequency:

| Board's FPGA | Pins | `make` builds with | Bitstream |
|---|---|---|---|
| AMD 7 series | `constraints/BOARD.xdc` | Vivado, from `build.tcl` (`VIVADO=...` for another) | `build/top.bit` |
| AMD Artix-7, built with "yosys, nextpnr" | `constraints/BOARD.xdc` | yosys, nextpnr-xilinx and Project X-Ray's packer ([openXC7](https://github.com/openXC7)); `OPENXC7=...` is where they are. An industrial part (`xc7a35ticsg324-1L`) is built as its commercial fellow, the one openXC7 names | `build/top.bit` |
| Lattice iCE40 | `constraints/BOARD.pcf` | yosys, nextpnr-ice40, icepack | `build/top.bin` |
| Lattice ECP5 | `constraints/BOARD.lpf` | yosys, nextpnr-ecp5, ecppack | `build/top.bit` |
| Gowin | `constraints/BOARD.cst` | yosys, nextpnr-himbaechel, gowin_pack (Apicula) | `build/top.fs` |
| Intel Cyclone, MAX 10 | `top.qsf`, `top.sdc` | Quartus Prime (`QUARTUS=...` is its `bin/`) | `build/top.sof` |

Each writes the timing and utilization reports the Build tab reads (see
FPGA build results). A tool that is not installed on the project's machine is named
under the form, with an offer to install it where a package manager there
has it; YosysHQ's [OSS CAD
Suite](https://github.com/YosysHQ/oss-cad-suite-build) has all of
Lattice's and Gowin's in one folder. The project has a testbench that
checks the LEDs (and the UART's echo) too: `make test` runs it, and
`make lint` Verilator's lint.
The testbench is a **Simulate** task too, as in a Verilog project, whose
waves open as it ends.
Its run configuration has the board, so the Run button builds, then
programs the FPGA with the loader the board takes: openFPGALoader for
most (`-b basys3`, `-b ulx3s`, `-b tangnano9k`...), icesprog for an
iCESugar, tinyprog for a TinyFPGA BX, Quartus's programmer for Intel's.
A board that is loaded only through its flash (an iCEstick, a Fomu) has
that written each time, and the README says what to hold or press
first where the board needs it.

An STM32 project is firmware with no vendor library: a linker script
for the STM32H743's flash and DTCM, a startup file (the FPU on, `.data`
and `.bss` set up), and a `main` that blinks the LED's pin (PB0, the
Nucleo-H743ZI's LD1, unless another is typed). Its CMake toolchain file
finds `arm-none-eabi-gcc` on the `PATH`, under `$ARM_TOOLCHAIN`, or where
Arm's installers put it (`~/.local/opt/arm-gnu-toolchain-*`,
`/Applications/ArmGNUToolchain/*`, `/opt/arm-gnu-toolchain-*`); the
build writes the `.bin` beside the ELF. Its run configuration has the
board: Run builds and flashes it, by dfu-util (BOOT0 high and a reset
first) or by probe-rs, which F5 debugs it with too.

An ESP-IDF project is the IDF's own layout (`main/`, `sdkconfig.defaults`
with the chip), which the Build tab finds with its Flash and Monitor; it
needs `IDF_PATH` (the IDF's `export.sh`) as `idf.py` does.

An Arduino, PlatformIO or Zephyr project is a program that blinks the
board's LED and says hello on its serial port, with the board in the file
the tool reads it from (`sketch.yaml`, `platformio.ini`, `CMakeLists.txt`'s
`BOARD`), so the Build tab has its Build, Upload or Flash, and Monitor at
once. An Arduino board's core may have to be installed first: the Build
tab has a task that does. The first two also have a run configuration that
flashes the board by its own boot loader or your probe, and debugs it. A
MATLAB
project is a package (`+NAME/`), `main.m` (the run configuration's), tests
in `tests/` and a `buildfile.m` whose default tasks check the code and
run the tests.

### Libraries are looked up, not ticked from a list of a few

Enter on a
Libraries row opens a search of them; choosing one adds it (or takes it
away) and the search comes back for the next. Where they come from:

- **vcpkg**: its ports, from its folder (`VCPKG_ROOT`, or `~/vcpkg`,
  `~/Dev/vcpkg`, `/opt/vcpkg`, the one on the `PATH`). Each chosen port
  goes in `vcpkg.json` (with the commit vcpkg is at as its baseline), and
  its `find_package` and `target_link_libraries` come from the port's
  usage notes; a port without them gets a line saying vcpkg will say what
  to write when it installs it. The CMakeLists uses vcpkg's toolchain when
  `VCPKG_ROOT` is set.
- **ROCm**: the packages in its `lib/cmake` (`ROCM_PATH`, `/opt/rocm`, the
  newest `/opt/rocm-*` or `/opt/rocm/core-*`), each linked by the targets its targets file
  makes, to the GPU code alone.
- **pkg-config**: its modules (`pkg-config --list-all`), as
  `pkg_check_modules`, Meson's `dependency()`, or make's flags. The row
  says `pkg-config is not installed on this Mac` where neither it nor
  pkgconf is, and "pkg-config has no modules" where it lists none.
- **PyPI**: its 15,000 most downloaded packages (fetched once a week into
  blit's data folder), and any other by its exact name, with the extras
  and versions wanted of it (`pandas[excel]>=2,<3`). Where the list
  cannot be fetched, the search says why under it (curl's own words, or
  `curl is not installed on this Mac`).

A kind whose tools the machine has not got says so beside the kind and
under it, once what the machine has has been looked at: HIP where ROCm
is not (`No ROCm on this Mac`); FPGA without Vivado; Verilog and FPGA
without the testbench's simulator, or without Verilator while its lint is
on; STM32 without Arm's GCC (where its toolchain file looks for it, below)
or the flasher chosen (dfu-util, probe-rs); ESP-IDF without the IDF (in
`IDF_PATH`, `~/esp` or `~/.espressif`); Arduino, PlatformIO and Zephyr
without arduino-cli, pio or west; MATLAB without MATLAB. (On a
machine that is not reached none of this is known: the Location row says
so, and why.) Such a
project is made all the same; a Location of `ssh://host/...` makes it on
a machine that has them. For those blit knows how to install there
(Verilator, Icarus Verilog, Arm's GCC, dfu-util, probe-rs), a message has an
**Install** button, and "Install a missing program…" lists them.
A Python project's manager is uv where uv is installed, else pip, and the
Manager row then says so (`uv is not installed on this Mac, so pip is
used`). On another machine all of this is that machine's: its vcpkg,
ROCm, GPUs, uv and pkg-config.

### vcpkg in a project

"Add a library to the project…" (`\` h +) in a CMake project lists
vcpkg's ports (vcpkg is found as above; on another machine, that one's).
On an `#include` line the search starts with the header's folder or name
(`fmt` for `#include <fmt/core.h>`). A header the compiler did not find
offers "Add a library for fmt/core.h to the project…" among its fixes
(Option+Enter). The one chosen goes into the
dependencies of the `vcpkg.json` beside `CMakeLists.txt`, the rest of
which stays as it is. Where there is none it is made, with vcpkg's
commit as its baseline. "Undo the last change to files" takes it back.
A page then shows what to write in `CMakeLists.txt`, from the port's usage
notes, for the program the project makes. vcpkg installs the library at
the next configure, through its toolchain. The CMake tasks give `cmake`
that toolchain where there is a `vcpkg.json` and `VCPKG_ROOT` is set. A
build folder configured before without it is to be made again.

"Show vcpkg's state" opens a table of what
`vcpkg.json` asks for (each port's version constraint or override, its
features and platform) beside what each build folder's `vcpkg_installed`
has, a column for each triplet, ports pulled in by others under them.
"Chain-load a preset's toolchain through vcpkg…" lists the configure
presets with a toolchain file of their own (a cross compiler's) and adds,
for the one chosen, a preset `NAME-vcpkg` to `CMakeUserPresets.json`: it
inherits the preset, uses vcpkg's toolchain, loads the preset's own after
it (`VCPKG_CHAINLOAD_TOOLCHAIN_FILE`), and builds the libraries for the
triplet the toolchain says (`CMAKE_SYSTEM_NAME` and
`CMAKE_SYSTEM_PROCESSOR`: `arm64-linux`). The Build tab then has its
Configure.

```lua
-- In init.lua: a kind of your own, and a built-in one taken away.
blit.project.add("Notes", {
  description = "Markdown notes",
  fields = {
    {key = "title", label = "Title", default = "untitled"},
    {key = "toc", label = "Contents", kind = "switch", default = true},
    {key = "style", label = "Style", kind = "choice", choices = {"plain", "fancy"},
     when = {toc = true}},              -- shown only while Contents is on
  },
  create = function(dir, values)        -- dir is made already; values.name, values.git too
    blit.fs.write(dir .. "/notes.md", "# " .. values.title .. "\n")
    return "notes.md", "echo made"      -- the file to open, a command to run there
  end,
  build = "make", test = "make check",  -- its Build and Test tasks
})
blit.project.remove("Python")
```

`build` and `test`, the commands the project builds and tests with, are
written to its `.blit/tasks.json` as the tasks **Build** and **Test**
(unless create wrote that file itself), so the Build tab has them from the
start.

A field's `kind` is `text` (the default), `switch`, `choice`, or
`libraries` with a `source` (`vcpkg`, `rocm`, `pkg-config`, `pypi`).
