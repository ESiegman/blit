# Debugging and profiling

The debugger (lldb-dap, gdb, rocgdb, cuda-gdb or debugpy), recordings you can run backwards and ask questions of (rr), and the Profile tab: flame graphs, causal profiles (Coz), counters, energy, and sweeps over parameters.

On this page:

- [Debugging](#debugging): [Breakpoints, F5 and stepping](#breakpoints-f5-and-stepping) · [Breakpoints of every kind](#breakpoints-of-every-kind) · [blit's own scripts](#blits-own-scripts) · [Values](#values) · [Running to a place, attaching, Python](#running-to-a-place-attaching-python) · [Threads, signals and crashes](#threads-signals-and-crashes) · [Disassembly, memory and registers](#disassembly-memory-and-registers) · [Sessions, the console and exceptions](#sessions-the-console-and-exceptions) · [Which debugger](#which-debugger) · [A value in each lane](#a-value-in-each-lane) · [The project's own debugger commands](#the-projects-own-debugger-commands) · [Watches opened](#watches-opened) · [A value in its own view](#a-value-in-its-own-view) · [Linked structures as a graph](#linked-structures-as-a-graph) · [Memory as values](#memory-as-values) · [Recording and replay (rr)](#recording-and-replay-rr) · [Crashes](#crashes) · [Debug bundles](#debug-bundles)
- [Profiling](#profiling): [Attaching](#attaching) · [Python programs](#python-programs) · [Causal profiling (Coz)](#causal-profiling-coz) · [A live heap map](#a-live-heap-map) · [Events, energy and the CPU](#events-energy-and-the-cpu) · [Benchmarking commands](#benchmarking-commands) · [Build times and parameter sweeps](#build-times-and-parameter-sweeps) · [Tracy](#tracy) · [The calls between modules as a sequence diagram](#the-calls-between-modules-as-a-sequence-diagram) [Every call on a timeline](#every-call-on-a-timeline) · [System calls on a timeline](#system-calls-on-a-timeline) · [Limits of profiling](#limits-of-profiling)

## Debugging

### Breakpoints, F5 and stepping

**F9** puts a breakpoint on the cursor's line (a red dot in the gutter),
or takes it away; so does a click in the gutter left of a line's number,
where the dot goes (on a test's mark or a fold's, the mark's own click).
The breakpoints and the expressions watched are kept in the folder's
session. **F5** starts debugging: the first time it asks which
program, and the side panel's **Debug** tab (Cmd+Shift+D) keeps it, with
its arguments and working directory. Where no run configuration or choice
says, and the folder's build has made a program (the newest under
`build*/`, `cmake-build-*/`, `builddir/` or `out/` that this machine runs,
not a library and not a test by its name), that is what F5 debugs, and
the tab shows it as `build/debug/ring · the build's`; the Profile tab's
Record takes it too. Where the folder has a build (the
[run configuration](build-and-test.md#run-configurations)'s `build`, else the Build tab's
Build, or make's `make`), F5 runs it first, in the output terminal, and
debugs only if it went well (one that fails says so, and nothing starts).

![stopped at a breakpoint: the call stack, the variables and the line in front](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/debug.png)

![F5: stopped at a breakpoint, three steps over with the values following, then on to the next hit](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/f5.webp)

| | |
|---|---|
| Start, or continue | F5 |
| Stop | Shift+F5 |
| Restart | Cmd+Shift+F5 |
| Pause | F6 |
| Step over / into / out | F10 / F7 or F11 / Shift+F11 (F11 is macOS's Show Desktop unless that is turned off) |
| Breakpoint on this line, or not | F9 |
| A breakpoint's condition, hit count and log message | Shift+F9 |
| A breakpoint disabled, or enabled again | Space on it in the Debug tab, Alt+click on its dot |
| The file's next / previous breakpoint, round its ends | `\ d ]` / `\ d [` |
| Run to the cursor | Ctrl+F10 |
| Evaluate an expression where it stopped (starts with the selection, else the name at the cursor; Tab completes what is typed) | Cmd+Shift+Y |
| The Debug tab | Cmd+Shift+D |
| The debug console (and from there, back to the file) | Cmd+Option+Y |
| In the Debug tab, on a variable: set its value / watch its writes / its memory / as a table | F2 / W / M / T |
| In the Debug tab: copy a value / `name = value` / as an expression | y (or Ctrl+C) / Shift+Y / E |
| In the Debug tab, on the stack: copy the call stack / every thread's | y / Shift+Y |
| In the Debug tab, on a variable or a watch: its value in hex, then binary, then as the debugger writes it | X |

The Debug tab's top says what F5 debugs and with what: under
**Configuration**, the run configuration it is from and the file it is
written in (*inventory (run.json)*, *app (launch.json)*, a CMake target's
*inventory (CMake)*), then the debugger (*· gdb*, *· lldb-dap*, *·
debugpy*, a board's *· gdb with probe-rs*); a program chosen in the box
has the debugger beside **Program**. A run configuration written in
`.blit/run.json` (or `.vscode/launch.json`) while the Run button runs a
build task or one of CMake's targets becomes what Run and F5 run, and blit
says so; one chosen with Space is kept.

Where it stops, the line has an arrow in the gutter and says why, and its
file comes to the front. The Debug tab shows the threads (when there is
more than one: Enter on one shows its call stack, and the steps step it),
the call stack (Enter on a frame shows its source and its variables), the
variables (Right or Enter opens one a level, Left shuts it; gdb gives a
scope's members all or none, so where one cannot be read, a register
QEMU's RISC-V does not give, the rest are read in pages and that one is
shown as *cannot be read*, with the debugger's reason), the
expressions watched, the breakpoints (Enter goes to one, Space disables
it, Delete takes it away), and what the program printed.

- **Restart** (Cmd+Shift+F5, or the Debug tab's Restart) starts the
  program again as the session began, built again first as F5 builds (a
  build that fails leaves the session as it was): in the same session,
  its breakpoints and watches kept, where the debugger can restart one
  (lldb-dap), else the session is ended and begun again.
- **A program that reads what is typed to it** (C's `stdin`, `scanf`,
  `getchar`, C++'s `std::cin`, Python's `input()`) is given a terminal tab
  in the terminals' split: its input and output are the tab's, and what
  is typed there is the program's (the keyboard stays where it was: click
  the tab to type). Other programs' output is in the Debug tab, as it was.
  A run configuration's `debug.console` says which (`"terminal"`,
  `"debug"`). With lldb-dap or gdb on this machine the program is started
  on the tab's terminal itself (lldb's `target.input-path` and the like,
  gdb's `inferior-tty`); debugpy, and a debugger on another machine, are
  asked to run it in one and ask blit for the tab (`runInTerminal`). Once
  the session is over the tab says it is done.

### Breakpoints of every kind

- **A condition and a hit count.** Shift+F9 asks for a breakpoint's
  condition (`x == 2`: it stops only where that holds), then its hit count
  (`3`: it stops from the third time it gets there on), each as it is now; nothing
  typed in either is a plain breakpoint. A hit count is a number, but under
  debugpy, which takes `>= 3` and `% 2` too; a debugger that has no hit
  counts or no logpoints (it says so when it starts) is not given one, and
  the breakpoint is *not verified*, with why, rather than stopping every
  time. "Add a conditional breakpoint…" and "Add a logpoint…" ask the one
  question; "Remove every breakpoint" and "Disable every breakpoint (or
  enable them)" act on all of them at once. On the cursor's line (which gets
  a breakpoint if it has none), or, with the Debug tab's keyboard on one,
  on that breakpoint. One that waits for something is a diamond in the
  gutter, and the tab says what it waits for (`count.c:8 if x == 2, hit 3`).
  A condition the debugger cannot evaluate (lldb and gdb then stop there as
  if there were none) is said as the stop's reason, *Stopped (the condition
  strlen(name) >= 16 could not be evaluated: 'strlen' has unknown return
  type; ...)*, and on the breakpoint's row, until Shift+F9 changes it.
- **What the debugger says of them.** A breakpoint it has not verified
  (in a library not loaded yet, or on a line it has no code for) is
  hollow in the gutter and in the Debug tab, which says *not verified*
  and why, where the debugger says; it fills in when the debugger says it
  is (a library loaded as the program runs). One the debugger puts on
  another line (a blank line's goes on the next that has code) is on
  that line from then on, kept there, and the tab says *moved from line
  N*; one moved onto a line that has one is one with it.
- **Disabled.** Space on a breakpoint in the Debug tab, Alt and a click on
  its dot, or *Enable or disable the breakpoint* (the cursor's line's)
  disables it: it stays, quiet in the gutter and *disabled* in the tab,
  and is not given to the debugger, until it is enabled the same way.
- **Watch.** *Add expression…* in the Debug tab keeps an expression there,
  evaluated each time the program stops, in the frame shown (and again
  when another frame is chosen); one that cannot be says why. Enter on one
  changes it (nothing typed takes it away), Delete takes it away.
- **Logpoints.** Shift+F9's third question is a message: a breakpoint
  with one does not stop, it says the message (each `{expression}` in it
  filled in with its value) in what the program printed. A diamond in a
  diamond in the gutter. A tab of what they say, and a plot of it, are
  under [What the log points say](#what-the-log-points-say).
- **A function's breakpoint.** *Break at a function…* stops where the
  function named starts, wherever it is; the Debug tab lists them under
  *Function breakpoints* (Enter changes the name, Delete takes one away).

### blit's own scripts

init.lua and the plugins are debugged with the same tab and keys, in the
window that runs them: [Debugging scripts](plugins.md#debugging-scripts).

### Values

- **Big arrays and deep stacks.** An array of more than a hundred
  elements (a `std::vector`, a NumPy array) opens as rows of a hundred,
  `[0..99]`, `[100..199]` (rows of rows past ten thousand), each read
  when it is opened. The stack is read 64 frames at first; a *N more
  frames* row under it reads the next 200. The disassembly reads more as
  the cursor nears either end.
- **A step the debugger refuses.** gdb's Step out of `main`, say: the
  program stays stopped where it was, and blit says why. A question the
  debugger has not answered after a while (a stack, the variables) is said
  in the Debug tab, with the choice to keep waiting, end it, or see its log.
- **Hex and binary.** X on a variable or a watch in the Debug tab shows
  its value in hex, again in binary (grouped by four bits), and again as
  the debugger writes it. It is an integer's that changes (a char's
  `65 'A'` is `0x41 'A'`, a negative one its two's complement in 32 bits);
  a struct's or a scope's members follow it unless they have one of
  their own. The choice is kept for each variable and watch, in the
  folder's session.
- **Setting a value.** F2 on a variable in the Debug tab asks for its new
  value; the program goes on with it, and the frame's variables (what was
  open stays open) and the watches are read again. One typed after the
  program has moved on is not set.
- **Watching a variable's writes.** W on a variable stops the program where
  it is next written, wherever that is (W again, or Delete under *Writes
  watched*, no longer); Shift+W chooses its writes, its reads, or both.
  Under gdb, a member is watched by the whole expression the debugger
  names it by (`watch -l inv->count`). The machine has only a few of these (four on most).
- **A Python value as a table.** T on a variable of a Python program
  stopped under debugpy (one of the frame's, not a member of one) opens it
  in the table view, as a notebook's value at the cursor opens: a pandas or
  polars DataFrame, a Series, a NumPy array or a tensor of one or two
  dimensions, a dict of columns, a list of rows or of values. The program
  writes it, in the frame it stopped in, to a CSV in the temporary folder.
  "Show the value at the cursor" does the same for the expression chosen
  (else the name under the cursor) while the program is stopped, and "Plot
  the array at the cursor" plots it.

### Running to a place, attaching, Python

- **Run to the cursor** (Ctrl+F10) goes on to the cursor's line and stops
  there, the breakpoints as they were. *Jump to the cursor's line* moves
  the program there without running what is between, where the debugger
  can (gdb can; Apple's `lldb-dap` cannot, and says so).
- **Attaching and core files.** *Attach the debugger to a process…* lists
  your processes, narrowed by name as you type; it stops at the
  breakpoints as one started with F5 would, and Shift+F5 lets the process
  go on. *Debug a core file…* asks for the core, then the program it is of: it shows
  where it stopped, the stack and the variables, as a stop would. A dump
  a board's firmware made (Zephyr's) opens the same way: [core dumps from a
  board](embedded.md#core-dumps-from-a-board).
- **Sharing what the debugger shows.** *Save the debug state as a bundle
  to share…* (`\ d X`) writes one file to send to a colleague or attach to
  a bug report, which opens in their blit as the stop was: see
  [Debug bundles](#debug-bundles).
- **A notebook's cell.** F5 in a notebook, or *Debug the cell* there, in a
  note or in a script with `# %%` cells, stops in the cell at the cursor, in
  its running kernel: see [Debugging a cell](python.md#debugging-a-cell).
- **Python, attached to.** *Attach to debugpy listening…* asks for
  `host:port` (nothing: `localhost:5678`) and connects to a program
  started with `python -m debugpy --listen 5678` (here, or on the
  folder's machine), stopping at its breakpoints; its paths are taken to
  be the folder's, unless the run configuration's `debug` maps them
  (`"pathMappings": [{"localRoot": ".", "remoteRoot": "/app"}]`), or
  `paths.map` does (below).
  *Attach debugpy to a Python process…* lists your Python processes there
  and puts debugpy into the one chosen (debugpy does that through gdb or
  lldb, which must be installed and allowed to attach: on Linux,
  `kernel.yama.ptrace_scope` 0). A child process the program starts
  (`subprocess`, `multiprocessing`) is a session of its own in the Debug
  tab, beside its parent's, stopping at the same breakpoints. *Attach the
  native debugger to the Python program* attaches lldb-dap or gdb to the
  process the Python session in front runs, as another session beside it,
  for the C and C++ code under the Python.
- **Sources built elsewhere.** A program built in another folder (a
  container's `/build/src`, a build machine's) names its sources there.
  The folders in `paths.map` (see [Terminal](editing.md#terminal)), and those learnt
  from the project's files, are told to the debugger as it starts (gdb's
  `set substitute-path`, lldb's `target.source-map`, debugpy's
  `pathMappings`), so its breakpoints are found and its frames open here.
  A frame whose source is still not here asks, once a session, "Where is
  count.c here?", with the box that opens a file: the folders the two
  paths differ in are mapped from then on, kept in the folder's session,
  told to the debugger, and the frame opens.
- **What a Python process is doing.** *Show what this process is doing…*
  lists your Python processes on the folder's machine and shows py-spy's
  dump of the one chosen (`py-spy dump --json --locals`) as a stop is
  shown: its threads, each one's stack, each frame's locals. Nothing is
  attached and the process goes on; ask again for another look. py-spy
  must be installed (`pip install py-spy`, or `uv tool install py-spy`;
  `~/.local/bin` is looked in), and one that may not read the process
  says why.
- **Python and native together.** *Debug Python and native together*
  (`\` d N) starts the Python program under debugpy as F5 would, and once
  debugpy says which process it is, attaches lldb-dap or gdb to it too, a
  second session beside the first (its stop as it attaches is gone on
  from). While the Python side is stopped, the native side is paused a
  moment to read the stack of the same thread (debugpy tells which, as
  the system numbers it), and the Debug tab's *Call stack (Python and
  native)* is the two as one, inner first: the Python frames where the
  interpreter frames that run them are, the C and C++ of an extension
  between the Python frames it calls and is called by, marked `py` and
  `C`, and the interpreter's own frames folded into a quiet row
  ("3 interpreter frames"; debugpy's own, as it waits, are left out).
  Enter on a frame of the session's own chooses it, its variables shown;
  on the other side's, its source opens. Stopped at a breakpoint in the C
  code, the native session comes to the front, and its stack is merged
  with the Python frames py-spy reads of the process (`py-spy dump
  --nonblocking`, as debugpy cannot answer while the process is held; it
  must be installed, and the Debug tab's stack is the native one alone
  where it is not). Before Python 3.11 each Python frame has an
  interpreter frame of its own; from 3.11 one runs the Python calls
  Python makes itself, which are told apart by the caller's line calling
  the callee by name. *Attach the native debugger to the Python program*,
  with a Python session under way, makes the same pair.

### Threads, signals and crashes

- **Values that changed.** At a stop, a variable (or a member opened)
  whose value is not what it was at the stop before, in the same frame,
  is in the accent colour in the Variables, as is a watched expression
  whose value changed, and so is the value in the notes after the lines
  of the code. The first stop in a frame has nothing to differ from.
- **Signals.** *Show the signals the debugger stops at* (`\` d s) opens a
  tab of gdb's `info signals` (lldb's `process handle`): each signal,
  whether the debugger stops at it, says it, and passes it to the
  program. On a signal's line **s**, **p** and **a** toggle stop, print
  and pass (gdb's `handle SIGUSR1 nostop`; stopping at one says it, too),
  **r** reads the table again. What was changed is given to each session
  as it starts.
- **Holding the other threads.** *Hold the other threads while stepping
  (on or off)* (`\` d z) makes a step or a continue run the thread shown
  alone (DAP's `singleThread`; gdb's `set scheduler-locking on` too), so
  another thread's breakpoint does not take the stop away from the one
  being followed. While it is on, the Debug tab's Threads say so; Enter
  there turns it off.
- **A program that hangs.** Pause it (F6), then *Show the threads by
  stack and their locks* (`\` d T): a page of its threads grouped as
  Visual Studio's Parallel Stacks groups them (the threads that share the
  outer part of their stacks in one box, split where they go different
  ways; the system's frames between the program's own folded away). Each
  thread waiting in a mutex's lock is listed with the mutex and the thread
  that holds it (glibc's mutexes name their owner; libstdc++'s
  `std::mutex` is read in the program's own debug information, a bare
  `pthread_mutex_lock` needs glibc's), and where in the program it locks.
  Threads that wait for mutexes each other holds are said first, as the
  deadlock they are. On macOS the waits are found but not their holders
  (its mutexes do not say).
- **Sanitizer reports.** A program built with AddressSanitizer,
  UndefinedBehaviorSanitizer or ThreadSanitizer (its runtime is looked
  for in it) stops where the sanitizer reports, at a breakpoint blit puts
  on the runtime's report hooks (`__asan_on_error`, `__ubsan_on_report`,
  `__tsan_on_report`, `__sanitizer::Die`); the stop is called *sanitizer
  report*, and the frame shown is the project's own one it is about, past
  the runtime's. The report itself is printed as the program goes on
  (UBSan's before the stop). The Debug tab's Exceptions have *Sanitizer
  reports*, on or off (Enter); *Stop at sanitizer reports (on or off)*
  (`\` d S) does the same, for a program whose runtime was not found too.
- **Debug info from debuginfod.** Where `DEBUGINFOD_URLS` names servers
  (as Fedora, Ubuntu, Debian and Arch set it), gdb is told to fetch the
  debug info and source that a system library was shipped without, so a
  stop in libc has names and lines; a fetch is said at the window's
  foot as it happens. `blit.opt.debug.debuginfod = false` turns it off;
  without servers, gdb is told it is off (it would otherwise ask, and
  nothing can answer it). lldb uses debuginfod by its own settings.
- **Valgrind.** *Run the program under Valgrind's memcheck* (`\` d V)
  runs the program the Debug tab would start (else the build's), after
  building it, under `valgrind --leak-check=full --track-origins=yes`, as
  a task in the Build tab. Each error it reports (an invalid read, a use
  of an uninitialised value, a leak) is put in the Problems tab at its
  stack's first frame in a file of the project's, with the rest of the
  stack under it, then, each under the words that say what it is, the
  stacks of what the error is about: where the memory was freed and where
  it was allocated, where an uninitialised value came from. Valgrind runs on Linux; where it is not installed, the
  task says so.
  *Run the program under a Valgrind tool…* (`\` d *) asks which:
  memcheck; helgrind, for data races, locks taken in different orders and
  misused pthreads calls; or DRD, for races and misuse in less memory. A
  race is at one thread's access, and under it the other's: its stack
  (helgrind), or the two calls it came between (DRD), then where the
  memory was allocated or the lock first seen. Each tool's errors are a
  group of their own, so memcheck's stay while helgrind runs.

### Disassembly, memory and registers

![the disassembly stepped an instruction at a time, and memory below it](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/memory.png)

- **The disassembly.** *Show the disassembly* opens a tab of the
  instructions around where it stopped, under headings of the source lines
  they are of (the function, the file and line, and its text), the
  instruction it stopped at marked as the line is. There F10 and F11 step
  an instruction at a time, and F9 puts a breakpoint at an instruction (the
  Debug tab lists them under *Instruction breakpoints*). It follows the
  frame chosen. *Show the disassembly at…* shows it at an address, a
  function or what an expression points to instead, until the next stop.
  [Custom instructions](hdl.md#custom-instructions) that the folder
  describes have their names in it (of an ELF program on this machine or
  the board's).
- **Memory.** *Show memory at…* opens a page of memory (4 KB) where an
  expression points (`&total`, `p`, `0x16fdfe0c8`), the cursor on that
  byte; a length after a comma shows that much instead (`buf, 64`,
  `0x20000000, 0x400`). M on a variable in the Debug tab opens where the
  variable is. Each line is sixteen bytes, as numbers and as characters,
  `??` where it cannot be read. It is read again at each stop, what changed
  since in the accent. *Show memory as bytes or words…* shows it as bytes
  or as words of 2, 4 or 8 bytes (little-endian, the most significant digit
  first). *Write to memory at the cursor…* writes bytes typed as hex (`2a
  00`) where the cursor is, or with words shown, the word under it typed as
  a number; *Next page of memory* and *Previous page of memory* turn the
  pages, as long as what is shown; *Save the memory shown…* writes its
  bytes to a file (those that could not be read as 0, and said).
- **Registers.** A frame's Registers scope shows whole numbers in hex, and
  a core's status registers in words after their values: on a Cortex-M
  `xpsr` as its flags (upper case set, lower case clear: `nZCvq`), T and
  the exception it is in (`Thread mode`, `HardFault (3)`, `IRQ 21`),
  `control` (`privileged, MSP`), `primask`, `basepri` and `faultmask`; on
  RISC-V `mstatus` (`MIE mpie MPP=M`) and `mcause` (`illegal
  instruction`). A scope the debugger calls expensive is listed shut, and
  read only when it is opened.

### Sessions, the console and exceptions

- **The values in the code.** While it is stopped, each line of the
  function it stopped in, from its start to where it stopped, has after it
  the values of the variables it names (those of the frame shown; not in a
  comment or a string, not a member's), quietly. `debug.inline_values =
  false` leaves them out.
- **Several sessions at once.** "Start another debugging session" (or
  attaching to a process, or opening a core file, while a session is
  under way) keeps the session under way aside and starts another. The
  Debug tab lists them under *Sessions*: Enter shows one as it was left,
  Delete stops one. The breakpoints are every session's; one that stops
  while another is shown comes to the front, and one that ends gives its
  place to another. Each has its own threads, stack, variables, output,
  writes watched and breakpoints at instructions.
  *Debug each MPI rank* attaches a session to each rank of a running MPI
  job, named for its rank (`rank 0`, `rank 1`…): the processes whose
  environment names their rank (Open MPI's `OMPI_COMM_WORLD_RANK`, PMIx's,
  MPICH's `PMI_RANK`, Slurm's `SLURM_PROCID`), launchers and shells left
  out, of the Run button's program (else the one most of them run), on
  the project's machine; a HIP program's with rocgdb, a CUDA program's with cuda-gdb. On Linux.
  *Compare a variable across the MPI ranks…* (`\d@v`) then shows an
  expression's value in every rank, the name at the cursor offered: ranks
  with the same value in one row, the ones that differ from the rest in
  red, a struct or an array by the members that are not the same
  everywhere (an address only by whether it is null and what it points
  at), and for numbers the smallest, the largest and the mean. Each rank
  is read in the function shown, wherever in it the rank is, so ranks
  stopped inside an MPI call are compared too. Members a rank is apart in
  come first. The tab is read again at
  each stop; in it `e` asks for another expression, Enter goes to where a
  rank is, `p` pauses every rank and `c` lets every one go on (*Pause
  every MPI rank*, *Continue every MPI rank*).
- **Completing what is evaluated.** Tab in the Evaluate box completes
  what is typed as the debugger would: one answer goes in, several that
  share more than is typed that much, else a list of them to choose from.
  (lldb-dap and debugpy complete; gdb does not.)
- **The debugger's log.** "Show the debugger's log" opens a tab of what
  went to the debug adapter and what came back (the last 2,000 messages),
  kept up to date while it is open: where to look when a debugger does
  something unexpected.
- **The debug console.** *Show the debug console* (Cmd+Option+Y) opens a
  tab in the terminals' split (Ctrl+` hides it and brings it back with
  them). It shows what the program and the debugger print: the program's
  errors in red, the debugger's own words quieter. What the debugger says
  before the program runs (lldb-dap's greeting) is shown only here, not in
  the Debug tab's output.
  - The line at the bottom is the debugger's own command line. Enter
    sends it, in the frame shown, and the answer comes under it. lldb-dap
    takes an expression or one of lldb's commands; gdb takes its commands
    only, so an expression goes with `print`; debugpy takes Python.
  - A value with members is opened a level. Enter on a member, in the
    lines above, opens it further or shuts it.
  - Up and Down go through the lines typed before (kept in the folder's
    session). Tab completes as the debugger would, lldb's commands too.
    Cmd+F finds in the lines.
  - A line that starts with `monitor` goes to the gdb server as it is
    (OpenOCD's or a probe's own commands: `monitor reset halt`). gdb
    passes it on; to lldb-dap it goes as lldb's
    `process plugin packet monitor`.
  - The function keys stay the debugger's: F10 there steps, with the
    source showing in the split above. So they do in a terminal tab while
    a session runs: F5 to F7, F10 and F11, with Shift or Cmd, are the
    debugger's, not the terminal's, and so are the keys that init.lua
    gives those commands in their place.
  - With Vim's keys, Esc leaves the line for the lines above (Vim's keys
    move over them), and `i` or `a` comes back to it.
- **Exceptions.** The Debug tab lists the exceptions the debugger can stop
  at under *Exceptions* (lldb-dap: C++'s, Objective-C's and Swift's throws
  and catches; gdb: Ada's assertions and exceptions, C++'s thrown,
  re-thrown and caught; debugpy: those raised, those uncaught, and those
  that reach a library's code): Enter turns one on or off, and Shift+F9
  gives it a condition where the debugger takes one (lldb-dap, gdb). Each
  is as the debugger has it (debugpy: uncaught on, raised off) until it is
  changed; those changed are kept in the folder's session. Stopped at an
  exception, the Debug tab says what it is (at one of these, its name, at
  gdb's too, which calls its stop a breakpoint) and what the debugger says
  of it (its message, its stack trace, the exceptions it was raised while
  handling), and the line it stopped on says so after it.
- **The standard library's containers** read as they should: a vector's
  or a map's size, its elements under it, a string as text (lldb's
  formatters for libc++ and libstdc++, gdb's printers as the system
  installs them). With lldb, a value whose type has no summary of its own
  gets one made from its members (a map's entries read `{first:"a",
  second:1}`); with gdb, a map's entries read `["a"] = 1`.
- **Breakpoints move with their lines** as the file is edited, as marks
  do: a line put above one takes it down, lines taken away above it take it
  up, and one whose own line is taken away stays where that line was. A
  session under way keeps the lines it was given (the program running is
  the one built from the file as it was); the next start, or F9 in the file,
  gives it the new ones.

### Which debugger

The debugger is the one the machine has: Xcode's `lldb-dap` on a Mac
(full Xcode), `lldb-dap` on Linux where there is one, else gdb 14 or
later (`gdb -i dap`: it speaks the Debug Adapter Protocol itself; a
run configuration's `debug.adapter` asks for one or the other, below),
and debugpy for a `.py` program, run
with the [project's Python](python.md#the-projects-python) (the program's
folder's: its project's or subproject's), which runs the program too;
and Microsoft's js-debug for a JavaScript or TypeScript one
([Debugging Node programs](typescript.md#debugging-node-programs)).
Verilog and VHDL are debugged in their simulator
([Debug RTL line by line](hdl.md#debug-rtl-line-by-line)).
Where none is installed on the program's machine, starting says which
(`No debugger: neither lldb-dap nor gdb is installed on this Mac`, or
`arm-none-eabi-gdb is not installed on lab` for a `debug.adapter` of
another, or the Python or uv a `.py` program's adapter needs).
Where that Python has no debugpy of its own, blit fetches its own copy
the first time one is needed (debugpy's wheel from PyPI, at the version
blit names, checked against its SHA-256, its Python files only) into
blit's data folder (`~/.local/share/blit/debugpy/VERSION`), and runs
debugpy from there; for a program on another machine, the wheel is
copied there and unpacked in blit's cache there
(`~/.cache/blit/debugpy/VERSION`). Where the copy cannot be had (no
network), starting says why. "Debug the test at the cursor", the Tests
tab's **d** and Option-click on a test's mark debug a pytest test this
way too: debugpy runs pytest on it in the project's folder
(`python -m pytest path::Class::test -x -q`; a parametrised test at the
cursor, all its cases, as running it there does), and it stops at
breakpoints in the test and in the code it calls. A program on another machine (`ssh://host/...`) is
debugged there, with that machine's debugger, its source opened from
there; F5 waits for nothing there: the Debug tab says *Starting on host…*,
and F5 again (or Shift+F5) calls it off. Stopping never waits for the
debugger to end. Build what is debugged with `-g` (and `-O0` to step
through it as written).

### HIP and CUDA kernels

A program with GPU code in it is debugged with its vendor's gdb, where
there is one: HIP's with ROCm's `rocgdb` (on the PATH, in
`$ROCM_PATH/bin`, `/opt/rocm/bin` or the newest `/opt/rocm-*/bin` or
`/opt/rocm/core-*/bin`), CUDA's with `cuda-gdb` (on the PATH, in `$CUDA_HOME/bin`, `$CUDA_PATH/bin`,
`/usr/local/cuda/bin`, `/opt/cuda/bin` or the newest
`/usr/local/cuda-*/bin`; of CUDA 13.2 or newer). Where it is missing or too
old, blit says so and debugs the CPU's code. Everything below is the same
with both, in the words of each: what AMD calls a wave of a work-group in a
dispatch, NVIDIA calls a warp of a block in a kernel launched.

A breakpoint in a kernel stops a GPU wave there, with the kernel's frame
and variables. A HIP or CUDA call that fails stops the program too
(rocgdb's `catch hiperr`, cuda-gdb's `set cuda api_failures stop`), at your
line that made it, with its name and error (`hipMalloc failed:
hipErrorOutOfMemory`; cuda-gdb prints CUDA's in the console); "Stop
when a HIP or CUDA call fails (on or off)" (`\dgh`) turns that off, from the
next session. A kernel that made a bad access stops with what it did and in
which lane (`Warp Illegal Address in lane 5`). A GPU core dump opens as any
core does ("Debug a core file…"), CUDA's (`CUDA_ENABLE_COREDUMP_ON_EXCEPTION=1`)
included.

The GPU's waves, named by their work-group and number ("GPU wave
(0,0,0)/0", "GPU warp (2,0,0)/1"), are one row under the program's own
threads, *GPU waves* or *GPU warps* and how many (there may be thousands):
Right or Enter lists them below the variables (Left shuts the list), and
the wave that stopped, and the one whose stack is shown, are under that row
all the same. While it is stopped in a wave, the status bar says which, and
its lane: `wave (3,0,0)/1 lane 5`.

"Show the GPU's waves" (`\dgw`) lists them in a tab of their own, grouped by
dispatch, kernel and place (file and line) with how many are at each, the
one that stopped first, and under the heading the current wave's lanes as
a row of cells, lit where it is active; Enter on a wave makes it the
current thread, Enter on a lane's cell the current lane (its variables then
that work-item's), and `/` keeps only the waves whose work-group has what
is typed. "Show the GPU's vector registers" (`\dgr`) shows the current
wave's registers as rows and its lanes as columns (`f` as floats, `x` hex
again), the lanes that are not active muted: rocgdb's `v` registers, or
each lane's `R` registers from cuda-gdb. "Show the GPU's dispatches"
(`\dgd`) lists rocgdb's dispatches, agents and queues, or cuda-gdb's
kernels, devices and SMs; Enter on a dispatch or a kernel shows its waves
alone.

*Show memory at…* reads a GPU address space too, written as rocgdb writes
one, at the current wave and lane: `local#0x10` for the work-group's LDS,
`private_lane#0x0` for the lane's scratch and `private_wave#` with rocgdb;
`shared#0x10` for the block's shared memory, `local#`, `parameter#` and
`constant#` with cuda-gdb. A pointer into one opens there (`&seen`, an array
in shared memory). Past where the memory ends, `??`.

### A value in each lane

"Show a value in each GPU lane…" asks for
expressions (`i; a[i]; acc`, `;` between them) and prints each for every
active lane of the current wave, in a *GPU lanes* tab: a lane a line,
with its work-item (`[5,0,0]`, or CUDA's thread, `(35,0,0)`) and its
values, a value that differs from what most lanes have in the accent, so
that the lane that went its own way stands out, and the lanes the exec
mask leaves out muted, with no value. Each lane is chosen in turn
(rocgdb's `lane N`, cuda-gdb's `cuda … lane N`) and the expressions printed there, then the lane it
was on chosen again; at each stop while the tab is open it is asked
again. Enter on a lane makes it the current lane.

### Vector registers

"Show the vector registers" (`\ d , v`) opens a tab below the source with
the CPU's vector registers, as lanes: a register a row, a lane a column. It
is read again at each stop, and as another thread or frame is chosen; a
lane that is not what it was when that thread stopped before is in the
accent.

- **t** chooses what a lane is: floats of 16, 32 or 64 bits (`f16`, `bf16`,
  `f32`, `f64`), whole numbers with a sign or without (`i8` to `i64`, `u8`
  to `u64`), or hex (`x8` to `x128`).
- **b** chooses other registers, where there are several: the same ones by
  a narrower name (`xmm0` for the low half of `ymm0`), or a wide one's low
  bits alone.
- **K** on a lane, or the mouse resting on it, shows it as a floating-point
  number by its bits; "Show the floating-point value here bit by bit"
  (`\c%`) opens [all of it](files.md#values-decoded) in a tab.

Which registers there are and how wide is what the program's own machine
says (the debugger's *target description*), not something blit knows of
each processor: SSE, AVX and AVX-512, Arm's NEON and SVE and RISC-V's V are
shown by the same code, on this machine, on another, or under QEMU. It
works with gdb and with lldb-dap. gdb names an AVX-512 machine's registers
`zmm0` to `zmm31` alone; lldb may name only `ymm` ones there.

### What the log points say

A log point (Shift+F9's third question) prints its message among the rest
of the program's output. "Show what the log points say" (`\ d , l`) gives
them a tab of their own below the source, a line for each time one was
reached: when (seconds since the first), where, and the message. It
follows the program as it runs. **Enter** goes to the log point's line,
**o** shows the one at the cursor alone (and all again), **c** clears
them. The last 100,000 are kept, the last 5,000 shown.

"Plot the log points' numbers" (`\ d , p`, or **p** in that tab) draws the
numbers in the messages beside the source, a curve for each `{expression}`
that is one, along the count of hits; it is drawn on, four times a second,
as the program runs. (`{i}` and `{total}` in the message *i {i} total
{total}* are two curves.) It is a table's plot, so all that a table can do
is there: the values as rows, other columns, a stretch of it, its data
copied. Asked for before any number was said, it opens with the first. It
stays beside the source when the program has ended.

### The order threads take locks

"Record the order threads take locks (on or off)" (`\ d , r`) notes each
lock the program's threads take and let go of, from the next session on (or
from the next stop of the one that runs). lldb begins at the program's
`main`, past what the system's libraries lock before it. At each stop blit then looks for
locks that two threads or more take in orders that do not agree: one takes
`accounts` and then `journal`, another `journal` and then `accounts`. If
both run at the wrong moment each waits for the other for ever, whether or
not they did this time, and blit says *A deadlock is possible*.

"Show the order threads take locks" (`\ d , o`) opens a page of it beside
the source: each possible deadlock, with which thread took which lock on
which line while it held which other (or that they wait for each other
right now); the order drawn, an arrow from a lock that was held to the one
taken then, those of a possible deadlock in red; what each thread took; and
every lock, how often it was taken and by how many threads. It is made
again at each stop, and stays when the program has ended.

What is not said to be a deadlock: two orders in one thread alone, orders
that a third lock always held around them keeps apart, locks only shared by
both (a read lock), and one only tried for (`try_lock`). Code that has not
run is not known.

The locks are the system's: pthread mutexes, read-write locks and spin
locks, and macOS's `os_unfair_lock`, so what is built on them is too
(`std::mutex`, `std::shared_mutex`). A lock a
program makes of its own atomics is not seen, and neither is Rust's
`std::sync::Mutex` on Linux, which is one. It works with gdb and with
lldb-dap, by breakpoints blit puts on those functions and goes on from: a
lock taken costs about half a millisecond under gdb and three under
lldb-dap, so record a part of a program that takes locks thousands of
times, not millions. Off, it costs nothing. A board's program and a core
file have none to record.

### The project's own debugger commands

A `.lldbinit` in the project's
folder is read by lldb-dap as it starts (its `initCommands`), and a
`.gdbinit` there by gdb before the program runs: breakpoints, settings and
pretty printers of the project's own. Their commands can run any program
(`shell`, `python`, `script`), so only in a folder you trust: in one you
have not, F5 asks first, showing all of them, and Not now debugs without
them. Files too long to show in full are left out, and blit says so: read
them, then "Trust this folder" lets them run.

### Watches opened

A watch with members (a struct, a class, an array)
opens as a variable does: Right or Enter shows its members under it, Left
shuts it, and it stays open at the next stop.

### A value in its own view

Stopped, "Show the value at the cursor in its
own view" (`\ d J`) reads the name at the cursor (or what is selected)
whole: its members, and what each pointer points at, each place once (a
pointer back to one already read is left closed), 400 values at most. A
script gives a type a view of its own with `blit.debug.view(type, fn)`:
`fn(value)` gets the value as a table (`name`, `type`, `value`, `address`,
`points` for a pointer, `members` in order and `fields` by name, each the
same again) and gives back what to show: text, or a table with a `kind`.

| `kind` | what else it has | shown as |
| --- | --- | --- |
| `"table"` | `columns`, and `rows`: lists of cells, or tables of them by column | a table |
| `"plot"` | `values` (a list of numbers, with `title`), or `columns` and `rows` | a table, its columns plotted against the first |
| `"tree"` | `label` and `children` (each the same, or a string), or a list of them | a tree |
| `"text"` | `text` | text as it is |

A type's name is given without `const`, `struct` or `*`, and takes any
template's arguments and namespace: `"Ring"` is `dsp::Ring<int, 8>` too.
With no view for its type, the value is shown as a tree. A ring buffer
shown from its head:

```lua
blit.debug.view("ring", function(v)
  local rows, data = {}, v.fields.data.members
  local head, count = tonumber(v.fields.head.value), tonumber(v.fields.count.value)
  for i = 0, count - 1 do
    rows[#rows + 1] = {i, data[(head + i) % #data + 1].value}
  end
  return {kind = "table", columns = {"#", "value"}, rows = rows}
end)
```

### Linked structures as a graph

"Show the value at the cursor as a graph
of its links" (`\ d G`) reads it the same way and draws a diagram: each
place a box (its type, address and the members that are not pointers),
and each pointer an arrow to the place it points at, named by the
member. A list's next and prev, a tree's children and parent, a graph's
edges: each node once, however many point at it (60 at most). It opens
in a [diagram tab](files.md#diagram-tabs): a box chosen says its type,
address and first members.

### Memory as values

"Show the memory as…" shows the memory tab as values
of a type (`i8` to `u64`, `f32`, `f64`, little-endian), from the address
asked for, or as bytes again. "Show memory as a table…" and "Show memory
as a picture…" read what an expression points at, whole, as a shape:
`f32 8x8` (columns by rows) opens as a table, `u8 640x480x3` (width by
height by channels) as a NumPy array in the picture inspector. Both are
files in blit's cache (`memory/`).

### Recording and replay (rr)

**rr** (Linux). "Record the program with rr" records a run of the program
F5 debugs in a terminal tab (its input and output are the terminal's),
into blit's cache; "Replay an rr recording…" replays one in gdb, the same
run every time, as often as you like. Breakpoints, stepping and continuing
work as they do in a live program, and so does going backwards: **Step
back**, **Step back into**, **Step back out of the function** and
**Continue backwards** (gdb's `reverse-next`, `reverse-step`,
`reverse-finish` and `reverse-continue`): Shift+F10, Shift+F7,
Ctrl+Shift+F11, and Ctrl+Shift+F5 (Ctrl+F5 on Linux, where Ctrl+Shift+F5
restarts). rr needs gdb 14 or later, and
`perf_event_paranoid` at 1 or less to record.

#### Recording without rr

Stopped in a gdb session (`debug.adapter` set to
`gdb`, on Linux), "Record the run from here, to step back" turns on gdb's
own recording (`record full`): from then on, Step back and Continue
backwards go back as far as where it started. It is much slower than rr
(every instruction is recorded), so it suits a function or a short loop,
not a whole program; the same command again stops it.

#### Where did this value come from?

In a replay or a recording,
"Where did this value come from?" (`\ d R w`) on a name at the cursor, or
`O` on a variable or watch in the Debug tab, goes back to the last line
that wrote it: gdb watches where the value is in memory (`watch -l`) and
continues backwards, with the other breakpoints let be on the way. The
Debug tab's *Where it came from* keeps the trail: each value with the
line that wrote it, and under the last one the names that line read
(`total += last` read `total` and `last`). Enter on one of those asks
where *it* came from, one more step back; Enter on a step of the trail
opens its line, and Delete forgets the trail. A value never written
since the recording began says so (its first value was what it started
with). It also finds "who wrote this garbage?": the store that last
touched a corrupted field.

#### A logpoint over the whole recording

A logpoint (Shift+F9 gives a
breakpoint a message, with values in `{braces}`) in a replay or recording
can be run over all of it: "Run the logpoint over the whole recording"
(`\ d R l`) goes back to the start and forward to the end with the
logpoint's expressions read at every hit, through gdb's Python, nothing
stopping on the way. The hits are listed in the Debug tab (*Logpoint
hits*: one row a hit, its values), Enter on one goes to that moment (back
to the start, then forward to that hit), and "Open the logpoint's hits as
a table" opens them as a `.csv` in the table view, where a column can be
plotted. A breakpoint without a message counts its hits.

#### Until it fails, recorded

"[Run the test many times…](build-and-test.md#run-a-test-many-times)",
answered with "Under rr", records a test or the program F5 debugs under
rr's chaos mode (threads scheduled at random, so a failure that comes once in
a hundred runs comes within a few), again and again until a run fails. The
failing run's recording is kept with the finished run: **r** in its tab
replays it, also after a restart (**o** in the recent runs opens the tab
again). Linux, where rr can record.

#### Stop at the first NaN

"Stop at the first NaN (on or off)" (`\ d F`)
makes the next sessions stop at the first floating-point operation that
makes a NaN, divides by zero or overflows, at its line: on x86-64 those
exceptions are unmasked as `main` starts (in MXCSR, which the program's
later threads inherit), and the program stops on the signal (SIGFPE), with
gdb and lldb-dap alike. A Python program's NumPy raises
`FloatingPointError` there instead (blit puts a `sitecustomize` of its own
first on the path for the session), which stops as an uncaught exception
does. Apple's and most Arm processors have no trap for it, so a native
program there runs on (Python's NumPy still raises). MATLAB has its own,
"MATLAB: stop on NaN or Inf".

#### Lines that lose precision

"Find the lines that lose precision" (`\ d % p`) builds the program the
Debug tab would start and runs it under a checker of its floating-point
arithmetic, on the machine the project is on. The lines where digits are
lost are underlined, with a note after them of how much and with which
inputs, and are listed in the Problems tab. "Show the lines that lose
precision" (`\ d % s`) opens the whole report: the results that went wrong,
each with the operations that caused it, then every operation found, the
worst first. **Enter** goes to its line.

"Follow a bad result to its cause" (`\ d % f`) goes from a result to the
operation that spoiled it: the results of the cursor's line, or one chosen
of all there are. A result with several causes lists them.

Two checkers are known, both tools of [Valgrind](https://valgrind.org):

- [Herbgrind](https://herbgrind.ucsd.edu) computes everything a second time
  with exact numbers. One run gives the bits each operation loses, the
  expression it computes, the values it lost them with, and the numbers
  printed, comparisons and conversions to integers that this spoils. It runs
  on Linux on x86-64.
- [Verrou](https://edf-hpc.github.io/verrou/vr-manual.html) tells where the
  leading digits of two numbers cancel, and can round at random. blit runs
  the program again and again: to see how many bits cancel at each line,
  which printed numbers change when every operation is rounded at random,
  and then on fewer and fewer lines, until those whose rounding spoils a
  result are left. The maths library's functions are among those rounded:
  one that spoils a result is told at the line that calls it. It runs on
  Linux on x86-64 and Arm; 2.6 or newer is needed, and 2.7 to find those
  calls. It does not tell the inputs, and the program should print its
  results and need no typing.

The first of them that the machine has is used; "Find the lines that lose
precision with…" (`\ d % w`) chooses. They are Valgrinds of their own, so
where they are not on PATH `blit.opt.debug.precision_path` names their
folders (`"/opt/verrou:/opt/herbgrind"`). Neither runs on macOS: there, open
the project on a Linux machine. Where there is no checker, blit says which
would run and where to get it.

Build with `-g`, or the lines have no numbers (Herbgrind reads no DWARF 5,
which is what compilers write now: blit asks `addr2line`, of binutils, for
its lines then). A program runs tens to
hundreds of times slower under them, so give it a small input; "Stop the
precision check" (`\ d % x`) ends it. A cancellation is not always an error:
two numbers that are exact may cancel and lose nothing, so look first at
those that a bad result leads back to. The notes go when their line is
changed, and all of them at the next check.

#### Results in lower precisions

"Compare an array in lower precisions…" (`\ d % n`) tells what half
precision, bfloat16 and the 8-bit floats do to a result. It asks for the
result in full (a file as [Comparing two arrays](#comparing-two-arrays)
takes: `.npy`, `.csv`, `.txt`, raw `.f32` or `.f64`), then for what was
computed in lower precisions, a format and a file each, in the same folder
or by their whole path: `f16=half.npy bf16=brain.npy e4m3=fp8.bin`. Leave
that empty to see what rounding alone would cost. The page has two tables:

- **What was computed**: how many of a result's values are the nearest its
  format has to the full ones, how many became NaN or infinite, the worst
  and the mean error in the format's *steps* (the distance between two of
  its numbers there), and the signal over the error in dB beside what
  rounding alone would leave. A result close to rounding's is as good as the
  format allows; one far below it was lost in the computing. The ten worst
  values follow, with the nearest number possible.
- **What rounding alone costs**: for each format its largest number, how many
  values are beyond it, how many become 0, how many are subnormal and keep
  fewer digits. For an 8-bit format, and any whose range is too small, a
  second row scales the values by a power of two first.

The formats are `f16`, `bf16`, `e4m3` and `e5m2` (the Open Compute
Project's, with 4 and 5 bits of exponent) and AMD's `e4m3fnuz` and
`e5m2fnuz`; PyTorch's and ml_dtypes' names (`float8_e4m3fn`) are known too.
A `.npy` of bfloat16 or of 8 bits does not say which it is, so the format
given with it does. A raw file's size tells whether it holds the format's own
bits, or `f32` or `f64` that the program widened them to; values that are no
numbers of the format at all are pointed out.

"Run a command in each number format…" (`\ d % r`) makes the results too: a
command with `{format}` where it is told the format (`./sim --type {format}
-o out-{format}.npy`), the file it writes, and the formats, the full one
first. `bf16=bfloat16` gives the name the command has for one. The runs are
made one after another in the project's folder, on its machine; their results
go to blit's cache, and a file that was there before is put back. "Stop the
runs in each number format" (`\ d % R`) ends them.

#### The first step that changes from run to run

A GPU program that gives another result each time has a race somewhere, or a
sum made in no fixed order, and the last result says nothing of where. "Find
the first step whose result changes…" (`\ d % c`) asks for a command and how
many times to run it, and compares each kernel's results in every run with
the first run's. It tells the first kernel whose result is not the same, in
how many runs, the line that launches it (also in the Problems tab), and the
values that differ. "Show the first step whose result changes" (`\ d % C`)
opens the report: **Enter** on a place goes there, **Enter** on a buffer
compares its two contents whole, and **t** reads its values as another type
(blit guesses, as no GPU library knows). "Stop looking for the step that
changes" (`\ d % X`) ends the runs.

What it says is one of these:

- **A kernel's result changes**: it was given the same, so the race is inside
  it.
- **A kernel was given other data**: the host changed a buffer before it, by a
  copy or a write.
- **The steps themselves change**: other kernels were launched, or other
  buffers made.
- **Only when kernels overlap**: each kernel is waited for at first, which
  hides a race between two of them. So if nothing changes, the command is run
  as often again with only the program's own waits, and the kernels launched
  before the first wait whose results change are listed.

The program is not built again, but `-g` gives the lines. blit builds a small
library with the machine's C compiler and loads it into the command
(`LD_PRELOAD`), so this works on Linux, here or over a remote project. It
knows programs that use the shared libraries of HIP, of CUDA (the runtime and
the driver) and of OpenCL. `nvcc` links its own copy of CUDA's runtime unless
told `-cudart=shared` (in CMake, `CMAKE_CUDA_RUNTIME_LIBRARY` set to
`Shared`). Buffers are what is compared: textures, images, OpenCL's shared
virtual memory and memory a program maps by itself are not.

Any other program, or one that keeps results on the host, can name its steps
itself. The function is there only while blit looks:

```c
extern void blit_step(const char *name, const void *data, size_t bytes) __attribute__((weak));
if (blit_step) blit_step("sums", sums, sizeof sums);
```

Every buffer is read back around every kernel, so give the program a small
input, and the same one: a seed from the clock changes everything. New device
memory is filled with zeros while blit looks, so a kernel that reads memory
nobody wrote repeats itself here though it may not elsewhere. In a command of
several processes, the first to use the GPU is watched.

### Crashes

"Open a crash…" lists macOS's crash reports
(`~/Library/Logs/DiagnosticReports/*.ips`) and opens the one chosen in the
Problems tab: the crash at the program's own frame, why it crashed (the
exception and signal), and the crashed thread's frames under it. On Linux
it lists systemd's cores (`coredumpctl`), and debugs the one chosen as a
core file.

A run configuration with a [board](embedded.md#the-board-probe-and-port) is
debugged on the board, through its preset: F5 builds it, flashes it,
resets it and runs to `main`, and *Attach to the running board* looks at
it as it is ([Debugging the board](embedded.md#debugging-the-board)).

### Debug bundles

*Save the debug state as a bundle to share…* (`\ d X`) writes a stop, with
all that is needed to look around it, as one file. blit on another machine
opens it, with neither the project, the debugger, the program running nor
the board. It asks for the steps that lead to it (`;` between them, Enter
for none), then where to write it (`blit-debug-WHEN.blitbundle` in the
project, or in home for one on another machine, to start with), and shows
the page the other person will see. In it are:

- the stop: up to 64 threads, their stacks, and the variables and
  registers of the frames near the top (16 of the stopped thread's, 3 of
  each other's), some levels deep, with the exception or
  [the fault report](embedded.md#the-fault-report)
- the program, and the project's sources on the stacks
- the logs (the last 2,000 lines of each): the last run's output, the debug
  console, what a board's serial and RTT tabs said, blit's messages
- the breakpoints and watches, a board's peripheral registers as read last
- the versions of blit, the system, the debugger and the compilers, the
  board, the project's commit, and the steps
- the project's `.blit/run.json`, `CMakePresets.json` and
  `.vscode/launch.json`

**Opening one.** *Open a debug bundle…* (`\ d <`), `blit FILE.blitbundle`,
or the file in the side panel. The Debug tab shows the stop as it did
there: threads, frames, variables that open, registers, and watches on
what was written down. It is to read only: stepping, writing and
expressions that would need the program say so. Beside it a page lists the
steps, the stack, the files and the versions; **Enter** opens a frame's
source or a file, **d** goes back to the Debug tab. The file is a
`.tar.gz`, so any tar opens it too: `stop.txt` has the stop as text, and
`README.txt` says what each file is.

**What is left out.** Before anything is written, these are put as
`[left out]`, or written over with `x` in the program, whose length and
addresses stay as they are:

- values of what is named a secret (`WIFI_PASS`, `api_token`, `aes_key`) in
  sources, settings, logs and variables, and every environment variable's
  value in the run configurations
- keys and tokens by their shape, and private keys
- those same values (of 6 characters or more) wherever else they are: a
  password in `secrets.h` is taken out of the program, the log and the
  memory a variable showed too
- home folders (`~`), the project's folder (`<project>`), and the names of
  the user and the machines
- the words of `blit.opt.debug.bundle_leave_out` (`{ "projectname" }`)

The page counts what was taken out, and says what is not in the bundle at
all: shells' tabs, which may hold anything, and the program when it can't
be looked through. Memory is not in it beyond what the variables show. A
secret under an ordinary name with no known shape is not found, so look
the page and its files over before you share one. Nothing is sent
anywhere by blit.

**What to look at.** The finished bundle is looked through once more, for
what cleaning leaves: a name of yours or the machine's, a folder or a word
you asked to leave out written in other capitals or as a part of a longer
name (`CASEY_DIR`, `bench-7x`). The page of a bundle just saved lists those
places first, under *Look at these before you share it*: the file and its
line, or the field (`step 2`), and what it seems to be, not the thing
itself. **Enter** opens the file there. The list is not in the bundle. It
says nothing of pictures, or of what a program's memory holds.

## Profiling

The side panel's **Profile** tab records a program with the system's
profiler and shows where its time went, where its memory came from, or
where its threads waited:

![a profile of the demo program: its flame graph and the functions by time](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/profile.png)

- **perf** on Linux, **xctrace** (Instruments' Time Profiler) on macOS.
  Nothing else is needed; on a Mac, xctrace comes with Xcode. The raw trace
  it leaves in your temporary folder is removed as the recording ends.
- A **Python program** (a `.py` file, or a run configuration's
  `"module"`) is recorded by Python's own profilers instead, run with the
  [project's Python](python.md#the-projects-python): its time on the CPU by
  **Tachyon** (`python -m profiling.sampling run`, in Python 3.15 and
  later) where that Python has it, else by **py-spy** (`py-spy record
  --subprocesses`, so a `uv run` is followed into its Python; looked for
  on the PATH and in `~/.local/bin`; on Linux, x86-64 and ARM64, with
  `--native` too, so a C extension's frames are in the flame graph between
  the Python ones that call it and that it calls; `BLIT_PY_SPY_NATIVE=0`
  leaves them out); its memory by **memray** (`python -m
  memray run`, then `memray transform speedscope`: the allocations that
  make up its high-water mark), installed in that Python or on the PATH.
  Where neither can, its time is recorded by the standard library's
  **cProfile** (`python -m cProfile`), which every Python has: it times
  every call, so calls cost more than they do, and the profile's heading
  says so. Tachyon and py-spy are passed over on a Mac unless blit runs
  as root (they must read the program's memory), so there cProfile is
  what records; `BLIT_PY_PROFILER=py-spy`, `tachyon` or `cprofile` in
  blit's environment chooses one. The Profile tab says which will record
  (and has no Call stack row: the stacks are Python's). Where memray is
  not installed, Record says what to install. **Measure** offers its
  time, its memory, and what is only Python's: each line's time, its
  threads' waits, every call, the objects it keeps (see
  [Python programs](#python-programs)).
- **Program**: chosen in the box that opens files. An `ssh://host/path`
  program is recorded on that machine, with that machine's profiler (see
  [Working on another machine](remote.md#working-on-another-machine)).
- **Arguments** (split as a shell splits them, by spaces outside quotes,
  with nothing expanded), **Input file** (what the program reads as its
  standard input, a file on the program's machine; without one it reads the
  end of file at once; Backspace on the row takes it away) and **Working
  directory** (the program's folder unless set), then **Record**. The
  measurements below ("Count…", "Measure…", "Show…") give the program the
  same arguments and input. What you set here stays when blit takes the
  folder's run configuration again. **Stop** ends the recording early and keeps what
  was recorded. Where the folder has a build (its run configuration's
  `build`, else the Build tab's Build), Record runs it first, and records
  only if it went well.
- **Call stack**: frame pointers (the default) or DWARF, for perf and
  programs built without frame pointers.
- **Inline performance labels**: on or off.
- **Measure**: what the next recording is of, chosen in turn:
  - **Time on the CPU**: samples of what runs (the Time Profiler; perf).
  - **Memory first touched**: every page the program writes for the
    first time, by where it was written, in bytes: its new memory, as the
    system sees it (Instruments' Virtual Memory Trace, its "zero fill"
    faults; perf's page faults, a page each, with transparent huge pages
    off for the program run here). Neither needs Developer Mode on a Mac,
    as Instruments' Allocations would; and what is counted is memory
    used, not every allocation.
  - **Time waiting**: where the threads were blocked, and for how long.
    On a Mac, Instruments' System Call Trace: each system call by how
    long it took (a sleep, a read, a lock's wait). On Linux, perf's
    context switches, each by the time until its thread ran again (a
    thread only preempted is left out); this needs
    `kernel.perf_event_paranoid` at 1 or lower, and blit says so when it
    is not.
  - **Every allocation**: blit's own sampler put in front of the
    program's allocator (`DYLD_INSERT_LIBRARIES` on a Mac, `LD_PRELOAD`
    on Linux; a small library blit carries and writes out when it is
    wanted). It samples allocations by bytes, one about every 64 KB, a
    larger block always, each with its stack, and forgets a sampled block
    that is freed again; when the program ends (or Stop ends it) blit
    names the stacks with `atos` or `addr2line`, source lines and all
    (where that is not installed, each profile's heading says so, and its
    stacks have the names the sampler found alone), and opens two
    profiles: **Allocations**, every allocation by where it was
    made, in bytes, and **Held at the end**, those never freed: the leaks.
    `BLIT_ALLOC_RATE` in the program's environment sets another rate. On
    this machine only, and not for a program the system protects (one in
    `/usr/bin`, or signed to refuse it).

  - **GPU trace**, **GPU PC samples**, **GPU counters**: offered after
    those four for a program with HIP's code in it (its file has a
    `.hip_fatbin`), on its machine. Each runs one of ROCm's tools there:
    - **GPU trace**: `rocprofv3 --runtime-trace --kernel-trace
      --memory-copy-trace --marker-trace --output-format rocpd`. It opens
      as **GPU time**, the same as a rocpd database opened with "Open a
      profile…" (below).
    - **GPU PC samples**: rocprofv3's PC sampling, stochastic where the GPU
      can (an MI300, every 65,536 cycles: fewer lose samples there), else
      by host traps (an MI200), with the kernels traced beside them. Each
      sample counts once for the kernel it was in, at its source line (the
      kernel's own line where the code was inlined into it), so the source gets `●` labels as a CPU profile's
      does (with the code built with `-g`). Its tab is "GPU samples". A GPU
      that cannot be sampled (a Radeon RX 7900, say) gets rocprofv3's own
      words for why, and a program whose kernels were over before the first
      sample is said to need more work.
    - **GPU counters**: rocprof-compute's `profile` step, which runs the
      program once for each pass of counters and measures the roofline,
      then its `analyze` step into a database (whose Python packages are
      looked for first, before the program is run for minutes). The database opens as the
      [Compute tab](gpu.md#the-compute-tab). rocprof-compute's errors are shown
      without their colours: "gfx1100 is currently NOT supported by the
      profile mode", for one.

    What they make is kept on the program's machine: in the `profiles/gpu`
    of [the folder blit keeps for the project](install.md#where-blit-keeps-things) when the program runs on this one, else in the project's
    `.blit/profiles/gpu` there (or beside the working directory): the rocpd database, the CSV files, or the
    analysis database with the workload folder beside it, which
    [comparing runs](gpu.md#the-compute-tab) uses. blit looks for the tools on
    the PATH and then in `/opt/rocm/bin`, and says which is missing, and on
    which machine, with an Install button where blit can install it there.
    rocprof-compute runs with blit's venv of its Python packages where
    blit made one, and with `ROCM_VER` set from ROCm's own version file
    where ROCm 10's layout keeps it (`/opt/rocm/core-10.1/.info`) and
    `/opt/rocm/.info` is missing. `blit.gpu.engines` in init.lua gives a
    machine's own commands, by the machine's name (`here` for this one):

    ```lua
    blit.gpu.engines.mi300 = {
      rocprof_compute = { "env", "ROCM_VER=10.1.0", "rocprof-compute" },
      analyze = { "/root/rcvenv/bin/python3", "/opt/rocm/bin/rocprof-compute" },
    }
    ```

    Each is the words a command starts with: `rocprofv3`, `rocprof_compute`,
    and `analyze` (rocprof-compute's analyze step, which may want a Python
    environment of its own; without one it is `rocprof_compute`'s).

  The command search has "Record a memory profile…" and "Record a
  profile… waiting" beside "Record a profile…". A memory or waiting
  profile is a profile like the others: a flame graph and the functions
  by their share, its tab named "Memory: …" or "Waiting: …", its summary
  in megabytes or seconds waited.

Each recording opens in a tab of its own:

- A **flame graph**: each function above what called it, as wide as its
  share of the time. Click a frame to zoom into it; Esc zooms back out.
  The line at the bottom names the frame under the mouse with its total
  and self time. A graph deeper than its rows starts scrolled past the
  trunk every sample goes through (`_start`, the runtime, `main` when it
  only calls one thing), so what it branches into and the hottest frames
  are in view; the line above the graph says how many levels are out of
  view, and the wheel over the graph scrolls it. A frame's name is short:
  no namespaces, classes or arguments (an operator keeps its class,
  `vector::operator[]`).
- The **functions**, by self time, with total time and source line. Up
  and Down choose one (its frames light up in the graph); Enter or a
  double click opens its source. `/` lists only the functions with what you
  type in their names (every word, in any case), and the heading says how
  many of how many; Esc lists all of them again. A name is whole, without libc++'s
  `__1::` and `[abi:…]` or a container's default allocator; in a narrow
  tab the source column goes before the name is cut short.
- **Bottom-up**: `b` turns the graph over: the functions the time was
  spent in at the bottom, each as wide as its own time, with what called
  them above, out to the outermost caller. `b` again goes back.
- **Every path to a function, merged**: `f` makes the graph the chosen
  function's own: whoever called it, what it did is seen once, with all of
  its time (Space zooms into only the one path it was heaviest on). With
  `b` that tree is turned over: where the function's time was spent. The shares stay those of the whole program. `f` again, or Esc, gives the
  whole graph back.
- **Callers and callees**: `c` shows, in place of the list, the chosen
  function's callers and the functions it calls, each with the share it
  had there; Enter on one (or a double click) makes it the function
  chosen. `c` or Esc goes back to the list.
- **The timeline**, under the heading: a lane for each of the heaviest
  threads (six at most) across the time recorded, how much each ran in
  each stretch as a bar, a dot where it did not. Drag across it to choose
  a stretch: the graph and the list are then of that stretch alone (the
  heading says which); a click or Esc gives all of it back. From the
  keyboard, `v` chooses all of it, Left and Right then move the stretch's
  start by a column (with Shift by ten), and `o` makes it the end they
  move, and back; `v` again lets it go. They move the ends of a stretch
  dragged out as well.
- **Comparing**: "Compare with a profile…" in a profile's tab chooses
  another of those made or opened as the earlier, and opens the two
  compared. The heading says what it came to in all ("0.72 s → 0.09 s
  (−87%)"). They are compared by time: the later's flame graph has each
  frame coloured by how much more or less time it took: red where it
  grew, blue where it shrank, the stronger the more, grey where it stayed
  about the same (a path the earlier had not counts as grown), so a
  program made 8x faster is blue all over. In place of the list, each
  function's own time before and after and the change, those that moved
  most first, with any the later no longer has (Enter or a double click
  opens one's source). `s` compares by share
  instead (where the time went, whatever it came to: after a speedup,
  what was left takes a bigger share), and back. Profiles that count
  different things (time and bytes) are compared by share only.
- **Threads.** The Profile tab lists the threads of the profile shown
  (when it has more than one), the heaviest first, with each one's share:
  Enter on one shows its own flame graph and its own functions in the
  profile's tab (the heading says which, and its share); *All threads*
  shows them all together again. Thread names are the program's own
  (`pthread_setname_np`), or what the profiler calls them.
- **For other viewers.** "Export the profile…" (`\pE`) asks for a file and
  writes the profile in front there: named `….json`, in
  [speedscope](https://www.speedscope.app)'s own format, each thread a
  profile with its samples in order; any other name (`.folded`), as
  collapsed stacks (`main;step;solve 120`), which `flamegraph.pl`, inferno
  and speedscope read. All threads and all of the time are written, whatever the
  tab is zoomed to, and "Open a profile…" reads both back.
- **Other tools' profiles.** "Open a profile…" reads a file, here or on
  another machine, as whichever of these it is, and opens it as blit's own,
  so every view above works on it, Compare included:
  - a rocpd database (rocprofv3's, or rocprof-sys's): the GPU's time, each
    kernel dispatch weighing how long it ran, with a lane for each GPU
    queue, and each memory copy on a lane of copies. The heading names the
    GPU. rocprof-sys's CPU samples are read too: each sample's stack, without
    rocprof-sys's own frames and its signal handler, weighing its thread's
    time between samples, on a lane for the thread (a trace with no GPU
    work opens as CPU time). Another machine's is asked there by blit's
    agent. Comparing two runs shows which kernel got slower.
  - rocprofv3's PC samples (`…_pc_sampling_stochastic.csv` or
    `…_host_trap.csv`), the kernels' names read from the
    `…_kernel_trace.csv` beside them.
  - speedscope's JSON: each profile in it a thread, sampled or evented.
  - collapsed stacks (`outer;inner;leaf 12`, a line each), as perf's
    stackcollapse, py-spy and `heaptrack_print -F` write them; a frame
    written `name (file.py:12)` keeps its file and line.
  - perf script's text, and blit's own kept profiles.
  - Python's own: cProfile's pstats file (`.prof`, `.pstats`), as a call
    tree shared out among each function's callers by what each call of it
    took; line_profiler's `.lprof`, each line's time and how often it ran
    beside its label (`● 48% · 5000 hits`); and Scalene's JSON, its stacks
    with their Python and native time (an older Scalene's, its lines),
    its memory's peak in the note. The first two are read by a small
    helper run with the Python where the file is (its folder's venv, else
    `python3`): line_profiler need not be installed to read its file.
    What `python -X importtime` prints, kept in a file, is each module's
    import under the one that imported it ("Time a Python import…" makes
    one and opens it: [Python](python.md#what-an-import-costs)).
  - a recording as the profiler left it: `perf.data` (read with `perf
    script`; one of page faults alone is shown as memory, one of context
    switches with `--switch-events` as waiting) or an Instruments `.trace` folder (chosen whole; its Time
    Profiler, Virtual Memory or System Call table exported with `xctrace
    export`, and the frames xctrace left unnamed named with `atos`).
  - Proton's, Triton's profiler: its `.hatchet` and `.hatchet_msgpack`
    files and its Chrome trace. Each kernel's time is at the Python line it
    is defined at, with how often it ran, and at the lines that launched
    it, a lane for each GPU (where a kernel is defined is looked up in
    Triton's cache on the machine the file is on). With PC sampling the
    samples are at the kernel's own Python lines, and `K` on an instruction
    in its [GPU code](gpu.md#triton-kernels) says what that line waited
    for; its instrumentation's cycles and its scopes' CPU time are read as
    well. (Written from Proton's own code, and not yet tried with a
    recording from a real GPU.)
  - Valgrind's: massif's `massif.out.*` (where the heap's peak came from,
    with the heap over time as a memory lane under the timeline) and
    callgrind's `callgrind.out.*` (its call graph as stacks, weighed in
    instructions).
  - heaptrack's `heaptrack.*.gz` or `.zst`, through `heaptrack_print`: the
    peak heap by where it was allocated.
  - Tracy's: a `.tracy` capture (exported with `tracy-csvexport`) or that
    CSV, each zone on its thread's lane.

![two profiles compared: what took longer in red, less in blue, each function before and after](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/profcompare.png)

### Attaching

"Attach the profiler to a running program…" lists your
processes and records the one chosen (`perf record -p`, `xctrace record
--attach`) until **Stop**; the profile opens as a recording does.

### Python programs

Four more things to measure of a Python program, in the Profile tab's
**Measure** or by a command, which records the program the tab has (or the
file in front). Each runs the program with the
[project's Python](python.md#the-projects-python), here or on the machine
it is on; what one needs that is not installed is named, and the others
work without it.

#### The time of each line

*Time each line of a Python program (line_profiler)* (`\` y t) runs it
under **line_profiler** (installed from the message where it is missing), every function of
the project's own files timed without a `@profile` in them, and the
program's top level too. The gutter then has each line's time beside its
number, red where it is more than half of its function's, yellow over a
tenth; after a line that took much, its share of its function and how
often it ran. The times go with *Inline performance labels*, move with
their lines as you edit, and one on a line you change goes. A
`.lprof` file opened with "Open a profile…" gives the same.

A line's time is with what it called, and timing every line slows a
program that runs many short ones; compare lines, not runs. Threads are
timed, processes the program starts are not.

#### Waiting for the interpreter lock

*Show what a Python program's threads wait for (the interpreter lock)*
(`\` y l) looks at each thread every 10 ms from inside the program, with a
runner of blit's own: nothing to install. The profile that opens has the
threads' waits as stacks under what they waited for, the interpreter lock
(the GIL) or another lock, and a page beside it says

- how long each thread ran, waited for the interpreter lock, waited for
  another lock or thread, waited for a core, and was in a call (a read, a
  sleep);
- where in the program they waited for each, and whose code held the
  interpreter lock meanwhile;
- what stands in the way of running without that lock on a free-threaded
  Python (3.13t and later): the extension modules that do not say they can,
  the ones built for the stable ABI, and, when it was run on a
  free-threaded Python, which import turned the lock on and where.

On Linux the system says how long each thread ran and what it is blocked
on, so the waits are exact but for the 10 ms. On a Mac the time on a core is the
system's and the rest is read from the line each thread is at: a thread
that waits for the interpreter lock after a call that blocked counts as
still in that call.

#### Every call, on a timeline

*Trace a Python program's calls (VizTracer)* (`\` y T) runs it under
**VizTracer** (installed from the message where it is missing) and opens what it wrote in the
Trace tab (as [system calls](#system-calls-on-a-timeline) are): a track for each thread, each call a
span, and the span chosen says where its function is (Enter goes there).
The trace is kept in the project's `.blit/profiles/trace`. VizTracer keeps the last million events; a longer
program's first ones are lost, and the tab says so. A `.json` that
VizTracer wrote itself opens with "Open a trace…".

#### Objects kept, and reference cycles

*Show what a Python program keeps, and its reference cycles* (`\` y k)
runs it with a runner of blit's own (nothing to install) and opens a page
of what is still held when it ends:

- the variables that hold the most, with how many objects are under each;
- each kind of object by how much there is of it: the line that made it,
  what keeps it alive (`store.CACHE[…]`, `app.worker.queue[…]`), and how
  many there were as the program ran, so that a leak's bars only rise;
- the reference cycles: objects that hold each other, which only Python's
  cycle collector frees, as a path (`Node.parent → Node.children[…] →
  Node`), how many, and where they were made.

**Stop** works for a program that does not end by itself, a server's say:
the page is of what it held then. Following every allocation makes the
program several times slower.

### Causal profiling (Coz)

![a causal profile: the lines ranked by how much faster the program would go, each with its curve](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/causal.png)

#### Causal profiling

"Profile with Coz: which lines would speed the
program up (causal profiling)…" (`\pC`, Linux) asks for the program and
its arguments (the Debug tab's, else the one the build made) and runs it
under [Coz](https://github.com/plasma-umass/coz) as a task, in the
program's folder. A sampling profile says where the time goes; a causal
profile says what making a line faster would do to the whole program, which
differs wherever threads wait for each other. Coz measures it by slowing
everything else down while a line runs, a different line and amount each
half second. The program says what progress is with Coz's `COZ_PROGRESS`
(from `coz.h`, a request done, a frame drawn) and is built with `-g`;
the longer it runs, the surer the result. As it ends, a report opens (the
project's state folder, `profile/causal-profile.md`), read as Coz's own
viewer reads it: the line to optimize first, every line by impact (the
largest normalized area under its speedup curve, as the viewer sorts them),
the best speedup measured and its samples, each linked to its place, then
each line's curve as a sparkline with its points ("50% → +33%": that line
made 50% faster, the progress point 33% faster). A line made faster that
slows the program (contention) shows its lowest point too. Few
measurements are shown, as the viewer's slider lowers to them, and said
so. "Open a Coz profile…" (`\pQ`) shows one made before
(`profile.coz` or `profile.jsonl`, either of Coz's formats, or several
runs' appended); "Open a profile…" passes a `.coz` file to it.

### A live heap map

"Run the program with a live heap map…" (`\ p h`) asks for the program and
its arguments (the Debug tab's, else the one the build made), runs it in a
terminal with blit's allocator in front of the C library's, and shows its
heap in a tab while it runs: every block that is held, where it is in
memory, who allocated it, and the holes between them. An allocations
profile samples and is read at the end; this has every block, now.

A row of the map is a stretch of memory, as in a hex dump, and each of the
allocator's arenas is under its name with how much of it is used. A block
has the colour of who holds it, as in the list below the map, and a hole is
left faint. So:

- **A leak** is red. A holder is said to keep growing once it has gained
  blocks at three reads or more, the last of them lately, and has never
  fallen a tenth below its most: `Keeps growing: open_session (server.c:88),
  +1.2 MB in 14,020 blocks over 35.0 s`. A cache that is still filling
  looks the same, so it says "grows", not "leaks".
- **A fragmented heap** is a map full of empty gaps. The third line says how
  badly: `Fragmented: 1.0 MB free is in 1000 holes, the largest 1.0 KB (99%
  of it elsewhere)`. Memory is free, and a block larger than the largest
  hole still does not fit.

Below the map is everyone who holds memory: the bytes and blocks held now,
how many were made and freed, the change since the map was opened, the
holder's bytes over time, and the innermost line of the program itself in
the call stack (not the allocator's or a library's). The cursor on a row
lights what it holds and dims the rest.

| | |
|---|---|
| Closer, further, all of it | `+`, `-`, `0`; Cmd+wheel or a pinch, about the mouse |
| What a block or a hole is | the mouse over it; a click keeps it, and lights its holder |
| The line that allocates it | Enter |
| Its call stack | `s` |
| Colours by age: just handed out is bright, old is dark | `c` |
| Another process the program started | `p` |
| Every holder, not the first 40 | `a` |
| Compared with another run's map | `d` |

When the program ends, or crashes, the map stays as it was then: what is
held is what was never freed.

The map is then kept with its run in [Recent
runs](build-and-test.md#recent-runs), one for each process (the 16 that
held the most), and **o** there opens it again. If blit ends before the
program does, the map is kept as the project is next opened. "Compare with
another heap map…" (`\ p d`, or `d` in a map's tab) lists the others the
project has and sets the earlier run against the later: each holder's bytes
and blocks in both, and the change. Who keeps growing in the later run comes
first, then who changed the most. A function whose line moved is still the
same holder.

- The program is run on this machine, on Linux or macOS. Building it with
  `-g` gives source lines, and `-fno-omit-frame-pointer` whole call stacks.
  Lines are named by `addr2line` (binutils), or `atos` on a Mac.
- A program linked statically, or one the system keeps from loading
  libraries (setuid, or protected on a Mac), runs without blit's allocator,
  and the tab says that its heap was never seen.
- Each allocation costs about a microsecond more. Four million blocks and
  65,000 different call stacks are kept; past that the tab says how many
  are not on the map.
- A board's heap is shown in the same way:
  [the board's heap as a map](embedded.md#the-heap-as-a-map), and so is
  [a GPU's memory](gpu.md#gpu-memory-over-a-trace), at any moment of a trace.

### Events, energy and the CPU

#### Counting events

"Count the Profile tab's program's events (perf
stat)" (Linux) runs the program under `perf stat` and opens its counters
(cycles, instructions, branch and cache misses, each with its rate) as a
table.

#### Energy

"Measure the Profile tab's program's energy (RAPL)" (`\pe`,
Linux) runs the program five times under `perf stat -a`. It reads every
energy counter the CPU's power PMU has: `energy-pkg` (the whole package),
`energy-cores`, `energy-ram`, `energy-gpu` and `energy-psys`. Then it
counts them again while the machine sits idle for as long as one run
took. RAPL measures the whole machine, so the idle reading is subtracted.
The page shows, for each domain, the joules per run and their spread, the
idle's share, the program's own share, and its mean power. When the same
program was measured before, it also shows the change since then, so a
change can be judged in joules as well as in time. Each domain's joules per
run and their spread are kept at the commit checked out as well, unless the
program failed, so ["What changed since the last
commit"](build-and-test.md#what-changed-since-a-commit) lists them
(`energy: app (pkg)`). Counting the whole
machine needs `kernel.perf_event_paranoid` at 0 or lower, or root; when
it isn't, the page says so. Virtual machines often expose the counters
but read them as 0. (The script's parsing was tested with perf 7.0's own
output; the counts themselves were not read on a real RAPL machine.)

#### Where the pipeline's slots go

"Show where the Profile tab's
program's pipeline slots go (top-down)" (`\pT`, Linux) runs the program
under `perf stat -M` with the CPU's top-down metrics, two levels of them:
on AMD's Zen, perf's `PipelineL1` and `PipelineL2` groups (frontend
bound, bad speculation, backend bound, retiring, then what each of those
comes to); on Intel's, `TopdownL1` and `TopdownL2`. It opens them as a
table, each with its share and a bar, the second level under the first,
and says which first-level one is largest. A CPU perf has neither for is
said to have none, and a machine with no perf that it isn't installed.

#### Counters by the group

"Count the Profile tab's program by a group of CPU counters (LIKWID,
perf)…" (`\pg`, Linux) lists the groups of counters that LIKWID and perf
have for the machine's CPU, each with what it is about: memory bandwidth,
floating point, branches, TLBs and so on. Type to narrow the list, and
Enter runs the program under the one chosen. The page has the group's
metrics, then its events. LIKWID counts every CPU, so a rate, a volume or
an energy is added up over them, with the least and the most that one CPU
had; a ratio is their mean. Which groups there are is the tools' own
knowledge of the CPU (Intel's, AMD's, Arm's and others'). An event the CPU
does not count, or that the kernel did not allow, is named at the page's
end, and a tool that is not installed is named under the list.

#### The CPU's roofline

"Place the Profile tab's program on the CPU's roofline" (`\pR`, Linux)
draws the program among the limits of its machine: how many operations it
does a second against how many it does for each byte it moves. The flat
lines are the most the CPU can compute, with vectors and without; the
slanted ones are the bandwidths of L1, L2, L3 and memory. The program has a
point for each level its data was counted at. A point near a slanted line
waits for that memory; one near the flat line is as fast as the arithmetic
allows.

- **The limits are measured.** blit builds a small C program there with the
  machine's own compiler (`$CC`, else `cc`, `gcc` or `clang`) and runs it
  with as many threads as the program kept busy. They are kept for the next
  time; "Measure the CPU's roofline ceilings again" (`\pH`) measures them
  anew. With no compiler there the program's numbers are still shown, with
  no limits to compare them with.
- **The program is counted by perf**, with the events that this CPU has:
  Intel's, AMD's Zen 3 to 5 and Arm's each count operations and bytes under
  names of their own. LIKWID's groups count what perf cannot. The tab
  "Roofline numbers" has every number, the events it came from, what each
  is known to leave out, and what this CPU does not count at all.
- **Memory** is counted at the memory controllers where perf may count the
  whole machine (`kernel.perf_event_paranoid` at 0 or lower), and then
  includes what other programs moved. Otherwise it is what the cores
  fetched, without what was written back.

#### Cache lines that threads take from each other

"Show the cache lines the Profile tab's program's threads contend for
(perf c2c)" (`\pF`, Linux) runs the program under `perf c2c`, which
samples loads that found their line changed in another core's cache. The
page lists those lines, the most waited for first. For each it shows the
struct's fields that lie on it, who reads and writes each one, and at which
source lines. The fields are marked in their struct too: `waited for 310
times in this run: on one cache line with tail, which consume() writes`.
"Hide the contended cache lines' marks" (`\pj`) takes the marks away.

Which field an address is comes from the program's debug information, so
build it with `-g`. A global variable is known by its address. For an
allocated struct blit takes the type whose fields best fit the offsets and
sizes that were read and written, then the types that the code there
names. Where two types still fit alike, the page names both.

The CPU must be able to sample memory accesses: Intel's can, AMD's with
IBS, Arm's with SPE. Virtual machines often cannot; the page then says so.
To find such fields without running anything, see
[Fields threads share a cache line on](c-cpp.md#fields-threads-share-a-cache-line-on).

#### Which memory each allocation landed on

On a machine with several memory nodes, a page lands on the node of the
thread that first writes to it, not of the one that allocated it. "Show
which memory node each allocation of the Profile tab's program lands on"
(`\pP`, Linux, programs on this machine) runs the program with blit's
allocation sampler in it and asks the kernel, while it runs, where the
pages of each sampled block are. The page has the machine's nodes with
their CPUs and distances, then a row for each line that allocated: how
much, which nodes it landed on, how much landed away from the thread that
allocated it, and how much was never touched. Below are the moves: when
pages went from one node to another, and whether the kernel's own balancing
was on. On a machine with one node it still shows what was never touched.

#### OpenMP

"Show the profile's OpenMP regions" (`\pO`) reads the CPU
profile in front for OpenMP: its parallel regions (the functions the
compiler outlines for each, GCC's `main._omp_fn.0` and Clang's
`.omp_outlined.`) and the OpenMP runtime (GCC's libgomp, LLVM's libomp,
Intel's libiomp5, known by the library each sample was in, so a runtime
without symbols is still found). It opens a report with a row for each
region: its time, the work done in its own code, the time spent waiting
in the runtime (spinning at a barrier or a lock, or the runtime's own
work), and its imbalance, (most − mean) / most of the threads' work, so
0% is an even share. Below that, each region's threads are drawn as bars
of work and waiting. A worker that waits at the barrier that ends a
region, after the region's function has returned, is counted to the
region it was last in. A CPU profile sees a thread only while it runs:
with `OMP_WAIT_POLICY=passive`, or once a thread's spin has run out and
it sleeps, its waiting is not counted. Kernels offloaded with `omp
target` run on the GPU, and the GPU's trace shows them (their names start
with `__omp_offloading_`).

#### MPI programs, rank by rank

"Run an MPI program, its output by rank…" (`\d@r`) runs a command that
starts one (`mpirun -np 8 ./solver`), on the project's machine. The run
configuration's command is offered where it is such a one, else the last
one run. blit asks the launcher which MPI it is (Open MPI, MPICH, Intel
MPI or Slurm's `srun`), has it say whose each line is with that MPI's own
option, and takes the labels off again. The *MPI ranks* tab then has every
line with its rank before it, whole where two ranks' lines were cut into
each other, and what went to standard error in red. In it:

- `f` filters: `0,3-5` those ranks, `error` the lines with that text,
  `3 error` both. After the ranks, or alone, goes anything of the [filter
  language](files.md#filters): `loss > 0.5 or nan`, with what the lines
  print as fields (`loss=0.7`), and `rank` and `text`. `a` shows all of
  them again;
- Enter shows only the rank of the line at the cursor (and again, all),
  `o` opens that rank's lines in a tab of their own;
- `s` splits the output into a part for each rank, ranks that printed the
  very same together, so the odd one stands out;
- `r` runs the command again, `w` runs it with its waiting recorded.

"Split this output by MPI rank" (`\d@s`) does the same with a terminal's
output or a log that is labelled already (`--tag-output`, `-prepend-rank`,
`srun --label`). "Stop the MPI run" (`\d@x`) ends it.

**Which rank the others wait for.** "Record where the MPI ranks wait…"
(`\d@w`) runs the command with a small recorder in every rank: a library
that times the MPI calls a rank can wait in (receives, waits, barriers,
reductions and the other collectives; from C, C++ and Fortran) and passes
each on. blit builds it with the MPI's own `mpicc`, once, and has the
launcher preload it, so the program is not built again; it has to use the
MPI library as a shared one. When the run ends, or is stopped, blit says
what it came to: *Rank 5 is slow: the others wait for it 62% of the run
(12.3 s each), most of it in MPI_Allreduce at solver.c:45*. Or that the
ranks wait for one another but not for the same one each time, that they
all wait alike (for the messages themselves), or that the work is even.

"Show where the MPI ranks wait" (`\d@m`) is the map of it: a row for each
rank, a column for each step, coloured by the share of the step the rank
spent waiting, with a dot on the rank the others waited for in that step,
and each rank's waiting in all beside it. A slow rank is the row that hardly
waits. A step is what the program itself repeats: from one `MPI_Allreduce` (or
other call every rank makes together) to the next, the least frequent one
made through the run; `s` chooses another, and `t` cuts the run into
slices of time instead, as it is when the ranks make no such calls. A click
or `h j k l` choose a cell, whose waiting and the call it was in are said
in the bottom row; Enter goes to that call in the source; `b` goes to the
step that was held up most; `c` colours by time waited rather than by
share; `i` lists the calls the ranks waited in, the longest first.

Calls made by a thread other than the one that started MPI are not
counted. A run of more operations than are kept
(131,072 a rank, fewer with more ranks) has neighbours joined, two or
more to a row of the record. The recorder's files are in the project's
state folder (on another machine, in the project's `.blit/mpi`).

#### The CPU's layout, and where threads ran

"Show the CPU topology"
(`\pU`) opens a tab that describes the machine's CPUs, read from Linux's
`/sys/devices/system/cpu`. The cores are grouped by the last-level cache
they share (on AMD's Ryzen and EPYC, each CCD's L3). Each core is listed
with its hardware threads (the CPU numbers the system gives them) and
its L2 and L1 caches, followed by the NUMA nodes. When the groups' caches
differ, as on a 9950X3D, where one CCD has 96 MB of L3 and the other 32
MB, the tab says so and gives the `taskset -c` CPU list that keeps a
program on the larger. With a CPU profile in front, the tab is about the
machine the profile was recorded on (another machine's, over its
connection), and adds where each of the profile's threads ran: its share
in each group and the CPUs it ran on most. blit's perf recordings keep
each sample's CPU (`--sample-cpu`); a `perf.data` recorded elsewhere
without it says so. On a Mac the tab lists the kinds of core (performance
and efficiency) and their caches from `sysctl`. macOS chooses where each
thread runs and has no CPU numbers to pin to.

#### What each instruction cost

perf records where in its function each
sample was (`symoff`), and xctrace where in its image; **I** in a
profile's tab (or "Show the profiled function's instructions by cost")
disassembles the function chosen in its list from its program
(`nm` finds it, `objdump -d -l` disassembles it, with its source lines)
and opens it with each instruction's share of the function's own time
before it. A program built since the recording disassembles as it is now,
so record again after building.

### Benchmarking commands

**Benchmark commands…** (`\` p n) times commands against each other. Type
one, press Enter, type the next one to compare it with, and so on; Enter
with nothing typed starts. One command alone is timed too. They run in the
project's folder on this machine, each through `sh`, in a terminal tab like
any other task: the status bar shows how many runs are done, and "Stop the
build" stops them. What the commands print is not shown, but for the errors
of each one's first run. A command that exits with an error is not timed,
and the terminal says so.

Each command first has a few warm-up runs, which are not counted: they
bring its files into the system's cache. Then the commands take turns, so
that a machine that slows down slows them all. When they are done, a page
shows them, the fastest first, with each one's median and mean time, its
range, its runs, its CPU time and how much its runs vary. A command is said
to take longer than the fastest only where the difference is beyond the
noise (a Mann-Whitney U test with p under 0.05, and at least 2%);
otherwise the two are the same, within the noise.

- A run far from the others is marked as an outlier (more than 3.5 robust
  standard deviations and 5% from the median), and the page says which run
  it was and how long it took. If only the first run was slow, a cache was
  still cold, and the page says to use more warm-up runs.
- A command is marked **noisy** when its runs vary by more than 10%, or
  when more than one run in ten (and at least two) is an outlier. A small
  difference cannot be seen in it.
- A command so short that starting `sh` is a good part of its time is
  pointed out.

The results are kept in the project's `bench/` folder, in [the folder blit
keeps for the project](install.md#where-blit-keeps-things), with the commit
they were made at, whether files had changed since that commit, and the
machine's power state. **Benchmark the same commands again** (`\` p N)
times the last ones once more. The page then sets each command against its
results at up to ten earlier commits, the newest of each, and says at the
top, and in a message, when a command is slower than at the commit before.
As the machine itself may be slower at another time, that has to be by more
than twice what the command's runs usually vary by ([the
rule](build-and-test.md#when-a-number-has-changed) for every number kept by
commit).
It also says when the machine's power state was different then. The times
are among the numbers of "What changed since the last commit" as well.
**Show the last benchmark of commands** (`\` p L) opens the page again.

`blit.opt.bench.warmup` (3) is the number of warm-up runs of each command,
`blit.opt.bench.runs` (10) the fewest timed runs, and
`blit.opt.bench.seconds` (3) how long a quick command is timed for, with
1,000 runs at most.

The same runs without a window, in any terminal:

```bash
blit --bench-commands --warmup 3 --runs 10 --seconds 3 --export-json out.json -- 'grep -r foo .' 'rg foo'
```

The file it writes has hyperfine's format, so tools that read hyperfine's
results read it too, and a file from hyperfine itself that is kept in the
project's `bench/` folder counts among the earlier commits.

### Build times and parameter sweeps

#### A build's times

"Read the build's times…" reads a build folder: every
Clang `-ftime-trace` JSON in it as one profile, each file compiled on a
lane of its own and what its compile spent its time on (parsing which
header, instantiating which template, which optimisation pass) as the
flame graph; and ninja's `.ninja_log` as another, its steps (compiles,
archives, links) on lanes as they ran at once. What to do about them is
another command's: [what makes the build slow](build-and-test.md#what-makes-the-build-slow).

#### Sweeping parameters

"Sweep a command over parameters…" runs a
command over a grid of values, for the work-group size or the problem
size that runs fastest: the grid and the command typed as
`BLOCK=64,128,256 N=1000..100000*10 : ./bench -n {N}` (each parameter a
name and its values, a range as `1..8` or `1..8+2` counting, `64..1024*2`
doubling; `{NAME}` in the command its value, and each also in the run's
environment as `$NAME`; at most 10,000 points), then a [Lua pattern](https://www.lua.org/manual/5.4/manual.html#6.4.1)
for a number to read from each run's output (`GB/s: ([%d.]+)`, its last
line that has it; empty for the time alone). Each point runs in turn, in
the project's folder on its machine with the project's environment, and
a *Sweep* tab shows each as it ends: its values, its time, the number
read and how it exited, the fastest in the accent. At the end the table
is written as CSV in the project's `.blit/sweeps` (another machine's in
blit's cache) and opened as a table, where `p` plots a column against
the rows. "Stop the sweep" stops it after the run going.

#### A sweep of FPGA builds

When the runs are FPGA builds (Vivado,
nextpnr, yosys, Lattice: their utilization and timing in the run's
output, or in reports it wrote under the project's folder), the sweep
also shows their trade-offs. Each point's resources (LUTs, FFs, BRAM,
URAM, DSPs) and timing (the design's WNS, else the slowest clock's Fmax)
are read as the Results tab reads them, and the points no other beats on
every count, the Pareto front, are marked ★. A report (`pareto.md`)
lists the front first, each point linked to its own results, and its
table (`pareto.csv`) opens plotted as a scatter of the first resource
against timing, the front a series of its own. Only for a project on
this machine.

#### Tuning a GPU kernel

"Sweep a GPU kernel over parameters…" (`\dgK`)
is the same sweep with each run's kernels traced, by the tool of the GPU's
maker: `rocprofv3 --kernel-trace --output-format csv` (from the PATH or
`$ROCM_PATH/bin`) or Nsight Systems' `nsys profile --trace=cuda`, read with
its `cuda_gpu_trace` report. Where both are there, the GPU the project's
runs see says which. With rocprofv3, beside its time, each point has the kernel that took the most GPU time,
its dispatches and GPU milliseconds, its VGPRs, SGPRs, LDS and
work-group size, and the occupancy they allow (waves a SIMD, and what
limits them, or "full" where nothing but the SIMD does) on the GPU it ran on, as rocprofv3 names it (where it does
not, the project's architecture: `blit.opt.gpu.arch`, or the first the
build names). The CSV has them all as columns (`kernel`,
`dispatches`, `gpu_ms`, `vgprs`, `agprs`, `sgprs`, `lds`, `scratch`,
`workgroup`, `occupancy`). With nsys, a point has the kernel, its dispatches
and GPU milliseconds, its registers a thread, its shared memory (static and
dynamic) and its block's size (`registers`, `shared`, `block`). (nsys's was tested with
a stand-in, written to its documented CSV columns.)

#### Comparing two arrays

"Compare two arrays…" (`\dgA`) checks a result
against a reference, a GPU's against the CPU's or a run's against one
saved: two files (NumPy's `.npy`; `.csv`, `.txt` or `.tsv` of numbers, a
header line skipped, rows by lines; raw `.f32`, `.f64` or `.bin`, float32
unless `dtype=f8`, `i4`, `u2`... is typed), then a tolerance:
`rtol=1e-5 atol=1e-8` (numpy's `allclose`, and its defaults: |A - B| ≤
atol + rtol · |B|, B being the reference), or `ulp=4` (within so many
units in the last place, for two float32 or two float64 arrays); NaN
equals NaN unless `nan=0`. The report opens in the Docs tab: how many
values differ and what share, how many are NaN in one alone, the largest
absolute and relative differences with their index in the array's shape
(`[1, 17]`) and both values, the most ULPs apart, the mean difference,
and the worst twenty. For two dimensions or more, |A - B| is written as a
`.npy` in blit's cache and opened as a picture, where the differences
are.

Two arrays that a notebook's kernel or a paused Python program holds need no
file: ["Compare two live arrays…"](python.md#arrays-seen-and-compared).

### Tracy

"Capture with Tracy…" asks how many seconds, runs
`tracy-capture` against a program built with Tracy on this machine, and
opens the capture.

Each profile is **kept** in the `profiles` of [the folder blit keeps for the project](install.md#where-blit-keeps-things)
being worked in (or the program's folder when none is), as
`program-date-time.blitprofile`. The Profile tab lists those it finds there
under the ones made since blit started, and Enter opens one again in its
tab, threads and source labels and all.

The profile shown also labels the code: a function that took time gets
`◆ 52% total, 48% self` after its definition, and a line that took more
than half a percent gets `● 52%`. Labels need debug information (build
with `-g`); without it the tab still shows the functions.

perf records user-space call stacks only (`--user-callchains`), which
works at the default `perf_event_paranoid` of 2 without root.

### Every call on a timeline

A profile says where time goes; a trace of each call says when, in what
order, and which one of a million was slow. "Open a trace…" (`\pt`) opens
two recorders' files in the Trace tab, each thread a track, each call a
span inside its caller's:

- **uftrace** (Linux; a program built with `-pg` or
  `-finstrument-functions`, or as it is with `-P .`): its recording is a
  folder, `uftrace.data`. Give the folder or any file in it, or
  `blit uftrace.data`, or right-click it in the file tree, *Open its
  trace*. Arguments and return values (`uftrace record -a`, or `-A` and
  `-R`) are in a call's fields (`K`) and beside it at the cursor. A
  forked process is a group of its own. Where the recorder noted it, a
  wait is a span *not running (switched out)* inside the call that
  waited. Its events, and the records it lost, are instants; the heading
  says how many were lost. Of `-k`'s recordings, the kernel's functions
  are not shown, and the heading says so.
- **magic-trace** (Intel PT: every call of the last milliseconds, the
  program built as usual): its `trace.fxt`, `.fxt.gz` or `.fxt.zst`. A
  call that began before the recording did is shown from as early as it
  could be, and says so. Another program's Fuchsia trace (`.fxt`,
  `.ftf`) opens too: its spans, async spans, flows (`f`), counters and
  instants.

Enter on a call goes to its function. Its line is the recording's own
(`uftrace record --srcline`, magic-trace's debug information), else the
program's or library's debug information (`-g`), if it is where it was,
beside the recording or in a folder above it. A program built again since
is asked by the function's name. A source file that is somewhere else now
is looked for in the folder you work in, by the end of its path. On another
machine, the lines are those of that machine's programs outside `/usr` and
`/lib`, and its files are opened.

`/` finds functions by name, or by their arguments or source, `n` and `N` go
through their calls. `m` and a letter puts a marker at the cursor, and `'`
and the letter goes to it, as in a [wave tab](hdl.md#waves): each marker in
the window is under the ruler with how far it is from the cursor. `M` goes to
the last one set, and the bottom line says how far that is, in the window or
not. The window, the cursor, the groups folded, the tracks hidden and the
markers are kept for the file, and there when it is opened again; of a trace
recorded again, what is still in it. `v` and then Enter makes a
profile of a range: each function's own time in it. Dragging the mouse over
the tracks makes a range too (a click lets it go), and dragging over the map
of the whole trace above them moves the window. A
recording of gigabytes opens too, the tab saying how far it is: 1 GB
(33 million calls) takes about 4 seconds and 2 GB of memory, and moves as a
small one does.

### System calls on a timeline

"Trace a command's system calls…" (`\pS`) asks for a command, runs it in
a terminal tab in the folder you work in, and opens what it did as a
trace when it ends: a group for each process, a track for each of its
threads, and each system call a span as long as the call took, named by
the call (`openat`) and, where it failed, by its error (`openat ENOENT`:
`/` finds them). The call's whole line (its arguments and result) is in
its fields (`K`), which `/` looks in too (a file by its path). Signals and
exits are instants.

- On Linux, the command runs under `strace -f -ttt -T -yy`, its
  children followed. A process is named by the programs it ran (`sh →
  sleep`), and a thread is told from a process by how it was made.
- On a Mac, `fs_usage -w` watches the command's program by its name
  (its file-system, network and exec calls, with the paths): it needs
  root, so `sudo` asks for your password in the terminal first.
  fs_usage names a thread but not its process's number, and a child
  with another name is not watched. It also reports the disk writes
  other processes made meanwhile (`WrData`), each process a group of
  its own.

"Trace a running program's system calls…" (`\pA`) lists your processes and
traces the one chosen (`strace -p`, as root where the kernel's Yama
setting lets only a parent trace a process; `fs_usage PID` on a Mac)
until you press Ctrl+C in its terminal; then its trace opens.

"Open a trace…" reads a file of strace's (`-ttt` or `-tt`, with `-T`) or
fs_usage's (`-w`) output too. Their times are the wall clock's, so the
trace is on the time bus as it opens (see
[one time cursor across tabs](embedded.md#one-time-cursor-across-tabs)): a
slow `read` lines up with the log line or the current spike that came
with it. (`-tt` and fs_usage give the time of day: the day is the one
the file was written.)

"Plot a bpftrace program's numbers…" (`\pB`, Linux) runs a bpftrace
program (the `.bt` file in front, or one you type) as root and plots
its numbers as they come, in a wave tab that is on the time bus:

- each map it prints is a variable (`@reads` as `reads`, `@by[comm]` as
  `by_bash`, `by_cat`, ...), so `interval:s:1 { print(@reads); clear(@reads); }`
  plots reads a second;
- each `printf` line's numbers are too, as the serial plotter reads them
  (`printf("lat=%d size=%d\n", $lat, $size)`).

A histogram is not plotted (print a count, a sum or an average instead).
bpftrace's messages (probes attached, events lost, errors) are said as
they come. Ctrl+C in its terminal ends it. The traces and bpftrace's
output are kept in blit's cache (`systrace`), and dropped a day later.

### The calls between modules as a sequence diagram

**Show the trace's calls between modules…** (`\pq`, or `c` in the Trace tab)
draws how the parts of a program talk, from a run you recorded: a
[diagram tab](files.md#diagram-tabs) with a lifeline for each module and an arrow
for each call from one to another. It reads any trace the Trace tab opens
(Chrome's JSON, Perfetto's, rocprofv3's, strace's...), and the same run gives the
same diagram whichever of them it was written as.

1. In the Trace tab, zoom to the stretch you want, or mark a range (drag over the
   tracks, or `v`, then move the cursor). The calls that start in it are drawn.
2. Press `c` and choose the modules. The first row takes the few with the most
   calls between them; one module takes it and those it talks to; `Tab` marks
   several.

A module is what a call's name says it is in: a namespace or class
(`net::Http::get`), a library (`libz.so!inflate`), a Python or Go package, a file
(`uart.c:send`). The list's last rows tell modules apart another way, where the
trace says enough: by source file, source folder, category or thread. A call
whose name says no module counts as its thread's.

A call made through a module you did not choose is drawn from the module that
led to it. A call that starts another thread's work (a flow in the trace, a GPU's
dispatch) is an open arrow, which waits for no answer. Threads that call nothing
of each other's are drawn side by side in a `par` frame, those that did the same
as one.

The diagram fits a page, about 36 rows, however many calls there are. What
repeats is a loop (`×12`, or `loop 2 to 9 times` where it differs), and a
million calls of one loop are drawn in full. A run with less of a pattern is made
smaller in steps, and the lines over the diagram say which were taken:

- calls that differ only in what they call are one, what only some of them call
  marked `(sometimes)` or in an `opt` frame;
- where the order varies, each call is said once, in a loop that says so;
- a few very deep calls are left out;
- all calls from one module to another are one arrow, with the first names;
- calls made in others are said beside them;
- the rarest calls are left out, and a note says how many.

`j` and `k` or a click choose an arrow, and the bottom row says how many calls it
stands for, how long they took and when the first was. `Enter` goes to that call in the
Trace tab, and `s` to its source where the trace names it. To keep the diagram,
[save it](files.md#diagram-tabs) as text (`.mmd`, or into a `.md`) or as a
picture.

### Limits of profiling

- One recording at a time.
- Memory first touched counts pages, not allocations: blocks reused from
  the heap do not show. Every allocation samples them, on this machine
  only, and not for a program the system protects.
- Waiting on Linux needs `kernel.perf_event_paranoid` at 1 or lower (not
  for a Python program, which is looked at from inside).
- A function's label goes on the nearest line, at or above the first of
  its lines with time on it, that names it with a bracket after it; or on
  that first line, if none does.

