// The settings in words: a heading, words for a person, or a setting with
// what it does, in the order init.example.lua and the settings screen have
// them. A new setting (config.cpp) has its line here; its value in the
// template is the default Config gives it, so only the words are written
// here. docs/generate.py writes init.example.lua again from this.
#include "settingdocs.hpp"

#include <algorithm>
#include <vector>

#include "config.hpp"

namespace blit {

namespace {

using enum SettingPart::Kind;

constexpr SettingPart kParts[] = {
    {kText, R"lua(blit's settings, mappings and the rest, in Lua.

This file lives at ~/.config/blit/init.lua (or under $XDG_CONFIG_HOME).
Every setting below is commented out and shows its default: take away
the "--" in front and change the value. Saving this file in blit runs it
again at once; edits made elsewhere apply the next time a blit window gets
focus. A setting that is wrong is reported with its line number, and the
default stays.

The settings screen (Cmd+,) never rewrites this file: what it changes goes
into overrides.conf beside it (key = value lines, read as data), which
wins over what is set here. A workspace's own settings, the theme and font
profiles that apply and a project's .blit/init.lua come after it, in that
order (docs/plugins.md, "The layers").

`blit --info` prints what blit ended up using. docs/plugins.md, "Scripts and
plugins", lists everything else this file can do: mappings, commands,
events, timers, programs, boxes, plugins.)lua"},

    {kHead, "the font"},
    {kText, R"lua(A family name ("JetBrains Mono") or the path of a font file. It has to be
a monospace font. Empty means a monospace font that ships with the system.)lua"},
    {kSet, "a monospace family's name, or a font file's path; empty: the system's own", "font.family"},
    {kSet, "the family's face: \"Regular\", \"Italic\", \"Medium\", \"Bold\", \"Light Italic\", ... (italic and bold tokens use the matching faces of the same family)", "font.style"},
    {kSet, "the text's size, in points", "font.size"},
    {kSet, "the space between lines: 1.2 adds 20% to the font's own", "font.line_height"},
    {kSet, "how much heavier the edges of the code's letters are drawn, as the menus' and status bar's are (0: as the font draws them; 2: heavier still)", "font.contrast"},
    {kSet, "draw -> != => <= and friends joined, if the font can", "font.ligatures"},
    {kSet, "OpenType features, for example { \"ss01\", \"zero\" }", "font.features"},

    {kHead, "the theme"},
    {kText, R"lua(Built in: "blit-dark", "blit-light" (the defaults), "rose-pine", "rose-pine-moon",
"rose-pine-dawn", "graphite", "paper", "high-contrast-dark", "high-contrast-light". One is used while the system is in dark mode, the other
while it is in light mode. blit.opt.theme = "NAME" sets both.)lua"},
    {kSet, "the theme while the system is in dark mode", "theme.dark"},
    {kSet, "the theme while the system is in light mode", "theme.light"},
    {kText, R"lua(Profiles: theme and font settings made only while their conditions hold
(the display the focused window is on, by name or a glob; a time of day,
crossing midnight if it must; days). Every one that holds applies, a
later one winning. "Show active profiles" says which apply now.
blit.profile{ name = "night", from = "20:00", to = "07:00", set = { ["theme.dark"] = "graphite" } }
blit.profile{ name = "desk", monitor = "DELL*", days = "weekdays", set = { font = { size = 16 } } })lua"},
    {kText, R"lua(A theme of your own. Naming a built-in theme changes just the colours
listed. Colours are "#rrggbb".
blit.opt.themes.mine = {
  background = "#191724",
  foreground = "#e0def4",
  selection = "#403d52",
  cursor = "#ebbcba",
  scrollbar = "#6e6a86",
  -- What a language server reports, by kind, and the popups it fills:
  error = "#eb6f92",
  warning = "#f6c177",
  info = "#9ccfd8",
  hint = "#c4a7e7",
  muted = "#6e6a86",        -- quiet text in popups
  accent = "#ebbcba",       -- matched letters, the argument being typed
  popup = "#1f1d2e",        -- popup background
  popup_border = "#524f67",
  -- The lines down each level of indentation: the first level's colour,
  -- the second's, and so on, starting over after the last. One to six.
  guides = { "#786168", "#7c6449", "#546a75", "#66587c", "#244154", "#783f56" },
  -- How each kind of token is drawn: a colour, "italic", "bold", or
  -- "regular" (neither), in any combination. The names are the capture
  -- names of tree-sitter highlight queries. A dotted name takes whatever it
  -- does not set itself from its parent: "keyword.return" is bold in the
  -- colour of "keyword". Anything not listed is plain foreground text.
  syntax = {
    comment = "#908caa italic",
    keyword = "#31748f",
    ["keyword.return"] = "bold",
    string = "#f6c177",
    number = "#f6c177",
    ["function"] = "#ebbcba",
    type = "#9ccfd8",
    ["type.builtin"] = "bold",
    ["variable.parameter"] = "#c4a7e7 italic",
    operator = "#908caa",
    punctuation = "#908caa",
  },
  -- A terminal's 16 colours, black to white and then the bright ones
  -- (without them, blit's own):
  ansi = { "#26233a", "#eb6f92", "#31748f", "#f6c177", "#9ccfd8", "#c4a7e7", "#ebbcba", "#e0def4",
           "#6e6a86", "#eb6f92", "#31748f", "#f6c177", "#9ccfd8", "#c4a7e7", "#ebbcba", "#e0def4" },
}
blit.opt.theme = "mine")lua"},

    {kHead, "syntax colours"},
    {kText, R"lua(Code is coloured with tree-sitter when a grammar for the file type is
installed. blit fetches and builds grammars itself, from each grammar's
own repository on GitHub at a fixed commit, and keeps them under
~/.local/share/blit. Nothing is fetched unless asked for: by
`blit --install-grammar NAME` on the command line, or by the two settings
below. `blit --grammars` lists the grammars blit knows and which are
installed.)lua"},
    {kSet, "grammars to have installed, e.g. { \"cpp\", \"python\" }", "syntax.install"},
    {kSet, "true: also fetch the grammar of any file that is opened", "syntax.auto_install"},
    {kSet, "code in colours; false: plain text everywhere", "syntax.enabled"},
    {kSet, "larger files stay plain", "syntax.max_file_mb"},
    {kSet, "more folders with grammars, searched first", "syntax.parser_dirs"},
    {kSet, "more folders with queries, searched first", "syntax.query_dirs"},
    {kSet, "false: nothing is drawn in italics, whatever a theme says", "syntax.italic"},
    {kSet, "the same for bold", "syntax.bold"},
    {kSet, "brackets coloured by how deep they are", "syntax.bracket_colors"},
    {kText, R"lua(blit knows where to get the grammars of C, C++ (HIP files too), Python,
Rust, JavaScript and TypeScript,
CMake, Make, JSON, TOML, YAML, Markdown, shell scripts and Lua;
SystemVerilog, Verilog, VHDL and Tcl; GLSL, HLSL, WGSL, Slang and Metal;
CUDA; assembly, PIO, linker scripts, devicetree and Kconfig; MATLAB;
LaTeX, BibTeX and Typst. Any other language is
added here, and so is another revision of a built-in grammar (same name:
only what is listed changes). `repo` is "owner/name" on GitHub, `rev` a
commit or tag, `path` the folder in the repository that holds
src/parser.c when that is not the top, `inherits` the languages whose
highlight queries come before its own, `extensions` the file endings that
are this language (these win over the built-in ones).
blit.opt.syntax.grammars.go = { repo = "tree-sitter/tree-sitter-go", rev = "v0.25.0", path = "", inherits = {}, extensions = { "go" } }
blit.opt.syntax.grammars.c = { extensions = { "h" } }   -- .h files as C rather than C++
`parser` makes a language another's grammar under its own name (and so
with none of that language's servers), `filenames` are whole file names
with * and ?, `name` is what the status bar calls the language, and
`comment` is what gc comments a line with ("#", or "/* %s */" for both ends).
blit.opt.syntax.grammars.ldc = { parser = "c", extensions = { "ld" }, name = "Linker script (C)", comment = "/* %s */" }
blit.opt.syntax.grammars.kc = { filenames = { "Kconfig", "*_defconfig" }, comment = "#" })lua"},
    {kText, R"lua(Token styles for every theme at once, written like a theme's syntax table
above. A theme's own wins over these. For example, the colours of whatever
theme is on, but italic comments and keywords and upright names:
blit.opt.syntax.styles = { comment = "italic", keyword = "italic", variable = "regular", property = "regular" })lua"},

    {kHead, "language servers"},
    {kText, R"lua(A language server is started when one for the file type is installed:
problems are underlined, completions appear while typing, and resting the
mouse on a name describes it. blit knows how to start the servers for the
languages it has built in (clangd, pyright, basedpyright, pylsp,
TypeScript's own, vtsls,
neocmakelsp, taplo, lua-language-server, verible, glsl_analyzer,
slangd, ...) and looks for them on PATH.
`blit --info FILE` says which one it would use.)lua"},
    {kSet, "language servers started for the files that have one; false: none ever is", "lsp.enabled"},
    {kSet, "larger files get no server", "lsp.max_file_mb"},
    {kSet, "offer completions while typing; Ctrl+Space always asks", "lsp.completion"},
    {kSet, "show the problem on the cursor's line in words at its end", "lsp.inline_diagnostics"},
    {kSet, "how long the mouse rests before a description appears", "lsp.hover_ms"},
    {kSet, "the server formats a file before it is saved", "lsp.format_on_save"},
    {kSet, "parameter names and deduced types between the characters", "lsp.inlay_hints"},
    {kSet, "the server's colours over tree-sitter's", "lsp.semantic_colors"},
    {kSet, "mark the other uses of the name under the cursor", "lsp.highlight_uses"},
    {kSet, "how many references each definition on show has, after its line", "lsp.reference_counts"},
    {kSet, "a .sql file's statements checked by the database its first line names, as they are typed", "sql.check"},
    {kSet, "a C or C++ declaration and its definition that no longer match, marked in both", "lsp.signature_marks"},
    {kSet, "the servers' code lenses (references, Run test, ...) after their lines", "lsp.code_lenses"},
    {kSet, "the kinds of code action made before a file is saved, in order: { \"source.organizeImports\", \"source.fixAll\" }", "lsp.code_actions_on_save"},
    {kText, R"lua(A server of your own, or changes to a built-in one (same name: only what
is listed changes). `languages` are blit's names for file types, the ones
`blit --info FILE` shows after "syntax"; a language blit does not have
built in is named under blit.opt.syntax.grammars above, with its
`extensions`. `roots` are files that mark the top folder of a project.
`init_options` and `settings` are JSON, as the server's documentation
gives them. `language_id` is the name the server is told a file's
language by, where it wants another than blit's: one for every
language, or a table by language ({ cuh = "cuda-cpp" }).
blit.opt.lsp.servers.clangd = { command = { "clangd", "--background-index", "--clang-tidy" }, init_options = '{"fallbackFlags": ["-std=c++23"]}' }
blit.opt.lsp.servers["rust-analyzer"] = { settings = '{"rust-analyzer": {"check": {"command": "clippy"}}}' }
blit.opt.lsp.servers.pylsp = { enabled = false }   -- never start this one)lua"},

    {kHead, "git"},
    {kText, R"lua(Git's view of the files, by way of the git program: marks beside lines
changed since the last commit, and the Git tab of the side panel (commit,
push, pull, branches, history, diffs). Blame shows in a file when
Cmd+Option+B or the Git tab's Blame turns it on.)lua"},
    {kSet, "git's marks beside lines and the Git tab; false: blit never runs git", "git.enabled"},
    {kSet, "blame passes over the commits the repository's .git-blame-ignore-revs names", "git.blame_ignore_revs"},
    {kSet, "the kind of server origin is on, for links to lines, pull requests and CI: \"auto\" (as its host's name says), \"github\", \"gitlab\", \"gitea\", \"bitbucket\", \"sourcehut\"", "git.forge"},
    {kText, R"lua(blit.opt.git.forges["git.example.edu"] = "gitlab"  -- and one host's, over it
blit.opt.git.forge_urls["git.example.edu"] = "https://git.example.edu:3000"  -- where a Gitea's or a Forgejo's pages are, when origin is over ssh and they are not at https://HOST)lua"},
    {kSet, "the files and places visited on each branch kept, and brought back on switching to it", "git.working_set"},
    {kSet, "the status bar says which files the one in front usually changes with, by git's history", "git.change_coupling"},
    {kSet, "a patch file (.patch, .diff, .rej) saved has its hunks' headings made to count their lines as they are now", "git.recount_patches"},
    {kSet, "a commit from the Git tab looks for keys and tokens in what it takes, and asks before committing one", "git.secret_scan"},
    {kSet, "the status bar says whether blit's own configuration, where it is in a git repository, is committed and pushed", "git.config_status"},

    {kHead, "snippets"},
    {kText, R"lua(Tab after the trigger puts one in; Tab goes on through its stops.
blit.snippet("fn", "int ${1:name}(${2:void})\n{\n\t$0\n}", {lang = "cpp", desc = "a function"})
blit.snippet("todo", "// TODO($TM_FILENAME_BASE): $0")
fill: a stop worked out by a function from the ones before it (docs/plugins.md, "Snippets that Lua fills in").
blit.snippet("get", "int ${1:x}() const { return ${2:x_}; }", {lang = "cpp", fill = {[2] = function(c) return c.plain(c.stops[1] .. "_") end}})
And after an expression and a dot: `a + b.twice` (docs/code.md, "Postfix templates").
blit.postfix("twice", "2 * $OPERAND", {lang = "cpp", desc = "doubled"}))lua"},

    {kHead, "debugging"},
    {kSet, "while stopped, the values of the variables a line names after its end", "debug.inline_values"},
    {kSet, "a board's registers after the lines that name them, live where they can be read as it runs", "debug.registers"},
    {kSet, "words left out of a debug bundle, besides the secrets blit finds: { \"projectname\" }", "debug.bundle_leave_out"},
    {kSet, "where the Valgrinds with a precision checker are, if not on PATH: \"/opt/verrou:/opt/herbgrind\"", "debug.precision_path"},
    {kSet, "gdb fetches a library's missing debug info and sources from the servers DEBUGINFOD_URLS names", "debug.debuginfod"},

    {kHead, "formal specifications"},
    {kSet, "where Quint, TLC, Apalache and Alloy (or their .jar files) are, if not on PATH: \"~/tla:/opt/alloy\"", "spec.path"},
    {kSet, "a specification read for errors as it is opened and saved", "spec.errors"},

    {kHead, "Python"},
    {kText, R"lua(Each project's Python is its .venv's (or venv's), uv's, the active conda
environment's, else python3; one chosen from the status bar is kept for
the project. This pins one for every project instead: a path ("~/" for
the home folder; "env/bin/python", in the project's folder) or a command.)lua"},
    {kSet, "one Python for every project, a path or a command: \"~/.pyenv/versions/3.12.4/bin/python\"; empty: each project's own", "python.interpreter"},
    {kSet, "a notebook's kernel imports again, before each cell, its folder's modules changed since", "python.autoreload"},
    {kSet, "a terminal in a project with a venv has it activated", "python.activate"},
    {kSet, "what the Python programs blit starts plot shows in the Plots tab", "python.plots"},
    {kSet, "more words for each of the Tests tab's pytest runs: \"-x\", \"-k EXPR\", \"-p PLUGIN\", \"--maxfail=2\"", "python.pytest_args"},
    {kSet, "a notebook saved without its cells' outputs and counts (they stay on show until it is opened again)", "python.strip_outputs"},
    {kSet, "the words a notebook kernel's Python is run under: { \"srun\", \"--pty\" }, { \"apptainer\", \"exec\", \"img.sif\" }", "python.kernel_wrap"},
    {kSet, "after a cell runs, the cells below it that depend on it run too (as Pluto and marimo do)", "notebook.reactive"},
    {kSet, "the kernel of a notebook, a # %% file or a note runs on when blit quits, crashes or is updated, and is joined again with its file", "notebook.keep_kernels"},
    {kSet, "hours a kernel left with no window may do nothing before it ends (0: until it is ended)", "notebook.keep_idle"},
    {kSet, "the time and memory each cell took, beside it", "notebook.show_costs"},
    {kSet, "a docstring written from a def's signature (\"\"\" then Enter): \"google\", \"numpy\" or \"sphinx\"", "docstring.style"},

    {kHead, "MATLAB"},
    {kSet, "the MATLAB a project uses: a release (\"R2024b\") or a MATLAB's folder; \"\": the PATH's, else the newest found", "matlab.release"},
    {kSet, "blit's own checks of MATLAB files: arrays that grow in a loop, copies without need, a row and a column expanded by accident, parfor and GPU code that will not run in parallel", "matlab.checks"},
    {kSet, "a MATLAB file checked by MATLAB's own checker as it is typed, where no language server does it", "matlab.checkcode"},
    {kSet, "a MATLAB kept running while a MATLAB file is open, so runs do not wait for one to start", "matlab.session"},

    {kHead, "HDL and FPGAs"},
    {kSet, "the design's file list, by name or path in the working folder; \"\": files.f, rtl.f, ... found there", "hdl.filelist"},
    {kSet, "the lint run on a saved Verilog file: \"auto\" (Verilator, else verible), \"verilator\", \"verible\", \"none\"", "hdl.lint"},
    {kSet, "each signal's width and clock domain after the line that declares it", "hdl.signal_notes"},
    {kSet, "blit's own checks of HDL sources: latches, = or <= in the wrong kind of block, sensitivity lists, unsafe resets, clocks that can glitch, clock domain crossings", "hdl.checks"},
    {kSet, "gD's drivers and loads: \"design\" (through the elaborated design, by yosys) or \"text\" (the module's lines that name it)", "hdl.drivers"},
    {kSet, "what runs a testbench from its gutter mark: \"auto\" (the project's own, else Icarus, Verilator, xsim; for VHDL GHDL, nvc, xsim), \"icarus\", \"verilator\", \"xsim\", \"ghdl\", \"nvc\"", "hdl.simulator"},
    {kSet, "a Vivado build run in the Tcl console's warm session: \"auto\" (when one is running), \"always\" (one started), \"never\"", "fpga.warm_build"},

    {kHead, "GPUs"},
    {kSet, "the architecture the ISA tab compiles for (\"gfx942\", \"sm_90\", or one of each: \"gfx942;sm_90\"); \"\": the compile command's first, else this machine's GPU", "gpu.arch"},
    {kSet, "the GPU's use in the status bar while something of this session runs on it", "gpu.status"},
    {kSet, "the folder of LLNL's Scabbard, the one with libinstr.so in it (a checker for CPU and GPU races); \"\": $SCABBARD_PATH, else ROCm's scabbard folder", "gpu.scabbard_path"},

    {kHead, "the commands"},
    {kText, R"lua(Each kind's commands (in the command search, the command menu and the
macOS menu bar): offered when the project has that kind of target or
code ("auto"), always ("on") or never ("off").)lua"},
    {kSet, "an FPGA's: Vivado, the timing paths, the pins, programming it", "commands.fpga"},
    {kSet, "HDL's: simulation, waves, UVM, register maps", "commands.hdl"},
    {kSet, "a microcontroller's: flashing, the probe, RTT, the RTOS, the peripherals", "commands.mcu"},
    {kSet, "ESP-IDF's: Kconfig, NVS, partitions, secure boot", "commands.esp32"},
    {kSet, "STM32's: CubeMX, SWO", "commands.stm32"},
    {kSet, "a GPU's: ISA, waves, Omniprobe", "commands.gpu"},
    {kSet, "MATLAB's and Simulink's", "commands.matlab"},

    {kHead, "the side panel"},
    {kText, R"lua(The side panel (Cmd+B): tabs along its top, the first of them a tree of
the files in the working directory.)lua"},
    {kSet, "true: show it when blit starts", "panel.open"},
    {kSet, "in characters", "panel.width"},
    {kSet, "what other programs change in the working folder shown at once", "panel.watch"},
    {kSet, "folders looked at every 2 s, not heard: \"network\" (on NFS, SMB, sshfs, 9p), \"always\", \"never\"", "panel.watch_poll"},
    {kSet, "the tree's folders opened down to the file in front", "panel.reveal"},

    {kHead, "editing"},
    {kSet, "Vim's modes and keys (Normal, Insert, Visual, the : line); false: typing types", "editor.modal"},
    {kSet, "columns between tab stops", "editor.tab_width"},
    {kSet, "the row of open files along the top (off: the plain frame, with no toolbar)", "editor.tab_bar"},
    {kSet, "the toolbar, the tool window strips and headers (off: the plain frame)", "editor.toolbar"},
    {kSet, "the key that opens a menu of every command in Normal mode (\"none\": off)", "editor.leader"},
    {kSet, "the row across the bottom: the repository, the file, the cursor, problems", "editor.status_bar"},
    {kSet, "what is under way said by the status bar's one progress, not in boxes", "editor.quiet_progress"},
    {kSet, "the gutter's column of signs only in a file that has had one", "editor.quiet_gutter"},
    {kSet, "under each split's tabs: the folders, the file, the definitions the cursor is in", "editor.breadcrumbs"},
    {kSet, "the lines that open the scopes at the top of the view, pinned there", "editor.sticky_scroll"},
    {kSet, "an opening bracket or quote typed puts in its closer", "editor.close_pairs"},
    {kSet, "the file small down the right of a wide enough split", "editor.minimap"},
    {kSet, "long lines go on in the rows under them, in every file", "editor.soft_wrap"},
    {kSet, "and in these languages' files", "editor.soft_wrap_languages"},
    {kSet, "larger files open with no language server and no soft wrap (0: none by size)", "editor.large_file_mb"},
    {kSet, "and files with a line longer than this many bytes (0: none by lines)", "editor.long_line"},
    {kSet, "each file's text kept at its saves and while it is typed in", "editor.local_history"},
    {kSet, "the words of comments, strings and prose checked, in the languages below", "editor.spell_check"},
    {kSet, "the languages they may be in, a comma between two: \"de\", \"pt_BR\", \"en,de\" (Vim's spelllang)", "editor.spell_language"},
    {kSet, "started with no file: what to do first, and what was opened lately", "editor.start_screen"},
    {kSet, "files saved by themselves: \"focus\" (when you leave their tab or blit), \"pause\" (once you stop typing), \"off\"", "editor.autosave"},
    {kSet, "how long after the last change \"pause\" saves, in milliseconds", "editor.autosave_ms"},
    {kSet, "a project folder opened again: its tabs, splits, cursors and side panel as left", "editor.restore"},
    {kSet, "a column of line numbers left of the text", "editor.line_numbers"},
    {kSet, "as Vim's relativenumber: the cursor's line its number, the others how far away they are", "editor.relative_numbers"},
    {kSet, "a coloured line down each level of indentation", "editor.indent_guides"},
    {kSet, "each colour in the text (#ff8800, rgb(), vec3()) underlined in itself", "editor.colour_swatches"},
    {kSet, "columns per level for those lines; 0 = worked out from each file", "editor.indent_width"},
    {kSet, "lines kept in view above and below the cursor (a jump's place is a third of the way down)", "editor.scrolloff"},
    {kSet, "Vim's / ? :s :g find either case (Vim's ignorecase; \\c and \\C in a pattern still decide)", "editor.ignore_case"},
    {kSet, "and with it, a pattern with a capital in it finds only that case (Vim's smartcase)", "editor.smart_case"},
    {kSet, "spaces and tabs drawn as faint dots and arrows (Vim's list)", "editor.whitespace"},
    {kSet, "secrets drawn as dots: a .env's values, a config's passwords and tokens, tokens in terminals (shown on the cursor's line)", "editor.redact_secrets"},
    {kSet, "a faint line down after this column, 80 or 100 (Vim's colorcolumn); 0 = none", "editor.ruler"},
    {kSet, "\"unnamedplus\": y, d and p with no register use the system clipboard (Vim's clipboard); \"unnamed\": \"* (PRIMARY on Linux)", "editor.clipboard"},
    {kSet, "the most undo steps a file keeps (Vim's undolevels)", "editor.undo_levels"},
    {kSet, "files that can be pinned in a project folder (Alt-1 to Alt-4 go to the first four)", "pins.max"},
    {kSet, "a file's undo history (and the undo tree's branches) kept when it is closed, and back when it is opened unchanged", "editor.persistent_undo"},
    {kSet, "where no server completes a file: the words of the open files and your snippets are offered", "editor.word_completion"},
    {kSet, "expr.if, expr.for, expr.ret and the like offered after a dot, and put round the expression", "editor.postfix_completion"},
    {kSet, "a newline put at the end of a file being saved that has none (Vim's fixendofline)", "editor.final_newline"},
    {kSet, "trailing spaces trimmed on save from the lines changed (where .editorconfig says nothing of it)", "editor.trim_trailing"},
    {kSet, "and from every line, not only those changed since the last commit", "editor.trim_whole_file"},
    {kSet, "the file's formatter (clang-format, ruff, black, ...) run on it before it is saved", "format.on_save"},
    {kSet, "formatting on save changes only the lines changed since the last commit", "format.changed_lines"},
    {kSet, "lines pasted (p, P, Cmd+V) moved to the cursor line's indentation, as ]p does", "editor.paste_reindent"},
    {kSet, "lines pasted that all start with a prompt (>>> and ... of Python, $ of a shell) pasted without it", "editor.paste_strip_prompts"},
    {kSet, "Linux: what is selected is the PRIMARY selection, and the middle button pastes it", "editor.primary_selection"},
    {kSet, "copies and yanks kept in the clipboard history's list (0: none)", "editor.clipboard_history"},
    {kSet, "untitled tabs kept through a quit and back at the next start", "editor.keep_scratch"},

    {kHead, "commands beyond the daily work"},
    {kText, R"lua(Each family's commands offered as the project has them ("auto", as without
the setting), always ("on") or never ("off"), in the command search, the
command menu and the menu bar. The features stay; "off" only hides them.)lua"},
    {kSet, "UVM, regressions, functional coverage, register maps", "commands.verification"},
    {kSet, "SCPI, PPK2, CAN, BLE, USB descriptors, MCUboot, TrustZone, Wokwi", "commands.instruments"},
    {kSet, "live share", "commands.share"},
    {kSet, "the dependency matrix, files that change together, hotspots, the sketch, decision records", "commands.architecture"},
    {kSet, "KiCad, SPICE, Simulink", "commands.eda"},
    {kSet, "mutation testing, Coz, RAPL, Triton, projection boxes, variants, Vulkan's VUIDs, GitLab, SQL buffers", "commands.analysis"},

    {kHead, "scrolling"},
    {kSet, "lines per mouse wheel notch", "scroll.lines"},
    {kSet, "how quickly a wheel scroll settles; 0 jumps", "scroll.ease_ms"},
    {kSet, "macOS: a touchpad flick glides to a stop (takes effect at the next start)", "scroll.momentum"},

    {kHead, "finding"},
    {kSet, "more to leave out of Cmd+P and Cmd+Shift+F, in .gitignore's syntax: { \"*.log\", \"/dist/\" }", "search.ignore"},
    {kSet, "more hosts whose pages open in the Docs tab: { \"docs.example.com\" }", "docs.hosts"},
    {kSet, "Sphinx documentation K looks names up in, a Python package's, or a C or C++ project's (under any name): { \"mypkg=https://mypkg.readthedocs.io/en/latest/\" }", "docs.sphinx"},
    {kSet, "where DevDocs is, for a mirror (its docs.json, and each set's files under it); empty: DevDocs' own", "docs.devdocs"},
    {kSet, "leave out what .gitignore files and .git/info/exclude say (build folders and compiled files are left out anyway)", "search.gitignore"},
    {kSet, "show files and folders whose names start with a dot", "search.hidden"},
    {kSet, "Go to file and Search in files show the file chosen beside the list (or under it)", "search.preview"},
    {kSet, "vendored code: opened read only, and left out of Search in files on Option+V", "search.vendor"},
    {kSet, "vendored and generated files open read only (Allow editing this file lets you change one)", "search.vendor_read_only"},
    {kSet, "builds of LLVM or GCC of your own, used before the PATH: their compilers, llc, opt and llvm-mca in every view that compiles a file, their definition files' generated code, their test suites (lit, DejaGnu): { \"~/build/llvm\" }", "compiler.builds"},
    {kSet, "folders of semgrep or ast-grep rules shared between projects, for \"Check the code against its rules\": { \"~/src/semgrep-rules/c\" }", "check.rules"},
    {kSet, "more commands that only read, which \"Build a pipeline step by step\" runs by itself as you type: { \"kubectl\", \"mytool\" }", "pipeline.reads"},
    {kSet, "folders of PDFs (datasheets, manuals) for the document library: { \"~/Documents/Datasheets\", \"docs/vendor\" }", "docs.pdfs"},
    {kSet, "what Search the documentation starts without: { \"docsets\", \"man pages\", \"pdfs\", \"project\", \"notes\" }", "docs.search_without"},
    {kSet, "the CMSIS-Pack index's address, for a mirror; \"\": Arm's (www.keil.com/pack/index.pidx)", "docs.packs"},

    {kHead, "notes"},
    {kSet, "the folder your notes are in: Markdown files, in any folders inside it", "notes.folder"},
    {kSet, "a note shown finished as it is edited, but for the cursor's line; off, as it is written", "notes.live"},
    {kSet, "how many cards never asked before a day's review begins with", "notes.new_cards"},

    {kHead, "the Markdown preview"},
    {kSet, "fetch its pictures on the web (kept in blit's cache); off, their alt text shows, as a link", "markdown.web_pictures"},
    {kSet, "how [@key] is written: \"numbers\" ([1], IEEE) or \"author-year\" ((Knuth, 1984), APA); a document's own: citations: author-year in its front matter", "markdown.citation_style"},
    {kSet, "an exported PDF's pages: \"letter\" or \"a4\"", "markdown.paper"},
    {kSet, "the family its text is in (\"Noto Serif\"); \"\", the system's", "markdown.pdf_font"},

    {kHead, "the look"},
    {kSet, "corner radius in points: popups, tabs, highlights and what is selected; 0 = square", "look.rounding"},
    {kSet, "popups and menus cast a shadow; so do the tab bar and line numbers over text slid under them", "look.shadows"},
    {kSet, "popups fade in, the scroll thumb fades away when left alone", "look.animations"},
    {kSet, "\"on\": nothing moves (no fades, glides or eased scrolling); \"system\": as the desktop's setting is", "look.reduce_motion"},
    {kSet, "the line a jump lands on (a definition, a mark, a search result) is lit for a moment", "look.jump_pulse"},
    {kSet, "diffs, git's marks and problems in blue and orange rather than green and red", "look.colour_blind"},
    {kSet, "how long the cursor takes from one place to the next; 0 = it jumps", "look.cursor_glide_ms"},
    {kSet, "how far a split without the keyboard is dimmed toward the background (0 to 0.6)", "look.dim_inactive"},
    {kSet, "the text's size in points in presentation mode; 0 = 1.6 times what it is", "look.presentation_size"},
    {kSet, "presentation mode shows the keys pressed (never those of a password or a terminal)", "look.presentation_keys"},
    {kSet, "presentation mode holds the messages and notifications nobody asked for, and says how many as it is left", "look.presentation_quiet"},
    {kSet, "the interface (bars, panels, menus, messages) this many times its size, 0.75 to 2.5; the text has its own size", "look.ui_scale"},

    {kHead, "files"},
    {kSet, "Open a file, Open a folder and Save as in the system's dialogs (on Linux the desktop portal's)", "files.native_dialogs"},
    {kSet, "profiles, sizes, waves' views, benchmark results kept in the project's .blit/ (else blit's state folder)", "project.state_in_repo"},

    {kHead, "the window"},
    {kSet, "size of a new window, in points", "window.width"},
    {kSet, "and its height, in points", "window.height"},
    {kSet, "the GPU that draws, on a machine with two (\"auto\": the faster one, but the built-in one on a machine with a battery; \"integrated\": less power; \"discrete\": the faster one; BLIT_GPU_PREFER wins; read when blit starts)", "window.gpu"},

    {kHead, "other machines"},
    {kSet, "minutes blit's agent there waits, with nothing working and no blit attached, before it ends", "remote.agent_idle"},
    {kSet, "hours it keeps what is working with no blit attached", "remote.agent_keep"},
    {kSet, "the options \"Slurm: An interactive allocation\" offers salloc at first", "slurm.salloc"},
    {kSet, "a password or passphrase ssh asks for kept in the system's keychain (macOS) or Secret Service once typed, and answered from it", "remote.remember_passwords"},
    {kSet, "the project's machine's listening ports looked at every few seconds, a new one offered to be reached here", "remote.ports_detect"},
    {kSet, "each machine's tabs and its name in the status bar in a colour of its own (remote.hosts.NAME.color sets one)", "remote.host_colors"},
    {kSet, "the name the others in a shared session see you by (\"\": your user name)", "share.name"},
    {kSet, "blit answers the passwords and passphrases git and ssh ask for (as their askpass) in a box of its own", "remote.askpass"},
    {kSet, "and those asked in a terminal's shell too", "remote.askpass_terminals"},
    {kSet, "seconds such a question waits for an answer before it is given up", "remote.askpass_timeout"},
    {kSet, "seconds between looks at another machine's folder where blit's agent cannot watch it", "remote.poll"},
    {kSet, "seconds, at the quickest, between looks at a batch queue (Slurm's, HTCondor's) while a job submitted from blit is in it", "slurm.poll"},
    {kSet, "a path printed elsewhere (a container, CI, another machine) that is not here: its leading folders left off until it names a project file", "paths.auto"},

    {kHead, "terminals"},
    {kSet, "zsh, bash and fish started with blit's file, which marks their prompts (your files left as they are)", "terminal.shell_integration"},
    {kSet, "a program's notification is the system's while blit is behind another window", "terminal.notify"},
    {kSet, "a bell rung in a terminal you are not looking at (behind another tab, or blit behind another window) is said", "terminal.bell"},
    {kSet, "a command that ran at least this many seconds in such a terminal is said as it ends; 0: none", "terminal.notify_after"},
    {kSet, "the terminals' split (a build's output) as it opens: a share of the window below 1, else rows (20)", "terminal.split_height"},
    {kSet, "a terminal's program (a build, a shell) runs on when blit quits, crashes or is updated, and is joined again with its folder", "terminal.keep"},
    {kSet, "hours one left with no window may sit at its prompt, or done, before it ends (0: until it is ended)", "terminal.keep_idle"},
    {kSet, "lines a terminal keeps above its screen", "terminal.scrollback"},
    {kSet, "how long each command took, at the right of its prompt", "terminal.command_times"},
    {kSet, "a command's output of more lines than this folded as it ends (not one that failed); 0: none", "terminal.fold_over"},
    {kSet, "a paste of several lines into a shell that has not asked for bracketed paste is asked about first", "terminal.paste_confirm"},
    {kSet, "on another machine, what is typed shown at once, underlined until its echo comes: \"auto\" (once echoes are slow), \"on\", \"off\"", "terminal.predict"},
    {kSet, "what a terminal's program (tmux, Vim over ssh) may do to the clipboard: \"allow\" (and say so), \"ask\" first, \"off\"", "terminal.osc52"},
    {kSet, "a new terminal's shell gets the project's environment (.blit/env, direnv, mise)", "terminal.env_project"},
    {kSet, "and the CMake preset's", "terminal.env_preset"},
    {kSet, "and the run configuration's", "terminal.env_run"},
    {kSet, "and the folder's .env file", "terminal.env_file"},

    {kHead, "building"},
    {kSet, "after a build: a memory region or a flash partition this full, in %, is warned of (0: only one that is too small)", "build.region_warn"},
    {kSet, "a task that ends while blit is behind another window says so in a notification of the system's", "build.notify"},
    {kSet, "a test run, task or job longer than this that ends behind another window says so too (0: never)", "notify.job_seconds"},
    {kSet, "kinds of message kept out of the boxes, still in the history (\"build\", \"git\", \"lsp\" ...: Mute on a message)", "notify.muted"},
    {kSet, "the command search, the fixes menu and right-click menus ordered by what is open and by use; false: always the same order", "editor.likeliest_first"},
    {kSet, "how often each command is run counted, on this machine only: the command search's order, \"Show the commands you use most\"", "history.commands"},
    {kSet, "the answers to blit's questions kept, and what was looked for, on this machine only: Up in the same question, Option+Up in Find (never a password or a token)", "history.answers"},
    {kSet, "\"Benchmark commands\": each command's runs before the timed ones (its files read into the cache)", "bench.warmup"},
    {kSet, "the fewest timed runs of each command", "bench.runs"},
    {kSet, "more runs of a quick command, until they took this many seconds (1,000 runs at most)", "bench.seconds"},
    {kSet, "each run of a task or script kept with its commit, inputs and outputs, for \"Where did this file come from?\"", "build.provenance"},
    {kSet, "the most the builds kept to compare later ones with take, in MB, for each project: those of no commit go first, then the oldest commits' (0: none are kept)", "build.kept_mb"},
    {kSet, "the most the files kept with finished runs take, in MB, for each project: the oldest run's go first, a pinned run's never (0: none are kept)", "build.results_mb"},

    {kHead, "tests"},
    {kSet, "CTest's tests run at once: 0, as many as the machine has cores; 1, one at a time (tests that share state)", "test.jobs"},
    {kSet, "\"Run the test many times\": how many runs it offers one at a time, and under rr", "test.max_runs"},
    {kSet, "how the tests are told to write their expected files, where \"Review the changed expected files\" does not find it: variables (\"UPDATE_GOLDEN=1\"), or an option (\"--update-golden\")", "test.golden_update"},
    {kSet, "more files that are tests' expected ones, as globs: { \"tests/data/*.txt\" }", "test.golden_files"},
    {kSet, "and how many, many at once", "test.stress_runs"},
    {kSet, "how many of those at once: 0, as many as the machine has cores", "test.stress_jobs"},
    {kSet, "a run still going after so long is stopped, and has failed (a deadlock); or ten times what the test last took, where that is more", "test.stress_seconds"},
    {kSet, "pytest runs with Hypothesis's observability on: each property's cases counted", "test.hypothesis_stats"},

    {kHead, "the hardware on the desk"},
    {kSet, "more machines whose probes, cables, ports and meters the Devices tab lists, as ssh names them: { \"labpc\" }", "devices.machines"},
    {kSet, "the Labgrid coordinator the Board farm tab asks: \"lab.example:20408\" (else LG_COORDINATOR)", "farm.coordinator"},
    {kSet, "how long a board is reserved for, where the farm wants a length (Jumpstarter)", "farm.lease_minutes"},

    {kHead, "serial ports"},
    {kSet, "a serial tab's speed when the board's run configuration gives none", "serial.baud"},
    {kSet, "what Return sends to the port: \"cr\", \"lf\" or \"crlf\" (each tab can change it)", "serial.line_end"},
    {kSet, "look in a connected board's flash for a crash dump nobody has read (\\ h H c reads one)", "flash.dump_look"},
    {kSet, "the erases a sector of the board's flash is rated for, which flash wear is a share of", "flash.rated_erases"},
    {kSet, "what Return sends down an RTT channel: \"cr\", \"lf\" or \"crlf\" (each tab can change it)", "rtt.line_end"},

    {kHead, "waves and timelines"},
    {kSet, "the memory a dump's waves may take: reading one stops there, and says how far it got", "timeline.max_mb"},
    {kSet, "a dump on another machine: its rows fetched before they are on show, up to this (past it, as they come on show)", "wave.remote_fetch_mb"},
    {kSet, "the values at a wave tab's cursor shown after the lines of the design's source that name them", "wave.source_values"},

    {kHead, "updates"},
    {kSet, "at the start, and once a day while open: a newer release looked for on GitHub", "updates.check"},
    {kSet, "which releases: \"stable\", or \"preview\" for the pre-releases too (signed and checked the same way)", "updates.channel"},
    {kSet, "and installed without asking (it starts next time) where the installer, an AppImage or Applications put blit; false: asked first", "updates.auto"},

    {kHead, "crashes"},
    {kSet, "true: a crash of blit's own written into its cache (crashes/) and offered at the next start; with the last commands run before it; nothing is sent anywhere", "crash.reports"},

    {kHead, "performance"},
    {kSet, "true: the performance HUD over the window (frame times, each subsystem's share, the memory); \"Performance HUD (on or off)\", \\ xh", "perf.hud"},
    {kSet, "a cache line's bytes, for \"Mark the fields threads share a cache line on\" (64, 128); 0: this machine's", "perf.cache_line"},

    {kHead, "keys and scripts"},
    {kSet, "what <leader> in a mapping stands for (Space; the command menu does not open on this key)", "keys.leader"},
    {kSet, "how long the first keys of a mapping wait for the rest", "keys.timeout_ms"},
    {kSet, "a script that runs longer than this in one go is stopped", "script.timeout_ms"},
    {kSet, "and a handler on the way of typing (CursorMoved, TextChanged, completion, hover), sooner", "script.input_timeout_ms"},
    {kSet, "a shader run live (\"Run the shader live\") that has drawn no frame in this long is stopped", "shader.timeout_ms"},
    {kSet, "the most memory the scripts' Lua may hold: a script that needs more is stopped", "script.memory_mb"},
    {kSet, "the most each plugin may keep on disk (blit.store and blit.db)", "script.storage_mb"},
    {kSet, "how long \"Arm hardware for scripts\" lets scripts flash, reset or write to boards", "script.hardware_arm_minutes"},
    {kSet, "a cloned folder's .blit/init.lua, .blit/env, .blit/run.json wait until you trust the folder", "trust.projects"},
    {kSet, "the \"debug\" layout switched in while a debug session runs, and back after", "layout.debug"},
    {kSet, "a main-loop turn longer than this is noted in the slow-operation log (Show blit's own state)", "diag.slow_ms"},
    {kText, R"lua(Mappings, commands and events. For example:
blit.map("i", "jk", "<Esc>")
blit.map("n", "<leader>w", ":w<CR>")
blit.command("Hello", function(a) print("Hello " .. a.args) end)
blit.on("BufWritePost", { pattern = "*.lua" }, function(e) print("saved " .. e.file) end))lua"},
    {kText, R"lua(A panel, a button, a status item and a key of the command menu of one's own
(the manual's "Panels, buttons and the menu" has the rest). For example:
blit.panel.add("todo", { title = "To do", icon = "list", rows = { "write the tests", "ship it" },
                         open = function(row) blit.notify(row) end })
blit.toolbar.add("todo", { icon = "list", tip = "To do", run = function() blit.panel.toggle("todo") end })
blit.status.add("todo", { text = "2 to do", run = function() blit.panel.show("todo", { focus = true }) end })
blit.menu.add("T", "to do", function() blit.panel.toggle("todo") end)
An item of the editor's right-click menu, and how the side panel and the right look:
blit.menu.context("editor", "upper", { label = "Upper case", run = function() blit.normal("U") end,
                                       when = function(c) return c.selection ~= nil end })
blit.layout.set({ panel = "files", width = 36, right = "outline" })
A plugin being written, loaded from its own folder (saving one of its files runs it again):
blit.plugin.load("~/Dev/my-plugin"))lua"},
    {kText, R"lua(The GPU's tools on a machine (by its name; "here" for this one), for the
Profile tab's GPU kinds: each the words its command starts with.
blit.gpu.engines.here = { rocprofv3 = "rocprofv3", rocprof_compute = "rocprof-compute", analyze = { "python3", "/opt/rocm/bin/rocprof-compute" } })lua"},
    {kText, R"lua(A tool's messages as problems (the manual has Questa's, Xcelium's and UVM's):
blit.build.matcher("mytool", { pattern = "^(%a+): ([^:]+):(%d+): (.*)$", severity = 1, file = 2, line = 3, message = 4 }))lua"},
};

constexpr size_t kRule = 64;     // a heading's dashes
constexpr size_t kAlignAt = 48;  // a longer line's words follow it, and do not push the others' out

std::string setting_line(const Config& defaults, const SettingPart& p) { return "-- blit.opt." + std::string(p.key) + " = " + config_lua(config_get(defaults, p.key)); }

}  // namespace

std::span<const SettingPart> setting_parts() { return kParts; }

std::string_view setting_about(std::string_view key) {
    for (const SettingPart& p : kParts)
        if (p.kind == kSet && key == p.key) return p.text;
    return {};
}

const std::string& settings_template() {
    static const std::string made = [] {
        const Config defaults = make_config();
        const std::span<const SettingPart> all = setting_parts();
        std::string out;
        for (size_t i = 0; i < all.size();) {
            const SettingPart& p = all[i];
            if (p.kind == kHead) {
                out += "\n" + std::string(kRule, '-') + " " + p.text + "\n";
                ++i;
                continue;
            }
            if (i && all[i - 1].kind != kHead && !(p.kind == kSet && all[i - 1].kind == kText)) out += "\n";
            if (p.kind == kText) {
                for (std::string_view t = p.text;;) {
                    const size_t nl = t.find('\n');
                    const std::string_view line = t.substr(0, nl);
                    out += (line.empty() ? "--" : "-- ") + std::string(line) + "\n";
                    if (nl == std::string_view::npos) break;
                    t.remove_prefix(nl + 1);
                }
                ++i;
                continue;
            }
            // The settings one after another, their words in a column.
            size_t end = i, wide = 0;
            for (; end < all.size() && all[end].kind == kSet; ++end)
                if (const size_t n = setting_line(defaults, all[end]).size(); n <= kAlignAt) wide = std::max(wide, n);
            for (; i < end; ++i) {
                std::string line = setting_line(defaults, all[i]);
                if (line.size() < wide) line.resize(wide, ' ');
                out += line + "  -- " + all[i].text + "\n";
            }
        }
        return out;
    }();
    return made;
}

}  // namespace blit
