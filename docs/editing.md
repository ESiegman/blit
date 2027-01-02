# Editing and the window

The start screen and sessions, Vim's modes (or none), the window and its strips, tabs and splits, undo and local history, scrolling, looks, and the terminals.

On this page: [Using it](#using-it) · [Modal editing](#modal-editing) · [The window](#the-window) · [Tabs, line numbers, indent lines, the status bar](#tabs-line-numbers-indent-lines-the-status-bar) · [Local history](#local-history) · [Spelling](#spelling) · [Splits](#splits) · [Scrolling](#scrolling) · [Looks](#looks) · [Terminal](#terminal)

## Using it

Started with no file, blit shows its welcome page:

![the welcome page: New project, Open a folder, Open a file and Connect to a server, recent projects, and templates for C++, HIP, C, Python, Verilog, FPGA, STM32, ESP-IDF and MATLAB](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/welcome.png)

- Four big buttons along the top: **New project** (the New project tab,
  see [New projects](build-and-test.md#new-projects)), **Open a folder**,
  **Open a file** by its path, **Connect to a server** (or a
  [container, pod or job's node](remote.md#every-machine-in-one-list)), and **Notes**, a window of their own ([Notes](notes.md)). The
  last few notes opened there are listed under that button.
- Smaller buttons under them: New file, Go to file, Search in files,
  Settings and Quit.
- **Recent projects**: the files and folders opened lately. A folder
  becomes the project folder, and the side panel shows it.
- **Start from a template**: a grid of project kinds (C++, HIP, C, Python,
  Verilog, FPGA, STM32, ESP-IDF, MATLAB). Enter on one starts a project of
  that kind in the New project tab.

Each item has a letter key: `n` a new file (or Cmd+N), `p` a new project,
`o` a file by its path, `f` Go to file, `s` Search in files, `d` a folder
to work in, `r` a server to connect to, `N` the notes, `c` the settings, `q`
quit, and `1` to `9` what was opened lately. The keys start on New project. Each arrow
(or `h` `j` `k` `l`) goes to what is beside the chosen item that way, as
the page is laid out; a run of Up and Down keeps to the column it began
in. Tab and Shift+Tab go in reading order, and Home and End go to the
first and last item. On a Mac, Ctrl+N and Ctrl+P move too; on Linux those
keys are New file and Go to file, as everywhere. The mouse works as well.

Esc leaves an empty file to type into. The page goes once something is
opened. Delete (or Backspace) on a recent file, folder or note takes it off
its list; it stays on disk. Ctrl+Tab goes between its two tabs, Start and New project. The
status bar shows the project folder and the settings file (a click opens
it).

In the plain frame (`blit.opt.editor.toolbar = false`, see
[The window](#the-window)) the start screen is one column instead: blit's
name, the same items with their keys at the left and their shortcuts at
the right, and the recent files. Up and Down (`j` and `k`) go down it.

![the plain start screen, with a key for each action](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/start.png)

The files and folders opened lately (up to 30) are kept in `recent` in
blit's data folder (`~/.local/share/blit`, or under `$XDG_DATA_HOME`).
`blit.opt.editor.start_screen = false` starts with an empty file instead.
For a first project from start to finish, see
[Getting started](getting-started.md).

### Sessions

A folder opened to work in comes back as it was left when it is opened
again. That is a folder opened from Recent, with `d` or Cmd+Shift+O, by
`blit DIR`, made by New project, or another worktree from the Git tab.
What comes back:

- the tabs of each split in their order, and the splits and their sizes;
- each file's cursor and view, its folds that are closed, and the
  language chosen for it from the status bar;
- the side panel: shown or not, its tab and its width (in a narrower
  window, half the window at most, or two fifths if it is wider than
  `blit.opt.panel.width`);
- what the Problems tab [leaves out](code.md#side-panel);
- the Build tab's task, the Python chosen for the project, and each run
  configuration's last arguments;
- the breakpoints (with their conditions, hit counts, messages and
  whether they are disabled), and the functions and expressions watched;
- Vim's registers, marks, history and jumps (see
  [Kept with the project](#kept-with-the-project));
- the terminals open, each a shell in the folder it was in when blit
  quit (with none of its own, a session opens one in the split along the
  bottom);
- the path mappings chosen (see [Debugging](debug-and-profile.md#debugging)).

A folder's row in Recent says what will come back
(`blit  ~/Dev · 7 tabs`). The session is written when blit quits and when
another folder is opened, one small file per folder in `sessions` beside
`recent`. A file that is gone is left out, and a split left with nothing
goes. A folder on another machine (`ssh://`) gets its tabs at once, and
their text when the connection is up.

Opening another folder takes the window over. Tabs it already has keep
their changes and undo. A file with unsaved changes, a terminal still
running or a profile stays, in the split with the keyboard; the rest
close (they are in the last folder's session). A file opened on its own
(`blit FILE`) leaves the sessions alone. `blit.opt.editor.restore = false`
turns all of it off.

### Several folders in one session

"Add a folder beside the project…" (`\`
f A) puts another folder beside the one open (a firmware repository
beside the FPGA's and the host tool's, say), as VS Code's multi-root
workspaces do. The Files tab shows it after the first folder's rows, as
a top folder of its own with its name in bold; Go to file and Search in
files take in its files too, named by their path from the first folder
(`../fpga/rtl/top.sv`). The Git tab is the repository of the file in
front: the first folder's, or the other's while one of its files is in
front (a terminal or another tab of no file's leaves it as it was). The
build follows the file in front the same way: the Build tab, Run and the
build keys use the tasks, run configurations and CMake choices of that
file's folder, and the Build tab names it on its first line ("fw's
tasks"). The task chosen for the Run button is remembered for each
folder. Each folder's files have that folder's language servers: one
added beside the first uses its own `.blit/init.lua`'s language server
settings ([Language servers](code.md#several-folders-their-own-servers)),
and clangd reads its own compile database. The
folders added are kept in the first folder's session and come back with
it; opening another folder takes them away with the last one's session.
"Remove a folder added beside the project…" (`\` f D) takes one out, its tabs
left open. A folder added on another machine is shown in the Files tab,
but Go to file and Search in files take in only those on the machine the
first folder is on.

### A folder in a new window

"Open a folder in a new window…" (`\` f W)
starts another blit on the folder chosen, with that folder's own
session, and this window keeps its own. (A tab moved to a window of its
own is another thing: see below.)

### Files saved by themselves

Off unless `blit.opt.editor.autosave` says when:

```lua
blit.opt.editor.autosave = "off"       -- "focus": when you leave a file's tab or blit; "pause": once you stop typing
blit.opt.editor.autosave_ms = 1000     -- "pause": how long after the last change
```

- `"focus"` saves a file when another tab or split or the side panel takes
  the keyboard, and every file with changes when another program comes to
  the front.
- `"pause"` saves a file once nothing has been typed in it for
  `autosave_ms`.

What follows a save follows this one too (git's marks, a script's
`BufWritePost`, tests set to run on save). It differs from a save of your
own in what it leaves alone:

- Nothing is formatted, trimmed or given a last newline, so the text does
  not move while you type. Your own save (Cmd+S) still does that.
- It never asks. A file changed on disk since it was read is left, with a
  notice, for your own save to ask about. A file deleted meanwhile, a
  read-only one and one never saved yet are left too.
- Only files' text and notebooks are saved so: not a hex view, a merge, a
  folder edited as text, or an App Designer app or live script.
- `"pause"` leaves out files over 32 MB, and `init.lua`, plugins and
  `.blit/`, which would run half typed.
- The local history keeps a version every five minutes at most, not one a
  save.

A file whose tab is not in front waits while you are in Insert or Visual
mode or a box is open.

### Unsaved snapshots

A few seconds after a change, the session is written again (on the same
thread, only when something in it has changed), and with it the text of
each tab with changes not saved: one file each in a folder beside the
session, written again only when its text has changed, and gone once the
tab is saved or closed. That goes for a new file's text, a scratch tab's
and a file's on another machine too, and for a window with no folder open.
So when blit ends without being asked (killed, a crash, the machine going
down), opening the folder again brings those changes back: a file's in its
tab, not saved, as one edit (one undo goes back to the text on disk), and
a new file's in a new tab. A file changed on disk since keeps the text it
has, and its changes wait to be [looked over](#recovered-text-looked-over).
What a window with no folder had comes back the next time blit starts. Two blits on one
folder keep theirs apart: one that starts brings back only what a blit
that has ended left. Quitting and choosing "Don't Save" keeps none. One
over 64 MB is written once a minute at most, and one over 1 GB is not
kept. When they cannot be written (a full disk), blit
says so once, with why, and goes on trying.

### Recovered text looked over

When what a crash left differs from the files on disk, blit opens a
**Recovered text** tab: one diff of every such file, `+` for the text blit
kept and `-` for the file without it, with a button to accept or discard
each change, each file, or all of them. When nothing differs, it does not
appear. (A new file's text is in its tab, with no disk to differ from. A
file on another machine is added once it has come from there, and a
message with a **Review** button says so.)

| Key | What it does |
|---|---|
| y, n | accept or discard the change at the cursor (on a file's name: all of its changes) |
| Y, N | accept or discard every change left |
| u | undo the last of these |
| ] and [ | the next change, the one before |
| Enter | go to that line in the file's tab |
| c | the whole file, side by side |

Nothing here writes to a file: what you accept is in the file's tab, not
saved, and what you discard is taken out of it. A file that changed on disk
since (or whose tab has other changes) has its recovered text only in the
review, which says so beside its name: accepting a change puts it in the
file's tab.

Closing the review loses nothing. What is in the tabs stays there, and
the rest is kept until you have looked it over, through quitting
("Don't Save" too) and another crash. "Review the recovered text"
(`\` f ' r) opens it again, and the menu's other keys there do what the
tab's do.

When you discard any of a file's changes, the whole text as it was
recovered is kept for 30 days (at most 512 MB of them, the oldest going
first). "Bring back discarded text…" (`\` f ' b) lists them, each shown as
a diff against the file as it is now as you come to it, and the one you
choose is looked over again. They are in the file's [local
history](#local-history) too.

### Programs it runs

Much of what blit does is done by another program
(git, gh, a language server, a debugger, a build's tools, a flash tool,
curl, docker, ssh), on the machine the work is on. When that program is
not there, blit says so where the feature shows how it went, naming the
program and the machine: `gh is not installed on this Mac`, `cmake is not
installed on lab`.

When something you'd see the result of needs a program that isn't there
(a build, a flash, a profile, a command typed in a terminal, a language
server's errors in a file you open, spelling, git's marks, the start
screen's facts), and blit knows how to install it on that machine, the
message that says it is missing has an **Install** button, each time it
is needed again. "Install a missing program…" in the command search lists
every one found missing so far. Choosing one asks the machine what it
installs with (pacman, apt, dnf or yum, zypper, apk, Homebrew or MacPorts,
and uv for Python's tools, Meson and Conan among them) and whether its package lists have the program,
then asks you first, saying where it comes from and how much it fetches
with what it needs ("hunspell hunspell-en-us from archive.ubuntu.com
(1.2 MB, 5 packages with what they need)"). blit installs only through
those: where none of the machine's package managers has the program, it
says so and installs nothing. (Two that no package manager has, js-debug
and [ESP-IDF](embedded.md#installing-esp-idf), are their makers' releases,
one version each, checked against the SHA-256 blit knows.) A step that needs root runs as it is where
blit is root, with sudo where sudo asks nothing, with doas where doas asks
nothing, and otherwise asks for sudo's password in blit's box, the way
ssh's questions are asked. A program that needs Python packages it can't
find (rocprof-compute's analyze step) gets a venv of blit's own,
`~/.local/share/blit/venvs/NAME`, made with uv where it is there (with
Python 3.12) and else with the newest `python3.N` there; blit runs that
program with it from then on. A Python package a feature needs (Cython,
mutmut, pip-audit, cocotb, python-can, PyVISA, memray, VizTracer,
line_profiler and others) goes into the project's own environment, by the
pip there or by uv, and the question says which environment that is. A
Python that is the system's own, which takes packages from the system's
package manager only, is left alone: blit says to make the project an
environment (`python3 -m venv .venv`), or has uv install the program for
you where it works from anywhere (pip-audit). ROCm's tools come from AMD's repository
where the machine has it (`amdrocm-profiler10.1` for ROCm 10.1's
rocprof-compute), so they match the ROCm there. While one is being
installed, its message has a **Stop** button (and "Install a missing
program…" lists it first, to stop it): the package manager is ended, as
root too, and what it had done by then may be there. What it ran and printed
is in `:messages`.

A message (bottom right) wraps to as many lines as it has, twelve at
most, broken between words or after a path's `/`, the home folder as `~`;
one longer than that ends in "…" and has an **All of it** button. Three
are on show at most, and one said again while it is on show is counted
("(2×)") rather than shown twice. When a fourth comes, a plain note goes
first, then a warning, then an error; a message with a button (Install,
Trust, Debug the core) goes last. Messages sit over the text, above a
terminal or a run's output along the bottom right, so they never hide
the last lines of what ran.

Each message has a close button (×) at its top right. Its own button (the
word with an arrow) is the only part that does what it offers: a click
anywhere else on it does nothing. While the pointer is over the messages
their time stands still. Esc in Normal mode (or with no modes), or
**Dismiss the messages**, shuts them all; **Press the message's button**
(Cmd+Shift+Enter, Ctrl+Shift+Enter on Linux) presses the newest one's
button. A message whose button was not pressed before it went keeps the
button in the Messages tool window: choose the message there and press
its button, or Enter.
Every message is kept whole: **Show the messages** (in the command search
and the Help menu; `:messages` with Vim's keys) shows the last forty. The
Git tab's line on how a command went wraps too, and where git said more
than its reason, Enter (or a click) on it shows all git said.

### Muting a kind of message

A right click on a message (bottom right)
offers "Mute messages like this"; in the Messages tool window, Mute (or
`m`) does the same for the one chosen; "Mute messages like…" in the
command search picks from the kinds said lately, and "Unmute messages…"
takes one back. A kind is the message with its numbers as `#`, its quoted
words as `"..."` and its paths as `...`, so "Built in 3.2 s" and "Built in
41 s" are one. The kinds are kept in `blit.opt.notify.muted` in init.lua (a list;
an entry also mutes every message that starts with it, so `"Git:"` mutes
all of Git's). A muted message is still kept for Show the messages and
`:messages`; a message with a button (one that asks something) is never
muted. No message takes the keyboard: typing goes on where it was.

## Modal editing

Normal, Insert, Replace, Visual, Visual Line and Visual Block modes and a
command line, with the keys Neovim has out of the box. The status bar
starts with the mode (NORMAL, INSERT, VISUAL…; without the status bar the
bottom line says `-- INSERT --`), and the bottom line of the window shows
the command line while one is typed (`:`, `/`, `?`), messages, the keys of a command under way, and the
cursor's line and column. The cursor is a block on a character in Normal and
Visual mode, a bar in Insert mode, and a line under the character in Replace
mode or while an operator waits for its motion.

![a word changed, then the change repeated with n and .](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/vimdot.webp)

Commands take a character as it is drawn: a letter and its marks, an emoji
sequence, a flag, a Hangul syllable written in jamo or an Indic conjunct
is one character to `x`, `r`, `~`, `f` and `t`, the word and sentence
motions and Visual `r`. A block counts columns: a wide character is two,
and a block `r` fills each column. The command line's cursor and Backspace
go by whole characters.

**Where Neovim's defaults are not Vim's**, blit follows Neovim. `G`, `gg`,
`H M L` and `:{number}` keep the cursor's column, and so do `dd`, `>>` and
`<<` (Neovim's `'startofline'` is off; Vim goes to the first character of
the line). Space and Backspace go on to the next line and back to the one
before. `Y` is `y$`, `&` does the last `:s` again with its flags, `Q`
places a cursor (Neovim 0.13's: [Multiple cursors](#multiple-cursors)),
Ctrl-L puts out the search highlight (and ends the cursors), `*` and `#`
in Visual mode look for what is selected, `@` in Visual Line mode runs a
macro on each line. Ctrl-A and Ctrl-X count in hexadecimal after `0x`
and in binary after `0b`, and keep zeros in front (`007` to `008`). On a
selection they change the first number of each line selected (in a block,
the first in its columns; of a number partly selected, the digits that
are), and `g Ctrl-A` counts up line by line: `VGg` Ctrl-A on lines of zeros
makes them 1, 2, 3 and so on.

**Counts and registers** come first, as in Vim: `3dw`, `d3w`, `"ayy`, `"Ayy`
(append), `"_dd` (to nowhere), `"+y` and `"+p` (the system clipboard; `"*`
is the same). Yanks also go to `"0`; deleted lines go to `"1` and push what
was there along to `"2` ... `"9`; a delete of less than a line goes to `"-`.
`"1p` and then `.` `.` puts back the last deleted lines, then those before
them: `.` takes the next numbered register each time.
`".` is what was last typed, `"/` the last search, `":` the last command.

### Motions

`h j k l` and the arrows, `w W b B e E ge gE`, `0 ^ $ g_ |`,
`gg G` and `{count}G`, `f F t T` with `;` and `,`, `%`, `{ }`, `( )`
(sentences), `H M L`, `+ -` and Enter, `n N * #` and `g* g#`, `[( [{ ]) ]}`
(out to the bracket around the cursor), `[[ ]] [] ][` (to a `{` or `}` in
the first column), `]m [m ]M [M` (to where the next or the last function
starts or ends, as the syntax tree has them), `zj` (to the first line of the
next [fold](code.md#folding-and-the-scroll-bars-marks), shut or not) and `zk`
(to the last line of the one before), `[z ]z` (to where the fold around the
cursor starts or ends; from there, the one around that), `gs` (jump labels, below),
`]C [C` (to the next or the last cursor), and the marks: `` `a `` and `'a` (set with `ma`), and the
ones Vim keeps, ``` `` ``` and `''` (where the last jump started), `` `. ``
(the last change), `` `^ `` (where Insert mode was
last left), `` `< `` and `` `> `` (the last selection). A mark with a
capital letter (`mA`) is one in all the files, as Vim's are: `'A` or `` `A ``
from another file opens the file it was set in, at it (set again in another
file, it moves there). Marks move with their
text when text before them changes. `g;` and `g,` go back and on through
the change list, the places of the last 100 changes in the file (a change
on the line of the one before takes its place), as Vim's do.

### The jump list

`G`, `gg`, a search, `%`, `( ) { }`, `[[ ]]`, `H M L`, a
mark and `gd` remember where they started. Ctrl-O goes back through those
places and Ctrl-I (or Tab) forward again, a line being in the list once, as
in Vim. Each file has its own list, kept while another file is in front.
When there is nowhere to go back to in the file, Ctrl-O asks the language
server's "go to definition" history, which can lead back to another file.

### Operators

`d c y`, `> <`, `=`, `!`, `g~ gu gU g?`, each with a motion or a text
object, doubled for whole lines (`dd`, `3>>`, `guu`, `g??`), or on a Visual
selection. A search is a motion too (`d/word` Enter), and `gn` is the next
match of the last search (`cgn`, then `.` for each one after). Text
objects: `iw aw iW aW`, `is as` (sentences), `ip ap`, `i( a(` (also `)` and
`b`), `i[ a[`, `i{ a{` (also `B`), `i< a<`, `it at` (tags), `i" a" i' a'`
and the backtick ones. A count takes more of them (`d2aw`, on past the end
of a line) or goes further out (`d2i(`); with fewer left than it asks for,
nothing is done, as in Vim.

A `v`, `V` or Ctrl-V between the operator and its motion forces the motion
to another kind, as in Vim: `dv}` deletes up to the empty line but not the
line's end, `dvj` from the cursor to the same column on the next line, `dve`
leaves the word's last character, `dVw` takes the whole lines, and
`d<C-v>}` a block from the cursor to the motion's end (`y<C-v>j` then `P`
puts it back as a block).

The syntax tree gives more: `af if` a function (all of it, its lines whole
when it has them to itself; inside, its body: between its braces, or the
lines under its header in Python and Lua, `end` left out), `ac ic` a class,
`aa ia` an argument (between the commas of the brackets around the cursor;
`aa` takes its comma along, `d2ia` the brackets around those), and `an`
the syntax tree's node around the cursor: in Visual mode `an` grows the
selection to the node around it and `in` shrinks it back, as Neovim's do.
With the cursor in no function, `af` takes the next one.

By indentation, in any file: `ii` the lines around the cursor that are at
least as far in as its own, `ai` those and the line above them (a Python
block with its header), and `aI` the line below too (a block with both its
braces). Blank lines between them count, not those at the ends. `d2ii`
takes the block one level out, and so does `ii` typed again in Visual mode.
At the margin `ii` is the whole file.

`=` puts each line as far in as the language's rules say, worked out from
the code line above as Enter after it would (a closer a level out; in
Python a line after `return` further out than that stays there); with no
rules for the language it asks the language server to format the lines,
as `gq` does. `==` is the line, `=G` the rest of the file, `{Visual}=` the
lines selected. `!` with a motion opens the command line with those lines
as its range (`:.,.+2!`): what you type after it is run with them as its
input, and its output takes their place (`!!` the line, `!ip` a
paragraph: `!ipsort` Enter).

**Surround and exchange**, as vim-surround and vim-exchange have them:
`ys{motion}{char}` puts a pair round what the motion goes over (`ysiw)` a
word in brackets, `ysiw(` with a blank inside each, `ys$"` in quotes,
`ysiwt` and a tag's name then Enter for a tag (`ysiw<em>` too), `ysiwf`
and a name for a function call: `print(word)`), `yss` the line's text,
`yS` and `ySS` the text on lines of its own between the two, a level in;
whole lines (`ysj{`) get the pair on lines of their own. `ds{char}` takes
away the pair round the cursor (`ds(` the blanks inside too, `dst` a tag,
`dsf` a function call, keeping its argument), `cs{old}{new}` changes it
(`cs'"`, `cs])`, `cst<b>`). `{Visual}S{char}` surrounds what is selected.
`e` is a block and `F` a string that takes values ([Structure edits](#structure-edits)).
`cx{motion}` marks a piece of text (lit until the second), and a second
`cx{motion}` swaps the two; `cxx` is a line, `{Visual}X` what is selected,
`cxc` forgets the first. One inside the other: the larger becomes the
smaller. A count and `.` work as with any operator.

### Structure edits

These move and reshape code by its structure, in any file whose language
blit knows, with or without Vim's keys. Each is one step for Undo, and `.`
does it again at the cursor.

| Edit | Keys | Menu |
|---|---|---|
| Swap the argument, list item or statement at the cursor with the next one, or the one before | `g)`, `g(` | `\ E )`, `\ E (` |
| Split the list at the cursor onto a line each, or join it back | `g\|` | `\ E ,` |
| Put a block round the lines (`begin` and `end`, braces, an `if`), or take away the one around the cursor and keep its lines | `ysse`, `{Visual}Se`, `dse` | `\ E {`, `\ E }` |
| Make a string that takes values (an f-string) of the string or word at the cursor | `cs"F`, `ysiwF` | `\ E "` |

The commands are in the command search too, as "Swap with the next
argument, item or statement", "Split the list onto a line each, or join
it", "Surround the lines with a block (begin and end, braces)", "Remove the
block around the cursor, keeping its lines" and "Make an f-string of the
string or word".

**Swap** takes the smallest thing with a neighbour that the cursor is in:
the arguments or parameters between two brackets, the items of a list (the
elements or the rows of a MATLAB matrix, the terms of an `always @(a or b)`),
else the statement in its block, the member in its class or the function in its
file. The cursor goes along, so `2g)`, or `g)` and then `.`, moves it on by
two. Comments go with what they are about. With nothing beside it that way
it stays, and says so. Statements are the syntax tree's, so they need the
language's grammar; nothing passes a preprocessor line, a `public:` or
code that does not parse.

**Split** gives each item a line of its own, a level in, and keeps the commas
right: Python, Rust and Go get one after the last item, MATLAB gets `...` at the
line ends (a matrix is split at its rows), and the others get none.
The same key on a list that is split joins it. A list with a comment to the
end of a line is not joined, and one with an `#ifdef` in it is left as it is.

**Blocks** are the surround `e`: `begin` and `end` in Verilog and
SystemVerilog, braces in C, C++, Rust and the like. In Python and MATLAB a
block has a first line, which is asked for (`ysseif x` Enter puts the line
under `if x:`, or between `if x` and `end`). Round the one statement under an
`if` or an `always`, the block opens on that line. `dse` leaves a function's own body alone,
and a block with an `else`, a `case` or a `catch` of its own.

**Strings that take values** are the surround `F`: `f"..."` in Python,
`$"..."` in C#, a backtick string in JavaScript, `format!("...")` in Rust,
`std::format("...")` in C++, `$sformatf("...")` in SystemVerilog,
`sprintf("...")` in MATLAB and `string.format("...")` in Lua. `cs"F` makes one
of a string, `csF"` makes it a plain string again, and `dsF` takes away the
quotes and what is around them.

[Folding](code.md#folding-and-the-scroll-bars-marks) can also hide every
comment, `#ifdef` branch or function body of the file at once.

### Comments

`gc` with a motion or on a selection, and `gcc` for the line
(`3gcc` for three), turn lines into comments or back, the way Neovim's own
`gc` does: if every line that is not blank is a comment already the markers
come off, otherwise they go on, lined up at the smallest indentation among
the lines. After an operator `gc` is the comment the cursor is in (`gcgc`
takes the markers off all of it, `dgc` deletes it). The markers are the
language's (`// `, `# `, `-- `, `<!-- -->`, ...; `/* */` in linker scripts
and assembly, which GNU as reads on every machine), or what a grammar's
`comment` in init.lua says; a file of no known language has none and says
so.

### Lists and quotes in Markdown

As you type in a Markdown file, with Vim's keys or without, Enter at a list
item starts the next one: its bullet, its number (the items after it are
counted again; a list that writes `1.` for all of them goes on so) or an
empty `[ ]` after a task. In a quote (`>`) the next line starts with the same
`>`s. Enter in an item or a quote's line with nothing in it ends the list or
the quote, or goes out a level where it is inside another. Shift+Enter is
always just a line break, and so is Enter in a code block. In Vim's Insert
mode `.` and counts do it again. More of a note's keys:
[Live note editing](notes.md#live-note-editing).

### Other Normal-mode commands

`i a I A o O`, `gI` (insert in the first column) and `gi` (insert where Insert
mode was last left), `x X s S D C Y` (`Y` is `y$`, as in Neovim), `r` and
`R`, `J` and `gJ`, `~`, `p P gp gP`, `u` and Ctrl-R, `U` (the last line changed put back as it was before
its changes there; `U` again undoes that, and both are steps for `u`), `.`, Ctrl-A and Ctrl-X
on numbers, `q` and `@` for macros (`@@` again; [edited as text](#a-macro-as-text)),
`v V` Ctrl-V and `gv`, `&` and `g&` (the last `:s` again), `gt gT` and
`[b ]b` (the tab before and after; `[B ]B` the first and last), `gf` (the
file named under the cursor: beside the file it is in first, as a quoted
include is, then in the working folder; `path:line` at that line; "No file
NAME" when it is in neither), `gx` (the link under the cursor: the
language server's document link, else an address written there, opened
with the system's opener, or a file's name, as `gf` takes it),
`[<Space>` and `]<Space>` (an empty line
above or below), `ZZ ZQ`, Ctrl-D Ctrl-U Ctrl-F Ctrl-B Ctrl-E Ctrl-Y,
`zz zt zb`, `zc zo za zM zR` (folding, below), `zf` with a motion (`zfj`, `zfap`; on a Visual
selection, its lines) and `zF` (count lines) to fold lines by hand, a fold that stays until `zd`
takes it away (`zE` all of them; `zo` opens it and `zc` shuts it again), Ctrl-L (as `:noh`, and the cursors go), Ctrl-^ (the file this split showed before, as `:e #`), Ctrl-W with `h j k l w` (to another split),
`v s` (split, showing the same file; `n` an empty one), `> < + - =` (the splits' sizes), `o` (close the others) and `c q` (close), and blit's own `u U` (layout undo and redo), `m` (maximize) and `a` (lock its size: see [Splits](#splits)), and with a language server `gd` (or
Ctrl-], and Ctrl-T back), `gD` (the declaration), `gy` (the type
definition), `gO` (the file's outline), `K`, Neovim's `gr` keys (`grr` the references,
in a list; `grn` rename; `gra` the code actions; `gri` the implementations;
`grt` the type definition), `gq` with
a motion (`gqq` a line; on a Visual selection, its lines) to format, and
`]d [d` to the next and the previous diagnostic (`]D [D` the last and
first), going round at the ends of the file.

**The editor's daily commands** have keys of their own in Normal mode, `g`
and a capital that Vim and Neovim leave free: `gS` stages the change at the
cursor (Git), `gL` shows the file's history (Git), `gX` runs the tests,
`gC` reconnects to the servers that dropped, `gB` flashes the board
(see [Flashing the board](embedded.md#flashing-the-board)), and `gW` opens the last
simulation run's waves (see [Waves](hdl.md#waves)). `g)`, `g(` and `g|` are the
[structure edits](#structure-edits). The command search shows these
keys beside the commands; the other commands are there, and `blit.map`
gives any of them a key (or takes one of these over).

### Insert mode

Esc (or Ctrl-[ or Ctrl-C) leaves it; Tab puts in the
file's indentation (what the status bar says: a tab, or spaces to the next
level, as with Vim's `expandtab` and `softtabstop`); Ctrl-W, Ctrl-U and
Ctrl-H delete a word, to the start of the line, a character; Ctrl-T and
Ctrl-D indent the line a level more or less; Ctrl-R and a register's name
puts its text in, Ctrl-A what was typed last time; Ctrl-V (or Ctrl-Q) takes
the next key as it is (a real tab), or a character by its number: up to
three decimal digits, `o` and three octal ones, `x` and two hex ones, `u`
and four hex ones or `U` and eight (Ctrl-V `u00e9` is é); Ctrl-K and two
characters put in the one they make, Vim's digraphs (Ctrl-K `e'` is é,
`a:` ä, `ss` ß, `->` →, `Eu` €, `W*` Ω, `!=` ≠; `:help digraph-table` in Vim lists
them), in either order; Ctrl-Y and
Ctrl-E copy the character above or below; Ctrl-O does one Normal-mode
command; Ctrl-S asks the
language server for the signature of the call being typed. Ctrl-U and
Ctrl-W start an undo step of their own, as Neovim's do, so `u` brings back
what they took. A new line starts as
far in as the one before (autoindent), and in a language whose blocks are
known a level further after a line that opens one: one that ends in `{`,
`(` or `[`, in `:` in Python, in `then`, `do` or `begin`, or starts with
`module`, `case`, `function` and the like (SystemVerilog, Lua, the shell,
Ruby, CMake). In Lua a line with `function` anywhere in it opens one,
unless its `end` is on the line too
(`blit.map("n", "x", function() ... end)`); a word in a string does not
count. In Python a line after `return`, `pass`, `raise`, `break` or
`continue` starts a level out. A closer typed at the start of a line
(`}`, `)`, `]`, `end` and its kin, `else`, `fi`, `done`) takes it a level
out from the line above, when the sign or blank after it, Enter or Esc is
typed; `o` indents as Enter does. Everything typed in one stay in
Insert mode is one step for `u`. A count repeats the text (`3ix` Esc, `3o`).
In Replace mode Backspace puts back what was typed over.

### Visual mode

`v`, `V` and Ctrl-V (each changes to the other kind, or
ends it), any motion, search or text object to extend (`viwiw`, `vi(i(`
take the next one, or the one around), `o` for the other end, then an
operator, or `x s r J gJ p ~ u U`, `D Y` (whole lines), `R C` (change
whole lines), `I` and `A` (insert before the first line, after the last),
`*` and `#` (search for what is selected), `gc` (comments), `S` and `X`
(surround and exchange, above; in Visual Block mode `S` is Vim's), `Q` (a
cursor on each line), or `:` for a command on those lines. After `$` the selection takes the end of the line
with it, as in Vim (`v$d` joins the next line on). `P` puts over the
selection without losing what the register holds; `p` leaves what was
replaced in it. A selection dragged out with the mouse is a Visual selection. Cmd+C,
Cmd+X and Cmd+V copy, cut and paste it by way of the system clipboard.
Outside Insert mode a chord on a key that edits (Cmd+Return,
Cmd+Backspace, Cmd+Delete, Cmd+Tab; Ctrl's and Alt's on Linux) changes
nothing: the text is Vim's to change there.

![Visual Block mode: a block chosen across four lines](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/vim.png)

**Visual Block mode** (Ctrl-V) selects a rectangle; `$` takes it to the end
of every line, `o` and `O` move the cursor to another corner. `d x y c s r`
`~ u U g?` work on the rectangle, `D` and `C` from its left edge to the end
of each line, `>` and `<` shift what is right of its left edge, and Ctrl-A and
Ctrl-X change the first number in each line's part of it. `I` and `A`
type on the first line and Esc puts the same text on the others (`A`
fills out lines that stop short). What a block operation yanks or deletes
goes back in as a rectangle: `p` and `P` put its rows on the lines from the
cursor down, at the cursor's column.

### Search

`/` and `?` find as you type (the cursor goes to the first
match; Esc puts it back), Enter keeps it, `n` and `N` go on, `*` and `#`
look for the word under the cursor. Matches stay lit until `:noh` or Ctrl-L.
Cmd+F opens `/` with the word under the cursor (or what is selected) on
it, selected: the first character typed takes its place, Backspace clears
it, an arrow keeps it to be typed onto (it is put there as a pattern that
finds it as it stands: `a\.b` for `a.b`).

What is typed is a regular expression, as Vim and Neovim read one: "magic"
(`.` `*` `[abc]` `[^abc]` `~` `^` `$` as they stand; `\+` `\=` `\?`
`\{n,m}` `\{-n,m}` (as few as may be) `\(\)` `\%(\)` `\|` `\<` `\>` with a
backslash), or after `\v` very magic (all of those without one: `\v(ab|c)+`),
`\m`, `\M`, or `\V` (nothing special but a backslash). The classes `\s \S
\d \D \w \W \a \A \l \L \u \U \x \X \o \O \h \H \i \k \f \p` and
`[:alpha:]` and the rest in a collection; `\n` is a line's end (a match may
run across lines), `\_s`, `\_.`, `\_[...]` take one too; `\zs` and `\ze` set
where the match is said to start and end; `\%^` `\%$` are the file's start
and end, `\%d123` `\%x2a` `\%u20AC` a character by number; `\c` and `\C`
anywhere ignore case or not. Case counts unless
`blit.opt.editor.ignore_case` is on (Vim's `:set ic`); with
`blit.opt.editor.smart_case` too (`:set scs`) a search typed with a capital
in it minds case after all. They go for `/`, `?`, `:s` and `*`. `.` and the classes take a character, not a byte (`é` is
one). Back-references (`\1` to `\9` in the pattern: `\(\w\+\) \1` finds
a word said twice), look-ahead and look-behind (`\@=` `\@!` `\@<=` `\@<!`,
`\@12<=` to look no further back than 12 bytes, `\@>`), `\&`
(`foobeep\&...` finds "foo" in "foobeep"), `\%[...]` (`fu\%[nction]`),
and a line or column by number (`\%23l`, `\%<23l`, `\%>23l`, `\%5c`) work
as in Vim. `\%V` matches only inside the last Visual selection (the
selection under way, in Visual mode), by its lines, columns or block:
`:'<,'>s/\%Va/b/g` changes the `a`s in a block selected and none beside
it. A pattern with nothing special in it is looked for as text, the
fastest way, on several
threads; any other runs on blit's own engine, where the text lies: a DFA
built as it goes finds the lines, and a
Pike VM where on them, so no pattern can take exponential time. Those with
back-references or look-around (and any after `\%#=1`) run on a
backtracker, with lines ruled out first by the text every match must have
or by the DFA; it has a budget of steps, and a pattern that would take too
long stops with E363 instead of holding the editor.

### Editing on the command line

Left and Right move its cursor back into
what was typed, Home and End (Ctrl-B, Ctrl-E) to its ends, and typing,
Backspace, Delete, Ctrl-W and Ctrl-U (what is before the cursor), Ctrl-R
and a register all work where the cursor is. **Ctrl-X Ctrl-F** in Insert
mode completes the path before the cursor from the file's folder (one
written from `/` or `~/` from there), a folder's name with its slash, so
that the next Ctrl-X Ctrl-F goes into it; Return takes the first.

**The location list**, each split's own: `:lvimgrep /pat/` (or `:lgrep
pat`, with `%` or nothing after) fills it with the lines of the file in front
that match, and goes to the first; `]l [l` (`]L [L` the last and first),
`:lnext :lprev :lfirst :llast :ll N`, `:llist` (`:lopen`), `:ldo`, `:lfdo`
and `:lfilter` go through it as their `c` ones do the quickfix list.

### A macro as text

**Edit a macro…** (`\ E @`) lists the macros recorded with `q`, each with its
keys. The one chosen opens in a tab, its keys written as Vim writes them:
`<Esc>`, `<CR>`, `<C-a>`, `<lt>` for a `<`. The tab breaks the line after each
`<Esc>` and `<CR>` to be easier to read, and line breaks are no keys, so put
them where you like. Saving the tab (Cmd+S, `:w`) makes its text the macro,
which `@` plays and the session keeps as it does one recorded. A name in `<…>`
that is no key is refused with a message, and the macro stays as it was. With
all its text deleted, the macro is forgotten.

### The command line

`:w`, `:q` (closes the tab), `:q!`, `:wq`, `:x`, `:wa`,
`:qa`, `:wqa`, `:e FILE` (a new file, made when it is saved, but not in a
folder that is not there: "No file NAME"), `:e!` (the file read again from
disk, its changes here dropped), `:e #` and `:b#` (the file this split
showed before; Ctrl-^ too), `:bn :bp :bd`, `:tabnew`, `:sp`, `:vs`, `:noh`,
`:{number}`, `:d` and `:y` (with a register and a count: `:d a 3`), `:>`,
`:<` (`:>>` two levels), `:u`, `:red`, `:j` and `:j!`, `:k` (a mark), `:p`
`:nu` `:#` `:l`, `:m` and `:t` (or `:co`: `:m0`, `:t.`, `:'<,'>m$`), and
`:s/this/that/` with
the flags `g` (every match on a line), `c` (asks of each: `y` `n` `a` `q`
`l`), `i` and `I` (case ignored or not), `n` (only counts them), `e` (says
nothing when there is none) and `&` (the last one's flags first). In what a
match becomes, `&` and `\0` are the match, `\1` to `\9` its groups, `~`
what the last `:s` put in, `\r` and `\n` a new line, `\u` `\l` the next
character in upper or lower case, `\U` `\L` all that follows until `\E`
(`:%s/\(\w\+\)(\(\d\+\))/\2:\u\1/g`; `:%s/\n/,/` joins every line; `:s` or
`:&` alone does the last one again, `:&&` with its flags). A `:s` changes
only the lines it matched, all in one undo step. While a `:s` is typed,
each match on screen shows what it would become after it (`∅` where it
would go), and nothing changes until Enter.

Lines are given as numbers, `.`, `$`, `%`, a mark (`'a`, `'<,'>`, which `:`
in Visual mode fills in), or a pattern (`/foo/` the next line with it,
`?foo?` the last, `\/` `\?` `\&` the last search or substitute), each with
offsets after it (`.+3`, `$-1`, `/foo/+1`, `.5` is `.+5`); `;` between two
makes the second count from the first (`/start/;/end/d`).

`:g/pattern/command` runs a command on every line with a match (`:v` and
`:g!` on every line without one), all one undo step: `:g/^$/d`,
`:g/TODO/t$`, `:g/x/s/a/b/g`, `:g/^/m0` (the lines turned round); with no
command it says how many lines match. `:normal keys` (`:norm`) types keys
in Normal mode, on each line of a range (`:%norm A;`, `:g/x/normal ddp`).
`:retab` makes runs of blanks with a tab in them spaces (or tabs, in a
file indented with tabs; `!` runs of spaces too; `:retab 4` for a tab
width of 4). `:let @a = 'text'` puts text in a register (registers only).
In Insert mode `<C-r>=` and an expression puts in its value, as the
calculator works it out (`<C-r>=0x40*3<CR>`). `:pwd` says the folder
worked in, `:cd DIR` opens another, `:term` opens a terminal (`:term
make test` runs it), `:make` runs the build task (`:make args`, make with
them in a terminal), `:windo CMD` runs a command in each split and
`:bufdo CMD` in each tab of this one, and `:changes` shows the change list.
`:sort` sorts lines (`!` backwards, `i` case ignored, `u` one of each line
there is twice or more, `n`
by the number in each, `x` hexadecimal, `f` floating point, `b` binary,
`o` octal, `/pattern/` by what follows the match, or with `r` by the match
itself). `:!command` runs a shell command in the file's folder (on its
machine): its output on the bottom line, or in a box when it is more than
a line. With a range (`:'<,'>!sort`, `:%!jq .`) the lines go to it and
its output takes their place; `:r !command` puts its output under the
line (either way as it was printed, control characters too), `:w !command` gives it the lines and shows what it said. `:saveas
NAME` (`:sav`) writes the file there and the tab becomes that file (with
no name it asks for one), as `:w NAME` does too; neither writes over
another file that is there without a `!` (`:w! NAME`, `:saveas! NAME`).
A name typed with `./`, `../` or `//` in it is the same file as without
them: it has one tab. `:e` of a file in a folder not there yet opens
it new, and saving it makes the folder. `:ls`
(`:buffers`, `:files`), `:reg` (`:di`), `:marks` and `:jumps` show their
lists in a box.

### Kept with the project

A folder worked in keeps its Vim state with
its session, in a file beside it: the registers (`"a` to `"z`, `"0` to
`"9`, `"-` and `""`; one over a megabyte is not kept), the macros, the
last 200 command lines and searches (`n` finds the last search again),
each file's marks (`ma` in a file comes back in it, given to its tab as it
comes in front, a closed tab's too) and the jump list across files
(`<C-o>` goes back to where the last run left off). Opening the folder
again brings it back; opening another folder takes that one's, where it
has one. `blit.opt.editor.restore = false` keeps none.

`|` starts another command on the same line (`:w | noh`); `:g`, `:normal`, `:!`, `:r !`, `:w !`, `:lua`, the mappings,
`:command`, `:grep` and a script's command keep the rest as part of what
they are given, and in `:s` a `|` is the pattern's or the replacement's. A
command that fails stops those after it. Up and Down recall earlier lines;
Tab completes a command's name (again: the next that fits; Shift+Tab back)
or after `:e`, `:sp`, `:vs`, `:tabe`, `:w`, `:r`, `:so` and `:find` a
file's name from the project's folder (a folder with `/` after it, to go
on into). After `:b` and `:sb` it goes through the open tabs that what you
typed is in: a tab's name, with as much of its folder as tells it from the
others (`src/main.cpp`). `:b` takes the same piece of a name with no Tab,
as long as only one tab has it.

#### The command-line window

`q:` opens the command lines typed before in a
split below, the newest last with an empty line after it, and `q/` and
`q?` the searches; Ctrl-F while a command line is typed opens it with what
was typed so far on its last line. It is a file to edit like any other,
with every Vim key; Enter runs the line the cursor is on (as a command, or
as a search forwards or backwards) in the split it came from, and the
window closes. `:q` closes it without running anything.

#### Pasting

`]p` and `[p` put the register after or before the line and
move its lines in or out to the cursor line's indentation, keeping how
far in each is from the first (`]P` and `[P` are `[p`).
`blit.opt.editor.paste_reindent = true` does that for `p`, `P` and Cmd+V
too, when what is put is whole lines. Lines that all start with a prompt
lose it as they are pasted (`blit.opt.editor.paste_strip_prompts`, on):
Python's `>>> ` and `... ` in a Python file, when the first line starts
with `>>> `; a shell's `$ ` anywhere, when there are two lines or more and
every one that is not empty has it. A single line is pasted as it is.

**A paste changed for an earlier copy.** Right after a paste, Option+Y (Alt+Y
on Linux; `[y` in Normal mode, `\ E P`; "Paste the copy before, in its place")
puts the copy before it there instead, and again the one before that, through
the clipboard history below. Option+Shift+Y (`]y`, `\ E V`; "Paste the copy after,
in its place") comes back the other way, and `3[y` goes three back. Lines are
moved in or out to where they go in, each time from how they were copied; the
first paste comes back as it was. It works after Cmd+V, `p`, `P`, a put over a
selection, a pick from the history and the middle button, with several carets
too. However many you try, one undo takes the paste out. Once the text is
changed or the cursor's tab is another, there is no paste to change, and blit
says so.

### The clipboard

`"+` and `"*` are the system clipboard; on Linux `"*`
is the PRIMARY selection, which is what is selected (with the mouse, a
terminal's text too, or in Visual mode) and what the middle button pastes, in
the text and in a terminal, as X11 and Wayland programs do (`blit.opt.editor.primary_selection = false` leaves PRIMARY
alone and makes `"*` the clipboard again). `blit.opt.editor.clipboard =
"unnamedplus"` (`:set clipboard=unnamedplus`, as in Neovim) makes `y`, `d`
and `p` with no register use the clipboard too: a yank goes there, and `p`
puts what another program copied since (`"unnamed"` does the same with
`"*`). The last 50 yanks and copies, a terminal's among them
(`blit.opt.editor.clipboard_history`; 0 keeps none) are listed by "Show
the clipboard history" (`\sy`, `:Clipboard`), newest first: Enter pastes
the one chosen (in Normal mode after the cursor, as `p` does), and in Vim
it goes into the `"` register too, so `p` puts it again. On Linux what blit put on the clipboard is
handed to `wl-copy` (Wayland), `xclip` or `xsel` (X11) as blit quits, so it
is still there to paste afterwards; with none of those installed it goes
with blit, as with any X11 program that owns the clipboard when it ends.

**Paste as Markdown** (`\Em`) pastes what a browser, a mail program or Google
Docs copied with its formatting written as Markdown: headings, lists, links,
tables, quotes, bold and code. Where nothing but plain text was copied, it is
pasted as it is, and blit says so.

An operator followed by a key that is not a motion is cancelled, as in Vim
(`d!` waits for a motion; `dq` does nothing).

What Neovim has and this does not, yet: in patterns, `\z(`, and the `\%`
items that are about the cursor, marks or display columns
(`\%#`, `\%'m`, `\%23v`); Ctrl-E and Ctrl-Y while `:s///c`
asks; `gw`; fold levels; digraphs outside Insert and Replace mode (after `f` or `r`, on the command line) and of one's own
(`:digraphs`), and Ctrl-X completion in
Insert mode other than Ctrl-X Ctrl-F (a path, below) and Ctrl-X Ctrl-N (the words, as the list has
them); Select mode and
`virtualedit`; some seldom used `g` and `z` commands (`ga`,
`zh`, `zl`); `U` across more than the one line last changed; Ctrl-W beyond the keys named above. Of the keys newer
versions of Neovim set up by default, those that need something blit does
not have are missing: `[t ]t [a ]a` (there are no tag or
argument lists), and Ctrl-W `d`. (`[q ]q` go through the quickfix list:
see [Finding files and text](code.md#finding-files-and-text).) `gd`
and `gD` ask the language server; Neovim's look for a declaration in the file.
A block that cuts through a tab or a wide character takes
the whole character. `>` and `<` shift by the file's own indentation (the same step
the indent lines use), a tab where the file uses tabs. Where Ctrl is the
key for the application's own shortcuts (everywhere but on a Mac), Ctrl-V
stays paste.

### Bookmarks

**Bookmark this line…** (`\ k a`) keeps the cursor's line with a note, or with
none. A star beside the line's number shows it. The same command on a
bookmarked line changes its note, and **Remove the bookmark on this line**
(`\ k d`) takes it away. **Go to the next bookmark** (`\ k n`) and **Go to the
previous bookmark** (`\ k p`) go through the open folder's, from file to file
and round at the ends.

**Bookmarks in the drawer** (`\ k k`) lists them over the text, and **Show
Bookmarks** (`\ k K`) in the side panel, which has a tab for them: under each
file, the line's number, the note, and what the line says.

| Key | In the list |
| --- | --- |
| Enter, a double click | Go to the line |
| `e` | Change the note |
| `d`, Delete | Delete the bookmark |
| `u` | Put back the one last deleted |
| `a` | Every folder's bookmarks, or only the open one's |

A bookmark follows its line as you edit, also when the line is cut and pasted
elsewhere in the file, or all of the file is formatted. They are kept in blit's
own state, not in your files, so they are there after a restart and in every
window. What the line and the three lines on each side of it say is kept too. When
another program changes the file (a checkout, a formatter, another editor),
that is how the line is found again, whether the file was open or not. If the
line is gone, its bookmark stays where the line was, marked "line gone", and goes
back to it if it returns. Changes you close without saving move nothing: the
bookmarks are where the saved file has them. A file or folder renamed in the
side panel takes its bookmarks along. Files on other machines have them too,
looked for when the file is opened.

### Multiple cursors

Neovim 0.13's keys for them. `Q` places a cursor where the cursor is (or
takes away the one there; `1Q` only places, `2Q` only takes away), and the
cursor goes on alone: a motion moves only it, and a command that changes
the text (`x`, `dw`, `cw` and what is typed, `.`, a Visual change such as
`viwU`) is done again at each cursor, Vim as it was before the command
there, all one step for `u`. `{Visual}Q` puts a cursor on each line
selected, in the cursor's column, and turns 'follow' on: every key at
every cursor, motions too, as with the carets Cmd+D adds. `q=` turns
'follow' on or off (`1q=` on, `2q=` off). `zq{motion}` places a cursor at
each place the motion goes to, again and again from the cursor to the end
(`zqw` every word, `zqj` every line, `zq*` or `zqn` every match, round past
the end); `{Visual}zq{motion}` only within what is selected (`vipzqw` each
word of the paragraph). `g` Ctrl-A puts a number at each cursor, counting
up from 1 (or the count). `]C` and `[C` go to the next and the last cursor
(`]CQ` takes them away one at a time); Ctrl-L or Esc ends them, `gQ` brings
the last ones back, and with none `]C` and `[C` go to where they were.
Neovim's Ctrl+click is not here (on a Mac it is the right click):
Option+click adds a caret.

### Jump labels

`gs` and a character or two: each place on screen that text is (in either
case, unless what you type has a capital) is lit, and the nearest ones get
a letter over them; type the letter to go there. Typing more of the text
leaves fewer places (no letter is one that could be the next character at
any of them), one place left is gone to at once, and Enter goes to the
nearest. After an operator it is a motion (`dgs` and the letter deletes up
to there), and in Visual mode it takes the selection there. Esc gives up.

### Piping the selection to another tool

**Pipe the selection to…** (`\E>>`) sends the text selected (in Vim,
Visual mode's; with nothing selected, the whole file) on to another of
blit's tools, chosen from a list. Each choice is also a command of its own,
under `\E>` in the command menu:

- **The terminal**: run in the terminal that had the keyboard last, as
  **Send the lines to the terminal** (`\E>t`, and `\tr`) does.
- **Plot the selected numbers** (`\E>p`): the numbers in the lines become
  columns, which open in the table view with each column plotted against
  the rows' places. A line's numbers may be apart by commas, tabs,
  semicolons or spaces (whichever most lines use), each alone or as
  `name=value` or `name:value` (a column per name). A cell in double quotes
  may hold any of them, and between tabs or semicolons a comma in a number
  is its decimal comma (`1,5`), or a thousands one between tabs where every
  number has them so (`1,234`). A line of words before
  the first line of numbers names the columns, a cell that is not a number
  is left empty, and a column with no numbers at all is dropped. One line
  of several numbers is plotted as one column. The CSV is kept in blit's
  cache folder (`numbers/`), and dropped after a day.
- **Decode the selected bytes as a C struct…** (`\E>s`): the hex bytes
  selected (`de ad be ef`, `0xde, 0xad`, a C array's `{ 0x7f, 0x45 }`,
  `\x7f\x45`, a run like `DEADBEEF`, or a hex view's rows) with a struct
  laid over them from their start, in a tab beside: each field's offset,
  type, name and value, and the padding, as the hex view lists them. In a
  hex view the struct is laid over the bytes selected there, reading no
  further than the last of them. `~` in the list swaps the byte order.
  Type the struct as for **Lay a C struct over the bytes…** in a hex
  view: `struct { u32 magic; u16 ver; }`, or a name that the tabs open
  or the project's sources declare, with `big` after it to read it
  big-endian and `32` for a 32-bit machine's `long`, `size_t` and
  pointers.
- **Send the selection to a Python scratch tab** (`\E>y`) and **Send the
  selection to a MATLAB scratch tab** (`\E>m`): the text added at the end
  of an untitled tab in that language (the same tab again while it is
  open, else a new one), to run from there with **Send the lines to the
  Python console** or **Run the lines in MATLAB**.
- **Compare the selection with the clipboard** (`\E>c`) and **Compare the
  file with the clipboard** (`\E>f`): what is on the clipboard against the
  selection or the whole file, in a tab beside it, as **Compare with disk**
  shows a file.
- Two selections: **Mark the selection to compare** (`\E>v`) keeps the
  first; select the second (in the same file or another) and **Compare the
  selection with the one marked** (`\E>d`) shows the two in a tab beside.
- The pipes your scripts offer, after these: chains of functions and
  programs whose answer goes in place of the selection, in a tab or in a
  plot (see [Pipes](plugins.md#pipes)).

### Building a pipeline step by step

**Build a pipeline step by step** (`\E>|`) shows the shell pipeline at the
cursor in a page beside it, with what each of its steps gives:

```
  1  cat access.log   48,210 lines, 5.1 MB, 6 ms
     10.0.0.4 - - "GET /" 200
     … 48,209 more lines

▸ 2  grep " 500"   37 lines, 3.9 KB, 9 ms
     10.0.0.9 - - "GET /login" 500
     …
```

It follows you as you type. When a step changes, only that step and the ones
after it run again, each on the kept output of the step before. So a slow
first step runs once while you work on the rest. The step the cursor is in
shows the most lines.

It works in a shell script, in a shell cell of a Markdown file, and anywhere
else in a new shell tab. The pipeline may go over several lines, and in a
script the page changes to whichever pipeline you move to. Steps run in the
project's folder on the machine the project is on, after any `cd DIR &&`
before them on the line. A file outside the project uses its own folder. Each
pipeline runs in a shell of its own (the one the script's first line names,
else bash), so variables the script sets above it are not set.

**What runs by itself.** Only steps that blit knows only read: `cat`, `grep`,
`sort`, `jq`, `find`, `git log` and the like, looking into their options and
into `awk` and `sed` programs. A step that writes a file, or any command blit
does not know, waits and says why. **Run the pipeline's next step** (`\E>r`,
or Enter on the page) runs it, and it waits again each time it or a step
before it changes. Name commands of your own that only read, and they run by
themselves too:

```lua
blit.opt.pipeline.reads = { "kubectl", "mytool" }
```

| On the page | Anywhere | |
|---|---|---|
| Enter | `\E>r` | run the step that waits; on the page, a step that has run is run again |
| `r` | `\E>a` | run it all again from the start, as after its files changed |
| `s` | `\E>x` | stop the step that is running |
| `o` | `\E>o` | open the step's whole output in a tab |

A step that runs by itself is stopped after 10 seconds, and the steps after
it get what it gave until then. Run with Enter, it has no limit. At most
64 MB of a step's output goes on to the next. The outputs are kept in blit's
cache folder on the machine they were made on, readable only by you, and
removed with the page. Those left on another machine when blit quits are
removed the next time you build a pipeline there, once they are two days old.

## The window

The window is framed by a toolbar along its top, a strip of tool buttons
down each side and the status bar along the bottom; the splits fill the
middle. This is the toolbar frame, the default; the plain frame, without
the toolbar and strips, is at the end of this section. Every colour in the frame is the theme's: its accent marks what is
lit (the tool shown, the tab in front, the main button), its selection what
is chosen, and its own hues tell kinds of thing apart (targets, templates,
tabs). Its lists, menus and boxes are written in the system's typeface;
code, what is typed, commands and paths stay in the editor's font.

**The toolbar**, left to right: the menu button (three bars: the command
menu, every command a click at a time); the project's folder (a click chooses
another) and Git branch (a click switches it); the activity field, which
says what the Build tab's chosen task is doing (Ready, its stage and
percent while it runs, its errors after), and opens the Build tool on a
click (Problems after a failure); what Run does and the machine it does it
on ([below](#where-a-run-takes-place)), each a menu; Build, Run, Debug and Stop (Run is the
**Run button** the rest of this manual means; Flash for a board, when the
project has one that is set up); Search everywhere (Cmd+K); and buttons that
show or hide the side panel and the bottom panel, and open Settings.

#### Where a run takes place

The toolbar says it in one line: *Build app* | *My Mac* (*This machine* on
Linux). The first half is what the Run button does and to what: its menu
chooses the task. The second is the machine it does it on, with what the
Flash button does when a board is chosen (*My Mac · Program Basys 3*): its
menu chooses the target. Another machine is named with a server's icon, in
[its colour](remote.md#each-machines-colour); *box (connecting)* and *box
(offline)* say that nothing can be run on it now.

Both halves are about what is chosen, whatever file is in front. When the
open file belongs to another target (an FPGA's source while the program for
this machine is chosen), or is on another machine, the line has an amber
frame and a third part, *Switch to Basys 3*. Only a click there, or *Switch
to the open file's target* (`\ h >`), changes anything: the target is
chosen, and with it a task that is for it if the chosen one is not. For a
file on another machine it asks for the folder to open there.

Nothing is run in place of what the line says. While the folder's machine
is out of reach, or its tasks are still being read, Run, Build, Flash and
Debug say why they did not start, and run nothing on this machine instead;
Run and Build are not run later either, once the machine is back. (A task of a folder
that was read before its connection dropped runs in a terminal that says the
connection was lost.) The same goes for a machine chosen in the target menu
that the folder is not on.

On Linux the window's Wayland app_id and X11 class are `blit` (as
`blit.desktop` names it, for a window manager's rules and the dock's icon),
and its frame is the window manager's own (server-side decorations) where
there is one.

**The left strip** has the side panel's tools: Project, Targets, Git,
Problems, Build, Debug, Tests, Profile and Runs, each with its count or lamp
(Git's changed files, Problems' errors). A click shows that tool in the
side panel, a second click hides the panel. At its foot, Terminal, Serial
and Console show the bottom panel's terminals, the serial monitor and the
debug console; each is lit while the bottom panel shows it, and a second
click hides it. Serial with no port chosen in a run configuration docks a
picker along the bottom of the window instead: the USB serial ports
plugged in (Rescan looks again), the speeds as chips, Open, and "Open a
port by path…".

**The right strip** opens docked tool windows down the right of the
splits. A button is lit while its window shows; a second press hides it.
The windows:

- **Outline**: the file's symbols as a tree, namespaces over classes over
  their members. The chevron by a symbol folds it. With the keyboard in
  it, `j` and `k` move, `h` (Left) folds or goes to the parent, and `l`
  (Right) opens. The cursor's symbol is lit (or the folded one it is
  inside); Enter or a click goes to it. The buttons over the list choose
  what is on show: types, functions, variables and other kinds, and, in a
  language whose rules blit knows, public, protected and private; `f` lists
  the same to choose with the keyboard ([the outline's
  filter](code.md#going-to-definitions-and-references)).
- **History**: the file's past, newest first (its undo states, saved
  versions and discarded text: see [Local history](#local-history)), with a
  diff of the one chosen against the file, Compare and Restore (Enter and
  `r` with the keyboard in it).
- **Messages**: blit's own messages as they come, by level.
- **Inspector**: what is under the cursor, in sections that show when
  there is something to say:
  - The symbol, and all the language server says of it: its kind,
    declaration, type, parameters and docs, in the editor's colours, and
    what it is (static, const, a member, from the standard library).
  - Where it is defined and declared and where its type is, its
    references by file, what calls it and what it calls, the types it
    derives from and those that derive from it, and how many overrides it
    has. Each is a link to go to. How often this file names it, and how
    many of those read or write it.
  - In C, C++, CUDA and HIP, where it is in memory as Clang lays it out: a record's
    size, alignment and padding, drawn as a bar of its bytes with the holes
    hatched; a field's offset, bits and size; a variable's size. A macro's
    expansion at the cursor, and the `-D` that sets it.
  - While the program is stopped: the name's value, type, address and size
    (repr, type and length in Python), what it was at the stop before, and
    Watch it (Watch it live on a board).
  - With a profile's times in the code: the function's own and total
    share as bars, and its hottest line. With the stack depths worked
    out: its frame, the deepest it goes and by what path, and what makes
    that uncertain (recursion, calls through a pointer, dynamic frames).
  - Its instructions in the file's assembly tab; a GPU kernel's registers,
    occupancy, LDS, scratch and spills.
  - Its bytes in the target's program: size, section and address, the
    memory region and how full it is, what pulled its archive member in,
    its mangled name, how it links (local, global or weak), and the link
    errors that name it. What the optimiser did: calls to it inlined or
    not, and the remarks in its lines.
  - How much of it the last run with coverage ran, the most suspect line a
    located fault found in it, and the tests about it with their last
    result (a click runs one).
  - The problems and TODO, FIXME, HACK and XXX notes inside it; the
    server's lenses on its line, and its fixes as buttons; who changed its
    lines last (a click shows the commit), and their history.
  - A pin or clock of a CubeMX project, the pins of a constraint file (by
    the names of the board it is for), an HDL module and its ports, a
    peripheral's registers (as the SVD the run configuration names has
    them; without one, an STM32H7's from blit's own table), and, while the
    board is stopped, a register's value and each of its fields.
  - Of the file: how it is compiled (its context for a header, the
    standard, optimisation, target, sanitizers, defines, include folders,
    its parse time, how many of the project's files include it). In
    another language, what its project file says of how it is built
    (Cargo, go.mod, pyproject, package.json and tsconfig, Maven or Gradle,
    a .csproj, Package.swift, build.zig.zon, Project.toml, pubspec.yaml,
    composer.json, Gemfile, mix.exs, fpm.toml, a Haskell project's). What
    the file imports of the project's files, and what imports it.

  The sections work in any language as far as its tools say. Names are
  matched as each language writes them. The value while stopped is asked
  in the debugger's own language (`sizeof` in C, `len` in Go, the class in
  Java). A function's lines are found from the editor's tree, else from
  its braces, its indentation or its `end`. rust-analyzer's and gopls's
  sizes and offsets are rows too, and a server that gives the kind only in
  its code (pyright, TypeScript, gopls, rust-analyzer) still gets its
  badge.

What is offered follows the project: a target appears when its kind of
code is in the folder (STM32 sources or an `.ioc`, an ESP-IDF
`sdkconfig`, HDL with constraints, `.hip` or `.cu` files), and its flash,
program and debug commands are offered (on the toolbar, in the command
search, on the command menu and in the macOS menu bar's Hardware menu)
only once it can be used. A target whose tools are not here (no Arm
toolchain, no Vivado or openFPGALoader, no ROCm here or on a machine
connected) says "Not set up" and offers to set them up. The commands for
a kind of target or code the project has none of are left out of the
command search, the command menu and the macOS menu bar (an RP2040's, an
nRF's or another Cortex-M's sources count as a microcontroller's; a
Vitis HLS project's C++ counts as an FPGA's for the HLS commands, a
folder with any HLS tool's run in it has **Show the HLS schedule**, and
another machine's folder, not looked through, keeps them all). To
offer a kind's commands always, or never, whatever the project has:
`blit.opt.commands.fpga`, `.hdl`, `.mcu`, `.esp32`, `.stm32`, `.gpu` or
`.matlab` = `"on"` or `"off"` (`"auto"`, the default, follows the project).
Families of commands beyond the daily work can be hidden, or offered
whatever the project has, the same way: `blit.opt.commands.verification`
(UVM, regressions, register maps), `.instruments` (SCPI, PPK2, CAN, BLE,
USB descriptors, MCUboot, TrustZone, Wokwi), `.share` (live share),
`.architecture`, `.eda` (KiCad, SPICE, Simulink) and `.analysis` (mutation
testing, Coz, RAPL, Triton, projection boxes, variants, GitLab and the
like), each `"auto"` (as the project has them, the default), `"on"` or
`"off"`.

`blit.opt.editor.toolbar = false` (or `tab_bar = false`) gives the plain frame instead: no
toolbar or strips, the side panel's tools as a row of tabs along its top,
and the Run button at the right of the tab bar. Distraction-free and
presentation modes hide the frame altogether.

## Tabs, line numbers, indent lines, the status bar

Every open file has a tab in the bar along the top. Click a tab to bring it
to the front, drag it along the bar to move it, and close it with the cross
at its right (a dot there instead means unsaved changes, which are asked
about first) or a middle click. The `+` at the end, or a double click on the
empty part of the bar, starts a new file. When the tabs do not all fit, the
bar slides: turn the wheel over it. Two files with the same name show their
folders too. Opening a file that is already open goes to its tab. Each tab
keeps its own undo history, selection and place in the file. Closing the
last tab leaves a new empty file; Cmd+W never closes blit itself (Cmd+Q
does, and Vim's `:q` in the last window).

**Several tabs at once**, from the command search, the command menu or a
tab's right-click menu:

- "Close the other tabs" (`\ bc`) closes every tab of the split but the one
  in front.
- "Close all tabs" (`\ bx`) closes those of every split of the window. The
  terminals' split along the bottom and the reference slot stay.
- "Reopen the closed tab" (Cmd+Shift+T, `\ bu`) opens the file closed last
  again, in its split and at its place in the bar, its cursor and view where
  they were. Again, it opens the one closed before that. After another
  folder is opened, it starts over with that folder's.

That menu also has "Copy the path", "Copy the path in the project" and
"Rename…" for the tab's file (the commands below).

**The file's path and name**, for the file in front:

- "Copy the file's path" (`\ f:p`) copies it in full. On another machine it
  is the path there, for a shell on it.
- "Copy the file's path in the project" (`\ f:r`) copies it from the project
  folder: `src/main.c`.
- "Copy the file's path and line" (`\ f:l`) adds the cursor's line:
  `src/main.c:42`.
- "Duplicate the file" (`\ f:d`) copies it beside itself under a free name
  (`main (2).c`) and opens the copy.
- "Rename the file…" (`\ f:n`) shows the file in the tree with its name to
  type over. Enter keeps it, Esc gives up, and the panel goes back to how it
  was. A file outside the folder open is renamed in a box instead. A path
  moves the file there, and what names it
  [follows](code.md#a-file-renamed-or-moved).

Each tab with unsaved changes, or with a program running in it, is asked
about as when it is closed alone. **Cancel** leaves that tab and those after
it open.

Line numbers run down the left of the text, with the cursor's line picked
out; a click on a number selects its line. After the numbers is a cell for
git's bar beside a line changed since the last commit. Before them is the
column of signs: a breakpoint and the line the program stopped on, a
test's mark, a folded block, a fix the language server has, a plugin's
sign, CubeMX's USER CODE lines. A file that has never had one shows no
such column, only half a cell of margin; it comes the first time a sign
is drawn beside one of its lines and then stays until the tab is closed,
so a sign that comes and goes as you type (a fix offered for the line
being written) moves the text once, not at every key. A click at the
gutter's left edge still sets a breakpoint. `blit.opt.editor.quiet_gutter
= false` keeps the column in every file, as it was. As Vim has them with `number`
and `relativenumber`, the cursor's line shows its own number and every
other line how far it is from the cursor, the count to put before `j` or
`k` to get there (with Vim's modes on; without them every line has its own
number); `blit.opt.editor.relative_numbers = false` (or `:set nornu`) gives
every line its own.

A status bar runs along the bottom of the window, under the splits and the
side panel. On its left, the repository and the file: the branch (and how
many commits it is ahead of and behind the branch it follows), this file's
lines added, changed and taken out since the last commit (`+3 ~4 −1`, as
the marks beside the line numbers count them, saved or not), how many files
differ from the last commit (saved ones: what git sees), then the file's
path in the repository, with a dot while it has unsaved changes. On its
right: what a script put there (`blit.ui.status`), the errors and warnings
(the language servers' in the open file and the open runs' in all of
them, one that both found on the same line counted once), for a Python
file its project's Python (`Python 3.12 (.venv)`; a click chooses another:
see [The project's Python](python.md#the-projects-python)), the cursor's
line and column (and what is selected:
characters, or lines), the words of a Markdown, LaTeX or Typst file (`1204 words`, and
with text selected `85 of 1204 words`; markup is counted as it is written, a sign by itself is no word, and
a file over 1 MB is not counted), the indentation, the encoding (shown when it is
not UTF-8: `UTF-16 LE`, `Latin-1`, `Windows-1252`, `UTF-8 BOM`), the line endings, and the language
with its server (`C++ · clangd`); `C++ (no colours)` when that language's grammar is not
installed (see [Syntax highlighting](code.md#syntax-highlighting)).

What is under way is one part on the right: the task running (with how
far its steps have got, Ninja's `[412/1290]` or CMake's `[ 42%]` read
from its output, or a flash's stage), the file's language server at work
(`clangd: indexing 31/72`), and what blit is doing (reading a report,
asking MATLAB...). It shows the newest, how long it has run, and how many
more: `⟳ Build (debug) 412/1290 0:48 +2`. A click on it, or **Show the work under way** (`\ xw`),
opens the Messages tool window, with what is under way at its top, each
with how long it has run, over everything said, each at its time (in the plain frame, a box of the same).
Notes of what is under way ("Reading the stack usage…") are said there,
not in a box, for as long as the work goes on. (One a plugin says, of
work blit does not know of, goes when blit next says something else, or
20 s after.) Warnings, errors and messages
with a button are boxes as before. `blit.opt.editor.quiet_progress =
false` puts back a box for every message and the server's work beside its
name.

A click on the
repository part opens the side panel's Git tab, one on the problems its
Problems tab, and one on the line and column Go to file with `:` typed, for
a line. A click on the indentation, the line endings or the language opens
a short list that changes it for that file: tabs or 2, 3, 4 or 8 spaces
(what the indent lines, the Tab key and Vim's `>` go by; the file's text
stays as it is), LF or CRLF (every line end made so, as one step to undo, and Enter
puts that in), the encoding (below), or another language (its colours and the scripts'
`FileType` follow; its language server stays the one its name says; the
folder's session keeps the choice), with getting its grammar first when it
has none. When the
window is narrow a long path is shortened from its start first, then the
least needed parts go.

### Encodings

A file with a UTF-16 byte order mark, or one whose bytes are
mostly UTF-16 without one, is read as UTF-16 (little or big endian); one
that is not valid UTF-8 is read as Latin-1, or as Windows-1252 where it has
that encoding's curly quotes, dashes or `€`, and says so as it opens. It
is edited as text and saved in the encoding it came in, with a byte order
mark if it had one ("UTF-16 LE without BOM" where it had none). "Change the encoding…" (`\fE`, or a click on it in the status
bar) saves it as another from then on ("Save as UTF-16 LE": the tab is
unsaved until it is), or reads it again as another ("Reopen as Latin-1",
when it has no unsaved changes); a save that would lose characters the
encoding has no place for is refused and says which. "Change the line
endings…" (`\fl`) is the status bar's LF or CRLF. Neither is ever
changed without being asked. A file on another machine works the same
way. With Vim's modes on, the command line is just above
it.

The window's title names the file in front and the project folder:
`render.cpp — blit (~/Dev/blit)`, with a dot first while the file has
unsaved changes (on a Mac the dot is the system's, in the close button,
and Cmd-click on the title shows where the file is). Before the side panel
has a folder, it is the one the panel would open at for that file.

Each level of indentation has a thin coloured line down it, a different
colour per level, carried through the blank lines inside a block. How many
columns make a level is worked out from each file (two spaces, four, a
tab...); `indent_width` sets it by hand. The colours are the theme's
`guides`.

```lua
blit.opt.editor.tab_bar = true         -- each of these can be switched off
blit.opt.editor.toolbar = true         -- the toolbar, tool window strips and headers (false: the plain frame)
blit.opt.editor.leader = "\\"          -- the key that opens the command menu in Normal mode ("none": off; Space stays Vim's)
blit.opt.editor.status_bar = true
blit.opt.editor.quiet_progress = true  -- what is under way in the status bar's one progress, not in boxes
blit.opt.editor.quiet_gutter = true    -- the column of signs only in a file that has had one
blit.opt.editor.line_numbers = true
blit.opt.editor.relative_numbers = true  -- false: every line its own number
blit.opt.editor.indent_guides = true
blit.opt.editor.indent_width = 0       -- 0: from the file
blit.opt.editor.whitespace = false     -- true: a faint dot for each space, an arrow for each tab (Vim's :set list)
blit.opt.editor.ruler = 0              -- a column: a faint line down the text after it (Vim's :set cc=80)
blit.opt.themes["rose-pine"].guides = { "#786168", "#7c6449", "#546a75" }   -- one to six colours, first level first
```

### Large files, invisible characters and mixed line ends

A file larger than 8 MB (`blit.opt.editor.large_file_mb`), or one with a
line longer than 10,000 bytes (`blit.opt.editor.long_line`, as minified
JavaScript or JSON has), opens with no language server and no soft wrap,
and says so once. "Use the language server and soft wrap in this large
file" (`\uH`) turns both on for it; "Soft wrap (on or off)" turns wrapping on by
itself. Either setting at 0 makes no file large that way. Past
`blit.opt.lsp.max_file_mb` a file gets no language server even when it
is not large, until that same command.

As a file opens, blit counts the characters in it that draw as nothing:
zero width spaces and joiners (U+200B to U+200D), the word joiner
(U+2060), a byte order mark past the start (U+FEFF), the soft hyphen
(U+00AD), and the bidi controls (U+202A to U+202E, U+2066 to U+2069) that
can make code read other than it runs. A zero width joiner or non-joiner
after a letter that is not ASCII, as in Persian or an emoji, is part of
the text and not counted. It says how many there are and where the first
is; "Go to the next invisible character" (`\uI`) moves the cursor to each
in turn, then round to the first. "Remove the invisible characters"
(`\uX`) deletes every one that is counted, in the whole file, as one step
to undo.

A file whose lines end some in CRLF and some in LF says how many of each
as it opens. "Make the line ends LF" (`\f-`) and "Make the line ends
CRLF" (`\f=`) make them all one kind, as one step to undo (the same as the status bar's LF
or CRLF). For a file past 16 MB both counts cover its first 16 MB.

```lua
blit.opt.editor.large_file_mb = 8      -- larger files: no language server, no soft wrap (0: none by size)
blit.opt.editor.long_line = 10000      -- and files with a line longer than this many bytes (0: none by lines)
```

### Secrets hidden on screen

Secrets are drawn as dots, a dot for each column, so that a screen share
or a recording shows none of them:

- in a `.env` file (`.env.local`, `prod.env` too), the value of every key
  that names a secret (one with TOKEN, SECRET, PASSWORD, PASSWD, PASS,
  PWD, API_KEY, ACCESS_KEY, PRIVATE_KEY, AUTH, CREDENTIAL or DSN in it,
  in any case: `DB_PASSWORD`, `apiKey`, `GITHUB_TOKEN`), quoted or not,
  after `export` or before a `#` comment;
- in a config file (`.npmrc`, `.pypirc`, `.netrc`, `.git-credentials`,
  `credentials`, and TOML, YAML, JSON, INI, `.conf`, `.cfg` and
  `.properties` files), the value of such a key in `KEY=VALUE`,
  `KEY: VALUE` or `"key": "value"`, and the password after `password` in
  a `.netrc` line. A value that stands for another (`${DB_PASS}`,
  `$DB_PASS`, `{{ secret }}`), `true` or `false`, and a key that only
  says where the secret is (`TOKEN_URL`, `PASSWORD_FILE`, `SECRET_NAME`)
  are left as they are;
- anywhere, in any file and in a terminal's output: what has the shape of
  a token (AWS's key IDs, GitHub's, GitLab's, Slack's, Google's, Stripe's,
  Anthropic's and OpenAI's keys, a private key's first line, a long random
  string assigned to a password or token in quotes), and the password in
  a URL (`https://user:password@host`).

Only what is drawn changes. The text is the same in the file, and copying,
saving, searching and undo all see it whole. On the cursor's line the
secrets show, so that you can edit them. In a terminal the text a
program wrote is masked as it is drawn, and selecting and copying it still
gives the real text; a token that wraps onto the next row is not seen as
one.

`blit.opt.editor.redact_secrets = false` stops hiding them. **Show or hide
the secrets on screen** (`\ R v`) shows them until blit is closed, or until it is
chosen again.

```lua
blit.opt.editor.redact_secrets = true  -- false: secrets drawn as they are
```

### Distraction-free and presentation modes

"Distraction-free mode (on or off)" leaves the text alone: the window goes full
screen (if it was not), and the tab bars, the breadcrumbs, the line
numbers, the status bar, the side panel and the minimap go, each coming
back as it was when the mode is left. "Presentation mode (on or off)" does the
same with the text larger, for showing: `blit.opt.look.presentation_size`
points, or 1.6 times its size (0, the default). Either command goes from
one mode to the other; the same one again leaves it. Asking for the side
panel (showing it, or one of its tabs) leaves the mode too, so that the
panel is there to be used.

In presentation mode the keys pressed show at the bottom of the window,
for those watching: chords (`Cmd+Shift+P`), the command menu's and Vim's
keys one by one (`\ u p`, `d i w`), what is typed as words, and a key
pressed again and again once with how often (`j ×12`). They fade two
seconds after the last. Never shown: a password or a passphrase, whatever
asks for it (ssh, sudo, a token for the keychain, a locked PDF), and
anything typed into a terminal, the debug console, the Tcl console or
MATLAB's command window, where a program may ask for one without blit
knowing. `blit.opt.look.presentation_keys = false` shows none.

Messages that come by themselves are held meanwhile: a server that
stopped, a port that opened, a plugin's timer, news of a batch job, and
the system's notifications of runs and terminals. They are kept in the
Messages list, an offer on one (**Install**, **Reach it**) with it, and
leaving the mode says how many there were, with a button that shows them.
What answers something you did still shows, at once or when it comes, as do
the questions that need an answer. (A warning or an error in the ten
seconds after a command shows too, as it may be its answer.)
`blit.opt.look.presentation_quiet = false` holds nothing.

![distraction-free mode, then presentation mode](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/focus.webp)

Presenting a Markdown file shows its preview rather than its source, as
a tab in front of the file in its split (the file's own tab comes back
when the mode is left), and the terminals' split is hidden meanwhile.
The preview goes a slide at a time: Right, Page Down, Space or `n` to
the next, Left, Page Up, Backspace or `p` to the one before. Slides are
separated by `---` lines, as Marp and most Markdown slide tools write
them; a file with none goes from heading to heading (`#` and `##`).

## Local history

Each file's text is kept, by its path, at every save (and at the first
save of a session, the text it had on disk before it), and every five
minutes while it is being typed in: in blit's data folder
(`~/.local/share/blit/history`, a folder for each file named by a hash of
its path, each version a gzip file), written on a thread of its own. A
text is not kept again while it is the newest; the 200 newest versions of
a file are kept. When another program has written the file since blit read
it, and you save over it, what that program wrote is kept first, as a
version of its own. A version is the text as the editor shows it, whatever
encoding the file is in. A file on another machine (`ssh://host/path`,
`docker://NAME/path`) has one too, kept on this machine by its whole path
(the same path on two hosts is two histories), from the text blit has:
at the first save of a session, the text as it was last read from there,
so the machine is never asked for it. Putting a version back is an edit
like any other; saving it writes it there as any save does.

![a file's local history, one version against the text now](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/history.png)

"Show the file's local history" (`\fh`) lists the file's past by time,
newest first: these versions, the states its undo goes through (see
below; one that was saved is listed once, as the version), and the
recovered text of it you [discarded](#recovered-text-looked-over). Each row says when,
to the second, what it is, and at its right how many lines have gone in
and out since (`+3 −1`, or `as now`; not for files over 16 MB).
Moving through them shows each as a diff against the text as it is now, in
a tab beside the file (what the version had and the text has not in red,
the other way in green). Enter puts the one chosen back, as one edit that
one undo takes back, whatever kind it is; Esc closes the list and the tab.
The docked History is the same list, and follows the file as you type and
save. `blit.opt.editor.local_history = false` keeps no versions.

### Undo that lasts, and the undo tree

A file's undo history is kept when its tab closes, when it is saved and
when blit quits, and comes back when the file is opened again with the
same text: `u` goes on back through the last session's changes. It is kept
in blit's state (`state.db` in blit's state folder, a SQLite database: a
row for each file, by its path, with a hash of its text to tell whether it
changed since): up to 4 MB a file, none for files over 16 MB, and 64 MB
for all of them, the oldest going first. A file changed elsewhere in the
meantime starts with no history. `blit.opt.editor.persistent_undo = false`
keeps none. (The files an older blit kept in `~/.cache/blit/undo` are
moved into it the first time, and that folder removed.)

Undo is a tree, as in Vim: undoing some changes and then typing keeps the
changes undone as a branch rather than losing them. "Show the undo tree"
(`\fu`, `:Undotree`) lists every state the file has been in, each branch
under the state it left from, a step further in: its number, how long ago,
its size, and which one is now and which is saved. Moving through the
list shows the file in each state as it goes; Enter keeps the one chosen
(an undo and redo like any other, so `u` and Ctrl-R go on from there), and
Esc goes back to where it was.

`g-` and `g+` go back and on through the states in the order they were
made, whichever branch each is on, as Vim's do; `:earlier` and `:later`
take a count of states (`:earlier 3`), a time (`:earlier 10m`, `s` `m` `h`
`d`) or saves (`:earlier 1f`: the text as it was last saved), and
`:undolist` shows the tree. A file keeps its newest 1000 undo steps
(`blit.opt.editor.undo_levels`, Vim's `undolevels`); the oldest go first,
and the tree then starts at "as far back as undo goes", not "as opened".
A file read again because another program changed it (a formatter, `git
checkout`, an agent) keeps its history: the lines that changed are put in
as one step that `u` takes back.

#### Changes to many files at once

What changes many files at once is done all or none, and is one change to
files: Replace in files, **Replace in the hits left**, **Edit the
results in place** and **Structural replace…** (code.md), a language server's rename or other
workspace edit (files it makes, renames and deletes too), "Edit the folder
as text", a rename or a move in the file tree (with the `#include`s and
imports it fixed), a file or folder made or copied there or sent to the
Trash from there, a plain diff applied with "Git: Apply
a patch or a mailbox…", `:cdo` and `:cfdo`, `:windo`, `:bufdo` and
`:tabdo`, and a plugin's `blit.fs.edit`. If one of its files cannot be
changed (read only, not readable, still loading, a name taken), none is,
and the bottom line says which and why; one that fails part way puts back
what it did.
Each of these is kept though it changed one open file alone, but for a
language server's edit: that file's own undo takes it back.

"Undo the last change to files" takes the last of them back whole: every
file on disk, each open tab (to the undo step before it, saved again if
it was saved), files it made deleted, copies put in the Trash, files it moved moved back and what
it sent to the Trash taken back out of it. "Redo the last change to files"
does it again. If a file was changed since (or a tab closed with its text
too large to keep), nothing is undone, the bottom line names the file, and
that change is let go. "Show the changes to files" lists them, newest
first, with how long ago: Enter on one undoes back to it (or, on one
undone, redoes on to it). In the command menu they are `\EF`, `\Ed` and
`\El`; none has a key of its own beyond that (give one with `blit.map`).

They are kept in blit's state (`state.db`), so that they can be undone
after blit quits and starts again: the last 200, up to 64 MB of texts in
all, the oldest let go first. On another machine, blit's agent there
sends things to that machine's Trash and takes them back out of it the
same way. (An agent from before blit-agent 14 does not say where it put
them: what it sent there stays in the Trash when the change is undone,
and the bottom line says so.)

#### A name that is taken

Whatever writes a file under a name you give it (**Save as…**, a picture, a
CSV, a PDF, a notebook, a debug bundle, the memory shown, a recording kept)
asks the same question where a file of that name is there: "waves.csv is
there already, and blit has no record of writing it. Write over it?" Return
says no. It says whose the file is:

- *as blit wrote it*: nobody has changed it since;
- *and has changed since blit wrote it*;
- *and blit did not write it*: a file blit makes has a line that says so, and
  this one has not;
- *and blit has no record of writing it*: nothing says.

A file whose name blit chose itself (a register map's C header, a memory
map's linker script, a system's HDL, the custom instructions' header, an ILA's
script, a cocotb or UVM testbench's files) is asked about only when it is not as blit wrote it: one it wrote
follows its source without a word. blit knows by a sum of the file at the end
of its "Written by blit from …" line, which holds on any machine and through
git; taken out, or not there yet in a file an older blit wrote, the file is
asked about once more.

The write is then the last change to files: **Undo the last change to files**
(`\EF`) puts the file that was there back, or takes a new one away. Files over
4 MB are not kept as text: the one that was there is moved to the Trash, and
taken back out of it. That change cannot be redone. A file that another
program changed or made while the question was up is left alone, and so is one
open in a tab with changes not saved.

A few are kept another way. Saving a tab over a file on another machine asks
the same question and says it has no record, but the file that was there is
not kept. The Markdown file a diagram is added to is asked about in its own
words, as what is in it stays. A merge, a patch and a file dragged into the
tree have questions of their own.

#### Undo in one place only

"Undo in the selection only (later edits
elsewhere kept)" (`\EU`) undoes the newest edit in the selection (with
none, on the cursor's line), wherever it has moved since, and keeps every
edit made after it elsewhere in the file: a fix tried in one function
taken back while what you wrote in another since stays. Again undoes the
edit before it there; Undo takes it back, as it is an edit like any
other. An edit that a later one wrote over is left alone, and said so:
undo the later one first.

## Spelling

The words in the comments and strings on show (as the syntax colours find
them), in a Markdown file's text (not its code, between backticks or in
blocks), and in all of a plain text file are checked, in English unless
you say otherwise, by the system's checker: NSSpellChecker on a Mac, and
on Linux Hunspell, which is compiled into blit, with the system's
dictionaries (for English `en_US`, `en_GB` or `en` in
`/usr/share/hunspell` and the other usual folders) and otherwise blit's
own `en_US` (SCOWL's, installed beside blit in `share/blit/hunspell`),
read when first wanted. Without any, nothing
is checked, and nothing is said as files open: Option+Enter on a word
says what is missing ("there is no English dictionary for Hunspell"), and
so does the `blit.opt.editor.spell_check` row in Settings. A word that
looks like a name in code (a digit, an underscore, a capital after its
first letter), one in capitals, and part of an address or a path are left
out. The check runs on a thread of its own once the text and the view
have been still a moment.

A word the checker does not know is underlined as a problem is. Option+Enter
on it lists what it might be (Enter puts one in its place) and, last,
adds it to the dictionary: the system's own on a Mac, blit's
(`~/.local/share/blit/words`) elsewhere. `blit.opt.editor.spell_check =
false` turns it off.

`blit.opt.editor.spell_language` is the language, or several with a comma
between them, as Vim's `spelllang` (`:set spl=en,de` works too):

```lua
blit.opt.editor.spell_language = "en,de"   -- a word is right if either has it
```

A language alone (`de`, `pt`) takes its home country's dictionary, or any
other of it there is; one with its country (`pt_BR`) that country's first.
Only words in a language's own letters are looked at: with `ru`, a
comment's English words are left alone; with `en` alone, a word with an
accent is. On Linux another language's dictionary comes from the system's
packages (`hunspell-de-de`, `hunspell-fr`). One that is missing is named
in the setting's row in Settings, and the others are still checked.

## Splits

![a tab dragged to the right edge, becoming a split of its own](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/splitdrag.webp)

![three splits, each with its own tabs, and a terminal](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/splits.png)

The window can be divided into splits, side by side or one above the other,
and each of those divided again (up to sixteen in all). Every split has its
own tabs, line numbers and scroll position; the side panel is shared.
Cmd+\ makes a split to the right of the one with the keyboard and
Cmd+Shift+\ one below it, and opens Go to file for it: the file chosen
opens there (one open in another split moves there), and Esc leaves it
with a new file. A click gives a split the keyboard (its front tab is the
one in bold), and Cmd+Option with an arrow moves the keyboard to the split
on that side. The wheel scrolls whichever split the mouse is over. Drag the
line between two splits to resize them. A split goes when its last tab is
closed, or with Cmd+Shift+W: its tabs then join the split beside it, after
that split's own and with the one that was in front still in front (a new
file with nothing in it goes with it). The terminals' split along the
bottom is hidden instead, its programs still running; the last split
cannot go, and Cmd+Shift+W closes its tabs, asking about unsaved changes
as Cmd+W does.

Things are moved by dragging them. While something is being dragged, the
place it would land is washed with colour: one half of a split means "a new
split here", the whole of it means "in with this split's tabs". Esc puts it
back.

- **A tab** dragged out of its bar goes to another split's tabs (drop it on
  the bar to choose its place among them, or anywhere in the middle), or
  becomes a new split at whichever edge of a split it is dropped on.
- **A whole group of tabs** is dragged by the empty part of its tab bar, or
  by any tab with Option (Alt) held. Dropped on an edge of another split,
  the group moves there as a split; dropped in the middle, its tabs join
  that split's.
- **A file from the tree** in the side panel can be dragged onto a split to
  open it there, or onto an edge to open it in a new split.
- **A file or folder in the tree** dragged onto a folder of the tree moves
  there on disk (below the last row: to the working folder), and so do the
  others chosen with it. One whose name is already there stays where it is
  (the others move all the same), and one notice says which did not. A file
  open in a tab follows it. With Option held (Alt or Ctrl on Linux) they are
  [copied](code.md#side-panel) there instead.

### Layout undo

Cmd+Option+Z (Ctrl+Alt+Z on Linux; Vim's Ctrl-W `u`, `\ wz`; "Undo the
layout change") takes back the last change to how the splits are
arranged, and the one before it, as Emacs's winner mode does; with Shift
(Ctrl-W `U`, `\ wZ`; "Redo the layout change") it goes forward again. A
step is a split made or closed, the other splits closed, a tab or a group
moved to another split, a divider dragged (one step, however far), a split
made wider or narrower (again and again: one step), the splits made the
same size, a size locked, or a perspective put in place. Opening, closing
and choosing tabs are not steps. Each window has its own last hundred;
another folder's session starts afresh.

It is the arrangement that goes back, not the text: what was typed stays,
with its own undo, and no open tab is closed. A tab opened since the step
stays in its split, or, if that split goes, joins the one that gets the
keyboard (a new file with nothing in it goes with its split). A split that
comes back shows its files again, those closed since opened anew where
they were left, but for files no longer there. The terminals' split stays
shown or hidden as it is, its programs running. From Lua:
`blit.layout.undo()` and `blit.layout.redo()`.

### A split maximized

Cmd+Option+Enter (Ctrl+Alt+Enter on Linux; Ctrl-W `m`, `\ wm`; "Maximize
the split (on or off)") gives the split with the keyboard all the room the
splits have, and the same again puts every split back exactly as it was. A line in the accent
along its top and "Maximized" in the status bar (a click there ends it
too) say so. Behind it the others keep their size and their programs run
on. Going to another split, making one or closing one shows them all
again; a file opened goes in the maximized one. The arrangement
itself does not change: a session or a perspective kept meanwhile has every split
as it was, and there is no step to undo. From Lua: `blit.pane.maximize()`.

### A split's size locked

Cmd+Option+\ (Ctrl+Alt+\ on Linux; Ctrl-W `a`, `\ wa`; "Lock the split's
size (on or off)") keeps the split with the keyboard at the size it has:
its width where what is next to it is at its side, its height where that
is above or below ("Lock the split's width (on or off)" and "Lock the
split's height (on or off)", `\ w|` and `\ w_`, choose). Making the splits the same size,
making and closing others and resizing the window then leave it as it is,
as far as the window has room, and the rest share what is left. It is kept
in columns and rows, so it shows as much text when the text's size changes. The
divider a lock holds is thicker and in the accent, and the status bar says "Width locked",
"Height locked" or "Size locked" (a click lets go). A locked split is still resized by
hand, by its divider or the keys, and is then locked at its new size;
split in two along that way, its half is. The session and perspectives
keep the lock. From Lua: `blit.pane.lock()`.

### The drawer

**Ctrl+Option+\`** (Ctrl+Alt+\` on Linux) calls a tool up in a box over the
text, the splits under it staying as they are: the tool it had last, the
terminals to begin with. The same keys put it away, with what is in it kept
and its programs still running, and the keyboard goes back to where it was.
**Open a tool in the drawer…** lists what it can show: the terminals and
the panel's tabs. Problems, Recent runs and Bookmarks have commands
of their own (**Terminal in the drawer**, **Problems in the drawer**,
**Recent runs in the drawer**, **Bookmarks in the drawer**).

Esc puts it away too, once the tool has no use for it (a filter typed is
cleared first). In a terminal Esc belongs to the program, so it closes the
drawer only when nothing could want it: at a shell's empty prompt (with
the shell's marks, as for the previous prompt), when the program has ended,
or over a file being followed. A click beside the drawer, or a file opened
from it, puts it away as well.

When the terminals' split is already on show, the keys go to it and back
instead. The drawer is not part of the session's layout. The Files tab and
the tools of the strip on the right cannot be in it.

### More windows

Drag a tab out of the window and let go: it gets a
window of its own there, one that can go to another screen (let go over
another of blit's windows, it joins the split under the pointer there; Alt
while dragging takes the split's whole group of tabs; on Wayland, which
tells a program neither where its windows are nor, while a button is held,
which one the pointer is over, blit waits a quarter of a second for the
pointer to come into one of them). The toolbar's
monitor button, a tab's right-click menu and "Move the tab to a new
window" (Cmd+Shift+P) do the same without the mouse: waves on one monitor
and the code on the other, say. It is the same blit (one GPU device draws
every window, so pictures and glyphs are not made twice), and the window has splits of its own, made, closed and dragged
between as in the first window; the side panel, the toolbar and strips,
the status bar and Vim's command line stay in the first window. Keys go to
the split with the keyboard, in whichever window it is; a click, or bringing
a window to the front, moves the keyboard there. "Move the tab to the first
window" brings a tab back. A window goes when its last tab closes, and its
close button moves its tabs back to the first window. A session does not
keep windows: tabs that were in another window come back beside the first
window's splits.

### Side panel tabs as tabs

The side panel's tabs that list things of their own (Git, Debug,
Problems, Build, Tests, Profile, Targets, the Notes window's Links and
Tags) can be shown as a tab, a tool
tab, drawn as the panel draws them and answering the same keys (j and k,
Enter, the Git tab's commit message), clicks and wheel. "Move the side
panel tab to a new window" (`\ wT`) tears the tab the side panel shows off
into a window of its own (the debugger on the second monitor, say); being
a tab, it can then be dragged between splits and windows as any tab is.
"Dock the tool tab in the side panel" (`\ wd`) closes the tool tab in
front (its window with it, if it was the last tab there) and shows that
tab in the side panel again, with the keyboard. The file tree and a
plugin's tab stay in the side panel.

### The reference slot

The reference slot is a split along the right of the first window (beside
the terminals' split, not over it) that keeps what is pinned there in view
while you work and move about elsewhere. "Pin to the reference slot"
(`\ wp`) pins the tab in front: a file shows there too (the same text, as
in one file in two splits), and a preview, a picture, a PDF or a tool tab
moves there. With the side panel holding the keyboard it pins the panel's
tab as a tool tab instead, so the debugger's variables or Git's changes
can stay on screen beside the code. The slot makes itself the first time
something is pinned, and holds up to eight (one more lets the first go).

- "Show the next reference" (`\ wN`) and "Show the reference before"
  (`\ wB`) cycle through what is pinned, the keyboard staying where it is.
- "Go to the reference slot (or back)" (`\ wg`) moves the keyboard there
  and back. A file opened or gone to while the keyboard is in the slot
  opens in the split it came from, so what is pinned stays put.
- "Unpin the reference" (`\ wu`) lets go of the one on show, and "Close
  the reference slot" (`\ wX`) of them all (a file with unsaved changes
  shown nowhere else asks first). The slot goes with its last tab.

The session keeps the slot, and so does a perspective ("Save perspective
as…"): its files by their paths, its tool tabs by their names, and the one
on show. A preview or a terminal pinned there is not brought back.

### One file in two splits

A file can show in several splits at once,
the same text in each: what is typed in one shows in the others, and each
split keeps its own cursor, selection and scroll in it (a change above
another split's cursor moves that cursor along with its line). Choosing a
file that another split shows (Go to file, Cmd+\, the tree, a drop) shows
it in the split with the keyboard too; closing one of its tabs asks
nothing while another split still shows it. A terminal, a profile, a
preview, a picture or a PDF has one view: choosing it goes to its tab.

### Workspaces and perspectives

A **perspective** is a layout by name: the splits, the files in each, the
side panel (open, its tab, its width), the reference slot and whether the
dock is open. "Save
perspective as…" (`\ wS`) keeps the arrangement as it is under a name,
"Switch perspective…" (`\ wr`) puts one back (its files open in its
splits, and the files open now that it does not have stay open, in the
split with the keyboard), and "Delete perspective…" (`\ wD`) drops one.

Perspectives belong to a **workspace**: the folders worked in (the root
folder and those added beside it), settings of its own, and the
perspective last put in place. Until you name one, each root folder has a
workspace of its own. "Save workspace as…" (`\ wWs`) names the one in use, with its
folders, its settings and copies of its perspectives; opening the root
folder again works in it as that workspace. "Open workspace…" (`\ wWo`) opens a
named workspace's root folder, adds its other folders beside it and puts
its last perspective back; "Delete workspace…" (`\ wWd`) deletes one (its settings
and perspectives, never its folders).

Another workspace's or perspective's name is asked about first, and what it
was comes back with one undo ([a name that is taken](#a-name-that-is-taken)).

"Set a setting for this workspace…" (`\ wWe`) picks a setting and takes its value
as Lua writes it (`true`, `3`, `"Menlo"`); "Remove a setting of this
workspace…" (`\ wWx`) takes one away. A workspace's settings are over overrides.conf's
and under the project's own files ([the layers](plugins.md#the-layers)),
and the settings screen says `workspace NAME` beside them.

Workspaces and perspectives are kept in blit's state folder
(`workspaces` in `~/.local/state/blit`, `~/Library/Application
Support/blit` on a Mac, or `$BLIT_STATE_DIR`), never in the
project. The layouts kept by name before there were workspaces become the
perspectives of the folder's own workspace the first time it is used.
`blit.workspace` and `blit.perspective` do all of this from Lua, and
`blit.layout.save(name)` and the rest still work.

### A split's own text size

Cmd+Option+= and Cmd+Option+- (Ctrl+Alt+=
and Ctrl+Alt+- on Linux; `\ u>` and `\ u<`) make the text of the split
with the keyboard a point larger or smaller than the rest, and
Cmd+Option+0 (`\ u=`) gives it the window's size again: a file read from
across the room in one split while another stays small, a terminal along
the bottom larger for a demonstration. Everything in that split's text
goes with it: its line numbers, the notes after its lines, its sticky
lines, its cursor and the clicks in it; its tab bar keeps the window's
size, and so do the side panel and the status bar. The terminals' split
is zoomed the same way when it has the keyboard, and its programs are
told the rows and columns that now fit. Cmd+= and Cmd+- still change the
window's size, and a zoomed split stays as many points from it. Each
split's size is kept in the folder's session and comes back with it.
`blit.pane.zoom(n)` sets it from Lua (`n` points more, or fewer below 0;
0: the window's size), and `blit.pane.get()` says what it is.

Each size in use is a font of its own, drawn into a part of the one glyph
atlas the GPU has (a page below the window's glyphs); a size no split has any more is kept half a
minute, for a split zoomed back to it, then let go. A zoomed split's
colour emoji are drawn from an outline font when one has them (the colour
pictures are the window's size's alone). Up to four sizes fit beside the
window's at usual sizes; past that blit says so and the split keeps the
size it had. A zoomed split in a window on a display of another scale (a
Retina laptop's beside a monitor) is drawn at that display's scale, and
drawn again at the new one when its window or its tab moves to another.

When a debug session starts, blit switches to the workspace's perspective
called `debug` if there is one, else opens the side panel on its Debug
tab; when the session ends it puts back the layout from before (the log
points' tab and plot and the page of the lock order, if they are on show,
stay). Save a
perspective as `debug` to choose what debugging looks like; `blit.opt.layout.debug =
false` leaves the layout alone.

## Scrolling

A wheel notch moves three lines (`blit.opt.scroll.lines`) and eases into place. A
touchpad moves the text exactly with the fingers; on macOS a flick then
glides on and slows to a stop, as it does in other applications
(`momentum = false` turns that off, at the next start). The view stops at
the text's edges.

Sideways, the view goes as far as the widest line in the file and no
further. With no line wider than the window it does not move sideways at
all.

When the cursor goes out of view the view follows it only as far as it
must, keeping `blit.opt.editor.scrolloff` lines (0, Vim's `:set so=3`)
above and below it. A jump out of view (a search's match, a definition, a
reference, Ctrl-O, Vim's `G`, `%` or a mark) puts its line a third of the
way down instead, so that what follows it is in view (and never past the
text's end: after `G` the last line is at the bottom).

### Soft wrap

A line longer than the view can go on in the rows under it instead: it
breaks after the last space that fits (a space past the edge hangs there;
a word longer than the width breaks where the width ends; a wide
character is kept whole, on the next row). Markdown files wrap as they
open (`blit.opt.editor.soft_wrap_languages = {"markdown"}`, a list of
languages as the status bar names them, `text` for plain text);
`blit.opt.editor.soft_wrap = true` wraps every file, and **Option+Z**
("Soft wrap (on or off)", Alt+Z on Linux) turns it on or off for the file in
front, whatever the settings say. A file larger than 16 MB does not wrap,
and a large one or one with a very long line does not until asked ([Large
files](#large-files-invisible-characters-and-mixed-line-ends)).
While a file wraps, nothing scrolls sideways.

A wrapped line's rows are moved through as rows: the arrows up and down,
and Vim's `gj` and `gk`, go to the row above or below, keeping the column
along the row (and stopping at its end, not going on into the next part
of the line). Vim's `j` and `k` go by lines, over a wrapped line's other
rows, and so do the counts the relative numbers show. A line's number is
on its first row only. A click lands where it is along its row; a
selection, the underlines and the notes after a line follow the line from
row to row. Folded lines take no rows, wrapped or not. Inlay hints take
room in the rows as the text does, each on the row of the character it
comes before; on the cursor's line, where they are not drawn, they keep
that room, so that the line's rows stay as they are as the cursor comes
and goes.

Each split keeps its own wrap, for its own width (the same file in two
splits of other widths wraps in each as fits), made again line by line
as the text changes.

### The minimap

Down the right of a split wide enough for it (80 columns of text besides),
the file small: each line a couple of pixels high, each character a pixel
in its syntax colour (the text's colour where the colours are not in
yet: they are worked out for what has been on show). It goes over the
ends of long lines (a diff's two columns and a merge's three are laid out
left of it) and over the scroll bar, whose place the view's box on it
takes: a lighter box shows the lines on show. A click there brings
that place into the middle of the view; dragging scrolls with the mouse.
A file that fits is all there from its top; a longer one moves down the
column as the view moves down the file.

While the outline is filtered ([by kind and
visibility](code.md#going-to-definitions-and-references)), the minimap shows
the same filter: the lines of the symbols it keeps are as they were, and the
rest are faint. A line belongs to the innermost symbol it is in, so with
types alone a method's lines are faint and its class's own are not.

It is drawn in tiles of 1024 lines, each a picture on the GPU, made again
from where the text changed (or all of them, when the colours do) once
typing pauses; a tile made again the same is not sent again, and tiles
far from the view are let go of. `blit.opt.editor.minimap = false` turns
it off.

## Looks

![choosing a theme: each one put on as the list comes to it](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/theme.webp)

![the side panel's file tree beside the code and a Markdown preview](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/hero.png)

Every box is laid out by the same rules (`src/editor/look.hpp`): text starts 11
points from the edge of its box or of the window, in every box and bar; a
lit row's rounded bar reaches to 4 points from its box's edge, and a
floating box is rounded by that bar's radius and those 4 points, so the two
curves share a centre. The accent colour means "you are here, or yours":
the caret, matched letters, the item in front, the active tab of a panel,
the one button that does it. Headings are muted and bold, secondary text
muted (on the chosen row of a list, a colour between the muted one and the
text's, as far toward the text's as it takes to read there), and keys are
written as macOS writes them (⇧⌘P) where the font, or a
fallback, has the symbols; a box's hints are a line of keys and what they
do. Nothing is cut off without an ellipsis, and the chrome has no italics.

The status bar starts with the mode, while Vim's modes are on: NORMAL on a
quiet tone, INSERT, VISUAL and REPLACE on the accent. The line above it, the
command line, takes the bar's colour while it shows something.

Everything that floats (completion lists, hover text, the side panel's
menu, the name of a tab being dragged) has round corners and casts a soft
shadow, darker on a dark theme than on a light one so that it shows. The
row lit in a list is a rounded bar; so is the tab in front, in the colour
of the text under it, and so are the tab, the row of the side panel and the
panel's own tab that the mouse is over, in a fainter tone. A tab shows its
cross only when it is in front or under the mouse.

In the text, what is selected has round corners: outward ones at its ends,
and inward ones where a longer line meets a shorter. That goes for Visual
Block mode's rectangle and for the matches of a search. The cursor's
corners are a little round too, and the scroll thumb is a bar with round
ends.

Shadows also say that something has slid under something: the tab bar
casts one on the text once the view is scrolled down, and the line numbers
cast one once it is scrolled sideways. The side panel casts one on what is
beside it.

And things move. A popup fades in and rises a few pixels as it does. The
cursor glides from one place to the next instead of jumping (it still jumps
when it comes to another file, or would have further to go than the view is
wide or high). The scroll thumb shows while the view moves or the mouse is
by it, and fades away when left alone. The place where a dragged tab would
land is a rounded box with a rim. The line a jump lands on is lit in the
accent for a little over half a second, fading: a definition, a place in the jump list, a
mark, a search result, a reference or a problem from a list, a file opened
at a line, and Vim's long motions (`G`, `n`, `%`) where they land out of
view. Moving about with `j`, `k`, a page or the arrows lights nothing, and
with animations off or motion reduced there is none.

```lua
blit.opt.look.rounding = 6          -- corner radius in points that all of it is sized from; 0 = square corners
blit.opt.look.shadows = true
blit.opt.look.animations = true     -- popups fade in, the scroll thumb fades away
blit.opt.look.cursor_glide_ms = 60  -- how long the cursor takes from one place to the next; 0 = it jumps
blit.opt.look.jump_pulse = true     -- the line a jump lands on is lit for a moment
blit.opt.look.dim_inactive = 0      -- how far a split without the keyboard is dimmed (0 to 0.6)
```

With `rounding = 0`, `shadows = false`, `animations = false` and
`cursor_glide_ms = 0` blit draws as it did before any of this, and as fast.

### High contrast, colour and motion

Two themes are made for contrast: **high-contrast-dark** (white and bright
colours on black) and **high-contrast-light** (black and deep colours on
white), each with the text's colours at 7:1 against the background or more
(`blit.opt.theme = "high-contrast-dark"`, or Choose a theme…).

`blit.opt.look.colour_blind = true` changes, in any theme, the colours
that would otherwise be told apart only as green and red: added lines,
git's marks in the gutter and the tree, and problems are drawn in Okabe
and Ito's palette (blue for added, orange for removed and errors, yellow
for warnings, reddish purple for changed), which the common kinds of
colour blindness keep apart.

Things that move (popups fading in, the cursor's glide, eased scrolling,
the scroll thumb fading) stop when the desktop asks for less motion:
GNOME's "Reduce animation" (`enable-animations`), KDE's animation speed
set to instant, or macOS's Reduce motion. `blit.opt.look.reduce_motion =
"on"` stops them whatever the desktop says, `"off"` keeps them, and
`BLIT_REDUCE_MOTION=1` does the same as `"on"` for one run.

The quieter words of the interface (hints, what is off, a path) are drawn
at 4.5:1 against the bars and panels or more, and its rules and resting
icons at 3:1, in every theme: a theme's colour that reads less well is
moved toward its text's colour until it does.

#### The interface's size

`blit.opt.look.ui_scale` (0.75 to 2.5; 1 the
usual) makes the bars, panels, menus and messages bigger or smaller, the
text as it is (its own size is Cmd+= and Cmd+-). The rows of lists and
menus are as high as the text's, so their words grow only as far as they
fit in one. **Make the interface
bigger**, **Make the interface smaller** and **Reset the interface size**
(`\ u L`, `\ u S`, `\ u R`) change it for the run.

#### Screen readers

On Linux, blit tells a screen reader (Orca, through
AT-SPI) what has the keyboard: the text of the file in front (its first
megabyte), its caret and selection, with what is typed and taken out as it
changes; the box that finds things, what is typed in it and the row
chosen (read out as it moves); the side panel's tab and row; and every
message, read out as it comes (an error's at once). It starts when the
desktop's screen reader is on (`BLIT_A11Y=1` starts it anyway, `0` never),
and costs nothing otherwise. Where things are on the screen is not told
yet, nor a terminal's text, the panels' rows other than the Files tab's,
or the menus. On a Mac, VoiceOver is told the same (the thing with the
keyboard, as one text element in the window, and the messages as
announcements) when it is on at blit's start.

## Terminal

**Ctrl+\`** opens a terminal in a split along the bottom (the one the
[Build tab](build-and-test.md#building)'s output uses), in the folder being worked in, with
the keyboard; its first line says "Ctrl+\` back to the file". Pressed there
again, it gives the keyboard back to the text and the split goes out of the
way, its programs still running; the next press brings it back as it was,
the same terminal in it. With the split on show and the keyboard in the
text, Ctrl+\` gives the terminal the keyboard. **Ctrl+Shift+\`** opens
another terminal there. Each is a tab like a file's: reorder it, close it,
or drag it into a split of its own. Tokens and URLs' passwords in what its
programs write are drawn masked, as in files
([Secrets hidden on screen](#secrets-hidden-on-screen)).

- Closing a terminal whose program is still running asks first ("'npm run
  dev' is still running in this terminal. Close it?"). A shell at its prompt
  is closed without asking. What a shell on another machine runs cannot be
  seen from here, so only a build's command counts there. Quitting blit ends
  nothing on this machine ([terminals that keep running](#terminals-that-keep-running));
  it asks about those that would end with it ("2 programs are still running
  in terminals."), counting the hidden ones.
- The shell is your login shell. When the folder is on another machine
  (`ssh://host/...`), the terminal runs there, through blit's agent, on
  the same connection as the files; it connects by itself if it has to.
  "New terminal on this machine" opens one here instead, in the folder on
  this machine opened last (or the home folder).
- Programs see an xterm (`TERM=xterm-256color`, 24-bit colour): full-screen
  programs (vim, htop, less) work, and the tab's size follows the split.
  `LANG` is set to UTF-8 when nothing sets it.
- Keys go to the program, Vim's keys included. The editor keeps its Cmd
  shortcuts (switching tabs, closing one), except: **Cmd+C** copies what is
  selected, **Cmd+V** pastes, **Cmd+K** clears the history. (On Linux:
  Ctrl+Shift+C and Ctrl+Shift+V.)
- A program that asks for every key gets it: the
  [kitty keyboard protocol](https://sw.kovidgoyal.net/kitty/keyboard-protocol/),
  all its levels (keys told apart, held and let go of, what each is with
  Shift and on a US keyboard, those that type, their text, serials), and
  xterm's `modifyOtherKeys`. Neovim, fish 4 and Helix ask by themselves, over
  ssh too, and then tell Ctrl+I from Tab and Shift+Enter from Enter. They
  also get the editor's own chords (Ctrl+Shift with a key; on a Mac, Cmd)
  that no command has. Ctrl+Tab stays the editor's. When a program
  crashes, the old keys are back at the next prompt; over ssh to a shell that
  marks nothing (see [Prompts, links and
  notifications](#prompts-links-and-notifications)), type `reset`.
- **Cmd+F** (or Find in this file from the command search; on Linux Ctrl+F
  is the program's) finds in the lines the terminal keeps, its history and
  its screen, with the box that [finds in a file](code.md#finding-files-and-text),
  its keys and its rules for case (with Vim's modes on too): the match
  nearest the bottom of the view is chosen first, the field says which of
  how many it is, Enter or Down chooses the next and Shift+Enter or Up the
  one before. Each match is lit, the one chosen as what is selected, and the
  view goes back through the history to show it. A line the tab's width
  wrapped is found whole. What is typed in the box is the box's, never the
  program's; Esc shuts it, and the view is the screen again. The lines are
  looked at as they are when a key is typed in the box: what the program
  writes meanwhile is found at the next key.
- **Open the terminal's lines as text** (in the command search) opens what
  the terminal in front (else one on show) keeps, as it is then, in a tab
  of its own named after it ("Terminal (lines)"): a tab for reading, where
  Vim's keys move, search (`/`) and yank (`y`) as in a file, and changes
  are refused as in any tab for reading. It does not follow what the
  terminal writes after.
- Drag to select; double-click a word, triple-click a line; middle or
  right click pastes the clipboard. (On Linux what is selected is the PRIMARY
  selection, and a middle click pastes that instead:
  [The clipboard](#the-clipboard).)
- A program that asks for the mouse (htop, less with `--mouse`, vim with
  `mouse=a`, tmux) gets it: clicks, drags and the wheel, as xterm sends
  them (modes 1000, 1002 and 1003, told in SGR's form when it asks, 1006).
  With **Shift** held, the mouse is the terminal's own again: dragging
  selects.
- The wheel and **Shift+PageUp/PageDown** scroll back through the last
  10,000 lines (`blit.opt.terminal.scrollback`, for each new terminal; a line of
  200 columns takes about 3 KB). In a full-screen program the wheel is its
  arrow keys. A change of width wraps the lines again once the size has
  settled (a split being dragged), not at each step.
- Pictures: sixel (`img2sixel`, `chafa -f sixel`) and the kitty graphics
  protocol (`kitten icat`, `chafa -f kitty`, `timg -pk`): RGB, RGBA or PNG,
  compressed or not, sent within the escape codes (not as files). Each is
  drawn where the cursor was, a pixel to a pixel of the screen (or filling
  the cells it asks for), and goes up with the text into the history and
  off its top with its line; clearing the screen takes those on it away. A
  program can ask the size of a cell in pixels (`CSI 16 t`), and is told it
  with the tab's size.
- A line keeps being one line when the tab's width changes: what was
  wrapped is wrapped again at the new width (in the history too), and a
  narrower tab wraps long lines rather than cutting them. The row at the top
  of the tab stays there, unless the cursor's line would go below the tab.
- The tab is named after the program's title (or the shell's folder), and
  closes when the shell exits; if it exits with an error, the tab stays
  and says so.
- A file's `name:line` a program prints is opened with Cmd+click (see
  Building). One built elsewhere (in a container, on a build machine,
  `/build/src/main.cpp:12`) that is not there is opened by its place in
  the project: `paths.map` in Settings says which folder stands for which
  (`blit.opt.paths.map["/build/src"] = "src"`, a folder of the project or a
  whole path), and with `blit.opt.paths.auto` (on by default) a path that is not
  mapped is looked for in the project by its last folders
  (`src/main.cpp`), and the folder it was found in is mapped from then on.
  The same mapping serves `gf` and the [debugger](debug-and-profile.md#debugging).

### The shell's environment

A terminal's shell starts with what your login shell sets, then, each
over those before:

- the [project's environment](code.md#language-servers) (`.blit/env`, direnv's
  `.envrc`, mise's), `blit.opt.terminal.env_project`;
- the active CMake configuration's preset's `environment` (with its
  `inherits`, `$env{}`, `$penv{}` and `${sourceDir}`),
  `blit.opt.terminal.env_preset`;
- the project folder's `.env` (`NAME=value` lines, `export` before them,
  `#` comments, values in `'...'` as they are and in `"..."` with `\n`
  and `$NAME`), `blit.opt.terminal.env_file`;
- the [run configuration](build-and-test.md#run-configurations) the Run button runs: its
  `env`, with its `envFile`, `blit.opt.terminal.env_run`.

Each is on, and `= false` in Settings leaves it out. The last three, as
`.blit/env`, come from the folder's own files, so they wait until the folder
is [trusted](plugins.md#trusting-a-folder): the first terminal opened before
that says which it has not. Tasks and runs started
in a terminal have the project's environment and their own, as before.

### Copy mode

**Ctrl+\ Ctrl+N** (as in Neovim's terminal), or "Copy mode in the
terminal" in the command search (`\tc`), stops the terminal's view where
it is and puts a cursor on its lines, history and screen, which Vim's
keys move; what the program writes meanwhile comes in below, the view
staying put. The bottom row says `COPY` and where the cursor is (line of
lines).

- `h` `j` `k` `l`, `w` `b` `e` `W` `B` `E` `ge`, `0` `^` `$`, `gg` `G`,
  `H` `M` `L`, Ctrl+U/D/B/F/Y/E, with counts; the arrows, PageUp/PageDown,
  Home and End.
- `v` and `V` select (by characters, by lines; `o` goes to the other
  end), `y` copies the selection, `yy` or `Y` copies lines (`3yy`); the
  clipboard has it, and copy mode stays.
- `gf` (or `gF`) and `gx` open what is under the cursor, as Cmd+click there
  does: a `path:line` a compiler printed at that line, a link a program
  wrote, a web address.
- `/` and `?` search down and up (with smartcase), `n` and `N` again.
- `q`, Esc, Ctrl+C, `i` or `a` go back to the program, the view to the
  screen. Ctrl+\ typed twice sends one Ctrl+\; Ctrl+\ then another key
  sends both.

### Typing over a slow connection

In a terminal on another machine, once an echo has been seen to take 30
ms or more, what you type shows at once, underlined, where its echo will
be, and loses the underline as the echo comes (as Mosh does). A guess the
echo contradicts, or one with no echo in time (a password's prompt),
stops the guessing until Return; Backspace takes back the last guess, and
any other key leaves the screen to the program. Nothing is guessed in a
full-screen program. `blit.opt.terminal.predict = "on"` guesses from the first
key, `"off"` never.

### Pasting, sending and broadcasting

- Pasting several lines into a shell that does not ask for pastes
  bracketed (where each line would run as it comes) asks first, "Paste the
  N lines", "Paste them as one line" (the line breaks as spaces) or
  "Cancel". `blit.opt.terminal.paste_confirm = false` pastes them as they are.
- A file or folder dropped on a terminal types its path at the prompt,
  quoted for the shell where it has to be, with a space after it (in the
  Python console, a string of Python's). On a board's port or a terminal
  whose program has ended, it is opened, as anywhere else in the window.
- A program in a terminal may set the clipboard (OSC 52, as tmux and Vim
  over ssh do; it may never read it). blit says so each time it does;
  `blit.opt.terminal.osc52 = "ask"` asks first (a message with Allow), `"off"`
  never lets it.
- What is pasted loses its escape and control characters (tabs and line
  breaks stay). So text copied from a web page, or put on the clipboard by
  a program, cannot end a bracketed paste early and run a command.
- **Send the lines to the terminal** (`\tr`) sends the lines selected in
  the file (in Vim, Visual mode's), else the cursor's line (and the cursor
  to the next), to the terminal that had the keyboard last, and runs them;
  a terminal opens in the split along the bottom if none is open. The
  keyboard stays in the file.
- **Broadcast typing to this terminal** (`\tb`) marks the terminal in
  front: what is typed (and pasted) in one marked terminal goes to every
  marked one, a key as each one's program asked for keys, each with ` BROADCAST ` in its top right corner. The same
  again unmarks it. **Broadcast typing to every terminal** (`\tB`) marks
  every shell open, and **Stop broadcasting typing** (`\tx`) unmarks them
  all.
- The terminals open when blit quits come back with the folder's session,
  as shells in the folders they were in (a folder gone: the project's), in
  the split along the bottom, each with the name you gave it.
- A terminal's tab shows what its program calls itself (its title).
  **Rename the terminal…** (`\tN`, and in the tab's right-click menu) gives
  it a name of your own, which stays whatever its program says. An empty name
  shows the program's again.

### Prompts, links and notifications

blit loads a small file into zsh, bash and fish as it starts them (not on
another machine's agent alone: it writes the same files under
`~/.cache/blit/shell` there), so that the shell marks each prompt, what is
typed after it, what the command printed and how it ended (OSC 133). Your
own files are read as they always are, and are never changed: zsh is
started with a `ZDOTDIR` of blit's whose `.zshenv` puts yours back and reads
your `.zshenv`, `.zshrc` and the rest; bash with blit's file as its
`--init-file`, which reads `/etc/profile` and your `.bash_profile` (or
`.bash_login`, or `.profile`) as a login shell would; fish through a
`vendor_conf.d` on `XDG_DATA_DIRS` (fish 4 marks its prompts itself).
`blit.opt.terminal.shell_integration = false` starts the shell as it was. A shell
that marks its prompts itself (a prompt theme, iTerm2's or WezTerm's
integration, tmux passing them on) works the same. With no marks, nothing
is guessed.

- Each command has a mark in the left margin at its prompt, coloured by how
  it ended (green, red for a failure, grey while it runs), and the scroll
  bar marks the commands in the history, red for those that failed.
- **Go to the previous prompt** and **Go to the next prompt** (Cmd+Up and
  Cmd+Down; Ctrl+Shift+Up and Down on Linux) bring each prompt to the top
  of the view, the history included; past the last, the view is the screen
  again.
- **Select the command's output** (Cmd+Shift+A) selects what the command
  gone to last printed, else the last command that printed, ready for Cmd+C.
- How long each command took is at the right of its prompt, once it has
  ended (as its marks came: over a slow connection, the connection's delays
  are in it). `blit.opt.terminal.command_times = false` leaves it out.
  [Commands as blocks](#commands-as-blocks) folds, filters, pins and
  compares what they printed.
- A link a program writes (OSC 8: `ls --hyperlink`, `gcc`'s diagnostics,
  `delta`) opens with Cmd+click: a `file://` link in the editor (on the
  terminal's machine), a web page's (`http`, `https`) or a `mailto:` in
  the browser or mail; any other kind (`smb:`, an app's own scheme) asks
  first, showing the whole address, as its text may hide it. So does a web
  address printed as plain text (`http://127.0.0.1:8000/`); on another
  machine, a local one (`localhost`, `127.0.0.1`, `0.0.0.0`) is reached
  from here first and opened at the port here that reaches it.
- A program can set the clipboard (OSC 52, as tmux, vim and ssh sessions
  do): what it sets is pasted next. It cannot read it, and what it sets is
  at most 1 MB.
- A program's notification (OSC 9, OSC 777 `notify`) is the system's while
  blit is behind another window, else said on the bottom line.
  `blit.opt.terminal.notify = false` keeps them all on the bottom line.
- A terminal you are not looking at (behind another tab, in the hidden
  split, or blit behind another window) says when a command that ran 10
  seconds or more ends ("Terminal: make failed (exit 2) after 1 min 5 s"),
  and when its bell rings, once until you look at it again. "Show it" there,
  or a click on the system's notification, goes to that terminal.
  `blit.opt.terminal.notify_after` is the seconds (0: never), and
  `blit.opt.terminal.bell = false` leaves the bell silent. The end of a
  command is known where the shell marks its prompts, as above.
  [Presentation mode](#distraction-free-and-presentation-modes) holds them.
- A theme's `ansi` (16 colours, black to white and then the bright ones)
  is what programs' colours are drawn with; without it, blit's own.

### Commands as blocks

With the shell's marks (above), what each command printed is a block of its
own. These are in the command search and the command menu (`\t`), and work
in zsh, bash and fish, here and in a terminal on another machine. The
command they are about is the one gone to last (Cmd+Up; Ctrl+Shift+Up on
Linux), else the last one that printed; in copy mode, the one the cursor is
in.

- **Fold the command's output (or show it again)** (`\tz`) puts its lines
  away, leaving its prompt with `▸ 1,234 lines` at its right. A click on
  that shows them again, and a click on a command's time folds its output.
  **Fold the terminal's long outputs** (`\tZ`) folds every output longer
  than the terminal is high, and **Show the terminal's folded outputs**
  (`\tu`) shows them all. `blit.opt.terminal.fold_over = 200` folds an
  output of more than 200 lines by itself as its command ends (not one that
  failed), and is then what `\tZ` goes by.
- **Filter the command's output…** (`\t/`) asks for a text, and shows only
  the lines with it, in either case, with `▸ 4 of 1,234 lines with error` at
  the prompt's right. Anything of the [filter language](files.md#filters)
  does (`error and not size=0`), and so does a regular expression between
  slashes (`/(error|warning):/`). It goes on filtering while the command
  runs. Nothing typed, or a click there, shows every line again.
- A fold or a filter changes only what is on show. What is selected and
  copied across it has every line (so has Select the command's output), and
  so has the terminal opened as text. Finding (Cmd+F, copy mode's `/`)
  looks in the lines put away too, and opens the fold a match is in. In
  copy mode `j` and `k` step over a fold, `za` folds or opens the output
  the cursor is in (`zc`, `zo`), `zM` folds every output and `zR` opens
  them.
- **Pin the command's output** (`\ti`) keeps what it printed in a tab of
  text beside the terminal, "Pinned: make", which stays as it is whatever
  the terminal goes on to do; closing the tab unpins it. Run the command
  again, and **Compare the command's output with the pinned one** (`\t=`)
  shows what changed, as a diff, in a tab that later comparisons use again.
  It compares the last run of the same command line with its pin (the pin
  in front, if one is), or the command gone to, if that is another. Outputs
  that are the same are said to be.

An output longer than the terminal keeps
(`blit.opt.terminal.scrollback`) is folded, pinned and compared from the
oldest line kept, and pinning says so.

### Terminals that keep running

A shell, a build or any other command in a terminal on this machine goes on
when blit quits, crashes or is updated. Open its folder again and its tab is
back: the same shell, with its history, its variables and what it was
running, and everything it wrote while blit was gone. A build that ended
meanwhile shows how it went, and its problems are in the Problems tab.

- **Show the kept terminals** (`\ t a`) lists every one there is, with its
  folder, how long it has run, and whether it is open in this window, in
  another blit, or nowhere. Enter opens one here, or goes to its tab; Delete
  ends it (asked first if something runs in it); r looks again. When blit
  starts, it says so if a program is still running that no folder will bring
  back (one started with no folder open).
- One left with no window ends by itself after a day at its prompt, or a day
  after its command ended. `blit.opt.terminal.keep_idle = 8` makes that 8
  hours, and `0` never. A program still running is never ended for its age.
- Closing a terminal's tab ends what is in it, as before.
- What each wrote last, up to 4 MB, is kept in memory and comes back with
  it. Nothing of it is written to a file.
- `blit.opt.terminal.keep = false` has terminals end with blit.

Each kept terminal has a small process of its own (`blit --keep-terminal`),
which has the terminal and holds what is written to it until a blit joins.
Not kept: the Python console, a debugged program's terminal, a serial
port's, and the later steps of a task (a build then a flash: the step that
runs goes on, the next one is blit's to start). Nor are folds and pins; the
times commands took are. Everything ends when the machine restarts, and
where the system ends an account's processes as it logs out (systemd's
`KillUserProcesses=yes`). A shell on another machine is kept by [blit's agent](remote.md) there.

### Following a file

**Follow the file as it grows** (in the command search) opens a tab beside
the one in front that shows the file in front (or a log you name) as
`tail -F` does: its last 64 KB first, from the start of a line, then each
line as it is written, through a file being replaced or truncated. It is a
tab for reading (the history's keys, Cmd+F, Cmd+K to clear it; nothing
typed goes anywhere), and the problems in its lines are in the Problems tab
under its name, as a build's are. A file on another machine is followed
there, through blit's agent; when the connection drops, the tab says so and
goes on from the byte it had got to once the connection is back.

### What the terminal does not do

- It draws no ligatures.
- A screen with more than 32 text colours or 6 background colours at once
  draws the rest in the nearest of those (5 while a search's matches are
  lit).
- Its search (Cmd+F) looks at the lines as they were at the last key
  typed in the box, and has no key to go on with once the box is shut.
- Its lines as text are a copy taken once, with no keys of their own
  (keys pressed in a terminal are the program's).

