#pragma once
// AppCore: the narrow part of the App a feature talks to. A feature that
// is its own class (appulp.hpp, appspice.hpp, appwokwi.hpp,
// appmutation.hpp, appkicad.hpp...) owns its state and its methods and
// reaches the rest of blit only through this: what the user is told, the
// settings, the folders worked in, the file in front and the documents
// open (doc.hpp, which a feature includes, not app.hpp), running a command or
// a program, opening a page, a file, a table or the waves, a view of its
// own in a tab, a choice or a question, the build's problems, the board
// being debugged (its probe, its flash, a process attached to, QEMU's
// recordings), MATLAB's console, the outline, the forge (GitLab's
// pipelines, gh), a terminal tab, a JSON tree, pictures it makes and their
// tabs (left behind the one in front, or found by title), how tabs are
// drawn, the box at the top's live lists, git show's text, a PDF beside
// the text, the HDL design's waves and schematic, work on a worker and
// the main thread's queue; the tabs a feature draws a view of its own in
// (a PDF's, a table's), and the splits they are in. It does
// not include app.hpp, so a change to App rebuilds none of them, and
// none of them can read or write another feature's state.
//
// It also offers the font and the frame's view in front (marks a feature
// draws in the text), a box floated over it, a results tab, the language
// servers (told something, their problems, their edits made), the build's
// tasks by name and the tabs its problems came from, the tests found again.
//
// And what the Tests tab needs: the build's runs and tasks, the debugger
// started on a test, the project's Python, HDL testbenches, the gutter;
// and C and C++ depth: files read for problems or as tables, profiles
// taken in, core dumps debugged; a tab saved from its pane, the build's
// problem at the cursor.
//
// For the assembly, ISA and GPU kit's tabs: splits as tokens a feature
// arranges tabs in (one made beside another, one lent for what opens next,
// each tab with its split, a tab made after another), a line shown in the
// other splits, the profile shown in the code, modal editing at rest, a
// run's problems, hipify's and the GPU dumps' output, the Machine tabs
// filled again, init.lua's words for an instruction, CMake's clangd
// command, a place in the file in front shown.
//
// For the files a later `blit` hands over, a shared session and other
// machines' files: a script's ask answered, the window raised, the
// clipboard, a tab found by its split and place and closed there, a file
// come from another machine put in its tab, saves there and what waits for
// them (closing a tab, quitting), ssh's questions in the box, the tree's
// folder at a point, a thread of its own.
// For a folder edited as text, local history, the Docs tab and what blit
// says of itself: threads of the copies' kind, files renamed on disk, a
// workspace edit's tabs and their saving, a tab shown in its split as it
// is, the documentation sets', the library's and a notebook kernel's help,
// a tab of text, the background jobs and the language servers to read.
// For git in the editor: git itself, splits' columns and scrolling, the
// view in front's rows, the side panel's size and mouse, Visual mode left,
// the hex diffs' and the pictures' compared versions.
//
// For the board's serial monitors: their tabs, one opened, what crash
// dumps are decoded with, bytes sent to a terminal, a tab shown in the
// terminals' split, and the frame's colours and room for a panel docked
// along the bottom; for flashing it, its RTT and its embedded tools: the
// build's runs on a row, the probe chosen, Lua's serial decoders, the
// debugger's breakpoints of blit's own and where it stopped.
//
// App lends it (App::Lent, appcore.cpp), as App::DebugUi lends the
// debugger its Debugger::Host. Calls are from the main thread; a worker
// posts to main_queue().
#include <array>
#include <functional>
#include <variant>
#include <map>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

struct SDL_MouseButtonEvent;  // (SDL_events.h)
struct SDL_Window;
struct SDL_KeyboardEvent;
union SDL_Event;

namespace blit {

class MainQueue;
struct Diagnostic;
struct LspWorkspaceEdit;
class Font;
class TableSource;
struct Config;
struct FileCoverage;
struct SyntaxStructure;
struct Svd;
struct BuildTask;
struct HdlPlace;
struct Board;  // (build.hpp)
struct BuildProblem;
struct Doc;
struct Pane;  // (a split: a token here, kept and given back)
struct TermLines;
struct TermLit;
struct FindBox;  // (appfindbox.hpp)
class Vim;       // (vim.hpp)
struct VimPattern;
struct BoardStreams;  // (rtt.hpp)
struct BoardDebug;    // (boarddebug.hpp)
class LinkTab;
struct LinkSpec;  // (linktab.hpp)
struct TclEvent;
struct HdlIndex;
struct FileList;
struct RunEnvironment;
struct WaveView;
struct LspSymbol;
struct LspLocation;
struct Look;
struct TestOutcome;
struct ImageView;
struct PictureInfo;
struct TabLooks;
struct TestRunner;
struct Profile;
struct Remark;
struct SimConfigs;
struct TimingPath;
struct TextPlace;
struct PyFound;
struct MatlabSaid;      // (matlabsession.hpp)
struct InspectRemote;   // (inspect.hpp)
struct InstanceAsk;     // (instance.hpp)
struct RemoteAsk;       // (remote.hpp)
struct CompletionItem;  // (lsp.hpp)
struct GitStatus;       // (git.hpp)
struct GitCommit;
struct GitBranch;
struct GitStash;
struct LspServer;  // (lsp.hpp)
class Lsp;
class UiPaint;    // (uipaint.hpp)
struct NotebookCell;  // (notebook.hpp)
enum class CellOp : u8;  // (appnotebook.hpp)
struct UiChrome;
struct SerialPortId;  // (serial.hpp)
struct SerialConfig;
class SerialTab;  // (serialtab.hpp)
enum class SerialReturn : u8;
struct CrashOptions;  // (crashscan.hpp)
struct FrameRow;  // (embcheck.hpp)
class Renderer;
struct ThemeColors;
struct Theme;  // (frame.hpp)
class Git;       // (git.hpp)
struct Popup;    // (frame.hpp)

// A hit a results tab shows (appresults.cpp), and what a search's hits are
// replaced with.
struct ResultHit {
    std::string path;                // in full (here or on another machine)
    u32 line = 0, col = 0, len = 0;  // from 0; len: the match's bytes (0: not known)
    std::string text;                // the line as it was found ("": read from the file)
    std::string label;               // said under it (a problem's message, a caller's name)
    u8 severity = 0;                 // a problem's: 1 an error, 2 a warning
    u32 tag = ~0u;                   // (a rename's: which of its file's edits this is)
};

// Where a split is in the window, in pixels: its left and right, the top
// of its text (below its tabs) and its bottom.
struct SplitBox {
    int x0 = 0, text_y = 0, x1 = 0, y1 = 0;
    int text_x = 0;  // (where its text starts, right of the line numbers)
};

// Changes made to many files at once (Replace in files, a rename's
// workspace edit): the text each file not open had before and has after,
// and the undo states of each open one, so that "Undo the last change to
// files" puts all of them back (appfind.cpp).
struct FilesUndo {
    std::string what;  // ("the replace in files", "the rename")
    struct File {
        std::string path, before, after;
    };
    std::vector<File> files;
    struct Open {
        u64 doc = 0, before = 0, after = 0;  // (its undo states before and after)
        bool saved = false;                  // (and saved after, as it had no changes of its own)
    };
    std::vector<Open> open;
};

// What the status bar says of the repository (appgit.cpp).
struct GitSummary {
    bool repo = false, merging = false;
    std::string root, branch, head;
    std::string missing;  // (no repository, as git is not installed where the folder is: said)
    int ahead = 0, behind = 0;
    size_t changed = 0;    // files that differ from the last commit, or are new
    size_t untracked = 0;  // (of them, git's untracked: new)
};

// A field of a User event's data for init.lua's handlers (script_event):
// a string, a whole number, a number or true or false (kind 's', 'n', 'f',
// 'b').
struct ScriptField {
    std::string key, text;
    double num = 0;
    char kind = 's';
};

// Markdown made easy to read as text (appdocs.cpp).
std::string docs_markdown(std::string_view md);

// The Markdown preview's inks for a theme (appmarkdown.cpp).
void md_ink_colours(const ThemeColors& tc, const float* bg, float (*ink)[3]);

// A key of the command menu's from a plugin (blit.menu.add): the keys
// after the menu's own, its words, and what it does (a command by name,
// Vim's keys, a group, or a Lua function of the plugin's).
// A target the project runs on (the Targets tool window's card, the
// toolbar's chooser): 0 this machine, 1 an STM32, 2 an ESP32, 3 an FPGA,
// 4 a GPU, 5 another machine.
struct TargetChoice {
    u8 kind;
    std::string name, detail;
};

struct ScriptMenuKey {
    std::string keys, label, command, vim;
    bool group = false, fn = false;
};

// What the plugins add to the window (appplugins.hpp): a toolbar button
// (blit.toolbar), a status item (blit.status), an icon a panel's row draws
// over its cells (two columns), what a plugin shows beside a file in the
// tree (blit.tree.decorate), a right-click menu's item (no label: a rule
// between the ones on either side) and what a plugin's item is told of
// where the menu was opened (a buffer, a line, a path).
struct ScriptButton {
    std::string icon, text, tip;
    u32 ink = 0;
    bool lit = false, enabled = true;
};
struct ScriptStatus {
    std::string id, text;
    u32 ink = 0, style = 0;
    bool left = false;
    int priority = 4;
    bool clickable = false;
};
struct ScriptIcon {
    u32 row, col;
    int icon;  // (UiIcon)
    u32 ink;
};
struct ScriptTreeDeco {
    std::string text, owner;
    u32 ink = 0, name_ink = 0;
    bool name = false;  // whether name_ink is the name's
};
struct ContextItem {
    std::string label, keys;
    std::function<void()> run;
};
using ContextField = std::pair<std::string, std::variant<std::string, i64, bool>>;

struct ScriptUi;
class UiPaint;

class AppCore {
public:
    virtual ~AppCore() = default;

    // The user told: 0 information, 1 a warning, 2 an error (`detail`: more
    // of it, in the messages' log); a note of what is under way taken down
    // once it is done.
    virtual void notify(const std::string& text, int level = 0, const std::string& detail = {}) = 0;
    virtual void unnotify(const std::string& text) = 0;
    // A message with a button, `act` called when it is pressed.
    virtual void notify_act(const std::string& text, int level, const std::string& action, std::function<void()> act) = 0;
    // The user offered to install a tool blit knows (install.hpp's key) on
    // a machine (host "": this one).
    virtual void install_offer(const std::string& key, const std::string& host) = 0;

    // The settings (settings.toml and the folder's own), to be read; this
    // blit's version.
    virtual const Config& config() = 0;
    virtual std::string version() = 0;

    // The folder worked in (the build's, else the file tree's), "" for none;
    // the build's (else the file in front's); the file tree's (null: none
    // is open); the git repository's ("" for none); where a terminal starts
    // with no folder open (the file in front's, else home).
    virtual std::string work_root() = 0;
    virtual std::string build_root() = 0;
    virtual const std::string* open_folder() = 0;
    virtual std::string git_root() = 0;
    // What git last said of the repository worked in; a git command's
    // output (`label`: what the user is told it is doing), for code.
    virtual GitSummary git_summary() = 0;
    virtual void git_ask(std::vector<std::string> args, const std::string& label, std::function<void(bool ok, std::string text)> then) = 0;
    virtual std::string default_workdir() = 0;
    // The folders added beside the file tree's in the session, and those set
    // (the file tree shown with them).
    virtual std::vector<std::string> extra_folders() = 0;
    virtual void set_extra_folders(const std::vector<std::string>& paths, bool show) = 0;
    // Whether blit has a window (false: a test run's, which starts nothing
    // apart).
    virtual bool windowed() = 0;
    // `then` once the build's targets and configurations are known; the run
    // configuration chosen (null: none).
    virtual void when_built(std::function<void()> then) = 0;
    // Whether the build's targets and configurations of a folder are known.
    virtual bool built_for(const std::string& root) = 0;
    virtual const BuildTask* run_config() = 0;
    // The Run button's run configuration if it has a board, else the first
    // that has one (null: none).
    virtual const BuildTask* board_config() = 0;
    // The folder's build tasks and run configurations, as the Run button
    // lists them.
    virtual std::vector<BuildTask> build_tasks() = 0;
    // The run configuration F5 debugs as a board (through its preset; null:
    // none).
    virtual const BuildTask* debug_board_config() = 0;
    // What Debug and Profile would run (the run configuration's program,
    // its arguments and folder); the program the folder's build made.
    virtual void debug_target(std::string* program, std::string* args, std::string* cwd) = 0;
    virtual std::string build_program() = 0;
    // A program started in the debugger, once, the run configuration left
    // as it is.
    virtual void debug_once(const std::string& program, const std::string& args, const std::string& cwd) = 0;
    // The board being debugged: whether it is stopped, what stopped it (a
    // fault's name, "" for none), its memory read (`then` given the bytes
    // and where they were read from), a line given to its debugger (`then`
    // given whether it took it and what it said), its SVD (null: none).
    virtual bool board_stopped() = 0;
    virtual std::string fault_title() = 0;
    virtual void read_memory(u64 addr, u64 len, std::function<void(std::string, u64)> then) = 0;
    virtual void debugger_line(const std::string& line, std::function<void(bool, std::string)> then) = 0;
    virtual const Svd* svd() = 0;
    // The lines the last run with coverage ran in a file (null: none).
    virtual const FileCoverage* coverage_of(const std::string& path) = 0;

    // The documents (doc.hpp), a tab's each, to read or change: the one in
    // front (null: none), one by its tab's number (null: it is closed),
    // every one open; a document's language, as the status bar says it.
    virtual Doc* front_doc() = 0;
    virtual Doc* find_doc(u64 id) = 0;
    virtual std::vector<Doc*> open_docs() = 0;
    virtual std::string doc_language(const Doc& d) = 0;
    // A new tab beside the one in front, its document filled in before it
    // is shown; a tab brought to the front (its split focused); the view in
    // front scrolled to its cursor.
    virtual Doc* new_doc() = 0;
    virtual void show_doc(u64 id) = 0;
    virtual void cursor_shown() = 0;
    // A new empty tab in front (as New Tab opens one), its document.
    virtual Doc* new_tab() = 0;
    // The language of the file in front ("" for none known); whether keys
    // typed there are text (Vim inserting, or no modal editing); a
    // snippet's body (as a language server writes one) put in place of
    // bytes `from` to `to` there, its tab stops stepped through.
    virtual std::string front_language() = 0;
    virtual bool inserting() = 0;
    virtual void snippet(std::string_view body, u64 from, u64 to, const std::string& selected) = 0;

    // The file in front: its full path ("" for none, or a tab that is no
    // file); saved if it has changes (false: it was not, and the user was
    // told).
    virtual std::string front_path() = 0;
    // Its path only if the tab shows the file itself ("" for a page or a
    // version of it, which have titles of their own).
    virtual std::string front_file() = 0;
    // Its tab's number (0 for none); a tab closed by its number, without
    // asking (its file is to be opened again).
    virtual u64 front_id() = 0;
    virtual void close_tab(u64 id) = 0;
    virtual bool front_save() = 0;
    // Its text, and the line the cursor is on ("" for none).
    virtual std::string front_text() = 0;
    virtual std::string front_line() = 0;
    // The cursor's line in it, from 0.
    virtual u64 front_cursor_line() = 0;
    // Whether it has changes not saved; a change made to its text (bytes
    // from `at` to `to` replaced), as typing makes one.
    virtual bool front_modified() = 0;
    // The selection in it (Vim's, in modal editing), else the line the
    // cursor is on, the cursor then moved down a line if `step` (code sent
    // to a console or an instrument a line at a time).
    virtual std::string front_selection(bool step) = 0;
    // The selection's text (*selected true), else the whole text, at most
    // `most` bytes of it; *first_line: the line it starts on (from 0).
    virtual std::string front_chosen(u64 most, u64* first_line, bool* selected) = 0;
    virtual void front_edit(u64 at, u64 to, const std::string& with) = 0;
    // Whether a file is open in a tab; an open file's text, its language
    // and its definitions as its syntax tree has them (false: not open, or
    // no grammar for it).
    virtual bool is_open(const std::string& path) = 0;
    virtual bool syntax_of(const std::string& path, std::string* lang, std::string* text, SyntaxStructure* defs) = 0;
    // A file opened in a tab (must_exist: not made if it is not there;
    // false: it was not, and the user was told); a
    // report blit has just written there (`written`: its text, else every
    // file changed on disk read again), opened to be read, not edited, its
    // Markdown shown rendered.
    virtual bool open_file(const std::string& path, bool must_exist = false) = 0;
    virtual bool open_report(const std::string& path, const std::string* written) = 0;
    // A report on the project's shape (Markdown) written to its state's
    // arch folder as `name`.md and opened so.
    virtual void arch_report(const std::string& name, const std::string& text) = 0;

    // A command run in a terminal tab of the build panel, in `dir`, titled
    // `title`; `ended` given its exit status on the main thread.
    virtual void run_command(const std::string& dir, const std::string& cmd, const std::string& title, std::function<void(int status)> ended = {}) = 0;
    // A run configuration's command run there as the build runs it (its
    // problems read as its tool's).
    virtual void run_task(const std::string& dir, const std::string& cmd, const BuildTask& task) = 0;
    // Code run in the folder's Python console, a line in MATLAB's (shown:
    // echoed there; `ended` given its status), each made the first time.
    virtual void python_send(std::string code) = 0;
    // The Python a folder runs (its environment's, as found before; "": not
    // known, or missing).
    virtual std::string python_for(const std::string& dir) = 0;
    virtual void matlab_command(const std::string& line, bool shown, std::function<void(int status)> ended) = 0;
    // A question of blit's MATLAB helper (matlab.hpp), its JSON answer or
    // why there is none given to `done`.
    virtual void matlab_question(const std::string& what, const std::vector<std::string>& args, std::function<void(const std::string& json, const std::string& why)> done) = 0;
    // A folder opened to work in (true: its session came back); a port
    // forwarded from a machine (as typed in "Forward a port").
    virtual bool open_project(const std::string& dir) = 0;
    virtual void forward_port(const std::string& host, const std::string& typed) = 0;
    // Every language server stopped and started again for the open files
    // (a configuration they read has changed).
    virtual void restart_servers() = 0;
    // A program run on a machine (host "": this one), what it said given to
    // `done` on the main thread.
    virtual void host_run(const std::string& host, std::vector<std::string> argv, std::string cwd, std::function<void(int, const std::string&, const std::string&)> done) = 0;

    // A page of Markdown in a tab (url: where it is from, for its links);
    // a dump's waves; a picture; one of `items` chosen by the user (-1:
    // none).
    virtual void open_page(const std::string& title, std::string markdown, const std::string& url = {}) = 0;
    virtual void open_waves(const std::string& path, Pane* in = nullptr, size_t in_at = 0) = 0;
    virtual void open_trace(const std::string& path) = 0;
    // A dump that is being written shown in the Waves tab (front: brought
    // to the front; again: read anew if it is open), and read again as it
    // grows.
    virtual void show_waves(const std::string& path, bool front, bool again) = 0;
    virtual void waves_changed(const std::string& path) = 0;
    virtual void open_picture(const std::string& path) = 0;
    // A view of a feature's own in a tab: read-only text coloured in runs,
    // opened under `title` (or brought to the front), its number kept in
    // *id, its document given back; given its text (from off[i] on,
    // style[i]: 3 the accent, 4 quieter), the cursor on `line` (-1: where it
    // was) at byte `col` of it (false: the tab is closed).
    virtual Doc* view_open(u64* id, const char* title) = 0;
    virtual bool view_fill(u64 id, std::string text, std::vector<u32> off, std::vector<u8> style, i64 line, u64 col) = 0;
    // Whether a tab is open, whether it is the one in front; its text.
    virtual bool tab_open(u64 id) = 0;
    virtual bool tab_in_front(u64 id) = 0;
    // The line its cursor is on (-1: it is not open), and that line's text.
    virtual i64 tab_cursor_line(u64 id) = 0;
    virtual std::string tab_cursor_text(u64 id) = 0;
    // Style 5 in a view's text drawn as a fault is (the problems' red).
    virtual void view_faults(u64 id) = 0;
    virtual std::string tab_text(u64 id) = 0;
    // Whether a key pressed in a view is the view's to take (not while Vim
    // inserts or selects); the text the key would type dropped, as the view
    // took it.
    virtual bool view_keys() = 0;
    virtual void key_taken() = 0;
    // A file opened with the cursor at a line and a byte in it (from 0),
    // there once it has loaded; a file at a line and column (from 1; 0:
    // none) in a split with text, a path printed elsewhere mapped to one
    // here (false: none).
    virtual void open_at(const std::string& path, u64 line, u64 col) = 0;
    virtual bool go_to(const std::string& path, u32 line, u32 col) = 0;
    // A table tab named `name` of rows from elsewhere (made by `make` on a
    // worker); `enter` given a row's first cell when Enter is pressed on it.
    using TableMaker = std::function<std::unique_ptr<TableSource>(std::stop_token, std::function<void()>, std::string*)>;
    virtual void open_table(const std::string& name, TableMaker make, std::function<void(const std::string&)> enter) = 0;
    // The tab in front named `title` (a file opened for what it shows).
    virtual void retitle_front(const std::string& title) = 0;
    virtual void choose(const std::string& prompt, std::vector<std::string> items, std::function<void(int)> chosen, const std::string& typed = {}) = 0;
    // The list just opened by choose(): Enter where no item matches what
    // is typed gives the typed text to `typed`.
    virtual void choose_typed(std::function<void(const std::string&)> typed) = 0;
    // A line typed by the user, a file or a folder picked, in the box at
    // the top, starting from `typed` (nothing called if it is closed).
    virtual void ask(const std::string& prompt, const std::string& typed, std::function<void(const std::string&)> answered) = 0;
    virtual void ask_file(const std::string& prompt, const std::string& start, std::function<void(const std::string&)> picked) = 0;
    virtual void ask_folder(const std::string& prompt, const std::string& start, std::function<void(const std::string&)> picked) = 0;

    // A set of problems in the Problems list under `title`, in place of the
    // set's last ones (*set 0: a set made, its number kept there).
    virtual void problems(u64* set, const std::string& title, std::vector<BuildProblem> found) = 0;
    // A set of problems taken out of the Problems list.
    virtual void forget_problems(u64 set) = 0;
    // Problems blit found itself, a group of their own named `name`, of a
    // kind (`kind`: the tool's, for where they came from).
    virtual void own_problems(const std::string& name, const std::string& kind, std::vector<BuildProblem> found) = 0;
    // Hits listed in the quickfix list under `title`, and its tab shown.
    virtual void quickfix(std::string title, std::vector<ResultHit> hits) = 0;
    // Expressions added to the debugger's live watch.
    virtual void watch_live(const std::vector<std::string>& exprs) = 0;

    // A terminal tab's lines, its history and screen (false: it is no
    // terminal).
    virtual bool term_lines(const Doc& d, TermLines* out) = 0;
    // A table tab's cells in inks of their own: {source row, column, ink
    // of the palette} each.
    virtual void table_cell_inks(u64 doc, const std::vector<std::array<u64, 3>>& inks) = 0;
    // A file opened at a line and a column (from 1; 0: none given), as
    // `blit file:line` opens one (false: it was not).
    virtual bool open_place(const std::string& path, u64 line, u64 col) = 0;
    // The board's streams open in tabs (its RTT channels, semihosting), each
    // with its tab's document.
    virtual std::vector<std::pair<Doc*, std::shared_ptr<LinkTab>>> term_links() = 0;
    // The build's problems, as the Problems list has them; the row picked in
    // its tab (the build's problems first, then the language servers').
    virtual const std::vector<BuildProblem>& build_problems() = 0;
    virtual size_t panel_problem() = 0;
    // Every open file that changed on disk read again.
    virtual void reload_changed() = 0;
    // Whether Vivado's Tcl session runs here; a command sent to it, its
    // events given to `quiet` (none: shown in the Tcl console); its number.
    virtual bool tcl_vivado_running() = 0;
    virtual u64 tcl_send(const std::string& cmd, std::function<void(const TclEvent&)> quiet) = 0;
    // (The tests: the main loop turned until `done` says so, false at the
    // limit.)
    virtual bool settle_until(const std::function<bool()>& done, u64 limit_ms) = 0;
    // A yes or no asked of the user, and waited for (Return: `yes`, or `no`
    // where enter_yes is false).
    virtual bool confirm(const std::string& what, const char* yes, const char* no = "Cancel", bool enter_yes = true) = 0;
    // The folder's build looked at again (what it builds has changed);
    // whether a run configuration of another tool's may run in a folder (only
    // a trusted one); the build environment chosen (null: none); the process
    // the Run button's configuration runs in (0: none here).
    virtual void build_changed() = 0;
    virtual bool trusted_for(const std::string& root, const BuildTask& t) = 0;
    virtual const RunEnvironment* run_environment() = 0;
    virtual i64 run_config_pid() = 0;
    // The HDL project's index (its modules, ports and signals) as it is now;
    // its list of files (*path: the list's own file in blit's cache).
    virtual std::shared_ptr<const HdlIndex> hdl_index_now() = 0;
    virtual std::shared_ptr<const FileList> hdl_project_list(std::string* path = nullptr) = 0;
    // A list to choose from, at item `at`, `moved` called as each is passed
    // over (to show it), `chose` with the one chosen, `cancelled` if none.
    virtual void find_preview_item(const std::string& prompt, std::vector<std::string> items, size_t at, std::function<void(int)> moved, std::function<void(int)> chose, std::function<void()> cancelled) = 0;
    // A document's language set ("-": plain text), as the status bar sets it.
    virtual void set_language(Doc& d, const std::string& lang) = 0;
    // The Problems tab's row for a problem gone to, picked.
    virtual void panel_problem_seen(size_t i) = 0;
    // The document library's folders as the settings have them now (again:
    // looked through again).
    virtual void library_sync(bool again = false) = 0;
    // An open document's text put in place as if its file were read again
    // (false: it is not open).
    virtual bool reread_text(u64 id, const std::string& text) = 0;
    // The document in front changed or its cursor moved by a feature: modal
    // editing told so; text put in at its cursor as a paste puts it (after it
    // in Vim's Normal mode).
    virtual void vim_attach() = 0;
    virtual void paste(const std::string& text) = 0;
    // `work` run on the worker that reads and writes files on other machines
    // (after what it was asked before), what it gives back then run on the
    // main thread (false: there is none, a build without other machines,
    // and it was not taken).
    virtual bool remote_errand(std::function<std::function<void()>(std::stop_token)> work) = 0;
    // The side panel given the keyboard (false: the text in front has it
    // again); the file tree read again.
    virtual void panel_focus(bool on) = 0;
    virtual void panel_refresh() = 0;
    // GitHub's gh run in the repository with `args`, `done` given its status,
    // output and errors on the main thread.
    virtual void pr_run(std::vector<std::string> args, std::function<void(int, const std::string&, const std::string&)> done) = 0;
    // An HDL file's testbenches: each one's line and name.
    virtual const std::vector<std::pair<u32, std::string>>& hdl_benches(const Doc& d) = 0;
    // A documentation page opened in the Docs tab from its URL (known_host:
    // fetched whatever its host, one blit chose and not docs.hosts').
    virtual void docs_url(const std::string& url, bool known_host = false) = 0;
    // Whether a tab is in front of a split, to be seen.
    virtual bool on_show(u64 id) = 0;
    // Lines run, from coverage another run measured (lcov's, a simulator's),
    // taken as the Tests tab's for the files under `root`: how many files.
    virtual size_t test_take_coverage(std::vector<std::pair<std::string, FileCoverage>> files, const std::string& root) = 0;
    // The waves' tabs open, in their order (front: only those in front of
    // their splits).
    virtual std::vector<WaveView*> wave_views(bool front) = 0;
    // A tab's own problems (`doc`: its number, their set's) in the Problems
    // list under `title`, in place of its last ones.
    virtual void build_crashes(u64 doc, const std::string& title, std::vector<BuildProblem> found) = 0;
    // Whether a run of any of the build's tasks is still going; whether the
    // debugger is running a program.
    virtual bool build_live() = 0;
    virtual bool debug_running() = 0;
    // Rows made here (a JSON array's) in a table tab of their own.
    virtual void table_show_source(const std::string& title, std::unique_ptr<TableSource> src) = 0;
    // The assembly tab beside a file's (the file's own if it is one; null:
    // none).
    virtual Doc* asm_tab_of(Doc* d) = 0;
    // Tabs saved by their numbers, as Save All saves them.
    virtual void save_docs(const std::vector<u64>& ids) = 0;
    // MATLAB's console opened (MATLAB started if it is not running); the
    // process MATLAB runs in (0 or less: not known).
    virtual void matlab_console() = 0;
    virtual long matlab_pid() = 0;
    // Whether the native debugger is attached to a process; it attached to one
    // (`name`: what the user is told it is), the signals named let through
    // without stopping.
    virtual bool debug_attached_to(i64 pid) = 0;
    virtual void debug_attach_quiet(i64 pid, const std::string& name, const std::vector<std::string>& quiet) = 0;
    // A recording QEMU made (its folder) replayed in the debugger.
    virtual void debug_qemu_replay(const std::string& dir) = 0;
    // `go` once the build has made `what` (built first if it is not current).
    virtual void build_first(const std::string& what, std::function<void()> go, const BuildTask* config = nullptr) = 0;
    // Every program the build makes that is there.
    virtual std::vector<std::string> build_programs() = 0;
    // The run configuration of that name chosen (false: none); a command
    // run as the command search runs it, by its title.
    virtual bool run_config_choose(const std::string& name) = 0;
    virtual bool command_by_title(std::string_view title) = 0;
    // What a design's hierarchical name (a cell, a net, a register) names in
    // its sources, gone to (file, line: where a dump says it is declared, for a
    // design with no index).
    virtual void hdl_go_path(const std::string& path, const std::string& file = {}, u32 line = 0) = 0;
    // A file's outline (gO) shown: its symbols, `pick` the one picked (~0:
    // none); whether the docked Outline is what asks for it.
    virtual void outline_show(std::vector<LspSymbol> list, u64 pick) = 0;
    virtual bool outline_docked() = 0;
    // A line said under the list just opened by choose() or ask() (warning:
    // what went wrong, not a question).
    virtual void find_ask_footer(const std::string& question, bool warning = false) = 0;
    // Whether a board session's gdb server holds the probe (true: the user
    // asked to end it first, `go` called once it has; `what`: what is then
    // done, as asked); what blit flashed last forgotten (something else wrote
    // the chip).
    virtual bool debug_board_holding(const std::string& what, bool again, std::function<void()> go) = 0;
    virtual void flash_forget() = 0;
    // Two files compared byte by byte in a tab (named as given), its number.
    virtual u64 hexdiff_files(const std::string& a, const std::string& b, std::string name_a = {}, std::string name_b = {}) = 0;
    // Whether the repository's origin is on GitLab; its pipelines listed in a
    // tab (through glab); the forge the origin is on ("github", "gitlab",
    // "gitea"...; "": not known).
    virtual bool gitlab_origin() = 0;
    virtual void gitlab_pipelines(i64 mr = 0) = 0;
    virtual std::string git_forge() = 0;
    // Tests' outcomes from elsewhere (a CI run's JUnit reports) taken as the
    // Tests tab's: how many were its tests.
    virtual u32 test_take_outcomes(const std::vector<TestOutcome>& outcomes) = 0;
    // Vivado's Tcl session, started if it is not running (false: it could not
    // be).
    virtual bool tcl_vivado() = 0;
    // A web address opened with the system's opener (a test run says it
    // instead); the URL of the repository's origin ("": none); the Git tab's
    // state read again (where git is on).
    virtual void open_url(const std::string& url) = 0;
    virtual std::string git_origin() = 0;
    virtual void git_refresh() = 0;
    // The Build tab drawn again (what it lists has changed).
    virtual void build_tab_changed() = 0;
    // A GPU dump rocr-debug-agent wrote opened in a tab of its waves.
    virtual void gpu_dump_open(const std::string& path) = 0;
    // A terminal tab running `command` in `dir` (none: a shell), titled
    // `title`: its tab's number.
    virtual u64 term_open(const std::string& dir, const std::string& command, const std::string& title) = 0;
    // A JSON tree (appjson.cpp) of text `read` gives on a worker (false: why
    // not), in a tab named `name`, `key` its own.
    virtual void json_tree_from(const std::string& key, const std::string& name, std::function<bool(std::stop_token, std::string*, std::string*)> read) = 0;
    // Whether the window is on show (not hidden, minimised or covered; true
    // with no window).
    virtual bool window_shown() = 0;
    // A picture made by a feature (RGBA, `opaque`: no alpha to blend) kept
    // under `name`, and a tab's view of the one of that name (imagetabs.hpp).
    virtual const PictureInfo* picture_made(const std::string& name, const u8* rgba, int w, int h, bool opaque = false) = 0;
    virtual std::shared_ptr<ImageView> picture_view(const std::string& name) = 0;
    // A new tab after the one in front, filled in by `fill`, left behind it
    // (the tab in front stays in front).
    virtual Doc* new_doc_behind(const std::function<void(Doc&)>& fill) = 0;
    // What the tabs drawn by classes of their own are drawn with (look.hpp).
    virtual TabLooks tab_looks() = 0;
    // The Run button's task's name; a build's results said beside its
    // terminal tab's title (`doc`: the tab).
    virtual std::string build_chosen() = 0;
    virtual void build_results(u64 doc, const std::string& words) = 0;
    // A page of Markdown open in a tab made again (unfocused; not opened if it
    // is not open).
    virtual void docs_replace(const std::string& title, std::string markdown) = 0;
    // A tab of a picture (a file, or one made) titled `title`, brought to
    // the front if one so titled is open.
    virtual void picture_tab(const std::string& title, const std::string& picture) = 0;
    // Whether the HDL design is another machine's, still to come (`then`
    // run once it has); a signal of a module added to the waves; the schematic
    // opened (fsm: its state machines; cone: the gates back from that cell or
    // net).
    virtual bool hdl_wait_far(std::function<void()> then) = 0;
    virtual void hdl_wave_add(const std::string& module, const std::string& name) = 0;
    virtual void schematic_open(bool fsm, std::string cone) = 0;
    // A list to choose from whose rows change as the user types: `typed` told
    // each new text, find_set_items() bringing its rows; whether the box at the
    // top is open.
    virtual void find_live_rows(const std::string& prompt, std::function<void(const std::string&)> typed, std::function<void(int)> chose) = 0;
    virtual void find_set_items(std::vector<std::string> items) = 0;
    virtual bool find_open() = 0;
    // The open tab of that title and kind brought to the front, the text given
    // the keyboard (null: none is open).
    virtual Doc* tab_titled(const std::string& title, const std::function<bool(const Doc&)>& kind) = 0;
    // A git command's text for a tab (`doc`), as the Git tab asks for one: its
    // answer given to that tab's feature (git show's, for a hex diff).
    virtual void git_show(u64 doc, std::vector<std::string> args) = 0;
    // A PDF at a page (from 0), what is looked for found there: in its tab if
    // it has one, else in a split to the right of a file being edited (where
    // the Docs tab is, if there is one), as K's pages go.
    virtual void pdf_open_beside(const std::string& path, int page, const std::string& find) = 0;
    // Which of the frame's text views is the one in front's (a feature's
    // marks drawn in it); a frame drawn now (the tests: what is drawn asked
    // for); the popups over the text (completions, hover, signature) closed.
    virtual u32 front_view() = 0;
    virtual void frame_now() = 0;
    virtual void popups_close() = 0;
    // Whether the window is still to be drawn again (the tests: settled).
    virtual bool redraw_due() = 0;
    // The font text is drawn in (marks a feature makes in the text, as cells).
    virtual Font& font() = 0;
    // The box at the top saying what it waits for (a list still to come), and
    // whether it is still open, waiting, under that prompt.
    virtual void find_wait(const std::string& what) = 0;
    virtual bool find_waiting(const std::string& prompt) = 0;
    // How the project's HIP files are read (the host's compile or a GPU's:
    // appgpukit.cpp), *arch the GPU's.
    virtual std::string gpu_hip_pass(std::string* arch) = 0;
    // The folder's tests looked for again (the Tests tab's).
    virtual void tests_find() = 0;
    // A notification sent to a language server by its name ("clangd"), its
    // params JSON; the problems it gives for a tab (false: it is not the tab
    // the servers follow); a workspace edit made, as Replace in files makes one
    // (*said: what was changed).
    virtual void lsp_notify(const std::string& server, const std::string& method, const std::string& params) = 0;
    virtual bool lsp_diagnostics(u64 doc, std::vector<Diagnostic>* out) = 0;
    virtual bool lsp_apply(const LspWorkspaceEdit& e, std::string* said) = 0;
    // The build's problem picked in the Problems tab while it has the keyboard
    // (-1: none).
    virtual i64 problem_picked() = 0;
    // Lines in a box floated over the text in front (at its cursor, else in
    // the middle), titled, until Esc.
    virtual void float_box(std::string title, std::vector<std::string> lines, bool at_cursor) = 0;
    // The tab the build's problem `i` was read from (its number; 0: none).
    virtual u64 build_problem_doc(size_t i) = 0;
    // The tests' (apptest.hpp): the command a run's tab ran; a build task
    // run by its key (false: it is not there); the project's Python found
    // from a worker thread (dir, top; waits for it); the test runners
    // (init.lua's and the built-in ones); whether the folder has HDL
    // sources; a counterexample's dump's failed property; a Verilog
    // testbench at a line, run; the line whose gutter is at a window point in
    // the text in front; a test debugged (a pytest test, a program in an
    // environment, debugpy listened for); a terminal's program stopped (hard:
    // killed); MATLAB's failed test's difference shown; the build's first run
    // under way, waited for.
    virtual std::string task_command(u64 doc) = 0;
    virtual bool run_task_key(const std::string& key) = 0;
    virtual std::function<std::string(const std::string& dir, const std::string& top)> python_waiter() = 0;
    virtual std::vector<TestRunner> test_runners() = 0;
    virtual bool lab_hdl() = 0;
    virtual void counterexample(const std::string& dump, const std::string& path, u32 line) = 0;
    virtual bool hdl_bench_at(const Doc& d, u64 line, std::string* name) = 0;
    virtual void hdl_run_testbench(const std::string& which) = 0;
    virtual bool gutter_line(float x, float y, u64* line) = 0;
    virtual void debug_pytest(const std::string& root, const std::string& id) = 0;
    virtual void debug_once_in(const std::string& program, const std::string& args, const std::string& cwd, const std::vector<std::string>& env) = 0;
    virtual void debug_python_listen(i64 port, int wait_s) = 0;
    virtual void term_stop(u64 doc, bool hard) = 0;
    virtual void matlab_test_diff_show(const std::string& name, const std::string& message) = 0;
    virtual bool build_first_busy() = 0;
    virtual bool build_wait() = 0;
    // C and C++ depth's (appcpp.hpp): a file's problems read as the build's
    // (a compiler's output, a crash report); a TSV or CSV file as a table
    // tab; a profile shown in the Profile tab; a core dump debugged with its
    // program; the optimisation remarks read, kept for the Inspector.
    virtual void build_read(const std::string& path) = 0;
    virtual void open_table_file(const std::string& path, Pane* in = nullptr, size_t in_at = 0, std::string* bytes = nullptr) = 0;
    virtual void take_profile(std::shared_ptr<Profile> p) = 0;
    virtual void debug_core(const std::string& program, const std::string& core) = 0;
    virtual void remarks_kept(std::shared_ptr<const std::vector<std::pair<std::string, Remark>>> kept) = 0;
    // Around the build's (appcxxtools.hpp): what save does in the pane a tab
    // is in (that pane's tab in front saved); the build's problem at the
    // cursor, or picked in the Problems tab (-1: none).
    virtual void save_in_pane_of(const Doc* d) = 0;
    virtual i64 build_problem_here() = 0;

    // `work` run on a worker thread (stop: blit is closing), what it gives
    // back then run on the main thread.
    virtual void job(std::function<std::function<void()>(std::stop_token)> work) = 0;
    // The window drawn again: what a feature shows has changed.
    virtual void redraw() = 0;
    virtual MainQueue& main_queue() = 0;

    // A VHDL testbench run (which: its entity, "": the one at the cursor).
    virtual void vhdl_testbench_run(const std::string& which) = 0;

    // A folder's simulation configurations (.blit/sim.json; null: none).
    virtual const SimConfigs* sim_configs(const std::string& root) = 0;

    // An HDL source's text: as it is in its tab, else as another machine's
    // design last read it, else from the disk here (false: none).
    virtual bool hdl_text(const std::string& file, std::string* text) = 0;

    // The cursor's place in the file in front kept in the jump list (before a
    // jump).
    virtual void jump_record() = 0;

    // A program run as a script's are (its network use logged), what it said
    // given to `done` on the main thread.
    virtual void script_run(std::vector<std::string> argv, std::string cwd, std::function<void(int, const std::string&, const std::string&)> done) = 0;

    // A muted word at the right of each row of the list just opened by
    // choose().
    virtual void find_notes(std::vector<std::string> notes) = 0;

    // Timing paths (a report's) shown in the Timing tab, `source` said as
    // where they are from.
    virtual void timing_show(std::vector<TimingPath> paths, const std::string& source, const std::string& dir) = 0;

    // Whether modal editing is in Normal mode with nothing pending (no count
    // or operator typed).
    virtual bool vim_idle() = 0;

    // A console's tab in the dock below the text (made there, read-only, if
    // *id is not open; its number kept in *id), titled `title`, brought to the
    // front with the keyboard.
    virtual Doc* dock_tab(u64* id, const std::string& title) = 0;

    // A tab's view scrolled to its cursor, if it is in front of its split.
    virtual void tab_cursor_shown(u64 id) = 0;

    // A file opened in a split of the text's, not the one of tab `away_from`
    // (a console's) nor the dock, the keyboard left where it is.
    virtual void open_file_aside(const std::string& path, u64 away_from) = 0;

    // `work` done, then the keyboard given back to the split that had it (if
    // it is still there).
    virtual void focus_kept(const std::function<void()>& work) = 0;

    // A command run in a terminal tab of the build panel (as run_command), its
    // tab's number given back (a feature told when it ends by its own hook).
    virtual u64 term_run(const std::string& dir, const std::string& cmd, const std::string& title) = 0;

    // A simulation's run ended (its terminal tab, folder, the waves it wrote,
    // when it started): its waves opened as a simulation's are.
    virtual void sim_ended(u64 term, const std::string& dir, const std::string& waves, i64 started) = 0;

    // A User event of a feature's own for init.lua's handlers (blit.on("User",
    // { pattern = ... })), its data given them.
    virtual void script_event(const std::string& pattern, const std::string& file, std::vector<ScriptField> data) = 0;

    // Two texts compared line by line in the hex diff's tab titled `title`
    // (made again if it is open), each with its file and the name it is shown
    // by.
    virtual void text_compare(const std::string& title, const std::string& path_a, const std::string& name_a, std::string a, const std::string& path_b, const std::string& name_b, std::string b) = 0;

    // The Markdown file in front shown rendered.
    virtual void markdown_view() = 0;

    // The wave tab's cursor moved to a time read from text (false: no wave
    // tab, or not in its dump).
    virtual bool wave_go_time(const TextPlace& time) = 0;

    // The wave tab the sources talk to: the first in front of a split, else
    // the first open (null: none; *doc: its tab's number).
    virtual WaveView* wave_in_use(u64* doc) = 0;

    // A variable of a wave tab's dump added to its rows; a dump changed on
    // disk read again (its tab behind or not); the waves' states named again
    // (a state machine is new).
    virtual void wave_add_var(WaveView& v, u32 var) = 0;
    virtual void wave_read_if_changed(WaveView& v) = 0;
    virtual void wave_names_again() = 0;

    // A tab brought to the front of its split, the keyboard left where it is.
    virtual void tab_to_front(u64 id) = 0;

    // A number of a feature's own for a set of problems, unique as tabs'
    // numbers are.
    virtual u64 new_id() = 0;

    // A PIO program's (.pio) check by pioasm; a constraint file's (.xdc, .sdc,
    // .pcf) the pins' checks (opened or saved).
    virtual void pio_check(const std::string& path) = 0;
    virtual void pins_saved(const std::string& path) = 0;

    // A folder's file list from its simulation configurations, the active
    // one's lists put together (null: no .blit/sim.json; *list: where it
    // was written).
    virtual std::shared_ptr<const FileList> sim_project_list(const std::string& root, std::string* list) = 0;

    // Whether the language server of the file in front offers a command; it
    // asked to run one (`then` given its result; false: no server asked).
    virtual bool lsp_has_command(const std::string& name) = 0;
    virtual bool lsp_ask_command(const std::string& name, const std::string& args, std::function<void(const std::string& result, bool failed)> then) = 0;

    // The list just opened: Left and Right on a row given to `fn` (true: it
    // took them); its rows put anew, the row `at` chosen.
    virtual void find_on_side(std::function<bool(int, bool)> fn) = 0;
    virtual void find_set_rows(std::vector<std::string> items, size_t at) = 0;

    // Pictures a feature made forgotten: those `named` says yes to (how many).
    virtual size_t pictures_unmade(const std::function<bool(const std::string&)>& named) = 0;

    // Pixels per window coordinate; each split's tab in front.
    virtual float density() = 0;
    virtual std::vector<Doc*> front_docs() = 0;

    // The language servers told a folder's Python (its interpreter, as found).
    virtual void lsp_set_python(const std::string& dir, const std::string& exe) = 0;

    // Whether a notebook tab is a script's (its # %% cells run so, saved as
    // its text).
    virtual bool nb_script(const Doc& d) = 0;

    // The project's Python (apppython.hpp): a folder's, if it is known (else
    // it is looked for); `then` run once it is known; every folder's looked at
    // again (full: its interpreter asked again too); how a message names one.
    virtual std::optional<PyFound> python_known(const std::string& dir) = 0;

    virtual void python_when(const std::string& dir, std::function<void()> then) = 0;

    virtual void python_again(bool full) = 0;

    virtual std::string python_named(const std::string& python, const std::string& root) = 0;

    // A commit made as the Git tab makes one (its message asked for); git's
    // work under way counted up or down (more: one more), for whether git is
    // busy.
    virtual void git_commit() = 0;

    virtual void git_busy(bool more) = 0;

    // A count git's state is at (counts up whenever the repository changes:
    // what was read of it is stale).
    virtual u64 git_gen() = 0;

    // Hits listed in a results tab of their own under `title`.
    virtual void results_show(const std::string& title, std::vector<ResultHit> hits) = 0;

    // A block diagram of the HDL design (a module's, "": the one at the
    // cursor, else the top).
    virtual void hdl_blocks_show(const std::string& module) = 0;

    // The pictures made and their tabs looked at again (one was drawn again
    // on disk).
    virtual void pictures_recheck() = 0;

    // MATLAB's figures drawn again for the Plots tab (pid: the process the
    // figure is of; nothing if it is not blit's MATLAB).
    virtual void matlab_figure_asked(long pid) = 0;

    // A tab of its own in a split made to the right of the one in front (in the
    // one in front, when there is no room), shown there; the keyboard stays.
    virtual Doc* new_doc_beside() = 0;

    // A tab brought to the front of its split, the keyboard left where it is.
    virtual void tab_shown_there(u64 id) = 0;

    // The pixels a tab's text has (its split's), or half the split in front's
    // when it is not open (0: neither).
    virtual void tab_room(u64 id, int* w, int* h) = 0;

    // blit's MATLAB's process, when it runs here (0: none started, or it is
    // another machine's).
    virtual long matlab_pid_here() = 0;

    // The split with the keyboard, as a token a feature does not look into: kept
    // while it opens something elsewhere, and given back (keys_back: the split
    // focused, as a click on it would).
    virtual Pane* keys_split() = 0;

    virtual void keys_back(Pane* split) = 0;

    // The split a tab is in (null: it is not open).
    virtual Pane* tab_split(u64 id) = 0;

    // What opens next opened in the first split of the text that does not float,
    // not the dock below it: when the keyboard is in the dock, or anyway (a
    // console's tab in front).
    virtual void keys_to_main(bool anyway) = 0;

    // Modal editing's selection in the file in front, if there is one.
    virtual bool vim_selected(u64* lo, u64* hi) = 0;

    // Whether the project's build runs MATLAB (a run configuration or task of its).
    virtual bool build_has_matlab() = 0;

    // A table from elsewhere put in that tab, in place of what it had.
    virtual void open_table_in(u64 doc, const std::string& name, TableMaker make, std::function<void(const std::string&)> enter) = 0;

    // The figure the Plots tab shows (appplots.hpp): its name, its process, its
    // picture's file and its title (false: none).
    virtual bool plots_current(std::string* name, long* pid, std::string* path, std::string* title) = 0;

    // The MATLAB release the settings pin (blit.opt.matlab.release; "": none),
    // as .blit/init.lua now says.
    virtual void matlab_release_set(const std::string& release) = 0;

    // blit's MATLAB (appmatlab.hpp): its workspace shown, code run at its prompt
    // (what it says given to `each`: its id), interrupted, started again, what
    // the tests are told of it, and its workspace's variables asked for again.
    virtual void matlab_workspace() = 0;

    virtual std::string matlab_eval(const std::string& code, std::function<void(const MatlabSaid&)> each) = 0;

    virtual void matlab_interrupt() = 0;

    virtual void matlab_restart() = 0;

    virtual std::string matlab_dump() = 0;

    virtual void matlab_vars_stale() = 0;

    // The file in front's Markdown or notebook view, beside it (keep_keys: the
    // split with the keyboard kept as it was).
    virtual void md_view_beside(bool keep_keys) = 0;

    // A remote kernel's array as a picture: its overview, its parts fetched as
    // they come on show (false: not opened).
    virtual bool picture_open_remote(const std::string& overview, InspectRemote remote) = 0;

    // Whether the box at the top or the side panel has the keyboard.
    virtual bool keys_taken_elsewhere() = 0;

    // Escape in a notebook's script: the keyboard to its view, where Jupyter's
    // command keys act on the cell.
    virtual bool nb_command_mode() = 0;

    // Whether modal editing's command line (:) is open.
    virtual bool vim_command_line() = 0;

    // A notebook's kernel's completions, shown with the rest.
    virtual void comp_kernel(u64 anchor, std::vector<CompletionItem> items) = 0;

    // The notebook tab a tab is of (itself, or the one whose view it is; null:
    // none).
    virtual Doc* nb_of(Doc& d) = 0;

    // The columns a notebook's view has for a cell's outputs.
    virtual u32 nb_view_room(const Doc& src) = 0;

    // What a run on another machine wrote beside a file there, looked for.
    virtual bool ran_there(const std::string& path) = 0;

    // A build task or run configuration of the Build tab's run by its name
    // (false: none so named).
    virtual bool build_run_named(const std::string& name) = 0;

    // What git last said of the repository worked in (null: none, or git is
    // off), the commits the Git tab lists, its branches and its stashes.
    virtual const GitStatus* git_status_known() = 0;

    virtual const std::vector<GitCommit>* git_log_known() = 0;

    virtual const std::vector<GitBranch>* git_branches_known() = 0;

    virtual const std::vector<GitStash>* git_stashes_known() = 0;

    // A git command that changes the repository, as the Git tab runs one (input:
    // what it reads); one run so (git's own run, for the Git tab's status); its
    // output in a tab (doc: that one, 0 a new one).
    virtual void git_act(std::vector<std::string> args, const std::string& label, std::string input) = 0;

    virtual void git_run(std::vector<std::string> args, std::string label) = 0;

    virtual void git_text(u64 doc, std::vector<std::string> args, std::string label) = 0;

    // One of the Git tab's actions by its name ("stage", "push", "delete"...);
    // the Git tab shown.
    virtual void git_command(std::string_view name, const std::string& arg) = 0;

    virtual void panel_show_git() = 0;

    // The branch about to be checked out was changed to from blit: its working
    // set comes back without asking.
    virtual void git_switch_mark() = 0;

    // A git command's output in a tab of its own (git show, a diff: as the Git
    // tab's views, of kind and path, gitui.hpp); a rebase's todo list onto a base.
    virtual void git_open_text(std::vector<std::string> args, const std::string& title) = 0;

    virtual void git_open_view(std::vector<std::string> args, const std::string& title, u8 kind, const std::string& path) = 0;

    virtual void git_rebase_open(const std::string& base) = 0;

    // A branch's pull request's checks, as the Git tab says them (apppr.hpp).
    virtual std::string pr_branch_state(const std::string& root, const std::string& branch) = 0;

    // A CI run's tab (appci.hpp: its jobs, their steps and its artefacts), and a
    // job's log.
    virtual void ci_show_run(i64 run, const std::string& title) = 0;

    virtual void ci_log(i64 run, i64 job, const std::string& title) = 0;

    // GitLab's merge requests (appgitlab.hpp: through glab).
    virtual void gitlab_mrs() = 0;

    // The theme's colours taken again (a tab of a new kind is on show).
    virtual void theme_pick() = 0;

    // Where the cursor is now remembered, to come back to.
    virtual void remember_place() = 0;

    // The side panel's tree narrowed to these files (off: all again); whether it
    // is.
    virtual void panel_narrow(const std::vector<std::string>& files, bool on) = 0;

    virtual bool panel_narrowed() = 0;

    // Whether the branch now checked out was changed to from blit (taken: asked
    // once).
    virtual bool git_switched_here() = 0;

    // A state file written on the session's writer (beside itself, then in its
    // place).
    virtual void state_write(std::string file, std::string text) = 0;

    // A message kept in the messages' list (not shown as a toast).
    virtual void keep_message(const std::string& text, int level) = 0;

    // Whether the box at the top is asking a question (sudo's password).
    virtual bool asking() = 0;

    // A missing program offered in a message with Install on it (text: what it
    // says), or on the message that said it was missing already, if one did.
    virtual void install_toast(const std::string& text, const std::string& program, const std::string& host, std::function<void()> act) = 0;
    // A split made to the right of one (null: no room for it).
    virtual Pane* split_beside(Pane* split) = 0;
    // What opens next opened in this split (new_doc, show_doc), as if it had the
    // keyboard, without focusing it: lent, and given back (split_lend again with
    // keys_split's, or keys_back).
    virtual void split_lend(Pane* split) = 0;    // A new tab right after a tab, in its split (null: it is not open); not shown.
    virtual Doc* new_doc_after(u64 id) = 0;
    // Each split but the keyboard's that shows a tab in front scrolled (smoothly)
    // to have a line of it a third of the way down.
    virtual void line_shown_beside(u64 id, u64 line) = 0;
    // The profile whose times are shown in the code (null: none).
    virtual const Profile* profile_shown() = 0;
    // Whether modal editing takes no key itself now: not in Command, Insert,
    // Replace or Visual mode, waiting for no character and with nothing typed
    // pending.
    virtual bool vim_at_rest() = 0;
    // Problems found in a run's terminal tab's output, as the build's.
    virtual void run_problems(u64 doc, std::vector<BuildProblem> found) = 0;
    // A run's terminal that printed hipify-clang's statistics: them in a tab
    // (appgpu.cpp); a failed run's rocr-debug-agent dump (as its command names
    // it, from its folder) opened, its places problems.
    virtual void hipify_output(u64 term) = 0;
    virtual void gpu_dump_after(const std::string& dir, const std::string& dump) = 0;
    // The Machine tabs open filled again (the GPUs the runs see changed).
    virtual void machine_tabs_fill() = 0;
    // init.lua's words for a GPU instruction (blit.gpu.insns; "": none).
    virtual std::string script_gpu_insn(const std::string& mnemonic) = 0;
    // The clangd command CMake's build would have (its database, its query driver).
    virtual void cmake_server_args(LspServer* s) = 0;
    // The file in front at a line and a byte of it (from 0), the line in the
    // middle of the view.
    virtual void place_shown(u64 line, u64 col) = 0;
    // Where a split is in the window, in pixels: its left and right, the top of
    // its text (below its tabs) and its bottom.
    virtual SplitBox split_box(Pane* split) = 0;
    // Each split that shows a tab, with the tab in front of it.
    virtual std::vector<std::pair<Pane*, Doc*>> front_splits() = 0;
    // What draws in pixels over the cells (null: nothing yet, before the font).
    // Before drawing, ok() says whether it can.
    virtual UiPaint* painter() = 0;
    // What the panel's Profile tab shows may have changed (it is drawn again).
    virtual void profile_changed() = 0;
    // Every split's text drawn again from the start (what is drawn in it changed).
    virtual void views_stale() = 0;
    // The folder worked in changed: what Debug ran in the last one forgotten.
    virtual void debug_forget(const std::string& was, const std::string& now) = 0;
    // init.lua's blit.gpu.engines[host] ("here": this machine).
    virtual std::map<std::string, std::vector<std::string>> script_gpu_engines(const std::string& host) = 0;
    // The panel shown (opened if it is closed) at its Profile tab.
    virtual void panel_show_profile() = 0;
    // A causal profile (Coz's) opened in its tab.
    virtual void coz_open(const std::string& path) = 0;
    // A dialog box saying `what` (level: 0 information, 1 a warning, 2 an
    // error; a scripted run writes it to stderr instead).
    virtual void tell(int level, const std::string& what) = 0;
    // The system told a long job is done (a notification, if blit is behind
    // another window and the job took longer than the settings' least; `doc`:
    // the tab it brings to the front when clicked, started_ns: when it began).
    virtual void job_notify(const std::string& title, const std::string& body, u64 doc, u64 started_ns) = 0;
    // The keyboard given to the split a file or a view opened now goes to: the
    // one in front, unless that is the terminals' (then the one it was opened
    // from, above it).
    virtual void keys_to_open_target() = 0;
    // The view in front scrolled (its target) to have a line (from 0) a third of
    // the way down, as a function gone to is shown.
    virtual void scroll_line_third(u64 line) = 0;
    // The row chosen in the box at the top taken, as Return takes it.
    virtual void find_accept() = 0;

    // Each split's tabs, in turn, with the split they are in.
    virtual void each_tab_split(const std::function<void(Pane* split, Doc& d, bool in_front)>& each) = 0;

    // Each split's tabs, in turn (in_front: the one its split shows).
    virtual void each_tab(const std::function<void(Doc& d, bool in_front)>& each) = 0;


    // The project's GPU choice (appgpukit.cpp): the folder it is kept for, the
    // devices chosen ("": all), and a new choice kept.
    virtual std::string gpu_choice_root() = 0;

    virtual std::string gpu_devices_chosen() = 0;

    virtual void gpu_devices_set(const std::string& root, std::string ids) = 0;

    // The views a feature draws in tabs of their own (a PDF's pages, a
    // picture, a table): the renderer they draw with; a tab for a file, its
    // view given by `fill` before it is shown, in place of an empty untitled
    // file in front, else after it; each split's tab in front, with the room
    // its view has (x, y, w, h: pixels); where the mouse is (pixels).
    virtual Renderer& renderer() = 0;
    virtual Doc* view_tab_open(const std::string& path, const std::function<void(Doc&)>& fill, Pane* in = nullptr, size_t in_at = 0) = 0;
    virtual void each_split(const std::function<void(Pane* split, Doc& front, int x, int y, int w, int h)>& each) = 0;
    virtual void mouse_at(float* x, float* y) = 0;
    // A link opened as a click on it opens it (beside: in the split beside).
    virtual void open_link(const std::string& url, bool beside) = 0;
    // The tab open on a file (its full path; the keyboard's split's first),
    // 0 for none; `work` done in another split (the first that is neither
    // the dock nor floating, else a new one to the right), the keyboard
    // given back after; the keyboard given to the first split whose tab in
    // front fits; a place in the tab in front gone to (from 0).
    virtual u64 open_id(const std::string& full) = 0;
    virtual void in_other_split(const std::function<void()>& work) = 0;
    virtual void focus_split_where(const std::function<bool(const Doc& front)>& fits) = 0;
    virtual void front_go(u64 line, u64 col) = 0;

    // (A view's tab given `in` a split, in the place of its tab `in_at`.)
    // A view's tab of no file, after the one in front; one in a new split
    // below (the keyboard staying where it is); the split and place of the
    // first tab that fits (false: none), and that tab shown with the keyboard;
    // a file opened as its text (a CSV's, though its table is open); the
    // keyboard given to the split beside (the last that is neither the dock
    // nor floating, else a new one to the right, with an empty file).
    virtual Doc* view_tab_add(const std::function<void(Doc&)>& fill) = 0;
    virtual Doc* view_tab_below(const std::function<void(Doc&)>& fill) = 0;
    virtual bool tab_where(const std::function<bool(const Doc&)>& fits, Pane** in, size_t* at) = 0;
    virtual void tab_focus_at(Pane* in, size_t at) = 0;
    virtual void open_as_text(const std::string& path) = 0;
    virtual void keys_to_split_beside() = 0;
    // A report table's cell's source gone to (gd: false, none); the program a
    // table's reader runs Python with, asked on the reader's thread (the
    // folder's, once it is known); a data file (an array) as a picture.
    virtual bool report_cell_source(u64 doc, const std::string& cell) = 0;
    virtual std::function<std::string()> python_for_reader(const std::string& dir) = 0;
    virtual void open_data_picture(const std::string& path) = 0;

    // For the files a later `blit` hands over: a script's ask (blit
    // --remote-*) answered, as a line of JSON; git's difftool or mergetool
    // ("diff" or "merge" of `files`) in a tab, its number (0: none); a new
    // tab, never saved, with this text in it; the window brought to the
    // front (restored, raised, the app made active), if there is one.
    virtual std::string script_answer(const InstanceAsk& ask) = 0;
    virtual u64 compare_open(const std::string& how, const std::vector<std::string>& files) = 0;
    virtual void text_new(const std::string& text) = 0;
    virtual void window_raise() = 0;
    // The split and place of a tab by its number, the keyboard's split
    // looked in first (false: it is closed).
    virtual bool tab_find(u64 id, Pane** in, size_t* at) = 0;

    // For a shared session: the clipboard's text, set and read; whether the
    // text's font is made (nothing is laid out before); the line at the top
    // of the view in front (where it is scrolling to); a tab brought to the
    // front with the keyboard (its split focused if it is not, the tab shown
    // if it is not), its view scrolled at once to have line `top` (from 0)
    // at its top (false: it is not open); a tab's text put in place of what
    // it has, as a file read again is (its colours made again, the cursor
    // kept on its line; false: it is not open); a new tab at the end of the
    // keyboard's split, not shown.
    virtual void clip_set(const std::string& text) = 0;
    virtual std::string clip_get() = 0;
    virtual void clip_put(const std::string& text) = 0;  // (put there, not kept in its history: clip_set's)
    virtual bool text_ready() = 0;
    virtual u64 front_top_line() = 0;
    virtual bool tab_at_line(u64 id, u64 top) = 0;
    virtual bool reread_only(u64 id, const std::string& text) = 0;
    virtual Doc* new_doc_end() = 0;

    // For files on other machines (appremote.cpp): the status bar's word on
    // the connections and the files on their way drawn anew; a file come
    // from there put in its tab in `split` as an opened file is (its line
    // gone to, its colours, its server, the session's place in it, the
    // recent files, the scripts told; fresh: a new file, not there yet); a
    // notebook's or a live script's file read: its script made (path: its
    // file); a notebook just come drawn beside its tab in `split` (the
    // keyboard staying where it is), if it is in front there and no session
    // is being restored; a folder there opened to work in, the file tree
    // shown; what was asked of a file there and has no answer yet told that
    // it cannot be had (a session's tab: false, it goes quietly; why: ""
    // not there); a file's text as it is on disk there compared with the
    // tab's; a file changed on disk under its own changes (a notice, the
    // next save asks).
    virtual void remote_news() = 0;
    virtual void file_came(Pane* split, Doc& d, bool fresh) = 0;
    virtual void cells_load(Doc& d, const std::string& path) = 0;
    virtual void notebook_beside(Pane* split, Doc& d) = 0;
    virtual void folder_shown(const std::string& path) = 0;
    virtual bool session_dropped(u64 doc, const std::string& why) = 0;
    virtual void disk_compare_show(u64 doc, std::string_view disk) = 0;
    virtual void disk_changed_under(Doc& d) = 0;
    // A notebook's text as its file (.ipynb) has it.
    virtual std::string nb_json(Doc& d) = 0;
    // A tab closed by its split and place: without asking, the keyboard left
    // where it is; or with the keyboard given to its split first, asking
    // about its changes unless `force` (false: it stays).
    virtual void tab_close_in(Pane* in, size_t at) = 0;
    virtual bool tab_close_at(Pane* in, size_t at, bool force) = 0;
    // Saves there and what waits for them: a save that found its file
    // changed there asked about (save over it, or compare), the tab then
    // closed (then_close) or quitting going on (then_quit) once it is
    // answered; what waited for saves going on once they are written, the
    // box that said so closed (quitting, `asked`: what is still not saved
    // asked about first; else the tab `doc` closed, its changes since asked
    // about); blit quitting at once; quitting that waited on the box called
    // off; a Save as that failed (the tab named `path` again, its language
    // server following); what a save here sets going, for a file written
    // there (`path`; its server told, git, the scripts' BufWritePost, the
    // run configurations and the project's files read again).
    virtual void save_conflict(u64 doc, bool then_close, bool then_quit) = 0;
    virtual void saves_done(bool quit, bool asked, u64 doc) = 0;
    virtual void quit_now() = 0;
    virtual void quit_called_off() = 0;
    virtual void doc_named_back(Doc& d, const std::string& path) = 0;
    virtual void doc_written(Doc& d, const std::string& path) = 0;
    // ssh's question in the box: the one shown (0: none), the box's taken
    // down, one asked (hidden as it is typed if it is secret).
    virtual u64 question_shown() = 0;
    virtual void question_drop() = 0;
    virtual void question_ask(const RemoteAsk& a) = 0;
    // The box that opens files told that a folder there has been listed; the
    // box that saves opened at `typed` for a copy of `from` (here: on this
    // machine); the machines the serial tabs' ports are on ("": this one).
    virtual void find_listed() = 0;
    virtual void ask_copy_to(const std::string& typed, const std::string& from, bool here) = 0;
    virtual std::vector<std::string> serial_hosts() = 0;
    // A connection come up: the language servers that failed on its machine
    // (their names end in `suffix`) may be tried again, and are, with the
    // files, when the next frame has been drawn (servers_due); the notebooks'
    // kernels looked at (one that went with a connection, said); the
    // project's machine's listening ports watched.
    virtual void servers_forget_failed(const std::string& suffix) = 0;
    virtual void servers_due() = 0;
    virtual void kernels_check() = 0;
    virtual void ports_watch() = 0;
    // The tree's folder at a point of the window ("": not on the Files
    // tab); the file or folder chosen in the tree while it has the keyboard
    // ("": none); a file of blit's own beside `recent` ("": this run keeps
    // none). (Work on a thread of its own: copy_thread.)
    virtual std::string panel_folder_at(float x, float y) = 0;
    virtual std::string panel_chosen() = 0;
    virtual std::string kept_file(const char* name) = 0;
    // "Edit the folder as text" (appdired.hpp): `work` run on a thread of its
    // own, of the copies' kind (stopped and joined as blit goes); files
    // renamed on disk (each from, to) whose tabs go by their new names,
    // watched by them; the tab a file a workspace edit changes is open in
    // (null: none); tabs saved by their numbers (`clean`) and what is said
    // of those not saved for changes of their own (`dirty`: "" for none);
    // whether modal editing is in Normal mode with nothing half typed (no
    // character awaited, no command begun).
    virtual void copy_thread(std::function<void(std::stop_token)> work) = 0;
    virtual void files_renamed(const std::vector<std::pair<std::string, std::string>>& moved) = 0;
    virtual Doc* edit_doc(const std::string& path) = 0;
    virtual std::string save_changed(const std::vector<u64>& clean, const std::vector<u64>& dirty) = 0;
    virtual bool vim_normal_bare() = 0;
    // What blit says of itself (appdiag.hpp): a read-only tab of text (the
    // one of that title made again, if it is open); what is working in the
    // background (each its words, and whether it can be stopped from here);
    // the memory init.lua's and the plugins' Lua holds (false: none runs);
    // the language servers' client, to read their state from; the servers
    // that would not start, or stopped working.
    virtual void text_tab(const std::string& title, const std::string& text) = 0;
    virtual std::vector<std::pair<std::string, bool>> jobs_working() = 0;
    virtual bool lua_memory(u64* bytes) = 0;
    virtual const Lsp& language_servers() = 0;
    virtual std::vector<std::string> lsp_failed() = 0;
    // A tab shown in its split, the keyboard staying where it is (its place in
    // the tab bar shown even if it is in front already).
    virtual void tab_revealed(u64 id) = 0;
    // The Docs tab's (appdocs.hpp): a document given a language as the
    // status bar gives one, in its own split, its view there back at its top
    // if it is in front (a new page in it); a link of the document library's
    // opened (DOCID#page=N; false: it is not one); a DevDocs set's page
    // opened, a name looked up in the sets named (false: none has it), their
    // entries listed (each one's set and path in *where); the same of Dash's
    // and Zeal's docsets; a name's value in a notebook's kernel shown as its
    // help (false: none there); a list to choose from whose rows come later
    // (find_set_items()), what is typed filtering them (`typed` told it);
    // the box at the top closed (chosen: as a choice closes it).
    virtual void page_language(Doc& d, const std::string& lang) = 0;
    virtual bool library_link(const std::string& url) = 0;
    virtual bool devdocs_open(const std::string& slug, const std::string& path) = 0;
    virtual bool devdocs_lookup(const std::vector<std::string>& slugs, const std::string& name) = 0;
    virtual void devdocs_entries(std::vector<std::string>* items, std::vector<std::pair<std::string, std::string>>* where) = 0;
    virtual bool docset_open(size_t set, const std::string& path) = 0;
    virtual bool docset_lookup(const std::string& name) = 0;
    virtual void docset_entries(std::vector<std::string>* items, std::vector<std::pair<size_t, std::string>>* where) = 0;
    virtual bool nb_help_value(Doc& d, const std::string& expr) = 0;
    virtual void find_live_items(const std::string& prompt, std::function<void(const std::string&)> typed, std::function<void(int)> chose) = 0;
    virtual void find_close(bool chosen) = 0;

    // The serial monitors' tabs (serialtab.hpp), hidden ones too, each with
    // its document; one opened in the terminals' split with the keyboard on
    // it (the device on the port, at that speed and framing, Return sending
    // `ret`, its crash dumps decoded as `crash` says): its tab's number; what
    // a run configuration's crash dumps are decoded with (null: the newest
    // ELF the build made, and no patterns); the run configuration whose
    // board is on a port (null: none).
    virtual std::vector<std::pair<Doc*, std::shared_ptr<SerialTab>>> serial_tabs() = 0;
    virtual u64 serial_tab_open(const SerialPortId& id, const SerialConfig& cfg, SerialReturn ret, const CrashOptions& crash) = 0;
    virtual CrashOptions crash_options(const BuildTask* config) = 0;
    virtual const BuildTask* board_config_on(const SerialPortId& id) = 0;
    // Bytes to a terminal tab's program, as typing goes (a serial tab's
    // device); what the terminals have to say taken in, their tabs drawn
    // again.
    virtual void term_send(const Doc& d, std::string_view bytes) = 0;
    virtual void term_sync() = 0;
    // A tab brought to the front of its split, the terminals' split shown
    // first if it is hidden (keys: its split given the keyboard too).
    virtual void tab_show_docked(u64 id, bool keys) = 0;
    // An ESP-IDF or PlatformIO project's Monitor run (appfirmware.cpp): its
    // board's port in a serial tab.
    virtual void firmware_monitor(const BuildTask& task) = 0;
    // The frame's tool windows (appstudio.cpp), for a panel a feature docks
    // along the bottom (the serial picker): whether the frame is drawn in the
    // window drawn now (not distraction-free, not a second window); its
    // colours; a header's height; points in pixels at the interface's scale;
    // the room along the bottom of a window w by h pixels (0 by 0: blit's
    // window), above the command line and the status bar: its left (x0), its
    // right (x1) and its bottom (y1).
    virtual bool frame_drawn() = 0;
    virtual UiChrome chrome() = 0;
    virtual int head_px() = 0;
    virtual int pt(float points) = 0;
    virtual SplitBox bottom_room(int w, int h) = 0;
    // A serial monitor opened on a port (appserial.cpp), its crash dumps
    // decoded with the ELF and patterns of `board` (a run configuration's;
    // null: the one whose port it is, else the newest ELF); the serial tabs
    // let go of a port for a flash given it back.
    virtual void serial_open(const SerialPortId& id, const SerialConfig& cfg, SerialReturn ret, const BuildTask* board) = 0;
    virtual void serial_reclaim() = 0;
    // For flashing the board (appflash.cpp): the serial tabs on a board's
    // port let go of it while its tool runs (serial_reclaim gives it back);
    // the probe chosen for the board ("Choose the probe"; `after`: once the
    // run configurations have it); a finder's Flash task's firmware on the
    // run configuration's board (appfirmware.cpp); a task run as a run of a
    // Build tab's row (`row`: its task_key) in the build's output terminal,
    // its tab's number (0: it could not be run); a word said on a row in
    // place of a run; the last run's output, its lines each after a "|"
    // ("no output": none); the folder's run configurations read now, if
    // something waits for them (the tests); F5's board debugged with its
    // probe connecting under reset.
    virtual void serial_release(const Board& b) = 0;
    virtual void probe_choose(std::function<void()> after) = 0;
    virtual BuildTask firmware_board(const BuildTask& task) = 0;
    virtual u64 build_run_on(const std::string& row, const std::string& dir, const BuildTask& task) = 0;
    virtual void build_note(const std::string& row, const std::string& words) = 0;
    virtual std::string build_last_output() = 0;
    virtual void build_settle_waiting() = 0;
    virtual void debug_under_reset() = 0;
    // A board's stream's tab (linktab.hpp: an RTT channel, its semihosting
    // output) in the terminals' split, its crash dumps decoded as `crash`
    // says (focus: the keyboard on it): its tab's number; the board F5's
    // session debugs, by its run configuration's name ("": none).
    virtual u64 link_tab_open(LinkSpec spec, const CrashOptions& crash, bool focus) = 0;
    virtual std::string debug_board_name() = 0;
    // For the embedded tools (appemb.cpp): the serial tab in front, else
    // the one on show, else the only one open (doc: its document; say: none
    // is said); init.lua's serial decoders (blit.serial.decoder), by name,
    // and bytes given to one, the frames it made of them and the bytes it
    // used (1; 0: it failed, which is said; -1: there is none of that name);
    // a key and its modifiers as the commands' keys are written; the view in
    // front scrolled to its cursor as a jump's place is shown (out of view: a
    // third of the way down).
    virtual std::shared_ptr<SerialTab> serial_here(Doc** doc, bool say) = 0;
    virtual std::vector<std::string> serial_decoders() = 0;
    virtual int serial_decode(const std::string& name, const std::string& bytes, std::vector<FrameRow>* rows, i64* used) = 0;
    virtual std::string chord_text(u32 key, u16 mod) = 0;
    virtual void cursor_shown_jump() = 0;
    // The debugger's breakpoints of blit's own (a measurement's): one put on
    // a line (from 0) of the file in front (false: one is there already),
    // one taken away (a file's line, from 0, where it is now), all of them
    // taken away, the lines of a file they are on now; where the program
    // stopped (the top frame's file and line, from 1; false: not known); a
    // command run as the debug console runs one ("continue").
    virtual bool debug_temp_break(u32 line) = 0;
    virtual void debug_temp_drop(const std::string& path, u32 line) = 0;
    virtual void debug_temp_clear() = 0;
    virtual std::vector<u32> debug_temp_lines(const std::string& path) = 0;
    virtual bool debug_stop_place(std::string* path, u32* line) = 0;
    virtual void debug_command(const std::string& what) = 0;
    // Git in the editor (appgit.hpp): git itself (git.hpp), run on its own
    // thread, which the tabs' changed lines, blame and diffs are asked of; a
    // split's text drawn again from the start (null: none); the tab a split
    // shows; the columns of text it shows, left of its minimap, less one (the
    // scroll bar's strip is over the last): what a diff in two columns or a
    // merge in three has room for; how far its text is scrolled down, in
    // pixels; the cell of the keyboard's split's text (its own size, zoomed
    // or not).
    virtual Git& git_engine() = 0;
    virtual void split_stale(Pane* split) = 0;
    virtual Doc* split_doc(Pane* split) = 0;
    virtual u32 split_cols(Pane* split) = 0;
    virtual double split_scroll(Pane* split) = 0;
    virtual void text_cell(int* cw, int* ch) = 0;
    // The tab in front's view: the row a line is drawn on, folded and wrapped
    // lines counted (a line past the last: the rows there are); the line a
    // row shows (a row past the last: the lines there are); the cursor's line
    // as it was last laid out, and whether a selection was drawn.
    virtual u64 front_row(u64 line) = 0;
    virtual u64 front_line_at(u64 row) = 0;
    virtual void front_laid_out(u64* line, bool* selected) = 0;
    // The side panel: how wide it is in pixels (0: shut), the colours the
    // theme has for indent lines (History's lanes take them), where the mouse
    // is over it in pixels from its corner (false: not over the window),
    // whether it has the keyboard; the top folder of the session's (the
    // first, or another) a path is in (""); the folder worked in changed.
    virtual int panel_px() = 0;
    virtual u32 guide_inks() = 0;
    virtual bool panel_mouse(int* px, int* py) = 0;
    virtual bool panel_keys() = 0;
    virtual std::string folder_top(const std::string& path) = 0;
    virtual void set_workdir(const std::string& dir) = 0;
    // The keys a command has now, as written ("Cmd+Option+B"; "": none);
    // the window's size in pixels; a box floated over the text drawn as a
    // menu is (its corners, its shadow, how it comes); whether the Inspector
    // is shown (it says who last changed the cursor's line).
    virtual std::string command_chord(std::string_view title) = 0;
    virtual void window_px(int* w, int* h) = 0;
    virtual void float_menu(Popup& p) = 0;
    virtual bool inspector_shown() = 0;
    // Modal editing: Visual mode, where it is on in the tab in front, left as
    // Esc leaves it; whether a command line, a search or a command is half
    // typed (a character awaited, keys begun) or, or_inserting, text is being
    // inserted or replaced.
    virtual void vim_visual_end() = 0;
    virtual bool vim_half_typed(bool or_inserting) = 0;
    // A worktree opened as the folder worked in (`from`: the one it was made
    // from, whose tabs it takes); what git said of the repository read again
    // (the working set of a branch checked out brought back; the scripts'
    // GitStatus handlers told); a commit its pre-commit hook stopped (what it
    // said, the files it was of, to stage its fixes again).
    virtual void worktree_open(const std::string& tree, const std::string& from) = 0;
    virtual void workset_status() = 0;
    virtual void script_git_status(const std::string& root, const std::string& branch) = 0;
    virtual void hook_failed(const std::string& said, const std::vector<std::string>& files, const std::string& root) = 0;
    // A binary file's version come from git show, for the hex diff that waits
    // for it (false: none waits for this tab); a diff of a binary file opened
    // as a hex diff (false: not one); two pictures compared in a tab's view
    // (empty: their files come later).
    virtual bool hexdiff_git_text(u64 doc, bool ok, std::string* text) = 0;
    virtual bool hexdiff_git_view(const std::vector<std::string>& args, const std::string& title, u8 kind, const std::string& path, const std::string& root) = 0;
    virtual std::shared_ptr<ImageView> picture_compare(const std::string& a, const std::string& b, const std::string& name_a, const std::string& name_b) = 0;
    // The keyboard given to the first split of files (neither the terminals'
    // nor floating), where it is in one of those; a tab closed without
    // asking where it is in the keyboard's split (false: it is not); a
    // command with the Build tab's ${...} filled in.
    virtual void keys_to_files() = 0;
    virtual bool tab_close_here(u64 id) = 0;
    virtual std::string with_build_vars(const std::string& cmd) = 0;

    // For the pictures and the Markdown preview: the frames drawn so far; a
    // tab made after the one in front of a split (its first, if it has
    // none), shown in front there, the keyboard left where it is; whether a
    // split floats; tabs closed without asking, the keyboard left where it
    // was if that split is still there; the theme's colours and the
    // background drawn; a row's block characters drawn in pixels (bars,
    // sparklines); whether blit is presenting (focus mode "show").
    virtual u64 frames() = 0;
    virtual Doc* new_doc_in(Pane* split) = 0;
    virtual bool split_floating(Pane* split) = 0;
    virtual void tabs_close(const std::vector<u64>& ids) = 0;
    virtual const ThemeColors& theme_colors() = 0;
    virtual const float* theme_bg() = 0;
    virtual void glyph_line(std::string_view text, int x0, int y, int cw, int ch) = 0;
    virtual bool presenting() = 0;
    // A picture as far as it has been read (asked for if it was not), its
    // GPU image for the frame being drawn, whether one is still being read,
    // a count that goes up whenever one has been (appimage.hpp).
    virtual const PictureInfo* picture(const std::string& path) = 0;
    virtual u32 picture_gpu(const std::string& path, double w, double h) = 0;
    virtual bool pictures_busy() = 0;
    virtual u64 pictures_gen() = 0;
    // A live figure's (the Plots tab's) wheel and mouse, in an image tab; a
    // click on a schematic's node (window pixels).
    virtual bool plot_wheel(const Doc* doc, float y, float mx, float my) = 0;
    virtual bool plot_mouse_down(const Doc* doc, const SDL_MouseButtonEvent& b, float px, float py) = 0;
    virtual bool plot_mouse_motion(float px, float py, bool held) = 0;
    virtual bool plot_mouse_up() = 0;
    virtual bool schematic_click(Doc& d, float px, float py) = 0;
    // A notebook's cells as the model has them, and how many times its
    // outputs have changed (false: not a notebook); the cell at the cursor
    // run, or changed; a traceback's place; an architecture report's link.
    virtual bool nb_model(const Doc& d, u64* gen, std::shared_ptr<const std::vector<NotebookCell>>* cells = nullptr, std::string* lang = nullptr,
                          std::shared_ptr<const std::map<std::string, std::string>>* widgets = nullptr) = 0;
    virtual bool nb_run_cell() = 0;
    virtual bool nb_cell(CellOp op) = 0;
    virtual void nb_trace_go(u64 source, const std::string& link) = 0;
    virtual void arch_link(const std::string& link) = 0;

    // For the command menu (appleader.hpp): whether nothing else waits on a
    // key (no find box, no panel with the keyboard, the start page gone);
    // whether the start page shows; whether modal editing takes the menu's
    // key now (Normal mode, nothing pending), and what it shows it waits on
    // (showcmd, in the text in front, not in Command mode); Vim's keys run on
    // the file in front; the context menu shut. Where the frame's parts
    // are: the splits' left edge, the right strip's width, the status
    // bar's, the toolbar's and Vim's line's heights, the window's width
    // (px). The commands: whether one is offered here, exists, how many
    // there are and each one's title, the table of what they need checked,
    // those a chord is a key of. The plugins' menu keys, how many times
    // they have changed, one's function run; init.lua's and the plugins'
    // mappings (Normal or Visual, any buffer) that start with a key: each
    // one's keys as written and its owner ("": init.lua).
    virtual bool keys_free() = 0;
    virtual bool start_shown() = 0;
    virtual bool vim_leader_ready() = 0;
    virtual std::string vim_showcmd() = 0;
    virtual void vim_keys(const std::string& keys) = 0;
    virtual void context_close() = 0;
    virtual int chrome_left_px() = 0;
    virtual int right_px() = 0;
    virtual int status_px() = 0;
    virtual int toolbar_px() = 0;
    virtual int vim_px() = 0;
    virtual int window_px_w() = 0;
    virtual bool command_offered(std::string_view title) = 0;
    virtual bool command_exists(std::string_view title) = 0;
    virtual size_t command_count() = 0;
    virtual std::string command_title(size_t id) = 0;
    virtual std::string command_needs_check() = 0;
    virtual std::vector<std::string> commands_with_key(const SDL_KeyboardEvent& k) = 0;
    virtual std::vector<ScriptMenuKey> script_menu_keys() = 0;
    virtual u64 script_menu_gen() = 0;
    virtual void script_menu_run(const std::string& keys) = 0;
    virtual std::vector<std::pair<std::string, std::string>> maps_led_by(const std::string& key) = 0;

    // For living on a desktop (appdesktop.hpp): a document's text as a
    // save writes it (a notebook's JSON); its local history told a save
    // comes, and one made as root (history, git, the language server,
    // init.lua's BufWritePost); a tab shown in front of its split with the
    // keyboard; the window (null: none); blit's own box for Save as, and
    // for opening (kFindOpen, kFindFolder); a document saved to a path;
    // whether the keys go to the view in front (no find box, no panel with
    // them); the frame's colours; pixels per point of text.
    virtual std::string text_to_save(Doc& d) = 0;
    virtual void history_before_save(Doc& d) = 0;
    virtual void saved_as_root(Doc& d) = 0;
    virtual void tab_focus(u64 id) = 0;
    virtual SDL_Window* sdl_window() = 0;
    virtual void save_as_box() = 0;
    virtual void find_box(int mode) = 0;
    virtual void save_named(const std::string& path, u64 doc) = 0;
    virtual bool keys_in_view() = 0;
    virtual const Theme& frame_theme() = 0;
    virtual float text_scale() = 0;

    // For the language servers' part (applsp.hpp): the client (App's: it
    // lets go of the documents' text before they go).
    virtual Lsp& lsp_client() = 0;
    // For what plugins add to the window (appplugins.hpp): the scripts'
    // state (App's: the Lua engine and the API fill it; null until there
    // is a script).
    virtual ScriptUi* script_ui() = 0;
    // The Lua engine's (applua.cpp): a function on the stack called (in
    // script.timeout_ms, or budget_ms); blit[table][name] put on the stack;
    // a Lua state made if there is none; a folder's .lua files run; an
    // event's handlers told (the event as scripthooks.hpp numbers it), at
    // once (fire) or when no script runs; which events are listened for,
    // looked at again; a function's call counted (true: it failed often
    // enough to be turned off); whether every key is looked at (a mapping
    // is set); blit.ui.status's text taken down; the settings a plugin set
    // forgotten (and what is left put into effect); the box's picker of a
    // script's shut.
    virtual bool script_call(int nargs, int nres, const char* what, float budget_ms = 0) = 0;
    virtual bool script_lib(const char* table, const char* name) = 0;
    virtual bool script_ensure() = 0;
    virtual void script_run_dir(const std::string& dir) = 0;
    virtual void script_hook(u32 event, u64 doc, const std::string& file, const std::string& match) = 0;
    virtual void script_fire_hook(u32 event, u64 doc, const std::string& file, const std::string& match) = 0;
    virtual void script_mask() = 0;
    virtual bool script_strike(bool ok, u32& fails, const std::string& owner, const std::string& what) = 0;
    virtual void script_keys_set(bool on) = 0;
    virtual void script_status_clear() = 0;
    virtual void script_settings_forget(const std::vector<std::string>& keys) = 0;
    virtual void find_drop_script() = 0;
    // A plugin's panel in the side panel (its id: "" when none is on show),
    // opened there and shut (to Files; hide: the panel shuts too), and
    // whether it is on show; the right strip's tool window of a plugin's
    // (the one it last showed, and the one on show now: "" none), shown,
    // the keyboard given to it or taken back, shut (and forgotten); the
    // file tree's folder ("" when it is not rooted).
    virtual std::string panel_script_id() = 0;
    virtual void panel_open_script(const std::string& id, bool focus) = 0;
    virtual void panel_close_script(const std::string& id, bool hide) = 0;
    virtual bool panel_script_showing(const std::string& id) = 0;
    virtual std::string right_script_id() = 0;
    virtual std::string right_script_shown() = 0;
    virtual void right_show_script(const std::string& id) = 0;
    virtual void right_focus(bool on) = 0;
    virtual void right_close() = 0;
    virtual void right_script_close() = 0;
    virtual std::string panel_root_dir() = 0;
    // A plugin's document opened in a tab ("tab": the split in front's,
    // "right", "below", "bottom": the dock) and shown; one shut, unsaved
    // or not; a build's problems of one id forgotten; the Tests tab's
    // runners looked for again; there is a font yet; a command's keys as
    // the menus write them; the front file's language's comment start
    // (Vim's comment syntax: "" none).
    virtual u64 doc_open_where(const std::string& title, std::string_view text, bool read_only, std::string_view where, const std::string& lang, bool focus) = 0;
    virtual bool doc_show_tab(u64 id, bool focus) = 0;
    virtual void doc_close_forced(u64 id) = 0;
    virtual void build_forget(u64 id) = 0;
    virtual void tests_changed() = 0;
    virtual bool font_ready() = 0;
    virtual std::string command_keys_shown(std::string_view title, size_t which = 0) = 0;
    virtual std::string comment_left() = 0;

    // For the studio frame (appstudio.hpp): its painter in the UI face,
    // lent to the rest of the window; the frame drawn (not in distraction
    // free or presentation mode); the strips' widths and where the side
    // panel starts; the side panel's tab (and a plugin's tab of it), shown,
    // toggled, a name typed into its tree (1: a new file); the bottom panel
    // (its split, what it shows: 1 terminals, 2 a serial port, 3 the
    // console), hidden, a terminal in it, the debugger's console; the right
    // strip's tool window (App's kRight*), toggled, the mouse over it and a
    // click; the Targets tool window's targets, the one chosen, what a card
    // offers, whether a command is offered for the project, whether its
    // tools are here for a kind of target, a card's command run, the
    // Inspector, the mouse over them; the build's and the language
    // servers' problems counted as the status bar counts them (errors,
    // warnings); what the last run did; a command's first keys that work
    // where the keyboard is; the command menu; the serial ports' picker in
    // the bottom panel; Settings; the tab in front to a window of its own;
    // the mouse in the window; the build: a task chosen, run, stopped.
    virtual void ui_painter_set(UiPaint* ui) = 0;
    virtual bool studio_on() = 0;
    virtual int strip_px() = 0;
    virtual int rstrip_px() = 0;
    virtual int panel_x0() = 0;
    virtual u32 panel_tab() = 0;
    virtual void panel_show_tab(u32 tab) = 0;
    virtual void panel_toggle() = 0;
    virtual void panel_begin_input(u8 kind) = 0;
    virtual Pane* dock_pane() = 0;
    virtual bool dock_edges(int* x0, int* y0, int* x1) = 0;  // the bottom panel's split, if it is there
    virtual int tabs_px() = 0;  // a split's tab bar's height (0: none)
    virtual int dock_tool() = 0;
    virtual void dock_hide() = 0;
    virtual void dock_terminal() = 0;
    virtual void debug_console(bool toggle) = 0;
    virtual int right_tool() = 0;
    virtual void right_toggle(int tool) = 0;
    virtual bool right_hover(int px, int py) = 0;
    virtual bool right_mouse_down(int px, int py, int clicks) = 0;
    virtual bool lab_scanned() = 0;
    virtual std::vector<TargetChoice> lab_choices() = 0;
    virtual size_t lab_selected() = 0;
    virtual void lab_select(size_t i) = 0;
    virtual std::vector<std::pair<std::string, std::string>> lab_menu(size_t i) = 0;
    virtual bool lab_allows(std::string_view command) = 0;
    virtual bool lab_ready(int kind) = 0;
    virtual bool lab_run(const std::string& command) = 0;
    virtual void lab_rescan() = 0;
    virtual bool lab_built_ok() = 0;
    virtual std::string lab_failed_note() = 0;
    virtual bool lab_inspector_on() = 0;
    virtual void lab_toggle_inspector() = 0;
    virtual bool lab_hover(int px, int py) = 0;
    virtual bool lab_mouse_down(int px, int py) = 0;
    virtual std::pair<u32, u32> problem_counts() = 0;
    virtual std::string build_activity() = 0;
    virtual std::string command_keys_now(std::string_view title) = 0;
    virtual bool leader_open() = 0;
    virtual void leader_toggle() = 0;
    virtual bool serial_dock_on() = 0;
    virtual void serial_dock_show(bool on) = 0;
    virtual bool serial_dock_hover(int px, int py) = 0;
    virtual bool serial_dock_mouse_down(int px, int py, int clicks) = 0;
    virtual void settings_open() = 0;
    virtual void window_new() = 0;
    virtual bool mouse_in_window() = 0;
    virtual void build_choose(const std::string& key) = 0;
    virtual void build_run(int index) = 0;
    virtual void build_stop() = 0;
    // The plugins' part's, for the frame's buttons (appplugins.hpp).
    virtual std::vector<ScriptButton> script_buttons() = 0;
    virtual u32 script_panel_count(bool right) = 0;
    virtual std::string script_panel_id(bool right, u32 i) = 0;
    virtual std::string script_panel_title(const std::string& id) = 0;
    virtual std::string script_panel_icon(const std::string& id) = 0;
    virtual std::string script_panel_badge(const std::string& id, u32* ink) = 0;
    virtual u32 script_panel_actions(const std::string& id, std::vector<std::pair<std::string, std::string>>* out) = 0;
    virtual bool script_panel_shown(const std::string& id) = 0;
    virtual bool script_panel_show(const std::string& id, bool focus) = 0;
    virtual bool script_panel_hide(const std::string& id) = 0;
    virtual void script_panel_act(const std::string& id, int action) = 0;
    virtual void script_toolbar_click(u32 i) = 0;
    // The split with the keyboard as the popups and marks are placed by
    // it: its text view in the frame, the cursor's line, where its text
    // starts and its right and bottom edges, how far it is scrolled, the
    // text's left margin (px); where it is scrolling to, and that set.
    struct FrontSplit {
        u32 view = 0;
        u64 cur_line = 0;
        int x1 = 0, y1 = 0, text_x = 0, text_y = 0, pad_x = 0;
        double scroll_x = 0, scroll_y = 0;
    };
    virtual FrontSplit front_split() = 0;
    virtual double front_target_y() = 0;
    virtual void front_target_y_set(double y) = 0;
    // The frame's text view with the keyboard; pixels per window
    // coordinate; the window's height (px); a cell of the front split's
    // text (px); its height; its rows and lines, one from the other (a
    // wrapped line has several); how far it can scroll; a point (window
    // coordinates) as an offset in its file, and as a line and column; a
    // split's text view; every split's text laid out again (a change to
    // files).
    virtual u32 focus_view() = 0;
    virtual int window_h() = 0;
    virtual int text_cw() = 0;
    virtual int text_ch() = 0;
    virtual double view_h() = 0;
    virtual u64 row_of_line(u64 line) = 0;
    virtual u64 line_of_row(u64 row) = 0;
    virtual double max_scroll_y() = 0;
    virtual u64 offset_at_point(float x, float y) = 0;
    virtual void point_line_col(float x, float y, u64* line, u32* col) = 0;
    virtual u32 split_view(Pane* split) = 0;
    virtual u64 split_cursor_line(Pane* split) = 0;
    virtual void splits_relaid() = 0;
    // The column a wrapped line's row starts at (0: none wrapped); a
    // colour of the theme's palette taken for an ink.
    virtual u64 wrap_start_col(u64 row) = 0;
    virtual void palette_set(u32 ink, const std::array<float, 4>& rgba) = 0;
    // The cursor shown at once (no scrolling there); the front split's
    // tab at a place (from 0) as Go to definition goes; Vim's mode
    // (Vim::Mode); Vim's selection; the pointer dragging the text; the
    // terminal's text a key brings left out (it was sent as itself); the
    // dark appearance; the look; a popup placed and drawn as a float of
    // its kind (LspFeature's kFx); init.lua's path.
    virtual void cursor_jumped() = 0;
    virtual void show_place(u64 line, u64 col) = 0;
    virtual int vim_mode() = 0;
    virtual bool dragging() = 0;
    virtual void term_drop_text() = 0;
    virtual bool dark() = 0;
    virtual Look look() = 0;
    virtual void float_popup(Popup& p, int kind) = 0;
    virtual std::string init_path() = 0;
    // A language server to start after the next frame: asked, and whether
    // it is (and no longer).
    virtual void lsp_soon(bool on) = 0;
    virtual bool lsp_soon_due() = 0;
    // The box: its list's headings, its Option keys, what its rows are
    // matched with, and the typed taken as if typed; Search everywhere's
    // open and its rows made again; the files read again when it opens;
    // Search in files for a word.
    virtual void find_headings(std::vector<bool> heads) = 0;
    virtual void find_on_alt(std::function<bool(u32 key)> fn) = 0;  // (key: an SDL_Keycode)
    virtual void find_filter_by(std::function<std::string(const std::string&)> fn) = 0;
    virtual bool find_typed(const char* text) = 0;
    virtual std::string find_typed_text() = 0;
    virtual bool find_everywhere_open() = 0;
    virtual void find_everywhere_rebuild() = 0;
    virtual void find_stale() = 0;
    virtual void find_in_files(const std::string& word) = 0;
    // Changes to many files (FilesUndo): those not open written (all: none
    // if one cannot be), kept for "Undo the last change to files", and
    // file names said ("a, b and c").
    virtual bool files_write(std::vector<FilesUndo::File>& files, bool all, std::vector<std::string>* failed) = 0;
    virtual void files_undo_keep(FilesUndo undo) = 0;
    virtual std::string files_said(const std::vector<std::string>& names) = 0;
    // A rename's edits as a results tab; the docked Outline handed the
    // symbols it asked for; the Inspector's answer; a peek of a place (and
    // a definition asked for one: asked, and taken).
    virtual void results_show_edit(const std::string& title, std::vector<ResultHit> hits, std::shared_ptr<LspWorkspaceEdit> edit) = 0;
    virtual void right_outline_take(std::vector<LspSymbol> symbols, bool server) = 0;
    virtual void lab_inspected() = 0;
    virtual void peek_show(LspLocation loc) = 0;
    virtual void peek_wait() = 0;
    virtual bool peek_taken() = 0;
    // The file's language's formatter program (format.programs): waited
    // for, or off the main thread; a format of the changed lines only
    // (asked: set, and taken), and a save being made of one formatted
    // already; the front file's indentation (a level's columns, spaces).
    virtual bool format_with_program() = 0;
    virtual bool format_soon(bool then_save, bool changed_only) = 0;
    virtual bool format_only_changed(Doc& d, const std::string& formatted) = 0;
    virtual void format_changed_set(bool on) = 0;
    virtual bool format_changed_take() = 0;
    virtual bool format_saving() = 0;
    virtual std::pair<u32, bool> format_indent() = 0;
    // One's snippets for a language as completions; tree-sitter's
    // captures of a snippet of code; a C or C++ file's compile command
    // looked for; Python bindings' definitions (a server's, if it found
    // one).
    virtual void snippet_items(const std::string& lang, std::vector<CompletionItem>* out) = 0;
    virtual std::vector<std::pair<u32, std::string>> code_captures(const std::string& lang, std::string_view code) = 0;
    virtual void cdb_check(const std::string& path) = 0;
    virtual bool bindings_definition(const LspLocation* server) = 0;
    // The plugins' completion and hover sources: whether any; asked; their
    // blit.lsp.request answers.
    virtual bool script_sources(bool hover) = 0;
    virtual void script_complete_ask(u64 anchor) = 0;
    virtual void script_hover_ask(u64 off, u64 w0, u64 w1, bool mouse) = 0;
    virtual void script_lsp_answers() = 0;
    // The rest of blit the servers' part asks: the debugger stopped, a
    // value or a peripheral's register under the pointer; the servers'
    // window; the Docs tab's lookups, a hover in it, a link opened there,
    // the Markdown outline; the linker script's and an XDC file's names;
    // the FPGA reports' outline; a library or Python dependency added; the
    // firmware's system task; a notebook's kernel asked and up; a number's
    // bases; a word's spelling fixed; HDL's and clangd's server arguments.
    virtual bool debug_stopped() = 0;
    virtual bool debug_hover_value(const std::string& expr, std::function<void(std::string value, std::string type)> then) = 0;
    virtual bool debug_periph_hover(const std::string& periph, const std::string& reg, std::function<void(std::vector<std::string>)> then) = 0;
    virtual void servers_show() = 0;
    virtual bool docs_lookup(u64 off) = 0;
    virtual void docs_from_hover(const std::string& word, const std::string& markdown) = 0;
    virtual bool markdown_outline() = 0;
    virtual bool doc_library_link(const std::string& word) = 0;
    virtual void open_named(std::string name) = 0;
    virtual void ldscript_completions(std::vector<CompletionItem>* out) = 0;
    virtual std::vector<std::string> ldscript_hover(u64 off) = 0;
    virtual bool ldscript_definition() = 0;
    virtual bool ldscript_outline() = 0;
    virtual void xdc_items(std::vector<CompletionItem>* out) = 0;
    virtual bool xdc_port_info(u64 off, std::vector<std::string>* lines, HdlPlace* at) = 0;
    virtual bool xdc_goto_port(bool beside) = 0;
    virtual bool fpga_outline() = 0;
    virtual void fw_lib_add(const std::string& name) = 0;
    virtual bool fw_system_task(BuildTask* build, BuildTask* compile_db) = 0;
    virtual void py_add_dependency(const std::string& name) = 0;
    virtual void notebook_complete_ask(u64 start) = 0;
    virtual bool notebook_kernel_up() = 0;
    virtual std::vector<std::string> number_hover(u64 off) = 0;
    virtual bool spelling_fix() = 0;
    virtual void hdl_server_args(LspServer* s) = 0;
    virtual void clangd_overrides(LspServer* s) = 0;

    // What the debugger asks (appdebug.hpp): the count that changes with
    // its breakpoints, Debug tab and stopped line; the find box asking for
    // any name (a file to write), the typed text set, a tab picked; whether
    // the side panel has the keyboard, its Debug tab shown; a source path
    // mapped, the maps learnt this session and one chosen; a tab's wrap
    // width; a file opened at a line for it (beside: not in the terminals'
    // split or over the console, the split `back` sooner); a terminal in
    // the terminals' split, the keyboard left where it was, and its end
    // told; a terminal's program's process and device; the build waited
    // for, a folder's build ready, then; the last run's output; the board
    // flashed, a flash under way; RTT's streams and session; Python's
    // adapter, debugpy ready and why not; a board's stop told to the
    // RTOS, embedded and PlatformIO tabs; messages starting so taken away;
    // a folder trusted; the CMSIS packs looked for; a test's or a fold's
    // mark in the gutter, the gutter on show; the notebook's name at the
    // cursor and its value; blit's messages kept; the split in front, one
    // focused by its id.
    virtual u64& debug_gen() = 0;
    virtual void ask_any_name() = 0;
    virtual void find_on_tab(std::function<void(const std::string&)> tab) = 0;
    virtual void find_set_typed(const std::string& text) = 0;
    virtual bool panel_has_keyboard() = 0;
    virtual void panel_show_debug() = 0;
    virtual std::string path_mapped(const std::string& path) = 0;
    virtual std::vector<std::pair<std::string, std::string>> paths_learned() = 0;
    virtual void path_choose(const std::string& from, const std::string& to) = 0;
    virtual u32 tab_wrap_width(u64 doc) = 0;
    virtual void debug_open_at(const std::string& path, u64 line, bool beside, bool when_read, u64 back) = 0;
    virtual u64 term_docked(const std::string& dir, const std::string& command, const std::string& title) = 0;
    virtual void term_ended(u64 doc, std::function<void(int)> then) = 0;
    virtual i64 term_pid(u64 doc) = 0;
    virtual std::string term_tty(u64 doc) = 0;
    virtual void build_first_settle() = 0;
    virtual bool build_ready_for(const std::string& root) = 0;
    virtual void build_when_ready(std::function<void()> go) = 0;
    virtual std::string build_dump_text() = 0;
    virtual void flash_board(std::function<void(bool)> then) = 0;
    virtual bool flash_busy() = 0;
    virtual BoardStreams rtt_streams(const BuildTask& c, const std::string& elf, const std::string& preset, bool standalone) = 0;
    virtual void rtt_session(const BuildTask& c, const std::string& elf, bool attach, BoardDebug* plan) = 0;
    virtual bool rtt_session_ready(const BuildTask& c, const std::string& elf, const std::string& preset, std::function<void()> go) = 0;
    virtual std::string py_adapter(const std::string& dir, std::string* python) = 0;
    virtual bool py_debug_ready(const std::string& dir, std::function<void()> then) = 0;
    virtual std::string py_debugpy_why(const std::string& remote) = 0;
    virtual void board_stopped_tell(bool stopped) = 0;
    virtual void unnotify_starting(const std::string& start) = 0;
    virtual void trust_folder(const std::string& root) = 0;
    virtual void packs_find() = 0;
    virtual bool test_gutter(const Doc& d, u64 line) = 0;
    virtual bool fold_header(u64 line) = 0;
    virtual bool gutter_shown() = 0;
    virtual std::string nb_expr_at_cursor() = 0;
    virtual void nb_value_at_cursor(bool picture) = 0;
    virtual const std::vector<std::string>* messages_kept() = 0;
    virtual u64 front_split_id() = 0;
    virtual void split_focus_id(u64 id) = 0;

    // What the terminals ask (appterm.hpp): the find box's key for a
    // terminal's text and what it finds on its rows (0, none: not open);
    // whether a wave tab is open; every tab and one by its id, the hidden
    // terminals' split's too; an event handled as if it came (a click the
    // tests make); a local address on another machine reached here and
    // opened; problems given under a name in the Problems tab; whether a
    // command's keys are being sent; the terminal in front, else the one
    // last used, brought to the front.
    virtual u64 find_term_key(u64 doc) = 0;
    virtual void find_term_lit(u64 doc, u64 first, u32 rows, u32 cols, bool alt, std::vector<TermLit>* out) = 0;
    virtual bool wave_any() = 0;
    virtual void each_tab_any(const std::function<void(Doc& d)>& each) = 0;
    virtual Doc* find_doc_any(u64 id) = 0;
    virtual void handle_event(const SDL_Event& e) = 0;
    virtual void forward_browse(const std::string& host, u16 port, const std::string& url) = 0;
    virtual void build_given(const std::string& name, const std::string& kind, std::vector<BuildProblem> found) = 0;
    virtual bool command_sending() = 0;
    virtual Doc* term_front_or_last() = 0;

    // What finding in the file and Search in files ask (appfind.hpp): the
    // box's state; the box opened for a purpose (App::kFind*) with what is
    // typed in it; what is typed read again; whether its rows answer what
    // is typed (waiting up to wait_ms for them); a word said as the box
    // says it (Vim's bottom line, with its modes on); the editor's selection
    // shown to Vim's mouse; a terminal's view brought to a line of its
    // stored lines (~0: back to live); the tab showing a file, if any (the
    // focused split's first).
    virtual FindBox& find_state() = 0;
    virtual void find_box_typed(int mode, const std::string& typed) = 0;
    virtual void find_query() = 0;
    virtual bool find_current(int wait_ms) = 0;
    virtual void find_say(const std::string& text) = 0;
    virtual void vim_mouse() = 0;
    virtual void term_view_line(const Doc& d, u64 line) = 0;
    virtual Doc* tab_of_file(const std::string& full, Pane** in) = 0;

    // What snippets and Vim ask (appsnippet.hpp, appvim.hpp): Vim's engine
    // (App's: the editor and the scripts use it too), and what it asked for
    // carried out after keys (a save, a split, :ls ...); a level of
    // indentation in the file in front; the language servers' popups shut
    // (LspFeature::kPop*), whether a completion list is open, a key and text
    // typed there told to them.
    virtual Vim& vim_engine() = 0;
    virtual void vim_after(u32 result) = 0;
    virtual std::string indent_unit() = 0;
    virtual void lsp_pop(u32 which) = 0;
    virtual bool lsp_completing() = 0;
    virtual void lsp_after_key(u32 key) = 0;
    virtual void lsp_typed(const std::string& typed) = 0;
    // Vim's (appvim.hpp): the rows the front split shows, and the cursor's
    // column there; the jumps as a state file keeps them, and taken from
    // one; a change of mode noted for the scripts (where a handler wants
    // it); whether this window draws the frame; the keys of a mapping under
    // way, and a script's text for the bottom line; what the find box lights
    // in the file in front; a split's id and its tabs; a new split under the
    // keyboard's, `share` of the room left to it, with a new tab that is
    // not shown yet, the keyboard given to it (null: no room).
    virtual int visible_rows() = 0;
    virtual u32 front_cur_col() = 0;
    virtual std::string jumps_text() = 0;
    virtual void jumps_take(std::string_view text) = 0;
    virtual void script_mode_note() = 0;
    virtual bool chrome_here() = 0;
    virtual std::string script_pending_keys() = 0;
    virtual std::string script_status() = 0;
    virtual const VimPattern* find_highlight() = 0;
    virtual u64 split_id(Pane* split) = 0;
    virtual std::vector<Doc*> split_tabs(Pane* split) = 0;
    virtual Doc* split_under_new(float share) = 0;
};

}  // namespace blit
