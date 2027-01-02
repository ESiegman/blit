# Python and notebooks

One Python per project (uv, `.venv`, conda, or one you choose) runs everything: the language servers, the console, pytest, debugpy and the profilers. Figures land in the Plots tab, and notebooks run cell by cell.

**Out of the box**, with Python (or uv) installed: the project's Python
is found, and the console, Plots tab and notebooks use it. pyright or
basedpyright, ty, Ruff, pytest and debugpy, where the project's Python has
them, give the language server, lint, the Tests tab and F5. A missing one
is named, with an Install button.

On this page:

- [The project's Python](#the-projects-python)
- [The project's packages](#the-projects-packages): [Checking the environment](#checking-the-environment) · [What an import costs](#what-an-import-costs) · [Type checking](#type-checking)
- [The Python console](#the-python-console)
- [The Plots tab](#the-plots-tab): [Data tips](#data-tips),
  [Plotly, Bokeh and Altair](#plotly-bokeh-and-altair)
- [Debugging and profiling](#debugging-and-profiling)
- [Notebooks](#notebooks): [The notebook's view](#the-notebooks-view) · [Running cells](#running-cells) · [Time and memory of each cell](#time-and-memory-of-each-cell) · [Kernels that keep running](#kernels-that-keep-running)

## The project's Python

Each project has one Python, which everything that runs Python takes: the
Python console, the debugger's debugpy, a notebook's kernel, pytest and
coverage.py in the Tests tab, and the language server (pyright's and
basedpyright's `python.pythonPath`, pylsp's jedi environment, ty's
`environment.python`; a setting of
your own for the server that names one wins; ty reads it only as it
starts, so another Python starts it again). A folder in the project
with its own `pyproject.toml`, `.venv`, `venv` or `uv.lock` is a
subproject with a Python of its own: a file takes the nearest one at or
above its folder. The Python is, first to last:

- the one chosen for the project (below);
- `blit.opt.python.interpreter`, for every project: a path (`~/` for the
  home folder; one with a `/` that is not whole, such as
  `env/bin/python`, in the project's folder) or a command (`python3.12`,
  `uv run python`);
- the folder's `.venv`'s (or `venv`'s), IPython for the console where it
  has it;
- pixi's default environment (`.pixi/envs/default`) for a pixi project (a
  `pixi.toml`, or a `pyproject.toml` with `[tool.pixi]`);
- Poetry's for a Poetry project (a `poetry.lock`, or `[tool.poetry]` in
  `pyproject.toml`), as `poetry env info -p` names it;
- Hatch's default environment for a Hatch project (a `hatch.toml`, or
  `[tool.hatch.envs]` in `pyproject.toml`), as `hatch env find` names it;
- `uv run python` for a uv project (a `uv.lock`, or a `pyproject.toml`
  that names `uv_build` or `[tool.uv]`, as the Build tab knows one);
- the active conda environment's (`$CONDA_PREFIX`);
- else `python3`.

In a folder you have not trusted (see Trusting a folder in plugins.md),
none of the folder's own is run, not its `.venv`'s, pixi's, Poetry's,
Hatch's or uv's (which build the project, or take plugins its
`pyproject.toml` names): the chosen or pinned one, conda's, or
`python3`, and no venv is put first on a terminal's PATH.

It is found on a thread, by asking it its version and where it is (for a
folder on another machine, there, through blit's agent), and kept: it is
looked for again when a venv is made or taken away in the folder (as the
side panel hears of it), when blit comes to the front (it is asked again
only if it is another one), and when asked: "Find the project's Python
again". Nothing waits for it: what needs it first (the console, a
debugging session, a kernel) starts once it is known, a moment later.

For a Python file, the status bar names it, "Python 3.12 (.venv)" (with
what chose it: `.venv`, `venv`, `uv`, `conda NAME`, `pinned`, `chosen`,
`pixi`, `poetry`, `hatch`, or nothing for the PATH's), or, where what would run it is not installed,
that (`python3 is not installed on this Mac`, `uv is not installed on
lab` for a uv project; `The Python chosen is gone: ~/old/bin/python` for
one that was chosen, or set in the settings, and is no longer there); a click on it, or "Choose the project's
Python…", lists the Pythons there are: the project's venvs (any folder
in it with a `pyvenv.cfg`, pixi's environments in `.pixi/envs`), Poetry's
and Hatch's for a project of theirs, uv's for a uv project and those uv has
installed, conda's (the active environment's base and its `envs`),
pyenv's and those on the PATH. The one chosen is the project's (or the
subproject's) from then on, kept in its session; Automatic, the first
row, gives the choice back.

A terminal opened in a project whose Python is its folder's venv
(`.venv` or `venv`, a uv project's `.venv` too) has it activated, as `source .venv/bin/activate`
would: bash, zsh and fish (with blit's shell integration) set
`VIRTUAL_ENV` and put its `bin` first on the PATH at the first prompt,
after the shell's own files have run, so a PATH they set does not hide
it. `blit.opt.python.activate = false` leaves terminals as the shell
makes them.

## The project's packages

A pip project with no virtual environment has a **Create .venv** task in
the [Build tab](build-and-test.md#building). It runs `python3 -m venv
.venv`, then installs `requirements.txt` in it, or the project itself (`pip
install -e .`) where that has none. The project then uses it everywhere.
Where that Python cannot make one with pip in it (Debian's without
`python3-venv`), what it began is taken away and its words are in the
output. Projects of uv, Poetry, PDM, Hatch, Pipenv, pixi and conda have
those tools' own environments, and no such task.

These are in the `\` leader's **y** (python) group and the command palette:

- **Show the Python packages** (`\` y p) opens a tab of what the project's
  Python has installed (`pip list`, or `uv pip list` for a venv without
  pip), beside the version its lock file pins (`uv.lock`, `poetry.lock`,
  `pylock.toml`, `requirements.lock`, else `requirements.txt`'s `==`
  pins): *differs* where they do not agree, `-` where the lock does not
  have it, and those locked but not installed at the foot. Asked again,
  or on **r**, it reads them again.
- **Remove the Python package** (`\` y x) takes the package on the
  cursor's line in that tab out of the project, after asking: `uv
  remove`, `poetry remove` or `pixi remove`, from its dependencies (a
  development dependency's group too) and its environment, else `pip
  uninstall`. One the lock file does not have is only uninstalled. A
  `requirements.txt` or a `pylock.toml` that still names the package is
  said, and left to you. A package that is there only because another
  needs it is not in the project's list, which `uv remove` says in the
  task's terminal.
- **Install the locked Python packages** (`\` y u) puts right what
  *differs* or is missing: `uv sync --frozen --inexact`, `poetry
  install`, `pixi install --frozen`, else `pip install -r` of the
  requirements file (`uv pip install -r` for a `pylock.toml`, and for a
  venv without pip). The lock file is not changed, and what it does not
  have stays installed. Both run as a task in the Build tab, and the tab
  is read again after them. In the tab, **x** and **i** do the same.
- **Add the import's package to the project** (`\` y a) adds the package
  of the `import` or `from` on the line to the project, the project's way:
  `uv add` for a uv project, `poetry add`, `pixi add --pypi`, else `pip
  install` into its Python; the name is the distribution's where it is not
  the module's (`cv2` is `opencv-python`, `yaml` is `PyYAML`, `sklearn` is
  `scikit-learn`, `PIL` is `pillow`, `google.protobuf` is `protobuf`; what
  else is imported from `google`, a name several packages share, is said
  not to be known). It runs as a task in the Build tab,
  and the project's Python is looked for again after it. It is offered as
  a fix too: on a line whose import the language server could not resolve
  (pyright's and basedpyright's `reportMissingImports`, pylint's
  `import-error` through pylsp, mypy's and ty's `import-not-found`), the line has
  the fix mark in the gutter and Option+Enter's actions start with "Add
  the import's package to the project (yaml)".
- **Build the Python package** (`\` y b) runs `uv build` for a uv project,
  else `python -m build`, as a task; when it has built a wheel, **Show what
  is in the wheel** (`\` y w, also for any `.whl` or `.tar.gz` chosen)
  opens a tab of its metadata (name, version, dependencies) and each file
  in it with its size, so a file left out or one put in by mistake shows.
- **Go to the pytest fixture** (`\` y f) goes to where the fixture named
  at the cursor (a test's argument, say) is defined: in the file, then in
  each `conftest.py` from the file's folder up to the project's. pytest's
  own (`tmp_path`, `monkeypatch`, `capsys`...) are said to be its. **Show
  the tests' fixtures** (`\` r y) draws them all, with
  [what each costs](build-and-test.md#the-tests-fixtures).
- **Strip notebook outputs in commits** (`\` y s): see
  [Notebooks](#notebooks).
- **Annotate the Cython file (cython -a)** (`\` y C) runs `cython -a` (the
  project's Python's, so its `.venv`'s once the folder is trusted, else the one on the PATH; `--cplus` for a file that
  says `# distutils: language = c++`) on the `.pyx`, or `.py` in Cython's
  pure Python mode, in front, into blit's cache, and puts each line that calls into Python
  in Problems as a warning with Cython's score, the worst first on a page.
  The yellow lines of Cython's HTML, without leaving the editor.
- **Show a Python program's asyncio tasks…** (`\` y A) lists the Python
  processes running here; the one you pick is read with its own Python's
  `python -m asyncio pstree PID` (Python 3.14 and later), and the tree of
  its tasks, each with the coroutines it is awaiting in and where, opens
  on a page. A cycle of tasks awaiting each other is said first: that is
  the hang.
- **Show the Python import graph** (`\` y I) draws the project's modules
  and the imports between them (whole module names, else packages to as
  many levels as can be drawn), its import cycles with the line of each
  import in them and the fewest to cut, and the contracts of an import-linter configuration
  (`.importlinter`, `setup.cfg`, or `pyproject.toml`'s
  `[[tool.importlinter.contracts]]`: `layers`, in `containers` or not, and
  `forbidden`), each kept or broken. The imports that break one are errors
  in Problems; those its `ignore_imports` names (`*` and `**` too) are listed
  as accepted instead. The graph opens in a [diagram tab](files.md#diagram-tabs) (a module chosen: its
  imports, and `Enter` goes to its first), the cycles' imports in red, those to cut thick;
  the cycles and contracts are its tables (`t`).
- **Try a regular expression (Python's re)…** (`\` y R) asks for a
  pattern and runs it with the project's Python's own `re` over the
  selection, else the whole file: a page of each match with its line
  (a link to it) and each group, named groups by name. A pattern that does
  not compile says why, with a caret at the place. PCRE2, RE2, JavaScript's
  and Rust's engines can be [tried beside it](files.md#a-regular-expression-in-each-engine).
- **Quantize a filter from SciPy…** (`\` y q) runs the script in front,
  lists the filters it makes, and rounds one to fixed point for C, Verilog
  or VHDL, with its response before and after
  ([Filters rounded for hardware](matlab.md#filters-rounded-for-hardware)).

### Checking the environment

**Check the Python environment** (`\` y e) looks over what the project's
Python has installed and names what cannot work, on a page, each with the
file that shows it and the command that puts it right (uv's in an
environment uv made, else pip's). The faults are in Problems too. It looks
for:

- **Packages built for another Python or system**: a wheel whose tags this
  Python does not take (CPython 3.11's under 3.12, an x86-64 one on an ARM
  machine, one that needs a later glibc or macOS, one with the GIL under a
  free-threaded Python), compiled modules it cannot load, a library for
  another processor, a package whose `Requires-Python` leaves this version
  out, and packages left behind in `lib/python3.11` when the environment's
  Python became 3.12.
- **Modules that hide others**: a `random.py` or `yaml.py` of the project's
  that an import finds before Python's own or an installed package's. The
  folders looked in are those a program or a test is run from (the
  project's, `src`, one with a script, a `test_*.py` or a `conftest.py` and
  no `__init__.py`) and `PYTHONPATH`'s. Also two packages that each write
  the same file (`opencv-python` and `opencv-python-headless`), and, on the
  page only, installed modules Python's own come before.
- **Editable installs that point at the wrong place**: the source moved or
  deleted, another copy of the project than the one open (a second
  worktree), a folder that is now another project, or a `.pth` file or
  setuptools finder that leads elsewhere than the install says.
- **A virtual environment whose Python is gone**: `.venv` or `venv` made
  from an interpreter since removed, for which another Python is used.

Nothing is changed or fetched, and nothing of the project's is run. For a
project on another machine it is that machine's environment that is
checked.

### What an import costs

**Time a Python import…** (`\` y m) asks for a module or a `.py` file (the
one the cursor's line imports is offered, else the file in front), imports
it in a new process with `python -X importtime`, and opens the times as a
profile: a flame graph of each module under the one that imported it first,
with bottom-up, callers and Compare as for any
[profile](debug-and-profile.md#profiling). What Python imports to start
itself is under a frame of its own. The module's code runs, as in any
import; a file runs without being `__main__`. An import that fails part way
says why, and shows what it had imported. Output of `python -X importtime`
kept in a file opens with "Open a profile…".

### Type checking

[ty](https://docs.astral.sh/ty/), pyright, basedpyright and pylsp each serve
as a Python file's language server, with its type errors as you type: the
first installed, or the one the project is set up for (a `ty.toml` or
`[tool.ty]`; a `pyrightconfig.json`, `[tool.pyright]` or
`[tool.basedpyright]`). See [Language servers](code.md#language-servers).

**Check the project's types** (`\` y y) runs a checker over the whole
project as a task in the Build tab, its errors in Problems: ty, mypy,
basedpyright or pyright, each one the project is set up for (for mypy a
`mypy.ini`, `[tool.mypy]`, or `[mypy]` in `setup.cfg`), one after another in
one run. A project set up for none is checked by the first of those
installed beside its Python or on the PATH. Each is given the project's
Python. mypy checks the files its settings name, else the whole folder.

## The Python console

![a script sent to the Python console, and its matplotlib figure in the Plots tab](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/python.png)

"Open the Python console" starts the [project's
Python](#the-projects-python) in the terminals' split, as a tab named
Python (IPython, where a venv has it), in the project's folder (the
subproject's, for a Python file in front that is in one). Once started it
is used again, until it ends.

As a notebook's kernel does, the console imports again, before each
statement you type or send, the modules from its folder (not a venv's or
the system's) that have changed on disk since: edit a module, save, and
call it again without restarting. Python's own prompt does it through a
startup file of blit's (`PYTHONSTARTUP`, your own still run first) that
listens for each statement being compiled; IPython by its `%autoreload
2`. `blit.opt.python.autoreload = false` turns it off. A console on
another machine does not reload.

"Send the lines to the Python console" sends the lines selected (in Vim,
Visual mode's), or, with none chosen, the whole top-level statement the
cursor is in (a decorated `def` with its decorators, a call over several
lines, an `if` with its `elif`s and `else`), after which the cursor goes
to the line after it; the console is started if it is not. The lines go as a
bracketed paste, which Python's own prompt (from 3.13) and IPython take
whole, so a block keeps its indentation and the blank lines in it. Each
Return after the paste is sent a moment later, in a read of its own (one
in the same read as the paste is taken as part of it): one runs a line,
and for more than one a second is sent if the prompt then asks for more
(a continuation prompt with nothing on it: Python's own prompt, or a
block that ends indented) once the console has answered the first (for a
few seconds at most: one on another machine answers a round trip later),
never leaving an empty prompt after a block IPython ran on the first. Lines sent before the console has started
wait for it. A Python that never asks for pastes is sent the lines one by
one after five seconds, without their blank lines.

"Show the Python console's variables" (`\` y v) lists the names the
console has made, as "Show the notebook's variables" lists a notebook's
(what each is, its shape or length, the start of its value), in a table
tab named `Variables: Python console (N)`; Enter on one shows its value
as a table (a DataFrame, an array, a dict of columns, a list of rows),
written to a CSV by the console itself. The console is asked by a line
sent to it, so it must be at its prompt, not running something; the
answer is not printed.

The console is `\` y c on the command menu (and the project's Python is
chosen with `\` y i); sending lines has no key of its own: map it in
init.lua, for example
`blit.map("nx", "<leader>r", function() blit.run("Send the lines to the Python console") end)`.

## The Plots tab

What a Python process blit starts shows (matplotlib's figures, PIL's
`Image.show()`, OpenCV's `imshow`, [Plotly's, Bokeh's and Altair's
plots](#plotly-bokeh-and-altair)) comes to the **Plots tab**, to the
right, instead of a window of its own. Every process blit starts on this
machine (a terminal and what runs in it: Run, the tasks, the tests, the
Python console; the debugger's debugpy) inherits `MPLBACKEND=
module://blit_mpl`, a small backend blit writes to its cache with a
`sitecustomize` beside it (on `PYTHONPATH`) that hooks PIL and OpenCV as
each is imported (and then runs the `sitecustomize` the process had, if
any), and `BLIT_PLOTS`, the folder the pictures go to. A figure is drawn by
Agg at the Plots tab's size in pixels (else half the split in front's), as
it is when `plt.show()` runs. When the tab's size changes (the window, a
split made wider), a figure is drawn again at the new size by the process
that showed it, while that process is still running (a Python console, a
script waiting at `input()`, a debugger stopped in it): a thread of
blit_mpl's waits until the size holds, then draws its last eight figures
again, and the tab shows them as drawn now. A figure whose process has
ended, and a picture from PIL or OpenCV, is scaled instead. OpenCV's
`waitKey` does not wait (there is no window to wait on). A notebook's
kernel keeps its own, inline.

The processes blit starts on another machine (its terminals, Run, the
tasks, the kernel and debugpy there) get the same. The first time one
starts on a connection, blit writes blit_mpl and the `sitecustomize` to
its folder there (`~/.cache/blit/python`), makes a folder for this blit's
figures beside them (`~/.cache/blit/plots/`), writes the tab's size in it,
and gives every program it starts there the three variables (under the
host's own from `remote.hosts` and the program's own; `PYTHONPATH` is
blit's folder put before the one a login there has, or before theirs).
blit watches that folder through its agent, fetches each figure into the
Plots tab here as it comes, with its data, so that it is live here as
one drawn here is, and writes the tab's new size there as it changes, so that a
figure there is drawn again too; dropping one with `x` puts its file there
aside, and its process draws it no more. Where the folder is not there (a
Python blit did not start, with blit_mpl on its path), a figure is written
to the terminal as a kitty picture.

MATLAB's figures come too, from the runs blit starts (the MATLAB tasks
and a run configuration's `matlab`, under Building): each ends with
`blit_figures`, a function blit writes to its cache and puts on
`MATLABPATH` for every process it starts, which exports each figure the
run left open, whole, at the Plots tab's size (`print`), titled by its
`Name`, else its first axes' title, else its number. Outside blit, or with no
Plots tab, it does nothing; a script of your own can call it to show its
figures part way through.

The tab keeps every picture: `[` and `]` step to the one before and after,
`x` drops the one shown, `y` copies its file's path, `o` opens a Plotly,
Bokeh or Altair plot live in the browser. Its title says which of
how many it is, and the figure's window title. `blit.opt.python.plots =
false` leaves all of it out.

A matplotlib figure stays **live** while its process goes on, as a
window's would: dragging in one of its axes pans it, the wheel zooms
about the mouse, two clicks (or `h`) go back to its first limits, and
the bottom row says where the mouse is in the data (`x=4.93 y=50.4`).
Each change is drawn again by matplotlib in the process (a thread
blit_mpl starts there), so ticks, labels and lines are as matplotlib
draws them; a logarithmic axis pans and zooms as one. A script that
showed figures waits at its end for them, as `plt.show()` with a window
does, saying so in its terminal, until `q` in the Plots tab lets the
figure go (or `x` drops it, or Ctrl+C); `plt.show(block=False)`, an
interactive session (IPython, `python -i`, `plt.ion()`) and pytest do not
wait. A figure whose process has ended is a picture. `BLIT_PLOTS_LIVE=0`
in a process's environment leaves its figures pictures from the start.

### Data tips

blit_mpl writes what each figure's axes draw beside it
(its lines' data, its scatters' points, 200,000 a series at most). A click
by a point (within 12 pixels) shows its data tip after the figure's
title: the line's label (else "Line 1"), x and y, and which point it is,
on a live figure or one whose process has ended. Dragging with Shift
held brushes the points in the rectangle drawn out: they are copied, x
and y a line each, separated by a tab (a MATLAB figure's go to MATLAB's
workspace: see [MATLAB](matlab.md)).

### Plotly, Bokeh and Altair

A plot a script shows with Plotly (`fig.show()`), Bokeh (`show(p)`) or
Altair (`chart.show()`) comes to the Plots tab too, as a still picture, and
**`o`** there (or "Open the plot in the browser", `\` y o) opens it live in
the browser: a page beside the picture in blit's cache, which reads the
library's JavaScript from a file there too. In a notebook the picture is in
the cell's output, and `o` in the notebook's view (or `\` n w) opens the
cell's outputs with the plots in them live. A notebook saved with them keeps
what Jupyter keeps of each, and the picture.

**What draws the pictures.** Altair's are drawn by vl-convert (`pip
install vl-convert-python`), which makes its live page as well. Plotly's and
Bokeh's are drawn by their own JavaScript in Chrome, Chromium, Edge or
Brave, run for a moment with no window and a profile of its own. blit looks
for one on the `PATH`, in Applications on a Mac, and where Plotly's
`plotly_get_chrome` puts the one it fetches (`pip install kaleido` first); `BLIT_PLOT_BROWSER` in the
environment names another. Without one, kaleido 0.x (0.2.1) draws Plotly's.
Where what draws a plot is missing, a message, the terminal and the cell's
output say which, and `o` still opens Plotly's and Bokeh's live.

**The network.** Nothing is fetched to draw a picture or make a page: the
browser that draws is given no network, and the libraries' JavaScript is
that of the project's own packages. A chart whose data is at a web address,
and a Plotly map (its outlines and tiles are on the network), has no picture
for that reason, which is said; opened live, the browser fetches them as it
does for any page.

A Plotly plot with no size of its own is drawn at the Plots tab's size, and
again as that changes while its process lives. The others, and a plot given
a size, keep it. A script does not wait at its end for these plots. A
renderer you choose is left to its own way (`PLOTLY_RENDERER`,
`pio.renderers.default`, `alt.renderers.enable`), as are a Bokeh
application and `show` with a browser named; `output_file` still writes its
file. On another machine the script's pictures are drawn there, and the page
is brought here when `o` asks for it. A kernel on a Jupyter server is not
blit's to add to: its outputs come with no picture, and still open live.

## Debugging and profiling

F5 debugs a Python file with debugpy, run by the project's Python, and the
Profile tab records it with Python's own profilers: Tachyon or py-spy for
its time, memray for its memory. It also times each line, shown in the
gutter (`\` y t), says what the threads wait for and what needs the
interpreter lock (`\` y l), traces every call (`\` y T), and lists the
objects a program keeps and its reference cycles (`\` y k): see
[Python programs](debug-and-profile.md#python-programs). [Debugging](debug-and-profile.md#debugging)
and [Profiling](debug-and-profile.md#profiling) have the rest, including
attaching to a Python that is already running, and debugging Python and
native code together.

![a Python program stopped at a breakpoint under debugpy: its stack, its variables, the values after the lines](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/pydebug.png)

![a Python program's profile: its flame graph and the functions by their own time](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/pyprofile.png)

## Notebooks

A Jupyter notebook (`.ipynb`) opens as the script of its cells, as
Python, each cell after a `# %%` line (the percent format):

```python
# %% [markdown]
# # Orbits
#
# The first hundred steps.

# %%
import numpy as np
steps = np.arange(100)

# %%
steps.mean()
```

It can also be [imported as a note](notes.md#jupyter-notebooks-as-notes), and
exported again with nothing lost.

A Markdown cell's lines are commented, under `# %% [markdown]`; a raw
cell is under `# %% [raw]`. A blank line separates the cells, and is not
part of them. Text before the first `# %%` is a code cell. A line of a
cell's own that would read as such a line has a backslash there
(`# \%% x`), which is not saved. Cells are
added, moved and taken away by typing the lines. The language server
sees the script; its word that the expression a cell ends with is unused
(basedpyright's `reportUnusedExpression`, Ruff's `B018`) is left out,
that being the value the cell shows.

Saving writes the notebook back, as Jupyter writes one (two members a
line, keys in order, one space an indent), so that what changed is all
that differs. Each cell keeps everything the notebook had of it: its
outputs, its count, its id and metadata. One changed since it ran keeps
its outputs and count too, as Jupyter keeps them, until it runs again; a
new one is given an id. The notebook's own metadata (its kernel, its
language) stays. A new `.ipynb`, typed in blit, is saved as a notebook
too. When the file changes on disk it is read again, as any file is (a
kernel running goes on). A notebook on another machine (`ssh://`, or a
container's) is read and saved as one too.

Each code cell's outputs are shown after its last line, quieter, in a
line: the last line it printed, its result, `[image/png]` for a picture,
`[table]` for a table (or the size pandas says of a long one), or the
error's name and message. A cell changed since it ran shows none.

Outputs are saved as Jupyter saves them: a stream's text, and the text,
SVG and JavaScript in a result's data, as lists of their lines.

`blit.opt.python.strip_outputs = true` saves notebooks without their
outputs and counts (those of this session's runs stay on show).
To keep them in the file but out of git, "Strip notebook outputs in
commits" (`\` y s) sets the repository up to take them out as each
notebook is committed: by `nbstripout --install` where nbstripout is
installed, else by a small git filter of blit's (in `.git`, named in
`.git/info/attributes`, so nothing in the project changes). `git diff`
then shows only the cells' sources.

### The notebook's view

![a notebook as a script on the left and as Jupyter shows it on the right](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/notebook.png)

Opening a notebook (from the side panel, the finder, the command line or
a session) shows the notebook itself in a split to the right of its
script, as Jupyter shows it, read only: the script is what is typed in.
**Cmd+Shift+V** (Ctrl+Alt+V on Linux), in the script or the view, closes
the view and opens it again; closing the script closes it too. A second
notebook's view goes beside the first's.

- A Markdown cell is drawn as the [Markdown preview](files.md#markdown-preview)
  draws a file: headings, tables, code, math, pictures beside the
  notebook.
- A code cell is a block of code coloured by the notebook's language (its
  metadata says which), with Jupyter's `In [n]:` beside it (`In [ ]:` if
  it has not run, `In [*]:` while it runs or waits to). One changed since
  it ran says `edited` under its label, and its outputs are quieter: they
  are of other code (saving keeps them, as Jupyter does).
- A raw cell is its text, as it is.
- Under a code cell, every output in full, in order. Text a program
  printed is plain, what it wrote to stderr is tinted as an error is. A
  result has `Out[n]:` beside it. Of the kinds of data an output has, the
  richest blit draws is shown: an HTML table (a pandas DataFrame: its
  header, its index in bold, its columns aligned as it says, else to the
  right) as a table, with any text around it; LaTeX as math, drawn as the
  preview draws it (SymPy's results, IPython's `Math` and `Latex`, with
  any text around the formulas; what cannot be drawn as text); a PNG or
  JPEG as a picture; an SVG as a picture where the system reads SVG (on
  Linux, with librsvg), else its text; Markdown drawn; other HTML as its
  text; plain text as text; JSON indented. Data
  blit cannot draw (a widget, a PDF) is named, `[application/pdf]`, never
  shown as its base64.
- A table too wide for the view is not squeezed into it: its output's
  plain text (pandas' own) is shown instead when that fits, else the
  columns that fit and how many more there are.
- An error is its traceback, in the theme's colours: the colours IPython
  writes in (16 of them, 256, or any) are each the theme's colour nearest
  them in hue, on the tint for errors.
- An output longer than 60 rows is cut, with a line that says how many
  more lines there are. Long lines go on in the next row after a space,
  as Jupyter wraps them; a code cell's do too.

When the view is narrower than 50 columns the labels go above the cells
instead of beside them (and a count longer than four digits goes above
its cell).

The view follows the script's cursor: moving into another cell brings
that cell to the top of the view (if it is taller than the view, the
cursor's line a third of the way down); moving within a cell scrolls only
when the cursor's line is not on show. A click on a cell puts the
cursor on that line of the script (on an output, the cell's first line)
and gives the keyboard back to the script; the view stays where it is.
The wheel, the arrow keys, Page Up and Page Down scroll it, as the
preview's do.

#### Jupyter's command mode

With the keyboard in the view (Escape in the
script, where Vim's keys are off and nothing is selected, gives it the
keyboard, as Jupyter's Escape leaves edit mode; so does a click on the
view's tab), Jupyter's keys act on the cell the script's cursor is in,
and the view follows: **a** and **b** put a cell above and below, **d
d** deletes it, **m** makes it Markdown and **y** code, **o** opens its
outputs in the browser (where Jupyter's folds them), **j** and **k**
go to the next cell and the one before, **Shift+Enter** runs it and goes
to the next, **Ctrl+Enter** runs it and stays, **z** undoes, and
**Enter** edits it (the keyboard back to the script, at the cell).

The view is drawn on a thread of its own, as the preview is, so typing
never waits for it; typing in one cell draws only that cell again, the
rest being kept as drawn. An output's picture is written once to blit's
cache (`~/Library/Caches/blit/pictures` on a Mac, `~/.cache/blit/pictures`
on Linux), named by what is in it, and shown from there as any picture
is; one not shown for 30 days is removed from there.

The cells read from the notebook are its model: each code cell's outputs
as the file has them, and its count. Outputs a cell is given when it runs
replace its own in the model, are drawn in the view and the line after
the cell, and are what saving writes.

### Running cells

**Show the value at the cursor** (Command search) in a notebook works
out the expression chosen, else the name under the cursor (with its
dots: `df.head`), in the notebook's kernel, after the cells before it
have run, and shows it as a table in the table view, to scroll, sort and
filter: a pandas or polars DataFrame (pandas's index as columns of its
own, where it is not only 0, 1, 2), a Series, a pyarrow table, a NumPy
array of one or two dimensions (an index column first) or a tensor, a
dict of columns (any other dict: a key and a value a row), a list of
rows (dicts, a column each key; or lists) or of values. The Python
console and a program paused in the debugger show a value the same way.
Its tab is named by the expression and its rows; up to a million rows
are written (to a CSV in the temporary folder of the kernel's machine,
removed when the tab is closed or blit quits;
100,000 from a Jupyter kernel, whose messages they come in), more said
with a "+". A value that is no table is said, with its kind.

A DataFrame (pandas's, or what pandas makes one of: a Series, polars's
and pyarrow's tables, a NumPy array) is not written out: it is kept in
the kernel, and the table view asks the kernel for its rows a block at a
time as they come on show, its columns typed as pandas has them. Sorting,
filtering, finding (`/`), grouping (`gb`) and a column's figures (`i`)
are done in the kernel too, so a frame of millions of rows opens at once and only what
is drawn crosses (from a kernel on another machine as well). The tab
lasts while the kernel does.

"Plot the array at the cursor" (`\` n P) works the value out the same way and
plots it, as the table view's plot does (the first column across, the
rest each a line): a NumPy array, a list of numbers, a Series, a
DataFrame's columns.

"Show the notebook's variables" lists, in a table tab named `Variables:
NAME (N)`, each name the cells have made (not a module, a function or a
class, nor one starting with `_`): what it is, its shape or length, and
the start of its value (a frame's columns, an array's dtype and,
NumPy's, its first numbers). It is asked again after each cell runs, in
the same tab. Enter on a row shows that value as "Show the value at the
cursor" would.

#### SQL in a notebook

A cell whose first line is `%%sql` is a query that DuckDB runs over the
notebook's data frames, by their names, in the notebook's own kernel:

```python
%%sql
-- blit: as totals
SELECT city, sum(amount) AS total FROM sales GROUP BY city
```

It works as [a note's SQL cells](notes.md#sql-cells) do: the first 20 rows
are shown, `-- blit: as NAME` makes them a data frame for the next cells,
and "Show the value at the cursor" in the cell opens them all. The kernel
needs `duckdb` and `pyarrow` (or R's `duckdb`, `DBI` and `arrow`). If the
notebook has loaded an extension with a `%%sql` of its own (ipython-sql,
JupySQL), that one runs the cell. Jupyter without such an extension does not
know `%%sql`. With `-- blit: query ADDRESS` on the line after `%%sql`, the
cell runs on [that database](notes.md#sql-on-a-database) and needs no kernel.

In a notebook whose kernel is running and idle, completion asks the
kernel too (IPython's completer, else `rlcompleter` over its names): a
value's attributes after a dot, a DataFrame's columns, a module's names
join the list, marked `kernel`, after the language server's own (or
before the file's words where no server completes).

**Shift+Return** in a notebook (or "Run the cell (# %%)") runs the cell
the cursor is in, in the notebook's kernel, and the cursor goes to the
next cell's first line; in a Markdown cell only the cursor goes. "Run all
the cells" runs each code cell in turn. As in Jupyter:

- Cells wait their turn and run one at a time, each with its code as it
  was when it was run (typing in it meanwhile changes nothing). A cell
  running or waiting is `In [*]:`.
- When a cell starts, its outputs go; what it gives comes into the view
  as it comes (what it prints, a few times a second), and its count is
  the kernel's next. Printed text joins the text printed before it, and a
  carriage return writes over its line (a progress bar stays one line).
  What C code or a program the cell runs prints is caught too. While it
  runs, a long text is shown as its first lines, how many more there
  are, and its last; all of it when it ends (or the notebook is saved).
- The cell's terminal is as wide as the view draws its outputs
  (`COLUMNS`): a traceback's rules, a progress bar, a DataFrame's text fit
  it.
- Its outputs and count are put in the notebook, as Jupyter's JSON (what
  saving writes), the line after the cell shows the last of them, and
  the notebook has changed.
- An error (an interrupt is one) ends the run: the cells still waiting do
  not run.

The cells of a script with `# %%` (a notebook's, or any Python file's)
have Jupyter's commands too, in Command search: "Run the cell and stay"
(Ctrl+Return in a notebook, Cmd+Return on a Mac), "Run the cell and
insert one below", "Run the cells above", "Run the cell and those below",
"Insert a cell above" and "below", "Delete the cell" (its text to the
clipboard, as a cut), "Move the cell up" and "down", "Split the cell at
the cursor", "Merge the cell with the next", "Make the cell code" and
"Make the cell Markdown" (a Markdown cell's lines are its comments),
"Go to the next cell" and "the previous cell", "Go to a cell…" (`\nG`:
the Markdown cells' headings, and under them the other cells by their
number and what they begin with, to choose from), "Clear the cell's
outputs" and "Clear all the outputs". Each edit is one step to undo.

In the view, a traceback's places are links: Python's `File "path", line
N`, IPython's `File path:N` and `Cell In[N], line L`, blit's kernel's
`<cell N>`, and a warning's `path:N`. A click goes to the file's line, or
to that line of the cell that ran as `[N]`.

A widget's output (ipywidgets') is shown in a line, from the state the
notebook kept of it (Jupyter's "Save widget state"): a slider as
`IntSlider n = 7 (0 to 10)`, tqdm.notebook's bar as tqdm's own text bar;
with none kept, as it shows itself. In blit's kernel `tqdm.notebook` and
`tqdm.auto` draw text bars that move, not a widget that stays at 0%. To
move a number and see the cell again, use [a slider in the
code](#sliders).

"Open the cell's outputs in the browser" writes the outputs of the cell
the cursor is in as a page, `NAME-cellN.html` in blit's cache
(`~/Library/Caches/blit/outputs` on a Mac, `~/.cache/blit/outputs` on
Linux), and opens it in the browser: for what blit draws only in part, such as HTML
with scripts (an interactive plot, a
styled table), or a page too wide for the view. Plotly's, Bokeh's and
Altair's plots are live there, in a notebook Jupyter saved as well: the
project's Python puts their library in the page
([what they need](#plotly-bokeh-and-altair)). Each output is there as
Jupyter would show it, its richest kind: HTML as it is, scripts and all
(open only a notebook you trust, as Jupyter asks), SVG, a picture inline,
else its text; streams as text, stderr set apart, and an error's
traceback. A widget needs its kernel and is not drawn there either. The
page is the output as the notebook has it now: run the cell again and
open it again for a new one.

"Save the notebook as an HTML page" (`\` n h) writes the whole notebook,
or a script with `# %%` cells, as one file beside it, `NAME.html`, to send
or to keep: each Markdown cell laid out (its attached pictures, its
formulas and its links from cell to cell too), each code cell in its
colours with its number, and the outputs under it, as above. Everything
is in the file but what an output itself fetches from the web; Plotly's,
Bokeh's and Altair's plots are live in it. Nothing is run: a cell that has
no outputs yet has none in the page. The text is the one in the tab, saved
or not. A `NAME.html` blit did not write is only replaced once you say so.

Before each cell, the kernel imports again the modules from the
notebook's folder that have changed since they were imported (as
IPython's `%autoreload 2`), so a change to a helper module is in the next
cell run without restarting. `blit.opt.python.autoreload = false` leaves
modules as they were first imported.

#### Debugging a cell

"Debug the cell" (`\` n B), which F5 does in a notebook, runs the cell the
cursor is in under debugpy, in the kernel that is running, with everything the cells
before it have made. **F9** sets a breakpoint on a line, in this cell or in
any other whose functions it calls, before it has run or after; with none
set, the cell stops at its first line. A cell that
stops shows its variables, its stack, stepping, hovers, watches and the
console as [a program's](debug-and-profile.md#debugging) are shown, and the
stack's frames lead to the cells they are in. An error stops it where it was
raised; F5 goes on. *Restart* runs the cell again from its first line, and
*Stop* interrupts it. The kernel and its variables stay either way, and what
the cell prints goes under it as always.

It works in a notebook, in [a note's Python cells](notes.md#running-cells),
and in a script with `# %%` cells (by the command: F5 there debugs the script
itself), and on another machine. In a Jupyter kernel it goes through Jupyter's
own debug protocol, which ipykernel and the xeus kernels have; one with no
debugger says so. debugpy is taken from the kernel's Python, else blit's copy
is ([which debugger](debug-and-profile.md#which-debugger)).

#### Arrays, seen and compared

With the pointer resting on an array's name (or `K` on it), the hover shows
its type and shape, its memory and the device it is on, its smallest and
largest values and their mean, and how many of them are NaN or infinite, with
where the first ones are. Under that is a small plot: a line for one
dimension, a shaded map for two or more (the plane of the first NaN, else the
first plane), each place with a NaN marked `×` in red.

"Compare two live arrays…" (`\` n A) lists the arrays there are; choose the
one to check, then its reference, or type an expression (`out[0]`, `a.T`).
The report is that of ["Compare two arrays…"](debug-and-profile.md#comparing-two-arrays)
for saved ones, with the same tolerances: how many values differ, the largest
differences and where, the worst twenty, and a map of where they differ.

Both ask the notebook's kernel, or that of the note's cell at the cursor,
when it is idle, and else a Python program (or a cell) stopped in the
debugger. An array is a NumPy one or one of CuPy, PyTorch, TensorFlow, JAX or
MLX, or anything that gives itself through `__array__` or DLPack. A GPU's is
read piece by piece, never copied whole, and one too large to go over in a
moment is sampled, which the hover says. NumPy has to be installed there.

#### Stale cells

As each cell runs, the kernel reads the names it uses
and sets from its text, statement by statement. An augmented assignment,
an item or attribute set, a method such as `append` or `update`, and
`inplace=True` count as changing a name in place. Names that changed by
other means, such as `exec` or a star import, are compared before and
after the cell. A cell that read a name another cell has set since it
ran is *stale*. Its first line says so in amber, for example "⟳ stale: x
changed since it ran". "Run the stale cells" (`\` n x) runs those cells,
then the cells after them that read what they set, in order.
`blit.opt.notebook.reactive = true` does that by itself: after a cell
runs, the stale cells below it run. All of this is by name, so it is
approximate. A function that changes an object it was passed is not
seen. A restart forgets what the cells read and set.

#### Gather the code for a result

"Gather the code for this output"
(`\` n g) starts from the cell at the cursor's last run. It goes back
through the runs before it and keeps only the statements that set or
changed what the cell read, and what those read in turn. It writes them
in the order they ran to a new script beside the notebook
(`NAME-gathered.py`, with `# %%` cells), which it opens. A cell that
changed a needed name without its text saying so is kept whole.

#### Projection boxes

"Show the values beside the function (projection
boxes)" (`\` n p) runs the Python function the cursor is in on an
example call. Each line then shows the values it set, one column for
each pass through it (`x=1 │ x=2 │ x=3`). The `def` line shows the
arguments, and the `return` line shows what the function returned (↦).
Arrays show their dtype, shape and range, not their contents. An error
is shown in red on the line that raised it. The function runs again each
time typing pauses, on the text as it is then. The example is a
`# example: total([1, 2, 3])` comment in the function or just above it.
Without one, blit asks for one and keeps it in `.blit/examples.json`.
The run imports the module's own code first, but not its `if __name__ ==
"__main__":` part. It runs with the project's Python and stops after
five seconds. It only runs on the function it is turned on for, since
code with side effects (writing files, a GPU) runs each time. The same
command turns it off. It works on files on this machine. MATLAB and Octave
files have the same ([Live values](matlab.md#live-values)).

#### Sliders

A number in a cell's code can have a slider. Its range is in a comment:

```python
n = 5       # @slider 0..10
gain = 0.5  # @slider 0..1 step 0.05
```

The slider is drawn after the line, or along the foot of the comment where
the window has no room for it. Drag it, or click a place on it: the
number in the code is written anew, and the cell runs again. While the
kernel is busy the cell waits, and then runs with the number as it is by
then. A drag is one step to undo. The file is plain code everywhere else.

| Keys | Command | |
|---|---|---|
| `\nl` | **Make the number a slider** | Writes the comment on a line such as `n = 5`, with a range about its number to change |
| `\n>`, `\n<` | **Move the slider up**, **Move the slider down** | A step, on the cursor's line; elsewhere in the cell, its first slider |

It works in a notebook, in a script's `# %%` cells (or MATLAB's `%%`) and
in [a note's cells](notes.md#running-cells), in any language, with its own
comments. Without a `step`, whole numbers go by 1 and others by a power of
ten, about a hundredth of the range. Google Colab's form, `# @param {type:"slider", min:0, max:10,
step:1}`, is read too.

#### Pinned outputs

**Pin the cell's output** (`\nH`) keeps what the cell gave: text, errors,
tables, formulas and pictures. From then on the cell's first line says
whether it still gives the same: `= as pinned` or `≠ not as pinned`.

**Compare the cell's output with the pinned one** (`\nD`) shows the two in
a tab beside: the lines that changed, with `+` for now and `-` for pinned,
pictures next to each other, and what has changed in the cell's code. It
follows each run, so you can move a slider and watch it.

| Key, in the comparison | |
|---|---|
| `Left`, `Right` | The file's other pins |
| `Return` | To the cell |
| `X` | Unpins the one on show |

A cell can have several pins; its first line goes by the last. **Unpin the
cell's output** (`\nX`) lets go of that one. Pins are the same in a notebook,
a `# %%` file run [in a kernel](#running-cells) and a note. They are not
written in the file: blit keeps them in its state folder
(`~/.local/state/blit/pins`, on a Mac `~/Library/Application
Support/blit/pins`), so they are there when you open the file again. They
follow the cell when it moves or changes, and the file when it is renamed in
blit.

#### Code variants

"Wrap the lines in variants" (`\` n u) turns the
lines chosen into a block of two variants, in any language that has line
comments (`%` in MATLAB, `//` in C++).
The second is a commented copy to change:

```python
# @variant fast
y = fast(x)
# @variant slow
# y = slow(x)
# @end
```

"Switch the variant…" (`\` n U), in a block, lists its variants with
the active one marked. The chosen one is commented in and the others
out, with indentation and the code's own comments kept. Rename one on its `@variant` line, or add one
with another `@variant` line. A notebook cell's output line names the
variants it ran with ("→ 42 · variant fast"). Benchmark results a task
keeps note them in their `.meta` file. Each kept run notes them too
([where a file came from](build-and-test.md#building)).

A cell that calls `input()`, `getpass.getpass()` or reads `sys.stdin`
gets a box under it, with the prompt, to type the line in. The box has
the keyboard as it comes, unless you have typed something since you ran
the cell: then a click on it, or "Answer the cell's input()" (`\` n q),
goes to it, from another tab too. **Return** sends the line, **Escape**
goes back to the code and leaves the question open, and **Ctrl+D** with
nothing typed ends the input (`EOFError`). A password is shown as dots,
and is in no output. The kernels of Jupyter that ask for a line do it in
the same box, and so do a note's cells.

"Interrupt the kernel" stops the cell running (Ctrl+C in it:
`KeyboardInterrupt`; one that waits for a line too). "Restart the kernel" ends it, with what it was
running and what was waiting (their outputs so far stay), and starts it
again, its counts from 1. None of the three has a key of its own; map
them in init.lua.

The kernel is a small Python program blit carries, written to blit's
cache folder the first time it is needed, started the first time a cell
of the notebook runs. It runs with the [project's
Python](#the-projects-python) (the notebook's folder's: its project's or
subproject's), in the folder being worked in if the notebook is in it,
else in the notebook's own; it works in the notebook's folder (the
notebook's imports are found there).
`blit.opt.python.kernel_wrap` gives words that Python is run under, for a
kernel on a cluster's compute node or in a container. A project's
`.blit/init.lua` can set it for that project alone:

```lua
blit.opt.python.kernel_wrap = { "srun", "--partition=gpu", "--gres=gpu:1" }
-- or { "apptainer", "exec", "--nv", "/scratch/me/torch.sif" }
```

blit and it talk in lines of JSON over its input and output: no Jupyter
server, no ZMQ. If it can import IPython, cells run in IPython's shell:
its rich results (a DataFrame's table, Markdown, pictures), `display()`,
`%` and `%%` magics, `!` commands, and tracebacks in colour; with
`matplotlib-inline` installed a plot is shown as Jupyter shows one, a
PNG under its cell. Without IPython the cell is run by plain Python: the
last line's value is its result (and what it says of itself, an object
with a `_repr_html_`, say), what it prints is caught, and an error is its
traceback, the cell's own lines in it. A cell cannot read input.

#### A Jupyter kernel

"Choose the notebook's kernel…" (`\` n E)
lists blit's own kernel, the Jupyter kernels the project's Python knows
(`jupyter_client`'s kernelspecs: an IPython of another venv, R's IRkernel,
Julia's IJulia), and "A Jupyter server…", which asks for the server's URL
(with its token, as `jupyter server list` prints it; else
`JUPYTER_TOKEN` is used) and the name of a kernel there (empty: the
server's default). The kernel running ends, and the next cell starts the
one chosen. blit's kernel program still runs, with the project's Python,
as a bridge: it starts the kernelspec through `jupyter_client`, or a
kernel on the server through its REST API and talks to it over its
websocket (Python's own library alone: nothing to install for a server),
and the notebook runs as it does in blit's kernel: outputs, pictures,
errors, interrupting, restarting. Completion and `K` ask that kernel; its
variables are asked of a Python, R or Julia one, and the value at the cursor
of a Python kernel only. The choice is kept in blit's cache by the notebook's path,
not in the notebook (a server's token stays out of the file, and out of
every command line), and the
status bar reads `Jupyter NAME (LANGUAGE)`, with `on the server` for a
server's. A kernel on a server is shut down when the notebook's tab
closes; one blit did not start (a server's other sessions) is not
touched.

The status bar of the notebook (or its view) says which kernel it has:
`no kernel` before a cell has run, then IPython or Python, the Python's
version and what it runs in (`.venv`, or the program), and `busy` while a
cell runs or waits, else `idle`.

The kernel ends with the notebook's tab, with everything a cell started
(it runs as a group of its own), and [outlives blit
itself](#kernels-that-keep-running). One that ends on its own (it could not
start, or a cell ended it) is said, with the last line of what it wrote; the
next cell run starts another.

For a notebook on another machine the kernel runs there, through blit's
agent as everything else there does: the program is written to
`~/.cache/blit` there, and the Python is chosen there as above. It goes on
while the connection is down, and what it gave meanwhile comes once blit has
connected again.

#### Time and memory of each cell

After a cell's `# %%` line stands what its last run took:
`1.2 s (was 3.4 s) · +340 MB at its peak · +20 MB kept`. That is its time,
the most memory it had in use beyond what the kernel had before it, and how
much more the kernel has in use after it. Where the run before was clearly
different (by more than a tenth, and 20 ms or 1 MB), it is said beside it. Less than 1 MB is
left out.

"Show each cell's time and memory" (`\` n T) lists them all in a
[table](files.md#tables), with the run before, which can be sorted (the
slowest cell first) and saved. It follows the runs while it is open.

The memory is that of the kernel and all it started (worker processes,
programs run with `!`), looked at from outside, so it is known for every
language's kernel, on Linux and macOS. A kernel on a Jupyter server and a
MATLAB script's sections have their time only.
`blit.opt.notebook.show_costs = false` leaves both off the code; the table
still has them.

#### Kernels that keep running

A kernel goes on when blit quits, crashes or is updated. Open its file again
(a notebook, a `# %%` script whose cells ran in a kernel, or [a
note](notes.md#running-cells)) and it is joined: its variables are there, a
cell that was running still is, and what the cells gave while blit was gone
is under them. The cells that waited for it are run meanwhile, one after
another, until one fails. It is the same for a file on another machine,
where the kernel goes on there. A cell stopped [in the
debugger](#debugging-a-cell) when blit goes runs on to its end without it.

- **Show the kernels kept running** (`\` n L) lists every one, here and on
  the machines connected to: its file, its language, its memory, what it is
  doing, and whether it is open in this window, in another blit, or nowhere.
  Enter opens its file and joins it; Delete ends it (asked first if a cell
  runs); r looks again. When blit starts, it says so if a kernel is still
  running cells for a file that is not open.
- One left with no window ends by itself after a day with nothing to do.
  `blit.opt.notebook.keep_idle = 8` makes that 8 hours, and `0` never. One
  that runs a cell is never ended for its age.
- Closing the file's tab ends its kernel, as before.
- `blit.opt.notebook.keep_kernels = false` has kernels end with blit.

Each has a small process of its own beside it (`blit --keep-kernel`, or
blit's agent on another machine), which holds what the cells give, up to
64 MB, until it is saved in the file or a blit has it. A script's outputs
are saved nowhere else, so they are there for as long as its kernel is.
Nothing of it is written to a file. Not kept: the kernel of a file never
saved under a name, MATLAB, and a kernel on a Windows machine. Everything
ends when the machine restarts, and where the system ends an account's
processes as it logs out (systemd's `KillUserProcesses=yes`).

"Run the cell (# %%)" in any other Python script with `# %%` cells sends the
cell to the [Python console](#the-python-console) instead (started if it
is not), and what it prints is shown there. "Run the cell in a kernel
(# %%)" runs it in a kernel of the script's own, as a notebook's cell,
with the notebook's view opened beside the script: its outputs are shown
there, and the script is saved as its text, the outputs left out. From
then on Shift+Return and the cell commands run the script's cells in
that kernel, until its tab is closed. The file opened again after blit
has quit has [the same kernel](#kernels-that-keep-running).
