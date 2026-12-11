-- blit's settings, mappings and the rest, in Lua.
--
-- This file lives at ~/.config/blit/init.lua (or under $XDG_CONFIG_HOME).
-- Every setting below is commented out and shows its default: take away
-- the "--" in front and change the value. Saving this file in blit runs it
-- again at once; edits made elsewhere apply the next time a blit window gets
-- focus. A setting that is wrong is reported with its line number, and the
-- default stays.
--
-- `blit --info` prints what blit ended up using. docs/plugins.md, "Scripts and
-- plugins", lists everything else this file can do: mappings, commands,
-- events, timers, programs, boxes, plugins.

---------------------------------------------------------------- the font
-- A family name ("JetBrains Mono") or the path of a font file. It has to be
-- a monospace font. Empty means a monospace font that ships with the system.
-- blit.opt.font.family = ""
-- blit.opt.font.style = "Regular"     -- "Italic", "Medium", "Bold", "Light Italic", ...
--                                     -- (italic and bold tokens use the matching faces of the same family)
-- blit.opt.font.size = 13             -- points
-- blit.opt.font.line_height = 1.0     -- 1.2 adds 20% to the font's own line spacing
-- blit.opt.font.ligatures = false     -- draw -> != => <= and friends joined, if the font can
-- blit.opt.font.features = {}         -- OpenType features, for example { "ss01", "zero" }

---------------------------------------------------------------- the theme
-- Built in: "blit-dark", "blit-light" (the defaults), "rose-pine", "rose-pine-moon",
-- "rose-pine-dawn", "graphite", "paper". One is used while the system is in dark mode, the other
-- while it is in light mode. blit.opt.theme = "NAME" sets both.
-- blit.opt.theme.dark = "blit-dark"
-- blit.opt.theme.light = "blit-light"

-- A theme of your own. Naming a built-in theme changes just the colours
-- listed. Colours are "#rrggbb".
-- blit.opt.themes.mine = {
--   background = "#191724",
--   foreground = "#e0def4",
--   selection = "#403d52",
--   cursor = "#ebbcba",
--   scrollbar = "#6e6a86",
--   -- What a language server reports, by kind, and the popups it fills:
--   error = "#eb6f92",
--   warning = "#f6c177",
--   info = "#9ccfd8",
--   hint = "#c4a7e7",
--   muted = "#6e6a86",        -- quiet text in popups
--   accent = "#ebbcba",       -- matched letters, the argument being typed
--   popup = "#1f1d2e",        -- popup background
--   popup_border = "#524f67",
--   -- The lines down each level of indentation: the first level's colour,
--   -- the second's, and so on, starting over after the last. One to six.
--   guides = { "#786168", "#7c6449", "#546a75", "#66587c", "#244154", "#783f56" },
--   -- How each kind of token is drawn: a colour, "italic", "bold", or
--   -- "regular" (neither), in any combination. The names are the capture
--   -- names of tree-sitter highlight queries. A dotted name takes whatever it
--   -- does not set itself from its parent: "keyword.return" is bold in the
--   -- colour of "keyword". Anything not listed is plain foreground text.
--   syntax = {
--     comment = "#908caa italic",
--     keyword = "#31748f",
--     ["keyword.return"] = "bold",
--     string = "#f6c177",
--     number = "#f6c177",
--     ["function"] = "#ebbcba",
--     type = "#9ccfd8",
--     ["type.builtin"] = "bold",
--     ["variable.parameter"] = "#c4a7e7 italic",
--     operator = "#908caa",
--     punctuation = "#908caa",
--   },
--   -- A terminal's 16 colours, black to white and then the bright ones
--   -- (without them, blit's own):
--   ansi = { "#26233a", "#eb6f92", "#31748f", "#f6c177", "#9ccfd8", "#c4a7e7", "#ebbcba", "#e0def4",
--            "#6e6a86", "#eb6f92", "#31748f", "#f6c177", "#9ccfd8", "#c4a7e7", "#ebbcba", "#e0def4" },
-- }
-- blit.opt.theme = "mine"

---------------------------------------------------------------- syntax colours
-- Code is coloured with tree-sitter when a grammar for the file type is
-- installed. blit fetches and builds grammars itself, from each grammar's
-- own repository on GitHub at a fixed commit, and keeps them under
-- ~/.local/share/blit. Nothing is fetched unless asked for: by
-- `blit --install-grammar NAME` on the command line, or by the two settings
-- below. `blit --grammars` lists the grammars blit knows and which are
-- installed.
-- blit.opt.syntax.install = {}           -- grammars to have installed, e.g. { "cpp", "python" }
-- blit.opt.syntax.auto_install = false   -- true: also fetch the grammar of any file that is opened
-- blit.opt.syntax.enabled = true
-- blit.opt.syntax.max_file_mb = 32       -- larger files stay plain
-- blit.opt.syntax.parser_dirs = {}       -- more folders with grammars, searched first
-- blit.opt.syntax.query_dirs = {}        -- more folders with queries, searched first
-- blit.opt.syntax.italic = true          -- false: nothing is drawn in italics, whatever a theme says
-- blit.opt.syntax.bold = true            -- the same for bold
-- blit.opt.syntax.bracket_colors = true  -- brackets coloured by how deep they are

-- Built in are C, C++ (HIP files too) and Python, and CMake, Make, JSON,
-- TOML, YAML, Markdown, shell scripts and Lua; SystemVerilog, Verilog and
-- Tcl; GLSL, HLSL, WGSL, Slang and Metal; CUDA; assembly, linker scripts,
-- devicetree and Kconfig. Any other language is
-- added here, and so is another revision of a built-in grammar (same name:
-- only what is listed changes). `repo` is "owner/name" on GitHub, `rev` a
-- commit or tag, `path` the folder in the repository that holds
-- src/parser.c when that is not the top, `inherits` the languages whose
-- highlight queries come before its own, `extensions` the file endings that
-- are this language (these win over the built-in ones).
-- blit.opt.syntax.grammars.rust = { repo = "tree-sitter/tree-sitter-rust", rev = "v0.24.2", path = "", inherits = {}, extensions = { "rs" } }
-- blit.opt.syntax.grammars.c = { extensions = { "h" } }   -- .h files as C rather than C++
-- `parser` makes a language another's grammar under its own name (and so
-- with none of that language's servers), `filenames` are whole file names
-- with * and ?, `name` is what the status bar calls the language, and
-- `comment` is what gc comments a line with ("#", or "/* %s */" for both ends).
-- blit.opt.syntax.grammars.ldc = { parser = "c", extensions = { "ld" }, name = "Linker script (C)", comment = "/* %s */" }
-- blit.opt.syntax.grammars.kc = { filenames = { "Kconfig", "*_defconfig" }, comment = "#" }

-- Token styles for every theme at once, written like a theme's syntax table
-- above. A theme's own wins over these. For example, the colours of whatever
-- theme is on, but italic comments and keywords and upright names:
-- blit.opt.syntax.styles = { comment = "italic", keyword = "italic", variable = "regular", property = "regular" }

---------------------------------------------------------------- language servers
-- A language server is started when one for the file type is installed:
-- problems are underlined, completions appear while typing, and resting the
-- mouse on a name describes it. blit knows how to start the servers for the
-- languages it has built in (clangd, pyright, basedpyright, pylsp,
-- neocmakelsp, taplo, lua-language-server, verible, glsl_analyzer,
-- slangd, ...) and looks for them on PATH.
-- `blit --info FILE` says which one it would use.
-- blit.opt.lsp.enabled = true
-- blit.opt.lsp.max_file_mb = 8              -- larger files get no server
-- blit.opt.lsp.completion = true            -- offer completions while typing; Ctrl+Space always asks
-- blit.opt.lsp.inline_diagnostics = true    -- show the problem on the cursor's line in words at its end
-- blit.opt.lsp.hover_ms = 350               -- how long the mouse rests before a description appears
-- blit.opt.lsp.format_on_save = false       -- the server formats a file before it is saved
-- blit.opt.lsp.inlay_hints = false          -- parameter names and deduced types between the characters
-- blit.opt.lsp.semantic_colors = true       -- the server's colours over tree-sitter's
-- blit.opt.lsp.highlight_uses = true        -- mark the other uses of the name under the cursor
-- blit.opt.lsp.reference_counts = true      -- how many references each definition on show has, after its line

-- A server of your own, or changes to a built-in one (same name: only what
-- is listed changes). `languages` are blit's names for file types, the ones
-- `blit --info FILE` shows after "syntax"; a language blit does not have
-- built in is named under blit.opt.syntax.grammars above, with its
-- `extensions`. `roots` are files that mark the top folder of a project.
-- `init_options` and `settings` are JSON, as the server's documentation
-- gives them. `language_id` is the name the server is told a file's
-- language by, where it wants another than blit's: one for every
-- language, or a table by language ({ tsx = "typescriptreact" }).
-- blit.opt.lsp.servers.clangd = { command = { "clangd", "--background-index", "--clang-tidy" }, init_options = '{"fallbackFlags": ["-std=c++23"]}' }
-- blit.opt.lsp.servers["rust-analyzer"] = { command = { "rust-analyzer" }, languages = { "rust" }, roots = { "Cargo.toml", ".git" }, settings = '{"rust-analyzer": {"check": {"command": "clippy"}}}' }
-- blit.opt.lsp.servers.pylsp = { enabled = false }   -- never start this one

---------------------------------------------------------------- git
-- Git's view of the files, by way of the git program: marks beside lines
-- changed since the last commit, and the Git tab of the side panel (commit,
-- push, pull, branches, history, diffs). Blame shows in a file when
-- Cmd+Option+B or the Git tab's Blame turns it on.
-- blit.opt.git.enabled = true
-- blit.opt.git.blame_ignore_revs = true  -- blame passes over the commits the repository's .git-blame-ignore-revs names

---------------------------------------------------------------- snippets
-- Tab after the trigger puts one in; Tab goes on through its stops.
-- blit.snippet("fn", "int ${1:name}(${2:void})\n{\n\t$0\n}", {lang = "cpp", desc = "a function"})
-- blit.snippet("todo", "// TODO($TM_FILENAME_BASE): $0")

---------------------------------------------------------------- debugging
-- blit.opt.debug.inline_values = true  -- while stopped, the values of the variables a line names after its end

---------------------------------------------------------------- Python
-- Each project's Python is its .venv's (or venv's), uv's, the active conda
-- environment's, else python3; one chosen from the status bar is kept for
-- the project. This pins one for every project instead: a path ("~/" for
-- the home folder; "env/bin/python", in the project's folder) or a command.
-- blit.opt.python.interpreter = "~/.pyenv/versions/3.12.4/bin/python"
-- blit.opt.python.autoreload = true  -- a notebook's kernel imports again, before each cell, its folder's modules changed since
-- blit.opt.python.activate = true    -- a terminal in a project with a venv has it activated

---------------------------------------------------------------- the side panel
-- The side panel (Cmd+B): tabs along its top, the first of them a tree of
-- the files in the working directory.
-- blit.opt.panel.open = false     -- true: show it when blit starts
-- blit.opt.panel.width = 32       -- in characters
-- blit.opt.panel.watch = true      -- what other programs change in the working folder shown at once
-- blit.opt.panel.watch_poll = "network"  -- folders looked at every 2 s, not heard: "network" (on NFS, SMB, sshfs, 9p), "always", "never"
-- blit.opt.panel.reveal = true     -- the tree's folders opened down to the file in front

---------------------------------------------------------------- editing
-- blit.opt.editor.modal = true          -- Vim's modes and keys (Normal, Insert, Visual, the : line); false: typing types
-- blit.opt.editor.tab_width = 4         -- columns between tab stops
-- blit.opt.editor.tab_bar = true        -- the row of open files along the top (off: the plain frame, with no toolbar)
-- blit.opt.editor.toolbar = true        -- the toolbar, the tool window strips and headers (off: the plain frame)
-- blit.opt.editor.leader = "\\"        -- the key that opens a menu of every command in Normal mode ("none": off)
-- blit.opt.editor.status_bar = true     -- the row across the bottom: the repository, the file, the cursor, problems
-- blit.opt.editor.breadcrumbs = true    -- under each split's tabs: the folders, the file, the definitions the cursor is in
-- blit.opt.editor.sticky_scroll = true  -- the lines that open the scopes at the top of the view, pinned there
-- blit.opt.editor.close_pairs = true    -- an opening bracket or quote typed puts in its closer
-- blit.opt.editor.minimap = true        -- the file small down the right of a wide enough split
-- blit.opt.editor.soft_wrap = false     -- long lines go on in the rows under them, in every file
-- blit.opt.editor.soft_wrap_languages = { "markdown" }  -- and in these languages' files
-- blit.opt.editor.local_history = true  -- each file's text kept at its saves and while it is typed in
-- blit.opt.editor.spell_check = true    -- the words of comments, strings and prose checked, in English
-- blit.opt.editor.start_screen = true   -- started with no file: what to do first, and what was opened lately
-- blit.opt.editor.restore = true        -- a project folder opened again: its tabs, splits, cursors and side panel as left
-- blit.opt.editor.line_numbers = true   -- a column of line numbers left of the text
-- blit.opt.editor.relative_numbers = true  -- as Vim's relativenumber: the cursor's line its number, the others how far away they are
-- blit.opt.editor.indent_guides = true  -- a coloured line down each level of indentation
-- blit.opt.editor.indent_width = 0      -- columns per level for those lines; 0 = worked out from each file
-- blit.opt.editor.scrolloff = 0         -- lines kept in view above and below the cursor (a jump's place is a third of the way down)
-- blit.opt.editor.ignore_case = false  -- Vim's / ? :s :g find either case (Vim's ignorecase; \c and \C in a pattern still decide)
-- blit.opt.editor.smart_case = false   -- and with it, a pattern with a capital in it finds only that case (Vim's smartcase)
-- blit.opt.editor.whitespace = false   -- spaces and tabs drawn as faint dots and arrows (Vim's list)
-- blit.opt.editor.ruler = 0            -- a faint line down after this column, 80 or 100 (Vim's colorcolumn); 0 = none
-- blit.opt.pins.max = 4                -- files that can be pinned in a project folder (Alt-1 to Alt-4 go to the first four)

---------------------------------------------------------------- commands beyond the daily work
-- Each family's commands offered as the project has them ("auto", as without
-- the setting), always ("on") or never ("off"), in the command search, the
-- command menu and the menu bar. The features stay; "off" only hides them.
-- blit.opt.commands.verification = "auto"  -- UVM, regressions, functional coverage, register maps
-- blit.opt.commands.instruments = "auto"   -- SCPI, PPK2, CAN, BLE, USB descriptors, MCUboot, TrustZone, Wokwi
-- blit.opt.commands.share = "auto"         -- live share
-- blit.opt.commands.architecture = "auto"  -- the dependency matrix, files that change together, hotspots, the sketch, decision records
-- blit.opt.commands.eda = "auto"           -- KiCad, SPICE, Simulink
-- blit.opt.commands.analysis = "auto"      -- mutation testing, Coz, RAPL, Triton, projection boxes, variants, Vulkan's VUIDs, GitLab, SQL buffers

---------------------------------------------------------------- scrolling
-- blit.opt.scroll.lines = 3         -- lines per mouse wheel notch
-- blit.opt.scroll.ease_ms = 45      -- how quickly a wheel scroll settles; 0 jumps
-- blit.opt.scroll.momentum = true   -- macOS: a touchpad flick glides to a stop (takes effect at the next start)

---------------------------------------------------------------- finding
-- blit.opt.search.ignore = {}       -- more to leave out of Cmd+P and Cmd+Shift+F, in .gitignore's syntax: { "*.log", "/dist/" }
-- blit.opt.docs.hosts = {}         -- more hosts whose pages open in the Docs tab: { "docs.example.com" }
-- blit.opt.docs.sphinx = {}        -- Python packages' Sphinx documentation, K looks names up in: { "mypkg=https://mypkg.readthedocs.io/en/latest/" }
-- blit.opt.docs.devdocs = ""        -- where DevDocs is, for a mirror (its docs.json, and each set's files under it); empty: DevDocs' own
-- blit.opt.search.gitignore = true  -- leave out what .gitignore files say (build folders and compiled files are left out anyway)
-- blit.opt.search.hidden = true     -- show files and folders whose names start with a dot
-- blit.opt.search.preview = true    -- Go to file and Search in files show the file chosen beside the list (or under it)
-- blit.opt.search.vendor = { "third_party/", "third-party/", "3rdparty/", "vendor/", "external/", "extern/", "_deps/" }  -- vendored code: opened read only, and left out of Search in files on Option+V
-- blit.opt.search.vendor_read_only = true  -- vendored and generated files open read only (Allow editing this file lets you change one)

---------------------------------------------------------------- the Markdown preview
-- blit.opt.markdown.web_pictures = false  -- fetch its pictures on the web (kept in blit's cache); off, their alt text shows, as a link

---------------------------------------------------------------- the look
-- blit.opt.look.rounding = 6          -- corner radius in points: popups, tabs, highlights and what is selected; 0 = square
-- blit.opt.look.shadows = true        -- popups and menus cast a shadow; so do the tab bar and line numbers over text slid under them
-- blit.opt.look.animations = true     -- popups fade in, the scroll thumb fades away when left alone
-- blit.opt.look.reduce_motion = "system"  -- "on": nothing moves (no fades, glides or eased scrolling); "system": as the desktop's setting is
-- blit.opt.look.colour_blind = false  -- diffs, git's marks and problems in blue and orange rather than green and red
-- blit.opt.look.cursor_glide_ms = 60  -- how long the cursor takes from one place to the next; 0 = it jumps
-- blit.opt.look.dim_inactive = 0      -- how far a split without the keyboard is dimmed toward the background (0 to 0.6)
-- blit.opt.look.presentation_size = 0 -- the text's size in points in presentation mode; 0 = 1.6 times what it is

---------------------------------------------------------------- files
-- blit.opt.files.native_dialogs = false  -- Open a file, Open a folder and Save as in the system's dialogs (on Linux the desktop portal's)
-- blit.opt.project.state_in_repo = false -- profiles, sizes, waves' views, benchmark results kept in the project's .blit/ (else blit's state folder)

---------------------------------------------------------------- the window
-- blit.opt.window.width = 1100    -- size of a new window, in points
-- blit.opt.window.height = 760

---------------------------------------------------------------- other machines
-- blit.opt.remote.agent_idle = 10   -- minutes blit's agent there waits, with nothing working and no blit attached, before it ends
-- blit.opt.remote.agent_keep = 24   -- hours it keeps what is working with no blit attached
-- blit.opt.slurm.salloc = "--nodes=1 --time=1:00:00"  -- the options "Slurm: An interactive allocation" offers salloc at first
-- blit.opt.remote.remember_passwords = false -- a password or passphrase ssh asks for kept in the system's keychain (macOS) or Secret Service once typed, and answered from it
-- blit.opt.remote.ports_detect = true -- the project's machine's listening ports looked at every few seconds, a new one offered to be reached here
-- blit.opt.remote.host_colors = true -- each machine's tabs and its name in the status bar in a colour of its own (remote.hosts.NAME.color sets one)
-- blit.opt.share.name = ""         -- the name the others in a shared session see you by ("": your user name)

---------------------------------------------------------------- terminals
-- blit.opt.terminal.shell_integration = true   -- zsh, bash and fish started with blit's file, which marks their prompts (your files left as they are)
-- blit.opt.terminal.notify = true              -- a program's notification is the system's while blit is behind another window
-- blit.opt.terminal.split_height = 0.3         -- the terminals' split (a build's output) as it opens: a share of the window below 1, else rows (20)

---------------------------------------------------------------- building
-- blit.opt.build.notify = true   -- a task that ends while blit is behind another window says so in a notification of the system's
-- blit.opt.notify.job_seconds = 10   -- a test run, task or job longer than this that ends behind another window says so too (0: never)
-- blit.opt.notify.muted = {}   -- kinds of message kept out of the boxes, still in the history ("build", "git", "lsp" ...: Mute on a message)

---------------------------------------------------------------- serial ports
-- blit.opt.serial.baud = 115200  -- a serial tab's speed when the board's run configuration gives none
-- blit.opt.serial.line_end = "cr"  -- what Return sends to the port: "cr", "lf" or "crlf" (each tab can change it)
-- blit.opt.rtt.line_end = "lf"  -- what Return sends down an RTT channel: "cr", "lf" or "crlf" (each tab can change it)

---------------------------------------------------------------- waves and timelines
-- blit.opt.timeline.max_mb = 2048  -- the memory a dump's waves may take: reading one stops there, and says how far it got
-- blit.opt.wave.remote_fetch_mb = 512  -- a dump on another machine: its rows fetched before they are on show, up to this (past it, as they come on show)

---------------------------------------------------------------- updates
-- blit.opt.updates.check = true   -- at the start, and once a day while open: a newer release looked for on GitHub
-- blit.opt.updates.auto = true    -- and installed without asking (it starts next time) where the installer, an AppImage or Applications put blit; false: asked first

---------------------------------------------------------------- crashes
-- blit.opt.crash.reports = false  -- true: a crash of blit's own written into its cache (crashes/) and offered at the next start; nothing is sent anywhere

---------------------------------------------------------------- keys and scripts
-- blit.opt.keys.leader = " "          -- what <leader> in a mapping stands for (Space; the command menu does not open on this key)
-- blit.opt.keys.timeout_ms = 1000     -- how long the first keys of a mapping wait for the rest
-- blit.opt.script.timeout_ms = 3000   -- a script that runs longer than this in one go is stopped
-- blit.opt.trust.projects = true      -- a cloned folder's .blit/init.lua, .blit/env, .blit/run.json wait until you trust the folder
-- blit.opt.layout.debug = true        -- the "debug" layout switched in while a debug session runs, and back after
-- blit.opt.diag.slow_ms = 100         -- a main-loop turn longer than this is noted in the slow-operation log (Show blit's own state)

-- Mappings, commands and events. For example:
-- blit.map("i", "jk", "<Esc>")
-- blit.map("n", "<leader>w", ":w<CR>")
-- blit.command("Hello", function(a) print("Hello " .. a.args) end)
-- blit.on("BufWritePost", { pattern = "*.lua" }, function(e) print("saved " .. e.file) end)

-- A panel, a button, a status item and a key of the command menu of one's own
-- (the manual's "Panels, buttons and the menu" has the rest). For example:
-- blit.panel.add("todo", { title = "To do", icon = "list", rows = { "write the tests", "ship it" },
--                          open = function(row) blit.notify(row) end })
-- blit.toolbar.add("todo", { icon = "list", tip = "To do", run = function() blit.panel.toggle("todo") end })
-- blit.status.add("todo", { text = "2 to do", run = function() blit.panel.show("todo", { focus = true }) end })
-- blit.menu.add("T", "to do", function() blit.panel.toggle("todo") end)
-- An item of the editor's right-click menu, and how the side panel and the right look:
-- blit.menu.context("editor", "upper", { label = "Upper case", run = function() blit.normal("U") end,
--                                        when = function(c) return c.selection ~= nil end })
-- blit.layout.set({ panel = "files", width = 36, right = "outline" })
-- A plugin being written, loaded from its own folder (saving one of its files runs it again):
-- blit.plugin.load("~/Dev/my-plugin")

-- The GPU's tools on a machine (by its name; "here" for this one), for the
-- Profile tab's GPU kinds: each the words its command starts with.
-- blit.gpu.engines.here = { rocprofv3 = "rocprofv3", rocprof_compute = "rocprof-compute", analyze = { "python3", "/opt/rocm/bin/rocprof-compute" } }

-- A tool's messages as problems (the manual has Questa's, Xcelium's and UVM's):
-- blit.build.matcher("mytool", { pattern = "^(%a+): ([^:]+):(%d+): (.*)$", severity = 1, file = 2, line = 3, message = 4 })
