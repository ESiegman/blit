#pragma once
// The table tabs: a CSV or TSV file as a table in a tab of its own (table.hpp
// has the rows and what is done with them; tabletabs.cpp how they are read
// on a worker, drawn, moved about in with Vim's keys, sorted, filtered,
// found in, counted and copied). This is what they show and what they are
// asked; the app around them (apptable.cpp) has the tabs, the splits and
// the main loop, and is the Host: what they ask of it.
//
// A tab's view (TableView) is the app's to keep, with its tab; it is opaque
// to it, and given back here to be drawn and asked. What a worker finishes
// wakes the main loop as Wake::kTable.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "askanswer.hpp"
#include "common.hpp"
#include "look.hpp"

namespace blit {

class Renderer;
class TableSource;
struct ComputeModel;
struct FileWrite;
struct FrameDesc;
struct TableView;
struct TableCursor;
struct TableFeed;
struct TableRow;
struct TableRows;

class TableTabs {
public:
    struct Host {
        virtual ~Host() = default;
        virtual TabLooks looks() = 0;
        virtual float scroll_lines() = 0;  // lines a notch of the mouse wheel
        virtual void redraw() = 0;
        virtual void copy(const std::string& text) = 0;  // into the system's clipboard
        // Something typed for tab `doc` (its view given to the answer, if
        // the tab is still there): what to find, a filter.
        // (typed: what is there to begin with; wrong: why what was typed before will not do, said under the line.)
        virtual void ask_text(u64 doc, const std::string& title, AskTakeOf<TableView&> answer, const std::string& typed = {}) = 0;
        // Where to write what tab `doc` shows, offered beside the file it is
        // of as `name`: a .csv or a .tsv, whole, and no other file's unless
        // that is said to be meant.
        virtual void ask_save(u64 doc, const std::string& title, const std::string& of, const std::string& name, std::function<void(TableView&, std::shared_ptr<FileWrite>)> save) = 0;
        virtual void saved(const std::string& said, std::shared_ptr<FileWrite> to) = 0;  // written there, and kept to be undone (null: why it was not), where the bottom row has no room to say it
        virtual void go_to(const std::string& path, u32 line, u32 col) = 0;  // a cell's path:line opened
        // gd on a cell of tab `doc`: what it names gone to where the tab
        // knows of a place for it (a report's table: the design's sources);
        // false when it does not.
        virtual bool source_of(u64 doc, const std::string& cell) = 0;
        virtual void show_text(const std::string& title, const std::string& text) = 0;  // a long cell, in a tab to read
        virtual void text_instead(u64 doc, const std::string& path) = 0;  // the tab's file is text after all: opened so, in the tab's place
        virtual void show_page(const std::string& title, const std::string& markdown) = 0;  // an array's page, in a tab of its own
        virtual void chart_inks(float (*ink)[3]) = 0;  // the Markdown preview's inks (MdInk), for a plot
        virtual void retitle(u64 doc, const std::string& title) = 0;  // the tab's name ("Compute: name")
        // "Compare with a workload…" (b in the Compute tab): the database at
        // `path` (as opened: another machine's with its prefix), as read.
        virtual void go_to_recorded(const std::string& from, const std::string& file, u32 line) = 0;  // a place another machine's build named, wherever that file is now (`from`: the report)
        virtual void compute_compare(u64 doc, const std::string& path, std::shared_ptr<const ComputeModel> m) = 0;
        // A data file's engine (datafile.hpp): the Python to ask for the
        // file at `full` (the project's, else python3), as what finds it on
        // the reader's thread (waiting for the project's to be found). And
        // an array shown as a picture (P): the .npy at `full`, in the inspector.
        virtual std::function<std::string()> python_for(const std::string& full) = 0;
        virtual void open_picture(const std::string& full) = 0;
        virtual void open_rows(const std::string& title, std::function<std::unique_ptr<TableSource>(std::stop_token, std::function<void()>, std::string*)> make) = 0;  // rows made on its reader's thread, in a table tab of their own
        virtual void query_buffer(const std::string& db) = 0;  // Q in a database's tab: its query buffer (appsql.cpp)
    };

    TableTabs(Host& host, Renderer& gpu);
    ~TableTabs();
    TableTabs(const TableTabs&) = delete;
    TableTabs& operator=(const TableTabs&) = delete;

    static bool is_table_path(std::string_view path);  // a CSV or TSV
    static bool is_db_path(std::string_view path);     // a SQLite database: its tables
    static bool is_report_path(std::string_view path);  // an Nsight Compute report: the Compute tab (ncureport.hpp)
    static bool is_mat_path(std::string_view path);    // a MATLAB MAT-file: its variables (matfile.hpp)
    static bool is_data_path(std::string_view path);   // NumPy's .npz, Parquet, a workbook, files of arrays (datafile.hpp; an .npy may be a picture's)

    // A view of the table at `full` for tab `doc`, read from now (another
    // machine's fetched first, up to 64 MB, unless its bytes are given); a
    // database's list of its tables, Enter on one opening it. `p` plots
    // the column, or a block's columns, under the rows (chart.hpp), drawn on
    // a thread of its own.
    std::shared_ptr<TableView> open(const std::string& full, u64 doc, std::string* bytes = nullptr);
    // A view of rows from elsewhere, named `name`: the source `make` gives
    // (on the reader's thread; null, and why, if there is none). `told` is
    // for it to call (on any thread) when rows have come, to draw again.
    using MakeSource = std::function<std::unique_ptr<TableSource>(std::stop_token stop, std::function<void()> told, std::string* why)>;
    // `enter`: what Enter on a row does, given its first cell.
    std::shared_ptr<TableView> open_source(const std::string& name, u64 doc, MakeSource make, std::function<void(const std::string&)> enter = {});
    // A view of rows made elsewhere (a JSON array's, a listing's), named `name`.
    // (Numbers in buffers, a NumTable of numbuf.hpp, are plotted from where they are.)
    std::shared_ptr<TableView> open_source(const std::string& name, std::shared_ptr<TableSource> src, u64 doc, std::function<void(const std::string&)> enter = {});
    // A view of rows a feature hands over (rowtable.hpp), sorted as it says;
    // and rows added at their end while the view is open. What it is sorted
    // and filtered by, its cursor's row and what it shows stay as they are;
    // the new rows take their places once nothing else is being done to it.
    std::shared_ptr<TableView> open_rows(TableRows rows, u64 doc);
    void add_rows(TableView& v, std::vector<TableRow> more);
    // A view of rows a feature goes on giving (rowtable.hpp), and those there are now.
    std::shared_ptr<TableView> open_feed(TableFeed feed, u64 doc);
    void feed(TableView& v, TableFeed feed);
    TableCursor cursor(const TableView& v) const;
    static std::vector<u64> shown_ids(const TableView& v);  // (the tests': the rows on show, in their order)
    // Plotted once its columns are read: column x along x (-1: the rows'
    // places), the ys up (a spectrum's levels against its frequencies).
    static void plot_when_read(TableView& v, i64 x, std::vector<u32> ys, bool markers = false);  // (markers: a scatter)
    // What its plot is of, if one is on show: the column along x ("": the
    // rows' places) and those up it. False: none is, or a text's values are counted.
    static bool plotted(const TableView& v, std::string* x, std::vector<std::string>* ys, bool* markers);
    // "Save the rows shown as CSV…" (W): sorted, filtered and without the
    // columns hidden, as they are on show, to a file asked for.
    void save_shown(TableView& v);
    // "Group the rows by this column" (gb): the rows shown counted by the
    // cursor's column (a block's columns), in a table of its own.
    void group(TableView& v);
    static bool has_arrays(const TableView& v);  // (a file of arrays' tab: arraystore.hpp)
    bool array_details(TableView& v);             // its array's page (c): chunks, compression, what reading costs; false: none here
    // What the workers have done: a file read, rows sorted, filtered, found, counted.
    void sync(std::span<TableView* const> all);
    struct Placed {
        TableView* view;
        int x, y, w, h;
    };
    void layout(std::span<const Placed> on_show, FrameDesc& fd);
    static bool hit(const TableView& v, int px, int py);  // (in pixels: as last laid out)

    enum class Key {
        kNotMine,
        kTook,     // taken (its text, if any, not typed after it)
    };
    Key key(TableView& v, const SDL_KeyboardEvent& k);
    void wheel(TableView& v, const SDL_MouseWheelEvent& e, SDL_Keymod mod, float py);  // (py: the pointer's, pixels)
    void mouse_down(TableView& v, const SDL_MouseButtonEvent& b, float px, float py);
    bool mouse_motion(TableView& v, float px, float py);  // (over a plot: whether what it reads out changed)

    // What a database answered `sql` (a query buffer's statement:
    // appsql.cpp), shown in its tab as `:`'s answer is; once the tab is
    // read, if it is being read now. `cut`: there were more rows;
    // `wrote`: it changed the database too (its tables listed again).
    void answer(TableView& v, const std::string& sql, std::shared_ptr<TableSource> rows, bool cut, bool wrote);
    // The database written to: its tab's tables listed again, and the one
    // on show read again.
    void database_changed(TableView& v);

    // Cells drawn in an ink of their own, one of the theme's palette
    // (grid.hpp's kInk*: kInkAdded, kInkDiagnostic, kInkMuted), each by its
    // row in the source and its column, so kept through sorting and
    // filtering: a comparison's verdicts. (Given again, in place of those before.)
    struct CellInk {
        u64 row = 0;
        u32 col = 0;
        u32 ink = 0;
    };
    void cell_inks(TableView& v, std::span<const CellInk> inks);

    bool busy(std::span<TableView* const> all) const;  // a file being read, a worker at work
    // A Compute tab's workloads read again: `shown` compared with `base`
    // (their rows in the database; shown -1: the last; base -1: none).
    void compute_reload(TableView& v, i64 shown, i64 base);
    // A report compared with another one's file, the baseline ("": with none).
    void compute_baseline(TableView& v, const std::string& path);

    // (The tests: the tab as they see it; with `what`: "clip", what was
    // copied; "info", a column's figures; "opened", what Enter opened;
    // "plot", what is plotted and where.)
    std::string dump(const TableView& v) const;
    std::string dump_more(const TableView* v, std::string_view what) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace blit
