#pragma once
// PanelHost: what the window shows besides the text being edited. Tabs
// of a feature's own (a view of coloured text, a page of Markdown, a
// page of diagrams, the waves, a picture, a table, a PDF, a report), a tab by its number, the
// Problems and quickfix lists, the side panel and the Docs tab, keys a
// view takes, a web address opened.
// One of the narrow interfaces AppCore is made of (appcore.hpp): a
// feature that needs no more than these takes them, not the whole of
// AppCore. App lends it (App::Lent, appcore.cpp); calls are from the
// main thread.
#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "common.hpp"
#include "docsaccess.hpp"

namespace blit {

class TableSource;
struct BuildProblem;
struct DiagramPage;
struct Doc;
struct Pane;
struct TermLines;
struct ImageView;
struct LogGiven;
struct PdfPassage;
struct PictureInfo;
struct TabLooks;
struct TableCursor;
struct TableFeed;
struct TableRow;
struct TableRows;

// A hit a results tab shows (appresults.cpp), and what a search's hits are
// replaced with.
struct ResultHit {
    std::string path;                // in full (here or on another machine)
    u32 line = 0, col = 0, len = 0;  // from 0; len: the match's bytes (0: not known)
    std::string text;                // the line as it was found ("": read from the file)
    std::string label;               // said under it (a problem's message, a caller's name)
    u8 severity = 0;                 // a problem's: 1 an error, 2 a warning
};

class PanelHost {
public:
    virtual ~PanelHost() = default;

    // A report blit has just written to `path` (`written`: its text, else
    // every file changed on disk read again), opened to be read, not edited,
    // its Markdown shown rendered.
    virtual bool open_report(const std::string& path, const std::string* written) = 0;
    // One written again: its text as it is now, where a tab has it.
    virtual void report_written(const std::string& path, const std::string& text) = 0;

    // A page of Markdown in a tab (url: where it is from, for its links);
    // a dump's waves (in a split, in the place of its tab `in_at`, if one is
    // given); a trace in the Profile tab.
    virtual void open_page(const std::string& title, std::string markdown, const std::string& url = {}) = 0;
    // The same, with the rows of each table in it, in their order (docsaccess.hpp).
    virtual void open_page_tables(const std::string& title, std::string markdown, PageTables tables) = 0;
    // A feature's diagrams in a tab of their own, drawn by blit
    // (appdiagramview.cpp), which it gives; that tab's page given again, as
    // what it is of changed (the diagram and the node chosen are kept); a
    // press on a diagram tab's picture (window pixels): true where it chose
    // a node or took hold of one, which the mouse then moves and lets go of
    // (true: it held one).
    virtual u64 open_diagram(DiagramPage page) = 0;
    virtual void diagram_again(u64 tab, DiagramPage page) = 0;
    virtual bool diagram_click(Doc& d, float px, float py, int clicks) = 0;
    virtual bool diagram_drag(float px, float py) = 0;
    virtual bool diagram_drop() = 0;
    // The front tab's file drawn natively beside it (diagram_file: a
    // Graphviz file, a block design, a memory map), following its edits.
    virtual void diagram_beside() = 0;
    // The tab of the file the diagram tab in front follows (0: it is none,
    // or follows none), and the node chosen in it ("": none).
    virtual u64 diagram_follows(std::string* node) = 0;
    // What the diagram in front says of the node chosen in it ("": none).
    virtual std::string diagram_chosen() = 0;
    virtual void open_waves(const std::string& path, Pane* in = nullptr, size_t in_at = 0) = 0;
    virtual void open_trace(const std::string& path) = 0;
    // A dump that is being written shown in the Waves tab (front: brought
    // to the front; again: read anew if it is open), and read again as it
    // grows; a picture in a tab.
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
    // One that only grows (a console's): its text from line `from` on
    // replaced by this, the lines before left as they are (false: it has
    // not that many, so it is to be filled whole).
    virtual bool view_tail(u64 id, u64 from, const std::string& text, const std::vector<u32>& off, const std::vector<u8>& style, i64 line, u64 col) = 0;
    // Whether a tab is open, whether it is the one in front.
    virtual bool tab_open(u64 id) = 0;
    virtual bool tab_in_front(u64 id) = 0;
    // The line its cursor is on (-1: it is not open), and that line's text.
    virtual i64 tab_cursor_line(u64 id) = 0;
    virtual std::string tab_cursor_text(u64 id) = 0;

    // A tab's text ("": it is not open).
    virtual std::string tab_text(u64 id) = 0;

    // Whether a key pressed in a view is the view's to take (not while Vim
    // inserts or selects); the text the key would type dropped, as the view
    // took it.
    virtual bool view_keys() = 0;
    virtual void key_taken() = 0;

    // The tab in front named `title` (a file opened for what it shows).
    virtual void retitle_front(const std::string& title) = 0;

    // A set of problems in the Problems list under `title`, in place of the
    // set's last ones (*set 0: a set made, its number kept there).
    virtual void problems(u64* set, const std::string& title, std::vector<BuildProblem> found) = 0;

    // Problems blit found itself, a group of their own named `name`, of a
    // kind (`kind`: the tool's, for where they came from).
    virtual void own_problems(const std::string& name, const std::string& kind, std::vector<BuildProblem> found) = 0;
    // Hits listed in the quickfix list under `title`, and its tab shown.
    virtual void quickfix(std::string title, std::vector<ResultHit> hits) = 0;

    // A terminal tab's lines, its history and screen (false: it is no
    // terminal, or they are as `out` has them). `most`: only the last of
    // them, about that many cells.
    virtual bool term_lines(const Doc& d, TermLines* out, size_t most = ~size_t{0}) = 0;
    // A table tab's cells in inks of their own: {source row, column, ink
    // of the palette} each.
    virtual void table_cell_inks(u64 doc, const std::vector<std::array<u64, 3>>& inks) = 0;

    // The row picked in the Problems tab (the build's problems first, then
    // the language servers').
    virtual size_t panel_problem() = 0;
    // The side panel has the keyboard.
    virtual bool panel_has_keyboard() = 0;

    // The Problems tab shown, with the keyboard; its row for a problem gone
    // to, picked.
    virtual void panel_show_problems() = 0;
    virtual void panel_problem_seen(size_t i) = 0;

    // The side panel given the keyboard (false: the text in front has it
    // again); the file tree read again.
    virtual void panel_focus(bool on) = 0;
    virtual void panel_refresh() = 0;
    // A file or folder shown in the file tree: the Files tab shown, each
    // folder down to it opened as it is read, the tree scrolled to it.
    virtual void tree_reveal(const std::string& path) = 0;
    // A commit's or an image's files (treehost.hpp) as a top folder of the
    // Files tab beside the project, once they are read (or why they are not).
    virtual void browse_tree(const std::string& address) = 0;

    // A documentation page opened in the Docs tab from its URL (known_host:
    // fetched whatever its host, one blit chose and not docs.hosts').
    virtual void docs_url(const std::string& url, bool known_host = false) = 0;
    // Whether a tab is in front of a split, to be seen.
    virtual bool on_show(u64 id) = 0;

    // Rows made here (a JSON array's) in a table tab of their own.
    virtual void table_show_source(const std::string& title, std::unique_ptr<TableSource> src) = 0;
    // Rows a feature hands over (rowtable.hpp: typed columns, IDs of their
    // own, what Enter on one opens) in a table tab of their own, its number
    // given back; and rows added to it while it is open (false: it is closed).
    virtual u64 table_show_rows(TableRows rows) = 0;
    virtual bool table_add_rows(u64 tab, std::vector<TableRow> more) = 0;
    // Rows a feature goes on giving (rowtable.hpp) in the tab `tab` of its
    // own, a table's from then on; where that is; and (the tests') the IDs
    // of its rows on show, in their order.
    virtual void table_feed(u64 tab, TableFeed feed) = 0;
    virtual TableCursor table_cursor(u64 tab) = 0;
    virtual std::vector<u64> table_shown(u64 tab) = 0;

    // A log a feature has whole (logread.hpp) in a tab of the log view, its
    // number kept in *id as view_open keeps it: its levels, times and fields as
    // a structured log file's, sorted, grouped and filtered as that is.
    virtual Doc* log_show(u64* id, LogGiven log) = 0;

    // A web address opened with the system's opener (a test run says it
    // instead): one that blit made.
    virtual void open_url(const std::string& url) = 0;
    // The same, for an address read from elsewhere (a program's output, a
    // document, a server's answer): a web page's or mail's at once, any other
    // kind asked about first.
    virtual void open_link_outside(const std::string& url) = 0;

    // A picture made by a feature (RGBA, `opaque`: no alpha to blend) kept
    // under `name`, and a tab's view of the one of that name (imagetabs.hpp).
    virtual const PictureInfo* picture_made(const std::string& name, const u8* rgba, int w, int h, bool opaque = false) = 0;
    virtual std::shared_ptr<ImageView> picture_view(const std::string& name) = 0;
    // A new tab after the one in front, filled in by `fill`, left behind it
    // (the tab in front stays in front).
    virtual Doc* new_doc_behind(const std::function<void(Doc&)>& fill) = 0;
    // What the tabs drawn by classes of their own are drawn with (look.hpp).
    virtual TabLooks tab_looks() = 0;

    // A PDF at a page (from 0), what is looked for found there: in its tab if
    // it has one, else in a split to the right of a file being edited (where
    // the Docs tab is, if there is one), as K's pages go.
    virtual void pdf_open_beside(const std::string& path, int page, const std::string& find) = 0;
    // The same, at a passage (pdfpassage.hpp), which is chosen there.
    virtual void pdf_open_passage(const std::string& path, const PdfPassage& passage) = 0;
};

}  // namespace blit
