#pragma once
// Settings: the defaults, and what init.lua sets with blit.opt (see
// init.example.lua for every one). A setting that is wrong becomes a
// warning and the default stays in place, so a typo never stops the editor
// from opening.
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct Rgb {
    float r = 0, g = 0, b = 0;
};

// How one kind of token is drawn.
struct TokenStyle {
    Rgb color;
    bool italic = false, bold = false;
    bool underline = false, strike = false;
};

struct ThemeColors {
    Rgb background, foreground, selection, cursor, scrollbar;
    // Language server display: the four kinds of diagnostic, quiet and
    // emphasized text in popups, and the popups themselves.
    Rgb error, warning, info, hint, muted, accent, popup, popup_border;
    // The lines that mark levels of indentation: the first level's colour,
    // the second's, and so on, starting over after the last (at most six).
    std::vector<Rgb> guides;
    // Brackets by how deep they are: the first pair's colour, the second's,
    // round and round (none: they are punctuation like any other).
    std::vector<Rgb> brackets;
    // The terminals' 16 colours (black, red, green, yellow, blue, magenta,
    // cyan, white, then their bright ones); none: blit's own, for a light
    // or a dark background.
    std::vector<Rgb> ansi;

    // What the theme says about one tree-sitter capture name ("keyword",
    // "string.escape"). An entry sets only some of colour, italic and bold;
    // the rest comes from the capture's parents.
    struct Entry {
        std::string capture;
        Rgb color;
        bool has_color = false;
        std::int8_t italic = -1, bold = -1;  // 1 on, 0 off, -1 not said here
        std::int8_t underline = -1, strike = -1;
    };
    std::vector<Entry> syntax;

    // The style of a capture. Each of colour, italic and bold comes from the
    // nearest of: its own entry, then its parents' ("a.b.c" looks at "a.b",
    // then "a"). With no entry at all it is plain foreground text.
    TokenStyle syntax_style(std::string_view capture) const;
    Rgb syntax_color(std::string_view capture) const { return syntax_style(capture).color; }
    // Adds what `e` sets to the capture's entry, leaving the rest of it alone.
    void set_syntax(const Entry& e);
    void set_syntax(std::string_view capture, Rgb c);
};

// Where the tree-sitter grammar for a language comes from: a repository on
// GitHub at a fixed revision. In the settings file, a grammar with the name
// of a built-in one starts from that and changes what it lists. (Each field
// may be left out where one is made: {.name = ..., .repo = ...}.)
struct GrammarSource {
    std::string name{};                     // blit's name for the language: "cpp"
    std::string repo{};                     // "owner/name" on GitHub
    std::string rev{};                      // the commit (or tag) to fetch
    std::string path{};                     // folder in the repository that holds src/parser.c; "" = the top
    std::vector<std::string> inherits{};    // languages whose highlight queries come before its own
    std::vector<std::string> extensions{};  // file endings that are this language: "rs" (settings only)
    // Another language whose parser and highlight queries this one uses,
    // under its own name (so with its own servers, none unless one names
    // it): "cpp" for Metal. Such a grammar has no repo of its own.
    std::string parser{};
    std::string comment{};                  // what starts a line comment, "//"; or the two ends, "/* %s */" (Vim's commentstring)
    std::vector<std::string> filenames{};   // whole file names that are this language, * and ? as in a shell: "Kconfig", "*_defconfig"
    std::string display{};                  // its name as the status bar shows it ("name" in init.lua): "GLSL"
    // Where the highlight query comes from when the grammar's repository
    // has none: "owner/name@commit:folder" on GitHub, the folder holding
    // highlights.scm (built-in grammars only).
    std::string queries{};
    // Grammars installed along with it: the languages its files have inside
    // them that it cannot do without (Markdown's inline text: emphasis,
    // code spans, links). They are no language a file is in.
    std::vector<std::string> with{};
    // More highlight queries, after its own, that a language which inherits
    // from this one does not get (JavaScript's for JSX, which TypeScript's
    // grammar has no such nodes for): a file of the grammar's repository, or
    // "owner/name@commit:file" on GitHub (built-in grammars only).
    std::vector<std::string> more{};
    bool operator==(const GrammarSource&) const = default;
};

// How to run one language server. In the settings file, a server with the
// name of a built-in one starts from that and changes what it lists.
// A host's own (remote.hosts.NAME, NAME as ssh://NAME/ writes it): what
// every program blit starts there has (env), the command they are started
// under there (wrap: apptainer exec --rocm img.sif), the folder blit's
// agent and cache are kept in there in place of ~/.cache/blit, and what the
// agent is started under (via: srun into a job's node).
struct HostSettings {
    std::vector<std::string> env;   // "NAME=value"
    std::vector<std::string> wrap;  // a command's words, the program's after them
    std::string agent_dir;          // ("" for ~/.cache/blit; $HOME, $USER and the like are the shell's there)
    std::vector<std::string> via;   // what the agent itself is started under there (srun --jobid=48211 --overlap)
    std::string color;              // its tabs' and the status bar's colour ("#RRGGBB"; "": one made from its name; "none": none)
    bool forward_agent = false;     // ssh's agent forwarded there (ssh -A), for git's pushes and signing with the keys here
    bool control_master = false;    // ~/.ssh/config's ControlMaster used (else not: a stale master would hold up reconnecting)
    bool operator==(const HostSettings&) const = default;
};

// A port reached, named (remote.ports.NAME), for "Reach a port…" to offer:
// the machine (none: the project's) and what is typed for it there ("8888",
// "9000:localhost:8888", "-R 9000:3000").
struct PortPreset {
    std::string host;
    std::string forward;
    bool operator==(const PortPreset&) const = default;
};

struct LspServer {
    std::string name;
    std::vector<std::string> command;    // program and arguments
    std::vector<std::string> languages;  // blit's language names: "cpp", "python", ...
    std::vector<std::string> roots;      // files that mark the top folder of a project
    std::string init_options;            // JSON for the server's initializationOptions, or empty
    std::string settings;                // JSON the server may ask for, or empty
    bool enabled = true;                 // false: never start this one
    // The protocol's name for a language, where the server wants another
    // than blit's: by blit's name ("cuda": "cuda-cpp"), "" for every one.
    std::map<std::string, std::string, std::less<>> language_ids;
    // What it is for, beside the file's own server: "diagnostics",
    // "formatting", "actions". Empty (or "all"): everything; a file has one
    // such server, the first installed, and every installed server with
    // roles for its language beside it (lsp.cpp, Lsp::open).
    std::vector<std::string> roles;
    // (Blit's own, not a setting: workspace/executeCommand calls made once
    // it is up, each {"command": ..., "arguments": [...]}: slang-server's
    // slang.setBuildFile with the project's file list.)
    std::vector<std::string> start_commands;
    // settings and init_options written as Lua tables in init.lua (settings
    // = { MATLAB = { indexWorkspace = true } }): each value's dotted path in
    // it, and the value as JSON, put into their JSON by lsp_server_list.
    std::vector<std::pair<std::string, std::string>> settings_at = {}, init_options_at = {};
    // (Blit's own, not a setting: NAME=value put in its environment when it
    // starts here: vhdl_ls's VHDL_LS_CONFIG, the project's libraries.)
    std::vector<std::string> env = {};
    // (Blit's own, not a setting: a file and the words in it that make its
    // folder a whole workspace's, above the projects in it, each with its
    // own marker: Cargo.toml with [workspace]. The server is that folder's,
    // one for all of them.)
    std::vector<std::string> workspace = {};
    // (Blit's own: what to say where it cannot start as it is installed,
    // words its log then has and what to do about it.)
    std::vector<std::string> cannot_start = {};
    // (Blit's own, not a setting: the npm package its program must come from
    // and the least major version of it, where an older one has the program
    // but no server in it: TypeScript's tsc, a server from 7 on. An older
    // one is passed over, as if it were not installed.)
    std::string package = {};
    int package_major = 0;
    // (Blit's own, not a setting: what in a folder says that its project uses
    // this server's checker, a file ("ty.toml") or a table of one
    // ("pyproject.toml:[tool.ty]"): of those installed, it is then the first.)
    std::vector<std::string> configured_by = {};
    // (Blit's own, not a setting: it asks for its settings as it starts and
    // never again. The project's Python, found later or changed, starts it
    // again.)
    bool settings_once = false;
    // (Blit's own, not a setting: how messages of its begin that are only
    // logged, not shown: what it says is missing, blit gave it another way.)
    std::vector<std::string> not_said = {};
    bool operator==(const LspServer&) const = default;
};

struct Config {
    // [font]
    std::string font_family;  // family name or file path; empty = a system monospace font
    std::string font_style = "Regular";
    float font_size = 13;      // points
    float line_height = 1.0f;  // multiplies the font's own line spacing
    float font_contrast = 1.0f;  // how much heavier the code's glyph edges are drawn, as the UI's text is (0: as FreeType draws them)
    bool ligatures = false;
    std::vector<std::string> font_features;  // OpenType features: "ss01", "zero", "-calt"

    // [theme]
    std::string theme_dark = "blit-dark";    // used when the system is in dark mode
    std::string theme_light = "blit-light";  // used when it is in light mode
    std::map<std::string, ThemeColors, std::less<>> themes;  // built in, plus [themes.NAME]

    // [editor]
    u32 tab_width = 4;
    bool line_numbers = true;   // a column of line numbers left of the text
    // Vim's relativenumber with number: the cursor's line shows its own
    // number, every other line how far it is from the cursor (what to put
    // before j or k to get there). Only with Vim's modes on.
    bool relative_numbers = true;
    bool indent_guides = true;  // a coloured line down each level of indentation
    u32 indent_width = 0;       // columns per level for those lines; 0 = worked out from each file
    u32 pins_max = 4;           // files that can be pinned in a project folder (Alt-1 to Alt-4 go to the first four)
    u32 scrolloff = 0;          // lines kept in view above and below the cursor (Vim's 'scrolloff')
    // Vim's 'clipboard': "unnamedplus" (y, d, c and p with no register use
    // the system clipboard, as "+ does), "unnamed" (the same with "*: on
    // Linux the PRIMARY selection), "unnamed,unnamedplus" (both), "" (only
    // "+ and "* do).
    std::string clipboard;
    u32 undo_levels = 1000;  // the most undo steps a file keeps (Vim's 'undolevels'); the oldest go, and with them the text only they held
    // blit's agent on another machine: minutes it waits with nothing working
    // and no blit attached before it ends, and hours it keeps what is working
    // with no blit attached.
    u32 agent_idle = 10, agent_keep = 24;
    std::string slurm_salloc = "--nodes=1 --time=1:00:00";  // what "Slurm: An interactive allocation…" offers salloc at first (slurm.salloc)
    float slurm_poll = 5;  // seconds: the quickest the queue is asked while a job of blit's is in it (less often the longer nothing changes)
    bool remember_passwords = false;  // what ssh asks for (a password, a key's passphrase) kept in the system's keychain once typed, and answered from it (remote.remember_passwords)
    std::string share_name;  // the name the others in a shared session see you by; empty: your user name (share.name)
    // Programs blit runs asking in its box for a password or passphrase (GIT_ASKPASS, SSH_ASKPASS, SUDO_ASKPASS, here and
    // there: remote.askpass), interactive shells' terminals there too (remote.askpass_terminals), given up after so many
    // seconds unanswered (remote.askpass_timeout).
    bool askpass = true, askpass_terminals = false;
    u32 askpass_timeout = 120;
    bool ports_detect = true;  // the project's machine's listening ports looked at every few seconds, a new one offered (remote.ports_detect)
    bool host_colors = true;  // each machine's tabs and its name in the status bar in a colour of its own (remote.host_colors)
    std::map<std::string, HostSettings> remote_hosts;  // remote.hosts.NAME
    std::map<std::string, PortPreset> remote_ports;    // remote.ports.NAME
    u32 remote_poll = 5;  // seconds between looks at another machine's folder where its agent cannot watch it (remotewatch.hpp)
    bool tab_bar = true;        // the row of open files along the top
    bool toolbar = true;        // the studio frame: a toolbar, labelled tool window strips, headers (appstudio.cpp); off: the plain one
    std::string leader = "\\";  // the key that opens the command menu in Normal mode (appleader.cpp): "\\" (backslash), another key (",", "space"), or "none"
    bool status_bar = true;     // the row across the bottom: the repository, the file, the cursor, problems
    bool quiet_progress = true;  // notes of what is under way said by the status bar's one progress, not in boxes (appstatus.cpp)
    bool quiet_gutter = true;    // the gutter's column of signs (breakpoints, tests, fixes, plugins' marks) only once a file has had one (apptabs.cpp)
    bool breadcrumbs = true;    // under each split's tabs: the file's folders and name, and the definitions the cursor is in
    bool colour_swatches = true;  // each colour in the text underlined in itself (appcolour.cpp)
    bool sticky_scroll = true;  // the lines that open the scopes the top of the view is in, pinned there
    bool close_pairs = true;    // an opening bracket or quote typed puts in its closer (see App::pair_text)
    bool start_screen = true;   // started with no file: the start screen (what to do first, what was opened lately)
    std::string autosave = "off";  // files with changes saved by themselves: "off", "focus" (their tab or blit left), "pause" (nothing typed in them for autosave_ms) (appautosave.cpp)
    u32 autosave_ms = 1000;        // editor.autosave_ms
    bool restore = true;        // a project folder opened again: its tabs, splits, cursors and side panel as they were left
    bool modal = true;          // Vim's modes and keys; false: an editor where typing types
    // Vim's 'ignorecase' and 'smartcase' for / ? :s :g (\c and \C in a pattern still decide).
    bool ignore_case = false, smart_case = false;
    bool whitespace = false;    // spaces and tabs drawn as faint marks (Vim's 'list')
    bool redact_secrets = true; // secrets drawn masked: a .env's values, a config's passwords, tokens anywhere, in terminals too (redact.hpp)
    u32 ruler = 0;              // a faint line down after this column (Vim's 'colorcolumn'); 0: none

    // [syntax]
    bool syntax = true;         // highlight with tree-sitter when a grammar is installed
    float syntax_max_mb = 32;   // files larger than this stay plain
    std::vector<std::string> parser_dirs;  // extra folders with <language>.so grammars
    std::vector<std::string> query_dirs;   // extra folders with <language>/highlights.scm
    std::vector<std::string> syntax_install;  // grammars blit fetches and builds if they are not installed
    bool syntax_auto_install = false;         // also the grammar of any file that is opened
    std::vector<GrammarSource> grammars;      // [syntax.grammars.NAME]
    bool syntax_italic = true;  // false: draw nothing in italics, whatever the theme says
    bool syntax_bold = true;    // same for bold
    bool syntax_brackets = true;  // brackets coloured by how deep they are (the theme's `brackets`, round and round)

    // [lsp]
    bool lsp = true;                 // start a language server when one is installed for the file type
    float lsp_max_mb = 8;            // files larger than this get none
    bool lsp_completion = true;      // offer completions while typing (Ctrl+Space always does)
    bool word_completion = true;     // where no server completes a file: its words and one's own snippets
    bool postfix_completion = true;  // `expr.if`, `expr.ret` and the like offered after a dot, and put round the expression
    bool final_newline = true;       // a newline put at a file's end as it is saved, where it has none (Vim's fixendofline)
    bool lsp_inline = true;          // show the message of a problem at the end of the cursor's line
    float lsp_hover_ms = 350;        // how long the mouse rests before a hover popup
    bool lsp_format_on_save = false; // the server formats a file before it is written
    // A program that formats a language's files, stdin to stdout, by
    // language ({file} in its words: the file's path): "Format the file"
    // and formatting on save use it before a language server.
    std::map<std::string, std::vector<std::string>> format_programs;
    bool format_on_save = false;     // the program formats a file before it is written
    bool format_changed_lines = false;  // formatting on save changes only the lines changed since the last commit
    bool lsp_inlay_hints = false;    // parameter names and deduced types between the characters, as the server gives them
    bool lsp_semantic = true;        // the server's colours (semantic tokens) over tree-sitter's, where it says more
    bool lsp_uses = true;            // the other uses of the symbol at the cursor marked, once it has rested
    bool spell = true;               // the words of comments, strings and prose checked (appspell.cpp)
    std::string spell_language = "en";  // the languages they may be in: "de", "pt_BR", "en,de" (Vim's 'spelllang')
    bool update_check = true;        // the latest release looked for at the start, once a day (appupdate.cpp)
    int perf_cache_line = 0;         // a cache line's bytes, for which fields share one (0: this machine's)
    bool perf_hud = false;           // the performance HUD over the window: frame times, each subsystem's share, the memory (appperfhud.cpp)
    bool crash_reports = false;      // a crash of blit's own written down where only this machine has it, and offered at the next start (crash.cpp)
    bool update_auto = true;         // and a newer one installed without asking, where blit was installed to update itself (appupdate.cpp)
    std::string update_channel = "stable";  // which releases: "stable", or "preview" for the ones before them too (updatekeep.hpp)
    bool watch = true;               // the working folder watched for what changes on disk (apppanel.cpp)
    std::string watch_poll = "network";  // which folders are looked at every few seconds rather than heard: "network" (NFS, SMB, sshfs), "always", "never" (watch.hpp)
    bool state_in_repo = false;      // what blit makes for a project (profiles, sizes, waves, bench results) kept in its .blit/, not blit's state folder (fsio.hpp)
    bool native_dialogs = false;     // Open a file, Open a folder and Save as in the system's dialogs (the desktop portal's on Linux), not blit's box
    int kept_mb = 1024;  // the most the builds kept to compare later ones with take, for each project (keptbuilds.hpp; 0: none kept)
    int results_mb = 2048;           // the most the files finished runs made take, in MB, for each project (runresults.hpp)
    bool provenance = true;          // each run of a task or script kept with its commit, inputs and outputs: "Where did this file come from?" (appprov.cpp)
    bool history_commands = true;    // how often each command is run counted, on this machine alone: the command search's order, "Show the commands you use most" (appcmduse.cpp)
    bool likeliest_first = true;     // the command search, the fixes menu and the right-click menus ordered by what is open and by use (false: always in the same order) (appactionrank.cpp)
    bool history_answers = true;     // the answers to blit's questions kept, on this machine alone: Up in the same question, Option+Up in the find box (appcmduse.cpp)
    int bench_warmup = 3;            // "Benchmark commands": each command's runs that are not timed, first (cmdbench.hpp)
    int bench_runs = 10;             // the fewest runs timed of each
    double bench_seconds = 3;        // and more of them, until they took this long
    int region_warn = 90;            // after a build: a memory region, or a flash partition, this full (%) is warned of (0: only one that is too small) (appflashlayout.cpp)
    bool build_notify = true;        // a task that ends while blit is behind another window says so in a system notification (appbuild.cpp)
    bool term_integration = true;    // a terminal's shell started with blit's shell integration: its prompts and commands marked (shellint.hpp)
    double term_split_height = 0.3;  // the terminals' split's height when it opens: a share of the space under it (below 1), or rows (appterm.cpp)
    bool term_notify = true;         // a program's notification (OSC 9, 777) said by the system while blit is behind another window, else on the bottom line
    bool term_bell = true;           // a bell rung in a terminal that is not looked at is said (appterm.cpp)
    double term_notify_after = 10;   // and there, a command that ended after it ran at least so many seconds (0: none)
    // Paths a program printed that are not here (a build in a container,
    // CI's log, another machine's), mapped to the project's files before a
    // file:line is opened: each prefix to its folder (from the project's
    // folder when not whole), longest first (paths.map); then, if
    // paths.auto, the path's leading folders left off one by one until it
    // names a file in the project (pathmap.hpp).
    std::vector<std::pair<std::string, std::string>> path_map;
    bool path_auto = true;
    // Predictive echo (after Mosh: Winstein and Balakrishnan, USENIX ATC
    // 2012) in a terminal on another machine: what is typed shown at once,
    // underlined until the machine's echo says it; "auto" once an echo has
    // taken 30 ms or more, "on", "off". Never for a full-screen program.
    std::string term_predict = "auto";
    // What a terminal's program may do to the clipboard (OSC 52, as tmux
    // and Vim over ssh set it): "allow" (and say so), "ask" first, "off".
    std::string term_osc52 = "allow";
    // How long each command took said beside its prompt; an output of more lines
    // than this folded as its command ends, if it did well (0: none is).
    bool term_command_times = true;
    int term_fold_over = 0;
    bool term_keep = true;        // a terminal's program runs on when blit quits, crashes or is updated, and is joined again (termkeep.hpp, appkept.cpp)
    double term_keep_idle = 24;   // the hours one with no blit may be idle before it ends (0: it does not)
    int term_scrollback = 10000;  // lines a terminal keeps above its screen (terminal.scrollback)
    // commands.fpga, .hdl, .mcu, .esp32, .stm32, .gpu, .matlab: each kind's
    // commands offered when the project has that kind ("auto"), always
    // ("on") or never ("off"), in the command search, the command menu and
    // the menu bar.
    std::string cmd_fpga = "auto", cmd_hdl = "auto", cmd_mcu = "auto", cmd_esp = "auto", cmd_stm = "auto", cmd_gpu = "auto", cmd_matlab = "auto";
    // commands.verification, .instruments, .share, .architecture, .eda and
    // .analysis: families of commands beyond the daily work (UVM and
    // regressions; SCPI, PPK2, CAN, BLE, USB descriptors, MCUboot, TrustZone,
    // Wokwi; live share; the architecture tools; KiCad, SPICE, Simulink;
    // mutation testing, Coz, RAPL, Triton and the like), offered as the
    // project has them ("auto", the default: as without the setting), always
    // ("on") or never ("off"), in the command search, the command menu and
    // the menu bar.
    std::string cmd_verification = "auto", cmd_instruments = "auto", cmd_share = "auto", cmd_architecture = "auto", cmd_eda = "auto", cmd_analysis = "auto";
    bool term_paste_confirm = true;  // a paste of several lines into a shell that has not asked for bracketed paste is asked about first
    // What a new terminal's shell is given besides the login shell's own: the
    // project's environment (.blit/env, direnv, mise), the CMake preset's,
    // the run configuration's, and the folder's .env file (appterm.cpp).
    bool term_env_project = true;
    bool term_env_preset = true;
    bool term_env_run = true;
    bool term_env_file = true;
    std::string farm_coordinator;               // the board farm's address, as labgrid-client's -x has it ("": as it is set up itself) (appfarm.cpp)
    int farm_lease_minutes = 120;               // how long a farm's board is reserved for, where that has a length (Jumpstarter)
    std::vector<std::string> debug_bundle_leave_out;  // words left out of a debug bundle besides the secrets blit finds (appbundle.cpp)
    std::vector<std::string> devices_machines;  // more machines whose hardware the Devices tab lists, as ssh names them (appdevices.cpp)
    bool flash_dump_look = true;      // a connected board's flash looked at for a crash dump nobody has read (appflashdump.cpp)
    int flash_rated_erases = 100000;  // how many erases a sector of flash is rated for: what its wear is measured against (appflashwear.cpp)
    u32 serial_baud = 115200;        // a serial port's speed when its board says none (appserial.cpp)
    std::string serial_line_end = "cr";  // what Return sends to a serial port: "cr", "lf" or "crlf"
    std::string rtt_line_end = "lf";     // and to an RTT channel's down-channel (apprtt.cpp)
    std::string fpga_warm_build = "auto";  // a Vivado build in the Tcl console's warm session: "auto" (when one is running), "always" (one started), "never"
    std::string hdl_filelist;        // the design's file list, by name or path in the working folder ("": files.f, rtl.f, ... found there)
    std::string hdl_lint = "auto";   // the lint run on a saved Verilog source: "auto" (Verilator, else verible), "verilator", "verible", "none"
    std::string docstring_style = "google";  // a Python docstring written from a def's signature (/** and """ then Enter): "google", "numpy" or "sphinx"
    std::string hdl_drivers = "design";  // gD's drivers and loads: "design" through the elaborated design (yosys), "text" the lines of its module that name it
    bool hdl_checks = true;          // blit's own checks of HDL sources (latches, = and <= in the wrong kind of block, sensitivity lists, resets, clocks, clock domain crossings)
    bool hdl_signal_notes = true;    // each signal's width and clock domain after the line that declares it
    std::string hdl_simulator = "auto";  // what runs a testbench from its gutter mark: "auto" (the project's own, from .blit/sim.json or its Makefile, else Icarus, else Verilator, else xsim; a VHDL one GHDL, else nvc, else xsim), "icarus", "verilator", "xsim", "ghdl", "nvc"
    std::string gpu_arch;            // the GPU architecture the ISA tab compiles for ("gfx942", or one a vendor: "gfx942;sm_90"; "": the compile command's first, else the machine's own)
    std::string gpu_scabbard_path;   // the folder of LLNL's Scabbard (libinstr.so in it), on the project's machine; "": $SCABBARD_PATH, else ROCm's own scabbard folder
    bool gpu_status = false;         // the GPU's use in the status bar, while something of this session runs on it
    bool wave_source_values = true;  // the values at a wave tab's cursor after the lines of its design's source that name them
    float wave_remote_fetch_mb = 512;  // a dump on another machine up to this is fetched here and read (in parts, its progress on the bottom row); past it, not shown
    float timeline_max_mb = 2048;    // the memory a timeline's lanes (a dump's waves) may take: reading one stops there, and says so (wave.hpp)
    float presentation_size = 0;     // the text's size in presentation mode (0: 1.6 times what it is)
    bool presentation_keys = true;   // the keys pressed shown in presentation mode (never a password's or a terminal's)
    bool presentation_quiet = true;  // messages nobody asked for held in presentation mode, how many said on leaving it
    float ui_scale = 1;              // the interface (bars, panels, menus, messages) this many times its size; the text has its own (Cmd+=)
    bool soft_wrap = false;          // long lines go on in the rows under them, in every file (appwrap.cpp)
    std::vector<std::string> soft_wrap_languages = {"markdown"};  // and in these languages' files
    float large_file_mb = 8;         // a larger file opens with no language server and no soft wrap, until asked (appbigfile.cpp); 0: none by its size
    u32 long_line = 10000;           // and one with a line longer than this many bytes (minified code); 0: none by its lines
    bool minimap = true;             // the file's lines small down the right of a wide enough split (appminimap.cpp)
    bool local_history = true;       // each file's text kept at its saves and while it is typed in (apphistory.cpp)
    bool persistent_undo = true;     // a file's undo history (and the undo tree's branches) kept when it is closed, and read back when it is opened as it was (appundo.cpp)
    bool paste_reindent = false;     // lines pasted (p, P, Cmd+V) moved in or out to the cursor's line's indentation, as ]p does (appedit.cpp)
    bool paste_strip_prompts = true; // lines pasted that all start with a prompt (>>> and ... in Python, $ in a shell's) pasted without it
    bool trim_trailing = false;      // trailing white space trimmed on save (where .editorconfig says nothing of it), from the lines changed
    bool trim_whole_file = false;    // trailing white space trimmed on save from every line, not only those changed since the last commit
    bool primary_selection = true;   // Linux: what is selected is the PRIMARY selection, and the middle button pastes it
    float clipboard_history = 50;    // copies and yanks kept for the clipboard history's list (0: none)
    bool keep_scratch = true;        // the untitled tabs kept through a quit and back at the next start (appscratch.cpp)
    bool lsp_ref_counts = true;      // how many references each definition on show has, after its line
    bool lsp_ref_counts_set = false; // (set in the settings: then asked of servers that search the whole project for each, as pyright, too)
    bool lsp_code_lenses = true;     // the servers' code lenses, after their lines
    bool sql_check = true;           // a .sql file's statements checked by its database as they are typed
    bool lsp_signatures = true;      // a C or C++ declaration and its definition that no longer match, marked in both
    // The kinds of code action made before a file is written, in order
    // ("source.organizeImports", "source.fixAll"): none unless set.
    std::vector<std::string> lsp_actions_on_save;
    std::vector<LspServer> lsp_servers;  // [lsp.servers.NAME], tried before the built-in ones

    // [debug], [test], [python], [docs], [matlab]
    bool debug_registers = false;     // a board's registers after the lines that name them (asked for: reading them is the board's business)
    bool debug_inline_values = true;  // while stopped, the values of the variables a line names after its end
    std::string debug_precision_path;  // the folders of the Valgrinds that have a precision checker (Herbgrind, Verrou), a colon between, on the program's machine; "" those on PATH
    std::string spec_path;            // [spec] the folders of the specifications' checkers and their .jar files, a colon between, on the specification's machine; "" those on PATH and where they are usually put
    bool spec_errors = true;          // a specification read for errors as it is opened and saved
    bool debug_debuginfod = true;     // gdb fetches the debug info and sources a library lacks from the servers DEBUGINFOD_URLS names (where it names any)
    int test_repeat = 100;            // "Run the test until it fails": how many runs at most
    int test_jobs = 0;                // CTest's tests run at once (ctest -j): 0, as many as the machine has cores; 1, one at a time (tests that share state)
    int test_stress_runs = 1000;      // "Stress the test": how many runs the question offers
    int test_stress_jobs = 0;         // and how many of them at once: 0, as many as the machine has cores
    int test_stress_seconds = 60;     // and how long one may take before it is stopped and counted as failed (a deadlock)
    bool test_hypothesis = true;      // pytest runs with Hypothesis's observability on: each property's cases counted
    std::string test_golden_update;   // what makes the tests write their expected files again, for "Review the changed expected files": words before their command (UPDATE_GOLDEN=1) or an option (--update-golden); "": found
    std::vector<std::string> test_golden_files;  // more files that are tests' expected ones (goldenfiles.hpp), as globs from the project's folder
    std::string python_pytest_args;   // more words for pytest, each run of the Tests tab's (-x, -k EXPR, -p PLUGIN, --maxfail=2...)
    bool python_strip_outputs = false;  // a notebook saved without its cells' outputs and counts (they stay in the view until it is opened again)
    std::vector<std::string> compiler_builds;  // builds of a compiler kept away from its source, for its definition files' generated code (compdefs.hpp) and its test suites in the Tests tab (lit's, DejaGnu's): each setting's added (a relative one the open folder's)
    std::vector<std::string> check_rules;  // folders (or files) of rules shared between projects, for "Check the code against its rules" (rulecheck.hpp): each setting's added
    std::vector<std::string> pipeline_reads;  // more commands that only read, which a pipeline built step by step runs by itself (pipechain.hpp): each setting's added
    std::vector<std::string> docs_hosts;  // more hosts whose pages open in the Docs tab (appdocs.cpp has the built-in ones)
    std::string docs_packs;  // the index of CMSIS-Packs (apppacks.cpp): empty, Arm's (www.keil.com/pack/index.pidx)
    std::vector<std::string> docs_pdfs;  // the document library's folders (doclib.hpp): each setting's added (a relative one the working folder's)
    std::vector<std::string> docs_search_without;  // the sources "Search the documentation" starts without, as it names them (docsearch.hpp)
    std::vector<std::string> docs_sphinx;  // "package=base address" of Sphinx documentation with an objects.inv (more than the built-in ones)
    bool notes_live = true;               // a note opens drawn as its preview is but for the cursor's line, and is edited there (notelive.hpp)
    int notes_new_cards = 20;              // how many cards never reviewed before a day's review begins with (appnotecards.cpp)
    std::string notes_folder = "~/Notes";  // where the notes are (notesindex.hpp): "~/" the home folder's
    std::string docs_devdocs;  // where DevDocs is (its docs.json and its sets' files under it); empty: DevDocs' own
    bool python_plots = true;         // what Python processes blit starts show, in the Plots tab (appplots.cpp)
    bool python_activate = true;      // a terminal opened in a project with a venv has it activated (VIRTUAL_ENV, its bin first on the PATH)
    std::string matlab_release;       // the MATLAB a project uses: a release ("R2024b") or a MATLAB's folder; "" the PATH's, else the newest found
    bool matlab_checks = true;        // blit's own checks of MATLAB files (arrays that grow in a loop, copies, a row and a column expanded, parfor and GPU code that will not run in parallel)
    bool matlab_checkcode = true;     // a MATLAB file checked by MATLAB's checker as it is typed, where no language server does it
    bool matlab_session = true;       // a MATLAB kept running while a MATLAB file or project is open, which runs of `matlab -batch` are run in (no start of their own to wait for)
    bool notebook_keep_kernels = true;  // a notebook's, a # %% file's or a note's kernel goes on when blit quits, crashes or is updated, and is joined again
    double notebook_keep_idle = 24;    // the hours one with no blit may be idle before it ends (0: it does not)
    bool notebook_show_costs = true;   // what a cell took when it last ran, beside it: its time and memory
    bool notebook_reactive = false;   // a notebook cell that ran: the stale cells below it run too (as Pluto and marimo do)
    bool python_autoreload = true;    // a notebook's kernel imports again, before each cell, its folder's modules changed since (IPython's %autoreload 2)
    std::string python_interpreter;   // the Python every project takes, a path or a command ("": each its own, apppython.cpp)
    std::vector<std::string> python_kernel_wrap;  // the words a notebook's kernel's Python is run under (srun, apptainer exec IMG)
    // [git]
    bool git = true;        // show git's view of the files: changed lines, the Git tab of the side panel
    bool working_set = true;  // the files and places visited on each branch kept, and brought back on switching to it
    bool change_coupling = true;  // the status bar says what the file in front usually changes with, by git's history
    bool config_status = true;  // the status bar says whether blit's own configuration, where it is in a git repository, is committed and pushed
    bool recount_patches = true;  // a patch file's hunk headings made to count their lines as it is saved
    bool secret_scan = true;  // a commit from the Git tab looks at what it takes for keys and tokens first, and asks before committing one
    bool git_blame_ignore_revs = true;  // blame passes over the commits a repository's .git-blame-ignore-revs names
    // The kind of server origin is on, for links to lines, pull requests and
    // CI: "auto" (as its host's name says: forge_of, GitHub's form when it
    // says nothing), "github", "gitlab", "gitea", "bitbucket", "sourcehut";
    // and per host (git.forges["git.example.edu"] = "gitlab"), over it.
    std::string git_forge = "auto";
    std::map<std::string, std::string> git_forges;
    // Where a host's pages are, for a Gitea or a Forgejo whose origin does
    // not say (an ssh one, its pages on another port or under a folder):
    // git.forge_urls["git.example.edu"] = "https://git.example.edu:3000".
    std::map<std::string, std::string> git_forge_urls;

    // [panel]
    bool panel_open = false;  // show the side panel when blit starts
    int panel_width = 32;     // its width, in characters
    bool panel_reveal = true; // the file tree opens its folders down to the file in front

    // [scroll]
    float scroll_lines = 3;     // lines per mouse wheel notch
    float scroll_ease_ms = 45;  // how quickly a wheel scroll settles; 0 jumps
    bool scroll_momentum = true;  // a touchpad flick keeps gliding and slows to a stop

    // [search]
    std::vector<std::string> search_ignore;  // more to leave out of searches, in .gitignore's syntax
    bool search_gitignore = true;            // leave out what .gitignore files say
    bool search_hidden = true;               // show files and folders whose names start with a dot
    bool search_preview = true;              // Go to file and Search in files show the chosen row's file
    // Vendored and generated code: these globs (a name: any folder or file
    // so named; with a slash: from the project folder), and files whose
    // first lines say they were generated. Opened read only (until allowed),
    // and left out of Search in files on Option+V.
    std::vector<std::string> vendor_globs = {"third_party/", "third-party/", "3rdparty/", "vendor/", "external/", "extern/", "_deps/"};
    bool vendor_read_only = true;

    // [markdown]
    bool markdown_web_pictures = false;  // the preview fetches pictures on the web (else their alt text shows, as a link)

    std::string markdown_citation_style = "numbers";  // citations and their references (bibtex.hpp): "numbers" ([1]) or "author-year"
    std::string markdown_paper = "letter";            // an exported PDF's pages: "letter" or "a4"
    std::string markdown_pdf_font;                    // the family its text is in ("": the system's)

    // [look]
    float look_rounding = 6;          // corner radius, in points, that everything rounded is sized from; 0: square corners
    bool look_shadows = true;         // popups cast a shadow, and so do the tab bar and line numbers over text that has slid under them
    bool look_animations = true;      // popups fade in; the scroll thumb fades away when left alone
    float look_cursor_glide_ms = 60;  // how long the cursor takes from one place to the next; 0: it jumps
    float look_dim_inactive = 0;      // how far a split without the keyboard is dimmed toward the background (0 to 0.6)
    std::string reduce_motion = "system";  // "system": the desktop's "reduce motion" (or animations off) turns blit's off; "on", "off"
    bool look_jump_pulse = true;      // the line a jump lands on is lit for a moment (not with animations off)
    bool look_colour_blind = false;   // diffs, git's marks and problems in blue and orange (Okabe and Ito's), not green and red

    // [window]
    int window_width = 1100, window_height = 760;
    std::string window_gpu = "auto";  // the GPU that draws, where there are two: "auto" (the faster; the built-in on a machine with a battery), "integrated" (less power) or "discrete"

    // [keys] and [script]: for init.lua and the plugins (applua.cpp).
    float key_timeout_ms = 1000;      // how long the first keys of a mapping wait for the rest (Vim's 'timeoutlen')
    std::string key_leader = " ";     // what <leader> in a mapping stands for (Space, as most Vim setups have it)
    float script_timeout_ms = 3000;   // a script that runs longer than this in one go is stopped
    float script_input_timeout_ms = 200;  // and a handler on the way of typing (CursorMoved, TextChanged, completion and hover sources), sooner
    float shader_timeout_ms = 4000;   // a shader run live that has drawn no frame in this long is stopped
    int script_memory_mb = 256;       // the most memory the scripts' Lua may hold: a script that needs more is stopped
    int script_storage_mb = 64;       // the most each plugin may keep on disk (blit.store and blit.db)
    int script_hardware_arm_minutes = 10;  // how long "Arm hardware for scripts" lets scripts flash, reset or write to boards and instruments

    // [notify], [layout], [trust], [diag] (applua.cpp, appsession.cpp, appdiag.cpp).
    std::vector<std::string> notify_muted;  // kinds of message not shown in a box (their words kept in the history): notify_kind()
    float notify_job_seconds = 10;    // a test run, task or job longer than this that ends behind another window says so in a system notification
    bool layout_debug = true;         // the "debug" layout (or else the debugger's tabs) switched in while a debug session runs, and back after
    bool trust_projects = true;       // a folder's own files (.blit/init.lua, .blit/env, .blit/run.json, its .venv, its git hooks ...) wait until the user trusts it (trust.hpp)
    float slow_ms = 100;              // a turn of the main loop longer than this is noted in the slow-operation log

    std::string warnings;  // one per line; empty when every setting was right

    const ThemeColors& theme(bool dark) const;

    // The font style a token style asks for: Font::kItalic, kBold,
    // kUnderline and kStrike or-ed together, after [syntax] italic/bold had
    // their say.
    u32 font_style_of(const TokenStyle& t) const {
        return (t.italic && syntax_italic ? 1u : 0u) | (t.bold && syntax_bold ? 2u : 0u) | (t.underline ? 4u : 0u) | (t.strike ? 8u : 0u);
    }
    // Every font style the two chosen themes can ask for, one bit each
    // (bit 1 italic, bit 2 bold, bit 3 bold italic).
    u32 font_styles() const;
};

// A theme's added, removed and changed colours, and its problems', as
// Okabe and Ito's palette has them (blue for added, orange and vermilion
// for removed and errors, yellow for warnings, reddish purple for changed):
// told apart with the common kinds of colour blindness, as green and red
// are not (look.colour_blind).
void colour_blind_safe(ThemeColors* t, bool dark);

// One setting: its key ("font.size"), its value as a literal ("14",
// "\"Victor Mono\"", "true", "[\"ss01\", \"zero\"]"; the script side makes
// these from Lua values), and where it was made, which goes in front of a
// warning about it ("init.lua:12").
struct ConfigSetting {
    std::string key, value, from;
};

// $BLIT_INIT, else $XDG_CONFIG_HOME/blit/init.lua, else
// ~/.config/blit/init.lua (%APPDATA%\blit\init.lua on Windows).
// The system's settings, run before the user's init.lua (an administrator's,
// for every account): the first blit/init.lua in $XDG_CONFIG_DIRS
// (/etc/xdg), on macOS /Library/Application Support/blit/init.lua;
// BLIT_SYSTEM_INIT names another ("" none). "" when there is none.
std::string system_init_path();
std::string default_init_path();

// The defaults with these settings on top, in order (the token styles of
// syntax.styles before each theme's own, so that a theme's own wins).
Config make_config(std::span<const ConfigSetting> settings = {});

// What a setting is at present, for the settings that are one value (a
// switch, a number, a string, a list of strings). kNone: there is no such
// setting, or it is made of several (a theme, a language server).
struct ConfigValue {
    enum : u8 { kNone, kBool, kNumber, kText, kList };
    u8 kind = kNone;
    bool flag = false;
    double number = 0;
    std::string text;
    std::vector<std::string> list;
};
ConfigValue config_get(const Config& c, std::string_view key);
// Puts one setting on top of what c is. Returns what is wrong with it
// (empty if nothing is), and then leaves c as it was in that respect.
std::string config_set(Config& c, const ConfigSetting& s);
// Every key config_get() answers for.
std::span<const char* const> config_keys();
std::span<const char* const> config_choices(std::string_view key);  // the words a setting can be, for one of a few (empty: any)
// A setting's value as init.lua writes it: true, 13, "Menlo", { "a", "b" }.
std::string config_lua(const ConfigValue& v);
// A string as a setting's literal value, quotes and all.
std::string toml_quote(std::string_view s);

// "#rgb" or "#rrggbb".
bool parse_color(std::string_view s, Rgb* out);
// A token style as the config file writes it: a colour, "italic", "bold" and
// "regular" (neither italic nor bold) in any combination, separated by
// spaces: "#908caa italic", "bold", "regular". Sets only what is named.
bool parse_token_style(std::string_view s, ThemeColors::Entry* out);

}  // namespace blit
