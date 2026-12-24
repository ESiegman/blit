# MATLAB

MATLAB's tasks in the Build tab, a MATLAB kept warm in the background, the command window, figures, live scripts, MEX files, coverage and Simulink models; GNU Octave where there is no MATLAB.

**Out of the box**, with MATLAB installed: its files open with colours,
the Build tab has Run the file, `runtests` and `buildtool`, and a MATLAB
is kept running in the background for them. MathWorks' language server
(it needs MATLAB R2021b or later) gives problems, completions and
navigation. With no MATLAB, [GNU Octave](#octave) runs the files instead.

![a MATLAB file with its Build tab tasks, and the figure it left in the Plots tab](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/matlab.png)

A folder with a `buildfile.m` (MATLAB's build tool), or a MATLAB `.m` file
at its top, has MATLAB's tasks in the Build tab, each run with `matlab
-batch` (as its `PATH` has it) in the output terminal:

| Task | What it runs |
|---|---|
| Build | `buildtool` (a `buildfile.m` only; the Run button's then) |
| Run the file | the file in front, in its own folder: `matlab -batch 'NAME; blit_figures'` (`blit_figures` only where it is: not on another machine) |
| Test | `runtests` over the folder and those in it, failing if any test does (with a `tests` or `test` folder, or a `buildfile.m`) |

A run configuration can run MATLAB too: `matlab` in place of `program`, a
statement for `-batch`, run with the MATLAB blit finds (as its language
server's, above) and ending with `blit_figures`, so that the figures it
leaves come to the [Plots tab](python.md#the-plots-tab):

```json
{ "configurations": [
  { "name": "orbits", "matlab": "orbits(100)", "cwd": "src" }
] }
```

MATLAB takes ten seconds and more to start, so while a MATLAB file is open
in a tab, or the folder worked in is a MATLAB project (it has MATLAB's
tasks), blit keeps a MATLAB running in the background, started as soon as
one is opened. Nothing in blit waits for it. A run of `matlab -batch` (Run
the file, Test, Build, a run configuration's statement) is run in it once
it is ready, and starts at once; a run while it is still starting waits
for it, which is sooner than a MATLAB of the run's own would be ready. Each
run starts as a new MATLAB would: the workspace, globals, functions and
figures cleared, the path, the warnings and the folder as they were, the
random numbers from the start; what it prints, its problems, its figures
and how it ends are what `matlab -batch` would give. A run with variables
of its own (a run configuration's `env`), on another machine, or while
another run is in it, has a MATLAB of its own as before. Stopping a run
(Cmd+.) interrupts the statement as Ctrl+C in MATLAB does (SIGINT), and
MATLAB stays; one that has not stopped five seconds later is ended, and
another started. Once blit's own features below have been used, the
MATLAB kept running is theirs, its workspace kept, and runs have MATLABs
of their own again. It goes a minute after the last MATLAB file is closed
and the folder is no MATLAB project, and when blit quits.
`blit.opt.matlab.session = false` keeps none.

## On another machine

With the project folder on another machine (over
SSH), the MATLAB kept running for blit's own features (the command window,
a script's %% sections, the workspace, the path, shadowing, Publish,
stopping on errors) is that machine's: blit looks for it there as it does
here (its login shell's `PATH`, else the newest in `/usr/local/MATLAB`,
`/opt/MATLAB` and `~/MATLAB`; the release pinned, if one is), and starts
it through blit's agent there, as a notebook's kernel is, in a session
folder in blit's cache there. Its figures are copied to the Plots tab here
as they are drawn (their pan and zoom, which MATLAB draws again, only for
this machine's MATLAB); Ctrl+C interrupts it there. Runs of `matlab -batch`
there have a MATLAB of their own.

## Octave

[GNU Octave](https://octave.org) runs MATLAB's language too, and is free.
Where no MATLAB is installed, blit uses the Octave it finds (`octave`, else
`octave-cli`, on the `PATH`, else where Homebrew, its Mac app, snap and
Linux's packages put it) in MATLAB's place: for the Build tab's tasks and a
run configuration's `matlab`, the command window, a script's sections, the
workspace, the path, stopping at errors, figures and the debugger. To use
Octave though there is a MATLAB, choose it with "Choose the project's
MATLAB…" (`\ m r`), or:

```lua
blit.opt.matlab.release = "octave"
```

Each run starts an Octave of its own (it takes a fraction of a second).
Before a script runs, blit makes what MATLAB would: the functions written
after a script's code, which Octave wants before it, and the installed
Octave packages its functions are in (`pkg load signal`), named in the
output. Errors and warnings are problems at their lines, as MATLAB's are.
The code of a live script runs too.

The first run says what the file uses that Octave lacks. "Run
the MATLAB file in Octave too (what it lacks)" (`\ m o`) runs the file in
front in MATLAB, then in Octave, each started anew, and opens a page with:

- how each ended, and how long it took;
- each function Octave lacks, its lines, and what to do: the Octave package
  that has it (`pkg install -forge datatypes`), or what to write instead;
- ways of writing that Octave lacks, or reads otherwise: `"a" + "b"` adds the
  letters' codes there, an `enumeration` block is a syntax error;
- the lines the two printed differently (white space, and digits that one
  shows more of, are not counted).

The Octave here is asked about each name, so the page is right for its
version and packages. With only one of the two installed, that one runs. With
no Octave, the page is from blit's own list, made with Octave 11.

Not in Octave: `dbstop if naninf`, exporting a live script by the Live Editor,
MATLAB Coder, toolbox packaging, MATLAB's `matlab.unittest` and `buildtool`,
and Simulink. blit names what is missing when one is asked for.

## Which MATLAB

blit finds the MATLABs installed: the `PATH`'s, and
each release under `/Applications` and `~/Applications` (on a Mac),
`/usr/local/MATLAB`, `/opt/MATLAB`, `~/MATLAB` and `~/.local/MATLAB`, the
newest first. "Choose the project's MATLAB…" (`\ m r`) lists them and
pins the one chosen in the project's `.blit/init.lua`:

```lua
blit.opt.matlab.release = "R2024b"   -- a release's name, or the folder it is in
```

[Octave](#octave) is in the list too, where it is installed.

Runs, tasks, the language server's and blit's own MATLAB then use it, and
the MATLAB kept running is started again with it. "Unpin" there takes it
away: the `PATH`'s again, else the newest, else Octave.

## The command window

"Open the MATLAB command window" (`\ m c`) opens
a tab of MATLAB at its prompt, in the terminals' split: a line typed after
`>>` runs when Enter is pressed, in MATLAB's workspace, which stays from
one command to the next; what it prints comes under it, an error's report
in red, and a figure it draws goes to the Plots tab (Enter on its line
there shows it). Up and Down go through the lines typed before, as
MATLAB's own window does: only those that start with what is typed (type
`plo`, then Up, for the last line that started with `plo`). The history is
kept in blit's cache, for the next blit too. Ctrl+C interrupts what runs
(SIGINT: MATLAB and its workspace stay), "Interrupt MATLAB" (`\ m i`) the
same; `clc` clears the tab; `exit` ends MATLAB, and the next line starts
another; "Restart MATLAB" (`\ m R`) does both. "Run the lines in MATLAB"
(`\ m l`) runs the selection, or the line, of the file in front. MATLAB
starts at the project's folder and runs its `startup.m`, if it has one.

## Sections

A script's `%%` lines divide it into sections, run as a
Python script's `# %%` cells are ([Notebooks](python.md#notebooks)): Ctrl+Enter
(Cmd+Enter on a Mac) runs the section the cursor is in, in the command
window's MATLAB (its variables are the command window's), and Shift+Enter
runs it and goes to the next. The first run opens the script's view
beside it, as a notebook's is: what each section printed is shown under
it there, a figure as its picture and an error as its report, and the
last line of it after the section's code in the script, until the section
is changed. A figure is shown there from the first time it is drawn, and
drawn again in its place while the section runs. "Run the MATLAB
section" (`\ m s`) and "Run all the MATLAB sections" (`\ m S`) do the
same from the command menu.

## The workspace

"Show MATLAB's workspace" (`\ m w`) lists its
variables in a table tab: each one's name, size, class, a glance at its
value, and for numbers the least, the greatest and the mean. It is listed
again after each command or section. Enter on a variable opens it as a
table of its own: a matrix's rows and columns; an array of more than two
dimensions asks which slice first (`:,:,2`, as MATLAB indexes it); a
struct's fields and a cell array's cells as a list, each opening in turn,
Backspace going back up. `string`, `table`, `datetime` and other objects
come as MATLAB's plain values of them (text, a struct of columns).

## The path

"Show MATLAB's path" (`\ m p`) lists its folders in a table
tab, each said to be the project's, added (since MATLAB started) or
MATLAB's own. Enter on one offers to take it off the path (`rmpath`), put
it at the top (`addpath`), or save the path. "Add a folder to MATLAB's
path…" (`\ m a`) asks for one. "Save MATLAB's path in the project's
startup.m" (`\ m P`) writes the folders added there, between two `% blit:`
lines (the project's own folders relative to `startup.m`), so that MATLAB
started in the project has them; what else `startup.m` has is kept. "Find
the project's functions that shadow MATLAB's" (`\ m h`) lists each `.m`
of the project that has the name of another function on the path (as
`which -all` finds it), and the one it hides.

## Stopping at errors

"MATLAB: stop on errors" (`\ m e`), "on warnings"
(`\ m W`) and "on NaN or Inf" (`\ m n`) turn MATLAB's `dbstop if error`,
`warning` and `naninf` on and off for the command window's MATLAB. Where
one stops it, the prompt is `K>>`, the file opens at the line, and the
command window says where: what is typed runs in that function's
workspace, `dbup` and `dbdown` move to the caller's and back (and the
lines typed after run there), `dbstep`, `dbcont` and `dbquit` are
MATLAB's, and Ctrl+C quits the debugger.

## Figures

A figure drawn in the command window's MATLAB (or a
section's) is drawn by MATLAB, off the screen, at the size of the Plots
tab, and shown there live: dragging pans it, the wheel zooms it about the
mouse, and two clicks go back to where it started, MATLAB drawing it again
at the new limits each time; `q` lets it go, and `x` closes it in MATLAB
too. "Export the figure…" (`\ m x`) has MATLAB draw the one shown into a
file at one of a few sizes: PNG at 800 × 600 for the screen (96 dpi),
1600 × 1200 for print (300 dpi) or a 3:2 slide (1920 × 1280), SVG, or PDF
of one column (6 × 4.5 inches) or half of one. A figure from a run (no
MATLAB keeps it) is saved as its picture.

**While a program runs**, its figures are shown as they are drawn: in the
command window, a section or a run from the Build tab, a loop that adds to
a plot and calls `drawnow` or `pause` is seen going on in the Plots tab, up
to four times a second. MATLAB draws them for blit whenever the program lets it
(at `drawnow`, `pause`, `figure`, `input` and the like), and at its end once
more; nothing need be changed in the program. In Octave it is at each
`drawnow` and `pause`.

## Data tips and brushing

MATLAB writes what each figure's axes draw
(its lines', scatters' and bars' data) beside the picture, as matplotlib's
figures do too (see [The Plots tab](python.md#the-plots-tab)). A click by a point
(within 12 pixels of it) shows its data tip after the figure's title:
its line's name (its `DisplayName`, else "Line 1"), x and y, and which
point it is. Dragging with Shift held brushes the points of that axes
in the rectangle drawn out, counted as it grows; let go, they are put
into the workspace of the MATLAB that drew the figure (the command
window's) as `brushed`, a row each, x then y. A figure from another
process has them copied instead, a line each. A figure whose process has
ended still has its data tips.

## MEX files

A MATLAB project with a MEX function's C or C++ (a file
with a `mexFunction`, or `mex.hpp`'s `MexFunction`) at its top or in a
`mex` or `src` folder has two more tasks in the Build tab: "Build the MEX
files" (each one, `mex -g` beside its source) and "Build the MEX file"
(the file in front). "Debug the MEX file in MATLAB" (`\ m M`) builds the
one in front (else the project's first) in the command window's MATLAB
(`clear mex`, so that the one loaded lets go of its file, then `mex -g`,
its folder put on the path), then attaches the native debugger to that
MATLAB (lldb-dap, or gdb), a session beside any under way. A breakpoint
in the C or C++ stops MATLAB when the command window calls the function,
with its stack and variables read as a program's are; F5 lets MATLAB go
on, and the command window has its prompt again. MATLAB's own `SIGSEGV`
and `SIGBUS` (its Java's, which it handles) pass without a stop. Built
again after a change, it is used at once by the MATLAB already attached
to. On a Mac, `mex -g` leaves the debug information in the `.o` files
beside the MEX file, so keep them.

## Systems and signals

"Plot a system's step, Bode and pole-zero…"
(`\ m t`) lists the workspace's systems (`tf`, `ss`, `zpk`, `frd`, `pid`
and the System Identification Toolbox's) and has MATLAB plot the one
chosen with `step`, `bode` and `pzmap`, three figures in the Plots tab.
"Plot a filter's response or a signal's spectrum…" (`\ m f`) takes a
`digitalFilter`, a struct with `b` and `a`, a matrix of second-order
sections (`freqz`), or a vector (`pspectrum`, at the workspace's `fs` or
`Fs` if it has one). They need the Control System and Signal Processing
Toolboxes.

## Live scripts

A live script (`.mlx`) opens as text to edit, in the words of MATLAB's own
plain-text live scripts: its code as written, `%%` between sections,
`%[text] # Title`, `%[text] ` lines with Markdown's `**bold**`, `*italic*`,
`` `code` ``, `[links](https://…)`, lists and `$equations$`. Its sections run
as any script's do, and saving writes the `.mlx` again. What the text has no
words for (a picture, a slider or a drop-down on a line of code, a table) is a
mark that stands for it, `![image](blit:3)`: move it, or delete it with what
it stands for.

Saving changes only what was edited. A paragraph left alone keeps the bytes
it had, with all of its formatting; everything else in the file (its styles,
its pictures, what other MATLAB releases put there) stays as it was, and a
script saved unchanged is the same document. Saved outputs stay where the
code is the same, and go where it changed, as they are of code that is no
longer there: MATLAB makes them again when it runs it. An App Designer app
(`.mlapp`) opens read only.

"Save the script as a live script (.mlx)…" (`\ m v`) makes one of the `.m`
in front: `%%` sections become headings, the comments under them text, the
rest code. A `NAMELive.m` (below) goes back to `NAME.mlx`, into the file
that is there after asking, so that a colleague can work in the Live Editor
and git can diff the text.

## Publishing

"Publish the MATLAB script as HTML" (`\ m H`) or "as PDF"
(`\ m D`) has MATLAB's `publish` run the saved script in front and write
it, its sections as headings, its comments as text, its output and
figures after the code, into an `html` folder beside it (a PDF opens in
blit). "Import the live script as a .m" (`\ m m`) writes the `.mlx` in
front as a plain script beside it: its code, its title and headings as
`%%` sections, its text as `%` comments, and the outputs it was saved
with, as text, under a last section.
"Save the live script as plain text (.m)…" (`\ m L`) writes it as
MATLAB's plain-text live script instead (the Live Code file format of
R2025a and later): its code as written, its title as `%[text] # `, its
headings as `%[text] ## `, its text as `%[text] ` lines (Markdown's
marks escaped), and the appendix MATLAB keeps at the end. It is a `.m`,
so blit edits and saves it as text, git diffs it line by line, and it
runs in MATLAB section by section as any script does here; MATLAB opens
it in the Live Editor. Its name is asked for, `NAMELive.m` first: a
`.m` of the same name as the `.mlx` would shadow it on MATLAB's path.
Pictures, controls and the saved outputs are left out (MATLAB
makes the outputs again when it runs it).

## Toolboxes

"Package the MATLAB toolbox (.mltbx)" (`\ m T`) has
MATLAB package the project (its `toolbox` folder, if it has one) with
`matlab.addons.toolbox.packageToolbox` into `release/NAME.mltbx`. A
toolbox packaging project (`.prj`, the Package a Toolbox app's) in the
project's folder is used as it is; otherwise the name is the folder's, the
version the one `Contents.m` says (`% Version 1.3 ...`, made `1.3.0`),
hidden files, `release/` and `build/` are left out, and the identifier is
made from the name, the same each time, so that installing a newer one
replaces the older. The products its code calls are listed on the page
that opens (and, in R2026b and later, written into the toolbox as what it
needs), with every file it holds.
"Show what the MATLAB function needs (files and toolboxes)" (`\ m d`)
asks MATLAB (`matlab.codetools.requiredFilesAndProducts`, the Dependency
Analyzer's reading) about the `.m` or `.mlx` in front: the project's files
it calls and theirs, files from outside the project it would need too, and
the toolboxes, each linked.

"Generate C from the MATLAB function (MATLAB Coder)…" (`\ m g`) asks for
the function's inputs as `codegen -args` takes them (a comment of the file's,
`% codegen -args {zeros(1,64,'single')}`, is offered first), then what to
make: C for a firmware (Embedded Coder's, where it is licensed), MATLAB
Coder's plain C library, or a MEX to test it in MATLAB. The kept MATLAB runs
`codegen` into `codegen/lib/<function>` (or `codegen/mex/`) beside the file,
and `codegen/` goes into the repository's `.gitignore`. A page opens with
MATLAB Coder's messages, each linked to its line, and the files it wrote.
Its message's **Copy into a firmware** asks for the firmware project and
copies the C and headers into `<function>_coder/` there (with MATLAB's
`tmwtypes.h` where the code includes it); a `CMakeLists.txt` there (as
STM32CubeMX writes) gets the sources and include folder added to the
project's target.

A run that stops on a function of a product that is not installed
("'rigidBodyTree' requires Robotics System Toolbox.") says so with an
**Install** button: MathWorks' installer, `mpm`, adds the product to the
MATLAB blit runs (`mpm install --release=… --destination=<matlabroot>`),
fetched from MathWorks into `~/.cache/blit/mpm` the first time when it is
not on the PATH. "Install a MATLAB toolbox…" (`\ m I`) does the same for a
product typed by name. Your license must include the product.

## What a project needs, and what slows the start

"Show the toolboxes and licences the project needs" (`\ m N`) reads all of
the project's `.m` and `.mlx` files and opens a page with each MathWorks
product they call: whether it is installed here, whether there is a licence
for it (`license('test', …)`, which takes none), and which functions need it,
in which file. The kept MATLAB is asked too
(`matlab.codetools.requiredFilesAndProducts`). With no MATLAB, the products
are those of the functions blit knows (some 1,500), so that you can tell what
to buy or ask for before installing one. Below is what the project lacks in
Octave, with the packages installed there.

"Show what slows MATLAB's startup" (`\ m u`) starts another MATLAB, timed,
and says what to look at first:

- MATLAB's own steps, from `-timing`, the longest first;
- your `startup.m`, timed line by line by the profiler (errors in it too);
- the folders added to the path: those that take long to list (a network
  drive's), and those that are gone;
- a licence asked of a server over the network, the settings' folder, and
  the toolboxes whose licences the start takes.

For Octave it starts it with your `.octaverc` files and without, and says
what they take.

## Simulink

"Show the Simulink model" (`\ m k`) reads the `.slx` in
front, or the project's (one picked when it has several), without
Simulink: each system, the top one first and then each subsystem under
it, drawn as its blocks and the lines between their ports in a [diagram
tab](files.md#diagram-tabs). A block chosen says its type and the
parameters set on it (where it is drawn left out), `Enter` on a
subsystem goes into its system (`Backspace` back out), `]` and `[` go
through the systems, and its tables (`t`) list every block's. "Run the Simulink model (sim)" (`\ m K`) has the MATLAB kept at its
prompt run `sim` on it, its folder on the path: each signal it logs
(`logsout`) and each output (`yout`) is plotted, a figure each, in the
Plots tab, and the run's output is left in `blit_out`. Running it needs
Simulink; reading it does not.

The command menu's `\ m` group has all of these. Each is a command, so a
script runs it by its name (`blit.run("Open the MATLAB command window")`).

What MATLAB says when a run ends in an error is read as a problem: at
`Error using solve (line 4)` where `solve` is the project's, else at the
first frame of the stack (`Error in main (line 7)`) in a file of the
project's, with its message; a file MATLAB could not read at its `Error:
File: ... Line: 3 Column: 9`; and each warning at the first of its stack's
frames (`> In solve (line 9)`) that is the project's. A frame names a
function, not a file: `solve>helper` is in `solve.m`, `pkg.solve` in
`+pkg/solve.m`, `Shape.area` in `Shape.m` or `@Shape/area.m`, looked for in
the folder the run is in, then as the project's one file of that name. An
error none of whose frames is the project's is listed under `matlab`, with
nowhere to go.

A live script (`.mlx`) opens read only, as the script it holds: its code
as written, a title or a heading as a `%%` section line, its text as `%`
comment lines (equations, pictures and the outputs saved with it are left
out; "Import the live script as a .m", above, keeps those outputs' text).
An App Designer app (`.mlapp`) opens the same way, read only, as its
classdef: its components as `createComponents` makes them, its callbacks
and properties, to read, search and go to definitions in. Edit it in App
Designer, which keeps the layout beside the code.
A MAT-file opens as a table ("Tables", below).

**Debugging and profiling a MATLAB run configuration** are MATLAB's
own, not a native debugger's or profiler's on its launcher:

- **F5** debugs it in the Debug tab, through blit's own debug adapter for
  MATLAB (`blit --matlab-dap`), which starts a MATLAB of its own at its
  prompt: the breakpoints in `.m` files are set there (`dbstop`, with
  their conditions), and the exceptions the Debug tab has on (errors, by
  default; caught errors, warnings, NaN or Inf: `dbstop if ...`), then the
  statement runs. Where it stops, the Debug tab has MATLAB's call stack
  (`dbstack`), each frame's variables (a struct's fields and a cell's
  cells under it), and its stepping: Step over is `dbstep`, Step into
  `dbstep in`, Step out `dbstep out`, Continue `dbcont`. Choosing a frame
  moves MATLAB there (`dbup`, `dbdown`), so that its variables and what is
  evaluated (the watches, a value under the mouse) are that frame's.
  Pause is not MATLAB's (Ctrl+C would end the run): a breakpoint is. The
  run ends when MATLAB is back at `>>`; stopping the session quits its
  debugger and ends that MATLAB.
- **Record** (the Profile tab) runs the statement with `matlab -batch`
  under MATLAB's profiler (`profile on`, the statement, `profile off`),
  and `blit_profile` (beside `blit_figures`) writes what it timed for
  blit: a profile of the functions, each one's time shared out among its
  callers, with each line's time and how often it ran beside the code.
