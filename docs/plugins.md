# Settings and plugins

Settings, keys, commands and plugins live in `~/.config/blit/init.lua`, in Lua 5.5, built in. A project can have its own `.blit/init.lua`. [init.example.lua](../init.example.lua) lists every setting with its default.

On this page:

- [Settings](#settings): [The settings screen's file (overrides.conf)](#the-settings-screens-file-overridesconf) · [The layers](#the-layers) · [Theme and font profiles](#theme-and-font-profiles) · [The system's settings](#the-systems-settings) · [A project's own settings](#a-projects-own-settings) · [Trusting a folder](#trusting-a-folder) · [.editorconfig](#editorconfig)
- [Scripts and plugins](#scripts-and-plugins): [Keys in one place (contexts)](#keys-in-one-place-contexts) · [Key conflicts](#key-conflicts) · [A command's own keys](#a-commands-own-keys) · [Reloading a plugin](#reloading-a-plugin) · [Debugging scripts](#debugging-scripts) · [The scripts' events](#the-scripts-events) · [Panels, buttons and the menu](#panels-buttons-and-the-menu) · [Menus, the gutter and the tree](#menus-the-gutter-and-the-tree) · [Documents, completion and hover](#documents-completion-and-hover) · [A wave tab's translators](#a-wave-tabs-translators)
- [Example: a droplets panel](#example-a-droplets-panel)

## Settings

Settings are made in `init.lua`
(`~/.config/blit/init.lua`; `$XDG_CONFIG_HOME` is honoured, and
`--config FILE` or `$BLIT_INIT` names another), with `blit.opt` and the
same names throughout, and by the settings screen, which keeps what it
changes in `overrides.conf` beside init.lua (below). Without either
everything is at its default.
"Open init.lua" opens it in blit, making it the first time from a template in which
every setting is listed with its default and commented out. Saving it in
blit applies it at once, and the bottom line says "Settings applied", or
what is wrong and on which line (`init.lua:12: unknown setting
editor.tabbar (did you mean editor.tab_bar?)`); edits made in another program apply the next time a blit
window gets focus.

![the settings screen: relative numbers turned off, then a theme picked](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/settings.gif)

Cmd+, (Ctrl+,) opens the settings screen: a tab of every setting, under
the template's headings, each with its value (in green where it is not the
default) and what it does, its keys on its first line. Enter changes the
one under the cursor: a switch flips, a theme or a setting of a few words
(`blit.opt.look.reduce_motion`'s "system", "on" and "off") is picked from a list,
anything else is typed (a list's items with commas between). A change is
written into `overrides.conf` and applied at once; init.lua is never
rewritten. `d` (or Delete) takes the setting's line out of overrides.conf,
once you say so, and says if init.lua (or another layer) still sets it.
O opens overrides.conf at the setting's line, or init.lua at its line
where only init.lua sets it. Space and Backspace only move, as they do in
any text. "Choose a theme…" keeps the theme it picks the same way.

After a setting's value the screen says where it was set: `init.lua:12`,
`overrides.conf:3`, `workspace NAME`, `profile NAME`, `.blit/init.lua:3`
or `.blit/local.lua:2` for the project's own files, or
`system /etc/xdg/blit/init.lua:4` for the system's. `:set NAME?` says it
too (`editor.tab_width=2 (set in .blit/local.lua:2)`).

### The settings screen's file (overrides.conf)

`overrides.conf`, beside init.lua, holds what the settings screen (and
"Choose a theme…", and muting a kind of message) sets. It is read as
data and never run as Lua: a line is `key = value`, the value as Lua
writes it (`true`, `13`, `"Menlo"`, `{ "ss01", "zero" }`), and a line
starting with `#` is a comment. The screen keeps its lines in order of
their keys and leaves your comments where they are. A line it cannot read
is reported with its number (`overrides.conf:3: a line that is not key =
value`) and the rest still apply. What it sets wins over init.lua, so a
change made on the screen holds even where init.lua sets the same
setting; take it out with `d` to let init.lua's count again. It is read
again when blit starts, when you save it in blit, and when a blit window
gets focus after another program changed it. "Open the settings screen's
overrides (overrides.conf)" (`\ fYo`) opens it (made with its header the first
time). `blit --clean` reads it no more than init.lua.

### The layers

Each setting comes from the last of these that sets it:

1. the system's init.lua ([The system's settings](#the-systems-settings));
2. your init.lua and the plugins;
3. overrides.conf;
4. the workspace's own settings ([Workspaces and perspectives](editing.md#workspaces-and-perspectives));
5. the theme and font profiles that apply now ([Theme and font profiles](#theme-and-font-profiles));
6. the project's `.blit/init.lua`, then its `.blit/local.lua`
   ([A project's own settings](#a-projects-own-settings)).

### Theme and font profiles

A profile is a named set of theme and font settings (`blit.opt.theme`,
`blit.opt.theme.dark`, `blit.opt.theme.light`, the `font.*` settings,
`blit.opt.look.ui_scale` and `blit.opt.look.colour_blind`; any other is
refused, with why) made only while its
conditions hold: the focused window is on a display whose name matches
(exactly, or a glob with `*` and `?`, case ignored), the local time is
between `from` and `to` (a window that crosses midnight, `"20:00"` to
`"07:00"`, works, and its morning counts as the day it began), and it is
one of its `days` (`"mon"`, `"tuesday"`, `"weekdays"`, `"weekends"`). A
condition left out always holds. In init.lua:

```lua
blit.profile{ name = "night", from = "20:00", to = "07:00", set = { ["theme.dark"] = "graphite" } }
blit.profile{ name = "desk", monitor = "DELL*", set = { font = { size = 16, line_height = 1.2 } } }
```

and in overrides.conf, under a heading of its own:

```
[profile laptop]
monitor = "Built-in*"
font.size = 12
```

Every profile that holds applies, in the order declared (init.lua's, then
overrides.conf's), so a later one wins where two set the same thing. Which
apply is asked again when the focused window moves to another display, a
display is plugged in or taken away, another blit window is focused, and
at the next minute one starts or ends (a timer to that minute, not a look
at every frame). "Show active profiles" (`\ fYp`) lists every profile, whether it
applies now, why not, the display's name and the time. `blit.profile.display()`
gives the display's name as blit sees it, to write a profile's `monitor` from.

### The system's settings

Before init.lua, blit runs a system-wide
`init.lua` if there is one, for an administrator or a lab's machines to
set defaults: `/etc/xdg/blit/init.lua` (each folder of
`$XDG_CONFIG_DIRS`, the first that has one), or `/Library/Application
Support/blit/init.lua` on macOS (`$BLIT_SYSTEM_INIT` names another, or
none when empty). What it sets, init.lua and the project's files can set
over.

### A project's own settings

When the working folder becomes a project's
(at start, or with a folder opened), its `.blit/init.lua`, if it has one,
runs after init.lua, with the same `blit`, and then its
`.blit/local.lua`: settings of your own for that project that are not to
be shared (where the project's `.blit/init.lua` is in git, for everyone).
When git would commit `.blit/local.lua`, blit offers to ignore it (it
writes `local.lua` into `.blit/.gitignore`); "Open the project's private
settings (.blit/local.lua)" (`\ fL`) makes it, ignored from the start.
What they set with
`blit.opt` is over init.lua's while that folder is the working folder,
and taken away when another is; what else it sets up (keys, commands,
handlers, servers) stays until init.lua runs again, which runs the
project's file again too. A folder added beside the first in a session
does not run its files: only their `blit.opt.lsp` settings are read, for
its own files' language servers
([Several folders, their own servers](code.md#several-folders-their-own-servers)).

### Trusting a folder

A folder runs none of its own files until you trust it, wherever it came
from: a clone, a ZIP or tarball unpacked, a share, or a folder on another
machine (which runs as your account there). What waits:

- its `.blit/init.lua` and `.blit/local.lua`, and the environment of
  `.blit/env`;
- the tasks and run configurations of `.blit/tasks.json` and
  `.blit/run.json` (as with VS Code's);
- the scripts and models its [wave tabs](hdl.md#scripts-models-and-timing-violations)
  run, in Python and MATLAB;
- its `.venv`'s Python (PATH's `python3` is used meanwhile, and no venv
  goes first on a terminal's PATH);
- its `.gdbinit` or `.lldbinit`, and the compilers its
  `compile_commands.json` names for clangd;
- what its own `.git/config` and hooks would run: fsmonitor, hooks, a
  pager, diff and merge drivers, filters, credential helpers, its ssh.
  git runs without them.

blit says what is held back once a run, in a message with a **Trust…**
button. The button opens a box that shows what would run, with **Trust**
and **Not now**. Letting the message go is "not now", and nothing is run.
"Trust this folder" (`\ fT`) opens the same box.

A folder trusted is remembered, with every folder in it: in blit's cache,
by the work tree's top folder (on another machine, by its `ssh://` path);
opened in a folder further in, the box shows the top folder's files too.
A project made with New project is trusted as it is made.

A trusted folder's `.blit/init.lua`, `.blit/local.lua` and `.blit/env` are
each trusted as the box showed it: one that is new or changed since (a
pull, a checkout) waits, and blit asks again. So does one no box showed
(the folder trusted to run a task). Saving one in blit is your own change
and keeps it trusted.
`blit.opt.trust.projects = false` (in your init.lua: a project's own
file cannot set it) trusts every folder, as before.

A folder of notes opened beside yours has limits of its own, whether or not
it is trusted here: whether anything may run for its notes, and whether they
may link to the others
([Several folders of notes](notes.md#several-folders-of-notes)).

### .editorconfig

A file's `.editorconfig` properties (from the
`.editorconfig` files in its folder and those above it, up to one with
`root = true`; the nearest file's last matching section wins, a section
with no `/` matching its name at any depth) are taken when it is first
shown: `indent_style` and `indent_size` (`tab`: as wide as a tab) over
`blit.opt.editor.indent_width` and the guess from its text, as if chosen from the
status bar (which still changes them); `tab_width` its tabs' width;
`end_of_line` a new, empty file's line ends (a file with lines keeps its
own); and, as it is saved, `trim_trailing_whitespace` takes the spaces and
tabs off the ends of the lines changed (since the last commit, in a
repository, or else since it was read; a new file's every line) and `insert_final_newline` puts a newline
at its end (`false` leaves a file without one as it is). With no
`.editorconfig` saying, a file is saved with a newline at its end, as
Vim's `fixendofline` has it; `blit.opt.editor.final_newline = false`
saves it as typed. `blit.opt.editor.trim_trailing = true` trims the lines
changed where no `.editorconfig` says (one that says `false` wins), and
`blit.opt.editor.trim_whole_file = true` makes either trim every line of
the file, not only those changed. Globs: `*`, `**`, `?`, `[abc]`, `[!abc]`, `{a,b}`, `{1..9}`.

```lua
blit.opt.font.family = "Victor Mono"   -- a family name, or the path of a font file
blit.opt.font.size = 14
blit.opt.font.ligatures = true
blit.opt.theme.dark = "rose-pine"       -- while the system is in dark mode
blit.opt.theme.light = "rose-pine-dawn" -- while it is in light mode
```

[init.example.lua](../init.example.lua), the template, documents every
setting: font family, style, size, line height, ligatures and OpenType
features; themes and token styles; tab width, the tab bar, line numbers
and indent lines; scrolling; window size. The same file holds mappings,
commands and anything else that needs a program; see
[Scripts and plugins](#scripts-and-plugins). `:set` changes a setting
while blit runs (`:set tab_width=2`), until it starts again. Tab completes
the setting's name there (Tab again: the next that fits, Shift+Tab the one
before; `no` before a switch's), and after `=` its value: true or false,
a theme's name, or what it is now.

**Fonts** are found by family name in the system font folders, so the name
you would type in any other editor works; close matches count ("Victor Mono"
finds "VictorMono Nerd Font Mono"). The font has to be monospace. With
none set, the Mac's is SF Mono; on Linux it is the desktop's own monospace
font (GNOME's "Monospace text" setting, or KDE's fixed-width font), else
fontconfig's `monospace`, unless that is one of the print faces a bare
system falls back to (FreeMono, Courier): then the first of JetBrains Mono,
Adwaita Mono, Cascadia, Fira Code, Source Code Pro, Hack, DejaVu Sans Mono
and Noto Sans Mono that is installed. `blit --info` says which, and why.

Box-drawing lines, block elements and Powerline's arrows (`─ ┼ ━ ╭ ▀ █ ░`)
are drawn by blit to fill the cell whatever the font, so frames and tables
join without gaps, in the text and in terminals (htop, tmux, lazygit).
Other icons in the private use area, a prompt's (starship's, Nerd Fonts'),
come from the font, else from a Nerd Font installed anywhere in the font
folders, found by its file's name (Symbols Nerd Font Mono is the one made
for this).

**Themes** built in: `blit-dark`, `blit-light` (the defaults), `rose-pine`,
`rose-pine-moon`, `rose-pine-dawn`, `graphite` and `paper` (a warm ground and
its ink). The window's frame takes its colours from the theme too: its
accent marks what is lit, its selection what is chosen. `blit.opt.themes.NAME = { ... }` defines your own from
five colours (background, foreground, selection, cursor, scrollbar), or
changes single colours of a built-in one. "Choose a theme…" in the command
search lists every theme, each marked light or dark (by its background)
and the one in use so; each is put on as the choice comes to it, Esc
puts back the one there was, and Enter keeps it: `blit.opt.theme.dark`
(or `light`, by the system's appearance) is written into overrides.conf, as the
settings screen writes it, and wins over init.lua's line.

**Ligatures** are shaped with HarfBuzz, compiled in; a font is read for it
only when the font asks for them. `blit.opt.font.features = { "ss01", "zero" }` turns on other OpenType features.

**Syntax colours and styles** come from tree-sitter (see below). Each theme
says, per kind of token, a colour and whether it is italic, bold,
underlined or struck through (`underline`, `strikethrough`):

```lua
blit.opt.themes["rose-pine"].syntax = {          -- one theme
  comment = "#908caa italic",
  ["keyword.return"] = "bold",                   -- keeps the colour it had
}
blit.opt.syntax.styles = {                       -- every theme (a theme's own wins)
  keyword = "italic",
  variable = "regular",                          -- neither italic nor bold
}
```

A dotted name takes whatever it does not set itself from its parent
(`keyword.return` from `keyword`). `blit.opt.syntax.italic = false` or
`bold = false` switches one of them off everywhere. The Rosé Pine themes use the styles the
theme's editor ports use: italic comments, variables, parameters and properties, bold builtins.
Every built-in theme underlines a link's address (`blit.opt.markup.link.url`) and
strikes struck-out text (`markup.strikethrough`); the Markdown preview
underlines its links and strikes `~~text~~`, and a terminal draws SGR 4 and 9
(underlined, struck) as programs ask.

**Italic and bold** use the font family's own faces ("Victor Mono Italic"),
found next to the regular one. Where a family has no bold face but the font
has a weight axis, the axis is used; failing that, the regular outlines are
slanted or thickened. `blit --info` says which it was. Ligatures work in
every style.

## Scripts and plugins

blit runs Lua 5.5. At startup it runs `init.lua`
(`~/.config/blit/init.lua`; `$BLIT_INIT` names another), then every file in
`plugin/` there, then each plugin's. Modules are required from `lua/`
beside `init.lua` and from each plugin's `lua/`. Without any of these there
is no Lua in the process at all, and nothing costs anything.

```lua
-- ~/.config/blit/init.lua
blit.opt.font.size = 14                 -- every setting (init.example.lua lists them)
blit.opt.keys.leader = " "

blit.map("i", "jk", "<Esc>")            -- keys to keys
blit.map("n", "<leader>w", ":w<CR>")
blit.map("n", "<leader>t", function()   -- keys to a function
  print(blit.info().name .. ", line " .. (blit.cursor()))
end, { desc = "where am I" })

blit.command("Upper", function(a)       -- :Upper, :'<,'>Upper
  local lines = blit.lines(0, a.line1, a.line2)
  for i, l in ipairs(lines) do lines[i] = l:upper() end
  blit.set_lines(0, a.line1, a.line2, lines)
end, { range = true })

blit.on("BufWritePre", { pattern = "*.lua" }, function(e)   -- trailing spaces go on save
  local lines = blit.lines(e.buf)
  for i, l in ipairs(lines) do lines[i] = l:gsub("%s+$", "") end
  blit.set_lines(e.buf, 1, -1, lines)
end)

blit.plug("someone/a-plugin")           -- :PlugInstall fetches it
```

Saving `init.lua` (or anything in `lua/` and `plugin/` beside it) in blit
runs it all again from the start (a plugin's own files run just that
plugin again: see [Reloading a plugin](#reloading-a-plugin)), and so do `:Reload` and an `init.lua` edited elsewhere
once the window has focus again. Each time, settings start from their
defaults and what `blit.opt` sets goes on top.

**Mappings** work as Neovim's do: a run of keys in some modes (`n`, `i`,
`v` or `x`, `o`, `c`; `""` for n, v and o) stands for other keys or calls
a function. Keys are written in Vim's notation: `<leader>`, `<C-s>`,
`<M-j>` (Option), `<D-k>` (Cmd), `<S-Tab>`, `<F5>`, `<Space>`, `<CR>`,
`<Esc>`. The first keys of a mapping wait up to `blit.opt.keys.timeout_ms` for the
rest, and go through as typed if the rest does not come; while they wait,
the bottom line shows them on its right (`<Space>f`), as it does the keys
of a Vim command under way. A count typed
before a mapping is `blit.count()`. Keys a mapping types are not mapped
again unless `{ remap = true }`. With `modal = false` the `i` mappings are
the ones that apply. All the changes a function makes to a document are
one undo step. A mapping of one chord (`<D-b>`, `<F5>`, `<M-j>`) is in the
command search as "Mapping <D-b> (n): …", its description or its keys,
and keys looked up there name it first: where it takes a command's key,
the command comes after it. To find what a key does, Option+K (Alt+K) in
the command search, or `\ ?`, then the keys.

### Keys in one place (contexts)

`blit.map("n", "<C-y>", fn, { context =
"terminal" })` maps the keys only where that has the keyboard, beside (not
over) the text's mapping of the same keys. A context is `terminal` (a
terminal tab), a side panel tab by its name (`files` or `tree`, `git`,
`problems`, `debug`, `build`, `tests`, `profile`), a plugin's panel by its
id, or a kind of tab (`image`, `pdf`, `table`, `wave`, `profile`); `text`
(or none) is the text, in the modes given. A context's mapping takes a
plain letter too, before the panel or the terminal sees it, so map only
what you mean to take there. `blit.unmap` takes the same `context`, and
`blit.maps()` says each mapping's.

### Key conflicts

"Show the key conflicts" (`\ sK`) opens a tab of what
each mapping takes from another: a mapping made over one of a plugin's (or
init.lua's), one that is the start of a longer one (and so waits
`blit.opt.keys.timeout_ms` before it runs), one over a key of blit's own commands,
one over a key of Vim's own, a plugin's key in the command menu over
blit's, and two of blit's commands on one chord, and the desktop's or
IBus's chords that are a command's too (blit never sees those).

It also lists what is wrong in init.lua and the plugins, each with its file
and line: a name in `blit.keys`, `blit.menu`, `blit.run` or a mapping's
`:Name<CR>` that is no command (with the nearest that is) or that a command
had before, keys that cannot be read or can never come, one chord given to
two commands, keys mapped twice in your own files, a chord given to a command
where Vim's modes or a terminal's program have it first, and two commands
with the same title.

![the key conflicts: what each mapping in init.lua takes from another, beside the init.lua that made them](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/keys.png)

### A command's own keys

`blit.keys` gives one of blit's commands other
keys, by its name in the command search: `blit.keys["Show Build"] =
"<C-S-y>"`, a list for more than one (`{ "<C-S-y>", "<F9>" }`), or `false`
for none. `<D-...>` is Cmd on a Mac and Ctrl elsewhere, as in `blit.map`.
The keys it had are no longer the command's (one of them that only it had
then does nothing; Vim, a terminal and a mapping that want it still get
it), another command with one of the new keys loses it, and the command
search, the menus and the hints show the new keys. Reading init.lua again
starts from blit's own keys. A name that is no command, or keys that cannot
be a command's, are said in a message with their line, and the rest of the
file still runs.

**The API**, in the table `blit` (lines are numbered from 1, -1 is the
last; columns are bytes from 1; `buf` is a number, 0 or nil for the file in
front):

| | |
|---|---|
| `blit.opt.SECTION.NAME` | read and set any setting (`blit.opt.lsp.servers.x = { command = {...} }`) |
| `blit.map(mode, lhs, rhs, opts)`, `blit.unmap(mode, lhs, opts)`, `blit.maps()` | mappings; opts: `desc`, `remap`, `context` (where: `terminal`, `files`, `git`, a panel's id; see above), `buffer` (`true` or a buffer: only in it, over everyone's; they go when it shuts) |
| `blit.command(name, fn_or_line, opts)`, `blit.delcommand(name)` | `:Name`; opts: `nargs` (`0`, `1`, `?`, `+`, `*`), `bang`, `range`, `desc`, `title` (its name in the command search, which `blit.run` and the command menu find it by); fn gets `args`, `fargs`, `bang`, `line1`, `line2` |
| `blit.snippet(trigger, body, opts)` | a snippet of one's own (Tab after `trigger` puts it in); `body` is text or a function that gives it; opts: `lang` (a language or a list of them; none: every one), `desc`, `fill` (functions that work out what goes in at a stop: [Snippets that Lua fills in](#snippets-that-lua-fills-in)) |
| `blit.postfix(name, body, opts)` | a postfix template of one's own (`expr.name` becomes `body`, a snippet with `$EXPR` or `$OPERAND` in it); opts: `lang` as above, `desc`, `takes` (`"value"`, `"statement"` or `"whole"`: [Postfix templates](code.md#postfix-templates)) |
| `blit.on(events, opts, fn)` → id, `blit.off(id or group)`, `blit.group(name)`, `blit.emit(name, data)` | events; opts: `pattern`, `once`, `group`; fn gets `event`, `buf`, `file`, `match`, `data` |
| `blit.cmd(line)`, `blit.normal(keys)`, `blit.feed(keys, remap)` | a command line, Vim keys, keys as if typed |
| `blit.run(name)` | a command of the command search's, by its name (or the start of it); false if there is none |
| `blit.keys[name] = keys` | a command's keys: `"<C-S-y>"`, a list of them, or `false` for none (see above) |
| `blit.mode()`, `blit.count()` | `n`, `no`, `i`, `R`, `v`, `V`, `"\x16"`, `c` |
| `blit.buf()`, `blit.bufs()`, `blit.info(buf)` | info: `id`, `path`, `name`, `language`, `lines`, `bytes`, `modified`, `readonly` |
| `blit.lines(buf, first, last)`, `blit.set_lines(buf, first, last, lines)`, `blit.text(buf)` | `set_lines` with `last = first - 1` puts lines in before `first` |
| `blit.cursor()`, `blit.set_cursor(line, col)`, `blit.selection()`, `blit.insert(text)` | |
| `blit.open(path)`, `blit.save(buf)`, `blit.close(buf, force)` | a path, or a script's document by its address (`lua://NAME/...`) |
| `blit.workdir()`, `blit.set_workdir(dir)`, `blit.fs.list(dir)`, `blit.fs.exists(path)` | |
| `blit.fs.read(path, most)`, `blit.fs.write(path, text)`, `blit.fs.mkdir(path)` | a file's text, written, a folder made (with those above it); here or `ssh://`; nil and why when they cannot |
| `blit.fs.edit({[path] = text, ...}, what)` | several files' texts set at once, all or none (a file not there made; an open file's in its tab, in one undo step), as one change to files that "Undo the last change to files" takes back, said as `what`; true, or nil and why |
| `blit.build.add(name, spec)`, `blit.build.remove(name)`, `blit.build.systems()`, `blit.build.tasks()`, `blit.build.run(name)` | build systems for the Build tab; see [Building](build-and-test.md#building) |
| `blit.build.matcher(name, spec)` | a pattern for a tool's messages, read as problems; see [Patterns of your own](build-and-test.md#patterns-of-your-own) |
| `blit.build.compile_command(path)` | the command a C or C++ file is compiled with (a header's through its context): its words, and `dir`, `source`, `header`; nil and why for none. See [One C or C++ file](c-cpp.md#one-c-or-c-file) |
| `blit.serial.decoder(name, fn)` | a decoder of a serial port's bytes into frames, chosen with "Decode the port's frames…": `fn(bytes)` gives back its frames and the bytes it used; see [Binary frames](embedded.md#the-serial-monitor) |
| `blit.serial.decoders()` | the names of the decoders given |
| `blit.debug.view(type, fn)`, `blit.debug.views()` | a view of a debugged program's values of a type, and the types given one; see [A value in its own view](debug-and-profile.md#debugging) |
| `blit.project.add(name, spec)`, `blit.project.remove(name)` | kinds of project for the New project tab; see [New projects](build-and-test.md#new-projects) |
| `blit.tests.add(name, spec)`, `blit.tests.remove(name)`, `blit.tests.runners()` | test runners for the Tests tab; see [HDL tests and formal runs](hdl.md#hdl-tests-and-formal-runs) |
| `blit.share.start(opts)`, `blit.share.join(join)`, `blit.share.stop()`, `blit.share.follow(name)`, `blit.share.state()` | a shared session (see [Sharing a session](remote.md#sharing-a-session)): start takes `port`, `lan`, `unix` or `ssh` (a host) and gives the join string (`""` while the ssh host is still to listen; nil when it could not); state gives `role` (`host`, `guest` or `none`), `join`, `host`, `peers` and `files` (names) |
| `blit.vivado.explain(id, says, why)`, `blit.vivado.messages()` | a Vivado message explained (or one of blit's said in your words), and those explained: `{["Synth 8-327"] = {says =, why =}}`; see [FPGA build results](fpga.md#fpga-build-results) |
| `blit.defer(ms, fn)`, `blit.every(ms, fn)`, `blit.schedule(fn)`, `blit.stop(id)` | timers |
| `blit.async(fn, ...)`, `blit.async.current()`, `blit.async.sleep(ms)`, `blit.async.system(argv, opts)`, `blit.async.file(path, opts)`, `blit.async.event(names, opts)`, `blit.async.build(name, opts)`, `blit.async.all(list, opts)`, `blit.async.wait(start, opts)` | a function that waits for things in straight-line code; see [Waiting without callbacks](#waiting-without-callbacks) |
| `blit.http.get(url, opts, fn)`, `blit.http.post(url, opts, fn)`, `blit.http.request(method, url, opts, fn)` | a web request; see [Web pages](#web-pages) |
| `blit.tcp.connect(host, port, opts, fn)` | a TCP connection; see [TCP connections](#tcp-connections) |
| `blit.fs.watch(path, opts, fn)` | a file or a folder watched for changes; see [Watching files and folders](#watching-files-and-folders) |
| `blit.system(argv, opts, on_exit)`, `blit.kill(id)` | a program in the background, on this machine, or with `host` (a host as `ssh://HOST/…` names it) on that one, by blit's agent there; opts: `cwd` (a folder here, or there; one that is not there is said), `stdin`, `env`, `stdout` and `stderr` (functions: output as it comes, a line at a time from a host), `timeout`, `show` (true: what it printed is kept for `:messages`, and a failure is a toast saying so); on_exit gets `code`, `stdout`, `stderr`. Without on_exit it is waited for and that is returned. One that fails is kept for `:messages` (which plugin ran it, its code, its error output) whether `show` is set or not |
| `blit.machine(opts)` | one look at this machine, or with `host` at another (by blit's agent there): `cpu` (percent of all its cores since the look before; the first look measures a tenth of a second), `cores` (each one's), `memory` and `swap` (`total`, `used`, and memory's `cached`, in bytes), `load` (1, 5 and 15 minutes), `procs` (how many), and `by_cpu` and `by_mem` (the `most` processes using most of each, 5 unless said: `pid`, `user`, `command`, `cpu`, `rss`) |
| `blit.store.get(key, default)`, `blit.store.set(key, value)`, `blit.store.delete(key)`, `blit.store.keys()`, `blit.store.clear()`, `blit.store.usage()` | values kept between runs, each plugin's its own; see [Values and tables that are kept](#values-and-tables-that-are-kept) |
| `blit.db.exec(sql, ...)`, `blit.db.query(sql, ...)`, `blit.db.row(sql, ...)`, `blit.db.columns(sql, ...)`, `blit.db.transaction(fn, ...)` | SQLite tables of the plugin's own, kept the same way; see [Values and tables that are kept](#values-and-tables-that-are-kept) |
| `blit.buffer.new(type, of)`, `blit.buffer.read(path, type, opts)`, `blit.plot(buffer, opts)` | many numbers in little memory, and a plot that reads them where they are; see [Buffers of numbers and plots](#buffers-of-numbers-and-plots) |
| `blit.pipe(value, step, ...)`, `blit.pipe.add(pipe, step, opts)`, `blit.pipe.remove(id)`, `blit.pipe.run(pipe, value, ctx)`, `blit.pipe.list(pipe)`, `blit.pipe.offer(pipe, title, opts)` | text or data through a chain of functions and programs, what is saved and pasted too; see [Pipes](#pipes) |
| `blit.memory()` | what the scripts' Lua holds: `{used =, peak =, limit =, buffers =}` in bytes (`limit` is `blit.opt.script.memory_mb`, `buffers` what `blit.buffer`'s numbers take beside `used`); see [Limits and hardware](#limits-and-hardware) |
| `blit.hardware.armed()` | whether scripts may write to boards and instruments now, and the seconds left: `true, 540`; only you arm it; see [Limits and hardware](#limits-and-hardware) |
| `blit.hardware.board(name)`, `blit.hardware.boards()`, `blit.hardware.devices()` | in a task: a run configuration's board, to flash, reset, read and write; every one; what is plugged in; see [Hardware from Lua](hardware-tests.md) |
| `blit.hardware.serial(port, {baud})`, `blit.hardware.instrument(address)`, `blit.hardware.meter(spec)`, `blit.hardware.can(bus, {dbc, network})`, `blit.hardware.usb_power(port, on)` | in a task: a serial port, a SCPI instrument, a power meter, a CAN bus, a switched USB port |
| `blit.hardware.supply(address)`, `blit.hardware.rails()` | in a task: a power supply of any make blit has a description of, and the project's supply rails by their names; see [Supplies and rails](hardware-tests.md#supplies-and-rails) |
| `blit.hardware.test(name, {timeout, boards}, function(t) ... end)` | a hardware test, in a file named `*.hw.lua`; see [Writing a test](hardware-tests.md#writing-a-test) |
| `blit.secret.get(key)`, `blit.secret.set(key, value)`, `blit.secret.delete(key)` | a secret (a token, a password) kept by the system: the login keychain on a Mac (`security`), the Secret Service elsewhere (`secret-tool`, GNOME Keyring or KWallet), under the service `blit`, each plugin's keys its own (kept as `plugin:NAME:key`) and a project's `.blit/init.lua`'s its folder's (`project:FOLDER:key`), so none reads another's or blit's own (saved ssh passwords; keys starting `ssh `, `askpass `, `plugin:` or `project:` are refused); get gives nil when there is none; each gives nil and why when the keychain cannot be asked |
| `blit.notify(text, level)`, `print(...)`, `blit.messages()` | levels `info`, `warn`, `error`; `:messages` shows the last ones |
| `blit.ui.float(text_or_lines, opts)` → id, `blit.ui.set(id, text)`, `blit.ui.close(id)` | a box; opts: `title`, `at` (`cursor`, `center`, `editor` with `row`/`col`, `top-right`, `bottom-right`), `width`, `height`, `close` (`esc`, `move`, `never`), `timeout`, `ink` |
| `blit.ui.select(items, opts, fn)`, `blit.ui.input(opts, fn)` | the finder box as a picker (fuzzy, as Cmd+P) or a line to type; opts: `prompt`, `format`, `default`, and `preview` for the picker ([A picker with a preview](#a-picker-with-a-preview)) |
| `blit.ui.status(text)` | text on the right of the status bar (of Vim's bottom line, with the bar off) |
| `blit.ns(name)`, `blit.mark(buf, ns, line, col1, col2, opts)`, `blit.clear_marks(buf, ns)` | marks over the text; opts: `kind` (`match`, `select`, `error`, `warning`, `info`, `hint`), `note` (text after the end of the line; after a line longer than the split is wide, moved back to a cell after its text and cut at the edge, never drawn over it), `note_ink`, `inline` (text drawn before the character at `col1`, which it moves aside; the file does not change) and `inline_ink`, (a character in the gutter beside the line; a click on it is `SignClick`) and `sign_ink` |
| `blit.marks.add(id, fn_or_spec)`, `blit.marks.remove(id)`, `blit.marks.refresh(id, buf)` | marks worked out for the lines on screen; see [Marks for the lines on screen](#marks-for-the-lines-on-screen) |
| `blit.doc.provide(name, spec)`, `blit.doc.unprovide(name)`, `blit.doc.refresh(buf)`, `blit.doc.address(buf)` | documents opened by an address, `lua://NAME/...`; see [Documents a script provides](#documents-a-script-provides) |
| `blit.panel.add(id, spec)` and the rest of `blit.panel` | a view of a plugin's own: a tab of the side panel or a tool window of the right strip; see [Panels, buttons and the menu](#panels-buttons-and-the-menu) |
| `blit.toolbar.add(id, spec)`, `blit.toolbar.set(id, fields)`, `blit.toolbar.remove(id)` | a button on the toolbar (the toolbar frame's); spec: `icon`, `text`, `tip`, `ink`, `run`, `lit`, `enabled` |
| `blit.status.add(id, text_or_spec)`, `blit.status.set(id, text_or_fields)`, `blit.status.remove(id)` | an item of the status bar; spec: `text`, `ink`, `side` (`right`, the default, or `left`), `priority` (0 to 9: on the right, the lowest goes first when there is no room), `run` (a click) |
| `blit.menu.add(keys, label, fn_or_title)`, `blit.menu.group(keys, label)`, `blit.menu.remove(keys)` | a key of the command menu (\\ in Normal mode), after the menu's key; also `blit.menu.add(keys, { label =, run = fn or command = title or vim = keys })` |
| `blit.menu.context(where, id, spec)`, `blit.menu.context_remove(where, id)` | an item of a right-click menu (`editor` or `tree`); see [Menus, the gutter and the tree](#menus-the-gutter-and-the-tree) |
| `blit.doc.new(opts)` → buf, `blit.doc.show(buf, opts)`, `blit.doc.is_open(buf)` | a document of the plugin's: in a tab, a split, or the dock along the bottom; see [Documents, completion and hover](#documents-completion-and-hover) |
| `blit.complete.add(id, fn_or_spec)`, `blit.complete.remove(id)` | words to complete with, beside the server's (or the file's words) |
| `blit.hover.add(id, fn_or_spec)`, `blit.hover.remove(id)` | lines for the hover box (Cmd+I, `K`, the mouse resting on a word) |
| `blit.tree.decorate(path, spec)`, `blit.tree.clear()`, `blit.tree.root()`, `blit.tree.selected()`, `blit.tree.refresh()` | words beside a file in the tree; spec: `text`, `ink`, `name_ink`; nil takes it away |
| `blit.perspective.save(name)`, `blit.perspective.switch(name)`, `blit.perspective.list()`, `blit.perspective.delete(name)`, `blit.perspective.current()` | the workspace's perspectives, layouts by name (see [Workspaces and perspectives](editing.md#workspaces-and-perspectives)); true if done; current gives the one last put in place or kept, or nil. `blit.layout.save`, `restore`, `names` and `delete` are the same, by their names of before |
| `blit.workspace.current()`, `blit.workspace.list()`, `blit.workspace.save(name)`, `blit.workspace.open(name)`, `blit.workspace.delete(name)`, `blit.workspace.set(key, value)` | workspaces: current gives `name` (nil for the root folder's own), `shown`, `root`, `folders`, `perspective` and `settings`; set makes one of the workspace's own settings (nil takes it away), over overrides.conf's |
| `blit.profile{ name =, monitor =, from =, to =, days =, set = {...} }` (`blit.profile.add`), `blit.profile.active()`, `blit.profile.list()`, `blit.profile.display()` | theme and font profiles (see [Theme and font profiles](#theme-and-font-profiles)): active gives the names of those that apply now, list every one with `name`, `monitor`, `from`, `to`, `where` and `active`, display the name of the display the focused window is on |
| `blit.pane.zoom(n)` → n, `blit.pane.get()` | the split with the keyboard's own text size, n points more than the window's (fewer below 0; 0: the window's size; no n: as it is); get gives `zoom`, `size` (points), `cell` (`w`, `h`, in pixels), `maximized` and `locked` (false, or `width` and `height` in cells, false where that one is not); see [Splits](editing.md#splits) |
| `blit.pane.maximize(on)` → maximized, `blit.pane.lock(what)` → locked | the split with the keyboard over the whole split area (true), or every split again (false; nothing: the other one); its `"width"`, `"height"` or `"both"` kept at the size it has, false to let go (nothing: as the command does) |
| `blit.layout.get()`, `blit.layout.set(spec)`, `blit.layout.equalize()` | what is on show: `panel` (`open`, `tab`, `width`), `right`, `dock`, `splits`; set takes `panel` (true, false or a tab: `files`, `git`, a plugin's panel), `width`, `right` (`outline`, `history`, `messages`, a plugin's panel, or false), `dock` |
| `blit.layout.undo()`, `blit.layout.redo()` | the last change to the arrangement of the splits taken back, or made again (see [Layout undo](editing.md#layout-undo)); true if there was one |
| `blit.quickfix.get()`, `blit.quickfix.set(items, title)`, `blit.quickfix.go(n)` | the quickfix list (`]q`, `:cnext`): get gives `title`, `index` (the entry gone to last, from 1; 0 none) and `items`, each `{path, line, col, text}` (from 1); set makes the list from such items (a linter's output, a script's search); go goes to entry n |
| `blit.git.status()`, `blit.git.branches()`, `blit.git.on(fn)` | what the Git tab knows (nil outside a repository): status gives `root`, `branch`, `head`, `upstream`, `ahead`, `behind`, `origin`, `merging`, `rebasing` and `files`, each `{path, index, work, staged, conflict}` (`index` and `work` are git's letters: `M`, `A`, `D`, `?`, `.`); branches gives `{name, current, remote}`; on calls fn whenever the status is read again |
| `blit.lsp.request(buf, method, params, fn)`, `blit.lsp.uri(buf)` | a request of the buffer's language server (0: the one in front): `params` a table (for a `textDocument/` method its `textDocument` is put in), `fn(result, err)` called with the answer as Lua tables (`err`: why it failed); false when no server runs for it. uri gives the buffer's URI as the server knows it |
| `blit.diagnostics.get(buf)`, `blit.diagnostics.set(ns, items, title)`, `blit.diagnostics.clear(ns)` | the language servers' problems in a buffer (`line`, `col`, `end_line`, `end_col` from 1, `severity` 1 to 4, `message`, `source`, `code`); set puts a linter's in the Problems tab, as a build's are (F8 goes to them), each `{path or buf, line, col, severity (1 error, 2 warning), message, code}`, in place of what that namespace (`blit.ns`) set before; an empty list or clear takes them away, and they go with the plugin |
| `blit.version`, `blit.has(feature)` | blit's version (`"1.4.0"`), and whether this blit has a table, a function or an event: `blit.has("lsp.request")`, `blit.has("GitStatus")`, `blit.has("version>=1.4")`, for a plugin that must work with an older one |
| `blit.theme.name()`, `blit.theme.dark()`, `blit.theme.colors(name)`, `blit.theme.list()` | the theme in use, whether the system is dark, a theme's colours as `#rrggbb` (`background`, `foreground`, `accent`, `muted`, `error`, …, and `syntax` by capture) |
| `blit.theme.add(name, colours)`, `blit.theme.use(name, mode)` | a theme of one's own (the fields of `[themes.NAME]`; what it leaves out is blit-dark's), and the theme used (`mode` `dark` or `light`; none: both) |
| `blit.plugin.name()`, `blit.plugin.dir(name)`, `blit.plugin.list()` | the plugin calling (nil from init.lua), a plugin's folder, every plugin (`name`, `dir`, `loaded`, `by_path`) |
| `blit.plugin.reload(name)`, `blit.plugin.unload(name)`, `blit.plugin.load(name_or_folder)` | a plugin run again or taken out (no name: the one calling), or one loaded; see [Reloading a plugin](#reloading-a-plugin) |
| `blit.plugin.state(defaults)`, `blit.plugin.on_unload(fn)` | the calling plugin's table that is kept when it is run again; a function called before it is taken out |
| `blit.plug(spec)`, `blit.reload()`, `blit.inspect(v)`, `blit.split(s, sep)`, `blit.trim(s)`, `blit.g` | |
| `blit.calc(expr)` → number or nil, why; `blit.clipboard_history()` → texts | the calculator's answer (see [Numbers and the calculator](files.md#numbers-and-the-calculator)); what was copied and yanked, newest first |

**Events**, by Neovim's names: `BufReadPost`, `BufNewFile`, `BufEnter`,
`BufLeave`, `BufWritePre`, `BufWritePost`, `BufDelete`, `FileType`,
`ModeChanged` (`match` is `"n:i"`), `InsertEnter`, `InsertLeave`,
`TextChanged`, `TextChangedI`, `CursorMoved`, `CursorMovedI`, `VimEnter`,
`VimLeavePre`, `FocusGained`, `FocusLost`, `DirChanged`, `User` (from
`blit.emit`, and blit's own `ShareJoined`, `ShareLeft` and `ShareEnded`
from a shared session, `data.name` being who joined or left, or why it
ended; see [Sharing a session](remote.md#sharing-a-session)), and blit's own `BuildStart` and `BuildDone` (a task of the
Build tab's; see [The folder's own tasks](build-and-test.md#the-folders-own-tasks)),
`ColorScheme` (the theme in use changed; `match` is its name),
`PanelShow` and `PanelHide` (a plugin's panel; `match` is its id),
`PluginLoad` and `PluginUnload` (`match` is the plugin's name), and
`SignClick` (a click on a mark's sign; `match` is its namespace's name,
`data` is `{ line =, ns = }`), and `GitStatus` (git's status read again:
`match` is the branch, `file` the top of the repository; `blit.git.on(fn)`
is the same). A
pattern is a glob on the file's name (`*.lua`), on its path if it has a
slash, on the language for `FileType`, on the name for `User` and on the
task's name for `BuildStart` and `BuildDone`, and on the name for the
rest of blit's own. `BufWritePre` runs before the file is written, so what it changes
is saved; the others run just after the input that caused them.

#### Commands on the `:` line

`:lua CODE`, `:lua =EXPR` and `:=EXPR`
(prints it), `:'<,'>lua` (runs those lines), `:luafile FILE`, `:source
FILE`, `:messages` (the scripts' messages, the editor's notices and Vim's
errors, E492 and the like); `:set name=value` (`:set tab_width=2`, `:set
noligatures`, `:set font.size?`, and Vim's `ts`, `sw`, `nu`); `:map`,
`:nmap`, `:inoremap`, `:nunmap` and the rest; `:command Name line`.

**Plugins** are folders in `~/.local/share/blit/plugins/` (beside the
grammars), each with `plugin/*.lua` to run and `lua/` to require from.
`blit.plug("owner/name")` (GitHub), `blit.plug("https://…")` or
`blit.plug({ "owner/name", rev = "v1.2" })` names one; `:PlugInstall`
clones the ones that are not there with git (in the background) and runs
them, `:PlugUpdate` pulls them all, `:PlugList` shows them. Each one's
commit is kept in `plugins.lock` beside init.lua (JSON, a line each: keep
it in git with init.lua): `:PlugInstall` writes it, and on another machine
fetches each plugin at the commit it has (a `rev` given wins), not
whatever its branch has by then; `:PlugUpdate` locks the commits it comes
to and says what changed (`a-plugin: 1c2d3e4 to 5f6a7b8`); `:PlugRestore`
puts every plugin back at the commit locked (after an update that broke
something, or a lock file changed in git). `:PlugLoad
NAME` loads one from that folder, and `:PlugLoad ~/Dev/my-plugin` one from
anywhere (a plugin being written, kept in its own repository). Plugins are
trusted as init.lua is: they can do anything Lua and blit can.

### Waiting without callbacks

`blit.async(fn, ...)` runs `fn` as a task: a function that can wait. While
it waits, blit and the other tasks carry on, and what it waited for comes
back as a plain value on the same line:

```lua
blit.async(function()
  local page = blit.http.get("https://example.com/firmware.json")
  if not page or not page.ok then return blit.notify("no firmware list", "warn") end
  blit.fs.write("firmware.json", page.body)
  blit.async.file("sdk/ready")               -- until that file is there
  local built = blit.async.build("Build")    -- a task of the Build tab, until it ends
  blit.notify(built and built.ok and "built" or "the build failed")
end)
```

| In a task | Waits for |
|---|---|
| `blit.async.sleep(ms)` | the time to pass |
| `blit.async.system(argv, opts)` | a program: what `blit.system` gives (`code`, `stdout`, `stderr`), with its options; called off, the program is stopped |
| `blit.async.file(path, opts)` | a file to be there and to have stopped changing for `settle` ms (100): gives its path. With `change = true`, a change to it from now on. It may be in a folder that is not there yet, or on another machine (`ssh://`) |
| `blit.async.event(names, opts)` | one of blit's events (a name or a list, `pattern` as in `blit.on`): gives what a handler is given |
| `blit.async.build(name, opts)` | a task of the Build tab, started: gives what `BuildDone` has in `data` (`status`, `errors`, …) with `ok` (it ended well), or nil and why when it did not start; called off, the build is stopped |
| `blit.async.all(list, opts)` | several at once, functions (each run as a task) and tasks: a list of what each gave, in the list's order. One that fails ends the functions' others |
| `blit.async.wait(start, opts)` | anything that takes a function to call: `start(done)` sets it going, `done(...)` ends the wait and its values are given back. A function that `start` returns calls it off |
| `blit.http.get(…)`, `blit.tcp.connect(…)`, `conn:read()`, `watch:next()` | the network and changes of files, below |

Each takes `timeout` (milliseconds) in its options, and gives nil and
`"timed out"` when that has passed first. (`blit.async.system`'s is the
program's too: it is stopped.) Outside a task they are errors that say so.
A task cannot wait inside a function that Lua's own library calls (a
sort's comparison, a `gsub`'s function).

`blit.async` gives back the task:

- `task:wait(opts)`, in another task, waits for it to end and gives what it
  gave. Its error, if it failed, is raised there; nil and `"cancelled"` if
  it was cancelled.
- `task:cancel()` ends it where it waits, and what it waited for is called
  off: a program or a build is stopped, a request dropped. Its `<close>`
  variables are closed.
- `task:state()` is `"running"`, `"done"`, `"failed"` or `"cancelled"`, and
  `blit.async.current()` is the task running now.

An error in a task that no other waits for is shown as any script's error
is, with its line. Each stretch between two waits has the time any call has
(`blit.opt.script.timeout_ms`); the waits do not count. A task belongs to the
plugin that started it and is cancelled when the plugin is unloaded or
reloaded.

### Web pages

`blit.http.get(url, opts)`, `blit.http.post(url, opts)` and
`blit.http.request(method, url, opts)` ask a web server, through `curl`.
In a task they wait for the answer; with a function as the last argument
they call it instead, anywhere, and give a number that `blit.kill` stops.

```lua
local r, why = blit.http.post("https://example.com/api/runs", {
  json = { board = "nucleo", passed = 41 },
  headers = { Authorization = "Bearer " .. blit.secret.get("api") },
})
if r then print(r.status, r:json().id) else print(why) end
```

The answer has `status`, `ok` (a status of 200 to 299), `headers` (names in
lower case), `body`, `url` (where it came from in the end) and `r:json()`
(the body read as JSON; nil and why when it is not). When there is no
answer it is nil and why: no such host, nobody listening, too slow, too
large, or `curl` not installed. A 404 is an answer.

Options: `headers`; `body`, or `json` (a value sent as JSON); `timeout` in
milliseconds (30000); `follow` (false: a redirect is given as it is);
`max_bytes`, the largest body taken (32 MB unless said, 48 MB at most). Only `http://`
and `https://` addresses are asked. What is sent is never on a command
line, where other users could read it.

### TCP connections

`blit.tcp.connect(host, port, opts)` gives a connection, or nil and why
(`timeout`: 10000 ms unless said). It waits in a task; with a function last,
that is called with the connection instead.

```lua
blit.async(function()
  local c <close> = assert(blit.tcp.connect("127.0.0.1", 7777))
  c:write("status\n")
  print(c:read("line"))
end)
```

- `c:read()` gives what has come (at least a byte), `c:read(n)` that many
  bytes, `c:read("line")` a line without its end, `c:read("all")` everything
  until the other end closes. nil and why when it has closed; with
  `{ timeout = ms }` as the last argument, nil and `"timed out"`.
- `c:write(bytes)` sends, and in a task waits until it has all gone.
- `c:close()` closes it, and so does a `<close>` variable's end.

Ports of debug probes and instruments are for hardware armed for scripts
(see [Limits and hardware](#limits-and-hardware)). Requests and connections are in the network log
(see [The network](remote.md#the-network)).

### Watching files and folders

`blit.fs.watch(path, opts, fn)` calls `fn` with what has changed in a folder
(or in one file), here or on another machine (`ssh://`): a list of
`{ path =, type = "created" | "changed" | "deleted" }`, with `dir = true` for
a folder. `recursive = true` watches the folders below it too, and `settle`
is how long (ms) it must have been quiet before it tells. Without `fn`, a
task asks for the changes when it wants them:

```lua
blit.async(function()
  local w <close> = blit.fs.watch("logs", { recursive = true })
  while true do
    for _, c in ipairs(w:next()) do print(c.type, c.path) end
  end
end)
```

`w:next({ timeout = ms })` gives the changes since the last time, waiting
for some if there are none; `w:stop()` ends it. A plugin's watches and
connections end with it, and scripts may have 256 of them at once.

### Values and tables that are kept

`blit.store` keeps values between runs of blit, by name:

```lua
blit.store.set("seen", { count = 3, last = os.time() })
local seen = blit.store.get("seen", { count = 0 })   -- the default when there is none
```

A value is a number, text (any bytes), a boolean, a buffer of numbers, or a
table of those (its keys may be of any kind); it comes back as it was, a
copy each time. A function, or a table that holds itself, is refused.
Setting nil takes the value away, as `blit.store.delete(key)` does (true if
there was one); `blit.store.keys()` lists them.

`blit.db` is a SQLite database of the plugin's own, for what is better as
tables:

```lua
blit.db.exec("CREATE TABLE IF NOT EXISTS runs(at INTEGER, name TEXT, ms REAL)")
blit.db.exec("INSERT INTO runs VALUES (?, ?, ?)", os.time(), "tests", 41.5)
for _, r in ipairs(blit.db.query("SELECT name, avg(ms) AS mean FROM runs GROUP BY name")) do
  print(r.name, r.mean)
end
blit.plot(blit.db.columns("SELECT ms FROM runs ORDER BY at").ms)
```

| | gives |
|-|-|
| `blit.db.exec(sql, ...)` | the number of rows changed, and the id of the last one put in |
| `blit.db.query(sql, ...)` | every row, each a table by the columns' names (a null is no field) |
| `blit.db.row(sql, ...)` | the first row alone, or nil |
| `blit.db.columns(sql, ...)` | each column as a buffer of `f64`, by name: for many rows of numbers (a null is not a number) |
| `blit.db.transaction(fn, ...)` | what `fn(...)` gives, with all it wrote kept, or none of it if it fails (the error goes on). One may be inside another. A task cannot wait inside one |

The values after the SQL fill its `?`s in turn, or, given as one table,
its `:names`: `blit.db.row("SELECT * FROM runs WHERE name = :name", { name =
"tests" })`. Write values that way, never into the SQL's own text. A failure is
an error, with SQLite's words. The SQL reaches this database alone: `ATTACH`
is refused, and so are `BEGIN` and `COMMIT` (use `blit.db.transaction`),
temporary tables and the PRAGMAs that change settings. It is stopped when
the script's time is up (`blit.opt.script.timeout_ms`).

Each plugin's values and tables are its own: a file of the plugin's in
`lua/plugins/` in blit's state folder. init.lua has its own too, and so has
each project's `.blit/init.lua` (with what blit keeps for that project).
Reloading or removing a plugin leaves them; `blit.store.clear()` lets go of
all of it, the tables too. The values and the tables of one plugin together
may take `blit.opt.script.storage_mb` (64 MB): a write past that fails with
"the plugin demo's storage is full" and changes nothing, and
`blit.store.usage()` gives `{ used =, limit = }` in bytes. With no window
(`blit --lua`, `--lua-test`) they are in memory, gone at the end. Secrets go
in `blit.secret`, not here.

### Buffers of numbers and plots

A buffer holds numbers of one type one after another, as a file or a device
has them: a million `i16` take 2 MB, and blit reads them where they are.

```lua
local v = blit.buffer.read("capture.i16", "i16")      -- or blit.buffer.new("i16", bytes)
local volts = v:copy("f64"):scale(3.3 / 32768)
blit.plot({ { "volts", volts }, x = { start = 0, step = 1e-6, name = "s" }, title = "capture" })
```

The types are `f64`, `f32`, `i8`, `i16`, `i32`, `i64`, `u8`, `u16`, `u32`
and `u64`, in this machine's byte order. `blit.buffer.new(type, of)` makes
one of a number of zeros, a list, text (the bytes) or another buffer.
`blit.buffer.read(path, type, { offset = bytes, count = numbers })` reads a
file, another machine's too, and gives nil and why when it cannot.

| | |
|-|-|
| `b[i]`, `b[i] = x`, `#b` | one number, from 1 (nil past the end), and how many. A number that does not fit the type is an error, never cut |
| `b:push(...)` | numbers, lists or buffers put at the end |
| `b:slice(from, to)` | those places of `b`, not a copy: what is written to one is in the other. Places are as `string.sub`'s, -1 the last |
| `b:copy(type)` | one of its own, in another type if one is given |
| `b:fill(x, from, to)`, `b:scale(by, add)` | every number set, or multiplied by `by` with `add` added |
| `b:stats()` | `count`, `min`, `max`, `mean`, `sd`, `sum`, what is not a number left out |
| `b:bytes()`, `b:table(from, to)`, `b:type()` | as text, as a list, its type's name |

`blit.plot(buffer, opts)` plots one in a tab, and
`blit.plot({ { "name", buffer }, ..., x = ... })` several (32 at most). `x`
is a buffer, or `{ start =, step = }` for even places; without it they are
the rows' places. `title` names the tab, and `markers = true` draws points
and no line. It gives the tab's number: given back as `doc`, the plot is
drawn there again, for data that is still coming. The tab is a
[table](files.md) with its plot open, so its keys work on it. A panel's
row can have a plot too ([Plots in a panel](#plots-in-a-panel)). The
plot reads the buffers' own memory; writing to a buffer that is plotted
makes the script a copy first, so the plot stays as it was.

Buffers count toward `blit.opt.script.memory_mb` beside Lua's own memory.

### Pipes

A pipe is a name with steps, and text or data goes through them in order.
A step is a function, given the value and `ctx`, which gives back the new
value (nothing: unchanged), or a program and its arguments, which reads the
value and prints the new one:

```lua
blit.pipe.add("save", function(text, ctx)
  if ctx.filetype == "Python" then return (text:gsub("[ \t]+\n", "\n")) end
end)
blit.pipe.add("tidy", { "sort", "-u" })
blit.pipe.add("tidy", function(text) return text:upper() end, { order = 10 })
blit.pipe.offer("tidy", "Sorted, in capitals")
```

Two pipes are blit's own. **`save`** is given a file's text just before it
is written, and what comes out is what is saved (a step to undo).
**`paste`** is given text about to be pasted. For both, `ctx` has `buf`,
`file` and `filetype`, and if a step fails the text is left as it was, blit
says why, and the save or the paste goes on; a step that fails three times
in a row is taken out.

Any other name is a pipe of the scripts' own. `blit.pipe.run(pipe, value,
ctx)` runs one, and `blit.pipe(value, step, ...)` runs steps given there and
then (a pipe's name can be one). `blit.pipe.offer(pipe, title, { to = ... })`
adds it to [Pipe the selection to…](editing.md#piping-the-selection-to-another-tool),
where what comes out is put in place of the selection (`"replace"`), in a
tab (`"tab"`) or plotted (`"plot"`: a buffer, or numbers in text); a title
of false takes it out.

Steps run by `order` (0; the lowest first), then as they were added.
`ctx.stop = true` makes a step the last. `ctx` is one table for the whole
run, so steps can leave things in it for later ones. A buffer goes to a
program as its bytes. A program that ends with an error, or is not there, is
an error that names it. In a [task](#waiting-without-callbacks) a program is
waited for without holding blit up. `blit.pipe.add` gives a number for
`blit.pipe.remove`; `opts.name` is what `blit.pipe.list()` calls the step.
A plugin's steps and offers go with it.

### Reloading a plugin

Everything a plugin makes is its own: mappings, commands, snippets,
handlers of events, timers, programs it started, its tasks (with the
builds, requests and files they wait for), connections, watches, its steps in pipes, boxes, its picker, marks
of its namespaces, settings it set, build systems, test runners and kinds
of project, its panels, buttons, status items and menu keys, its items of
the right-click menus, completion and hover sources, the tree's words it
put beside files, and its documents (they are shut). Running
it again takes all of that out first, so a plugin is reloaded while blit
runs, with nothing left over from the run before:

- saving one of a plugin's `.lua` files in blit runs that plugin again
  (and only it; init.lua's own files still run everything again);
- a plugin whose files changed elsewhere runs again when blit's window has
  focus again;
- `:PlugReload NAME` and `:PlugUnload NAME` do it by hand (with no name,
  they offer the plugins to choose from), and so do
  `blit.plugin.reload(name)` and `blit.plugin.unload(name)`.

Before it is taken out, `PluginUnload` fires and the plugin's own
`blit.plugin.on_unload` functions are called; its modules are forgotten
(`package.loaded`), so `require` runs their new text. A panel of its that
was on show is shown again, at the row that was chosen, if the new run
makes it again. What should outlive a reload (a cache, a count, where a
connection got to) goes in `blit.plugin.state()`:

```lua
local st = blit.plugin.state({ seen = {} })  -- the same table on every run
st.seen[#st.seen + 1] = os.time()
```

What should outlive blit itself goes in
[`blit.store`](#values-and-tables-that-are-kept).

A reload asked for from inside the plugin's own Lua waits until that Lua
has finished.

### Debugging scripts

**Debug init.lua and the plugins** (`\ d , s`) debugs blit's own Lua in the
window you work in, with no debugger to install; **F5** with init.lua, one
of its modules or a plugin's file in front does the same. Set a breakpoint
(F9) in one, and the next time that line runs it stops there: the Debug tab
shows the variables, the call stack and the tasks, and F10, F7 and
Shift+F11 step. The keys and the tab are [the debugger's](debug-and-profile.md#breakpoints-f5-and-stepping).

- **The window goes on while a script is stopped.** You type, save and open
  files as before. The script's time limit (`blit.opt.script.timeout_ms`,
  `input_timeout_ms`) stands still until you let it go on. The other
  scripts wait: timers, answers from programs and events come once it goes
  on, a save is not changed by `BufWritePre`, and a command or a mapping of
  a script's says that it did not run and where the scripts are stopped.
- **Breakpoints** take a condition, a hit count and a log message, written
  in Lua (`n > 10`, `saved {e.file}`). They may use the function's own
  variables. One on a line with no code moves to the next line that has.
- **Variables** are the function's locals and what it uses from outside
  (upvalues), and the globals below them. F2 sets one. The debug console
  and the watches take any Lua: an expression, or statements.
- **An error stops too**, where it is raised, before the call is given up,
  with its message (*Errors that stop a script* under Exceptions in the
  Debug tab turns that off). An error the script itself catches with
  `pcall` does not.
- **Restart** (Cmd+Shift+F5) runs init.lua and the plugins from the start,
  so a breakpoint in what runs only once stops as well. **Pause** (F6)
  stops at the next line any script runs. **Stop** (Shift+F5) lets the
  scripts go on without the debugger.

A view of another program's value (`blit.debug.view`) cannot wait, because
the debugger is in the middle of showing it: a breakpoint in one does not
stop, and the debug console says so. While nothing is debugged the scripts run at their full speed.

### The scripts' events

**Show the scripts' events as they happen** (`\ d , e`) opens a tab that
lists each event the scripts are told of (`BufWritePost`, `CursorMoved`),
newest last: when it was, the file or name it was for, and each function
that ran for it, with its plugin, its line and the time it took. What is
called for something else (a mapping, a command, a timer, a program's end)
has a row too, and an event that nothing handles is listed as such, so you
can see that a handler was never called. The same event again and again is
one row, counted. In the tab:

| | |
|---|---|
| Go to the function | Enter |
| Only the events that ran something, or all | h |
| Pause, or go on | p |
| Clear | c |

It is recorded for as long as the tab is open. The time a script was
stopped by the debugger is left out of its time.

### Testing a plugin

A plugin's Lua can be tested with no window: `blit --lua-test` runs every
`*_test.lua` under `tests/lua` (or the folders named) with init.lua's
`blit` table, and `blit --lua script.lua` runs a script the same way. See
[No window: scripts and tests](commands.md#no-window-scripts-and-tests).
There a test also has `ui`, which uses the plugin's picker, panel and
snippets as a person would.

[examples/plugins/modules](../examples/plugins/modules) is a whole plugin
to copy from: a picker of a folder's Verilog and VHDL modules with their
source beside it, a panel that plots how many ports each has, a snippet
that copies a module's ports, and the tests of all three:

```bash
blit --clean --lua-test examples/plugins/modules
```

### A picker with a preview

`preview` in `blit.ui.select`'s options is a function that is given the
item chosen and its number, and gives what to show of it. It is shown
where Cmd+P shows a file: beside the list where there is room, under it
where there is not, and nowhere with `blit.opt.search.preview = false`.

```lua
blit.ui.select(modules, {
  prompt = "Module",
  format = function(m) return m.name end,
  preview = function(m) return { file = m.path, line = m.line } end,
}, function(m) if m then blit.open(m.path) end end)
```

It gives one of these:

| | |
|---|---|
| text, or a list of lines | shown as it is |
| `{ text = …, filetype = "cpp" }` (or `lines = {…}`) | in that language's colours, where its grammar is installed; `line = N` marks a line and brings it into view |
| `{ file = path, line = N }` | the file, read in the background, with line N marked |
| nil | nothing, or what `done` is given later |

`preview(item, i, done)`: a preview that has to be waited for (a program's
output, a page) gives nothing at once and calls `done(what)` when it has
it. It is dropped if another row has been chosen since. The function is
called once for each row the arrows stop at, on the thread that draws, so
it has the time a key's handler has (`blit.opt.script.input_timeout_ms`).
One that fails says so once and is not called again for that picker.

### Snippets that Lua fills in

`fill` in `blit.snippet`'s options has a function for each stop whose text
is worked out rather than typed. It is called when Tab arrives at the
stop, so it knows what was typed in the stops before it:

```lua
blit.snippet("inst", "${1:module} u_$1 (\n\t${2:.port(signal)}\n);", {
  lang = { "verilog", "systemverilog" },
  fill = {
    [2] = function(c)
      local ports = ports_of(c.stops[1])          -- your own: { "clk", "rst", ... }, or nil
      if not ports then return nil end            -- the placeholder stays
      local out = {}
      for i, p in ipairs(ports) do out[i] = (".%s(${%d:%s})"):format(p, i, p) end
      return table.concat(out, ",\n")
    end,
  },
})
```

What it gives is a snippet itself, with stops of its own: Tab goes through
them and then on to the outer one's next. Text that may have a `$`, a `}`
or a `\` in it goes through `c.plain(text)`. An empty text is put in and
passed over, and nil leaves the placeholder. Shift+Tab goes back; when Tab
comes to the stop again and its function gives the same as before, what was
typed in it since is kept. Stop 0 is where the snippet ends.

The body can be a function too, called when the snippet goes in: it gives
the body, or nil to put nothing in. Both are given a table:

| | |
|---|---|
| `c.buf`, `c.file`, `c.filetype` | the file it goes into |
| `c.line`, `c.col` | where |
| `c.selection`, `c.trigger` | the text that was selected, and the word that put it in |
| `c.stop`, `c.text`, `c.stops` | for a stop: its number, its placeholder, and the text of each stop now, by number |
| `c.plain(text)` | the text as a snippet with no stops in it |

A function that fails says why and its placeholder stays. These snippets
are in the completion list and in "Insert a snippet…" as any others are.

### Panels, buttons and the menu

A plugin's view is a panel: a tab of the side panel (`side = "left"`, the
default) or a tool window of the right strip (`side = "right"`), each with
a button on the toolbar frame's strips. What it shows is rows. The panel's
`render` function gives them when the panel is shown and when
`blit.panel.refresh(id)` asks; `blit.panel.set(id, { rows = … })` gives
them at any time.

```lua
local servers = {}

blit.panel.add("servers", {
  title = "Servers", icon = "server", subtitle = "3 running",
  render = function()
    local rows = { { text = "Running", heading = true } }
    for _, s in ipairs(servers) do
      rows[#rows + 1] = { text = s.name, detail = s.region, icon = "server", icon_ink = "added", id = s.id }
    end
    return rows
  end,
  open = function(row) blit.notify("open " .. row.id) end,        -- Enter, a double click
  select = function(row, i) end,                                 -- the arrows moved to it
  menu = function(row)                                           -- m, a right click
    return { { "Reboot", function(r) reboot(r.id) end }, { label = "Destroy", run = function(r) destroy(r.id) end } }
  end,
  keys = { { "r", function(row) reboot(row.id) end, "reboot" },  -- the third: in the hint line
           { "<C-r>", function() blit.panel.refresh("servers") end } },
  actions = { { icon = "refresh", tip = "Refresh", run = function() blit.panel.refresh("servers") end } },
  empty = "No servers",
})

blit.toolbar.add("servers", { icon = "server", tip = "Servers", run = function() blit.panel.toggle("servers") end })
blit.status.add("servers", { text = "3 up", ink = "added", run = function() blit.panel.show("servers", { focus = true }) end })
blit.menu.group("S", "servers")
blit.menu.add("Ss", "show servers", function() blit.panel.show("servers", { focus = true }) end)
```

A row is text, or a table: `text`, `detail` (after it, quieter), `icon`
(below), `ink` and `detail_ink` and `icon_ink`, `indent` (levels),
`heading` (a row the arrows pass over: bold and muted unless `ink` says otherwise), `spans` (text in pieces of
their own ink: `{ {"main", "strong"}, {" 3 files", "muted"} }`), and any
fields of one's own; the functions are given the row as it was given and
its number. A row with `plot` has a plot under its text, or is only the
plot if it has none (see [Plots in a panel](#plots-in-a-panel)). The panel's options: `title`, `icon`, `side`, `order` (among
the plugins' panels on that side), `subtitle` (the line over the rows),
`empty`, `badge` and `badge_ink` (on its button), `render`, `rows`, `open`,
`select`, `menu`, `keys` (a list as above, or `{ x = fn }`), `actions`
(buttons in its header), `hints` (`{ {"Enter", "open"}, … }`; none: the
keys' third fields), `on_show` and `on_hide`. `blit.panel.add` again with
the same id makes it again (the row chosen stays); `blit.panel.set(id,
fields)` changes what it is given; `blit.panel.show(id, { focus = true })`,
`hide`, `toggle` and `visible` show it; `select(id, n)` and `selected(id)`
are the row chosen; `badge(id, text, ink)`; `remove(id)`; `list()`. With
the keyboard in a panel the arrows, `j` and `k`, Home, End and the page
keys move, Enter opens, `m` is the menu, and Esc leaves it.

#### Plots in a panel

A row's `plot` takes what [`blit.plot`](#buffers-of-numbers-and-plots)
takes: a buffer, or a table of named ones with `x`, `title` and `markers`.
`height` is how many lines it has, 8 unless said (3 to 40).

```lua
local load = blit.buffer.new("f64", 60)
blit.panel.add("load", {
  title = "Load", side = "right",
  rows = { { text = "Last minute", plot = { { "load", load }, x = { start = -59, step = 1, name = "s" } }, height = 10 } },
  open = function(row) blit.plot(row.plot) end,     -- Enter: the same plot in a tab, to zoom and measure in
})
```

The picture is drawn in the background and again when the panel is a new
width or the theme changes. It shows the numbers as they were when the
panel was given its rows: after writing to a buffer, call
`blit.panel.refresh(id)` (with `render`) or `blit.panel.set`. A plot that
cannot be drawn says why in its place, and the other rows are shown.

**Inks** are the theme's, by name: `muted`, `accent`, `error`, `warning`,
`info`, `hint`, `added`, `changed`, and for text `heading`, `strong`,
`removed`, `accent-strong`. **Icons**, by name: `folder`, `folder-open`,
`file`, `branch`, `warning`, `error`, `hammer`, `play`, `bug`, `bolt`,
`stop`, `terminal`, `plug`, `flask`, `chart`, `search`, `gear`, `list`,
`bell`, `close`, `plus`, `minus`, `more`, `refresh`, `chip`, `cube`, `gpu`,
`monitor`, `check`, `download`, `server`, `dot`, `book`, `wave`, `history`,
`inspect`, `keyboard`, `sidebar`, `link`, `tag`; any other text is drawn
as its first letter.

### Menus, the gutter and the tree

```lua
-- The editor's right-click menu: blit's items (Cut, Copy, Paste, Go to the
-- definition, Find references, Rename), then the plugins'.
blit.menu.context("editor", "blame-line", {
  label = "Who wrote this line",
  when = function(c) return c.file ~= "" end,   -- offered only when true (or nil)
  run = function(c) blit.notify(c.file .. ":" .. c.line) end,
})
-- The file tree's: after New file, Rename and the rest.
blit.menu.context("tree", "size", {
  label = "Show its size", when = function(c) return not c.dir end,
  run = function(c) blit.notify(c.path) end,
})

-- A sign in the gutter beside a line, and what a click on it does.
local bm = blit.ns("bookmarks")
blit.mark(0, bm, 12, 1, 0, { sign = "\u{25CF}", sign_ink = "accent", note = "bookmark" })
blit.on("SignClick", { pattern = "bookmarks" }, function(e) blit.clear_marks(e.buf, bm) end)

-- Words beside a file in the tree (a path from the project's folder, or whole).
blit.tree.decorate("src/main.c", { text = "2 TODO", ink = "warning" })
```

What a menu item's functions are given: in the editor `buf`, `file`,
`line`, `col` and `selection` (the text chosen, if any: a right click in it
keeps it); in the tree `path`, `dir` and `root`. An item runs `run`, or
`command`, a command's title as the command search has it; `keys` is shown
on its right. The menu is moved through with the arrows (or `j` and `k`),
Enter or a click runs the item, `?` says why each is where it is
([The likeliest first](commands.md#the-likeliest-first)), and Esc shuts it.
An item picked three times moves up; its count goes with its `id`.

A sign is the first character of `sign`, drawn in the gutter's first cell
(a breakpoint or a test's mark drawn there wins, and gets the click).

The **command menu**'s keys of a plugin go on top of blit's: a key blit
has is the plugin's while the plugin is there, and a key under a group
blit has joins that group. A key's function is called, a command's title
is run as the command search would, and `vim` keys are typed.

### Documents, completion and hover

```lua
-- A document of the plugin's: in front, for reading (the plugin still fills it).
local out = blit.doc.new({
  name = "Report", where = "bottom", filetype = "markdown",
  lines = { "# Report", "", "Nothing yet" },
  keys = { { "q", function() blit.close(out) end, "close" },     -- only in it
           { "r", function() refresh(out) end, "refresh" } },
})
blit.set_lines(out, 3, -1, { "Done" })

-- Completions: given back, or later to done (from a program's output).
blit.complete.add("emoji", { filetypes = { "markdown", "text" }, provide = function(c)
  if c.word:sub(1, 1) ~= "e" then return {} end
  return { { label = "emoji", detail = "\u{1F600}", insert = "\u{1F600}", kind = "text" } }
end })
blit.complete.add("tickets", function(c, done)
  blit.system({ "tickets", "--prefix", c.word }, {}, function(r) done(blit.split(r.stdout, "\n")) end)
end)

-- Hover: lines for the box, under the server's (and a problem's).
blit.hover.add("units", function(c)
  if c.word == "MHz" then return { "megahertz", { text = "10^6 Hz", ink = "muted" } } end
end)
```

`blit.doc.new`'s options: `name` (its tab's), `lines` or `text`,
`readonly` (true unless said: the user cannot change it, the plugin can),
`where` (`tab`, the default: in the split in front; `right` or `below`: a
split of its own; `bottom`: the dock along the bottom, with the
terminals), `filetype` (a language, for its colours), `focus` (false:
made behind), and `keys` (`{lhs, fn or keys, desc}`, mappings in Normal
mode only in it; `mode =` for others). It is a buffer like any other:
`blit.set_lines`, `blit.mark`, `blit.close` and `BufDelete` work on it.

A completion source is called whenever the list is (as one types in code,
or with Ctrl+Space) with `buf`, `file`, `filetype`, `line`, `col`, `word`
(typed so far) and `before` (the line up to the cursor), and its `done`.
An item is a string or a table: `label`, `detail`, `doc`, `insert` (what
goes in; a snippet with `snippet = true`), `filter`, and `kind` (the
protocol's names: `function`, `variable`, `keyword`, `snippet`, …). Its
items go after the server's, and before the file's words where there is no
server. A hover source is given `buf`, `file`, `filetype`, `line`, `col`,
`word` and `mouse`; a line is a string (`---` is a rule) or `{ text =,
ink = }`. Either kind of source takes `{ filetypes = {...}, provide = fn }`
in place of the function, for some languages only.

**When a script goes wrong** the editor carries on. An error is shown at
the bottom right with where it happened, and the traceback is in
`:messages`. A script that runs longer than `blit.opt.script.timeout_ms` (3 s) in
one go is stopped, and the message names the plugin it was ("stopped: the
plugin demo ran for longer than script.timeout_ms"). A handler on the way
of typing (`CursorMoved`, `CursorMovedI`, `TextChanged`, `TextChangedI`)
and a completion or hover source get `blit.opt.script.input_timeout_ms` (0.2 s)
instead, so a slow one cannot make every key wait. One that holds more memory than
`blit.opt.script.memory_mb` is stopped too, and scripts touch boards and
instruments only while you allow it (see [Limits and hardware](#limits-and-hardware)). A handler, a repeating
timer or a source that fails (an error, or out of time) three times in a
row is turned off, said once; a plugin whose functions have failed ten
times is unloaded (`:PlugReload NAME` runs it again). `debug.sethook` is
not there (its hook is what stops a script). If init.lua or a plugin
breaks blit as it starts, `blit --clean` starts it with no init.lua, no
plugins and no project scripts; blit offers that itself when it stopped
while they loaded the time before. That holds for a
command it waits for too: `blit.system` without a callback, and Lua's own
`os.execute` and `io.popen`, which blit runs the same way (the command
stopped at that limit, an error saying so; `io.popen`'s handle has the
command's whole output, and one opened with `"w"` runs it when it is
closed, with what was written as its input). `io.read` reads nothing:
blit's own input is not a script's. A script that took
long enough to hold up typing (`blit.opt.diag.slow_ms`) is in "Show blit's own
state". A mapping that types itself is stopped 20 deep. Things
`init.lua` asks for that need the window (`blit.open`, `blit.cmd`) happen
once the window is there.

### Marks for the lines on screen

`blit.mark` puts a mark on a line and leaves it there. For marks that
follow from the text, give blit a function instead: it is asked about the
lines on screen, and only those, so a file of 100,000 lines scrolls as it
does without it.

```lua
-- The sum of the numbers on each line, after it, and a sign beside the big ones.
blit.marks.add("sums", { filetypes = { "csv" }, provide = function(c)
  local out = {}
  for i, text in ipairs(c.lines) do
    local sum = 0
    for n in text:gmatch("%d+") do sum = sum + tonumber(n) end
    out[#out + 1] = { line = c.first + i - 1, note = "= " .. sum, sign = sum > 1000 and "!" or nil }
  end
  return out
end })

-- Text between the characters: what git calls each commit named in the text.
blit.marks.add("commits", function(c)
  local out = {}
  for i, text in ipairs(c.lines) do
    for at, sha, stop in text:gmatch("()%f[%x](%x%x%x%x%x%x%x+)%f[%X]()") do
      local r = blit.async.system({ "git", "log", "-1", "--format=%s", sha })
      if r.code == 0 then
        out[#out + 1] = { line = c.first + i - 1, col = stop, inline = " " .. blit.trim(r.stdout), inline_ink = "muted" }
      end
    end
  end
  return out
end)
```

The function gets `buf`, `file`, `filetype`, `first` and `last` (the lines
asked about) and `lines` (their texts; one longer than 64 KB is cut there).
It gives back a list of marks: `line`, `col` and `end_col` where the mark is
for a part of the line, and `blit.mark`'s options (`kind`, `note`, `sign`,
`inline`). A line has one note: a language server's, then `blit.mark`'s,
then the providers' in the order they were added. A click on a provider's sign is
`SignClick`, with its id as the event's `match`. Text put `inline` is not
drawn on the cursor's line, so that the cursor goes by the text's own
columns.

In place of the function, a table: `provide` (the function), `filetypes` (a
language or a list of them; none: every file), `settle` (milliseconds
without typing before it is asked again after an edit; 0 unless said) and
`whole` (true: what it says of a line depends on others too, so an edit
anywhere asks again about all the lines on screen).

What it said of a line is kept while the line stays as it is, wherever
edits move it. `blit.marks.refresh(id, buf)` asks again, for what follows
from something else than the text (no `id`: every provider; no `buf`: every
file). `blit.marks.remove(id)` takes one away; adding one of the same id
replaces it.

The function runs as a `blit.async` task that blit gives a small part of
each frame, 3 ms for all of them, so one that is slow never holds up typing
or drawing: its marks come later, and the ones before stay meanwhile. It
may wait with everything under [Waiting without callbacks](#waiting-without-callbacks).
It may not stop blit to wait: `blit.system` without a callback is an error
there. When its lines are scrolled away before it is done, it is stopped,
and asked about the lines now on screen. One that has run longer than
`blit.opt.script.timeout_ms` in all is stopped with an error, as is one that stays
inside one call of Lua's library (a `string.rep` of a gigabyte, a `sort`)
for longer than `blit.opt.script.input_timeout_ms`; three errors in a row turn it off.

### Documents a script provides

```lua
-- lua://wiki/Main_Page and the rest, to read, edit and save.
blit.doc.provide("wiki", {
  filetype = "markdown",
  load = function(c)
    local r, why = blit.http.get("https://wiki.example/raw/" .. c.path)
    if not r then return nil, why end
    if not r.ok then return nil, "the wiki said " .. r.status end
    return r.body
  end,
  save = function(c)
    local r, why = blit.http.post("https://wiki.example/raw/" .. c.path, { body = c.text })
    if not r then return false, why end
    if not r.ok then return false, "the wiki said " .. r.status end
  end,
})
blit.map("n", "<leader>w", function() blit.open("lua://wiki/Main_Page") end)
```

`blit.doc.provide(name, spec)` answers for every address that starts
`lua://NAME/`. Such an address opens wherever a file does: `blit.open`,
`:e lua://wiki/Main_Page`, a session that had it open. An address opens in
one tab: opened again, that tab comes to the front.

Each function is a task, as in [Marks for the lines on screen](#marks-for-the-lines-on-screen):
it may wait, and it never holds up blit. It gets `buf`, `address`, `name`
(the provider's), `path` (what follows `lua://NAME/`) and, for `save` and
`refresh`, `text` (the document's now).

- `load` gives the text: a string, a list of lines, or a table with `text`
  or `lines` and any of `name` (the tab's; the last part of the address
  unless said), `filetype` (a language; else the provider's, else what the
  address ends in says) and `readonly`. `nil` or `false` and a reason: the
  tab says why it could not be loaded. The tab is there at once, for
  reading, until the text comes.
- `save` writes `c.text` wherever it belongs. Nothing, or anything but
  `false` or `nil` and a reason, means that it is saved; an error or a
  reason is said, and the document stays changed. With a `save`, the document is one to
  edit, saved as a file is (`Cmd+S`, `:w`, **Save all**, on closing and on
  quitting, with `BufWritePre`, the "save" pipe and `BufWritePost`).
  Closing its tab or quitting while a save is under way waits for it, and
  offers not to. Without a `save` the document is for reading.
- `refresh` gives the text again, as `load` does (without one, `load` is
  asked); nothing means nothing new. Only the lines that changed are put
  in, as one step to undo, so the cursor, the marks and the undo history
  stay. It is asked for by **Refresh the document a script provides**
  (`\ f Z`) and `blit.doc.refresh(buf)`, which never replace changes that are
  not saved, and by `:e!`, which does.

A document stays open when its provider goes (`blit.doc.unprovide(name)`,
its plugin unloaded): its text stays, and saving says that nothing provides
it. When there is a provider again, it is refreshed if it has no unsaved
changes. One opened, by a session for example, before there is a provider
says so in its tab and is loaded once there is one. `blit.doc.address(buf)` gives
a document's address, nil for any other tab; its `path` in `blit.info`, and
the `file` of its events, are the address too.

### A wave tab's translators

`blit.waves.translator(name, fn, [opts])` gives [a wave
tab](hdl.md#translators-in-python-and-lua) a translator: `fn(value,
signal)` is called once for each different value of the signal, and what
it returns is shown in its place.

```lua
blit.waves.translator("temperature", function(value, signal)
  if value == 0 then return nil end          -- nothing
  return value / 16                          -- a number: the row can be a plot
end)
```

- `value` is an integer (hex text, `"0x…"`, past 64 bits), a number for a
  real, or a string. With several signals it is a list, and so is
  `signal`.
- `signal.name` is its path, `signal.width` its width in bits.
- `opts.x = true` asks about values with an x or a z in them too, given as
  text (`"10xz"`); without it they show `x`.
- An error shows as `!error` in that value's place, and the first is said.
- The same name given again replaces the function, and rows on show are
  asked again. `blit.waves.translator(name, false)` takes it away.

`blit.waves.translators()` lists the names. The name is one word, without
`:`, `/`, `.` or `=`.

### Limits and hardware

**Memory.** The scripts' Lua may hold at most `blit.opt.script.memory_mb`
(256 MB). A script that needs more is stopped, and the message names the
plugin ("stopped: the plugin demo used more than script.memory_mb (256
MB)"); what it held is let go of and blit carries on. A script's own
`pcall` round the work sees Lua's "not enough memory". `blit.memory()`
says what Lua holds now, the most it has held, and the limit. What the
numbers of `blit.buffer` take counts toward the limit too.

**Storage.** `blit.opt.script.storage_mb` (64 MB) is the most each plugin may
keep on disk with `blit.store` and `blit.db`.

**Hardware.** A script cannot flash, erase, reset or debug a board, burn
an eFuse, write option bytes, program an FPGA, or send to a serial port,
a CAN bus, a SCPI instrument, a BLE device or a PPK2 unless you have armed
hardware for scripts. That covers what a script reaches through
`blit.run`, `blit.feed`, `blit.cmd` and `blit.build.run`, and programs it
runs with `blit.system`, `os.execute` or `io.popen` that are flashers or
probes (openocd, esptool, probe-rs, JLinkExe, picotool, dfu-util and the
like) or a build's hardware step (`idf.py flash`, `pio run -t upload`,
`west flash`, `make flash`). Writing a device file (`/dev/ttyUSB0`) with
`blit.fs.write`, `io.open` or `io.output` needs it too, and so does a
`blit.tcp` connection to a port where debug servers and instruments listen
(OpenOCD's 3333, 4444 and 6666, J-Link's 2331, SCPI's 5025 and the like). Refused, blit says
"A script tried to flash the board: hardware is not armed for scripts",
with a button that arms it. **Arm hardware for scripts** (`\ h h a`) arms it for `blit.opt.script.hardware_arm_minutes` (10), with
"hardware armed" and the minutes left on the status bar, and **Disarm
hardware for scripts** (`\ h h d`) ends it early; blit says when it runs out. Only you
can arm it: a script that runs either command is refused, and
`blit.hardware.armed()` only reads it. The boards, ports and meters of
[blit.hardware](hardware-tests.md) are neither opened nor read without it. What you do yourself (a key, a
command, a click) never needs it.

## Example: a droplets panel

A plugin is a folder in `~/.local/share/blit/plugins/` with `plugin/*.lua`
to run. This one lists DigitalOcean droplets through `doctl` in a tab of
the side panel, with keys to refresh and destroy, and a command menu entry
(`\ D d`) to toggle it:

```lua
-- ~/.local/share/blit/plugins/droplets/plugin/droplets.lua
local st = blit.plugin.state({ droplets = {} })   -- kept across reloads

local function refresh()
  blit.system({ "doctl", "compute", "droplet", "list",
                "--format", "ID,Name,PublicIPv4,Status", "--no-header" }, {}, function(r)
    if r.code ~= 0 then return blit.notify("doctl: " .. r.stderr, "error") end
    st.droplets = {}
    for line in r.stdout:gmatch("[^\n]+") do
      local id, name, ip, status = line:match("^(%S+)%s+(%S+)%s+(%S+)%s+(%S+)")
      if id then st.droplets[#st.droplets + 1] = { id = id, name = name, ip = ip, status = status } end
    end
    blit.panel.refresh("droplets")
    blit.panel.badge("droplets", #st.droplets > 0 and tostring(#st.droplets) or nil)
  end)
end

blit.panel.add("droplets", {
  title = "Droplets", icon = "server", empty = "No droplets",
  render = function()
    local rows = {}
    for _, d in ipairs(st.droplets) do
      rows[#rows + 1] = { text = d.name, detail = d.status, icon = "server",
                          detail_ink = d.status == "active" and "added" or "warning", droplet = d }
      rows[#rows + 1] = { text = d.ip, indent = 1, ink = "muted", droplet = d }
    end
    return rows
  end,
  open = function(row) blit.notify("ssh root@" .. row.droplet.ip) end,
  keys = {
    { "r", refresh, "refresh" },
    { "x", function(row)
        blit.ui.select({ "No, keep it", "Yes, destroy " .. row.droplet.name }, { prompt = "Destroy?" },
          function(_, i)
            if i ~= 2 then return end
            blit.system({ "doctl", "compute", "droplet", "delete", row.droplet.id, "--force" }, {}, refresh)
          end)
      end, "destroy" },
  },
  actions = { { icon = "refresh", tip = "Refresh", run = refresh } },
  on_show = refresh,
})

blit.menu.group("D", "droplets")
blit.menu.add("Dd", "show droplets", function() blit.panel.toggle("droplets") end)
```

Saving the file reloads it, and the tab changes while blit runs (left). A
fuller version of the plugin, with creating MI300X droplets, cost so far, an
SSH readiness check and a status bar item, is on the right:

<img src="https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/plugin.gif" alt="the droplets plugin edited and saved, and its side panel tab changing at once" width="49%"> <img src="https://raw.githubusercontent.com/ESiegman/blit/gh-pages/media/plugin.png" alt="a Droplets tab in blit's left strip, listing one MI300X droplet with its address, uptime and cost" width="49%">
