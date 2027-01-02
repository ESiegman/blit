# Architecture guide (for agents and new contributors)

A map of the source for anyone, person or coding agent, who has to find
the right file fast and follow the rules CI enforces. It sends you to the
place to look and leaves the detail to [Working on blit](development.md)
and the per-file list in [layout.md](layout.md).

On this page:

- [Hard rules](#hard-rules)
- [The libraries, bottom up](#the-libraries-bottom-up)
- [Inside the editor: App, AppCore and features](#inside-the-editor-app-appcore-and-features)
- [Domains](#domains)
- [Where to find things](#where-to-find-things)
- [How to add common things](#how-to-add-common-things)
- [Threads and background work](#threads-and-background-work)
- [Building and testing](#building-and-testing)
- [CI checks you will hit](#ci-checks-you-will-hit)
- [Code conventions](#code-conventions)
- [Searching the codebase cheaply](#searching-the-codebase-cheaply)

## Hard rules

These are enforced by CI or by the project's owner. Break one and the PR
goes red or gets rejected.

1. **No AI features.** blit is strictly zero-AI: no MCP server, no LLM
   bridge, no Copilot-style completion, nothing that calls a model. Don't
   add one without the owner's explicit approval.
2. **Layers.** A library may include only its own headers and those of
   libraries below it ([the libraries](#the-libraries-bottom-up)).
   They are written in `layers.toml`, which blit checks as you type;
   `.github/ci/layers.py` checks includes against links, and that every
   source sits in its library's folder.
3. **Domains.** Inside the editor (src/app and src/editor), every file
   belongs to exactly one domain and includes only the domains it rests on
   ([Domains](#domains)). `.github/ci/domains.py` checks it.
   `EXCEPTIONS` is empty and should stay empty.
4. **Features don't include app.hpp or appcore.hpp.** A feature's header
   includes, from src/app, only AppCore's interface headers. src/editor
   includes nothing from src/app (apart from the Lua API files listed in
   `APP_IN_EDITOR`).
5. **One place for each dangerous thing** (`.github/ci/greps.py`):
   - Start programs only with `process_start`, `process_run` or
     `process_start_apart` (src/base/process.hpp). No `fork`, `popen`,
     `posix_spawn` or `system` elsewhere.
   - Run a program and collect what it says, here or on another machine,
     with `engine_say` (src/editor/engine.hpp).
   - Make pipes only with `pipe_cloexec` (process.hpp).
   - In src/app, put a feature's work on a worker with `TaskRunner::job`,
     not a thread of its own ([threads](#threads-and-background-work)).
   - Put a file of blit's own for a moment in `private_tmp()`
     (src/core/fsio.hpp), never in `/tmp` itself; on another machine, in
     `private_tmp_on(root)`.
   - Put text on the clipboard, or read it, only with `clip_set`, `clip_put`
     and `clip_get` (`InputAccess`; src/app/appclip.cpp): the history, the
     hand-off at quit and a windowless test's own clipboard are there.
   - Quote for sh only with `sh_quote`, `sh_word` or `sh_join`
     (src/base/shell.hpp).
   - Look for a program with `program_on_path` (blit's PATH) or
     `Lsp::find_program` (also where package managers install), and ask
     whether a file may be run with `is_program` (src/base/paths.hpp).
   - Ask when a file changed with `file_stamp` or `fs_stamp`
     (src/core/fsio.hpp), or `mtime_ns` on a `stat` (src/agentcore/vfs.hpp).
   - Ask a tab what it is through `Doc::kind`, `drawn_over` or
     `has_own_text`, never a chain of `term || md || image ...` checks.
6. **Parse tool output in src/editor, in a pure function** (text in, data
   out), tested by its own `tests/NAME_test.cpp`. The feature in src/app
   just calls it and draws the result.
7. **No warnings.** Linux CI builds with `-DBLIT_WERROR=ON`, and
   `.github/ci/clang.py` recompiles every file of src/ with clang. Any
   warning from either one is red.
8. **docs/layout.md is generated.** Don't edit it by hand. Change a file's
   first comment and run `.github/ci/layout.py build-debug`. CI checks it
   is current, so a new file needs a regenerated layout.md.
9. **Docs must match the code** (`tests/docs_check.py`). Links and anchors
   must resolve, every setting written as blit.opt.NAME must exist in
   src/core/config.cpp, every command-line flag the docs show must be one
   main.cpp accepts, and a command shown next to its command-menu keys must
   be the command those keys run (src/app/appleader.cpp).
   docs/lua.md, init.example.lua and "Every command" in docs/commands.md
   are written by `docs/generate.py` from what the program has: every
   command, setting and Lua function needs a description, and the ctest
   `manualpages` fails without one or when a page is stale. Never edit those
   pages by hand; see [the reference pages](development.md#the-reference-pages).
10. **Agent sources change the agent hash.** Any change in src/agentcore
    (the files in its sources.txt) or src/agent means a new `agents-HASH`
    release. See [CI and releases](development.md#ci-and-releases).
11. **Shaders are compiled ahead of time.** After editing anything in
    shaders/, run `shaders/build.sh` on a Mac with Xcode and commit
    `shaders/gen`. CI runs `shaders/build.sh --check`.
12. **Tests never touch the real world.** No real ssh host (use
    `$BLIT_SSH` and tests/fake-ssh.sh), no real clipboard, no opening
    Finder or other GUI windows (stub `open`, reveal-in-Finder and the
    like). Never skip or quarantine a test to get CI green.

## The libraries, bottom up

Each folder in src/ is one library. Each has its own CMakeLists.txt that
lists its sources one per line, and may use only the folders above it in
this list.

| Folder | Library | What's in it |
|---|---|---|
| src/base | blit_base | JSON, Lua patterns and regex for queries, shell words, strings, paths and programs on PATH, addresses, CSV, starting programs, the main thread's queue, `common.hpp` (u8..i64, `now_ns`) |
| src/agentcore | blit_agentcore | Shared by blit and blit-agent: the piece-tree buffer, finder, fuzzy matching, job queue, vfs, pty, serial, tables, wave readers. Listed in `sources.txt` |
| src/core | blit_core | Editing (editor, Vim, keymap, undo), settings (config), remote files, terminal emulation, profiles, engines with no window. No SDL, no GPU |
| src/view | blit_view | Fonts, shaping (HarfBuzz), the cell grid. Drawing as cells, with no window |
| src/syntax | blit_syntax | tree-sitter grammars and the highlighting worker |
| src/lsp | blit_lsp | Language server client |
| src/archive | blit_archive | Archives read as folders; the filesystems, archives, packed streams and boot images inside other files (nest.hpp) |
| src/sign | blit_sign | Release signatures |
| src/gpu | blit_gpu | GPU interface `gpu.h` (C), Metal (`gpu_metal.m`) and Vulkan (`gpu_vulkan.cpp`), pictures into pixels, the macOS Objective-C |
| src/editor | (the editor) | Each domain's logic: models, parsers, protocols, tab views, the renderer, the Lua API (`luaapi*.cpp`) |
| src/app | (the editor) | `App`, its features (`app*.cpp`), `main.cpp`, AppCore's interfaces |
| src/agent | blit-agent | The remote agent: protocol, program, builds for Linux, Windows and Macs (`build.sh`, `build-in.sh`, `check.sh`, `publish.sh`, `agents.cmake`) |
| src/alloc | blit_alloc | The allocation sampler a profile injects, and the live heap map's record |

The split between src/app and src/editor: files named `app*` (and
`main.cpp`, and AppCore's `*access.hpp` interfaces) go in src/app.
Everything else compiled into the editor goes in src/editor. A
platform-only file (`*_mac`, `*_linux`, `.m`) lives with the library that
uses it.

Other top-level folders: `shaders/` (GLSL plus compiled `gen/`), `tests/`,
`fuzz/`, `bench/`, `third_party/` (vendored, each with a `VERSION` file),
`res/` (the macOS app bundle), `packaging/`, `cmake/`,
`.github/ci/` (the CI scripts named on this page).

## Inside the editor: App, AppCore and features

- **App** (src/app/app.hpp, about 2,600 lines, so grep it rather than
  reading it whole) is the window, input, splits, tabs, documents, Vim,
  the find box, the command list, the frame loop and the session. Its
  methods are spread across the App files listed in `APP` in
  `.github/ci/domains.py` (appsplit.cpp, apptabs.cpp, appstatus.cpp,
  appfx.cpp and others).
- **Features** are classes of their own, such as `UlpFeature` in
  src/app/appulp.hpp. Each owns its state and reaches the rest of blit
  only through the AppCore interfaces its constructor takes. App creates
  them on first use (`App::Features`) and hands each out through an
  accessor named after it (`ulp()`, `esp()`, `git()`...).
- **AppCore** (src/app/appcore.hpp) is made only of narrow interfaces,
  one header each in src/app:
  - core: `BufferAccess`, `PanelHost`, `TaskRunner`, `Status`,
    `Workspace`, `BuildAccess`
  - one per domain: `GitAccess`, `ForgeAccess`, `DebugAccess`,
    `BoardAccess`, `DeviceAccess`, `HdlAccess`, `LspAccess`, `RefactorAccess`,
    `PythonAccess`, `NotebookAccess`, `MatlabAccess`, `ScriptAccess`,
    `DocsAccess`, `TestAccess`, `PerfAccess`, `TermAccess`
  - lent by App's core: `FrameAccess`, `LayoutAccess`, `InputAccess`,
    `SessionAccess`, `ViewAccess`

  App implements them all, and `App::Lent` (src/app/appcore.cpp) lends
  them out.
- **Documents**: `Doc` (src/editor/doc.hpp) is one tab's content. Features
  include doc.hpp without app.hpp.

To pull a feature out of App: its methods become the class's (without
the prefix, so `todos_show` becomes `TodosFeature::show`), its fields
move with it, and it asks AppCore through the fewest interfaces that
cover what it needs. Add a call to AppCore only when a feature truly
needs it, with a comment that says what it does rather than how App does
it.

## Domains

Every editor file is in one domain (`DOMAINS` in `.github/ci/domains.py`,
by file name without its `app` prefix): ui, iface, data, traces, build,
devices, embedded, rules, gpu, perf, python, debug, specs, notebook, matlab, git, tests,
fpga, remote, terminal, forge, docs, notes, pages, views, requests, setup, runs, scripts, lsp,
editor.

- **Logic** (src/editor) may include its own domain and those listed for
  it in `LOGIC_USES`. For example, debug rests on build, devices, gpu and
  python.
- **Features** (src/app) may include all the logic, plus the features of
  the domains in `FEATURE_USES`.
- Both tables are ordered with no cycles. A new include across domains
  means adding an edge there. If the edge would make a cycle, the code you
  are including belongs lower down.
- **A new file must be added to a domain's list in domains.py**, or CI
  fails.

## Where to find things

The best index is [layout.md](layout.md): every module with its first
comment. Grep it before you grep src/:

```bash
grep -i 'serial' docs/layout.md
```

Quick lookup for the most common targets:

| You want | Look in |
|---|---|
| Program start, command-line flags | src/app/main.cpp |
| Main loop, events, window | src/app/app.cpp, app.hpp; wake-ups from threads: src/editor/wake.hpp (`Wake::k...`), handled in `App::handle` |
| Settings (blit.opt.*) defaults and ranges | src/core/config.cpp (the `kPlain` table: `{"diag.slow_ms", &Config::slow_ms, 1, 60000}`; the words one of a few can be: the `Choice`s above it), src/core/config.hpp `struct Config`; what each does: src/core/settingdocs.cpp (init.example.lua is written from it); user docs: docs/plugins.md |
| Settings' layers, the settings screen's overrides.conf, theme and font profiles | `App::all_settings` (src/app/applua.cpp); src/core/overrides.* (the file), profilematch.* (which apply); src/app/appsettings.cpp, appprofiles.cpp |
| Workspaces and perspectives (layouts by name) | src/core/workspacefile.*; src/app/appworkspaces.cpp |
| Files saved by themselves (editor.autosave) | src/app/appautosave.cpp |
| Unsaved text kept for a crash, sessions | src/core/unsaved.* (the files, and which run they are of); `App::snap_save`, `App::snap_restore` (src/app/appsession.cpp) |
| Text a crash left, looked over against the disk; what of it was discarded | src/app/apprecovery.*; src/core/discarded.* |
| A file's past as one list (versions kept, undo states, discarded text) | src/core/filepast.* (the list), `Editor::undo_texts` (src/core/undo.cpp), src/app/apphistory.* (the list and the docked History's), drawn by src/app/appright.cpp |
| Which folders and which of their scripts are trusted | src/editor/trust.*; the box and the message: `App::trust_ask` (src/app/appsession.cpp); a box that asks for one thing says what else it allows: `App::trust_lets`. Before a run configuration's program, arguments or environment run: `BuildAccess::run_config_trusted`; before what a file of the folder's .blit says runs (sim.json, cosim.json, hostlogic.json): `BuildAccess::trusted_to_run` |
| Temporary files | `private_tmp` (src/core/fsio.hpp), this run of blit's own folder; `private_tmp_new` for what must outlive it. On another machine, `Remote::cache`. Never a fixed name in /tmp |
| A command in a terminal tab, and what follows its end | `TaskRunner::run_command`; closed before its end, `ended` is given `TaskRunner::kClosed` (`App::run_closed`) |
| Command menu (the leader key) | src/app/appleader.cpp |
| Command search: every command | `BLIT_COMMANDS` blocks; the list in src/app/appcommands.cpp; per area in src/app/appcommands_*.cpp; what each does, in a sentence: src/app/commanddocs.txt |
| The manual's reference pages (docs/lua.md, init.example.lua, the end of docs/commands.md) | docs/generate.py, from `blit --clean --reference` (src/app/appmanual.cpp) |
| Side panel tabs | `BLIT_PANEL` blocks; src/app/apppanel.cpp |
| Lua API (`blit.*`) | src/editor/luaapi.cpp (top level, blit.opt, blit.ui), src/editor/luaapi_AREA.cpp, `BLIT_LUA` lines; running scripts: src/app/applua.cpp |
| Lua that waits (`blit.async`), `blit.http`, `blit.tcp`, `blit.fs.watch` | src/editor/luaapi_async.cpp: the tasks are Lua there (`kAsyncLua`), over callbacks; new things to wait for need only a function that takes a callback (its `wait`). What stays open for a script (a watch, a connection) is a `ScriptLive` (src/editor/scripthooks.hpp), ended with its plugin. pathwatch.* (files and folders), tcpclient.*, httpask.* (what curl is told, and its answer read) |
| Marks worked out for the lines on screen (`blit.marks`), documents scripts provide (`blit.doc.provide`, `lua://NAME/...`) | src/app/appscriptmarks.* (what is asked about which lines, and all scripts' marks drawn), src/editor/linecache.hpp (what was said of each line, moved by edits), luamarks.hpp (a mark read from Lua), luaapi_marks.cpp; src/app/appscriptdocs.* (load, save and refresh), src/editor/scriptdoc.* (the addresses), `Doc::given`. Anything else blit asks a script for without waiting: `ScriptAccess::script_ask` (a task given a slice of each frame) |
| What scripts keep (`blit.store`, `blit.db`), their numbers (`blit.buffer`, `blit.plot`), pipes (`blit.pipe`) | src/editor/scriptstore.* (a script's own database, on statedb.*'s `StateGuest`: SQL that is not blit's, sandboxed and capped), luapack.* (Lua values as bytes), numbuf.* (numbers shared with their readers, copied when written while read; a plot's series are spans of them), numplot.* (those as a chart, a tab's or a panel's), luabuffer.hpp (a buffer as Lua holds it); luaapi_store.cpp, luaapi_buffer.cpp, luaapi_pipe.cpp; blit's own pipes are run by `App::script_pipe` (src/app/applua.cpp) |
| Scripts debugged in the running window, their events listed | src/editor/luadebug.* (breakpoints, steps, variables on Lua's debug hook; it speaks the Debug Adapter Protocol, so the Debug tab takes it as any debugger: `Dap::start_local`), scripttrace.* (the record and its tab's text); src/app/appscriptdebug.cpp. A stopped script waits in the window's own loop, run from inside its call: `App::script_hold` (src/app/applua.cpp). Whatever calls into Lua goes through `script_call` or asks `script_waits` first |
| Text storage | src/agentcore/buffer.* (piece tree) |
| Cursor, edits, undo | src/core/editor.*, src/app/appundo.cpp |
| The filter language of tables, logs, captures, rank output, command output and recorded runs | src/agentcore/fieldfilter.* (typed text to a tree of tests; a view gives its fields' names as a `FilterNames` and its rows' values to `pass`), commonregex.* (`kFilter`: the patterns). tests/fieldfilter_test.cpp has the same filters over every view |
| Logs: the system's, a file's, JSON lines as a table | src/editor/logread.* (a line's level and time, the systems' own entries), logtable.* (`kLevelKeys`, `kTimeKeys`, `kMessageKeys`: what each logger calls them, a name a row; the filter, the time between two), logrows.* (JSON lines' rows as a table, its columns); src/app/applog.cpp (the tab, followed; JSON lines given to the table tab, `TableFeed` in src/editor/rowtable.hpp; a log a feature has whole, such as a CI job's, shown the same by `PanelHost::log_show`) |
| A regular expression tried: by Python, by each engine | src/editor/regextest.* (Python's, the lines every engine's program prints), regexengines.* (`regex_engines()`: a row an engine, with its program and the scripts that build and run it; where two differ), regexpcre2.cpp (`blit --regex-pcre2`); src/app/apppyimports.cpp, appregexengines.cpp |
| Text in columns: aligning, sequences, sums, tables and matrices by rows and columns | src/editor/aligntext.*, numbercol.*, tableedit.hpp (mdtable.cpp, matrixedit.cpp: how each language writes a matrix is its `MatrixSyntax`), src/app/appcolumns.cpp; the changes made at once: `BufferAccess::front_changes` |
| Test data and lookup tables from a recipe (`table sin(2*pi*i/n) n=256 format=Q1.15`) | src/editor/datagen.* (`kKeys`: what a recipe says, a row each; `kForms`: C, `.mem`, plain; `kPrbs`: the known sequences), numformat.* (the number formats: a value into its bits and back); a formula is src/core/calc.*'s; src/app/appdatagen.cpp |
| A filter from MATLAB or SciPy rounded to a number format, its response before and after, written as C, Verilog or VHDL | src/editor/filterquant.* (sections made of a transfer function, their scale and shifts, the poles, the response; an option is a `Choice`), filterread.* (what the two say of their variables, and which belong together: a program that says the same is a third), filterwrite.* (the source); MATLAB's side is `filter_of` in matlabsession.cpp; src/app/appfilter.cpp |
| A value decoded in the hover and changed in any form (float parts, swapped bytes, times, Base64, JWT) | src/editor/valuedecode.* (pure: `value_decode` gives the hover's rows and the forms, `value_encode` the text for one typed anew; a floating-point format is a row of `kFloats`); src/app/appnumber.cpp |
| A floating-point value bit by bit: its neighbours, steps to another, roundings, a NaN's payload | src/editor/numformat.* (`num_float_*`: on the bits alone, a decimal from its digits), floatscope.* (the tab's page), valuedecode.* (`value_float_*`: what the hovers say of one); src/app/appfloats.cpp (the tab; the literal or the wave's value), `App::float_look` (a hex view's bytes, a register's lane) |
| Bytes as numbers and times, a C struct listed and laid over them, the same in the hex view, the binary inspector and a selection | src/editor/bytevalues.* (pure; the numbers by valuedecode.*, the struct read by src/core/hexrows.*); src/app/apphex.cpp, src/editor/binhex.cpp, src/app/apppipe.cpp draw it |
| The engineering scratchpad (`.calc`): lines worked out with units | src/editor/calcpage.* (a page's lines read and worked out, on src/core/calc.*'s operators and functions), units.* (`kUnits`, `kPrefixes`: what is read; `kShown`: what an answer is shown in and what it is called), calcparts.* (`kFunctions` and `kPresets`: a row each), calcsyntax.cpp (its colours and outline); src/app/appscratchpad.cpp |
| A shell pipeline built step by step | src/editor/pipechain.* (the pipelines of a text), pipereads.cpp (`kCommands`: the commands known to only read, a row each; all others wait to be told to run), pipepage.* (the sh script that runs a step, what an edit leaves standing, the page); src/app/apppipeline.cpp |
| A name's case cycled, text transformed (sorted, escaped, encoded) | src/editor/texttransform.* (the table of transforms: a new one is a row), src/app/apptransform.cpp (what they are of, the list and its diff) |
| Colours in code, the picker | src/editor/colourvalue.* (found, written again as they were written, contrast: a new way to write one is a `ColourForm`), src/app/appcolour.cpp (the bars, the hover, the picker) |
| Symbols by name | src/editor/symbolnames.* (its data, symbolnames/names.z, is made by generate.mjs beside it), src/app/appsymbols.cpp |
| Vim | src/core/vim.* (modes, motions, registers), src/app/appvim.cpp, appvimfeature.cpp (keys on their way in) |
| Structure edits (swap, split, blocks, f-strings), a language's comments, quotes and block words | src/core/structedit.*, codetext.* (`CodeStyle` table); keys in src/core/vim.*, commands in src/app/appshape.cpp |
| Key notation, mappings | src/core/keymap.* |
| Drawing a frame | src/editor/render.*, frame.hpp (plain data); cells: src/view/grid.*; fonts: src/view/font.*, shape.* |
| GPU backends | src/gpu/gpu.h, gpu_metal.m, gpu_vulkan.cpp; shaders/ |
| When frames are drawn (the display's rate, fades, dropped frames) | src/editor/framepace.* (pure), App::pace and motion_step in src/app/app.cpp, the Mac's display link in src/gpu/macapp.m |
| Look and motion | src/app/appfx.cpp, appchrome.cpp, src/editor/look.* |
| Tabs, splits | src/app/apptabs.cpp, appsplit.cpp, src/editor/tabbar.hpp |
| Pasting, the clipboard history, a paste changed for an earlier copy, macros as text | src/core/paste.* (lines re-indented, prompts taken off), src/app/appclip.cpp (`App::paste_other`, over `Editor::retake`), `Vim::on_put` and `Vim::macros` in src/core/vim.*, src/app/appmacros.cpp |
| Bookmarks | src/editor/bookmarks.* (a line found again in a changed text, a place followed through edits, their table in `state.db`), src/app/appbookmarks.cpp (the tab, the commands' work, following open files), appcommands_edit.cpp |
| Layout undo, a split maximized, sizes locked | src/app/applayout.cpp, src/editor/layouthistory.*, src/editor/splittree.* |
| Side panel tabs as tabs (torn off), the reference slot | src/app/appreference.cpp, src/editor/refslot.* (its list, a session's lines) |
| Status bar, start screen, session | src/app/appstatus.cpp, appstart.cpp, appsession.cpp |
| What a project's, a machine's file or a temporary session sets up, taken out whole; a reload that fails | src/editor/scriptsetup.hpp (the rules: who covers whom), src/app/appsetups.cpp (run, run again, left), src/editor/luaapi_setup.cpp (`blit.setup`, whose a function is, Lua's tables put back), `PluginsFeature::plugin_teardown` in src/app/appplugin.cpp |
| What a plugin shows: its picker's previews, plots in its panel, snippets its functions fill in | the picker: `App::script_preview` (src/app/appluaask.cpp), shown by the finder's own preview (`find_preview_given`, appfind.cpp); panels: src/app/appplugin.cpp (rows, `script_panel_plot`), src/editor/panelplots.* (the pictures, made in the background); snippets: `SnippetFeature::fill_in` (src/app/appsnippet.cpp) asks `App::script_snippet`; `ui` in Lua tests: src/editor/luaapi_test.cpp; a sample with all three: examples/plugins/modules |
| Messages, progress (what is under way) | everything that runs, one list: src/base/runningjobs.* (a job says what it is where it starts, by `TaskRunner::job` with `JobFacts`); `App::notify` in src/app/applua.cpp; the status bar's one progress `App::progress_jobs` in appstatus.cpp; the Messages tool window in appright.cpp; a build's [n/m]: src/editor/ninjaprogress.* |
| Line numbers and the gutter's columns | src/app/apptabs.cpp (`gutter_px`, `gutter_layout`: the column of signs only once a file has had one) |
| Finding files and text | src/agentcore/finder.*, fuzzy.*; src/core/findmore.*; src/app/appfind.cpp, appfindfile.cpp |
| Syntax highlighting | src/syntax/syntax.*, grammars.*; a grammar of blit's own: owngrammars.* and its folder there (gccmd/, http/, sql/, each generated by its generate.sh); src/core/highlight.hpp |
| Language servers | src/lsp/lsp.* (client), src/app/applsp.cpp (the UI). A note's cells: src/lsp/lspcells.* (one file for each language, its lines the note's) and `Lsp::Cells` in lsp.cpp; the language at the cursor is `BufferAccess::code_language` |
| Postfix completion (`expr.if`): the templates, a table by language, and how far back the expression goes | src/editor/postfix.*; listed by `LspFeature::comp_items`, one's own from `blit.postfix` |
| Compiler definition files (TableGen, GCC's .md): their definitions, generated code, expansion | src/editor/compdefs.* (what each kind is: a `DefFormat`, one file each: compdefs_tablegen.cpp, compdefs_gccmd.cpp), compdefsask.* (the questions), src/app/appcompdefs.cpp |
| The outline's filter (kinds, visibility by language: a table of rules) | src/editor/symbolfilter.*; drawn by src/app/appright.cpp and appminimap.cpp |
| What a use of a name does (read, written, called), the next of a kind | src/editor/usekind.*; `LspFeature::use_go` in src/app/applsp.cpp |
| A function's exits, lit | `Syntax::ask_exits` (src/syntax/syntax.cpp: the node types, as tables), src/app/appexits.cpp |
| The project's shape (dependencies, matrix, sketch, hotspots), the architecture's rules as one types (`layers.toml`) | src/editor/archmodel.* (what each file depends on: a language is a `Lang` there), archrules.* (the rules, the baseline), archcycles.* (what to cut), archnames.* (what modules show), archlive.* (kept while one types), archpages.* (the reports); src/app/apparch.cpp, apparchrules.cpp; TOML with its lines: src/base/tomllines.* |
| Long refactors followed (`refactors/*.toml`): their steps, what is left of each | src/editor/refactorsteps.* (the plan read, a value of a step written in it, a plan from a name's uses, the tab's lines: pure), refactorcount.* (each step's files searched once, then as they change); src/app/apprefactorsteps.cpp (the tab, the finished step noted, the problems) |
| Git | src/editor/git.* (runs git, parses output), src/app/appgit.cpp, appgitmore.cpp, appcommands_git.cpp; a clone: src/editor/gitclone.*, src/app/appgitclone.cpp; remotes: src/editor/gitremotes.*, src/app/appgitremotes.cpp; patches by mail: src/editor/gitmail.*, src/app/appgitmail.cpp |
| Two texts compared by their lines (git's gutter, a failed test's values, the syntax diff) | src/core/linediff.* (`diff_lines` its runs, `diff_marks` a line each, `line_now` where a line went): the only diff, never a local one |
| Boxes sized by their share, within each other (a treemap) | src/base/squarify.* (`squarify`, `squarify_nested`), under sizemap.cpp, diskuse.cpp and moduleuse.cpp |
| A commit's files, or an image's, as folders that are only to read (`git://`, `fw://`) | src/core/treehost.* (`TreeHost`: a tree of files another kind makes, listed, found, searched and read; `Remote` in remote.cpp answers from one, so what works on another machine's files works on these); src/editor/gittree.*, fwtree.* (a kind each, given to `set_tree_maker` by src/app/appremote.cpp), foldercmp.* (two folders compared); `browse` in appremote.cpp puts one beside the project |
| Staged changes put into the commits they belong to; two versions of a branch compared | src/editor/gitabsorb.* (each change followed back line by line, the commits written again through `git fast-import`: pure but for the git it is given, gitrun.hpp), src/app/appgitabsorb.cpp; src/editor/rangediff.*, src/app/apprangediff.cpp. Several git commands one after another, on git's thread: `GitAccess::git_steps` |
| Jujutsu, in the same tab | src/editor/jj.* (reads what `jj` prints; its undo), run by git.cpp's worker; src/editor/vcs.* (`Vcs`: the words, rows and keys that differ, one class for each version control: what the Git tab and its views ask through) |
| Whether blit's own configuration is committed and pushed | src/editor/configsync.* (in words), src/app/appconfigsync.cpp (looks, off the main thread) |
| Presentation mode: the keys on show, messages held | src/app/appfocus.cpp (`keys_note`, `keys_private`, `message_hold`, `event_asked`), src/editor/keyshow.* (the line of keys) |
| Conflicts merged (git's three versions, a file's own markers), a hunk or a patch edited | src/editor/git.* (`merge3`, `merge_view`), conflictread.*, patchedit.*; src/app/appgit.cpp (`merge_open`), appgithunk.cpp |
| Pull requests, CI, issues | src/editor/forgeread.*, giteaapi.* (parsing), src/app/forgeserver.* (what a server can do), appgithub.cpp, appgitea.cpp (the servers), apppr.cpp, appissues.cpp, appci.cpp (the tabs), forgetab.* (what a pull request's and an issue's share), appgitlab.cpp |
| Terminals | src/core/term.* (xterm parser), src/agentcore/pty.*, src/editor/termtabs.* (the tabs, drawn and typed into), src/editor/termblocks.* (commands folded, filtered, timed), src/editor/shell/ (what marks the commands), src/app/appterm.cpp, appterms.cpp |
| Kernels that outlive blit, the list of them, and what each cell cost | src/agentcore/kernelkeep.* (the process each has, `blit --keep-kernel` or the agent there, its records, the cells it runs when no blit is there; what goes between that and blit over ssh), keepwire.* (the messages, shared with termkeep), treemem.* (the memory of a kernel and all it started); src/editor/kernel.* (`Kernel::rejoin`, a lost connection made again), cellcost.* (how a cost is said, the table); src/app/appkeptkernels.cpp (a file opened: is there one? the list), appnotebook.cpp and appnoterun.cpp (`rejoin`, `keep_up`) |
| Terminals that outlive blit, and the list of them | src/core/termkeep.* (the helper process each has, `blit --keep-terminal`, and what blit says to it: named fields, so versions mix), keptoutput.* (what it wrote last, and the screen before that as bytes), termtabs.* (`TermView::start_kept`); src/app/appterm.cpp (`term_restore`, `terms_stay`), appkept.cpp (the list) |
| Debugger | src/editor/dap.*, debugger.*, debugtext.* (parsing), src/app/appdebug.cpp, appdebugview.cpp |
| Build, run, tasks | src/editor/build.*, cmakeproj.*, buildtargets.* (CMake's and Meson's targets, whose a file is), vscode.*, engine.*; src/app/appbuild.cpp, appcmake.cpp |
| Bazel: targets read from BUILD files, its tests, a compile database from `bazel aquery` | src/editor/bazel.*, bazeltests.*; src/app/appbazel.cpp (asks it, keeps the database) |
| Spack environments | src/editor/spack.* (what the project's environment, projenv.*, runs to activate one; its tasks), src/app/appspack.cpp (the one chosen) |
| A C, C++ or Python file of no project, built and run alone ("Run the file") | src/editor/loosefile.* (the command, by the file's kind), build.cpp (`loose`), builds.cpp (the file in front) |
| Task runners' files (just, pixi) as the Build tab's tasks | src/editor/taskfiles.* (each runner a reader), TOML by src/base/toml.* |
| What a task needs first, services waited for, tasks run again as files change, clean runs | src/editor/taskplan.* (the order), servicewait.* (whether one answers), taskwatch.* (globs, bursts), cleanenv.* (the copy, its shell script, why it failed); all run by src/editor/builds.cpp (`needs_first`, `chain_step`, `watch_look`, `run_clean`) |
| What makes a build slow (critical path, headers timed, files grown, precompiled headers and unity builds) | src/editor/ninjalog.* (Ninja's log and its tools' output), slowbuild.* (the costs and the page; each compiler's precompiled headers and each build system's lines are rows of tables), buildkeep.* and src/core/compiletimes.* (each file's time at each commit), src/app/appslowbuild.cpp (runs Ninja's tools and the compiler) |
| What added `#include` lines cost before they are saved | src/editor/includecost.* (the files each unit reads now and then, the times added up, the page; pure), src/core/compiletimes.* (each file's usual time), src/app/appincludecost.cpp (reads the compile database, the files and the times kept) |
| Tests: what a runner lists and how a run went; a compiler's suites and their failed checks | src/editor/tests.* (the table of runners, a `TestAdapter` for each kind), cpptests.hpp (`kCppTests`: a row a C++ framework, for its lists, its filter and a new project), testresults.* (how each went, kept in `state.db` for the next run), cargotests.*, gotests.* (what it prints: src/core/buildgo.cpp), bazeltests.*, jstests.*; littests.*, dejagnutests.* (a `SuiteKind` too: checkfail.*); src/app/apptest.cpp, apptestchecks.cpp |
| Tests' expected files that changed: found, diffed, accepted or not | src/editor/goldenfiles.*, changepick.* (a page of changes accepted or not one by one, for any files); src/app/apptestgolden.cpp |
| One test run many times (one at a time, at once, under rr): the scripts that run it, its seeds, what each failure said, the finished run it is kept as | src/editor/stressrun.*; src/app/appteststress.*; src/core/failurecause.* (the rule that one cause is one group, a regression's too) |
| A property-based test's failing case: replayed, debugged, written as an example | src/editor/propcase.* (`prop_libraries()`: a row a library, with how its failures are read, replayed and kept; the pytest plugin that has Hypothesis say a case in full); src/app/apptestprops.*, `TestsFeature::property_replay` |
| Tests' fixtures as a graph with their costs | src/editor/fixturegraph.* (a reader for each runner, the diagram tab's page, the pytest plugin that times them); src/app/apptestprops.* |
| Problems from build output | src/core/buildmatch.*, buildscan.hpp and the build*.cpp readers; how far it has got by its own count: src/editor/ninjaprogress.* |
| Remote machines, ssh | src/core/remote.*, src/core/hops.* (containers, pods, jobs' nodes and WSL: a row each), src/core/windowshost.* (Windows machines: the bootstrap, paths both ways), src/app/appremote.cpp, appremotemore.cpp; the agent: src/agent/, its Windows half src/agent/windows/ |
| Profiling | src/core/profile.* (`run_tool`: any profiler run, stopped and read), src/app/appprofile.cpp; names as shown: `short_symbol_name` (src/core/cxxtext.hpp); a tool that is run once and writes a report (Coz, Omniprobe): a `MeasureTool` for src/app/toolreport.*; written for other viewers: src/editor/profwrite.* |
| A Python program's lines, waits, kept objects and cycles | src/editor/pyrun/blit_pyrun.py (runs in the program's Python), pyrun.* (what it writes, read) |
| Commands benchmarked (outliers, noise, the order, against earlier commits) | src/editor/cmdbench.* (pure), cmdbenchrun.cpp (`blit --bench-commands`, which times them), src/app/appcmdbench.cpp; results kept by commit: `VariantFeature::bench_store` in appbenchres.cpp; other tools' results: src/editor/benchres.* |
| Markdown, diagrams | src/editor/markdown.*, diagram.*, flowchart.cpp, sequence.cpp...; raster.*; src/app/appmarkdown.cpp |
| Math drawn (`$...$`) | src/editor/mathdraw.* (TeX in, a picture and its place among the cells out; MicroTeX in third_party/microtex, whose VERSION lists blit's changes); src/editor/markdown.cpp (`MdMathFn`, `MdRun::pic`: its place in a row; its Unicode text where it is not drawn); drawn off the main thread by src/app/appmarkdown.cpp, which the hover asks through `LspAccess::math_at` |
| A diagram language (PlantUML, D2, C4) | src/editor/diagramlang.cpp (the table: fences, files, reader); a reader says its diagrams as Mermaid through diagramsay.hpp; tests/diagrams/ has a file to each kind |
| A feature's diagrams in a tab of their own (diagram tabs: no Markdown page between) | src/editor/diagrampage.hpp (the page a feature makes), diagramtab.* (laid out, a node lit); src/app/appdiagramview.cpp (`PanelHost::open_diagram`) |
| A trace's calls between modules as a sequence diagram | src/editor/tracecalls.* (pure: which module a name says it is of, `call_module`; the calls walked, folded to a page in steps, `Folder`; the diagram written, `Writer`), src/app/apptrace.cpp (`trace_calls_pick`). A trace format gives it a span's `cat` and `place` through `TraceIndex::span_of` |
| A state diagram run and checked, a timing diagram's constraints | src/editor/statemachine.*, timingcheck.* (pure); src/app/appdiagramrun.cpp (the runs, their keys, the texts followed) |
| "Search the documentation": every kind at once | src/editor/docsearch.* (pure: what is typed scored against names and passages on one scale, a project's documents read into sections by their markup, the sources' answers made one list), docsources.* (each source read on a worker and kept: a new one is a `DocFinder` and a `DocSource`); src/app/appdocsearch.cpp (the box, its lanes, what is chosen opened) |
| MATLAB's checker's messages and fixes; calls hinted and completed from `arguments` blocks | src/editor/mlcheck.* (what `mlint` and `checkcode` print, the fixes as text changes, `%#ok`), mlargs.* (a file's functions and classes, which function a call is of, what may be typed there: pure); src/app/appmatlabcode.cpp (the runs, the marks, the project's files read), shown by applsp.cpp through `LspAccess::matlab_names`, `matlab_signature` and `signature_actions` |
| Citations (`[@key]`, .bib files) | src/editor/bibtex.* (the files read, an entry as a reference in each style), citations.* (found in a text, and the text written again as plain Markdown with links and a list, its lines mapped back: the preview and the PDF both draw that); src/app/appcite.cpp (the files found and kept, completion, hover, following) |
| Export to PDF and HTML | src/editor/exportprofile.* (a document's profiles in its front matter, the parts they leave out, templates), dochtml.* (one file of HTML, of one text or of parts), notebookhtml.* (a notebook's cells and outputs as those parts), docpdf.* (Markdown's blocks, mdparse.hpp, as boxes dealt onto pages), pdfwrite.* (the PDF's objects: text, shapes, formulas, pictures, links, the outline; a picture packed: pngwrite.*); src/app/appexport.cpp |
| Pictures pasted or dropped into Markdown | src/editor/picturelink.* (names, links); src/app/apppicturelink.cpp; the clipboard's in appclip.cpp |
| A system of blocks drawn on a canvas (`.blocks`), a diagram saved as a picture | src/editor/sysblocks.* (the text read, checked and edited: pure), sysblocksdraw.cpp (its layout, wires and drawing); src/app/appsyscanvas.cpp (keys and mouse, over the diagram tab); src/editor/diagramsave.* (PNG and SVG), `DiagramViewFeature::save` |
| A system of blocks made into HDL (an AXI interconnect, wrappers, a top module, a C header) | src/editor/axicompose.* (the text and the HDL index in, files out: pure; `kSignals` is what a bus is made of, `kKinds` the types that name one), src/editor/axi/*.v (the crossbar and the bridge to AXI4-Lite, embedded); src/app/appaxicompose.cpp (writes them, puts mistakes in Problems); tests/axi_runs.py simulates and synthesizes two systems |
| Notes (a folder of Markdown notes) | src/editor/notemd.* (one note read: links, tags, tasks, math, callouts, cells), notesdb.* (the SQLite index, its queries), notesindex.* (kept current off the main thread), notefolders.* (several folders: a note's place, `Papers:math/Groups.md`, and what each folder may do), notesall.* (their indexes asked as one), notefiles.* (the notes blit makes and writes in), notelinks.* (which note a link names, names completed, mentions, a move's edits, the tabs' rows), noteshere.* (the notes about where the cursor is: each reason, the rows, what is hidden), notehealth.* (what is wrong in the folder: a kind of problem is a `NoteProblem::Kind`, a way to put one right a `NoteFix::How`), notetemplate.* (templates, the daily notes' days), notecards.* (cards: `Q:` and `A:` lines, their ids, cards.log, which comes next), cardschedule.* (when one comes back: FSRS-6), notetasks.* (tasks by due day or note, what waits for what, one ticked), noteembed.* (a note as it is shown: embeds, pictures), noteresult.* and noteresultread.* (live results: the block, and what is read and kept of a run), noteresultdraw.* (their pictures), noteprops.* (a property: its type, a value typed, one put into the text), notequery.* (a query block read, answered and written out: a name a query knows is a row of `kBuiltins`), notequeryrun.* (it asked of the index), noteoutline.* (headings with properties: the list under one), noteview.* (a query as a table: its lines changed, those kept in Views.md, a cell changed where its note says it), notecells.* (the code of its cells, for the code tools), notelive.* (its lines drawn as they mean, for where it is edited), noteoutput.* (which cells can run, what they gave saved under them, whether it is out of date), celloutput.hpp (how a block says that), notesaid.* (a kernel's outputs as what is saved), notebooknote.* (a Jupyter notebook as a note, and back), celltalk.* (a program that runs cells, whatever its language: shellkernel.*, a shell; nativekernel.*, C and C++ by any compiler, with cellsplit.* and cells/blit_cellhost.c; luakernel.*), jupyterspecs.* (a language's Jupyter kernel), runbook.* (a checklist's steps, and what became of each in a run of it), frontput.* (a key of a front matter written, the rest left as it is), cellslider.* and cellpins.* (a number in a cell's code as a slider; what a cell gave kept to compare: both for notebooks and `# %%` files too), kernelsql.* (a SQL cell read, and which kernel runs it), notelists.* (its lists by the keys); codenotes.* (a comment as a note has it, the link left in the code, and each found from the other by its id); fencewords.hpp (`file=`, `name=` and `uses=` after a fence), noteblocks.* (blocks that include others, and where in the note each line of the code is), literate.* (a note's files against the note: written out, merged, brought back, a line of one in the other); noterepeat.* (the days one that repeats is due), a block's name (`^sampling`) is notemd's `NoteBlock`; noteplan.* (tasks laid out on days and hours, put at another time), noterefile.* (a task or section moved to another note, the links that follow), kanban.* (the project board: TODO comments, tasks and decision records as cards, a move as an edit of the card's line); src/app/appkanban.cpp (that board), appnotes.cpp (the commands), appnotefolders.cpp (the folders open and what is allowed; what runs a program for a file asks `Workspace::may_run`), appnotelinks.cpp (links followed, listed and rewritten, the Links and Tags tabs), appnoteshere.cpp (the Notes tab, in every window), appnotehealth.cpp (the check's tab, its fixes shown through `RefactorAccess`), appnotetasks.cpp (the Tasks tab), appnotelive.cpp (a note shown finished as it is edited: how many rows its lines take, through `LineLook` in wrap.hpp, and what is on them, through `GridShown` in grid.hpp), appliterate.cpp (a note's code written to its files and brought back, `App::build_found`'s problems led to the note), appnoterun.cpp (cells run: a kernel for each language, kernel.* of the notebooks), appnotenotebook.cpp (notebooks imported and exported), apprunbook.cpp (a runbook's run: one step at a time, through `NoteRunFeature::run_lines`), appcellslider.cpp and appcellpins.cpp (sliders and pins, in every kind of file with cells: `PinCell`), appcellinput.cpp (the box a cell that asks for a line has under it), appnoteresults.cpp (live results watched, put in, frozen), appnoteprops.cpp (a note's properties as fields), appnotequeries.cpp (the queries on show, asked again as notes change; mistakes underlined), appnotetable.cpp and appnotetableview.cpp (notes as a table: its keys and cells; painted, the mouse). appcodenotes.cpp (comments moved to notes, the signs beside them). appnotecards.cpp (the review, a page of `MarkdownFeature::page`). appnoteplan.cpp (the time grid), appnotemove.cpp (moving and archiving; any change to notes undone as one). The Notes window (`blit --notes`) is a blit of its own: `App::notes_begin` in appstart.cpp, `Workspace::notes_window` |
| Requirements (blocks named `^REQ-7`), the code and tests that cite them | src/editor/reqtrace.* (ids found in comments, by codetext.hpp's table of languages; `kInline`: languages whose tests are in the file they test, a row each; the report), `NotesDb::coded`; src/app/appreqtrace.cpp |
| Pictures, PDFs | src/gpu/picture.h, picture_mac.m, picture_linux.cpp; src/app/appimage.cpp, apppdf.cpp; src/editor/pdftabs.cpp (the pages: `PdfView::arrange` lays them out, `PdfView::pin` is the one pinned) |
| A PDF's passages in notes, and links to them | src/editor/pdfpassage.* (the link, the passage found again in a page's text, the quote: pure); src/app/apphighlight.cpp (saved, shown, followed: the file found again in the library) |
| Sound files as signals | src/editor/audiofile.* (a WAV or raw samples as numbers: a kind of sample is a row of `kSamples`), audioview.* (the waveform and spectrogram as pixels, the loudest tone: pure), fft.* (the transform, the waves' spectra's too); src/app/appaudio.cpp (the tab, its keys, drawn on a worker) |
| A shader run live in a tab, its inputs changed as it runs | src/editor/shaderlang.* (the languages: the shaders in a file, the text a compiler is given; `shader_tools`: a compiler is a row), shadermake.* (the compilers run), shaderinputs.* (the inputs: starts and ranges from the text, their bytes: pure), shaderbox.* (the program it is drawn in, `blit --shader-run`: what it is asked, and ending it when it hangs), shaderrun.cpp (that program); src/gpu/shadergpu.h (drawing one: shader_metal.m, shader_vulkan.cpp), spirvread.* (what SPIR-V wants given to it: pure); src/app/appshader.cpp (the tab); tests/shaders/make.sh writes the tests' compiled ones |
| How a file is compiled, for every view that compiles it | src/app/appfilecompile.* (`file_compile`: the command, the compiler in a build of your own in place of its own, the options set for the file; a new view asks it, and puts `FileCompile::note` in its heading), src/editor/ircompilers.* (`compiler_builds`, `own_compilers`: what each folder of `blit.opt.compiler.builds` has, and which of them a file is given) |
| Compilers' IRs (LLVM IR, MLIR, GIMPLE, GCC's RTL) in a tab | src/editor/ir.hpp (its first comment says how), ir.cpp, an adapter each in irllvm.cpp, irmlir.cpp, irgimple.cpp and irrtl.cpp (which compilers make them: ircompilers.*); made and shown by src/app/appasm.cpp (`AsmFeature::ir_open`), definitions and uses by src/app/appir.cpp |
| The IR after each of a compiler's passes | src/editor/irpasses.hpp (its first comment says how), irpasses.cpp, a recorder each in irpassesllvm.cpp, irpassesmlir.cpp and irpassesgcc.cpp; the list and the IR beside it: src/app/apppasses.cpp |
| Source, IR and assembly linked, line by line | src/editor/lineplaces.hpp (every place a line of a compiler's output is of, filled in by read_asm and the IRs' adapters), `AsmFeature::asm_marks` (what is lit) and `panes_open` (the three side by side, the assembly by the IR's compiler) in src/app/appasm.cpp |
| An HLS schedule: operations over cycles, what holds each back | src/editor/hlsschedule.* (the one model, `hls_schedule_tools()` with a row a tool, and what holds an operation or a loop, worked out the same way for all); the readers hlsschedvitis.cpp and hlsschedbambu.cpp; hlsschedguess.cpp (C++ lines for a tool that names none); hlsscheddraw.cpp (the diagram tab's page and drawing); src/app/apphls.cpp (the newest run found and read) |
| Loops not vectorized whole, and struct fields that threads share a cache line on, marked at their lines | src/editor/loopreport.* (a compiler is a row of `loop_reporters()`: how it is asked, how its report is read), src/core/remarks.* (Clang's and GCC's optimisation records), src/editor/remarkheat.* (those by a profile's lines), src/editor/cacheshare.* (who uses which field; the lines they share), threadcalls.* (what starts a thread, a task or an interrupt, a row each), src/app/appspeed.cpp (the compiler run, the marks) |
| A program's CPU counters by the group, its roofline, contended cache lines, memory nodes | src/editor/countergroups.* (a tool is a row of `counter_tools()`: LIKWID, perf), src/editor/cpuroof.* (`roof_sources()`: the events that count operations and bytes, a row a kind of CPU) and cpuroofbench.cpp (the C program that measures the ceilings), src/editor/linecontend.* (perf c2c's report, put on structs' fields by DWARF), src/editor/memplace.* (what src/alloc/blit_alloc.c wrote of its blocks' pages); src/app/appcounters.cpp (the commands), `ProfileFeature::measure_run` and `measure` (what the Profile tab's program is, and running something about it) |
| A struct's data layouts compared by the cache lines its loops bring in, and the code converted to one | src/editor/layoutplan.* (the layouts, the count, the page), src/editor/layoutread.* (the struct and the loops, read without a compiler), src/editor/layoutedit.* (the edits), src/editor/codetokens.*, src/app/appdatalayout.cpp; tests/datalayout/bench.py holds the count against cachegrind |
| An IR's control flow, dominator tree and calls, drawn | what each adapter says of its functions (`IrText::functions` in src/editor/ir.hpp); src/editor/irgraph.* (dominators, the diagram tab's page), graphfold.* (large graphs split into groups, any feature's); src/app/appirgraph.cpp (the commands, drawn again as the IR changes); src/app/appdiagramview.cpp (`marks`: the chosen box's lines lit in the other splits) |
| Compilers' syntax trees (Clang's, GCC's) in a tab | src/editor/syntaxtree.* (the parts adapters share: the source in tokens, the tab's text), an adapter each in irclangast.cpp and irgcctree.cpp; shown and linked both ways by `AsmFeature::asm_marks` (src/app/appasm.cpp) |
| C++ written out plainly beside its file | src/editor/cxxexpand.hpp (its first comment says how: the facts a compiler's tree gives, the text written from them, what does not compile taken back), cxxshape.* (statements, lambdas and declarations in the source's tokens), a reader for each compiler in cxxexpandclang.cpp and cxxexpandgcc.cpp (`BLIT_CXX_READER`); src/app/appexpand.cpp (the tab, the compile that checks it) |
| Why a concept or requires failed | src/editor/conceptfail.* (a compiler's notes put on the parts of the constraints they are of: pure); src/app/appconcept.cpp |
| Hardware for scripts, hardware tests | src/editor/luaapi_hardware.cpp (the Lua), hwlink.*, hwgate.hpp, boardcmd.*, usbpower.*, ppk2.*, hwtests.*; src/app/apphwscripts.cpp, apptesthw.cpp |
| The debugger's data views: vector registers, log points as a tab and a plot, the order locks are taken in | src/editor/vecregs.* (`kTypes`: a type of lane a row; which registers there are is the target description's to say), logpoints.*, lockorder.* (`kFunctions`: a function that takes or releases a lock a row; `kArguments`: a processor's argument registers a row); src/app/appdebugdata.cpp shows them. Record a debugger's words for another architecture into tests/vecregs/ |
| Lines that lose precision, and the results they spoil | src/editor/precision.* (`PrecisionReport`, the one report; `precision_checkers()`: a row a checker, with the machines it runs on), a `PrecisionRun` each in precisionherbgrind.cpp and precisionverrou.cpp (what to run next, what it said), precisionview.cpp (the words); src/app/appprecision.cpp (the runs, on the program's machine; the notes after lines). Record a checker again with `blit_precision_test record` into tests/precision/ |
| Races between the CPU and the GPU | src/editor/gpurace.* (`GpuRaceReport`, the one report; `gpu_race_checkers()`: a row a checker; `gpurace_wait`: the missing wait by what the two accesses are), gpuracescab.cpp (Scabbard's report), gpuracerun.cpp (a run's files); src/editor/gpurace/ (what is written into a run's folder: the recorder linked into the program, whose first comment says how it works, its reader of LLVM IR and PTX, and the scripts that build and run); src/app/appgpurace.cpp. Another runtime's functions are one more inclusion of blit_gpurace_calls.inc |
| A notebook's or note's cell debugged; arrays in a running Python looked at and compared | src/editor/celldebug.* (`CellDap`: the Debug tab's requests turned into the kernel's debug protocol and back, a cell's lines into its file's: pure), the helper in kernel.cpp (debugpy in the kernel), src/app/appcelldebug.cpp (one session), over `NotebookAccess::nb_debug`. src/editor/pyarrays.* (the Python that looks, `HOSTS`: a GPU library is a row; the hover's rows, the comparison's page), asked through `NotebookAccess::nb_python` by applsp.cpp and apparraycmp.cpp. Tests: tests/celldebug_test.cpp, pyarrays_test.cpp, tests/drive/cellstops.py with a stand-in debugpy |
| Results in lower precisions; the first step that changes between runs | src/editor/numformat.* (`kFloats`: a float format is a row; its reference is tests/numformats, made by make.py), arrayformats.* (the losses, the page, the script that runs a command in each); src/app/apparraycmp.cpp. src/editor/stepcheck.* (the script of all the runs, its output read, the words), stepcheck/blit_steps.c (loaded into the program: a GPU library shaped as CUDA's runtime is a `RUNTIME` line, another an `Api`); src/app/appstepcheck.cpp |
| MPI programs by rank: output, waiting, a value across them | src/editor/mpilaunch.* (`mpi_launchers()`: a row a launcher, with its options for labels and the environment, and its way of ending; no other file names an MPI), mpioutput.* (labelled lines read back, filtered, as a tab), mpirun/blit_mpiwait.c (the recorder every rank is run with; its file format is at its top), mpiwait.* (records read, cut into steps, who the others waited for), mpiwaitdraw.* (the map), mpivalues.* (a value compared); src/app/appmpi.cpp (runs), appmpimap.cpp (the map's tab), appmpivalues.cpp (over `Debugger::debug_ask_ranks`). Tests: tests/mpiranks_test.cpp, tests/drive/mpiprograms.py with a stand-in MPI in tests/mpi/ |
| Formal specifications: checked, their counterexamples as steps and a diagram | src/editor/spec.hpp (its first comment says how: `SpecReport`, the one report; `spec_checkers()`, a row a checker with the scripts that ask it and the reader of what it says), an adapter each in specquint.cpp, spectla.cpp (TLC, Apalache) and specalloy.cpp, spec.cpp (what they share: values, what changed, the Informal Trace Format), specview.cpp (the tab, the diagram); src/app/appspec.cpp. Record a checker anew with `blit_spec_test script` into tests/specs/said |
| A recorded run (log, trace, waves) held against a specification | src/editor/specrun.hpp (its first comment says how: the steps file, the events, `SpecFollower`, which asks until the first one that does not fit is found), specpath.cpp (the search and its report), `SpecPathWay` of each checker's file (the question, and what the answer says); src/app/appspecrun.cpp. The real answers are in tests/specs/said/run-* |
| Hardware shared, the Devices tab | src/editor/devicedesk.*, devicelist.*; src/app/deviceaccess.hpp, appdevices.cpp |
| Boards shared by a farm | src/editor/farm.* (`farm_kinds()`: a farm's software a row, with its commands and the reader of its answers), farmlabgrid.cpp, farmjumpstarter.cpp; src/app/appfarm.cpp |
| A stop saved as one file and opened elsewhere | src/editor/stoprecord.* (the stop read over DAP), bundlemake.* (what goes in), bundleclean.* (what must not: `BundleCleaner`), bundle.* (the manifest and the page), bundledap.* (`blit --bundle-dap`, the adapter that answers from it); src/archive/elfunpack.*; src/app/appbundle.cpp |
| A board's registers in the source, why it last reset, memory compared | src/editor/regsource.cpp (`kSpellings`: how each vendor's headers and each language spell a register, a row each; the project's macros expanded), resetcause.cpp (`kBuiltIn`: each chip family's reset flags, JSON), memsnap.*; read live beside the live watch by `LivePoller` (debugger.cpp); src/app/appregs.cpp |
| An instruction trace recorded by a chip, the lines it ran | src/editor/itraceunit.cpp (`kBuiltIn`: each chip's trace unit and the steps that set it going, JSON), itrace.cpp (`it_formats`: a row a trace format), a decoder each (itracemtb, itraceetm, itraceriscv), itraceinsn.cpp (which instructions branch, a row an architecture), itracelist.cpp (as text); src/app/appitrace.cpp |
| An RTOS's tasks and queues, at a stop and live | src/core/rtos.* (the layouts asked of gdb, a walk per kernel over memory read in blocks, `RtosLive`, each task's share of the CPU); src/app/apprtos.cpp. Anything else read again and again while a board runs is a `LiveJob` (src/editor/livewatch.hpp) given to `DebugAccess::board_live_job` |
| The live heap map | src/alloc/blit_heapmap.c (in the program: every block and arena into a file it shares, src/base/heapshare.h), src/editor/heapfile.* (that file, read while it is written), heaptarget.* (a board's allocators, a table: how each is recognised and walked), heapmap.* (blocks into holes, fragmentation, what keeps growing), heapdraw.* (the picture), heapkept.* (a map as a file, two compared), src/app/appheapmap.*, appheapkept.* (a run's maps kept, and by the next blit where one ended first). A new allocator is a row of `heap_allocators()` and its layout in the gdb script |
| What a board's stream lost | src/editor/streamloss.* (its first comment says the ways it is known; a logger's line is a row of `kDropLines`), noted by `LinkTab::lose` (linktab.cpp); the RTT ring looked at by apprtt.cpp; the tab: src/app/appstreamhealth.cpp |
| Packet captures (pcap, pcapng): packets, fields, filter, conversations | src/editor/pcapfile.* (the two formats; packets found by a worker, read by place), pcapfields.* (each header's fields: a field is a row of `kDefs`, a protocol a reader and a row of `kEtherTypes` or `kIpProtocols`), pcapfilter.*, pcapstream.* (a conversation put in order), pcaptabs.* (the tab); src/app/apppcap.*. tests/captures/make.py makes the samples and what tshark says of them |
| A CAN bus: its databases, J1939, the bits that change, a log replayed | src/editor/can.* (frames, DBC, decoding), cankcd.cpp (KCD: another format is another reader into `CanNetwork`), j1939.* (ids, messages of several frames), canbits.*, canreplay.* (`CanSink`: a way to a bus; `CanPlayer`: each frame at its time); src/app/appcan.cpp, appcanreplay.cpp |
| A chip's interrupt priorities, memory protection and DMA rings | src/editor/chiprules.cpp (`kBuiltIn`: each controller, protection unit and DMA engine described in JSON, no code), chipexpr.* (the expressions in it), chipdesc.* (worked out, asking for what is to be read), chipviews.* (the tabs' text); src/app/appchip.cpp reads the target. Test another on a recording: tests/chip/ |
| What a remote build sends back (`.blit/sync.toml`), flashed from this machine | src/editor/artifactsync.* (the rules, the sums, the copies; `kSumTools`: a row a program that sums files); src/app/appartifacts.cpp (after a task), appflash.cpp (before a flash: `place`, `boards_root()` is where the boards are) |
| Embedded, boards | src/editor/probes.* (a row a probe, with what differs in it: compare no USB ids elsewhere), flash.* (`openocd_words`), build.hpp (`BuildTask::elf`, `probe_rs_probe`), builds.hpp (`built_firmware`; `built_under` in core/fsio.hpp), boards.*, rtt.*, svd.*; src/app/appflash.cpp, appserial.cpp, apprtt.cpp, appesp.cpp |
| Zephyr's builds, runners and boards; the board another tool's project names | src/editor/zephyrproj.* (pure: its files, `zephyr_runners_known`, a row a west runner), buildzephyr.cpp (the tasks), boardfind.* (`board_finders`: a row a kind of project); `probes_for` in probes.* (which probe goes with a board), asked by src/app/appprobe.cpp |
| A board's core dump opened in the debugger | src/core/dumpimage.* (`dump_formats`: a row a kind of dump; `dump_machines`: gdb's register numbers), dumpserver.* (the dump served to gdb: `blit --dump-server`), crashscan.* (one kept out of a terminal's output); `Debugger::debug_dump` |
| A chip's memory map (.memmap): regions and sections laid out and drawn, its linker script and C header written, a script read back in | src/editor/memmap.* (its first comment says the text's lines; what differs by processor is a row of `memmap_targets`), memmapld.cpp (a script read), memmapdraw.cpp (the picture, a diagram kind); src/app/appmemmap.cpp (the commands, the picture's keys) |
| A model of queues (.queues): throughput, latency and the full queue, by formula or simulated, a measured run beside it | src/editor/queuemodel.* (its first comment says the text's lines; the formulas), queuesim.cpp (the simulation), queuepage.cpp (the picture and lists, a diagram language), queuemeasure.* (`QueueMeasured`, the one form of a run; a reader a kind: queuewaves.cpp, queuetrace.cpp); src/app/appqueues.cpp (the commands, the worker, the runs to choose from: `runs`) |
| A program, library, object file, archive, firmware image or linker map looked into: the binary inspector | src/editor/binfile.* (`BinFile`, the one model; `bin_formats`: a row a format), a reader a format (binelf.cpp, binmacho.cpp, binarchive.cpp, binimage.cpp, binnested.cpp); bininspect.* (`bin_tabs`: a row a tab, a `BinTab` in a file of its own: bintabs.cpp, binhex.cpp, binsymbols.cpp, binsizes.cpp, bincode.cpp, bincompare.cpp, bindebug.cpp; they know no format and no window, so tests/bininspect_test.cpp runs them); binbreak.* (every byte given to its section, source, symbol, template); bindiff.* (`bin_diff`: the one comparison of two builds, which the Compare tab, the hex diff and `blit --diff` show), binmoved.* (`BinSame`: whether a symbol differs in more than addresses that moved; `kProcessors`: a row a processor); src/app/appbinary.cpp (the window's side: opening, keys, the strip and the treemap painted), appbinsize.cpp (a board's sizes) |
| An earlier build of a program, chosen in one way for every tab that compares two | src/editor/keptbuilds.* (`KeptBuild`: each build's program and map at its commit, under a limit; the maps kept before), sourcegit.* (git asked which commit a run's sources were); src/app/appbinearlier.cpp (what each build made kept, the one list, a commit built in a clone), which a tab asks with `BinHost::earlier` and is answered in `BinTab::against` |
| A library's ABI against an older build: what breaks, at its line | src/editor/binabi.* (`AbiReport`, the one report; `abi_checkers`: a row a checker, each with how it is run and its readers: binabigail.cpp, binabicc.cpp; `abi_check` runs one), binabitab.cpp (the inspector's tab), binabicommit.cpp (how an earlier commit is built, in a clone); src/app/appbinabi.cpp (the commands) |
| The code checked against rules: a project's own, CERT C and C++, and what is waived | src/editor/rulecheck.* (`RuleHit`, the one finding; `rule_tools`: a row an engine for rule files, each with its script, reader and waiver comment; the page), certrules.* (CERT's rules in blit's words, `cert_tools`, and the tables from each tool's checks to them), rulewaive.* (the comment put in the source); src/app/apprulecheck.cpp. MISRA C: misra.*, appmisra.cpp |
| The findings a project accepts, from every checker, each with its reason | src/editor/accepted.* (`.blit/accepted.txt` and the three files before it: one reader, `accepted_matches`, and `AcceptedLooks`, where each check says what its last run matched), acceptedmarks.* (the marks other tools read: `.vlt`, suppressions, `NOLINT`); src/app/appaccepted.* (the page, the move, the reason and for whom asked). A new checker calls `accepted_looks().put` once it has run and then `accepted_tell` |
| What functions ask of their callers (contracts, locks, threads, errors), and the calls that break it | src/editor/contracts.* (the model, the page, the problems), contractread.cpp (a file read on its own: tables of annotations and assertions, the words of comments), contractcheck.cpp (the project's files merged; each body walked with the locks held in it, and a missing one looked for in the callers), contractexpr.* (a condition weighed with what a call passes), threadcalls.* (the calls and types that take locks, a row each); src/app/appcontracts.cpp |
| A program's debug information: types, variables, functions, line tables, and which source file added which bytes | src/core/dwarf.* (the primitives of DWARF 2 to 5: `dwarf::Reader`, which src/core/addrsrc.* looks addresses up with too), src/editor/debuginfo.* (`DebugInfo`, all of it read once), debugshare.* (each section cut by who added what), debugsplit.* (`.dwo` files joined in), dwarfwords.* (registers and location expressions in words) |
| What a C++ compiler lays out: coroutine frames, virtual tables, what exceptions add | src/editor/cxxobject.* (the one command that compiles the file and prints its object, and the tables made of it), coroframe.* (`kFrames`: a row a compiler's frame type; the source says why a variable is kept), vtables.* (the class asked of the compiler by one derived from it), excost.* (`kUnwind`: a row a way unwinding is written), objcode.* (an object's code from an objdump; `kJumps`: a row a processor), `BinFile::refs` (binfile.hpp); src/app/appcxxlayout.cpp |
| What is inside a file, down to a nested image's files | src/archive/nest.* (`nest_kinds`: a row a kind, a `NestKind` in a file for each or a few alike: nestsquashfs.cpp, nestfat.cpp, nestboot.cpp and others; each opens as an `Archive`), unpack.* (`packings`: a row a packing), unpacklzma.cpp; src/editor/bincontents.cpp (the tab); fixtures the real tools made and their recipe: tests/nest |
| CRCs, sums and hashes, and those stored in a file | src/editor/checksum.* (`check_kinds`: a CRC is a line of settings), storedcheck.cpp (`kFormats`: a function a format, and the search), binchecks.cpp (the tab) |
| The parts list (SBOM) | src/editor/partslist.* (`kTexts`, `kNames`, `kArchives`: what each library is known by), partspackages.cpp (`kDatabases`: package databases), partsexport.cpp (SPDX, CycloneDX), binparts.cpp (the tab) |
| A device's images over SMP: listed, sent, tried, confirmed, rolled back | src/editor/smp.* (the messages and the serial line's packets), cbor.*, smpsession.* (one step after another; opens nothing, so a test gives it a device: tests/smp_test.cpp), blehelper.* (the Bluetooth helper, shared with appble.cpp); src/app/appdeviceupdate.cpp |
| A crash dump in a board's flash: read off it, said when it holds one | src/core/dumpflash.* (`flash_dump_kinds`: a row a way firmware lays one out), dumpesp.* (ESP-IDF's, `esp_dump_chips`: a row a chip), src/editor/dumpplace.* (which partition); `board_flash_read` (boardcmd.cpp); src/app/appflashdump.cpp, which hands it to the debugger as any dump file (`dump_formats`, src/core/dumpimage.*) |
| A circuit board: its schematic and layout read and drawn, a signal followed over it, a running KiCad linked | src/editor/kicad.* (the schematic, its sheets), kicadpcb.* (the layout), both into boardsketch.* (`BoardSketch`: what is drawn, lit and clicked; knows no file format); signalchain.* (`ChainSource`: a chip's signals, from any tool, over the nets), fwpins.* (how a firmware names a pin: a rule a spelling), kicadlink.* (`Way`: a way a running KiCad is reached); src/app/appkicad.cpp, appkicadprobe.cpp |
| A devicetree: the final tree and who set each property, its pins, clashes, the schematic's side | src/editor/devicetree.* (the reader, over what the preprocessor gives; compiled trees too), dtfind.cpp (`kFinders`: where a project's trees are, a row each), dtpinrules.cpp (`kBuiltIn`: how each pin controller writes a pin, JSON, no code), dtpins.* (whose each pin is, clashes), dtschematic.*, dtview.*; src/app/appdevicetree.cpp |
| A simulated board and the faults on it (board scripts) | src/editor/simboard.* (a devicetree as Renode's platform), simmodels.cpp (`kProcessors` and the lists after it: what stands for each device, and QEMU's machines, JSON, no code), simscript.* (the script, read), boardrun.* (a script run line by line; opens nothing, so a test gives it a simulator: tests/boardrun_test.cpp), boardsim.* (`sim_kinds`: a row a simulator, and `blit --board-sim`), simrenode.cpp and simqemu.cpp (`BoardDriver`: what a simulator does for a step), simlink.*, boardsim/blit_board.cs (blit's own parts for Renode); src/app/appboardsim.cpp |
| Packets built from named fields and sent, sequences that check the replies | src/editor/packet.* (`.blit/packets.json`, a packet's bytes made and read; its layout is embcheck.hpp's, CRCs in `crc_kinds`), packetrun.* (a sequence, one step after another; opens nothing, so a test gives it a device: tests/packet_test.cpp), packetlink.* (how a link is reached; an SPI adapter is a row of `kSpiWays`); src/app/apppackets.cpp |
| A bus's timing worked out from its clock | src/editor/bustiming.* (`kBuiltIn`: each peripheral's dividers and registers described in JSON, no code; tests/bustiming_test.cpp has the data sheets' tables); src/app/appbustiming.cpp |
| A PLL's settings for a wanted clock | src/editor/clockcalc.* (one solver; every PLL is data in src/editor/clocks/*.json, no code: limits, dividers, registers, the code written; tests/clockcalc_test.cpp has the makers' examples); src/app/appclocks.cpp |
| Pinout cards of connectors and boards | src/editor/pinouts.* (data in src/editor/pinouts/*.json), src/editor/boardpinouts.* (those of project.cpp's FPGA boards); src/app/apppinouts.cpp |
| Flash wear | src/editor/flashwear.* (`wear_formats`: a row a filesystem or wear-levelling layer, flashwearlfs.cpp and flashwearesp.cpp the two there are), flashweardraw.*; `board_flash_save` (boardcmd.cpp: a row a flash tool); src/app/appflashwear.cpp |
| What a flash will hold (bitstream, bootloader, partitions, firmware) and how full the linker's regions are, checked after a build and before a flash | src/editor/flashlayout.* (the model and its checks; names no chip or vendor), flashparts.* (`kBitstreams`: a row a family; `flash_writers`: a row a tool; partitions a build wrote), flashfind.* (`flash_finders`: a row a way a project says it), regionuse.* (a map, a script or a linker's output); src/app/appflashlayout.cpp, asked by appflash.cpp |
| Where an FPGA design was placed, its routing's congestion | src/editor/floorplan.* (`Floorplan`, one device format; `floorplan_formats`: a row a tool's file), floorplannextpnr.cpp, floorplandraw.*; src/app/appfloorplan.cpp |
| A chip flow's run: its stages, a failure's cause, its layout and paths | src/editor/asicflow.* (`AsicFlow`, a row a program: asiclibrelane.cpp, asicorfs.cpp, asicsiliconcompiler.cpp; `FlowRun`, what the views take, which names no program), floorplandef.cpp (DEF, LEF, the router's plan), timingpaths.cpp (OpenSTA); src/app/appasicflow.cpp |
| A vendor's netlist drawn (a checkpoint, EDIF, structural Verilog) | src/editor/vendornet.* (`vendor_netlists`: a row a form of file, all read into `Netlist`), vendornetedif.cpp, vendornetverilog.cpp, netview.* (`NetView`: a module, a path or a cell's surroundings taken out); src/app/appnetlist.cpp |
| What a slice or a concatenation in an HDL source stands for (its bits, fields, constants) | src/editor/bitslice.* (evaluated and drawn; knows no language), a reader a language: bitsliceverilog.cpp, bitslicevhdl.cpp; the declarations and widths: rtlmodel.hpp, rtlwidth.*; src/app/apphdlbits.cpp, said by `LspFeature::bits_said` in the hover |
| A program in a bitstream's block RAM; memory files as rows | src/editor/bram.* (`bram_tools`: each vendor's tool, a row), memtext.* (a memory's text and an ELF as words), rawdisasm.* (words disassembled by the toolchain's objdump: `code_kinds`, a processor a row); src/app/appbram.cpp |
| A design's power with a simulation's activity | src/editor/saif.* (waves written as SAIF), poweractivity.* (`power_tools`: a tool a row, with the script it runs), fpgaresults.* (what it reports); src/app/apppoweract.cpp runs it |
| Formal runs and equivalence checks | src/editor/formal.* (`formal_tools`: a tool a row), eqycheck.* (EQY's results and the difference a trace shows first); src/app/apptest.cpp lists and runs them |
| Where a tool is looked for when it is not on `PATH`, one list for this machine, another one's probe and CMake | src/core/armtools.* (Arm's GCC), matlab.* (`matlab_patterns`); a machine's start for a path in a project there: `remote_start` in src/core/remote.* |
| What each module of an FPGA design uses, and the commit that made it more | src/editor/moduleuse.* (`module_formats`: a tool's file a row; moduleuseyosys.cpp reads yosys's), sourcestate.* (which commit a build's sources were), fpgahistory.* (the builds kept in the project's `state.db`, the trend, the commit to blame), treemapdraw.*, fpgatrenddraw.* (the pictures); src/app/appfpgause.cpp shows them, appfpgakeep.cpp keeps a build |
| A design's registers and its bus: register maps in one address space, transfers said by their registers, C macro to flip-flop and back, a JTAG bus bridge | src/editor/regspace.* (`kFormats`: a row a kind of map; `.blit/registers.json`), wavedecode.* (a bus gives `BusAccess`), regrtl.* (the signals a register is named by), busbridge.* (`kKinds`: a row a bridge); src/app/appbusregs.cpp |
| Whether the register maps, the RTL and the firmware agree: address, reset, width, access, each asked of the module's logic with the bus's address held | src/editor/regagree.* (the page), regagreertl.cpp (`kBanks`: a row a generator that numbers its banks), regagreefw.cpp (`kEndings`: a row an ending of a constant; `kTypes`, `kWays`: what a type and an accessor let through), rtleval.* (a module's signals as functions of its inputs), bitlogic.* (those functions); src/app/appregagree.cpp |
| What an HDL build reads, and what its constraints cover, drawn | src/editor/srcplan.cpp (`kCommands`: a row a build tool's command), srcgraph.* (the files as one compilation), tclread.* (Tcl worked out, not run), conread.cpp (`kFormats`: a row a constraint format), constraints.* (linked to `cdc_clocks` and the ports), flowpage.* (boxes and arrows as a diagram tab's page); src/app/appdesigngraph.cpp |
| Software for a processor in an FPGA design: its hardware handoff read, a bare-metal project made from it and brought up to date | src/editor/handoff.* (the model; `handoff_kinds`: a row a kind of file, handoffxsa.cpp and handofflitex.cpp the two there are), softcore.* (`soft_cores`: a row a processor with its compilers, startup code and ways to its board; `soft_drivers`: a row a peripheral's driver), softproj.* (the project, and a newer handoff laid over it; pure), psinit.* (ps7_init.tcl as gdb's commands), softproj/ (the code itself, embedded); src/app/apphandoff.cpp |
| Trigger sequences: a capture's trigger as states, tried on a dump, given to an analyser | src/editor/trigseq.* (the text, its checks, a run over samples), trigsamples.* (`kKinds`: how samples are taken from a dump), trigwrite.* (`trig_analysers`: a row an analyser); src/app/apptrig.cpp |
| A simulation with checkpoints: the design's state saved, and a changed design run on from it | src/editor/checkpointdesign.* (the design told from its testbench, and whether a change leaves a checkpoint good; knows no simulator), simcheckpoint.* (`kTools`: a row a simulator; what a run's folder has), src/editor/checkpoint/ (what runs in the simulator, written into each run's folder), vcdsplice.* (two dumps joined, compared); src/app/appcheckpoint.cpp |
| A project's named configurations (`.blit/sim.json`, `cosim.json`, `hostlogic.json`): read, chosen without a change to the file, changed with its comments kept | src/core/namedconfigs.* (`named_load`, `named_edit`; a file's `NamedKind` is beside its reader: `kSimConfigs`, `kCosims`, `kHostLogics`), src/base/jsonedit.* (JSON changed in place); the chooser they share: src/app/configpick.* |
| Every file blit reads from `.blit`: present, absent or broken, its template | src/editor/projectfiles.* (`kKinds`: a row a file, with its reader and its first text); src/app/appprojfiles.cpp |
| Firmware against the simulated design: a bench made for a module's bus, both sides built and run, the debugger and the waves stopped at the same moment | src/editor/cosim.* (`kBuses`: a row a bus; the scripts of a run), src/editor/cosim/ (what runs beside the firmware and in the simulator, written into each run's folder); src/app/appcosim.cpp |
| An application's logic run here, its hardware layer's functions called on a real board | src/editor/hwlayer.* (a header's functions, how each is carried, the C of both sides; knows no processor), hostlogic.* (`.blit/hostlogic.json`, the build), hostlogic/ (what runs on both sides, written into the run's folder and the project), calllink.* (a call's question and answer over a port or a probe), probemem.* (`ProbeMemory`: one a way a server gives a board's memory), probeserver.cpp (`kServers`: a row a tool that serves it), boardcalls.* (the calls made, timed, recorded and replayed); src/app/apphostlogic.cpp |
| The same program on a simulator and on a board, compared | src/editor/simcompare.* (a side's record, what differs, what is left out, the text; knows no simulator and no board), simcomparerun.* (both sides run to their points, `blit --board-compare`), gdbtarget.* (`GdbTarget`: a program stopped, run and read through any gdb server, no gdb needed), gdblink.* (the packets' connection), probeserver.cpp (`kServers`: also how each tool serves gdb and resets); src/app/appsimcompare.cpp |
| Custom instructions: described once, named in every disassembly, their header, their uses, their cycles | src/editor/custominsn.* (`.blit/instructions.json` read, words matched, an objdump's output rewritten), custominsnsets.cpp (`kInsnSets`: an entry an instruction set), insnheader.cpp (C and assembly), insnuse.* (a program gone through), coretrace.* (`known_watches`: a row an interface that shows instructions in a dump); src/app/appcustominsn.cpp |
| RISC-V assembly stepped through on a model core | src/editor/rvinsn.* (`rv_ops`: a row an instruction of RV32I), rvasm.* (the assembler: text in, bytes out), rvcore.* (the registers and memory, each step kept, changes by hand, custom instructions by custominsn.hpp's `InsnModel`), rvtiming.* (the cycles the steps take in five stages, and `RvPredict`: worked out after the steps, so that it cannot change them), rvpage.* (the tab's text and what each place of it is); src/app/apprvplay.cpp; tests/rvcore/make.sh makes the traces it is held against with GCC and QEMU |
| Interrupt latency and bus contention over many runs | src/editor/irqlatency.* (`bus_names`: a row a kind of bus; the core by coretrace.*); src/app/appirqlatency.cpp |
| RTL debugged line by line, in any simulator | src/editor/simstop.* (`sim_stoppers`: a row a simulator, and how it is stopped), simprobe.* (blit's calls put in SystemVerilog, after svpre.*, its preprocessor), simprobevhdl.cpp, simbuild.* (what is built), simdrive.* (`SimDriver`: one a way of stopping), simdap.* (`blit --sim-dap`, the debug adapter), simdbg/ (the calls' other side, in the simulator); src/app/appsimdebug.cpp; wavefollow.* keeps the waves' cursor at the stop, for a co-simulation too |
| Coverage: a simulator's database or report, several runs merged, who reached a bin | src/editor/covdb.* (`kKinds`: a row a database only its vendor's tool opens), svcov.* (the bins, merging; the readers are there and in svcovreport.cpp), covlines.* (the lines that ran); src/app/appsvcov.cpp |
| A regression's assertions against its seeds, never-triggered ones marked | src/editor/svchecks.* (`kReaders`: a row a way results are written: a simulator's report, OSVVM's, UVVM's), svtrigger.* (covers put beside the assertions, for a simulator that counts none itself), svmatrix.* (the grid; a folder of results as jobs), svconfig.* (`sim_count_options` and the run lines ask for the counts); src/app/appsvmatrix.cpp |
| Languages that write Verilog (Veryl, Amaranth, SpinalHDL) | src/editor/hdlgen.* (`hdl_frontends`: a row a language; `HdlOrigins`: the generated Verilog and its sources, both ways), a reader a language: hdlgenveryl.cpp, hdlgenamaranth.cpp, hdlgenspinal.cpp; their tasks: hdlbuild.*; their output: src/core/buildhdlgen.cpp; in the editor: src/app/apphdlgen.cpp |
| HDL, FPGA | src/app/apphdl*.cpp, appfpga*.cpp, appila.cpp, apptiming.cpp; parsing: src/editor/hdl*.* |
| GPU code beside its source, any vendor | src/editor/gpucode.hpp (`GpuVendor`: its first comment says how to add one), an adapter each in gpuamd.cpp, gpunvidia.cpp, gpumetal.cpp and gpuspirv.cpp; made by src/app/appasm.cpp, shown by appisa.cpp |
| Deadlocks, spills and divergence in GPU kernels | src/editor/gpuflow.* (its header: `GpuStep`, what an adapter says of one instruction), gpuamdflow.cpp and gpunvidiaflow.cpp (AMD's and NVIDIA's); listed by src/app/appkernelcheck.cpp, marked by appisa.cpp |
| Graphics captures (RenderDoc) | src/editor/gfxcapture.* and gfxxml.cpp (a file's calls and their parameters; src/editor/gfx/calls.z says what each call of an API has, written by gfx/generate.py), gfxframe.* (draws, passes, resources, the state at an event: a call's part in it is a row of `kRules`), gfxpicture.* (formats by name, contents as pixels), gfxpage.* (lines opened and shut); src/app/appgraphics.cpp (the Capture and State tabs) |
| GPU graphs (CUDA, HIP, SYCL) and command buffers (Vulkan, Direct3D 12) as diagrams | src/editor/gpugraph.* (`GpuGraph`, the one format, and its page: order, longest chain, arrows others say; nothing in it names an API), gpugraphdot.cpp (each API's DOT read into it, over src/core/dot.*), gfxcommands.* (a frame's barriers, semaphores and the like: a call that orders work is a row of `kSyncs`), graphfold.*; src/app/appgraphics.cpp (`graph`, `commands`), appdiagramview.cpp (`file_page`: a .dot in front) |
| A GPU's kernels and copies on a trace's timeline, from any of rocprofv3's formats | src/editor/gputimeline.hpp (`GpuTimeline`: a reader gives it each kernel and copy) |
| Copies between GPUs, and the link each took | src/editor/gpulinks.* (`GpuTraffic`, which a trace's reader fills in: tracensys.cpp, tracerocpd.cpp, tracecsv.cpp; `gpu_links_read`: nvidia-smi's and amd-smi's text; the tracks, the sums, the page); `links_of` in tracerocpd.cpp (whose file or tool is asked); src/app/apptrace.cpp (`trace_traffic`) |
| A machine's GPUs: busy, VRAM, processes | src/editor/gpusample.* (`kMakers`: a row a maker, with the script that asks its tool and the reader of what it said); src/app/appgpu.cpp (the status word), appmachine.cpp (the Machine tab); the GPUs runs see and the kernels a sweep traces: src/editor/gpukit.* (`gpu_visible_vars`, `kTracers`) |
| AMD GPU profiles | src/editor/sqtt.* (a thread trace's tokens: a generation is a table), rgpfile.* (the file, its markers, waves and waits as a trace) |
| A Triton kernel's compile, stage by stage | src/editor/triton.* (`triton_stages()`: a row a stage, with the IR adapter or the GPU's maker that reads it; the cache listed by one script); src/app/apptriton.cpp (its tabs are the IR's and the ISA's); Proton's profiles: src/editor/proton.* |
| AMD's GPUs: names, products, limits, which are part of a processor | src/core/amdgpus.cpp: a new GPU is one row (and a new generation its limits, from the one it is like); the choosers, the occupancy calculator, the figures page, the bank rules and the scripts that pick a GPU all read it |
| GPU tools (ISA, traces) | src/editor/isa.*, gpukit.*; src/app/appisa.cpp, appgpukit.cpp, apptrace.cpp |
| Bank conflicts of a GPU memory access, with no run | src/editor/bankpattern.* (a GPU's banks are a row of its table: how many, how wide, how many lanes at once; the access read from any GPU language's code); asked for and shown by appgpukit.cpp |
| GPU memory and copies over a trace, whoever wrote it | src/editor/gpuuse.hpp (`GpuUse`: allocations, copies, queues and marked ranges, filled by each trace reader), gpuplace.* (the call and range that something came from), gpumemory.* (peaks, holes, what is not freed or keeps growing, the map's blocks), gpucopies.* (copies that ran alone, and why); src/app/apptrace.cpp, appheapmap.cpp (the map). A new kind of trace fills `GpuUse` in its reader and gets all of it |
| Python, notebooks, MATLAB | src/app/apppython.cpp, appnotebook.cpp, appmatlab.cpp |
| What a Python process shows: the Plots tab; Plotly's, Bokeh's and Altair's pictures and live pages | src/app/appplots.cpp (blit_mpl, the hooks, the tab), src/editor/webplots.* (blit_web, the Python module: a class a library, one more in `HOOKS` for another; also run on a notebook's outputs by `NotebookFeature::outputs_page`); tests/drive/pyplots.py with the stand-ins in tests/webplots |
| MATLAB and Octave code read, blit's own checks of it | src/editor/matlabcode.* (a file as a tree: functions, statements, expressions, each with its place), matlabshape.* (each variable's size, as far as the code tells it; a new function's is a row of its tables, a new kind of GPU array a row of `kGpus`), matlabflow.cpp (growth, copies, expansion, the GPU), matlabparfor.cpp, matlabcheck.* (all of them, less the lines' `%#ok`); src/app/appmatlabcheck.cpp. A check's good and bad examples: tests/matlab/checks |
| MATLAB's parallel pool and batch jobs | asked by blit_session's `parallel`, `batch` and `job` (src/editor/matlabsession.cpp), read and laid out by src/editor/matlabparallel.*; src/app/appmatlabjobs.cpp (the tab) |
| Live values beside the code (Python, MATLAB, Octave) | src/app/appproj.cpp (the values' keeping and drawing; Python), appprojlang.hpp (`ProjLanguage`: what a language gives, so a new one is a class of it), appprojmatlab.cpp; for MATLAB and Octave, src/editor/matlive.* (the copy of the code with its calls put in, and what they wrote read back; pure), matlivehelper.cpp (`blit_live.m`, the calls), matliverun.* (`matlive_engines`: a row a program; one kept warm, runs stopped) |
| The home folder (`~`), a program on PATH | src/base/paths.* (`tilde_path`, `from_tilde`, `short_path`, `program_on_path`, `path_with_installs`) |
| Addresses: %XX, `file://`, a web address in a text | src/base/uri.hpp |
| A command line's words | src/base/shell.hpp (`command_words`: a list of arguments, or a compiler's command; `sh_words`, `sh_line`: a line sh runs); a compile database's entry: `db_entry_words` (src/core/cxxtext.hpp) |
| What a program says, collected, here or on another machine | src/editor/engine.hpp (`engine_say`, `engine_script`); a local one with no features: `process_run` (src/base/process.hpp); ended whatever it takes: `process_end` |
| A program talked with while it runs (a kernel, a debug adapter, a Tcl shell) | src/editor/childlink.* (`ChildLink`: its pipes, here or on another machine, and its end); its lines: `LineCut` (src/base/strutil.hpp) |
| A design read by yosys (here or on another machine) | src/editor/hdlyosys.* (`Yosys::netlist`: the passes to run, its netlist or why not) |
| A table whose rows come a block at a time | src/editor/blocktable.* (`BlockTable`: only how rows are asked for and ordered is left to write) |
| Python's values as tables, its variables as a list | src/editor/pyvalue.hpp (`kPyValues`, for every Python blit asks) |
| JSON a person writes (comments, a comma too many) | `json::plain` (src/base/json.hpp), then `json::Doc` |
| HTML's and XML's entities, read and written | src/base/entities.*; HTML as Markdown: src/editor/htmldoc.*; XML as a tree: src/editor/xmltree.* |
| Bytes zlib or gzip packed | src/core/inflate.* (`inflate_to`, `inflate_exact`: never more than a size given); a file of a zip or a tar: src/archive/archive.hpp |
| NumPy's `.npy` | src/core/npy.* (`npy_header`, `npy_write`) |
| A hash (FNV-1a) | src/base/fnv.hpp (what names a file on disk keeps its start) |
| JSON messages behind a `Content-Length` (language servers, debug adapters) | src/base/rpc.* (`FrameReader`, `rpc_frame`; JSON-RPC's and DAP's envelopes) |
| A terminal's escape sequences told from its text | src/base/escapes.* (`without_escapes`, `EscapeScan` for text that comes in pieces) |
| Something fetched from the web for blit itself (a pack, a docset, a table) | src/core/webget.* (`web_get` to a file, whole or not at all; `web_text`): in the network log, nothing left of one that failed |
| Text, code and links to a file's line put into Markdown blit writes | src/base/mdtext.* (`md_escape`, `md_cell`, `md_code_cell`, `md_file_link`, `md_line_link`: any path) |
| A number as C or Verilog writes it | src/core/calc.* (`number_at` in a line, `number_whole` for a word) |
| A diagram painted; its styles' CSS, its tones, the ink on a fill | src/editor/diagram.* (`diagram_raster` and `diagram_scale`; `diagram_css`, `diagram_css_line`, `DiagramTones`, `diagram_ink_on`); whether any colour is dark: src/base/luma.hpp |
| A board's SVD, or its chip's pack's | src/editor/boardsvd.*; for a feature, `DebugAccess::project_svd`, with a session or without |
| A pattern with `*` | a path's: `Finder::glob` (src/agentcore/finder.hpp), as .gitignore has it; a name's: `wild_match` (src/base/strutil.hpp) |
| A program kept from changing the user's files | src/base/confine.* (`confined_argv`: Landlock through `blit --confined` on Linux, sandbox-exec on a Mac; `ConfineAlso`: kept from the network and boards too) |
| A tree of the project to build, change or test in, and to throw away | src/editor/disposable.* (`Disposable`: `pin` the commits, `set_up` each tree, `program` gives what runs in one, confined and with trust checked; `disposables` and `disposable_clean` for those of earlier runs): never a linked worktree, which writes in the project's `.git` |
| Two versions built and tested, and how each ended | src/editor/comparerun.* (`sides_run`: a worker's call; `SideEnd` tells a build that failed from a test that did), src/editor/tests.* (`test_run_end`), src/app/appcomparerun.cpp (the command, the Comparison tab) |
| blit's own state and diagnostics | src/app/appdiag.cpp |
| Files of arrays (NetCDF, HDF5, Zarr): their tree, an array read as it is shown, what its chunks cost | src/editor/arraystore.* (the model: nodes, and a box of cells read), a reader each: netcdf.*, zarrstore.* (chunkcodec.* unpacks its chunks), hdfstore.cpp (h5py); arraytable.* (the tree and the table over any of them), chunkadvice.* (the page `c` opens); tests/arraystore_test.cpp, its files made by tests/arrays/make.py |
| Binary messages as a tree beside their bytes: Protocol Buffers, CBOR, MessagePack, Kaitai Struct's descriptions | src/editor/msgtree.* (`msg_formats`: a row a format; `MsgTree`, which every reader fills and nothing else knows the format of; `MsgPage`, it as a tab's lines), a reader each (msgcbor.cpp, msgpack.cpp, msgproto.cpp with protofile.* for a `.proto`, ksyread.cpp with ksyfile.* and ksyexpr.cpp for a `.ksy`, whose YAML is src/base/yaml.*); src/app/appmessages.cpp (the choice, the two tabs linked through `ViewAccess::hex_light`). fuzz/messages.cpp fuzzes them all |
| Network requests written as text (`.http`), sent, their answers beside them | src/editor/nettext.* (the file read into requests, names and secrets put in: pure; a kind of request is a `NetKind`), nettalk.* (a conversation and an HTTP answer as text, no socket: pure), wsframe.* (a WebSocket's client as bytes), tcpclient.* (TCP, TLS and UDP on a thread), tlsline.* (TLS by libcurl, opened when wanted), httpask.* (curl's); the colours: src/syntax/http/; src/app/appnetpad.cpp (sending, the tab, the keychain) |
| SQL cells, and the data frames kernels share | src/editor/kerneldata.hpp (what a kernel is asked: its frames listed, one written to a buffer, one read from it, a query run, a frame's rows), a file for each language that has data frames: kerneldatapy.cpp, kerneldatar.cpp; kernelsql.* (which kernel runs a query, what is shared first); the buffers' folder: `data_folders` in kernel.cpp's helper; arrowtable.* (an Arrow file read in place as a table, all of its types), arrayvalue.* (a number of any type from its bytes); src/app/appnoterun.cpp (notes), appnotebook.cpp (`%%sql`); one that names a database: appsql.cpp (`cell_run`) |
| SQL files: checked, completed and run on their database, the tables their rows open in | src/editor/sqltext.* (SQL as text: statements, what writes, completion), sqldb.* (a kind of database: `SqlKind`, one file each: sqldb_sqlite.cpp, sqldb_postgres.cpp through psql), sql.* (SQLite itself); src/app/appsql.*, apptable.cpp (`answer`) |
| Getters and setters for a C++ class's fields | src/editor/accessors.* (pure: the class's members read, names and types, where they go), `SigSyncFeature::accessors` (src/app/appsigsync.cpp) |
| Updates: channels, skipped versions, the blit kept to go back to | src/editor/updatekeep.* (pure: versions in order, GitHub's answers read, the sh that swaps and keeps), src/sign/sign.* (signatures), src/app/appupdate.cpp (asking, fetching, `blit --go-back`) |
| What blit keeps (persistent undo, changes to files, the provenance log, the Recent Runs feed) | src/core/statedb.* (a SQLite store: WAL, migrations by `user_version`, caps with the oldest let go, a broken file moved aside, a copy from before a migration for a blit gone back to), src/core/blitstate.* (blit's `state.db` and a project's, their schemas), src/core/keptviews.* (a tab as you left it, by its file and the kind of tab: what it says is waveview.*'s, tablekept.*'s and tracekept.*'s), src/core/runfeed.* (the runs and the numbers kept at each commit, "what changed"), numberchange.* (the one rule for whether a number changed, a kind of number a row: every comparison by commit asks it), runresults.* (the files runs made, under a limit), runfilter.* (the filter of the runs), finishedruns.* (work that is no task's, as a sweep or a check, handed to the feed as it ends, and what runs it again), src/app/appruns.cpp (the Runs tab) |
| The likeliest action first (the command search, the fixes menu, right-click menus) | src/core/actionrank.* (the sums and the words for why; `fix_shape`), src/app/appactionrank.cpp (what is open says of each command what it is for, by its needs; a command its kind of project is opened for is added with `cmds.own_main`). A menu's item says its own: `ContextItem::fit` |
| An answer typed in a question: why it will not do, the line kept open | src/core/askanswer.hpp, `Status::ask`, `ask_again` and `refuse` (src/app/status.hpp), `App::find_give` (src/app/appfind.cpp) |
| Commands run, looked back on (counts, the answers questions had, repeat the last one, why something opened) | src/core/commanduse.*, askhistory.*, openwhy.* (the models, the rows in `state.db`), src/app/appcmduse.cpp (App's side: its first comment says who tells it what) |
| Wrong names and chords in init.lua and plugins, blit's own command list checked | src/core/commandcheck.*; src/app/appcommands.cpp (`keys_conflict_text`, `command_needs_check`) |
| Files copied or moved on this machine as they are, to another disk too; those carried to another machine | src/core/carry.* |
| What the Problems tab and F8 leave out | src/core/problemfilter.*, `App::problem_files` in src/app/apppanel.cpp |
| The one check before a file is written over (whose it is, the question), and its undo | src/core/filewrite.* (looked at, put, what was there kept; the sum in blit's line), src/app/writeaccess.hpp (`WriteAccess`), src/app/appfiletx.cpp (`write_ask`, `write_kept`, `write_files`) |
| Changes to many files at once, undo and redo | src/core/filetx.* (the steps, done all or none, undone, redone), src/app/appfiletx.cpp (kept in `state.db`; the commands) |
| A change to many files looked over before it is made; `#include`s and imports after a file is moved | src/editor/refactorplan.* (an edit as changes with checkboxes, what is ticked, the diff laid out), headermove.* (each language's includes, a table; the edits a move needs), doclinks.* (the same for links in Markdown and HTML), src/app/apprefactor.cpp (the tab, the move's worker); `RefactorAccess` lends `refactor_show`, `refactor_offer` and `files_moved` |
| A C or C++ declaration and its definition kept matching: signatures read, paired, carried from one side to the other, the missing one written | src/editor/signatures.* (reading and pairing's types), signatureedit.cpp (pairs, what differs, the edits), src/app/appsigsync.cpp (the files read on a thread, the marks, the commands, Option+Enter's entries through `LspAccess::signature_actions`) |
| A wave tab's rows made by a file of the user's: translators in Python and Lua, a golden model beside the design, setup and hold violations; a run beside the one kept | src/editor/wavescript.* (the line of text, what a translator is asked, the Python that asks it), wavemodel.* (samples taken at the clock, the delay found, the error), timinglog.* (`kSays`: a row for each way a simulator writes a violation), waveline.* (one line's questions, answers and rows), wavecompare.* (two runs: exact, or by wavemodel.* within a tolerance), luaapi_waves.cpp; src/app/appwavescript.cpp runs what is asked |
| One time cursor across tabs (the time bus) | src/editor/timebus.* (clocks mapped and fitted, counters unwrapped, the shared cursor; its first comment says how a new source joins), src/app/apptimebus.cpp (each frame's sync of the wave, trace and log tabs, the commands); `ViewAccess::time_bus` lends it |
| Bench instruments by their descriptions: a scope's traces as waves, supply rails | src/editor/instrument.* (`kKnown`: a make is an entry of JSON; the formulas; `InstrumentTalk` says a description's commands over scpi.hpp's link and asks the gate before each), scopetrace.* (a capture, thinned, as a dump), supplyrails.* (the table, a supply, the log); src/app/apposcilloscope.cpp and apprails.cpp (borrowed from the desk, on a thread each). Simulated instruments of each make: tests/drive/instruments.py |
| Sleep, wakes and battery life | src/editor/powertrace.* (a current from any meter's VCD or CSV, by its names and units: no meter is named), powerlife.* (the level between asleep and awake, a log's lines and the inputs put to their wakes, the battery's sum, the page and the waves; `.blit/power.json`); src/app/apppower.cpp runs it on a worker |
| Every call on a timeline (uftrace, magic-trace) | src/editor/tracecpu.hpp (what a reader is given; another recorder is a reader more), traceuftrace.cpp, tracefxt.cpp (each format's bytes into a TraceIndex), tracecpufiles.cpp (the files mapped or fetched, a function's line from its program's debug information), traceprofile.cpp (a range of any trace as a profile); tests/tracecpu_test.cpp `speed FILE` times a recording |
| System calls on a timeline (strace, fs_usage, bpftrace) | src/editor/systrace.* (strace's and fs_usage's output read into a trace, bpftrace's JSON lines as numbers, the command lines), src/app/appsystrace.cpp (runs in a terminal, the trace opened at the end, bpftrace's file read as it grows into a plot) |
| Test driver (`--drive`) | src/app/appdrive.cpp; script verbs (`--script`): src/app/appbench.cpp |
| Which line drew a pixel of blit's own window, and which takes its click (Debug builds) | src/view/paintindex.* (a frame's index and its questions, pure), src/editor/paintsite.hpp (the painters' lines), paintnote.hpp (`paint_hit`: a click region told of beside its painting), render.cpp (`note_paint` fills it), src/app/appuiinspect.cpp (the inspector and its overlays); tests/drive/paintinspect.py |
| Soak test: what is measured, leaks planted | src/app/appsoak.cpp; the work and the judge: tests/drive/soaking.py |

A file's first comment says what it is, and often names the files it works
with. Read the first 20 lines before reading further.

## How to add common things

**State to keep between runs.** Not a file of its own: add a table to the
schema in src/core/blitstate.cpp (blit's `state.db`, or a project's), as
a new `StateMigration` with the next version (its `also` moves an old
file's contents in), and a `StateCap` so that it cannot grow without end.
Write it off the main thread (App's `state_run`).

**A change to many files.** Work it out as a `FilesChange`
(src/app/sessionaccess.hpp): the files not open as steps, the open ones with
`tab()`, which asks whether they may be changed. `files_apply` makes it (all
or none), saves the tabs and keeps it, so that "Undo the last change to
files" takes it back. For files on disk alone, `files_do` a `FileTx`
(src/core/filetx.hpp) and `files_undo_keep` it.
To have it looked over first, describe it as an `LspWorkspaceEdit` and give
it to `RefactorAccess::refactor_show`, which does the rest.

**A file written for the user**, under a name they typed or one blit chose:
through `WriteAccess` (src/app/writeaccess.hpp), never `fs_write` with a
question of its own. Make a `FileWrite` (src/core/filewrite.hpp: path, what it
is) and `write_file` it; or `write_ask`, `put` it on a worker and `write_kept`.
A text blit makes has a line "Written by blit from …" and goes through
`write_files` as `FileWrite::generated`, which seals it.

**A command.** Add a line to the `BLIT_COMMANDS(Area, N)` block of its
area: in App's file for that area, or in src/app/appcommands_AREA.cpp for a
feature of its own (which can't include app.hpp). Use `cmds.own(name,
keys, fn)` when App handles the keys, `cmds.sent(name, keys)` when another
part of blit already handles them, and `cmds.in_cells`, `cmds.in_term` or
`cmds.tab` for a cell's, a terminal's or a panel tab's command. Set
`.needs` and `.state` on what it returns, and add `cmds.renamed(old,
new)` when you rename one. To give it command-menu keys, edit
src/app/appleader.cpp. Say what it does in src/app/commanddocs.txt
(`Title -- What it does.`, in its alphabetical place) and write [the
reference pages](development.md#the-reference-pages) again. Then run
`tests/drive/run.py keys`, which runs every command from the search.

**A side panel tab.** Add a `BLIT_PANEL(Name, N)` block at the end of its
area's file, filling in `tab.icon` or `tab.mark` and the hooks it needs
(`draw`, `key_first`, `key`, `click`, `wheel`, `gen`...). New tabs go
after Targets (800).

**A Lua function or table.** Add it to its area's `luaL_Reg` table (`kGit`
and the like) in src/editor/luaapi_AREA.cpp. A new table is a
`ScriptApi::Area<...>` specialization plus a `BLIT_LUA(name, N, kTable,
kTableDocs)` line. Its type and what it does go in the area's `LuaDocs`
beside it: lua-language-server is told them, and docs/lua.md is one of [the
reference pages](development.md#the-reference-pages) written from them. How
it is used, with an example, goes in docs/plugins.md.

**A setting.** Add a field to `struct Config` (src/core/config.hpp), a
row in the `kPlain` table in src/core/config.cpp (a number with its range,
one of a few words with its `Choice`, a list with what it should be): the
row checks it, reads it and gives the settings screen its words. Then an
entry in src/core/settingdocs.cpp (the settings screen groups by its headings and
shows its words), and a line in the docs. docs_check.py will then accept
the blit.opt name; init.example.lua is one of [the reference
pages](development.md#the-reference-pages).

**A feature.** Create `src/app/appNAME.hpp` (a class that includes only
`*access.hpp` headers) and `appNAME.cpp`. Put its parsing or logic in
src/editor (a pure function where you can) with
`tests/NAME_test.cpp`. Add both files to their library's CMakeLists.txt,
to a domain in `.github/ci/domains.py`, and to `App::Features` with an
accessor. Register its commands and tab in its area's App file, then
regenerate docs/layout.md.

**A unit test.** Write `tests/NAME_test.cpp` (a program of its own, which
returns non-zero on failure), then add `add_executable`,
`target_link_libraries` (the lowest library it needs) and
`add_test(NAME ...)` in the top CMakeLists.txt, inside the Debug-only
block next to the others.

**A driven test.** Add `test_NAME(t)` functions to `tests/drive/SUITE.py`.
A new suite also needs a `blit_drive_test(SUITE)` line in CMakeLists.txt
(`.github/ci/suites.py` checks every suite is registered). See
[tests/drive/README.md](../tests/drive/README.md) for `t.blit`, scripts,
`layoutdump` and the fakes.

**A format of arrays.** Write a reader in src/editor that gives an
`ArrayStore` (arraystore.hpp): its nodes, any box of an array's cells, and
how much of one is stored. Add a row to `array_formats()` with how its
first bytes are known, and its endings to `data_kind` (datafile.cpp). The
tree, tables, pictures and advice work from that. What a Zarr chunk is
packed with is a row of the table in chunkcodec.cpp.

**A compiler's IR.** Write `src/editor/irNAME.cpp` ending in a
`BLIT_IR(NAME, order, {...})`: how a file of it is known, its text read
(colours, folds, functions, and each name with where it is defined, told
to an `IrReader`; each function's blocks, the ways between them and its
calls, told with `function`, `block`, `way`, `call` and `function_end`, are what its
graphs are drawn from), a compiler's output with each line's source line and its places, and
which compilers make it and how. It is the only file that names that IR or
its compiler: the tab, its commands, colours, folds, outline, definitions,
uses and graphs work from what it says. Give `tests/ir_test.cpp` a real dump of
`tests/ir/sum.cpp`, and `tests/irgraph_test.cpp` one of `tests/ir/flow.cpp`. A compiler's syntax tree is an adapter too, with `tree`
in place of `show`: it reads the compiler's dump into `SyntaxNode`s
(src/editor/syntaxtree.hpp), each with its piece of the source, and is
tested in `tests/syntaxtree_test.cpp`.

**A vendor's GPU code.** One file in src/editor ending in
`BLIT_GPU(name, order, {...})` (gpucode.hpp says each field): which
commands and files are its, the command that makes its code, that code read
into the one text every vendor's has, a program's code taken out, and what
its instructions do. A shading language more is a row of `languages()` in
gpuspirv.cpp. Put a real tool's output for a small source into
`tests/gpu/code`, add it to `kListings` in `tests/gpucode_test.cpp` and look
at what `blit_gpucode_test write` makes of it; the tab's own test is
`tests/drive/gpucode_tab.py`. For its kernels to be checked for deadlocks
and spills, give it a `GpuFlow` (gpuflow.hpp: what each instruction reads,
sets and does to the threads) and its listing of `tests/gpu/flow/checks.hip`
to `tests/gpuflow_test.cpp`.

**Something that uses a probe, a cable, a port or a meter.** Never stop
another feature by name: take `DeviceAccess` and go through the desk
(src/editor/devicedesk.hpp). A command in a terminal tab runs with
`device_run()`; anything else calls `devices().borrow()` with a
`DeviceClaim` (a run configuration's board: `board_claim()`), works once it
has its loan, and `give_back()`s it, saying how the device was left. A
feature that keeps hold of a device registers a `DeviceHolder` in its
constructor: what it holds now, how it lets go, how it takes it back. It
is then in the Devices tab too. A new kind of device is a row of the table
in src/editor/devicelist.cpp (or, for a probe, probes.cpp).

**Something that writes to hardware** (flashes, resets or programs a board,
sends to a port, a bus or an instrument). Start its entry point with
`if (!status_.hardware_armed("flash the board")) return;` (src/app/status.hpp):
a script may do it only while the user has armed hardware for scripts. A
new flasher or probe program goes in src/core/hwtools.cpp's lists, so that
`blit.system` and build tasks run by scripts are checked for it too.

**Running a program from a feature.** Use `TaskRunner` (a terminal tab, a
program on a machine, or work on a worker thread), and in that work
`engine_say` (src/editor/engine.hpp), which gives its exit status and what it
wrote, or why it could not run; a program that keeps running is a `ChildLink`. Underneath, it's always process.hpp.

## Threads and background work

- The **main thread** owns App and everything drawn. Other threads never
  touch App's state.
- **Work that begins and ends** (a program run, a file read, a page laid
  out) goes on a worker with `TaskRunner::job` (src/app/taskrunner.hpp;
  `App::cpp_job` in App's own files): the work returns a function that the
  main thread runs. It needs no thread, lock, list or wake-up of its own.
  `telling_job` is the same for work that says how far it is. The stop
  source it gives back stops that job alone; blit asks all of them to stop
  as it closes and waits for them, so work that can take long hands its stop
  token on (`engine_say`, `fs_run`, `fs_read_whole`).
- **Work where only the newest counts** (what is asked again at each key)
  goes on the shared pool, src/agentcore/jobqueue.hpp: post to your
  feature's lane (`JobLane`). A lane runs its jobs one at a
  time in order, and a new post supersedes queued jobs and cancels the
  running one through its `CancelToken`. Check
  `CancelToken::current`/`if_current` before applying a result, and never
  wait on another job from inside a job.
- **A thread of its own** is only for what goes on for as long as something
  is open: a server's reader, a ticker. `.github/ci/greps.py` lists the files
  that have one. Talk with a program that keeps running through `ChildLink`
  (src/editor/childlink.hpp). While there is nothing to do such a thread
  sleeps: where it waits in `poll`, for ever or until the next thing is due,
  with a `WakePipe` (src/base/wakepipe.hpp) beside what it reads for others
  to wake it.
- **Back to the main thread** from such a thread: `App::main_`
  (src/base/mainqueue.hpp), or a feature's own inbox. Wake-ups are
  `Wake::k...` codes (src/editor/wake.hpp).
- Thread priority hints: src/agentcore/qos.hpp. Thread helpers for code
  that shouldn't include `<thread>`: src/core/threads.*.

## Building and testing

The compiler is GCC 16, with C++26 and SDL3. Tests exist only in a Debug
build. All commands run from the repository root.

```bash
cmake -S . -B build-debug -G Ninja -DCMAKE_CXX_COMPILER=g++-16 -DCMAKE_BUILD_TYPE=Debug -DBLIT_OPTIMIZE_DEBUG=ON -DBLIT_LTO=OFF
cmake --build build-debug 2>&1 | grep -E 'error|warning' | head -40
./build-debug/blit --install-grammar all       # once: grammars the syntax cases need

tests/affected.py build-debug --list           # which tests the change reaches
tests/affected.py build-debug                  # build and run only those
ctest --test-dir build-debug -R '^NAME$' --output-on-failure   # one test
python3 tests/drive/run.py SUITE build-debug/blit -k TEXT      # one driven case
ctest --test-dir build-debug -j8 2>&1 | tail -30                # everything, once, before a PR
```

- Always use `-DBLIT_OPTIMIZE_DEBUG=ON`. An unoptimized build is too slow
  for the suites' timed checks.
- Run only the affected tests while you iterate, then the full suite once
  before opening the PR. Pipe output through `tail` or `grep`.
- Other build options: `-DBLIT_WERROR=ON` (as Linux CI does),
  `-DBLIT_PCH=ON` (faster full builds), `-DBLIT_SANITIZE=ON` (ASan and
  UBSan, in its own build folder).
- Headless runs for checking by hand: `./build-debug/blit --offscreen
  1400x440 --shot out.bmp --script 'key:End;text:hello' file.txt`.
- Linux without GCC 16: use the CI image
  (`.github/ci/linux.Dockerfile`, `.github/ci/linux.sh build`, then
  `linux.sh test 1 1`).

## CI checks you will hit

Run these locally before pushing when your change touches what they check.
Those marked fast need no build and take seconds, so run them as you work.
The rest need the build, and belong at the end, once, with the full suite:

| Script | Checks | Run when |
|---|---|---|
| `.github/ci/layers.py build-debug` | includes respect the library layers; files in the right folder | you add an include or move a file |
| `.github/ci/change.py` (fast) | against main: no command, key, setting or its default, Lua function, command-line option or test is gone that no commit says is meant; no link to a chat session, credential, home folder or word of your own list (below) in a line or a commit message; no link out of the demos; no new or changed picture or binary file that no commit says was looked at; no space at a line's end | before you push |
| `.github/ci/domains.py` (fast) | domain includes; every editor file in exactly one domain | you add a file to src/app or src/editor, or an include |
| `.github/ci/greps.py` (fast) | the one-place rules (programs, pipes, sh quoting, tab kinds), no two flags of an enum with one bit, no test folder made in /tmp itself, no `TODO:` comment or `#if 0` left in src/ | always cheap, just run it |
| `.github/ci/asks.py` (fast) | no question of blit's own has an answer refused by a message: why is returned (`Status::ask`), and the line stays open with it | you ask the user something |
| `.github/ci/layout.py build-debug --check` | docs/layout.md is current | you add a file or change a first comment (drop `--check` to rewrite it) |
| `tests/docs_check.py` (fast) | docs links, settings, flags, command keys | you touch README.md, docs/, settings, flags or leader keys |
| ctest `manualpages` (`docs/generate.py BLIT --check`) | every command, setting and Lua function has a description; docs/lua.md, init.example.lua and docs/commands.md's list are current | you add, rename or describe one (drop `--check` to write the pages) |
| `.github/ci/suites.py` (fast) | every driven suite and tests/NAME_test file is registered in ctest, none is disabled, and no driven test skips before it does anything | you add or change a test |
| `.github/ci/clang.py build-debug` | clang warnings on all of src/ | before a PR with sizeable C++ changes |
| `shaders/build.sh --check` | shaders/gen matches the sources | you touch shaders/ |

The tests workflow (`.github/workflows/tests.yml`) builds and tests on
macOS (4 parts: GitHub runs at most five Macs at once) and Linux (the container, 8 parts). A failing test is retried
once, and a pass on retry is a "flaky" warning, not red. A case skipped
for a tool the Linux image has is red (`BLIT_CI_EXPECT`), and so is a test
that never started. The `macos` and `linux` checks add up what the machines
ran: a test that no machine ran, or two did, is red, and so are parts of
different splits, by tests, times or number of parts
(`.github/ci/whole.py`), and the run's summary names those skipped.

### When something is taken away on purpose

`change.py` cannot tell a mistake from a decision, so say it in a commit of
the branch, a line for each name as the script prints it (`*` stands for
anything):

```
On-purpose: command Show the old thing: Show the new thing does it all
On-purpose: test find:*: the suite is now two, findfile and findtext
```

### What must not be public

`change.py` says the file and line of what it finds and the rule, never the
thing itself: its output goes into a public log. What only you know is
private (your machines' names, people, other projects) it takes from
`.git/info/private-words` in your clone, a word a line, `#` before a
remark. Git never commits that file, and CI has none: run the script before
you push. A home folder in a test or a page is a made-up one that says so by
its name (`/home/me`, `/home/ann`, `/Users/casey`; `MADE_UP_HOMES`).

No script can tell what is to be seen in a screenshot or is in a recording,
a capture or a memory dump, so a new or changed one fails until a commit of
the branch says that somebody looked at it, and what it shows. A link or a
home folder that is meant is said the same way:

```
On-purpose: picture docs/media/a.png: looked at, the demo project only
On-purpose: binary file tests/captures/can.pcap: made by hand, its addresses made up
On-purpose: link in docs/media/demo/README.md: the project's own page
On-purpose: home folder in tests/paths_test.cpp: made up
```

A credential, a link to a session, your home folder and the words of your
list cannot be meant. The pictures of a pull request are not in its files at
the end, so the script does not ask about them: look at each yourself.

### What no script can tell

A reviewer decides these, and a green run says nothing about them: whether a
bug's fix comes with a test that fails without it (try it: put the old source
back, and run the test), whether the tests cover what the change can break,
whether a screenshot looks right, and whether a name taken away should be.

## Code conventions

- `namespace blit`. Use `u8`..`u64`, `i32` and `i64` from
  src/base/common.hpp. Use `now_ns()` for time, not `<chrono>` (it is slow
  to compile).
- Functions and variables are `snake_case`, types are `PascalCase`,
  constants and enumerators are `kName`, and members end in `_`.
- Every file starts with a comment saying what it is (layout.md is built
  from it). Comments say what and why, in plain words. Docs are written
  for users, in plain words and full sentences, with commands in **bold**
  followed by their keys.
- Headers forward-declare rather than include where they can, especially
  AppCore interfaces. Each interface header includes little more than
  standard headers.
- Keep heavy standard headers (`<thread>`, `<chrono>`, `<regex>`) out of
  widely included headers. Build time matters.
- Platform code is split by file (`_mac.m`, `_linux.cpp`), not
  scattered `#ifdef`s, where it is more than a line or two.
- src/core/compat.hpp has stand-ins for the newest compiler features, so
  that clang tools can read the code.
- Vendored code goes in `third_party/NAME/` with a `VERSION` file and an
  entry in THIRD_PARTY_NOTICES.md and `.github/ci/vendored.py`.

## Searching the codebase cheaply

- Start from [layout.md](layout.md) and the [where to find
  things](#where-to-find-things) table, then grep in the one or two
  folders they point to.
- Commands by their user-visible name: `grep -rn '"Show the TODOs"'
  src/app`. Commands are found by their quoted names.
- Settings: `grep -n '"area.name"' src/core/config.cpp`.
- Lua: `grep -n 'BLIT_LUA' src/editor/luaapi*.cpp` lists every table.
- Who uses an interface: `grep -ln 'GitAccess&' src/app`.
- Large files (app.hpp, appcore.cpp, appbench.cpp, luaapi.cpp,
  appleader.cpp, config.cpp) should be read by line range after a grep,
  never whole.
- User-facing behaviour is described in docs/*.md, one page per kind of
  work ([docs/README.md](README.md)). The page often names the source
  file.
