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
#include "appcore.hpp"
#include "actionrank.hpp"
#include "askhistory.hpp"
#include "build.hpp"
#include "buildscan.hpp"
#include "commandcheck.hpp"
#include "commanduse.hpp"
#include "config.hpp"
#include "openwhy.hpp"
#include "profilematch.hpp"
#include "workspacefile.hpp"
#include "doc.hpp"
#include "editor.hpp"
#include "folds.hpp"
#include "frame.hpp"
#include "framepace.hpp"
#include "font.hpp"
#include "fsio.hpp"
#include "githunk.hpp"
#include "hwgate.hpp"
#include "instance.hpp"
#include "keymap.hpp"
#include "keyshow.hpp"
#include "keymods.hpp"
#include "layouthistory.hpp"
#include "look.hpp"
#include "mainqueue.hpp"
#include "wake.hpp"
#include "project.hpp"
#include "redact.hpp"
#include "splittree.hpp"
#include "syntax.hpp"
#include "remotefiles.hpp"
#include "vimpattern.hpp"
#include "wrap.hpp"

struct lua_State;

namespace blit {

struct Chord;  // (appcommands.hpp)


enum class PaintPart : u8;
struct ComputeModel;
struct RemoteAsk;  // remote.hpp
struct HistoryEntry;  // history.hpp
struct RefSlot;       // refslot.hpp
struct TextBox;       // textbox.hpp
struct FileList;
struct HdlIndex;
struct StructLayout;  // hexrows.hpp
struct StructAbi;
struct HexLit;
class FilterFeature;
struct Svd;           // svd.hpp
class UlpFeature;
class SpiceFeature;
class BoardSimFeature;
class WokwiFeature;
class DevicesFeature;
class FarmFeature;
class DeviceDesk;
class ProfileFeature;
class AsmFeature;
class MutationFeature;
class KicadFeature;
class KicadProbeFeature;
class CxxLayoutFeature;
class DevicetreeFeature;
class HostLogicFeature;
class SimCompareFeature;
class CxxToolsFeature;
class CppDepthFeature;
class SlowBuildFeature;
class IncludeCostFeature;
class TestsFeature;
class ClangFeature;
class CmakeFeature;
class BazelFeature;
class SpackFeature;
class ProjFeature;
class SpellFeature;
class LibraryFeature;
class CiteFeature;
class ExportFeature;
class NoteNotebookFeature;
class HighlightFeature;
class CodeNotesFeature;
class NoteHealthFeature;
class NoteLinksFeature;
class NotePropsFeature;
class NoteQueriesFeature;
class NoteResultsFeature;
class NotesHereFeature;
class PictureLinkFeature;
class NoteLiveFeature;
class LiterateFeature;
class NoteRunFeature;
class RunbookFeature;
class CellPinsFeature;
class CellInputFeature;
class CellSliderFeature;
class NoteCardsFeature;
class NoteMoveFeature;
class NotePlanFeature;
class NoteTableFeature;
class NotesFeature;
class ReqTraceFeature;
class HexDiffFeature;
class ForwardFeature;
class KeptTermsFeature;
class KeptKernelsFeature;
struct KeptInfo;
class FpgaResultsFeature;
class AsicFlowFeature;
class FloorplanFeature;
class NetlistFeature;
class IocFeature;
class FpgaUseFeature;
class PowerActivityFeature;
class ContainersFeature;
class ThrowawayFeature;
class SlurmFeature;
class GiteaServer;
class GitHubServer;
class GitLabFeature;
class GpuDumpFeature;
class JsonTreeFeature;
class MessagesFeature;
class IlaFeature;
class AudioFeature;
class ShaderFeature;
class GraphicsFeature;
class HeapMapFeature;
class BinaryFeature;
class BusRegsFeature;
class TrigFeature;
class InsnFeature;
class WaveSaveFeature;
class WaveScriptFeature;
class DesignGraphFeature;
class CheckpointFeature;
class CosimFeature;
class SimDebugFeature;
class ProjectFilesFeature;
class ScriptDebugFeature;
class CellDebugFeature;
class CiFeature;
class FolderCompareFeature;
class BoardActionsFeature;
class ReportFeature;
class QemuFeature;
class MexFeature;
class McaFeature;
class SimFeature;
class LogFeature;
class DocsetsFeature;
class VhdlBenchFeature;
class IssuesFeature;
class ProbesFeature;
class ArchiveFeature;
class FwLibsFeature;
class BitFieldsFeature;
class NumberFeature;
class FloatsFeature;
class RvPlayFeature;
class ColourFeature;
class SymbolsFeature;
class ColumnsFeature;
class DatagenFeature;
struct TextChange;
class TransformFeature;
class PacksFeature;
class CaptureFeature;
class ValidUsageFeature;
class FuzzFeature;
class TestbenchFeature;
class RunsFeature;
class EncodingFeature;
class FpgaMsgFeature;
class SysviewFeature;
class DoctorFeature;
class FwImageFeature;
class VariantFeature;
class CmdBenchFeature;
class RecoveryFeature;
class ScratchFeature;
class PipelineFeature;
class BookmarksFeature;
class MacrosFeature;
class ScratchpadFeature;
class DocCommentFeature;
class ExitsFeature;
class ScriptMarksFeature;
class ScriptDocsFeature;
class IrFeature;
class IrGraphFeature;
class MemmapFeature;
class HandoffFeature;
class PassesFeature;
class ExpandFeature;
class ConceptFeature;
class SigSyncFeature;
class DataLayoutFeature;
class SpeedFeature;
class SqlFeature;
class NetPadFeature;
class EditorConfigFeature;
class PyEnvFeature;
class PyImportsFeature;
class RegexEnginesFeature;
class DevDocsFeature;
class OwnCrashFeature;
class CrashFeature;
class RtosFeature;
class StreamHealthFeature;
class PioFeature;
class RegsFeature;
class BramFeature;
class ArtifactsFeature;
class FlashLayoutFeature;
class ItraceFeature;
class ChipFeature;
class Ppk2Feature;
class PowerFeature;
class ScpiFeature;
class OscilloscopeFeature;
class RailsFeature;
class CanFeature;
class DeviceUpdateFeature;
class FlashDumpFeature;
class PacketsFeature;
class BusTimingFeature;
class ClockFeature;
class PinoutFeature;
class FlashWearFeature;
class BleFeature;
class KconfigFeature;
class StackFeature;
class FoldersFeature;
class LfsFeature;
class EspFeature;
class ContainerFeature;
class MatlabCheckupFeature;
class MatlabJobsFeature;
class MatlabToolsFeature;
class SyntaxDiffFeature;
class LibFuzzFeature;
class CozFeature;
class CountersFeature;
class OmniprobeFeature;
class GpuCheckFeature;
class GpuRaceFeature;
class CallOrderFeature;
class PyConsoleFeature;
class SlxFeature;
class CythonFeature;
class VulnsFeature;
class ArrayCmpFeature;
class PgoFeature;
class HlsFeature;
class GhActionsFeature;
class TrustZoneFeature;
class CxxModulesFeature;
class CompDefsFeature;
class TodosFeature;
class KanbanFeature;
class PyAsyncFeature;
class MisraFeature;
class RuleCheckFeature;
class MatlabCheckFeature;
class ContractsFeature;
class HdlPkgFeature;
class UsbDescFeature;
class SecretsFeature;
class ConfigSyncFeature;
class IrqShareFeature;
class FpgaGenFeature;
class PinsFeature;
class TclFeature;
class SvFeature;
class HdlFeature;
class PythonFeature;
class PyToolsFeature;
class ArchFeature;
class RefactorStepsFeature;
class PlotsFeature;
class MatlabFeature;
class MatlabCodeFeature;
class NotebookFeature;
class PrFeature;
class GitFeature;
class GitMoreFeature;
class GitAbsorbFeature;
class GitCloneFeature;
class GitRemotesFeature;
class GitMailFeature;
class RangeDiffFeature;
class CompareRunFeature;
class WorksetFeature;
class UpdateFeature;
class InstallFeature;
class MachineFeature;
class DiskFeature;
class PdfFeature;
class PcapFeature;
class TableFeature;
class InstanceFeature;
class ShareFeature;
class RemoteFeature;
class DiredFeature;
class RefactorFeature;
class HistoryFeature;
class DocsFeature;
class DocSearchFeature;
class DiagFeature;
class SerialFeature;
class FirmwareFeature;
class FlashFeature;
class HwScriptsFeature;
class RttFeature;
class EmbFeature;
class ImagesFeature;
class DiagramRunFeature;
class DiagramViewFeature;
class SysCanvasFeature;
class AxiComposeFeature;
class QueuesFeature;
class SpecFeature;
class SpecRunFeature;
class MarkdownFeature;
class LeaderFeature;
class DesktopFeature;
class LspFeature;
class DebugDataFeature;
class MpiFeature;
class MpiMapFeature;
class MpiValuesFeature;
class BundleFeature;
class PrecisionFeature;
class StepCheckFeature;
class DebugFeature;
class TermsFeature;
class FindFeature;
class SnippetsFeature;
class VimFeature;
struct FindBox;
struct ListPreview;  // (findbox.hpp)
class PluginsFeature;
class StudioFeature;
struct ScriptUi;
struct RecordLayout;
struct Remark;
class StackGraph;
struct Netlist;  // netlist.hpp
struct UsbDevice;    // probes.hpp
struct VcpkgPort;    // libraries.hpp
struct HdlModule;
struct HdlPlace;
struct PinnedCell;
struct SchView;
struct TclEvent;
struct MatlabSaid;  // (matlabsession.hpp)
struct TimingPath;
struct KcValue;
struct BoardAction;

bool is_file_list_path(std::string_view path);  // a Verilog file list (.f, verible.filelist)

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
    u64 goto_at = 0;               // 1-based column of that line for the cursor (0: its start)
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
    // blit --headless (appheadless.cpp): no window, no GPU, no event loop;
    // init.lua and the plugins, then --lua's script with its arguments, or
    // --lua-test's tests under the files and folders named.
    bool headless = false;
    bool lua_test = false;
    std::string lua_script;
    std::vector<std::string> lua_args;
    bool reference = false;  // what docs/generate.py writes the reference pages from (Debug builds only: appreference.cpp)
    // blit --notes [DIR]: the Notes window (App::notes_begin), for DIR ("":
    // notes.folder); `more` are the notes to open in it. alone: not handed
    // to one already open, nor taking what a later one hands over.
    bool notes = false, alone = false;
    std::string notes_dir;
};

// The Notes window's own list of what was opened lately, its sessions beside
// it: in notes/, beside the code windows' (`recent`: theirs) (appstart.cpp).
std::string recent_of_notes(const std::string& recent);

// A language's name as people write it: "C++" for "cpp", or what its
// grammar in `own` (the settings) names it (appstatus.cpp).
std::string language_name(const std::string& id, std::span<const GrammarSource> own = {});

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
enum class FsKind;     // a filesystem image's kind (fsimage.hpp)
struct EspPart;        // an ESP32 partition (espparts.hpp)
struct EspPart;         // a partition of an ESP32's table (espparts.hpp)
struct RebaseView;   // an interactive rebase's tab (appgit.cpp)
struct SettingsView;  // the settings screen's tab (appsettings.cpp)
struct ImageView;    // an image file's tab (imagetabs.cpp)
struct InspectRemote;  // a remote kernel's array (inspect.hpp)
class DocLibrary;      // the document library (doclib.hpp)
struct PackRef;        // a CMSIS-Pack (packs.hpp)
struct PdfView;      // a PDF's tab (pdftabs.cpp)
struct TableView;    // a table's tab (tabletabs.cpp)
class TableSource;  // where its rows come from (table.hpp)
struct Wave;
struct WaveFirst;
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
struct FrameRow;     // a serial port's decoded frame (embcheck.hpp)
struct ProblemFile;   // (lsp.hpp)
struct ProblemFilter; // (problemfilter.hpp)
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
enum class StructEdit : u8;
class Renderer;      // the GPU that draws a frame (render.hpp)
class Debugger;      // the debugger's engine (debugger.hpp)
struct DebugValue;   // a value it read whole (debugtext.hpp)
struct ScriptDebugView;  // (scriptitems.hpp)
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

class App;
class UiPaint;  // the frame's painter (uipaint.hpp)
struct UiChrome;  // its colours (uipaint.hpp)
class TableSource;  // a table's rows (table.hpp)
namespace json {
class Value;
}

// What a new init.lua starts as: every setting, commented out (settingdocs.cpp).
std::string_view init_template();
std::string keys_as_here(std::string_view words);  // the keys in words (Cmd+B) as this system has them (Ctrl+B)
std::string lua_meta_text();  // blit's Lua API as lua-language-server's library (luaapi.cpp)

struct TabBar;  // a pane's tab bar and line numbers, as cells (apptabs.cpp)
struct UnsavedText;  // a text kept for a crash (unsaved.hpp)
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
    u64 peek_doc = 0;  // (the file the peek was asked from: its Doc::peek_from is the place)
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
    std::vector<GridDeco> masks;  // the secrets drawn masked on the rows on show (GridSpec::masks), and what is known of its text's lines
    RedactLines redact;
    std::unique_ptr<Wrap> wrap;           // this view's soft wrap, while its file wraps (appwrap.cpp)
    std::unique_ptr<Wrap> as_written;     // of a note shown live (wrap's look): the rows its text would take as it is written, which moves up and down go by
    std::vector<GridNote> fold_notes;  // (fold_notes(): the notes after its folded lines, with the others)
    std::vector<u32> fold_note_cells;
    void unwrap() { wrap.reset(), as_written.reset(); }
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
    // Its size kept (splittree.hpp), and whether it has the whole of its
    // window's split area for now (applayout.cpp): not 0, the splits it was
    // given it among (split_key()), so that one more or fewer ends it.
    SplitLock lock;
    u64 maximized = 0;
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
    float no_font_px = 0;        // the size such a font could not be made at (not tried again until the size or the font is another)
    // Drawn again: something in it, or something it shows, has changed
    // since (windows_draw; not on every frame of the first window).
    bool dirty = true;
    u64 key = 0;  // (what it showed when last drawn: its splits' files, their text, cursors and places)
};

// A text against another as a unified diff (apphistory.cpp): its hunks,
// three lines around each; style 1 what is now and was not, 2 what was and
// is not, 3 a hunk's heading; *first the first hunk's line (-1: none).
void diff_text(std::string_view was, std::string_view now, std::string* text, std::vector<u32>* off, std::vector<u8>* style, i64* first);
struct ResultReplace;  // a search's replace, for a results tab (findbox.hpp)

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
    bool turns_until(const std::function<bool()>& done, u64 limit_ms);  // the same, that limit never longer in a slow build
    static u64 drive_slowdown();  // how many times longer those limits are (1; more in a sanitizer's build)
    bool settle(u64 limit_ms);  // turns of it until nothing is busy and nothing more comes
    std::vector<std::string> busy_now() const;  // what is working off the main thread, a word each
    void jobs_follow() const;                   // the list of running jobs told what each feature is at (runningjobs.hpp)
    int jobs_wait_ms() const;                   // until a running job's time on show changes (-1: none on show)
    bool build_busy() const;
    bool build_live() const;
    bool serial_lines_busy() const;  // (a serial tab's line changes under way: SerialTab::busy)
    bool find_busy() const;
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
    void motion_step();   // what moves, moved on for the frame begun
    void motion_note();   // and whether anything still does: what the frames after it are paced for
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
    SnippetsFeature& snippets();  // a snippet being filled in, one's own put in (appsnippet.hpp)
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
    bool carets_text(std::string* out, std::vector<std::string>* pieces) const;
    bool carets_lines_text(std::string* out, std::vector<std::string>* pieces) const;  // the line of each caret, whole, where none has anything selected
    void lines_delete();  // the lines the carets and what they have selected are on
    std::vector<std::pair<u64, u64>> carets_chosen();  // what each caret has selected (BufferAccess::front_chosen)
    bool text_changes(const std::vector<TextChange>& changes, const std::vector<u64>& carets);  // (BufferAccess::front_changes)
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
    const std::vector<LspCell>& doc_cells(Doc& d) const;  // (BufferAccess has these three)
    const LspCell* front_cell() const;
    std::string code_language() const;
    bool code_around(u64 at, u64* lo, u64* hi) const;
    void want_grammars();
    void sync_grammars();
    void grammar_install();  // the grammar of the file in front's language, fetched and built (a command)
    // Installing what a feature found missing (install.hpp, appinstall.cpp):
    // offered as each is found (a message with Install on it), and listed by
    // a command; asked about on that machine, then put to the owner with
    // where it comes from, then run there.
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
    // A Verilog file list's own problems, in the Problems tab under its
    // name: read as it is opened and saved (apphdl.cpp).
    // The working folder's file list (files.f, rtl.f, ...), as last read
    // (null: none); and a server's command given what it says (verible's
    // --file_list_path, a flat list in blit's cache).
    // The design's hierarchy, from its sources' text (hdlindex.hpp): the
    // list's files, else the .sv and .v files beside the file in front.
    // A command lists it from each top; a hierarchical name (a wave's
    // signal, gd there) goes to the place that declares it.
    // SystemVerilog verification (appsv.cpp): the project's simulation
    // configurations (.blit/sim.json) and the active one's file lists, runs
    // and regressions, a run's log, assertions and functional coverage,
    // UVM's structure, constraints, register maps, an X traced back.
    // A Verilog source checked as it is opened and saved (apphdlcheck.cpp):
    // blit's own checks (latches, = and <= in the wrong blocks), the
    // design's instances against their modules' ports, and Verilator's (or
    // verible's) lint on a worker; instances made and their ports connected.
    // Causal profiling with Coz (appcoz.cpp): run, read, shown as a report.
    // Omniprobe's memory analysis of the GPU kernels (appomniprobe.cpp).
    void wave_add_var(struct WaveView& v, u32 var);  // (appwave.cpp)
    // The lines of its module that name it; with `more` (through the design): those rows too, among them.
    // A module's signal at the wave cursor, its bits (the instance the row
    // chosen there is of, else the first): false with no wave tab or no such
    // signal in it. *key changes when the cursor, the row chosen or what is read does.
    // A Verilog design's schematic (appschematic.cpp): yosys makes its
    // netlist from the project's file list (or the file's folder) on a
    // thread, a module of it is laid out and painted on another, and shown
    // as a picture in a tab of its own; h j k l choose a cell, Enter goes
    // into a submodule and Backspace back out, gd to a cell's source.
    // The binary inspector (appbinary.cpp): programs, libraries, object files, archives, firmware images; where their bytes are; two compared.
    // Sound files as signals: their waveform and spectrogram (appaudio.cpp).
    // A shader run live, its inputs changed as it runs (appshader.cpp).
    // A program's heap, and a board's, as a live map (appheapmap.cpp).
    // The project board: TODO comments and notes' tasks in columns, decision records beside them (appkanban.cpp).
    // The flash read back, MCUboot's images, a heap trace's call sites (appfwimage.cpp).
    // Device actions without a debug session (appactions.cpp).
    // Static stack depth from GCC's call graphs and stack usage files (appstack.cpp).
    // The optimisation remarks last read ("Read the optimisation remarks…"),
    // each with its target: kept for the Inspector's "what the optimiser did".
    std::shared_ptr<const std::vector<std::pair<std::string, Remark>>> remarks_kept_;
    // An RTOS's kernel objects at a board's stop (apprtos.cpp, rtos.hpp): the Kernel tab.
    // An STM32CubeMX project's pins and clocks (appioc.cpp).
    // An ESP-IDF project's Kconfig through idf.py confserver (appkconfig.cpp).
    // (The Inspector's: where the program's sizes, as last read, put a
    // symbol (by its name as the program has it, or demangled): the region,
    // section and object above it, what pulled its archive member in, and
    // how full its region is. False: not read, or not there.)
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
    // (the tests: what the last frame drew over the lines of the split in front: underlines and marks, notes after them, signs by their numbers)
    void line_marks_read(const FrameDesc& fd);
    std::string line_marks_dump();
    std::string* line_marks_to_ = nullptr;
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
    // "Run with arguments…": the run configuration run with arguments typed,
    // or with those it was run with before (each configuration's, newest
    // first, kept in the folder's session).
    void run_args_pick();
    void run_args_go(const std::string& config, const std::string& args);
    std::map<std::string, std::vector<std::string>> run_args_;
    bool build_first_busy() const;  // (the tests: one is under way, or waits to run)
    void build_first_settle();      // (the tests: the build waited for, and what waited for it run)
    // Brackets and quotes closed as they are typed (appedit.cpp): a key or a
    // character taken (true), and the closers put in, kept in step with what
    // is typed between them.
    bool pair_text(const char* text);
    bool pair_key(const SDL_KeyboardEvent& k);
    bool ctrl_x_key(const SDL_KeyboardEvent& k);  // Vim's Ctrl-X in Insert mode, then Ctrl-F: a path completed (appsource.cpp)
    bool ctrl_x_ = false;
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
    void crumbs_click(size_t i);  // (the tests: a click on one of them)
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
    // A split's text is drawn at its window's display scale (pane_scale:
    // the first window's, or that of a window on a display of another
    // scale), each size at each scale a font of its own.
    float pane_scale(const Pane& p);
    std::vector<Pane*> all_panes();  // (panes_, and those a WindowScope has put aside)
    Font* zoom_font(float pt, float scale, std::string* err);
    bool zoom_sync(bool tight);  // the fonts kept and the renderer's pages for them; tight: only those in use
    void zoom_tick();            // (each frame: a size unused a while let go)
    void zoom_fit();             // each zoomed split's font at its window's scale (a window moved to another display, a tab to another window)
    std::vector<std::tuple<Pane*, int, int>> zoom_cells();  // the zoomed splits' cells, before the window's font changes
    void zoom_refont(const std::vector<std::tuple<Pane*, int, int>>& was);
    std::string zoom_dump() const;
    bool open_path(const char* p, bool must_exist = false);
    enum class OpensAs : u8 { kText, kLfsPointer, kTable, kInspector, kPicture, kPdf, kWave, kRecording, kTensorBoard, kBinary, kInstructions, kCubeMx, kCapture, kGraphics, kSound, kBundle };
    OpensAs opens_as(const std::string& full);  // (which view a file of that name gets)
    bool open_place(const OpenAsk& f);  // a file (at a line), or a folder to work in (app.cpp; a later `blit`'s, dropped on the window)
    void open_named(std::string name);
    bool save();  // false: not written (nor on its way to another machine)
    void disk_changed_under(Doc& d);  // its file changed on disk under its own changes: a notice, and the next save asks
    enum class DiskLook : u8 { kGo, kRead, kAsked };  // (written; read again instead; asked about)
    DiskLook disk_look(Doc& d, bool over, bool sudo = false);  // its file as it is about to be written (app.cpp)
    static const std::string& file_of(const Doc& d);  // the file saving it writes, a hex view's too ("": it needs a name; a script's document: its address)
    static bool has_file(const Doc& d) { return !file_of(d).empty(); }
    static std::string asked_name(const Doc& d);  // what the questions about saving call it (a script's document: its title)
    void save_ask(u64 doc, bool wait = false, bool sudo = false);  // whether to save over what is on disk now, asked in the box (wait: once it is free; sudo: then as root)
    void save_ask_next();             // the next of those waiting for the box, asked when it is free
    void save_ask_read_only(u64 doc);  // its file is read-only: whether to write it anyway, asked in the box
    bool save_asks_waiting();          // (one of those still to be asked about)
    void disk_compare();              // "Compare with disk": the file in front against what is on disk (appdesktop.cpp)
    void disk_compare_show(u64 doc, std::string_view disk);
    void disk_revert(bool vim = false);  // "Revert to disk" (and :e!): the file in front as it is on disk, its changes gone, as a step undo takes back
    void disk_reverted(u64 doc, std::string_view disk, i64 stamp);  // (with what is on disk, read)
    bool save_would_ask(const Doc& d) const;  // it did not save, and a question about that is open: changed on disk, or read-only
    void request_quit();
    bool save_unnamed(std::function<void()> then);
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
    // Every one of a kind in the file closed, or, with all of them closed, opened.
    enum class FoldKind : u8 { kBranches, kComments, kFunctions };
    void fold_kind(FoldKind kind);
    void fold_make(u64 line0, u64 line1);  // zf
    void fold_unmake(bool all);            // zd, zE
    void fold_reveal();
    void fold_notes(FrameDesc& fd);
    // The marks along the scroll bar (appshape.cpp): problems, matches,
    // changes, breakpoints and the cursor, where they are in the file.
    void ruler_layout(const TextView& v);
    void ruler_notes(FrameDesc& fd);
    std::string ruler_dump();  // (the tests: the marks of the split in front, row:kind)
    bool fold_mouse_down(const SDL_MouseButtonEvent& b);  // a click on a folded line's mark or note opens it
    std::string fold_dump();  // (the tests: what is folded in the file in front, and the rows on show)
    void measure_widest();  // finds out how wide the widest line is, if that is not known
    void take_measured();
    double max_scroll_x() const;
    u32 indent_step();

    // What the language servers' part (LspFeature, applsp.hpp) leaves App:
    // the system's opener, the plugins'
    // signs in the gutter, the servers' problems in the Problems tab.
    void open_url(const std::string& url);  // with the system's opener (a test run says it instead)
    void open_link_outside(const std::string& url);  // the same, asked first unless a web page's or mail's
    u32 gutter_sign(const Doc& d, u64 line, Font& font, bool* script = nullptr);  // the sign beside a line of the split in front, of all there may be (0: none)
    u32 script_gutter(const Doc& d, u64 line);  // a plugin's sign beside the line (blit.mark's sign), 0: none
    u64 script_gutter_gen();              // counts up whenever a sign may have come or gone
    bool script_sign_click(const SDL_MouseButtonEvent& b);  // SignClick, for the line whose sign was clicked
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
    void tab_close_doc(u64 doc);  // (the tab it is in now, if it still has one)
    bool tab_close(size_t i, bool force = false, bool quit_if_last = false);  // false: the user said no (force: without asking)
    void tabs_close(std::vector<std::pair<u64, u64>> tabs, u64 keep);  // several (each a split's id and a document's), one after another, each asked about as alone; then `keep` in front
    void tabs_close_on();           // the next of them, once what the last one waits for is done
    bool tab_close_waits(const Doc& d);  // it closes by itself later: once it has a name, is saved, or its save's question is answered
    void tabs_close_others();       // "Close the other tabs": those of the split with the keyboard
    void tabs_close_all();          // "Close all tabs": every split's of this window, but the terminals' along the bottom and the reference slot's
    void tab_reopen();              // "Reopen the closed tab": the last file closed that is not open
    void tab_move(size_t from, size_t to);
    void tab_step(int by);
    void for_each_doc(function_ref<void()> fn);  // runs fn with each document in front in turn
    void renamed_on_disk(const std::string& from, const std::string& to);
    int tabs_px() const;
    bool tabs_key(const SDL_KeyboardEvent& k);
    bool tabs_mouse_down(const SDL_MouseButtonEvent& b);
    bool tabs_mouse_motion(const SDL_MouseMotionEvent& m);
    bool tabs_wheel(const SDL_MouseWheelEvent& w);
    void tabs_layout(int w, int h, FrameDesc& fd, bool focused);
    std::vector<std::string> tab_labels(const Pane& p) const;
    std::string tabs_dump();  // (the tests: what the split in front's tabs say, " | " between them)

    // Finding files, text and paths (appfind.cpp).
    struct Find;
    enum : int { kFindNames, kFindText, kFindOpen, kFindSave, kFindFolder, kFindPick, kFindInput, kFindAsk, kFindCommand, kFindFile, kFindAll };
    void find_create();
    bool find_is_open() const;
    bool naming_file() const;  // (for a name to save a file under)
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
    std::string find_prompt() const;  // (what the open box asks, "" when it is closed)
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
    void find_preview_own();  // a script's picker with a preview of the row chosen
    void find_preview_given(ListPreview p);
    i64 find_pick_at() const;
    void script_preview(bool from_script = false);  // the row chosen in a script's picker, its preview asked for (appluaask.cpp)
    void script_preview_done(u64 asking, lua_State* L, int i);
    bool script_snippet(u64 id, i64 stop, const ScriptSnippetAsk& ask, std::string* body);
    void find_resume();  // "Reopen the last finder": as it was shut, what was typed and the row it was on  // a script's picker that is open shuts
    // A question ssh asks while connecting (remote.hpp), in the box: hidden as
    // it is typed if it is secret. The box open before it comes back after.
    void find_ask(const RemoteAsk& a);
    template <class Held>
    void find_put_back(Held h);  // a box as it was (appfind.cpp)
    void find_hold();       // the box open now put aside for such a question,
    void find_unhold();     // put back as it was,
    void find_held_drop();  // or let go of (another box opened over the question)
    bool find_secret() const;  // what is typed in the box is, or may be, a password
    u64 find_ask_id() const;
    void find_drop_ask();
    void find_any_name();  // (the box just opened by find_choose(kFindOpen): a name not there is an answer too)
    void find_choose(int mode, const std::string& prompt, const std::string& typed, AskTake chose, bool onto = false, AskKeep keep = AskKeep::kKeep);
    // "Repeat the last command": the box's question given its answer again (how: 0 left as it is, 1 put in the box, 2 and answered).
    enum : int { kReplayOther, kReplayWait, kReplayShown, kReplayDone };
    int find_replay(const CommandAnswer& a, int how);
    // A line asked for that is hidden as it is typed (a token): never shown, dumped or kept once answered.
    void find_ask_hidden(const std::string& prompt, AskTake chose);
    // The box's answer given to `chose`, the box shut for it; where that says
    // why it will not do, the box again as it was, the reason under it.
    void find_give(CommandAnswer a, const AskTake& chose, const std::string& given);
    AskRefuse find_ask_again();  // (Status::ask_again)
    void tokens_keep_pick();    // "Keep a token in the keychain…" (appcommands_remote.cpp)
    void server_token_ask(const std::string& prompt, std::function<void(const std::string& address)> then);  // (which Gitea or Forgejo it is of)
    void tokens_forget_pick();  // "Forget a token kept in the keychain…"
    void find_choose_item(const std::string& prompt, std::vector<std::string> items, std::function<void(int)> chose, const std::string& typed = {});
    void find_ask_footer(const std::string& question, bool warning = false);  // (warning: what went wrong, not a question)
    // A list of blit's own just opened: a swatch of a colour before each of
    // its rows (rgba, by item; alpha 0 for none), as a list of colours
    // shows what each is. At most 16 colours apart; the rest none.
    void find_swatches(const std::vector<std::array<float, 4>>& colours);
    void find_reasons(std::vector<std::string> why);  // (the same list: why each row is where it is, said under it while it is chosen)
    void find_notes(std::vector<std::string> notes);  // (the list just opened: a muted word at the right of each row)
    void save_named(const std::string& path, u64 doc, bool fresh = false);  // (fresh: nobody was asked about a file that is there already, and one is not written over)
    // Go to file for a split just made: what is chosen opens in it (appfind.cpp).
    void find_for_split(Pane* p);
    // A list of blit's own whose rows are tried out as the choice moves
    // (`moved` hears each, from 0), starting on `at`: Enter is `chose`, Esc
    // `cancelled` (appfind.cpp; the theme picker's).
    void find_on_side(std::function<bool(int, bool)> fn);
    // The list just opened: several rows may be marked with Tab (a tick at
    // the right of each), and Enter with any marked gives those, in their
    // order, to `marked` (with none, the row chosen goes as before).
    void find_on_mark(std::function<void(std::vector<int>)> marked);
    void find_choose_items(const std::string& prompt, std::vector<std::string> items, std::function<void(std::vector<int>)> chose);  // (a list of which one or several are taken)
    void find_mark(bool next);
    // "@" or "#" typed first in Go to file or Search everywhere, and its
    // symbols not here yet (0: not so); the list saying why none come (false:
    // it was not waiting for them).
    char find_sigil() const;
    bool find_none(const std::string& why);
    std::string find_foot();  // (tests: what the footer says)
    std::string find_row_notes();  // (tests: what a list of blit's own says after its first rows)
    // A list of blit's own: which of its items are headings (not chosen,
    // left out once something is typed); Option and a key, for the list
    // (true: it was its); and what of the typed its rows are matched with
    // (the rest is the list's own: a kind of symbol, "fn:").
    void find_headings(std::vector<bool> heads);
    void find_on_alt(std::function<bool(SDL_Keycode)> fn);
    void find_filter_by(std::function<std::string(const std::string&)> fn);
    // Spelling (appspell.cpp).
    // CI runs (appci.cpp): listed, a run's jobs, a job's log read as a build's output.
    // The workbench (milestone 24). A database's query buffer (appsql.cpp):
    // a .sql file in the cache whose first line names the database, Cmd+Enter
    // running the statement at the cursor into its table tab (apptable.cpp).
    // JSON as a tree (appjson.cpp).
    // The system log, followed (applog.cpp).
    // The containers tab (appcontainers.cpp).
    // Bars and sparklines of block characters, painted as the Machine tab paints its meters (app.cpp).
    void glyph_marks(FrameDesc& fd);    // (each frame) bars and sparklines of block characters in blit's own reports, painted over their cells
    void glyph_line(std::string_view text, int x0, int y, int cw, int ch, const LaneLine* lanes = nullptr);  // (one line's, from the left of its column 0; `lanes`: a GPU wave's are on it)
    // An ESP32's partition table and NVS (appesp.cpp).
    // GitLab through glab (appgitlab.cpp): merge requests and pipelines.
    // LaTeX and Typst (apptex.cpp).
    // Comparing outside git (appcompare.cpp): folders, and blit as git's difftool and mergetool.
    u64 compare_open(const std::string& how, const std::vector<std::string>& files);
    void workbench_done();  // (Wake::kWorkbench)
    void workbench_layout();  // (each frame: which live tabs are on show)
    bool workbench_busy() const;
    // Results tabs (appresults.cpp): Search in files' hits, references, a
    // call hierarchy or the problems, as a tab of the lines they are on, a
    // line of the file on each side; ] and [ go through them, Enter goes to
    // one, dd drops one; a search's replace takes those left; and edited in
    // place, the lines are written back when it is saved.
    void results_open(int kind);  // 0 Search in files' hits, 1 the references, 2 the call hierarchy, 3 the problems
    void results_show(const std::string& title, std::vector<ResultHit> hits, const ResultReplace* replace);
    bool results_key(const SDL_KeyboardEvent& k);
    void results_replace();       // a search's replace, in the hits left
    void results_edit();          // edited in place, or read only again
    bool results_save(Doc& d);    // its changed lines written to their files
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
    void related_open(const std::string& full, const std::string& half);  // (what it found, opened or listed)
    std::vector<std::string> related_files(const std::string& full, const std::string& half, std::vector<std::string>* why);  // (half: its header or source, LspFeature::other_half_ask's)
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
    bool bindings_await(std::function<void()> then);  // (the index made again, `then` once it is; false: there is none to wait for, as in another machine's folder)
    bool bindings_definition(const LspLocation* server);  // (true: it went somewhere, or offered a choice)
    void bindings_python_name();
    std::string bindings_dump();
    bool bindings_busy() const;  // (the index being made)
    void results_fill(Doc& d, i64 near_row, i32 near_hit = -1);  // its text made again from the hits left, the cursor on the hit nearest that row
    void results_read(Doc& d);                // its files' lines read, on a thread, and the tab made again with them
    void results_wrote(u64 tab, const FileTx& tx);  // (files written from it: their lines as they are now)
    // Issues, through gh (appissues.cpp): listed, an issue's tab, commented
    // on, closed, opened again, a new one.
    // Dev containers (appcontainer.cpp).
    // What this blit is (appupdate.cpp has it: UpdateFeature).
    static std::string version();
public:
    static std::string build_line();  // "blit 1.2.3 · Linux x86_64 · GCC 16.1": --version, --info, About blit
private:
    void keys_show();   // every command's keys as they are now, in a tab (appcommands.cpp)
    // blit's own crashes (crash.reports, appblitcrash.cpp): the handler on or
    // off as the setting is; at the start, a crash since the last offered.
    // The settings screen (appsettings.cpp).
    void settings_open();
    void settings_lay(Doc& d);
    void settings_relay();
    void settings_fit(Pane& p);  // laid out again if the split's width has changed since
    bool settings_key(const SDL_KeyboardEvent& k);
    void settings_change(const std::string& key);
    bool setting_pick(const std::string& key, std::function<void(const ConfigValue&)> take);
    void settings_write(const std::string& key, const ConfigValue* v);
    void settings_take_out(const std::string& key);  // (asked first) its line out of overrides.conf, or of the profile's section there
    u64 file_front_ = 0;  // the file last in front with the keyboard, whose .editorconfig the settings screen names
    std::string settings_key_here() const;
    std::string settings_dump();
    // overrides.conf beside init.lua (overrides.hpp): what the settings
    // screen writes, read as data; its settings over init.lua's, its
    // profiles after init.lua's (appsettings.cpp).
    std::string overrides_path() const;
    void overrides_load();    // read again (settings, profiles); its errors said
    bool overrides_check();   // changed on disk since: read again and put into effect (true if it had)
    void open_override(const std::string& key);  // the file opened at the key's line
    bool overrides_edit(const std::string& what, const std::function<std::string(const std::string&)>& change);  // its text changed and put into effect (false: not yet, or not at all, and said why)
    void open_overrides_line(u32 line);
    std::vector<ConfigSetting> override_settings_;
    std::vector<SettingsProfile> override_profiles_;
    i64 overrides_stamp_ = 0;
    // Theme and font profiles (appprofiles.cpp): blit.profile's and
    // overrides.conf's; those whose conditions hold now (the focused
    // window's display, the time) make their settings over the workspace's.
    std::vector<SettingsProfile> script_profiles_;     // init.lua's and the plugins' (blit.profile), in order
    std::vector<ConfigSetting> profile_settings_;
    std::vector<std::string> profiles_active_;  // their names, in order
    std::string profile_display_fake_;          // (the tests': the display's name, in place of SDL's)
    bool profile_display_faked_ = false;
    int profile_clock_fake_ = -1;               // (the tests': the day * 1440 + minute, in place of the clock's)
    u64 profiles_due_ns_ = 0;                   // when the time next may change which apply (0: never)
    std::vector<SettingsProfile> profiles_all() const;  // overrides.conf's after init.lua's
    std::string profile_display();              // the name of the display the focused window is on
    LocalClock profile_clock() const;
    bool profiles_check(bool apply = true);     // which apply, again; true if that changed (and, apply, put into effect)
    void profiles_tick();
    int profiles_wait_ms() const;
    void profiles_show();                       // "Show active profiles": in a tab
    std::string profile_add(SettingsProfile p);         // blit.profile: "" or what is wrong
    std::optional<SettingsProfile> profile_making(const std::string& key);  // the profile whose value `key` has now, where a change can go into it (not a project's)
    void profile_open(const SettingsProfile& p);        // the line that declares it, in its file
    void profile_save_ask();                            // "Save this look as a profile": its name, then when it applies
    void profile_save(const SettingsProfile& p);        // the theme and font as they are now, written as that
    // The workspace (appworkspaces.cpp, workspacefile.hpp): named, with its
    // folders, its own settings (over overrides.conf's) and its
    // perspectives, kept in blit's state folder; with no name, the root
    // folder's own.
    std::string workspace_name_;                 // "" the folder's own
    std::string workspace_root_;                 // the folder it was taken for
    std::vector<ConfigSetting> workspace_settings_;
    std::string perspective_;                    // the perspective last put in place, or kept ("" none)
    std::string workspaces_dir() const;          // <state>/workspaces
    std::string workspace_dir() const;           // the current one's
    std::string workspace_dir_of(const std::string& name, const std::string& root) const;
    bool workspace_read(WorkspaceFile* w) const; // the current one's file (false: none yet)
    bool workspace_write(const WorkspaceFile& w);
    void workspace_follow(const std::string& root);  // the root folder now worked in: its workspace taken
    void workspace_apply_settings(const WorkspaceFile& w);
    std::vector<std::string> workspace_names();
    bool workspace_save(const std::string& name);
    bool workspace_open(const std::string& name);
    bool workspace_delete(const std::string& name);
    std::string workspace_set(const std::string& key, const ConfigValue* v);  // "" or what is wrong
    std::string workspace_shown() const;         // its name, else the folder's
    void workspace_save_ask();
    void workspace_choose();
    void workspace_delete_choose();
    void workspace_set_ask();
    void workspace_unset_choose();
    // The disk watched (apppanel.cpp): the tree reads again what changed.
    void watch_follow();
    void watch_files();  // every open file here watched by itself, wherever it is, and no other
    void watch_there(const Doc* going);  // those open from the other machine, and no others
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
    bool panel_owns_key(const SDL_KeyboardEvent& k) const;  // a key that is a command's elsewhere, and the side panel's own while it has the keyboard
    bool panel_drop(const std::string& path, float x, float y);
    void panel_move(const std::vector<std::string>& moving, const std::string& dest, const std::string& into_name);
    void panel_rename(const std::string& at, const std::string& typed, const std::string& to);
    void panel_move_far(std::vector<std::pair<std::string, std::string>> moves, const std::string& what);  // (to another disk: copied on a thread, then deleted where they were)
    void panel_copy(const std::vector<std::string>& from, const std::string& dest, bool open = false);  // files and folders copied into a folder, under free names; `open`: the copy, in a tab
    void panel_duplicate(const std::string& path);  // (and the others chosen with it)
    void file_duplicate();  // "Duplicate the file": what is chosen in the tree while it has the keyboard, else the file in front
    int panel_copies_ = 0;  // copies and moves of the tree's under way on threads
    std::string tree_dump();
    std::string tree_marks_dump();  // (tests) the rows on show with their marks: git's letter, problems, a folder's dot, "~" before what .gitignore leaves out
    void panel_marks();   // what the tree marks, made again if git, the problems or the folder have changed
    void panel_reveal();  // the folders down to the file in front opened, as they are read
    void file_rename();        // "Rename the file…": in the tree, or asked for in the box where the tree has no row for it
    void file_rename_ask(const std::string& path);
    void file_move(const std::string& from, const std::string& to);
    std::string file_front();  // the file in front, in full ("" and said, with none)
    std::string path_shown(const std::string& path, bool project);  // as it is copied: on its machine, or from its project's folder
    void copy_path(const std::string& path, bool project, u64 line = 0);  // (line: from 1; 0 none)
    void panel_reveal_path(const std::string& path);  // a file or folder shown in the Files tab (PanelHost::tree_reveal)
    bool panel_open_down(const std::string& path);  // the folders down to a file opened, as they are read: true once they are
    bool panel_open_top(const std::string& top);    // (and the row of the top folder they are in)
    void panel_narrow(const std::vector<std::string>& files, bool on);  // the tree narrowed to these files (off: all again)
    bool panel_narrowed() const;
    void panel_front(const std::string& full);  // another file has come to the front: shown in the tree
    void panel_type_ahead(std::string_view text);  // letters typed in the file tree: the next row whose name starts so
    std::unique_ptr<DirWatch> watch_;
    std::unique_ptr<RemoteWatch> rwatch_;  // (the working folder when it is on another machine: remotewatch.hpp)
    std::string watch_real_;
    u64 watch_due_ns_ = 0, watch_events_ = 0;
    bool watch_closed_ = false;  // a tab has closed: its file is watched no longer, from the next tick on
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
    // While presenting (look.presentation_keys): the last keys pressed on
    // show, but none of a password's, nor of a terminal's or a console's
    // (a program there may ask for one without blit knowing).
    void keys_note(const SDL_KeyboardEvent& k);
    void keys_note_text(const SDL_TextInputEvent& t);
    bool keys_secret();   // a password is being typed, or a question of ssh's or a program's answered
    bool keys_private();  // or the keyboard is a terminal's or a console's
    void keys_layout(int w, int h, FrameDesc& fd);
    int keys_wait_ms() const;
    void keys_tick();
    KeyShow keys_show_;
    TextBox keys_box_;
    std::string keys_line_;   // (as keys_box_ has it)
    u64 keys_pass_ns_ = 0;    // the key just down was a letter that may be shown: its event's time + 1 (0: none), for its text
    u64 keys_skip_ns_ = 0;    // or a chord shown already, whose text (Option+E's) is not
    // And (look.presentation_quiet) what nobody asked for is not shown: the
    // messages in the history alone, the system's notifications there too.
    // user_asked_: what is being done now is the user's doing, or comes of it.
    struct AskedScope {
        AskedScope(bool& flag, bool yes) : flag_(flag), was_(flag) { flag = yes; }
        ~AskedScope() { flag_ = was_; }
        AskedScope(const AskedScope&) = delete;
        AskedScope& operator=(const AskedScope&) = delete;
        bool& flag_;
        bool was_;
    };
    static bool event_asked(const SDL_Event& e);
    template <class... A>
    std::function<void(A...)> carry_asked(std::function<void(A...)> then) {  // (a job's end, its messages the user's if its start was)
        if (!user_asked_ || !then) return then;
        return [this, then = std::move(then)](A... a) {
            const AskedScope scope(user_asked_, true);
            then(std::forward<A>(a)...);
        };
    }
    bool message_hold(int level);  // this message is held (and counted)
    void offer_keep(const std::string& text, const std::string& action, std::function<void()> act);  // a message's button, kept with it in the Messages list
    void system_say(const std::string& title, const std::string& body, u64 doc);  // the system's notification, or held
    void held_say();               // on leaving: how many
    bool user_asked_ = false;
    u64 command_ns_ = 0;  // when a command was last run (a warning or an error soon after it is taken for its answer)
    u32 held_ = 0;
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
    // A note shown live (appnotelive.hpp): its lines measured again where
    // what is drawn of them changed, the cursor's as it is written; the
    // rows on show put in the view.
    void live_sync(Pane& p);
    void live_layout(FrameDesc& fd, TextView& v);
    void shown_at(const Pane& p, u64 line, u32 col, u64* row, u32* x) const;  // the row a place of the split's text is shown on, and the column along it
    void live_inks(u32 inks);  // (the colours it is drawn in, in the theme's palette, of which the syntax has the first `inks`)
    u32 live_inks_[32] = {};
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
    // The clipboard (appclip.cpp): what is copied is kept in its history
    // (a list to paste from), on Linux the PRIMARY selection follows what is
    // selected and the middle button pastes it, and at quit the clipboard is
    // handed to wl-copy or xclip so that it outlives blit.
    struct ClipEntry {
        std::string text;
        bool linewise = false;
        i64 when = 0;
        bool blockwise = false;  // (yanked as a rectangle)
        std::vector<std::string> pieces = {};  // (copied from several carets: what each had selected)
        bool whole = false;  // (the cursor's line, copied with nothing selected: pasted as a line above the cursor's)
    };
    std::vector<ClipEntry> clip_hist_;
    // The paste last made (Cmd+V, one from the history, Vim's puts), for
    // "Paste the copy before, in its place": while the text is as it left it
    // (`revision`), what went in is taken out again (Editor::retake: `point`
    // is the save_point() before it) and another copy put there by `put`
    // (`fit`: its lines moved to where that place is indented). The copies
    // are those of the history as they were at the first change, with what
    // was pasted among them (`first`, `was`: it goes back in as it went in).
    struct PasteLast {
        u64 doc = 0, revision = 0, point = 0;
        std::function<void(Doc&, const ClipEntry&, bool fit)> put;
        std::function<ClipEntry()> was;
        std::vector<ClipEntry> copies;  // (empty: not changed yet)
        size_t at = 0, first = 0;
    } paste_last_;
    void carets_paste(const ClipEntry& e, bool fit = false);
    // Text pasted at its carets, or over what they have selected (from: the
    // copy it is; else the one on the clipboard, or of the history, that has this text).
    void paste_text(Doc& d, const std::string& text, const ClipEntry* from = nullptr);
    static void paste_line(Editor& ed, std::string line);  // whole lines put above the cursor's, the cursor where it was in its own
    bool paste_other(i64 by);  // what was just pasted changed for the copy so many before it (after it: by > 0); false: there is none
    std::string clip_owned_;  // (what blit last put on the clipboard: handed over at quit)
    std::string clip_own_picture_, clip_own_file_;  // (and what is on it besides text: the tests)
    std::string clip_own_;  // (a blit with no window's clipboard: clip_put)
    std::string clip_own_html_;  // (and the same as a browser copies it, HTML: the tests)
    std::string clip_own_primary_;  // (and its PRIMARY: clip_primary_set)
    std::vector<std::string> clip_pieces_;  // (clip_owned_'s, copied from several carets: ClipEntry::pieces)
    bool clip_whole_ = false;  // (and ClipEntry::whole)
    void clip_set(const std::string& text, std::vector<std::string> pieces = {}, bool whole = false);
    std::string clip_get();
    std::string clip_html();     // what is on it as HTML, as a browser copies text ("" none)
    void paste_markdown();       // that pasted as Markdown
    void clip_put(const std::string& text);
    std::string clip_picture();  // a picture on it, as its file's bytes ("" none)
    void clip_put_picture(std::string png);
    std::weak_ptr<const std::string> clip_owned_picture_;  // (what blit put there, while it is still there: handed over at quit)
    std::string clip_file();     // the first file here copied in a file manager ("" none)
    bool picture_dropped(const std::string& file, float x, float y);  // a picture's file onto a Markdown file's text: put into it (apppicturelink.hpp)
    void clip_note(const std::string& text, bool linewise, bool blockwise = false);
    void clip_history_show();
    // Linux's PRIMARY selection. False: there is none (another system, or
    // editor.primary_selection is off).
    bool clip_primary_set(const std::string& text);
    bool clip_primary_get(std::string* text);
    void clip_primary_note();      // what is selected now, as the PRIMARY selection
    bool clip_primary_paste(u64 at);  // the middle button: PRIMARY pasted there
    void paste_at(u64 at, const std::string& text);  // text pasted there in the tab in front, the cursor after it
    // Text dragged here from another program: SDL gives it a line at a time
    // (without the blank ones), then says that it is whole, and it goes in
    // where it was let go.
    struct TextDrop {
        bool any = false;
        std::string text;
        float x = 0, y = 0;
    } text_drop_;
    void text_dropped(const TextDrop& drop);
    void clip_handoff();
    void paste_prepare(const Doc& d, std::string* text, u64 at, bool fit = false);  // (Cmd+V: paste_clean, then paste_fit)
    void paste_clean(const Doc& d, std::string* text);  // (the scripts' "paste" pipe, and prompts off where the settings say so)
    void paste_fit(const Doc& d, std::string* text, u64 at, bool fit);  // (lines to the indentation of the place they go to, where the settings say so, or `fit`)
    // Numbers (appnumber.cpp): a literal's bases in the hover, its base cycled, a calculator.
    // Encodings (appencoding.cpp): a file not in UTF-8 read as its encoding
    // says and written back in it; the status bar's encoding, and a change.
    // The hex editor (apphex.cpp).
    // (At a byte of it: the hex editor, though the file has an inspector. A
    // large file, or another machine's, is read and made into rows on a worker,
    // its tab there at once; `then` once it is filled, or false.)
    void hex_open(const std::string& path, i64 offset = -1, std::function<void(bool there)> then = {});
    struct HexRead {  // a file read for the hex editor
        std::string rows, why;
        i64 stamp = 0;
        bool read = false;
    };
    static HexRead hex_read(const std::string& path, std::stop_token stop);
    void hex_fill(Doc& d, const std::string& path, const HexRead& r);
    struct HexComing {  // one on its way
        std::string path;
        u64 doc = 0;
        i64 offset = -1;
        std::vector<std::function<void(bool)>> then;
    };
    std::vector<HexComing> hex_coming_;
    bool hex_save(Doc& d, std::string* err);
    void hex_reread(Doc& d);
    void hex_goto();
    void hex_find();                  // "Find bytes in the hex view…"
    void hex_find_again(bool back);   // and the next, the one before
    void hex_find_go(u64 id, bool back, bool fresh);
    void hex_found(u64 id, bool back, bool fresh);
    bool hex_key(const SDL_KeyboardEvent& k);
    void hex_to(u64 byte);  // the cursor put on it
    Doc* hex_doc(const std::string& path);  // the hex view open on a file (null: none)
    std::string hex_file(u64 doc);
    u64 hex_cursor(u64 doc);
    void hex_light(u64 doc, const HexLit& lit, bool go);  // (viewaccess.hpp)
    void hex_struct(const std::string& spec);
    void struct_layout(const std::string& spec, const std::string& near, const StructAbi& abi, std::function<void(const StructLayout* s, const std::string& why)> then);  // (a name looked for in the tabs, then the project)
    void hex_struct_lay(u64 doc, u64 at, const StructLayout& s, u64 most = ~0ull);
    void hex_struct_list(Doc& d, i64 line);
    bool hex_struct_over(u64 doc, u64 off, const std::string& bytes, const StructLayout& s);
    static StructAbi hex_abi(const Doc& d);
    void bytes_swap();  // "Swap the byte order the bytes are read in"
    bool bytes_hover(u64 off, bool mouse, struct ValueHover* out);
    bool bytes_here(u64 off, struct BytesHere* out, bool* on);
    void float_look();  // "Show the floating-point value here bit by bit"
    // "Pipe the selection to…" (apppipe.cpp): the selection to the
    // terminal, a plot, the struct decoder, a Python or MATLAB scratch
    // tab, or a comparison (with the clipboard, or with a selection marked).
    bool pipe_take(std::string* text, bool whole);  // the selection's text (whole: the file's with none); Visual mode ends
    bool pipe_place(u64* lo, u64* hi, bool* chosen, bool whole);  // (where that is)
    void pipe_pick();
    void pipe_plot(std::string text);
    void pipe_plotted(const std::string& path, const std::string& why, size_t rows, size_t columns);
    u32 pipe_plotting_ = 0;  // (plots whose numbers are being read)
    void pipe_struct(const std::string& bytes, const std::string& spec, u64 doc, u64 from);
    void pipe_struct_list(Doc& tab, i64 line);
    void pipe_scratch(const std::string& text, const std::string& lang);
    void pipe_diff(std::string_view was, std::string_view now, const std::string& title);
    void pipe_mark();
    void pipe_against_mark();
    Doc* pipe_view(const std::string& title);  // a read-only tab beside the one in front (the same again, if it is there)
    std::string pipe_mark_, pipe_mark_from_;  // the selection marked to compare, and whose it was
    std::string pipe_struct_last_;
    void hex_unlay();  // the struct no longer drawn over the bytes
    // "Add a library to the project…" for PlatformIO, Arduino, ESP-IDF and CMake with vcpkg (appfwlibs.cpp).
    void hex_marks(FrameDesc& fd);
    std::string hex_overlay_dump();
    // Scratch tabs kept through a quit (appscratch.cpp).
    // A file too large to highlight, highlighted all the same.
    void syntax_force();
    // Persistent undo and the undo tree's list (appundo.cpp).
    bool undo_wanted(const Doc& d) const;
    void undo_keep(const Doc& d);
    void undo_restore(Doc& d);
    void undo_tree_show();
    void undo_region();  // "Undo in the selection only": its newest edit, the later ones elsewhere kept (appundo.cpp)
    // Peek (apppeek.cpp).
    void peek_show(LspLocation loc);  // (a copy: the client's own goes as the keyboard moves)
    void peek_place(Pane& p, Pane& host);
    u64 peek_line(Pane& host);
    void peek_close();
    void peek_layout();
    bool peek_key(const SDL_KeyboardEvent& k);
    std::string peek_dump();
    Pane* peek_pane() const;
    u64 peek_ = 0;
    // The drawer (appdrawer.cpp): the terminal or a side panel tab in a box
    // over the splits. drawer_: its pane (0 none); drawer_tool_: the tool last in it.
    Pane* drawer_pane() const;
    PaintPart part_in(PaintPart p) const;       // (for the inspector of blit's own interface: paintnote.hpp)
    Pane* host_of(const Pane* floating) const;  // the split a floating one is over (else the one last focused)
    void drawer_place(Pane& p);
    void drawer_toggle(const std::string& tool);  // "": the tool last in it
    void drawer_open(const std::string& tool);
    void drawer_close();
    void drawer_pick();
    void drawer_layout();
    void drawer_draw(FrameDesc& fd, bool focused);
    bool drawer_key(const SDL_KeyboardEvent& k);
    bool drawer_text_key(const SDL_KeyboardEvent& k);
    bool drawer_mouse_down(const SDL_MouseButtonEvent& b);
    bool drawer_wheel(const SDL_MouseWheelEvent& w);
    bool over_drawer(int px, int py) const;
    std::string drawer_dump();
    u64 drawer_ = 0;
    // A file's preview (apppreview.cpp), beside it or in place of it: the one
    // asked for in place and not come yet (its file, the split, the first id a
    // tab made since has, the file's first line on show).
    struct PreviewOver {
        u64 file = 0, pane = 0, first = 0, line = 0;
    } preview_over_;
    void preview_open();
    void preview_beside();
    void preview_in_place();
    void preview_claim();
    void preview_back();
    bool preview_here() const;
    bool preview_key(const SDL_KeyboardEvent& k);
    std::string drawer_tool_ = "Terminal";
    bool peek_pending_ = false;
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
    void find_on_drop(std::function<void()> dropped);  // (the list just opened gone with nothing chosen)
    void find_take_typed(AskTake fn);  // (Enter with no row that matches: what is typed, to fn)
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
    std::vector<std::string> recent_folders() const;  // appstart.cpp: Workspace::recent_folders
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
    // appfiletx.cpp: changes to many files at once (FilesUndo), done all or
    // none, kept (in blit's state too) to be undone and redone as one.
    struct FilesDisk;
    std::vector<FilesUndo> files_done_, files_undone_;  // (the next to undo last; the next to redo last)
    bool files_loaded_ = false;
    bool files_do(FileTx& tx, std::vector<std::string>* failed);
    void files_keep(FilesUndo undo);
    void files_join(FilesUndo undo, const std::string& from, const std::string& to);  // (one with the last change, when that moved from to to)
    bool write_ask(FileWrite& w, std::string* why);  // one file about to be written: WriteAccess's three (writeaccess.hpp)
    void write_kept(FileWrite w);
    WriteAccess::Wrote write_files(const std::string& what, std::vector<FileWrite> files, std::string* why);
    bool write_over(FileWrite w, const std::function<bool()>& save);
    FileOrigin write_origin(const FileWrite& w);
    enum class WriteLook : u8 { kGo, kAsk, kNo };
    WriteLook write_look(FileWrite& w, FileOrigin* origin, std::string* why);  // (kNo: with why)
    bool files_apply(FilesChange& c);  // a change made to files on disk and open ones, all or none, and kept (false: not made, c.why)
    // What a command run in several tabs (:cdo, :bufdo) did in them, each as
    // it was before in `touched`: kept as one change to files, or, stopped
    // by an error, taken back.
    static void files_touch(std::vector<FilesUndo::Open>* touched, Doc& d);  // (before it runs in one)
    void files_ran(const std::string& what, std::vector<FilesUndo::Open> touched, bool stopped);
    void files_undo();
    void files_redo();
    bool files_step(bool back, bool quiet = false);
    void files_load();
    void files_list();
    bool files_edit(const std::vector<std::pair<std::string, std::string>>& texts, const std::string& what, std::string* why);  // (blit.fs.edit)
    static std::string files_said(const std::vector<std::string>& names);  // "a, b and c" (the first 5, then how many more)
    void find_in_file(bool replace = false);     // appcommands.cpp: a search in the file in front (Vim's /, or a box without modes; with "Replace with", the box), from the word or selection
    // Finding in the file in front and Search in files, and replacing
    // there: the box's purposes that are FindFeature's (appfind.hpp,
    // appfindfile.cpp). The box's toggles: regular expressions (Option+R), exact case
    // (Option+C), whole words (Option+W), the case of each match kept when
    // replacing (Option+P), and in Search in files vendored code left out
    // (Option+V).
    enum : int { kToggleRegex, kToggleCase, kToggleWord, kToggleKeepCase, kToggleVendor, kToggleSel };
    // Search in files' scope (every file, the changed ones, the open ones,
    // a folder: the box opens with it), the next one (Option+S), and its In
    // files field of globs (Option+G).
    enum : int { kScopeAll, kScopeChanged, kScopeOpen, kScopeFolder };
    FindFeature& finding();
    FindBox& find_state();                       // appfind.cpp: the box's state, lent (AppCore::find_state)
    void find_say(const std::string& text);      // appfind.cpp: a word said as the box says it
    // Vendored and generated code (appfind.cpp): why a file is that (""
    // if it is not), noted on a document as it opens, a word on why an edit
    // is refused (true: it was), and the person's leave to change it.
    std::string vendor_reason(const std::string& full, std::string_view head) const;
    void vendor_note(Doc& d);
    bool vendor_refuse(Doc& d);
    void text_note(Doc& d);  // a file as it opens: large (no server, no wrap), invisible characters, mixed line ends, said once (appbigfile.cpp)
    void large_allow();
    void invisible_next();
    void invisible_remove();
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
    // Commands run, looked back on (appcmduse.cpp): how often, the answers
    // their questions had, the last one again, and what opened what.
    struct CmdUse;
    CmdUse& cmd_use();
    static std::string command_uses_old_file(bool keeps);  // the file the commands run lately were kept in before
    void command_uses_read();
    void command_ran(std::string_view title, RunBy by);  // as it is about to run
    void command_count(const std::string& title, RunBy by);
    void command_depth(int by);
    // The likeliest first (appactionrank.cpp; the sums: actionrank.hpp). The
    // places of commands (by title; `id`s as PaletteItem's), and of a menu's
    // items by what they are counted as; none where
    // editor.likeliest_first is off. An item picked, counted.
    std::vector<ActionPlace> command_places(const std::vector<std::string>& titles, const std::vector<u32>& ids);
    std::vector<ActionPlace> menu_places(const std::vector<ActionSeen>& items);
    void menu_picked(const std::string& key);
    std::vector<ActionPlace> places_by_use(const std::vector<ActionSeen>& seen, bool menu);
    static u32 needs_of_file(const std::string& path, bool* alone = nullptr);  // the kinds of project a file is part of (alone: it says so by itself)
    void commands_used_tab();
    void command_uses_forget_all();
    void command_asks(const std::string& prompt, AskKeep keep);  // the box has a question of blit's own
    std::function<void()> command_answered(CommandAnswer a);  // (what it gives back takes the answer out again: it was refused)
    bool command_answer_step(int by, const std::string& typed, std::string* out);
    void find_kept(const char* field, const std::string& text);  // the find box's own: what was looked for in each of its fields
    bool find_kept_any(const char* field);
    bool find_kept_step(const char* field, int by, const std::string& typed, std::string* out);
    bool answer_shown(const char* field, const std::string& typed);  // an earlier answer, or search (`field`: whose; null: the question's), is what the box shows
    void answer_forget(const char* field, std::string* typed);       // that one forgotten, and the next shown
    void command_key_elsewhere(const SDL_KeyboardEvent& k);  // (appcommands.cpp)
    void command_input(OpenBy by, const std::string& word);  // a key pressed, or a click
    void command_is_careful();  // the command under way asks to be sure, or writes to hardware
    void command_repeat(bool fill);
    void command_replay();
    void command_box_shut();
    void open_event(int code);  // a thread's news (its Wake; -1: a file from the system)
    void open_event_over();
    void open_see(const OpenCause* given = nullptr);
    void open_script(int fn, const char* what);  // (a script's call over, its function at `fn`)
    std::string open_why_text();
    void open_why_tab();
    // While it is there, what opens is for this reason ("Why did this open?").
    struct OpenScope {
        App& app;
        std::unique_ptr<OpenCause> cause;
        OpenScope(App& a, OpenBy by, std::string what = {}, std::string setting = {});
        ~OpenScope();
        OpenScope(const OpenScope&) = delete;
        OpenScope& operator=(const OpenScope&) = delete;
    };
    bool panel_tab_here(u32 tab) const;  // apppanel.cpp: whether a tab of the side panel is one this window has (the Notes window: not those of builds and boards)
    std::string kept_file(const char* name) const;  // appstart.cpp: a file of blit's own beside `recent` ("": this run keeps none)

    // Looks and motion (appfx.cpp).
    struct Fx;
    enum : int { kFxCompletion, kFxDoc, kFxHover, kFxSignature, kFxMenu, kFxGhost, kFxFinder, kFxScript, kFxToast, kFxKeys, kFxKinds };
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
    bool fx_fading_ = false;  // and all of it only fades (nothing changes place): fewer will do

    // Modal editing: VimFeature (appvim.hpp) has the keys, the bottom line,
    // the matches lit, :!, the command-line window; App keeps the engine
    // (vim_) and carries out what it asks for after keys (appvim.cpp).
    VimFeature& modal();
    void vim_create();
    void vim_attach();     // (these five ask VimFeature)
    void vim_language();
    bool vim_selection(u64* lo, u64* hi) const;
    void vim_mouse();
    int vim_px() const;
    std::string indent_unit();
    void vim_after(u32 result);
    bool vim_list(const VimRequest& q);  // :ls :b :cd :windo, blit's :Calc and the like; false: not one of them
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
    struct ProjectMade;
    void project_created(const ProjectMade& made);
    void pypi_listed(std::vector<VcpkgPort> got, std::string why);
    void project_wait();    // (for the tests: until what the form waits for has come)
    std::string project_dump();
    std::string project_note();   // the chosen row's note as drawn under it (for the tests)
    std::string project_offer();         // and those blit can install offered (a message with Install on it): which of them it can install, in words
    std::string project_lacks();  // what the chosen kind needs that the machine has not got ("" all there, or not looked at yet)
    std::string project_facts_dump();
    void project_cells(u32 cols, u32 rows);
    void project_facts();  // what the machine the project goes on has (vcpkg, ROCm, GPUs, uv, pkg-config), looked for on a thread
    void project_facts_wait();  // (for the tests)
    void project_facts_apply();
    void start_sync();  // what the start screen shows has been found (Wake::kStart)
    void project_libraries(const std::string& typed = {});
    void recent_add(const std::string& path, bool dir);
    void recent_drop(size_t item);  // an item of the start page taken off its list

    // Sessions (appsession.cpp): what was open in each project folder (the
    // tabs and splits, each file's cursor and view, the side panel, the
    // Build tab's task), kept beside `recent` and brought back when the
    // folder is opened again. Files are read and written on threads.
    struct SessionUi;
    struct Session;
    void session_create();     // init: the Recent folders' tab counts, read on a thread meanwhile
    bool project_open(const std::string& dir);  // a folder opened to work in: the last one's session kept, this one's back (true: it came back)
    void worktree_open(const std::string& dir, const std::string& from);  // another working tree, so: with no session, from's tabs at their places in it
    // The project folder's, as things are now: when the folder changes
    // (kSaveAway: the unsaved snapshots go with the tabs), on quit (kSaveQuit: the
    // snapshots of what is left with changes, none after "Don't Save"), and on the
    // snapshots' timer (kSaveTimer).
    enum SaveWhy : u8 { kSaveAway, kSaveQuit, kSaveTimer };
    void session_save(SaveWhy why = kSaveAway);
    // Unsaved snapshots: the text of each tab with changes not saved (a new
    // file's too), written on the session's writer a while after typing,
    // brought back with the folder (a window's with none, and the scratch
    // tabs: as blit starts) after blit was ended without asking.
    void snap_save(SaveWhy why, bool scratch_kept);
    void snap_written(const std::string& dir, const std::set<std::string>& failed, bool ok, const std::set<std::string>& taken, const std::string& err);
    void snap_note();          // a frame drawn: a snapshot due in a while, if none is
    void snap_tick();          // (the main loop's: one due, taken)
    int snap_wait_ms() const;
    // editor.autosave (appautosave.cpp): files with changes saved by themselves.
    struct Autosave;
    std::shared_ptr<Autosave> autosave_;
    bool autosaving_ = false;      // a save under way is one of those: nothing asked, nothing reformatted
    Autosave& autosaved();
    void autosave_note();          // a frame drawn: which documents changed, and when
    void autosave_blur();          // blit is behind another program: every file with changes
    void autosave_tick();          // (the main loop's)
    int autosave_wait_ms() const;
    bool autosave_wants(Doc& d);   // it may be saved with nobody asked
    bool autosave_conflict(Doc& d);  // (another machine's, saved so, had changed there: said, not asked)
    bool autosave_sent(const Doc& d);  // whether the last save of it there was by itself (told once)
    bool snap_settled() const;  // (tests: no snapshot due, and the session writer idle)
    void snap_soon();           // (one due in a while from now, whatever was)
    void snap_restore(const std::string& folder, const std::vector<UnsavedText>& named);
    bool snap_put_back(Doc& d, const UnsavedText& was, const std::string& text, bool same, const char* why);
    void snap_restore_loose();  // (as blit starts: those of no project folder)
    void snap_remote_opened(Doc& d);  // (another machine's file come: its snapshot put back, if one waits for it)
    void snap_remote_refused(const std::string& path);  // (it cannot be read: its snapshot in a new tab)
    void snap_unwritten(const std::string& path, std::string text, i64 stamp);  // (a save there failed, its tab closed: its text put back)
    static bool state_file_write(const std::string& path, std::string_view text);  // (beside it, then in its place)
    void state_run(std::function<void()> f);           // (on the session's writer thread, in turn)
    void state_write(std::string file, std::string text);  // (a state file written there)
    void state_merge(std::string file, std::function<std::string(std::string_view was)> with);  // (one that another blit may write too: read again and written there, one blit at a time)
    u64 undo_trimmed_ns_ = 0;  // (when the undo table was last kept under its cap: once a minute at most)
    std::vector<u64> undo_later_;  // (a session's tabs whose undo histories are read once the window is up)
    void undo_later_take();
    u64 snap_due_ns_ = 0;
    bool quit_discard_ = false;  // quitting after "Don't Save": what is unsaved goes
    int session_tabs(const std::string& dir, bool wait = false);  // how many tabs its session brings back; -1: none
    bool session_arrived(Pane& p, Doc& d);      // a file from another machine is in its tab (true: one a session opened)
    bool session_dropped(u64 doc, const std::string& why);  // one that could not be read (why: "" not there): a session's goes quietly
    std::string session_dump();
    std::string session_text();
    void session_apply(Session& st);
    const std::string& session_folder() const;  // the folder the window's session is of ("": none is open)
    void session_leave(const std::string& was, const std::string& now);  // the last folder's tabs closed (another folder with no session of its own)
    void panel_session(bool* open, std::string* tab, int* cols) const;  // (apppanel.cpp)
    void panel_session_set(bool open, const std::string& tab, int cols);
    std::string build_chosen() const;  // (appbuild.cpp) the Run button's task
    bool build_chosen_auto() const;    // (appbuild.cpp) it is blit's default, not one chosen
    std::string build_program_seen();
    std::string build_program();  // (appbuild.cpp) the program the folder's build made, for Debug and Profile with none chosen
    bool run_config_choose(const std::string& name);
    void build_show_first_problem(u64 doc);  // (a failed run's output scrolled to where its first problem is said)
    std::shared_ptr<SessionUi> session_;
    bool restoring_ = false;  // files opened by a session do not go into `recent`
    u64 session_gen_ = 0;     // counts up whenever a Recent folder's tab count may have changed

    // Files on other machines (appremote.cpp, a class of its own: RemoteFeature).
    bool remote_busy() const;  // (scripted runs: something is still on its way, or a folder tab read or changed)
    void find_remote_ready();  // (appfind.cpp) a folder there listed: the box that opens files asks again
    // (app.cpp) A file from another machine is in its tab: what opening a
    // file starts (its line gone to, its colours, its server, the session's
    // place in it, the recent files, the scripts told).
    void remote_opened(Pane& p, Doc& d, bool fresh);
    std::string panel_folder_at(float x, float y);  // (apppanel.cpp) the tree's folder at a point of the window ("": not on the Files tab)
    // (appforward.cpp) The Ports tab: every port reached, and those listening
    // on the project's machine; new ones found there offered as they come.
    // A thread of the copies' kind (a copy, a folder tab read or changed, a
    // machine's room looked at), kept until it ends: those that have are
    // let go as the next starts, and all are stopped and joined as blit
    // goes (copy_threads_end, from ~App), before what they hand their news
    // to is gone.
    void copy_thread(std::function<void(std::stop_token)> work);
    void copy_threads_end();
    // A program run on a machine (host "": this one), what it said given to
    // `done` on the main thread: a dev container's docker on another machine.
    void host_run(const std::string& host, std::vector<std::string> argv, std::string cwd, std::function<void(int, const std::string&, const std::string&)> done, bool whole = false);
    // Work for the main thread, from any thread (run on Wake::kMain). A
    // worker that may outlive the App posts through main_.handle(), not
    // through `this`: once the App goes, that is dropped, not run.
    MainQueue main_{[] { post_wake(Wake::kMain); }};
    std::vector<std::shared_ptr<class Engine>> host_runs_;  // (main thread) host_run's, until they end
    struct CopyThread {
        std::shared_ptr<std::atomic<bool>> ended;
        std::jthread thread;
    };
    std::vector<CopyThread> copy_threads_;  // (after main_, which they post to: joined before it goes)
    // Quitting, with programs kept working on other machines: whether they
    // are kept running or ended, asked (false: quitting is called off).
    bool remote_quit_jobs();
    bool panel_busy() const;  // (apppanel.cpp) the file tree is reading folders, or changing another machine's files
    // Archives as folders (apparchive.cpp): a file of one opened (taken out
    // to the cache first), and all of one taken out to a folder asked for,
    // here or on another machine (written there by its agent).

    // Profiling (appprofile.cpp): the side panel's Profile tab, a tab for
    // each profile (a flame graph and the functions), inline performance labels.
    void panel_show_profile();

    // The project's shape (apparch.cpp, archmodel.hpp): what changes with
    // the file in front, files that change together with no link, the
    // folders' dependency matrix, the code against a sketch of its
    // architecture, the hotspot map, docs' code references that went stale,
    // and decision records with the code that cites them.
    i64 problem_picked() const;  // the build's problem picked in the Problems tab while it has the keyboard (-1: none)
    // Around the build (appcxxtools.cpp): CMake's cache, variables,
    // generator expressions and targets; a compiler cache's hits;
    // undefined references; two compilers' assembly.
    const std::vector<ProblemFile>& problem_files();  // the language servers' problems the Problems tab shows: all, or what its filter leaves
    bool problem_built_shown(size_t i) const;         // (and of the build's, problem i; after problem_files)
    void problems_filter(const ProblemFilter& f);     // (and says what is hidden now)
    void problems_filter_severity(u8 most);
    void problem_hide_rule();  // the rule of the one picked, or on the cursor's line
    void problem_copy();       // its place and message (a note's, where one is picked)
    void problem_menu(int x, int y);
    i64 problem_at_hand();     // the one picked while the tab has the keyboard, else the one on the cursor's line, else the one picked (-1: none shown)
    std::string problem_rule(size_t i);
    std::string problems_kept() const;  // the filter as a folder's session has it
    void problems_keep(const std::string& kept);
    void problems_merge_toggle();  // the Problems tab: the build's and the language servers' in one list, or apart (apppanel.cpp)
    // A file's assembly beside it (appasm.cpp).
    // The ISA tab's own (appisa.cpp): a HIP file's or a program's GPU code,
    // its kernels' resources after their definitions, PC samples beside it.
    // The GPU's smaller tools (appgpukit.cpp): the project's ROCm, GPU
    // architectures, GPUs and clangd's view of HIP files; the occupancy
    // calculator and the architectures' figures; the ISA compared; hipify
    // shown first and the porting lint; parameter sweeps.
    // The Trace tab (apptrace.cpp): "Open a trace…", its readers, its cells, its keys.


    bool doc_in_place(Pane* in, size_t in_at, std::shared_ptr<Doc> fresh);  // (apptabs.cpp: a tab that was to show a file's text given to another kind)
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
    void wave_first_decoder(WaveView& v, const std::string& line);
    void wave_first_rows(WaveView& v, std::function<WaveFirst(const Wave&)> first);
    void wave_timing_log(const std::string& dump, const std::string& text);  // a run's output: its timing violations marked on the dump it wrote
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
    // The time bus (apptimebus.cpp, timebus.hpp): one shared time cursor for
    // the wave, trace and log tabs, synced each frame (each tab's cursor moved
    // by hand published, and the others moved to it); its commands and page.
    TimeBus& time_bus();
    void time_bus_sync();
    void time_bus_show();
    std::string time_bus_dump();
    std::shared_ptr<TimeBus> time_bus_;  // (made on first use: a shared_ptr, so that app.hpp need not know it whole)
    std::map<u64, u64> time_bus_clock_gen_;  // (each board clock's pairs as last taken: its tab's link tab's gen)
    // A dump that changes (a rerun, or a simulation still writing it): read
    // again or read on, once its tab is on show; one shown or read again
    // for a run that ended (appsim.cpp).
    void wave_read_if_changed(struct WaveView& v, bool known);  // appwave.cpp: a dump changed on disk read again, its tab behind or not
    void wave_recheck();
    void wave_show(const std::string& full, bool front, bool again);
    void wave_changed(const std::string& full);
    // A PPK2's power trace (appppk2.cpp).
    // Bench instruments over SCPI (appscpi.cpp): a tab on each, its link on a thread; a scope's
    // traces (apposcilloscope.cpp) and the supply rails (apprails.cpp).
    // A BLE explorer (appble.cpp): a scan, one device's GATT in a tab.
    // A USB device's descriptors (appusbdesc.cpp).
    // MCUboot (appmcuboot.cpp): an image signed, one shown, the slots read.
    // A CAN bus (appcan.cpp): watched (candump, python-can) or a log read,
    // through the project's DBC, into a tab and a wave; a frame sent.
    std::string wave_frames(int ms);  // (the tests: frames drawn while the main loop runs)
    bool wave_until(const std::string& path);  // (the tests: the main loop run until a writer is done, and settled)

    // Terminals (appterm.cpp): a tab running a shell, here or on another
    // machine (termtabs.hpp: what they show and are asked; TermsFeature,
    // appterm.hpp, has them and lends them the app's services).
    TermsFeature& terms();
    std::vector<TermView*> term_views() const;  // those in front of their splits
    // A terminal tab in dir (the working folder when none): a login shell, or
    // `command` run by sh, whose tab stays when it ends and says how (and
    // keeps `title`). Its document's id; 0 if it could not start.
    // (A command's output is read for problems, with init.lua's `matchers`,
    // and for crash dumps, decoded as `crash` says.)
    u64 term_open(const std::string& dir = {}, const std::string& command = {}, const std::string& title = {}, std::string_view hint = {}, bool console = false,
                  std::shared_ptr<const BuildMatchers> matchers = {}, const CrashOptions* crash = nullptr, bool outlives = true);
    // Terminals whose programs outlive blit (termkeep.hpp; terminal.keep):
    // whether this run has any to do with them (not a scripted run, but for
    // the tests' own; not --clean, nor the Notes window); one joined, in the
    // terminals' split (0, and said: it could not be); all of them told the
    // folder worked in, which brings them back, and, as blit goes, left running.
    bool terms_keep() const;
    u64 term_join(const KeptInfo& k, bool focus);
    void terms_belong();
    void terms_stay();
    // What a task's or a run's crash dumps are decoded with: the ELF of its
    // run configuration's board (else the newest the build made), and its
    // panic formats (appcrash.cpp).
    // A serial monitor's tab (appterm.cpp): a terminal whose program is the
    // device on a port, in the terminals' split (its crash dumps decoded as
    // `crash` says); a tab's, if it is one; every one, hidden ones too; and
    // bytes to a terminal's program, as typed.
    u64 term_open_serial(const SerialPortId& id, const SerialConfig& cfg, SerialReturn ret, const CrashOptions& crash, bool lent);
    u64 term_put_monitor(std::shared_ptr<TermView> v, const std::string& title, bool focus);  // (in the terminals' split)
    // A board's stream's tab (appterm.cpp, linktab.hpp): an RTT channel, its
    // semihosting output; a tab's, if it is one; every one; and any monitor
    // tab's stream (a serial port's or a link's).
    u64 term_open_link(LinkSpec spec, const CrashOptions& crash, bool focus);
    // Ports on another machine reached as ports here (appforward.cpp,
    // forward.hpp): "Reach a port on the project's machine…" and "Stop
    // reaching a port on another machine…"; what goes wrong with one said.
    std::string py_code_;  // code sent to the Python console before it could start (its Python not known yet)
    // The Python console, in the terminals' split (appterm.cpp).
    static std::string python_named(const std::string& python, const std::string& root);  // (as a message names it)
    TermView* py_console(bool keyboard);
    void py_send(std::string code);
    // The Python console's variables, and a value of its, as tables (apppyconsole.cpp).
    void py_send_lines();
    // Benchmark results (appbenchres.cpp): kept with the power state, two compared.
    // The Report view (appreport.cpp): an FPGA tool's report's sections and tables.
    // Projection boxes (appproj.cpp): a Python function's example call run
    // as typing pauses, the values each line set beside it.
    // Code variants (appvariant.cpp, variants.hpp), and where a file came
    // from: each run kept with what it read and wrote (appprov.cpp).
    // Firmware under QEMU recorded, and replayed stepping back (appqemu.cpp).
    // The terminals' split along the bottom, the one the build's output
    // uses too: Ctrl+` shows it with the keyboard on its terminal, and
    // with the keyboard there hides it and gives the keyboard back to the
    // text (its programs keep running); Ctrl+Shift+` opens another there.
    struct TermDock;
    TermDock& term_dock();
    void term_toggle();
    void term_new();
    void term_new_here();
    void term_rename();                                // the terminal in front given a name, asked for
    void term_name(Doc& d, const std::string& name);  // that name on its tab whatever its program says ("": its program's again)
    Pane* dock_show(Pane* above);  // on show, brought back, or made below `above` (nullptr: no room)
    Pane* dock_pane() const;       // on show: the split; else nullptr
    bool dock_hidden_is(u64 id) const;  // (that split is the one hidden)
    bool dock_hidden() const;      // hidden, with what it had
    Pane* open_target();           // where a file or a view opened now goes: the split in front, not the terminals' (appterm.cpp)
    void dock_hide();
    void each_tab_any(const std::function<void(Doc&)>& each);  // every tab, the hidden terminals' split's too
    Doc* find_doc_any(u64 id);                                 // a tab by its id, the hidden terminals' split's too
    bool term_may_close(size_t i);  // the tab's program still running: asked first (false: the user said no)
    void tab_go(u64 id);  // a tab to the front with the keyboard, the terminals' split shown for one of its own (gone since: nothing)
    void term_sync();
    void term_layout(FrameDesc& fd, bool drawer = false);  // (drawer: that one's alone, else the splits')

    // The performance HUD (appperfhud.cpp, perf.hud): its lines, the memory
    // it shows (read twice a second), its box (x y w h, px; w 0: none); and
    // the chords kept for a crash report (perfhud.hpp's ring).
    struct PerfLine {
        std::string text;
        u32 ink = 0, style = 0;
    };
    struct PerfMemory {
        u64 resident = 0, peak = 0, own = 0, text = 0, lua = 0, atlas = 0, terms = 0, pictures = 0;
    };
    static constexpr u32 kPerfGraphRows = 2;
    void perf_note_key(const SDL_KeyboardEvent& k);
    void perf_memory(bool hud);
    int perf_wait_ms() const;
    std::vector<PerfLine> perf_lines();
    void perf_layout(int w, int h, FrameDesc& fd);
    std::string perf_dump();
    PerfMemory perf_mem_;
    u64 perf_mem_ns_ = 0;
    bool perf_mem_full_ = false;  // (the last read had the parts' sizes, the HUD's)
    TextBox perf_text_;
    int perf_box_[4] = {};
#if BLIT_DEV
    // The inspector of blit's own interface (appuiinspect.cpp): null while
    // it is off. Its hooks: before a window's frame is drawn and after, at
    // the end of a frame's layout, and before an event is handled (true: it
    // was the inspector's).
    struct UiInspect;
    std::shared_ptr<UiInspect> ui_inspect_;
    void ui_inspect_toggle();
    void ui_inspect_frame();
    void ui_inspect_drawn();
    void ui_inspect_layout(int w, int h, FrameDesc& fd);
    bool ui_inspect_event(const SDL_Event& e);
    std::string ui_inspect_dump(const std::string& what);  // (the tests: see its definition)
#endif
    bool term_hit(int px, int py, Pane** pane);
    bool term_dropped(const std::string& file, float x, float y);  // a file dropped on a terminal: its path typed there (false: not onto one that is typed into)
    bool term_mouse_down(const SDL_MouseButtonEvent& b);
    bool term_mouse_motion(const SDL_MouseMotionEvent& m);
    void term_mouse_up();
    bool term_wheel(const SDL_MouseWheelEvent& w);
    void term_end();  // (the tests: the program of the terminal in front, else the hidden split's, ended, 10 s at most)
    // Copy mode, Vim's Normal mode over the terminal in front's lines (Ctrl+\ Ctrl+N).
    void term_copy_mode();
    // The lines selected (else the cursor's) to the terminal last used (else a new one), and run.
    void term_send_lines();
    void term_send_text(const std::string& text);
    u64 term_last_ = 0;  // the terminal that last had the keyboard
    Doc* term_front_or_last();
    // (A session's) the folder's terminals back, in the split along the
    // bottom: those still running joined (ids: each shell's in the session,
    // "" for one not kept), and, if `shells`, new shells for the rest in the
    // folders theirs were in. (ids null: a layout's, new shells alone.)
    void term_restore(const std::vector<std::string>& dirs, const std::vector<std::string>* ids, const std::vector<std::string>& names, bool shells);
    void fold_lines(Doc& d, std::vector<std::pair<u64, u64>>* out);  // every fold of the file as it is on show, by its first and last lines (zj, [z)
    void fold_restore(Doc& d, const std::vector<std::pair<u64, u64>>& folds);  // (a session's) folds closed again: header and last lines
    // A follow-file tab: the file in front (or `path`), followed as it grows
    // (tail -F, there for a file on another machine), beside it.
    void term_follow(const std::string& path = {});

    // Every command and its keys (appcommands.cpp): the command search, and
    // the keys for what had none.
    struct Commands;
    struct CommandReg;                                        // what an area's commands are added through (appcommands.hpp)
    template <class Area> void commands_add(CommandReg&);     // each area's commands, defined in that area's file
    template <class> friend struct CommandArea;               // (its registrar)
    struct PaletteItem {
        std::string title, keys;
        u32 id = 0;
        int state = -1;  // a command that turns something on or off: whether it is on now (-1: not one)
    };
    static constexpr u32 kMappingItem = 0x40000000u;  // (a PaletteItem's id: a script's mapping of one chord, by its place)
    void commands_create();
    bool command_key(const SDL_KeyboardEvent& k);
    bool debug_step_key(const SDL_KeyboardEvent& k) const;  // whether it is a key, now, of a command that steps a debug session (Commands::Command::steps)
    bool command_has_key(const SDL_KeyboardEvent& k) const;
    bool command_key_moved(const Chord& k) const;
    std::vector<PaletteItem> palette_items(bool all = false);  // (all: those for a kind of tab not in front too)
    // The key that does a command now (its title whole, else the first that
    // starts so): the first of its keys that Vim would not take (the tests'
    // keyof:). False if there is no such command or it has no keys.
    bool command_key_now(std::string_view title, SDL_KeyboardEvent* out);
    std::string command_clashes();  // (for the tests: chords two commands have)
    std::vector<std::string> commands_with_key(const SDL_KeyboardEvent& k) const;  // the commands a chord is a key of
    // The keys' conflicts (appcommands.cpp).
    std::vector<std::pair<const char*, std::vector<KeyConflict>>> key_conflicts(bool scripts);
    static std::string keys_conflict_text(const std::vector<std::pair<const char*, std::vector<KeyConflict>>>& found);
    void keys_conflicts();
    void keys_problems(const std::vector<std::pair<const char*, std::vector<KeyConflict>>>& found);  // in the Problems tab
    void keys_changed();        // a script was saved: those in the Problems tab as they are now
    bool keys_listed_ = false;  // the report was asked for
    u64 keys_set_ = 0;          // their set of problems (0: none yet)
    void text_tab(const std::string& title, const std::string& text);  // a read-only tab of text (the one of that title again, if it is there)
    // Messages muted by kind (notify.muted, applua.cpp): a kind is the message's first
    // line with its numbers, paths and quoted words made general.
    static std::string notify_kind(const std::string& text);
    bool notify_muted(const std::string& text) const;
    void notify_mute(const std::string& kind, bool mute);
    void mute_choose();
    void unmute_choose();
    bool toast_menu(const SDL_MouseButtonEvent& b);  // a right click on a message: mute its kind
    // A folder's own files wait for trust (trust.hpp, appsession.cpp): offered once a run,
    // without stopping anything, in a message whose button opens a box with
    // Trust and Not now; trusted, they are read again.
    void trust_check(const std::string& dir, bool again = false);  // (the folder worked in, as it becomes that)
    struct TrustAsk;  // what waits, as it was looked at
    static TrustAsk trust_look(const std::string& dir);
    void trust_offer(const TrustAsk& a);
    void trust_show(const std::string& dir);
    void trust_ask(const TrustAsk& a);
    void trust_folder(const std::string& dir);
    static std::string trust_lets(const std::string& dir);  // (what trusting it lets run, for a box that asks for one thing)
    void trust_here();
    void untrust_here();            // "Stop trusting this folder"
    void local_ignored_check(const std::string& dir);  // .blit/local.lua kept out of git, or offered to be
    void local_settings_open();                        // .blit/local.lua opened (made, and ignored, if it is not there)
    // Perspectives (appworkspaces.cpp): layouts by name, the splits, their
    // tabs, the side panel and the dock, kept in the workspace (blit's state
    // folder, not the project); "debug" switched in while a debug session
    // runs (layout.debug). blit.layout.save and the rest are these.
    std::vector<std::string> perspective_names();
    bool perspective_save(const std::string& name);
    bool perspective_restore(const std::string& name, bool remember = true);
    bool perspective_delete(const std::string& name);
    void perspective_save_ask();
    void perspective_choose();
    void perspective_delete_choose();
    void layout_debug_follow();  // (each turn: a debug session begun or ended)
    std::string layout_text();                         // (appsession.cpp: the window's arrangement, as a session has it)
    bool layout_apply_text(const std::string& text);
    bool layout_applying_ = false;        // (session_apply: the files not in the layout stay, in the split with the keyboard)
    bool layout_debugging_ = false;       // (the debug layout is in, since a session began)
    std::string layout_before_debug_;     // (what to go back to when it ends)
    // The background jobs; an event taken in, timed (app.cpp: the slow ones
    // logged by DiagFeature, appdiag.hpp).
    void handle_timed(const SDL_Event& e);
    struct JobItem {  // (a row of the list of running jobs, in words)
        std::string what;
        std::function<void()> cancel;  // (null: cannot be stopped from here)
    };
    std::vector<JobItem> jobs_list();
    void jobs_cancel_choose();
    u64 jobs_drawn_s_ = 0;  // (the second their times were last drawn in)
    static std::string program_words(const std::vector<std::string>& argv);
    void script_program(u64 id, const std::string& words, const std::string& host);  // a plugin's program on that list, until its end (applua.cpp)
    bool script_program_stop(u64 id);
    // The file (or folder) shown in the system's file manager (appdesktop.cpp).
    void reveal_in_file_manager(const std::string& path);
    // The file opened with the program the system has for its kind; one that
    // is a program itself, which that would run, is asked about first.
    void open_with_system(const std::string& path);
    // The instance socket's scripts (blit --remote-*, appinstance.cpp): a command run, Lua
    // run, the state as JSON.
    std::string remote_state_json();
    std::string remote_answer(const InstanceAsk& ask);
    std::string remote_eval(const std::string& eval);  // (applua.cpp)
    bool debug_view_run(int fn, const std::string& type, const DebugValue& v, ScriptDebugView* out);  // (applua.cpp, ScriptAccess's)
    // A finished job's notification of the system's (behind another window, past notify.job_seconds): a click on it brings the tab back.
    void job_notify(const std::string& title, const std::string& body, u64 doc, u64 started_ns);
    void text_new(const std::string& text);  // a new tab, never saved, with this text in it (stdin's)
    bool command_run_named(std::string_view title, RunBy by = RunBy::kButton);  // a command of the command search's, by its name (appcommands.cpp)
    void palette_open();
    void palette_keys();  // appfind.cpp: the command search, looking up the next keys pressed
    void palette_do(u32 id, RunBy by);  // (palette_run's own part)
    void palette_run(u32 id, RunBy by = RunBy::kButton);
    void menu_create();  // the macOS menu bar's File, Edit, View, Go, Run and Help
    void menu_take();    // what was clicked in it, run
    void menu_keys_sync();  // its keys as the commands have them now (init.lua's blit.keys)
    void menu_filter();  // its items for kinds of target the project has not, hidden (and shown again)
    static std::string chord_text(SDL_Keycode key, SDL_Keymod mod);
    void tab_shift(int by);

    // The features that are classes of their own (appcore.hpp), each
    // owning its state and reaching the rest of blit through AppCore, which
    // App lends them (App::Lent); made together when one is first asked for.
    struct Lent;
    struct Features;
    struct FeaturesGone {
        void operator()(Features* f) const;
    };
    std::unique_ptr<Features, FeaturesGone> features_;
    Features& features();
    UlpFeature& ulp();
    SpiceFeature& spice();
    WokwiFeature& wokwi();
    ProfileFeature& profiling();
    AsmFeature& assembly();
    MutationFeature& mutation();
    KicadFeature& kicad();
    KicadProbeFeature& kicad_probe();
    CxxLayoutFeature& cxx_layouts();
    DevicetreeFeature& devicetree();
    BoardSimFeature& board_sim();
    HostLogicFeature& host_logic();
    SimCompareFeature& sim_compare();
    CxxToolsFeature& cxx_tools();
    CppDepthFeature& cpp_depth();
    SlowBuildFeature& slow_builds();
    IncludeCostFeature& include_costs();
    TestsFeature& testing();
    ClangFeature& clang_tools();
    CmakeFeature& cmake();
    BazelFeature& bazel();
    SpackFeature& spack();
    ProjFeature& proj_boxes();
    SpellFeature& spelling();
    LibraryFeature& doc_library();
    NotesFeature& notes();
    NoteHealthFeature& note_health();
    NoteLinksFeature& note_links();
    NoteLiveFeature& note_live();
    const NoteLiveFeature& note_live() const;
    NotePropsFeature& note_props();
    NoteQueriesFeature& note_queries();
    NoteRunFeature& note_run();
    RunbookFeature& runbooks();
    CellSliderFeature& cell_sliders();
    CellInputFeature& cell_inputs();
    CellPinsFeature& cell_pins();
    NoteResultsFeature& note_results();
    CodeNotesFeature& code_notes();
    LiterateFeature& literate();
    NotesHereFeature& notes_here();
    ReqTraceFeature& requirements();
    NoteMoveFeature& note_moves();
    NotePlanFeature& note_plan();
    NoteTableFeature& note_tables();
    CiteFeature& cites();
    PictureLinkFeature& picture_links();
    ExportFeature& exports();
    NoteNotebookFeature& note_notebooks();
    HighlightFeature& highlights();
    NoteCardsFeature& note_cards();
    HexDiffFeature& hexdiffs();
    ForwardFeature& forwards();
    KeptTermsFeature& kept_terms();
    KeptKernelsFeature& kept_kernels();
    FpgaResultsFeature& fpga_runs();
    IocFeature& cubemx();
    FloorplanFeature& floorplan();
    AsicFlowFeature& asic_flow();
    NetlistFeature& netlist();
    BinaryFeature& binary();
    AudioFeature& audio();
    ShaderFeature& shaders();
    GraphicsFeature& graphics();
    HeapMapFeature& heap_map();
    FpgaUseFeature& fpga_use();
    PowerActivityFeature& power_activity();
    ContainersFeature& container_tabs();
    ThrowawayFeature& throwaways();
    SlurmFeature& slurm();
    GiteaServer& gitea();
    GitHubServer& github();
    GitLabFeature& gitlab();
    GpuDumpFeature& gpu_dumps();
    JsonTreeFeature& json_trees();
    MessagesFeature& messages();
    IlaFeature& ila();
    BusRegsFeature& bus_regs();
    TrigFeature& triggers();
    InsnFeature& custom_insns();
    PipelineFeature& pipelines();
    WaveSaveFeature& wave_saves();
    WaveScriptFeature& wave_scripts();
    DesignGraphFeature& design_graphs();
    CheckpointFeature& checkpoints();
    CosimFeature& cosim();
    SimDebugFeature& sim_debug();
    ProjectFilesFeature& project_files();
    CellDebugFeature& cell_debug();  // a notebook's cell debugged in its kernel (appcelldebug.hpp)
    ScriptDebugFeature& script_debug();  // blit's own scripts debugged, their events traced (appscriptdebug.hpp)
    CiFeature& ci();
    FolderCompareFeature& folder_cmp();
    BoardActionsFeature& board_tools();
    ReportFeature& fpga_reports();
    QemuFeature& qemu();
    MexFeature& mex();
    McaFeature& mca();
    SimFeature& sim_runs();
    LogFeature& system_log();
    DocsetsFeature& docset_pages();
    VhdlBenchFeature& vhdl_benches();
    IssuesFeature& issues();
    ProbesFeature& probe_picker();
    ArchiveFeature& archives();
    FwLibsFeature& fw_libs();
    BitFieldsFeature& bit_fields();
    NumberFeature& number_tools();
    FloatsFeature& floats();
    RvPlayFeature& rv_play();
    ColourFeature& colours();
    SymbolsFeature& symbols();
    ColumnsFeature& column_tools();
    DatagenFeature& datagen();
    FilterFeature& filters();
    TransformFeature& transforms();
    PacksFeature& packs();
    CaptureFeature& frame_capture();
    ValidUsageFeature& valid_usage();
    FuzzFeature& fuzz();
    TestbenchFeature& testbenches();
    RunsFeature& runs();  // (appruns.hpp: the Recent Runs feed, the Runs tab, what changed)
    EncodingFeature& encodings();
    FpgaMsgFeature& fpga_msgs();
    SysviewFeature& sysview_rec();
    DoctorFeature& doctor_tools();
    FwImageFeature& fwimage();
    VariantFeature& variants();
    CmdBenchFeature& cmd_bench();
    RecoveryFeature& recovery();
    ScratchFeature& scratch();
    BookmarksFeature& bookmarks();
    MacrosFeature& macros();
    ScratchpadFeature& scratchpad();
    DocCommentFeature& doc_comments();
    ExitsFeature& exits();
    ScriptMarksFeature& script_marks();
    ScriptDocsFeature& script_docs();
    IrFeature& ir();
    IrGraphFeature& ir_graphs();
    MemmapFeature& memory_maps();
    HandoffFeature& handoffs();
    PassesFeature& passes();
    ExpandFeature& expander();
    ConceptFeature& concept_failures();
    SigSyncFeature& signatures();
    DataLayoutFeature& data_layouts();  // a struct's layouts compared, and made (appdatalayout.cpp)
    SpeedFeature& speed();  // slow loops and shared cache lines, marked (appspeed.cpp)
    NetPadFeature& requests();    // (appnetpad.hpp: .http files' requests sent, the answers beside them)
    SqlFeature& sql();            // (appsql.hpp: .sql files run on their databases, checked and completed)
    EditorConfigFeature& editorconfig();
    PyEnvFeature& py_env();
    PyImportsFeature& py_imports();
    RegexEnginesFeature& regex_engines();  // (not regexengines.hpp's: the command that tries them)
    DevDocsFeature& dev_docs();
    OwnCrashFeature& own_crashes();
    CrashFeature& crash_decode();
    RtosFeature& rtos();
    StreamHealthFeature& stream_health();
    PioFeature& pio();
    RegsFeature& regs();
    ItraceFeature& itrace();
    ChipFeature& chip();
    BramFeature& bram();
    FlashLayoutFeature& flash_layout();
    ArtifactsFeature& artifacts();  // what a build on another machine made, fetched here (appartifacts.cpp)
    DebugDataFeature& debug_data();
    BundleFeature& bundles();      // debug bundles (appbundle.cpp)
    PrecisionFeature& precision();
    StepCheckFeature& step_check();
    MpiFeature& mpi();             // MPI programs by rank (appmpi.cpp), where their ranks wait (appmpimap.cpp), a variable across them (appmpivalues.cpp)
    MpiMapFeature& mpi_map();
    MpiValuesFeature& mpi_values();
    SpecFeature& specs();          // formal specifications (appspec.cpp)
    SpecRunFeature& spec_runs();   // recorded runs held against one (appspecrun.cpp)
    Ppk2Feature& ppk2();
    PowerFeature& power();
    ScpiFeature& scpi();
    OscilloscopeFeature& oscilloscope();
    RailsFeature& rails();
    DevicesFeature& device_list();  // the Devices tab (appdevices.cpp)
    FarmFeature& farm();           // the Board farm tab (appfarm.cpp)
    DeviceDesk& device_desk();      // who has each device (devicedesk.hpp)
    CanFeature& can_bus();
    DeviceUpdateFeature& device_updates();
    PacketsFeature& packets();
    BusTimingFeature& bus_timing();
    ClockFeature& clocks();
    PinoutFeature& pinouts();
    FlashWearFeature& flash_wear();
    FlashDumpFeature& flash_dump();
    BleFeature& ble();
    KconfigFeature& kconfig();
    StackFeature& stack_depth();
    FoldersFeature& session_folders();
    LfsFeature& lfs();
    EspFeature& esp();
    ContainerFeature& dev_container();
    MatlabToolsFeature& matlab_tools();
    MatlabCheckFeature& matlab_checks();
    MatlabJobsFeature& matlab_jobs();  // the parallel pool and batch jobs (appmatlabjobs.cpp)
    MatlabCheckupFeature& matlab_checkup();
    SyntaxDiffFeature& syntax_diff();
    LibFuzzFeature& libfuzz();
    CozFeature& coz();
    CountersFeature& counters();  // counter groups, the CPU's roofline, contended lines, memory nodes (appcounters.cpp)
    OmniprobeFeature& omniprobe();
    GpuCheckFeature& gpu_check();  // compute-sanitizer and AddressSanitizer on GPU kernels (appgpucheck.cpp)
    GpuRaceFeature& gpu_races();
    CallOrderFeature& call_order();
    PyConsoleFeature& py_vars();
    SlxFeature& slx();
    CythonFeature& cython();
    VulnsFeature& vulns();
    ArrayCmpFeature& array_cmp();
    PgoFeature& pgo();
    HlsFeature& hls();
    GhActionsFeature& gh_actions();
    TrustZoneFeature& trustzone();
    CxxModulesFeature& cxx_modules();
    CompDefsFeature& compiler_defs();
    TodosFeature& todos();
    KanbanFeature& kanban();
    PyAsyncFeature& pyasync();
    MisraFeature& misra();
    RuleCheckFeature& rule_checks();
    ContractsFeature& contracts();
    HdlPkgFeature& hdl_pkg();
    UsbDescFeature& usb_desc();
    SecretsFeature& secrets();
    ConfigSyncFeature& config_sync();
    IrqShareFeature& irq_share();
    FpgaGenFeature& fpga_gen();
    PinsFeature& pins();
    TclFeature& tcl();
    SvFeature& sv();
    HdlFeature& hdl();
    PythonFeature& python();
    PyToolsFeature& py_tools();
    ArchFeature& arch();
    RefactorStepsFeature& refactor_steps();
    PlotsFeature& plots();
    MatlabFeature& matlab();
    MatlabCodeFeature& matlab_code();  // (appmatlabcode.hpp: its checker's fixes, calls hinted from arguments blocks)
    NotebookFeature& notebooks();
    PrFeature& prs();
    GitFeature& git();
    GitMoreFeature& git_more();
    GitAbsorbFeature& git_absorb();
    GitCloneFeature& git_clone();
    GitRemotesFeature& git_remotes();
    GitMailFeature& git_mail();
    RangeDiffFeature& range_diff();
    CompareRunFeature& comparison();
    WorksetFeature& workset();
    UpdateFeature& updates();
    InstallFeature& installs();
    MachineFeature& machine();
    DiskFeature& disk_use();
    PdfFeature& pdfs();
    PcapFeature& captures();
    TableFeature& tables();
    InstanceFeature& instances();
    ShareFeature& sharing();
    RemoteFeature& remote();
    DiredFeature& dired();
    RefactorFeature& refactors();
    HistoryFeature& history();
    DocsFeature& docs();
    DocSearchFeature& doc_search();
    DiagFeature& diag();
    SerialFeature& serial_mon();
    FirmwareFeature& firmware();
    FlashFeature& flashing();
    HwScriptsFeature& hw_scripts();  // boards and devices for scripts (apphwscripts.hpp)
    RttFeature& rtt();
    EmbFeature& embedded();
    ImagesFeature& images();      // (appimage.hpp: the pictures, image tabs, an SVG's picture)
    DiagramRunFeature& diagram_runs();   // (appdiagramrun.hpp: state machines stepped, timing diagrams checked)
    AxiComposeFeature& axi_compose();    // (appaxicompose.hpp: a system of blocks made into HDL)
    SysCanvasFeature& sys_canvas();      // (appsyscanvas.hpp: a system of blocks edited in its diagram tab)
    QueuesFeature& queue_models();       // (appqueues.hpp: a model of queues worked out, a run beside it)
    DiagramViewFeature& diagram_tabs();  // (appdiagramview.hpp: a feature's diagrams in tabs of their own)
    MarkdownFeature& markdown();  // (appmarkdown.hpp: the Markdown preview, a notebook's view)
    LeaderFeature& leader();      // (appleader.hpp: the command menu, what follows a prefix of Vim's)
    LspFeature& lsp();            // (applsp.hpp: the language servers' part of the editor)
    StudioFeature& studio();      // (appstudio.hpp: the studio frame: toolbar, strips, the run chooser)
    PluginsFeature& plugins();    // (appplugins.hpp: what plugins add to the window, their reloads, the right-click menus)
    const PluginsFeature& plugins() const;
    DesktopFeature& desktop();    // (appdesktop.hpp: saving as root, the system's dialogs, an input method, less motion)
    std::vector<const char*> features_busy() const;
    bool feature_busy(std::string_view which) const;  // (busy_now) ppk2, can, scpi, ble, capture, fwimage, probes, markup or simulations at work (false: none made yet)
    DebugFeature& debug();        // (appdebug.hpp: breakpoints, a session, the Debug tab, the debug console)
    const DebugFeature& debug() const;
    Debugger& dbg() const;        // (the debugger itself: what the commands and the tests ask of it that the app need not wrap)
    void panel_show_debug();
    // A view's tab (the debugger's, the features' AppCore::view_open):
    // brought to the front by its document's id, made beside the one in
    // front if it is not open; given its text, coloured in runs, its cursor
    // on a line (apptabs.cpp).
    Doc* view_tab(u64& id, const char* title);
    void view_tab_fill(Doc& d, std::string text, std::vector<u32> off, std::vector<u8> style, i64 line, u64 col);
    void view_tab_tail(Doc& d, u64 from, const std::string& text, const std::vector<u32>& off, const std::vector<u8>& style, i64 line, u64 col);
    // A terminal tab in the terminals' split, the keyboard left where it
    // was (a debugged program's input and output); a terminal's program
    // ended: told, once, by term_sync.
    u64 term_docked(const std::string& dir, const std::string& command, const std::string& title);
    std::unordered_map<u64, std::function<void(int status)>> term_ended_;

    // Building (appbuild.cpp, build.cpp): what the working folder builds
    // with, the Build tab, the Run button at the top right, and the output
    // terminal below the text that runs a task.
    struct BuildUi;  // (builds.hpp: the build's state and logic; BuildUi lends it the app's services)
    Builds& builds() const;  // (the build itself: what the commands and the tests ask of it that the app need not wrap)
    void build_create();
    u64 build_terminal(u64 near, u64 old, const std::string& dir, const std::string& cmd, const std::string& title, const std::vector<std::string>& problems, const BuildTask* task);
    // The Tests tab, test runs and their marks in the text (apptest.cpp).
    // A fault located (spectrum-based, Ochiai): each test run alone with
    // coverage, and the lines the failing ones ran and the passing ones did
    // not, most suspect first, as a heat on the line numbers; a test's
    // feature: the lines it runs that another test, or none of the others,
    // does; a property-based test's cases (Hypothesis's observability),
    // counted (apptest.cpp).
    std::vector<struct TestRunner> test_runners();  // the runners looked for: the built-in ones init.lua left, then its own
    // (The Inspector's: the tests about a word (named after it, defined at
    // the cursor, or failing in the file), each its index, name and last
    // result (TestCase::Result), at most `most`; the most suspect line a
    // located fault scored in lines first..last of a file, and its score
    // (0: none); a number that changes whenever the tests or their results do.)
    // A failed test's assertion, its expected and actual values side by side
    // with what differs marked (tests.hpp's parse_test_failure); a test run
    // over and over until it fails; those that failed and then passed
    // marked flaky (apptest.cpp).
    // Python's project tools (apppytools.cpp): the project environment's
    // packages and how they differ from its lockfile, a dependency added for
    // an import not found, a wheel and sdist built and a wheel's files
    // listed, a pytest fixture's definition, a notebook's outputs kept out of
    // commits, a program run under Valgrind's memcheck, a commit stopped by
    // its pre-commit hook done again with the hook's fixes.
    // A command run in the output terminal (build_command), and what is done once it ends, by its tab.
    std::unordered_map<u64, std::function<void(int)>> ended_then_;
    void panel_show_tests();
    std::string build_root() const;
    bool build_loose_unlisted(const std::string& path);  // (a loose file not among the folder's tasks)
    void build_changed();  // look again (init.lua's systems changed, or Cmd+R)
    bool trusted_to_run(const std::string& root, const std::string& name, const std::string& what, const std::string& whose = {});  // (a simulation's configuration in the folder's .blit, or of whose it is: the same)
    bool trusted_for(const std::string& root, const BuildTask& t);  // (another tool's task or configuration: run only in a trusted folder)
    // The project's active CMake configuration (appcmake.cpp).
    const RunEnvironment* run_environment() const;  // (the one chosen, if any)
    void build_ended(u64 doc, int status, const std::string& missing = {});  // (missing: the program the shell could not find, said)
    void run_closed(u64 doc);  // a run's terminal has closed with its program still going
    void run_told(u64 doc, int status);  // (what run_command was to do as it ended, done)
    bool build_left(u64 doc) const;  // the flash in that tab told the board to run what it wrote, and it went (BuildScan's kLeft): its exit code no failure
    void build_measure();
    int build_reserve(const Pane& p) const;  // the room the Run button takes from p's tab bar
    void build_layout(int w, FrameDesc& fd);
    bool build_mouse_down(const SDL_MouseButtonEvent& b);
    bool build_wait(u64 ms = 60'000);  // (false: still going at its limit)
    std::string build_wait_left() const;  // (what build_wait still waits for, in words)
    void panel_show_build();
    // Tasks of .blit/tasks.json (appbuild.cpp): the variables their commands
    // may name, as they are now; a run's tab closed; the wait until a long
    // task's time on show next changes (-1: none runs, or blit is behind);
    // BuildStart and BuildDone for init.lua (applua.cpp); and (tests) the
    // long runs made older by that many seconds.
    const Doc* build_file_doc() const;
    TaskVars build_vars() const;
    void build_forget(u64 doc);
    bool build_waiting() const;  // (something waits for the folder's tasks to be read)
    int build_wait_ms() const;
    void script_user_event(const std::string& pattern, const std::string& name);  // a User event of blit's own, its data a name
    void script_build_event(bool done, const std::string& name, const std::string& kind, const std::string& command, int status, u32 errors, u32 warnings, bool stopped, double seconds);
    bool front_ = true;  // the window is in front (its focus events say)
    // What each open run's output said was wrong (buildscan.hpp): taken from
    // its terminal as it comes (term_sync), shown in the Problems tab under
    // the run's heading, counted in the status bar (and the last run's on
    // the Run button); gone with the run's tab, or when it runs again.
    void build_found(u64 doc, std::vector<BuildProblem> found);
    // And the tests' results a run gave, for the Tests tab, and what it came
    // to (outcome, when that changed), for its task's row and the Run button.
    void build_outcome(u64 doc, std::vector<BuildScan::TestResult> results, const BuildScan::Outcome* outcome);
    std::string build_progress_dump();
    std::string build_label() const;  // the Run button's words
    std::string build_activity() const;  // the toolbar's activity field's: the last run's, as it ended
    void build_read_choose();
    void build_read(const std::string& path);
    void build_marks(FrameDesc& fd);  // and those in the file in front, underlined in its text (the cursor's line: its first error in words)
    std::string build_marks_dump();   // (tests) what that drew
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
    // What init.lua adds (applua.cpp).
    std::vector<std::string> script_hidden_builds() const;
    void script_build(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>* tasks);
    std::shared_ptr<const BuildMatchers> script_matchers(const std::vector<std::string>& names);  // its patterns a run's output is read with (BuildTask::problems)
    std::vector<ProjectKind> script_project_kinds();
    void project_wrong(std::string why);  // (on the New project form)
    std::string script_gpu_insn(const std::string& mnemonic);  // init.lua's blit.gpu.insns: words of your own for an instruction ("" none)
    std::map<std::string, std::vector<std::string>> script_gpu_engines(const std::string& host);  // init.lua's blit.gpu.engines[host] ("here": this machine)  // the built-in kinds it kept, and its own
    bool script_project_create(const std::string& kind, const std::string& dir, const ProjectValues& values, std::string* open, std::string* then, std::string* err);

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

    // Git's own is GitFeature (appgit.hpp); App keeps git itself (git_) and
    // what a file's tab shows of it. Files changed on disk and a question
    // asked in a dialog box (appdesktop.cpp).
    bool blame_shown(const Doc& d) const { return cfg_.git && d.blame_on; }
    void reload_changed();
    void reread(Pane& p, Doc& d, const std::string* bytes, bool raw = false);  // (raw: bytes in whatever encoding the file has, not text)
    void reread_took(Pane& p, Doc& d);  // (its lines put in place: what was known of its text gone)
    // A file blit has just written (a report): its tab, if one is open, shows
    // the new text now (a read-only tab is not read again on its own).
    void reread_written(const std::string& path, const std::string& text);
    bool confirm(const std::string& what, const char* yes, const char* no = "Cancel", bool enter_yes = true);  // (Return is `no`'s where enter_yes is false, as for trusting a folder, or yes loses something: confirm_destructive)
    static bool confirm_destructive(std::string_view yes);  // (its Return is Cancel's: a habit's Enter never does it)
    void panel_show_git();
    void panel_show_problems();
    const std::string* panel_root() const;  // the working directory, once there is one; else null
    // The session's other folders, beside the first (appprojects.cpp): the
    // Files tab's other top folders, in Go to file and Search in files too.
    std::vector<std::string> panel_extras() const;
    bool panel_has_extras() const;
    void panel_extras_set(const std::vector<std::string>& paths);
    void browse_tree(const std::string& address);  // a commit or an image as one of them (treehost.hpp)
    std::string panel_extras_top(const std::string& path) const;  // the top folder a path is in (the first's, or another's), or ""
    // The session folder the file in front is in, with folders added beside
    // (else the one it was last: a tab of no file's keeps it); without them
    // the file tree's; "" with none open.
    std::string front_folder() const;
    mutable std::string front_file_, front_top_;  // (front_folder()'s last file and its answer)
    std::string build_run_command(u64 doc) const;  // (appbuild.cpp: the command a run's tab ran)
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
    bool window_take(Pane* from, size_t index, bool group, u32 id, int px, int py);              // into another window's split there
    void window_fresh(Pane* from, size_t index, bool group, bool placed, int x, int y);          // to a new window
    void window_landed(const SDL_Event* e);  // where a tab let go out of its window is, once known (Wayland)
    int landing_wait_ms() const;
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
        bool terminal = false;  // (the drawer's terminal, on show in another window: the keyboard to it)
        std::string tool{};  // (a tool tab docked from another window: the keyboard to this side panel tab)
    };
    std::vector<WindowAsk> windows_later_;  // (moves asked for from a key or a click, made once it has been taken)
    static constexpr u64 kLandingNs = 250'000'000;
    bool pointer_late_ = false;             // (Wayland: the window under the pointer is known only once a drag's button is up)
    std::optional<WindowAsk> landing_;      // (a tab let go out of its window there, until its next motion says over which)
    u64 landing_due_ns_ = 0;

    // Tool tabs and the reference slot (appreference.cpp): a side panel tab
    // shown as a split's tab (and so in a window of its own, torn off), and
    // a split along the right that keeps what is pinned there in view.
    Doc* tool_open(Pane* into, const std::string& tab);  // a tool tab of the side panel's tab named `tab`, in front in `into` (that one, if it has it)
    void tool_layout(FrameDesc& fd, bool drawer = false);
    bool tool_key(const SDL_KeyboardEvent& k);
    bool tool_text(std::string_view text);
    bool tool_mouse_down(const SDL_MouseButtonEvent& b);
    bool tool_wheel(const SDL_MouseWheelEvent& w);
    u64 tool_gen(const Pane& p);  // what a split's tool tab shows (another window's drawn again as it changes)
    std::string tool_panel_tab(bool keyboard_only);  // the side panel's tab a tool tab can be made of ("" none, said why)
    void tool_tear();  // the side panel's tab, as a tool tab in a window of its own
    void tool_dock();  // the tool tab in front, back in the side panel
    void tool_docked(const std::string& tab);  // (then the keyboard on that tab of the side panel, in the first window)
    Pane* ref_pane() const;  // the reference slot's split, on show (else nullptr)
    Pane* ref_make();        // on show: that one, or a new one along the right of the first window (nullptr: no room)
    void ref_pin();          // the side panel's tab (it has the keyboard) or the tab in front, pinned there
    void ref_unpin();        // the one on show there let go
    void ref_cycle(int by);  // the next one pinned on show
    void ref_go();           // the keyboard to the slot, or back from it
    void ref_close();        // all unpinned, and the slot gone
    void ref_trim(Pane* r);  // (its first empty tab gone; past RefSlot::kMax, the first pinned)
    std::string ref_text();  // the slot as a session's lines (refslot.hpp)
    void ref_restore(const RefSlot& slot);  // a session's slot put back
    std::string ref_dump();  // (the tests': what is pinned, the one on show starred)
    std::string tool_dump();  // (the tests': the tool tab in front, as last drawn: the row chosen in it, from 1)
    u64 ref_id_ = 0;         // the slot's split (Pane::id)
    bool ref_filling_ = false;  // (a file opened into the slot itself: ref_restore)

    bool chrome_here() const { return win_on_ == 0; }  // the side panel, toolbar, strips, status bar, command line: the first window's
    SplitRoom split_sizes() const;  // the sizes of the splits of the window being laid out (splittree.hpp)
    SplitNode* divider_under(int px, int py);  // the division whose line is under a point (nullptr: none, or a split is maximized)
    void for_each_pane(function_ref<void()> fn);  // runs fn with each pane as the focused one in turn
    Pane* pane_at(int px, int py) const;
    Pane* split_at(int px, int py) const;  // (the split there, whatever box floats over it)
    void focus_pane(Pane* p);
    enum Edge : u8 { kEdgeLeft, kEdgeRight, kEdgeTop, kEdgeBottom, kEdgeNone };
    void tab_to_split(Edge edge);
    void split_grow(bool across, int by);
    void splits_equal();
    // The layout's steps, a split maximized, sizes locked (applayout.cpp).
    struct Layouts;
    void layouts_create();
    void layout_run(u64 key);       // the change being made is one of a run, one step together (0: not)
    bool tab_held(const Pane& p, u64* doc = nullptr, bool* moving = nullptr) const;  // a tab of that split is under the mouse, its button down
    bool divider_held() const;      // (a divider under the mouse: one step, once it is let go)
    void layout_tick();             // between events: what changed in a window's arrangement noted, a step to undo
    void layout_step(bool redo);    // one step back, or forward again
    bool layout_key(const SDL_KeyboardEvent& k);  // a key of these commands, before the tab in front has it
    LayoutShot layout_shot(u32 win);
    bool layout_carry_out(const LayoutPlan& plan, u32 win);
    void layout_steps_forget();     // (another session's arrangement: nothing to go back to)
    void layout_closed_place(Pane& p, Doc& d, u64 line, u64 col, double top, double left);
    void layout_closed_aside();     // (another folder's files: no longer what "Reopen the closed tab" opens)
    void layout_doc_gone(const Doc& d);  // (a file about to close: where it was, for a split brought back with it)
    std::pair<size_t, size_t> layout_steps();  // how many there are to undo, and to redo
    u64 split_key(u32 win);         // a window's splits, whichever way they are arranged
    Pane* maximized_in(u32 win);    // the split that has all of a window's split area (nullptr: none)
    static bool put_away(const Pane& p) { return p.x1 < -(1 << 18); }  // (behind a maximized one: placed far off to the left, its size kept)
    void split_maximize(int want = -1);  // the split with the keyboard: 1 on, 0 off, -1 the other
    bool maximize_off(u32 win);     // the arrangement shown again (false: it was)
    enum LockWay : u8 { kLockWidth = 1, kLockHeight = 2 };
    int split_ways(const Pane& p);  // which of its width and height are divided from another split's
    void split_lock(int ways, int want = -1);  // the split with the keyboard: those sizes locked (1), let go (0), or the other
    void split_lock_toggle();       // its width or its height, whichever its nearest division sets; let go if either is locked
    std::string split_lock_word(const Pane& p) const;  // for the status bar ("": not locked)
    std::shared_ptr<Layouts> layouts_;
    void jump_landed();             // the cursor has just come from elsewhere: a pulse on its line (appfx.cpp)
    void jump_pulse_layout(FrameDesc& fd);
    std::string jump_pulse_dump();
    void split_share(Pane* p, float first);  // the split p is a half of: its first half's share of the room
    Pane* split_pane(Pane* target, Edge edge);  // a new pane with no files yet, on that side of target
    void pane_beside(Pane* p, Pane* target, Edge edge);  // a pane, out of the tree and back in on that side of target
    void split_close();                         // Cmd+Shift+W: the split with the keyboard goes, its tabs to the one beside it
    void split_only();                          // Ctrl-W o, :only: every other split goes, its tabs to this one
    bool last_split(const Pane* p) const { return !p->win && split_ && split_->pane == p; }  // the first window's only one: it stays
    void keys_back(Pane* was);                  // the keyboard back to a split, unless that has gone meanwhile (its last tab closed)
    void remove_pane(Pane* p);                  // takes it out of the arrangement and lets it go
    std::unique_ptr<Pane> take_pane(Pane* p, float* room);  // takes it out and keeps it whole (room: the share it had)
    bool put_pane(std::unique_ptr<Pane>& p, Pane* target, Edge edge, float room);  // puts it back beside target
    Pane* pane_right_of(std::unique_ptr<SplitNode>& node);  // a new pane with no files yet, along the right of all of node (the first window's)
    Pane* pane_under_all(std::unique_ptr<Pane>* away);  // a pane along the window's bottom, under every split (away's, put back, else a new one)
    void split_room(Pane* p, float room);       // the share of the room it and its other half have that it gets
    void tab_beside(u64 id, bool dock);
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
    void forget_doc(Doc* d);  // a document is about to go: nothing may still point at it
    void layout_pane(FrameDesc& fd, bool focused);

    // Line numbers (apptabs.cpp).
    int gutter_px() const;
    bool gutter_signs(const Doc& d) const;  // the column of signs is shown for it (editor.quiet_gutter: once it has had one)
    void gutter_layout(int w, int h, FrameDesc& fd);
    std::string gutter_dump();  // (the tests: each row of the split in front's line numbers, and its change mark)

    // The side panel: tabs, the file tree (apppanel.cpp).
    struct Side;
    // Its tabs, each added by its area (BLIT_PANEL, apppanel.hpp).
    struct PanelTab;
    struct PanelDraw;
    struct PanelArea;
    template <class Area> void panel_add(PanelTab&);  // each area's tab, defined in that area's file
    template <class> friend struct PanelAreaReg;      // (its registrar)
    std::string panel_tab_name(u32 tab) const;       // a tab's name, by its number ("" for a plugin's)
    int panel_tab_numbered(std::string_view name, bool lower = false) const;  // a tab's number, by its name (lower: as blit.layout says it); -1 if none
    void panel_show_named(std::string_view name);  // that tab, with the keyboard
    PanelTab* panel_tab_of(std::string_view name);  // an area's tab that draws its own rows, by its name (nullptr: none)
    void panel_tool_draw(PanelTab& t, TextBox& box, bool focus);  // its rows, drawn into a tool tab's box (appreference.cpp)
    void panel_tool_look(const PanelTab& t, Popup& p, float (&tones)[8][4], float (&values)[32][4]);  // and the box it is drawn in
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
    std::vector<std::string> panel_tops() const;  // the folders of the tree: the project's, those beside it
    void panel_input_back();   // a rename asked for from the text is over: the panel as it was, the keyboard the text's
    void panel_moved(std::vector<std::pair<std::string, std::string>> moves, const std::string& what);  // (kept, and what named them made to follow)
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
    using Chrome = UiChrome;  // the frame's colours, from the theme (uipaint.hpp)
    UiPaint* ui_ = nullptr;  // (the studio frame's painter, StudioFeature's, once there is a font)
    std::pair<u32, u32> problem_counts();  // the build's and the language servers' errors and warnings, as the status bar counts them
    bool studio_on() const;  // the frame is drawn (not in distraction-free or presentation mode)
    int toolbar_px() const;
    int strip_px() const;
    int head_px() const;     // a tool window's header
    int chrome_left() const; // where the splits start: right of the strip and the side panel
    int pt(float points) const;
    Chrome chrome() const;
    void studio_tabs(FrameDesc& fd, bool focused, bool keys);  // a split's tab bar, its labels in the UI face (after its box)
    void studio_crumbs(FrameDesc& fd, bool focused);           // and its path bar
    int rstrip_px() const;
    std::string layout_dump();       // (tests) where the frame's parts are, in window coordinates (appstudio.cpp)
    std::string ui_cut_dump();       // (tests) the chrome's text the last frame cut short with an ellipsis (appstudio.cpp)
    bool script_at(const std::string& arg, float* x, float* y) const;  // (tests) a script's @ROW,COL point (appbench.cpp)
    bool command_by_title(std::string_view title, RunBy by = RunBy::kButton);  // (appcommands.cpp) a command run as the command search runs it

public:  // (the leader's menu and the card painters ask these from outside the class)

    // Targets and the Inspector (apptargets.cpp): the targets the project
    // runs on (a card each in the Targets tool window, and the toolbar's
    // target chooser), the cursor's symbol, pin, port or register in the
    // Inspector, and what the window does as a build fails or the debugger
    // stops.
    struct LabUi;
    std::shared_ptr<LabUi> lab_;
    using TargetChoice = blit::TargetChoice;  // (appcore.hpp)
    void lab_ensure();
    void lab_rescan();
    void lab_follow();
    struct LabFound;
    void lab_look();
    void lab_looked(LabFound& found);
    void lab_usb(std::vector<UsbDevice> found);
    bool lab_can_ask();
    int lab_wait_ms();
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
    bool outline_wanted() const;  // (appright.cpp) the file in front's symbols are: the Outline is on show, or its filter is on and the minimap shows it
    void outline_keep(Doc& d, std::vector<LspSymbol> symbols);  // a document's symbols, kept for the minimap
    void outline_others();        // the other splits' files' symbols, for theirs, from the syntax tree
    const std::vector<std::pair<u64, u64>>* outline_lit(Doc& d);  // the lines the outline's filter keeps (null: it is off, or they are not known)
    u64 outline_due_ns_ = 0;      // (a tree that had no answer yet: asked again then)
    void right_outline_take(std::vector<LspSymbol> symbols, bool server);
    void right_tick();
    int right_cursor_symbol() const;   // (appright.cpp) the outline's symbol the cursor is in, -1 none
    bool right_outline_late() const;
    bool right_outline_ready() const;  // (tests) the outline on show: the file in front's symbols as it is now, the cursor's marked
    int right_wait_ms() const;
    void right_layout(int w, int h, FrameDesc& fd);
    bool right_in(int px, int py) const;
    bool right_hover(int px, int py);
    void right_go(int i);
    void right_fold(int i, int how);
    void right_filter();
    void right_fold_named(std::string_view name);
    void right_act(int kind, int arg, int clicks);
    bool right_mouse_down(int px, int py, int clicks);
    bool right_wheel(const SDL_MouseWheelEvent& w);
    bool right_key(const SDL_KeyboardEvent& k);
    bool right_text(std::string_view t);
    std::vector<int> messages_shown(int level) const;
    std::string right_dump();
    void dock_terminal();
    int dock_tool();
    bool lab_ready(int kind) const;
    bool lab_built_ok() const;  // the last build went (and none runs)  // a target of that kind can be used here (its tools, or its board plugged in)
    bool lab_run(const std::string& command);  // a card's action ("\x04" + a program: offered to install; "\x07" + a host: that machine opened)
    bool lab_scanned() const;
    bool lab_busy() const;  // (tests) the project's targets being looked for
    bool lab_allows(std::string_view command) const;  // the command's kind of target is the project's (or an open file's)
    int lab_target_of(const std::string& file) const;
    std::vector<TargetChoice> lab_choices() const;
    size_t lab_selected() const;
    void lab_select(size_t i);
    RunPlace run_place();  // where what Run runs takes place (and the three below: apptargets.cpp)
    std::string run_elsewhere(const std::string& what);  // why nothing may be started for the folder worked in ("" it may)
    std::string machine_refuses(const std::string& what, const std::string& root, bool down_only);  // the same, by its machine's connection alone
    void run_place_switch();
    struct FileElsewhere {
        std::string file, whose;  // its name, and the target's or machine's it belongs to ("" it belongs to what is chosen)
        std::string folder;       // on another machine: its folder
        size_t target = 0;        // else the target
    };
    FileElsewhere file_elsewhere() const;
    std::vector<std::pair<std::string, std::string>> lab_menu(size_t i) const;
    std::string lab_failed_note() const;  // "3 errors" after a build that failed, else ""
    std::string lab_dump();
    std::string inspector_dump();
    std::string lab_spot(std::string_view says);  // (tests) where on the window the card's button, or the Inspector's row, that says that is: "X,Y"
    void lab_targets_paint(int x, int y, int w, int h, bool focused);
    bool lab_targets_click(int px, int py, int clicks);
    void lab_targets_wheel(float dy);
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
    const Svd* inspector_svd();
    void inspector_deps_ask(const std::string& root);
    void events_tick();

    bool command_exists(std::string_view title) const;
    bool command_builtin(std::string_view title) const;  // (one of blit's own, not a plugin's)

private:
    std::string command_keys(std::string_view title, size_t which = 0);  // its first chord (or its `which`th, else its last), as macOS writes it ("" if none)
public:
    std::string command_keys_now(std::string_view title);  // the first of its chords that works where the keyboard is now (not Vim's here), as the hints write it
private:

    // Scripts in Lua (applua.cpp): init.lua, plugins, and what they set up.
public:
    using ScriptUi = blit::ScriptUi;  // (editor/scripthooks.hpp; lent to the plugins' part as AppCore::script_ui)
    // The command menu's keys of the plugins' (blit.menu), for appleader.cpp through AppCore.
    using ScriptMenuKey = blit::ScriptMenuKey;
    // Whether a command is offered where the keyboard is now: the wave
    // tab's only with one in front, a terminal's in a terminal, a cell's in
    // a notebook or a language with cells (as the command search lists them).
    bool command_here(std::string_view title) const;
    // The edits by structure (structedit.hpp), as commands: Vim's keys for
    // them with modes on, so that "." repeats them (appshape.cpp).
    void structure_edit(StructEdit what);
    void structure_block();  // a block around the selection's lines, or the cursor's: asks for its header where it has one
    void comment_lines();  // Cmd+/: the selection's lines (or the cursor's) commented, or no longer
    // What each command needs to be offered (one "when" for each, set where
    // its area adds it, BLIT_COMMANDS, and used by the command search, the command
    // menu and the menu bar alike): a kind of target or code the project
    // has (lab_allows), and a kind of tab in front or open (command_here).
    // A command offered nowhere still runs from its keys and by its name.
    enum CommandNeed : u32 {
        kNeedFpga = 1u << 0,    // an FPGA project (constraints, Vivado), or an .xdc or HDL file open
        kNeedHdl = 1u << 1,     // HDL sources, an FPGA project, or waves open
        kNeedMcu = 1u << 2,     // a microcontroller's sources: STM32, ESP32, RP2040, nRF or another Cortex-M
        kNeedEsp = 1u << 3,     // an ESP-IDF project
        kNeedStm = 1u << 4,     // an STM32 project (its device header, a CubeMX .ioc)
        kNeedGpu = 1u << 5,     // GPU kernels (HIP, CUDA, Triton)
        kNeedGpuCode = 1u << 26,  // code for a GPU of any vendor (gpucode.hpp): those kernels, or a file of such code open (a shader, a .metallib)
        kNeedReady = 1u << 6,   // (with those: the target's tools here, to act on it: flash, program)
        kNeedMatlab = 1u << 7,  // MATLAB code (.m, .mlx, .slx) in the project or in front
        kNeedHls = 1u << 20,    // a Vitis HLS project (hls_config.cfg, hls.app), or an FPGA project
        kNeedHlsRun = 1u << 22,  // a run of any HLS tool with its schedule, or a kNeedHls project
        kNeedChip = 1u << 28,    // a design put on a chip: a chip flow's project (LibreLane, OpenROAD-flow-scripts), or an FPGA project
        kNeedProject = kNeedFpga | kNeedHdl | kNeedMcu | kNeedEsp | kNeedStm | kNeedGpu | kNeedGpuCode | kNeedMatlab | kNeedHls | kNeedHlsRun | kNeedChip,
        kNeedWaves = 1u << 8,    // waves in front
        kNeedTerm = 1u << 9,     // a terminal in front
        kNeedCells = 1u << 10,   // a notebook, or a language with "# %%" cells, in front
        kNeedRunCells = 1u << 27,  // that, or a Markdown file, whose code blocks run too
        kNeedPdf = 1u << 11,     // a PDF in front
        kNeedHex = 1u << 12,     // a hex view in front
        kNeedJson = 1u << 13,    // a JSON file in front
        kNeedDb = 1u << 14,      // a database's tables in front
        kNeedCsv = 1u << 15,     // a CSV or TSV file in front (as a table or as text)
        kNeedCapture = 1u << 23, // a packet capture in front
        kNeedPicture = 1u << 16, // a picture in front
        kNeedSerial = 1u << 17,  // a serial port's tab open
        kNeedStream = 1u << 18,  // a serial port's or an RTT channel's tab open
        kNeedSql = 1u << 21,     // a .sql file in front
        kNeedHttp = 1u << 25,    // a .http file in front
        kNeedArrays = 1u << 24,  // a file of arrays in front (netCDF, HDF5, Zarr)
        kNeedText = 1u << 19,    // a tab with text of its own in front (not a terminal, a picture, a PDF ...)
    };
    u32 command_needs(std::string_view title) const;  // (0: offered wherever; a plugin's too)
    // init.lua's blit.keys (nullptr: none); "" or what was wrong (in *chord_error too, when it is the keys).
    std::string command_keys_set(std::string_view title, const std::vector<std::string>* chords, std::string* chord_error = nullptr);
    std::string command_keys_all(std::string_view title) const;  // every key of it: "Cmd+N, Cmd+T"
    CommandNames command_names(bool scripts) const;      // every command's title, and the names some had (commandcheck.hpp)
    std::string chord_shadowed(const std::string& chord) const;  // whose a chord is first somewhere ("Vim's in Normal mode"; "": nobody's)
    void command_keys_reset();  // every command's keys blit's own again (init.lua read again)
    u32 lab_have(bool ready, bool guess = true) const;  // the project's needs met now (until it is looked through: all of them, or with no guess none)
    u32 front_have() const;                           // the front's needs met now
    bool command_offered(std::string_view title) const;  // lab_allows and command_here: what the menus list
    std::string command_needs_check() const;             // (tests) the names areas say something of that are no command
    u32 command_id(std::string_view title) const;  // its place in the list (~0u: none)
    size_t command_count() const;
    const std::string& command_title(size_t id) const;
private:
    friend struct ScriptApi;
    // What the plugins add to the window, and the right-click menus: the
    // plugins' part (PluginsFeature, appplugins.hpp), its types appcore.hpp's.
    using ContextItem = blit::ContextItem;
    using ContextField = blit::ContextField;
    using ScriptTreeDeco = blit::ScriptTreeDeco;
    using ScriptIcon = blit::ScriptIcon;
    using ScriptButton = blit::ScriptButton;
    using ScriptStatus = blit::ScriptStatus;
    // A plugin's document opened where it asks ("tab", "right", "below",
    // "bottom"), and its tab shown (apptabs.cpp; for AppCore).
    u64 doc_open_where(const std::string& title, std::string_view text, bool read_only, std::string_view where, const std::string& lang, bool focus);
    bool doc_show_tab(u64 id, bool focus);
    bool script_ensure();  // a Lua state, made now if there is none (for :lua)
    void script_start();   // at startup: init.lua and the plugins, if there are any
    void script_started(bool fresh);
    void script_shutdown(bool again);
    void script_restart();
    void script_stop();    // at the end: VimLeavePre, then everything goes
    // (budget_ms: a shorter time than script.timeout_ms for this call, one
    // on the way of typing: script.input_timeout_ms. 0: the usual.)
    bool script_call(int nargs, int nres, const char* what, float budget_ms = 0);
    static int script_error(lua_State* L);  // (its message handler: the debugger told, the traceback added)
    // A script stopped by the debugger (applua.cpp): whether it can wait
    // where it is, the window run from inside its call until it is let go,
    // and whether one is stopped (no other script runs meanwhile: one asked
    // for is refused, script_refused says so, or waits). script_through_: what
    // is under way now cannot be waited in (a frame being drawn).
    bool script_can_hold(std::string* why) const;
    void script_hold();
    void script_let_go();
    bool script_waits() const;
    void script_refused(const std::string& what);
    void script_traced(int base, const char* what, u64 took, bool failed);
    void script_hooks();
    int script_pcall(lua_State* L, int nargs, int nres);
    std::string script_file_named(const std::string& chunk) const;
    int script_through_ = 0;
    struct ScriptThrough {
        explicit ScriptThrough(App& a) : app(a) { ++app.script_through_; }
        ~ScriptThrough() { --app.script_through_; }
        ScriptThrough(const ScriptThrough&) = delete;
        ScriptThrough& operator=(const ScriptThrough&) = delete;
        App& app;
    };
    u64 script_held_ns_ = 0;         // how long scripts have been stopped, in all (no slowness of theirs)
    Config* script_cfg_ = nullptr;   // (the settings in effect, while init.lua runs again on top of the defaults)
    // init.lua's serial decoders (blit.serial.decoder): their names; bytes
    // given to one (applua.cpp): 1, else 0 if it failed, -1 if none is named so.
    std::vector<std::string> script_serial_decoders();
    int script_serial_decode(const std::string& name, const std::string& bytes, std::vector<FrameRow>* rows, i64* used);
    // A handler's, a timer's or a source's call counted (`fails`: its
    // failures in a row): true when it has failed often enough to be
    // turned off now (said); a plugin whose functions keep failing is
    // unloaded.
    bool script_strike(bool ok, u32& fails, std::string owner, const std::string& what);
    bool script_file(const std::string& path);
    // Whether this run keeps what blit does between runs (one with a window
    // of its own); the file a script's store is in (blit.store, blit.db:
    // `name` is "plugins/demo.db", or, for a project's own .blit/init.lua,
    // `project` its folder), "" when it is kept in memory alone.
    bool keeps_state() const;
    std::string script_store_path(const std::string& name, const std::string& project) const;
    void script_stores_leave(bool said);  // transactions a call left open, undone (a call ends with none), and said so
    // A document's bytes [start, end) made `text` for a script: only what differs is changed.
    void script_put(Doc& d, u64 start, u64 end, std::string_view text);
    // Text on its way through one of blit's own pipes (blit.pipe: "save",
    // "paste"), changed by its steps; as it was when one of them failed.
    void script_pipe(std::string_view pipe, const Doc& d, std::string* text);
    void script_pipe_about(const Doc& d);
    // What a pipe picked in "Pipe the selection to…" was given and gave
    // back: put in place of [lo, hi) if the text is still as it was (`to`
    // "replace"), or in a tab, or plotted.
    void pipe_offered(size_t which, const std::string& text, u64 lo, u64 hi);
    void pipe_result(const std::string& to, const std::string& title, const std::string& text, u64 doc, u64 revision, u64 lo, u64 hi);
    std::string reference();  // the commands, settings and Lua functions as JSON, for docs/generate.py (Debug builds only: appmanual.cpp)
    int run_headless();  // blit --headless, --lua, --lua-test (appheadless.cpp): the exit code
    bool script_string(std::string_view code, const char* name);
    bool script_api(const char* name);
    bool script_lib(const char* table, const char* name);  // blit[table][name], a function, on the stack
    bool script_call_text(const char* table, const char* name, const std::string& text);  // blit[table][name](text), if there is one
    void script_plugins();
    void plugin_load(const std::string& name);
    void script_run_dir(const std::string& dir);
    bool script_has_command(std::string_view name) const;  // a script's :Name
    // The side panel's tab of a plugin's (apppanel.cpp), and the right strip's tool window (appright.cpp).
    std::vector<std::pair<u32, std::string>> panel_tab_list() const;  // every tab: built-in ones, then the plugins' (with their ids)
    void panel_open_script(const std::string& id, bool focus);
    void panel_close_script(const std::string& id, bool hide);  // to Files; hide: the panel shuts too
    bool panel_script_showing(const std::string& id) const;
    void right_show_script(const std::string& id);
    void right_focus(bool on);
    bool right_has_keyboard() const;
    void script_run(std::vector<std::string> argv, std::string cwd, std::function<void(int, const std::string&, const std::string&)> done);
    void plugin_run(std::vector<std::string> argv, std::string cwd, std::function<void(int, const std::string&, const std::string&)> done);
    void native_run(std::vector<std::string> argv, std::string cwd, std::function<void(int, const std::string&, const std::string&)> done, bool plugins);
    void plug_install();
    void plug_update(const std::string& only);  // ("": every one)
    void plug_clean();
    void plug_update_detached(const std::string& name, const std::string& dir, const std::string& rev, std::function<void(const std::string&)> moved);
    void plug_list();
    void plug_restore();
    std::string plug_lock_path() const;  // plugins.lock, beside init.lua
    void plug_lock(const std::string& name, const std::string& url, const std::string& dir, std::function<void(const std::string& commit, bool locked)> then);
    std::string script_set(const std::string& key, const std::string& value, const std::string& from);
    void script_set_command(const std::string& arg, bool local = false);
    bool set_complete(int by);  // Tab (1) or Shift+Tab (-1) on a ":set" command line
    // Choose a theme: every one tried as the choice comes to it, Esc puts
    // the one there was back, Enter writes it into overrides.conf (as the
    // settings screen does) for the system's appearance, light or dark.
    void theme_choose(int slot = -1);  // (1: theme.dark, 0: theme.light, whatever the system's appearance; -1: the one in use)
    int theme_slot_tried_ = -1;        // the slot whose themes are being tried: shown as if the system were in that mode
    // Choose a font, the same way: every monospace family installed.
    void font_choose();
    void font_try(std::optional<std::string> family);  // the text set in it, until none is being tried
    std::optional<std::string> font_tried_;
    // 0 information, 1 a warning, 2 an error; `detail` (a traceback) goes to :messages and the standard error, not the box.
    void notify(const std::string& text, int level = 0, const std::string& detail = {});
    void notify_act(const std::string& text, int level, const std::string& action, std::function<void()> act);  // (a message with a button)
    void unnotify_starting(const std::string& start);  // (the messages on show that start so)
    bool progress_note(const std::string& text, int level, const std::string& detail) const;  // (a note of what is under way: the status bar says it, appstatus.cpp)
    std::vector<RunningJob> progress_jobs();    // what is under way, for the status bar's one progress: the run, the language servers, the notes
    std::vector<std::string> progress_items();  // the same in words, each with its time
    std::string server_progress(const std::string& name) const;
    void progress_show();                       // that progress opened out: the Messages tool window, what is under way at its top
    void unnotify(const std::string& text);  // (a note of what was under way taken down once it is done)
    void keep_message(const std::string& text, int level = 0);
    // Hardware for scripts (applua.cpp): Status::hardware_armed; armed by
    // the user for script.hardware_arm_minutes, or disarmed; its word on
    // the bottom line while armed; said once it lapses.
    bool hardware_armed(const std::string& what);
    std::shared_ptr<const HwGate> hardware_gate_here();  // (Status::hardware_gate_here)
    void hardware_arm(bool on);
    std::string hardware_word() const;
    int hardware_wait_ms() const;
    void hardware_tick();
    std::shared_ptr<HwGate> hw_gate_ = std::make_shared<HwGate>();  // (whether scripts may write to hardware, hwgate.hpp)
    u64 hw_minute_shown_ = 0;  // (the minutes left last drawn)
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
    u64 typed_times_ = 0;  // how often (find_ask_again: typing goes on elsewhere)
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
    void script_closed(Doc& d);
    void script_focus(bool gained);
    bool script_runs(const std::string& path);   // saving it runs scripts or reads settings again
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
    void script_timers();  // those due
    void script_lives();   // what is watched and connected to (ScriptUi::Live) has news
    void script_tasks_cancel(const std::string* owner);
    void script_ask(int fn, const std::function<void(lua_State*)>& push, u64* run, std::function<void(const ScriptAnswer&)> done);  // (ScriptAccess's)
    void script_ask_stop(u64 run);
    void script_finish();  // (no window: until every task of blit.async's has ended)
    void script_system_done(const std::string& owner, const std::string& program, bool show, int code, std::string_view out, std::string_view err);
    void script_close_floats();
    void script_replace(Doc& d, u64 start, u64 end, std::string_view text);
    void script_group(Doc& d);
    void script_layout(int w, int h, FrameDesc& fd);
    std::string script_dump();
    bool script_busy();  // programs running, timers waiting (not ones that repeat), keys held
    bool programs_busy() const;  // host_run's programs (blit's own, not the scripts'), which end, still running
    void editing_settings();  // the undo limit and Vim's clipboard, from cfg_
    void apply_config(Config next);
    std::shared_ptr<ScriptUi> script_;  // null until there is a script (or a message)
    // (Whether init has set blit's own environment (PYTHONPATH, MATLABPATH,
    // ...): until then the plugins' programs wait to start, Jobs::hold.)
    bool env_settled_ = false;
    bool masked_at(u64 off) const;  // a secret drawn masked in the split in front is there
    bool secrets_shown_ = false;  // "Show or hide the secrets on screen": editor.redact_secrets set aside for the session
    std::vector<ConfigSetting> script_settings_;  // made on top of the settings file's
    // The project's own Lua file (<working folder>/.blit/init.lua), run when
    // the working folder becomes its project's; its settings, over
    // init.lua's while it is (taken away when another folder is).
    std::string project_lua_;
    // The language servers of a folder added beside the first in the
    // session: init.lua's settings with that folder's own lsp.* settings
    // over them (from its .blit/init.lua and local.lua, read by
    // folderopts.hpp, not run); the first folder's, another machine's or
    // one not trusted: cfg_'s. Each kept while its files, its trust and
    // init.lua's settings are as they were.
    std::vector<LspServer> folder_lsp_servers(const std::string& folder);
    struct FolderLsp {
        std::string key;  // (what it was made from)
        std::vector<LspServer> servers;
    };
    std::map<std::string, FolderLsp> folder_lsp_;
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
    int drive_failed(const std::string& why);  // (it could not start: said as the first answer, 1 returned)
    int run_drive();              // --drive: commands from stdin, answers on stdout (appdrive.cpp)
    std::string state_json();     // the state the driver's "state" answers: panes, tabs, busy
    u64 script_clock_ns_ = 0;     // the scripts' stopwatch (clock, lap, within): kept from one run to the next
    void run_script(const char* script);
    void run_script_items(std::string_view& rest, bool inside);  // (held: while a script of blit's is stopped)
    std::string_view* run_rest_ = nullptr;  // what is left of the script under way
    std::string picture_frames(int ms);  // (for the tests, appbench.cpp: frames drawn in `ms` milliseconds of the main loop)
    friend struct Bench;

    static bool SDLCALL event_watch(void* self, SDL_Event* e);

    Options opt_;
    SDL_Window* win_ = nullptr;
    std::string notes_dir_;  // the Notes window's folder ("": a code window)
    bool handed_over_ = false;  // (notes_begin: the Notes window already open has it, and this blit goes)
    bool notes_begin(std::string* err);  // appstart.cpp: `blit --notes`: its folder, and the one window it has
    std::unique_ptr<Renderer> gpu_;  // (held by pointer, as Lsp, Git, Vim and GrammarInstaller are: app.hpp need not include their headers)
    struct ViewsGone {  // (the features' tabs' views let go here: after gpu_ too)
        App* app;
        ~ViewsGone();
    } views_gone_{this};
    std::shared_ptr<Waves> waves_;  // (and this)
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
    struct TermsGone {  // (the terminals' engine let go of here, where App's own was: before the terminals' split and the splits)
        App* app;
        ~TermsGone();
    } terms_gone_{this};
    Pane* pane_ = nullptr;
    u64 next_doc_id_ = 1, next_pane_id_ = 1;
    std::unique_ptr<Lsp> lsp_;
    std::unique_ptr<Git> git_;  // (after the documents too: its worker reads their text)
    std::unique_ptr<Vim> vim_;  // modal editing, for the document in front
    std::shared_ptr<StatusUi> status_;
    std::shared_ptr<StartUi> start_;
    std::shared_ptr<Commands> commands_;
    std::shared_ptr<CmdUse> cmd_use_;
    bool command_sending_ = false;  // a command's keys sent by the command search: the editor's, never Vim's
    struct DebugGone {  // (the debugger let go of here, where App's own was: before the splits and their documents)
        App* app;
        ~DebugGone();
    } debug_gone_{this};
    std::shared_ptr<BuildUi> buildui_;
    // The probe and port picker (appprobe.cpp, probes.hpp): the USB devices
    // here (or on the project's machine) listed on a worker, and the one
    // chosen written into the run configuration's board.
    // Simulation runs (appsim.cpp, simrun.hpp): as one ends, the dump it
    // wrote found on a worker and opened in the wave tab (or read again);
    // "Open the last run's waves".
    // What an FPGA build came to (appfpgaresults.cpp, fpgaresults.hpp): its
    // reports and output read as it ends, on a worker; in words on its
    // task's row, and "Show the run's results" as a page of the Docs tab,
    // each set against the task's run before (kept in blit's cache).
    // The Tcl console (apptcl.cpp, tclsession.hpp): a tool's Tcl shell kept
    // running in the project's folder, and its tab.
    // The Pins tab (apppins.cpp, pins.hpp): the top's ports and what the
    // constraint files set for them, the checks, the package's balls.
    // An XDC file's names and the RTL (apppins.cpp): the top's port at an
    // offset (its hover's lines, its place), gd to it, its completions.
    // Vivado's messages (appfpgamsg.cpp): explained, and hidden by the project's rules.
    // The ILA tab (appila.cpp, ila.hpp): an ILA in the FPGA on the board,
    // through Vivado's Tcl session: its probes' trigger, arm and capture.
    // Registers on the bus (appbusregs.cpp, regspace.hpp, busbridge.hpp): from
    // a C macro to the hardware and back, and read and written over JTAG.
    // Trigger sequences (apptrig.cpp, trigseq.hpp, trigwrite.hpp): edited as
    // rows, tried on a capture or a simulation, and given to an analyser.
    // Custom instructions and interrupt latency (appcustominsn.cpp,
    // appirqlatency.cpp): an instruction described once, its uses in the
    // program and its cycles in a simulation; the cycles from an interrupt's
    // request to its handler, over many runs.
    // The Timing tab (apptiming.cpp, timingpaths.hpp): the worst paths of
    // the report in front, else of the last FPGA build.
    BuildCounts build_counts_;  // what the Build tab, the Run button and the status bar draw from (builds.hpp)
    u64 debug_gen_ = 1;  // counts up whenever breakpoints, the Debug tab or the stopped line may have changed
    u64 prof_gen_ = 1;                // counts up whenever what the Profile tab shows may have changed
    std::string asked_;               // (scripted runs: the last question there was nobody to ask, for the tests)
    std::string asked_default_;       // (and the button Return would have pressed)
    bool answer_save_ = false;        // (and closing or quitting with changes answered Save there, not Don't Save)
    bool answer_no_ = false;          // (and what is asked answered no there, not yes)
    bool answer_cancel_ = false;      // (and closing answered Cancel there)
    bool answer_keep_ = false;        // (and quitting with jobs on other machines answered Keep Running there, not End Them)
    struct RemoteGone {  // (the files on other machines let go here, with their connections: before the documents, whose text a save there reads, and before profiling's recordings there)
        App* app;
        ~RemoteGone();
    } remote_gone_{this};
    static SDL_KeyboardEvent latin_key(const SDL_KeyboardEvent& k);
    // Whether the desktop asks for less motion (DesktopFeature::probe:
    // GNOME's enable-animations off, KDE's animation speed 0, a Mac's Reduce
    // motion) counts: look.reduce_motion.
    void doctor();                 // blit --doctor's report, after --info's
    void wayland_frames_check();   // (before SDL starts: XWayland where Wayland would give the window no frame, GNOME without libdecor)
    std::string doctor_display_;   // (why the display's own driver could not start, if it could not)
    void desktop_sync();  // (each frame: what the settings say put where the rest of blit reads it)
    bool motion_reduced() const;  // (appcore.cpp)
    bool animations_on() const { return cfg_.look_animations && !motion_reduced(); }
    // A file formatted by its language's program (appsource.cpp).
    std::pair<u32, bool> format_indent();  // the file in front's indentation for a server's formatting: a level's columns, and whether in spaces
    bool format_with_program();  // the file in front by its language's format.programs entry (false: none), waited for (2 s at most)
    bool format_program_spec(const Doc& d, struct EngineSpec* spec, const LspCell* cell = nullptr);  // (cell: only that one, by its own language's program)
    void format_program_take(Doc& d, const struct EngineExit& ex, std::string out, const std::string& err, const std::string& program, const std::string& host, const LspCell* cell = nullptr);
    bool format_soon(bool then_save, bool changed_only);  // the same off the main thread, then saved if asked (false: no program)
    bool formatting(u64 doc) const;  // (its program is formatting it: the status bar says so)
    void save_key();                 // Cmd+S, :w: save(), formatted first without waiting (format_soon)
    // What a document is formatted as: all of it, or a note's cell (the
    // cell's number in it), and only the lines changed since the last
    // commit; the one its program is at (of the text at `rev`), those asked
    // for since that it does not cover, and whether it is saved after them:
    // then over what changed on disk, or a read-only file, if that was the
    // answer when it was asked (:w!).
    struct FormatAsk {
        bool changed_only = false;
        int cell = -1;
        bool operator==(const FormatAsk&) const = default;
    };
    struct Formatting {
        FormatAsk now;
        u64 rev = 0;
        std::vector<FormatAsk> next;
        bool save = false, over = false, read_only = false;
        void save_asked(const Doc& d) { save = true, over |= d.save_over, read_only |= d.save_read_only; }
    };
    std::map<u64, Formatting> formatting_;  // (by their numbers)
    bool format_start(Doc& d, const FormatAsk& ask);
    bool format_saving_ = false;     // (a save of a document format_soon has formatted: not formatted again)
    // Formatting of only the lines changed since the last commit (the
    // command, and format.changed_lines on save): the formatter's text put
    // in only where it touches those (false: the file has no committed
    // version, all of it is new, and the whole of it is taken).
    void format_changed();
    bool format_only_changed(Doc& d, const std::string& formatted);
    void line_edits_make(Doc& d, const std::vector<LineEdit>& edits);
    bool format_changed_ = false;  // (the format asked for is of those lines)
    // C and C++ tools' results read on workers, then put to use here
    // (appcpp.cpp): optimisation remarks, ... A job gives back what is to
    // be done with what it read (on the main thread, Wake::kCpp).
    struct CppWork;
    std::shared_ptr<CppWork> cpp_;
    std::stop_source cpp_job(std::function<std::function<void(App&)>(std::stop_token)> job);
    void listed_job(JobFacts facts, std::function<std::function<void(App&)>(std::stop_token)> job);  // the same, on the list of running jobs, stopped from there
    using CppTell = std::function<void(std::function<void(App&)>)>;  // (TaskRunner::telling_job)
    std::stop_source cpp_job_telling(std::function<std::function<void(App&)>(std::stop_token, const CppTell&)> job);
    void cpp_take();
    bool cpp_busy() const;
    // A C or C++ source clangd has without a compile command for it: said
    // once (appsource.cpp).
    void cdb_check(const std::string& path);
    void cdb_next();
    void cdb_forget();
    struct CdbUi;
    std::shared_ptr<CdbUi> cdb_;
    u64 remote_gen_ = 0;      // counts up whenever a connection or a file on its way has news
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
    u64 precise_until_ns_ = 0;

    // Frames are never drawn faster than the display shows them, and what
    // moves goes a refresh's worth in each (framepace.hpp).
    FramePacer pacer_;
#if defined(__APPLE__)
    bool link_made_ = false;  // the window's display link
#endif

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
    std::vector<u64> save_waiting_;  // files whose save asks first, waiting for the box to be free (appdesktop.cpp)
    u64 close_after_ask_ = 0;        // the tab that closes once its save's question is answered "Save over it"
    std::vector<std::pair<u64, u64>> closing_;  // the tabs still to close, of several (apptabs.cpp)
    bool closing_asked_ = false;     // (the first of them has been closed, and waits for something)
    u64 closing_keep_ = 0;           // (the tab to show once they are)
    bool quit_after_ask_ = false;    // and quitting, once each file asked about is
    bool lsp_pending_ = false;  // start a language server after the next frame
    bool grammars_pending_ = false;  // and see whether a grammar should be fetched
    u64 grammars_gen_ = 0;           // counts up whenever a grammar has been installed (the status bar's "no colours")

    bool title_modified_ = false;
    std::string title_path_ = "\x01";
    std::string title_root_, title_base_;  // the project folder it was set with; the one found for a file while the side panel has none
    std::string window_title();  // "render.cpp — blit (~/Dev/blit)"
    std::string window_title_of(const Pane& p);  // another window's: "render.cpp — blit"

    // Startup timeline (steady clock ns), for --bench startup.
    u64 t_sdl_ = 0, t_window_ = 0, t_gpu_ = 0, t_font_ = 0, t_file_ = 0;
    u64 t_script_ns_ = 0;  // how long init.lua and the plugins took
};

}  // namespace blit
