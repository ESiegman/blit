# Commands and keys

Everything blit does is a command with a key. The command menu (`\` in Normal mode, or Cmd+; in any mode; Ctrl+; on Linux) shows them grouped by what they are for, and the command search (Cmd+Shift+P) finds any by its name. This page lists the everyday keys, links to the pages with each tool's own, and lists blit's command-line options. At its end is [every command](#every-command), with its keys and what it does.

## Keys

Everything blit does can be done from the keyboard. **Cmd+Shift+P**
(Ctrl+Shift+P on Linux) searches every command by its name or its keys,
shows the keys of each, and runs the one chosen; typing `cmd+b` finds what
Cmd+B does, and Option+K (Alt+K on Linux), then any keys, looks those keys
up. The scripts' commands are there too.

![the command search, every command with its keys](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/commands.png)

### The likeliest first

With nothing typed, the command search lists first what you are likeliest to
want: what the project or the tab in front is opened for (flashing, with a
board's project open), the last few commands you picked, those you use most,
then the rest of what goes with what is open. A command that has nothing to
do with the project goes above flashing once you use it a lot. With
something typed, the best match comes first, and this decides between equal
ones.

The [fixes menu](code.md#language-servers) puts a problem's fixes first,
the language server's own choice before the others. A right-click menu starts
with what goes with the cursor's place: Cut and Copy with text selected, the
fixes on a line with a problem, the Git items on a changed line, "Run to the
cursor" while debugging. Its groups stay together. In both, an item moves up
once you have picked it three times; one that can lose something (Move to Trash,
Git: Revert…) never does.

Each row says why it is there: at the foot of the command search and of the
fixes menu for the row chosen, and in a right-click menu after `?` (again:
back to the keys).

The order is plain sums of what is open and of counts kept on this machine
([Again, and why](#again-and-why)), so the same state always gives the same
order. For an order that never changes:

```lua
blit.opt.editor.likeliest_first = false
```

### Modes, or none

blit is a modal editor: it starts in Normal mode, where keys are commands,
and `i` is what makes typing type. The modes and keys are Neovim's defaults;
[Modal editing](editing.md#modal-editing) says what is there. `blit.opt.editor.modal = false`
in init.lua makes it an editor without modes, where the table below is
all there is to know. With modes on, the table is still true of Insert mode,
and everything in it that has Cmd in it works in every mode. Without a Cmd
key (Linux), Vim's own Ctrl keys come first in its modes, and the editor's
commands they would take are on Ctrl+Shift or Alt there: see [Keys without
Cmd](#keys-without-cmd). The Linux column is without modes.

| | macOS | Linux |
|---|---|---|
| Move | arrows, Home/End, Page Up/Down | same |
| By word | Option+Left/Right | Ctrl+Left/Right |
| Line start/end | Cmd+Left/Right | Home/End |
| Document start/end | Cmd+Up/Down | Ctrl+Home/End |
| Select | Shift with any movement, drag, double-click (word), triple-click (line) | same |
| Delete word | Option+Backspace/Delete | Ctrl+Backspace/Delete |
| Delete to line start | Cmd+Backspace | |
| Copy / cut / paste (with nothing selected, copy and cut take the cursor's line, which is pasted as a line above the cursor's) | Cmd+C / X / V | Ctrl+C / X / V (or Ctrl+Shift+C / X / V) |
| The last paste changed for the copy before it / after it | Option+Y / Option+Shift+Y (`[y` `]y`) | Alt+Y / Alt+Shift+Y (`[y` `]y`) |
| Undo / redo | Cmd+Z / Shift+Cmd+Z | Ctrl+Z / Ctrl+Y or Ctrl+Shift+Z |
| Select all | Cmd+A | Ctrl+A (or Ctrl+Shift+A) |
| Expand the selection to what the syntax tree has around it / shrink it back | Ctrl+Shift+Cmd+Right / Left | Alt+Shift+= / - |
| Fold / unfold the block at the cursor | Cmd+Option+[ / ] | Ctrl+Alt+[ / ] |
| Fold or unfold every `#ifdef` branch / comment / function body | the command search, or `\ E I` / `\ E C` / `\ E B` | same |
| Swap the argument, item or statement with the next / the one before; split a list or join it ([Structure edits](editing.md#structure-edits)) | `g)` / `g(`; `g\|` in Vim's Normal mode, or the command search | same |
| Move the line (or the lines chosen) up / down; copy them below / above | Option+Up / Down; Option+Shift+Down / Up | Alt+Up / Down; Alt+Shift+Down / Up |
| Delete the line (or the lines chosen) | the command search, or `\ E D` | same |
| Select the word, then add the next match as a caret / add every match | Cmd+D / Cmd+Shift+L | Ctrl+D or Alt+D (Ctrl+D is Vim's in its modes) / Ctrl+Shift+L |
| Add a caret on the line above / below | Ctrl+Shift+Up / Down | Ctrl+Alt+K / J |
| Add a caret (or take one away) / a column of carets | Option+click / Option+drag | Alt+click / Alt+drag |
| Skip this match for the next / take back the caret added last | Cmd+Option+Shift+D / Cmd+U | Ctrl+Alt+Shift+D / Ctrl+U or Alt+U |
| A caret at the end of each line selected | Option+Shift+I | Alt+Shift+I |
| Save / open (in a new tab) | Cmd+S / Cmd+O | Ctrl+S / Ctrl+O (or Alt+O) |
| Save as… / save all | Cmd+Shift+S / Cmd+Option+S | Ctrl+Shift+S / Ctrl+Alt+S |
| Open a folder | Cmd+Shift+O | Ctrl+Shift+O |
| Command search: every command, by its name or its keys; in it, look up the keys pressed next | Cmd+Shift+P; Option+K | Ctrl+Shift+P; Alt+K |
| Search everywhere: files, the project's symbols, commands and settings | Cmd+K | Ctrl+K or Ctrl+Shift+K (Ctrl+K is Vim's in its modes) |
| Go to file / Search in files (from one to the other, keeping what is typed) | Cmd+P / Cmd+Shift+F | Ctrl+P / Ctrl+Shift+F |
| Mark the row in the find box, to take several ([Taking several](code.md#taking-several)) | Tab; Option+M; Cmd+click | Tab; Alt+M; Ctrl+click |
| Pin the file in front (or unpin it) / go to pinned file 1 to 4 | Option+0 / Option+1 ... Option+4 | Alt+0 / Alt+1 ... Alt+4 |
| Find in this file; the next / previous match | Cmd+F; Cmd+G / Cmd+Shift+G | Ctrl+F (or Alt+F); F3 / Shift+F3 |
| Replace in this file / in files (in Find or Search in files, the field Replace with) | Cmd+Option+F / Cmd+Shift+H | Ctrl+Alt+F / Ctrl+Shift+H |
| In Find, only in what was selected when it opened | Option+L | Alt+L |
| In any of these boxes, an earlier search / a later one | Option+Up / Option+Down | Alt+Up / Alt+Down |
| In Replace in files: replace all, asked first / see each change first, to tick or untick | Cmd+Enter / Option+Enter | Ctrl+Enter / Alt+Enter |
| The next / previous hit of Search in files (or of the references found, after them) | F4 / Shift+F4 | F4 / Shift+F4 |
| The next / previous problem: the open runs' of the Build tab, across runs and files (else the language servers', across files) | F8 / Shift+F8 | F8 / Shift+F8 |
| Go to the definition; peek at it; find references; rename | F12; Option+Shift+F12; Shift+F12; F2 | F12; Alt+Shift+F12; Shift+F12; F2 |
| A file's preview beside it / in place of it ([Markdown preview](files.md#markdown-preview)) | Cmd+Shift+V / Cmd+Option+V | Ctrl+Alt+V / Ctrl+Alt+Shift+V |
| Soft wrap on or off, for the file in front | Option+Z | Alt+Z |
| Go to the implementation / the type definition; the header or source | Cmd+F12 / Cmd+Shift+F12; Option+F12 | Ctrl+F12 / Ctrl+Shift+F12; Alt+F12 |
| The file's outline / a symbol in the project | Cmd+Option+O / Cmd+Option+P | Ctrl+Alt+O / Ctrl+Alt+P |
| Format the file (or the lines selected); fixes and refactorings here | Option+Shift+F; Option+Enter | Alt+Shift+F; Alt+Enter |
| New file / close tab | Cmd+N (or Cmd+T) / Cmd+W | Ctrl+N (or Ctrl+T) / Ctrl+W (or Ctrl+F4) |
| Reopen the closed tab | Cmd+Shift+T | Ctrl+Shift+T |
| Next / previous tab | Ctrl+Tab / Ctrl+Shift+Tab, or Cmd+Shift+] / [ | Ctrl+Tab / Ctrl+Shift+Tab, or Ctrl+PageDown / PageUp |
| Tab 1 to 8, last tab | Cmd+1 ... Cmd+8, Cmd+9 | Ctrl+1 ... Ctrl+8, Ctrl+9 |
| Move the tab left / right | Cmd+Option+Shift+[ / ], or Ctrl+Shift+PageUp / PageDown | Ctrl+Alt+Shift+[ / ], or Ctrl+Shift+PageUp / PageDown |
| Split right / split down (Go to file for what goes in it) | Cmd+\ / Cmd+Shift+\ | Ctrl+\ / Ctrl+Shift+\ |
| Close the split (its tabs join the one beside it) | Cmd+Shift+W | Ctrl+Shift+W |
| Keyboard to the split on that side | Cmd+Option+arrow | Ctrl+Alt+arrow |
| The tab to the split on that side (a new one if there is none; a split's only tab takes its split beside the one next to it) | Cmd+Option+Shift+arrow | Ctrl+Alt+Shift+arrow |
| The split wider / narrower, taller / shorter | Cmd+Ctrl+Right / Left, Down / Up | Ctrl+Alt+Shift+L / H, J / K (Vim's Ctrl-W > <, + - too) |
| Undo / redo the last change to the arrangement of the splits | Cmd+Option+Z / Cmd+Option+Shift+Z | Ctrl+Alt+Z / Ctrl+Alt+Shift+Z (Vim's Ctrl-W u / U too) |
| Maximize the split, and back | Cmd+Option+Enter | Ctrl+Alt+Enter (Ctrl-W m) |
| Lock the split's size, and let go | Cmd+Option+\ | Ctrl+Alt+\ (Ctrl-W a) |
| The terminal along the bottom, with the keyboard; from there, back to the text (it hides, still running) | Ctrl+\` | Ctrl+\` |
| The drawer: the terminal, Problems or Recent runs over the text, the splits staying as they are ([The drawer](editing.md#the-drawer)) | Ctrl+Option+\` | Ctrl+Alt+\` |
| Another terminal there | Ctrl+Shift+\` | Ctrl+Shift+\` |
| The Problems / Git / Profile tab of the side panel (again: the keyboard back to the text) | Cmd+Shift+M / Ctrl+Shift+G / Cmd+Shift+R | Ctrl+Shift+M / G / R |
| The Build tab; run its chosen task (the Run button); stop it | Cmd+Shift+U; Cmd+Shift+B; Cmd+. | Ctrl+Shift+U; Ctrl+Shift+B; Ctrl+. |
| The Tests tab / the Targets tab / the Inspector on or off | Cmd+Shift+J / Cmd+Option+G / Cmd+Option+I | Ctrl+Shift+J / Ctrl+Alt+G / Ctrl+Alt+I |
| Comment or uncomment the lines (the selection's, or the cursor's) | Cmd+/ | Ctrl+/ |
| Go to a line of the file | Ctrl+G | Ctrl+G |
| Shut the messages (bottom right) / press the newest one's button | Esc / Cmd+Shift+Enter | Esc / Ctrl+Shift+Enter |
| blit's manual (in the Markdown preview); every key as it is now: **Show the keys** | F1 | F1 |
| Flash the board (the run configuration's) | Cmd+Ctrl+B | Alt+Shift+B |
| A new project (the start screen's New project tab, in a tab of its own) | Cmd+Option+N | Ctrl+Alt+N |
| Markdown preview, a notebook's view, or an SVG's picture, beside the file | Cmd+Shift+V | Ctrl+Alt+V (Ctrl+Shift+V pastes) |
| Blame column on or off | Cmd+Option+B | Ctrl+Alt+B |
| Back / forward through the places jumps started from (Go to file, Search in files, a problem, a definition or any place a name leads, Vim's G, a search, a mark) | Ctrl+- / Ctrl+Shift+- | Alt+Left / Alt+Right |
| Font size | Cmd+= / Cmd+- / Cmd+0 | Ctrl+= / Ctrl+- / Ctrl+0 |
| The split with the keyboard's own text size (see [Splits](editing.md#splits)) | Cmd+Option+= / Cmd+Option+- / Cmd+Option+0 | Ctrl+Alt+= / Ctrl+Alt+- / Ctrl+Alt+0 |
| The settings | Cmd+, | Ctrl+, |
| Quit | Cmd+Q | Ctrl+Q |

The [side panel](code.md#side-panel):

| | macOS | Linux |
|---|---|---|
| Show or hide it | Cmd+B | Ctrl+B (or Alt+B) |
| Keyboard to the file tree, and back | Cmd+Shift+E (Esc goes back) | Ctrl+Shift+E |
| In the tree | Up/Down, Page Up/Down, Home/End; Right opens a folder, Left closes it; Enter opens; a name's first letters pick it | same |
| New file / new folder | Cmd+N / Cmd+Shift+N | Ctrl+N / Ctrl+Shift+N |
| Rename (the name is selected, not its extension: typing replaces it; an arrow key types onto it; Cmd+A selects it all) | F2 | F2 (Ctrl+A) |
| Duplicate (all those chosen) / copy into a folder | Cmd+D / Option+drag | Ctrl+D / Alt+drag or Ctrl+drag |
| Move to Trash (all those chosen) | Delete or Cmd+Backspace | Delete |
| Choose one more / the rows from the selected one | Cmd+click / Shift+click | Ctrl+click / Shift+click |
| Read the folders again | Cmd+R | Ctrl+R |
| The menu a right click opens (then Up/Down, Enter) | Shift+F10 or the Menu key | same |
| The folder above the working folder | Cmd+Up | Ctrl+Up |
| In Problems: copy the problem picked as `path:line:col: message` | Cmd+C | Ctrl+C |
| Next tab of the panel (while it has the keyboard) | Ctrl+Tab | Ctrl+Tab |

With a [language server](code.md#language-servers) running:

| | macOS | Linux |
|---|---|---|
| Complete here | Ctrl+Space or Option+Esc | Ctrl+Space or Alt+Esc |
| In the list | Up/Down, Page Up/Down; Enter or Tab accepts; a click picks | same |
| Describe what is under the cursor | Cmd+I | Ctrl+I (or Ctrl+Shift+I) |
| Signature of the call being typed | Ctrl+Shift+Space | same |
| Go to definition (Ctrl+- comes back, Alt+Left on Linux) | F12 or Cmd+click | F12 or Ctrl+click |
| Close popups | Esc | Esc |

### Back

Every jump goes into one list, across files, with or without a
language server: Go to file (and its `:120`), Search in files and F4, a
problem (F8, or a row of the Problems tab), a file opened from the side
panel, a definition, and Vim's own long moves (`G`, `gg`, a search, `%`,
a mark). Ctrl+- walks back through it in any mode, and Ctrl+Shift+-
forward again (Alt+Left and Alt+Right on Linux); Vim's Ctrl-O and Ctrl-I
walk the same list. As in Vim, a
line is in it once, and walking back from the end first notes where the
cursor is, for forward to come back to.

In a profile's tab: Up/Down choose a function, Enter opens its source,
Space zooms the flame graph into it (again: back out), Esc zooms out, `/`
finds functions by name, `f` merges every path to the chosen one, `v`
chooses a stretch of the time (Left and Right move its start, `o` its end).
In a trace's, `m` marks a moment and `M` goes back to it. In a
terminal: Cmd+A selects all of it, history included, for Cmd+C (on Linux
Ctrl+Shift+A and Ctrl+Shift+C: Ctrl alone is the program's there).

### Keys without Cmd

Where there is no Cmd key (Linux), Ctrl is the editor's key, as Cmd is on a
Mac, and Ctrl also moves by words (Ctrl+Left and Right, Ctrl+Backspace and
Delete), as Option does on a Mac. Vim needs Ctrl as well, and the rule is
the one Zed and VS Code's Vim extension keep: **with modes on, while the
text has the keyboard, a Ctrl key Vim knows is Vim's**, in Normal, Visual,
Insert and Command-line mode. In Normal and Visual mode those are Ctrl-O and
Ctrl-I, Ctrl-W (then h, j, k, l, s, v, c ...), Ctrl-V, Ctrl-R, Ctrl-F, B,
D, U, E and Y, Ctrl-A and Ctrl-X, Ctrl-T, Ctrl-C, Ctrl-[ and Ctrl-]; in
Insert mode Ctrl-W, U, H, R, O, J, M, N, P, T, D, A, V, Q, E and Y; on the
command line Ctrl-W, U, H, R, J, M and C. Ctrl+N and Ctrl+P outside Insert
mode are the exception: in Vim they are only j and k by other names, so
they stay a new file and Go to file. An editor's command whose Ctrl key
Vim takes is on **Ctrl+Shift** as well, as a terminal's copy and paste
are, or on **Alt** where Ctrl+Shift already has a command of its own; those
work without modes too. In the box that finds things, the side panel, the
start screen, and with modes off, Ctrl is the editor's throughout, and a
command run from the command search is always the editor's. The command
search lists first the key that works in the tab in front, and keys looked
up there (Alt+K) that are Vim's say so: "Ctrl+W is Vim's in Normal mode
here: Close the tab is Ctrl+F4".

| | Without modes | In Vim's modes |
|---|---|---|
| Copy / cut / paste | Ctrl+C / X / V | Ctrl+Shift+C / X / V (or y, d, p) |
| Select all | Ctrl+A | Ctrl+Shift+A |
| Redo | Ctrl+Y or Ctrl+Shift+Z | Ctrl+Shift+Z (or Ctrl-R) |
| Close the tab | Ctrl+W | Ctrl+F4 (or `:q`) |
| Open a file | Ctrl+O | Alt+O |
| Find in this file | Ctrl+F | Alt+F (or `/`) |
| Show or hide the side panel | Ctrl+B | Alt+B |
| Describe what is under the cursor | Ctrl+I | Ctrl+Shift+I |
| New file / Go to file | Ctrl+N or Ctrl+T / Ctrl+P | Ctrl+N / Ctrl+P (not in Insert mode, where they complete) |

Ctrl+Shift+V pastes in any tab, the terminals' too, so the Markdown preview
is Ctrl+Alt+V; every arrow chord is taken (Ctrl with one moves by words,
Ctrl+Alt between splits, Alt+Shift copies lines), so a split is made wider
or taller with Ctrl+Alt+Shift and H, J, K, L, the selection is expanded
and shrunk with Alt+Shift+= and Alt+Shift+-, and a caret is added above or
below with Ctrl+Alt+K and J; Ctrl+Home and Ctrl+End go to
the ends of the file (Vim's gg and G outside Insert mode). In a terminal
tab Ctrl alone is the program's: copying, pasting, choosing all and
clearing are Ctrl+Shift+C, V, A and K there, Ctrl+Shift and Ctrl+Alt+Shift
keys are the editor's, as are Ctrl+Alt and the arrows (the splits), Z
(layout undo), Enter (maximize), \ (lock the size), \` (the drawer) and Y (the debug console),
Ctrl+Tab, Ctrl+\` and Ctrl+F4. Shortcuts the editor shows are written in
words (Ctrl+Shift+P), not in a Mac's symbols.

#### Keys the desktop takes first

Some desktops keep chords for themselves,
and blit never sees them: GNOME, Xfce and Cinnamon switch workspaces with
Ctrl+Alt+Left and Right (and move a window there with Ctrl+Alt+Shift and
the arrows), so the splits are also reached with **Alt+Shift+H, J, K and L**.
IBus, which blit's typing goes through, opens its emoji box on Ctrl+. and
Ctrl+; (Stop the build, the command menu: the menu is also on `\` in
Normal mode) and its Unicode box on Ctrl+Shift+U (Show Build); older IBus
had emoji on Ctrl+Shift+E (Show Files). On a Mac with a second input
source, Ctrl+Space (completion) switches the input source. **Show the key
conflicts** and `blit --doctor` list the desktop's and IBus's chords that
are a command's too, read from gsettings; to give a command other keys (or
none), set `blit.keys["Show Build"] = "<C-S-y>"` (or `false`) in init.lua.

Scroll with the wheel or touchpad, or drag the bar at the right edge. Drop a
file on the window to open it in a tab, or a folder to work in it (as `d`
does). Text dragged from another program goes in where you drop it, in a
file or a terminal, as a paste (without its blank lines, which SDL leaves
out). `blit --help` lists the options ([The command line](#the-command-line)).

### Help inside blit

- **Open the manual** (F1) opens these pages in the Markdown preview, from
  the copy installed beside blit (or on GitHub, where there is none).
- `:help TOPIC` opens the page of that name (`:help git`), else the first
  heading with those words.
- **Show the keys** lists every command's keys as they are now, with the
  changes your init.lua's `blit.keys` made.
- **About blit** says its version and build and where its manual is, with
  **Copy** for a bug report. `blit --version` prints the same in a
  terminal.

On a Mac, all of these are in the menu bar's Help menu too.

### Again, and why

- **Repeat the last command** (Cmd+' on a Mac, Ctrl+' elsewhere; `\ sz`)
  runs the last command again and gives its questions the same answers.
  Moving about, the clipboard, saving and what only opens a box to look for
  something are passed over: the command before those is the one it runs.
  Several rows marked in a list are taken again by what they say, wherever
  they are now; if one of them is gone, the list comes up with none marked.
- **Repeat the last command, asking again** (Cmd+Shift+',
  Ctrl+Shift+'; `\ sZ`) shows its questions again with the answers filled in.
- A command that erases, flashes, deletes or asked you to confirm asks again
  when it is repeated: its confirmation comes up as ever, and each of its
  questions waits for Enter. A list to delete from comes up with nothing
  chosen. A secret is asked for again.
- **Up** and **Down** in a question's box go through what you answered it
  with before, in this run and earlier ones. Passwords, tokens and settings'
  values are never kept, nor an answer that looks like it has one in it
  (`token=`, a URL with a password). In the boxes that find things
  Option+Up and Option+Down bring back earlier searches
  ([Find](code.md#finding-files-and-text)).
- **An answer that will not do** keeps its question open: what you typed is
  there to be put right, with the reason under it. Only the answer that is
  taken is kept for Up.
- **Show the commands you use most** (`\ sx`) lists how often you run each
  command, the ones you run from the search although they have a key (with
  the key), and the ones you never run with a key.
- **Why did this open?** (`\ sw`) says what opened the tab in front, the side
  panel, the tool window on the right, the panel along the bottom and the
  drawer, and when: a command and its key, a plugin, a build that failed, the debugger,
  the session brought back. Where a setting stops it, it names the setting.

The counts (the menus' items' too, and fixes', without the names in them)
and the answers are in blit's `state.db` on this machine and go
nowhere else. `blit.opt.history.commands = false` stops the counting,
`blit.opt.history.answers = false` the keeping of answers and searches, and **Forget the
command counts and answers** (`\ sD`) empties both. Shift+Delete (Shift+Fn+Delete on
a Mac's keyboard) on an answer that Up has brought back forgets that one alone.

### Keys on other pages

This page has the keys for every day. Each tool's own keys are on its page:

- The debugger, rr's backward steps: [Debugging](debug-and-profile.md#breakpoints-f5-and-stepping)
- The Profile tab: [Profiling](debug-and-profile.md#profiling)
- Vim's keys: [Modal editing](editing.md#modal-editing); the terminal's copy mode: [Copy mode](editing.md#copy-mode)
- The Git tab: [The Git tab](git.md#the-git-tab)
- Waves: [Waves](hdl.md#waves)
- Notebooks: [Jupyter's command mode](python.md#jupyters-command-mode)
- The language server's keys (F12, Shift+F12, F2 and the rest): [Language servers](code.md#language-servers)

## The command menu

![the command menu: backslash in Normal mode, its groups, then the Git keys](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/menu.webp)

![the command menu opened in Insert mode: its groups and keys](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/cmdmenu.png)

`\` in Normal mode opens a menu of keys grouped by
what they are for: `f` files, `E` editing, `b` tabs, `g` Git, `c` code, `C` C and C++, `r` run and
build, `d` debug, `y` Python, `n` notebook cells, `h` hardware, `s` search, `w` windows, `t`
terminals, `W` waves and more. Every command blit has is in it (the tests
fail for one that is not), and only what can be used where the keyboard
is: the waves' keys with waves in front, an FPGA's with an FPGA project.
Each key runs a command or opens a group of further keys, and the
menu shows what the next key does, so the keys are learnt by using them;
`\ :` is the command search. Cmd+; (Ctrl+; on Linux) opens it in any mode,
with Vim's modes off too (Vim's own keys are left out of it then), and
shuts it again; so do the toolbar's menu button and View ▸ Open the
command menu. Each row is a button as well: a click takes its key, a
click on a key in its heading goes back up to it, and a click outside it
shuts it. Space stays Vim's: `<leader>` in your
mappings is Space (`blit.opt.keys.leader`). `blit.opt.editor.leader` sets
another key for the menu, or `"none"`; set to the same key as
`blit.opt.keys.leader`, the menu does not open and the mappings have the key.
Vim's own prefixes (`g`, `z`, `[`, `]`, Ctrl-W, `gr` and the operators)
show the same kind of menu once they have waited a moment, of what can
follow them; the keys still go to Vim as they always did.

## The command line

`blit --help` lists every option. The ones for everyday use:

| | |
|---|---|
| `blit FILE...`, `blit FILE:LINE[:COL]`, `blit DIR` | open files (at a line and column, as compilers and grep print them) or a folder to work in |
| `blit ssh://host/path`, `docker://name/path`, `podman://name/path`, `k8s://pod/path`, `slurm://job/path`, `condor://job/path`, `wsl://name@host/path` | a file or folder on another machine, in a container, in a Kubernetes pod, on a batch job's node or in a Windows machine's WSL; `distrobox://`, `lima://`, `orbstack://` and `nix://` the same in a local Linux environment; `NAME@HOST` for one on another machine ([Another machine, a container](remote.md)) |
| `blit git://REVISION/PATH`, `git://REPOSITORY@REVISION/PATH` | a file or folder as it is in a commit, a branch or a tag, read only ([A commit's files as a folder](git.md#a-commits-files-as-a-folder)) |
| `blit fw://IMAGE/PATH` | a file or folder inside a firmware image, a disk's image or an archive, read only ([Its files in the file tree](binaries.md#its-files-in-the-file-tree)) |
| `-n`, `--new` / `-w`, `--wait` / `-` | a blit of its own / wait until the tabs are closed / read stdin into a new tab |
| `--notes [DIR]` | the Notes window, for the notes folder or another ([Notes](notes.md#the-notes-window)) |
| `--diff A B [NAME]`, `--merge LOCAL REMOTE BASE MERGED` | blit as git's difftool and mergetool ([Comparing files](files.md#comparing-files)); two ELF files are compared in the terminal ([below](#two-elf-files)) |
| `--memory-image ELF FILE [--width BITS] [--base ADDRESS] [--words COUNT]` | a program as the words that an HDL design's memory starts with, for `$readmemh` ([Firmware built before a run](hdl.md#firmware-built-before-a-run)) |
| `--config FILE`, `--clean` | another init.lua / none at all, nor plugins or project scripts (to get out of one that breaks blit) |
| `--font NAME`, `--size PT`, `--line N` | the font and its size, and a line to open at |
| `--version`, `--info`, `--doctor` | the version and build; and the settings and font in use; and how blit finds the desktop and the toolchains on PATH, their versions and mismatches, and what PATH's folders hide (paste `--doctor` into a bug report) |
| `--software`, `--debug-gpu` | draw with the CPU; turn on the GPU's validation layers |
| `--grammars`, `--install-grammar NAME,...` | list the grammars for syntax colours, and fetch and build them (`all` for every one) |
| `--remote-command`, `--remote-eval`, `--remote-query` | ask a running blit (below) |
| `--headless`, `--lua FILE [ARG...]`, `--lua-test [PATH...]` | blit with no window: run init.lua, a Lua script or Lua tests from a terminal or CI ([below](#no-window-scripts-and-tests)) |
| `--verify-release FILE NAME`, `--go-back`, `--uninstall [--purge]` | check a download's signature; put back the blit kept from before the last update; take blit out ([Installing blit](install.md)) |

### Opening files

With a blit already running, `blit file` opens
the file as a tab in its window and returns at once; with none running it
starts one. `blit a.cpp b.cpp` opens both, `blit src/main.cpp:42` (or
`:42:7`) opens at a line and column as compilers and grep print them, and
`blit DIR` opens a folder to work in. `blit -w file` waits until the file's
tab is closed, for git (`git config --global core.editor "blit -w"`), and
`blit -n` starts a blit of its own even with one running. `blit -` reads
what comes on stdin into a new untitled tab (`make 2>&1 | blit -`), in the
blit running if there is one. The command
"Put the blit command on the PATH" (Cmd+Shift+P) links this program as
`/usr/local/bin/blit`, or `~/.local/bin/blit` when that cannot be written
to. Each program file has its own: a build being worked on never hands its
files to the blit in Applications. (A socket in the user's temporary
folder on macOS, and on Linux in `$XDG_RUNTIME_DIR` or else a `blit-UID`
folder of the user's own in `/tmp`: `blit-UID-HASH.sock`, readable by that
user alone, and each end checks that the other is the same user.)

### Scripts asking a running blit

`blit --remote-query state` prints the
running blit's state as a line of JSON: the working folder, every tab
(path, split, which is in front, modified, terminal), the cursor's file,
line and column, and what is working. `blit --remote-command NAME` runs a
command as the command search names it (or the start of its name; one that
starts with `:` is an Ex command, with Vim's modes on), and `blit
--remote-eval LUA` runs Lua there as init.lua runs and prints what it
returns (`blit --remote-eval "blit.info().path"`). Each prints
`{"ok":true,...}` and exits 0, or `{"ok":false,"error":"..."}` and exits
1; with no blit running it says so and exits 1. They go through the same
socket, which takes them only from the account blit runs as (the socket's
mode is the user's alone, and blit checks the caller's user id too): what
`--remote-eval` runs is no more than init.lua could. `--remote-query
network` gives the network log (see [The network](remote.md#the-network)) as JSON.

### No window: scripts and tests

`blit --lua script.lua ARG...` runs a Lua script with no window, no GPU
and no event loop, as a program: init.lua and the plugins run first (none
with `--clean`, another init.lua with `--config`), so the script has the
same `blit` table, then the script, with its arguments in `arg` (`arg[0]`
the script) and as the chunk's `...`. `print` writes to stdout; an error,
with its traceback, and blit's own messages (`blit.notify` among them) go
to stderr. It exits 0, or 1 on an error, or what `os.exit(N)` says. A
first line of `#!` is skipped. A script that starts tasks (`blit.async`;
see [Waiting without callbacks](plugins.md#waiting-without-callbacks))
goes on until they have ended, their timers, programs, requests and files
waited for, and exits 1 if one failed. There is no `blit.opt.script.timeout_ms` here, and
what needs a window or a running blit (a file's view, a build of the
Build tab) does nothing. `blit --headless` alone runs init.lua and the plugins
and exits 1 if they failed: a check of a config before it is pushed.

`blit --lua-test [PATH...]` runs Lua tests the same way: every
`*_test.lua` under each folder named (by default `tests/lua`, else the
working folder; hidden and `build*` folders left out), and each file
named. Each file runs with globals of its own, and its tests each apart:

```lua
describe("parse", function()
  local t
  before_each(function() t = {} end)
  it("reads a number", function()
    assert_eq(tonumber("42"), 42)
  end)
end)
test("errors say why", function()
  assert_error(function() error("out of range") end, "range")
end)
```

The asserts are `assert_eq` (tables by what is in them), `assert_ne`,
`assert_true`, `assert_false`, `assert_nil`, `assert_match` (a Lua
pattern), `assert_near` and `assert_error`, each with a message to add as
its last argument; `skip("why")` skips a test, and `after_each` runs after
each. A line per test (`ok`, `FAIL` with where and why, or `skip`), then
the count; the exit code is 1 if any failed. blit's own are in
[tests/lua](../tests/lua), run by ctest.

A test file also has `ui`, to use what a plugin shows with no window:

| | |
|---|---|
| `ui.command(line)` | a plugin's own `:` command run (`blit.cmd` needs a window) |
| `ui.picker()` | the `blit.ui.select` picker that is open, or nil: `prompt`, `rows` (their texts, best first), `at` (the row chosen) and `preview` (`text`, or `file` and `line`, with `filetype` and `note`) |
| `ui.type(text)`, `ui.move(row)` | type in it, or choose a row; both give what `ui.picker()` does |
| `ui.accept(row)`, `ui.cancel()` | take a row (the one chosen, unless said), or shut it |
| `ui.panel(id)` | a panel's rows, made by its `render`; a `plot` as `series` (the names), `x`, `points` and `height` |
| `ui.open(id, row)` | Enter on a panel's row |
| `ui.snippet(trigger, typed, opts)` | the text a snippet leaves in an empty file, `typed` a list of what is typed at each stop in turn (`false`: left as it is); opts: `filetype`, `file`, `before` (text already in the line) |

A plugin's own tests load it with `blit.plugin.load(folder)`. The sample
plugin's do so: [examples/plugins/modules](../examples/plugins/modules).

### Two ELF files

`blit --diff a.elf b.elf`, when both are ELF files (by their first bytes;
any machine's, on any system), compares them in the terminal and opens no
window: the header (format, entry point, build id), the sections added,
removed and grown or shrunk (or of one size, with other bytes), the
symbols of `.symtab` (else `.dynsym`) added, removed and changed in the
same way (not those that only [moved](binaries.md#compare)),
and the totals (sections, bytes loaded into memory, symbols, the file).
As diff, it exits 0 when the files are the same, 1 when they differ and 2
when one cannot be read. In the window, the
[binary inspector](binaries.md#compare) compares them.

## The Mac menu bar

On a Mac the menu bar has every command of the command menu, by what they
are for: File, Edit, View, Search, Go, Code, Git, Run, Debug, Terminal,
Hardware and Help, each with its keys beside it. The command menu's groups
inside them are submenus (Code ▸ C and C++, Git ▸ Pull requests
and CI, Hardware ▸ FPGA and Vivado), and what cannot be used where the keyboard is, or in this
project, is hidden, as it is in the command menu. A click
runs the command as the command search would; the keys themselves stay
the window's, so Cmd+C in a terminal or a box still does what it does
there. Settings… and Quit in the blit menu are blit's own (Quit asks about
unsaved files first).

## Every command

Every command there is, by its group in the command menu, with its keys in
the menu, its own keys, and what it does. A command with no keys of its own
can be given some ([A command's own keys](plugins.md#a-commands-own-keys)), and
all are in the command search, where only those that can be used where you
are show.

<!-- Written by docs/generate.py: what follows is not edited by hand. -->

### Finding commands and files

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Go to file | `\Space` | `Cmd+P` | `Ctrl+P` | Finds a file of the project by a part of its name or path and opens it. |
| Search in files | `\/` | `Cmd+Shift+F` | `Ctrl+Shift+F` | Finds the lines with every word typed in the project's files, with a preview of the file chosen. |
| Command search | `\:` | `Cmd+Shift+P` | `Ctrl+Shift+P` | Finds any command by a part of its name and runs it. |
| Command search: find by keys | `\?` | `Option+K` | `Alt+K` | Finds the command that a key you press belongs to. |
| New file | `\.` | `Cmd+N` or `Cmd+T` | `Ctrl+N` or `Ctrl+T` | Asks for a path and makes a new file there; with no folder named, it goes in the working folder. |
| Show Files | `\e` | `Cmd+Shift+E` | `Ctrl+Shift+E` | Opens the side panel on the project's files. |
| Split below | `\-` | `Cmd+Shift+\` | `Ctrl+Shift+\` | Splits the view and shows the file in front below as well. |
| Split to the right | `\\|` | `Cmd+\` | `Ctrl+\` | Splits the view and shows the file in front on the right as well. |
| Go to pinned file 1 | `\1` | `Option+1` | `Alt+1` | Opens the file that is number 1 on the list of pinned files. |
| Go to pinned file 2 | `\2` | `Option+2` | `Alt+2` | Opens the file that is number 2 on the list of pinned files. |
| Go to pinned file 3 | `\3` | `Option+3` | `Alt+3` | Opens the file that is number 3 on the list of pinned files. |
| Go to pinned file 4 | `\4` | `Option+4` | `Alt+4` | Opens the file that is number 4 on the list of pinned files. |
| Go to line… | `\l` | `Ctrl+G` | `Ctrl+G` | Goes to a line of the file by its number. |

### `\f`: File

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Open a file… | `\fo` | `Cmd+O` | `Ctrl+O` or `Alt+O` | Opens a file by its path. |
| Open a folder… | `\fO` | `Cmd+Shift+O` | `Ctrl+Shift+O` | Opens a folder as the project to work in. |
| Add a folder beside the project… | `\fA` |  |  | Opens another folder in the same window, beside the project's. |
| Remove a folder added beside the project… | `\fD` |  |  | Takes a folder opened beside the project out of the window. |
| Open a folder in a new window… | `\fW` |  |  | Opens a folder in another blit window. |
| Open a folder on this machine… | `\fm` |  |  | Opens a folder of this machine, whichever machine the project is on. |
| Save | `\fs` | `Cmd+S` | `Ctrl+S` | Saves the file. |
| Save as… | `\fS` | `Cmd+Shift+S` | `Ctrl+Shift+S` | Saves the file under another name. |
| Save with sudo | `\fR` |  |  | Saves a file you may not write to, with an administrator's rights. |
| Save all | `\fw` | `Cmd+Option+S` | `Ctrl+Alt+S` | Saves every file with changes. |
| New project… | `\fp` | `Cmd+Option+N` | `Ctrl+Alt+N` | Makes a new project from a template, with its build files. |
| Git: Clone a repository… | `\f+` |  |  | Asks for a repository's address and the folder to put it in, clones it in the terminal and opens it. |
| Pin this file (or unpin it) | `\fP` | `Option+0` | `Alt+0` | Pins the file to the short list that has keys of its own, or takes it off. |
| Edit the pinned files | `\fb` |  |  | Opens the list of pinned files as text, to reorder or remove them. |
| Show the file's local history | `\fh` |  |  | Lists the file's past by time (saved versions, undo states, discarded text), to compare or restore one. |
| Show the undo tree | `\fu` |  |  | Shows every state the file has been in as a tree, to go back to any of them. |
| Open the file as hex | `\fX` |  |  | Shows the file's bytes as hex. |
| Open a file as audio… | `\fG` |  |  | Reads any file's bytes as sound samples and draws its wave and spectrogram. |
| Change the encoding… | `\fE` |  |  | Saves the file in another text encoding, or reads it again as one. |
| Change the line endings… | `\fl` |  |  | Changes how the file's lines end: LF or CRLF. |
| Make the line ends LF | `\f-` |  |  | Makes every line of the file end in LF. |
| Make the line ends CRLF | `\f=` |  |  | Makes every line of the file end in CRLF. |
| New scratch tab | `\f.` |  |  | Opens an untitled tab whose text is kept when blit quits. |
| Compare with disk | `\fd` |  |  | Compares the text in front with the file as it is on disk. |
| Revert to disk | `\f!` |  |  | Puts the text on disk back in the tab, dropping changes not saved. Undo brings them back. |
| Review the recovered text | `\f'r` |  |  | Opens the text kept from a crash as a diff against the files, to accept or discard. |
| Accept this recovered change | `\f'y` |  |  | Keeps the change at the cursor in the file's tab. |
| Discard this recovered change | `\f'n` |  |  | Leaves out the change at the cursor, and goes back to the file's own text. |
| Accept every recovered change | `\f'a` |  |  | Keeps every recovered change left in the files' tabs. |
| Discard every recovered change | `\f'd` |  |  | Leaves out every recovered change left, and goes back to the files' own text. |
| Undo the last recovered change | `\f'u` |  |  | Takes back the last accept or discard. |
| Bring back discarded text… | `\f'b` |  |  | Lists the recovered text discarded in the last 30 days, each shown against its file, to look over again. |
| Refresh the document a script provides | `\fZ` |  |  | Has the script that wrote the document in front write it again. |
| Edit the folder as text | `\fe` |  |  | Opens a folder's listing as text, where editing a line renames, moves or deletes a file. |
| Open init.lua | `\fc` |  |  | Opens your configuration file, and makes it from a template the first time. |
| Settings | `\f,` | `Cmd+,` | `Ctrl+,` | Opens the settings screen, where every setting can be found and changed. |
| Choose a theme… | `\ft` |  |  | Lists the colour themes and shows each as you move through them. |
| Open the settings screen's overrides (overrides.conf) | `\fYo` |  |  | Opens the file where the settings screen keeps what you change. |
| Show active profiles | `\fYp` |  |  | Lists the setting profiles and whether each applies now. |
| Save this look as a profile… | `\fYs` |  |  | Saves the theme, font and text size as they are now under a name, for a display or a time of day. |
| Open this machine's own settings (machines/NAME.lua) | `\fYm` |  |  | Opens your settings for the machine the working folder is on, made if there are none. |
| Start a temporary session | `\fYt` |  |  | Makes what you map, set and make with : from now on temporary, over everything else. |
| End the temporary session | `\fYe` |  |  | Takes out all that was mapped, set and made since the temporary session started. |
| Show what each file set up | `\fYw` |  |  | Lists what the project's files, this machine's own and a temporary session set up, and what each is over or under. |
| Compare the bytes with another file… | `\fx` |  |  | Compares the file with another one byte by byte. |
| Compare two folders… | `\fF` |  |  | Lists the files that two folders do not share, or that differ between them. |
| Reveal in the file manager | `\fr` |  |  | Shows the file in the system's file manager. |
| Open with the system's app | `\f>` |  |  | Opens the file with the program the system has for its kind. |
| Copy the file's path | `\f:p` |  |  | Copies the full path of the file in front to the clipboard. |
| Copy the file's path in the project | `\f:r` |  |  | Copies the file's path from the project folder to the clipboard. |
| Copy the file's path and line | `\f:l` |  |  | Copies the file's path in the project and the cursor's line, as src/main.c:42. |
| Duplicate the file | `\f:d` |  |  | Copies the file in front, or what is chosen in Files, beside itself under a free name. |
| Rename the file… | `\f:n` |  |  | Renames the file in front, or moves it when you type a path. |
| Open the project's private settings (.blit/local.lua) | `\fL` |  |  | Opens the project's own settings that git ignores. |
| Open a project settings file… | `\f*` |  |  | Lists every file blit reads from the .blit folder, present, absent or broken, and opens one or makes it from a template. |
| Trust this folder | `\fT` |  |  | Lets this folder's own settings, scripts and tasks run. |
| Stop trusting this folder | `\fy` |  |  | No longer lets this folder's own settings, scripts and tasks run. |
| Extract the archive chosen in Files to… | `\fa` |  |  | Unpacks the archive chosen in the Files tab, or a part of it. |
| Check for updates | `\fUu` |  |  | Asks whether there is a newer blit. |
| Skip this update | `\fUs` |  |  | Passes over the newest release, so that it is neither installed nor mentioned. |
| Go back to the blit before | `\fUb` |  |  | Swaps this blit for the one the last update replaced, from the next start on. |
| Allow editing this vendored file | `\fv` |  |  | Lets you change a file of a vendor folder, which opens read only. |
| Install the grammar for this file's language | `\fg` |  |  | Installs the grammar that colours the file's language. |
| Install a missing program… | `\fi` |  |  | Lists the programs blit looked for and did not find, and installs one. |
| Go to page… | `\fN` |  |  | Goes to a page of the PDF by its number. |
| Query this database in a buffer | `\fq` |  |  | Opens a query buffer for the SQLite database in front. |
| Query a database… | `\fQd` |  |  | Runs queries on an SQLite or PostgreSQL database you choose. |
| Run the SQL statement | `\fQs` |  |  | Runs the SQL statement at the cursor and shows its rows as a table. |
| Run the SQL file | `\fQf` |  |  | Runs every statement of the SQL file, in order. |
| Stop the SQL that runs | `\fQx` |  |  | Stops the SQL statement that is running. |
| Show as a tree | `\fj` |  |  | Shows a JSON file as a tree that folds. |
| Read the bytes as messages… | `\fJ` |  |  | Reads a file's bytes as Protocol Buffers, CBOR, MessagePack or a Kaitai Struct format. |
| Compare with another file… | `\fC` |  |  | Compares the file in front with another one you choose. |
| Go to an offset in the hex view… | `\fH` |  |  | Goes to an offset, or to a place worked out from one, in a hex view. |
| Find bytes in the hex view… | `\f//` |  |  | Finds a sequence of bytes, or a text in quotes, wherever the rows break. |
| Find the next bytes in the hex view | `\f/n` |  |  | Goes to the next place the bytes last looked for are. |
| Find the previous bytes in the hex view | `\f/p` |  |  | Goes to the place before where the bytes last looked for are. |
| Swap the byte order the bytes are read in | `\f/s` |  |  | Reads the struct over the bytes, or the numbers at the cursor, big-endian or little-endian again (`~` in the view). |
| Show the CSV or TSV file as a table, or as text | `\fV` |  |  | Switches a CSV or TSV file between a table and its text. |
| Copy the picture | `\f;` |  |  | Copies the picture in front to the clipboard as a PNG. |
| Compare the picture with another… | `\fI` |  |  | Shows two pictures side by side with their differences. |
| Compare the firmware image with another build… | `\fM` |  |  | Shows what grew, shrank or moved between this firmware or program and an earlier build, a commit or a file. |
| Put the blit command on the PATH | `\fB` |  |  | Makes `blit` a command in the terminal, by a link to this program. |
| Save a copy on this machine… | `\fk` |  |  | Copies the file in front, from another machine, to this one. |
| Save a copy on another machine… | `\fK` |  |  | Copies the file in front to another machine. |
| Show the TODOs | `\fz` |  |  | Lists the project's `TODO`, `FIXME` and similar comments. |

### `\E`: Edit

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Comment or uncomment the lines | `\Et` | `Cmd+/` | `Ctrl+/` | Comments the lines out, or takes their comment signs away. |
| Undo | `\Eu` | `Cmd+Z` | `Ctrl+Z` | Takes back the last edit. |
| Redo | `\Er` | `Cmd+Shift+Z` or `Cmd+Y` | `Ctrl+Shift+Z` or `Ctrl+Y` | Does again what was undone last. |
| Undo in the selection only (later edits elsewhere kept) | `\EU` |  |  | Takes back the newest edit inside the selection, and keeps later edits elsewhere. |
| Undo the last change to files | `\EF` |  |  | Takes back the last change blit made to files on disk, such as a rename or a replace in files. |
| Redo the last change to files | `\Ed` |  |  | Does again the change to files on disk that was taken back last. |
| Show the changes to files | `\El` |  |  | Lists the changes blit made to files on disk, to go back to before any of them. |
| Cut | `\Ex` | `Cmd+X` | `Ctrl+X` or `Ctrl+Shift+X` | Cuts the selection to the clipboard, or the cursor's line with nothing selected. |
| Copy | `\Ec` | `Cmd+C` | `Ctrl+C` or `Ctrl+Shift+C` | Copies the selection to the clipboard, or the cursor's line with nothing selected. |
| Paste | `\Ep` | `Cmd+V` | `Ctrl+V` or `Ctrl+Shift+V` | Pastes the clipboard's text, or a copied picture into a note. |
| Paste as Markdown | `\Em` |  |  | Pastes what a browser or a document copied with its headings, lists, links, tables and code written as Markdown. |
| Paste the copy before, in its place | `\EP` | `Option+Y` | `Alt+Y` | Puts the clipboard entry before it in place of the text just pasted. |
| Paste the copy after, in its place | `\EV` | `Option+Shift+Y` | `Alt+Shift+Y` | Puts the clipboard entry after it in place of the text just pasted. |
| Edit a macro… | `\E@` |  |  | Opens a recorded macro's keys as text, to change and save them. |
| Select all | `\Ea` | `Cmd+A` | `Ctrl+A` or `Ctrl+Shift+A` | Selects the whole text. |
| Expand the selection | `\Ee` | `Cmd+Ctrl+Shift+Right` | `Alt+Shift+=` | Selects the next larger piece of syntax around the selection. |
| Shrink the selection | `\EE` | `Cmd+Ctrl+Shift+Left` | `Alt+Shift+-` | Goes back one step of "Expand the selection". |
| Move the lines up | `\Ek` | `Option+Up` | `Alt+Up` | Moves the selected lines, or the cursor's line, up one line. |
| Move the lines down | `\Ej` | `Option+Down` | `Alt+Down` | Moves the selected lines, or the cursor's line, down one line. |
| Delete the lines | `\ED` |  |  | Deletes the lines the selection is on, or the cursor's line; at several carets, the lines of each. |
| Copy the lines up | `\EK` | `Option+Shift+Up` | `Alt+Shift+Up` | Copies the selected lines, or the cursor's line, above themselves. |
| Copy the lines down | `\EJ` | `Option+Shift+Down` | `Alt+Shift+Down` | Copies the selected lines, or the cursor's line, below themselves. |
| Add the next match to the carets | `\En` | `Cmd+D` | `Ctrl+D` or `Alt+D` | Selects the next place the selected text or word is found, too, with a caret on it. |
| Skip this match for the next | `\EN` | `Cmd+Option+Shift+D` | `Ctrl+Alt+Shift+D` | Leaves out the match added last and adds the next one instead. |
| Add carets to every match | `\EA` | `Cmd+Shift+L` | `Ctrl+Shift+L` | Selects every place the selected text or word is found, with a caret on each. |
| Take back the last caret added | `\Eb` | `Cmd+U` | `Ctrl+U` or `Alt+U` | Takes away the caret that was added last. |
| Add a caret at the end of each line selected | `\E$` | `Option+Shift+I` | `Alt+Shift+I` | Puts a caret at the end of each line of the selection. |
| Add a caret on the line above | `\EO` | `Ctrl+Shift+Up` | `Ctrl+Alt+K` | Adds a caret on the line above. |
| Add a caret on the line below | `\Eo` | `Ctrl+Shift+Down` | `Ctrl+Alt+J` | Adds a caret on the line below. |
| Select each match of a pattern… | `\E/` |  |  | Selects each match of a pattern inside the selection, with a caret on each. |
| Split the selection by a pattern… | `\ES` |  |  | Splits the selection at each match of a pattern, with a caret on each part. |
| Line the carets up | `\E=` |  |  | Puts blanks before the carets until all are in one column. |
| Align the lines on… | `\E:` |  |  | Lines up a sign, such as `=`, in one column over the lines selected or around the cursor. |
| Align the lines on every match of… | `\E;` |  |  | Lines up every occurrence of a sign in the lines, column by column. |
| Transform the text… | `\ET` |  |  | Lists ways to change the text, such as sorting, case or Base64, and shows each as a diff before it is made. |
| Change the name's case (snake, camel, Pascal, kebab, upper) | `\E~` |  |  | Writes the name at the cursor in the next naming style, each time it is run. |
| Leave one caret | `\E1` |  |  | Takes away all carets but one. |
| Fold the block at the cursor | `\E[` | `Cmd+Option+[` | `Ctrl+Alt+[` | Folds the innermost block the cursor is in. |
| Unfold the block at the cursor | `\E]` | `Cmd+Option+]` | `Ctrl+Alt+]` | Unfolds the block at the cursor. |
| Fold every block | `\EM` |  |  | Folds every block of the file. |
| Unfold every block | `\ER` |  |  | Unfolds every block of the file. |
| Fold or unfold every #ifdef branch | `\EI` |  |  | Folds every `#ifdef` branch, or unfolds them if they are folded. |
| Fold or unfold every comment | `\EC` |  |  | Folds every comment, or unfolds them if they are folded. |
| Fold or unfold every function body | `\EB` |  |  | Folds every function's body, or unfolds them if they are folded. |
| Swap with the next argument, item or statement | `\E)` |  |  | Swaps the argument, list item or statement at the cursor with the one after it. |
| Swap with the previous argument, item or statement | `\E(` |  |  | Swaps the argument, list item or statement at the cursor with the one before it. |
| Split the list onto a line each, or join it | `\E,` |  |  | Puts each item of the list or call at the cursor on a line of its own, or joins them again. |
| Surround the lines with a block (begin and end, braces) | `\E{` |  |  | Puts the selected lines inside a block of the language: braces, begin and end, or a header. |
| Remove the block around the cursor, keeping its lines | `\E}` |  |  | Takes away the block around the cursor and moves its lines out by one step. |
| Make an f-string of the string or word | `\E"` |  |  | Makes a Python f-string of the string or word at the cursor. |
| Fill the carets with a sequence… | `\E#f` |  |  | Puts a sequence of numbers, dates or letters at the carets, one each. |
| Add to the numbers selected… | `\E#+` |  |  | Adds to every number in the selection, or in the table column at the cursor. |
| Multiply the numbers selected… | `\E#*` |  |  | Multiplies every number in the selection, or in the table column at the cursor. |
| Sum the numbers selected | `\E#s` |  |  | Adds up the numbers selected and shows the sum in decimal, hexadecimal and binary. |
| Generate a table or test data… | `\E#g` |  |  | Writes a lookup table, bit sequence, random numbers or UUIDs from a one-line recipe. |
| Generate the file's data again | `\E#r` |  |  | Makes all generated data in the file again from the recipes in its comments. |
| Insert a symbol by name… | `\Ess` |  |  | Finds any Unicode character or icon by its name, number or TeX name and puts it in. |
| Insert a math symbol by name… | `\Esm` |  |  | Finds a math symbol by its name and puts it in. |
| Insert a Nerd Font icon by name… | `\Esi` |  |  | Finds a Nerd Font icon by its name and puts it in. |
| Pick a colour… | `\Esc` |  |  | Opens the colour picker on the colour at the cursor, or puts in a new colour. |
| Move the table's column left | `\E\|h` |  |  | Moves the cursor's column of the Markdown table left. |
| Move the table's column right | `\E\|l` |  |  | Moves the cursor's column of the Markdown table right. |
| Move the table's row up | `\E\|k` |  |  | Moves the cursor's row of the Markdown table up. |
| Move the table's row down | `\E\|j` |  |  | Moves the cursor's row of the Markdown table down. |
| Insert a table column on the left | `\E\|H` |  |  | Adds a column to the left of the cursor's in the Markdown table. |
| Insert a table column on the right | `\E\|L` |  |  | Adds a column to the right of the cursor's in the Markdown table. |
| Insert a table row above | `\E\|K` |  |  | Adds a row above the cursor's in the Markdown table. |
| Insert a table row below | `\E\|J` |  |  | Adds a row below the cursor's in the Markdown table. |
| Delete the table's column | `\E\|c` |  |  | Deletes the cursor's column of the Markdown table. |
| Delete the table's row | `\E\|r` |  |  | Deletes the cursor's row of the Markdown table. |
| Pipe the selection to… | `\E>>` |  |  | Sends the selection, or the file, to another tool of blit's: a comparison, a plot, the terminal and more. |
| Build a pipeline step by step | `\E>\|` |  |  | Shows what each step of the shell pipeline at the cursor gives, as you type it. |
| Run the pipeline's next step | `\E>r` |  |  | Runs the step that waits, as it may do more than read. |
| Run the pipeline again from its start | `\E>a` |  |  | Runs every step again, as after its files changed. |
| Show the pipeline step's whole output | `\E>o` |  |  | Opens all of the step's output in a tab. |
| Stop the pipeline's step | `\E>x` |  |  | Stops the step that is running. |
| Send the lines to the terminal | `\E>t` |  |  | Runs the selected lines, or the cursor's line, in the terminal used last. |
| Plot the selected numbers | `\E>p` |  |  | Reads the numbers in the selected lines as columns and plots them. |
| Decode the selected bytes as a C struct… | `\E>s` |  |  | Reads the selected hex bytes as a C struct from the project. |
| Send the selection to a Python scratch tab | `\E>y` |  |  | Adds the selection to an untitled Python tab, to run it from there. |
| Send the selection to a MATLAB scratch tab | `\E>m` |  |  | Adds the selection to an untitled MATLAB tab, to run it from there. |
| Compare the selection with the clipboard | `\E>c` |  |  | Compares what is selected with what is on the clipboard. |
| Compare the file with the clipboard | `\E>f` |  |  | Compares the whole file with what is on the clipboard. |
| Mark the selection to compare | `\E>v` |  |  | Remembers the selection, to compare another one with it. |
| Compare the selection with the one marked | `\E>d` |  |  | Compares what is selected with the selection marked before. |

### `\b`: Tab

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Close the tab | `\bd` | `Cmd+W` | `Ctrl+W` or `Ctrl+F4` | Closes the tab in front, after asking about changes not saved. |
| Close the other tabs | `\bc` |  |  | Closes the split's tabs but the one in front, asking about each with changes not saved. |
| Close all tabs | `\bx` |  |  | Closes every tab of the window but the terminals' along the bottom, asking about each with changes not saved. |
| Reopen the closed tab | `\bu` | `Cmd+Shift+T` | `Ctrl+Shift+T` | Opens the file whose tab was closed last again, where its cursor was; again, the one before it. |
| Go to the next tab | `\bn` | `Ctrl+Tab` or `Cmd+Shift+]` | `Ctrl+Tab` or `Ctrl+Shift+]` or `Ctrl+PageDown` | Goes to the tab on the right. |
| Go to the previous tab | `\bp` | `Ctrl+Shift+Tab` or `Cmd+Shift+[` | `Ctrl+Shift+Tab` or `Ctrl+Shift+[` or `Ctrl+PageUp` | Goes to the tab on the left. |
| Go to the last tab | `\bl` | `Cmd+9` | `Ctrl+9` | Goes to the last tab of the split. |
| Go to tab 1 | `\b1` | `Cmd+1` | `Ctrl+1` | Goes to the split's tab 1, counted from the left. |
| Go to tab 2 | `\b2` | `Cmd+2` | `Ctrl+2` | Goes to the split's tab 2, counted from the left. |
| Go to tab 3 | `\b3` | `Cmd+3` | `Ctrl+3` | Goes to the split's tab 3, counted from the left. |
| Go to tab 4 | `\b4` | `Cmd+4` | `Ctrl+4` | Goes to the split's tab 4, counted from the left. |
| Go to tab 5 | `\b5` | `Cmd+5` | `Ctrl+5` | Goes to the split's tab 5, counted from the left. |
| Go to tab 6 | `\b6` | `Cmd+6` | `Ctrl+6` | Goes to the split's tab 6, counted from the left. |
| Go to tab 7 | `\b7` | `Cmd+7` | `Ctrl+7` | Goes to the split's tab 7, counted from the left. |
| Go to tab 8 | `\b8` | `Cmd+8` | `Ctrl+8` | Goes to the split's tab 8, counted from the left. |
| Move the tab left | `\bH` | `Cmd+Option+Shift+[` or `Ctrl+Shift+PageUp` | `Ctrl+Alt+Shift+[` or `Ctrl+Shift+PageUp` | Moves the tab one place to the left. |
| Move the tab right | `\bL` | `Cmd+Option+Shift+]` or `Ctrl+Shift+PageDown` | `Ctrl+Alt+Shift+]` or `Ctrl+Shift+PageDown` | Moves the tab one place to the right. |
| Soft wrap (on or off) | `\bw` | `Option+Z` | `Alt+Z` | Wraps long lines at the view's edge, or lets them run on. |
| Go back | `\bo` | `Ctrl+-` | `Alt+Left` | Goes back to where you were before the last jump. |
| Go forward | `\bi` | `Ctrl+Shift+-` | `Alt+Right` | Goes to the place after this one in the history of where you were. |
| Git: Go to a place in this branch's working set… | `\bWg` |  |  | Lists the places edited on this branch, to go to one. |
| Git: Narrow the tree to this branch's working set (on or off) | `\bWn` |  |  | Shows only the files this branch has worked on in the Files tab. |
| Git: Forget this branch's working set | `\bWf` |  |  | Empties the list of files and places this branch has worked on. |

### `\g`: Git

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Show Git | `\gg` | `Ctrl+Shift+G` | `Ctrl+Shift+G` | Opens the Git tab: changes, commit box, history, branches and stashes. |
| Git: Commit | `\gc` |  |  | Commits what is staged, with a message you write. |
| Git: Amend the last commit | `\gC` |  |  | Changes the last commit: its message, and what is staged goes into it. |
| Git: Push | `\gp` |  |  | Sends the branch's commits to the server. |
| Git: Pull | `\gP` |  |  | Fetches the branch's new commits from the server and takes them in. |
| Git: Fetch | `\gf` |  |  | Fetches new commits from the server without taking them in. |
| Git: Stage the change at the cursor | `\gs` |  |  | Stages only the change at the cursor. |
| Git: Unstage the change at the cursor | `\gu` |  |  | Takes the change at the cursor out of the next commit. |
| Git: Revert the change at the cursor | `\gr` |  |  | Puts the change at the cursor back as the last commit has it. |
| Git: Stage all | `\gA` |  |  | Stages every change. |
| Git: Show the old text of the change at the cursor | `\go` |  |  | Shows, under the change at the cursor, what the last commit had there. |
| Git: Go to the next change | `\g]` | `Option+F5` | `Alt+F5` | Goes to the change after the cursor. |
| Git: Go to the change before | `\g[` | `Option+Shift+F5` | `Alt+Shift+F5` | Goes to the change before the cursor. |
| Show or hide who changed each line (git blame) | `\gb` | `Cmd+Option+B` | `Ctrl+Alt+B` | Shows beside each line who last changed it, when and in which commit. |
| Git: Switch branch… | `\gB` |  |  | Switches to another branch. |
| Git: New branch… | `\gn` |  |  | Makes a branch and switches to it. |
| Git: History of all branches | `\gl` |  |  | Shows the commits of every branch in the history, or only this branch's. |
| Git: The file's history | `\gh` |  |  | Lists the commits that changed the file, through its renames. |
| Git: The history of the lines chosen | `\gH` |  |  | Lists the commits that changed the lines selected. |
| Git: Copy a link to the lines on the server | `\gy` |  |  | Copies a web link to the selected lines at the current commit. |
| Git: Where HEAD has been (reflog)… | `\gL` |  |  | Lists the commits HEAD was at, to get back to one that no branch has. |
| Git: Undo the last git action | `\gU` |  |  | Takes back the last commit, merge, rebase or other git action made here. |
| Git: Fix up a commit with what is staged… | `\gF` |  |  | Commits what is staged as a fixup of an earlier commit. |
| Git: Squash the fixups into their commits (autosquash) | `\ga` |  |  | Folds every fixup commit into the commit it fixes. |
| Git: Absorb staged fixes into their commits… | `\g+` |  |  | Puts each staged change into the earlier commit it belongs to. |
| Git: Compare two versions of the branch, commit by commit… | `\g=` |  |  | Shows what a rebase or amend changed, commit against commit. |
| Git: Build and test two versions in copies… | `\g2b` |  |  | Builds and tests a commit and the files as they are, or two commits, each in a copy of its own, and says how each went. |
| Git: Show the versions built in copies… | `\g2s` |  |  | Shows an earlier build of two versions, which its tab can run again or take away. |
| Git: Save commits as patches… | `\gO` |  |  | Writes commits as patch files that can be mailed. |
| Git: Apply a patch or a mailbox… | `\gI` |  |  | Applies a patch file, or commits the patches of a mailbox. |
| Git: Show all the changes | `\gd` |  |  | Shows every change not committed in one diff. |
| Git: Compare the file with… | `\gD` |  |  | Shows the file against the last commit, or a branch, tag or commit you choose. |
| Git: Merge the file's conflicts | `\gm` |  |  | Opens the merge view on the file's conflicts. |
| Git: Merge another branch… | `\gM` |  |  | Merges another branch into the current one. |
| Git: Stash | `\gz` |  |  | Puts the changes aside and leaves the files as last committed. |
| Git: Pop the latest stash | `\gZ` |  |  | Makes the newest stash's changes again and deletes the stash. |
| Git: Stash including new files | `\g$u` |  |  | Stashes the changes, files git does not follow yet included. |
| Git: Stash, keeping what is staged | `\g$k` |  |  | Stashes what is not staged and leaves the rest as it is. |
| Git: Apply a stash… | `\g$a` |  |  | Makes a stash's changes again and keeps the stash. |
| Git: Pop a stash… | `\g$p` |  |  | Makes a stash's changes again and deletes the stash. |
| Git: Drop a stash… | `\g$d` |  |  | Deletes a stash. |
| Git: Show a stash… | `\g$s` |  |  | Shows what a stash holds as a diff. |
| Git: Force push (with lease) | `\g-p` |  |  | Pushes a branch whose commits were rewritten, unless somebody else pushed to it. |
| Git: Unstage all | `\g-u` |  |  | Takes everything out of the next commit and keeps the changes. |
| Git: Discard the file's changes | `\g-x` |  |  | Throws away the file's changes since the last commit, after asking. |
| Git: Abort the merge, rebase or cherry-pick | `\g-a` |  |  | Gives up the merge, rebase or cherry-pick under way and goes back to where it started. |
| Git: Revert a commit… | `\g-r` |  |  | Takes a commit back with a new one: one chosen from History, or typed. |
| Git: Skip the commit the rebase stopped at | `\g-s` |  |  | Goes on with the rebase, cherry-pick or revert under way without the commit it stopped at, after asking. |
| Git: Delete a branch… | `\g-b` |  |  | Deletes a branch you choose, after asking. |
| Git: Rebase interactively onto… | `\gR` |  |  | Lists the commits to rebase as text, to reorder, squash, reword or drop them. |
| Git: Search the history… | `\g/` |  |  | Finds commits by their message, author or a file they changed. |
| Git: Scan the changes for secrets | `\g!` |  |  | Looks for passwords, keys and tokens in what is staged, or in every change. |
| Git: Is blit's configuration committed and pushed? | `\g.` |  |  | Says whether the folder of blit's configuration has changes not committed or not pushed. |
| Git: Commits that added or removed text… | `\gS` |  |  | Lists the commits that added or removed a text. |
| Git: Commits whose changes match a regular expression… | `\gX` |  |  | Lists the commits with a changed line that matches a regular expression. |
| Git: Search in files at a revision… | `\gx` |  |  | Finds text in the project's files as they were at a commit. |
| Git: New tag… | `\gt` |  |  | Makes a tag at the current commit. |
| Git: New worktree… | `\gw` |  |  | Checks another branch out in a folder of its own. |
| Git: Re-stage the hook's fixes and commit again | `\gk` |  |  | Stages what the commit hook changed and commits again with the same message. |
| Git: Cherry-pick a commit… | `\gi` |  |  | Copies a commit from another branch onto this one: one chosen from a list, or typed. |
| Git: Rebase onto branch… | `\gE` |  |  | Moves the branch's commits onto another branch. |
| Git: Continue the rebase or cherry-pick | `\ge` |  |  | Goes on with the rebase or cherry-pick once its conflicts are resolved. |
| Git: Update the submodules | `\gT` |  |  | Checks the submodules out at the commits the repository wants. |
| Git: Compare the project with… | `\gj` |  |  | Shows the project's files against a branch, a tag or a commit. |
| Git: Browse the files of a commit… | `\g^` |  |  | Opens a commit, branch or tag as a folder beside the project, with nothing checked out. |
| Git: Compare the branch with… | `\gJ` |  |  | Shows what this branch committed since it left another one. |
| Git: Show the commit of the line | `\gW` |  |  | Opens the commit that last changed the cursor's line. |
| Git: Blame the line's commit's parent | `\gN` |  |  | Shows who wrote the line before the commit that last changed it. |
| Git: Diffs in two columns or one | `\gV` |  |  | Switches git's diffs between two columns and one. |
| Git: Edit the hunk, then stage it | `\g~` |  |  | Opens the change at the cursor as a patch to edit, and stages what you leave. |
| Git: Show or hide the merge's common ancestor | `\g\|` |  |  | Shows or hides the lines as they were before either side of the merge changed them. |
| Git: Resolve the simple conflicts | `\gQ` |  |  | Takes each side's changes in the conflicts where the two do not contradict each other. |
| Git: Take all theirs in the merge | `\g<` |  |  | Takes their side for every conflict of the merge tab in front, those settled already too. |
| Git: Take all yours in the merge | `\g>` |  |  | Takes your side for every conflict of the merge tab in front, those settled already too. |
| Git: Stop applying the mailbox (am --abort) | `\gY` |  |  | Stops applying a mailbox of patches and goes back to before it. |
| Show the Git LFS files and locks | `\gKs` |  |  | Lists the files kept in Git LFS and who holds a lock on which. |
| Fetch the Git LFS file | `\gKf` |  |  | Downloads the contents of the file in front from Git LFS. |
| Fetch the Git LFS files | `\gKF` |  |  | Downloads the contents of every file kept in Git LFS. |
| Lock the file (Git LFS) | `\gKl` |  |  | Locks the file on the server, so that nobody else changes it. |
| Unlock the file (Git LFS) | `\gKu` |  |  | Gives up the lock on the file. |
| Show the merge requests (GitLab) | `\gGg` |  |  | Lists the project's open GitLab merge requests. |
| Show the pipelines (GitLab) | `\gGP` |  |  | Lists the project's latest GitLab pipelines and opens one by its jobs. |
| Git: Bisect: start | `\gvs` |  |  | Starts a search for the commit that brought a bug in: asks for a bad commit, then a good one. |
| Git: Bisect: the commit checked out is good | `\gvg` |  |  | Marks the commit checked out as free of the bug, and goes on to the next one to try. |
| Git: Bisect: the commit checked out is bad | `\gvb` |  |  | Marks the commit checked out as having the bug, and goes on to the next one to try. |
| Git: Bisect: skip the commit checked out | `\gvk` |  |  | Leaves out a commit that cannot be tried. |
| Git: Bisect: run a task or a command… | `\gvr` |  |  | Finds the commit that broke something by running a task or command at each step. |
| Git: Bisect: end | `\gve` |  |  | Ends the search and goes back to the branch it started from. |
| Jujutsu: Describe the change | `\g@d` |  |  | Writes the current change's description. |
| Jujutsu: New change | `\g@n` |  |  | Starts a new change on top of the current one. |
| Jujutsu: New change on… | `\g@N` |  |  | Starts a new change on top of a revision you choose. |
| Jujutsu: Edit a change… | `\g@e` |  |  | Makes an earlier change the one being worked on. |
| Jujutsu: Squash the change into its parent | `\g@s` |  |  | Moves the current change's edits into the one before it. |
| Jujutsu: Rebase the change onto… | `\g@r` |  |  | Moves the current change, and those after it, onto another revision. |
| Jujutsu: Abandon a change… | `\g@x` |  |  | Throws a change away; those after it move onto its parent. |
| Jujutsu: Undo | `\g@u` |  |  | Takes back the last Jujutsu operation. |
| Jujutsu: Redo | `\g@U` |  |  | Does again the Jujutsu operation undone last. |
| Jujutsu: Move the bookmark here | `\g@b` |  |  | Moves a bookmark to the current change. |
| Jujutsu: Push the change as a new bookmark | `\g@p` |  |  | Pushes the current change under a bookmark named after it. |
| Jujutsu: Push the bookmarks deleted here | `\g@P` |  |  | Deletes on the server the bookmarks deleted here. |
| Git: Compare the file by its syntax with a commit… | `\gq` |  |  | Compares the file with a commit's version, definition by definition. |
| Git: Review the changes in call order… | `\gGv` |  |  | Lists the functions the branch changed, callers before what they call. |
| Git: Mark a function of the review as reviewed (on or off)… | `\gGV` |  |  | Marks a changed function as reviewed, or takes the mark away. |
| Git: Issues… | `\gGi` |  |  | Lists the repository's open issues and opens one. |
| Git: New issue… | `\gGn` |  |  | Opens a new issue with a title and description you write. |
| Git: Pull requests… | `\gGp` |  |  | Lists the repository's open pull requests, to check out, read, review or merge, with a row for the closed and merged ones. |
| Git: Open a pull request by number… | `\gGN` |  |  | Asks for a pull request's number and opens it in a tab, open, closed or merged. |
| Git: Make a pull request of this branch… | `\gGc` |  |  | Opens a pull request for the current branch, with a title and description you write, pushing the branch first if the server does not have it. |
| CI: Show the runs | `\gGr` |  |  | Lists the latest CI runs of your branch, with a key for all branches and one for the failed runs. |
| CI: Check the workflows (actionlint) | `\gGw` |  |  | Checks the workflow files with `actionlint` and lists what it finds in Problems. |
| CI: Run a workflow's job here (act)… | `\gGj` |  |  | Runs one job of a workflow on this machine, in a container, with `act`. |
| Git: Read the failed CI jobs' logs into Problems | `\gGf` |  |  | Reads the errors in the logs of the branch's failed CI jobs into the Problems tab. |
| Git: Comment on the issue… | `\gGC` |  |  | Writes a comment on the issue in front. |
| Git: Close the issue… | `\gGx` |  |  | Closes the issue, as completed or as not planned. |
| Git: Open the issue again | `\gGo` |  |  | Opens a closed issue again. |
| Git: Comment on the pull request… | `\gGm` |  |  | Writes a comment on the pull request in front. |
| Git: Approve the pull request | `\gGa` |  |  | Approves the pull request in front. |
| Git: Ask for changes to the pull request… | `\gGq` |  |  | Sends a review that asks for changes. |
| Git: Merge the pull request… | `\gGM` |  |  | Merges the pull request: with a merge commit, squashed or rebased. |
| Git: Add a line comment to the pending review… | `\gGl` |  |  | Keeps a comment on the cursor's line for the review you have not sent yet. |
| Git: Send the pending review… | `\gGs` |  |  | Sends the comments kept for the review, with a verdict. |
| Run the CI run's failed jobs again | `\gGR` |  |  | Runs the jobs that failed in the CI run again. |
| CI: Cancel the run | `\gGX` |  |  | Stops the CI run in front. |
| Git: Closed issues… | `\gGI` |  |  | Lists the repository's closed GitHub issues, the most lately changed first; choosing one opens it in a tab. |
| Git: Open an issue by number… | `\gG#` |  |  | Asks for a GitHub issue's number and opens the issue in a tab, open or closed. |
| Git: Open the pull request in the browser | `\gGb` |  |  | Opens the page of the pull request in front, or else of the branch's own, in the browser. |
| Git: Open the issue in the browser | `\gGB` |  |  | Opens the page of the issue in front in the browser. |
| CI: Open the run in the browser | `\gGu` |  |  | Opens the page of the CI run in front, or of the GitLab pipeline, in the browser. |
| Git: Remotes… | `\gGO` |  |  | Lists the repository's remotes and their addresses, to fetch, change, rename or remove one, or add another. |
| Git: Add a remote… | `\gGA` |  |  | Asks for a remote's name and its address, and adds it to the repository. |
| Git: Send patches by mail… | `\gGe` |  |  | Sends the patches in a folder with `git send-email`: it asks who to, and shows who would get them before anything goes. |

### `\c`: Code

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Fixes and refactorings here (code actions) | `\ca` | `Option+Enter` | `Alt+Enter` | Lists the fixes and refactorings the language server offers at the cursor. |
| Rename the symbol… | `\cr` | `F2` | `F2` | Renames the symbol at the cursor everywhere it is used. |
| Format the file, or the selected lines | `\cf` | `Option+Shift+F` | `Alt+Shift+F` | Formats the file, or the lines selected, with the formatter set for its language. |
| Format the lines changed since the last commit | `\cF` |  |  | Formats only the lines that differ from the last commit. |
| Go to the definition | `\cd` | `F12` | `F12` | Goes to where the name at the cursor is defined. |
| Go to the declaration | `\cD` |  |  | Goes to where the name at the cursor is declared. |
| Go to the implementation | `\ci` | `Cmd+F12` | `Ctrl+F12` | Goes to what implements the interface or virtual function at the cursor. |
| Go to the type definition | `\ct` | `Cmd+Shift+F12` | `Ctrl+Shift+F12` | Goes to where the type of what is at the cursor is defined. |
| Find references | `\cR` | `Shift+F12` | `Shift+F12` | Lists every place the name at the cursor is used. |
| Peek the definition | `\cp` | `Option+Shift+F12` | `Alt+Shift+F12` | Shows the definition of the name at the cursor in a box, without leaving the place. |
| Switch between header and source | `\ch` | `Option+F12` | `Alt+F12` | Goes from a C or C++ header to its source file, or back. |
| Go to the test, header or binding file… | `\cT` |  |  | Goes to the test, header, source or binding file that belongs to the one in front. |
| Find the Python name of this C++ | `\cP` |  |  | Lists the Python names the C++ function or class at the cursor is bound to. |
| Show what this is | `\ck` | `Cmd+I` | `Ctrl+I` or `Ctrl+Shift+I` | Shows the type and documentation of what is at the cursor. |
| Show the file's outline | `\co` | `Cmd+Option+O` | `Ctrl+Alt+O` | Lists the file's functions, types and headings, to go to one. |
| Go to a symbol in the project | `\cs` | `Cmd+Option+P` | `Ctrl+Alt+P` | Finds a function, type or variable of the project by its name. |
| Show the calls to this function | `\cc` |  |  | Lists the functions that call the one at the cursor, as a tree. |
| Show the calls from this function | `\cC` |  |  | Lists what the function at the cursor calls, as a tree. |
| Show the assembly beside the file | `\cm` |  |  | Shows the assembly the compiler makes of the file, linked to its lines. |
| Show the file preprocessed beside it | `\cE` |  |  | Shows what the preprocessor makes of the file, linked to its lines. |
| Show the compiler's IR beside the file… | `\cI` |  |  | Shows an intermediate representation of the compiler's, linked to the file's lines. |
| Show the source, its IR and its assembly side by side | `\c3` |  |  | Shows the source, the compiler's IR and the assembly in three linked columns. |
| Show the compiler's syntax tree beside the file… | `\cY` |  |  | Shows the tree the compiler builds of the file, linked to its lines. |
| Show the function's control-flow graph | `\cZf` |  |  | Draws the basic blocks of the function at the cursor and the jumps between them. |
| Show the function's dominator tree | `\cZd` |  |  | Draws the function's dominator tree: which blocks every path to a block goes through. |
| Show the file's call graph | `\cZc` |  |  | Draws which of the file's functions call which. |
| Run the static analyzer on the file | `\cA` |  |  | Runs the compiler's static analyzer on the file in front. |
| Insert a snippet… | `\cn` |  |  | Lists the snippets for the file's language and puts in the one chosen. |
| Document the function (Doxygen, docstring or help block) | `\cM` |  |  | Writes a documentation comment for the function at the cursor, with its parameters to fill in. |
| Calculator… | `\c=` |  |  | Works out an expression with units, number bases and bit operations. |
| Add a calculation (divider, filter, trace, power)… | `\c+` |  |  | Puts a ready-made calculation at the scratchpad page's end, to fill in. |
| Put the scratchpad line's answer in the code… | `\c.` |  |  | Lists the answer each way it can be written, and puts the one you pick in the code. |
| Change the number's base (hex, decimal, binary, octal) | `\cb` |  |  | Writes the number at the cursor in the next base. |
| Change the value here in any form… | `\c#` |  |  | Lists the number at the cursor in every form (bases, integer types, floats) and writes the one chosen. |
| Show the floating-point value here bit by bit | `\c%` |  |  | Opens a tab on the number, hex bytes, register lane or wave value at the cursor: its bits, neighbours, rounding and ULP distance. |
| Fold or unfold the block at the cursor | `\cz` |  |  | Folds the block at the cursor, or unfolds it. |
| Restart the language server | `\cL` |  |  | Stops every language server and starts those the open files need. |
| Restart this file's language server | `\cS` |  |  | Restarts the language server of the file in front. |
| Organize imports | `\cO` |  |  | Sorts the file's imports and removes the unused ones, as its language server does. |
| Fix all in file | `\cu` |  |  | Applies every automatic fix the language server has for the file. |
| Show the language server's log | `\cl` |  |  | Opens the log of the file's language server. |
| Rename the symbol, showing each edit… | `\cv` |  |  | Renames a symbol after showing every edit as a diff, to tick or untick. |
| Code actions, showing each edit first… | `\cV` |  |  | Lists the language server's fixes and refactorings, and shows the edit of each before it is made. |
| Match the other side's signature to this one… | `\cHm` |  |  | Changes the function's other side (header or source) to match the signature here. |
| Match this signature to the other side's… | `\cHt` |  |  | Changes the signature here to match the function's other side. |
| Create the missing declaration or definition… | `\cHc` |  |  | Writes the declaration or the definition that the function at the cursor lacks. |
| List the signatures that do not match… | `\cHl` |  |  | Lists the functions of the file whose declaration and definition differ. |
| Generate getters and setters… | `\cHg` |  |  | Writes getters and setters for fields of the C++ class at the cursor. |
| Preview: make the changes ticked | `\cNm` |  |  | Makes the changes that are ticked in the preview. |
| Preview: tick the change, or untick it | `\cNt` |  |  | Ticks the change at the cursor, or takes its tick away. |
| Preview: tick every change, or none | `\cNa` |  |  | Ticks every change of the preview, or none of them. |
| Refactor… | `\cx` |  |  | Lists the language server's refactorings at the cursor. |
| Show completions | `\cw` | `Ctrl+Space` | `Ctrl+Space` | Lists what can complete the word at the cursor. |
| Show the function's parameters | `\cW` | `Ctrl+Shift+Space` | `Ctrl+Shift+Space` | Shows the parameters of the call at the cursor. |
| Show the supertypes of this type | `\cU` |  |  | Lists the types that the one at the cursor derives from, as a tree. |
| Show the subtypes of this type | `\cJ` |  |  | Lists the types derived from the one at the cursor, as a tree. |
| Show the type hierarchy | `\cy` |  |  | Shows the type at the cursor between its parents and its children. |
| Light the function's exits (on or off) | `\ce` |  |  | Highlights every return, throw and other way out of the function at the cursor. |
| Filter the outline by kind and visibility… | `\cg` |  |  | Chooses which kinds of symbols the outline shows, and whether only public ones. |
| Go to the next read of this name | `\cjr` |  |  | Goes to the next place that reads this variable. |
| Go to the previous read of this name | `\cjR` |  |  | Goes to the place before the cursor that reads this variable. |
| Go to the next write of this name | `\cjw` |  |  | Goes to the next place that writes this variable. |
| Go to the previous write of this name | `\cjW` |  |  | Goes to the place before the cursor that writes this variable. |
| Show a language server's log… | `\cG` |  |  | Opens the log of any running language server. |
| Show the hover in the Docs tab | `\cK` |  |  | Shows the documentation of the name at the cursor in a tab that stays. |
| Run a language server command… | `\cX` |  |  | Lists the commands the file's language servers offer and runs the one chosen. |
| Show the bit fields of the number at the cursor | `\cB` |  |  | Splits the number at the cursor, or the register it is written to, into its named bit fields. |
| Step through the compiler's passes… | `\c>s` |  |  | Shows the compiler's IR after each of its passes, one step at a time. |
| Go to the next pass that changed something | `\c>n` |  |  | Goes to the next compiler pass that changed the code. |
| Go to the previous pass that changed something | `\c>p` |  |  | Goes to the compiler pass before it that changed the code. |
| Compare the IR with another pass's… | `\c>c` |  |  | Shows the difference between the IR after any two compiler passes. |
| Find the pass that added or removed a line… | `\c>/` |  |  | Finds the compiler pass that first added, or last removed, a line with a text in it. |
| Choose the function whose passes are shown… | `\c>f` |  |  | Chooses the function whose compiler passes are shown, or the whole file. |
| Show the lines a pass removed (on or off) | `\c>r` |  |  | Shows the lines the compiler pass took out of the IR, or hides them. |
| Go between a compiler definition and its generated code | `\cQg` |  |  | Goes from a compiler definition to the code generated from it, or back. |
| Show what the compiler definition expands to | `\cQe` |  |  | Shows what a TableGen or GCC machine definition expands to. |
| Go to a compiler definition… | `\cQf` |  |  | Finds an entry of the compiler's definition files by a part of its name. |
| Check the specification | `\c!c` |  |  | Saves the Quint, TLA+ or Alloy file in front and checks it, as it was checked last. |
| Check the specification with… | `\c!w` |  |  | Asks which checker is to check the specification, and what it is to do, then runs it. |
| Show what the specification's check found | `\c!s` |  |  | Shows how each property went, and the steps that break it. |
| Draw the specification's counterexample | `\c!d` |  |  | Draws the steps that break the specification as a diagram, the state where it breaks in red. |
| Write a TLC configuration for this module | `\c!t` |  |  | Writes a first .cfg for a TLA+ module: its Spec, its constants and what look like its invariants. |
| Check a log, trace or waves against the specification | `\c!r` |  |  | Reads a log, a trace or a waveform dump as the steps its steps file says, and shows the first one the specification cannot do. |
| Choose a log, trace or waves to check against the specification… | `\c!R` |  |  | Asks which log, trace or waveform dump is checked, among those open or any other file. |
| Write a steps file for this specification | `\c!m` |  |  | Begins a NAME.steps.toml, which says what in a recorded run is each step of the specification in front. |
| Stop the specification's check | `\c!x` |  |  | Stops the checker that is running. |
| Show the files that change together | `\cqc` |  |  | Lists the files that are often committed together, those with no dependency between them first. |
| Show the dependency structure matrix | `\cqm` |  |  | Shows how many dependencies each layer (or folder) has on each other one, as a table. |
| Check the architecture against its sketch | `\cqa` |  |  | Checks that the project's dependencies follow its layers.toml, or the diagram in its architecture document. |
| Show the architecture's rules | `\cqr` |  |  | Lists what breaks the rules of layers.toml, what each layer uses, and the files in no layer. |
| Save the architecture's baseline | `\cqb` |  |  | Saves the breaks of the rules there are now, so that only new ones are reported. |
| Show what to cut to break the cycles | `\cqx` |  |  | Lists the fewest lines to change so that no layers or files depend on each other in a ring. |
| Show what each module shows to the others | `\cqp` |  |  | Lists the files and names of each module that others use, and those only it uses. |
| Show the refactors | `\cqf` |  |  | Shows each refactor's plan with what is left of its steps, counted as the code changes. |
| Plan a refactor… | `\cqn` |  |  | Writes a plan for a long refactor from where a name is used, a step for each part of the project. |
| Show the hotspot map | `\cqh` |  |  | Shows which files are both large and often changed. |
| Check the docs' code references | `\cqd` |  |  | Finds the paths and names in the project's Markdown that no longer exist in the code. |
| Go to the decision record named here | `\cqg` |  |  | Opens the architecture decision record named at the cursor. |
| Show the code that cites this decision | `\cqC` |  |  | Lists the lines of the project that name the decision record in front. |
| Show the requirements and their tests | `\cqs` |  |  | Lists the requirements in the notes, those no test cites first, with the code that names each. |
| Go to the requirement named here | `\cqR` |  |  | Goes from the requirement a comment names to its note. |
| Show the code that cites this requirement | `\cqt` |  |  | Lists the tests and the code that name the requirement at the cursor. |

### `\C`: C / c++

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Compile this file | `\Cc` |  |  | Compiles the file in front with its own command and lists its problems. |
| Show this file's compile command | `\Cm` |  |  | Shows the command that compiles the file in front. |
| Choose the header's context… | `\Ch` |  |  | Chooses the source file a header is read with, among those that include it. |
| Choose the preprocessor defines… | `\Cd` |  |  | Chooses the set of `-D` flags from `.blit/defines.json` that clangd and "Compile this file" use. |
| Expand the macro here | `\Ce` |  |  | Expands the macro at the cursor one step at a time, in a box. |
| Show the struct's layout | `\Cl` |  |  | Shows the struct at the cursor byte by byte: offsets, sizes and padding. |
| Show the coroutine's frame | `\Cyc` |  |  | Shows what the coroutine at the cursor keeps in its frame, byte by byte. |
| Show the class's virtual tables | `\Cyv` |  |  | Shows each slot of the virtual tables of the class at the cursor, and which function fills it. |
| Show what exceptions add to each function | `\Cye` |  |  | Lists the code and tables that exceptions add to each function of the file. |
| Plan the struct's data layout | `\Cyd` |  |  | Compares ways to lay out the struct at the cursor by how many cache lines the loops that use it bring in. |
| Convert the struct to another layout… | `\Cya` |  |  | Changes the code to lay the struct at the cursor out in another way, after showing every change: its fields in another order, or in several arrays. |
| Show who includes this file | `\Cw` |  |  | Lists the files that include the one in front, directly or through others. |
| Show the file's include tree | `\Ct` |  |  | Shows the headers the file in front includes, as a tree. |
| Show what the new #includes cost | `\C#` |  |  | Estimates, before you save, which translation units the added `#include` lines make longer, and how long those take to compile. |
| Add the missing #include | `\Ca` |  |  | Adds the `#include` that the name at the cursor needs, from clangd's fixes. |
| Remove the unused #includes | `\Cu` |  |  | Deletes the `#include` lines clangd marks as unused. |
| Show the overload's candidates | `\Co` |  |  | Lists the candidates of a failed overload resolution, and why each was not chosen. |
| Apply the compiler's fix | `\Cf` |  |  | Applies the fix the compiler suggested for the problem at the cursor or chosen in Problems. |
| Show the problem's line in the build output | `\Cr` |  |  | Goes to the line of the build's output that the problem was read from. |
| Compare compilers' assembly… | `\Cx` |  |  | Shows two compilers' assembly of the file in front side by side. |
| Add a compiler to the comparison… | `\CX` |  |  | Adds a column with another compiler, or other options, to the assembly comparison. |
| Remove the compiler from the comparison | `\CR` |  |  | Takes a compiler's column out of the assembly comparison. |
| Find the library that defines the undefined symbol | `\Cs` |  |  | Finds which of the build folder's objects and libraries define a symbol the linker could not find. |
| Inspect a binary… | `\Ci` |  |  | Opens a program, library or object file in the inspector: sections, symbols, strings, sizes and more. |
| Show a tab of the binary inspector… | `\C,` |  |  | Lists what the inspector shows of the program, library or object file in front, to pick one. |
| Work out checksums… | `\CK` |  |  | Works out a file's checksums (CRC, MD5, SHA) and checks the ones it holds. |
| Look inside the file… | `\CN` |  |  | Lists what a file holds inside it: images, archives, file systems, compressed parts. |
| Browse the files inside an image… | `\CQ` |  |  | Opens what a disk, flash or filesystem image or an archive holds as a folder beside the project. |
| List the parts (SBOM)… | `\CW` |  |  | Lists the third-party parts found in a binary, with their versions (an SBOM). |
| Compare two builds' sizes… | `\CI` |  |  | Compares a program with an earlier build, a commit or a file, and lists each section whose size changed and each symbol that changed, in size or in its bytes. |
| Check the ABI against an earlier commit… | `\CE` |  |  | Builds the project, then says what changed in a library's or program's binary interface since an earlier build or commit. |
| Check the ABI against another build… | `\CY` |  |  | Says what changed in a library's or program's binary interface since an earlier build, a commit or a file. |
| Show CMake's cache | `\Ck` |  |  | Shows the active configuration's CMake cache as a table, where a value can be changed. |
| Show the CMake variable's value | `\Cv` |  |  | Shows the value CMake's cache holds for the variable at the cursor. |
| Work out the generator expression | `\Cg` |  |  | Works out the CMake `$<...>` expression at the cursor for the active configuration. |
| Show the CMake targets and their sources | `\CT` |  |  | Lists each CMake target's sources, with its type and what it makes. |
| Debug the CMake configure | `\CD` |  |  | Runs CMake's configure under its own debugger, with breakpoints in `CMakeLists.txt`. |
| Analyze the throughput of the selected instructions (llvm-mca) | `\CM` |  |  | Estimates cycles, throughput and port use of the selected instructions with `llvm-mca`, in the assembly beside a file or in an assembly file. |
| Add this file to a CMake target… | `\CA` |  |  | Adds the file in front to the sources of a CMake target you choose, in the nearest `CMakeLists.txt`. |
| Install the Conan dependencies | `\Cn` |  |  | Runs `conan install` for the project. |
| Lay a C struct over the bytes… | `\Cb` |  |  | Reads a hex view's bytes as a C struct, its fields coloured and listed with their values. |
| Take the struct off the bytes | `\CB` |  |  | Takes away the struct laid over a hex view's bytes. |
| Change the compiler's options for the assembly… | `\Cq` |  |  | Changes the options added to the file's own in every view that compiles it: assembly, IR, passes, loops, layouts. |
| Show the assembly's names mangled or demangled | `\Cz` |  |  | Switches the assembly tab between mangled and demangled C++ names. |
| Show the IR's debug information (on or off) | `\CZ` |  |  | Shows or hides the debug information in the compiler's IR. |
| Run the static analyzer on the project | `\CS` |  |  | Runs the compiler's static analyzer on every file of the compile database. |
| Compare the sizes with an earlier build… | `\CC` |  |  | Shows which functions and objects grew or shrank against an earlier build of the program, a commit or a file. |
| Show vcpkg's state | `\CV` |  |  | Lists the packages `vcpkg.json` asks for beside what each build folder has installed. |
| Show the C++ module graph | `\CU` |  |  | Draws which C++20 modules import which. |
| Go to the imported module | `\CO` |  |  | Opens the interface unit of the C++20 module imported at the cursor. |
| Build with profile-guided optimization (PGO, BOLT) | `\CP` |  |  | Builds the program with a profile of its own run (PGO, then BOLT) and times it against the plain build. |
| Chain-load a preset's toolchain through vcpkg… | `\CL` |  |  | Makes a CMake preset that keeps a cross compiler's toolchain file and has vcpkg load it. |
| Read the optimisation remarks… | `\Cp` |  |  | Marks loops from the optimization remark files a build wrote. |
| Explain the file's loops (on or off) | `\Cj` |  |  | Says after each loop whether the compiler vectorized it and, if not, why. |
| Mark the fields threads share a cache line on (on or off) | `\CJ` |  |  | Marks struct fields that different threads write on one cache line, which slows both down. |
| Fuzz a target… | `\CF` |  |  | Runs one of the project's libFuzzer targets and lists each input that crashed it. |
| Debug a fuzzing crash… | `\CG` |  |  | Runs a fuzz target in the debugger on an input that crashed it. |
| Show the C++ written out plainly beside the file | `\CHw` |  |  | Shows a C++ file with what it leaves unsaid written out: types, conversions, calls the compiler adds. |
| Write the C++ out as another compiler reads it | `\CHo` |  |  | Shows the plain C++ beside the file as the other compiler (GCC or Clang) reads it. |
| Show why a concept or requires failed | `\CHc` |  |  | Shows the constraint that failed at the cursor's line as a tree of its parts. |

### `\r`: Run / build

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Write compile_commands.json from Bazel | `\rZ` |  |  | Asks Bazel how each file is compiled, and writes it down for other programs. |
| Build the project | `\rb` |  |  | Builds the project with the active configuration. |
| Build the target of the file in front | `\rH` |  |  | Builds the CMake or Meson target that compiles the file you are in, and nothing else. |
| Run the chosen task | `\rB` | `Cmd+Shift+B` | `Ctrl+Shift+B` | Runs the task chosen in the Build tab. |
| Stop the build | `\rs` | `Cmd+.` | `Ctrl+.` | Stops the build or run under way. |
| Stop a running task… | `\rq` |  |  | Lists the running tasks and stops one. |
| Show Build | `\rl` | `Cmd+Shift+U` | `Ctrl+Shift+U` | Opens the Build tab: tasks, their output and problems. |
| Rerun a task when files change… | `\rA` |  |  | Runs a task again each time one of the files you name changes. |
| Stop rerunning a task when files change… | `\rX` |  |  | Ends the reruns of a task on file changes. |
| Build in a clean environment | `\rk` |  |  | Builds a fresh copy of the project, without your own settings and tools. |
| Run a task in a clean environment… | `\rK` |  |  | Runs a task in a fresh copy of the project, without your own settings and tools. |
| Choose the CMake configuration… | `\rc` |  |  | Chooses which CMake build folder or preset is built. |
| Choose the Spack environment… | `\rY` |  |  | Picks which Spack environment the project's builds use, or none. |
| Edit the run configurations | `\re` |  |  | Opens the file with the programs, arguments and boards that can be run. |
| Run with arguments… | `\ra` |  |  | Runs the program once with other arguments. |
| Run the tests | `\rt` |  |  | Runs all of the project's tests. |
| Run the test at the cursor | `\rT` |  |  | Runs the test the cursor is in. |
| Run the tests in this file | `\rI` |  |  | Runs every test of the file in front. |
| Run the tests in this class | `\rQ` |  |  | Runs the tests of the class the cursor is in: a Python class, a C++ suite or fixture, a Rust module, a testify suite, a describe. |
| Run the failed tests again | `\rf` |  |  | Runs only the tests that failed in the last run. |
| Run the tests the change touches | `\rg` |  |  | Runs the tests that the changes since the last commit can affect. |
| Run mutation testing (mutmut, mull) | `\rm` |  |  | Changes the code in small ways and shows which changes no test notices. |
| Show a mutation report (Stryker, mull) | `\rM` |  |  | Shows which mutations of the code no test noticed, from a report. |
| Run the test many times… | `\ru` |  |  | Runs one test, or the program F5 debugs, again and again: one at a time, many at once or under `rr`. What fails is kept to run again, debug or replay. |
| Go to the line where the test failed | `\rO` |  |  | Opens the file at the line where the failed test stopped. |
| Show the test's failure | `\rF` |  |  | Shows what a failed test expected beside what it got. |
| Review the changed expected files | `\rEe` |  |  | Shows how the tests' output differs from their expected files, to accept or reject each change. |
| Accept this expected change | `\rEy` |  |  | Writes this expected file with what the test gave. |
| Reject this expected change | `\rEn` |  |  | Keeps the expected file as it was. |
| Accept every expected change | `\rEa` |  |  | Writes every changed expected file with what the tests gave. |
| Reject every expected change | `\rEr` |  |  | Keeps all expected files as they were. |
| Undo the last expected change | `\rEu` |  |  | Takes back the last change accepted or rejected. |
| Run the tests with coverage | `\rv` |  |  | Runs the tests and marks the lines they ran. |
| Show or hide coverage | `\rV` |  |  | Marks the lines the tests ran, or takes the marks away. |
| Show Tests | `\rx` | `Cmd+Shift+J` | `Ctrl+Shift+J` | Opens the Tests tab: every test, how it went and its output. |
| Open the last run's waves | `\rw` |  |  | Opens the waves the last simulation wrote. |
| Look for build systems again | `\rr` |  |  | Looks for the project's build files again. |
| Slurm: Submit the file as a job | `\rj` |  |  | Submits the file in front to Slurm. |
| Run the cell (# %%) | `\rn` |  |  | Runs the cell the cursor is in and goes to the next one. |
| Run all the cells | `\rN` |  |  | Runs every cell of the notebook or note, in order. |
| Read test results from a JUnit report… | `\rJ` |  |  | Shows the results in a JUnit XML file in the Tests tab. |
| Test on each save | `\rS` |  |  | Runs the tests each time a file is saved, or stops doing so. |
| Load coverage from a file… | `\rC` |  |  | Shows the coverage in a file made elsewhere, such as an lcov or Cobertura report. |
| Look for the tests again | `\rR` |  |  | Asks the test tools for the project's tests again. |
| Show the test's waves | `\rW` |  |  | Opens the waves that show how a formal check failed. |
| Locate the fault (each test alone, with coverage) | `\rL` |  |  | Finds the lines most likely at fault, from which tests run them. |
| Show the lines only this test runs… | `\ro` |  |  | Compares what one test runs with what another one, or all others, run. |
| Show the property-based tests' statistics | `\rh` |  |  | Shows what cases Hypothesis or another property-based tool tried. |
| Replay the property's failing case | `\rpr` |  |  | Runs the property test at the cursor on only the case that failed. |
| Debug the property's failing case | `\rpd` |  |  | Runs the case that failed the property test under the debugger. |
| Save the failing case as an example | `\rpe` |  |  | Writes the failing case above the Hypothesis test as an @example, so that every run tries it. |
| Show the tests' fixtures | `\ry` |  |  | Draws what the tests need set up first, with each fixture's scope, uses and time. |
| Reduce this failure… | `\rz` |  |  | Makes the file as small as it can be while a command still fails the same way. |
| Build the document (LaTeX or Typst) | `\rd` |  |  | Builds the LaTeX or Typst document and lists its errors. |
| Show the place in the PDF (SyncTeX) | `\rP` |  |  | Shows the cursor's line in the finished PDF. |
| Show the recent runs | `\ri` |  |  | Lists the last builds, tests, sweeps, checks and other runs, and how each ended. |
| Filter the recent runs… | `\r/` |  |  | Lists only the runs that match a line such as `status == failed and commit == HEAD`. |
| Clean up the files of finished runs… | `\r-` |  |  | Shows what the files of finished runs take, and deletes those you choose; the runs stay listed. |
| What changed since the last commit | `\rD` |  |  | Compares tests, benchmarks and sizes with the last commit's. |
| What changed since a commit… | `\rG` |  |  | Compares tests, benchmarks and sizes with those of a commit you choose. |

### `\y`: Python

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Show the Python packages | `\yp` |  |  | Lists the packages the project's Python has installed. |
| Add the import's package to the project | `\ya` |  |  | Adds the package imported on this line to the project's dependencies. |
| Remove the Python package | `\yx` |  |  | Takes the package on the cursor's line in the Packages tab out of the project. |
| Install the locked Python packages | `\yu` |  |  | Installs the versions the project's lock file has. |
| Build the Python package | `\yb` |  |  | Builds the project's wheel and source package. |
| Show what is in the wheel | `\yw` |  |  | Shows the files and metadata in a built Python package. |
| Go to the pytest fixture | `\yf` |  |  | Goes to where the pytest fixture at the cursor is defined. |
| Strip notebook outputs in commits | `\ys` |  |  | Has git leave notebooks' outputs out of commits. |
| Open the Python console | `\yc` |  |  | Opens the project's Python in a tab, to type code in. |
| Show the Python console's variables | `\yv` |  |  | Lists the variables of the Python console. |
| Open the plot in the browser | `\yo` |  |  | Opens a Plotly, Bokeh or Altair plot live in the browser. |
| Choose the project's Python… | `\yi` |  |  | Chooses which Python the project uses. |
| Find the project's Python again | `\yr` |  |  | Looks for the project's Python again, after an environment was made or moved. |
| Annotate the Cython file (cython -a) | `\yC` |  |  | Shows which lines of the Cython file call into Python, and the C code made of each. |
| Show a Python program's asyncio tasks… | `\yA` |  |  | Shows what each asyncio task of a running Python program waits for. |
| Check the Python environment | `\ye` |  |  | Lists what cannot work in the project's Python packages, with the command that fixes each. |
| Time a Python import… | `\ym` |  |  | Times what importing a Python module loads, and shows the slowest parts. |
| Check the project's types | `\yy` |  |  | Runs each type checker the project is set up for (ty, mypy, pyright) over all of it, its errors in Problems. |
| Show the Python import graph | `\yI` |  |  | Draws which of the project's Python modules import which. |
| Time each line of a Python program (line_profiler) | `\yt` |  |  | Runs the program and shows each line's time beside its number. |
| Trace a Python program's calls (VizTracer) | `\yT` |  |  | Runs the program and shows every call on a timeline. |
| Show what a Python program's threads wait for (the interpreter lock) | `\yl` |  |  | Runs the program and shows how long each thread waited, and for what. |
| Show what a Python program keeps, and its reference cycles | `\yk` |  |  | Runs the program and lists what is still held in memory when it ends. |
| Try a regular expression (Python's re)… | `\yR` |  |  | Tries a pattern with Python's `re` on the selection or the file. |
| Quantize a filter from SciPy… | `\yq` |  |  | Rounds a filter the Python script makes to a number format, and writes it as C, Verilog or VHDL. |

### `\N`: Notes, documents

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Open the notes | `\NN` |  |  | Opens the Notes window on your notes folder. |
| Notes folders… | `\NO` |  |  | Lists the folders of notes that are open, to say what each is allowed or take one out. |
| Add a folder of notes… | `\NA` |  |  | Opens another folder beside your notes, under a name that links to its notes use. |
| New note… | `\Nn` |  |  | Asks for a name and makes a note with that name as its heading. |
| Find in notes… | `\Nf` |  |  | Finds text in all your notes. |
| Insert a link to a note… | `\Nl` |  |  | Puts in a link to a note you choose. |
| New note from a template… | `\NT` |  |  | Makes a new note from one of the notes folder's templates. |
| Open today's note | `\Nd` |  |  | Opens the daily note for today, and makes it the first time. |
| Open the daily note before | `\N[` |  |  | Opens the nearest daily note before the one in front. |
| Open the daily note after | `\N]` |  |  | Opens the nearest daily note after the one in front. |
| Show the open tasks in notes… | `\Na` |  |  | Lists every task not yet ticked in all notes, by when it is due. |
| Show notes as a table… | `\NV` |  |  | Lists notes, tasks or headings with their properties in columns, to sort, filter, group and change there. |
| Show this note's outline as a table | `\NU` |  |  | Lists the note's headings with their properties in columns, to change there. |
| Show the tasks on a time grid | `\NG` |  |  | Shows the notes' tasks by day and hour, a week side by side. |
| Move the task or section to another note… | `\Ns` |  |  | Moves what is at the cursor to a note you pick, and mends the links to it. |
| Archive the task or section | `\Nz` |  |  | Moves what is at the cursor to the note's archive, and mends the links to it. |
| Show the project board | `\NB` |  |  | Shows TODO comments and notes' tasks as cards in columns, moved by keyboard, with the decision records beside them. |
| Tick the task on this line | `\Nx` |  |  | Ticks the task on the cursor's line, or takes the tick away. |
| Live note editing (on or off) | `\Nw` |  |  | Shows a note finished as you edit it, all but the cursor's line, or as it is written. |
| Indent the list item | `\N>` |  |  | Moves the list item and what is under it one level in. |
| Outdent the list item | `\N<` |  |  | Moves the list item and what is under it one level out. |
| Move the list item up | `\Nk` |  |  | Swaps the list item and what is under it with the item above. |
| Move the list item down | `\Nj` |  |  | Swaps the list item and what is under it with the item below. |
| Go to the next table cell | `\N.` |  |  | Goes to the next cell of the note's table, and makes a new row after the last. |
| Go to the table cell before | `\N,` |  |  | Goes to the cell before in the note's table. |
| Review the cards in notes | `\Nq` |  |  | Asks the cards due today, and spaces each one's next time by how well you knew it. |
| Capture a note… | `\Nc` |  |  | Adds a line to `Inbox.md` without leaving the code, with a link to where you are. |
| Move this comment to a note… | `\Nm` |  |  | Puts the comment's text in a note you pick, and leaves only a link to it in the code. |
| Copy this comment to a note… | `\Ny` |  |  | Puts the comment's text in a note you pick, and a link to it under the comment. |
| Write the note's code to its files | `\NMw` |  |  | Writes the note's code blocks to the source files they name, and asks before it writes over one that was edited. |
| Bring edits back to the note | `\NMb` |  |  | Puts what was edited in the source files a note writes back in the note's code blocks. |
| Go between the note and its source file | `\NMg` |  |  | Goes from a line of the note's code to that line of the file it is written to, or back. |
| Follow the link to a note | `\Ng` |  |  | Opens the note, and the heading, that the link at the cursor names. |
| Peek at the linked note | `\Np` |  |  | Shows the linked note in a box without leaving the text. |
| Copy a link to this block | `\NL` |  |  | Copies a link to the note's paragraph, list item or table at the cursor. |
| Show the links to this note | `\Nb` |  |  | Lists the notes that link to the one in front, and those that name it without a link. |
| Show the notes about this place | `\No` |  |  | Lists the notes about the code or page you are at in the side panel. |
| Show the notes' tags | `\Nt` |  |  | Shows every tag as a tree, with how many notes have each. |
| Check the notes for problems | `\NC` |  |  | Lists broken links, notes nothing links to and the like, with what would fix each. |
| Insert or update the table of contents | `\Nu` |  |  | Lists the Markdown file's headings below the cursor as links, or brings the list it has up to date. |
| Copy a link to this heading | `\NY` |  |  | Copies a Markdown link to the heading the cursor is at or under. |
| Insert a citation… | `\Ni` |  |  | Puts in a citation from the bibliography, found by author, title or key. |
| Paste the picture and link it | `\Nv` |  |  | Saves the clipboard's picture beside the note and puts in a link to it. |
| Embed a live result… | `\NR` |  |  | Puts a build, test run, plot or waveform in the note, which shows the newest run. |
| Freeze a live result at a run… | `\NF` |  |  | Keeps the embedded result at the cursor on one run you pick. |
| Edit this note's properties… | `\NE` |  |  | Shows what the note's front matter says as fields, to change, add to or take out. |
| Insert a query of the notes… | `\NQ` |  |  | Puts a list of matching notes or tasks in the note, which keeps itself current. |
| Export to PDF | `\Ne` |  |  | Writes the Markdown file or note in front as a PDF beside it, or as one of its own profiles says if it has any. |
| Export to HTML | `\N5` |  |  | Writes the Markdown file or note in front as one HTML page beside it, and leaves the document unchanged. |
| Export the note as a Jupyter notebook… | `\NX` |  |  | Writes the note as a `.ipynb`: its text, its cells and what they gave. |
| Import a Jupyter notebook as a note… | `\NJ` |  |  | Makes a note of the notebook in front, or of one you choose: its text, its cells and what they gave, in order. |
| Export with a profile… | `\NW` |  |  | Exports the Markdown in front as one of its own profiles says (PDF or HTML, parts left out, a template), or makes a new one. |
| Start or continue the runbook | `\NSs` |  |  | Begins a run of the checklist in front as a note of its own, or goes on with one at its next step. |
| Do the runbook's next step | `\NSn` |  |  | Runs the step's code, or asks what came out of one done by hand, and writes who, when and what under it. |
| Skip the runbook's step… | `\NSk` |  |  | Asks why, and goes on to the next step of the run. |
| Mark the runbook's step as failed… | `\NSf` |  |  | Asks what went wrong and writes it down; the step stays the next one. |
| Save the PDF passage to its note | `\Nh` |  |  | Adds the text chosen in the PDF to the PDF's note as a quote with a link back. |
| Save the PDF passage to a note… | `\NH` |  |  | Adds the text chosen in the PDF to a note you pick, where the next ones go too. |
| Show two PDF pages side by side | `\N2` |  |  | Shows the PDF's pages in pairs, or one under another again. |
| Pin the PDF page beside the others | `\NP` |  |  | Keeps the page on show in the tab's right half while the others go on beside it, or lets it go. |
| Rename or move this note… | `\Nr` |  |  | Renames or moves the note in front and rewrites every link to it. |

### `\n`: Notebook / cells

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Run the cell and stay | `\ns` |  |  | Runs the cell and keeps the cursor in it. |
| Run the cell and insert one below | `\nI` |  |  | Runs the cell and adds an empty one below it. |
| Run the cells above | `\na` |  |  | Runs every cell above the cursor's. |
| Run the cell and those below | `\nb` |  |  | Runs the cell and every one below it. |
| Run the cell in a kernel (# %%) | `\nr` |  |  | Runs the script's cell in a kernel of its own and shows its output. |
| Debug the cell | `\nB` |  |  | Runs the cell under the debugger, which stops at the breakpoints in its lines. |
| Insert a cell above | `\nO` |  |  | Adds an empty cell above. |
| Insert a cell below | `\no` |  |  | Adds an empty cell below. |
| Delete the cell | `\nd` |  |  | Deletes the cell and keeps its text on the clipboard. |
| Move the cell up | `\nK` |  |  | Moves the cell above the one before it. |
| Move the cell down | `\nJ` |  |  | Moves the cell below the next one. |
| Split the cell at the cursor | `\nS` |  |  | Splits the cell in two at the cursor. |
| Merge the cell with the next | `\nm` |  |  | Joins the cell with the one below it. |
| Make the cell code | `\ny` |  |  | Turns the cell into code. |
| Make the cell Markdown | `\nM` |  |  | Turns the cell into text, with its lines as Markdown. |
| Go to the next cell | `\nj` |  |  | Goes to the next cell. |
| Go to the previous cell | `\nk` |  |  | Goes to the cell before. |
| Go to a cell… | `\nG` |  |  | Lists the cells and the headings of a notebook or a script with cells, to go to one. |
| Clear the cell's outputs | `\nc` |  |  | Deletes the cell's output. |
| Clear all the outputs | `\nC` |  |  | Deletes every output of the notebook. |
| Open the cell's outputs in the browser | `\nw` |  |  | Opens the cell's output as a web page. |
| Save the notebook as an HTML page | `\nh` |  |  | Writes every cell and its outputs to one HTML file beside the notebook. |
| Pin the cell's output | `\nH` |  |  | Keeps what the cell at the cursor gave (text, errors, tables, formulas, pictures), in a notebook, a # %% file or a note, to compare with later runs. Its first line then says whether it still gives the same. Pins are kept by blit, not in the file, and are there after a restart. |
| Compare the cell's output with the pinned one | `\nD` |  |  | Shows, in a tab beside, what the cell at the cursor gives now against its last pin: changed lines, pictures side by side, the code changed since. It follows each run. Left and Right go to the file's other pins, Return to the cell, X unpins. |
| Unpin the cell's output | `\nX` |  |  | Lets go of the last pin of the cell at the cursor, or of the one on show in the comparison. |
| Make the number a slider | `\nl` |  |  | Gives the number that the cursor's line gives a name (n = 5) a range in a comment (# @slider 0..10), which draws a slider after the line. Moving it writes the number and runs the cell again. In a notebook, a # %% file and a note. |
| Move the slider up | `\n>` |  |  | Moves the slider on the cursor's line, else the first of its cell, up a step and runs the cell again. |
| Move the slider down | `\n<` |  |  | Moves the slider on the cursor's line, else the first of its cell, down a step and runs the cell again. |
| Interrupt the kernel | `\ni` |  |  | Stops the cell that is running. |
| Answer the cell's input() | `\nq` |  |  | Puts the keyboard in the box where the cell that is running asks for a line. |
| Restart the kernel | `\nR` |  |  | Ends the kernel and starts it again with nothing defined. |
| Show each cell's time and memory | `\nT` |  |  | Lists the notebook's or the note's cells with the time and memory each took, and the run before. |
| Show the kernels kept running | `\nL` |  |  | Lists the kernels that go on without blit, here and on connected machines, to join or end one. |
| Show the value at the cursor | `\nv` |  |  | Shows the value at the cursor in the Inspector or a table: an array, data frame, picture or object, or a SQL cell's rows. |
| Show the notebook's variables | `\nV` |  |  | Lists the variables the kernel of the notebook, or of the note's cell, holds. |
| Run the stale cells | `\nx` |  |  | Runs the cells whose code, or what they use, changed since they last ran, and passes over the rest. |
| Gather the code for this output | `\ng` |  |  | Collects the statements that a result came from into one script. |
| Show the values beside the function (projection boxes) | `\np` |  |  | Shows the values each line of the Python function sets, for an example call. |
| Wrap the lines in variants | `\nu` |  |  | Makes a second, commented-out version of the selected lines, to switch between. |
| Switch the variant… | `\nU` |  |  | Chooses which of a block's alternative versions runs; the others are commented out. |
| Where did this file come from? | `\nW` |  |  | Says which run wrote the file, what that run read, and what has changed since. |
| Plot the array at the cursor | `\nP` |  |  | Plots the array at the cursor. |
| Compare two live arrays… | `\nA` |  |  | Compares two arrays that a kernel or a paused Python program holds, and shows where they differ. |
| Choose the notebook's kernel… | `\nE` |  |  | Chooses the kernel that runs the notebook's cells, or the note's of the language at the cursor. |
| Open a folder of arrays (Zarr)… | `\nz` |  |  | Shows the arrays in a Zarr folder. |
| Show the array's chunks and compression | `\nZ` |  |  | Shows how an array is stored in its file: its chunks, compression and size. |
| Save the rows shown as CSV… | `\nf` |  |  | Saves a table's rows as they are sorted and filtered, without its hidden columns. |
| Group the table's rows by this column | `\nF` |  |  | Opens a table of each value, how many rows have it and the sums of the number columns. |
| Open TensorBoard's logs… | `\nt` |  |  | Plots the training runs in a folder of TensorBoard logs. |

### `\d`: Debug

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Start or continue debugging | `\dd` | `F5` | `F5` | Starts the program in the debugger, or lets a stopped one run on. |
| Stop debugging | `\dq` | `Shift+F5` | `Shift+F5` | Ends the debugging session. |
| Restart debugging | `\dr` | `Cmd+Shift+F5` | `Ctrl+Shift+F5` | Ends the program and starts it again in the debugger. |
| Pause the program being debugged | `\dp` | `F6` | `F6` | Stops the running program where it is. |
| Add or remove a breakpoint | `\db` | `F9` | `F9` | Puts a breakpoint on the cursor's line, or takes it away. |
| Set a breakpoint's condition and hit count… | `\dB` | `Shift+F9` | `Shift+F9` | Has a breakpoint stop only when a condition holds, or after a number of hits. |
| Enable or disable the breakpoint | `\dE` |  |  | Turns the breakpoint on the cursor's line off without removing it, or on again. |
| Add a conditional breakpoint… | `\dh` |  |  | Puts a breakpoint on the cursor's line that stops only when a condition holds. |
| Add a logpoint… | `\de` |  |  | Prints a message each time the cursor's line is reached, without stopping. |
| Go to the next breakpoint | `\d]` |  |  | Moves to the file's next breakpoint, and from the last one to the first. |
| Go to the previous breakpoint | `\d[` |  |  | Moves to the file's breakpoint before this one, and from the first one to the last. |
| Disable every breakpoint (or enable them) | `\dQ` |  |  | Turns all breakpoints off without removing them, or on again. |
| Remove every breakpoint | `\dZ` |  |  | Takes away all breakpoints. |
| Break at a function… | `\df` |  |  | Stops each time the function you name is called. |
| Step over | `\dn` | `F10` | `F10` | Runs this line and stops at the next one. |
| Step into | `\di` | `F7` or `F11` | `F11` or `F7` | Goes into the function called on this line. |
| Step out | `\do` | `Shift+F11` | `Shift+F11` | Runs until this function returns. |
| Step to the next clock edge | `\d>` |  |  | Runs the simulation to the next clock edge of the process it is stopped in. |
| Run to the cursor | `\dc` | `Ctrl+F10` | `Ctrl+F10` | Runs on to the cursor's line and stops there. |
| Jump to the cursor's line | `\dj` |  |  | Moves the program to the cursor's line without running what is between. |
| Evaluate an expression while stopped… | `\dx` | `Cmd+Shift+Y` | `Ctrl+Shift+Y` | Works out an expression in the stopped program. |
| Show the debug console | `\dC` | `Cmd+Option+Y` | `Ctrl+Alt+Y` | Opens the console that shows the program's output and takes the debugger's commands. |
| Show Debug | `\dv` | `Cmd+Shift+D` | `Ctrl+Shift+D` | Opens the Debug tab: threads, variables, watches and breakpoints. |
| Show the disassembly | `\da` |  |  | Shows the machine code around the line where the program stopped. |
| Show memory at… | `\dm` |  |  | Shows the memory at an address, or where an expression points. |
| Watch live… | `\dw` |  |  | Adds a variable to the list that is read while the board runs. |
| Probe this (its value beside the code while the board runs) | `\dl` |  |  | Shows the value of the variable at the cursor beside the code, read while the board runs. |
| Remove the probes | `\du` |  |  | Takes away all values shown beside the code while the board runs. |
| Attach the debugger to a process… | `\dA` |  |  | Attaches the debugger to a running process chosen from a list. |
| Debug a core file… | `\dk` |  |  | Opens a program's core file at the point where it crashed. |
| Debug the test at the cursor | `\dt` |  |  | Runs the test at the cursor in the debugger. |
| Show the threads by stack and their locks | `\dT` |  |  | Shows the program's threads grouped by what they are doing, and the locks they wait on. |
| Debug Python and native together | `\dN` |  |  | Debugs a Python program and its C or C++ extensions in one session. |
| Show the signals the debugger stops at | `\ds` |  |  | Lists the signals the program can get, and whether the debugger stops at each. |
| Stop at sanitizer reports (on or off) | `\dS` |  |  | Has the debugger stop where a sanitizer reports an error. |
| Hold the other threads while stepping (on or off) | `\dz` |  |  | Has steps run only the thread on show, with the others held. |
| Run the program under Valgrind's memcheck | `\dV` |  |  | Runs the program under Valgrind and lists its memory errors and leaks in Problems. |
| Run the program under a Valgrind tool… | `\d*` |  |  | Asks which of Valgrind's tools looks for errors: memcheck, helgrind or DRD. |
| Save the debug state as a bundle to share… | `\dX` |  |  | Saves the threads, variables and source of this stop in one file that another blit can open. |
| Open a debug bundle… | `\d<` |  |  | Opens a debug state somebody saved: its threads, frames, variables and source. |
| Stop at the first NaN (on or off) | `\dF` |  |  | Has the next sessions stop where a floating-point operation first makes a NaN or overflows. |
| Record the program with rr | `\dRr` |  |  | Records a run of the program with `rr`, to debug it forwards and backwards later. |
| Replay an rr recording… | `\dRp` |  |  | Debugs a recording made with `rr`, the same run every time. |
| Record the firmware under QEMU | `\dRq` |  |  | Runs the firmware in QEMU and records the run, to debug it later. |
| Replay a QEMU recording… | `\dRQ` |  |  | Debugs a recorded QEMU run again, which goes exactly as it went. |
| Debug the firmware under QEMU… | `\dRd` |  |  | Starts the firmware in QEMU and debugs it there. |
| Step back (rr) | `\dRn` | `Shift+F10` | `Shift+F10` | Steps back one line. |
| Step back into (rr) | `\dRi` | `Shift+F7` | `Shift+F7` | Steps backwards into the last function called. |
| Step back out of the function (rr) | `\dRo` | `Ctrl+Shift+F11` | `Ctrl+Shift+F11` | Goes back to where the function was called. |
| Continue backwards (rr) | `\dRc` | `Ctrl+Shift+F5` | `Ctrl+F5` | Runs backwards to the last breakpoint before this point. |
| Record the run from here, to step back (on or off) | `\dRh` |  |  | Has the debugger record from here on, so that you can step back to this point. |
| Where did this value come from? | `\dRw` |  |  | Goes back to the line that last wrote the variable at the cursor. |
| Run the logpoint over the whole recording | `\dRl` |  |  | Reads the logpoint's expressions at each of its hits in the whole recording. |
| Open the logpoint's hits as a table | `\dRt` |  |  | Shows what the logpoint read at each hit as a table that can be plotted. |
| Attach debugpy to a Python process… | `\dy` |  |  | Attaches the debugger to a running Python process. |
| Attach to debugpy listening… | `\dY` |  |  | Connects to a Python program that waits for a debugger on a port. |
| Attach the native debugger to the Python program | `\dP` |  |  | Attaches a native debugger to the Python process being debugged, for its C and C++ code. |
| Show the disassembly at… | `\dD` |  |  | Shows the machine code at an address, a function or what an expression points to. |
| Open a crash… | `\dK` |  |  | Lists the system's crash reports and opens one with its stack in the Problems tab. |
| Show the array at the cursor as a picture | `\dI` |  |  | Shows the array at the cursor as an image, in the Inspector. |
| Show the value at the cursor in its own view | `\dJ` |  |  | Shows the value at the cursor whole, with what its pointers point at. |
| Show the value at the cursor as a graph of its links | `\dG` |  |  | Draws the linked list, tree or graph that the value at the cursor points into. |
| Show what this process is doing… | `\dW` |  |  | Shows the stack of a running Python process, without stopping it for long. |
| Debug each MPI rank | `\dU` |  |  | Attaches a debugging session to each rank of a running MPI job. |
| Debug the board, connecting under reset | `\dH` |  |  | Debugs the board with the chip held in reset while the probe connects. |
| Start another debugging session | `\dO` |  |  | Starts a second debugging session beside the one under way. |
| Show the debugger's log | `\dL` |  |  | Shows the messages between blit and the debug adapter. |
| Show the vector registers | `\d,v` |  |  | Shows the processor's vector registers by lane while the program is stopped. |
| Show what the log points say | `\d,l` |  |  | Lists what the log points printed, with the time and the place. |
| Plot the log points' numbers | `\d,p` |  |  | Draws the numbers the log points printed as curves. |
| Show the board's heap as a map | `\d,h` |  |  | Draws the heap of the board being debugged: each block its allocator gave out, and the holes between. |
| Show the order threads take locks | `\d,o` |  |  | Shows the order in which threads took locks, and the deadlocks that order allows. |
| Debug init.lua and the plugins | `\d,s` |  |  | Debugs init.lua and the plugins inside this window, with breakpoints. |
| Show the scripts' events as they happen | `\d,e` |  |  | Lists each event the Lua scripts are told of, as it happens. |
| Record the order threads take locks (on or off) | `\d,r` |  |  | Notes each lock the program's threads take and release while it is debugged. |
| Find the lines that lose precision | `\d%p` |  |  | Runs the program under a checker (Herbgrind or Verrou) that finds where floating-point digits are lost. |
| Find the lines that lose precision with… | `\d%w` |  |  | Chooses which precision checker runs the program. |
| Show the lines that lose precision | `\d%s` |  |  | Opens the report of the last precision check. |
| Follow a bad result to its cause | `\d%f` |  |  | Goes from a wrong floating-point result to the operation that lost its precision. |
| Stop the precision check | `\d%x` |  |  | Stops the precision check that is running. |
| Compare an array in lower precisions… | `\d%n` |  |  | Compares a result in full with the same in half precision, bfloat16 or 8-bit floats. |
| Run a command in each number format… | `\d%r` |  |  | Runs a command once in each number format, and compares the arrays it writes. |
| Stop the runs in each number format | `\d%R` |  |  | Ends the runs of the command in each number format. |
| Find the first step whose result changes… | `\d%c` |  |  | Runs a GPU program many times, and finds the first kernel whose result is not the same. |
| Show the first step whose result changes | `\d%C` |  |  | Opens the report of the last such search, to go to the places and compare the values. |
| Stop looking for the step that changes | `\d%X` |  |  | Ends the runs that look for the step whose result changes. |
| Run an MPI program, its output by rank… | `\d@r` |  |  | Runs an MPI program and shows each line with the rank that printed it. |
| Show the MPI ranks' output | `\d@o` |  |  | Shows the last MPI run's output by rank. |
| Split this output by MPI rank | `\d@s` |  |  | Splits the labelled output in this tab by the rank that printed it. |
| Record where the MPI ranks wait… | `\d@w` |  |  | Runs an MPI program and records how long each rank waits for the others, then names the slow one. |
| Show where the MPI ranks wait | `\d@m` |  |  | Shows the last recorded MPI run as a map of waiting time by rank and step. |
| Stop the MPI run | `\d@x` |  |  | Stops the MPI program blit is running; what it recorded so far is kept. |
| Compare a variable across the MPI ranks… | `\d@v` |  |  | Shows an expression's value in every MPI rank being debugged, and which ranks differ. |
| Pause every MPI rank | `\d@p` |  |  | Pauses every MPI rank being debugged. |
| Continue every MPI rank | `\d@c` |  |  | Lets every MPI rank being debugged go on. |
| Next page of memory | `\dMn` |  |  | Shows the memory after the page on show. |
| Previous page of memory | `\dMp` |  |  | Shows the memory before the page on show. |
| Write to memory at the cursor… | `\dMw` |  |  | Writes bytes you type into the program's memory at the cursor. |
| Show the memory as… | `\dMa` |  |  | Shows memory as values of a type you choose. |
| Show memory as a picture… | `\dMi` |  |  | Shows the memory an expression points at as a picture of the size you give. |
| Show memory as a table… | `\dMt` |  |  | Shows the memory an expression points at as a table of rows and columns. |
| Show memory as bytes or words… | `\dMb` |  |  | Shows memory as bytes, or as words of 2, 4 or 8 bytes. |
| Save the memory shown… | `\dMs` |  |  | Writes the memory on show to a file. |
| Show the GPU's waves | `\dgw` |  |  | Lists the GPU's waves by kernel and place while the program is stopped. |
| Show the GPU's vector registers | `\dgr` |  |  | Shows the current GPU wave's vector registers by lane. |
| Show the GPU's dispatches | `\dgd` |  |  | Lists the kernels running on the GPU, with its agents and queues. |
| Stop when a HIP or CUDA call fails (on or off) | `\dgh` |  |  | Stops the GPU debugger at a HIP or CUDA call that returns an error, from the next session on. |
| Show a program's GPU code (ISA)… | `\dgi` |  |  | Shows the GPU machine code in a built program or library. |
| Show another form of the GPU code | `\dgn` |  |  | Switches the ISA tab to the code's other form, from CUDA's SASS to its PTX for one. |
| Show a Triton kernel's GPU code… | `\dgT` |  |  | Lists the kernels in Triton's cache and shows the GPU code of one. |
| Follow a Triton kernel through its compile… | `\dgP` |  |  | Shows a Triton kernel's code at each stage beside its Python and the GPU's instructions. |
| Show another stage of the Triton kernel's compile… | `\dgt` |  |  | Lists the stages of the kernel's compile, and shows the one you pick. |
| Show the next stage of the Triton kernel's compile | `\dg]` |  |  | Shows the kernel's code one stage nearer to the GPU's instructions. |
| Show the stage before of the Triton kernel's compile | `\dg[` |  |  | Shows the kernel's code one stage nearer to its Python. |
| Show the GPU machine's report | `\dgm` |  |  | Reports the ROCm version, driver, firmware and health of the machine's GPUs. |
| Dump the GPU's waves | `\dgD` |  |  | Has a running GPU program write all its waves to a dump, and opens it. |
| Show a value in each GPU lane… | `\dgl` |  |  | Shows the value of expressions in every active lane of the GPU wave. |
| Work out a kernel's occupancy… | `\dgo` |  |  | Works out how many waves of a kernel fit on the GPU, and what limits them. |
| Work out a GPU memory access… | `\dgB` |  |  | Works out the stride, the bank conflicts and the cache lines of the array access at the cursor, with nothing run. |
| Show the GPU architectures' figures | `\dgs` |  |  | Lists the sizes and limits of each GPU architecture blit knows. |
| Compare the ISA with its build before | `\dgc` |  |  | Shows how a GPU kernel's machine code changed since it was last built. |
| Check the file's GPU kernels (divergence, barriers, spills) | `\dgX` |  |  | Finds barriers that some threads never reach, lines that need too many registers, and where threads part. |
| Compare two kernels of the ISA… | `\dgk` |  |  | Compares the machine code of two GPU kernels. |
| Choose the project's ROCm… | `\dgR` |  |  | Chooses which of the machine's ROCm installs the project uses. |
| Choose the GPU architectures to build for… | `\dga` |  |  | Chooses the GPU architectures that the project is compiled for. |
| Choose the GPUs the runs see… | `\dgg` |  |  | Chooses which of the machine's GPUs programs started by blit can use. |
| Switch clangd between the host's and the GPU's view of HIP files | `\dgp` |  |  | Has clangd read HIP files as they are compiled for the host, or for the GPU. |
| Port the file from CUDA (hipify, shown first) | `\dgH` |  |  | Ports a CUDA file to HIP with hipify, and shows the change as a diff first. |
| Look for CUDA's assumptions in the file (porting lint) | `\dgL` |  |  | Marks the places in the file that assume an NVIDIA GPU. |
| Check a GPU program for memory errors and races… | `\dge` |  |  | Runs the program under a checker for its GPU, and puts what it finds in Problems. |
| Check the GPU kernels' memory accesses (Omniprobe)… | `\dgM` |  |  | Runs the program under Omniprobe and reports how its GPU kernels use memory. |
| Open an Omniprobe report of the GPU's memory accesses… | `\dgO` |  |  | Opens a report that Omniprobe wrote before. |
| Find races between the CPU and the GPU | `\dgC` |  |  | Runs a HIP or CUDA program and finds shared memory used with no wait between. |
| Find races between the CPU and the GPU with… | `\dgW` |  |  | Picks which race checker runs: blit's own recorder or Scabbard. |
| Show the races between the CPU and the GPU | `\dgV` |  |  | Opens the last run's report of races again. |
| Open a report of races between the CPU and the GPU… | `\dgE` |  |  | Opens the report of a race checker's run made elsewhere. |
| Sweep a command over parameters… | `\dgS` |  |  | Runs a command over a grid of values and shows which is fastest. |
| Sweep a GPU kernel over parameters… | `\dgK` |  |  | Runs a program over a grid of values and compares the time of each GPU kernel. |
| Compare two arrays… | `\dgA` |  |  | Compares two saved arrays and shows where, and by how much, they differ. |
| Show the Vulkan spec's statement of the picked problem's VUID | `\dgv` |  |  | Shows what the Vulkan specification says about the validation error picked in Problems. |
| Run the shader live | `\dgG` |  |  | Draws the shader in a tab beside it, again at each save, with a line for each of its inputs. |
| Stop the sweep | `\dgx` |  |  | Stops the sweep after the run under way. |
| Capture a frame | `\dgf` |  |  | Records one frame of a running Metal program to a file that Xcode opens. |
| Show a GPU graph or a frame's commands as a diagram… | `\dgj` |  |  | Draws a graph that CUDA, HIP or SYCL printed, or a captured frame's command buffers: what waits for what, and the longest chain. |
| Open a graphics capture… | `\dgF` |  |  | Opens a RenderDoc or Radeon GPU Profiler capture, with a frame's draws, state and pictures. |
| Open a GPU dump… | `\dgu` |  |  | Opens a dump of GPU waves, grouped by kernel and place. |
| Dump a batch job's GPU waves | `\dgb` |  |  | Has a Slurm job's programs write their GPU waves to their log, and opens it. |

### `\m`: Matlab

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Open the MATLAB command window | `\mc` |  |  | Opens MATLAB's prompt in a tab. |
| Check the MATLAB file (checkcode) | `\mv` |  |  | Puts what MATLAB's own checker says of the file in the Problems tab, and keeps it current. |
| Make every fix MATLAB's checker has for the file | `\mV` |  |  | Makes all of the fixes that MATLAB's checker offers, as one step to undo. |
| Run the lines in MATLAB | `\ml` |  |  | Runs the selected lines, or the cursor's line, in MATLAB. |
| Run the MATLAB section | `\ms` |  |  | Runs the MATLAB section the cursor is in. |
| Run all the MATLAB sections | `\mS` |  |  | Runs every section of the MATLAB file, in order. |
| Show live values beside the MATLAB code | `\m=` |  |  | Runs the script or function as typing pauses, and shows what each line set. |
| Interrupt MATLAB | `\mi` |  |  | Stops what MATLAB is running. |
| Restart MATLAB | `\mR` |  |  | Ends the MATLAB that blit keeps running and starts another. |
| Show MATLAB's workspace | `\mw` |  |  | Lists the variables in MATLAB's workspace with their sizes and values. |
| Show MATLAB's path | `\mp` |  |  | Lists the folders on MATLAB's path. |
| Add a folder to MATLAB's path… | `\ma` |  |  | Adds a folder to the running MATLAB's path. |
| Save MATLAB's path in the project's startup.m | `\mP` |  |  | Writes the folders added to MATLAB's path into `startup.m`. |
| Find the project's functions that shadow MATLAB's | `\mh` |  |  | Lists the project's functions that hide a MATLAB function of the same name. |
| MATLAB: stop on errors (on or off) | `\me` |  |  | Has MATLAB's debugger stop where an error is raised. |
| MATLAB: stop on warnings (on or off) | `\mW` |  |  | Has MATLAB's debugger stop where a warning is given. |
| MATLAB: stop on NaN or Inf (on or off) | `\mn` |  |  | Has MATLAB's debugger stop where a NaN or Inf appears. |
| Choose the project's MATLAB… | `\mr` |  |  | Chooses which installed MATLAB the project uses. |
| Export the figure… | `\mx` |  |  | Saves the MATLAB figure on show as PNG, SVG or PDF. |
| Publish the MATLAB script as HTML | `\mH` |  |  | Runs the MATLAB script and writes it with its results as a web page. |
| Publish the MATLAB script as PDF | `\mD` |  |  | Runs the MATLAB script and writes it with its results as a PDF. |
| Import the live script as a .m | `\mm` |  |  | Writes a MATLAB live script as a plain `.m` file beside it. |
| Save the live script as plain text (.m)… | `\mL` |  |  | Writes the live script in front as a plain-text one that git can compare. |
| Save the script as a live script (.mlx)… | `\mX` |  |  | Writes the MATLAB script as a live script, its sections as headings and comments as text. |
| Run the MATLAB file in Octave too (what it lacks) | `\mo` |  |  | Runs the file in MATLAB and in Octave, and shows what differs and what Octave lacks. |
| Show what slows MATLAB's startup | `\mu` |  |  | Starts another MATLAB, timed, and lists what takes long: its own steps, startup.m, the path. |
| Show the toolboxes and licences the project needs | `\mN` |  |  | Lists the MathWorks products the project's files call, and which are installed and licensed. |
| Package the MATLAB toolbox (.mltbx) | `\mT` |  |  | Has MATLAB pack the project as a toolbox that others can install. |
| Show what the MATLAB function needs (files and toolboxes) | `\md` |  |  | Lists the files and toolboxes the MATLAB function needs. |
| Generate C from the MATLAB function (MATLAB Coder)… | `\mg` |  |  | Generates C code from the MATLAB function with MATLAB Coder. |
| Install a MATLAB toolbox… | `\mI` |  |  | Installs a MathWorks product by its name, with MATLAB's package manager. |
| Show MATLAB's parallel pool and batch jobs | `\mj` |  |  | Opens a tab of the parallel pool and a cluster profile's batch jobs. |
| Start or stop MATLAB's parallel pool… | `\mJ` |  |  | Starts a pool on a profile with as many workers as you say, or stops the one there is. |
| Send the MATLAB file as a batch job… | `\mb` |  |  | Runs the script or function as a batch job on the cluster profile you pick. |
| Show the Simulink model | `\mk` |  |  | Draws a Simulink model without MATLAB, system by system. |
| Run the Simulink model (sim) | `\mK` |  |  | Simulates the model in MATLAB and shows its signals as waves. |
| Compare fixed point with floating point… | `\mq` |  |  | Finds a Simulink model's or two CSV tables' signals that differ in fixed point, and from when. |
| Go to the generated code, or back to its source | `\mG` |  |  | Goes from a model's block or a function's line to its generated C or HDL, and back. |
| Plot a system's step, Bode and pole-zero… | `\mt` |  |  | Plots a control system's step response, Bode plot and poles. |
| Plot a filter's response or a signal's spectrum… | `\mf` |  |  | Plots a filter's frequency response, or a vector's spectrum, from MATLAB's workspace. |
| Quantize a filter from MATLAB… | `\mQ` |  |  | Rounds a filter of the MATLAB workspace to a number format, and writes it as C, Verilog or VHDL. |
| Debug the MEX file in MATLAB | `\mM` |  |  | Builds the MEX file, loads it in MATLAB and attaches the debugger to its C or C++ code. |

### `\h`: Hardware

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Flash the board | `\hf` | `Cmd+Ctrl+B` | `Alt+Shift+B` | Builds the firmware and writes it to the board, unless the board has it already. |
| Add a library to the project… | `\h+` |  |  | Finds a library in the registry of the project's build system, or among vcpkg's ports for a CMake project, and adds it. |
| Flash anyway | `\hF` |  |  | Flashes the board even if it already holds the same firmware. |
| Choose the probe… | `\hp` |  |  | Chooses which debug probe the board's commands use. |
| Show the devices | `\h.` |  |  | Lists the probes, boards, cables and instruments plugged in. |
| Show the board farm | `\h:f` |  |  | Lists the boards shared through Labgrid or Jumpstarter, to reserve and use one. |
| Switch my farm board's power off and on | `\h:p` |  |  | Switches the power of the farm board you have reserved off and on. |
| Open my farm board's console | `\h:c` |  |  | Opens the serial console of the farm board you have reserved. |
| Board actions… | `\hb` |  |  | Lists what can be done to the board: reset, erase, read, protect and more. |
| Attach to the running board | `\ha` |  |  | Debugs the board as it runs, without resetting or flashing it. |
| Open the board's serial monitor | `\hs` |  |  | Opens the serial port of the board, at the speed its project sets. |
| Open a serial port… | `\hS` |  |  | Lists the serial ports and opens one. |
| Change the port's speed and framing… | `\hB` |  |  | Changes the serial port's speed, framing and flow control. |
| Plot the numbers in the tab's lines | `\hl` |  |  | Plots each number in the lines the board prints, as they come. |
| Plot the live watch (or stop plotting it) | `\hw` |  |  | Draws the live watch's values as curves, or stops. |
| Set the live watch's trigger… | `\hW` |  |  | Records the live watch around the moment a value crosses a level. |
| Open the board's RTT | `\hr` |  |  | Opens the channels the firmware prints to through its debug probe (RTT). |
| Show the RTOS timeline (SystemView) | `\hL` |  |  | Shows the board's tasks and interrupts over time, from SystemView's recording. |
| Restart the SystemView recording | `\hQ` |  |  | Drops the SystemView recording and starts a new one. |
| Record an instruction trace (or end it) | `\h;r` |  |  | Starts the chip's instruction trace, or ends it. |
| Show the instruction trace | `\h;l` |  |  | Shows the instructions the chip ran, from the last trace. |
| Show the instruction trace's timeline | `\h;t` |  |  | Shows the calls of the last instruction trace over time. |
| Show the instruction trace's coverage | `\h;c` |  |  | Marks the lines that ran in the last instruction trace. |
| Show the SWO trace's exceptions and PC samples | `\ht` |  |  | Shows how often each exception ran and where the processor spent its time. |
| Show the peripherals | `\hx` |  |  | Shows the chip's peripherals and their registers, from its SVD file. |
| Show the fault report | `\hk` |  |  | Explains a chip's crash from its fault registers, and the instruction that caused it. |
| Show where the bytes are | `\hz` |  |  | Shows how much of the board's flash and RAM each section, file and function takes. |
| Show the stack depth | `\hd` |  |  | Shows how much stack each function and its calls need at most. |
| Flash the board, connecting under reset | `\hU` |  |  | Writes the firmware to the board with the chip held in reset while the probe connects. |
| Decode the port's frames… | `\hj` |  |  | Reads the serial port's bytes as frames, by the project's description or a script. |
| Show the port's frames | `\hD` |  |  | Shows the frames decoded from the serial port as a table. |
| Send a macro to the port… | `\hM` |  |  | Lists the serial port's macros and sends one. |
| Count cycles between stops (DWT), or stop counting | `\hy` |  |  | Counts the processor cycles from one stop of the debugger to the next, or ends that. |
| Measure cycles over the selected lines (DWT) | `\hY` |  |  | Counts the processor cycles between the first and last line selected. |
| Measure cycles from this line (DWT) | `\hA` |  |  | Sets the line where the cycle count starts. |
| Measure cycles to this line (DWT) | `\hE` |  |  | Sets the line where the cycle count ends. |
| Check the DMA buffers, caches and MPU (STM32H7) | `\hC` |  |  | Finds the mistakes that make an STM32H7's DMA transfers read old or wrong bytes. |
| Show the clock tree | `\hc` |  |  | Shows the chip's clocks from the oscillators to each bus, as set and as read from the board. |
| Show the GPIO pins | `\hg` |  |  | Lists what each pin is for: the project's name for it and the line that sets it, with its real mode and level while the board is stopped. |
| Show the PIO state machines | `\hI` |  |  | Shows the RP2040's or RP2350's PIO state machines, their programs and registers. |
| Check the probe and serial port permissions | `\hn` |  |  | Says whether you may use the probes and serial ports plugged in, and what to change if not. |
| Preview CubeMX's generation | `\hG` |  |  | Shows what CubeMX would change in the project before it writes anything. |
| Show registers in the source (or hide them) | `\h,s` |  |  | Shows the values of the chip's registers beside the lines that use them, or hides them. |
| Show why the chip last reset | `\h,r` |  |  | Says what last reset the chip, from its reset flags. |
| Show the interrupt priorities | `\h,i` |  |  | Lists the enabled interrupts by urgency, and which can interrupt which. |
| Show the memory protection map | `\h,p` |  |  | Shows which addresses may be read, written and run, from the MPU's or PMP's registers. |
| Show the DMA rings | `\h,d` |  |  | Shows the chip's DMA descriptor rings, and which descriptors the hardware owns. |
| Take a memory snapshot… | `\h,m` |  |  | Keeps a copy of a stretch of the board's memory, to compare later. |
| Compare two memory snapshots… | `\h,c` |  |  | Shows which bytes and variables changed between two memory snapshots. |
| Show the RTOS's tasks and queues | `\hoo` |  |  | Shows the RTOS's tasks, stacks, queues, mutexes and timers. |
| Show the streams' health | `\hoh` |  |  | Shows how fast each stream from the board comes, and what was lost. |
| Show which interrupts and tasks share which globals | `\hog` |  |  | Lists the global variables that interrupts and tasks share without protection. |
| Configure the project (Kconfig) | `\hK` |  |  | Shows an ESP-IDF project's Kconfig options in a tab, to change them. |
| Show the CubeMX project's pins and clocks | `\hm` |  |  | Shows the CubeMX project's pins and clock settings, to look at and change. |
| Record the board's current with a PPK2… | `\hPr` |  |  | Records the board's current with Nordic's Power Profiler Kit II. |
| Stop recording the PPK2 | `\hPs` |  |  | Ends the current recording and keeps what it has. |
| Show the energy per region (the PPK2's logic inputs) | `\hPe` |  |  | Shows the energy used in each region that the PPK2's logic inputs mark. |
| Save the PPK2 recording as CSV… | `\hPc` |  |  | Saves the last recording's current and logic inputs as a CSV file. |
| Show sleep, wakes and battery life | `\hPw` |  |  | Works out from a current recording when the board slept, what woke it and how long a battery lasts. |
| Open a current recording… | `\hPo` |  |  | Opens a power tool's recording of a board's current, a CSV or VCD file, as waves. |
| Edit the sleep states and the battery | `\hPb` |  |  | Opens .blit/power.json, with the chip's sleep currents, what wakes it, and the battery. |
| Read the flash back and compare | `\hR` |  |  | Reads the board's flash and shows where it differs from the firmware. |
| Show the partition table (ESP-IDF) | `\hep` |  |  | Shows the project's flash partitions, and which do not fit. |
| Read the NVS from the board (ESP-IDF) | `\hen` |  |  | Reads the board's NVS partition and shows its keys and values. |
| Show an NVS image… | `\heN` |  |  | Shows the keys and values in an ESP-IDF NVS image file. |
| Show the heap trace (ESP-IDF) | `\heh` |  |  | Shows the memory left allocated in ESP-IDF's heap trace, by where it was taken. |
| Show the ULP programs (ESP-IDF) | `\heu` |  |  | Shows the programs built for the chip's ultra-low-power coprocessor. |
| Watch the ULP's variables live (ESP-IDF) | `\heU` |  |  | Reads the ULP program's variables while the board runs. |
| Check secure boot and flash encryption (ESP-IDF) | `\hes` |  |  | Compares the build's security settings with the chip's fuses. |
| Make a secure boot signing key (espsecure) | `\heK` |  |  | Makes the signing key that the project's sdkconfig names. |
| Simulate the board in Wokwi | `\hhw` |  |  | Runs the firmware in the Wokwi simulator, with its serial port in a terminal. |
| Run a Wokwi scenario… | `\hhW` |  |  | Runs one of the project's Wokwi scenarios and shows how it went. |
| Run a board script… | `\hhx` |  |  | Runs a .simscript file, which drives a simulated board and checks what the firmware does. |
| Make a Renode board from the devicetree | `\hhR` |  |  | Writes the Zephyr board as a Renode platform, .blit/sim/BOARD.repl, and opens it. |
| Scan for BLE devices… | `\hhb` |  |  | Lists the Bluetooth Low Energy devices nearby and connects to one. |
| Show the BLE exchange as a sequence diagram | `\hhB` |  |  | Draws the reads, writes and notifications between blit and the BLE device. |
| Show a USB device's descriptors… | `\hhu` |  |  | Shows the USB descriptors of a device plugged in. |
| Connect to an instrument (SCPI)… | `\hhc` |  |  | Opens a console to a bench instrument on the network, USB or a serial port. |
| Send the lines to the instrument | `\hhs` |  |  | Sends the selected lines, or the cursor's line, to the instrument connected last. |
| Capture an oscilloscope's traces… | `\hho` |  |  | Reads the traces of a bench oscilloscope into a wave tab. |
| Stop the oscilloscope's capture | `\hhO` |  |  | Ends the capture from the oscilloscope. |
| Show the supply rails | `\hhr` |  |  | Lists the project's supply rails with what each is set to and what it measures. |
| Turn every supply rail off | `\hh0` |  |  | Turns off every rail of the project's supplies at once, the last one first. |
| Show the schematic (KiCad) | `\hhk` |  |  | Draws the project's KiCad schematic in a tab. |
| Check the schematic against the CubeMX pins (KiCad) | `\hhK` |  |  | Compares the pins of the KiCad schematic with those of the CubeMX project. |
| Follow the signal to the board (KiCad) | `\hhn` |  |  | Draws the signal's way from the sources through the chip's pin and the net to the part. |
| Show the board (KiCad) | `\hhp` |  |  | Draws the board's layout, with the signal at the cursor highlighted. |
| Link with KiCad | `\hhl` |  |  | Has blit and a running KiCad show the same net or part. |
| Show the devicetree | `\hht` |  |  | Shows the final devicetree, each property with the file that set it. |
| Show the devicetree's pins | `\hhT` |  |  | Lists the pins that the devicetree gives to each device. |
| Check the devicetree against the schematic (KiCad) | `\hhv` |  |  | Checks that each devicetree pin goes to the right part of the KiCad schematic. |
| Run the logic here, its hardware calls on the board | `\hhhr` |  |  | Runs the firmware's logic on this machine, with each hardware call done by the board. |
| Replay the recorded hardware calls… | `\hhhp` |  |  | Runs the logic with no board, its hardware calls answered from a recording. |
| Show the hardware calls | `\hhhh` |  |  | Opens the tab of the calls the logic made to the board's hardware. |
| Keep the recording of the hardware calls… | `\hhhk` |  |  | Copies the last run's hardware calls into the project, to replay later. |
| Set up logic to run here, its hardware on the board… | `\hhhs` |  |  | Asks for the hardware's header and the logic's main, and writes .blit/hostlogic.json. |
| Choose the logic that runs here… | `\hhhc` |  |  | Picks which logic of .blit/hostlogic.json the other commands run. |
| Edit the logic that runs here | `\hhhe` |  |  | Opens .blit/hostlogic.json, which says what runs here and how the board is reached. |
| Stop the logic and let go of the board | `\hhhx` |  |  | Ends the logic running here and its link to the board. |
| Compare the simulator with the board | `\hh==` |  |  | Runs the program on a simulator and on the board, and lists the registers and interrupts that differ at the breakpoints. |
| Compare the simulator with the board as it was | `\hh=b` |  |  | Runs the simulator alone, against what the board had the last time. |
| Show what differed between the simulator and the board | `\hh=h` |  |  | Shows the last comparison again, with nothing run. |
| Edit how the simulator and the board are compared | `\hh=e` |  |  | Opens .blit/simcompare.json: the two sides, the points, the registers and what is left out. |
| Arm hardware for scripts | `\hha` |  |  | Lets Lua scripts write to hardware for some minutes. |
| Show what the hardware tests measured | `\hhm` |  |  | Shows each hardware test's measurements by board, with their limits. |
| Disarm hardware for scripts | `\hhd` |  |  | Ends the time in which Lua scripts may write to hardware. |
| Build the filesystem image… | `\hHb` |  |  | Packs a folder of files as a LittleFS, SPIFFS or FAT image for the board. |
| Flash the filesystem image | `\hHf` |  |  | Writes the last filesystem image built to the board. |
| Show a filesystem image… | `\hHs` |  |  | Shows the files inside a filesystem image. |
| Read the filesystem from the board (ESP-IDF) | `\hHr` |  |  | Reads the filesystem out of the board's flash and shows its files. |
| Read the crash dump from the board | `\hHc` |  |  | Reads the crash dump kept in the board's flash and opens it in the debugger. |
| Show the flash wear from the board | `\hHw` |  |  | Reads the board's flash and draws how often each sector was erased. |
| Show the flash wear of an image… | `\hHi` |  |  | Draws how often each sector was erased, from a flash image in a file. |
| Device images and updates… | `\hVd` |  |  | Lists the images on a device that updates over SMP, to send, try or confirm one. |
| Update the device… | `\hVu` |  |  | Sends the project's new image to the device and has it try it. |
| Confirm the device's running image | `\hVc` |  |  | Keeps the image the device runs, so that it does not go back at the next reset. |
| Roll the device back to its other image | `\hVb` |  |  | Has a device that boots with MCUboot go back to its other image. |
| Sign the image (MCUboot)… | `\hVs` |  |  | Signs the board's image with MCUboot's `imgtool`. |
| Show an MCUboot image… | `\hVi` |  |  | Shows an MCUboot image's version, flags, size and signature, and checks its hash. |
| Read the MCUboot slots from the board… | `\hVr` |  |  | Reads both of the board's MCUboot slots out of its flash. |
| Check the TrustZone images (secure and non-secure)… | `\hVt` |  |  | Checks that an Armv8-M project's secure and non-secure images fit together. |
| Show the flash layout | `\h=f` |  |  | Draws what the flash will hold (bitstream, bootloader, firmware, partitions) and what overlaps. |
| New memory map… | `\h=n` |  |  | Starts a memory map for a RISC-V soft core or an Arm microcontroller. |
| Draw the memory map | `\h=d` |  |  | Draws the memory map with its regions and sections to scale. |
| Read a linker script into a memory map… | `\h=i` |  |  | Makes a memory map from an existing linker script. |
| Write the memory map's linker script and C header | `\h=w` |  |  | Writes the linker script and the C header that the memory map describes. |
| Add a region to the memory map… | `\h=r` |  |  | Asks for a region's name, start and size and adds it to the memory map. |
| Add a section to the memory map… | `\h=s` |  |  | Asks for a section and the region it goes in and adds it to the memory map. |
| Change the memory map's line… | `\h=c` |  |  | Changes the region or section on the cursor's line of the memory map. |
| Make software for a hardware handoff… | `\h@n` |  |  | Makes a software project for the processor in a hardware handoff (`.xsa` or `.hwh`). |
| Update the software from its hardware handoff | `\h@u` |  |  | Reads the hardware handoff again and updates the files made from it. |
| Show the hardware handoff | `\h@s` |  |  | Shows a hardware handoff's processors, memories and peripherals. |
| Generate the system's HDL from its blocks | `\h@g` |  |  | Writes the AXI interconnect, the wrappers, the top module, a C header and a file list for the .blocks file in front. |
| Program the FPGA, load the program and debug it | `\h@d` |  |  | Builds the program, programs the FPGA, loads the program and starts the debugger. |
| Watch the CAN bus… | `\hqw` |  |  | Shows the frames on a CAN bus as they come, decoded by the project's database. |
| Open a CAN log… | `\hqo` |  |  | Shows a log of CAN frames, decoded by the project's database. |
| Send a CAN frame… | `\hqs` |  |  | Sends a CAN frame you type. |
| Stop watching the CAN bus | `\hqx` |  |  | Ends the CAN recording. |
| Show the CAN bus as a sequence diagram | `\hqd` |  |  | Draws the last CAN frames as a sequence diagram between nodes. |
| Show the bits of the CAN messages (on or off) | `\hqb` |  |  | Shows each CAN message's bits and highlights those that changed. |
| Forget which CAN bits have changed | `\hqc` |  |  | Takes the marks off the CAN bits that have changed so far. |
| Read the CAN bus as J1939 (on or off) | `\hqj` |  |  | Reads the CAN bus by the J1939 standard, or not. |
| Replay a CAN log… | `\hqr` |  |  | Sends a log's frames onto a CAN bus with their own timing. |
| Pause the CAN replay, or go on | `\hqp` |  |  | Pauses the CAN replay, or lets it go on. |
| Send the CAN replay's next frame | `\hqn` |  |  | Sends one frame of the CAN log and waits. |
| Stop the CAN replay | `\hqX` |  |  | Stops sending the CAN log's frames. |
| Build and send packets | `\h*b` |  |  | Shows the packets `.blit/packets.json` describes, to fill in and send. |
| Send a packet… | `\h*s` |  |  | Sends one of the project's packets to its port. |
| Run a packet sequence… | `\h*r` |  |  | Sends a list of packets and checks each reply. |
| Stop the packet sequence | `\h*x` |  |  | Stops the packet sequence that is running. |
| Work out a bus's timing… | `\h*t` |  |  | Lists the clock divider settings that give a bus the speed you want, and their error. |
| Work out a clock… | `\h*k` |  |  | Finds the settings of a chip's PLL that come nearest to the clocks you want. |
| Look up a pinout… | `\h*p` |  |  | Searches the pinouts of connectors and boards by name, pin or signal, and draws the one chosen. |
| Put the program in the bitstream's block RAM and load it | `\h#l` |  |  | Puts the program in the bitstream's block RAM and loads it into the FPGA. |
| Put the program in the bitstream's block RAM and write the FPGA's flash | `\h#f` |  |  | Puts the program in the bitstream's block RAM and writes that to the FPGA's flash, after asking. |
| Put the program in the bitstream's block RAM | `\h#b` |  |  | Writes a copy of the finished bitstream with the program in its block RAM. |
| Show the memory file as rows (.mem, .coe, $readmemh) | `\h#r` |  |  | Shows a memory file as rows of address, value and text. |
| Write a memory file to place a design with… | `\h#n` |  |  | Writes a memory file that marks a block RAM, so that a program can be put in without a new build. |
| Show utilization by module | `\h%m` |  |  | Shows what each module of the design uses: LUTs, registers, block RAM and DSPs. |
| Compare utilization by module with… | `\h%=` |  |  | Shows which modules grew or shrank against an earlier build or another report. |
| Show utilization and timing by commit | `\h%c` |  |  | Plots the design's size and timing over the project's commits. |
| Estimate power from activity | `\h%p` |  |  | Works out a design's power in Vivado or OpenSTA from what a simulation's waves did. |
| Program the FPGA (SRAM) | `\hvp` |  |  | Loads the bitstream into the FPGA, until its power goes. |
| Program the FPGA's flash | `\hvP` |  |  | Writes the bitstream to the board's flash, where it stays without power, after asking. |
| Show the run's results | `\hvr` |  |  | Shows the timing, size and messages of the last FPGA build. |
| Show the timing paths | `\hvt` |  |  | Lists the design's slowest paths, each with its cells and delays. |
| Show the pins | `\hvn` |  |  | Lists the design's ports with the chip pins they are on. |
| Show the ILA | `\hvi` |  |  | Opens the ILA in the FPGA, to set its trigger and read what it records. |
| Show the VIO probes | `\hvv` |  |  | Shows the VIO's inputs in the FPGA and sets its outputs. |
| Show what the build reads | `\hv<` |  |  | Draws the source files and constraints that the design's build reads. |
| Show what the constraints cover | `\hv>` |  |  | Shows which clocks and ports each timing constraint applies to. |
| Constrain a clock… | `\hv+` |  |  | Writes the speed of a clock no constraint covers into its constraint file, from the board or as you type it. |
| Trigger on one event after another… | `\hvS` |  |  | Edits an ILA trigger that waits for one event, then another. |
| Run the HLS C simulation | `\hvj` |  |  | Runs the HLS function's C testbench. |
| Run HLS synthesis | `\hvy` |  |  | Makes RTL from the C or C++ function with Vitis HLS. |
| Run the HLS C/RTL co-simulation | `\hvz` |  |  | Checks the RTL that HLS made against its C testbench. |
| Show the HLS report | `\hvx` |  |  | Shows the HLS run's latency, size and which loops to look at. |
| Show the HLS schedule | `\hvJ` |  |  | Shows in which cycle each operation of the HLS function runs. |
| Point clangd at Vitis HLS's headers | `\hvq` |  |  | Gives clangd the folder of Vitis HLS's headers. |
| Show the schematic | `\hvc` |  |  | Draws the design as blocks, registers and wires, as `yosys` reads it. |
| Show the state machines | `\hvm` |  |  | Draws the state machines that `yosys` finds in the design. |
| Show the design hierarchy | `\hvh` |  |  | Shows the design's modules as a tree of instances. |
| Show the block diagram (instances and the bundles between them) | `\hvf` |  |  | Draws the design's instances and the buses between them. |
| Show the clock domains and their crossings | `\hvK` |  |  | Lists the design's clock domains and every signal that crosses between them. |
| Waive the clock-domain problem… | `\hvU` |  |  | Accepts a clock-domain problem, with the reason written in the project. |
| Show the block design… | `\hvu` |  |  | Draws a Vivado block design's blocks and connections. |
| Add the signal at the cursor to the waves | `\hva` |  |  | Adds the signal at the cursor to the wave tab. |
| Show the drivers and loads of the signal at the cursor | `\hvd` |  |  | Lists what drives and what reads the signal at the cursor. |
| Show the Verilog made from this line, or its source | `\hv=` |  |  | Goes from a line of Veryl, Amaranth or SpinalHDL to the Verilog made from it, and back. |
| Insert an instance of a module… | `\hvI` |  |  | Puts an instance of a module at the cursor, with its ports connected. |
| Connect the instance's ports to same-named signals | `\hvC` |  |  | Connects the ports the instance leaves out to signals of the same name. |
| Add the instance's missing ports | `\hvM` |  |  | Adds the ports the instance leaves out, connected where a signal has the same name and open elsewhere. |
| Go to the port's declaration in the RTL | `\hvg` |  |  | Goes from a pin or constraint to the port in the design's top module. |
| Import a Vivado project (.xpr)… | `\hvX` |  |  | Makes a blit project from a Vivado one: its sources, part, constraints and IP. |
| Make a clock (PLL or MMCM)… | `\hvk` |  |  | Works out the settings of an FPGA's PLL for the clocks you want, and writes the module. |
| Regenerate the IP (.xci) | `\hvG` |  |  | Has Vivado make the IP's output files again. |
| Mark the signal for debug | `\hvD` |  |  | Keeps the signal at the cursor through synthesis, so that an ILA can record it. |
| Set up an ILA for the signals marked for debug… | `\hvL` |  |  | Writes the Tcl script that adds an ILA for the signals marked for debug. |
| Run this testbench | `\hvb` |  |  | Simulates the testbench the cursor is in. |
| Write a testbench for a module… | `\hvB` |  |  | Writes a simple testbench for one of the design's modules. |
| Explain the Vivado message | `\hve` |  |  | Says what the picked Vivado message means and what to do about it. |
| Hide the picked Vivado message in the project | `\hvH` |  |  | Leaves the picked Vivado message out of the project's problems from now on. |
| Open the Tcl console… | `\hvT` |  |  | Starts Vivado's, or another FPGA tool's, Tcl shell in a tab. |
| Send the lines to the Tcl console | `\hvs` |  |  | Runs the selected lines, or the cursor's line, in the Tcl shell. |
| Show the placed design | `\hvl` |  |  | Shows nextpnr's picture of the placed design. |
| Show the routed design | `\hvR` |  |  | Shows nextpnr's picture of the routed design. |
| Show the floorplan | `\hvF` |  |  | Draws where on the chip each module's cells were placed. |
| Show the routing congestion | `\hvZ` |  |  | Draws how full the chip's wiring is, area by area. |
| Show the ASIC flow | `\hv.` |  |  | Lists each stage of the last LibreLane, OpenROAD or SiliconCompiler run, with its time and result. |
| Go to why the ASIC flow failed | `\hv,` |  |  | Opens the source line, setting, timing paths or report behind the last chip flow's failure. |
| Read the floorplan from Vivado | `\hvY` |  |  | Asks Vivado where the design's cells were placed. |
| Show the name at the cursor in the schematic | `\hvN` |  |  | Goes to the signal or instance at the cursor in the schematic. |
| Copy as WaveDrom | `\hvW` |  |  | Copies the waves on show as WaveDrom text. |
| Show the report's tables | `\hvo` |  |  | Lists the tables of the report in front and opens one. |
| Read the part's pins from Vivado | `\hvV` |  |  | Asks Vivado for the pins of the project's part. |
| Open the routed checkpoint in the Tcl console | `\hvO` |  |  | Opens the finished design in Vivado's Tcl shell, to ask questions about it. |
| Interrupt the Tcl command | `\hv!` |  |  | Stops the command running in the Tcl console and keeps its session. |
| End the Tcl session | `\hvE` |  |  | Ends the FPGA tool's Tcl shell. |
| Show Vivado's messages explained | `\hvA` |  |  | Lists the build's Vivado messages with what each means and what to do. |
| Write the hidden messages for Vivado (set_msg_config) | `\hvQ` |  |  | Writes the messages hidden in the project as Vivado's own rules. |
| Show the vendor's schematic | `\h$s` |  |  | Draws the design as the vendor's tool built it, from its netlist. |
| Draw the worst timing path from the vendor's netlist | `\h$t` |  |  | Draws the cells and wires of the slowest path. |
| Save the schematic as a picture… | `\h$p` |  |  | Saves the schematic or netlist on show as an SVG or a PNG. |
| Read the schematic from Vivado | `\h$v` |  |  | Has the Tcl console's Vivado write the netlist that the schematic is drawn from. |
| Show Targets | `\hT` | `Cmd+Option+G` | `Ctrl+Alt+G` | Opens the Targets tab: what the project's build systems can build and run. |
| Look for targets again | `\hN` |  |  | Asks the build systems for their targets again. |
| Switch to the open file's target | `\h>` |  |  | Chooses the target the open file belongs to, which the toolbar names beside what Run does; for a file on another machine, asks for the folder there. |
| Stop plotting the tab's numbers | `\hX` |  |  | Ends the plot of the serial port's numbers. |
| Save the plot's numbers as CSV… | `\hZ` |  |  | Saves the numbers plotted from the port as a CSV file. |
| Stop the board's RTT server | `\hJ` |  |  | Ends the server that reads the board's RTT channels. |
| Show the live watch | `\hO` |  |  | Opens the table of variables read while the board runs. |
| Change what Return sends to the port… | `\hir` |  |  | Chooses what the Return key sends: CR, LF, both or nothing. |
| Show or hide the serial port's times | `\hit` |  |  | Shows or hides the time each line came from the serial port. |
| Show the serial port's bytes as hex, or as text | `\hix` |  |  | Switches the serial tab between text and hex. |
| Log the serial port to a file… | `\hil` |  |  | Writes what the serial port sends to a file, each line with its time. |
| Log the serial port's raw bytes to a file… | `\hiB` |  |  | Writes the bytes the serial port sends to a file as they are, with no times, to replay or parse. |
| Watch the serial port for a pattern… | `\hiw` |  |  | Colours the lines that match in the serial tab, and says each as it comes. |
| Stop watching the serial port for a pattern | `\hiW` |  |  | Stops colouring and saying the lines that match a pattern. |
| Stop logging the serial port | `\hiL` |  |  | Stops writing what the serial port sends to a file. |
| Send the lines to the serial port | `\his` |  |  | Sends the selected lines, or the cursor's line, to the serial or RTT tab, each ended as Return is sent. |
| Send a file to the serial port… | `\hif` |  |  | Sends a file's bytes to the serial port. |
| Send a file to the serial port a line at a time… | `\hip` |  |  | Sends a text file's lines, each ended as Return is, with a wait or the device's prompt between them. |
| Stop sending the file to the serial port | `\hiF` |  |  | Gives up the file being sent to the serial port; what has not gone is not sent. |
| Turn the port's DTR on or off | `\hid` |  |  | Switches the serial port's DTR line. |
| Turn the port's RTS on or off | `\hiR` |  |  | Switches the serial port's RTS line. |
| Reset the board through DTR/RTS (ESP32) | `\hie` |  |  | Resets an ESP32 board by the serial port's DTR and RTS lines. |
| Reset the board through DTR (Arduino) | `\hia` |  |  | Resets an Arduino board by its DTR line. |
| Send a break to the serial port | `\hib` |  |  | Holds the serial line low for a moment, as a break. |
| Show the serial port as a sequence diagram | `\hiq` |  |  | Draws the lines sent to and from the serial port as a sequence diagram. |
| Choose the simulation configuration… | `\huc` |  |  | Chooses which simulation the run commands use. |
| Edit the simulation configurations | `\huC` |  |  | Opens the file that describes the project's simulations. |
| New simulation configuration… | `\huN` |  |  | Asks for the simulator, a name and the top module, and adds a configuration that is then the one in use. |
| Run the simulation… | `\hur` |  |  | Runs the simulation chosen, with a test and a seed. |
| Debug the simulation line by line… | `\huL` |  |  | Runs the Verilog or VHDL simulation in a debugger, with breakpoints and stepping. |
| Profile the simulation (Verilator) | `\huo` |  |  | Shows which lines of the design take the most time to simulate. |
| Show the HDL cores (FuseSoC, Bender) | `\huF` |  |  | Lists the project's FuseSoC cores and Bender packages. |
| Make a simulation configuration from a core… | `\huj` |  |  | Makes a simulation configuration from a FuseSoC core or Bender package. |
| Fetch the HDL dependencies (bender, fusesoc) | `\huD` |  |  | Downloads the design's dependencies with Bender or FuseSoC. |
| Run the SPICE netlist (ngspice) | `\hug` |  |  | Runs the SPICE netlist in front and shows its results as waves. |
| Run a regression… | `\huR` |  |  | Runs a list of tests over many seeds and shows how each went. |
| Stop the regression | `\huS` |  |  | Stops the regression's running jobs and starts no more. |
| Show a kept regression run… | `\huk` |  |  | Opens an earlier regression run, to compare with another. |
| Open a simulation log… | `\hul` |  |  | Shows a simulator's log with its errors and warnings coloured and counted. |
| Show the assertions | `\hua` |  |  | Lists the assertions that passed and failed in the last run. |
| Show the assertions across seeds | `\huG` |  |  | Shows which assertions passed, failed or never ran in each job of a regression. |
| Open a folder of assertion results… | `\huO` |  |  | Shows the assertions of runs from elsewhere, such as a CI job's files, by run. |
| Load functional coverage… | `\huv` |  |  | Shows the coverage a simulator recorded, by covergroup and bin. |
| Show the UVM class hierarchy | `\huh` |  |  | Draws the design's UVM classes and what each extends. |
| Show the UVM factory overrides | `\huf` |  |  | Shows which UVM types the factory replaces, and with what. |
| Trace uvm_config_db's sets and gets | `\hud` |  |  | Shows which `set` of UVM's configuration database reaches each `get`. |
| Show the UVM TLM connections | `\hut` |  |  | Draws which UVM components' ports are connected. |
| Show the constraints of the class at the cursor | `\hun` |  |  | Lists the random variables and constraints of the SystemVerilog class at the cursor. |
| Open a register map… | `\hum` |  |  | Shows the registers and fields of a SystemRDL, IP-XACT or other register map. |
| Trace the X at the waves' cursor back | `\hux` |  |  | Follows an unknown (X) value back to where it came from. |
| Go to the hardware register | `\huH` |  |  | Goes from a register in the firmware to the signal of the design that holds it. |
| Go to the firmware that uses the register | `\huu` |  |  | Goes from a register of the design to the firmware that reads or writes it. |
| Read and write registers over the bus | `\hub` |  |  | Lists the design's registers and reads or writes them on the board. |
| Check the registers against the RTL and the firmware | `\huA` |  |  | Lists where the register map, the RTL and the firmware's header differ. |
| Edit the register maps and the bus bridge | `\huM` |  |  | Opens the file that names the project's register maps and how to reach them. |
| Co-simulate the firmware and the design | `\h&r` |  |  | Builds and runs the firmware against the simulated design, and opens the waves. |
| Debug the firmware against the simulated design | `\h&d` |  |  | Runs the firmware in the debugger against the simulated design. |
| Set up a co-simulation for a module… | `\h&n` |  |  | Writes what is needed to run firmware against a module with an AXI, Wishbone or APB port. |
| Choose the co-simulation… | `\h&c` |  |  | Chooses which of the project's co-simulations the other commands use. |
| Edit the co-simulations | `\h&e` |  |  | Opens `.blit/cosim.json`, where the co-simulations are described. |
| Stop the firmware when the design does… | `\h&s` |  |  | Stops the firmware in its debugger when a condition on the design's signals holds. |
| Write the register map as a UVM package | `\hup` |  |  | Writes a UVM register package from the register map. |
| Write the register map as a C header | `\huP` |  |  | Writes a C header with the register map's addresses and fields. |
| Why does the signal have this value at the waves' cursor? | `\huw` |  |  | Shows the line that gave the signal its value at the wave cursor, and what that depended on. |
| Show the valid/ready throughput of the handshakes in the waves | `\huy` |  |  | Measures how often each valid/ready handshake in the waves moved data, waited or stood idle. |
| Show the pipeline diagram from the waves | `\hui` |  |  | Shows which instruction was in which pipeline stage in each cycle. |
| Show the custom instructions | `\huI` |  |  | Shows the project's custom RISC-V instructions and where each is used. |
| Step through RISC-V assembly on a model core | `\huE` |  |  | Runs the assembly in front an instruction at a time on a small simulated processor, with its registers, stack, memory and pipeline. |
| Show the interrupt latency | `\huq` |  |  | Shows how many cycles pass from an interrupt to its handler, in the waves. |
| Explain the failed assertion in the waves | `\hue` |  |  | Marks the signal values that made the assertion fail. |
| Rerun the simulation on each save (on or off) | `\hus` |  |  | Runs the simulation again each time one of its sources is saved. |
| Run the simulation with checkpoints… | `\huKr` |  |  | Runs the simulation and saves its state at the times you give. |
| Restart the simulation from the checkpoint before the cursor | `\huKb` |  |  | Builds the changed design and runs it on from the saved state before the wave cursor. |
| Restart the simulation from a checkpoint… | `\huKp` |  |  | Runs the changed design on from a saved state you choose. |
| Check the restarted simulation against a full run | `\huKf` |  |  | Runs the restarted simulation from the start and says whether the waves agree. |
| Show the simulation's checkpoints | `\huKs` |  |  | Lists the simulation's saved states and what a restart would change. |
| Fuzz the design with coverage (Verilator)… | `\huz` |  |  | Tries random inputs on a module and keeps those that reach new code. |
| Write a cocotb testbench for a module… | `\huB` |  |  | Writes a cocotb testbench for a Verilog or VHDL module. |
| Write a UVM testbench for a module… | `\huU` |  |  | Writes a UVM testbench for a Verilog module. |
| Write a testbench that replays the waves… | `\huY` |  |  | Writes a testbench that gives a module the inputs in the waves and checks its outputs. |
| Waive the Verilator warning… | `\huW` |  |  | Silences a Verilator warning at its line, or in a waiver file, with a reason. |

### `\s`: Search

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Find in this file | `\sb` | `Cmd+F` | `Ctrl+F` or `Alt+F` | Finds text in the file in front. |
| Replace in files | `\sr` | `Cmd+Shift+H` | `Ctrl+Shift+H` | Finds text in the project's files and replaces it. |
| Replace in files, showing each change first | `\sY` |  |  | Replaces text in the project's files after showing every change as a diff. |
| Replace in this file | `\sR` | `Cmd+Option+F` | `Ctrl+Alt+F` | Finds text in this file and replaces it, one by one or all at once. |
| Search everywhere | `\se` | `Cmd+K` | `Ctrl+K` or `Ctrl+Shift+K` | Finds files, symbols, text, commands and settings from one box. |
| Find: mark the row (or unmark it), to take several | `\sV` | `Option+M` | `Alt+M` | Marks the row in the list, so that Enter takes all rows marked. |
| Reopen the last finder | `\su` |  |  | Opens the last search box again as it was. |
| Show the key conflicts | `\sK` |  |  | Lists the keys that the system or two commands both want. |
| Repeat the last command | `\sz` | `Cmd+'` | `Ctrl+'` | Runs the last command again with the same answers. |
| Repeat the last command, asking again | `\sZ` | `Cmd+Shift+'` | `Ctrl+Shift+'` | Runs the last command again, with its answers filled in to change. |
| Why did this open? | `\sw` |  |  | Says which command, key, setting or event opened what is on show. |
| Show the commands you use most | `\sx` |  |  | Shows how often you use each command, and keys you could use instead. |
| Forget the command counts and answers | `\sD` |  |  | Empties the counts of the commands you use and the answers they were given. |
| Search the documentation… | `\sh` |  |  | Finds a page in the documentation on this machine: DevDocs, docsets and man pages. |
| Search the docsets… | `\sd` |  |  | Finds a page in the Dash docsets on this machine. |
| Search the document library… | `\sl` |  |  | Finds pages in the PDFs of the project's document library. |
| Open a man page… | `\sm` |  |  | Opens a man page by its name. |
| Find the pack for this chip… | `\sp` |  |  | Finds the datasheet, manual and register file for the project's chip and downloads them. |
| Open Search in files' hits as a tab | `\st` |  |  | Opens the search results in a tab that stays. |
| Search in files: only some files (globs) | `\si` |  |  | Finds text only in files whose names match, such as `*.cpp`. |
| Search in files: in the open files | `\so` |  |  | Finds text only in the files that are open. |
| Search in files: in the changed files | `\sC` |  |  | Finds text only in the files changed since the last commit. |
| Search in files: in a folder… | `\sF` |  |  | Finds text only in a folder you choose. |
| Structural search… | `\sa` |  |  | Finds code by its structure, with `ast-grep` patterns such as `foo($A, $B)`. |
| Structural replace… | `\sA` |  |  | Rewrites every piece of code that matches a pattern, after showing the matches. |
| Quickfix: open the list | `\sq` |  |  | Opens the quickfix list in a tab. |
| Show the clipboard history | `\sy` |  |  | Lists what was copied before, to paste one again. |
| Find the next match | `\sn` | `Cmd+G` | `F3` | Goes to the next match. |
| Find the previous match | `\sN` | `Cmd+Shift+G` | `Shift+F3` | Goes to the match before the cursor. |
| Go to the next hit of Search in files | `\sj` | `F4` | `F4` | Goes to the next search result. |
| Go to the previous hit of Search in files | `\sJ` | `Shift+F4` | `Shift+F4` | Goes to the search result before the last one opened. |
| Find: regular expressions on or off | `\sX` | `Option+R` | `Alt+R` | Reads the text searched for as a regular expression, or as it is. |
| Find: match case on or off | `\sU` | `Option+C` | `Alt+C` | Has the search tell capitals from small letters, or not. |
| Find: whole words on or off | `\sW` | `Option+W` | `Alt+W` | Has the search find whole words only, or parts of words too. |
| Find: only in the selection (on or off) | `\sB` |  |  | Keeps finding and replacing in a file to what was selected when the box opened, or to all of it again. |
| Replace: keep each match's case (on or off) | `\sP` |  |  | Has a replacement keep each match's capitals. |
| Search in files: leave vendored code out (on or off) | `\sv` |  |  | Leaves the files of vendor folders out of a search, or takes them in. |
| Search in files: in every file | `\sL` |  |  | Finds text in every file, those git ignores included. |
| Open the references as a tab | `\sT` |  |  | Opens the references found in a tab that stays. |
| Open the call hierarchy as a tab | `\sH` |  |  | Opens the call hierarchy in a tab that stays. |
| Replace in the hits left | `\sM` |  |  | Replaces the text in the results that are still listed, after asking. |
| Edit the results in place | `\sE` |  |  | Makes the list of results editable; saving it changes the lines in their files. |
| Open documentation at an address… | `\sO` |  |  | Opens a documentation page by its address. |
| Download a DevDocs set… | `\sG` |  |  | Downloads one of DevDocs' documentation sets, to read without a network. |
| Quickfix: next entry | `\sQn` |  |  | Goes to the next entry of the quickfix list. |
| Quickfix: previous entry | `\sQp` |  |  | Goes to the entry before in the quickfix list. |
| Quickfix: first entry | `\sQf` |  |  | Goes to the first entry of the quickfix list. |
| Quickfix: last entry | `\sQl` |  |  | Goes to the last entry of the quickfix list. |
| Quickfix: close the list | `\sQc` |  |  | Closes the quickfix list. |

### `\w`: Window

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Go to the split on the left | `\wh` | `Cmd+Option+Left` | `Ctrl+Alt+Left` or `Alt+Shift+H` | Moves the keyboard to the split on the left. |
| Go to the split below | `\wj` | `Cmd+Option+Down` | `Ctrl+Alt+Down` or `Alt+Shift+J` | Moves the keyboard to the split below. |
| Go to the split above | `\wk` | `Cmd+Option+Up` | `Ctrl+Alt+Up` or `Alt+Shift+K` | Moves the keyboard to the split above. |
| Go to the split on the right | `\wl` | `Cmd+Option+Right` | `Ctrl+Alt+Right` or `Alt+Shift+L` | Moves the keyboard to the split on the right. |
| Close the split | `\wc` | `Cmd+Shift+W` | `Ctrl+Shift+W` | Closes the split; its tabs go to the one beside it. |
| Move the tab to the split on the left | `\wH` | `Cmd+Option+Shift+Left` | `Ctrl+Alt+Shift+Left` | Moves the tab into the split to the left. |
| Move the tab to the split on the right | `\wL` | `Cmd+Option+Shift+Right` | `Ctrl+Alt+Shift+Right` | Moves the tab into the split to the right. |
| Move the tab to the split above | `\wK` | `Cmd+Option+Shift+Up` | `Ctrl+Alt+Shift+Up` | Moves the tab into the split above. |
| Move the tab to the split below | `\wJ` | `Cmd+Option+Shift+Down` | `Ctrl+Alt+Shift+Down` | Moves the tab into the split below. |
| Make the split wider | `\w>` | `Cmd+Ctrl+Right` | `Ctrl+Alt+Shift+L` | Makes the split wider. |
| Make the split narrower | `\w<` | `Cmd+Ctrl+Left` | `Ctrl+Alt+Shift+H` | Makes the split narrower. |
| Make the split taller | `\w+` | `Cmd+Ctrl+Down` | `Ctrl+Alt+Shift+J` | Makes the split taller. |
| Make the split shorter | `\w-` | `Cmd+Ctrl+Up` | `Ctrl+Alt+Shift+K` | Makes the split shorter. |
| Show or hide the side panel | `\we` | `Cmd+B` | `Ctrl+B` or `Alt+B` | Shows the side panel, or hides it. |
| Save perspective as… | `\wS` |  |  | Saves the splits, their tabs and the panels under a name. |
| Switch perspective… | `\wr` |  |  | Puts a saved arrangement of splits and tabs back. |
| Delete perspective… | `\wD` |  |  | Deletes a saved arrangement of splits and tabs. |
| Save workspace as… | `\wWs` |  |  | Gives the folders open now a name, to open them together again. |
| Open workspace… | `\wWo` |  |  | Opens a workspace: its folders, settings and arrangement. |
| Delete workspace… | `\wWd` |  |  | Deletes a named workspace, but none of its folders. |
| Set a setting for this workspace… | `\wWe` |  |  | Gives a setting a value that holds only in this workspace. |
| Remove a setting of this workspace… | `\wWx` |  |  | Takes back a setting that holds only in this workspace. |
| Make the splits the same size | `\w=` |  |  | Gives all splits the same room. |
| Maximize the split (on or off) | `\wm` | `Cmd+Option+Enter` | `Ctrl+Alt+Enter` | Gives the split all the room, or puts the others back as they were. |
| Undo the layout change | `\wz` | `Cmd+Option+Z` | `Ctrl+Alt+Z` | Takes back the last change to how the splits are arranged. |
| Redo the layout change | `\wZ` | `Cmd+Option+Shift+Z` | `Ctrl+Alt+Shift+Z` | Makes the layout change taken back last again. |
| Lock the split's size (on or off) | `\wa` | `Cmd+Option+\` | `Ctrl+Alt+\` | Keeps the split's size when others are resized, or lets it change. |
| Lock the split's width (on or off) | `\w\|` |  |  | Keeps the split's width when others are resized, or lets it change. |
| Lock the split's height (on or off) | `\w_` |  |  | Keeps the split's height when others are resized, or lets it change. |
| Close the other splits | `\wo` |  |  | Closes every split but this one. |
| Move the tab to a new window | `\wn` |  |  | Gives the tab a window of its own. |
| Move the tab to the first window | `\wb` |  |  | Brings a tab from another window back to the first one. |
| Move the side panel tab to a new window | `\wT` |  |  | Gives the side panel's tab a window of its own. |
| Dock the tool tab in the side panel | `\wd` |  |  | Puts a tool's tab back in the side panel. |
| Pin to the reference slot | `\wp` |  |  | Keeps the tab on show in a split of its own that opened files leave alone. |
| Unpin the reference | `\wu` |  |  | Takes the tab on show out of the reference slot. |
| Show the next reference | `\wN` |  |  | Shows the next of the tabs in the reference slot. |
| Show the reference before | `\wB` |  |  | Shows the tab before this one in the reference slot. |
| Go to the reference slot (or back) | `\wg` |  |  | Moves the keyboard to the reference slot, or back. |
| Close the reference slot | `\wX` |  |  | Closes the reference slot and its tabs. |

### `\k`: Bookmarks

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Bookmark this line… | `\ka` |  |  | Keeps the cursor's line as a bookmark, with a note if you like. |
| Remove the bookmark on this line | `\kd` |  |  | Takes the bookmark off the cursor's line. |
| Go to the next bookmark | `\kn` |  |  | Goes to the bookmark after the cursor, on through the folder's files. |
| Go to the previous bookmark | `\kp` |  |  | Goes to the bookmark before the cursor, back through the folder's files. |
| Bookmarks in the drawer | `\kk` |  |  | Lists the bookmarks in the drawer, over the text. |
| Show Bookmarks | `\kK` |  |  | Opens the bookmarks in the side panel. |

### `\t`: Terminal

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Show or hide the terminal | `\tt` | `` Ctrl+` `` | `` Ctrl+` `` | Shows the terminals, or hides them while their programs run on. |
| Show or hide the drawer | `\td` | `` Ctrl+Option+` `` | `` Ctrl+Alt+` `` | Shows the drawer that slides over the text, or puts it away. |
| Open a tool in the drawer… | `\tD` |  |  | Chooses what the drawer shows: a terminal or one of the panel's tabs. |
| Terminal in the drawer | `\tU` |  |  | Shows a terminal in the drawer. |
| Problems in the drawer | `\tO` |  |  | Shows the Problems tab in the drawer. |
| Recent runs in the drawer | `\tR` |  |  | Shows the recent runs in the drawer. |
| New terminal | `\tn` | `` Ctrl+Shift+` `` | `` Ctrl+Shift+` `` | Opens another terminal in the project's folder. |
| New terminal on this machine | `\th` |  |  | Opens a terminal on this machine, whichever machine the project is on. |
| Rename the terminal… | `\tN` |  |  | Gives the terminal in front a name that its programs do not change. An empty name lets them again. |
| Send the lines to the Python console | `\ts` |  |  | Runs the selected lines, or the cursor's line, in the Python console. |
| Copy mode in the terminal (Vim's keys over its lines) | `\tc` |  |  | Moves over the terminal's lines with Vim's keys, to select and copy. |
| Broadcast typing to this terminal (on or off) | `\tb` |  |  | Adds this terminal to those that get what you type in any of them. |
| Broadcast typing to every terminal | `\tB` |  |  | Sends what you type to all open terminals at once. |
| Stop broadcasting typing | `\tx` |  |  | Has typing go only to the terminal in front again. |
| Open the terminal's lines as text | `\tl` |  |  | Opens all the terminal's lines as a file of text. |
| Read the terminal's report as problems | `\tP` |  |  | Reads the errors in the terminal's output into the Problems tab. |
| Follow the file as it grows | `\tf` |  |  | Shows the end of a file as it grows, like `tail -F`. |
| Show the kept terminals | `\ta` |  |  | Lists the terminals whose programs run on without blit, to open again or end. |
| Go to the previous prompt | `\tk` | `Cmd+Up` | `Ctrl+Up` or `Ctrl+Shift+Up` | Goes to the command before in the terminal. |
| Go to the next prompt | `\tj` | `Cmd+Down` | `Ctrl+Down` or `Ctrl+Shift+Down` | Goes to the next command of the terminal. |
| Select the command's output | `\to` | `Cmd+Shift+A` |  | Selects all that the last command printed. |
| Fold the command's output (or show it again) | `\tz` |  |  | Folds a command's output to one line, or shows it again. |
| Fold the terminal's long outputs | `\tZ` |  |  | Folds each output longer than the terminal is high. |
| Show the terminal's folded outputs | `\tu` |  |  | Unfolds every output in the terminal. |
| Filter the command's output… | `\t/` |  |  | Shows only the lines of a command's output that have a text in them. |
| Pin the command's output | `\ti` |  |  | Keeps a copy of the command's output in a tab beside the terminal. |
| Compare the command's output with the pinned one | `\t=` |  |  | Shows how the command's output differs from the output pinned before. |

### `\x`: Diagnostics

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Show Problems | `\xx` | `Cmd+Shift+M` | `Ctrl+Shift+M` | Opens the Problems tab: errors and warnings from builds and language servers. |
| Go to the next problem | `\xn` | `F8` | `F8` | Goes to the next error or warning, on through the files. |
| Go to the previous problem | `\xp` | `Shift+F8` | `Shift+F8` | Goes to the error or warning before, back through the files. |
| Open the problems as a tab | `\xt` |  |  | Opens the problems in a tab that stays. |
| Read the problems from this file… | `\xr` |  |  | Reads a tool's report from a file into the Problems tab. |
| Check the code against MISRA C (cppcheck) | `\xC` |  |  | Checks the project against the MISRA C rules with `cppcheck`. |
| Check the code against its rules (semgrep, ast-grep) | `\xR` |  |  | Checks the project with the rules it keeps for `semgrep` or `ast-grep`. |
| Check this file against MISRA C (cppcheck) | `\xX` |  |  | Checks the file in front against the MISRA C rules with `cppcheck`. |
| Check this file against the project's rules (semgrep, ast-grep) | `\xP` |  |  | Checks the file in front with the rules the project keeps for `semgrep` or `ast-grep`. |
| Check the code against CERT C and C++ | `\xE` |  |  | Checks the project against the CERT C and C++ rules. |
| Check this file against CERT C and C++ | `\xe` |  |  | Checks the file in front against the CERT C and C++ rules. |
| Show the contracts and thread rules | `\xK` |  |  | Gathers what the project's C and C++ functions ask of their callers into one table, and lists the calls that break it in Problems. |
| Show this file's contracts and thread rules | `\xi` |  |  | Gathers what the functions of the file in front ask of their callers, and lists its calls that break it in Problems. |
| Waive the rule's finding… | `\xW` |  |  | Accepts a rule's finding, with the reason written in the project. |
| Show the accepted findings | `\xA` |  |  | Lists every finding the project accepts, from every checker, with its reason and whether it still matches. |
| Accept the secret or the advisory… | `\xa` |  |  | Accepts what looks like a secret, or a package's known vulnerability, with the reason written in the project. |
| Move the older waiver files into one | `\xO` |  |  | Takes the entries of the older waiver files over into one, asking first. |
| Check the packages for known vulnerabilities | `\xv` |  |  | Looks the project's packages up in the list of known security problems. |
| Quickfix: the build's problems | `\xq` |  |  | Fills the quickfix list with the build's problems. |
| Show the messages | `\xm` |  |  | Lists the last messages blit showed. |
| Mute messages like… | `\xM` |  |  | Stops messages like the one you choose from appearing. |
| Show blit's own state | `\xs` |  |  | Shows what blit is using: memory, processes, open files and servers. |
| Performance HUD (on or off) | `\xh` |  |  | Shows blit's frame rate, input delay and memory use in a corner. |
| Stop a background job… | `\xj` |  |  | Lists the work running in the background and stops one. |
| Show the network log | `\xN` |  |  | Lists every request blit made to the network, with what asked for it. |
| Show the language servers | `\xl` |  |  | Lists the running language servers with their state, project, files and errors. |
| Stop or start a language server… | `\xS` |  |  | Stops a language server that is running, or starts one that stopped. |
| Show the files the language servers could not read | `\xf` |  |  | Lists the files a language server gave up on, and why. |
| Show the toolchains and PATH | `\xT` |  |  | Lists the compilers and build tools that blit would run, and where each comes from. |
| Copy the problem's message | `\xy` |  |  | Copies the place and the message of the problem picked, or of the one on the cursor's line. |
| Show fewer kinds of problems | `\xV` |  |  | Shows errors and warnings in Problems, then errors alone, then every kind. |
| Show only this file's problems, or every file's | `\xF` |  |  | Limits Problems and F8 to the file in front, or not. |
| Hide the problem's rule | `\xH` |  |  | Leaves problems of the same rule out of Problems and F8. |
| Show every problem again | `\xU` |  |  | Takes away every limit on what Problems shows. |
| Merge the build's and the language servers' problems, or keep them apart | `\xb` |  |  | Lists the build's and the language servers' problems together, or by where they came from. |
| Show the system log | `\xg` |  |  | Follows the system's log, here or on the file's machine. |
| Read the file as a log | `\xL` |  |  | Shows a file as a log: coloured by level, with filters and times. |
| Try a regular expression in each engine… | `\xG` |  |  | Tries one pattern in several languages' regular expression engines, and shows where they differ. |
| Unmute messages… | `\xu` |  |  | Lets messages that were muted appear again. |
| Dismiss the messages | `\xc` |  |  | Takes all messages off the screen. |
| Press the message's button | `\xo` | `Cmd+Shift+Enter` | `Ctrl+Shift+Enter` | Presses the button of the newest message. |
| Show the work under way | `\xw` |  |  | Lists what is under way now, and how far it is, over the messages. |
| Open a packet capture… | `\xko` |  |  | Opens a network capture as a list of packets. |
| Filter the packets… | `\xkf` |  |  | Shows only the packets that match a `tshark` filter. |
| Show every packet | `\xka` |  |  | Takes the filter off the packet list. |
| Follow the packet's conversation | `\xks` |  |  | Shows only the packets of the same conversation. |
| Follow the packet's conversation as bytes | `\xkS` |  |  | Shows the bytes that the packet's two ends sent each other. |
| Go to a packet… | `\xkg` |  |  | Goes to a packet by its number. |
| Show the packets' times another way | `\xkt` |  |  | Shows the packets' times from the start, from the packet before, or as the time of day. |
| Read the capture again | `\xkr` |  |  | Reads the capture file again, for packets added since. |

### `\p`: Profile

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Record a profile of the Profile tab's program | `\pr` |  |  | Runs the program and records where it spends its time. |
| Record a memory profile of the Profile tab's program | `\pm` |  |  | Records what memory the program allocates, and where. |
| Run the program with a live heap map… | `\ph` |  |  | Runs a program with blit's allocator and draws every block it holds, by address, while it runs. |
| Compare with another heap map… | `\pd` |  |  | Shows who holds more or less memory than in another kept run of a live heap map. |
| Record a profile of the Profile tab's program's waiting | `\pw` |  |  | Records where the program waits: on locks, files, the network or sleep. |
| Attach the profiler to a running program… | `\pa` |  |  | Records a profile of a program that is already running. |
| Profile with Coz: which lines would speed the program up (causal profiling)… | `\pC` |  |  | Finds the lines whose speed would matter most to the whole program, with Coz. |
| Open a Coz profile… | `\pQ` |  |  | Shows a profile that Coz made before. |
| Count the Profile tab's program's events (perf stat) | `\ps` |  |  | Runs the program and counts cycles, cache misses, branches and more. |
| Measure the Profile tab's program's energy (RAPL) | `\pe` |  |  | Measures the energy the program uses, on Linux. |
| Show where the Profile tab's program's pipeline slots go (top-down) | `\pT` |  |  | Says what holds the processor back: the front end, bad guesses, the back end or nothing. |
| Count the Profile tab's program by a group of CPU counters (LIKWID, perf)… | `\pg` |  |  | Runs the program with the counters you pick: memory bandwidth, branches and so on. |
| Place the Profile tab's program on the CPU's roofline | `\pR` |  |  | Draws how near the program comes to the most the CPU and its memory can do. |
| Measure the CPU's roofline ceilings again | `\pH` |  |  | Measures anew the most that the CPU can compute and its memory can move. |
| Show the cache lines the Profile tab's program's threads contend for (perf c2c) | `\pF` |  |  | Lists the cache lines that threads take from each other, with the fields in each. |
| Hide the contended cache lines' marks | `\pj` |  |  | Takes the marks of contended fields off the source. |
| Show which memory node each allocation of the Profile tab's program lands on | `\pP` |  |  | Runs the program and lists its allocations by the memory node their pages are on. |
| Show the profile's OpenMP regions | `\pO` |  |  | Shows the profile's OpenMP regions and how evenly their threads worked. |
| Show the CPU topology | `\pU` |  |  | Shows the machine's cores, threads, caches and memory nodes. |
| Stop recording | `\px` |  |  | Ends the recording and shows the profile. |
| Open a profile… | `\po` |  |  | Opens a profile recorded by `perf`, Instruments or another profiler. |
| Compare with a profile… | `\pc` |  |  | Shows what got slower or faster against another profile. |
| Export the profile… | `\pE` |  |  | Writes the profile in front as speedscope's JSON or as collapsed stacks, for other viewers. |
| Show Profile | `\pv` | `Cmd+Shift+R` | `Ctrl+Shift+R` | Opens the Profile tab: record a program and see where its time goes. |
| Show the profiled function's instructions by cost | `\pi` |  |  | Shows how much time each machine instruction of the function took. |
| Show or hide inline performance labels | `\pl` |  |  | Shows beside each line how much time it took in the profile, or hides it. |
| Open a trace… | `\pt` |  |  | Opens a trace of events over time, such as Chrome's or Perfetto's. |
| Show the trace's calls between modules… | `\pq` |  |  | Draws the calls between a recorded program's parts as a sequence diagram. |
| Show where the GPU's waves waited | `\pW` |  |  | Opens a page of the clocks a capture's shaders spent waiting, by kind of instruction and by draw. |
| Show the trace's GPU memory | `\pM` |  |  | Plots the GPU memory in use over a trace, the holes left as blocks were freed, what keeps growing and what was never freed. |
| Show the GPU's memory at the trace's cursor as a map | `\pG` |  |  | Draws the blocks and holes in a GPU's memory at the trace's cursor, by who allocated them, and follows the cursor. |
| Show the trace's copies that could overlap with work | `\pV` |  |  | Lists the copies between the GPU and the host that ran with no kernel beside them, why, and what overlapping them could save. |
| Show what the trace's GPUs sent each other | `\pD` |  |  | Draws which GPU sent which how much, over which link, and how much of the link that took. |
| Trace a command's system calls… | `\pS` |  |  | Runs a command and shows its system calls over time. |
| Trace a running program's system calls… | `\pA` |  |  | Records the system calls of a process that is already running. |
| Plot a bpftrace program's numbers… | `\pB` |  |  | Runs a `bpftrace` program and plots the numbers it prints. |
| Capture with Tracy… | `\py` |  |  | Records a program built with Tracy for some seconds and shows its zones. |
| Read the build's times… | `\pb` |  |  | Shows where a build's time went, from the compilers' own timings. |
| Find what makes the build slow | `\pf` |  |  | Lists the files, headers and templates that take longest to build. |
| Benchmark commands… | `\pn` |  |  | Times two or more commands against each other over several runs. |
| Benchmark the same commands again | `\pN` |  |  | Times the same commands again and compares them with earlier commits. |
| Show the last benchmark of commands | `\pL` |  |  | Opens the results of the last command benchmark. |
| Zoom the flame graph into the chosen function | `\pz` | `Space` | `Space` | Shows the chosen function and what it calls over the flame graph's whole width. |
| Zoom the flame graph out | `\pZ` | `Esc` | `Esc` | Shows the caller of the function the flame graph is zoomed into. |

### `\W`: Waves

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Waves: pan left | `\Wh` | `H` | `H` | Moves the view a little earlier. |
| Waves: pan right | `\Wl` | `L` | `L` | Moves the view a little later. |
| Waves: pan left a screen | `\WH` | `Shift+H` | `Shift+H` | Moves the view one screen earlier. |
| Waves: pan right a screen | `\WL` | `Shift+L` | `Shift+L` | Moves the view one screen later. |
| Waves: zoom in about the cursor | `\W=` | `=` | `=` | Shows a shorter stretch of time, with the cursor kept in place. |
| Waves: zoom out about the cursor | `\W-` | `-` | `-` | Shows a longer stretch of time, with the cursor kept in place. |
| Waves: show the whole run | `\W0` | `0` | `0` | Zooms out until the whole run is in view. |
| Waves: next row | `\Wj` | `J` | `J` | Chooses the row below. |
| Waves: previous row | `\Wk` | `K` | `K` | Chooses the row above. |
| Waves: move the row down | `\WJ` | `Shift+J` | `Shift+J` | Moves the row chosen down in the list. |
| Waves: move the row up | `\WK` | `Shift+K` | `Shift+K` | Moves the row chosen up in the list. |
| Waves: next change of the row | `\Wn` | `N` | `N` | Goes on to the next change of the row's value. |
| Waves: previous change of the row | `\WN` | `Shift+N` | `Shift+N` | Goes back to the last change of the row's value. |
| Waves: next time the row has the value at the cursor | `\W*` | `*` | `*` | Moves the cursor to the next time the row has the value it has now. |
| Waves: previous time the row had the value at the cursor | `\W#` | `#` | `#` | Moves the cursor back to the last time the row had the value it has now. |
| Waves: add a signal… | `\W/` | `/` | `/` | Adds rows for signals of the dump, found by name. |
| Waves: set a marker at the cursor… | `\Wm` |  |  | Puts a named marker at the cursor. |
| Waves: go to a marker… | `\W'` |  |  | Moves the cursor to a marker you choose. |
| Waves: choose a stretch of time from the cursor | `\Wv` | `V` | `V` | Starts choosing a stretch of time at the cursor, to zoom to, measure or copy. |
| Waves: zoom to the stretch chosen, or from the cursor to the last marker | `\Wz` | `Z` | `Z` | Zooms to the stretch of time chosen, or to the time between the cursor and the last marker. |
| Waves: the row's next radix | `\Wr` | `R` | `R` | Shows the row's values in the next number format: hex, decimal, binary and more. |
| Waves: the row as a plot, or as its values | `\Wa` | `A` | `A` | Draws the row's values as a curve, or as text again. |
| Waves: open or close the bus or the group | `\Wo` | `Enter` | `Enter` | Shows or hides the bits of the bus, or the rows of the group. |
| Waves: choose rows | `\WV` | `Shift+V` | `Shift+V` | Starts choosing several rows, to group, move or remove them together. |
| Waves: group the rows chosen | `\Wg` |  |  | Puts the chosen rows into one group that opens and closes. |
| Waves: remove the row | `\Wd` |  |  | Takes the row off the list. |
| Waves: undo the last change to the rows | `\Wu` | `U` | `U` | Takes back the last change to the list of rows. |
| Waves: copy the signal's path | `\Wy` |  |  | Copies the signal's full path in the design. |
| Waves: copy the value at the cursor | `\WY` |  |  | Copies the row's value at the cursor. |
| Waves: go to the signal's declaration | `\Ws` |  |  | Goes to the line of the design that declares the signal. |
| Waves: the signal's drivers and loads in the source | `\WD` |  |  | Lists what drives and what reads the signal in the design's sources. |
| Waves: name the row's values… | `\We` |  |  | Gives names to the row's values, such as a state machine's states. |
| Waves: the row in fixed point… | `\Wx` |  |  | Reads the row's bits as a fixed-point number of the format you type. |
| Waves: rename the group… | `\WR` |  |  | Changes the name of the group of rows. |
| Waves: colour the rows… | `\Wc` | `C` | `C` | Colours the chosen rows, or gives them their own colour back. |
| Waves: keep this run to compare | `\Wp` |  |  | Keeps this run, so that the next one shows what changed. |
| Waves: stop comparing | `\WP` |  |  | Ends the comparison with the run kept, or with another tab. |
| Save the waves as CSV or a picture… | `\WW` |  |  | Saves the signals and the stretch of time on show as CSV, SVG or PNG. |
| Copy the waves as a table | `\WB` |  |  | Copies the values on show with tabs between them, a line for each clock cycle. |
| Waves: compare with another wave tab… | `\WC` |  |  | Marks where the signals differ from those of another wave tab. |
| Waves: next difference from the run kept | `\W]` |  |  | Goes on to the next place that differs from the run compared with. |
| Waves: previous difference from the run kept | `\W[` |  |  | Goes back to the last place that differs from the run compared with. |
| Waves: find the next time where… | `\Wf` | `F` | `F` | Goes to the next time a condition over the signals holds. |
| Waves: find the previous time where… | `\WF` | `Shift+F` | `Shift+F` | Goes back to the last time a condition over the signals held. |
| Waves: the next time where it holds again | `\W;` | `;` | `;` | Goes on to the next time the condition searched for holds. |
| Waves: the previous time where it held | `\W,` | `,` | `,` | Goes back to the last time the condition searched for held. |
| Waves: next failed assertion | `\Wt` |  |  | Goes to the failed assertion after the cursor. |
| Waves: previous failed assertion | `\WT` |  |  | Goes to the failed assertion before the cursor. |
| Waves: spectrum of the row | `\WS` |  |  | Shows the frequency spectrum (FFT) of the row, over the stretch chosen or the whole run. |
| Waves: decode a protocol… | `\Wb` |  |  | Adds a row of the transfers a bus carries, such as UART, SPI, I2C or AXI. |
| Waves: add a signal from an expression… | `\WE` | `E` | `E` | Adds a row worked out from an expression over the dump's signals. |
| Waves: why the signal has its value at the cursor | `\Ww` | `W` | `W` | Explains the signal's value at the cursor from the line of the design that sets it. |
| Waves: translate with a script… | `\WI` |  |  | Adds a row under the signal with each value as a script writes it, such as an instruction's name. |
| Waves: compare with a model… | `\WM` |  |  | Draws a golden model's output, or the kept run's, behind the design's own, and the error between them. |
| Waves: mark timing violations from a log… | `\WX` |  |  | Reads timing violations from a simulator's log and marks them on the signals. |
| Waves: next timing violation | `\W)` |  |  | Goes to the timing violation after the cursor. |
| Waves: previous timing violation | `\W(` |  |  | Goes to the timing violation before the cursor. |
| Waves: run the tab's scripts and models again | `\W!` |  |  | Runs the scripts and models that make rows of this wave tab again. |
| Waves: narrow the names column | `\W<` | `<` | `<` | Makes the column of signal names narrower. |
| Waves: widen the names column | `\W>` | `>` | `>` | Makes the column of signal names wider. |

### `\T`: Time (shared cursor)

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Align this tab's time with the shared cursor | `\Ta` |  |  | Lines this tab's time up with the shared cursor. |
| Link this tab's time cursor (on or off) | `\Tl` |  |  | Has this tab follow the time cursor that waves, traces and logs share, or not. |
| Shift this tab's time by… | `\Ts` |  |  | Moves this tab's time earlier or later by a length you type. |
| Clear this tab's time alignment | `\Tc` |  |  | Forgets how this tab's time was lined up with the others. |
| Show the time bus | `\Tt` |  |  | Lists the tabs that share the time cursor, each with its clock, offset and drift. |

### `\R`: Remote

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Connect to a server… | `\Rc` |  |  | Lists the machines you can open, SSH's hosts first, and opens a folder on the one you pick or type. |
| Open a machine… | `\Re` |  |  | Lists every machine you can open: servers, containers, pods, jobs' nodes and WSL. |
| Reconnect to the servers that dropped | `\Rr` |  |  | Connects again to every machine whose connection failed. |
| Show the remote log | `\Rl` |  |  | Shows what each connection to another machine did and said since blit started. |
| Stop the agent on the server | `\Rs` |  |  | Ends blit's agent on the server, and all it runs there, after asking. |
| Show the agent's messages as a sequence diagram | `\RA` |  |  | Draws the last messages between blit and its agent on the other machine as a sequence diagram. |
| Open in the dev container | `\Rd` |  |  | Opens the working folder in the container its `devcontainer.json` describes. |
| Rebuild the dev container | `\RD` |  |  | Removes the project's dev container and makes it again. |
| Reach a port on the project's machine… | `\Rp` |  |  | Makes a port on the project's machine reachable at `localhost` here. |
| Stop reaching a port on another machine… | `\RP` |  |  | Ends a port forward to another machine. |
| Show the machine | `\Rm` |  |  | Shows a machine's processor, memory, graphics card, disks and processes. |
| Who holds a port or device… | `\Rh` |  |  | Says which processes use a network port or a serial device. |
| Show the disk use | `\Rz` |  |  | Shows which folders and files take up the most room on the disk. |
| Show the containers | `\Rk` |  |  | Lists Docker's containers, compose projects and images on the file's machine. |
| Open a container… | `\RK` |  |  | Lists the machines you can open, the running containers first. |
| Open a throwaway container… | `\Rw` |  |  | Starts a container of the image you pick with a copy of the folder, gone once closed. |
| Close the throwaway container | `\RW` |  |  | Deletes the container with all that is in it, and opens the folder it was a copy of again. |
| Show the ports | `\Ro` |  |  | Lists the ports that programs listen on and those forwarded from other machines. |
| Download from another machine… | `\Ru` |  |  | Copies a file or folder from another machine into a folder here. |
| Fetch the build's files from the project's machine | `\Rf` |  |  | Copies the remote build's files that changed to this machine. |
| Choose which files a remote build sends back | `\RF` |  |  | Opens the file that says what a remote build copies here, and when. |
| Slurm: An interactive allocation… | `\Ra` |  |  | Asks Slurm for an interactive allocation and opens a terminal in it. |
| HTCondor: Submit the file as a job | `\RJ` |  |  | Submits the submit description in front to HTCondor. |
| Show the batch jobs | `\Rj` |  |  | Lists every Slurm and HTCondor job of yours on the file's machine in the Build tab, to follow its log, cancel it or open its node. |
| Open a job's node… | `\Rn` |  |  | Lists the machines you can open, the nodes of your running batch jobs first. |
| Open a WSL distribution… | `\RL` |  |  | Lists the machines you can open, a Windows machine's Linux distributions first. |
| Keep a token in the keychain… | `\Rt` |  |  | Keeps a server's token in the system's keychain, for the tools that need it. |
| Forget a token kept in the keychain… | `\RT` |  |  | Deletes a token that blit keeps in the system's keychain. |
| Show or hide the secrets on screen | `\Rv` |  |  | Shows the passwords and tokens that blit hides in files, or hides them again. |
| Open the request scratchpad | `\Rqo` |  |  | Opens a file of blit's own to write and send HTTP and other network requests from. |
| Send the request | `\Rqs` |  |  | Sends the request at the cursor, and shows what comes back. |
| Stop the request | `\Rqx` |  |  | Stops the request that is running, or closes its connection. |
| Keep a secret for requests… | `\Rqk` |  |  | Saves a password or token that request files name in the system's keychain. |
| Forget a secret for requests… | `\Rqf` |  |  | Deletes a secret kept for request files from the system's keychain. |
| Share this session… | `\RSs` |  |  | Shares this session, so that others can edit the same files from their own blit. |
| Join a shared session… | `\RSj` |  |  | Joins a session another blit shares, from its join string. |
| Follow someone in the session… | `\RSf` |  |  | Keeps your view where one person in the shared session is, until you type. |
| Show the terminal to the session's guests, or stop | `\RSt` |  |  | Shows the terminal in front to the session's guests as a read-only tab, or stops. |
| Make a guest of the session read only, or let them edit… | `\RSo` |  |  | Chooses a guest of the session you share and stops them from changing and saving its files, or lets them again. |
| Remove a guest from the session… | `\RSr` |  |  | Ends a guest's part in the session you share and makes a new join string, as the old one no longer works. |
| Copy the join string | `\RSc` |  |  | Copies the string that guests use to join the shared session. |
| Stop sharing, or leave the shared session | `\RSx` |  |  | Ends the shared session at the host, or leaves it as a guest. |

### `\u`: Ui

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Distraction-free mode (on or off) | `\uz` |  |  | Fills the screen with the text alone. |
| Presentation mode (on or off) | `\up` |  |  | Hides all but the text and makes it larger, for showing to others. |
| Choose a font… | `\uY` |  |  | Lists the monospace fonts installed and shows the text in each as you move through them. |
| Preview beside the file (Markdown, a notebook, or an SVG's picture) | `\uv` | `Cmd+Shift+V` | `Ctrl+Alt+V` | Shows the finished page beside the text, and keeps it up to date. |
| Preview in place of the file (on or off) | `\uV` | `Cmd+Option+V` | `Ctrl+Alt+Shift+V` | Shows the finished page in the file's own place, or the text again. |
| Run the state machine | `\um` |  |  | Steps through a Mermaid state diagram, event by event. |
| Check the timing diagram | `\uT` |  |  | Checks a WaveDrom timing diagram against the constraints written in it. |
| Open the block canvas | `\uB` |  |  | Draws a system as blocks with ports and wires, kept in a `.blocks` file. |
| Open the queue model | `\uQ` |  |  | Opens the picture of a .queues file beside its text, or starts a new one: throughput, latency and the full queue. |
| Set a measured run beside the queue model… | `\uM` |  |  | Puts the numbers of the waves or the trace open in a tab next to the model's. |
| Save the diagram as a picture or text… | `\uP` |  |  | Saves the diagram or schematic on show as a picture (PNG, SVG), or a diagram as text. |
| Make the text bigger | `\u+` | `Cmd+=` | `Ctrl+=` | Makes the text one step larger. |
| Make the text smaller | `\u-` | `Cmd+-` | `Ctrl+-` | Makes the text one step smaller. |
| Reset text size | `\u0` | `Cmd+0` | `Ctrl+0` | Gives the text the size from the settings again. |
| Make this split's text bigger | `\u>` | `Cmd+Option+=` | `Ctrl+Alt+=` | Makes the text of this split larger, the others left alone. |
| Make this split's text smaller | `\u<` | `Cmd+Option+-` | `Ctrl+Alt+-` | Makes the text of this split smaller, the others left alone. |
| Reset this split's text size | `\u=` | `Cmd+Option+0` | `Ctrl+Alt+0` | Gives this split's text the size the others have. |
| Make the interface bigger | `\uL` |  |  | Makes the tabs, panels and menus larger. |
| Make the interface smaller | `\uS` |  |  | Makes the tabs, panels and menus smaller. |
| Reset the interface size | `\uR` |  |  | Gives the tabs, panels and menus their usual size again. |
| Highlight this large file anyway | `\uh` |  |  | Colours the syntax of a file so large that blit leaves it plain. |
| Use the language server and soft wrap in this large file | `\uH` |  |  | Turns on for this file what blit leaves off in very large ones. |
| Go to the next invisible character | `\uI` |  |  | Goes to the next character of the text that cannot be seen. |
| Remove the invisible characters | `\uX` |  |  | Deletes every zero-width, direction-changing and other invisible character blit warns about in this file, as one undo step. |
| Show or hide the Inspector | `\ui` | `Cmd+Option+I` | `Ctrl+Alt+I` | Shows the Inspector, for values, pictures and arrays, or hides it. |

### `\H`: Help

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Open the manual | `\Hm` | `F1` | `F1` | Opens the manual in the Markdown preview. |
| Show the keys | `\Hk` |  |  | Shows a page of the keys, for the settings in use. |
| About blit | `\Ha` |  |  | Shows blit's version, its build and where its manual is, to copy for a bug report. |

### `\q`: Quit / session

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Quit | `\qq` | `Cmd+Q` | `Ctrl+Q` | Ends blit, after asking about files with changes. |

### Outside the command menu

| Command | Menu | macOS | Linux | What it does |
|---|---|---|---|---|
| Open the command menu |  | `Cmd+;` | `Ctrl+;` | Opens the menu of keys that leads to every command, and shuts it again. |

<!-- The end of what docs/generate.py writes. -->
