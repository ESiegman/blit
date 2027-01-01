#pragma once
// A document: what a tab holds (its text and editor, syntax, folds, git's
// view of it, and the view of its own a tab may draw over the text area).
// App keeps them (its splits' tabs); a feature that is a class of its own
// is lent one by AppCore (appcore.hpp) to read or change, and so includes
// this, not app.hpp.
#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "common.hpp"
#include "editor.hpp"
#include "folds.hpp"
#include "githunk.hpp"
#include "highlight.hpp"
#include "lspcells.hpp"
#include "syntax.hpp"

namespace blit {

class App;
class Git;
struct GitBlame;
struct RebaseView;
struct MergeView;
struct ProfView;
struct TermView;
struct MdView;
struct AsmTab;
struct NotebookTab;
struct SettingsView;
struct ImageView;
struct SchView;
struct PdfView;
struct PcapView;
struct TableView;
struct WaveView;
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
enum class DocKind : u8 { kText, kTerminal, kProfile, kTrace, kMarkdown, kImage, kPdf, kTable, kPcap, kWave, kTool };

// The line of a tab that has a GPU wave's lanes as cells (the debugger's
// waves), and which of them is the current one (-1: none).
struct LaneLine {
    u64 line = ~0ull;
    int current = -1;
};

struct Doc {
    Editor ed;
    std::vector<LspCell> cells;  // the code in a Markdown file's cells, as of cells_rev (BufferAccess::doc_cells)
    u64 cells_rev = ~0ull;
    Syntax syntax;  // after ed: it must let go of the buffer first
    Folds folds;    // what is folded away (listening to ed while there is any)
    Folds made;     // the folds one made (zf, Vim's manual ones): kept while open too, for zc to close again
    u64 id = 0;     // stays the same however the tabs are reordered
    double scroll_x = 0, scroll_y = 0;  // the view, kept while another tab is in front
    u64 over = 0;  // a preview shown in place of its file: that file's id (apppreview.cpp)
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
    bool ec_indent = false;  // indent_chosen is .editorconfig's doing, not the user's
    u32 indent_width = 0;    // .editorconfig's width of a level where it does not say tabs or spaces (0: none)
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
    u64 styles_known = 0;  // (its Syntax::names_version when they were chosen)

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
    std::shared_ptr<struct HunkTab> hunk_tab;  // a hunk being edited before it is staged (appgithunk.cpp)
    // Its text goes to git as it is saved, not to a file: closed, there is nothing to save.
    bool for_git() const { return rebase || hunk_tab; }
    std::shared_ptr<struct DirEdit> dired;  // a folder's tab, its entries as text to edit (appdired.cpp)
    bool pins_list = false;  // "Edit the pinned files": saved, its lines are the pins (appfind.cpp)
    char macro = 0;  // a macro's tab (appmacros.cpp): saved, its text is the macro of this name
    std::shared_ptr<MergeView> merge;  // a merge tab's: a conflicted file's three versions, and what is taken of each (appgit.cpp)
    u64 seen_rev = ~0ull, changed_ns = 0;  // when its text was last seen to have changed
    u64 hist_rev = ~0ull, hist_ns = 0;     // the text last kept in its local history, and when (apphistory.cpp; 0: not yet this session)
    bool hist_disk = false;                // the text it had on disk kept, at its first save this session (apphistory.cpp)
    i64 disk_stamp = 0;                    // the file's change time when it was last read or written
    std::optional<std::string> renamed_from;  // (Save as: the name it had, back again if the save fails)
    bool disk_moved = false;               // its file changed on disk under changes of its own: the next save asks first
    bool gone = false;                     // its file is no longer on disk (moved or deleted elsewhere): the tab says so; saving writes it back
    bool save_over = false;                // (and the answer was to save over it)
    bool save_fresh = false;               // (Save as, a new name on another machine: not written over a file that is there)
    bool save_read_only = false;           // its file is read-only, and the answer was to write it anyway (:w!, Save anyway)
    // A tab that shows something made and not a file (a diff, a commit):
    // what it is called, that it is not to be typed in, and its colours.
    std::string title;
    // A terminal given a name ("Rename the terminal…"): `title` is that name,
    // and this what its program calls it meanwhile ("": none was given).
    std::string title_own;
    // The file it shows, when blit had it made for this tab and nothing else
    // (a value's table, an array's picture): removed with the tab.
    std::string made_file;
    // The file a page like that is of (the binary inspector's), and the one
    // the tab in front stands for: what is done with "the file in front"
    // (compared, its history, shown in its folder) is done with it.
    std::string page_of;
    const std::string& file() const { return ed.path.empty() ? page_of : ed.path; }
    // A document a script provides (blit.doc.provide): its address,
    // lua://NAME/..., which it has in place of a file (appscriptdocs.cpp).
    std::string given;
    const std::string& address() const { return given.empty() ? ed.path : given; }
    // The command-line window's (q: q/ q?, appvim.cpp): which history it
    // shows (':' or '/'; 0: it is not one), and the split it was opened from.
    char cmdwin = 0;
    u64 cmdwin_from = 0;
    // The encoding its file is in (encoding.hpp's Encoding: 0 UTF-8), kept
    // as it is saved; and a hex view's (apphex.cpp): its file's bytes as rows to edit.
    u8 encoding = 0;
    std::shared_ptr<struct HexEdit> hex;
    std::shared_ptr<struct StructTab> fields;  // a list of a struct's fields over bytes: whose they are (apphex.hpp)
    // A file too large to highlight: said once (big_noted), and highlighted
    // anyway once asked (syntax_forced).
    bool big_noted = false, syntax_forced = false;
    // What its text is like as it opened (textscan.hpp, appbigfile.cpp): a
    // large file (editor.large_file_mb, or a line past editor.long_line) has
    // no language server and does not wrap until allowed; its invisible
    // characters and mixed line ends are said once.
    bool large = false, large_allowed = false, text_noted = false;
    bool read_only = false;
    // Vendored or generated code (search.vendor, or its first lines say it
    // was generated): why ("third_party/", "generated"), and whether the
    // person has said it may be changed (Allow editing this vendored file). Until
    // then typing in it is refused, with a word on why.
    std::string vendored;  // (or "binary": a file with NUL bytes, kept from typing in the same way)
    bool vendor_allowed = false;
    bool binary = false;  // its first 8 KB have a NUL in them (and it is not UTF-16): its bytes saved as they are
    bool vendor_locked() const { return !vendored.empty() && !vendor_allowed; }
    // Why a replace leaves its text alone, for a list of files; null when it does not.
    const char* kept_as_is() const {
        if (read_only) return "read only";
        if (loading) return "still loading";
        if (!vendor_locked()) return nullptr;
        return vendored == "generated" ? "generated, read only" : vendored == "binary" ? "binary, read only" : "vendored, read only";
    }
    LaneLine lanes;            // (its cells drawn as squares: App::glyph_line)
    bool no_numbers = false;  // drawn with no line numbers (the debug console: its lines are not a file's)
    bool no_minimap = false;  // drawn with no minimap (the binary inspector: its pages have a picture there)
    bool gutter_debug = false;  // and beside it the column of the tests' debug buttons: one has been drawn (the same)
    bool gutter_signs = false;  // the gutter's column of signs is shown: one has been drawn beside a line of it (kept from then on, apptabs.cpp)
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
    std::shared_ptr<struct RefactorTab> refactor;  // a refactoring's preview: its files and changes, ticked or not (apprefactor.cpp)
    std::shared_ptr<struct JsonTab> jtree;       // a JSON tree's tab: what is open, and what each line is (appjson.cpp)
    std::shared_ptr<struct LogTab> log;          // the system log's tab: its entries, as they come (applog.cpp)
    std::shared_ptr<struct SvTab> sv;            // a SystemVerilog view's tab: a regression, a simulation's log, assertions, coverage, UVM's structure, registers (appsv.cpp)
    std::shared_ptr<struct ContainersTab> containers;  // the containers tab's: docker's containers, images and compose projects (appcontainers.cpp)
    std::shared_ptr<struct MachineTab> machine;  // the Machine tab's: CPU, memory and processes, here or on a host, looked at while on show (appmachine.cpp)
    std::shared_ptr<struct HexDiffTab> hexdiff;  // a hex diff's: its changes' lines, ]c and [c (apphexdiff.cpp)
    std::shared_ptr<AsmTab> asmv;    // a file's assembly's tab (appasm.cpp)
    std::shared_ptr<NotebookTab> nb;  // a notebook's: what it was, its outputs (appnotebook.cpp)
    bool mlx = false;  // a MATLAB live script's or app's: the text of what its file holds, not its bytes (mlxedit.hpp, mlapp.hpp)
    std::shared_ptr<std::string> mlx_file;  // a live script's: its bytes, as read or last saved, which its text is written back into ({}: read-only)
    std::shared_ptr<struct MlappTab> app;  // an App Designer app that can be edited (appmlapp.cpp)
    std::shared_ptr<SettingsView> settings;  // the settings screen's: its settings, a line each (appsettings.cpp)
    std::shared_ptr<struct Minimap> minimap;  // its minimap's tiles (appminimap.cpp)
    std::shared_ptr<struct DocOutline> outline;  // its symbols as last found, for the outline's filter on the minimap (symbolfilter.hpp)
    u64 hl_gen = 0;  // counts up as its syntax colours change
    signed char live_choice = -1;  // shown finished as it is edited (Live note editing (on or off)): 1 on, 0 off, -1 as notes.live says of a note
    signed char wrap_choice = -1;  // its own soft wrap (Soft wrap (on or off)): 1 on, 0 off, -1 as the settings say
    std::shared_ptr<ImageView> image;  // an image file's tab: drawn over it too (imagetabs.hpp)
    std::shared_ptr<SchView> sch;      // a schematic's tab (appschematic.cpp): its picture is `image`'s
    std::shared_ptr<const struct Drawing> drawn;  // what a schematic's or a netlist's picture was painted from (diagram.hpp), to be saved
    std::shared_ptr<struct DiagramView> diagram;  // a diagram tab (appdiagramview.cpp): its picture is `image`'s
    std::shared_ptr<PdfView> pdf;      // a PDF's tab: drawn over it too (pdftabs.hpp)
    std::shared_ptr<PcapView> pcap;    // a packet capture: drawn over it too (pcaptabs.hpp)
    std::shared_ptr<TableView> table;  // a CSV or TSV file's table: drawn over it too (tabletabs.hpp)
    bool as_text = false;              // (a CSV or TSV file on another machine asked for as its text: not made a table when it comes)
    std::shared_ptr<WaveView> wave;    // a dump's waves' tab: drawn over it too (wavetabs.hpp)
    std::shared_ptr<struct TraceTab> trace;  // a trace's timeline: drawn over it too (apptrace.cpp)
    std::shared_ptr<struct ToolTab> tool;    // a side panel tab shown as a tab (a tool tab): drawn over it too (appreference.cpp)
    // What the tab is: its text (a file's, or the lines of a tab of blit's
    // own: Git's, results, settings...), or a view of its own drawn over the
    // text area, one of those above. Asked through these, not by a list of
    // the views at each place, so that a new view is added once: here.
    DocKind kind() const {
        if (term) return DocKind::kTerminal;
        if (prof) return DocKind::kProfile;
        if (trace) return DocKind::kTrace;
        if (md) return DocKind::kMarkdown;
        if (image) return DocKind::kImage;  // (a schematic's and a diagram tab's too: their pictures are image's)
        if (pdf) return DocKind::kPdf;
        if (table) return DocKind::kTable;
        if (pcap) return DocKind::kPcap;
        if (wave) return DocKind::kWave;
        if (tool) return DocKind::kTool;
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
    // The place a peek was asked from (apppeek.cpp), moved with every edit;
    // where the whole text goes for another, its line's number stays.
    struct PeekFrom final : EditListener {
        u64 at = 0, line = 0;
        void on_edit(const TextEdit& e) override {
            if (at >= e.old_end) at = at - e.old_end + e.new_end;
            else at = std::min(at, e.start);
        }
        void replaced(const Buffer& buf) override { at = buf.line_start(std::min(line, buf.line_count() - 1)); }
        u64 line_in(const Buffer& buf) { return line = buf.line_of(std::min<u64>(at, buf.size())); }
    } peek_from;

    // (Git's worker may be reading the text: it lets go first. app.cpp)
    ~Doc();
};

}  // namespace blit
