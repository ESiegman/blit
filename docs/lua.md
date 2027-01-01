# The Lua API

<!-- Written by docs/generate.py: what follows is not edited by hand. -->

Every function and value scripts have, area by area. [Settings and plugins](plugins.md#scripts-and-plugins)
says how scripts are loaded and shows them at work. A type ending in `?` may be nil, and an argument ending
in `?` may be left out; `A[]` is a list of A.

On this page: [blit](#blit) · [blit.ui](#blitui) · [blit.fs](#blitfs) · [blit.build](#blitbuild) · [blit.project](#blitproject) · [blit.tests](#blittests) · [blit.panel](#blitpanel) · [blit.toolbar](#blittoolbar) · [blit.status](#blitstatus) · [blit.menu](#blitmenu) · [blit.theme](#blittheme) · [blit.plugin](#blitplugin) · [blit.tree](#blittree) · [blit.doc](#blitdoc) · [blit.marks](#blitmarks) · [blit.complete](#blitcomplete) · [blit.hover](#blithover) · [blit.layout](#blitlayout) · [blit.perspective](#blitperspective) · [blit.workspace](#blitworkspace) · [blit.profile](#blitprofile) · [blit.quickfix](#blitquickfix) · [blit.secret](#blitsecret) · [blit.serial](#blitserial) · [blit.debug](#blitdebug) · [blit.vivado](#blitvivado) · [blit.pane](#blitpane) · [blit.share](#blitshare) · [blit.git](#blitgit) · [blit.json](#blitjson) · [blit.clipboard](#blitclipboard) · [blit.lsp](#blitlsp) · [blit.diagnostics](#blitdiagnostics) · [blit.hardware](#blithardware) · [blit.async](#blitasync) · [blit.http](#blithttp) · [blit.tcp](#blittcp) · [blit.setup](#blitsetup) · [blit.store](#blitstore) · [blit.db](#blitdb) · [blit.buffer](#blitbuffer) · [blit.pipe](#blitpipe) · [blit.waves](#blitwaves)

## blit

blit's own functions and values, in the table `blit`. Lines are numbered from 1 and -1 is the last; columns are bytes from 1; `buf` is a document's number, and 0 or nil is the one in front.

- `blit.opt: blit.opt`: Every setting, read and set by its name: `blit.opt.font.size = 14`. [init.example.lua](../init.example.lua) lists them all with what each does.
- `blit.keys: table<string, string|string[]|false>`: A command's own keys, by its name in the command search: `blit.keys["Show Build"] = "<C-S-y>"`, a list for more than one, `false` for none. See [A command's own keys](plugins.md#a-commands-own-keys).
- `blit.g: table`: A table for values of your own, there for every script while blit runs.
- `blit.gpu: { engines: table<string, string[]>, insns: table<string, string> }`: The GPU's tools on each machine (`engines.here` for this one), each the words its command starts with, and your own words for instructions the ISA tab shows (`insns`, by how their names start).
- `blit.version: string`: blit's version, `"1.4.0"`.
- `blit.lua_version: string`: Lua's version, `"Lua 5.5.0"`.
- `blit.config_dir: string`: The folder init.lua is in.
- `blit.data_dir: string`: The folder blit keeps plugins and syntax grammars in.
- `blit.notify(text: string, level?: "info"|"warn"|"error")`: Shows a message at the bottom right, and keeps it for `:messages`.
- `blit.messages(): string[]`: The last messages, as `:messages` shows them.
- `blit.cmd(line: string)`: Runs a command line, as typed after `:`.
- `blit.run(name: string): boolean`: Runs a command of the command search by its name (one it had before it was renamed too), or by the start of it. False when there is none.
- `blit.normal(keys: string)`: Runs keys as Vim's own, with no mappings. An error when Vim's modes are off.
- `blit.feed(keys: string, remap?: boolean)`: Takes keys as if they were typed; with `remap`, mappings apply to them.
- `blit.mode(): string`: Vim's mode: `n`, `no` (an operator waits), `i`, `R`, `v`, `V`, `"\x16"` (a block) or `c`.
- `blit.count(): integer`: The count typed before the mapping that is running.
- `blit.map(modes: string, lhs: string, rhs: string|fun(), opts?: { desc?: string, remap?: boolean, context?: string, buffer?: boolean|integer })`: Maps keys to other keys or to a function, in the modes named (`n`, `i`, `v`, `x`, `o`, `c`; `""` for n, v and o). `context` is where it holds (`terminal`, `files`, `git`, a panel's id: [Keys in one place](plugins.md#keys-in-one-place-contexts)); `buffer` keeps it to one document, over everyone's, until that is shut.
- `blit.unmap(modes: string, lhs: string, opts?: { context?: string, buffer?: boolean|integer })`: Takes a mapping away. A `context` or a `buffer` is given as it was to `blit.map`.
- `blit.maps(): { mode: string, lhs: string, rhs: string, desc: string, context: string, plugin?: string, setup?: string }[]`: Every mapping there is, and whose it is: a plugin's, a [setup](plugins.md#setups)'s (a project's file, say), or your own.
- `blit.snippet(trigger: string, body: string|fun(c: blit.SnippetPlace): string?, opts?: { lang?: string|string[], desc?: string, fill?: table<integer, fun(c: blit.SnippetPlace): string?> })`: Adds a snippet: Tab after `trigger` puts `body` in, a text or a function that gives it. `lang` is a language or several (none: every one), and `fill` has functions that work out a stop's text ([Snippets that Lua fills in](plugins.md#snippets-that-lua-fills-in)).
- `blit.postfix(name: string, body: string, opts?: { lang?: string|string[], desc?: string, takes?: "value"|"statement"|"whole" })`: Adds a postfix template: `expr.name` becomes `body`, a snippet with `$EXPR` or `$OPERAND` in it. See [Postfix templates](code.md#postfix-templates).
- `blit.command(name: string, run: string|fun(args: { args: string, fargs: string[], bang: boolean, line1: integer, line2: integer }), opts?: { nargs?: string|integer, bang?: boolean, range?: boolean, desc?: string, title?: string })`: Adds a command, `:Name`, that runs a command line or a function. `nargs` is `0`, `1`, `?`, `+` or `*`; `title` is its name in the command search, which `blit.run` and the command menu find it by.
- `blit.delcommand(name: string)`: Takes a script's `:Name` away.
- `blit.on(events: string|string[], opts: { pattern?: string|string[], once?: boolean, group?: string }|fun(e: blit.Event), fn?: fun(e: blit.Event)): integer`: Calls a function when one of blit's events comes ([the events](plugins.md#scripts-and-plugins)). Its number is for `blit.off`.
- `blit.off(which: integer|string)`: Takes away the handler with that number, or every handler of a group. `""` is no group.
- `blit.group(name: string): string`: Takes away the handlers of that group and gives its name back, so that a file run again does not add its handlers twice.
- `blit.emit(name: string, data?: any)`: Sends the event `User` now, with `match` the name and `data` as it is given.
- `blit.defer(ms: integer, fn: fun()): integer`: Calls a function once, after so many milliseconds. Its number is for `blit.stop`.
- `blit.every(ms: integer, fn: fun()): integer`: Calls a function again and again, every so many milliseconds. Its number is for `blit.stop`.
- `blit.schedule(fn: fun()): integer`: Calls a function as soon as what runs now is done.
- `blit.stop(id: integer)`: Stops a timer of `blit.defer`, `blit.every` or `blit.schedule`.
- `blit.system(argv: string[], opts?: { cwd?: string, stdin?: string, env?: table<string, string>, host?: string, timeout?: number, stdout?: fun(text: string), stderr?: fun(text: string), show?: boolean }, on_exit?: fun(r: { code: integer, stdout: string, stderr: string })): { code: integer, stdout: string, stderr: string }|integer`: Runs a program in the background and calls `on_exit` when it ends; its number is for `blit.kill`. Without `on_exit` it is waited for, and what it gave is returned. `host` runs it on another machine, by blit's agent there (a host as `ssh://HOST/` names it), `cwd` is a folder there or here, and `stdout` and `stderr` are called with the output as it comes. One that fails is kept for `:messages` (which plugin ran it, its code, its error output); with `show`, what any of them printed is, and a failure is shown too.
- `blit.kill(id: integer): boolean`: Stops a program of `blit.system`, or a request of `blit.http`. False when it has ended.
- `blit.machine(opts?: { host?: string, most?: integer }): table`: One look at this machine, or with `host` at another: `cpu` (percent of all its cores since the look before; the first look measures a tenth of a second), `cores` (each one's), `memory` and `swap` (`total` and `used`, and memory's `cached`, in bytes), `load` (1, 5 and 15 minutes), `procs` (how many), and `by_cpu` and `by_mem` (the `most` processes using most of each, 5 unless said: `pid`, `user`, `command`, `cpu`, `rss`).
- `blit.memory(): { used: integer, peak: integer, limit: integer, buffers: integer }`: What the scripts' Lua holds, in bytes: now, at its most, and the most it may (`blit.opt.script.memory_mb`). `buffers` is what `blit.buffer`'s numbers take beside `used`. See [Limits and hardware](plugins.md#limits-and-hardware).
- `blit.buf(): integer`: The number of the document in front.
- `blit.bufs(): integer[]`: The numbers of every open document.
- `blit.info(buf?: integer): { id: integer, path: string, name: string, language: string, lines: integer, bytes: integer, modified: boolean, readonly: boolean }`: What a document is: its file, its language, its size, and whether it has changes that are not saved.
- `blit.lines(buf: integer?, first: integer, last: integer): string[]`: The lines `first` to `last`, both of them in.
- `blit.set_lines(buf: integer?, first: integer, last: integer, lines: string[])`: Puts these lines in place of `first` to `last`. With `last = first - 1` they go in before `first`.
- `blit.text(buf?: integer): string`: A document's whole text.
- `blit.insert(text: string)`: Puts text in at the cursor as if typed, over what is selected.
- `blit.cursor(): integer, integer`: The cursor's line and column.
- `blit.set_cursor(line: integer, col?: integer)`: Moves the cursor, to the line's start unless a column is given.
- `blit.selection(): string?, integer?, integer?, integer?, integer?`: The text selected and where it is (line, column, and the line and column after its end), or nil.
- `blit.open(path: string): integer?`: Opens a file, or a script's document by its address (`lua://NAME/...`), and gives its number.
- `blit.save(buf?: integer)`: Saves a document, as Cmd+S does.
- `blit.close(buf?: integer, force?: boolean): boolean?`: Closes a document's tab. Unsaved changes are asked about first; with `force` they are thrown away.
- `blit.workdir(): string`: The folder blit works in.
- `blit.set_workdir(dir: string)`: Works in another folder, as "Open a folder" does.
- `blit.ns(name: string): integer`: The number of a namespace, made when it is new: marks and problems belong to one, so that a script takes away only its own.
- `blit.mark(buf: integer, ns: integer, line: integer, first?: integer, last?: integer, opts?: blit.MarkOptions)`: Marks columns `first` to `last` of a line. The options say how (`kind`), and add words after the line (`note`), text before the column (`inline`; the file does not change) or a sign in the gutter (`sign`; a click on it is the event `SignClick`). A note after a line longer than the split is wide is moved back to a cell after its text and cut at the edge.
- `blit.clear_marks(buf: integer?, ns: integer)`: Takes away a namespace's marks in a document.
- `blit.plot(of: blit.Buffer|{ x?: blit.Buffer|{ name?: string, start?: number, step?: number }, title?: string, markers?: boolean, doc?: integer }, opts?: { title?: string, markers?: boolean, doc?: integer }): integer`: Plots a buffer, or several (`{ {"name", buffer}, ..., x = ... }`), in a tab, and gives the tab's number; given back as `doc`, the plot is drawn there again. See [Buffers of numbers and plots](plugins.md#buffers-of-numbers-and-plots).
- `blit.plug(spec: string|{ [1]: string, name?: string, rev?: string }): string`: Uses a plugin, `"owner/name"` on GitHub or a git URL, and gives its name; `:PlugInstall` fetches it. Two with one name are refused: `name` gives one of them its own.
- `blit.reload()`: Runs init.lua and the plugins again from the start.
- `blit.has(what: string): boolean`: Whether this blit has a table, a function or an event, or is new enough: `blit.has("lsp.request")`, `blit.has("GitStatus")`, `blit.has("version>=1.4")`.
- `blit.inspect(value: any, depth?: integer): string`: A value as text, its tables written out.
- `blit.split(s: string, sep: string, plain?: boolean): string[]`: The pieces of a text between each `sep`, a Lua pattern or, with `plain`, the text itself.
- `blit.trim(s: string): string`: A text without the white space at either end.
- `blit.calc(expr: string): number?, string?`: What the calculator makes of an expression, or nil and why it cannot. See [Numbers and the calculator](files.md#numbers-and-the-calculator).
- `blit.clipboard_history(): string[]`: What was copied and yanked, newest first.

### blit.Event

- Its values: `event: string`, `buf: integer`, `file: string`, `match: string`, `data: any`.

### blit.MarkOptions

- Its values: `kind?: "match"|"select"|"error"|"warning"|"info"|"hint"`, `note?: string`, `note_ink?: string`, `sign?: string`, `sign_ink?: string`, `inline?: string`, `inline_ink?: string`.

### blit.SnippetPlace

- Its values: `buf: integer`, `file: string`, `filetype: string`, `line: integer`, `col: integer`, `selection: string`, `trigger: string`, `stop: integer?`, `text: string?`, `stops: table<integer, string>?`.
- `plain(text: string|number): string`: The text with nothing in it a stop or a variable.

## blit.ui

Boxes over the text, pickers and questions.

- `blit.ui.float(content: string|string[], opts?: { title?: string, at?: "cursor"|"center"|"editor"|"top-right"|"bottom-right", row?: integer, col?: integer, width?: integer, height?: integer, close?: "esc"|"move"|"never", timeout?: integer, ink?: string }): integer`: Shows a box of text and gives its number. `at = "editor"` places it by `row` and `col`, and `close` says what shuts it.
- `blit.ui.set(id: integer, content: string|string[])`: Puts other text in a box.
- `blit.ui.close(id: integer): boolean`: Shuts a box. False when it was not there.
- `blit.ui.status(text: string)`: Shows text on the right of the status bar, or of Vim's bottom line where the bar is off.
- `blit.ui.select(items: any[], opts: blit.SelectOptions|fun(item: any, i?: integer), fn?: fun(item: any, i?: integer))`: Offers a list in the box that finds things, and calls the function with the item chosen, or nil. `format` gives an item's text, and `preview` what to show of it ([A picker with a preview](plugins.md#a-picker-with-a-preview)).
- `blit.ui.input(opts: { prompt?: string, default?: string }|fun(text?: string), fn?: fun(text?: string))`: Asks for a line of text, and calls the function with it, or nil.

### blit.Preview

- Its values: `text: string?`, `lines: string[]?`, `file: string?`, `line: integer?`, `filetype: string?`.

### blit.SelectOptions

- Its values: `prompt: string?`.
- `format(item: any): string` (may be left out): An item's text in the list.
- `preview(item: any, i: integer, done: fun(what?: string|string[]|blit.Preview)): string|string[]|blit.Preview|nil` (may be left out): What to show beside the list of the item chosen: given back, or later to `done`.

## blit.fs

Files and folders, on this machine or another (`ssh://HOST/path`). Another machine is waited for no longer than the script may run (`blit.opt.script.timeout_ms`).

- `blit.fs.list(dir: string): { name: string, type: "file"|"dir" }[]?, string?`: What is in a folder, by name, or nil and why it cannot be read.
- `blit.fs.exists(path: string): "file"|"dir"|nil, string?`: Whether a path is a file or a folder; nil when there is nothing there, nil and why when that cannot be told.
- `blit.fs.read(path: string, most?: integer): string?, string?`: A file's text, or nil and why. With `most`, no more than its first `most` bytes; without, a file over 16 MB is not read.
- `blit.fs.write(path: string, text: string): boolean?, string?`: Writes a file, or gives nil and why.
- `blit.fs.mkdir(path: string): boolean?, string?`: Makes a folder and those above it, or gives nil and why.
- `blit.fs.edit(files: table<string, string>|{ path: string, text: string }[], what?: string): boolean?, string?`: Sets several files' texts at once, all or none, or gives nil and why. A file that is not there is made, and an open one changes in its tab, in one undo step. "Undo the last change to files" takes it all back; `what` is how it names it.
- `blit.fs.watch(path: string, opts?: { recursive?: boolean, settle?: integer }, fn?: fun(changes: blit.Change[])): blit.Watch`: Watches a file or a folder for changes. See [Watching files and folders](plugins.md#watching-files-and-folders).

### blit.Change

- Its values: `path: string`, `type: "created"|"changed"|"deleted"`, `dir: boolean?`.

### blit.Watch

- `:next(opts?: { timeout?: integer }): blit.Change[]?, string?`: In a task, waits for the next changes.
- `:stop()`: Watches no more.

## blit.build

The Build tab's build systems and tasks ([Building](build-and-test.md#building)).

- `blit.build.add(name: string, spec: { detect: string|string[]|fun(root: string, files: string[]), tasks: table|fun(root: string, files: string[]): table, first?: boolean })`: Adds a build system: the files a project of it has (or a function that says so), and its tasks. `first` looks for it before blit's own.
- `blit.build.remove(name: string)`: Looks for a build system no more, one of a script's or of blit's.
- `blit.build.systems(): string[]`: The names of the build systems looked for.
- `blit.build.tasks(): table[]`: The Build tab's tasks, each with `system`, `name`, `cmd`, `cwd`, `default`, `kind`, `long`, `service`, `needs`, `watch` and the rest that describes it.
- `blit.build.run(name?: string): boolean`: Runs a task by its name (`"Build"`, or `"CMake: Build"`), or the one the Run button runs. False when there is none.
- `blit.build.matcher(name: string, spec: { pattern: string, file?: integer, line?: integer, col?: integer, severity?: integer|string, message?: integer, code?: integer, next?: table })`: Reads a tool's messages as problems: a Lua pattern, and which of its captures is what. See [Patterns of your own](build-and-test.md#patterns-of-your-own).
- `blit.build.compile_command(path: string): table?, string?`: The command a C or C++ file is compiled with (a header's, through its context): its words, and `dir`, `source` and `header`; nil and why when there is none. See [One C or C++ file](c-cpp.md#one-c-or-c-file).

## blit.project

Kinds of project the New project tab offers ([New projects](build-and-test.md#new-projects)).

- `blit.project.add(name: string, spec: { description?: string, fields?: { key: string, label?: string, kind?: "text"|"switch"|"choice"|"libraries", choices?: string[], default?: string|boolean, when?: table }[], create: fun(dir: string, values: table<string, string|boolean>): string?, string?, build?: string, test?: string })`: Adds a kind of project: what it asks (`fields`), the function that writes its files, and the commands it builds and tests with.
- `blit.project.remove(name: string)`: Offers a kind of project no more, one of a script's or of blit's.

## blit.tests

Test runners for the Tests tab ([HDL tests and formal runs](hdl.md#hdl-tests-and-formal-runs)).

- `blit.tests.add(name: string, spec: { detect: string|string[], contains?: string, list?: string, run: string, some?: string, junit?: string })`: Adds a test runner: the files that show a project uses it, and the commands that list its tests, run them all and run some.
- `blit.tests.remove(name: string)`: Looks for a test runner no more, one of a script's or of blit's.
- `blit.tests.runners(): string[]`: The names of the runners looked for, besides those of CTest, pytest and sby.

## blit.panel

A plugin's own view: a tab of the side panel, or a tool window on the right ([Panels, buttons and the menu](plugins.md#panels-buttons-and-the-menu) has every option, and what a row can have).

- `blit.panel.add(id: string, spec: { title?: string, icon?: string, side?: "left"|"right", order?: number, subtitle?: string, empty?: string, badge?: string, badge_ink?: string, rows?: (string|table)[], render?: fun(): (string|table)[], open?: fun(row: any, i: integer), select?: fun(row: any, i: integer), menu?: fun(row: any, i: integer): table[], keys?: table, actions?: table[], hints?: table[], on_show?: fun(), on_hide?: fun() }): string`: Adds a panel, or makes the one of that id again (the row chosen stays). `render` gives its rows when it is shown and when it is refreshed.
- `blit.panel.set(id: string, fields: table)`: Changes what is given of a panel: `rows`, `title`, `subtitle`, `badge`, `keys` and the rest.
- `blit.panel.refresh(id: string)`: Has the panel's `render` give its rows again, now if it is on show.
- `blit.panel.show(id: string, opts?: { focus?: boolean }): boolean`: Shows a panel, with the keyboard in it when `focus` is true.
- `blit.panel.hide(id: string): boolean`: Hides a panel.
- `blit.panel.toggle(id: string): boolean`: Shows a panel or hides it, and says whether it is on show now.
- `blit.panel.visible(id: string): boolean`: Whether a panel is on show.
- `blit.panel.select(id: string, n: integer)`: Chooses row `n`.
- `blit.panel.selected(id: string): any, integer?`: The row chosen, as it was given, and its number; nil when there is none.
- `blit.panel.badge(id: string, text?: string, ink?: string)`: Shows a few characters on the panel's button; `""` or nil takes them away.
- `blit.panel.remove(id: string): boolean`: Takes a panel away. False when it was not there.
- `blit.panel.list(): { id: string, title: string, side: string, shown: boolean, plugin?: string, setup?: string }[]`: Every panel scripts made, and the plugin or the [setup](plugins.md#setups) it is of.

## blit.toolbar

Buttons on the toolbar.

- `blit.toolbar.add(id: string, spec: { icon?: string, text?: string, tip?: string, ink?: string, run: fun(), lit?: boolean, enabled?: boolean })`: Adds a button that calls `run`.
- `blit.toolbar.set(id: string, fields: { icon?: string, text?: string, tip?: string, ink?: string, run?: fun(), lit?: boolean, enabled?: boolean })`: Changes what is given of a button.
- `blit.toolbar.remove(id: string): boolean`: Takes a button away. False when it was not there.

## blit.status

Items of the status bar.

- `blit.status.add(id: string, item: string|{ text: string, ink?: string, side?: "left"|"right", priority?: integer, run?: fun() })`: Adds an item. It is on the right unless `side` says otherwise; `priority` is 0 to 9 (on the right the lowest goes first when there is no room), and a click calls `run`.
- `blit.status.set(id: string, item: string|{ text?: string, ink?: string, side?: "left"|"right", priority?: integer, run?: fun() })`: Changes what is given of an item.
- `blit.status.remove(id: string): boolean`: Takes an item away. False when it was not there.

## blit.menu

Keys of the command menu, and items of the right-click menus ([Menus, the gutter and the tree](plugins.md#menus-the-gutter-and-the-tree)).

- `blit.menu.add(keys: string, label: string|{ label: string, run?: fun(), command?: string, vim?: string }, what?: string|fun())`: Adds a key to the command menu (the keys after the menu's own): it calls a function, or runs a command by its title. A table can give Vim keys instead (`vim`).
- `blit.menu.group(keys: string, label: string)`: Adds a key that leads to more keys.
- `blit.menu.remove(keys: string): boolean`: Takes a script's key away. False when it was not there.
- `blit.menu.context(where: "editor"|"tree", id: string, spec: { label: string, run?: fun(c: table), command?: string, when?: fun(c: table): boolean?, keys?: string })`: Adds an item to the right-click menu of the text or of the file tree. It is offered while `when` gives true or nil, and `keys` is shown on its right.
- `blit.menu.context_remove(where: "editor"|"tree", id: string): boolean`: Takes an item of a right-click menu away. False when it was not there.

## blit.theme

The colours in use, and themes of your own.

- `blit.theme.name(): string`: The name of the theme in use.
- `blit.theme.dark(): boolean`: Whether the system is in dark mode.
- `blit.theme.colors(name?: string): table`: A theme's colours as `#rrggbb` (`background`, `foreground`, `accent`, `muted`, `error` and the rest); `syntax` is a function that gives a capture's.
- `blit.theme.list(): string[]`: The names of every theme.
- `blit.theme.add(name: string, colours: table)`: Adds a theme, with the fields of `blit.opt.themes.NAME`; what it leaves out is blit-dark's. It goes with the plugin.
- `blit.theme.use(name: string, mode?: "dark"|"light")`: Uses a theme, for one of the system's modes or for both.

## blit.plugin

The plugins, and the one that is calling ([Reloading a plugin](plugins.md#reloading-a-plugin)).

- `blit.plugin.list(): { name: string, dir: string, loaded: boolean, by_path: boolean }[]`: Every plugin. `by_path` is one loaded from a folder of its own.
- `blit.plugin.name(): string?`: The plugin that is calling; nil from init.lua.
- `blit.plugin.dir(name?: string): string?`: A plugin's folder, the calling one's unless named.
- `blit.plugin.load(what: string, as?: string): string|boolean|nil, string?`: Loads a plugin by its name or from its folder, or gives nil and why.
- `blit.plugin.reload(name?: string): boolean`: Runs a plugin again (the calling one unless named), once the script running now is done.
- `blit.plugin.unload(name?: string): boolean`: Takes a plugin out, with everything it added.
- `blit.plugin.state(defaults?: table): table`: The calling plugin's table that is kept when it is run again.
- `blit.plugin.on_unload(fn: fun())`: Calls a function before the plugin is taken out or run again.

## blit.tree

Words beside the names in the file tree.

- `blit.tree.decorate(path: string, spec?: { text?: string, ink?: string, name_ink?: string })`: Puts words beside a file (a path from the project's folder, or whole), or colours its name. nil takes them away.
- `blit.tree.clear()`: Takes away everything the caller put in the tree.
- `blit.tree.root(): string?`: The tree's top folder.
- `blit.tree.selected(): string?`: The path chosen in the tree.
- `blit.tree.refresh()`: Reads the tree's folders again.

## blit.doc

Documents a script makes, and those it provides by an address ([Documents a script provides](plugins.md#documents-a-script-provides)).

- `blit.doc.new(opts?: { name?: string, lines?: string[], text?: string, readonly?: boolean, where?: "tab"|"right"|"below"|"bottom", filetype?: string, focus?: boolean, keys?: table[] }): integer`: Makes a document and gives its number: in a tab, a split of its own, or the dock along the bottom. See [Documents, completion and hover](plugins.md#documents-completion-and-hover).
- `blit.doc.show(buf: integer, opts?: { focus?: boolean }): boolean`: Brings a document to the front. False when it is not open.
- `blit.doc.is_open(buf: integer): boolean`: Whether a document is still open.
- `blit.doc.provide(name: string, of: { load: fun(c: blit.DocAsk): (string|string[]|blit.DocText)?, string?; save?: fun(c: blit.DocAsk): boolean?, string?; refresh?: fun(c: blit.DocAsk): (string|string[]|blit.DocText)?, string?; filetype?: string })`: Provides the documents of `lua://NAME/...`: a function that gives one's text, and others that save it and read it again.
- `blit.doc.unprovide(name: string): boolean`: Provides the documents of that name no more. False when nobody did.
- `blit.doc.refresh(buf?: integer): boolean`: Asks a document's provider for it again. False when it has none.
- `blit.doc.address(buf?: integer): string?`: A document's address, `lua://NAME/...`; nil when it has no provider.

### blit.DocAsk

- Its values: `buf: integer`, `address: string`, `name: string`, `path: string`, `text?: string`.

### blit.DocText

- Its values: `text?: string`, `lines?: string[]`, `filetype?: string`, `name?: string`, `readonly?: boolean`.

## blit.marks

Marks worked out for the lines on screen ([Marks for the lines on screen](plugins.md#marks-for-the-lines-on-screen)).

- `blit.marks.add(id: string, of: blit.MarkProvider|{ provide: blit.MarkProvider, filetypes?: string|string[], settle?: integer, whole?: boolean })`: Has a function mark the lines that are on show, asked again as they change or others come into view.
- `blit.marks.remove(id: string): boolean`: Takes a source of marks away. False when it was not there.
- `blit.marks.refresh(id?: string, buf?: integer)`: Asks for the marks again: one source's or all, in one document or every one.

### blit.LineMark

All that `blit.MarkOptions` has, and:

- Its values: `line: integer`, `col?: integer`, `end_col?: integer`.

### blit.MarkProvider

`blit.MarkProvider(c: { buf: integer, file: string, filetype: string, first: integer, last: integer, lines: string[] }): blit.LineMark[]?`

## blit.complete

Words offered while typing, beside the language server's ([Documents, completion and hover](plugins.md#documents-completion-and-hover)).

- `blit.complete.add(id: string, source: blit.Source|{ filetypes?: string[], provide: blit.Source })`: Adds a source of completions: a function that gives items back, or later to `done`. An item is a word or a table (`label`, `detail`, `doc`, `insert`, `snippet`, `filter`, `kind`).
- `blit.complete.remove(id: string): boolean`: Takes a source away. False when it was not there.

### blit.Source

`blit.Source(c: table, done: fun(items?: string|(string|table)[])): string|(string|table)[]|nil`

## blit.hover

Lines for the hover box ([Documents, completion and hover](plugins.md#documents-completion-and-hover)).

- `blit.hover.add(id: string, source: blit.Source|{ filetypes?: string[], provide: blit.Source })`: Adds a source of lines for the box: a function given where the cursor or the mouse is, that gives lines back, or later to `done`. A line is text or `{ text =, ink = }`, and `---` is a rule.
- `blit.hover.remove(id: string): boolean`: Takes a source away. False when it was not there.

## blit.layout

What is on show around the text.

- `blit.layout.get(): { panel: { open: boolean, tab: string, width: integer }, right: string|false, dock: boolean, splits: integer }`: What is on show: the side panel and its tab, the tool window on the right, the dock along the bottom, and how many splits there are.
- `blit.layout.set(spec: { panel?: boolean|string, width?: integer, right?: string|false, dock?: boolean })`: Shows or hides them. `panel` and `right` take a tab by its name: `files`, `git`, `outline`, `history`, `messages`, or a plugin's panel.
- `blit.layout.equalize()`: Makes every split the same size.
- `blit.layout.undo(): boolean`: Takes back the last change to the arrangement of the splits ([Layout undo](editing.md#layout-undo)). False when there is none.
- `blit.layout.redo(): boolean`: Makes a change that was taken back again. False when there is none.
- `blit.layout.save(name: string): boolean`: The same as `blit.perspective.save`, by its name of before.
- `blit.layout.restore(name: string): boolean`: The same as `blit.perspective.switch`, by its name of before.
- `blit.layout.names(): string[]`: The same as `blit.perspective.list`, by its name of before.
- `blit.layout.delete(name: string): boolean`: The same as `blit.perspective.delete`, by its name of before.

## blit.perspective

The workspace's layouts, by name ([Workspaces and perspectives](editing.md#workspaces-and-perspectives)).

- `blit.perspective.save(name: string): boolean`: Keeps the layout as it is now under a name: the splits, their files, the side panel and the dock.
- `blit.perspective.switch(name: string): boolean`: Puts a layout in place. False when there is none of that name.
- `blit.perspective.list(): string[]`: The names of the layouts kept.
- `blit.perspective.delete(name: string): boolean`: Forgets a layout. False when there is none of that name.
- `blit.perspective.current(): string?`: The layout last put in place or kept.

## blit.workspace

Folders and settings kept together by name ([Workspaces and perspectives](editing.md#workspaces-and-perspectives)).

- `blit.workspace.current(): { name?: string, shown: string, root: string, folders: string[], perspective?: string, settings: table<string, any> }`: The workspace that is open. `name` is nil for a folder's own.
- `blit.workspace.list(): string[]`: The names of the workspaces kept.
- `blit.workspace.open(name: string): boolean`: Opens a workspace. False when there is none of that name.
- `blit.workspace.save(name: string): boolean`: Keeps the folders, the layout and the settings under a name.
- `blit.workspace.delete(name: string): boolean`: Forgets a workspace. False when there is none of that name.
- `blit.workspace.set(key: string, value?: any): boolean`: Sets one of the workspace's own settings, over those of overrides.conf; nil takes it away.

## blit.profile

Theme and font settings that hold under conditions ([Theme and font profiles](plugins.md#theme-and-font-profiles)).

- `blit.profile(spec: { name: string, monitor?: string, from?: string, to?: string, days?: string, set: table })`: The same as `blit.profile.add`.
- `blit.profile.add(spec: { name: string, monitor?: string, from?: string, to?: string, days?: string, set: table })`: Adds a profile: the settings in `set`, made while the display, the time and the days all fit.
- `blit.profile.active(): string[]`: The names of the profiles that hold now, in order.
- `blit.profile.list(): { name: string, monitor: string, from: string, to: string, where: string, active: boolean }[]`: Every profile, and whether it holds now.
- `blit.profile.display(): string`: The name of the display the window with the keyboard is on.

## blit.quickfix

The quickfix list, which `]q` and `:cnext` go through.

- `blit.quickfix.get(): { title: string, index: integer, items: { path: string, line: integer, col: integer, text: string }[] }`: The list, and the entry gone to last (`index`, 0 for none).
- `blit.quickfix.set(items: { path: string, line: integer, col?: integer, text?: string }[], title?: string)`: Makes the list from a script's own entries.
- `blit.quickfix.go(n: integer): boolean`: Goes to entry `n`. False when there is none.

## blit.secret

Tokens and passwords, kept by the system: the login keychain on a Mac, the Secret Service (`secret-tool`) elsewhere. Each plugin has keys of its own, and a project's `.blit/init.lua`, with the files it loads, its folder's, so none reads another's or blit's. Keys starting `ssh `, `askpass `, `plugin:` or `project:` are refused.

- `blit.secret.get(key: string): string?, string?`: A secret, or nil; nil and why when the keychain cannot be asked, or has not answered in three seconds (it may be asking you first: try again then).
- `blit.secret.set(key: string, value: string): boolean?, string?`: Keeps a secret, or gives nil and why; one the keychain has not answered about in three seconds is kept once it has.
- `blit.secret.delete(key: string): boolean?, string?`: Forgets a secret, or gives nil and why; the same three seconds hold.

## blit.serial

Decoders of a serial port's bytes ([The serial monitor](embedded.md#the-serial-monitor)).

- `blit.serial.decoder(name: string, fn: (fun(bytes: string): (string|table)[], integer))`: Adds a decoder, chosen with "Decode the port's frames…": given the bytes not used yet, it gives its frames (each a text, or a table of named values) and how many bytes it used.
- `blit.serial.decoders(): string[]`: The names of the decoders given.

## blit.debug

Views of a debugged program's values ([Debugging](debug-and-profile.md#debugging)).

- `blit.debug.view(type: string, fn: fun(value: table): string|table)`: Shows the values of a type a way of your own: given a value (`name`, `type`, `value`, `address`, `members`, `fields`), the function gives text, or a table with `kind` `table`, `plot`, `text` or `tree`.
- `blit.debug.views(): string[]`: The types given a view.

## blit.vivado

Vivado's messages in other words ([FPGA build results](fpga.md#fpga-build-results)).

- `blit.vivado.explain(id: string, says: string, why: string)`: Explains a message by its ID (`"Synth 8-327"`): what it says, and what it means.
- `blit.vivado.messages(): table<string, { says: string, why: string }>`: Every message explained, by its ID.

## blit.pane

The split with the keyboard ([Splits](editing.md#splits)).

- `blit.pane.zoom(points?: integer): integer`: Draws the split's text so many points larger than the window's (smaller below 0; 0: the window's size), and gives its zoom.
- `blit.pane.get(): { zoom: integer, size: number, cell: { w: integer, h: integer }, maximized: boolean, locked: false|{ width: integer|false, height: integer|false } }`: The split's zoom, its text's size in points, a cell in pixels, whether it is maximized, and the sizes it is locked at.
- `blit.pane.maximize(on?: boolean): boolean`: Gives the split the whole split area, or shows every split again; nothing said is the other of the two.
- `blit.pane.lock(what?: "width"|"height"|"both"|false): boolean`: Keeps the split at the size it has, or lets go of it, and says whether anything is locked.

## blit.share

A session shared with others ([Sharing a session](remote.md#sharing-a-session)).

- `blit.share.start(opts?: { port?: integer, lan?: boolean, unix?: string|boolean, ssh?: string }): string?`: Shares this session and gives the text to join it with: `""` while an ssh host is still to listen, nil when it could not.
- `blit.share.join(join: string): boolean`: Joins a shared session.
- `blit.share.stop()`: Ends the sharing, or leaves the session.
- `blit.share.follow(name?: string)`: Follows someone's cursor; no name follows nobody.
- `blit.share.state(): { role: "host"|"guest"|"none", join: string, host: string, peers: string[], files: string[] }`: Whether a session is shared, by whom, who is in it, and the files it has.

## blit.git

What the Git tab knows.

- `blit.git.status(): { root: string, branch: string, head: string, upstream: string, ahead: integer, behind: integer, origin: string, merging: boolean, rebasing: boolean, files: { path: string, index: string, work: string, staged: boolean, conflict: boolean }[] }?`: The repository as git's status last said, or nil outside one. `index` and `work` are git's letters: `M`, `A`, `D`, `?`, `.`.
- `blit.git.branches(): { name: string, current: boolean, remote: boolean }[]?`: The repository's branches, or nil outside one.
- `blit.git.on(fn: fun(e: blit.Event)): integer`: Calls a function whenever git's status is read again. Its number is for `blit.off`.

## blit.json

JSON text as Lua's values, and back.

- `blit.json.encode(value: any): string?, string?`: A value as JSON, on one line, or nil and why it cannot be. A table with the keys 1 to n is a list; any other, an empty one too, is an object.
- `blit.json.decode(text: string, nulls?: boolean): any, string?`: The value of a JSON text, or nil and where it stops being JSON. A null is nil, so it leaves no trace in a table; with `nulls` it is `blit.json.null`, and `encode` writes it back.
- `blit.json.array(t?: table): table`: Marks a table (a new one, if none is given) as a list, so that `encode` writes `[]` for it when it is empty. The lists `decode` gives are marked already. It takes the place of the table's metatable.
- `blit.json.null: lightuserdata`: JSON's null, for a table that has to keep one: `{ parent = blit.json.null }`. Lua takes it for true, so compare with it.

## blit.clipboard

The system's clipboard. What was copied before: `blit.clipboard_history()`.

- `blit.clipboard.set(text: string)`: Copies a text, as if you had: it is in the clipboard history too.
- `blit.clipboard.get(): string`: The text on the clipboard, or an empty one.

## blit.lsp

The language servers.

- `blit.lsp.request(buf: integer?, method: string, params: table?, fn: fun(result: any, err?: string)): boolean`: Asks a document's language server, and calls the function with its answer as Lua tables, or with why it failed. A `textDocument/` method's `textDocument` is put in. False when no server runs for the document.
- `blit.lsp.uri(buf?: integer): string?`: A document's URI as its language server knows it.

## blit.diagnostics

The language servers' problems, and a script's own.

- `blit.diagnostics.get(buf?: integer): { line: integer, col: integer, end_line: integer, end_col: integer, severity: integer, message: string, source: string, code: string }[]`: The language servers' problems in a document. `severity` is 1 (an error) to 4 (a hint).
- `blit.diagnostics.set(ns: integer, items: { path?: string, buf?: integer, line: integer, col?: integer, severity?: integer, message: string, code?: string }[], title?: string)`: Puts a script's problems in the Problems tab, where F8 goes to them, in place of what its namespace (`blit.ns`) set before. They go with the plugin.
- `blit.diagnostics.clear(ns: integer)`: Takes a namespace's problems away.

## blit.hardware

Boards and instruments, in a task and while hardware is armed for scripts ([Hardware from Lua](hardware-tests.md)).

- `blit.hardware.armed(): boolean, integer`: Whether scripts may write to boards and instruments now, and the seconds left. Only you arm it ([Limits and hardware](plugins.md#limits-and-hardware)).
- `blit.hardware.devices(): { kind: string, name: string, usb: string?, serial: string?, address: string?, ports: string[], boards: string[], there: boolean, used: string? }[]`: What is plugged in, as the Devices tab lists it.
- `blit.hardware.boards(): blit.Board[]`: Every run configuration's board.
- `blit.hardware.board(name?: string): blit.Board`: A run configuration's board by its name, or the Run button's.
- `blit.hardware.serial(port: string, opts?: { baud?: integer }): blit.SerialPort`: Opens a serial port ([Serial ports](hardware-tests.md#serial-ports)).
- `blit.hardware.instrument(address: string): blit.Instrument`: Opens an instrument that speaks SCPI ([Instruments](hardware-tests.md#instruments)).
- `blit.hardware.supply(address: string): blit.Supply`: Opens a power supply of any make blit has a description of ([Supplies and rails](hardware-tests.md#supplies-and-rails)).
- `blit.hardware.rails(): blit.Rails`: The project's supply rails by their names, from `.blit/rails.csv`.
- `blit.hardware.meter(meter: string|{ meter: "ppk2"|"scpi", mode?: "ampere"|"source", mv?: integer, port?: string, rate?: integer, address?: string, query?: string, scale?: number, every?: integer }): blit.Meter`: Opens a power meter ([Power](hardware-tests.md#power)).
- `blit.hardware.can(bus: string, opts?: { dbc?: string, network?: string }): blit.CanBus`: Opens a CAN bus, its frames decoded by a DBC or KCD file ([CAN](hardware-tests.md#can)).
- `blit.hardware.usb_power(port: string|{ on: string[], off: string[] }, on: boolean)`: Switches a port of a USB hub that can ([USB power](hardware-tests.md#usb-power)).
- `blit.hardware.test(name: string, opts: { timeout?: integer, boards?: string[] }|fun(t: blit.HardwareTest), fn?: fun(t: blit.HardwareTest))`: Adds a hardware test, in a file named `*.hw.lua` ([Writing a test](hardware-tests.md#writing-a-test)).

### blit.Board

- Its values: `name: string`, `chip: string?`, `port: string?`, `baud: integer`, `elf: string?`, `tool: string?`, `values: table<string, any>`, `bench: table`.
- `:flash(opts?: { force?: boolean, timeout?: integer })`: Flashes its program, unless the board has it already; `force` does so anyway.
- `:serial(opts?: { baud?: integer }): blit.SerialPort`: Opens its serial port.
- `:reset()`: Resets it.
- `:halt()`: Stops its processor.
- `:resume()`: Lets its processor go on.
- `:read(at: integer|string, count?: integer, opts?: { bits?: 8|16|32 }): integer|integer[]`: Reads its memory, at an address or a symbol.
- `:write(at: integer|string, values: integer|integer[], opts?: { bits?: 8|16|32 })`: Writes its memory.
- `:power(): blit.Meter`: Opens the power meter its bench names.
- `:can(): blit.CanBus`: Opens the CAN bus its bench names.
- `:instrument(name: string): blit.Instrument`: Opens an instrument of its bench.
- `:supply(name: string): blit.Supply`: Opens a power supply of its bench.
- `:usb_power(on: boolean)`: Switches the USB port it is on.
- `:power_cycle(ms?: integer)`: Turns its USB port off for so long, and on again.

### blit.HardwareTest

All that `blit.Board` has, and:

- Its values: `board: blit.Board`, `test: string`.
- `:check(ok: any, why?: string): any`: Fails the test unless `ok` is true, and gives it back.
- `:equal(got: any, want: any, what?: string)`: Fails the test unless the two are the same.
- `:limit(name: string, value: number, limits?: { min?: number, max?: number, unit?: string }): boolean`: Notes a figure, and fails the test when it is outside its limits.
- `:skip(why?: string)`: Ends the test as skipped.
- `:log(...: any)`: Writes to the test's log.

### blit.SerialPort

- `:read(n?: integer, opts?: { timeout?: integer }): string?, string?`: Gives `n` bytes, or whatever has come.
- `:line(opts?: { timeout?: integer }): string?, string?`: Gives the next line.
- `:expect(pattern: string, opts?: { timeout?: integer, plain?: boolean }): string, ...`: Reads on until a Lua pattern comes, and gives what it captured or matched.
- `:clear()`: Forgets what came and was not read.
- `:write(bytes: string|number)`: Sends bytes.
- `:lines(to: { dtr?: boolean, rts?: boolean })`: Sets its control lines.
- `:send_break()`: Sends a break.
- `:close()`: Lets go of the port.

### blit.Supply

- Its values: `model: string`, `channels: string[]`.
- `:set(channel: integer|string|nil, to: number|{ volts?: number, amps?: number })`: Sets a channel's volts, and the most amps.
- `:on(channel?: integer|string)`: Turns a channel on.
- `:off(channel?: integer|string)`: Turns a channel off.
- `:is_on(channel?: integer|string): boolean?`: Says whether a channel is on.
- `:measure(channel?: integer|string): { volts: number, amps: number, watts: number }`: Gives what the supply measures.
- `:close()`: Lets go of the supply.

### blit.Rail

- Its values: `name: string`, `supply: blit.Supply`, `channel: string`, `volts: number`, `amps: number?`.
- `:set(to: number|{ volts?: number, amps?: number })`: Sets its volts, and the most amps.
- `:on(to?: number|{ volts?: number, amps?: number })`: Sets it, to the table's first volts and amps unless told, and turns it on.
- `:off()`: Turns it off.
- `:measure(): { volts: number, amps: number, watts: number }`: Gives what its supply measures.

### blit.Rails

- Its values: `[string]: blit.Rail`, `[integer]: blit.Rail`.
- `:off()`: Turns every rail off, the last of the table first.
- `:close()`: Lets go of the supplies.
- `:log(ms: integer, opts?: { every?: number, wave?: boolean }): table<string, { time: blit.Buffer, volts: blit.Buffer, amps: blit.Buffer }>`: Measures every rail for so long; `wave` opens a wave tab of it too.

### blit.Instrument

- `:write(command: string, opts?: { timeout?: integer })`: Sends a command.
- `:query(command: string, opts?: { timeout?: integer }): string`: Sends a command and gives its answer.
- `:number(command: string, opts?: { timeout?: integer }): number`: Sends a command and gives the first number in its answer.
- `:close()`: Lets go of the instrument.

### blit.Measured

- Its values: `mean: number`, `min: number`, `max: number`, `charge: number`, `energy: number`, `seconds: number`, `samples: integer`, `volts: number`, `time: blit.Buffer`, `current: blit.Buffer`.

### blit.Meter

- `:start()`: Starts to measure.
- `:stop(): blit.Measured`: Stops, and gives what was measured since.
- `:measure(ms: integer): blit.Measured`: Measures for so long.
- `:close()`: Lets go of the meter.

### blit.CanFrame

- Its values: `id: integer`, `extended: boolean`, `data: string`, `time: number`, `name: string?`, `values: table<string, number>?`.

### blit.CanBus

- `:send(id: integer|string, data?: string|integer[], opts?: { extended?: boolean })`: Sends a frame: `bus:send(0x123, { 1, 2 })`, or `bus:send("123#0102")`.
- `:read(opts?: { timeout?: integer }): blit.CanFrame?, string?`: Gives the next frame.
- `:expect(want: integer|string|table|(fun(f: blit.CanFrame): any), opts?: { timeout?: integer }): blit.CanFrame`: Waits for a frame: by its id, its message's name, some of its values, or a function.
- `:clear()`: Forgets the frames that came.
- `:close()`: Lets go of the bus.

## blit.async

Functions that wait in straight-line code ([Waiting without callbacks](plugins.md#waiting-without-callbacks)). What waits works only in a task, and with `timeout` gives nil and `"timed out"` when that passes first.

- `blit.async(fn: function, ...): blit.Task`: Runs a function as a task: one that can wait while blit carries on.
- `blit.async.current(): blit.Task?`: The task running now.
- `blit.async.sleep(ms: integer)`: Waits for a time to pass.
- `blit.async.system(argv: string[], opts?: { cwd?: string, stdin?: string, env?: table<string, string>, host?: string, timeout?: integer }): { code: integer, stdout: string, stderr: string }?, string?`: Waits for a program to end, and gives what `blit.system` does.
- `blit.async.file(path: string, opts?: { timeout?: integer, settle?: integer, change?: boolean }): string?, string?`: Waits for a file to be there and to have stopped changing for `settle` milliseconds (100), and gives its path. With `change` it waits for the next change to it.
- `blit.async.event(names: string|string[], opts?: { pattern?: string, timeout?: integer }): table?, string?`: Waits for one of blit's events, and gives what its handler would be given.
- `blit.async.build(name: string, opts?: { timeout?: integer }): { name: string, ok: boolean, status: integer }?, string?`: Runs a task of the Build tab and waits for it to end. nil and why when it did not start.
- `blit.async.all(list: (blit.Task|fun(): any)[], opts?: { timeout?: integer }): any[]?, string?`: Waits for several tasks or functions at once, and gives what each gave, in the list's order. One that fails ends the functions' others.
- `blit.async.wait(start: fun(done: fun(...)): fun()?, opts?: { timeout?: integer }): any`: Waits for anything that takes a function to call: `start(done)` sets it going, and what `done` is called with is given back. A function that `start` returns calls it off.

### blit.Task

- `:cancel(): boolean`: Ends the task where it waits, and calls off what it waited for.
- `:state(): "running"|"done"|"failed"|"cancelled"`: Says how the task stands.
- `:wait(opts?: { timeout?: integer }): any`: Waits for the task to end, and gives what it gave.

## blit.http

Requests to web servers, through `curl` ([Web pages](plugins.md#web-pages)). In a task they wait for the answer; with a function last they call it instead, and give a number that `blit.kill` stops.

- `blit.http.get(url: string, opts?: blit.HttpOptions, fn?: fun(r?: blit.HttpAnswer, why?: string)): blit.HttpAnswer?, string?`: Asks for a page: the answer, or nil and why there is none.
- `blit.http.post(url: string, opts?: blit.HttpOptions, fn?: fun(r?: blit.HttpAnswer, why?: string)): blit.HttpAnswer?, string?`: Sends a `body`, or a value as `json`, and gives the answer.
- `blit.http.request(method: string, url: string, opts?: blit.HttpOptions, fn?: fun(r?: blit.HttpAnswer, why?: string)): blit.HttpAnswer?, string?`: Makes a request with any method.

### blit.HttpOptions

- Its values: `headers: table<string, string>?`, `body: string?`, `json: any`, `timeout: integer?`, `follow: boolean?`, `max_bytes: integer?`.

### blit.HttpAnswer

- Its values: `status: integer`, `ok: boolean`, `url: string`, `headers: table<string, string>`, `body: string`.
- `:json(): any`: The body read as JSON; nil and why when it is not.

## blit.tcp

TCP connections ([TCP connections](plugins.md#tcp-connections)).

- `blit.tcp.connect(host: string, port: integer, opts?: { timeout?: integer }, fn?: fun(conn?: blit.TcpConnection, why?: string)): blit.TcpConnection?, string?`: Connects, or gives nil and why. In a task it waits; with a function last, that is called with the connection.

### blit.TcpConnection

- `:read(what?: integer|"line"|"all", opts?: { timeout?: integer }): string?, string?`: Gives what has come, so many bytes, a line, or everything until the other end closes.
- `:write(bytes: string): boolean?, string?`: Sends bytes, and in a task waits until they have gone.
- `:close()`: Closes the connection.

## blit.setup

What the files of a project, of a machine and a temporary session set up, each taken out whole ([Setups](plugins.md#setups)).

- `blit.setup.list(): { name: string, kind: "machine"|"host"|"project"|"private"|"session", path?: string, keys: integer, commands: integer, handlers: integer, settings: integer }[]`: The setups in effect, the lowest first, and how much each has made.
- `blit.setup.on_leave(fn: fun())`: Calls a function before the calling setup is taken out, as its project is left or its file is run again.

## blit.store

Values kept between runs, each plugin's its own ([Values and tables that are kept](plugins.md#values-and-tables-that-are-kept)).

- `blit.store.get(key: string, default?: any): any`: The value kept under a key, or `default` when there is none.
- `blit.store.set(key: string, value: any)`: Keeps a value under a key.
- `blit.store.delete(key: string): boolean`: Forgets a key. False when it was not there.
- `blit.store.keys(): string[]`: Every key there is.
- `blit.store.clear()`: Forgets every key.
- `blit.store.usage(): { used: integer, limit: integer }`: The bytes the plugin keeps on disk, and the most it may.

## blit.db

SQLite tables of the plugin's own, kept the same way ([Values and tables that are kept](plugins.md#values-and-tables-that-are-kept)).

- `blit.db.exec(sql: string, ...: any): integer, integer`: Runs a statement, with a value for each `?`, and gives the rows it changed and the last one's id.
- `blit.db.query(sql: string, ...: any): table<string, any>[]`: The rows of a query, each a table by its columns' names.
- `blit.db.row(sql: string, ...: any): table<string, any>?`: The first row of a query, or nil.
- `blit.db.columns(sql: string, ...: any): table<string, blit.Buffer>`: A query's numbers as a buffer for each column, for `blit.plot`.
- `blit.db.transaction(fn: fun(...): any, ...: any): any`: Calls a function whose changes are kept all together, or not at all when it fails.

## blit.buffer

Many numbers in little memory ([Buffers of numbers and plots](plugins.md#buffers-of-numbers-and-plots)).

- `blit.buffer.new(type: blit.NumType, of: integer|number[]|string|blit.Buffer): blit.Buffer`: Makes a buffer: so many zeros, a list's numbers, a text's bytes, or another buffer's numbers.
- `blit.buffer.read(path: string, type: blit.NumType, opts?: { offset?: integer, count?: integer }): blit.Buffer?, string?`: Reads a file's numbers, from `offset` bytes in, `count` of them, or gives nil and why.

### blit.NumType

`blit.NumType: "f64"|"f32"|"i8"|"i16"|"i32"|"i64"|"u8"|"u16"|"u32"|"u64"`

### blit.Buffer

- Its values: `[integer]: number`.
- `:type(): blit.NumType`: Gives its numbers' type.
- `:push(...: number|number[]|blit.Buffer): blit.Buffer`: Puts numbers at the end.
- `:fill(value: number, from?: integer, to?: integer): blit.Buffer`: Sets every number, or those from one place to another.
- `:slice(from?: integer, to?: integer): blit.Buffer`: Gives some of its places, not a copy: what is written to one is in the other.
- `:copy(type?: blit.NumType): blit.Buffer`: Gives one of its own, in another type if one is given.
- `:bytes(): string`: Gives its numbers as bytes.
- `:table(from?: integer, to?: integer): number[]`: Gives its numbers as a list.
- `:scale(by: number, add?: number): blit.Buffer`: Multiplies every number, and adds to it.
- `:stats(): { count: integer, min: number, max: number, mean: number, sd: number, sum: number }`: Works out its figures, what is not a number left out.

## blit.pipe

Text or data through a chain of functions and programs, what is saved and pasted too ([Pipes](plugins.md#pipes)).

- `blit.pipe(value: any, ...: blit.PipeStep|string): any`: Puts a value through the steps, one after another, and gives what comes out.
- `blit.pipe.add(pipe: string, step: blit.PipeStep, opts?: { name?: string, order?: number }): integer`: Adds a step to a pipe: `save` and `paste` are blit's own. Its number is for `blit.pipe.remove`.
- `blit.pipe.remove(id: integer): boolean`: Takes a step away. False when it was not there.
- `blit.pipe.run(pipe: string, value: any, ctx?: table): any`: Puts a value through a pipe's steps.
- `blit.pipe.list(pipe?: string): { id: integer, pipe: string, name: string, order: number, plugin: string }[]`: The steps of a pipe, or of every one.
- `blit.pipe.offer(pipe: string, title: string|false, opts?: { to?: "replace"|"tab"|"plot" })`: Offers a pipe in "Pipe the selection to…"; `to` says where what comes out goes.

### blit.PipeStep

`blit.PipeStep: string[]|fun(value: any, ctx: table): any`

## blit.waves

What a wave tab shows of a signal's values ([A wave tab's translators](plugins.md#a-wave-tabs-translators)).

- `blit.waves.translator(name: string, fn: (fun(value: any, signal: { name: string, width: integer }): string|number|nil)|false, opts?: { x?: boolean })`: Adds a way to show values, chosen for a row in the wave tab; `false` takes it away. With `x` it is called for values that are not known too.
- `blit.waves.translators(): string[]`: The names of the translators given.

<!-- The end of what docs/generate.py writes. -->
