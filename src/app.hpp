#pragma once
// The application: window, input, scrolling, and the frame loop.
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_messagebox.h>
#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_video.h>

#include <array>
#include <atomic>
#include <functional>
#include <variant>
#include <map>
#include <set>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <vector>

#include "compat.hpp"
#include "build.hpp"
#include "buildscan.hpp"
#include "config.hpp"
#include "editor.hpp"
#include "folds.hpp"
#include "frame.hpp"
#include "font.hpp"
#include "fsio.hpp"
#include "githunk.hpp"
#include "instance.hpp"
#include "keymap.hpp"
#include "keymods.hpp"
#include "look.hpp"
#include "mainqueue.hpp"
#include "wake.hpp"
#include "project.hpp"
#include "syntax.hpp"
#include "remotefiles.hpp"
#include "vimpattern.hpp"
#include "wrap.hpp"

namespace blit {

std::string docs_markdown(std::string_view md);  // Markdown made easy to read as text (appdocs.cpp)
std::string docs_man_text(std::string_view text);  // a man page's (or pydoc's) plain text as Markdown (appdocs.cpp)

struct ComputeModel;
struct RemoteAsk;  // remote.hpp
struct HistoryEntry;  // history.hpp
struct FileList;
struct HdlIndex;
struct KicadDesign;
struct MutationReport;
struct RecordLayout;
struct Remark;
class StackGraph;
struct Netlist;  // netlist.hpp
struct HdlModule;
struct HdlPlace;
struct PinCell;
struct SchView;
struct TclEvent;
struct MatlabSaid;  // (matlabsession.hpp)
struct TimingPath;
struct KcValue;
struct BoardAction;

bool is_file_list_path(std::string_view path);  // a Verilog file list (.f, verible.filelist)

// The Markdown preview's inks for a theme (appmarkdown.cpp).
void md_ink_colours(const ThemeColors& tc, const float* bg, float (*ink)[3]);

// A row of a signal's drivers and loads from beyond its module's own lines
// (App::hdl_drivers_text's `more`): 0 drives, 1 wired, 2 reads.
struct HdlDriverRow {
    u8 kind = 0;
    std::string item, file;
    u32 line = 0, col = 0;
};

// The design's sources, as yosys reads them (App::hdl_sources).
struct HdlSources {
    std::string root;  // where yosys runs, and the sources' paths are from
    std::vector<std::string> files, incdirs, defines;
    std::string top;   // (empty: the one yosys finds)
    bool listed = false;  // (from the project's file list)
};

struct Options {
    const char* file = nullptr;
    std::vector<OpenAsk> more;     // the other files named after it (instance.hpp)
    const char* font = nullptr;    // font family or file; overrides the config
    // (The benchmark and test options below can only be set in a Debug
    // build: main.cpp reads their flags there and nowhere else.)
    const char* bench = nullptr;   // benchmark scenario, see appbench.cpp
    const char* shot = nullptr;    // render one frame offscreen to this BMP and exit
    const char* script = nullptr;  // input events to replay before --shot, see run_script()
    bool drive = false;            // --drive: the tests' driver, commands as JSON lines on stdin (appdrive.cpp)
    float pt = 0;                  // font size in points; 0 = from the config
    float scale = 0;               // 0 = ask the display
    int off_w = 0, off_h = 0;      // offscreen target size in pixels (no window)
    u64 goto_line = 0;             // 1-based line to show at start
    u32 goto_col = 0;              // columns scrolled horizontally at start
    int frames = 0;                // benchmark length override
    bool select_all = false;
    bool info = false;             // print the resolved settings and font, then exit
    bool clean = false;            // --clean: no init.lua, no plugins, no project scripts (a safe start, to get out of a script that breaks blit)
    bool doctor = false;           // and how blit finds the desktop (--doctor: appdesktop.cpp)
    bool list_grammars = false;    // print the grammars blit can install, then exit
    std::vector<std::string> install;  // grammars to install, then exit
    int frames_in_flight = 0;      // 0 = default
    const char* present = nullptr; // vsync | mailbox | immediate
    bool debug = false;            // GPU validation
    u64 t_main = 0;                // steady clock at entry to main()
    double launch_wall = 0;        // wall clock (s) just before exec, from the bench launcher
    float fps_cap = 0;             // frames per second to hold to without a window (tests of the cap)
    bool has_stdin = false;        // `blit -`: stdin's text, in a new tab of its own
    std::string compare;           // blit --diff, --merge: "diff" or "merge", of compare_files
    std::vector<std::string> compare_files;
    std::string stdin_text;
};

// A language's name as people write it: "C++" for "cpp", or what its
// grammar in `own` (the settings) names it (appstatus.cpp).
std::string language_name(const std::string& id, std::span<const GrammarSource> own = {});

// A project's Python, as found (apppython.cpp). For a folder on another
// machine, the root is its whole path (ssh://host/...) and the rest are as
// that machine names them.
struct PyFound {
    std::string root;      // the folder it is the Python of: the project's, or a subproject's in it
    std::string from;      // what chose it: "chosen", "pinned", ".venv", "venv", "uv", "conda NAME", "PATH" ("": nothing, the folder not reached)
    std::string command;   // the words that run it, for a shell (a path quoted)
    std::string console;   // the Python console's: IPython where its environment has it, else the same
    std::string exe;       // the interpreter itself (sys.executable): what language servers are told
    std::string version;   // "3.12.4" ("" when it would not say)
    bool debugpy = false;  // it has debugpy of its own
    std::string missing;   // what would run it is not installed: "python3 is not installed on this Mac" ("": it is)
    bool operator==(const PyFound&) const = default;
};

// One open file: its text, its colours, and where its view was left.
struct Profile;      // (profile.hpp)
struct ProfileFunc;
struct ProfView;     // a profile's tab (appprofile.cpp)
struct TermView;     // a terminal's tab (termtabs.cpp)
struct CrashOptions; // what a run's crash dumps are decoded with (crashscan.hpp)
struct MdView;       // a Markdown preview's tab (appmarkdown.cpp)
struct AsmTab;       // a file's assembly's tab (appasm.cpp)
struct TritonKernel;  // a kernel in Triton's cache (triton.hpp)
// Two texts as a unified diff: its hunks, three lines around each; style 1
// what is now and was not, 2 what was and is not, 3 a hunk's heading (apphistory.cpp).
void diff_text(std::string_view was, std::string_view now, std::string* text, std::vector<u32>* off, std::vector<u8>* style, i64* first);
struct NotebookTab;  // a Jupyter notebook's tab (appnotebook.cpp)
struct NotebookCell;  // (notebook.hpp)
struct MergeView;    // a merge tab (appgit.cpp)
struct FolderCompare;  // a folder compare's tab (appcompare.cpp)
struct GitlabPipeline;  // a GitLab pipeline's tab (appgitlab.cpp)
enum class FsKind;     // a filesystem image's kind (fsimage.hpp)
struct EspPart;        // an ESP32 partition (espparts.hpp)
struct EspPart;         // a partition of an ESP32's table (espparts.hpp)
struct RebaseView;   // an interactive rebase's tab (appgit.cpp)
// A line of a rebase tab's to-do, read: its action, the commit (an index of
// the tab's; none for an exec or a break, kept as it is written), and a
// reworded commit's new subject.
struct RebaseLine {
    std::string action;
    size_t item = ~size_t{0};
    std::string reword, verbatim;
};
struct SettingsView;  // the settings screen's tab (appsettings.cpp)
struct ImageView;    // an image file's tab (imagetabs.cpp)
struct InspectRemote;  // a remote kernel's array (inspect.hpp)
class DocLibrary;      // the document library (doclib.hpp)
struct PackRef;        // a CMSIS-Pack (packs.hpp)
struct PdfView;      // a PDF's tab (pdftabs.cpp)
struct TableView;    // a table's tab (tabletabs.cpp)
class TableSource;  // where its rows come from (table.hpp)
struct WaveView;     // a dump's waves' tab (wavetabs.cpp)
struct RemoteEntry;  // a folder's entry on another machine (remote.hpp)
struct ProbeRow;     // a row of the probe picker (probes.hpp)
struct BoardDebug;   // what a board's debug preset starts (boarddebug.hpp)
struct BoardStreams;  // its RTT and semihosting (rtt.hpp)
struct StreamPlan;    // a tab of those (rtt.hpp)
struct SerialPortId;  // a serial port, and the USB device it is on (serialtab.hpp)
struct SerialConfig;  // its speed and framing (serial.hpp)
enum class SerialReturn : u8;  // what Return sends to it (serialtab.hpp)
class SerialTab;     // a serial monitor's tab (serialtab.hpp)
class StreamTab;     // what a monitor tab keeps of a stream (streamtab.hpp)
class LinkTab;       // a board's RTT channel or semihosting output as a tab (linktab.hpp)
struct LinkSpec;     // (linktab.hpp)
class Lsp;           // the language servers' client (lsp.hpp)
enum class LspPlaceKind : u8;
struct LspWorkspaceEdit;
struct CompletionItem;  // (lsp.hpp)
struct InlayHint;
struct LspLink;
struct LspLocation;
struct LspPlace;
struct LspSymbol;
class Git;           // git, run on a worker (git.hpp)
struct GitBlame;
struct GitBranch;
struct GitCode;
struct GitCodeRun;
struct GitCommit;
struct GitStash;
struct GitStatus;
class Vim;           // modal editing (vim.hpp)
struct VimKey;
struct VimRequest;
class Renderer;      // the GPU that draws a frame (render.hpp)
class Debugger;      // the debugger's engine (debugger.hpp)
struct DebugVar;
struct DebugProbeNote;
class Builds;        // the Build tab's engine (builds.hpp)
struct BuildGroup;
struct BuildJobRow;
struct GitResult;    // (git.hpp)
struct TermLit;      // a terminal's text found on screen (termtabs.hpp)
struct TermLines;    // a terminal's lines (termtabs.hpp)
struct PrintedPort;  // a port a program on another machine printed (forward.hpp)
class DirWatch;      // the folder worked in, watched (watch.hpp)
class RemoteWatch;   // the same on another machine (remotewatch.hpp)
struct PictureInfo;  // a picture read (picturestore.hpp)
class GrammarInstaller;  // tree-sitter grammars fetched and built (grammars.hpp)
enum class FlashMode : u8;  // what a flash writes (flash.hpp)

// What a figure's axes draw (NAME.data: blit_mpl's, blit_session's), for
// the Plots tab's data tips and brushing.
struct PlotSeries {
    int axes = 0;
    std::string name;
    std::vector<double> x, y;
};

class App;
class UiPaint;  // the frame's painter (uipaint.hpp)
class TableSource;  // a table's rows (table.hpp)
namespace json {
class Value;
}

// A dev container, as its devcontainer.json says it is made (appcontainer.cpp).
struct ContainerPlan {
    std::string root, name, image, dockerfile, context, workspace, mount;
    std::string host, there;  // the folder's machine ("": this one) and its path there
    std::vector<std::string> run_args, env, mounts;
    std::string user, remote_user;                // containerUser (docker run -u), remoteUser (docker exec -u)
    std::vector<std::string> remote_env, ports;   // remoteEnv, forwardPorts
    bool override_command = true;                 // (false: the image's own command runs)
    using Commands = std::vector<std::vector<std::string>>;  // (one of devcontainer.json's commands: a string, a list, or an object of either)
    Commands initialize, on_create, update_content, post_create, post_start, post_attach;
    std::vector<std::string> ignored;             // keys blit takes no notice of
};

// What a new init.lua starts as: every setting, commented out (init.example.lua).
std::string_view init_template();
std::string lua_meta_text();  // blit's Lua API as lua-language-server's library (luaapi.cpp)
u64 resident_bytes();       // this process's resident memory now, and the most it has been (appdiag.cpp; 0: not known here)
u64 peak_resident_bytes();
u64 own_memory_bytes();     // resident, without files' pages mapped (a Mac's footprint)
struct Doc;

// Moves the places the other splits keep in a document two or more of them
// show (Pane::places) along with its edits.
struct OtherViews final : EditWatch {
    explicit OtherViews(Doc* d) : doc(d) {}
    App* app = nullptr;
    Doc* doc = nullptr;
    void edited(u64 start, u64 old_end, u64 new_end) override;
};

// What a tab is (Doc::kind): text, or a view of its own drawn over the text area.
enum class DocKind : u8 { kText, kTerminal, kProfile, kTrace, kMarkdown, kImage, kPdf, kTable, kWave };

struct Doc {
    Editor ed;
    Syntax syntax;  // after ed: it must let go of the buffer first
    Folds folds;    // what is folded away (listening to ed while there is any)
    Folds made;     // the folds one made (zf, Vim's manual ones): kept while open too, for zc to close again
    u64 id = 0;     // stays the same however the tabs are reordered
    double scroll_x = 0, scroll_y = 0;  // the view, kept while another tab is in front
    // Shown in more than one split, the editor holds one split's cursor at a
    // time: this one's (a pane's id; 0: none in particular), the others'
    // being kept in their Pane::places.
    u64 placed = 0;
    OtherViews others{this};
    // The widest line, in columns, and the revision of the text it was
    // measured at (see App::widest_line()).
    u64 widest_rev = ~0ull;
    u32 widest_tab = 0;
    u64 widest_cols = 0;
    // Columns per level of indentation, guessed from the text; 0: not yet.
    u64 indent_rev = ~0ull, indent_lines = 0;
    u32 indent_step = 0;
    bool indent_tabs = true;
    bool indent_chosen = false;  // chosen from the status bar: no longer guessed (indent_step 0: the tab width)
    // What its .editorconfig files say of it (editorconfig.hpp), read once it is shown; null: none, or not read yet.
    std::shared_ptr<const struct EditorConfig> ec;
    bool ec_read = false;
    std::string lang;            // its language as chosen from the status bar ("-": plain text); empty: by its name
    // A big file's widest line is found on a thread of its own, which
    // leaves the answer here. Declared last: the thread is stopped and
    // waited for before the text it reads goes.
    u64 measuring_rev = 0, measured_cols = 0;
    u32 measuring_tab = 0;
    std::atomic<bool> measured{false};
    std::jthread measurer;
    // Cell bits for each of its syntax style ids (see App::pick_theme()).
    u32 style_bits[256] = {};
    size_t styles_known = 0;

    // Git's view of it (appgit.cpp): the lines that differ from the
    // committed text and who last changed each line, each with the
    // revision of the text it was worked out for and the one last asked
    // about, and whether blame shows (it does only when it is turned on:
    // Cmd+Option+B, or the Git tab's Blame).
    Git* git = nullptr;  // set once something has been asked about this document
    std::vector<GitHunk> hunks;
    std::shared_ptr<const std::string> hunks_base;  // the committed text they were worked out against (what a revert puts back)
    u64 hunks_rev = ~0ull, hunks_asked = ~0ull, hunks_gen = 0;
    std::shared_ptr<GitBlame> blame;
    u64 blame_rev = ~0ull, blame_asked = ~0ull, blame_gen = 0;
    bool blame_on = false;
    // A blame tab's: the commit whose version of a file it shows, and the
    // file's name there (its blame is of that version); whether that text
    // has come. And a line whose commit is to be shown (blame_then_do 1),
    // or blamed past (2), once the blame being worked out comes.
    std::string blame_at, blame_rel;
    bool blame_loaded = false;
    u64 blame_then = ~0ull;
    u8 blame_then_do = 0;
    std::shared_ptr<struct GitView> gitview;  // a diff tab's: what it shows, how it was asked for, its hunks
    // A diff or a merge tab's code coloured as its language is (appgit.cpp):
    // the syntax styles its marks have from 5 on, by name; and in one column,
    // each line's bar in the gutter (1 added, 2 taken away).
    std::vector<std::string> code_styles;
    std::vector<u8> line_signs;
    std::shared_ptr<RebaseView> rebase;  // an interactive rebase's tab: the commits, and what is done with each (appgit.cpp)
    std::shared_ptr<struct DirEdit> dired;  // a folder's tab, its entries as text to edit (appdired.cpp)
    bool pins_list = false;  // "Edit the pinned files": saved, its lines are the pins (appfind.cpp)
    std::shared_ptr<MergeView> merge;  // a merge tab's: a conflicted file's three versions, and what is taken of each (appgit.cpp)
    u64 seen_rev = ~0ull, changed_ns = 0;  // when its text was last seen to have changed
    u64 hist_rev = ~0ull, hist_ns = 0;     // the text last kept in its local history, and when (apphistory.cpp; 0: not yet this session)
    bool hist_disk = false;                // the text it had on disk kept, at its first save this session (apphistory.cpp)
    i64 disk_stamp = 0;                    // the file's change time when it was last read or written
    std::optional<std::string> renamed_from;  // (Save as: the name it had, back again if the save fails)
    bool disk_moved = false;               // its file changed on disk under changes of its own: the next save asks first
    bool gone = false;                     // its file is no longer on disk (moved or deleted elsewhere): the tab says so; saving writes it back
    bool save_over = false;                // (and the answer was to save over it)
    bool save_read_only = false;           // its file is read-only, and the answer was to write it anyway (:w!, Save anyway)
    // A tab that shows something made and not a file (a diff, a commit):
    // what it is called, that it is not to be typed in, and its colours.
    std::string title;
    // The command-line window's (q: q/ q?, appvim.cpp): which history it
    // shows (':' or '/'; 0: it is not one), and the split it was opened from.
    char cmdwin = 0;
    u64 cmdwin_from = 0;
    // The encoding its file is in (encoding.hpp's Encoding: 0 UTF-8), kept
    // as it is saved; and a hex view's (apphex.cpp): its file's bytes as rows to edit.
    u8 encoding = 0;
    std::shared_ptr<struct HexEdit> hex;
    // A file too large to highlight: said once (big_noted), and highlighted
    // anyway once asked (syntax_forced).
    bool big_noted = false, syntax_forced = false;
    bool read_only = false;
    // Vendored or generated code (search.vendor, or its first lines say it
    // was generated): why ("third_party/", "generated"), and whether the
    // person has said it may be changed (Allow editing this vendored file). Until
    // then typing in it is refused, with a word on why.
    std::string vendored;  // (or "binary": a file with NUL bytes, kept from typing in the same way)
    bool vendor_allowed = false;
    bool binary = false;  // its first 8 KB have a NUL in them (and it is not UTF-16): its bytes saved as they are
    bool vendor_locked() const { return !vendored.empty() && !vendor_allowed; }
    bool no_numbers = false;  // drawn with no line numbers (the debug console: its lines are not a file's)
    bool report = false;      // a report blit wrote (a text tab, a .txt in its cache): read, not edited; no numbers, mode or Ln, Col
    bool loading = false;  // a file on another machine, on its way (read only until it is here: see appremote.cpp)
    bool must_exist = false;  // (and asked for as one that is there, by gf or a click: if it is not, its tab goes)
    u64 goto_line = ~0ull;  // and where the cursor goes when it is (a line from 0, and a byte in it)
    u32 goto_col = 0;
    bool goto_utf16 = false;  // (goto_col is a language server's that counts UTF-16 units, not bytes)
    std::shared_ptr<ProfView> prof;  // a profile's tab: drawn over the text area (appprofile.cpp)
    std::shared_ptr<TermView> term;  // a terminal's tab: drawn over it too (appterm.cpp)
    std::shared_ptr<MdView> md;      // a Markdown preview's tab: drawn over it too (appmarkdown.cpp)
    std::shared_ptr<struct DocsTab> docs;  // the Docs tab's: its pages (appdocs.cpp)
    std::shared_ptr<struct CiTab> ci;      // a CI run's tab: its jobs, by line (appci.cpp)
    std::shared_ptr<struct PrTab> prtab;   // a pull request's tab: what each line is (apppr.cpp)
    std::shared_ptr<struct ResultsTab> results;  // a results tab's: its hits, and what each line is (appresults.cpp)
    std::shared_ptr<struct JsonTab> jtree;       // a JSON tree's tab: what is open, and what each line is (appjson.cpp)
    std::shared_ptr<struct LogTab> log;          // the system log's tab: its entries, as they come (applog.cpp)
    std::shared_ptr<struct SvTab> sv;            // a SystemVerilog view's tab: a regression, a simulation's log, assertions, coverage, UVM's structure, registers (appsv.cpp)
    std::shared_ptr<struct ContainersTab> containers;  // the containers tab's: docker's containers, images and compose projects (appcontainers.cpp)
    std::shared_ptr<struct MachineTab> machine;  // the Machine tab's: CPU, memory and processes, here or on a host, looked at while on show (appmachine.cpp)
    std::shared_ptr<struct HexDiffTab> hexdiff;  // a hex diff's: its changes' lines, ]c and [c (apphexdiff.cpp)
    i64 issue = 0;  // an issue's tab: its number (appissues.cpp)
    std::shared_ptr<AsmTab> asmv;    // a file's assembly's tab (appasm.cpp)
    std::shared_ptr<NotebookTab> nb;  // a notebook's: what it was, its outputs (appnotebook.cpp)
    bool mlx = false;  // a MATLAB live script's: its script, read-only (mlx.hpp)
    std::shared_ptr<SettingsView> settings;  // the settings screen's: its settings, a line each (appsettings.cpp)
    std::shared_ptr<struct Minimap> minimap;  // its minimap's tiles (appminimap.cpp)
    u64 hl_gen = 0;  // counts up as its syntax colours change
    signed char wrap_choice = -1;  // its own soft wrap (Soft wrap (on or off)): 1 on, 0 off, -1 as the settings say
    std::shared_ptr<ImageView> image;  // an image file's tab: drawn over it too (imagetabs.hpp)
    std::shared_ptr<SchView> sch;      // a schematic's tab (appschematic.cpp): its picture is `image`'s
    std::shared_ptr<PdfView> pdf;      // a PDF's tab: drawn over it too (pdftabs.hpp)
    std::shared_ptr<TableView> table;  // a CSV or TSV file's table: drawn over it too (tabletabs.hpp)
    bool as_text = false;              // (a CSV or TSV file on another machine asked for as its text: not made a table when it comes)
    std::shared_ptr<WaveView> wave;    // a dump's waves' tab: drawn over it too (wavetabs.hpp)
    std::shared_ptr<struct TraceTab> trace;  // a trace's timeline: drawn over it too (apptrace.cpp)
    // What the tab is: its text (a file's, or the lines of a tab of blit's
    // own: Git's, results, settings...), or a view of its own drawn over the
    // text area, one of those above. Asked through these, not by a list of
    // the views at each place, so that a new view is added once: here.
    DocKind kind() const {
        if (term) return DocKind::kTerminal;
        if (prof) return DocKind::kProfile;
        if (trace) return DocKind::kTrace;
        if (md) return DocKind::kMarkdown;
        if (image) return DocKind::kImage;  // (a schematic's too: its picture is image's)
        if (pdf) return DocKind::kPdf;
        if (table) return DocKind::kTable;
        if (wave) return DocKind::kWave;
        return DocKind::kText;
    }
    // A view drawn over the text area: the text under it is not what is
    // seen, and is not edited, completed, parsed, saved or brought back.
    bool drawn_over() const { return kind() != DocKind::kText; }
    bool has_own_text() const { return kind() == DocKind::kText; }
    // Its text parsed for syntax; its tab brought back with the session (one
    // with no file and no text: nothing to come back to).
    bool syntax_wanted() const { return has_own_text(); }
    bool restorable() const { return has_own_text() && !(ed.path.empty() && ed.buf.size() == 0); }
    bool term_closed = false;        // (its program has ended, and that has been seen to)
    std::unique_ptr<Highlights> marks;
    bool ui_face = false;  // a page of blit's own (Settings): its text drawn in the UI face (App::ui_view_layout)
    // The closers that Enter between a pair put on a line of their own
    // (appedit.cpp): where each is, moved with every edit, forgotten when
    // an edit takes it. The same closer typed on a blank line above with
    // only blanks between is that one (no second closer is left).
    struct PendingClosers final : EditListener {
        std::vector<u64> at;
        bool on = false;
        void on_edit(const TextEdit& e) override {
            std::erase_if(at, [&](u64& p) {
                if (p >= e.old_end) {
                    p = p - e.old_end + e.new_end;
                    return false;
                }
                return p >= e.start;
            });
        }
    } closers;

    // (Git's worker may be reading the text: it lets go first. app.cpp)
    ~Doc();
};

struct TabBar;  // a pane's tab bar and line numbers, as cells (apptabs.cpp)
struct Crumbs;  // a pane's breadcrumbs under its tabs, as cells (appshape.cpp)
struct Sticky;  // the scope lines pinned at the top of a pane's view (appshape.cpp)
struct Ruler;   // the marks along a pane's scroll bar (appshape.cpp)
struct ScriptKey;  // a key held back for the mappings (applua.cpp)

// One split of the window: a group of tabs, and the view of the one in
// front. A window that is not split has one.
struct Pane {
    u64 id = 0;
    // The window it is in: 0 the first, else an AppWindow's id
    // (appwindows.cpp); and when it last had the keyboard.
    u32 win = 0;
    u64 focused_ns = 0;
    // A peek's box (apppeek.cpp): not one of the window's splits but over
    // one (host), placed under the line it was asked from (peek_line, the
    // host's).
    bool floating = false;
    u64 host = 0;
    u64 peek_line = 0;
    // Its files, in the order of their tabs, and the one in front. Never
    // empty while the pane is on show.
    std::vector<std::shared_ptr<Doc>> docs;  // (shared: one file can show in several splits, each with its own place in it)
    Doc* doc = nullptr;
    size_t tab = 0;
    // Its place in each document another split shows too, kept while that
    // split has the document's editor (see App::place_view()): the cursor
    // and the selection, and, while the document is not in front here,
    // the scroll.
    struct Place {
        Editor::Caret caret;
        double scroll_x = 0, scroll_y = 0;
        bool scrolled = false;  // (the scroll is kept here, not in the document)
    };
    std::unordered_map<u64, Place> places;
    // Where it is in the window, in pixels, and where in that the text
    // starts: right of the line numbers, under the tab bar.
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    int text_x = 0, text_y = 0;
    // Scroll position in pixels; scroll eases toward target.
    double scroll_x = 0, scroll_y = 0;
    double target_x = 0, target_y = 0;
    // Cursor and selection in (line, column), cached per edit/move.
    u64 cache_rev = ~0ull, cache_cursor = ~0ull, cache_anchor = ~0ull, cache_folds = ~0ull;
    u64 cur_line = 0;
    u64 cur_row = 0;  // the row of the view it is on: its line less those folded away above it
    std::vector<u64> row_lines;  // with lines folded, the line each row of the view shows (GridSpec::row_lines)
    std::vector<u32> row_cols, row_ends;  // with lines wrapped, where each row starts in its line and where its part ends (GridSpec)
    std::unique_ptr<Wrap> wrap;           // this view's soft wrap, while its file wraps (appwrap.cpp)
    std::vector<GridNote> fold_notes;  // (fold_notes(): the notes after its folded lines, with the others)
    std::vector<u32> fold_note_cells;
    u32 cur_col = 0;
    u32 cur_x = 0;  // the column along its row, where it is drawn: cur_col less where a wrapped line's row starts
    u64 sel_line0 = 0, sel_line1 = 0;
    u32 sel_col0 = 0, sel_col1 = 0;
    bool has_sel = false;       // there is a selection to draw: the editor's own, or Visual mode's
    bool cache_visual = false;  // and it was Visual mode's when the cache was made
    // What the renderer remembers about this view from frame to frame.
    AnchorCache anchors;
    GuideCache guides;
    u32 view = 0;  // which of the last frame's text views was this pane's
    std::shared_ptr<TabBar> bar;
    std::shared_ptr<Crumbs> crumbs;  // (appshape.cpp)
    std::shared_ptr<Sticky> sticky;  // (appshape.cpp)
    std::shared_ptr<Ruler> ruler;    // (appshape.cpp)
    // Its scroll thumb: how strongly it shows (it fades away when the view
    // has been still a while), when it starts to fade, and where the view
    // was when it last showed fully.
    float thumb_alpha = 1;
    bool has_thumb = false;  // there is something to scroll (set when it is laid out)
    u64 thumb_until_ns = 0;
    double thumb_x = -1, thumb_y = -1;
    // Its own text size (appzoom.cpp): points more (or fewer) than the
    // window's, and the font of that size it is drawn in (null: the
    // window's). Its scroll and everything in its text are in that font's
    // cells.
    int zoom = 0;
    Font* font = nullptr;
};

// How the window is split: a leaf shows a pane, anything else is two
// halves, side by side or one above the other, each split further or not.
struct SplitNode {
    Pane* pane = nullptr;
    bool side_by_side = true;
    float share = 0.5f;  // of the first half
    std::unique_ptr<SplitNode> a, b;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // where it was last placed
};

// A window besides the first (appwindows.cpp): its splits, a tree of its
// own as the first window's is, and what it is drawn in.
struct AppWindow {
    u32 id = 0;                  // (Pane::win)
    SDL_Window* sdl = nullptr;   // null off a display (the tests'), drawn into the offscreen target
    int gpu = 0;                 // the renderer's id for it
    std::unique_ptr<SplitNode> split;
    int px_w = 0, px_h = 0;      // its size in pixels, as last drawn
    float density = 1;           // pixels per window coordinate
    std::string title;           // as last set (its file in front)
    // Its display's text scale, where it is not the first window's (a
    // Retina laptop's beside a monitor of 1x): its text drawn in a font of
    // its own at that scale, a page of the glyph atlas (App::window_font),
    // in place of the first window's while it is laid out or handled.
    float scale = 0;
    std::unique_ptr<Font> font;
    // Drawn again: something in it, or something it shows, has changed
    // since (windows_draw; not on every frame of the first window).
    bool dirty = true;
    u64 key = 0;  // (what it showed when last drawn: its splits' files, their text, cursors and places)
};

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
// A text against another as a unified diff (apphistory.cpp): its hunks,
// three lines around each; style 1 what is now and was not, 2 what was and
// is not, 3 a hunk's heading; *first the first hunk's line (-1: none).
void diff_text(std::string_view was, std::string_view now, std::string* text, std::vector<u32>* off, std::vector<u8>* style, i64* first);
struct ResultReplace {
    VimPattern pattern;
    std::string with;
    bool rules = false;
};

class App {
public:
    App();
    ~App();
    int run(const Options& opt);

private:
    bool init(std::string* err);
    void loop();
    bool loop_once(int block_ms);  // one turn of the main loop: whether anything happened (app.cpp)
    bool settle_until(const std::function<bool()>& done, u64 limit_ms);  // turns of it until done (false: at the limit)
    bool settle(u64 limit_ms);  // turns of it until nothing is busy and nothing more comes
    std::vector<std::string> busy_now() const;  // what is working off the main thread, a word each
    bool build_busy() const;
    bool build_live() const;
    bool probes_busy() const;
    bool firmware_busy() const;
    bool serial_ports_busy() const;
    bool serial_lines_busy() const;  // (a serial tab's line changes under way: SerialTab::busy)
    bool capture_busy() const;
    bool debug_board_ending() const;  // the last board session's debugger, and its gdb server, still going (appdebug.cpp)
    void debug_board_free(std::function<void()> then);  // then, once that has let go of the probe (at once if it has)
    // A board session holds the probe that a flash or a Board action needs:
    // asked first, "Stop debugging, WHAT" (and debug again, `again`); then
    // `go` once the probe is let go of. False: no session holds it, go now.
    bool debug_board_holding(const std::string& what, bool again, std::function<void()> go);
    bool find_busy() const;
    bool md_busy() const;
    bool py_busy() const;
    bool project_busy() const;
    void handle(const SDL_Event& e);
    void handle_event(const SDL_Event& e);
    void on_key(const SDL_KeyboardEvent& k);
    void on_wheel(const SDL_MouseWheelEvent& w);
    void on_mouse_down(const SDL_MouseButtonEvent& b);
    void on_mouse_motion(const SDL_MouseMotionEvent& m);
    void drag_thumb(float y);

    FrameResult frame(FrameStats* st = nullptr);
    void pace();  // holds the next frame back to the display's rate, where the window system does not
    void choose_images();  // how many images of the window may be under way, for what is drawn now
    // The GPU's device lost (a reset, a driver after suspend, a compositor
    // restarted) or frames failing one after another: the unsaved text kept
    // first, then the device made again (the CPU's driver if the GPU's will
    // not start), the pictures made again on it, and that said. If none can
    // be made, said in a box of the system's, and tried again every few
    // seconds (device_wait_ms, device_tick).
    void device_recover();
    int device_wait_ms() const;
    void device_tick();
    u64 device_retry_ns_ = 0;  // (no device: when it is tried again; 0: there is one)
    bool device_box_said_ = false;  // (the system's box said so, once)
    int frames_failed_ = 0;  // frames in a row the GPU did not draw (not lost: failed)
    bool window_lost_ = false;  // (another window's frame found the device lost)
    u64 redraw_ns_ = 0;  // (the window's next image not had in time: a frame tried again then)
    FrameResult no_image_ = FrameResult::kDrawn;  // (loop_once asked for the window's next image and had none, for this: the frame draws nothing)
    // The first window can be seen: not minimized, hidden, nor covered whole
    // (as its window system says). A frame is not drawn while it cannot be;
    // one is drawn as it can be again.
    bool on_screen() const;
    void layout(int w, int h, FrameDesc& fd);
    bool step_scroll(double dt);
    void scroll_to_cursor(bool jump = false);
    void clamp_scroll();
    double max_scroll_y() const;
    u64 offset_at_point(float x, float y) const;
    void point_line_col(float x, float y, u64* line, u32* col) const;
    void caret_marks(FrameDesc& fd);
    struct SnippetRun;
    std::shared_ptr<SnippetRun> snippet_;  // a snippet being filled in (appsnippet.cpp)
    std::vector<GridDeco> snippet_decos_;
    bool snippet_live();
    void snippet_end();
    void snippet_pop();  // the snippet in front done: the one it was put in (if any) goes on
    void snippet_expand(std::string_view body, u64 from, u64 to, const std::string& selected);
    void snippet_go(size_t k);
    bool snippet_key(const SDL_KeyboardEvent& k);
    void snippet_pick();
    void snippet_marks(FrameDesc& fd);
    std::string snippet_dump();
    u32 vim_feed(const VimKey& v);
    void edit_key(const SDL_KeyboardEvent& k, i64 page);
    void caret_add_match(bool every, bool skip = false);
    void caret_pop();               // the caret added last taken back (Cmd+U)
    void carets_per_line();         // a caret at the end of each line selected
    void carets_by_pattern(bool split);  // the matches of a pattern in what is selected, each selected (split: what is between them)
    void carets_align();            // blanks before the carets until they are in one column
    std::vector<Editor::Caret> caret_history_;  // (each primary before Cmd+D added the next: Cmd+U goes back)
    std::string caret_word_;        // (the word Cmd+D took from the cursor: what it looks for, as a whole word)
    void caret_add_line(int dir);
    void carets_to_visual();
    void carets_from_visual();
    void caret_click(float x, float y, bool drag);
    std::string carets_text() const;
    void carets_paste(const std::string& text);
    std::string caret_dump() const;
    std::vector<GridDeco> caret_decos_;
    std::vector<Editor::Caret> column_keep_;  // (Alt+drag: the carets there were before it)
    u64 column_from_line_ = 0;
    u32 column_from_col_ = 0;
    bool column_drag_ = false;
    void refresh_cursor_cache();
    void update_title();
    bool load_font(std::string* err);
    void rescale_scroll(int old_cw, int old_ch);  // every view keeps its place when the cells change size (a zoomed split: zoom_refont's)
    bool adopt_font(std::unique_ptr<Font> f, std::string* err);
    FontSpec font_spec(float scale) const;
    void pick_theme();
    void start_syntax(u64 first_line, bool at_launch = false);
    void stop_syntax();
    void sync_syntax();
    void settle_syntax();
    std::string file_language() const;
    void want_grammars();
    void sync_grammars();
    void grammar_install();  // the grammar of the file in front's language, fetched and built (a command)
    // Installing what a feature found missing (install.hpp, appinstall.cpp):
    // offered as each is found (a message with Install on it), and listed by
    // a command; asked about on that machine, then put to the owner with
    // where it comes from, then run there.
    void install_sync();                                            // (each turn of the loop: new ones offered)
    void install_offer(const std::string& key, const std::string& host);
    void install_list();                                            // the command: every one offered, to choose
    void install_done();                                            // (Wake::kInstall: a plan or a run has ended)
    std::string install_dump();                                     // (tests)
    bool install_idle() const;                                      // (tests) nothing being asked about or installed
    std::string install_plan_dump(const std::string& key, const std::string& host);  // (tests) the way there, asked now
    std::string toast_dump();                                       // (tests) the messages on show, a button's word in brackets
    void toast_click_newest();                                      // (tests) the newest message with a button: its button
    void toast_drop(size_t i, bool taken);                          // a message out of the boxes (an offer not taken: kept with it)
    void toast_room();                                              // at most three on show: the least of the others goes
    void toast_hover(int px, int py);                               // the pointer over the messages: their time stands still
    bool toasts_dismiss();                                          // Esc: every box shut (false: none was on show)
    bool toast_act_newest();                                        // the newest offer, done (false: none)
    std::string toast_offer(const std::string& text) const;         // the word of the offer kept with a message, or ""
    bool toast_offer_take(const std::string& text);                 // that offer done
    std::string toast_boxes_dump();                                 // (tests) each message's box, button and close button, in points
    std::string contrast_dump() const;                              // (tests) the worst contrast of the frame's quieter colours on its surfaces
    // "Compare with a workload…" in a Compute tab (b): another workload in
    // its database, or a workload folder beside it compared by
    // rocprof-compute's analyze -p BASE -p THIS on that machine, whose
    // database then opens (apptable.cpp).
    void compute_compare(u64 doc, const std::string& full, std::shared_ptr<const ComputeModel> m);
    void compute_compare_done();  // (Wake::kCompare)
    bool compare_idle() const;    // (tests) no listing or comparing running, nothing left to take
    // A Verilog file list's own problems, in the Problems tab under its
    // name: read as it is opened and saved (apphdl.cpp).
    void hdl_list_check(const std::string& path);
    // The working folder's file list (files.f, rtl.f, ...), as last read
    // (null: none); and a server's command given what it says (verible's
    // --file_list_path, a flat list in blit's cache).
    std::shared_ptr<const FileList> hdl_project_list(std::string* path = nullptr);
    // The design's hierarchy, from its sources' text (hdlindex.hpp): the
    // list's files, else the .sv and .v files beside the file in front.
    // A command lists it from each top; a hierarchical name (a wave's
    // signal, gd there) goes to the place that declares it.
    std::shared_ptr<const HdlIndex> hdl_index_now();
    bool hdl_far(const std::string& root, std::function<void()> then = {}, bool again = false);  // another machine's design read (false: still to come; again: read once more first)
    void hdl_list_problems(const std::string& list, const struct FileList& fl);
    void file_gone(const std::string& path);  // apphdl.cpp: a file no longer on disk: the problems found in it (a file list's) gone
    void hdl_far_done();                                                     // (Wake::kHdl)
    bool hdl_far_busy() const;
    bool hdl_wait_far(std::function<void()> then);  // (true: the design is another machine's, still to come; then run once it has)
    bool hdl_text(const std::string& file, std::string* text);
    std::vector<std::string> hdl_far_files();  // another machine's design's sources, as last read  // a source's text: its tab's, another machine's as read, else the disk's
    void hdl_hierarchy();
    std::vector<std::string> hdl_hier_texts();
    bool hdl_hier_side(int index, bool right);
    void hdl_hier_tops();
    void hdl_go_path(const std::string& path, const std::string& file = {}, u32 line = 0);  // (file, line: where a dump says it is declared, for a design with no index)
    void hdl_server_args(LspServer* s);
    void bd_show();  // "Show the block design…" (apphdl.cpp)
    // SystemVerilog verification (appsv.cpp): the project's simulation
    // configurations (.blit/sim.json) and the active one's file lists, runs
    // and regressions, a run's log, assertions and functional coverage,
    // UVM's structure, constraints, register maps, an X traced back.
    struct SvUi;
    std::shared_ptr<SvUi> svui_;
    SvUi& sv_ui();
    std::shared_ptr<const struct FileList> sv_project_list(const std::string& root, std::string* list);  // (the active configuration's lists, put together; null: no .blit/sim.json)
    void sv_config_pick();
    void sv_config_edit();
    void sv_run_ask();
    void sv_run(const std::string& test, const std::string& seed);
    void sv_run_ended(u64 doc, int status);  // (build_ended: a run's terminal has ended)
    void sv_regress_pick();
    void sv_regress_start(const std::string& file);
    void sv_regress_jobs(std::vector<struct RegressJob> jobs, const std::string& name, const std::string& file, u32 workers, u32 timeout, const std::string& submit);
    void sv_regress_next();
    void sv_regress_stop();
    void sv_regress_runs();
    void sv_regress_fill();
    void sv_regress_compare(const std::string& kept);
    void sv_log_pick();
    void sv_log_open(const std::string& path, const std::string& title = {}, u32 at = 0);  // (at: the log's line, from 1, the cursor goes to)
    void sv_log_fill(Doc& d, u32 at = 0);
    void sv_log_diff(const std::string& a, const std::string& b);
    void sv_asserts_show(const std::string& output, const std::string& from);
    void sv_asserts_here();
    void sv_waves_flag();  // (the assertions' failures over the waves on show)
    void sv_cov_pick();
    void sv_cov_load(const std::string& path);
    void sv_cov_fill(Doc& d);
    void sv_cov_cross(size_t group, size_t point);
    void sv_cov_marks(FrameDesc& fd);  // (each frame) a coverpoint's coverage after its line
    std::vector<struct SvFile> sv_sources();
    void sv_uvm_classes();
    void sv_uvm_factory();
    void sv_uvm_config_db();
    void sv_uvm_tlm();
    void sv_rand_here();
    void sv_rand_preview(u64 doc);
    void sv_rand_refill(Doc& d);
    void sv_rand_explain(const std::string& output, const std::string& from);
    void sv_regs_pick();
    void sv_regs_open(const std::string& path);
    void sv_regs_write(bool header);
    void sv_xtrace();
    void sv_why(const std::string& path = {}, i64 at = -1);  // why a signal has its value at the waves' cursor (or at a time)
    void sv_flow();                                       // the handshakes' valid/ready throughput over the waves
    void sv_pipeline();                                   // the pipeline diagram (.blit/pipeline.txt names its stages)
    void sv_explain(const std::string& property = {});    // why the failed assertion failed: the values whose flip makes it pass
    std::map<std::string, std::pair<std::string, u32>> cex_props_;  // a counterexample's dump: the failed property's place (apptest.cpp)
    bool sv_key(const SDL_KeyboardEvent& k);
    void sv_tab_fill(Doc& d, std::string text, std::vector<u32> off, std::vector<u8> style, i64 line);
    void sv_fill(Doc& d, struct SvOut& o, i64 line = -1);
    const struct SimConfigs* sv_configs(const std::string& root, std::string* why);
    Doc* sv_tab(const std::string& title, u8 kind);
    std::string sv_dump();
    bool sv_busy() const;
    // A Verilog source checked as it is opened and saved (apphdlcheck.cpp):
    // blit's own checks (latches, = and <= in the wrong blocks), the
    // design's instances against their modules' ports, and Verilator's (or
    // verible's) lint on a worker; instances made and their ports connected.
    struct HdlCheckUi;
    std::shared_ptr<HdlCheckUi> hdlcheck_;
    void hdl_source_check(const std::string& path);
    void hdl_lint_done();  // (Wake::kHdlLint)
    void hdl_insert_instance();
    void hdl_connect_ports(bool all);
    // (appfpgagen.cpp) mark_debug and an ILA from the source; testbenches
    // written, marked in the gutter and run.
    void hdl_mark_debug();
    void hdl_ila_setup();
    void hdl_testbench();
    void hdl_run_testbench(const std::string& which = {});
    void hdl_run_vhdl_testbench(const std::string& which);
    void hdl_fuzz();  // "Fuzz the design with coverage (Verilator)…" (appfuzz.cpp)
    void hdl_fuzz_run(const std::string& top, double seconds);
    void fuzz_ended(const std::string& dir, const std::string& name, int status);
    // Causal profiling with Coz (appcoz.cpp): run, read, shown as a report.
    void coz_profile();
    void coz_run(const std::string& command, const std::string& cwd);
    void coz_ended(const std::string& dir, const std::string& name, int status);
    void coz_open_pick();
    void coz_open(const std::string& path);
    // Omniprobe's memory analysis of the GPU kernels (appomniprobe.cpp).
    void omniprobe_check();
    void omniprobe_run(const std::string& command, const std::string& cwd);
    void omniprobe_ended(const std::string& dir, const std::string& name, int status);
    void omniprobe_open_pick();
    void omniprobe_open(const std::string& path);
    const std::vector<std::pair<u32, std::string>>& hdl_benches(const Doc& d);
    bool hdl_bench_at(const Doc& d, u64 line, std::string* name = nullptr);
    void fpga_clock_wizard();
    void fpga_ip_regenerate();
    void fpga_import_xpr();
    struct FpgaGenUi;
    std::shared_ptr<FpgaGenUi> fpgagen_;
    // The path map between the sources and the waves (apphdlwave.cpp): a
    // signal of the source added to a wave tab, its drivers and loads, the
    // values at the wave cursor after the source's lines.
    struct HdlWaves;
    std::shared_ptr<HdlWaves> hdlw_;
    struct WaveView* hdl_wave(Pane** pane, size_t* tab);
    const struct HdlWaveMap* hdl_wave_map(struct WaveView& v, u64 doc, std::shared_ptr<const struct HdlIndex> ix = nullptr);
    void hdl_wave_add(const std::string& module, const std::string& name);
    void wave_add_var(struct WaveView& v, u32 var);  // (appwave.cpp)
    void hdl_wave_add_here();
    bool hdl_name_here(std::string* module, std::string* name, bool instances = false);  // (instances: an instance's name too)
    void hdl_drivers(const std::string& module, const std::string& name);       // through the design (apphdlnet.cpp), else as hdl_drivers_text
    // The lines of its module that name it; with `more` (through the design): those rows too, among them.
    void hdl_drivers_text(const std::string& module, const std::string& name, const std::string& note = {}, const std::vector<HdlDriverRow>* more = nullptr);
    void hdl_net_done();  // (yosys's netlist for hdl_drivers come)
    bool hdl_net_busy() const;
    void hdl_flat_netlist(std::function<void(App&, std::shared_ptr<const Netlist>, const std::string& why, const std::string& root)> then);
    void hdl_cdc_show();  // "Show the clock domains and their crossings" (cdc.hpp)
    bool hdl_sources(HdlSources* out);
    void hdl_drivers_here();
    void hdl_drivers_path(const std::string& path);
    void hdl_wave_marks(FrameDesc& fd);
    // A module's signal at the wave cursor, its bits (the instance the row
    // chosen there is of, else the first): false with no wave tab or no such
    // signal in it. *key changes when the cursor, the row chosen or what is read does.
    bool hdl_wave_bits(const std::string& module, const std::string& signal, std::string* bits, u64* key);
    void schematic_wave_follow();  // (each frame) a state machine on show lit at the state the waves' cursor is in
    std::string hdl_wave_marks_dump();
    // A Verilog design's schematic (appschematic.cpp): yosys makes its
    // netlist from the project's file list (or the file's folder) on a
    // thread, a module of it is laid out and painted on another, and shown
    // as a picture in a tab of its own; h j k l choose a cell, Enter goes
    // into a submodule and Backspace back out, gd to a cell's source.
    void schematic_open(bool fsm = false, std::string cone = {}, std::string module = {}, std::string name = {});  // (fsm: its state machines, as state diagrams; cone: the gate view, back from that cell or net, "u_cnt/q_reg[3]"; module and name: that module shown, its signal's or instance's node chosen)
    void schematic_here();  // the module the cursor is in, the signal or instance at the cursor chosen
    void schematic_done();                         // (Wake::kSchematic)
    bool schematic_key(const SDL_KeyboardEvent& k);
    bool schematic_idle() const;                   // (tests) nothing being made
    std::string schematic_dump();                  // (tests) the tab in front's schematic
    bool schematic_click(Doc& d, float px, float py);  // a click on a node (window pixels): it chosen
    bool schematic_node_at(const std::string& name, float* x, float* y);  // (tests) where a node is in the window, in points
    void schematic_paint(u64 doc, SchView& v, bool relayout);  // (its module laid out again or not, painted on a thread)
    void schematic_choose(Doc& d, SchView& v);  // (v.choose_name's node chosen, the view zoomed to it)
    void schematic_make(u64 doc, const SchView& v, int mode);  // (yosys on a thread: 0 RTL, 1 state machines, 2 gates)
    void schematic_cone(SchView& v, bool fresh);                // (the gate view's cone of the module shown, made again from its roots when fresh)
    std::shared_ptr<ImageView> picture_view(const std::string& name);
    std::shared_ptr<ImageView> picture_compare_view(const std::string& a, const std::string& b, const std::string& name_a, const std::string& name_b);  // (ImageTabs::open_compare)  // a picture tab's view of a picture made in memory
    struct SchUi;
    std::shared_ptr<SchUi> schui_;
    std::shared_ptr<struct HdlNetUi> hdlnet_;  // gD through the design: yosys's runs (apphdlnet.cpp)
    // "Show where the bytes are" (appsize.cpp): a firmware's sizes as a tree and a treemap.
    // Firmware images (appfwimage.cpp): an ELF, HEX, S-records, UF2, an ESP image as its ranges; compared; the flash read back.
    struct FwUi;
    std::shared_ptr<FwUi> fwui_;
    bool fwimage_path(const std::string& path);
    bool fwimage_open(const std::string& path);
    void fwimage_fill(u64 id, i64 at);
    void fwimage_done();
    bool fwimage_busy() const;
    bool fwimage_key(const SDL_KeyboardEvent& k);
    void fwimage_disassemble(const std::string& elf, u16 machine, const std::string& name, u64 addr, u64 len);  // (d on a function: its instructions, by the toolchain's objdump, in a tab)
    std::string fwimage_board_image();
    void fwimage_compare_ask();
    void fwimage_readback();
    std::string fwimage_dump();
    bool debug_board_stopped();
    std::string debug_fault_title();
    void debug_read_bytes(u64 addr, u64 len, std::function<void(std::string, u64)> then);
    void debug_repl(const std::string& line, std::function<void(bool, std::string)> then);
    // Device actions without a debug session (appactions.cpp).
    struct ActionUi;
    std::shared_ptr<ActionUi> actionui_;
    void board_actions();
    void board_action(const BuildTask& config, const BoardAction& a);
    void board_table(const BuildTask& config, const std::string& kind);
    void board_table_read(const std::string& write);
    void board_table_done();
    void board_table_fill(i64 at);
    bool board_table_key(const SDL_KeyboardEvent& k);
    bool board_table_busy() const;
    std::string board_table_dump();
    // Static stack depth from GCC's call graphs and stack usage files (appstack.cpp).
    struct StackUi;
    std::shared_ptr<StackUi> stackui_;
    std::shared_ptr<const StackGraph> stack_graph() const;  // (appstack.cpp: the stack depths last worked out, if any)
    // The optimisation remarks last read ("Read the optimisation remarks…"),
    // each with its target: kept for the Inspector's "what the optimiser did".
    std::shared_ptr<const std::vector<std::pair<std::string, Remark>>> remarks_kept_;
    void stack_show();
    void stack_done();
    bool stack_busy() const;
    void stack_fill(i64 at);
    bool stack_key(const SDL_KeyboardEvent& k);
    std::string stack_dump();
    // An RTOS's kernel objects at a board's stop (apprtos.cpp, rtos.hpp): the Kernel tab.
    struct RtosUi;
    std::shared_ptr<RtosUi> rtosui_;
    void rtos_show();
    void rtos_stopped(bool stopped);  // (a board's session stopped, or ended)
    void rtos_read();
    void rtos_round();
    void rtos_where();  // (each task not running: where it is, unwound from its saved registers)
    void rtos_fill(i64 at);
    bool rtos_key(const SDL_KeyboardEvent& k);
    bool rtos_busy() const;
    std::string rtos_dump(bool cursor = false);
    // Embedded tools (appemb.cpp, embcheck.hpp): a serial port's binary
    // frames and send macros (.blit/serial.json, blit.serial.decoder); DWT's
    // cycle count to the next stop; an STM32H7's DMA buffers checked against
    // its RAMs, its data cache and its MPU regions; the clock tree; the GPIO
    // pins at each stop; the udev rules and groups on Linux; CubeMX's USER
    // CODE blocks (marked, an edit outside them warned of, a generation
    // previewed); a linker script's outline, definitions and regions.
    struct EmbUi;
    std::shared_ptr<EmbUi> embui_;
    EmbUi& emb();
    void flash_under_reset();       // "Flash the board, connecting under reset" (appflash.cpp)
    void debug_under_reset();       // "Debug the board, connecting under reset": flashed (if it is) and debugged so (appflash.cpp)
    void serial_frames_pick();      // "Decode the port's frames..."
    void serial_frames_show();      // "Show the port's frames" (a table)
    void serial_macro_pick();       // "Send a macro..."
    bool serial_macro_key(const SDL_KeyboardEvent& k);  // a macro's key, in a serial tab
    void serial_macro_send(Doc& d, const std::string& name);
    void emb_tick();                // (Lua decoders given what came; macros sent every so often)
    int emb_wait_ms();
    void cycles_start();            // "Count cycles to the next stop (DWT)"
    void cycles_stopped();          // (a board's stop: the count read)
    void cycles_zero(std::function<void(bool, std::string)> done);  // (the counter started from zero)
    void cycles_measure(int which);  // "Measure cycles over the selected lines" (0), "…from this line" (1), "…to this line" (2)
    void cycles_measure_begin();
    void cycles_measure_end();
    void cycles_measure_stop();
    void cycles_marks(FrameDesc& fd);  // (the count said after the second line)
    void dma_check();               // "Check the DMA buffers, caches and MPU (STM32H7)"
    void clock_tree_show();         // "Show the clock tree"
    void gpio_show();               // "Show the GPIO pins"
    struct PioUi;                   // the RP2040's and RP2350's PIO (apppio.cpp)
    std::shared_ptr<PioUi> pioui_;
    void pio_show();                // "Show the PIO state machines"
    void pio_stopped(bool stopped); // (a board's stop: the PIO tab read again)
    void pio_read();
    void pio_programs_find(const std::string& root);  // (on a worker; kept until pio_programs_forget)
    void pio_programs_forget();                       // (a build has ended: its .pio.h headers may be new)
    void pio_fill(i64 at);
    bool pio_key(const SDL_KeyboardEvent& k);
    std::string pio_dump();
    void pio_source_check(const std::string& path);  // a .pio opened or saved: pioasm's errors as problems
    void pio_check_done();          // (Wake::kHdlLint: pioasm has ended)
    const struct Svd* debug_svd_now();  // the board's SVD, if it has one (appdebug.cpp)
    void emb_stopped(bool stopped); // (a board's session stopped, or ended: the GPIO and clock tabs read again)
    bool emb_key(const SDL_KeyboardEvent& k);
    void perms_check();             // "Check the probe and serial port permissions"
    u32 cubemx_gutter(const Doc& d, u64 line);  // a line in a USER CODE block of a generated file: its mark
    void cubemx_edited(Doc& d, u64 start);      // (an edit: outside the blocks, warned of once)
    void cubemx_preview();          // "Preview CubeMX's generation" (into a folder of its own, then compared)
    bool ldscript_outline();        // a linker script's MEMORY regions and SECTIONS, as the outline
    bool ldscript_definition();     // its symbol, region or section at the cursor: where it is defined
    std::vector<std::string> ldscript_hover(u64 off);  // a region's origin, length and use (the newest map's): the hover's lines
    void ldscript_completions(std::vector<CompletionItem>* out);  // its own names, and ld's keywords and functions, first in the list
    std::string emb_dump(const std::string& what);
    // An STM32CubeMX project's pins and clocks (appioc.cpp).
    struct IocUi;
    std::shared_ptr<IocUi> iocui_;
    void ioc_show();
    bool ioc_open(const std::string& path);
    void ioc_find_mcu();
    void ioc_fill(i64 at);
    void ioc_paint();
    void ioc_done();
    bool ioc_busy() const;
    void ioc_save();
    void ioc_fetch();
    void ioc_generate();
    bool ioc_key(const SDL_KeyboardEvent& k);
    std::string ioc_dump(const std::string& what);
    // An ESP-IDF project's Kconfig through idf.py confserver (appkconfig.cpp).
    struct KcUi;
    std::shared_ptr<KcUi> kcui_;
    void kconfig_open();
    void kconfig_done();
    void kconfig_fill(i64 at);
    void kconfig_set(u32 item, const KcValue& v);
    bool kconfig_key(const SDL_KeyboardEvent& k);
    std::string kconfig_dump();
    struct SizeUi;
    std::shared_ptr<SizeUi> sizeui_;
    void size_open(const std::string& before = {});
    void size_read(const std::string& elf, const std::string& map, const std::string& before, const std::string& keep_in);
    void size_compare_pick();
    void size_done();
    bool size_busy() const;
    void size_fill(i64 at);
    void size_paint();
    bool size_key(const SDL_KeyboardEvent& k);
    std::string size_dump();
    std::string size_treemap_dump();
    // (The Inspector's: where the program's sizes, as last read, put a
    // symbol (by its name as the program has it, or demangled): the region,
    // section and object above it, what pulled its archive member in, and
    // how full its region is. False: not read, or not there.)
    bool size_symbol(const std::string& raw, const std::string& nice, std::string* place, std::string* why, std::string* region);
    bool toast_mouse_down(const SDL_MouseButtonEvent& b);           // a message's action
    bool grammar_missing();  // that language has none installed: its colours are missing
    // A snippet of code in a language (a hover's declaration, the
    // Inspector's), coloured as the editor colours it: each run's end in
    // bytes and its capture ("" plain). Remembered for the snippets asked
    // again; none for a language with no grammar installed.
    std::vector<std::pair<u32, std::string>> code_captures(const std::string& lang, std::string_view code);
    void open_config();
    // The text's shape from its syntax tree (appshape.cpp).
    void shape_marks(FrameDesc& fd);
    std::string shape_dump();  // (the tests: the brackets on show, by depth, how many inks they take, and the pair at the cursor)
    std::vector<GridDeco> shape_decos_;
    // Expand the selection (to the tree's node around it, then its parent)
    // and shrink it back: the nodes asked for at the first press, kept while
    // the text and the selection stay as these left them.
    void select_grow(bool grow);
    // Lines moved up (-1) or down (+1), and copied (appedit.cpp).
    void lines_move(int dir);
    void lines_copy(int dir);
    // Run configurations (.blit/run.json, appbuild.cpp): the one chosen,
    // its program taken by Debug and Profile, and the file made or opened.
    const BuildTask* run_config() const;
    void run_config_take();
    void run_config_edit();
    // "Run with arguments…": the run configuration run with arguments typed,
    // or with those it was run with before (each configuration's, newest
    // first, kept in the folder's session).
    void run_args_pick();
    void run_args_go(const std::string& config, const std::string& args);
    std::map<std::string, std::vector<std::string>> run_args_;
    void debug_take(const std::string& program, const std::string& args, const std::string& cwd, const std::vector<std::string>& env, const BuildTask::Debug& how = {}, const std::string& from = {});
    void debug_take_once(const std::string& program, const std::string& args, const std::string& cwd, const std::vector<std::string>& env);  // (a test's: for its session alone)
    // A build first, where the folder has one (the run configuration's
    // `build`, else the Build tab's Build): `go` runs once it has gone well,
    // at once where there is none; one that fails says so, and `go` never
    // runs. `what` names what waits for it (Debug, the tests, Record).
    // (config: the one whose build that is, else the Run button's.)
    void build_first(const std::string& what, std::function<void()> go, const BuildTask* config = nullptr);
    bool build_first_busy() const;  // (the tests: one is under way, or waits to run)
    void build_first_settle();      // (the tests: the build waited for, and what waited for it run)
    void build_first_take();
    void prof_take(const std::string& program, const std::string& args, const std::string& cwd, const std::vector<std::string>& env, const std::string& matlab = {}, bool chosen = true);
    void debug_forget(const std::string& was, const std::string& now);
    void folder_left(const std::string& was, const std::string& now);  // what Debug and Profile ran in the last folder forgotten (appbuild.cpp)
    std::string debug_target() const;  // (the tests: what Debug and Profile would run: program, arguments, folder, environment)
    std::string prof_target() const;
    // Brackets and quotes closed as they are typed (appedit.cpp): a key or a
    // character taken (true), and the closers put in, kept in step with what
    // is typed between them.
    bool pair_text(const char* text);
    bool pair_key(const SDL_KeyboardEvent& k);
    bool doc_comment_key(const SDL_KeyboardEvent& k);  // Enter after /**, """ or %: a documentation comment from the function's signature (appdoccomment.cpp)
    bool ctrl_x_key(const SDL_KeyboardEvent& k);  // Vim's Ctrl-X in Insert mode, then Ctrl-F: a path completed (applsp.cpp)
    void complete_path();
    bool ctrl_x_ = false;
    void doc_comment_insert();
    void pairs_follow(u64 cursor_before, u64 size_before, u64 rev_before);
    // Without Vim, by the language's indentation rules (appedit.cpp): Enter
    // at a caret, and a closer typed at the start of a line.
    void enter_indent();
    bool closer_coming(const char* text);
    void closer_out(u64 line);
    std::vector<u64> pair_closers_;
    u64 pair_doc_ = 0, pair_rev_ = ~0ull;
    // The breadcrumbs under a split's tabs: how tall (none for a tab that is
    // not a file's text), drawn, clicked.
    int crumbs_px(const Pane& p) const;
    void crumbs_layout(FrameDesc& fd, bool focused);
    bool crumbs_mouse_down(const SDL_MouseButtonEvent& b);
    std::string crumbs_dump();  // (the tests: what the split in front's say)
    // Sticky scroll: the lines that open the scopes the top of the view is
    // in, pinned over it (and clicked, gone to).
    void sticky_layout(FrameDesc& fd, const TextView& v);
    size_t sticky_rows(double y);
    bool sticky_mouse_down(const SDL_MouseButtonEvent& b);
    std::string sticky_dump();  // (the tests: which lines are pinned in the split in front)
    struct Grow {
        u64 doc = 0, revision = ~0ull;
        std::pair<u64, u64> start{}, now{};  // what was selected before the first press, and after the last
        std::vector<std::pair<u64, u64>> chain;
        size_t at = 0;  // how many of the chain are taken
    } grow_;
    // init.lua at the line that sets `key` (its value selected): the line
    // there, else the template's commented one made live, else a new one.
    void open_setting(const std::string& key);
    void apply_present_mode();
    void update_refresh();
    void zoom(float dpt);
    // A split's own text size (appzoom.cpp). pane_font(): the font a split's
    // text is drawn in; text_cw(), text_ch(): the cell of the split pane_
    // points at, for what is measured in its text (the window's chrome
    // keeps font_'s). pane_zoom(): its size set, in points more than the
    // window's (0: the window's), its view kept on the same text; false
    // (and said) if the size cannot be had.
    Font& pane_font(const Pane& p) const { return p.font ? *p.font : *font_; }
    int text_cw() const { return pane_font(*pane_).cell_w(); }
    int text_ch() const { return pane_font(*pane_).cell_h(); }
    float pane_pt(const Pane& p) const;
    bool pane_zoom(Pane& p, int zoom);
    void pane_zoom_step(int d);  // the commands: bigger (1), smaller (-1), the window's again (0)
    void rescale_pane(Pane& p, int old_cw, int old_ch);
    Font* zoom_font(float pt, std::string* err);
    bool zoom_sync(bool tight);  // the fonts kept and the renderer's pages for them; tight: only those in use
    void zoom_tick();            // (each frame: a size unused a while let go)
    std::vector<std::tuple<Pane*, int, int>> zoom_cells() const;  // the zoomed splits' cells, before the window's font changes
    void zoom_refont(const std::vector<std::tuple<Pane*, int, int>>& was);
    std::string zoom_dump() const;
    bool open_path(const char* p, bool must_exist = false);
    void open_named(std::string name);
    bool save();  // false: not written (nor on its way to another machine)
    void disk_changed_under(Doc& d);  // its file changed on disk under its own changes: a notice, and the next save asks
    void save_ask(u64 doc, bool wait = false);  // whether to save over what is on disk now, asked in the box (wait: once it is free)
    void save_ask_next();             // the next of those waiting for the box, asked when it is free
    void save_ask_read_only(u64 doc);  // its file is read-only: whether to write it anyway, asked in the box
    bool save_asks_waiting();          // (one of those still to be asked about)
    void disk_compare();              // "Compare with disk": the file in front against what is on disk (apphistory.cpp)
    void disk_compare_show(u64 doc, std::string_view disk);
    void request_quit();
    int view_h() const { return std::max(1, pane_->y1 - pane_->text_y); }  // height of the focused pane's text area
    int view_w() const { return std::max(1, pane_->x1 - pane_->text_x); }
    int visible_rows() const { return view_h() / text_ch(); }
    mutable std::string workdir_for_, workdir_found_;  // (default_workdir()'s last answer, for which folder)
    mutable u64 workdir_ns_ = 0;
    // Rows of the view and the lines they show, with what is folded in the
    // file in front (appshape.cpp): with nothing folded, the same numbers.
    const Folds* folds_on() const;
    u64 row_of_line(u64 line) const;
    u64 line_of_row(u64 row) const;
    u64 view_line_count() const;  // rows the whole text takes
    // Folding (appshape.cpp): the fold at the cursor's line closed, opened,
    // switched; all of them; and a line the cursor has gone into shown.
    void fold_close();
    void fold_open();
    void fold_toggle();
    void fold_all(bool close);
    void fold_make(u64 line0, u64 line1);  // zf
    void fold_unmake(bool all);            // zd, zE
    void fold_reveal();
    void fold_notes(FrameDesc& fd);
    // The marks along the scroll bar (appshape.cpp): problems, matches,
    // changes, breakpoints and the cursor, where they are in the file.
    void ruler_layout(const TextView& v);
    void ruler_notes(FrameDesc& fd);
    std::string ruler_dump();  // (the tests: the marks of the split in front, row:kind)
    // Find in this file's matches, while its box is open on that document (appfind.cpp).
    const std::vector<u64>* find_file_matches(u64 doc);
    // And in a terminal's stored lines: a count that changes with what is
    // lit (0: nothing), and the matches on the rows on show from `top` (a
    // row's number, as TermLines counts them), for a view `cols` wide.
    u64 find_term_key(u64 doc);
    void find_term_lit(u64 doc, u64 top, u32 rows, u32 cols, bool alt, std::vector<TermLit>* out);
    bool fold_mouse_down(const SDL_MouseButtonEvent& b);  // a click on a folded line's mark or note opens it
    std::string fold_dump();  // (the tests: what is folded in the file in front, and the rows on show)
    void measure_widest();  // finds out how wide the widest line is, if that is not known
    void take_measured();
    double max_scroll_x() const;
    u32 indent_step();
    void ec_load(Doc& d);       // its .editorconfig's properties taken (appeditorconfig.cpp)
    void ec_on_save(Doc& d);    // trim_trailing_whitespace and insert_final_newline, before it is written
    std::string ec_dump();      // (the tests: the file in front's properties and where each came from)

    // The language server's part of the editor (applsp.cpp).
    struct Assist;
    enum : u32 { kPopCompletion = 1, kPopHover = 2, kPopSignature = 4, kPopAll = 7 };
    void start_lsp();
    void stop_lsp(bool keep_server = false);  // keep_server: the next file may be one for it too
    void sync_lsp();
    void lsp_close(u32 what);
    void hover_quiet();
    void request_completion(char trigger, bool again = false);
    bool filter_completions();
    void accept_completion();
    bool completion_is_typed();
    void show_hover(u64 off, bool at_cursor);
    int lsp_wait_ms() const;
    void lsp_tick();
    void lsp_mouse(float x, float y);
    void goto_definition();
    void go_back();
    void lsp_typed(std::string_view text);
    // Completion where no server completes the file: its words and one's
    // own snippets (applsp.cpp).
    bool own_completion() const;
    bool code_file() const;
    void own_completions(u64 start, u64 cur);
    void snippet_items(const std::string& lang, std::vector<CompletionItem>* out);  // (appsnippet.cpp)
    const std::vector<CompletionItem>& comp_items() const;
    void comp_kernel(u64 anchor, std::vector<CompletionItem> items);  // a notebook's kernel's completions, shown with the rest
    // A plugin's completions (blit.complete) for the word at `anchor` in
    // buffer `doc`, shown with the rest; and its words in the hover box.
    void comp_script(u64 doc, u64 anchor, const std::string& source, std::vector<CompletionItem> items);
    struct HoverLine {
        std::string text;
        u32 ink = 0, style = 0;
        bool rule = false;
    };
    void hover_script(u64 doc, u64 off, std::vector<HoverLine> lines);
    void nb_complete_ask(u64 anchor);  // the kernel asked what it would complete at the cursor (appnotebook.cpp)
    void nb_complete_answer(Doc& d, const std::string& json);
    bool nb_kernel_up();  // the document in front is a notebook whose kernel is running, and idle
    u64 comp_items_serial() const;
    bool lsp_key(const SDL_KeyboardEvent& k);
    // Ghost text (LSP 3.18's textDocument/inlineCompletion: applsp.cpp):
    // asked for as typing pauses, drawn dim after the cursor; Tab takes it,
    // Alt+] and Alt+[ go through the others, Esc lets it go.
    void ghost_ask(bool invoked);
    bool ghost_key(const SDL_KeyboardEvent& k);
    bool ghost_accept();
    bool ghost_shown();
    void ghost_cycle(int by);
    void ghost_clear();
    void ghost_layout(FrameDesc& fd);
    std::string ghost_dump();  // (the tests: the suggestion on show, or "none")
    bool lsp_completing() const;  // a completion list is open
    void lsp_after_key(SDL_Keycode key);
    bool lsp_overload_key(const SDL_KeyboardEvent& k);  // Option+Up/Down: the signature's overloads
    bool lsp_click(float x, float y, bool cmd);
    // gx and Cmd+click: the server's document link at offset, else (gx) the
    // address or file name written there, (a click) the definition.
    void lsp_link(u64 offset, std::string word, bool click);
    void link_follow(const LspLink& l);
    void link_unlinked(u64 offset, std::string word, bool click);
    void open_url(const std::string& url);  // with the system's opener (a test run says it instead)
    void lsp_decorate(const GridSpec& g);
    void lsp_layout(int w, int h, FrameDesc& fd);
    void lsp_forgive();  // servers that failed may be tried again
    u32 lsp_popups_open() const;  // how many popups the last layout drew
    // Every tab with text a server could have is open on one (didOpen and
    // didClose follow the tabs); and a document about to go is let go of.
    void lsp_reconcile();
    void lsp_forget(const Doc& d);
    void lsp_saved_new(const Doc& d);  // (a file saved: its server tried again, if none took it before)
    // Shift+F12 (Vim's gr): the references to the name at the cursor, in a
    // list; F4 / Shift+F4 step through them while it is the last list made.
    void lsp_references();
    bool lsp_step(int by);
    // Finding one's way (applsp.cpp): implementations, type definitions and
    // declarations (one gone to, several listed as references are); the
    // header for a source file or the source for a header; the file's
    // outline; the project's symbols, asked for as they are typed.
    void lsp_places(LspPlaceKind kind);
    void lsp_show_places(std::vector<LspPlace> list, const std::string& word);
    void lsp_go_place(const std::string& path, u32 line, u32 character, bool utf16);  // a server's place (from 0; its column as it counts)
    void lsp_switch_header();
    std::string other_half(const std::string& path) const;
    void other_half_open(const std::string& path);  // (another machine's looked for on an errand there)
    void lsp_outline();
    // The file's outline in the box, `pick` (a symbol's offset; ~0: the one
    // the cursor is in) chosen to start with.
    void outline_show(std::vector<LspSymbol> list, u64 pick);
    static std::vector<LspSymbol> tree_symbols(const Doc& d, const SyntaxStructure& s);
    void lsp_find_symbols();
    void lsp_go_symbol(size_t i);  // (one of the project's symbols last found)
    // Search everywhere's symbols: the server asked for those with `typed`
    // in them, and what it last found, as a name and what it is and where.
    void lsp_everywhere_ask(const std::string& typed);
    std::vector<std::pair<std::string, std::string>> lsp_symbol_rows() const;
    bool lsp_uses_shown() const;
    std::string lsp_uses_dump();  // (the tests: the uses marked in the split in front, as line:column ranges)
    void lsp_rename();   // F2
    void lsp_rename_checked(const std::vector<LspPlace>& found, bool defined);  // (where the name is declared or defined, while the server knows the open files only)
    // Option+Shift+F: the selection's lines, or the whole file (Vim's gq: lines l0 to l1).
    void lsp_format();
    void lsp_format_lines(u64 l0, u64 l1);
    void lsp_format_on_save();  // before the file in front is written, with lsp.format_on_save on
    void lsp_actions();  // Option+Enter: the fixes and refactorings at the cursor, in a menu
    bool lsp_apply(const LspWorkspaceEdit& e, std::string* said);  // a workspace edit made, as Replace in files does
    Doc* lsp_edit_doc(const std::string& path);  // the tab a file a workspace edit changes is open in, if any
    u32 lsp_gutter(const Doc& d, u64 line);  // a mark beside a problem the server has a fix for
    u32 script_gutter(const Doc& d, u64 line);  // a plugin's sign beside the line (blit.mark's sign), 0: none
    u64 script_gutter_gen() const;              // counts up whenever a sign may have come or gone
    bool script_sign_click(const SDL_MouseButtonEvent& b);  // SignClick, for the line whose sign was clicked
    void lsp_extras(FrameDesc& fd);  // inlay hints and the server's colours, for each view
    static std::string hint_text(const InlayHint& h);  // (an inlay hint as it is drawn)
    std::string lsp_dump();  // (tests) the servers, and each tab's place on one
    std::string hover_dump(bool text = false);  // (tests) the hover's rows, and where it is down the window (text: what they say)
    std::string lsp_extras_dump(bool colours = false);  // (tests) the inlay hints and the servers' colours on show (with what each colour is)
    std::string completion_dump();  // (tests) the completion list's rows, as label and detail
    std::string signature_dump();   // (tests) the signature shown: its label, the argument being typed, which overload of how many
    std::string tags_dump();        // (tests) the stretches on show drawn faded (not needed) or struck through (deprecated)
    void lsp_go_problem(size_t i);  // (apppanel.cpp) the language servers' problem i, counted across files

    // The open files and their tab bar (apptabs.cpp).
    void tabs_create();
    Doc* add_doc(size_t at);
    Doc* find_doc(u64 id, Pane** pane = nullptr, size_t* index = nullptr);
    bool find_open(const std::string& full, Pane** pane, size_t* index) const;  // the tab showing a file, if any (the focused split's first)
    // Two views of one file (apptabs.cpp): how many splits show a document;
    // every document open, each once; the editor made to hold a split's own
    // place in the document in front there; that place, wherever it is
    // kept; a file another split shows, shown in this one too.
    int views_of(const Doc* d) const;
    std::vector<Doc*> open_docs() const;
    void place_view(Pane* p);
    Editor::Caret caret_in(const Pane& p, const Doc& d) const;
    void show_also(Pane* from, size_t index);
    bool shareable(const Doc& d) const;
    void views_edited(Doc& d, u64 start, u64 old_end, u64 new_end);
    friend struct OtherViews;
    void tab_show(size_t i);
    void tab_new();
    bool tab_close(size_t i, bool force = false, bool quit_if_last = false);  // false: the user said no (force: without asking)
    void tab_move(size_t from, size_t to);
    void tab_step(int by);
    void for_each_doc(function_ref<void()> fn);  // runs fn with each document in front in turn
    void renamed_on_disk(const std::string& from, const std::string& to);
    int tabs_px() const;
    bool tabs_key(const SDL_KeyboardEvent& k);
    bool tabs_mouse_down(const SDL_MouseButtonEvent& b);
    bool tabs_mouse_motion(const SDL_MouseMotionEvent& m);
    void tabs_mouse_up();
    bool tabs_wheel(const SDL_MouseWheelEvent& w);
    void tabs_layout(int w, int h, FrameDesc& fd, bool focused);
    std::vector<std::string> tab_labels(const Pane& p) const;
    std::string tabs_dump();  // (the tests: what the split in front's tabs say, " | " between them)

    // Finding files, text and paths (appfind.cpp).
    struct Find;
    enum : int { kFindNames, kFindText, kFindOpen, kFindSave, kFindFolder, kFindPick, kFindInput, kFindAsk, kFindCommand, kFindFile, kFindAll };
    void find_create();
    bool find_is_open() const;
    void find_stale();  // the files may have changed: the finder reads the folder again when it opens
    void find_open(int mode, const std::string& typed = {});
    void find_close(bool chosen);
    void find_query();
    void find_sync();
    bool find_current(int wait_ms);  // the rows answer what is typed (waiting a moment for the worker if they do not yet)
    void find_accept();
    void find_tab();
    void find_move(i64 by);
    bool find_key(const SDL_KeyboardEvent& k);
    bool find_typed(const char* text);
    int find_row_at(int px, int py) const;
    bool find_mouse_down(const SDL_MouseButtonEvent& b);
    bool find_mouse_motion(const SDL_MouseMotionEvent& m);
    bool find_wheel(const SDL_MouseWheelEvent& w);
    void find_layout(int w, int h, FrameDesc& fd);
    std::string find_dump();
    std::string find_edge_dump();  // (tests: the box's lower edge against the start screen's rows)
    std::string find_heading() const;  // (the tests: what the box says it lists, "References (4)")
    void find_a11y(std::string* heading, std::string* typed, std::string* chosen) const;  // (a screen reader's: the box's purpose, what is typed, the row chosen)
    // Screen readers (a11y.hpp; AT-SPI on Linux): told what has the keyboard
    // each turn of the loop, and the messages as they come (appdesktop.cpp).
    std::shared_ptr<class A11y> a11y_;
    bool a11y_tried_ = false;
    u64 a11y_id_ = 0;
    std::string a11y_key_, a11y_chosen_;
    void a11y_sync();
    std::string a11y_dump() const;  // (tests) what a reader is told has the keyboard
public:
    void a11y_say(const std::string& text, bool urgent);  // a message, read out
private:
    std::string find_scroll() const;   // (the tests: the box's first row on show, the chosen one, of how many)
    std::string find_inks_dump();  // (tests) the inks of the rows' secondary text
    std::string find_preview_dump();  // (tests) the preview: where, its file and first lines, whether coloured
    void find_settle(bool listing = false, u64 limit_ms = 10'000);
    void find_save_for(u64 doc);  // the document the name being asked for is for
    void find_copy_for(const std::string& from, bool here);  // (or the file a copy of it is for)
    // The box as a picker for a script (input: a line to type, no list).
    void find_pick(std::vector<std::string> items, const std::string& prompt, bool input, const std::string& typed);
    void find_drop_script();
    void find_resume();  // "Reopen the last finder": as it was shut, what was typed and the row it was on  // a script's picker that is open shuts
    // A question ssh asks while connecting (remote.hpp), in the box: hidden as
    // it is typed if it is secret. The box open before it comes back after.
    void find_ask(const RemoteAsk& a);
    static std::string ask_key(bool program, const std::string& host, const std::string& prompt);  // (what its answer is kept by in the keychain)
    const std::set<std::string>& asks_kept();          // (appremote.cpp: programs' questions kept in the keychain from the box)
    void ask_kept(const std::string& key, bool kept);  // (and one kept there, or taken out)
    std::set<std::string> asks_kept_;
    bool asks_kept_read_ = false;
    u64 find_ask_id() const;
    void find_drop_ask();
    void find_any_name();  // (the box just opened by find_choose(kFindOpen): a name not there is an answer too)
    void find_choose(int mode, const std::string& prompt, const std::string& typed, std::function<void(const std::string&)> chose, bool onto = false);
    void find_choose_item(const std::string& prompt, std::vector<std::string> items, std::function<void(int)> chose, const std::string& typed = {});
    void find_ask_footer(const std::string& question, bool warning = false);  // (warning: what went wrong, not a question)
    // A list of blit's own just opened: a swatch of a colour before each of
    // its rows (rgba, by item; alpha 0 for none), as a list of colours
    // shows what each is. At most 16 colours apart; the rest none.
    void find_swatches(const std::vector<std::array<float, 4>>& colours);
    void find_notes(std::vector<std::string> notes);  // (the list just opened: a muted word at the right of each row)
    void remote_asks();
    void save_named(const std::string& path, u64 doc);
    void remember_place();  // where the cursor is now is somewhere to come back to
    // Go to file for a split just made: what is chosen opens in it (appfind.cpp).
    void find_for_split(Pane* p);
    // A list of blit's own whose rows are tried out as the choice moves
    // (`moved` hears each, from 0), starting on `at`: Enter is `chose`, Esc
    // `cancelled` (appfind.cpp; the theme picker's).
    void find_on_side(std::function<bool(int, bool)> fn);
    // The list just opened: several rows may be marked with Tab (a mark at
    // the right of each), and Enter with any marked gives those, in their
    // order, to `marked` (with none, the row chosen goes as before).
    void find_on_mark(std::function<void(std::vector<int>)> marked);
    // A list of blit's own: which of its items are headings (not chosen,
    // left out once something is typed); Option and a key, for the list
    // (true: it was its); and what of the typed its rows are matched with
    // (the rest is the list's own: a kind of symbol, "fn:").
    void find_headings(std::vector<bool> heads);
    void find_on_alt(std::function<bool(SDL_Keycode)> fn);
    void find_filter_by(std::function<std::string(const std::string&)> fn);
    // Reference counts and the servers' code lenses after their lines (applsp.cpp).
    void lens_marks(FrameDesc& fd);
    void lens_saved();
    bool lens_click(const SDL_MouseButtonEvent& b);
    void lens_do(u64 doc, size_t k);  // a document's k-th lens carried out (its command run, or its references shown)
    void lens_run(size_t i);  // the notes' i-th piece, as clicked (tests: lensclick:I)
    bool client_command(const std::string& command, u32 server);  // slang.quickPick and the like, carried out here
    void lsp_run_command();
    // The Docs tab (appdocs.cpp): hover and man pages, a history of pages.
    // (docs_markdown, a free function: Markdown made easy to read as text.)
    Doc* docs_tab(bool make);
    void docs_show(Doc& d);
    void docs_replace(const std::string& title, std::string markdown);  // (an open page made again, unfocused)
    void docs_open(const std::string& title, std::string markdown, const std::string& url = {});
    bool docs_key(const SDL_KeyboardEvent& k);
    void docs_from_hover(const std::string& word);
    void matlab_help(const std::string& name);  // K on a MATLAB name: its help, the project's file's or MATLAB's (appdocs.cpp)
    bool docs_k();
    bool hover_to_docs();
    bool periph_hover(u64 off, bool ask = true);  // (ask false: only whether there is one there)
    void man_open(const std::string& spec, const std::string& sections = {});  // (sections: where spec names none, those looked in in turn, "3 2")
    void pydoc_open(const std::string& name);
    void docs_search();
    void docs_url(const std::string& url, bool known_host = false);
    bool sphinx_lookup(const std::string& name);
    // DevDocs sets (appdevdocs.cpp): downloaded on request, then offline.
    std::shared_ptr<struct DevDocs> devdocs_;
    struct DevDocs& devdocs();
    void devdocs_fetch(const std::string& what, const std::string& slug, const std::string& script);
    void devdocs_choose();
    void devdocs_done();
    bool devdocs_open(const std::string& slug, const std::string& path, const std::string& title = {});
    bool devdocs_lookup(const std::vector<std::string>& slugs, const std::string& name);
    void devdocs_entries(std::vector<std::string>* items, std::vector<std::pair<std::string, std::string>>* where);
    // Dash's and Zeal's docsets (appdocsets.cpp): read where they keep them.
    std::shared_ptr<struct Docsets> docsets_;
    struct Docsets& docsets();
    bool docset_open(size_t set, const std::string& path, const std::string& title = {});
    bool docset_lookup(const std::string& name);
    void docset_entries(std::vector<std::string>* items, std::vector<std::pair<size_t, std::string>>* where);
    void docset_search();
    // Other markups (appdocsets.cpp): reStructuredText, Org, Textile,
    // MediaWiki, AsciiDoc, through their programs into the Docs tab.
    struct MarkupUi;
    std::shared_ptr<MarkupUi> markup_ui_;
    std::string markup_engine_;  // (the tests: the program the last one was read through)
    static bool is_markup_path(const std::string& path);
    void markup_open();
    bool markup_busy() const;
    void markup_done();
    bool nb_doc(Doc& d, const std::string& expr);  // (appnotebook.cpp: K with a notebook's kernel)
    std::map<std::string, std::map<std::string, std::string>> sphinx_;  // each inventory's entries, by its base address (read when first asked)  // a Python name in its package's Sphinx inventory (objects.inv): its page in the Docs tab; false if none is known for it
    void open_link(const std::string& url, bool shift = false);  // a link followed: a documentation page in the Docs tab, else (or with Shift) the browser  // a documentation page by its address, in the Docs tab (a web page of a documentation host's, fetched and read; a file here)  // "Search the documentation": the man pages there, one chosen opened  // a Python name's documentation (pydoc's, with the project's Python), in the Docs tab
    bool docs_lookup(u64 off);  // K with nothing from a server: the word's documentation by the file's language (man pages, pydoc); false if none is looked for
    void man_done();  // (Wake::kDocs)
    bool man_busy() const;
    bool markdown_outline();
    struct ManJob;
    void docs_run(const std::shared_ptr<ManJob>& job, const std::string& script);  // (a page's script run on its machine, on a thread: man_done takes what it wrote)
    // The Plots tab (appplots.cpp): what Python processes blit starts show.
    void plots_start();
    void matlab_helpers();
    void plots_take();  // (Wake::kPlots)
    void plots_show(bool make);
    bool plots_key(const SDL_KeyboardEvent& k);
    void plots_size();
    bool plots_dump(std::string* out);
    // A live matplotlib figure (its process going on): dragged in an axes it
    // pans, the wheel zooms about the mouse, two clicks go back home; the
    // mouse over it says where it is in the data. True: the Plots tab took it.
    bool plots_mouse_down(Pane& pane, const SDL_MouseButtonEvent& b, float px, float py);
    bool plots_mouse_motion(float px, float py, bool held);
    bool plots_mouse_up();
    // (Its data tips and brushing: what its axes draw.)
    const std::vector<PlotSeries>& plots_series(size_t fig);
    size_t plots_brushed(std::vector<double>* xs, std::vector<double>* ys);
    long matlab_pid() const;  // (the MATLAB kept running's process, 0 none)
    bool plots_wheel(Pane& pane, float y, float mx, float my);
    std::string plots_axes_dump();
    struct Plots;
    std::shared_ptr<Plots> plots_;
    std::vector<std::shared_ptr<ManJob>> man_jobs_;
    // "Search the documentation": what each row of its list opens (the
    // DevDocs sets', the docsets' entries, then the man pages), once read.
    struct DocsChoice {
        std::vector<std::string> names;
        std::vector<std::pair<std::string, std::string>> sets;
        std::vector<std::pair<size_t, std::string>> docsets;
    };
    std::shared_ptr<DocsChoice> docs_choice_;
    std::string man_host_;  // (where the Docs tab's last man page came from)
    bool lsp_ask_command(const std::string& name, const std::string& args, std::function<void(const std::string& result, bool failed)> then);
    void command_answer(const std::string& name, const std::string& result, bool failed, bool utf16);  // (utf16: the columns of the places it names)
    std::string lens_dump();
    bool lens_waiting() const;
    bool lsp_asking() const;
    bool lsp_waiting() const;  // a file waits for its server (its project's environment)
    std::vector<GridNote> lens_view_notes_;
    // Spelling (appspell.cpp).
    void spell_marks(FrameDesc& fd);
    void spell_take();
    int spell_wait_ms() const;
    bool spell_fix();
    std::string spell_not_checked();  // why nothing checks spelling here ("": it is checked, or not known yet)
    std::string spell_dump();
    std::shared_ptr<struct SpellWork> spell_work_;
    std::shared_ptr<struct SpellUi> spell_;
    // Pull requests, through gh (apppr.cpp).
    std::string git_root() const;
    std::string git_folder() const;
    void pr_run(std::vector<std::string> args, std::function<void(int, const std::string&, const std::string&)> done);
    bool gh_there(std::vector<std::string>& args, std::string* cwd);  // (a repository on another machine: gh -R, run here)
    std::string git_origin() const;  // the URL of the repository's origin ("": none)
    // CI runs (appci.cpp): listed, a run's jobs, a job's log read as a build's output.
    void ci_runs();
    void ci_run(i64 run, const std::string& title);
    bool ci_key(const SDL_KeyboardEvent& k);
    void ci_log(i64 run, i64 job, const std::string& title);
    void ci_rerun(bool cancel);
    void ci_artefact(i64 run, const std::string& title, const std::string& name, u64 size, bool expired);  // (appci.cpp: Enter on one)
    void ci_artefact_read(i64 run, const std::string& title, const std::string& name, const std::string& dir);
    // The workbench (milestone 24). A database's query buffer (appsql.cpp):
    // a .sql file in the cache whose first line names the database, Cmd+Enter
    // running the statement at the cursor into its table tab (apptable.cpp).
    static std::string sql_buffer_db(const Doc& d);
    void sql_buffer_open(const std::string& db = {});
    bool sql_key(const SDL_KeyboardEvent& k);
    void table_query(const std::string& db, const std::string& sql);
    void table_show_source(const std::string& title, std::unique_ptr<TableSource> src);  // rows made here (a JSON array's), in a table tab of their own
    // JSON as a tree (appjson.cpp).
    struct JsonUi;
    std::shared_ptr<JsonUi> json_ui_;
    std::string json_clip_;  // (what yp, yy copied last: the tests')
    std::shared_ptr<JsonUi>& json_ui();
    bool json_busy() const;
    void json_tree_open();
    void json_done();
    void json_fill(Doc& d, const std::string& keep);
    std::string json_at(const Doc& d) const;
    bool json_key(const SDL_KeyboardEvent& k);
    static std::string json_host(const std::string& path);
    void json_filter(u64 doc, const std::string& expr);
    void json_table(Doc& d, json::Value v, const std::string& path);
    void json_open_from(const std::string& key, const std::string& name, std::function<bool(std::stop_token, std::string*, std::string*)> read);
    // The system log, followed (applog.cpp).
    struct LogUi;
    std::shared_ptr<LogUi> log_ui_;
    void log_open();
    void log_file_open();  // "Read the file as a log" (applog.cpp)
    void log_done();
    void log_fill(Doc& d);
    bool log_key(const SDL_KeyboardEvent& k);
    std::string log_dump();
    void log_wait(u64 n);
    // The containers tab (appcontainers.cpp).
    struct ContainersUi;
    std::shared_ptr<ContainersUi> containers_ui_;
    bool containers_busy() const;
    void containers_open();
    void containers_list(Doc& d);
    void containers_watch(Doc& d);  // (its engine's events and stats, once the first list has said which)
    void containers_done();
    void containers_fill(Doc& d);
    void containers_act(Doc& d, std::vector<std::string> args, const std::string& said);
    bool containers_key(const SDL_KeyboardEvent& k);
    void containers_inspect(Doc& d, const std::string& what, const std::string& name);
    void containers_shown();
    std::string containers_dump();
    // The Machine tab (appmachine.cpp).
    struct MachineUi;
    std::shared_ptr<MachineUi> machine_ui_;
    std::string machine_killed_;  // (the tests: the last K's pid and signal)
    void machine_choose();
    void machine_open(const std::string& host);
    bool machine_busy() const;
    void machine_done();
    void machine_fill(Doc& d);
    void machine_marks(FrameDesc& fd);  // (each frame) the Machine tab's meters and strips, painted over their cells
    void glyph_marks(FrameDesc& fd);    // (each frame) bars and sparklines of block characters in blit's own reports, painted over their cells
    void glyph_line(std::string_view text, int x0, int y, int cw, int ch);  // (one line's, from the left of its column 0)
    bool machine_key(const SDL_KeyboardEvent& k);
    void machine_shown();
    std::string machine_dump(const std::string& arg);
    void machine_wait(u64 n);
    // The hex diff (apphexdiff.cpp).
    struct HexUi;
    std::shared_ptr<HexUi> hex_ui_;
    struct HexSide {
        std::string path, name, bytes;
        bool have = false;  // (bytes given: not read from path)
    };
    struct HexWait {
        HexSide a, b;
        int waiting = 0, got = 0;
        u8 kind = 0;  // (how they are compared: hexdiff.hpp's kDiff…)
    };
    std::map<u64, HexWait> hex_waits_;  // (a binary file's diff tab, by its document: what git show is still to give it)
    void hexdiff_pick(bool bytes);
    // An ESP32's partition table and NVS (appesp.cpp).
    bool esp_parts_find(std::vector<EspPart>* parts, std::string* from, u32* flash, std::vector<std::string>* errors);
    void esp_parts_show();
    void esp_nvs_show_file(const std::string& path);
    void esp_nvs_pick();
    void esp_nvs_read();
    // GitLab through glab (appgitlab.cpp): merge requests and pipelines.
    bool gitlab_origin() const;
    void glab_run(std::vector<std::string> args, std::function<void(int, const std::string&, const std::string&)> done);
    void gitlab_mrs();
    void gitlab_mr_diff(i64 iid, const std::string& title);
    void gitlab_mr_comments(i64 iid);
    void gitlab_pipelines(i64 mr = 0);
    void gitlab_pipeline(i64 id, const std::string& title);
    bool gitlab_key(const SDL_KeyboardEvent& k);
    void gitlab_log(i64 job, const std::string& title);
    std::string gitlab_dump();
    std::map<i64, u64> gitlab_tabs_;                          // (a pipeline's tab, by its id)
    std::map<u64, std::shared_ptr<GitlabPipeline>> gitlab_pipes_;  // (by the tab's document)
    std::map<std::string, u64> gitlab_logs_;
    // LaTeX and Typst (apptex.cpp).
    std::string tex_root_of(const std::string& full, std::string* program);
    void tex_build();
    void tex_build_root(const std::string& file);
    void tex_show_pdf(const std::string& root, bool built);
    void tex_saved(const std::string& path);
    void tex_forward();
    void tex_inverse(const std::string& pdf, int page, double x, double y);
    void pdf_go_point(const std::string& full, int page, double y);
    std::map<std::string, bool> tex_building_;  // (roots being built: true, once more when it ends)
    std::set<std::string> tex_built_;           // (roots built: built again when one of their files is saved)
    // Comparing outside git (appcompare.cpp): folders, and blit as git's difftool and mergetool.
    void folder_compare_ask();
    u64 folder_compare(const std::string& a, const std::string& b);
    void folder_compare_fill(Doc& d);
    bool folder_compare_key(const SDL_KeyboardEvent& k);
    std::string folder_compare_dump();
    std::map<u64, std::shared_ptr<FolderCompare>> folder_cmps_;
    u64 compare_open(const std::string& how, const std::vector<std::string>& files);
    u64 merge_files(const std::string& local, const std::string& remote, const std::string& base, const std::string& merged);
    u64 hexdiff_files(const std::string& a, const std::string& b, std::string name_a = {}, std::string name_b = {});
    Doc& hexdiff_tab(const std::string& title);
    void hexdiff_run(Doc& d, HexSide a, HexSide b, u8 kind);
    bool hexdiff_busy() const;
    void hexdiff_done();
    bool hexdiff_key(const SDL_KeyboardEvent& k);
    bool git_binary_view(const std::vector<std::string>& args, const std::string& title, u8 kind, const std::string& rel, const std::string& root);
    bool git_binary_text(u64 doc, bool ok, std::string text);
    std::string hexdiff_dump();
    void workbench_done();  // (Wake::kWorkbench)
    void workbench_layout();  // (each frame: which live tabs are on show)
    bool workbench_busy() const;
    std::map<i64, u64> ci_tabs_;            // (each run's tab, by its id)
    std::map<std::string, u64> ci_logs_;    // (each job's log's tab, by its title)
    // Results tabs (appresults.cpp): Search in files' hits, references, a
    // call hierarchy or the problems, as a tab of the lines they are on, a
    // line of the file on each side; ] and [ go through them, Enter goes to
    // one, dd drops one; a search's replace takes those left; and edited in
    // place, the lines are written back when it is saved.
    void results_open(int kind);  // 0 Search in files' hits, 1 the references, 2 the call hierarchy, 3 the problems
    void results_show(const std::string& title, std::vector<ResultHit> hits, const ResultReplace* replace);
    void results_show_edit(const std::string& title, std::vector<ResultHit> hits, std::shared_ptr<struct LspWorkspaceEdit> edit);  // (a rename's edits: those left made by "Replace in the hits left")
    bool results_key(const SDL_KeyboardEvent& k);
    void results_replace();       // a search's replace, in the hits left
    void results_edit();          // edited in place, or read only again
    bool results_save(Doc& d);    // its changed lines written to their files
    bool find_results(std::vector<ResultHit>* out, std::string* what, ResultReplace* replace);  // (appfind.cpp) Search in files' hits on show, else the last
    bool lsp_results(int kind, std::vector<ResultHit>* out, std::string* what);  // (applsp.cpp) the references, or the hierarchy on show
    std::map<std::string, u64> results_tabs_;  // (each results tab, by its title)
    // The quickfix list (appnav.cpp): Search in files' hits once they are
    // kept (the box shut, or a hit opened), the build's problems as a build
    // with any ends, or a script's (blit.quickfix.set). ]q [q ]Q [Q and
    // :cnext :cprev :cfirst :clast :cc go through it; :copen shows it as a
    // results tab, :cclose closes that; :cdo and :cfdo run an ex command at
    // each entry or in each file; :cfilter /pat/ keeps the entries that
    // match (:cfilter! those that do not); :clist lists it.
    struct Quickfix {
        std::string title;
        std::vector<ResultHit> items;
        i64 at = -1;               // the entry last gone to (-1: none yet)
        const void* from = nullptr;  // (what it was made from, not to be made again from the same)
    };
    Quickfix qf_;
    // Each split's location list (Vim's window's own quickfix list), by the
    // split's id: :lvimgrep fills it from the file in front, and :lnext,
    // ]l, :llist, :ldo and the rest go through it as the c ones do qf_.
    std::unordered_map<u64, Quickfix> loc_;
    bool loc_in_ = false;  // (qf_ is a split's location list just now: its tab is not the quickfix's)
    bool loc_ex(const VimRequest& q);
    void qf_set(std::string title, std::vector<ResultHit> items, const void* from = nullptr);
    bool qf_go(i64 index);           // to that entry (from 0), said on the bottom line
    void qf_step(i64 by, bool ends = false);  // by entries on (or back); ends: the first (by < 0) or the last
    void qf_open();
    void qf_close();
    void qf_do(const std::string& cmd, bool per_file);
    void qf_filter(const std::string& arg, bool invert);
    void qf_say(const std::string& text, bool error = false);
    bool qf_ex(const VimRequest& q);  // :cnext and the rest (false: not one of them)
    void qf_from_search();           // (appfind.cpp)
    void qf_from_problems();
    std::string qf_dump() const;
    // History and other revisions (appnav.cpp): the commits that added or
    // took away a piece of text (git log -S; with regex, -G: changed a line
    // that matches), each with its diff; and git grep at a revision, its
    // hits opened as the file was then (read only).
    void git_pickaxe(bool regex);
    void git_grep_rev();
    // Structural search (appnav.cpp): ast-grep's pattern over the project,
    // its matches as a results tab; with replace, its rewrite applied.
    void structural_search(bool replace);
    void structural_run(const std::string& dir, const std::string& pat, const std::string& rewrite, bool apply);
    // The test and binding files of the one in front (appnav.cpp): a list
    // of those there are (foo.cpp: foo_test.cpp, test_foo.py, tests/...;
    // a Python module's C++ bindings), one opened at once, several picked.
    void other_file_open();
    std::vector<std::string> related_files(const std::string& full, std::vector<std::string>* why = nullptr);
    // pybind11 and nanobind (appnav.cpp): the names the project's C++
    // gives Python (m.def("foo", &cpp_foo), .def("bar", &Class::bar),
    // py::class_<T>(m, "Name")), read from its .cpp, .cc and .cxx files on a
    // thread. Go to the definition in a Python file offers the C++ a name is
    // bound to (gone to at once where the server finds nothing); in C++,
    // "Find the Python name of this function" lists where it is bound.
public:
    struct Bindings;  // (public: appnav.cpp's readers fill it)

private:
    std::shared_ptr<Bindings> bindings_;
    void bindings_index(bool again);
    bool bindings_definition(const LspLocation* server);  // (true: it went somewhere, or offered a choice)
    void bindings_python_name();
    std::string bindings_dump();
    bool bindings_busy() const;  // (the index being made)
    void results_fill(Doc& d, i64 near_row);  // its text made again from the hits left, the cursor on the hit nearest that row
    bool results_lines(const std::string& path, std::vector<std::string>* lines);  // a file's lines: its tab's, else as on disk
    void pr_list();
    void pr_menu(i64 n);
    void pr_checkout(i64 n);
    void pr_changes(i64 n);
    void pr_comments(i64 n, bool show);
    void pr_comment_menu(size_t i);
    void pr_review(i64 n, const std::string& kind);
    void pr_marks(FrameDesc& fd);
    void pr_tab(i64 n);
    void pr_tab_fill(i64 n, const std::string& view);
    bool pr_tab_key(const SDL_KeyboardEvent& k);
    i64 pr_here();
    void pr_tell(const std::string& what);
    void pr_pending_add();
    void pr_pending_submit();
    void pr_create();
    std::map<i64, u64> pr_tabs_;  // (each pull request's tab, by its number)
    // Issues, through gh (appissues.cpp): listed, an issue's tab, commented
    // on, closed, opened again, a new one.
    void issue_list();
    void issue_tab(i64 n);
    i64 issue_here();
    void issue_tell(const std::string& what);
    void issue_create();
    std::map<i64, u64> issue_tabs_;  // (each issue's tab, by its number)
    std::string pr_branch_state(const std::string& root, const std::string& branch);  // (the Git tab's: its pull request's checks)
    struct PrBranch {
        std::string key, state;  // (root and branch, as last asked; what gh said)
        u64 at_ns = 0;
        bool asking = false;
    } pr_branch_;
    std::string pr_dump();
    std::shared_ptr<struct PrUi> pr_;
    // Dev containers (appcontainer.cpp).
    bool container_plan(const std::string& root, ContainerPlan* plan, std::string* err);
    void container_open(bool anew);
    // Updates (appupdate.cpp).
    static std::string version();
public:
    static std::string build_line();  // "blit 1.2.3 · Linux x86_64 · GCC 16.1": --version, --info, About blit
private:
    static std::string manual_dir();  // blit's own manual (docs/*.md) beside the program, or the sources'; "" none
    void manual_open(const std::string& page);  // a page of it ("" the first, "commands" ...) in the Markdown preview (appupdate.cpp)
    void manual_help(const std::string& topic);  // :help TOPIC
    void keys_show();   // every command's keys as they are now, in a tab
    void about_show();  // what this blit is (with a button that copies it)
    void update_check(bool asked);
    // blit's own crashes (crash.reports, appblitcrash.cpp): the handler on or
    // off as the setting is; at the start, a crash since the last offered.
    void crash_start();
    void crash_offer();
    void crash_open(const std::string& path);
    void update_fetch(const std::string& version, const std::string& where, const std::string& url, const std::string& sum, const std::string& sig);
    void update_verified(const std::string& version, const std::string& where, const std::string& file);
    void update_install(const std::string& version, const std::string& where, const std::string& file);
    void update_tick();  // (the hourly timer's: a day since the last look, looked again)
    bool update_busy_ = false;
    SDL_TimerID update_timer_ = 0;
    // The settings screen (appsettings.cpp).
    void settings_open();
    void settings_lay(Doc& d);
    void settings_relay();
    void settings_tick(bool now = false);  // (the switches left alone a moment, or now: init.lua run again)
    int settings_wait_ms() const;
    u64 settings_restart_due_ns_ = 0;  // when init.lua is to be run again for the settings screen's changes (0: not)
    std::vector<std::pair<std::string, std::string>> settings_unlike_;  // (each key changed since, and the value it is to have then)
    void settings_fit(Pane& p);  // laid out again if the split's width has changed since
    bool settings_key(const SDL_KeyboardEvent& k);
    void settings_change(const std::string& key);
    void settings_write(const std::string& key, const ConfigValue* v);
    std::string settings_key_here() const;
    std::string settings_dump();
    static std::string init_with(std::string text, const std::string& key, const std::string& line);
    // The disk watched (apppanel.cpp): the tree reads again what changed.
    void watch_follow();
    void watch_files();  // every open file here watched by itself, wherever it is
    void watch_take();
    void watch_tick();
    // The files that say what the project is (its build files, run and task
    // configurations, a repository, clangd's database), looked at again
    // after blit saves a file and after the watcher hears the project's
    // folders change: the Build and Tests tabs, git and clangd follow what
    // changed, as Ctrl+R would have them (apppanel.cpp).
    void project_files_check(const std::string& saved = {});
    std::string project_sig_root_, project_sig_, project_db_;
    bool project_heard_ = false;
    int watch_wait_ms() const;
    bool panel_drop(const std::string& path, float x, float y);
    std::string tree_dump();
    std::string tree_marks_dump();  // (tests) the rows on show with their marks: git's letter, problems, a folder's dot, "~" before what .gitignore leaves out
    void panel_marks();   // what the tree marks, made again if git, the problems or the folder have changed
    void panel_reveal();  // the folders down to the file in front opened, as they are read
    bool panel_open_down(const std::string& path);  // the folders down to a file opened, as they are read: true once they are
    void panel_narrow(const std::vector<std::string>& files, bool on);  // the tree narrowed to these files (off: all again)
    bool panel_narrowed() const;
    void panel_front(const std::string& full);  // another file has come to the front: shown in the tree
    void panel_type_ahead(std::string_view text);  // letters typed in the file tree: the next row whose name starts so
    std::unique_ptr<DirWatch> watch_;
    std::unique_ptr<RemoteWatch> rwatch_;  // (the working folder when it is on another machine: remotewatch.hpp)
    std::string watch_real_;
    u64 watch_due_ns_ = 0, watch_events_ = 0;
    bool watch_files_ = false;  // (what is due is the files' look: open files read again, git's status; not only a project file's, see watch_take)
    // What the watcher heard asks of git when it is due: 0 nothing (only
    // what .gitignore leaves out changed: a build's output), 1 a status (git's
    // own folder changed), 2 a status and what is ignored listed again.
    u8 watch_git_ = 0;
    u64 behind_due_ns_ = 0;  // (behind other windows: the open files looked at every so often, see watch_tick)
    void reload_behind();
    // (Another machine has no watcher: a task, a debug session or a kernel's
    // cell that ran there and has ended stands in for one.)
    bool ran_there(const std::string& path);
    std::vector<std::string> ran_hosts_;
    u64 ran_due_ns_ = 0;
    u32 ran_looks_ = 0, ran_looks_seen_ = 0;  // (times it was looked at again; the tests' ranwait: up to which it has seen)
    // Distraction-free and presentation modes (appfocus.cpp).
    enum : u8 { kFocusNone, kFocusPlain, kFocusShow };
    void focus_toggle(u8 mode);
    std::string focus_dump();
    u8 focus_mode_ = kFocusNone;
    float focus_pt_ = 0;
    bool focus_full_ = false;
    bool focus_dock_ = false;  // the terminals' split was on show before presentation mode hid it
    u64 focus_md_source_ = 0;  // presenting a Markdown file: its source, whose tab comes back after (its preview presented)
    // Soft wrap (appwrap.cpp).
    bool wrap_wanted(const Pane& p, const Doc* d = nullptr) const;  // (d: one of its files not in front)
    u32 wrap_width(const Pane& p) const;
    void wrap_sync(Pane& p);
    double view_line(const Pane& p, const Doc& d, double rows) const;  // (a view's top: rows of the split's map as a line)
    double view_rows(const Pane& p, const Doc& d, double line) const;  // (and back)
    const Wrap* wrap_on() const;
    void wrap_toggle();
    void wrap_forget(const Doc& d);
    std::string wrap_dump();
    // The minimap (appminimap.cpp).
    bool minimap_on(const Pane& p) const;
    int minimap_px(const Pane& p) const;
    bool minimap_place(const Pane& p, int* x0, int* y0, int* x1, int* y1, double* top_line, int* lp) const;
    void minimap_tile(Doc& d, u64 index, std::vector<u8>& rgba);
    int minimap_wait_ms() const;
    void minimap_layout(FrameDesc& fd);
    bool minimap_mouse(float x, float y, bool down);
    void minimap_forget(const Doc& d);
    std::string minimap_dump();
    u32 minimap_box_ = 0, minimap_bg_ = 0, minimap_bg_key_ = ~0u;
    u32 minimap_device_ = 0;  // (the renderer's device generation those two are on)
    u64 minimap_drag_ = 0, minimap_due_ns_ = 0;
    std::vector<u8> minimap_rgba_;
    // Local history (apphistory.cpp).
    std::string history_folder(const Doc& d) const;
    bool history_wanted(const Doc& d) const;
    u64 history_written() const;  // versions written to the local history so far, this session
    void history_keep_doc(Doc& d, bool saved, std::string text);
    void history_before_save(Doc& d);
    void history_saved(Doc& d);
    void history_tick();
    void history_show();
    // The clipboard (appclip.cpp): what is copied is kept in its history
    // (a list to paste from), on Linux the PRIMARY selection follows what is
    // selected and the middle button pastes it, and at quit the clipboard is
    // handed to wl-copy or xclip so that it outlives blit.
    struct ClipEntry {
        std::string text;
        bool linewise = false;
        i64 when = 0;
    };
    std::vector<ClipEntry> clip_hist_;
    std::string primary_last_;
    std::string clip_owned_;  // (what blit last put on the clipboard: handed over at quit)
    void clip_set(const std::string& text);
    std::string clip_get();
    void clip_note(const std::string& text, bool linewise);
    void clip_history_show();
    void clip_primary_note();      // what is selected now, as the PRIMARY selection
    bool clip_primary_paste(u64 at);  // the middle button: PRIMARY pasted there
    void clip_handoff();
    void paste_prepare(const Doc& d, std::string* text, u64 at);  // (Cmd+V: prompts off, lines to the cursor's indentation)
    // Numbers (appnumber.cpp): a literal's bases in the hover, its base cycled, a calculator.
    std::vector<std::string> number_hover(u64 off) const;  // (a literal there: its value each way, for the hover)
    void number_cycle();
    void calc_open(const std::string& expr);
    // Encodings (appencoding.cpp): a file not in UTF-8 read as its encoding
    // says and written back in it; the status bar's encoding, and a change.
    void encoding_detect(Doc& d);
    bool encoding_write(Doc& d, std::string* err, unsigned flags = 0);
    void encoding_pick();
    // The hex editor (apphex.cpp).
    void hex_open(const std::string& path);
    bool hex_save(Doc& d, std::string* err);
    void hex_goto();
    void hex_struct(const std::string& spec);
    void hex_unlay();  // the struct no longer drawn over the bytes
    std::vector<std::string> lsp_imports_missing();  // (applsp.cpp: imports on the cursor's line not resolved, blit's fix offered for them)
    std::vector<std::string> lsp_headers_missing();  // (headers on the cursor's line not found, in a firmware project: a library offered for each)
    // "Add a library to the project…" for PlatformIO, Arduino and ESP-IDF (appfwlibs.cpp).
    bool fw_lib_system(BuildTask* build, BuildTask* compile_db);
    void fw_lib_add(const std::string& query = {});
    void fw_lib_search_run(const std::string& query);
    void fw_lib_found(const std::string& system, const std::string& query, const std::string& out, bool ok);
    void fw_lib_install_run(const std::string& system, const struct FwLib& lib);
    void hex_marks(FrameDesc& fd);
    std::string hex_overlay_dump();
    // Scratch tabs kept through a quit (appscratch.cpp).
    std::string scratch_dir() const;
    bool scratch_kept(const Doc& d) const;  // (an untitled tab with text: kept at quit, not asked about)
    void scratch_keep();
    void scratch_restore();
    // A file too large to highlight, highlighted all the same.
    void syntax_force();
    // Persistent undo and the undo tree's list (appundo.cpp).
    bool undo_wanted(const Doc& d) const;
    void undo_keep(const Doc& d);
    void undo_restore(Doc& d);
    void undo_tree_show();
    void undo_region();  // "Undo in the selection only": its newest edit, the later ones elsewhere kept (appundo.cpp)
    void history_try(int i);
    void history_close_tab();
    void history_put_back(int i);
    std::string history_dump();
    std::shared_ptr<struct HistoryWork> history_work_;
    std::shared_ptr<struct HistoryView> history_view_;
    // Peek (apppeek.cpp).
    void peek_open();
    void peek_show(LspLocation loc);  // (a copy: the client's own goes as the keyboard moves)
    void peek_place(Pane& p, Pane& host);
    void peek_close();
    void peek_layout();
    bool peek_key(const SDL_KeyboardEvent& k);
    std::string peek_dump();
    Pane* peek_pane() const;
    u64 peek_ = 0;
    bool peek_pending_ = false;
    // Call and type hierarchies (applsp.cpp).
    void hier_show(u8 kind);
    void hier_take();
    void hier_open(size_t i);
    bool hier_side(int index, bool right);
    void hier_go(int index);
    std::vector<std::string> hier_texts();
    std::string hier_dump();
    void find_set_rows(std::vector<std::string> items, size_t at);
    void find_preview_item(const std::string& prompt, std::vector<std::string> items, size_t at, std::function<void(int)> moved,
                           std::function<void(int)> chose, std::function<void()> cancelled);
    // A list of blit's own whose items come from elsewhere as what is typed
    // changes (the project's symbols): `typed` is told each new text, and
    // find_set_items() brings the rows for it.
    void find_live_items(const std::string& prompt, std::function<void(const std::string&)> typed, std::function<void(int)> chose);
    void find_live_rows(const std::string& prompt, std::function<void(const std::string&)> typed, std::function<void(int)> chose);
    void find_set_items(std::vector<std::string> items);
    void find_wait(const std::string& what);
    bool find_waiting(const std::string& prompt) const;
    void find_on_tab(std::function<void(const std::string&)> fn);
    void find_take_typed(std::function<void(const std::string&)> fn);  // (Enter with no row that matches: what is typed, to fn)
    void find_set_typed(const std::string& typed);
    std::string find_typed() const;
    // Search everywhere (kFindAll): files, the project's symbols, commands
    // and settings, each kind under its heading; rows made again when the
    // server's symbols come.
    void find_everywhere();
    bool find_everywhere_open() const;
    void find_everywhere_rebuild();
    // The places jumps started from, across files, for Ctrl+- (back) and
    // Ctrl+Shift+- (forward), and Vim's Ctrl-O and Ctrl-I (app.cpp).
    struct Jumps;
    void jumps_create();
    void jump_record();                       // the cursor's place, in the file in front
    bool jump_note(const Doc& d, u64 off);    // a place in a document (false: not one to come back to)
    void jump_walk(i64 by);                   // back (negative) or forward through them
    bool jump_go(size_t i);
    bool jump_key(const SDL_KeyboardEvent& k);
    // Where something that may jump started (the side panel's rows, F8):
    // noted once it has taken the cursor to another file or line.
    struct JumpFrom {
        u64 doc = 0, off = 0;
    };
    JumpFrom jump_from() const;
    void jump_if_moved(const JumpFrom& from);
    std::string jump_dump() const;
    // The places as a project's Vim state file keeps them ("jump" lines), and back.
    std::string jumps_text() const;
    void jumps_take(std::string_view text);
    std::shared_ptr<Jumps> jumps_;
    // (The overhaul's entry points; each is implemented by the part named.)
    void find_step(int by);                      // appfind.cpp: the next (1) or previous (-1) hit of the last search in files
    std::vector<std::string> recent_remote_folders() const;  // appstart.cpp: folders on other machines opened lately, the latest first
    std::vector<std::string> recent_files(size_t most) const;  // appstart.cpp: files opened lately, the latest first, that are still there
    std::string recent_local_folder() const;                    // appstart.cpp: the latest folder on this machine opened that is still there (none: empty)
    void save_as();                              // app.cpp: the file in front, under a name asked for
    void save_as_box();                          // (in blit's box, whatever files.native_dialogs says)
    void save_all();                             // app.cpp: every file with changes that has a name
    void save_docs(const std::vector<u64>& ids);  // app.cpp: those documents (each with a name), the tabs in front staying in front
    // app.cpp: after a change across files (a rename, Replace in files), the
    // open files it changed saved where they had no changes of their own;
    // the others named, in words to add to what is said (empty: none).
    std::string save_changed(const std::vector<u64>& clean, const std::vector<u64>& dirty);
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
    FilesUndo files_undo_;
    // Those files not open written (as safewrite.hpp says). all: each looked
    // at first, and none written if one cannot be, and those written put
    // back if one then fails (half a rename is worse than none); else each
    // that fails is passed over. *failed: those not written, and why.
    bool files_write(std::vector<FilesUndo::File>& files, bool all, std::vector<std::string>* failed);
    void files_undo();
    static std::string files_said(const std::vector<std::string>& names);  // "a, b and c" (the first 5, then how many more)
    void find_in_file(bool replace = false);     // appcommands.cpp: a search in the file in front (Vim's /, or a box without modes; with "Replace with", the box), from the word or selection
    // The box that finds in the file in front (kFindFile), with "Replace
    // with" under it if asked; Search in files with that field (Cmd+Shift+H);
    // the next (1) or previous (-1) match of what the box looked for last;
    // and what it is looking for, to be lit up in the file (null: nothing).
    void find_file_open(bool replace, const std::string& typed);  // appfind.cpp
    void find_replace_in_files();                // appfind.cpp
    void find_file_step(int by);                 // appfind.cpp
    const VimPattern* find_highlight() const;  // appfind.cpp
    // The box's toggles: regular expressions (Option+R), exact case
    // (Option+C), whole words (Option+W), the case of each match kept when
    // replacing (Option+P), and in Search in files vendored code left out
    // (Option+V).
    enum : int { kToggleRegex, kToggleCase, kToggleWord, kToggleKeepCase, kToggleVendor };
    void find_toggle(int which);                 // appfind.cpp
    // Search in files' scope (every file, the changed ones, the open ones,
    // a folder: the box opens with it), the next one (Option+S), and its In
    // files field of globs (Option+G).
    enum : int { kScopeAll, kScopeChanged, kScopeOpen, kScopeFolder };
    void find_scope(int scope, const std::string& folder = {});  // appfind.cpp
    void find_scope_next();                      // appfind.cpp
    void find_globs();                           // appfind.cpp
    // Vendored and generated code (appfind.cpp): why a file is that (""
    // if it is not), noted on a document as it opens, a word on why an edit
    // is refused (true: it was), and the person's leave to change it.
    std::string vendor_reason(const std::string& full, std::string_view head) const;
    void vendor_note(Doc& d);
    bool vendor_refuse(Doc& d);
    void binary_note(Doc& d);  // a file with NUL bytes in its first 8 KB: not typed in until allowed, nor given a last newline
    void vendor_allow();
    std::shared_ptr<Find> find_;
    // Files used lately in the project folder, for Go to file's ranking
    // (frecency): how many times each has come to the front, and when it
    // last did (seconds since 1970), by full path; kept in the folder's
    // session (appfind.cpp, appsession.cpp).
    struct FileUse {
        u32 count = 0;
        i64 when = 0;
        u64 seq = 0;  // (in this run: which came to the front later, within a second)
    };
    std::map<std::string, FileUse> uses_;
    u64 used_front_ = 0, use_seq_ = 0;  // the document last counted as come to the front
    void use_note();      // the file in front counted, if it has just come there
    static int use_boost(const FileUse& u, i64 now);  // how far up Go to file a use takes a file
    // Pinned files (appfind.cpp): up to four per project folder, on fixed
    // keys, kept in its session; full paths.
    std::vector<std::string> pins_;
    void pin_toggle();     // the file in front pinned, or unpinned
    void pin_go(size_t n);  // (from 0)
    void pins_edit();       // "Edit the pinned files": a tab of their paths, a line each, saved as the pins
    bool pins_apply(Doc& d);
    std::string pins_dump() const;
    // The commands run lately from the command search, the latest first
    // (their names), kept beside `recent` (appfind.cpp).
    std::vector<std::string> recent_commands_;
    bool recent_commands_read_ = false;
    void command_used(const std::string& title);
    std::string kept_file(const char* name) const;  // appstart.cpp: a file of blit's own beside `recent` ("": this run keeps none)

    // Looks and motion (appfx.cpp).
    struct Fx;
    enum : int { kFxCompletion, kFxDoc, kFxHover, kFxSignature, kFxMenu, kFxGhost, kFxFinder, kFxScript, kFxToast, kFxKinds };
    void fx_create();
    Look look() const;
    TabLooks tab_looks() const;  // (what the tabs drawn by classes of their own are drawn with: wavetabs.hpp, pdftabs.hpp)
    void fx_kick();
    void fx_float(Popup& p, int kind);
    void fx_begin_layout();
    void fx_end_layout();
    void fx_cursor(const double to[4], double out[4]);
    float fx_thumb(Pane& p, i64 sx, i64 sy);
    bool step_fx(double dt);
    void fx_settle();
    int fx_wait_ms() const;
    void fx_tick();
    void hover_update(int px, int py);
    bool panel_hover(int px, int py);
    std::shared_ptr<Fx> fx_;
    bool fx_live_ = true;     // things move; false: they are drawn where they end up (scripted runs)
    bool fx_moving_ = false;  // something is on its way: frames follow one another

    // Modal editing (appvim.cpp).
    struct VimUi;
    void vim_create();
    void vim_attach();
    // A project's Vim state (registers, macros, history, marks, the jumps),
    // as its state file has it (appvim.cpp; written and read by appsession.cpp).
    std::string vim_state_text();
    void vim_state_take(std::string_view text);
    void vim_doc_closed(const Doc& d);
    void vim_marks_in(Doc& d);  // the marks kept for its file, given to it
    void vim_language();
    std::string indent_unit();
    bool vim_selection(u64* lo, u64* hi) const;
    bool vim_key(const SDL_KeyboardEvent& k);
    bool vim_owns_key(const SDL_KeyboardEvent& k);  // a Ctrl key that is Vim's before it is the editor's (kCtrlShared)
    // Whose a chord is, pressed in the tab in front, when not the editor's:
    // "Vim's in Normal mode", "the terminal program's"; "" when it is the
    // editor's (as it always is where Cmd is the editor's key). The command
    // search shows such keys after the ones that work.
    std::string key_taken_by(const SDL_KeyboardEvent& k);
    void vim_text(const char* text);
    void vim_after(u32 result);
    void vim_mouse();
    int vim_px() const;
    void vim_layout(int w, int h, FrameDesc& fd);
    // Milestone 13's Ex side (appvim.cpp): <C-^>, :!, the lists.
    void vim_alternate(i64 n);
    void vim_shell(const VimRequest& q);
    void vim_cmdwin_open(char kind, const std::string& typed);
    bool vim_cmdwin_run();  // Enter in it: its line run (false: this is no command-line window)
    void vim_shell_done();  // (Wake::kShell)
    bool vim_shell_busy() const;
    bool vim_list(const VimRequest& q);  // :ls :reg :marks :jumps; false: not one of them
    void vim_float(std::string title, std::vector<std::string> lines);
    std::string vim_float_dump() const;  // (the tests' floatdump)
    bool vim_complete(int by);  // Tab (1) or Shift+Tab (-1) on the command line: a command's name, a file's
    std::vector<std::string> jump_lines() const;  // :jumps (app.cpp)

    // The start screen (appstart.cpp), and the files and folders opened lately.
    struct StartUi;
    void start_init();
    bool start_shown();  // (and once it is not, never again)
    int start_grid_y();  // where the start screen's first row is drawn, in pixels from the window's top (-1: none shown)
    void start_do(size_t item);
    bool start_key(const SDL_KeyboardEvent& k);
    bool start_text(const char* text);
    void start_arrow(int dx, int dy);  // the arrows on it: to the thing beside the chosen one that way
    void start_step(int by);           // Tab, Shift+Tab: the next or the one before, in the order it reads in
    int start_item_at(int px, int py) const;
    bool start_mouse_down(const SDL_MouseButtonEvent& b);
    bool start_mouse_motion(const SDL_MouseMotionEvent& m);
    void start_layout(FrameDesc& fd);
    void start_studio(FrameDesc& fd);  // (the studio frame's welcome page, over the cells)
    void start_template(const std::string& kind);  // the New project tab, with a kind chosen
    std::string start_dump();
    // The start screen's New project tab (appstart.cpp, project.cpp).
    void project_page(bool on);
    void project_anywhere();
    void project_change(int by);  // the chosen row's value, a step along (a choice, a switch)
    void project_edit(const std::string& typed = {});
    void project_set(const std::string& key, const std::string& value);
    bool project_create();  // (made on a thread: project_created takes it)
    void project_created();
    void project_wait();    // (for the tests: until what the form waits for has come)
    std::string project_dump();
    std::string project_note();   // the chosen row's note as drawn under it (for the tests)
    std::string project_lacks();  // what the chosen kind needs that the machine has not got ("" all there, or not looked at yet)
    std::string project_facts_dump();
    void project_cells(u32 cols, u32 rows);
    void project_facts();  // what the machine the project goes on has (vcpkg, ROCm, GPUs, uv, pkg-config), looked for on a thread
    void project_facts_wait();  // (for the tests)
    void project_facts_apply();
    void start_sync();  // a thread of the start screen has found something, or made the project (user event 19)
    void project_libraries(const std::string& typed = {});
    void recent_add(const std::string& path, bool dir);

    // Sessions (appsession.cpp): what was open in each project folder (the
    // tabs and splits, each file's cursor and view, the side panel, the
    // Build tab's task), kept beside `recent` and brought back when the
    // folder is opened again. Files are read and written on threads.
    struct SessionUi;
    struct Session;
    void session_create();     // init: the Recent folders' tab counts, read on a thread meanwhile
    // "Edit the folder as text" (appdired.cpp): a folder's entries a line
    // each, saving the tab doing what the edit asks (renames, moves, the
    // Trash, new files and folders), once asked.
    void dired_here();
    void dired_open(const std::string& dir);
    void dired_read(Doc& d);
    bool dired_apply(Doc& d);
    bool dired_key(const SDL_KeyboardEvent& k);
    void dired_forget(const Doc& d);  // (the tab going)
    std::atomic<int> dired_busy_{0};  // folders being read or changed
    bool project_open(const std::string& dir);  // a folder opened to work in: the last one's session kept, this one's back (true: it came back)
    void worktree_open(const std::string& dir, const std::string& from);  // another working tree, so: with no session, from's tabs at their places in it
    // The project folder's, as things are now: when the folder changes
    // (kSaveAway), on quit (kSaveQuit: the unsaved snapshots of what is left with
    // changes, none after "Don't Save"), and on the snapshots' timer (kSaveTimer).
    enum SaveWhy : u8 { kSaveAway, kSaveQuit, kSaveTimer };
    void session_save(SaveWhy why = kSaveAway);
    // Unsaved snapshots: the text of each tab with changes not saved (a new
    // file's too), written on the session's writer a while after typing,
    // brought back with the folder after blit was ended without asking.
    void snap_note();          // a frame drawn: a snapshot due in a while, if none is
    void snap_tick();          // (the main loop's: one due, taken)
    int snap_wait_ms() const;
    u64 term_guess_due_ns_ = 0;  // (a terminal's predictive echo: a frame then, for the guesses whose echo has not come)
    int term_guess_wait_ms() const;
    bool snap_settled() const;  // (tests: no snapshot due, and the session writer idle)
    void snap_restore(const Session& st);
    void snap_remote_opened(Doc& d);  // (another machine's file come: its snapshot put back, if one waits for it)
    static bool state_file_write(const std::string& path, std::string_view text);  // (beside it, then in its place)
    void state_run(std::function<void()> f);           // (on the session's writer thread, in turn)
    void state_write(std::string file, std::string text);  // (a state file written there)
    u64 undo_trimmed_ns_ = 0;  // (when the undo folder was last kept under its cap: once a minute at most)
    std::vector<u64> undo_later_;  // (a session's tabs whose undo histories are read once the window is up)
    void undo_later_take();
    u64 snap_due_ns_ = 0;
    bool quit_discard_ = false;  // quitting after "Don't Save": what is unsaved goes
    int session_tabs(const std::string& dir, bool wait = false);  // how many tabs its session brings back; -1: none
    bool session_arrived(Pane& p, Doc& d);      // a file from another machine is in its tab (true: one a session opened)
    bool session_dropped(u64 doc, const std::string& why);  // one that could not be read (why: "" not there): a session's goes quietly
    std::string session_dump();
    std::string session_text(const std::string& extra = {});  // (extra: lines before the splits')
    void session_apply(Session& st);
    void session_leave(const std::string& was, const std::string& now);  // the last folder's tabs closed (another folder with no session of its own)
    void panel_session(bool* open, std::string* tab, int* cols) const;  // (apppanel.cpp)
    void panel_session_set(bool open, const std::string& tab, int cols);
    std::string build_chosen() const;  // (appbuild.cpp) the Run button's task
    bool build_chosen_auto() const;    // (appbuild.cpp) it is blit's default, not one chosen
    void cmake_new_config(const std::string& root);  // (appcmake.cpp) a build folder with a compiler and build type chosen, configured
    std::vector<std::string> build_programs();  // (appcmake.cpp) every program the build makes that is there: the one it made, CMake's executables
    std::string build_program();  // (appbuild.cpp) the program the folder's build made, for Debug and Profile with none chosen
    void build_choose(const std::string& key);
    bool run_config_choose(const std::string& name);
    void build_show_first_problem(u64 doc);  // (a failed run's output scrolled to where its first problem is said)
    std::shared_ptr<SessionUi> session_;
    bool restoring_ = false;  // files opened by a session do not go into `recent`
    u64 session_gen_ = 0;     // counts up whenever a Recent folder's tab count may have changed

    // Files on other machines (appremote.cpp): read on a thread of their
    // own, while their tab is already there.
    struct RemoteUi;  // (remotefiles.hpp: the threads that read, write and list files there; RemoteUi, what is done with that)
    void remote_start();
    void remote_load(const Doc& d, bool reload);
    void remote_sync();
    bool remote_busy() const;  // (scripted runs: something is still on its way)
    void find_remote_ready();
    void remote_opened(Pane& p, Doc& d, bool fresh);
    void remote_reconnect();
    void remote_log();
    void remote_settings();  // the agent's times and the host table, from the settings, for the connections
    // A machine's own colour (remote.host_colors), as red, green and blue
    // from 0 to 1: its settings' (remote.hosts.NAME.color), else one made
    // from its name. false: none (this machine, or colours off).
    bool host_rgb(const std::string& host, float rgb[3]) const;
    static std::string doc_host(const Doc& d);  // the machine a tab is on: its file's, its terminal's ("": this one)
    std::string host_colors_dump() const;  // (tests) each machine of the tabs, with its colour as #RRGGBB
    // (appremote.cpp) Saves made while a machine could not be reached: kept,
    // and made once it is back (asked first if the file changed there meanwhile).
    bool remote_save_queued(u64 doc) const;
    std::string remote_queue_dump() const;  // (tests) the files whose saves wait for their machine
    // (appremotemore.cpp) More for other machines: the room left on its
    // disk (df, quota) looked at as it connects; Slurm's interactive
    // allocation, in a terminal; files carried between this machine and
    // another (dropped on the tree, or "Download…").
    void remote_room_check(const std::string& host);
    void slurm_salloc();
    bool remote_drop(const std::string& file, float x, float y);  // a file dropped on the tree: false if not onto another machine's folder
    void remote_upload(const std::string& from, const std::string& dir);
    void remote_download();
    std::string panel_folder_at(float x, float y);  // (apppanel.cpp) the tree's folder at a point of the window ("": not on the Files tab)
    std::vector<std::string> room_said_;  // (tests) what the room check said
    // (appforward.cpp) The Ports tab: every port reached, and those listening
    // on the project's machine; new ones found there offered as they come.
    void ports_open();
    void ports_fill();
    bool ports_key(const SDL_KeyboardEvent& k);
    void ports_watch();  // (the project's machine's listening ports looked at every few seconds while it is there)
    void ports_seen(const std::string& host, std::vector<u16> ports, std::vector<std::string> programs);
    void ports_printed(const std::string& host, std::vector<PrintedPort> ports);
    void forward_browse(const std::string& host, u16 port, const std::string& url);
    // (appdebug.cpp) A bundle of the debug session's state for sharing.
    void debug_bundle();
    // A copy of a file saved on another machine, or on this one from another
    // ("Save a copy on…"): read and written on a thread of its own, and said.
    // Batch jobs (appslurm.cpp): submitted, watched, and shown in the Build tab.
    struct JobsUi;
    std::shared_ptr<JobsUi> jobs_;
    void jobs_start();
    void job_submit();
    void jobs_sync();
    bool jobs_busy();
    std::vector<BuildJobRow> jobs_rows();
    std::string jobs_word();
    std::string gpu_word();  // (appgpu.cpp: the status bar's "GPU 80% 1/20 GB", with gpu.status)
    bool gpu_live();
    void gpu_tick();
    std::shared_ptr<struct GpuUi> gpustat_;
    void gpu_dump_pick();  // "Open a GPU dump…"
    void gpu_dump_open(const std::string& path, bool quiet = false);
    bool gpu_dump_key(const SDL_KeyboardEvent& k);
    std::string jobs_dump();
    void job_follow(size_t i);
    void job_cancel(size_t i);
    void copy_pick(bool here);
    void copy_file(const std::string& from, const std::string& to);
    void copy_sync();
    std::mutex copy_mu_;
    std::vector<std::pair<std::string, int>> copy_said_;  // (copy_mu_) what each copy that ended has to say, and how loudly
    std::atomic<int> copies_{0};                          // copies on their way
    // A thread of the copies' kind (a copy, a folder tab read or changed, a
    // machine's room looked at), kept until it ends: those that have are
    // let go as the next starts, and all are stopped and joined as blit
    // goes (copy_threads_end, from ~App), before what they hand their news
    // to is gone.
    void copy_thread(std::function<void(std::stop_token)> work);
    void copy_threads_end();
    // A program run on a machine (host "": this one), what it said given to
    // `done` on the main thread: a dev container's docker on another machine.
    void host_run(const std::string& host, std::vector<std::string> argv, std::string cwd, std::function<void(int, const std::string&, const std::string&)> done);
    // Work for the main thread, from any thread (run on Wake::kMain). A
    // worker that may outlive the App posts through main_.handle(), not
    // through `this`: once the App goes, that is dropped, not run.
    MainQueue main_{[] { post_wake(Wake::kMain); }};
    std::vector<std::shared_ptr<class Engine>> host_runs_;  // (main thread) host_run's, until they end
    struct CopyThread {
        std::shared_ptr<std::atomic<bool>> ended;
        std::jthread thread;
    };
    std::vector<CopyThread> copy_threads_;  // (after main_ and copy_said_, which they write to: joined before those go)
    std::string remote_log_text() const;
    // Quitting, with programs kept working on other machines: whether they
    // are kept running or ended, asked (false: quitting is called off).
    bool remote_quit_jobs();
    void remote_stop_agent();  // the agent on the front tab's machine stopped, with all it runs (asked first)
    // Saving one: the text as it is, written there on a thread of its own
    // while typing goes on; closing its tab, or quitting, waits for that in a
    // box that says so (true: it waits; Esc calls the close or quit off).
    void remote_save(Doc& d, bool over = false);  // (over: written even if it has changed there since it was read)
    void remote_compare(const Doc& d);           // read there for "Compare with disk"
    bool remote_saving(u64 doc) const;       // a save of it is under way
    bool remote_saving_all(const Doc& d) const;  // and nothing but that has changed it
    void remote_saved();
    void remote_forget(u64 doc);  // its text is about to go: a save of it takes its own copy first
    bool remote_hold_close(size_t i);
    bool remote_hold_quit(bool asked);
    void remote_hold_box(u8 what, u64 doc);
    // A folder there, for the box that opens files: true with its entries,
    // false while they are on their way (find_remote_ready() is called when they come).
    bool remote_listing(const std::string& dir, std::vector<RemoteEntry>* out);
    bool remote_listing_busy() const;
    // An errand to another machine for the main thread (a file looked for
    // there, a report read back), run on a thread of its own in the order
    // asked: `work` returns what the main thread then does (remote_sync).
    void remote_errand(RemoteErrand work);
    std::string remote_unreached() const;  // the machine of what was opened while it could not be reached ("": none)
    void remote_unreached_drop(const std::string& opened);  // something else opened: that one is not opened when it can be
    bool panel_busy() const;  // (apppanel.cpp) the file tree is reading folders, or changing another machine's files
    // Archives as folders (apparchive.cpp): a file of one opened (taken out
    // to the cache first), and all of one taken out to a folder asked for,
    // here or on another machine (written there by its agent).
    void archive_open_file(const std::string& path);
    void archive_extract_to(const std::string& path);
    void archive_errand(RemoteErrand work);
    void archive_extract_run(const std::string& file, const std::string& inner, std::string dir);  // (the folder chosen)
    u32 archive_errands_ = 0;  // (taking out under way, for the tests)

    // Profiling (appprofile.cpp): the side panel's Profile tab, a tab for
    // each profile (a flame graph and the functions), inline performance labels.
    struct ProfUi;
    void prof_start();
    void prof_record(bool built = false);  // (built: the folder's build first has been done)
    void prof_stop();
    void prof_sync();
    void prof_open(std::shared_ptr<Profile> p);
    std::string prof_kept_folder() const;
    void prof_list_kept();
    void prof_gpu_check();  // (whether the program has the GPU's code in it, asked again when it changes)
    std::string prof_program();  // what Record runs: the one chosen, else the program the folder's build made
    bool prof_gpu_known() const;     // (that, for the tests: known now)
    void prof_kind_default();         // the kind to record, as whether it has the GPU's code says
    std::string prof_kind_word() const;  // (what the next recording is of, for the tests: "time", "gputrace", ...)
    void prof_keep(const std::shared_ptr<Profile>& p);
    void prof_open_kept(const std::string& path);
    void prof_thread(struct ProfView& v, int i);
    void prof_take_profile(std::shared_ptr<struct Profile> p);
    void prof_compare(std::shared_ptr<struct Profile> before, std::shared_ptr<struct Profile> after);
    void prof_open_pick();  // "Open a profile…"
    void prof_attach_pick();  // "Attach the profiler to a running program…"
    void prof_attach(i64 pid, const std::string& name);
    void prof_stat();  // "Count the Profile tab's program's events (perf stat)"
    void prof_energy();  // "Measure the Profile tab's program's energy (RAPL)"
    void prof_insns();  // "Show the profiled function's instructions by cost" (I)
    void build_times_pick();  // "Read the build's times…" (appcpp.cpp)
    void build_times_open(const std::string& dir);
    void tracy_capture_ask();  // "Capture with Tracy…" (appcpp.cpp)
    void tracy_capture(int seconds);
    void crash_pick();  // "Open a crash…" (appcpp.cpp)
    void crash_cores(bool listed, const std::string& out);  // (Linux: coredumpctl's list, read on a worker, to choose from)
    void vcpkg_state_open(const std::string& root);  // "Show vcpkg's state" (appcpp.cpp)
    void vcpkg_chain_pick();  // "Chain-load a preset's toolchain through vcpkg…" (appcpp.cpp)
    void vcpkg_chain(const std::string& root, const std::string& preset);
    void prof_compare_pick();
    void prof_narrow(struct ProfView& v);
    void prof_mouse_up();
    void prof_set_stretch(double t0, double t1);
    void prof_view_init(struct ProfView& v);
    void prof_flip(struct ProfView& v);
    void prof_relations(struct ProfView& v);
    bool prof_pick(const std::string& section, u32 n);
    void prof_do(u32 row);
    void prof_panel_draw(struct TextBox& box, bool focused);
    void prof_panel_click(int row, int col, const SDL_MouseButtonEvent& b);
    bool prof_panel_key(const SDL_KeyboardEvent& k);
    void prof_layout(FrameDesc& fd);
    void prof_marks(FrameDesc& fd);
    bool prof_hit(int px, int py, Pane** pane, u32* row, u32* col);
    bool prof_mouse_down(const SDL_MouseButtonEvent& b);
    bool prof_mouse_motion(const SDL_MouseMotionEvent& m);
    bool prof_wheel(const SDL_MouseWheelEvent& w);
    bool prof_key(const SDL_KeyboardEvent& k);
    void prof_go_to(const Profile& p, u32 func);
    u64 prof_definition(const Doc& d, const ProfileFunc& f) const;
    void prof_set(const std::string& what, const std::string& value);
    bool prof_busy() const;
    std::string prof_dump();
    std::string prof_note(bool sum = false);  // (the profile in front's note: what its heading warns of)
    std::string prof_levels();  // (its flame graph's levels in view, of how many)
    void panel_show_profile();

    // The Markdown preview (appmarkdown.cpp, markdown.cpp, diagram.cpp): a tab
    // beside a Markdown file that shows it drawn, Mermaid diagrams and all.
    void md_open();
    void md_present();             // presentation mode on a Markdown file: its preview in its own split, in front
    bool md_slide(Doc& view, int by);  // presenting a preview: to the next (1) or the one before (-1) of its slides (--- between them, else its headings)
    // The project's shape (apparch.cpp, archmodel.hpp): what changes with
    // the file in front, files that change together with no link, the
    // folders' dependency matrix, the code against a sketch of its
    // architecture, the hotspot map, docs' code references that went stale,
    // and decision records with the code that cites them.
    struct ArchUi;
    ArchUi& arch_ui();
    std::shared_ptr<ArchUi> arch_;
    u64 arch_gen_ = 0;
    void arch_history(std::function<void(App&)> then);
    std::string arch_note(const std::string& path);
    void arch_report(const std::string& name, const std::string& text);
    void arch_coupling_show();
    void arch_dsm_show();
    void arch_reflexion_show();
    void arch_link(const std::string& link);
    void arch_hotspots_show();
    void arch_hotspots_draw(const std::string& root, const std::vector<struct ArchFile>& files, const std::map<std::string, u32>& churn);
    void arch_docs_check();
    void arch_adr_go();
    void arch_adr_cited();
    // C and C++: a file compiled on its own, its command, a header's context,
    // define sets, a macro expanded, a struct's layout, the include graph,
    // the build's problems taken apart (appclang.cpp).
    struct ClangUi;
    ClangUi& clang_ui();
    std::shared_ptr<ClangUi> clang_;
    struct CppCommand {
        std::vector<std::string> words;
        std::string dir, source, db;  // source: the file the command compiles (a header's context)
        bool header = false;
    };
    bool cpp_command(const std::string& file, CppCommand* out, std::string* why, bool as_header);
    std::vector<std::string> define_flags();  // the define set chosen (.blit/defines.json)
    void compile_this_file();
    void compile_command_show();
    void include_index_then(std::function<void(App&)> then);
    void includers_show();
    void include_tree_show();
    void header_context_pick();
    void header_context_tell(const std::string& header);
    void clangd_overrides(LspServer* s);
    void define_set_pick();
    void macro_expand_here();
    void struct_layout_show();
    bool struct_layout_ask(const Doc& d, const std::vector<std::string>& names, const std::vector<std::string>& types, const std::string& tag,
                           std::function<void(std::vector<RecordLayout>, std::string)> then, std::string* why);
    i64 build_problem_here();
    i64 problem_picked() const;  // the build's problem picked in the Problems tab while it has the keyboard (-1: none)
    u64 build_problem_doc(size_t i) const;
    void overload_table_show();
    void build_fix_apply();
    void build_output_show();
    void include_unused_remove();
    void lsp_actions_only(u8 what);  // the code actions at the cursor of one sort: 1 refactorings, 2 an #include added
    void lsp_rename_preview();       // a rename whose edits are a results tab first
    std::string clang_dump();
    // Around the build (appcxxtools.cpp): CMake's cache, variables,
    // generator expressions and targets; a compiler cache's hits; ELF files;
    // undefined references; two compilers' assembly.
    std::shared_ptr<struct CxxToolsUi> cxxtools_;
    void cmake_cache_show();
    void cmake_cache_edit(const std::string& name);
    void cmake_variable_show();
    void genex_eval_here();
    void cmake_targets_show();
    void cmake_add_to_target();
    void conan_install();
    void cache_stats_start(u64 doc, const std::string& dir, const std::string& cmd);
    void cache_stats_end(u64 doc);
    void elf_inspect(const std::string& path = {});
    void elf_compare(const std::string& a = {}, const std::string& b = {});
    void link_symbol_find();
    void compilers_compare();
    void compilers_compare_with(const std::vector<std::string>& compilers);
    void compilers_add(const std::string& cc = {}, const std::string& options = {});  // a column more: a compiler, or one again with other options
    void compilers_remove();  // the column in front (or one chosen) taken out
    std::vector<std::string> compilers_found();
    Doc* compilers_column(Doc& src, const std::string& cc, const std::vector<std::string>& extra, Pane* left);
    std::string cxxtools_dump();
    void problems_merge_toggle();  // the Problems tab: the build's and the language servers' in one list, or apart (apppanel.cpp)
    // A file's assembly beside it (appasm.cpp).
    void asm_open(bool preprocessed = false);
    void asm_options();
    void asm_mangled();
    void cmake_debug();  // "Debug the CMake configure" (appdebug.cpp)
    void cpu_topology();  // "Show the CPU topology" (appprofile.cpp)
    void prof_openmp();   // "Show the profile's OpenMP regions" (appprofile.cpp)
    void prof_topdown();  // "Show where the Profile tab's program's pipeline slots go (top-down)" (appprofile.cpp)
    void mca_analyze();  // "Analyze the throughput of the selected instructions (llvm-mca)" (appmca.cpp)
    std::string mca_said_;  // (what its last report came to)
    Doc* asm_tab_of(Doc* d);
    void analyze(bool whole);
    void asm_ask(Doc& d);
    void asm_saved(const std::string& path);
    void asm_marks(FrameDesc& fd);
    std::string asm_dump(const std::string& arg = {});
    void asm_take();
    void asm_run(Doc& d, bool found, std::vector<std::string> argv, std::string dir);
    // The ISA tab's own (appisa.cpp): a HIP file's or a program's GPU code,
    // its kernels' resources after their definitions, PC samples beside it.
    void isa_fill(Doc& d);
    void isa_resources_seen(const std::vector<struct KernelResources>& res);
    void isa_marks(FrameDesc& fd);
    bool isa_key(const SDL_KeyboardEvent& k);
    void isa_binary_pick();
    void isa_binary_open(const std::string& program, const std::string& arch);
    void isa_binary_ask(Doc& d);
    void isa_build_output(u64 term, const std::string& dir);
    std::string isa_dump();
    std::string isa_labels_dump();
    std::shared_ptr<struct IsaUi> isa_;
    const std::vector<struct KernelResources>* isa_resources_of(const std::string& file);  // (a file's kernels' resources, if known)
    // The GPU's smaller tools (appgpukit.cpp): the project's ROCm, GPU
    // architectures, GPUs and clangd's view of HIP files; the occupancy
    // calculator and the architectures' figures; the ISA compared; hipify
    // shown first and the porting lint; parameter sweeps.
    std::shared_ptr<struct GpuKitUi> gpukit_;
    std::string gpu_choice_root() const;
    std::string gpu_project_arch() const;
    std::vector<std::string> gpu_sh(const std::string& script, std::vector<std::string> args = {});
    void gpu_rocm_choose();
    void gpu_choice_set(const std::string& root, const std::string& what, const std::string& value);
    void gpu_archs_choose();
    void gpu_hip_pass_toggle();
    std::string gpu_hip_pass(std::string* arch);
    void gpu_devices_choose();
    void gpu_devices_set(const std::string& root, std::string ids);
    std::string gpu_devices_chosen() const;
    void isa_occupancy();
    void isa_occupancy_show(const std::string& line);
    void gpu_specs();
    void gpu_specs_fill();
    void isa_made(u64 doc, const std::string& text);
    void isa_diff_show(u64 from, const std::string& title, const std::string& was, const std::string& now);
    void isa_compare_before();
    void isa_compare_kernels();
    std::string isa_insn_note(const std::string& line);
    std::string isa_insn_doc(const std::string& line, std::string* mnemonic);
    void hipify_preview();
    bool gpukit_key(const SDL_KeyboardEvent& k);
    void port_lint();
    void port_lint_text(const std::string& path, const std::string& text, bool say_none = false);
    void sweep_ask(bool kernels = false);
    bool sweep_kernels_ = false;  // (the sweep being asked for traces its kernels)
    void sweep_start(const struct Sweep& sw, const std::string& pattern);
    void sweep_stop();
    bool sweep_running() const;
    void sweep_end();  // (as blit goes: stopped, and its thread joined)
    void sweep_fill();
    void sweep_done();
    std::string sweep_pareto_dump();
    void sim_on_save_toggle();  // "Rerun the simulation on each save (on or off)"
    void sim_saved(const std::string& path);
    std::string gpukit_dump(const std::string& what);
    int isa_bracket_ = 0;  // (] or [ typed in an ISA tab: s next)
    const struct Profile* prof_build_times() const;  // (a build's times open in a tab, if one is: kind "build")
    void prof_show_func(u32 func);  // the profile whose times are in the code, in its tab, with that function chosen
    const struct Profile* prof_shown() const;  // (appprofile.cpp: the profile whose times are in the code, if any)
    void gpu_run_ended(u64 term, const std::string& dir, const std::string& cmd, int status, bool stopped, i64 started_at);
    void run_crashed(const std::string& cmd, const std::string& dir, const std::string& how, i64 started_at);  // (appcpp.cpp) its core, or crash report, offered
    void gpu_dump_after(const std::string& dir, const std::string& file, bool quiet = true);
    void gpu_dump_waves();
    void job_dump_waves();
    void hipify_output(u64 term);
    void gpu_report();
    void gpu_kernel_log(u64 term, const std::string& dir, i64 started_at);
    std::shared_ptr<struct AsmWork> asm_work_;
    // The Trace tab (apptrace.cpp): "Open a trace…", its readers, its cells, its keys.
    std::shared_ptr<struct TraceUi> traceui_;
    void trace_pick();
    void trace_open(const std::string& path);
    void trace_memory();
    void triton_pick();
    bool lfs_where(std::string* root, std::string* rel);
    void lfs_fetch(bool all);
    void lfs_lock(bool lock);
    void lfs_show();
    void todos_show();
    void array_compare_ask();
    void array_compare_run(const std::string& a, const std::string& b, const std::string& tol);
    std::string array_tol_;  // (the last tolerance typed)
    void triton_open(const TritonKernel& k);
    bool trace_loading() const;
    void trace_layout(FrameDesc& fd);
    void trace_paint(const struct TraceTab& t, u32 after, int left, int top);  // (its tracks in pixels, over their cells)
    void trace_go_source(struct TraceTab& t);
    void trace_range_profile(struct TraceTab& t);
    bool trace_key(const SDL_KeyboardEvent& k);
    bool trace_hit(int px, int py, Pane** pane, u32* row, u32* col);
    bool trace_mouse_down(const SDL_MouseButtonEvent& b);
    bool trace_wheel(const SDL_MouseWheelEvent& w);
    std::string trace_dump(const std::string& what);
    std::vector<GridDeco> asm_decos_[kMaxViews];
    std::array<u64, 4> asm_seen_{};
    void md_layout(FrameDesc& fd);
    bool md_hit(int px, int py, Pane** pane, u32* row, u32* col);
    bool md_key(const SDL_KeyboardEvent& k);
    bool md_wheel(const SDL_MouseWheelEvent& w);
    bool md_mouse_down(const SDL_MouseButtonEvent& b);
    std::string md_dump(int how = 0);  // (for the tests: its rows as text; 1: with each run's colour; 2: and its style, tone and link)
    bool md_link_point(std::string_view link, float* x, float* y);
    std::string md_top_dump();
    static bool md_notebook(const Doc& d);  // (a notebook's view)
    u32 nb_view_room(const Doc& src);
    std::string md_diagram_dump();  // (for the tests: where the preview's diagrams' parts are)
    void md_set_today(i64 day);     // (for the tests: the date diagrams are drawn for)
    struct MdWorker;  // draws previews on a thread of its own, so that typing never waits for one
    void md_sync();   // (event 20: a preview has been drawn)
    void md_wait();   // (for the tests: until every preview asked for is drawn)
    void md_unmade();  // (the diagrams' pictures no preview names, let go of)

    // Pictures (appimage.cpp): the store (picturestore.hpp) that reads image
    // files and puts them on the GPU, for an image file's tab (imagetabs.hpp),
    // the Markdown preview and notebooks; made when one is first asked for.
    struct Pictures;
    Pictures& pictures();
    void svg_preview();   // an SVG's picture beside its text
    void preview_open();  // Cmd+Shift+V: that, or the Markdown preview
    const PictureInfo* picture(const std::string& path);  // (PictureStore::get, and the rest as it has them)
    const PictureInfo* picture_made(const std::string& name, const u8* rgba, int w, int h, bool opaque = false);
    size_t pictures_unmade(const std::function<bool(const std::string&)>& named);
    u32 picture_gpu(const std::string& path, double w, double h);  // (in the frame being drawn)
    void picture_sync();
    void picture_drawn();  // (after a frame drawn: no animation on show in it, its timer let go)
    void picture_recheck();
    void picture_wait();
    bool pictures_busy() const;
    u64 pictures_gen() const;  // counts up whenever a picture has been read (or could not be)
    bool image_open(const std::string& full, bool data = false);  // data: read as data, in the inspector (inspect.hpp)
    bool image_open_view(const std::string& full, std::shared_ptr<ImageView> view);
    bool picture_open_remote(const std::string& overview, InspectRemote remote);  // (a remote kernel's array: its overview, its parts fetched as they come on show)
    void image_layout(FrameDesc& fd);
    bool image_hit(int px, int py, Pane** pane);
    bool image_key(const SDL_KeyboardEvent& k);
    bool image_wheel(const SDL_MouseWheelEvent& w);
    bool image_pinch(float by);
    bool image_mouse_down(const SDL_MouseButtonEvent& b);
    bool image_mouse_motion(const SDL_MouseMotionEvent& m);
    void image_mouse_up();
    std::string image_dump();
    std::string picture_frames(int ms);  // (for the tests: frames drawn in `ms` milliseconds of the main loop)

    // PDFs (apppdf.cpp; pdftabs.hpp): in a tab of their own, pages drawn on a thread of their own.
    struct Pdfs;  // (pdftabs.hpp: what the tabs show and are asked; Pdfs lends them the app's services)
    std::vector<PdfView*> pdf_views(bool front) const;  // in their tabs' order (front: those in front of their splits)
    bool pdf_open(const std::string& full);
    void pdf_show(int page, const std::string& find);

    // The document library (applibrary.cpp, doclib.hpp): docs.pdfs's
    // folders' PDFs in a full-text index; searched, K on a register's name,
    // DOCID#page=N links.
    void library_sync(bool again = false);  // its folders as the settings and the working folder have them now (and blit's packs'); again: looked through again
    void library_search();
    bool library_k();
    bool library_link(const std::string& link);
    void library_open(const std::string& path, int page, const std::string& find);
    bool library_busy() const;
    std::string library_dump(const std::string& what);
    // CMSIS-Packs' books and SVD (apppacks.cpp, packs.hpp).
    struct PackJob;
    std::shared_ptr<PackJob> pack_job_;
    void pack_find();
    void pack_index(const std::string& chip);
    void pack_list(const std::string& chip);
    void pack_take(const PackRef& ref, const std::string& chip, const std::string& root, const std::string& config);
    void pack_done();
    bool pack_busy() const;
    void pdf_sync();
    void pdf_recheck();
    void pdf_layout(FrameDesc& fd);
    bool pdf_hit(int px, int py, Pane** pane);
    bool pdf_key(const SDL_KeyboardEvent& k);
    void pdf_page_ask();  // (`:` and "Go to page…": a page asked for)
    bool pdf_wheel(const SDL_MouseWheelEvent& w);
    bool pdf_pinch(float by);
    bool pdf_mouse_down(const SDL_MouseButtonEvent& b);
    bool pdf_mouse_motion(const SDL_MouseMotionEvent& m);
    void pdf_mouse_up();
    bool pdfs_busy() const;
    void pdf_wait();
    std::string pdf_dump();
    std::string pdf_dump_more(std::string_view what);
    std::string pdf_page_rect(int page);
    bool pdf_text(const char* text);  // a password typed, or what to find
    // Tables (apptable.cpp; tabletabs.hpp): a CSV or TSV file in a tab of its own, read and ordered on workers.
    struct Tables;  // (tabletabs.hpp: what the tabs show and are asked; Tables lends them the app's services)
    std::vector<TableView*> table_views(bool front) const;  // in their tabs' order (front: those in front of their splits)
    bool table_open(const std::string& full, Pane* in = nullptr, size_t in_at = 0, std::string* bytes = nullptr);  // (in: in that tab's place; bytes: fetched already)
    // The table tab `doc`'s cells in inks of their own: {source row, column, ink of the palette} each.
    void table_cell_inks(u64 doc, const std::vector<std::array<u64, 3>>& inks);
    // TensorBoard's logs (a folder's events files, its runs its folders):
    // their scalars by step in the table view, to plot (apptable.cpp).
    void tensorboard_pick();
    void tensorboard_open(const std::string& dir);
    bool table_open_source(const std::string& name, std::function<std::unique_ptr<TableSource>(std::stop_token, std::function<void()>, std::string*)> make, std::function<void(const std::string&)> enter = {}, u64 in_doc = 0);  // rows from elsewhere (a kernel's frame); enter: Enter on a row, given its first cell; in_doc: in that tab, in place of what it had
    bool doc_in_place(Pane* in, size_t in_at, std::shared_ptr<Doc> fresh);  // (apptabs.cpp: a tab that was to show a file's text given to another kind)
    void table_toggle();  // the table in front as its text, or the CSV or TSV file in front as a table
    void table_sync();
    void table_layout(FrameDesc& fd);
    bool table_hit(int px, int py, Pane** pane);
    bool table_key(const SDL_KeyboardEvent& k);
    bool table_wheel(const SDL_MouseWheelEvent& w);
    bool table_mouse_down(const SDL_MouseButtonEvent& b);
    bool table_mouse_motion(const SDL_MouseMotionEvent& m);
    bool tables_busy() const;
    void table_wait();
    std::string table_dump(std::string_view what = {});
    bool text_open_ = false;  // (open_path, this once: a CSV or TSV file's text, not its table)
    // Waves (appwave.cpp): a dump in a tab of its own (wavetabs.hpp: what
    // it shows and is asked); Waves lends it the app's services.
    struct Waves;
    void wave_names_again();
    std::vector<WaveView*> wave_views(bool front) const;  // in their tabs' order (front: those in front of their splits)
    void waves_keep();  // the wave views changed by hand kept now (blit closing)
    void wave_compare_pick();  // "Waves: compare with another wave tab…"
    // A dump in a tab of its own: after the one in front, or (`in`) in place
    // of tab `at` there (another machine's .csv found to be an ILA capture).
    bool wave_open(const std::string& full, Pane* in = nullptr, size_t at = 0);
    void wave_sync();
    void wave_layout(FrameDesc& fd);
    bool wave_hit(int px, int py, Pane** pane);
    bool wave_key(const SDL_KeyboardEvent& k);
    bool wave_wheel(const SDL_MouseWheelEvent& w);
    bool wave_pinch(float by);
    bool wave_mouse_down(const SDL_MouseButtonEvent& b);
    bool wave_mouse_motion(const SDL_MouseMotionEvent& m);
    void wave_mouse_up();
    void wave_copy_wavedrom();
    void wave_run(int index);  // WaveTabs::commands()[index], on the tab in front
    bool waves_busy() const;
    void wave_wait(bool rows = false);
    std::string wave_dump(std::string_view what);
    void wave_bench_step(bool zoom, int i, bool page = false);
    bool wave_sharp() const;
    bool wave_any() const;  // a wave tab open, in front or not
    bool wave_go_time(const TextPlace& time);  // its cursor to a time read from text (place_in_text)
    // A dump that changes (a rerun, or a simulation still writing it): read
    // again or read on, once its tab is on show; one shown or read again
    // for a run that ended (appsim.cpp).
    void wave_read_if_changed(struct WaveView& v);  // appwave.cpp: a dump changed on disk read again, its tab behind or not
    void wave_recheck();
    void wave_show(const std::string& full, bool front, bool again);
    void wave_changed(const std::string& full);
    // A PPK2's power trace (appppk2.cpp).
    struct Ppk2Ui;
    std::shared_ptr<Ppk2Ui> ppk2_;
    void ppk2_record();
    void ppk2_start(bool source, int mv);
    void ppk2_stop();
    void ppk2_done();
    void ppk2_energy();
    void irq_share_show();
    void syntax_diff_pick();  // (appsyntaxdiff.cpp) the file in front against a commit's version, by its syntax
    void syntax_diff_show(const std::string& full, const std::string& rev);
    void bitfields_show();  // (appbitfields.cpp) the number at the cursor split into the fields of what it is written to
    // (appworkset.cpp) A working set per branch: the files and places
    // visited while each branch was checked out; the tree and Go to file
    // narrowed to them; brought back when the branch is.
    struct WorkSetUi;
    std::shared_ptr<WorkSetUi> workset_;
    void workset_note();                     // (each frame) the file and place in front, a visit
    void workset_status();                   // (git's status read) another branch: its set brought back (offered, when the switch was not blit's)
    void workset_bring(const std::string& was);  // its files opened, the latest in front at its place
    void workset_goto();                     // Go to a file of the branch's working set…
    void workset_narrow();                   // the tree narrowed to it, or not
    void workset_forget();                   // this branch's set forgotten
    std::vector<std::string> workset_files();  // (Go to file) this branch's files, full paths, the latest first
    std::string workset_dump();              // (tests) the branch and its files and places

    void hdl_blocks_show(const std::string& module = {});  // "Show the block diagram" (hdlblocks.hpp): the module the cursor is in, else the top  // "Show which interrupts and tasks share which globals" (irqshare.hpp)  // "Show the energy per region" (energy.hpp)
    bool ppk2_busy() const;  // (its helper starting, or a dump written to: its tab reads on, once it is on show)
    // Bench instruments over SCPI (appscpi.cpp): a tab on each, its link on a thread.
    struct ScpiUi;
    std::map<u64, std::shared_ptr<ScpiUi>> scpi_;  // (by its tab)
    std::string scpi_last_;
    static void scpi_run(std::weak_ptr<ScpiUi> w, struct ScpiAddress addr);
    ScpiUi* scpi_front();
    void scpi_connect();
    void scpi_fill(ScpiUi& u);
    void scpi_done();
    bool scpi_busy() const;
    void scpi_send(ScpiUi& u, std::vector<std::string> cmds);
    void scpi_ask(ScpiUi& u);
    void scpi_log(ScpiUi& u);
    void scpi_stop_log(ScpiUi& u);
    void scpi_log_values(ScpiUi& u, const std::vector<std::pair<double, double>>& values);
    void scpi_send_lines();
    bool scpi_key(const SDL_KeyboardEvent& k);
    void secboot_check_show();  // ESP32 secure boot and flash encryption checked (appsecboot.cpp)
    void secboot_make_key();
    void misra_check();  // cppcheck's misra addon over the project, the findings by rule after (appmisra.cpp)
    void ulp_show();   // the ESP-IDF project's ULP programs, their variables and memory (appulp.cpp)
    void ulp_watch();  // their shared variables in the live watch
    bool ulp_read(struct UlpReport* r);
    bool wokwi_ready(std::string* root);  // wokwi.toml and the token there (appwokwi.cpp)
    void wokwi_run();
    void wokwi_scenario();
    void pyasync_show();  // a running Python program's asyncio tasks (apppyasync.cpp)
    void cython_annotate();  // cython -a on the file in front: its lines that call into Python (appcython.cpp)
    u64 cython_problems_ = 0;
    u64 kicad_problems_ = 0;  // (appkicad.cpp)
    u32 kicad_busy_ = 0;      // (kicad-cli running)
    u64 mutation_problems_ = 0;  // (appmutation.cpp)
    u32 mutation_busy_ = 0;
    void py_imports_show();  // the project's Python import graph, cycles and import-linter contracts (apppyimports.cpp)
    u64 py_imports_problems_ = 0;
    void regex_test();  // a regular expression tried with Python's re on the selection or the file (apppyimports.cpp)
    std::string regex_last_;
    void matlab_toolbox_package();  // the project packaged as an .mltbx by MATLAB (appmltbx.cpp)
    void matlab_depends();          // the files and toolboxes the function in front needs (appmltbx.cpp)
    void hls_clangd();              // a .clangd for an HLS project, with Vitis's include folder (apphls.cpp)
    void matlab_codegen();          // MATLAB Coder's C for the function in front (appmltbx.cpp)
    void matlab_codegen_handoff(const std::string& folder, const std::string& fn);  // that C copied into a firmware project
    void matlab_toolbox_install();  // a MATLAB product added with mpm (install.hpp's "matlab:" keys)
    void slx_pick(std::function<void(const std::string&)> then);  // the .slx in front, else the project's (appslx.cpp)
    void slx_show();  // a Simulink model's systems, read without Simulink (appslx.cpp)
    void slx_run();   // sim() in MATLAB, its logged signals plotted (appslx.cpp)
    void cxx_fuzz_pick();   // "Fuzz a target…": the build's fuzz targets, the one picked fuzzed (applibfuzz.cpp)
    void cxx_fuzz_run(const std::string& bin, const std::string& root, int seconds);
    void cxx_fuzz_debug();  // "Debug a fuzzing crash…": the target run on a crash's input in the debugger
    std::string fuzz_seconds_ = "600";
    void debug_threads_show();  // the paused program's threads grouped by stack, its locks and their holders (appdebug.cpp)
    void lint_waive();  // "Waive the Verilator warning…": in the source or in the waiver file (applintwaive.cpp)
    void secret_scan_show();  // the changes looked at for keys and tokens: gitleaks, and blit's rules (appsecrets.cpp)
    u64 secret_problems_ = 0;
    u64 vuln_problems_ = 0;  // (appvulns.cpp's rows)
    void heap_trace_show();  // ESP-IDF's heap trace dump in the tab in front (appheaptrace.cpp)
    // Filesystem images (appfsimage.cpp): built, flashed, unpacked and listed.
    std::string fs_root();
    bool fs_esp(std::string* chip, std::string* port);
    void fs_partition_then(std::function<void(const EspPart&, FsKind)> fn);
    void fs_build();
    void fs_flash();
    void fs_pick();
    void fs_read_board();
    void fs_unpack(const std::string& image, FsKind kind, u32 size);
    struct FsLast {
        FsKind kind{};
        std::string out;
        u32 size = 0, offset = 0;
        bool esp = false;
        std::string name;
    } fs_last_;
    // A BLE explorer (appble.cpp): a scan, one device's GATT in a tab.
    struct BleUi;
    std::shared_ptr<BleUi> ble_;
    bool ble_helper_ready(std::string* python);
    void ble_scan();
    void ble_connect(const std::string& addr, const std::string& name);
    void ble_fill();
    void ble_done();
    bool ble_busy() const;
    void ble_command(const std::string& line);
    bool ble_key(const SDL_KeyboardEvent& k);
    // A USB device's descriptors (appusbdesc.cpp).
    void usb_desc_pick();
    void usb_desc_show(const struct UsbDevice& dev);
    // MCUboot (appmcuboot.cpp): an image signed, one shown, the slots read.
    std::string mcuboot_key();
    void mcuboot_sign();
    void tz_check_show();  // a TrustZone project's secure and non-secure images checked against each other (apptrustzone.cpp)
    void tz_check_files(const std::string& first, const std::string& second);
    void mcuboot_pick();
    void mcuboot_show_file(const std::string& path);
    void mcuboot_slots();
    void mcuboot_slots_read(u64 a, u64 b, u64 size);
    std::string mcuboot_sign_cmd_, mcuboot_slots_;  // (the last typed)
    // A CAN bus (appcan.cpp): watched (candump, python-can) or a log read,
    // through the project's DBC, into a tab and a wave; a frame sent.
    struct CanUi;
    std::shared_ptr<CanUi> can_;
    void can_dbc_then(std::function<void()> fn);
    bool can_begin(const std::string& source);
    void can_feed(std::string_view text);
    void can_fill(bool front = false);
    void can_open_log();
    void can_watch();
    void can_start(const std::string& iface);
    void can_stop();
    void can_done();
    bool can_busy() const;
    void can_send();
    bool can_key(const SDL_KeyboardEvent& k);
    std::string wave_frames(int ms);  // (the tests: frames drawn while the main loop runs)
    bool wave_until(const std::string& path);  // (the tests: the main loop run until a writer is done, and settled)

    // Terminals (appterm.cpp): a tab running a shell, here or on another
    // machine (termtabs.hpp: what they show and are asked; Terms lends them
    // the app's services).
    struct Terms;
    Terms& terms();
    std::vector<TermView*> term_views() const;  // those in front of their splits
    // A terminal tab in dir (the working folder when none): a login shell, or
    // `command` run by sh, whose tab stays when it ends and says how (and
    // keeps `title`). Its document's id; 0 if it could not start.
    // (A command's output is read for problems, with init.lua's `matchers`,
    // and for crash dumps, decoded as `crash` says.)
    u64 term_open(const std::string& dir = {}, const std::string& command = {}, const std::string& title = {}, std::string_view hint = {}, bool console = false,
                  std::shared_ptr<const BuildMatchers> matchers = {}, const CrashOptions* crash = nullptr);
    // What a task's or a run's crash dumps are decoded with: the ELF of its
    // run configuration's board (else the newest the build made), and its
    // panic formats (appcrash.cpp).
    CrashOptions crash_options(const BuildTask* task, const std::string& cmd);
    CrashOptions crash_options_of(const BuildTask* config);  // (that run configuration's alone; none: the newest ELF, no patterns)
    i64 term_pid(u64 doc);          // its program's process here, while it runs (0: there, ended, or none)
    std::string term_tty(u64 doc);  // its terminal's device here ("/dev/ttys003"; "": there, or none)
    void term_stop(u64 doc, bool hard);  // its program ended (hard: killed), its tab and text kept, saying it was stopped
    // A serial monitor's tab (appterm.cpp): a terminal whose program is the
    // device on a port, in the terminals' split (its crash dumps decoded as
    // `crash` says); a tab's, if it is one; every one, hidden ones too; and
    // bytes to a terminal's program, as typed.
    u64 term_open_serial(const SerialPortId& id, const SerialConfig& cfg, SerialReturn ret, const CrashOptions& crash);
    u64 term_put_monitor(std::shared_ptr<TermView> v, const std::string& title, bool focus);  // (in the terminals' split)
    std::shared_ptr<SerialTab> term_serial(const Doc& d);
    std::vector<std::pair<Doc*, std::shared_ptr<SerialTab>>> term_serials();
    void term_send(const Doc& d, std::string_view bytes);
    // A board's stream's tab (appterm.cpp, linktab.hpp): an RTT channel, its
    // semihosting output; a tab's, if it is one; every one; and any monitor
    // tab's stream (a serial port's or a link's).
    u64 term_open_link(LinkSpec spec, const CrashOptions& crash, bool focus);
    std::shared_ptr<LinkTab> term_link(const Doc& d);
    std::vector<std::pair<Doc*, std::shared_ptr<LinkTab>>> term_links();
    void sysview_show();     // "Show the RTOS timeline (SystemView)" (appsysview.cpp)
    void sysview_restart();  // "Restart the SystemView recording"
    std::shared_ptr<StreamTab> term_stream(const Doc& d);
    // Serial monitors (appserial.cpp): "Open a serial port…" over the USB
    // devices' ports (listed on a worker), the board's monitor in one step,
    // and the commands on the tab in front (else one on show): speed and
    // framing, what Return sends, times, hex, a log, a file sent, DTR and
    // RTS, resets, a break. Flashing lets go of the board's port and gives
    // it back (serial_release, serial_reclaim: appflash.cpp).
    struct SerialUi;
    std::shared_ptr<SerialUi> serialui_;  // (made the first time)
    void serial_pick();
    void serial_sync();
    // The docked picker, along the bottom: the Serial button with no board's port (appserial.cpp).
    void serial_dock_show(bool on);
    bool serial_dock_on() const;
    void serial_dock_rescan();
    int serial_dock_px() const;
    void serial_dock_open();
    void serial_dock_layout(int w, int h, FrameDesc& fd);
    bool serial_dock_in(int px, int py);
    bool serial_dock_hover(int px, int py);
    bool serial_dock_mouse_down(int px, int py, int clicks);
    void serial_dock_act(int kind, int arg, int clicks);
    std::string serial_dock_dump();
    void serial_settle();  // (the tests: the listing waited for)
    void serial_board();
    SerialPortId serial_port_at(const std::string& path);  // a path typed: ssh://host/dev/... there, a bare one on the project's machine
    // A serial tab opened, its crash dumps decoded with the ELF and patterns
    // of `board` (the run configuration whose board's monitor it is), else
    // of the one whose board's port it is, else with the newest ELF.
    void serial_open(const SerialPortId& id, const SerialConfig& cfg, SerialReturn ret, const BuildTask* board);
    std::shared_ptr<SerialTab> serial_here(Doc** doc = nullptr, bool say = true);  // (say: none is said)
    void serial_speed_pick();
    void serial_return_pick();
    void serial_stamps();
    void serial_hex();
    void serial_log_pick();
    void serial_log_stop();
    void stream_plot();       // the numbers in a serial or RTT tab's lines plotted, in a wave tab beside it
    void stream_plot_stop();
    void stream_plot_save();  // as CSV
    void stream_plot_news(const Doc& d);
    void serial_send_pick();
    void serial_line(bool dtr);
    void serial_reset(bool esp);
    void serial_break();
    void serial_release(const Board& b);
    void serial_reclaim();
    std::string serial_dump();  // (the tests: the tab in front, and the picker's last rows)
    // Ports on another machine reached as ports here (appforward.cpp,
    // forward.hpp): "Reach a port on the project's machine…" and "Stop
    // reaching a port on another machine…"; what goes wrong with one said.
    struct ForwardUi;
    std::shared_ptr<ForwardUi> forwardui_;  // (made the first time)
    void forward_pick();
    void forward_open(const std::string& host, const std::string& typed);
    void forward_stop_pick();
    void forward_sync();
    void forward_rows();          // the picker's rows for what is typed
    bool forward_settled() const;  // (the tests: each -R port listening there, or failed)
    std::string forward_dump();  // (the tests: each port reached, and its connections now)
    // Claude Code's IDE integration (appide.cpp, ideserver.hpp): a
    // WebSocket server on 127.0.0.1 and its lock file, which `claude` in a
    // terminal of blit's connects to (on another machine through blit's
    // agent there, the port reached back here); its tools answered from the
    // editor (the files open, the selection, the problems, a proposed
    // change shown as a diff that a accepts and r rejects).
    struct IdeUi;
    std::shared_ptr<IdeUi> ide_;
    void ide_start();
    void ide_stop();
    void ide_take();
    void ide_tick();
    bool ide_key(const SDL_KeyboardEvent& k);
    void ide_decide(bool accept);  // the proposed change in front (or the latest) accepted or rejected
    void ide_mention();            // the selection, or the cursor's line, sent to Claude Code as an @-mention
    void ide_show();               // where it listens and who is connected, said
    void ide_term_env(const std::string& dir, std::vector<std::string>* env);  // CLAUDE_CODE_SSE_PORT and ENABLE_IDE_INTEGRATION for a shell there
    std::string problems_json(const std::string& host, const std::string& only);  // every file's problems as getDiagnostics gives them
    std::string ide_dump();  // (the tests: the port, the clients, the diffs open)
    void ide_close_doc(u64 id);         // a tab closed by its id, wherever it is
    bool pane_alive(const Pane* p) const;  // a split still there
    // What an agent may read of blit's state (blit --remote-query, blit
    // --mcp): the debugger's ("debug", "fault", "peripherals", "live":
    // appdebug.cpp) and the wave tab's at its cursor or a time (appwave.cpp).
    std::string debug_agent_json(std::string_view what);
    std::string wave_state_json(std::string_view at);
    // Two blits editing the same files (appshare.cpp, share.hpp): "Share
    // this session…" listens (only then, and only until sharing stops)
    // behind a one-time token, "Join a shared session…" connects with the
    // join string; the host's files are the guests' tabs, edits go both
    // ways through the host, each one's cursor is drawn in the others'
    // views, and one can follow another.
    struct ShareUi;
    struct ShareListen;
    std::shared_ptr<ShareUi> share_;  // (made the first time)
    struct ShareHow {
        u16 port = 0;
        bool lan = false, unix_socket = false;
        std::string ssh;  // a host: its loopback reaches the listener here (through blit's agent there)
    };
    void share_pick();
    bool share_start(const ShareHow& how);
    void share_join_pick();
    bool share_join(const std::string& join);
    void share_stop();
    void share_follow_pick();
    void share_follow(const std::string& name);  // ("": no longer)
    void share_term();     // the terminal in front shown to the guests, read only (or no longer)
    void share_copy_join();
    std::string share_join_string() const;  // (the host's; "" while not known)
    void share_sync();     // (Wake::kShare: guests come, messages, links gone)
    void share_tick();     // (each turn: what changed here sent, the files shared now)
    void share_follow_step();  // (between frames: the view taken to the one followed)
    void share_marks(FrameDesc& fd);  // the others' cursors and selections, with their names
    void share_edited(u64 doc, const TextEdit& e);
    bool share_save(Doc& d);           // a guest's copy saved: the host asked to save it
    bool share_owned(const Doc& d) const;  // a guest's copy of a host's file (its saving is the host's)
    std::string share_word() const;    // (the status bar's)
    std::string share_dump();          // (the tests: who, what files, where each is)
    std::string share_file_text(const std::string& name);  // (the tests: a shared file's text here)
    bool share_settled(const std::string& want);
    void share_hold(bool on);
    void share_state(std::string* role, std::string* join, std::string* host, std::vector<std::string>* peers, std::vector<std::string>* files) const;  // (blit.share.state)  // (the tests: messages left waiting, to make edits concurrent)
    // A board's RTT channels and semihosting output as tabs (apprtt.cpp,
    // rtt.hpp): planned for its preset, served with its debug session (the
    // plan made again as it starts) or by its tool alone ("Open the board's
    // RTT"); OpenOCD's channels found through its Tcl port, probe-rs's as
    // DAP events (rtt_sync, on the main thread); the monitor tab in front.
    struct RttUi;
    std::shared_ptr<RttUi> rttui_;
    BoardStreams rtt_streams(const BuildTask& c, const std::string& elf, const std::string& preset, bool standalone);
    void rtt_serve(const BuildTask& c, const std::string& elf, const BoardStreams& s);
    u64 rtt_tab(const BuildTask& c, const std::string& elf, const StreamPlan& p);
    void rtt_session(const BuildTask& c, const std::string& elf, bool attach, BoardDebug* plan);
    void rtt_open();
    void swo_show();
    std::string swo_dump();
    u64 swo_doc_ = 0;
    void rtt_start(const BuildTask& c, const std::string& elf, const std::string& preset, const BoardStreams& s);
    // A board on another machine (its ELF there): made ready on a worker
    // (its ELF fetched here, its streams' files there), then `then`.
    void rtt_far(const BuildTask& c, const std::string& elf, const std::string& preset, bool standalone, std::function<void()> then);
    bool rtt_session_ready(const BuildTask& c, const std::string& elf, const std::string& preset, std::function<void()> go);
    std::string rtt_readable(const std::string& elf);
    void rtt_stop();
    void rtt_probe_rs(const BuildTask& c, const std::string& elf);
    void rtt_sync();
    void rtt_show(u64 doc);
    std::optional<BuildTask> rtt_config(const std::string& name);
    std::shared_ptr<StreamTab> stream_here(Doc** doc = nullptr, bool say = true);
    std::string rtt_dump();
    // The project's Python (apppython.cpp): one for each project folder and
    // subproject, found on a worker and kept; everything that runs Python
    // takes it. py_known: a folder's, if it is known (else it is looked for,
    // and py_gen_ counts up when it comes); py_when: `then` run once it is
    // known (at once, if it is). py_wait: the same from a worker thread,
    // which waits for it: the words that run it there.
    struct PyUi;
    std::optional<PyFound> py_known(const std::string& dir);
    void py_when(const std::string& dir, std::function<void()> then);
    static std::string py_wait(const std::shared_ptr<PyUi>& py, const std::string& dir, const std::string& top, PyFound* found = nullptr);
    std::string py_top(const std::string& dir) const;
    std::shared_ptr<PyUi>& py_ui();
    void py_sync();
    void py_heard(const std::string& dir);  // (something changed on disk in it)
    void py_again(bool full);                // every folder's looked at again (full: its interpreter asked again too)
    void py_pin();                           // (blit.opt.python.interpreter changed)
    void py_choose();
    std::string py_status(const Doc& d, bool* missing = nullptr);  // (missing: what would run it is not installed, and that is what it says)
    std::string py_session_text(const std::string& folder);
    void py_session_take(const std::vector<std::pair<std::string, std::string>>& chosen);
    // debugpy for a program's folder: the project's Python's own, or blit's
    // copy fetched for that machine; false while that is being had (then
    // `then` runs). py_adapter: the command that starts debugpy's adapter.
    bool py_debug_ready(const std::string& dir, std::function<void()> then);
    std::string py_adapter(const std::string& dir, std::string* python);
    std::string py_debugpy_why(const std::string& remote);
    std::string py_dump();
    void py_settle();
    u64 py_gen_ = 1;  // counts up whenever a folder's Python has been found (or found to be another)
    std::string py_code_;  // code sent to the Python console before it could start (its Python not known yet)
    // The Python console, in the terminals' split (appterm.cpp).
    static std::string python_named(const std::string& python, const std::string& root);  // (as a message names it)
    TermView* py_console(bool keyboard);
    void py_send(std::string code);
    // The Python console's variables, and a value of its, as tables (apppyconsole.cpp).
    void py_console_vars();
    void py_console_value(const std::string& var);
    void py_console_ask(const std::string& code, const std::string& here, std::function<void(App&, std::string)> done);
    void py_send_lines();
    // Jupyter notebooks (appnotebook.cpp).
    bool nb_load(Doc& d);
    void mlx_load(Doc& d);
    // The MATLAB kept running, for runs and at its prompt for blit's own
    // MATLAB features (appmatlab.cpp, matlabui.hpp): the command window, the
    // workspace, the path, figures, a script's %% sections (appmatlabui.cpp).
    struct MatlabUi;
    MatlabUi& matlab_ui();
    void matlab_tick();
    bool build_has_matlab() const;
    int matlab_wait_ms() const;
    void matlab_stop();
    void matlab_start_far(const std::string& host, const std::string& root);  // (the project's MATLAB on another machine, over SSH)
    std::string matlab_far_figure(const std::string& there);
    std::string matlab_there(const std::string& path) const;  // a path as blit's MATLAB names it (another machine's: without ssh://host)
    std::string matlab_here(const std::string& path) const;   // and back, as blit names it
    void matlab_take();
    void matlab_fail(const std::string& why);
    void matlab_pump();
    std::string matlab_warm(const std::string& cmd, const std::string& dir) const;
    std::string matlab_dump() const;
    void matlab_settle(u64 limit_ms);
    void matlab_answered(u64 limit_ms);
    // Code run at its prompt (where the prompt is: the base workspace, or the
    // debugger's frame); what it says back given to `each` as it comes. Its id.
    std::string matlab_eval(const std::string& code, std::function<void(const MatlabSaid&)> each);
    // One of blit_session's questions ("vars", "value", "path", ...): its JSON answer, or why not.
    void matlab_question(const std::string& what, const std::vector<std::string>& args, std::function<void(const std::string& json, const std::string& why)> done);
    void matlab_raw(const std::string& line, std::function<void(const MatlabSaid&)> each);  // a debugger's command, as it is
    void matlab_interrupt();
    void matlab_stopped();  // (it has stopped in its debugger: where, said)
    // The command window.
    void matlab_console();
    void matlab_console_fill(bool to_input);
    void matlab_console_line();
    void matlab_console_state();
    void matlab_console_said(const std::string& text, u8 style, const std::string& link = {});
    void matlab_command(const std::string& line, bool shown = true, std::function<void(int status)> ended = {});
    void mex_debug();  // "Debug the MEX file in MATLAB" (appmex.cpp)
    void matlab_console_enter(const std::string& typed);
    void matlab_main_pane();
    static void matlab_read_history(MatlabUi& u);
    bool matlab_console_doc(const Doc& d) const;
    bool matlab_console_key(const SDL_KeyboardEvent& k);
    bool matlab_console_text(const char* text);
    void matlab_send_lines();
    std::string matlab_console_dump() const;
    // The workspace, a value, the path, functions that shadow MATLAB's.
    void matlab_workspace();
    void matlab_workspace_shown(const std::string& json);
    void matlab_value(const std::string& name, const std::string& slice = {});
    void matlab_path();
    void matlab_path_add();
    void matlab_path_save();
    void matlab_shadows();
    // Its debugger's stops, the release, figures, live scripts, viewers.
    void matlab_stop_on(int what);  // 0 errors, 1 warnings, 2 NaN or Inf: on or off
    void matlab_release_pick();
    void matlab_restart();
    void matlab_figure_asked(long pid);
    bool plots_current(std::string* name, long* pid, std::string* path, std::string* title);  // (appplots.cpp) the figure the Plots tab shows
    void matlab_export_figure();
    void matlab_publish(const std::string& format);
    void matlab_import_mlx();
    void matlab_mlx_live();  // the .mlx in front as a plain-text live script (appmatlabui.cpp)
    void matlab_viewer(int what);  // 0 an LTI system's responses, 1 a filter's or a signal's
    void matlab_test_diff_show(const std::string& name, const std::string& message);
    bool nb_save(Doc& d, std::string* err, unsigned flags = 0);
    std::string nb_json(Doc& d);
    bool nb_new(Doc& d);
    std::shared_ptr<struct LspWorkspaceEdit> py_renamed_imports(const std::string& root, const std::string& dir, const std::vector<struct DirOp>& ops);  // (appdired.cpp: a module renamed, its imports elsewhere)
    void py_offer_imports(std::shared_ptr<struct LspWorkspaceEdit> edit);
    void nb_script_kernel();  // a Python script's # %% cells in a kernel of its own, the notebook's view beside it
    static bool nb_script(const Doc& d);  // (its # %% cells run so: saved as its text)
    bool nb_run_cell();
    bool nb_matlab_here(const Doc& d);  // a MATLAB script with %% sections (run in MATLAB, as a notebook's cells)
    bool nb_matlab_begin(Doc& d);
    void nb_matlab_said(u64 doc, u64 key, const MatlabSaid& e);
    // The cells of a script with "# %%" (a notebook's, or any): run and
    // stay, run those above or from here down, insert, delete, move, split,
    // merge, make code or Markdown, go to the next or the one before, and
    // clear a notebook's outputs (appnotebook.cpp; nb_cell_dump for the tests).
    enum class CellOp : u8 { kRunStay, kRunInsert, kRunAbove, kRunBelow, kInsertAbove, kInsertBelow, kDelete, kMoveUp, kMoveDown, kSplit, kMerge, kCode, kMarkdown, kNext, kPrevious, kClear, kClearAll, kBrowser };
    bool nb_cell(CellOp op);
    std::string nb_cell_dump();
    void nb_trace_go(u64 source, const std::string& link);  // a traceback's place in a notebook's output: "trace:path:N", "cell:COUNT:N"
    void nb_value_at_cursor(bool picture = false);
    void value_table(const std::string& expr, bool plot = false);  // a paused Python program's value as a table (appdebug.cpp); plot: its first column plotted
    void value_plot();                                              // "Plot the array at the cursor" (paused Python)
    void value_at_cursor();                     // "Show the value at the cursor": the paused program's, else the notebook's
    void review_calls_pick();                       // "Git: Review the changes in call order…" (appcallorder.cpp)
    void review_calls_show(const std::string& rev);
    void review_calls_mark();                       // "Git: Mark a function of the review as reviewed (on or off)…"
    void debug_value_view(bool graph);  // "Show the value at the cursor in its own view" (blit.debug.view), or as a graph of its links
    void array_picture();  // "Show the array at the cursor as a picture": the debugger's (debugpy, paused) or the notebook's  // picture: the array as a picture, in the inspector
    std::string expr_at_cursor();  // the expression chosen, else the dotted name under the cursor
    // Benchmark results (appbenchres.cpp): kept with the power state, two compared.
    std::string bench_power();
    void bench_keep();
    void bench_keep_text(const std::string& from, const std::string& text, bool lines = false);
    void bench_task_ended(u64 term, const std::string& dir, const std::string& cmd, const std::string& name, i64 started);
    void bench_compare_pick();
    void bench_compare_files(const std::string& base, const std::string& now);
    u32 bench_compares_ = 0;
    // The Report view (appreport.cpp): an FPGA tool's report's sections and tables.
    const struct Report* report_here();
    void report_table(const struct ReportTable& t);
    void report_tables();
    bool report_outline();
    bool report_key(const SDL_KeyboardEvent& k);
    bool report_cell_source(u64 doc, const std::string& cell);
    std::map<u64, std::pair<u64, std::shared_ptr<struct Report>>> reports_;  // (each report's, read at its revision)
    u32 report_tables_ = 0;
    void nb_value_shown(Doc& d, const std::string& json_line);
    void nb_variables();  // "Show the notebook's variables": its kernel's, in a table that follows its runs
    void nb_variables_shown(Doc& d, const std::string& csv);
    bool nb_key(const SDL_KeyboardEvent& k);
    void nb_marks(FrameDesc& fd);
    std::string nb_dump();
    std::string nb_cells_dump();
    bool nb_model(const Doc& d, u64* gen, std::shared_ptr<const std::vector<NotebookCell>>* cells = nullptr, std::string* lang = nullptr,
                  std::shared_ptr<const std::map<std::string, std::string>>* widgets = nullptr) const;
    bool nb_set_outputs(Doc& d, size_t cell, std::string_view outputs, i64 count);
    // Its kernel (kernel.hpp): cells run in it, their outputs put in the model.
    Doc* nb_of(Doc& d);
    void nb_queue(Doc& d, const std::vector<size_t>& cells);
    bool nb_start(Doc& d);
    void nb_next(Doc& d);
    void nb_run_all();
    // Stale cells: a cell that read a name another cell has written since it
    // ran (the kernel says each statement's names); "Run the stale cells"
    // runs them and those that read what they write; the code behind a
    // cell's result gathered into a new script (appnotebook.cpp).
    std::vector<size_t> nb_stale_cells(Doc& d, size_t after = ~size_t{0});
    void nb_run_stale();
    void nb_gather();
    void nb_interrupt();
    void nb_restart();
    void nb_choose_kernel();  // "Choose the notebook's kernel…": blit's own, a Jupyter kernelspec, a Jupyter server's
    void nb_use_kernel(Doc& d, const std::string& jupyter, const std::string& kernel);
    void nb_jupyter_read(Doc& d);
    void nb_jupyter_keep(Doc& d);
    void nb_sync();
    int nb_wait_ms() const;  // (a running cell's outputs, put in the model a few times a second: until the next)
    void nb_tick();
    void nb_forget(const Doc& d);
    bool nb_kernel_wait(bool started);
    bool nb_kernel_end_wait();
    std::string nb_kernel_dump();
    std::string nb_kernel_status(Doc& d, bool* lost);
    std::string nb_host_down(const Doc& d);
    void nb_connections();  // (a connection has come up or gone: a kernel that went with it, said)
    // Its view (appmarkdown.cpp): the notebook drawn beside its script.
    void nb_view_toggle();
    bool nb_command_mode();  // (Escape in a notebook's script: the keyboard to its view, where Jupyter's command keys act on the cell)
    void nb_view_close(u64 source);
    std::string nb_view_dump();
    bool nb_view_point(u32 row, float* x, float* y);
    std::vector<GridNote> nb_notes_[kMaxViews];
    // Projection boxes (appproj.cpp): a Python function's example call run
    // as typing pauses, the values each line set beside it.
    struct ProjUi;
    std::shared_ptr<ProjUi> proj_;
    ProjUi& proj();
    void proj_toggle();
    void proj_run();
    void proj_tick();
    int proj_wait_ms() const;
    void proj_marks(FrameDesc& fd);
    std::string proj_dump();
    std::vector<GridNote> proj_notes_[kMaxViews];
    // Code variants (appvariant.cpp, variants.hpp), and where a file came
    // from: each run kept with what it read and wrote (appprov.cpp).
    void variant_wrap_lines();
    void variant_switch_pick();
    std::string variants_active(const std::string& path);
    void prov_ended(const std::string& dir, const std::string& cmd, const std::string& name, int status, i64 started);
    void prov_where();
    std::string bench_variants_;
    // Firmware under QEMU recorded, and replayed stepping back (appqemu.cpp).
    void qemu_record();
    void qemu_debug_pick();  // "Debug the firmware under QEMU…": an ELF and a machine chosen, a run configuration written for it, F5
    void qemu_replay_pick();  // (a task's run's benchmark results being kept: its scripts' variants)
    u64 nb_spent_ns_ = 0;  // (for the tests: the main thread's time taking in what kernels said)
    // The terminals' split along the bottom, the one the build's output
    // uses too: Ctrl+` shows it with the keyboard on its terminal, and
    // with the keyboard there hides it and gives the keyboard back to the
    // text (its programs keep running); Ctrl+Shift+` opens another there.
    struct TermDock;
    TermDock& term_dock();
    void term_toggle();
    void term_new();
    void term_new_here();
    Pane* dock_show(Pane* above);  // on show, brought back, or made below `above` (nullptr: no room)
    Pane* dock_pane() const;       // on show: the split; else nullptr
    bool dock_hidden() const;      // hidden, with what it had
    Pane* open_target();           // where a file or a view opened now goes: the split in front, not the terminals' (appterm.cpp)
    void dock_hide();
    bool term_may_close(size_t i);  // the tab's program still running: asked first (false: the user said no)
    size_t term_busy_count();       // programs still running in terminals, hidden ones too
    void term_sync();
    void term_layout(FrameDesc& fd);
    bool term_key(const SDL_KeyboardEvent& k);
    bool term_text(const char* text);
    bool term_hit(int px, int py, Pane** pane);
    bool term_mouse_down(const SDL_MouseButtonEvent& b);
    bool term_mouse_motion(const SDL_MouseMotionEvent& m);
    void term_mouse_up();
    bool term_wheel(const SDL_MouseWheelEvent& w);
    std::string term_dump();
    std::string term_dim_dump();  // (tests: the rows written dim, every cell with something in it)
    bool term_wait(const std::string& text);
    bool term_wait_last(const std::string& text);  // (tests: the last row with anything on it is that, trimmed: a fresh prompt)
    bool term_wait_front(const std::string& text);  // (the tests: the program in front of the terminal's shell is that one, 10 s at most)
    // A terminal's stored lines, taken again if they have changed since
    // `out` was (false: they have not); its view scrolled to show one of
    // them (~0: back to the screen); and they, as a tab of text to read.
    bool term_lines(const Doc& d, TermLines* out);
    void term_view_line(const Doc& d, u64 line);
    void term_lines_tab();
    void term_report_problems(u64 doc = 0);  // what a terminal printed read as a build's output: a sanitizer's report, as problems (appterm.cpp)
    bool term_click_text(const std::string& text);       // (tests) Cmd+click on this text in a terminal on show
    void term_end();
    // Its shell's commands (OSC 133): the prompt before or after the one
    // gone to last; what that one printed, selected; for the tests, the marks.
    void term_prompt(int by);
    void term_select_output();
    // Copy mode, Vim's Normal mode over the terminal in front's lines (Ctrl+\ Ctrl+N).
    void term_copy_mode();
    // A paste of several lines into a shell asked about first (terminal.paste_confirm).
    void term_paste_ask(u64 doc, const std::string& text);
    // Typing broadcast to several terminals: the one in front on or off, all of them, none.
    void term_broadcast(int how);  // 0 the one in front toggled, 1 every terminal, -1 none
    void term_broadcast_to(const TermView& from, std::string_view bytes);
    // The lines selected (else the cursor's) to the terminal last used (else a new one), and run.
    void term_send_lines();
    u64 term_last_ = 0;  // the terminal that last had the keyboard
    Doc* term_front_or_last();
    std::vector<Doc*> term_all();  // every terminal tab, the hidden split's too
    Doc* term_doc(u64 id);         // a terminal tab by its id, the hidden split's too
    void term_restore(const std::vector<std::string>& dirs);  // (a session's) shells opened again in these folders, in the split along the bottom
    void fold_restore(Doc& d, const std::vector<std::pair<u64, u64>>& folds);  // (a session's) folds closed again: header and last lines
    std::vector<std::string> term_env(const std::string& dir);  // what a new terminal's shell is given: the project's, the preset's, .env's, the run configuration's
    std::string term_marks_dump();
    // A follow-file tab: the file in front (or `path`), followed as it grows
    // (tail -F, there for a file on another machine), beside it.
    void term_follow(const std::string& path = {});
    void term_open_uri(const std::string& uri, const std::string& dir);  // Cmd+click on a link in a terminal (OSC 8)

    // Every command and its keys (appcommands.cpp): the command search, and
    // the keys for what had none.
    struct Commands;
    struct PaletteItem {
        std::string title, keys;
        u32 id = 0;
        int state = -1;  // a command that turns something on or off: whether it is on now (-1: not one)
    };
    static constexpr u32 kMappingItem = 0x40000000u;  // (a PaletteItem's id: a script's mapping of one chord, by its place)
    void commands_create();
    bool command_key(const SDL_KeyboardEvent& k);
    bool command_has_key(const SDL_KeyboardEvent& k) const;
    std::vector<PaletteItem> palette_items(bool all = false);  // (all: those for a kind of tab not in front too)
    // The key that does a command now (its title whole, else the first that
    // starts so): the first of its keys that Vim would not take (the tests'
    // keyof:). False if there is no such command or it has no keys.
    bool command_key_now(std::string_view title, SDL_KeyboardEvent* out);
    std::string command_clashes();  // (for the tests: chords two commands have)
    std::vector<std::string> commands_with_key(const SDL_KeyboardEvent& k) const;  // the commands a chord is a key of
    std::string desktop_key_clashes() const;  // the desktop's and the input method's keys that are blit's commands' too, a line each (appdesktop.cpp)
    std::string leader_conflicts() const;  // the \ menu's keys a plugin put over blit's own (appleader.cpp)
    // appdiag.cpp: the keys' conflicts, the self-diagnostics view, the network log.
    std::string keys_conflict_text();
    void keys_conflicts();
    void text_tab(const std::string& title, const std::string& text);  // a read-only tab of text (the one of that title again, if it is there)
    // Messages muted by kind (notify.muted): a kind is the message's first
    // line with its numbers, paths and quoted words made general.
    static std::string notify_kind(const std::string& text);
    bool notify_muted(const std::string& text) const;
    void notify_mute(const std::string& kind, bool mute);
    void mute_choose();
    void unmute_choose();
    bool toast_menu(const SDL_MouseButtonEvent& b);  // a right click on a message: mute its kind
    // A folder's own files wait for trust (trust.hpp): offered once a run,
    // without stopping anything, in a message whose button opens a box with
    // Trust and Not now; trusted, they are read again.
    void trust_check(const std::string& dir);  // (the folder worked in, as it becomes that)
    void trust_offer(const std::string& dir, const std::vector<std::string>& found, bool looked = false);
    void trust_ask(const std::string& dir, const std::vector<std::string>& files);
    void trust_folder(const std::string& dir);
    void trust_here();
    void local_ignored_check(const std::string& dir);  // .blit/local.lua kept out of git, or offered to be
    void local_settings_open();                        // .blit/local.lua opened (made, and ignored, if it is not there)
    // Layouts by name (appdiag.cpp): the splits, their tabs, the side panel
    // and the dock, kept per project folder in blit's cache (not in the
    // project); "debug" switched in while a debug session runs (layout.debug).
    std::vector<std::string> layout_names();
    bool layout_save(const std::string& name);
    bool layout_restore(const std::string& name);
    bool layout_delete(const std::string& name);
    void layout_save_ask();
    void layout_choose();
    void layout_delete_choose();
    void layout_debug_follow();  // (each turn: a debug session begun or ended)
    std::string layout_text();                         // (appsession.cpp: the window's arrangement, as a session has it)
    bool layout_apply_text(const std::string& text);
    bool layout_applying_ = false;        // (session_apply: the files not in the layout stay, in the split with the keyboard)
    bool layout_debugging_ = false;       // (the debug layout is in, since a session began)
    std::string layout_before_debug_;     // (what to go back to when it ends)
    // The self-diagnostics view, the background jobs, the slow-operation log.
    struct SlowOp {
        i64 when_ms = 0;
        double ms = 0;
        std::string what;
    };
    std::vector<SlowOp> slow_ops_;  // (the last 200)
    void slow_note(const std::string& what, u64 ns);
    void handle_timed(const SDL_Event& e);
    std::string diag_text();
    void diag_show();
    struct JobItem {
        std::string what;
        std::function<void()> cancel;  // (null: cannot be stopped from here)
    };
    std::vector<JobItem> jobs_list();
    void jobs_cancel_choose();
    std::string net_log_text();
    void net_log_show();
    // The language servers: all of them, each with its state, log and restart; the files they could not read.
    std::string lsp_servers_text();
    void lsp_servers_show();
    void lsp_servers_choose();
    std::string index_failures_text();
    void index_failures_show();
    // The file (or folder) shown in the system's file manager.
    void reveal_in_file_manager(const std::string& path);
    // The instance socket's scripts (blit --remote-*): a command run, Lua
    // run, the state as JSON.
    std::string remote_state_json();
    std::string remote_answer(const InstanceAsk& ask);
    // A finished job's notification of the system's (behind another window, past notify.job_seconds): a click on it brings the tab back.
    void job_notify(const std::string& title, const std::string& body, u64 doc, u64 started_ns);
    void text_new(const std::string& text);  // a new tab, never saved, with this text in it (stdin's)
    bool command_run_named(std::string_view title);  // a command of the command search's, by its name (appcommands.cpp)
    std::vector<std::string> lsp_failed() const;     // the servers that would not start, or died (applsp.cpp)
    void palette_open();
    void palette_keys();  // appfind.cpp: the command search, looking up the next keys pressed
    void palette_run(u32 id);
    void menu_create();  // the macOS menu bar's File, Edit, View, Go, Run and Help
    void menu_take();    // what was clicked in it, run
    void menu_keys_sync();  // its keys as the commands have them now (init.lua's blit.keys)
    void menu_filter();  // its items for kinds of target the project has not, hidden (and shown again)
    static std::string chord_text(SDL_Keycode key, SDL_Keymod mod);
    void tab_shift(int by);
    void prof_toggle_labels();

    // Debugging (appdebug.cpp, dap.hpp): breakpoints, a session, the Debug tab.
    struct DebugUi;  // (debugger.hpp: the debugger's state and logic; DebugUi lends it the app's services)
    Debugger& dbg();  // (the debugger itself: what the commands and the tests ask of it that the app need not wrap)
    void debug_create();
    bool debug_running() const;
    bool debug_stopped() const;
    u64 debug_stops() const;  // (one stop told from the next)
    std::string debug_gpu_focus() const;
    void debug_toggle_break(i64 line = -1);  // (-1: the cursor's)
    void debug_edit_break(int part = 0);  // (0: its condition, hit count and log message in turn; 1: its condition alone; 2: its log message alone)
    void debug_breaks_every(bool remove);  // every breakpoint removed, or disabled (all disabled: enabled)
    void debug_send_breaks(const std::string& path);
    bool debug_chosen_break(i64 at, std::string* path, u32* line);
    void debug_enable_break(i64 line = -1);  // (-1: the cursor's, or the Debug tab's chosen)
    bool debug_temp_break(u32 line);  // (debugger.hpp: breakpoints of blit's own, for a measurement)
    void debug_temp_clear();
    void debug_temp_drop(const std::string& path, u32 line);
    std::vector<u32> debug_temp_lines(const std::string& path) const;
    bool debug_stop_place(std::string* path, u32* line) const;
    void debug_breaks_said(const std::string& path, const std::vector<u32>& asked, bool ok, const json::Value& answers, const std::string& message);
    void debug_breaks_moved(const std::string& path, const std::vector<std::pair<u32, u32>>& moves);
    void debug_break_event(const json::Value& body);
    u32 debug_gutter(const Doc& d, u64 line);
    bool debug_gutter_click(const SDL_MouseButtonEvent& b);
    std::string debug_session_text() const;  // (the breakpoints and watches, in the folder's session)
    void debug_session_take(const std::vector<std::string>& lines);
    std::vector<u64> debug_break_lines(const Doc& d);  // (the file's breakpoints' lines, from 0: the scroll bar's marks)
    void debug_start();
    // A session's start (appdebug.cpp): the debugger started, then told to
    // launch, to attach to a process, or to open a core file.
    bool debug_open(const std::string& near, const std::string& dir, bool python, const std::string& adapter = {});
    void debug_pytest(const std::string& root, const std::string& id);  // (a pytest test, under debugpy)
    void debug_begin(const std::string& request, const std::string& arguments);
    void debug_send_after();
    void debug_launch();   // (F5's, once what it builds first has been built)
    const BuildTask* debug_board_config();  // the run configuration F5 debugs as a board, through its preset
    void debug_board(bool attach);          // F5 on a board (built, flashed, reset, run to main), or the running board attached to
    void debug_board_under_reset();         // (the same, its probe connecting under reset)
    bool debug_board_plan(bool attach, BuildTask* c, std::string* elf, BoardDebug* plan);
    std::string debug_board_dump(bool attach);  // (the tests: what its preset starts)
    void debug_board_begin(const BuildTask& c, const BoardDebug& plan, const std::string& elf, bool attach);
    std::string debug_board_name() const;  // the run configuration a board session under way debugs ("" none)
    bool debug_board_stopped(const json::Value& body);  // a board's stop: passed over on the way to main (true)
    // A board's stop at a fault (fault.hpp): read, named, reported.
    // (DebugVar: a member of a reference, as the debugger gives it; debugger.hpp)
    void debug_variables(i64 ref, i64 named, std::function<void(std::vector<DebugVar>)> then);
    void debug_registers(i64 frame, std::function<void(std::map<std::string, u64, std::less<>>)> then);
    void debug_read_words(u64 addr, u32 count, std::function<void(std::vector<i64>)> then);
    void debug_fault_look();
    void debug_fault_cm(u64 gen);
    void debug_fault_done(u64 gen);
    void debug_fault_take();
    void debug_fault_open();  // "Show the fault report"
    void debug_fault_fill(bool fresh);
    void debug_fault_relayout();  // (the report's tab, for its split's width now)
    bool debug_fault_key(const SDL_KeyboardEvent& k);  // Enter on the report's stacked PC: its source and instructions
    void debug_periph_open();  // "Show the peripherals" (a board's SVD)
    bool debug_periph_key(const SDL_KeyboardEvent& k);
    std::string debug_periph_dump();
    void debug_live_open();  // "Show the live watch" (livewatch.hpp)
    void debug_live_add();   // "Watch live..."
    void debug_live_add_many(const std::vector<std::string>& exprs);
    bool debug_live_key(const SDL_KeyboardEvent& k);
    std::string debug_live_dump();
    void debug_probe_here();   // "Probe this": the name at the cursor (or the selection), drawn in the source while the board runs
    void debug_probes_clear();
    std::string debug_probe_dump();
    std::vector<DebugProbeNote> debug_probe_notes(u32 vi) const;
    void debug_live_plot();     // "Plot the live watch" (its scope: debugger.cpp)
    void debug_live_trigger();  // "Set the live watch's trigger..."
    std::string debug_live_scope_dump();
    bool debug_periph_hover(const std::string& periph, const std::string& reg, std::function<void(std::vector<std::string>)> then);
    bool debug_hover_value(const std::string& expr, std::function<void(std::string, std::string)> then);
    bool debug_inspect_value(const std::string& expr, std::function<void(bool, std::string, std::string)> then);
    void debug_fault_goto(u64 addr);
    std::string debug_fault_dump(bool report);  // (the tests: the Debug tab's line, or the report's lines)
    bool debug_fault_line(const std::string& name);  // (the tests: the report's cursor on a register's line)
    std::string debug_disasm_dump();  // (the tests: the disassembly tab's line at its cursor)
    void debug_restart();  // the session ended and started again as it was (built again first, as F5 builds)
    std::string debug_in_terminal(const std::string& arguments);  // (the debugger's runInTerminal: a terminal tab running it; what blit answers)
    u64 debug_terminal(const std::string& dir, const std::string& command, const std::string& title);  // (a terminal tab for the program's input and output)
    std::unordered_map<u64, std::function<void(int status)>> term_ended_;  // (a terminal's program ended: told, once, by term_sync)
    void debug_attach_pick();
    void debug_attach(i64 pid);
    void debug_ranks();
    void debug_core_pick();
    void debug_pyspy_pick();
    void debug_py_listen_pick();
    void debug_py_listen_wait(const std::string& host, i64 port, int wait_s);  // (debugpy not listening yet: tried for up to wait_s seconds)
    void debug_py_attach_pick();
    void debug_native_too();
    void debug_core(const std::string& program, const std::string& core);
    void debug_rr_record();  // "Record the program with rr" (Linux)
    void debug_rr_pick();    // "Replay an rr recording…"
    void debug_rr_replay(const std::string& trace);
    void debug_reverse(const std::string& how);  // a replay stepped back: next, step, finish, continue
    void debug_send_functions();
    void debug_break_function();
    void debug_set_value(u32 var);
    void debug_watch_writes(u32 var);
    void debug_send_data();
    void debug_run_to_cursor();
    void debug_jump_to_cursor();
    bool debug_disasm_front() const;
    Doc* debug_tab(u64& id, const char* title);
    void debug_tab_fill(Doc& d, std::string text, std::vector<u32> off, std::vector<u8> style, i64 line, u64 col);
    void debug_disasm_open();
    void debug_log_open();  // "Show the debugger's log"
    void debug_waves_open();  // "Show the GPU's waves"
    void debug_vregs_open();  // "Show the GPU's vector registers"
    void debug_lanevals_open();  // "Show a value in each GPU lane…"
    void debug_disp_open();   // "Show the GPU's dispatches"
    bool debug_waves_key(const SDL_KeyboardEvent& k);
    void debug_toggle_hip_errors();  // "Stop when a HIP call fails" (rocgdb)
    void debug_disasm_ask(bool from_ip = false);
    void debug_send_instructions();
    void debug_memory_pick();
    void debug_memory_at(const std::string& expr, const std::string& name);
    void debug_memory_open(u64 addr, const std::string& name);
    void debug_target(std::string* program, std::string* args, std::string* cwd) const;
    void debug_memory_show(u64 addr, std::vector<i32> now, i64 line, i32 byte);
    void debug_memory_page(int by);
    void debug_memory_ask(i64 line, i32 byte);
    void debug_memory_write();
    void debug_memory_type();
    void debug_memory_as(bool picture);
    void debug_memory_units();
    void debug_memory_save();
    void debug_disasm_at();
    void debug_end();
    void debug_park();
    void debug_switch(size_t i);
    void debug_each_other(const std::function<void()>& fn);
    void debug_start_another();
    void debug_sync_session(bool* stopped);
    void debug_command(const std::string& what);
    void debug_frame(u32 i, bool show);
    void debug_stack();
    void debug_thread(u32 i);
    void debug_name_waves();
    void debug_watch_eval();
    void debug_watch_add(const std::string& expr);  // (the Inspector's "Watch it")
    void debug_expand(u32 i);
    void debug_sync();
    void debug_evaluate(const std::string& start = {});
    void debug_complete(const std::string& typed);
    void debug_panel_draw(struct TextBox& box, bool focused);
    void debug_do(u32 i);
    void debug_panel_click(int row, int col, const SDL_MouseButtonEvent& b);
    bool debug_panel_key(const SDL_KeyboardEvent& k);
    void debug_panel_wheel(float dy);
    void debug_marks(FrameDesc& fd);
    void debug_set(const std::string& what, const std::string& value);
    void debug_wait(const std::string& state);
    std::string debug_dump();
    std::string debug_breaks_dump();
    std::string debug_inline_dump();  // (the notes after the lines of the first view, as last drawn)
    std::string debug_rows_dump(const std::string& from, u32 n);  // (the Debug tab's rows from a heading, as last drawn)
    bool debug_pick(const std::string& section, u32 n, const std::string& name = {});
    void panel_show_debug();
    // The exceptions the debugger stops at (its filters, chosen in the Debug
    // tab), what it says of the one it stopped at; and the debug console, a
    // tab in the terminals' split: what the debugger says, and its command line.
    void debug_send_exceptions();
    void debug_exception_info(i64 thread);
    void debug_console(bool toggle);
    bool debug_console_doc(const Doc& d) const;
    bool debug_console_key(const SDL_KeyboardEvent& k);
    bool debug_console_text(const char* text);
    void debug_console_fill(bool to_input);
    void debug_console_line();
    void debug_console_send();
    void debug_console_complete();
    void debug_console_value(u64 id);

    // Building (appbuild.cpp, build.cpp): what the working folder builds
    // with, the Build tab, the Run button at the top right, and the output
    // terminal below the text that runs a task.
    struct BuildUi;  // (builds.hpp: the build's state and logic; BuildUi lends it the app's services)
    void build_create();
    u64 build_terminal(u64 near, u64 old, const std::string& dir, const std::string& cmd, const std::string& title, const std::vector<std::string>& problems, const BuildTask* task);
    // The Tests tab, test runs and their marks in the text (apptest.cpp).
    struct TestUi;
    void test_create();
    void test_find();
    bool tests_stale();  // never looked for, or looked for in another folder than the one worked in
    bool tests_unready();  // being looked for, never looked for, or looked for in another folder: a run waits for them (looked for again)
    void test_sync();
    void test_run(const std::vector<size_t>& which, bool coverage = false);
    void test_run_touched();  // the tests the change touches (testpick.hpp)
    void gh_workflow_check();    // actionlint (appghactions.cpp)
    void gh_workflow_run_job();  // a workflow's job run here by act
    void vuln_scan();            // known-vulnerable packages (appvulns.cpp)
    void sv_profile();           // the simulation profiled (Verilator: appsv.cpp, simprof.hpp)
    void hdl_cores_show();       // FuseSoC's cores, Bender's packages (apphdlpkg.cpp)
    void hdl_core_sim();         // a simulation configuration from a core's target
    void hdl_deps_fetch();       // bender update, fusesoc library update
    void cxx_modules_show();     // the C++20 module graph (appcxxmodules.cpp)
    void cxx_module_go();        // the interface the import at the cursor names
    void pgo_run();              // PGO and BOLT for the run configuration's program (apppgo.cpp)  // (none: all of them; coverage: and what lines they ran)
    void kicad_show();           // the KiCad schematic drawn (kicad-cli), its parts and nets (appkicad.cpp)
    void kicad_check();          // its MCU's pins against the CubeMX project's
    void kicad_root(std::function<void(const std::string&)> then);
    void kicad_design(const std::string& sch, bool svg, std::function<void(const KicadDesign&, bool cli, const std::string& svg_dir)> then);
    void mutation_run();          // mutmut or mull, the survivors as problems (appmutation.cpp)
    void mutation_report_open();  // a mutation-testing-elements report's
    void mutation_show_report(const MutationReport& r, const std::string& root, const std::string& name);
    void spice_run();            // the netlist in front run by ngspice: the wave tab, a page (appspice.cpp)
    void test_run_failed();
    void test_run_here();
    void test_debug(size_t i);
    void test_debug_cocotb(size_t i);
    void test_debug_here();
    void test_ended(u64 doc);
    void test_take(std::vector<std::string> texts);  // (the run's reports, as read)
    void test_take_run(std::vector<std::string> texts);
    // A fault located (spectrum-based, Ochiai): each test run alone with
    // coverage, and the lines the failing ones ran and the passing ones did
    // not, most suspect first, as a heat on the line numbers; a test's
    // feature: the lines it runs that another test, or none of the others,
    // does; a property-based test's cases (Hypothesis's observability),
    // counted (apptest.cpp).
    void test_each(std::vector<size_t> which, std::function<void(App&)> done);  // (done: with what each ran, until it returns)
    void test_each_next();
    void test_locate_fault();
    void test_feature_lines();
    void test_take_hypothesis(const std::string& jsonl);
    void test_hypothesis_show();
    std::string test_located_dump();
    void test_reduce();  // "Reduce this failure…": the file in front made smaller while a command still fails the same way
    void tests_changed();  // looked for again (init.lua's runners changed)
    std::vector<struct TestRunner> test_runners();  // the runners looked for: the built-in ones init.lua left, then its own
    void test_waves(size_t i);  // a test's waves: its counterexample's trace, else the dump its last run wrote
    void test_waves_chosen();   // (the Tests tab's chosen test's; none chosen, the first that failed)
    void test_output(const std::string& task, const std::string& key, const std::vector<BuildScan::TestResult>& results);  // (a task's output's, as it gives them)
    void test_task_ended(const std::string& task, int status, bool stopped);  // (a Build tab task the Tests tab lists, as `make test`: how it went)
    void test_live(u64 doc, const std::vector<BuildScan::TestResult>& results);  // (a run's, pytest's, as blit's plugin says each as it ends)
    void test_saved(const std::string& path);  // (a file saved: the tests run again, when that is on)
    void test_on_save_toggle();
    std::vector<size_t> test_at_cursor();
    // (The Inspector's: the tests about a word (named after it, defined at
    // the cursor, or failing in the file), each its index, name and last
    // result (TestCase::Result), at most `most`; the most suspect line a
    // located fault scored in lines first..last of a file, and its score
    // (0: none); a number that changes whenever the tests or their results do.)
    std::vector<std::tuple<size_t, std::string, u8>> tests_about(const std::string& word, const std::string& path, size_t most);
    double test_suspect_in(const std::string& path, u32 first, u32 last, u32* line);
    u64 test_gen() const;
    const std::vector<std::pair<u32, int>>& test_defs(const Doc& d);
    u32 test_gutter(const Doc& d, u64 line);
    bool test_gutter_click(const SDL_MouseButtonEvent& b);
    std::vector<size_t> test_row_tests(u32 row);
    void test_panel_draw(struct TextBox& box, bool focused);
    void test_panel_click(int row, int col, const SDL_MouseButtonEvent& b);
    bool test_panel_key(const SDL_KeyboardEvent& k);
    std::string test_dump(const std::string& how = {});  // (rows: the tab's rows; live:N, N tests marked while the run goes on)
    const struct FileCoverage* test_coverage(const Doc& d);  // (the lines a run with coverage ran in it, while shown and the file is as it was)
    void test_coverage_toggle();
    const struct FileCoverage* test_coverage_file(const std::string& full);  // (the lines the last run with coverage ran in a file, shown or not)
    bool test_junit_read(const std::string& path, bool say);  // a JUnit report's results, under its name (apptest.cpp)
    void test_junit_pick();
    void test_junit_again();  // (after a task's run: the reports read before, and twister's, read again if they changed)
    u32 test_take_outcomes(const std::vector<struct TestOutcome>& outcomes);  // (a CI run's JUnit reports: how many were the Tests tab's)
    size_t test_take_coverage(std::vector<std::pair<std::string, FileCoverage>> files, const std::string& root);  // (a CI run's lcov)
    std::string coverage_dump();
    // A failed test's assertion, its expected and actual values side by side
    // with what differs marked (tests.hpp's parse_test_failure); a test run
    // over and over until it fails; those that failed and then passed
    // marked flaky (apptest.cpp).
    void test_failure_show(size_t i);
    void test_failure_chosen();  // (the Tests tab's chosen test, else the one at the cursor, else the first that failed)
    void test_until_fails(size_t times = 0);  // (0: as test.repeat says)
    void test_until_fails_recorded();         // "Record the test until it fails (rr chaos mode)"
    std::string test_failure_dump();  // (the tests: the failure tab's lines)
    // Python's project tools (apppytools.cpp): the project environment's
    // packages and how they differ from its lockfile, a dependency added for
    // an import not found, a wheel and sdist built and a wheel's files
    // listed, a pytest fixture's definition, a notebook's outputs kept out of
    // commits, a program run under Valgrind's memcheck, a commit stopped by
    // its pre-commit hook done again with the hook's fixes.
    struct PyTools;
    std::shared_ptr<PyTools> pytools_;
    PyTools& pytools();
    void py_packages();
    void py_packages_fill(u64 doc, const std::string& root, const std::string& said, bool ok);
    void py_add_dependency(const std::string& module = {});  // (none: the import at the cursor)
    void py_build_dist();
    void py_wheel_contents(const std::string& path = {});  // (none: asked, the dist folder's newest first)
    static bool py_wheel_list(const std::string& dir, const std::string& path, std::string* out);  // (on a worker)
    void py_wheel_show(const std::string& path, bool ok, const std::string& listed);
    void py_fixture_goto();
    void nb_strip_filter();  // (git's filter that strips a notebook's outputs as it is staged, set up in the repository)
    void valgrind_run();
    void valgrind_take(const std::string& xml, const std::string& dir);
    void git_hook_failed(const std::string& said, const std::vector<std::string>& staged, const std::string& root);
    void git_hook_show(const std::string& said, const std::vector<std::string>& staged, const std::string& root);  // (there is a hook: what it said, in a tab)
    void git_hook_again();  // the files the hook fixed staged again, and the commit tried again
    // A command run in the output terminal (build_command), and what is done once it ends, by its tab.
    std::unordered_map<u64, std::function<void(int)>> ended_then_;
    std::string pytools_dump(const std::string& what);
    void panel_show_tests();
    std::string build_root() const;
    void build_follow();   // after each frame: the folder looked at, when it changed
    void build_sync();     // what the worker that looked found
    void build_changed();  // look again (init.lua's systems changed, or Cmd+R)
    bool trusted_for(const std::string& root, const BuildTask& t);  // (another tool's task or configuration: run only in a trusted folder)
    // The project's active CMake configuration (appcmake.cpp).
    void cmake_choose();
    void cmake_server_args(LspServer* s);
    std::string cmake_dump(const std::string& what = {});
    void build_settle();   // looked at now, and waited for
    std::vector<BuildTask> build_tasks();
    // (task: the Build tab's task it runs, if it is one: a long one's in a tab of its own, which the next run leaves alone.)
    u64 build_command(const std::string& dir, const std::string& cmd, const std::string& title, const std::vector<std::string>& problems = {}, const BuildTask* task = nullptr);
    // A run shown on another task's row (row: its task_key; a flash, on its
    // run configuration's); and what a row says when nothing was run (a
    // flash whose image is unchanged), as a run's summary.
    u64 build_run_on(const std::string& row, const std::string& dir, const BuildTask& task);
    void build_note(const std::string& row, const std::string& words);
    const BuildTask* board_config();  // the Run button's run configuration if it has a board, else the first that has one
    const BuildTask* board_config_on(const SerialPortId& port);  // the one whose board's serial port that is (its serial.port, or its probe's serial number), if one is
    void build_default();  // the folder's build, never a run configuration (the Run button may run one)
    void build_run(int index, const std::string& chosen = {});  // (chosen: the command of a task that asks which, the one chosen)
    void build_option(int row);  // a task of the Build tab's (-1: the Run button's)
    void build_environment_apply();              // the environment chosen, laid over each run configuration's variables
    const RunEnvironment* run_environment() const;  // (the one chosen, if any)
    void capture_frame();                        // a capture preset's "Capture a frame"
    i64 run_config_pid();                        // (the shell the Run button's configuration runs in, while it runs here)
    struct CaptureUi;
    std::shared_ptr<CaptureUi> captureui_;  // (made the first time)
    void capture_sync();
    void capture_settle();  // (the tests: the capture waited for)
    bool build_run_named(const std::string& name, bool choose = false);
    void build_stop();
    void build_ended(u64 doc, int status, const std::string& missing = {});  // (missing: the program the shell could not find, said)
    bool build_left(u64 doc) const;  // the flash in that tab told the board to run what it wrote, and it went (BuildScan's kLeft): its exit code no failure
    void build_panel_draw(struct TextBox& box, bool focused);
    void build_panel_click(int row, int col, const SDL_MouseButtonEvent& b);
    bool build_panel_key(const SDL_KeyboardEvent& k);
    void build_measure();
    int build_reserve(const Pane& p) const;  // the room the Run button takes from p's tab bar
    void build_layout(int w, FrameDesc& fd);
    bool build_mouse_down(const SDL_MouseButtonEvent& b);
    std::string build_dump(const std::string& what = {});  // (what: "text", the last run's output, or a long task's by its name)
    bool build_wait();  // (false: still going at its limit)
    std::string build_wait_left() const;  // (what build_wait still waits for, in words)
    void panel_show_build();
    // Tasks of .blit/tasks.json (appbuild.cpp): the variables their commands
    // may name, as they are now; a run's tab closed; the wait until a long
    // task's time on show next changes (-1: none runs, or blit is behind);
    // BuildStart and BuildDone for init.lua (applua.cpp); and (tests) the
    // long runs made older by that many seconds.
    TaskVars build_vars() const;
    void build_forget(u64 doc);
    bool build_ready_for(const std::string& root);
    void build_when_ready(std::function<void()> go);
    bool build_waiting() const;  // (something waits for the folder's tasks to be read)
    int build_wait_ms() const;
    void script_user_event(const std::string& pattern, const std::string& name);  // a User event of blit's own, its data a name
    void script_build_event(bool done, const std::string& name, const std::string& kind, const std::string& command, int status, u32 errors, u32 warnings, bool stopped, double seconds);
    void build_older(int seconds);
    bool front_ = true;  // the window is in front (its focus events say)
    // What each open run's output said was wrong (buildscan.hpp): taken from
    // its terminal as it comes (term_sync), shown in the Problems tab under
    // the run's heading, counted in the status bar (and the last run's on
    // the Run button); gone with the run's tab, or when it runs again.
    void build_found(u64 doc, std::vector<BuildProblem> found);
    // And a serial tab's crashes (its dumps, decoded: appterm.cpp), under
    // the tab's title, kept while it is open; the title as it changes ("(gone)").
    void build_crashes(u64 doc, const std::string& title, std::vector<BuildProblem> found);
    // And the tests' results it gave, for the Tests tab, and what it came to
    // (outcome, when that changed), for its task's row and the Run button.
    void build_outcome(u64 doc, std::vector<BuildScan::TestResult> results, const BuildScan::Outcome* outcome);
    void build_results(u64 doc, const std::string& words);
    void build_progress(u64 doc, const BuildScan::Progress& p);  // (how far an engine the task runs has got: the Run button and its row)
    std::string build_progress_dump();
    const std::vector<BuildProblem>& build_problems() const;
    // Those problems as the Problems tab heads them (BuildGroup).
    const std::vector<BuildGroup>& build_groups();
    std::string build_label() const;  // the Run button's words
    std::string build_activity() const;  // the toolbar's activity field's: the last run's, as it ended
    // The last run, if it failed and its output gave no error: its exit
    // code (0: not so); and what to say of the first open run that did so
    // ("" for none).
    int build_failed() const;
    std::string build_failure() const;
    // "Read the problems from this file": a file chosen (the one in front to
    // begin with), read on a thread of its own (buildread.hpp) into the
    // build's problems, in place of the last run's.
    void build_read_choose();
    void build_read(const std::string& path);
    void build_given(const std::string& name, const std::string& kind, std::vector<BuildProblem> found);  // (blit's own problems, a group of their own)
    void build_marks(FrameDesc& fd);  // and those in the file in front, underlined in its text (the cursor's line: its first error in words)
    std::string build_marks_dump();   // (tests) what that drew
    void build_go(size_t i);    // that one's file, at its line
    bool build_step(int by);    // the next (1) or previous (-1) of them; false: there are none
    void problem_step(int by);  // F8 / Shift+F8 (apppanel.cpp): the build's problems, else the open file's
    void panel_problem_seen(size_t i);  // (apppanel.cpp) the Problems tab's row for the one gone to, picked
    std::string path_mapped(const std::string& path);  // a path printed that is not here, as the project's file (pathmap.hpp); "" if none
    std::vector<std::pair<std::string, std::string>> path_learned_;  // (prefixes found this session: a guess that worked, a source chosen for the debugger)
    std::set<std::string> path_chosen_;  // (those of them chosen by hand, for the debugger: kept in the folder's session)
    void path_choose(const std::string& from, const std::string& to);  // one chosen: learnt, and kept
    bool go_to_place(const std::string& path, u32 line, u32 col);  // a file at a line (from 1) and column (from 1; 0: none), in a split with text
    void show_place(u64 line, u64 col);  // (appfind.cpp) the file in front at a line and a byte in it (from 0), the line in the middle of the view
    std::string problems_dump();         // (apppanel.cpp) the Run button's words and the Problems tab's rows
    size_t panel_problem() const;        // (apppanel.cpp) the Problems tab's picked row: the build's problems, then the language servers'
    // The Vulkan spec's statement of a VUID a validation message named
    // (appvalidusage.cpp): read from validusage.json on a thread of its
    // own, shown in a read-only tab.
    struct ValidUsage;
    bool valid_usage_row(size_t i);  // Enter on the build's problem i: its statement, if a VUID names it and it has no place (else false)
    void valid_usage_picked();       // the statement of the problem the Problems tab picked
    void valid_usage_show(const std::string& vuid);
    void valid_usage_sync();         // what the thread read, shown
    void valid_usage_wait();         // (tests) the thread done, and that
    // What init.lua adds (applua.cpp).
    std::vector<std::string> script_hidden_builds() const;
    void script_build(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>* tasks);
    std::shared_ptr<const BuildMatchers> script_matchers(const std::vector<std::string>& names);  // its patterns a run's output is read with (BuildTask::problems)
    std::vector<ProjectKind> script_project_kinds();
    std::string script_gpu_insn(const std::string& mnemonic);  // init.lua's blit.gpu.insns: words of your own for an instruction ("" none)
    std::map<std::string, std::vector<std::string>> script_gpu_engines(const std::string& host);  // init.lua's blit.gpu.engines[host] ("here": this machine)  // the built-in kinds it kept, and its own
    bool script_project_create(const std::string& kind, const std::string& dir, const ProjectValues& values, std::string* open, std::string* then, std::string* err);
    void lsp_forget_failed(const std::string& suffix);  // (applsp.cpp) servers that failed there may be tried again

    // The status bar along the bottom (appstatus.cpp).
    struct StatusUi;
    int status_px() const;
    void status_layout(int w, int h, FrameDesc& fd);
    bool status_mouse_down(const SDL_MouseButtonEvent& b);
    std::string status_dump(bool timing = false) const;
    bool status_click(const std::string& part);  // (tests) a click on the part of the bar that starts with this
    // What a click on the indentation (0), the line ends (1) or the language
    // (2) opens: a list that changes it for the file in front.
    void status_pick(int what);
    void set_line_ends(Doc& d, bool crlf);
    void set_language(Doc& d, const std::string& lang);
    // What the status bar says of the repository (appgit.cpp).
    struct GitSummary {
        bool repo = false, merging = false;
        std::string root, branch, head;
        std::string missing;  // (no repository, as git is not installed where the folder is: said)
        int ahead = 0, behind = 0;
        size_t changed = 0;    // files that differ from the last commit, or are new
        size_t untracked = 0;  // (of them, git's untracked: new)
    };
    GitSummary git_summary() const;
    const GitStatus* git_status_known() const;  // (appgit.cpp) what git last said of the repository worked in; null: none, or git is off
    const std::vector<GitCommit>* git_log_known() const;  // and the commits the Git tab lists
    const std::vector<GitBranch>* git_branches_known() const;  // its branches
    const std::vector<GitStash>* git_stashes_known() const;    // and its stashes
    void git_act(std::vector<std::string> args, const std::string& label, std::string input = {});  // a command that changes the repository, as the Git tab's
    void git_ask(std::vector<std::string> args, const std::string& label, std::function<void(bool ok, std::string text)> then);  // a command's output, for code
    std::map<u64, std::function<void(bool, std::string)>> git_asks_;  // (git_ask's, by the number they were asked with)
    u64 git_asked_ = 0;
    // (appgitmore.cpp) The reflog, undoing the last git action, fixups and
    // autosquash, patches out and in, CI on the status bar.
    void git_reflog();
    void git_reflog_entry(const std::string& full, const std::string& said);
    void git_reset_to(const std::string& target, const std::string& mode, const std::string& what, const std::string& label);
    void git_undo();
    void git_fixup_pick();
    void git_fixup(const std::string& commit, bool squash);
    void git_autosquash();
    void git_patches_out();
    void git_patches_in();
    // The Git tab's actions as commands, on what is in front or asked
    // for: abort what is under way, delete a branch, discard the file's
    // changes, a stash applied, popped, dropped or shown; and the
    // interactive rebase's base, from the branches or the last commits.
    void git_abort();
    void git_branch_delete_pick();
    void git_discard_front();
    void git_stash_pick(const std::string& verb);
    void git_rebase_onto_pick();
    // (appgit.cpp) A change of branch asked for here lately (not in a
    // terminal), taken; the kind of server origin is on (git.forge and
    // git.forges, else as its URL says: forge_of).
    void git_switch_mark();
    bool git_switched_here();
    std::string git_forge() const;
    void ci_failed_logs();
    std::string ci_status_text();  // the branch's pull request's checks, as the Git tab has them ("" none)
    void vim_marks(FrameDesc& fd);
    std::string vim_dump();
    std::string vim_line_dump() const;

    // Git (appgit.cpp).
    struct GitUi;  // (gitpanel.hpp: the Git tab and what git says; GitUi lends it the app's services, and has the marks in the text)
    void git_create();
    void git_follow();
    void sync_git();
    void git_want(Doc& d);
    bool blame_shown(const Doc& d) const { return cfg_.git && d.blame_on; }
    int git_wait_ms() const;
    void git_tick();
    void git_do(u32 action, const std::string& arg = {});
    void git_open_text(std::vector<std::string> args, const std::string& title);
    void reload_changed();
    void reread(Pane& p, Doc& d, const std::string* bytes);
    // A file blit has just written (a report): its tab, if one is open, shows
    // the new text now (a read-only tab is not read again on its own).
    void reread_written(const std::string& path, const std::string& text);
    void git_note(FrameDesc& fd);
    bool confirm(const std::string& what, const char* yes, const char* no = "Cancel", bool enter_yes = true);  // (Return is `no`'s where enter_yes is false, as for trusting a folder, or yes loses something: confirm_destructive)
    static bool confirm_destructive(std::string_view yes);  // (its Return is Cancel's: a habit's Enter never does it)
    void git_rows();
    void git_panel_draw(struct TextBox& box, bool focused);
    bool git_panel_key(const SDL_KeyboardEvent& k);
    bool git_panel_text(std::string_view text);
    void git_panel_click(int row, int col, const SDL_MouseButtonEvent& b);
    void git_panel_wheel(float dy);
    void panel_show_git();
    void panel_show_problems();
    const std::string* panel_root() const;  // the working directory, once there is one; else null
    // The session's other folders, beside the first (appprojects.cpp): the
    // Files tab's other top folders, in Go to file and Search in files too.
    std::vector<std::string> panel_extras() const;
    bool panel_has_extras() const;
    void panel_extras_set(const std::vector<std::string>& paths);
    std::string panel_extras_top(const std::string& path) const;  // the top folder a path is in (the first's, or another's), or ""
    void session_folder_add();     // "Add a folder beside the project…"
    void session_folder_remove();  // "Remove a folder added beside the project…"
    void session_folder_window();  // "Open a folder in a new window…"
    std::string git_dump();
    void git_command(std::string_view name, const std::string& arg);  // an action by its name ("stage", "push")
    // Diff tabs whose changes can be staged a hunk or a line at a time, in
    // one column or two; and the offer a change's mark in the gutter makes.
    void git_open_view(std::vector<std::string> args, const std::string& title, u8 kind, const std::string& path, u32 goto_line = 0);
    void git_view_ask(Doc& d, bool again);
    void git_view_set(Pane& p, Doc& d, GitResult& r);
    void git_view_want(Doc& d);
    void git_view_note(FrameDesc& fd);
    void git_offer_layout(FrameDesc& fd);
    bool git_view_key(const SDL_KeyboardEvent& k);  // (appcommands.cpp's command_key asks first)
    bool git_gutter_click(const SDL_MouseButtonEvent& b);  // (apptabs.cpp's tabs_mouse_down asks first)
    std::string git_graph_dump();
    void git_rebase_open(const std::string& base);
    void git_rebase_lay(Doc& d);
    void git_rebase_colour(Doc& d);
    bool git_rebase_parse(const Doc& d, std::vector<RebaseLine>* out, std::string* why) const;
    bool git_rebase_key(const SDL_KeyboardEvent& k);
    void git_rebase_start();
    std::string git_rebase_dump();
    void git_merge_open(const std::string& full);
    void git_merge_lay(Doc& d, i64 chunk);
    bool git_merge_key(const SDL_KeyboardEvent& k);
    void git_merge_take(u8 take, bool all_simple);
    void git_merge_save();
    std::string git_merge_dump();
    std::string git_searched() const;  // what History is searched for
    std::string git_upstream() const;  // the branch the one checked out follows, if any
    void git_history(bool lines);
    void git_history_of(const Doc& d, u64 first, u64 last);  // (lines first..last, from 0: git log -L's)
    void git_permalink();  // a web link to the lines chosen, on the clipboard
    void git_compare_pick();
    void test_after_build(u64 doc, int status);  // (apptest.cpp)
    std::string build_run_command(u64 doc) const;  // (appbuild.cpp: the command a run's tab ran)
    void git_branch_pick(const std::string& prompt, std::string_view action);  // the repository's branches listed (a name typed too), then the git command on the one chosen
    void git_compare(const std::string& rev, const std::string& rel);
    // The whole project's diff (appgit.cpp): against a commit (the files as
    // they are), or a branch's since it left another (`base`...HEAD).
    void git_project_pick(bool branch);
    void git_project_diff(const std::string& rev, bool branch);
    bool git_view_goto_file(Doc& d);  // Enter in such a tab: the file at the line the cursor is on
    // A picture's diff (a changed PNG, an EXR): its two versions compared in
    // the inspector (inspect.hpp) rather than as text: the one at the
    // commit (or in the index) got with git show into blit's cache, against
    // the file (or the index's). False where it is not a picture's diff.
    bool git_picture_view(const std::vector<std::string>& args, const std::string& title, u8 kind, const std::string& rel);
    struct PicDiff {
        std::string a, b, name_a, name_b;
        int waiting = 0, got = 0;
    };
    std::map<u64, PicDiff> pic_diffs_;  // (a picture's diff tab, by its document: what git show is still to give it)
    void picture_compare_pick();  // "Compare the picture with another…"  // the file's commits, or the chosen lines', in a diff tab
    std::string git_commit_at(const Doc& d);
    void git_stage_here(bool stage);  // the hunk or the lines chosen at the cursor, in a diff tab or a file
    // A file's changes since the last commit (appgit.cpp): the cursor to the
    // next (n > 0) or one before (n < 0), a change's old text in a box under
    // it, and a change put back as it was committed.
    void git_change_go(i64 n);
    // Blame (appgit.cpp): the commit that last changed the cursor's line,
    // shown; the file as that commit's parent had it, blamed, in a tab.
    void git_blame_commit();
    void git_blame_back();
    void git_blame_then(Doc& d);
    void git_blame_open(const std::string& rev, const std::string& rel, u32 line, bool blame = true);  // (blame false: the file as it was, read only, with no blame column)
    // What git bisect run runs (appgit.cpp): a task of the folder's or a
    // command typed, decided by its exit status or by the benchmark results
    // it writes compared with a run kept (blit --bisect-bench).
    void git_bisect_pick();
    // A diff or a merge tab's code given its syntax colours, worked out on
    // a thread of their own and taken once its text is still the same
    // (in one column every line of code: the sign and the gutter say what
    // changed; elsewhere the code that did not change).
    void git_colour_code(Doc& d, std::vector<GitCode> codes, std::vector<GitCodeRun> runs, bool all, const std::string& path);
    void git_colours_take();
    bool gitui_colouring_idle() const;  // (no tab's code is being coloured)
    bool gitui_scanning() const;        // (a commit waits for its changes to be looked at for secrets, or a git job on a worker is not done)
    u32 git_jobs_ = 0;                  // (git's work on cpp_job's workers not yet heard: a hook looked for, files staged again)
    void git_before_show();
    void git_revert_here();
    void git_before_layout(FrameDesc& fd);
    std::string git_before_dump();
    void git_view_toggle();           // a diff tab in two columns, or back in one
    void git_message_changed();
    std::string git_view_dump();
    std::string git_field_dump();
    std::string git_note_dump();
    void messages_show();

    // Splits (appsplit.cpp).
    struct Drag;
    void splits_create();
    Pane* add_pane();
    void place_panes(int w, int h);
    // More windows (appwindows.cpp). A window's events and its frame's
    // layout run with only its own splits in panes_ (WindowScope: the
    // others put aside and back), the window's tree as tree_on(), and, if
    // the split with the keyboard is in another window, its last focused
    // split as pane_ while keys_ holds the one that has it.
    struct WindowScope {
        App& a;
        bool on = false;
        u32 was_on = 0;
        int px_w = 0, px_h = 0;
        float density = 1;
        bool swapped = false;  // (the window's own font and scale in place of the first window's)
        std::vector<std::pair<size_t, std::unique_ptr<Pane>>> aside;
        WindowScope(App& app, int win);  // win: -1 none (every split)
        ~WindowScope() { end(); }
        void end();  // (every split back in panes_, before the event is over)
    };
    std::unique_ptr<SplitNode>& tree_of(const Pane* p);  // the tree of the window p is in
    std::unique_ptr<SplitNode>& tree_on() { return win_on_ ? tree_of_window(win_on_) : split_; }
    std::unique_ptr<SplitNode>& tree_of_window(u32 id);
    AppWindow* window_of(u32 id);
    int event_window(const SDL_Event& e) const;  // the window an event is for (0 the first), -1 none
    bool window_event(const SDL_Event& e);       // another window's own (closed, focused): handled
    void window_new();          // the tab in front, moved to a window of its own
    void window_tear(u64 pane, u64 doc, bool group, bool placed, int x, int y);  // a tab (or all a split's) to a window of its own, or let go over another window: into it
    void window_tab_home();     // the tab in front, moved to the first window
    void window_close(u32 id);  // its tabs to the first window, and it goes
    void windows_fold();        // every window's tabs to the first, and they go (the scope on ended first)
    void windows_draw();
    Font* window_font(AppWindow& w);  // its own font, where its scale is not the first window's (null: the first window's)
    void windows_touch();             // every window drawn again at the next frame (news that any may show)
    void windows_tick();        // (windows left with no splits closed; asked-for moves done)
    std::string window_dump();
    std::vector<std::unique_ptr<AppWindow>> windows_;
    u32 win_on_ = 0;         // the window being laid out or handled (0 the first)
    bool scoped_ = false;    // (a WindowScope is on)
    WindowScope* scope_ = nullptr;
    Pane* keys_ = nullptr;   // while pane_ stands in for it: the split with the keyboard, in another window
    u32 next_window_ = 1;
    u32 drive_window_ = 0;   // (the tests': the window a script's events and frames are for)
    std::vector<u32> windows_closing_;  // (to close once no event is being handled)
    bool windows_ticking_ = false;      // (windows_tick under way: SDL_DestroyWindow's events draw a frame, which would run it again)
    struct WindowAsk {
        u64 pane = 0, doc = 0;
        bool group = false, placed = false;
        int x = 0, y = 0;
        bool home = false;  // (the tab in front to the first window)
    };
    std::vector<WindowAsk> windows_later_;  // (moves asked for from a key or a click, made once it has been taken)
    bool chrome_here() const { return win_on_ == 0; }  // the side panel, toolbar, strips, status bar, command line: the first window's
    void place_node(SplitNode& n, int x0, int y0, int x1, int y1);
    void for_each_pane(function_ref<void()> fn);  // runs fn with each pane as the focused one in turn
    Pane* pane_at(int px, int py) const;
    void focus_pane(Pane* p);
    enum Edge : u8 { kEdgeLeft, kEdgeRight, kEdgeTop, kEdgeBottom, kEdgeNone };
    void tab_to_split(Edge edge);
    void split_grow(bool across, int by);
    void splits_equal();
    void split_fill();  // (the split in front given the window, its neighbours a sliver; again: as they were)
    std::vector<std::pair<SplitNode*, float>> split_filled_;  // (the shares split_fill() changed, to put back)
    void split_share(Pane* p, float first);  // the split p is a half of: its first half's share of the room
    Pane* split_pane(Pane* target, Edge edge);  // a new pane with no files yet, on that side of target
    void pane_beside(Pane* p, Pane* target, Edge edge);  // a pane, out of the tree and back in on that side of target
    void split_close();                         // Cmd+Shift+W: the split with the keyboard goes, its tabs to the one beside it
    void split_only();                          // Ctrl-W o, :only: every other split goes, its tabs to this one
    void remove_pane(Pane* p);                  // takes it out of the arrangement and lets it go
    std::unique_ptr<Pane> take_pane(Pane* p, float* room);  // takes it out and keeps it whole (room: the share it had)
    bool put_pane(std::unique_ptr<Pane>& p, Pane* target, Edge edge, float room);  // puts it back beside target
    Pane* pane_under_all(std::unique_ptr<Pane>* away);  // a pane along the window's bottom, under every split (away's, put back, else a new one)
    void split_room(Pane* p, float room);       // the share of the room it and its other half have that it gets
    void move_doc(Pane* from, size_t index, Pane* to, size_t at);
    void focus_towards(Edge edge);
    bool splits_key(const SDL_KeyboardEvent& k);
    bool splits_mouse_down(const SDL_MouseButtonEvent& b);
    bool splits_mouse_motion(const SDL_MouseMotionEvent& m);
    bool splits_mouse_up(const SDL_MouseButtonEvent& b);
    void splits_layout(int w, int h, FrameDesc& fd);
    void splits_carry_layout(int w, int h, FrameDesc& fd);  // the name of what is being dragged, by the mouse: over everything
    // Something picked up with the mouse: a divider, or a tab, a group of
    // tabs or a file from the tree on its way to another split.
    enum DragKind : u8 { kDragNone, kDragDivider, kDragTab, kDragGroup, kDragFile };
    void drag_arm(DragKind kind, u64 doc, const std::string& path, float x, float y);
    void drag_drop();
    void drag_cancel();  // every drag ends where it is, nothing dropped
    void wheel_pane(const SDL_MouseWheelEvent& w);
    void forget_doc(const Doc* d);  // a document is about to go: nothing may still point at it
    void layout_pane(FrameDesc& fd, bool focused);

    // Line numbers (apptabs.cpp).
    int gutter_px() const;
    void gutter_layout(int w, int h, FrameDesc& fd);
    std::string gutter_dump();  // (the tests: each row of the split in front's line numbers, and its change mark)

    // The side panel: tabs, the file tree (apppanel.cpp).
    struct Side;
    void panel_create();
    int panel_px() const;
    void panel_apply_config(bool at_start);
    std::string default_workdir() const;
    void panel_set_workdir(const std::string& path);
    void panel_toggle();
    void panel_focus(bool on);
    void panel_refresh();
    std::string panel_selected() const;  // the Files tab's row selected (its path), or ""
    bool panel_has_keyboard() const;
    // The tab the side panel shows, in the order of its tabs: 0 Files,
    // 1 Problems, 2 Git, 3 Profile, 4 Debug, 5 Build.
    u32 panel_tab() const;
    bool panel_is_open() const;
    void sync_panel();
    void panel_select(int row);
    void panel_activate(const std::string& path);
    void panel_begin_input(u8 kind, bool from_menu = false);  // from_menu: for the menu's file (Side::menu_target), not the one chosen
    void panel_commit_input();
    void panel_trash(const std::string& path);
    void panel_menu_do(u32 item);
    bool panel_key(const SDL_KeyboardEvent& k);
    bool panel_text(std::string_view text);
    bool panel_mouse_down(const SDL_MouseButtonEvent& b);
    bool panel_mouse_motion(const SDL_MouseMotionEvent& m);
    void panel_mouse_up();
    bool panel_wheel(const SDL_MouseWheelEvent& w);
    bool dark() const;  // the system in its dark appearance (app.cpp)
    void tell(SDL_MessageBoxFlags kind, const char* what);
    void panel_layout(int w, int h, FrameDesc& fd);
    void panel_menu_open(const std::string& target, int x, int y);
    void panel_show_tab(u32 tab);  // (the panel open at that tab, the keyboard left where it is)
    int panel_x0() const;          // where the panel's box starts in the window (right of the tool strip, under the toolbar)
    int panel_y0() const;

    // The Pro Studio frame (appstudio.cpp): the toolbar along the top, the
    // tool window strip down the left, the tool windows' headers, the run
    // configuration and target chooser; drawn by UiPaint in the UI face.
    struct Studio;
    struct Chrome {  // the frame's colours, from the theme (rgba)
        float bg[4], chrome[4], line[4], text[4], muted[4], faint[4], accent[4], on_accent[4], hover[4], active[4], sel[4], field[4],
            green[4], red[4], amber[4], shadow[4];
        float toolbar[4];  // a step off the strips and panels (chrome), as they are off the text's (bg)
        float wash[4];     // the accent, faint, over chrome: behind what is lit
        float blue[4], purple[4], key[4];  // the theme's information, hint and keyword colours (kinds of thing: icons)
        bool dark = true;
    };
    std::shared_ptr<Studio> studio_;
    UiPaint* ui_ = nullptr;  // (studio_'s painter, once there is a font)
    bool studio_on() const;  // the frame is drawn (not in distraction-free or presentation mode)
    int toolbar_px() const;
    int strip_px() const;
    int head_px() const;     // a tool window's header
    int chrome_left() const; // where the splits start: right of the strip and the side panel
    int pt(float points) const;
    Chrome chrome() const;
    void studio_begin(int w, int h, FrameDesc& fd);
    void studio_layout(int w, int h, FrameDesc& fd);
    void studio_end(int w, int h, FrameDesc& fd);
    void studio_end_layout(int w, int h, FrameDesc& fd);  // the chooser and the tooltip, over everything
    void ui_cells(FrameDesc& fd);
    void ui_view_layout(FrameDesc& fd, const TextView& v);  // a ui_face doc's text, as a popup of its cells for ui_cells  // the chrome's popups (Popup::ui): their words in the UI face over their cells
    void studio_choose(int row);
    void studio_tabs(FrameDesc& fd, bool focused, bool keys);  // a split's tab bar, its labels in the UI face (after its box)
    void studio_crumbs(FrameDesc& fd, bool focused);           // and its path bar
    int rstrip_px() const;
    bool studio_mouse_down(const SDL_MouseButtonEvent& b);
    bool studio_mouse_motion(const SDL_MouseMotionEvent& m);
    bool studio_key(const SDL_KeyboardEvent& k);
    void studio_chooser(int which);  // the run chooser opened: 0 the task, 1 the target
    std::string studio_dump();       // (tests) what the toolbar shows
    std::string layout_dump();       // (tests) where the frame's parts are, in window coordinates (appstudio.cpp)
    std::string ui_cut_dump();       // (tests) the chrome's text the last frame cut short with an ellipsis (appstudio.cpp)
    bool script_at(const std::string& arg, float* x, float* y) const;  // (tests) a script's @ROW,COL point (appbench.cpp)
    bool command_by_title(std::string_view title);  // (appcommands.cpp) a command run as the command search runs it
    void studio_card_menu(size_t card, int x, int y);
    void studio_tool(int tool);  // a strip's tool shown or hidden (appstudio.cpp)  // a Targets card's menu, hung from (x, y)

public:  // (the leader's menu and the card painters ask these from outside the class)

    // Targets and the Inspector (apptargets.cpp): the targets the project
    // runs on (a card each in the Targets tool window, and the toolbar's
    // target chooser), the cursor's symbol, pin, port or register in the
    // Inspector, and what the window does as a build fails or the debugger
    // stops.
    struct LabUi;
    std::shared_ptr<LabUi> lab_;
    struct TargetChoice {
        u8 kind;  // 0 this machine, 1 an STM32, 2 an ESP32, 3 an FPGA, 4 a GPU, 5 another machine
        std::string name, detail;
    };
    void lab_ensure();
    void lab_rescan();
    void lab_follow();
    void lab_sync();
    int lab_wait_ms() const;
    void lab_tick();
    void value_palette(float out[32][4]) const;  // the theme's palette, with values' inks (look.hpp)
    void lab_inspected();  // (an answer to the Inspector's questions: Lsp::kInspect)
    bool lab_watch_usb() const;
    bool lab_has(int kind) const;
    bool lab_hdl() const;  // the folder has HDL sources (an FPGA's or a testbench's), as the targets were looked for
    // The right strip's tool windows other than the Inspector (appright.cpp).
    enum : int { kRightOutline = 1, kRightHistory = 2, kRightMessages = 3, kRightScript = 4 };
    struct RightUi;
    std::shared_ptr<RightUi> right_;
    bool outline_dock_ask_ = false;  // (outline_show's symbols are the docked Outline's)
    int right_tool() const;
    void right_toggle(int tool);
    void right_close();
    void right_outline_ask();
    void right_outline_take(std::vector<LspSymbol> symbols, bool server);
    void right_tick();
    int right_cursor_symbol() const;   // (appright.cpp) the outline's symbol the cursor is in, -1 none
    bool right_outline_ready() const;  // (tests) the outline on show: the file in front's symbols as it is now, the cursor's marked
    int right_wait_ms() const;
    void right_layout(int w, int h, FrameDesc& fd);
    bool right_in(int px, int py) const;
    bool right_hover(int px, int py);
    void right_go(int i);
    void right_fold(int i, int how);
    void right_fold_named(std::string_view name);
    void right_act(int kind, int arg, int clicks);
    bool right_mouse_down(int px, int py, int clicks);
    bool right_wheel(const SDL_MouseWheelEvent& w);
    bool right_key(const SDL_KeyboardEvent& k);
    bool right_text(std::string_view t);
    std::string right_dump();
    void lsp_outline_dock();  // (applsp.cpp) the server asked for the Outline's symbols
    void dock_terminal();
    int dock_tool();
    void history_compare(u64 doc, const std::vector<HistoryEntry>& entries, int i);  // (apphistory.cpp)
    void history_restore(u64 doc, const std::vector<HistoryEntry>& entries, int i);
    bool lab_ready(int kind) const;
    bool lab_built_ok() const;  // the last build went (and none runs)  // a target of that kind can be used here (its tools, or its board plugged in)
    bool lab_run(const std::string& command);  // a card's action ("\x04" + a program: offered to install)
    bool lab_scanned() const;
    bool lab_busy() const;  // (tests) the project's targets being looked for
    bool lab_allows(std::string_view command) const;  // the command's kind of target is the project's (or an open file's)
    int lab_target_of(const std::string& file) const;
    std::vector<TargetChoice> lab_choices() const;
    size_t lab_selected() const;
    void lab_select(size_t i);
    std::vector<std::pair<std::string, std::string>> lab_menu(size_t i) const;
    std::string lab_failed_note() const;  // "3 errors" after a build that failed, else ""
    std::string lab_dump();
    void lab_targets_paint(int x, int y, int w, int h, bool focused);
    bool lab_targets_click(int px, int py, int clicks);
    bool lab_targets_key(const SDL_KeyboardEvent& k);
    bool lab_hover(int px, int py);
    bool lab_inspector_on() const;
    void lab_toggle_inspector();
    int inspector_px();
    int right_px();  // the right strip and the Inspector beside it
    void lab_inspector_layout(int w, int h, FrameDesc& fd);
    bool lab_mouse_down(int px, int py);
    bool lab_wheel(const SDL_MouseWheelEvent& w);  // the Inspector's text scrolled
    // The Inspector's sections beyond what the language servers say
    // (apptargets.cpp): of the symbol, its cost in the profile, its stack,
    // what the optimiser did, its value while stopped, its tests and
    // coverage, its bytes in the program, the problems and notes inside it,
    // the servers' lenses and actions, who changed it; of the file, how it
    // is compiled and what includes or imports it.
    struct InspectorFacts;
    // How a C or C++ file is compiled, as its compile command says (the Inspector's).
    struct CompileFacts {
        std::string path, why;  // (why: no command, when ok is false)
        bool ok = false, header = false, debug = false;
        std::string source, compiler, standard, opt, target, arch, sanitize;
        std::vector<std::string> defines;
        u32 includes = 0;
    };
    const CompileFacts* compile_facts(const std::string& path);
    void inspector_symbol_more(InspectorFacts& f);
    void inspector_file_more(InspectorFacts& f);
    void inspector_bin_ask(const std::string& image);
    void inspector_deps_ask(const std::string& root);
    void events_tick();

    // The leader (appleader.cpp): a key (editor.leader, Space unless set)
    // that opens a menu of every command by mnemonic, and what can follow
    // Vim's own prefixes once they have waited.
    struct LeaderUi;
    std::shared_ptr<LeaderUi> leader_;
    bool leader_open() const;
    bool leader_ready();
    void leader_begin();
    void leader_end();
    void leader_take(const std::string& key);
    bool leader_text(const char* text);
    bool leader_key(const SDL_KeyboardEvent& k);
    void leader_press(const std::string& keys);  // (tests, screenshots)
    void leader_buffers();
    std::string leader_dump(bool want_box = false);
    std::string leader_check();
    int leader_wait_ms() const;
    void leader_layout(int w, int h, FrameDesc& fd);
    void leader_toggle();  // the menu opened (or shut) whatever the mode: its chord, the toolbar's button
    bool leader_mouse_down(const SDL_MouseButtonEvent& b);  // a click on its card (or off it, which shuts it)
    bool leader_mouse_motion(const SDL_MouseMotionEvent& m);
    bool leader_click(const std::string& key);  // (the tests) a click on the card's row for that key, as the mouse would
    bool command_exists(std::string_view title) const;
    bool command_builtin(std::string_view title) const;  // (one of blit's own, not a plugin's)

private:
    std::string command_keys(std::string_view title, size_t which = 0);  // its first chord (or its `which`th, else its last), as macOS writes it ("" if none)
public:
    std::string command_keys_now(std::string_view title);  // the first of its chords that works where the keyboard is now (not Vim's here), as the hints write it
private:

    // Scripts in Lua (applua.cpp): init.lua, plugins, and what they set up.
public:
    struct ScriptUi;  // (named outside: the plugins' helpers in appplugin.cpp)
    struct DesktopUi;  // (and the system's dialogs' answers, on SDL's thread: appdesktop.cpp)
    // The command menu's keys of the plugins' (blit.menu), for appleader.cpp.
    struct ScriptMenuKey {
        std::string keys, label, command, vim;
        bool group = false, fn = false;
    };
    std::vector<ScriptMenuKey> script_menu_keys() const;
    u64 script_menu_gen() const;
    void script_menu_run(const std::string& keys);
    // The command menu's own tree (appleader.cpp), in the order it is
    // written, for the menu bar: each key path, its words, and the command
    // it runs (none: a group, or Vim's keys, or a function of blit's).
    struct CommandLeaf {
        std::string keys, label, command;
        bool group = false;
    };
    static std::vector<CommandLeaf> command_tree();
    // Whether a command is offered where the keyboard is now: the wave
    // tab's only with one in front, a terminal's in a terminal, a cell's in
    // a notebook or a language with cells (as the command search lists them).
    bool command_here(std::string_view title) const;
    void comment_lines();  // Cmd+/: the selection's lines (or the cursor's) commented, or no longer
    // What each command needs to be offered (one "when" for each, set in
    // appcommands.cpp's table and used by the command search, the command
    // menu and the menu bar alike): a kind of target or code the project
    // has (lab_allows), and a kind of tab in front or open (command_here).
    // A command offered nowhere still runs from its keys and by its name.
    enum CommandNeed : u32 {
        kNeedFpga = 1u << 0,    // an FPGA project (constraints, Vivado), or an .xdc or HDL file open
        kNeedHdl = 1u << 1,     // HDL sources, an FPGA project, or waves open
        kNeedMcu = 1u << 2,     // a microcontroller's sources: STM32, ESP32, RP2040, nRF or another Cortex-M
        kNeedEsp = 1u << 3,     // an ESP-IDF project
        kNeedStm = 1u << 4,     // an STM32 project (its device header, a CubeMX .ioc)
        kNeedGpu = 1u << 5,     // GPU kernels (HIP, CUDA)
        kNeedReady = 1u << 6,   // (with those: the target's tools here, to act on it: flash, program)
        kNeedMatlab = 1u << 7,  // MATLAB code (.m, .mlx, .slx) in the project or in front
        kNeedHls = 1u << 20,    // a Vitis HLS project (hls_config.cfg, hls.app), or an FPGA project
        kNeedProject = kNeedFpga | kNeedHdl | kNeedMcu | kNeedEsp | kNeedStm | kNeedGpu | kNeedMatlab | kNeedHls,
        kNeedWaves = 1u << 8,    // waves in front
        kNeedTerm = 1u << 9,     // a terminal in front
        kNeedCells = 1u << 10,   // a notebook, or a language with "# %%" cells, in front
        kNeedPdf = 1u << 11,     // a PDF in front
        kNeedHex = 1u << 12,     // a hex view in front
        kNeedJson = 1u << 13,    // a JSON file in front
        kNeedDb = 1u << 14,      // a database's tables in front
        kNeedCsv = 1u << 15,     // a CSV or TSV file in front (as a table or as text)
        kNeedPicture = 1u << 16, // a picture in front
        kNeedSerial = 1u << 17,  // a serial port's tab open
        kNeedStream = 1u << 18,  // a serial port's or an RTT channel's tab open
        kNeedText = 1u << 19,    // a tab with text of its own in front (not a terminal, a picture, a PDF ...)
    };
    u32 command_needs(std::string_view title) const;  // (0: offered wherever; a plugin's too)
    std::string command_keys_set(std::string_view title, const std::vector<std::string>* chords);  // init.lua's blit.keys (nullptr: none); "" or what was wrong
    void command_keys_reset();  // every command's keys blit's own again (init.lua read again)
    u32 lab_have(bool ready) const;                   // the project's needs met now (all of them until it is looked through)
    u32 front_have() const;                           // the front's needs met now
    bool command_offered(std::string_view title) const;  // lab_allows and command_here: what the menus list
    std::string command_needs_check() const;             // (tests) the table's titles that are no command
    u32 command_id(std::string_view title) const;  // its place in the list (~0u: none)
    size_t command_count() const;
    const std::string& command_title(size_t id) const;
private:
    friend struct ScriptApi;
    // Right-click menus (appplugin.cpp): one at a time, over everything.
    // An item without a label is a rule between the ones on either side.
    struct ContextItem {
        std::string label, keys;
        std::function<void()> run;
    };
    struct ContextMenu;
    std::shared_ptr<ContextMenu> context_;
    // What a plugin's item is told of where the menu was opened (a table of
    // these): a buffer, a line, a path.
    using ContextField = std::pair<std::string, std::variant<std::string, i64, bool>>;
    void context_open(std::string where, int x, int y, std::vector<ContextItem> items);  // x, y: the window's pixels
    void context_close(std::string_view where = {});  // (only if it is that one's: "" any)
    bool context_is(std::string_view where) const;
    bool context_key(const SDL_KeyboardEvent& k);
    bool context_mouse_down(const SDL_MouseButtonEvent& b);
    bool context_mouse_motion(const SDL_MouseMotionEvent& m);
    void context_layout(int w, int h, FrameDesc& fd);
    std::string context_dump() const;  // (tests) "menu WHERE: item | item (keys) | >chosen", or "no menu"
    bool context_pick(std::string_view label);  // (tests) the item with that label run, as a click would
    void editor_context(float mx, float my);     // the editor's: at the mouse (as SDL gives it)
    bool context_text_ = false;                  // (the text of a key the menu took: not typed)
    // What a plugin shows beside a file in the tree (blit.tree.decorate).
    struct ScriptTreeDeco {
        std::string text, owner;
        u32 ink = 0, name_ink = 0;
        bool name = false;  // whether name_ink is the name's
    };
    // A plugin's document (blit.doc.new): in a tab of the split in front
    // ("tab"), a split to the right or below ("right", "below"), or the dock
    // along the bottom with the terminals ("bottom"). Its id, 0 if not made.
    // The plugins' completion and hover sources (appplugin.cpp): whether any
    // is for the file in front, and asked (`anchor`: the word's start).
    bool script_sources(bool hover) const;
    void script_complete_ask(u64 anchor);
    void script_hover_ask(u64 off, u64 w0, u64 w1, bool mouse);
    u64 script_doc_open(const std::string& title, std::string_view text, bool read_only, std::string_view where, const std::string& lang, bool focus);
    bool script_doc_show(u64 id, bool focus);
    const ScriptTreeDeco* script_tree_deco(const std::string& path) const;
    u64 script_tree_gen() const;
    // The plugins' items for a menu (blit.menu.context), those whose `when` says so.
    std::vector<ContextItem> script_context(std::string_view where, std::vector<ContextField> ctx);
    bool script_ensure();  // a Lua state, made now if there is none (for :lua)
    void script_start();   // at startup: init.lua and the plugins, if there are any
    void script_started(bool fresh);
    void script_shutdown();
    void script_restart();
    void script_stop();    // at the end: VimLeavePre, then everything goes
    // (budget_ms: a shorter time than script.timeout_ms for this call, one
    // on the way of typing: script.input_timeout_ms. 0: the usual.)
    bool script_call(int nargs, int nres, const char* what, float budget_ms = 0);
    // A handler's, a timer's or a source's call counted (`fails`: its
    // failures in a row): true when it has failed often enough to be
    // turned off now (said); a plugin whose functions keep failing is
    // unloaded.
    bool script_strike(bool ok, u32& fails, const std::string& owner, const std::string& what);
    bool script_source_call(int nargs, int nres, const char* what, const std::string& id);  // a completion or hover source's (appplugin.cpp)
    bool script_file(const std::string& path);
    bool script_string(std::string_view code, const char* name);
    bool script_api(const char* name);
    bool script_lib(const char* table, const char* name);  // blit[table][name], a function, on the stack
    void script_plugins();
    void plugin_load(const std::string& name);
    void script_run_dir(const std::string& dir);
    bool script_has_command(std::string_view name) const;  // a script's :Name
    // Plugins taken out and run again alone, everything they made going
    // with them (appplugin.cpp).
    bool plugin_load_dir(const std::string& name, const std::string& dir, bool by_path);
    void plugin_teardown(const std::string& owner);
    bool plugin_reload(const std::string& name, bool announce = true);  // now, or once no script runs
    bool plugin_unload(const std::string& name);
    void plugin_pending();             // the reloads asked for while a script ran
    bool plugin_check_disk();          // plugins whose files changed on disk: run again
    std::string plugin_of_path(const std::string& path) const;  // the loaded plugin a file is in ("" none)
    void plugin_commands();            // :PlugReload, :PlugUnload, :PlugLoad
    void plugin_choose(int what);      // a picker of the plugins: 0 reload, 1 unload
    // A plugin's panels, toolbar buttons, status items and menu keys (appplugin.cpp).
    u32 script_panel_count(bool right) const;               // the panels on that side
    std::string script_panel_id(bool right, u32 i) const;   // the i-th of them
    std::string script_panel_title(const std::string& id) const;
    std::string script_panel_icon(const std::string& id) const;
    std::string script_panel_badge(const std::string& id, u32* ink) const;
    bool script_panel_show(const std::string& id, bool focus);
    bool script_panel_hide(const std::string& id);
    bool script_panel_shown(const std::string& id) const;
    struct ScriptIcon {
        u32 row, col;
        int icon;  // (UiIcon)
        u32 ink;
    };
    // Its cells; with `icons` (the studio frame's), the rows' icons to draw over them, two columns each.
    void script_panel_draw(const std::string& id, struct TextBox& box, bool focused, std::vector<ScriptIcon>* icons = nullptr);
    bool script_panel_key(const std::string& id, const SDL_KeyboardEvent& k);
    void script_panel_click(const std::string& id, int row, int col, const SDL_MouseButtonEvent& b);
    void script_panel_act(const std::string& id, int action);   // a header button
    u32 script_panel_actions(const std::string& id, std::vector<std::pair<std::string, std::string>>* out) const;  // (icon, tip) each
    void script_panel_render(const std::string& id, bool force);  // render() called, if it has one and is due
    void script_panel_call(const std::string& id, int which, u32 row);  // 0 open, 1 select, 2 menu
    void script_theme_seen();     // ColorScheme, when the theme in use is another
    void script_panels_seen();    // PanelShow and PanelHide for the panels whose showing changed
    u64 script_panels_gen() const;
    void script_toolbar_click(u32 i);
    void script_status_click(const std::string& id);
    std::string script_panel_dump(const std::string& id);
    std::string script_ui_dump();  // (tests) the panels, toolbar, status items and menu keys
    void plugin_stop(const std::string& name);
    bool plugin_load_named(const std::string& what, const std::string& as, std::string* err);  // by its name in plugins/, or its folder
    bool script_panel_text(const std::string& id, std::string_view text);
    void script_panel_pick(const std::string& id, u32 row, int how);  // a row clicked: 0 chosen, 1 opened, 2 its menu
    // The side panel's tab of a plugin's (apppanel.cpp), and the right strip's tool window (appright.cpp).
    std::vector<std::pair<u32, std::string>> panel_tab_list() const;  // every tab: built-in ones, then the plugins' (with their ids)
    void panel_open_script(const std::string& id, bool focus);
    void panel_close_script(const std::string& id, bool hide);  // to Files; hide: the panel shuts too
    bool panel_script_showing(const std::string& id) const;
    void right_show_script(const std::string& id);
    void right_focus(bool on);
    struct ScriptButton {
        std::string icon, text, tip;
        u32 ink = 0;
        bool lit = false, enabled = true;
    };
    std::vector<ScriptButton> script_buttons() const;
    struct ScriptStatus {
        std::string id, text;
        u32 ink = 0, style = 0;
        bool left = false;
        int priority = 4;
        bool clickable = false;
    };
    std::vector<ScriptStatus> script_status_items() const;
    u64 script_status_gen() const;
    void script_run(std::vector<std::string> argv, std::string cwd, std::function<void(int, const std::string&, const std::string&)> done);
    void plug_install();
    void plug_update();
    void plug_list();
    void plug_restore();
    std::string plug_lock_path() const;  // plugins.lock, beside init.lua
    void plug_lock(const std::string& name, const std::string& url, const std::string& dir, std::function<void(const std::string&)> then);
    std::string script_set(const std::string& key, const std::string& value, const std::string& from);
    void script_set_command(const std::string& arg, bool local = false);
    bool set_complete(int by);  // Tab (1) or Shift+Tab (-1) on a ":set" command line
    // Choose a theme: every one tried as the choice comes to it, Esc puts
    // the one there was back, Enter writes it into init.lua (in its tab,
    // not saved) for the system's appearance, light or dark.
    void theme_choose();
    void theme_write(bool dark, const std::string& name);
    // 0 information, 1 a warning, 2 an error; `detail` (a traceback) goes to :messages and the standard error, not the box.
    void notify(const std::string& text, int level = 0, const std::string& detail = {});
    void notify_act(const std::string& text, int level, const std::string& action, std::function<void()> act);  // (a message with a button)
    void unnotify_starting(const std::string& start);  // (the messages on show that start so)
    void unnotify(const std::string& text);  // (a note of what was under way taken down once it is done)
    void keep_message(const std::string& text, int level = 0);
    bool message_said(const std::string& text) const;  // (the tests: a line :messages lists has text in it)
    char script_mode_char() const;
    bool script_key(const SDL_KeyboardEvent& k);
    bool script_context_key(const SDL_KeyboardEvent& k);  // (a mapping of the panel's, the terminal's ... context)
    std::string key_context() const;                      // what has the keyboard, as a mapping's context names it
    bool script_text(const char* text);
    void script_dropped(const char* text);
    std::string script_pending_keys() const;
    bool script_take(ScriptKey p);
    bool script_match(bool late);
    void script_replay(const ScriptKey& p);
    void script_run_map(const Keymaps::Map& m);
    bool script_feed(std::string_view notation, bool remap, std::string* err);
    void typed_text(const char* text);  // typed text, wherever it goes
    void on_text(const char* text);     // typed text into the document
    void script_mask();
    std::string doc_language(const Doc& d) const;
    void script_event(u32 event, u64 doc, std::string file = {}, std::string match = {});
    void script_git_status(const std::string& root, const std::string& branch);  // git's status read again: the GitStatus handlers
    void script_lsp_answers();  // blit.lsp.request's answers come: each to its function
    void script_fire(u32 event, u64 doc, const std::string& file, const std::string& match, int data = 0);
    bool script_write(bool after, u64 doc);  // false: the document went meanwhile
    void script_opened(u64 doc, bool fresh);
    void script_filetype(u64 doc);  // its language was chosen: FileType again
    void script_closed(const Doc& d);
    void script_focus(bool gained);
    void script_saved(const std::string& path);
    void script_dir(const std::string& dir);
    void script_ex(const VimRequest& q);
    void script_chose(bool chosen, int index, const std::string& typed);
    void script_tick();
    void script_tick_queue();
    void script_watch();
    void script_expire();
    int script_wait_ms() const;
    void script_jobs();
    void script_system_done(const std::string& owner, const std::string& program, bool show, int code, std::string_view out, std::string_view err);
    void script_close_floats();
    void script_replace(Doc& d, u64 start, u64 end, std::string_view text);
    void script_group(Doc& d);
    void script_layout(int w, int h, FrameDesc& fd);
    std::string script_dump();
    bool script_busy() const;  // programs running, timers waiting (not ones that repeat), keys held
    void apply_config(Config next);
    std::shared_ptr<ScriptUi> script_;  // null until there is a script (or a message)
    // (Whether init has set blit's own environment (PYTHONPATH, MATLABPATH,
    // ...): until then the plugins' programs wait to start, Jobs::hold.)
    bool env_settled_ = false;
    std::vector<ConfigSetting> script_settings_;  // made on top of the settings file's
    // The project's own Lua file (<working folder>/.blit/init.lua), run when
    // the working folder becomes its project's; its settings, over
    // init.lua's while it is (taken away when another folder is).
    std::string project_lua_;
    std::shared_ptr<DocLibrary> library_;
    std::vector<ConfigSetting> project_settings_;
    bool project_running_ = false;
    void project_script(const std::string& dir);
    std::vector<ConfigSetting> all_settings() const;
    std::string setting_from(const std::string& key) const;  // where a setting was last set ("init.lua:12", ".blit/init.lua:3"); "" if by none
    bool script_keys_ = false;       // some mapping is set, or keys are held for one: every key is looked at
    bool script_drop_text_ = false;  // a press was taken by a mapping: the text it types goes with it
    bool script_modes_ = false;      // some handler is for a change of mode: each one is noted as Vim makes it
    void script_mode_seen();
    std::string script_status_;      // what a script put at the right of the bottom line
    std::string panel_script_id_;    // the side panel's tab of a plugin's on show (its tab is kTabCount then)
    std::string right_script_id_;    // the right strip's tool window of a plugin's on show (right_tool() is kRightScript)

    // Benchmarks and screenshots (appbench.cpp): Debug builds only.
    int run_bench();
    int run_shot();
    bool drive_begin();  // (the tests: what blit prints taken from the start, appdrive.cpp)
    int run_drive();              // --drive: commands from stdin, answers on stdout (appdrive.cpp)
    std::string state_json();     // the state the driver's "state" answers: panes, tabs, busy
    std::string term_state_json(const Doc& d);  // (appterm.cpp) a terminal tab's size and rows, as members
    u64 script_clock_ns_ = 0;     // the scripts' stopwatch (clock, lap, within): kept from one run to the next
    void run_script(const char* script);
    friend struct Bench;

    static bool SDLCALL event_watch(void* self, SDL_Event* e);

    Options opt_;
    SDL_Window* win_ = nullptr;
    std::unique_ptr<Renderer> gpu_;  // (held by pointer, as Lsp, Git, Vim and GrammarInstaller are: app.hpp need not include their headers)
    std::shared_ptr<Pictures> pictures_;  // (after gpu_: its reader stops first)
    std::shared_ptr<Pdfs> pdfs_;  // (after gpu_ too)
    std::shared_ptr<Tables> tables_;
    std::shared_ptr<Waves> waves_;  // (and this)
    std::shared_ptr<MdWorker> md_worker_;
    std::unique_ptr<Font> font_;
    // The fonts of the sizes zoomed splits have (appzoom.cpp), each with a
    // page of the renderer's atlas, and when each was last used.
    struct ZoomFont {
        float px = 0;
        std::unique_ptr<Font> font;
        u64 used_ns = 0;
    };
    std::vector<ZoomFont> zoom_fonts_;
    u64 zoom_tick_ns_ = 0;
    // The splits of the window, how they are arranged, and the one with
    // the keyboard. There is always at least one, and every one has at
    // least one file. (lsp_ is declared after them: it must let go of a
    // document's text before the document goes.)
    std::vector<std::unique_ptr<Pane>> panes_;
    std::unique_ptr<SplitNode> split_;
    std::shared_ptr<TermDock> dock_;  // (after panes_: a hidden terminals' split goes first)
    std::shared_ptr<Terms> terms_;    // (made the first time)
    Pane* pane_ = nullptr;
    u64 next_doc_id_ = 1, next_pane_id_ = 1;
    std::unique_ptr<Lsp> lsp_;
    Doc* lsp_doc_ = nullptr;  // the document the language server is following, if any
    u64 lsp_marks_gen_ = 0;   // counts up whenever lsp_gutter()'s marks may have changed
    std::unique_ptr<Git> git_;  // (after the documents too: its worker reads their text)
    std::shared_ptr<GitUi> gitui_;
    std::unique_ptr<Vim> vim_;  // modal editing, for the document in front
    u64 vim_doc_ = 0;         // which document that was when Vim last looked
    u64 vim_pane_ = 0;        // and in which split (a file two splits show: its selection is drawn in that one)
    std::shared_ptr<VimUi> vimui_;
    std::shared_ptr<StatusUi> status_;
    std::shared_ptr<StartUi> start_;
    std::shared_ptr<Commands> commands_;
    bool command_sending_ = false;  // a command's keys sent by the command search: the editor's, never Vim's
    std::shared_ptr<DebugUi> debugui_;
    std::shared_ptr<BuildUi> buildui_;
    std::shared_ptr<ValidUsage> validusage_;  // (made the first time a statement is asked for)
    std::shared_ptr<TestUi> testui_;
    std::shared_ptr<PyUi> pyui_;  // (made the first time a folder's Python is asked for)
    std::shared_ptr<MatlabUi> matlabui_;  // (made on the first frame)
    // The probe and port picker (appprobe.cpp, probes.hpp): the USB devices
    // here (or on the project's machine) listed on a worker, and the one
    // chosen written into the run configuration's board.
    struct ProbeUi;
    std::shared_ptr<ProbeUi> probeui_;  // (made the first time)
    void probe_choose(std::function<void()> after = {});  // (after: once the board is written, as Flash with none asks)
    void probe_sync();
    void probe_take(const std::string& root, const ProbeRow& row);
    void probe_settle();       // (the tests: the listing waited for)
    std::string probe_dump();  // (the tests: the last listing's rows)
    // Flashing the board, and programming an FPGA (appflash.cpp, flash.hpp):
    // its image found and hashed on a worker, then the tool run as a task;
    // the image each board was last flashed with, for "only if changed".
    struct FlashUi;
    std::shared_ptr<FlashUi> flashui_;  // (made the first time)
    // (then: what waits for it, told whether it went well or was not needed;
    // config: a finder's Flash task, whose firmware it flashes: firmware_board)
    void flash_board(FlashMode mode, bool force, std::function<void(bool)> then = {}, const BuildTask* config = nullptr);
    bool flash_busy() const;  // an image being found, or a flash running
    void flash_sync();
    void flash_ended(u64 doc, bool well, const std::string& kind);  // a run has ended (well: it exited 0, was not stopped, and said no failure; kind: its task's)
    void flash_forget();  // the chip was written by something else (an erase, a debugger's load): what blit flashed last is not known to be there
    bool flash_settle();                   // (the tests: the build first, and the image found, waited for; false: not at its limit)
    std::string flash_dump();              // (the tests: the board's flash object as read)
    // ESP-IDF's and PlatformIO's tasks that are blit's own (appfirmware.cpp:
    // build.hpp's BuildTask::action): Flash, through flash_board, and
    // Monitor, the board's serial port in a serial tab (with no port known,
    // the one plugged in that its chip could be on, or a choice of them).
    // Their firmware is on the board of the run configuration that has one,
    // if one does, with what that board does not say from the finder's.
    struct FirmwareUi;
    std::shared_ptr<FirmwareUi> firmwareui_;  // (made the first time)
    BuildTask firmware_board(const BuildTask& task);
    void firmware_monitor(const BuildTask& task);
    void firmware_sync();
    void firmware_settle();  // (the tests: the ports listed, waited for)
    // A finder's task run on the board by its own tool (PlatformIO's upload):
    // the serial tabs let go of for it given back once its run has ended
    // (doc: its run's terminal).
    void firmware_holding(u64 doc);
    void firmware_ended(u64 doc);
    // Simulation runs (appsim.cpp, simrun.hpp): as one ends, the dump it
    // wrote found on a worker and opened in the wave tab (or read again);
    // "Open the last run's waves".
    struct SimUi;
    std::shared_ptr<SimUi> simui_;  // (made the first time)
    void sim_ended(u64 term, const std::string& dir, const std::string& cmd, i64 started);
    void sim_sync();
    void sim_last_waves();
    bool sim_busy() const;
    // What an FPGA build came to (appfpgaresults.cpp, fpgaresults.hpp): its
    // reports and output read as it ends, on a worker; in words on its
    // task's row, and "Show the run's results" as a page of the Docs tab,
    // each set against the task's run before (kept in blit's cache).
    struct FpgaUi;
    std::shared_ptr<FpgaUi> fpgaui_;  // (made the first time)
    // The Tcl console (apptcl.cpp, tclsession.hpp): a tool's Tcl shell kept
    // running in the project's folder, and its tab.
    struct TclUi;
    std::shared_ptr<TclUi> tclui_;
    void tcl_open();
    void tcl_start(size_t which);
    void tcl_open_checkpoint();
    void tcl_tab();
    void tcl_fill(bool to_input);
    void tcl_line();
    u64 tcl_send(const std::string& cmd, std::function<void(const TclEvent&)> quiet = {});
    void tcl_enter();
    void tcl_command(const std::string& cmd);
    void tcl_sync();
    std::map<std::string, i64> tcl_reports(const std::string& dir);
    void tcl_reports_taken(const std::string& cmd, const std::string& output);
    void tcl_object_go(const std::string& name, const std::string& kind);
    void tcl_complete();
    bool tcl_doc(const Doc& d) const;
    bool tcl_key(const SDL_KeyboardEvent& k);
    bool tcl_text(const char* text);
    void tcl_send_lines();
    void tcl_end();
    bool tcl_busy() const;
    int tcl_wait_ms() const;  // (till the running command's time on show is a second on)
    std::string tcl_dump() const;
    bool tcl_warm(const std::string& dir, const std::string& command, std::vector<std::string>* path_before, std::vector<std::string>* env);
    void tcl_warm_take();
    // The Pins tab (apppins.cpp, pins.hpp): the top's ports and what the
    // constraint files set for them, the checks, the package's balls.
    struct PinsUi;
    std::shared_ptr<PinsUi> pinsui_;
    void pins_show();
    bool pins_prepare(std::string* why);
    void pins_saved(const std::string& path);  // (a constraint file opened or saved: the checks again)
    // An XDC file's names and the RTL (apppins.cpp): the top's port at an
    // offset (its hover's lines, its place), gd to it, its completions.
    const HdlModule* xdc_top(std::shared_ptr<const HdlIndex>* keep);
    bool xdc_port_info(u64 off, std::vector<std::string>* lines, HdlPlace* at);
    bool xdc_goto_port(bool say);
    void xdc_items(std::vector<CompletionItem>* out);
    void pins_read_all();
    void pins_fill(i64 line);
    bool pins_ball_here(u32* row, u32* col);
    void pins_info();
    bool pins_doc(const Doc& d) const;
    void pins_assign_here(std::string pin, std::string port = {}, bool asked = false);  // (by value: the package it names is read again inside; port: the one chosen; asked: put there even if another is on it)
    bool pins_key(const SDL_KeyboardEvent& k);
    bool pins_mouse_up();  // (a port's row dragged onto a ball or a board's element)
    const PinCell* pins_cell_at(u64 off);
    void pins_from_vivado();
    void pins_fetch(const std::string& part);  // a 7-series part's pins from prjxray-db
    bool pins_busy() const;
    std::string pintab_dump();
    bool tcl_vivado();  // (apptcl.cpp) Vivado's Tcl session, started if it is not running: false if it could not be
    bool tcl_vivado_running() const;  // (apptcl.cpp) a Vivado session runs here
    // Vivado's messages (appfpgamsg.cpp): explained, and hidden by the project's rules.
    u32 fpga_hide(std::vector<BuildProblem>* found);
    const BuildProblem* fpga_problem_here();
    void fpga_explain(bool all);
    void fpga_hide_picked();
    void fpga_rules_tcl();
    u64 fpga_msg_tab_ = 0;
    // The ILA tab (appila.cpp, ila.hpp): an ILA in the FPGA on the board,
    // through Vivado's Tcl session: its probes' trigger, arm and capture.
    struct IlaUi;
    std::shared_ptr<IlaUi> ilaui_;
    void ila_show(bool vio = false);
    void hls_step(int which);  // (HlsStep: 0 C simulation, 1 synthesis, 2 co-simulation)
    void hls_show();
    void hls_show_in(const std::string& dir);
    void ila_read(bool connect);
    void ila_set(const std::string& tcl);
    void ila_capture(bool now);
    void ila_program();
    void ila_fill(i64 line);
    bool ila_doc(const Doc& d) const;
    int ila_wait_ms() const;
    void ila_tick();
    bool ila_key(const SDL_KeyboardEvent& k);
    bool ila_busy() const;
    std::string ila_dump();
    // The Timing tab (apptiming.cpp, timingpaths.hpp): the worst paths of
    // the report in front, else of the last FPGA build.
    struct TimingUi;
    std::shared_ptr<TimingUi> timingui_;
    void timing_show();
    void timing_set(std::vector<TimingPath> paths, const std::string& source, const std::string& dir, bool from_run);
    void timing_run_ended();
    void timing_fill(i64 line);
    bool timing_doc(const Doc& d) const;
    void timing_go(i32 path, i32 hop);
    void timing_waves(i32 path, i32 hop);
    void timing_schematic(i32 path, i32 hop);
    bool timing_key(const SDL_KeyboardEvent& k);
    std::string timing_dump();
    bool fpga_paths(std::vector<TimingPath>* paths, std::string* name, std::string* dir) const;  // (the last FPGA build's, the Run button's task's first)
    void fpga_ended(u64 term, const std::string& key, const std::string& name, const std::string& dir, i64 started, u32 errors, u32 warnings);
    void fpga_sync();
    void fpga_show_results();
    void fpga_picture(bool routed);
    bool fpga_busy() const;
    u64 test_gen_ = 1;  // counts up whenever what the Tests tab shows may have changed
    BuildCounts build_counts_;  // what the Build tab, the Run button and the status bar draw from (builds.hpp)
    u64 debug_gen_ = 1;  // counts up whenever breakpoints, the Debug tab or the stopped line may have changed
    std::shared_ptr<ProfUi> profui_;  // (before remote_: a recording on another machine ends when its connection does)
    u64 prof_gen_ = 1;                // counts up whenever what the Profile tab shows may have changed
    bool term_drop_text_ = false;     // the text a key sent to a terminal as itself also brings is not typed again
    std::string asked_;               // (scripted runs: the last question there was nobody to ask, for the tests)
    std::string asked_default_;       // (and the button Return would have pressed)
    bool answer_save_ = false;        // (and closing or quitting with changes answered Save there, not Don't Save)
    bool answer_keep_ = false;        // (and quitting with jobs on other machines answered Keep Running there, not End Them)
    std::shared_ptr<RemoteUi> remote_;
    struct InstallUi;
    std::shared_ptr<InstallUi> install_;
    // Saving as root (appdesktop.cpp): the file in front written by pkexec,
    // sudo or a Mac's administrator prompt, on a thread; and the system's
    // own dialogs for opening and saving (files.native_dialogs).
    std::shared_ptr<DesktopUi> desktop_;
    void save_sudo();
    void sudo_done();  // (Wake::kDesktop)
    bool native_dialog(int mode);  // (kFindOpen, kFindFolder, kFindSave for the document in front: false if blit's box is to ask)
    void dialogs_done();
    bool sudo_busy() const;
    bool save_denied(const Doc& d);  // (a save refused for want of permission: saving as root offered)
    // An input method's text being composed (fcitx5, IBus; appdesktop.cpp):
    // drawn where it goes, underlined, at the cursor of the text or the
    // terminal that has the keyboard, and the system told where that is so
    // that its list of candidates opens there.
    std::string ime_text_;           // (empty: nothing being composed)
    i32 ime_start_ = 0, ime_len_ = 0;  // (the part the method has chosen, in characters)
    int ime_px_[3] = {-1, -1, 0};    // the text's cursor as laid out this frame: x, y, height (px); -1: none
    SDL_Rect ime_area_{-1, -1, 0, 0};  // where the system was last told it is (points)
    std::vector<u32> ime_cells_;     // (its cells, as drawn this frame)
    void ime_edit(const SDL_TextEditingEvent& e);
    static SDL_KeyboardEvent latin_key(const SDL_KeyboardEvent& k);
    // The desktop's own settings (appdesktop.cpp): whether it asks for less
    // motion (GNOME's enable-animations off, KDE's animation speed 0, a Mac's
    // Reduce motion), looked at on a thread as blit starts and comes to the
    // front; look.reduce_motion says whether that counts.
    std::atomic<int> system_motion_{-1};  // 1: reduced; 0: not; -1: not known yet
    std::atomic<bool> motion_probing_{false};
    std::jthread motion_probe_;
    void desktop_probe();
    void doctor();                 // blit --doctor's report, after --info's
    void wayland_frames_check();   // (before SDL starts: XWayland where Wayland would give the window no frame, GNOME without libdecor)
    std::string doctor_display_;   // (why the display's own driver could not start, if it could not)
    void desktop_sync();  // (each frame: what the settings say put where the rest of blit reads it)
    bool motion_reduced() const { return cfg_.reduce_motion == "on" || (cfg_.reduce_motion == "system" && system_motion_.load(std::memory_order_relaxed) == 1); }
    bool animations_on() const { return cfg_.look_animations && !motion_reduced(); }
    void ime_layout(FrameDesc& fd);
    std::string ime_dump() const;  // (tests)
    struct CompareUi;
    std::shared_ptr<CompareUi> compare_;
    struct HdlUi;
    std::shared_ptr<HdlUi> hdl_;
    // A C or C++ source clangd has without a compile command for it: said
    // once (applsp.cpp).
    void definition_missing();  // the server found none: the syntax tree's in this file, else said (applsp.cpp)
    void lsp_restart();  // every server stopped and started again for the open files
    std::pair<u32, bool> format_indent();
    void lsp_tags(FrameDesc& fd);  // code not needed faded, deprecated code struck through (applsp.cpp)
    void lsp_source_action(const std::string& kind);  // "Organize imports", "Fix all in file": the server's action of that kind for the file, made
    void lsp_actions_on_save();  // lsp.code_actions_on_save's kinds, made before the file in front is written  // the file in front's indentation for a server's formatting: a level's columns, and whether in spaces
    void lsp_restart_one();  // the front file's server (or the one it went without) started again
    void lsp_restart_server(const std::string& shown, const std::string& root);  // that one, by name and project
    void lsp_down_choose();  // what to do about the front file's server that stopped (its status mark's click)
    void lsp_log();      // the front file's server's log, opened
    void lsp_log_of(const std::string& name);  // a server's log, by name, opened
    bool format_with_program();  // the file in front by its language's format.programs entry (false: none), waited for (2 s at most)
    bool format_program_spec(const Doc& d, struct EngineSpec* spec);
    void format_program_take(Doc& d, const struct EngineExit& ex, std::string out, const std::string& err, const std::string& program, const std::string& host);
    bool format_soon(bool then_save, bool changed_only);  // the same off the main thread, then saved if asked (false: no program)
    bool formatting(u64 doc) const;  // (its program is formatting it: the status bar says so)
    void save_key();                 // Cmd+S, :w: save(), formatted first without waiting (format_soon)
    std::map<u64, bool> formatting_;  // (the documents format_soon is formatting: saved once it has, or not)
    bool format_saving_ = false;     // (a save of a document format_soon has formatted: not formatted again)
    // Formatting of only the lines changed since the last commit (the
    // command, and format.changed_lines on save): the formatter's text put
    // in only where it touches those (false: the file has no committed
    // version, all of it is new, and the whole of it is taken).
    void format_changed();
    bool format_only_changed(Doc& d, const std::string& formatted);
    bool format_changed_ = false;  // (the format asked for is of those lines)
    // C and C++ tools' results read on workers, then put to use here
    // (appcpp.cpp): optimisation remarks, ... A job gives back what is to
    // be done with what it read (on the main thread, Wake::kCpp).
    struct CppWork;
    std::shared_ptr<CppWork> cpp_;
    void cpp_job(std::function<std::function<void(App&)>(std::stop_token)> job);
    void cpp_take();
    bool cpp_busy() const;
    void remarks_open(const std::string& path);  // "Read the optimisation remarks…": a file or a folder of them
    void remarks_pick();
    void coverage_pick();  // "Load coverage from a file…"
    void coverage_open(const std::string& path);
    void cdb_check(const std::string& path);
    void cdb_forget();
    void cdb_done();  // (Wake::kCdb)
    struct CdbUi;
    std::shared_ptr<CdbUi> cdb_;
    // Files on disk made, changed or taken away, for the servers that watch
    // them (workspace/didChangeWatchedFiles): the folders the watcher heard
    // compared with how they were, on a thread (applsp.cpp).
    void lsp_files_watch();  // (on Lsp::kWatchers) the servers' folders seen as they are
    void lsp_files_heard(const std::vector<std::string>& dirs, const std::vector<std::string>& trees);
    void lsp_files_done();  // (Wake::kLspFiles)
    struct FilesUi;
    std::shared_ptr<FilesUi> files_;
    u64 remote_gen_ = 0;      // counts up whenever a connection or a file on its way has news
    u64 git_gen_ = 1;         // counts up whenever what the Git tab shows may have changed
    u64 git_due_ns_ = 0;      // when to look again whether a blame is wanted (0: no need)
    std::unique_ptr<Assist> assist_;  // popups and squiggles; see applsp.cpp
    std::unique_ptr<GrammarInstaller> grammars_;
    std::shared_ptr<Side> side_;  // the side panel; see apppanel.cpp
    std::shared_ptr<Drag> drag_;  // a divider, tab, tab group or file being dragged; see appsplit.cpp
    u32 focus_view_ = 0;          // which of the frame's text views is the focused pane's
    float mouse_x_ = -1, mouse_y_ = -1;  // where the mouse was last seen, window coordinates
    Config cfg_;
    std::string init_path_;  // init.lua: the settings, mappings and the rest (it need not be there)
    Theme theme_{};

    float scale_ = 1;      // pixels per point of text
    float density_ = 1;    // pixels per window coordinate
    float pt_ = 13;
    int px_w_ = 0, px_h_ = 0;
    int pad_x_ = 0;

    bool animating_ = false;
    u64 last_step_ns_ = 0;
    u64 precise_until_ns_ = 0;

    // Frames are never drawn faster than the display shows them: this is
    // the display's refresh period, when the last frame began, and whether
    // the window system held that frame back itself (see frame()).
    u64 frame_period_ns_ = 0, last_frame_ns_ = 0;
    bool last_frame_paced_ = true;

    u64 frames_ = 0;
    bool running_ = true;
    bool dirty_ = true;
    bool find_open_ = false;  // the box that finds things is up (here, not in its own state: every key and every frame asks)
    bool dragging_ = false;
    bool dragging_thumb_ = false;
    bool text_press_ = false;  // the text area took the left-button press that is held
    u32 guide_inks_ = 0;  // how many colours the theme has for indent lines
    float text_gamma_ = 1;  // the code's glyph edges' weight (Font::set_gamma), as pick_theme works it out
    u64 theme_gen_ = 0;   // counts up each time pick_theme() sets the colours (for what is drawn from them and kept)
    bool quit_after_save_ = false;
    bool close_after_save_ = false;  // the tab whose new file is being named closes once it is saved
    bool saving_all_ = false;        // (Save all: a second file to ask about waits for the first's answer)
    std::vector<u64> save_waiting_;  // files whose save asks first, waiting for the box to be free (apphistory.cpp)
    u64 close_after_ask_ = 0;        // the tab that closes once its save's question is answered "Save over it"
    bool quit_after_ask_ = false;    // and quitting, once each file asked about is
    bool lsp_pending_ = false;  // start a language server after the next frame
    bool grammars_pending_ = false;  // and see whether a grammar should be fetched
    u64 grammars_gen_ = 0;           // counts up whenever a grammar has been installed (the status bar's "no colours")
    u32 popups_drawn_ = 0;

    bool title_modified_ = false;
    std::string title_path_ = "\x01";
    std::string title_root_, title_base_;  // the project folder it was set with; the one found for a file while the side panel has none
    std::string window_title();  // "render.cpp — blit (~/Dev/blit)"
    std::string window_title_of(const Pane& p);  // another window's: "render.cpp — blit"

    // Startup timeline (steady clock ns), for --bench startup.
    u64 t_sdl_ = 0, t_window_ = 0, t_gpu_ = 0, t_font_ = 0, t_file_ = 0;
    u64 t_script_ns_ = 0;  // how long init.lua and the plugins took

    // Files a later `blit` hands over, and folders dropped on the window
    // (appinstance.cpp).
    void instance_start();
    void instance_stop();
    void instance_remote_edits();
    void instance_take();         // (user event 21) the files handed over are opened
    void instance_check_waits();  // the askers whose tabs have all closed are told
    bool open_place(const OpenAsk& f);  // a file (at a line), or a folder to work in
    void install_command();       // `blit` on the PATH: a link to this program
    std::mutex instance_mu_;
    std::vector<InstanceAsk> instance_in_;     // handed over, not opened yet (under instance_mu_)
    std::vector<InstanceAsk> instance_waits_;  // opened; their askers wait for the tabs to close
    std::unique_ptr<InstanceServer> instance_;  // (declared after what it fills, so it goes first)
};

}  // namespace blit
