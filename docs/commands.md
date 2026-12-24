# Commands and keys

Everything blit does is a command with a key. The command menu (`\` in Normal mode, or Cmd+; in any mode; Ctrl+; on Linux) shows them grouped by what they are for, and the command search (Cmd+Shift+P) finds any by its name. This page lists the everyday keys, links to the pages with each tool's own, and lists blit's command-line options.

## Keys

Everything blit does can be done from the keyboard. **Cmd+Shift+P**
(Ctrl+Shift+P on Linux) searches every command by its name or its keys,
shows the keys of each, and runs the one chosen; typing `cmd+b` finds what
Cmd+B does, and Option+K (Alt+K on Linux), then any keys, looks those keys
up. The scripts' commands are there too.

![the command search, every command with its keys](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/commands.png)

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
| Copy / cut / paste | Cmd+C / X / V | Ctrl+C / X / V (or Ctrl+Shift+C / X / V) |
| The last paste changed for the copy before it / after it | Option+Y / Option+Shift+Y (`[y` `]y`) | Alt+Y / Alt+Shift+Y (`[y` `]y`) |
| Undo / redo | Cmd+Z / Shift+Cmd+Z | Ctrl+Z / Ctrl+Y or Ctrl+Shift+Z |
| Select all | Cmd+A | Ctrl+A (or Ctrl+Shift+A) |
| Expand the selection to what the syntax tree has around it / shrink it back | Ctrl+Shift+Cmd+Right / Left | Alt+Shift+= / - |
| Fold / unfold the block at the cursor | Cmd+Option+[ / ] | Ctrl+Alt+[ / ] |
| Fold or unfold every `#ifdef` branch / comment / function body | the command search, or `\ E I` / `\ E C` / `\ E B` | same |
| Swap the argument, item or statement with the next / the one before; split a list or join it ([Structure edits](editing.md#structure-edits)) | `g)` / `g(`; `g\|` in Vim's Normal mode, or the command search | same |
| Move the line (or the lines chosen) up / down; copy them below / above | Option+Up / Down; Option+Shift+Down / Up | Alt+Up / Down; Alt+Shift+Down / Up |
| Select the word, then add the next match as a caret / add every match | Cmd+D / Cmd+Shift+L | Ctrl+D or Alt+D (Ctrl+D is Vim's in its modes) / Ctrl+Shift+L |
| Add a caret on the line above / below | Ctrl+Shift+Up / Down | Ctrl+Alt+K / J |
| Add a caret (or take one away) / a column of carets | Option+click / Option+drag | Alt+click / Alt+drag |
| Skip this match for the next / take back the caret added last | Cmd+Option+Shift+D / Cmd+U | Ctrl+Alt+Shift+D / Ctrl+U or Alt+U |
| A caret at the end of each line selected | Option+Shift+I | Alt+Shift+I |
| Save / open (in a new tab) | Cmd+S / Cmd+O | Ctrl+S / Ctrl+O (or Alt+O) |
| Save as… / save all | Cmd+Shift+S / Cmd+Option+S | Ctrl+Shift+S / Ctrl+Alt+S |
| Open a folder | Cmd+Shift+O | Ctrl+Shift+O |
| Command search: every command, by its name or its keys; in it, look up the keys pressed next | Cmd+Shift+P; Option+K | Ctrl+Shift+P; Alt+K |
| Search everywhere: files, the project's symbols, commands and settings | Cmd+K | Ctrl+K or Ctrl+Shift+K (Ctrl+K is Vim's in Normal mode) |
| Go to file / Search in files (from one to the other, keeping what is typed) | Cmd+P / Cmd+Shift+F | Ctrl+P / Ctrl+Shift+F |
| Mark the row in the find box, to take several ([Taking several](code.md#taking-several)) | Tab; Option+M; Cmd+click | Tab; Alt+M; Ctrl+click |
| Pin the file in front (or unpin it) / go to pinned file 1 to 4 | Option+0 / Option+1 ... Option+4 | Alt+0 / Alt+1 ... Alt+4 |
| Find in this file; the next / previous match | Cmd+F; Cmd+G / Cmd+Shift+G | Ctrl+F (or Alt+F); F3 / Shift+F3 |
| Replace in this file / in files (in Find or Search in files, the field Replace with) | Cmd+Option+F / Cmd+Shift+H | Ctrl+Alt+F / Ctrl+Shift+H |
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
| Move to Trash (all those chosen) | Delete or Cmd+Backspace | Delete |
| Choose one more / the rows from the selected one | Cmd+click / Shift+click | Ctrl+click / Shift+click |
| Read the folders again | Cmd+R | Ctrl+R |
| The menu a right click opens (then Up/Down, Enter) | Shift+F10 or the Menu key | same |
| The folder above the working folder | Cmd+Up | Ctrl+Up |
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
Space zooms the flame graph into it (again: back out), Esc zooms out. In a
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
does). `blit --help` lists the options ([The command line](#the-command-line)).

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
  (`token=`, a URL with a password).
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
`blit.opt.history.answers = false` the keeping of answers, and **Forget the
command counts and answers** (`\ sD`) empties both.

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

![the command menu: backslash in Normal mode, its groups, then the Git keys](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/menu.gif)

![the command menu, opened with Cmd+; in Insert mode: its groups and keys](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/cmdmenu.png)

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
symbols of `.symtab` (else `.dynsym`) added, removed and changed in size,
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
