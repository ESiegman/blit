# MATLAB

MATLAB's tasks in the Build tab, a MATLAB kept warm in the background, its checker's fixes, hints from arguments blocks, checks of arrays and loops, the command window, figures, live scripts, MEX files, coverage and Simulink models; GNU Octave where there is no MATLAB.

**Out of the box**, with MATLAB installed: its files open with colours,
the Build tab has Run the file, `runtests` and `buildtool`, and a MATLAB
is kept running in the background for them. MathWorks' language server
(it needs MATLAB R2021b or later) gives problems, completions and
navigation. With no MATLAB, [GNU Octave](#octave) runs the files instead.

![a MATLAB file with its Build tab tasks, and the figure it left in the Plots tab](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/matlab.png)

A folder with a `buildfile.m` (MATLAB's build tool), or a MATLAB `.m` file
at its top, has MATLAB's tasks in the Build tab, each run with `matlab
-batch` (as its `PATH` has it) in the output terminal:

| Task | What it runs |
|---|---|
| Build | `buildtool` (a `buildfile.m` only; the Run button's then) |
| Run the file | the file in front, in its own folder: `matlab -batch 'NAME; blit_figures'` (`blit_figures` only where it is: not on another machine) |
| Test | `runtests` over the folder and those in it, failing if any test does (with a `tests` or `test` folder, or a `buildfile.m`) |

The [Tests tab](build-and-test.md#tests) lists each test of the files
`runtests` takes (`test*.m`, `*Test.m`, `*_test.m`), by the names MATLAB
gives them: a class's test methods, a file's test functions, and a script's
`%%` sections (`%% Is it 3?` is `test_a.IsIt3_`), or the script where it has
none. A test with parameters is one line in the tab, failed if it failed
with any of its values.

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

## Messages and fixes

What MATLAB's own checker (`checkcode`, the Code Analyzer) says of the
file in front is marked under the code as it is typed, with the words after
an error's line and after the line the cursor is on. It is the `mlint`
program of [the MATLAB blit finds](#which-matlab) that is asked, which needs
no MATLAB running. Where a language server checks the file, its messages
show instead: MathWorks' own says the same ones.

**Fixes and refactorings here** (`Option+Enter`, `Alt+Enter` on Linux) on a
line with a message lists what can be done:

- the fix the checker wrote for it ("Add a semicolon"),
- every fix of that kind in the file,
- **Hold back** the message, on this line (`%#ok<NOPRT>`) or in the whole
  file (`%#ok<*NOPRT>`), added to a `%#ok` that is there already.

"Make every fix MATLAB's checker has for the file" (`\ m V`) makes them all;
two that touch the same code are not made together, the second is there to
make after. Each of these is one step to undo, and none saves the file.

"Check the MATLAB file (checkcode)" (`\ m v`) puts the messages in the
Problems tab, where they are kept current from then on, and "Apply the
compiler's fix" makes the fix of the one picked. In a project on another
machine, or with a MATLAB that has no `mlint`, these two commands ask the
MATLAB kept at its prompt instead, and nothing is checked by itself.
`blit.opt.matlab.checkcode = false` turns the marks as you type off.

## Hints from arguments blocks

A call of one of the project's functions shows its signature as `(` or `,`
is typed, read from the function's `arguments` block: the argument being
typed in colour, then its size, class, validators and default, its comment,
and the first line of the function's help. An argument in `[ ]` can be left
out, and `Mode=` is one given by name. The mouse resting on a function's
name shows all of its arguments. No MATLAB is needed.

What may be typed there is completed:

- the values an argument may have, from `mustBeMember`, `logical` or an
  enumeration of the project's, quoted as they need to be,
- the names of name-value arguments that are not given yet, in either form
  (`Mode="fast"` or `"Mode", "fast"`), and a class's properties for
  `opts.?ClassName`. They come once one is begun, when only names can
  follow, or with `Ctrl+Space`.

It works for functions in the file, in the project's folders, in `private`
folders and in packages (`geo.plot.mark(`, and after `import geo.plot.*`),
for a class's constructor and static methods, and for the methods of an
object: one made by `s = Shape(3)` or declared `s (1,1) Shape` in an
arguments block, called as `s.area(` or `area(s, `, inherited ones and those
in an `@Shape` folder too. In a project on another machine, only the files
open in tabs are read.

## On another machine

With the project folder on another machine (over
SSH), the MATLAB kept running for blit's own features (the command window,
a script's %% sections, the workspace, the path, shadowing, Publish,
stopping on errors) is that machine's: blit looks for it there as it does
here (the `PATH`'s, else the newest in the folders of [Which
MATLAB](#which-matlab); the release or folder pinned, if one is), and starts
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

blit finds the MATLABs installed: the `PATH`'s (a script there that runs a
MATLAB by its whole path counts as that MATLAB), and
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

## Checks of arrays and loops

blit checks a `.m` file itself as it is opened and saved, Octave's too. It
reads the text alone, so it needs no MATLAB. What it finds is in the
Problems tab under "Checks" and the file's name:

| What it finds | Instead of | Write | ID |
|---|---|---|---|
| An array that grows each time round a loop | `for i = 1:n, y(i) = f(i); end` | `y = zeros(1, n);` before it | `AGROW` |
| `find` used only to index with | `x(find(x > 3))` | `x(x > 3)` | `FNDSB` |
| A slice copied again each time round, the same every time | `y(i) = sum(A(:, 1)) * i` in the loop | `s = sum(A(:, 1));` before it | `copy` |
| A whole array copied to change it, the first never read again | `b = a; b(1) = 0;` | `a(1) = 0;` | `copy` |
| A row and a column taken together, which makes every pair of them | `(1:n) + zeros(n, 1)` | `(1:n).' + zeros(n, 1)` | `expand` |
| A `parfor` loop MATLAB will not run in parallel | `y(i) = y(i-1) + 1` | a `for` loop, or `y(i) = i` | `parfor` |
| A GPU array taken an element at a time in a loop, or sent there again each round | `for i = 1:n, y(i) = g(i) * 2; end` | `y = gather(g * 2);` | `gpu` |

- **Growing** covers `x(end+1) = v`, `x = [x, v]`, `c{end+1} = v`, a
  counter's `x(k)`, and a struct's field. A loop known to run fewer than ten
  times is left alone, and so are an array emptied each round and a queue
  that is taken from as well.
- **Expanding** is said only where the code shows which way both lie:
  `1:n`, `linspace`, `zeros(n, 1)`, `A(:, k)`, an array filled by `x(i) =`
  (a row), an `arguments` block's `(1,:)`. Turning one in the expression
  itself (`x(:) - y.'`), or two different lengths, is taken as meant.
- **`parfor`** follows MATLAB's rules: whole numbers one after another, no
  `break`, `return`, `eval`, `load` or `save` of the workspace, no `parfor`
  inside another, and each variable a temporary, indexed by the loop's
  variable the same way everywhere, or gathered (`s = s + v`). A value set in
  the loop and read after it is said too: it stays on the worker.
- **The GPU** is `gpuArray`'s, and `oclArray`'s in Octave. A function that
  `arrayfun` runs there may not make arrays, set elements, or use `try` or
  `global`.

What cannot be told from the file is not said: a parameter's size, a
variable `load` or a script may have set, what a function in another file
returns. To accept a finding, end its line with `%#ok`, or `%#ok<AGROW>` for
that one alone; `%#ok<*AGROW>` accepts it in the whole file. `AGROW` and
`FNDSB` are MATLAB's own names for the same, so one mark serves both. Where
[MATLAB's checker](#messages-and-fixes) or its language server says one of
them of a line, blit leaves it to that message, which has the fix.
`blit.opt.matlab.checks = false` turns the checks off.

## The command window

"Open the MATLAB command window" (`\ m c`) opens
a tab of MATLAB at its prompt, in the terminals' split: a line typed after
`>>` runs when Enter is pressed, in MATLAB's workspace, which stays from
one command to the next; what it prints comes under it, an error's report
in red, and a figure it draws goes to the Plots tab (Enter on its line
there shows it). Enter on a line of the report that names a place in the
code (`Error in solve (line 7)`, `Error using ...`, or a file with a
syntax error) opens the file there, as it does on the line that says
where the debugger stopped. Tab completes the name before the cursor: a
variable's, a function's or package's on MATLAB's path or in its folder,
or, after a point, a field's of a struct, a table's column or an object's
property; where several go on from it, as far as they are alike, then
from a list. Up and Down go through the lines typed before, as
MATLAB's own window does: only those that start with what is typed (type
`plo`, then Up, for the last line that started with `plo`). The history is
kept in blit's cache, for the next blit too. Ctrl+C interrupts what runs
(SIGINT: MATLAB and its workspace stay), "Interrupt MATLAB" (`\ m i`) the
same; `clc` clears the tab; `exit` ends MATLAB, and the next line starts
another; "Restart MATLAB" (`\ m R`) does both. "Run the lines in MATLAB"
(`\ m l`) runs the selection, or the line, of the file in front. MATLAB
starts at the project's folder and runs its `startup.m`, if it has one.
The MATLAB [cells of a note](notes.md#matlab-cells) run in it too.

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

## Live values

"Show live values beside the MATLAB code" (`\ m =`) puts beside each line
of a script what it set, as you type. The code runs again each time
typing pauses, on the text as it is then:

```matlab
n = 4;                     % n=4
for k = 1:n                % k=1 │ k=2 │ k=3 │ k=4
  s = k * 2;               % s=2 │ s=4 │ s=6 │ s=8
end
x = linspace(0, 1, 100);   % x=1x100 double 0..1
```

A loop's lines have a value for each pass, the first eight of them and how
many more there were; `y(k) = ...` shows that element, not all of `y`. A short array is shown whole, a longer one by its
size, class and range, with how many of its values are NaN. An error is
shown in red on the line that raised it.

In a file of functions, the function the cursor is in runs on an example
call. The example is a `% example: fit([1 2 3])` comment in the function
or just above it. Without one, blit asks for one and keeps it in
`.blit/examples.json`; a function with no inputs needs none. Its first
line shows what it was given and what it gave back (`xs=[1 2 3] ↦ t=6`).
The same command turns the values off.

The code runs in a second MATLAB, kept in the background while the values
are shown, never in the command window's:

- **Your workspace** is read, not changed: the variables that the code
  names are copied out of the command window's MATLAB, those up to 64 MB
  each, and copied again after something runs there. What the code sets
  stays in the copy. `clear all` clears only the copy.
- **Your files** are read, not changed: the system refuses that MATLAB
  every write outside a folder of blit's own (Landlock on Linux,
  `sandbox-exec` on a Mac), whatever the code or a program it starts
  does. MATLAB's own settings folders (`~/.MathWorks` and the like) are
  left open to it, since it does not start without them, and on a Mac the
  files of its own drawing program in the temporary folder, since no plot
  is drawn without those. Where the system
  cannot do this (a Linux kernel before 5.13), the code is not run, and
  blit says so.
- **The network and devices** are not closed to it. Code that sends a
  request or moves an instrument does so on each pause, so leave the
  values off for that.
- **A slow run is stopped** within a second, and the values up to there
  are kept, with the line it was at. MATLAB is interrupted as Ctrl+C does
  it, and started again if it has not come back after four seconds.

Without MATLAB, the code runs in GNU Octave (`octave-cli` on the `PATH`).
With both installed, a file written in Octave's own syntax (`#` comments,
`endif`, `x += 1`) runs in Octave and everything else in MATLAB. Figures
are drawn out of sight. Files on another machine and classes have no live
values. For Python there are [projection boxes](python.md#projection-boxes).

## The workspace

"Show MATLAB's workspace" (`\ m w`) lists its
variables in a table tab: each one's name, size, class, a glance at its
value, and for numbers the least, the greatest and the mean. It is listed
again after each command or section. Enter on a variable opens it as a
table of its own: a matrix's rows and columns; an array of more than two
dimensions asks which slice first (`:,:,2`, as MATLAB indexes it); a
struct's fields and a cell array's cells as a list, each opening in turn,
Backspace going back up. "Show the value at the cursor" (`\ n v`) in a
script opens the variable under the cursor, or the expression chosen, the
same way. `string`, `table`, `datetime` and other objects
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

### Filters rounded for hardware

"Quantize a filter from MATLAB…" (`\ m Q`) lists the filters in the
workspace, and "Quantize a filter from SciPy…" (`\ y q`) those that the
Python script in front makes. The one chosen is rounded to a number format,
its response before and after opens as a table with its plot, and its
coefficients are written as C, Verilog or VHDL in a new tab before it, to save.

**From MATLAB** it takes a `digitalFilter`, a `dfilt` or `dsp` filter
object, a discrete `tf`, `zpk` or `ss`, a struct with `b` and `a`, and the
plain variables: `b` and `a` (`b1` and `a1`, `low_b` and `low_a`, `num` and
`den`), a matrix of second-order sections with its `g` if there is one, `z`,
`p` and `k`, and a vector, as an FIR filter's taps. `fs` or `Fs` is the
sample rate.

**From SciPy** the script is run, as it stands in the tab, by the project's
Python, with no windows and what it prints let go, and stopped after two
minutes. What it leaves in its variables is listed: `b, a`, the sections of
`output='sos'`, `z, p, k`, a `dlti`, or taps. With no Python file in front it
asks for an expression instead: `signal.butter(4, 0.2, output='sos')`, with
`signal` and `np` there.

The options are one line, asked for with those of the last time in it:

| | |
|---|---|
| `format` | `Q1.15`, `i18`, any [number format](code.md#generated-tables-and-test-data) with a sign, or `f16`, `bf16`, `f32`, `f64` |
| `as` | `c` (a header of arrays), `verilog` (a header of packed `localparam`s, to include in a module) or `vhdl` (a package) |
| `form` | `auto`: the filter's own sections, and one of a higher order split into second-order ones; `sections`; `direct`: all in one |
| `scale` | `peak`: each section but the last scaled so that its output peaks at 1, the last given the gain that is left; `none`: the gains as they were designed |
| `shift` | `auto`: each section's `b`, and its `a`, share a power of two, the one with which they fill the format; `none`: a coefficient that does not fit is held at the limit |
| `round` | `nearest`, `floor` or `zero` |
| `name` | what the arrays, parameters or package are called |

A coefficient is its number over 2 to the format's fraction bits, times 2 to
its section's shift. The comments at the top of the source give the sum it
goes in, and each number has its value beside it. `a` is subtracted, as in
MATLAB and SciPy, and its first 1 is left out.

blit says how far the response has moved where the filter passes (within
3 dB of its peak), and **warns when rounding makes the filter unstable**: a
pole that was inside the unit circle is on it or outside. The warning is in
the source too. More bits help, and so do sections in place of `form=direct`:
an elliptic low-pass of order 6 at a twentieth of the band is unstable in one
section of `Q1.15` and less than 0.1 dB off in three. The response is worked
out from the numbers as they are written. It is that of the coefficients
alone: what the sums round and where they overflow is the design's to
choose.

## Live scripts

A live script (`.mlx`) opens as text to edit, in the words of MATLAB's own
plain-text live scripts: its code as written, `%%` between sections,
`%[text] # Title`, `%[text] ` lines with Markdown's `**bold**`, `*italic*`,
`` `code` ``, `[links](https://…)`, lists and `$equations$`. Its sections run
as any script's do, and saving writes the `.mlx` again. What the text has no
words for (a picture, a slider or a drop-down on a line of code) is a
mark that stands for it, `![image](blit:3)`: move it, or delete it with what
it stands for. A table is a line a row, `%[text] | a | b |`, between two lines
`%[text:table]` (one whose cells hold several paragraphs or a list is a mark).

Saving changes only what was edited. A paragraph left alone keeps the bytes
it had, with all of its formatting; everything else in the file (its styles,
its pictures, what other MATLAB releases put there) stays as it was, and a
script saved unchanged is the same document. Saved outputs stay where the
code is the same, and go where it changed, as they are of code that is no
longer there: MATLAB makes them again when it runs it.

"Save the script as a live script (.mlx)…" (`\ m X`) makes one of the `.m`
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
Either way a `.m` of that name that is there is asked about first
([a name that is taken](editing.md#a-name-that-is-taken)).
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
`codegen` into `codegen/lib/<function>` (`codegen/ert/` for a firmware's,
`codegen/mex/` for a MEX) beside the file,
and `codegen/` goes into the repository's `.gitignore`. A page opens with
MATLAB Coder's messages, each linked to its line, and the files it wrote.
Its message's **Copy into a firmware** asks for the firmware project and
copies the C and headers into `<function>_coder/` there (with MATLAB's
`tmwtypes.h` where the code includes it); a `CMakeLists.txt` there (as
STM32CubeMX writes) gets the sources and include folder added to the target
it makes, asked for when there are several (of an ESP-IDF project, choose
`main/`). A `CMakeLists.txt` that makes none is left as it is, and blit says
what to add to the build.

A run that stops on a function of a product that is not installed
("'rigidBodyTree' requires Robotics System Toolbox.") says so with an
**Install** button: MathWorks' installer, `mpm`, adds the product to the
MATLAB blit runs (`mpm install --release=… --destination=<matlabroot>`),
fetched from MathWorks into `~/.cache/blit/mpm` the first time when it is
not on the PATH. "Install a MATLAB toolbox…" (`\ m I`) does the same for a
product typed by name. Your license must include the product.

## Parallel pools and batch jobs

With Parallel Computing Toolbox, "Show MATLAB's parallel pool and batch
jobs" (`\ m j`) opens a tab of the pool the command window's MATLAB has and
of a cluster profile's batch jobs. Without the toolbox, or a license for it,
the tab says so.

The pool's row says how many workers it has, whether it has work, and how
long without any stops it. Under it, each worker has its machine and
process, and while the tab is on show, for workers on MATLAB's own machine,
the processor time and memory it takes and what it is working on: the
command that MATLAB is running (a `parfor` or `spmd` of it), or a `parfeval`
call. MATLAB does not say which worker has which call, so the calls are
listed below the workers, those running with their time and then those
waiting. While MATLAB runs a command it answers no questions: the load goes
on being measured, and the rest is from before the command. "Start or stop
MATLAB's parallel pool…" (`\ m J`, or `s` in the tab) starts one, on the
profile chosen and with as many workers as are asked for, or stops the one
there is.

"Send the MATLAB file as a batch job…" (`\ m b`) sends the script or
function in front (`b` in the tab asks for a file): it asks for the cluster
profile (MATLAB's own, whatever scheduler each is for), how many workers the
job's own `parfor` and `spmd` get, and a function's inputs, as MATLAB
(`{100, x}`: variables of the workspace can be named). A script starts with
an empty workspace. MATLAB's `batch` sends the files it needs along with it.
Jobs on this machine's own profile end when MATLAB does, so also when blit
quits; a cluster's go on.

The newest hundred jobs are listed, newest first: number, name, state, how
many tasks are done, when it started and how long it took. A job with a
failed task is shown as failed (MATLAB calls it finished), with each failed
task's error and line under it. A job that ends while blit follows it is
said in a message. In the tab:

| Key | What it does |
|---|---|
| Enter | On a failed task, goes to the line that failed: the project's own file, also where the worker ran a copy of it; on a job, lists what can be done with it (running it again, too); on the pool, starts or stops it |
| `c` | What the job printed, its errors' reports, and the cluster's own log where it has one |
| `o` | The job's results, as a table: a script's variables, or a function's outputs (`out1`, `out2`) |
| `x`, `d` | Cancels the job; deletes it, with its results |
| `b`, `s` | Sends a file; starts or stops the pool |
| `p`, `r` | Another cluster profile; everything asked again |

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

"Show the Simulink model" (`\ m k`) reads the `.slx` in front, or the
project's (one picked when it has several), without Simulink: each system,
the top one first and then each subsystem under it, drawn as its blocks and
the lines between their ports in a [diagram tab](files.md#diagram-tabs). A
block chosen says its type, the parameters set on it (where it is drawn left
out) and its sample time, `Enter` on a subsystem goes into its system
(`Backspace` back out), `]` and `[` go through the systems, and its tables
(`t`) list every block's. "Run the Simulink model (sim)" (`\ m K`) has the
MATLAB kept at its prompt run `sim` on it, its folder on the path: each
signal it logs (`logsout`) and each output (`yout`) is plotted, a figure
each, in the Plots tab, and the run's output is left in `blit_out`. Running
it needs Simulink; reading it does not. Models are not edited.

### Sample times and algebraic loops

Each block says its sample time under its name, the one set on it or the
one it takes from what feeds it, and in a model with more than one each has
an outline colour of its own. A time that is a variable's (`Ts`) is shown by
that name, and a block whose time the file does not settle says none. Under
the diagram's name are the times in it.

An algebraic loop, a circle of lines with no delay or integrator in it, has
its blocks and lines in red, and its blocks are listed in their order under
the diagram's name and in the tables. A loop goes through a subsystem's
ports to the blocks inside. One that passes through a block whose way from
input to output cannot be told from the file (an S-function, a model
reference) is said to be possible, not certain; a loop through an atomic
subsystem that has no such way inside is one Simulink makes by running the
subsystem as one block, and is said to be that.

### Generated code

What Simulink Coder, Embedded Coder and HDL Coder generate names the block
each part is from in its comments. blit reads those in the C, C++, Verilog
and VHDL files of the project, and links them to the model's blocks:

- In the model's tab, `Enter` on a block (`s` on a subsystem) goes to the
  code generated from it, picked from a list when it is in several places
  (its C and its VHDL, its declaration). A file of them already open beside
  the model has those lines lit as you go from block to block.
- "Go to the generated code, or back to its source" (`\ m G`) goes both
  ways. In a generated file it opens the model with the block that the
  cursor's line is from chosen; there, it goes to that block's code. On a
  line inside no block's code it goes to the one named last above it, and
  says so.

It works on functions too. In a `.m` file it goes to the C or the HDL
generated from the cursor's line, and in the generated file back to the
line. So it does for other generators that write where a line is from: the
Verilog of Chisel and CIRCT (`// @[src/Fir.scala:12:3]`), of Amaranth and
Yosys (`(* src = "fir.py:12" *)`), and Cython's C.

The comments have to be there: in Embedded Coder's settings, "Include
comments" (on unless turned off); in HDL Coder's, "Traceability style" as
"Comment Based"; MATLAB Coder's come with "MATLAB source code as comments",
which "Generate C from the MATLAB function…" turns on.

### Fixed point against floating point

"Compare fixed point with floating point…" (`\ m q`) says which signals of
a fixed-point design come out different from the same design in floating
point, from what time, and where it starts. It takes one of two things:

- **A Simulink model**, run twice by the MATLAB kept at its prompt: as
  designed, and with every type overridden by `double`. A copy of the model
  is run, with the output of each block logged; your model is not changed.
  It needs Simulink, and Fixed-Point Designer for fixed-point types.
- **Two tables** (CSV) of signals over time, one a run, with a row of names
  and then a row of numbers a time: a testbench's or a script's, from any
  tool. A `time` column is used when there is one, else rows are paired.
  Columns named after a model's blocks (`Kp`, `Controller/Kp`) are shown on
  that model, others on a page of their own.

You are asked how far apart the two may be: steps of the signal's type
(`2 steps`), a share of its largest value (`0.1%`) or a number (`0.01`). On the
model, a signal within that is green, one beyond it amber, and the first to
go wrong, with nothing before it that did, red. Each says how: it drifts
(the difference grows with time), it is at the end of its range
(saturated), it goes round its range (overflowed), or it is just too far
apart, with the time, the largest difference and how many steps that is.
`Enter` on the block shows its two runs drawn over each other and the
difference under them.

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

**App Designer apps** (`.mlapp`) open as their classdef, to edit and save
where App Designer's own Code View lets you:

- The body of each callback and of the startup function, and the app's own
  properties and functions (between the components and the callbacks).
- The rest is App Designer's: the components, `createComponents`, the
  functions' first lines. It is drawn faint, the status bar says "App
  Designer's, read only" with the cursor there, and an edit that would
  change it is not made. New components, callbacks and the layout are made
  in App Designer.
- A save changes the code in both places an app keeps it (the class MATLAB
  runs, and the model App Designer opens), and nothing else in the file.
  The result is read back before it is written; if it would not be the same
  app with your change, the file stays as it was and blit says why.
- An app is **read only**, and blit says why as it opens, when blit cannot
  be sure of it: one saved by a MATLAB newer than R2026b, one whose two
  copies of the code differ, one with something in its model blit does not
  know. App Designer can change those.
- A class is named as its file, so Save As under another `.mlapp` name is
  refused: use App Designer's. Save As to a `.m` writes the class as plain
  code.
- Formatting on save and the language server's edits are off for an app,
  and Git's change marks are not drawn (Git has the package, not its code).

Close the app in App Designer before you save it here: App Designer does
not look at the file again, and its next save would write over yours.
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
