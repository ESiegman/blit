// The table tabs (tabletabs.hpp). A file is read on a thread of its own
// (another machine's fetched whole first), and each sort, filter, search
// and count runs on the view's worker, a newer one stopping the one before;
// what they finish wakes the main loop (Wake::kTable), and sync() takes it.
// Drawn as cells: the columns' names, the rows on show with their numbers
// in the file down the left, and the bottom row saying where the cursor is,
// how the rows are sorted and filtered, and what a worker is doing.
#include "tabletabs.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>
#include <unordered_map>
#include <utility>

#include "amount.hpp"
#include "arraytable.hpp"
#include "chunkadvice.hpp"
#include "csv.hpp"
#include "fnv.hpp"
#include "mdtext.hpp"
#include "strutil.hpp"
#include "buildscan.hpp"
#include "chart.hpp"
#include "compute.hpp"
#include "config.hpp"
#include "datafile.hpp"
#include "filewrite.hpp"
#include "fsio.hpp"
#include "keptviews.hpp"
#include "matfile.hpp"
#include "ncureport.hpp"
#include "numbuf.hpp"
#include "numplot.hpp"
#include "raster.hpp"
#include "remote.hpp"
#include "remotetable.hpp"
#include "render.hpp"
#include "rowtable.hpp"
#include "sql.hpp"
#include "table.hpp"
#include "tablekept.hpp"
#include "textbox.hpp"
#include "threadstart.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr u64 kReportMost = 1ull << 30;       // (an Nsight Compute report)
constexpr u64 kRemoteDbMost = 512ull << 20;  // (a database: rocprof-compute's analysis, say)
constexpr u64 kSqlRowsMost = 5'000'000;   // (a table's or query's rows held, at most)
constexpr u64 kMatMost = 2ull << 30;       // (a MAT-file's bytes read, at most)
constexpr u64 kDataMost = 2ull << 30;      // (an .npy or .npz read whole, at most)
constexpr u64 kEngineRowsMost = 1'000'000;  // (rows an engine hands over, at most: Parquet, a sheet, a dataset)
constexpr u64 kPartOrderMost = 100'000'000;  // (rows read a part at a time that are sorted or filtered, at most)
constexpr u64 kPartPlotMost = 2'000'000;     // (and plotted)
constexpr u64 kPartCopyMost = 5'000'000;     // (and cells copied)
constexpr const char* kRowsNotHere = "The rows could not be read: what has them did not answer";
constexpr u32 kWidthMost = 32, kWidthLeast = 3, kFullMost = 160;
constexpr u32 kGap = 2;                   // (cells between columns)
constexpr u32 kInfoCols = 38;             // (the column's figures, at the right)
constexpr u32 kInkNumber = 1;             // (the palette's: the theme's colour for numbers)
constexpr size_t kPlotNamesMost = 400;    // (rows a text column names along a plot's axis, at most)
constexpr size_t kPlotCountsMost = 30;    // (a text column plotted: its commonest values)
constexpr float kPlotReach = 12;          // (points from a marker the pointer reads it)

std::string commas(u64 n) {
    std::string s = std::to_string(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
    return s;
}

// s cut to n cells, an ellipsis last where it is cut; line breaks and tabs as spaces.
std::string fit(std::string_view s, u32 n) {
    std::string out;
    out.reserve(std::min<size_t>(s.size(), n * 4));
    u32 w = 0;
    Joiner j;
    for (size_t i = 0; i < s.size();) {
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + i, s.size() - i);
        const u32 cw = j.width(d.cp < 0x20 ? ' ' : d.cp);
        if (w + cw > n || (w + cw == n && i + d.len < s.size())) {
            if (n) out += "\xE2\x80\xA6";
            return out;
        }
        if (d.cp == '\n' || d.cp == '\r' || d.cp == '\t') out += ' ';
        else out.append(s.substr(i, d.len));
        w += cw;
        i += d.len;
    }
    return out;
}

std::string_view trimmed(std::string_view s) { return str_trim(s, " \t"); }

bool null_cell(std::string_view s) {
    s = trimmed(s);
    return s.empty() || s == "NULL" || s == "null" || s == "NaN" || s == "nan";
}

const char* type_mark(ColType t) { return t == ColType::kInt ? "#" : t == ColType::kFloat ? "." : "T"; }
const char* type_name(ColType t) { return t == ColType::kInt ? "whole numbers" : t == ColType::kFloat ? "numbers" : "text"; }

std::string figure(double v) {
    char b[48];
    if (v == std::floor(v) && std::fabs(v) < 1e15) std::snprintf(b, sizeof b, "%.0f", v);
    else std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}

// (The tests' dumps: a line break and a tab written out.)
std::string one_line(const std::string& s) {
    std::string out;
    for (const char c : s) out += c == '\n' ? std::string("\\n") : c == '\t' ? std::string("\\t") : std::string(1, c);
    return out;
}

// What must have every cell of a table that is read as it is shown
// (arraytable.hpp): its rows, waited for on the worker that asks.
std::shared_ptr<TableSource> every_cell(const std::shared_ptr<TableSource>& src, std::stop_token stop) {
    if (const auto* p = part_source(src.get())) return p->waiting(std::move(stop));
    return src;
}
// The part of an array that is on show; null for a table of anything else.
const ArrayView* array_on_show(const TableSource* src) {
    const PartSource* p = part_source(src);
    return p ? p->on_show() : nullptr;
}
// Why some of them could not be read ("": all were).
std::string cells_trouble(const std::shared_ptr<TableSource>& src) {
    const auto* p = part_source(src.get());
    return p ? p->trouble() : std::string();
}

}  // namespace

// What a plot is made from, taken on the main thread.
struct PlotJob : ChartLooks {
    std::shared_ptr<TableSource> src;
    const NumTable* nums = nullptr;  // (src, when it is numbers in buffers: read where they are)
    bool all = true;
    u64 r0 = 0, r1 = 0;     // (all: the source's rows from and to)
    std::vector<u32> rows;  // (else: those plotted, in the order shown)
    u64 first_place = 1;    // the first's place among the rows shown (from 1)
    i64 x = -1;
    std::vector<u32> ys;
    bool counts = false;
    bool markers = false;  // (a scatter: points, never joined, x in order or not)
    std::vector<TableColumn> cols;
    int w = 0, h = 0;  // pixels
};

namespace {

// The plot of numbers in buffers, each series the buffer itself (a million
// samples are plotted from where they were put, not read into anything).
void plot_buffers(const PlotJob& j, Chart& c) {
    std::vector<const NumColumn*> ys;
    for (const u32 k : j.ys) ys.push_back(&j.nums->column(k));
    num_series(j.x >= 0 ? &j.nums->column(static_cast<size_t>(j.x)) : nullptr, ys, j.markers, j.first_place, static_cast<size_t>(j.r0),
               static_cast<size_t>(j.r1 - j.r0 + 1), &c);
}

// The plot's numbers from the rows, laid out and painted.
void plot_make(PlotJob& j, std::stop_token stop, Chart& c, std::vector<u32>& rows, ChartFrame* frame, std::vector<u8>* rgba, std::string* why) {
    const bool buffers = j.nums && j.all && !j.counts;
    if (buffers) plot_buffers(j, c);
    else if (j.all)
        for (u64 r = j.r0; r <= j.r1; ++r) rows.push_back(static_cast<u32>(r));
    else rows = std::move(j.rows);
    std::vector<std::string> cells;
    const bool there = j.src->orders_itself();
    const TableColumn& ycol = j.cols[j.ys[0]];
    if (j.counts) {  // a text column: how many rows hold each of its commonest values
        std::unordered_map<std::string, u64> n;
        for (size_t i = 0; i < rows.size(); ++i) {
            if ((i & 0xffff) == 0 && stop.stop_requested()) return;
            if (there && !j.src->row_waited(rows[i], cells, stop)) return void(*why = kRowsNotHere);
            std::string v(trimmed(!there ? j.src->cell(rows[i], j.ys[0]) : j.ys[0] < cells.size() ? cells[j.ys[0]] : std::string()));
            ++n[v.empty() ? std::string("(empty)") : std::move(v)];
        }
        std::vector<std::pair<std::string, u64>> top(n.begin(), n.end());
        std::ranges::sort(top, [](const auto& a, const auto& b) { return a.second != b.second ? a.second > b.second : a.first < b.first; });
        if (top.size() > kPlotCountsMost) top.resize(kPlotCountsMost);
        ChartSeries se;
        se.kind = ChartSeries::kBars;
        for (size_t i = 0; i < top.size(); ++i) {
            c.x.names.push_back(top[i].first);
            se.x.push_back(static_cast<double>(i));
            se.y.push_back(static_cast<double>(top[i].second));
        }
        c.series.push_back(std::move(se));
        c.x.title = ycol.name + (n.size() > kPlotCountsMost ? " (the " + std::to_string(kPlotCountsMost) + " commonest of " + commas(n.size()) + ")" : std::string());
        c.y.title = "rows";
        rows.clear();
    } else if (!buffers) {
        // (Times: the seconds from the first of them.)
        const bool times = j.x >= 0 && j.src->by(static_cast<u32>(j.x)) == TableSource::By::kTime;
        bool timed = false;
        CellNumber start, at;
        const bool names = j.x >= 0 && !times && j.cols[static_cast<size_t>(j.x)].type == ColType::kText;
        if (names && rows.size() > kPlotNamesMost) {
            *why = "Too many rows to name along the plot (" + commas(rows.size()) + "): plot a block of " + std::to_string(kPlotNamesMost) + " or fewer";
            return;
        }
        std::vector<double> xs;
        xs.reserve(rows.size());
        c.series.resize(j.ys.size());
        for (ChartSeries& se : c.series) se.y.reserve(rows.size());
        double v = 0;
        for (size_t i = 0; i < rows.size(); ++i) {
            if ((i & 0xffff) == 0 && stop.stop_requested()) return;
            if (!j.src->row_waited(rows[i], cells, stop)) return void(*why = kRowsNotHere);
            if (j.x < 0) xs.push_back(static_cast<double>(j.first_place + i));
            else if (times) {
                const bool has = j.src->number_of(rows[i], static_cast<u32>(j.x), &at);
                if (has && !timed) start = at, timed = true;
                xs.push_back(has ? ((at.v - start.v) + static_cast<double>(at.rest - start.rest)) / 1e9 : NAN);
            }
            else if (names) {
                xs.push_back(static_cast<double>(i));
                c.x.names.emplace_back(trimmed(static_cast<size_t>(j.x) < cells.size() ? cells[static_cast<size_t>(j.x)] : std::string()));
            } else {
                xs.push_back(static_cast<size_t>(j.x) < cells.size() && cell_number(cells[static_cast<size_t>(j.x)], &v) ? v : NAN);
            }
            for (size_t k = 0; k < j.ys.size(); ++k) c.series[k].y.push_back(j.ys[k] < cells.size() && cell_number(cells[j.ys[k]], &v) ? v : NAN);
        }
        const ChartValues along(std::move(xs));
        const ChartSeries::Kind kind = names ? ChartSeries::kBars : num_plot_kind(j.markers, j.x >= 0, along);
        for (size_t k = 0; k < j.ys.size(); ++k) {
            c.series[k].kind = kind;
            c.series[k].x = along;
            c.series[k].name = j.cols[j.ys[k]].name;
        }
    }
    if (!j.counts) {
        c.x.title = j.x < 0 ? "row" : j.cols[static_cast<size_t>(j.x)].name;
        if (j.x >= 0 && !j.nums && j.src->by(static_cast<u32>(j.x)) == TableSource::By::kTime) c.x.title += ", s from the first";
        if (j.ys.size() == 1) c.y.title = ycol.name, c.series[0].name.clear();
    }
    chart_picture(c, j, j.w, j.h, stop, frame, rgba, why);
}

}  // namespace

// What a worker hands back.
struct TableDone {
    enum Kind : u8 { kNone, kRead, kOrder, kFound, kStats, kPlot, kCompute, kRoof, kMem, kCopied, kSaved, kTrouble } kind = kNone;
    u64 gen = 0;  // (the job's: an older one's result is dropped)
    u64 run = 0;  // (its thread's)
    std::shared_ptr<TableSource> src;
    std::string why;
    std::vector<u32> order;
    std::shared_ptr<const std::vector<u32>> passing;  // (kOrder: TableView's; `src` the source for them)
    bool all = true;
    TableSort sort;  // (kRead: what `order` is by, where the rows come sorted)
    i64 keep = -1;  // (the row the cursor was on, where it is now in the order)
    i64 found = -1;
    TableStats stats;
    // A plot drawn: its picture, how it was laid out, each point's row.
    std::vector<u8> rgba;
    int w = 0, h = 0;
    float density = 1;
    ChartFrame frame;
    Chart chart;
    std::vector<u32> rows;
    u64 key = 0;
    std::shared_ptr<SqlDb> db;  // (a database's: kept to be asked again)
    std::shared_ptr<const ComputeModel> compute;  // (a rocprof-compute analysis database's)
    std::shared_ptr<const ComputeValues> values;   // (kCompute: a kernel's values)
    std::shared_ptr<const ComputeValues> base_values;  // (kCompute, compared: the baseline's of that kernel)
    u32 kernel = 0;
    std::string not_compute;  // (why a database with compute_ tables was not read as an analysis)
    std::vector<MemBox> hits;  // (kMem: each item's box, points)
    std::string table;          // (its table or query read; empty: its list of tables)
    // A data file (datafile.hpp): a listing of its parts (an .npz's arrays,
    // an HDF5 file's datasets, a workbook's sheets), the bytes kept to read
    // them from (an .npy's, an .npz's), the slices of an array, and how many
    // rows there were in all where fewer were read.
    bool members = false;
    std::shared_ptr<const std::string> bytes;
    u64 page = 0, pages = 1, total = 0;
    bool cut = false;           // (more rows than kSqlRowsMost)
    std::shared_ptr<TableSource> listing;  // (a database written to: its tables, listed again)
    u64 row = 0;                           // (and the row to go back to)
    u32 col = 0, left = 0;                 // (an array's slice after another: the column kept too)
    std::shared_ptr<ArrayStore> store;     // (a file of arrays: arraystore.hpp)
    DataKind data = DataKind::kNone;       // (what its first bytes say it is, where its name said another)
    bool reset = false;                    // (kTrouble: of putting the rows in order, which are in their own again)
    bool stored = false;                   // (an array's numbers as they are kept)
    std::shared_ptr<FileWrite> saved;      // (kSaved: the file, written; null: it was not)
    std::string text;                      // (kCopied; kSaved: what is said of it; else: this file is to be opened as text)
};

// What a worker shares with the view, the view's to keep alive.
struct TableShared {
    std::mutex mu;
    std::vector<TableDone> done;
    double progress = 0;   // (reading: how far)
    u64 fetched = 0;       // (another machine's: bytes come)
    std::string python;      // (a data file's engine's Python, once found: data_open)
};

// Every view's threads that still run, those let go of too: blit's end stops
// them and waits a moment, for what they started (a Python, say) to be
// stopped as well.
struct LetGo {
    std::mutex mu;
    std::condition_variable cv;
    u64 last = 0;
    std::map<u64, std::stop_source> running;
};
std::shared_ptr<LetGo> let_go() {
    static const std::shared_ptr<LetGo> all = std::make_shared<LetGo>();
    return all;
}

// One of a view's threads. It is never waited for: stopped (or another
// started in its place), it is asked to stop and let go of, as what it
// waits for, a kernel running a cell or a query on another machine, may
// take minutes, and the window waits with whoever joins it. So what it
// runs has everything it uses by share or by value, nothing of the view's.
class TableThread {
public:
    ~TableThread() { stop(); }
    bool running() const { return on_ && on_->load(std::memory_order_acquire); }
    // Which of its runs is the latest: what an older one made is dropped (0: none since the last was stopped).
    u64 run() const { return on_ ? run_ : 0; }
    void stop() {
        thread_.request_stop();
        if (thread_.joinable()) thread_.detach();
        on_.reset();
    }
    // What fn makes, handed to the view through `sh`, unless it was stopped.
    void start(const std::shared_ptr<TableShared>& sh, std::function<void(std::stop_token, TableDone&)> fn) {
        stop();
        on_ = std::make_shared<std::atomic<bool>>(true);
        const std::shared_ptr<LetGo> all = let_go();
        std::lock_guard started(all->mu);
        const u64 id = ++all->last;
        thread_ = jthread_start([sh = std::shared_ptr<TableShared>(sh), on = on_, run = ++run_, all, id, fn = std::move(fn)](std::stop_token stop) mutable {
            TableDone d;
            d.run = run;
            fn(stop, d);
            fn = {};
            {
                std::lock_guard lock(sh->mu);
                if (!stop.stop_requested()) sh->done.push_back(std::move(d));
                on->store(false, std::memory_order_release);
            }
            post_wake(Wake::kTable);
            sh.reset();
            std::lock_guard lock(all->mu);
            all->running.erase(id);
            all->cv.notify_all();
        });
        all->running.emplace(id, thread_.get_stop_source());
    }

private:
    std::jthread thread_;
    std::shared_ptr<std::atomic<bool>> on_;
    u64 run_ = 0;
};

struct TableView {
    u64 doc = 0;
    std::string path, name;
    bool of_file = false;  // (the rows are the file's at `path`: its view is kept, keptviews.hpp)
    std::map<std::string, std::string> kept;  // (as it was last kept, or come back to: by the part of the file it is of)
    std::shared_ptr<TableShared> sh = std::make_shared<TableShared>();
    TableThread reader, worker;
    u64 job_gen = 0;
    std::string job_what;  // ("sorting", "filtering", "finding", "counting": said on the bottom row)
    bool ordering = false;        // (the worker is putting the rows in order, or filtering them:
    std::function<void()> after;  // what was asked of them meanwhile is done once it has)

    std::shared_ptr<TableSource> src;  // (shared with the worker)
    bool reading = true;
    // A database: the connection (its reader's alone, one read at a time),
    // its list of tables kept to go back to, and what is on show of it.
    std::shared_ptr<SqlDb> db;
    std::shared_ptr<TableSource> listing;
    u64 listing_row = 0;
    // Rows opened into tables of their own (a MAT-file's variables, a
    // struct's fields: TableSource::open_row): each table left, its row,
    // and what was opened from it, to go back to with Backspace.
    struct Up {
        std::shared_ptr<TableSource> src;
        u64 row = 0;
        std::string where;
    };
    std::vector<Up> up;
    // A data file of another kind (datafile.hpp): what it is, its parts
    // listed (members: `listing` is that list), the bytes it is read from
    // (an .npy's or .npz's), the Python its engine asks, the part shown, the
    // slice of an array's leading axes on show ([ and ]), and how many rows
    // it has in all where fewer were read.
    DataKind data = DataKind::kNone;
    bool members = false;
    std::shared_ptr<const std::string> data_bytes;
    std::string engine_python() const {  // (as the first read found it)
        std::lock_guard lock(sh->mu);
        return sh->python.empty() ? std::string("python3") : sh->python;
    }
    std::string member;
    u64 page = 0, pages = 1, data_total = 0;
    // A file of arrays (arraystore.hpp): `listing` is its tree, and an
    // array's slice is read a part at a time (ArrayTable).
    std::shared_ptr<ArrayStore> store;
    bool stored = false;    // r: its numbers as they are kept, not scaled
    TableThread pictured;  // (a dataset being written out to be shown as a picture, or an array measured)
    std::string pending_sql;  // (a query buffer's statement and its answer, come before the database was read)
    std::shared_ptr<TableSource> pending_rows;
    bool pending_cut = false;
    std::string table;
    std::string error;
    std::vector<TableColumn> cols;
    std::vector<bool> hidden;
    std::string foot;       // what the bottom row said last, at its right
    std::vector<u32> full;  // the width each column's name and first rows ask for: given where there is room
    std::vector<u32> order;  // the source's rows shown, in order (all: every row, in the file's)
    bool all = true;
    std::vector<TableFilter> filters;
    TableSort sort;

    u64 row = 0;  // the cursor: a row of those shown, and a column
    u32 col = 0;
    u64 top = 0;
    WheelRows wheel, wheel_across;
    u32 left = 0;  // the first column on show
    std::string count;
    bool g = false;
    bool visual = false;
    u64 vrow = 0;
    u32 vcol = 0;
    std::string search;
    i64 search_col = -1;
    bool search_fwd = true;
    bool info = false;
    std::optional<TableStats> stats;
    std::string message;
    bool message_bad = false;
    std::string clip, opened;
    std::function<void(const std::string&)> on_enter;  // (rows from elsewhere: Enter on one, given its first cell)
    // Rows a feature handed over (rowtable.hpp), those added since included,
    // and as many of them as grow() has taken in: `src` is that, or what it
    // makes of it for the rows that pass the filters (TableSource::among),
    // `passing`.
    std::shared_ptr<TableSource> given, base;
    std::shared_ptr<RowTable> handed;  // (`given`, where add_rows() adds to it)
    std::shared_ptr<const std::vector<u32>> passing;
    bool again = false;  // (given's cells are others than base's)
    bool follow = false, at_end = false;  // (TableFeed's; the cursor was on the last row as the rows were asked for in another order)
    bool in_order = true;                 // (the rows on show are in their source's order)
    std::vector<bool> hidden_given, hidden_next;  // (the columns the feature last had hidden here; and as it says now, those to come too)
    std::string note;
    std::function<void(u64, u32, const std::vector<std::string>&)> on_row;  // (Enter on one: its ID, the column, its cells)
    bool growing = false;  // (the rows are being put in order for those added)
    u64 rows_gen = 0;  // (counts up as the rows shown change)
    u64 grown_gen = 0;  // (and as rows are added to them)
    std::unordered_map<u64, u32> inks;  // cells' own inks, by (source row << 20 | column): cell_inks()

    // A rocprof-compute analysis database: shown as the Compute tab
    // (compute.hpp) in place of its list of tables (Backspace: that list).
    std::unique_ptr<ComputeView> compute;
    bool compute_on = false;
    TableThread values;  // (a kernel's values being read)
    TextBox desc_box;
    // Its roofline's picture (block 4), drawn on its own thread for a key
    // (its size, the theme, the data type and level), as a plot is.
    TableThread roofer;
    u32 roof_image = 0;
    u64 roof_asked = 0, roof_have = 0;
    int roof_iw = 0, roof_ih = 0, rx = 0, ry = 0;  // (its size, and where it is: pixels)
    float roof_density = 1;
    ChartFrame roof_frame;
    Chart roof_chart;
    i64 roof_pointer = -1;  // the mark under the pointer
    // Its memory chart's picture (block 3), drawn as the roofline's is.
    TableThread memer;
    u32 mem_image = 0;
    u64 mem_asked = 0, mem_have = 0;
    int mem_iw = 0, mem_ih = 0, mx = 0, my = 0;
    float mem_density = 1;
    std::vector<MemBox> mem_hits;

    // The plot (p): of what, drawn by its own thread for a key (its size,
    // the theme, the rows, what is plotted), and as drawn.
    bool plot = false;
    i64 plot_x = -1;  // the column along x; -1: the rows' places
    std::vector<i64> plot_wanted;  // (a plot asked for before the columns are known: x, then the ys; made once they are)
    std::vector<u32> plot_ys;
    bool plot_counts = false;  // a text column: its commonest values counted
    bool plot_markers = false;  // (asked for as a scatter: TableTabs::plot_when_read)
    u64 plot_r0 = 0, plot_r1 = ~0ull;  // (the rows on show plotted, from and to)
    u64 plot_asked = 0, plot_have = 0;
    u64 plot_of = 0;  // (what was asked for, whatever rows have been added)
    TableThread plotter;
    Renderer* gpu = nullptr;
    u32 device_gen = 0;  // (the renderer's device its pictures are on)
    u32 plot_image = 0;
    ChartFrame frame;
    Chart chart;  // (its numbers: what the pointer reads)
    std::vector<u32> plot_rows;  // each point's row in the source (none kept where they are the source's own, one after another: plot_from on)
    u64 plot_from = 0;
    u64 plot_row(size_t point) const { return point < plot_rows.size() ? plot_rows[point] : plot_from + point; }
    int plot_iw = 0, plot_ih = 0;  // (its picture's size, pixels)
    float plot_density = 1;        // (its pixels to a point)
    int cx = 0, cy = 0, cw = 0, ch = 0;  // (the plot's place, pixels)
    i64 pointer = -1;  // the mark under the pointer
    std::string plot_error;

    // As last laid out.
    int x = 0, y = 0, w = 0, h = 0, pad_x = 0, pad_y = 0;
    u32 grid_cols = 0, grid_rows = 0, gutter = 0, info_at = 0;
    std::vector<std::pair<u32, u32>> col_at;  // (each column on show: its first cell, its width)
    std::vector<u32> col_of;                  // (and which it is)
    TextBox box;
    u64 key = 0, gen = 0;
    float palette[32][4];

    u64 shown() const { return all ? (src ? src->rows() : 0) : order.size(); }
    u64 source_row(u64 r) const { return all ? r : order[r]; }
    u32 data_rows() const {
        const u32 r = grid_rows > 2 ? grid_rows - 2 : 0;
        return plot ? r / 2 : r;
    }
    ~TableView() {
        if (gpu && mem_image) gpu->image_drop(mem_image);
        if (gpu && plot_image) gpu->image_drop(plot_image);
        if (gpu && roof_image) gpu->image_drop(roof_image);
    }
};

// A data file's first read (datafile.hpp): an .npy's array, an .npz's
// list of arrays, or what its engine reads (a Parquet file's rows, a
// workbook's sheets, a file of arrays' tree), on the reader's thread.
void data_open(const std::string& full, const std::string& name, DataKind kind, bool have, std::string given, const std::function<std::string()>& python_of,
               const std::shared_ptr<TableShared>& sh, std::stop_token stop, TableDone& d) {
    if (kind == DataKind::kNpy || kind == DataKind::kNpz) {
        if (!have) {
            auto fetched = [&](u64 done, u64) {
                std::lock_guard lock(sh->mu);
                sh->fetched = done;
            };
            if (!fs_read_range(full, 0, ~0ull, kDataMost, &given, &d.why, stop, fetched)) return;
        }
        auto bytes = std::make_shared<const std::string>(std::move(given));
        d.bytes = bytes;
        if (kind == DataKind::kNpy) {
            std::unique_ptr<NpyTable> t = NpyTable::open(bytes, name, 0, &d.why);
            if (!t) return;
            d.pages = t->pages();
            d.src = std::move(t);
            return;
        }
        d.src = npz_listing(*bytes, &d.why);
        d.members = d.src != nullptr;
        return;
    }
    if (kind == DataKind::kArrays) {  // (a file of arrays; or a MAT-file, HDF5 too, under another name)
        std::string head, w;
        const bool read = fs_kind(full) != 2 && fs_read_range(full, 0, kArrayHead, kArrayHead, &head, &w, stop);
        if (read && head.starts_with("MATLAB 7.3 MAT-file")) {
            d.data = kind = DataKind::kMat73;
        } else if (read && is_remote(full) && !head.empty() && !array_format_of(head, false) && head.find('\0') == std::string::npos) {
            d.text = full;  // (G-code is named .nc too: opened as the text it is)
            return;
        } else {
            auto python = [&python_of, &sh] {
                std::string p = python_of ? python_of() : std::string("python3");
                std::lock_guard lock(sh->mu);
                return sh->python = p, p;
            };
            d.store = array_store_open({.path = full, .python = python}, stop, &d.why);
            d.members = d.store != nullptr;
            if (d.store) d.src = std::make_shared<ArrayTree>(d.store);
            return;
        }
    }
    std::string host, there = full;
    if (is_remote(full)) split_remote(full, &host, &there);
    const std::string python = python_of ? python_of() : std::string("python3");
    {
        std::lock_guard lock(sh->mu);
        sh->python = python;
    }
    EngineRead r;
    if (!engine_read(kind, host, there, python, kEngineRowsMost, stop, &r, &d.why)) return;
    d.members = r.listing;
    d.total = r.total;
    d.src = std::move(r.src);
}

struct TableTabs::Impl {
    Host& host;
    Renderer& gpu;
    u32 ring = 0;  // (the ring round the cursor's point on a plot: for this theme and density)
    u64 ring_key = 0;
    u32 device_gen = 0;  // (the renderer's device the ring is on)
    int ring_px = 0;
    KeptViews views{KeptTab::kTable};
    Impl(Host& h, Renderer& g) : host(h), gpu(g) {}
    ~Impl() {
        const std::shared_ptr<LetGo> all = let_go();
        std::unique_lock lock(all->mu);
        std::vector<std::stop_source> stops;
        for (const auto& [id, s] : all->running) stops.push_back(s);
        lock.unlock();  // (what a stop wakes may take the lock)
        for (std::stop_source& s : stops) s.request_stop();
        lock.lock();
        all->cv.wait_for(lock, std::chrono::milliseconds(500), [&] { return all->running.empty(); });
        if (ring) gpu.image_drop(ring);
    }

    // p: the cursor's column against the rows' places (a text column: its
    // commonest values counted), or a block's columns, the first along x
    // and the numbers after it up (its rows only). Again: no plot.
    void plot_toggle(TableView& v) {
        if (v.plot && !v.visual) return plot_off(v);
        std::vector<u32> cs;
        u64 r0 = 0, r1 = ~0ull;
        if (v.visual) {
            for (u32 c = std::min(v.col, v.vcol); c <= std::max(v.col, v.vcol); ++c)
                if (!v.hidden[c]) cs.push_back(c);
            r0 = std::min(v.row, v.vrow), r1 = std::max(v.row, v.vrow);
            v.visual = false;
        } else {
            cs.push_back(v.col);
        }
        v.plot_x = -1, v.plot_ys.clear(), v.plot_counts = false, v.plot_markers = false;
        if (cs.empty() || v.cols.empty()) return plot_off(v), say(v, "Nothing to plot: no column", true);
        if (cs.size() == 1) {
            v.plot_ys.push_back(cs[0]);
            v.plot_counts = v.cols[cs[0]].type == ColType::kText;
        } else {
            v.plot_x = cs[0];
            for (size_t k = 1; k < cs.size(); ++k)
                if (v.cols[cs[k]].type != ColType::kText) v.plot_ys.push_back(cs[k]);
            if (v.plot_ys.empty()) return plot_off(v), say(v, "Nothing to plot: no column of numbers after the first", true);
        }
        v.plot_r0 = r0, v.plot_r1 = r1;
        v.plot = true;
        v.plot_asked = 0;
        v.pointer = -1;
        v.plot_error.clear();
    }

    void plot_off(TableView& v) {
        v.plot = false;
        v.plotter.stop();
        if (v.plot_image) gpu.image_drop(v.plot_image);
        v.plot_image = 0;
        v.plot_asked = v.plot_have = 0;
        v.pointer = -1;
        v.plot_rows.clear();
        v.chart = {};
        v.frame = {};
    }

    // A metric's description (K), in a box under its row (or over it).
    void desc_popup(TableView& v, const TabLooks& lk, FrameDesc& fd) {
        const ComputeView& c = *v.compute;
        const std::vector<std::string> lines = compute_desc(c, c.cols > 8 ? c.cols - 8 : 1);
        if (lines.empty() || fd.popup_count >= std::size(fd.popups)) return;
        Font& font = *lk.font;
        const int cw = font.cell_w(), ch = font.cell_h();
        u32 w = 0;
        for (const std::string& l : lines) w = std::max(w, width_of(l));
        v.desc_box.resize(w, static_cast<u32>(lines.size()));
        for (u32 i = 0; i < lines.size(); ++i) v.desc_box.put(font, i, 0, lines[i], i == 0 ? 0 : kInkMuted, i == 0 ? Font::kBold : 0);
        Popup& q = fd.popups[fd.popup_count++];
        q = Popup{};
        q.pad_x = cw, q.pad_y = ch / 2;  // (whole rows of the tab's covered: none cut in half)
        q.cols = v.desc_box.cols, q.rows = v.desc_box.rows, q.cells = v.desc_box.cells.data();
        q.w = static_cast<int>(w) * cw + 2 * q.pad_x, q.h = static_cast<int>(lines.size() + 1) * ch;
        q.border_px = static_cast<float>(lk.look.hair), q.radius = lk.look.box;
        const int row_y = v.y + v.pad_y + static_cast<int>(c.blocks_r0 + (c.cur - c.btop)) * ch;
        q.y = row_y + ch + q.h <= v.y + v.h ? row_y + ch : std::max(v.y, row_y - q.h);
        q.x = v.x + v.pad_x;  // (from the tab's first column: nothing under its round corners)
    }

    // The chosen kernel's values read, on their own thread (all kernels': the model's).
    void compute_values_ask(TableView& v) {
        ComputeView& c = *v.compute;
        v.values.stop();
        if (!c.m->each.empty()) {  // (a report's: all of them read with it)
            const i64 b = compute_base_kernel(*c.m, c.kernel);
            const bool there = c.m->base && b >= 0 && static_cast<size_t>(b) < c.m->base->each.size();
            compute_set_values(c, c.kernel, c.kernel < c.m->each.size() ? c.m->each[c.kernel] : nullptr, there ? c.m->base->each[static_cast<size_t>(b)] : nullptr);
            return;
        }
        if (c.kernel == 0) {
            compute_set_values(c, 0, c.m->all, c.m->base ? c.m->base->all : nullptr);
            return;
        }
        v.values.start(v.sh, [db = v.db, m = c.m, k = c.kernel](std::stop_token stop, TableDone& d) {
            d.kind = TableDone::kCompute;
            d.kernel = k;
            d.values = compute_values(*db, *m, m->kernels[k].uuid, stop, &d.why);
            if (const i64 b = compute_base_kernel(*m, k); d.values && b != -2) d.base_values = compute_values(*db, *m->base, b, stop, &d.why);
        });
    }

    // The database's workloads read again: `shown` compared with `base` (rows; -1 the last, and none).
    void compute_reload(TableView& v, i64 shown, i64 base) {
        if (!v.compute || !v.db) return;
        v.compute->message = "Reading the workloads\xE2\x80\xA6";
        v.values.start(v.sh, [db = v.db, shown, base](std::stop_token stop, TableDone& d) {
            d.kind = TableDone::kCompute;
            d.compute = compute_load(*db, stop, &d.why, shown, base);
        });
    }

    // A report read as the baseline of the one shown ("": none).
    void compute_baseline(TableView& v, const std::string& path) {
        if (!v.compute || v.compute->m->each.empty()) return;
        v.compute->message = path.empty() ? "" : "Reading " + path.substr(path.find_last_of('/') + 1) + "\xE2\x80\xA6";
        v.values.start(v.sh, [m = v.compute->m, kernel = v.compute->kernel, path](std::stop_token stop, TableDone& d) {
            d.kind = TableDone::kCompute;
            d.kernel = kernel;
            std::string bytes;
            if (path.empty()) d.compute = compute_against(*m, nullptr);
            else if (fs_read_whole(path, &bytes, &d.why, kReportMost, stop))
                if (std::unique_ptr<ComputeModel> base = ncu_load(bytes, {}, stop, &d.why)) {
                    base->workload = path.substr(path.find_last_of('/') + 1);  // (its file: both are of the same program, as a rule)
                    d.compute = compute_against(*m, std::move(base));
                }
        });
    }

    // A picture's font, inks and density, as the tab's.
    void job_looks(PlotJob& j, const TabLooks& lk) {
        j.density = std::max(1.0f, lk.density);
        j.size = lk.font->px() / j.density * 0.85f;
        j.font_path = lk.font->path(), j.font_index = lk.font->index();
        host.chart_inks(j.pal.ink);
        std::copy(lk.theme->bg, lk.theme->bg + 3, j.pal.bg);
    }

    // The roofline drawn again, for `key`, w by h pixels, on its thread.
    void roof_ask(TableView& v, const TabLooks& lk, u64 key, int w, int h) {
        v.roof_asked = key;
        auto j = std::make_shared<PlotJob>();
        j->w = w, j->h = h;
        job_looks(*j, lk);
        auto c = std::make_shared<Chart>();
        compute_roof_chart(*v.compute->m, v.compute->roof_type, v.compute->roof_level, c.get());
        v.roofer.start(v.sh, [j, c, key](std::stop_token stop, TableDone& d) {
            d.kind = TableDone::kRoof;
            d.key = key;
            d.w = j->w, d.h = j->h, d.density = j->density;
            if (chart_picture(*c, *j, j->w, j->h, stop, &d.frame, &d.rgba, &d.why)) d.chart = std::move(*c);
        });
    }

    // Block 3 on show: its place, asked for again when what it shows changed.
    void mem_layout(TableView& v, const TabLooks& lk) {
        ComputeView& c = *v.compute;
        const i64 at = c.mem_line();
        if (at < 0 || !c.m->mem) return;
        const int cw = lk.font->cell_w(), ch = lk.font->cell_h();
        v.mx = v.x + v.pad_x + 2 * cw;
        v.my = v.y + v.pad_y + static_cast<int>(static_cast<i64>(c.blocks_r0) + at - static_cast<i64>(c.btop)) * ch;
        const int w = static_cast<int>(c.cols > 4 ? c.cols - 4 : 1) * cw;
        const bool on_show = at + c.mem_rows > c.btop && at < static_cast<i64>(c.btop + c.blocks_n);
        if (!on_show || w < cw * 20) return;
        u64 k = kFnvStart;
        auto mix = [&](u64 x) { k = fnv1a_step(k, x); };
        mix(static_cast<u64>(w)), mix(lk.theme_gen), mix(static_cast<u64>(lk.density * 100)), mix(lk.font->generation());
        mix(reinterpret_cast<std::uintptr_t>(c.m.get())), mix(reinterpret_cast<std::uintptr_t>(c.vals.get())), mix(static_cast<u64>(c.mem_item + 1));
        k |= 1;
        if (k == v.mem_asked) return;
        v.mem_asked = k;
        auto j = std::make_shared<PlotJob>();
        j->w = w;
        job_looks(*j, lk);
        auto vals = std::make_shared<std::unordered_map<std::string, MemValue>>(compute_mem_values(c));
        v.memer.start(v.sh, [j, vals, layout = c.m->mem, chosen = c.mem_item, key = k](std::stop_token stop, TableDone& d) {
            d.kind = TableDone::kMem;
            d.key = key;
            d.density = j->density;
            DiagramFont font;
            font.open(j->font_path, j->font_index, font_fallbacks());
            DiagramStyle st;
            st.font = &font;
            st.size = j->size;
            st.palette = j->pal;
            st.stop = stop;
            Drawing dr;
            if (memchart_draw(*layout, *vals, chosen, st, static_cast<float>(j->w) / j->density, &dr, &d.hits, &d.why) && !stop.stop_requested()) {
                RasterImage img = diagram_raster(dr, diagram_scale(dr, j->density), font);
                d.w = img.w(), d.h = img.h();
                d.rgba = std::move(img.pixels());
            }
        });
    }

    // Block 4 on show: its place, asked for again when what it shows changed.
    void roof_layout(TableView& v, const TabLooks& lk) {
        ComputeView& c = *v.compute;
        const i64 at = c.roof_line();
        if (at < 0) return;
        const int cw = lk.font->cell_w(), ch = lk.font->cell_h();
        v.rx = v.x + v.pad_x + 2 * cw;
        v.ry = v.y + v.pad_y + static_cast<int>(static_cast<i64>(c.blocks_r0) + at - static_cast<i64>(c.btop)) * ch;
        // (as tall as the blocks have room for, under its title: no taller than its rows)
        const u32 rows_for = std::clamp<u32>(c.blocks_n > 1 ? c.blocks_n - 1 : 1, 10, kComputeRoofRows);
        const int w = static_cast<int>(c.cols > 4 ? c.cols - 4 : 1) * cw, h = static_cast<int>(rows_for) * ch;
        const bool on_show = at + kComputeRoofRows > c.btop && at < static_cast<i64>(c.btop + c.blocks_n);
        if (!on_show || w < cw * 20) return;
        u64 k = kFnvStart;
        auto mix = [&](u64 x) { k = fnv1a_step(k, x); };
        mix(static_cast<u64>(w)), mix(static_cast<u64>(h)), mix(lk.theme_gen), mix(static_cast<u64>(lk.density * 100)), mix(lk.font->generation());
        mix(reinterpret_cast<std::uintptr_t>(c.m.get())), mix(c.roof_type), mix(static_cast<u64>(c.roof_level + 1));
        k |= 1;
        if (k != v.roof_asked) roof_ask(v, lk, k, w, h);
    }

    // The roofline's picture, clipped to the blocks, and rings round the
    // chosen kernel's points and the one under the pointer.
    void roof_pictures(TableView& v, const TabLooks& lk, FrameDesc& fd) {
        const ComputeView& c = *v.compute;
        const int ch = lk.font->cell_h();
        const int clip[4] = {v.x, v.y + v.pad_y + static_cast<int>(c.blocks_r0) * ch, v.x + v.w, v.y + v.pad_y + static_cast<int>(c.blocks_r0 + c.blocks_n) * ch};
        if (v.mem_image && c.mem_error.empty() && fd.picture_count < std::size(fd.pictures)) {  // (the memory chart's, first)
            PictureDraw& d = fd.pictures[fd.picture_count++];
            d = PictureDraw{};
            d.image = v.mem_image;
            d.rect[0] = static_cast<float>(v.mx), d.rect[1] = static_cast<float>(v.my), d.rect[2] = static_cast<float>(v.mx + v.mem_iw), d.rect[3] = static_cast<float>(v.my + v.mem_ih);
            std::copy(clip, clip + 4, d.clip);
            d.after = fd.popup_count;
            d.clear = true;
        }
        if (!v.roof_image || !v.compute->roof_error.empty()) return;
        auto draw = [&](u32 image, float x0, float y0, float x1, float y1) {
            if (fd.picture_count >= std::size(fd.pictures)) return;
            PictureDraw& d = fd.pictures[fd.picture_count++];
            d = PictureDraw{};
            d.image = image;
            d.rect[0] = x0, d.rect[1] = y0, d.rect[2] = x1, d.rect[3] = y1;
            std::copy(clip, clip + 4, d.clip);
            d.after = fd.popup_count;
            d.clear = true;
        };
        const float x0 = static_cast<float>(v.rx), y0 = static_cast<float>(v.ry);
        draw(v.roof_image, x0, y0, x0 + static_cast<float>(v.roof_iw), y0 + static_cast<float>(v.roof_ih));
        const u32 r = ring_for(lk);
        const float half = static_cast<float>(ring_px) / 2;
        auto ring_at = [&](const ChartFrame::Mark& k) {
            const float rx = x0 + k.x * v.roof_density, ry = y0 + k.y * v.roof_density;
            draw(r, rx - half, ry - half, rx + half, ry + half);
        };
        for (const ChartFrame::Mark& k : v.roof_frame.marks)
            if (c.kernel > 0 && k.point + 1 == c.kernel) ring_at(k);
        if (v.roof_pointer >= 0 && static_cast<size_t>(v.roof_pointer) < v.roof_frame.marks.size()) ring_at(v.roof_frame.marks[static_cast<size_t>(v.roof_pointer)]);
    }

    // A roofline point said: its kernel, level, intensity and rate.
    std::string roof_reading(const TableView& v, i64 m) const {
        if (m < 0 || static_cast<size_t>(m) >= v.roof_frame.marks.size()) return {};
        const ChartFrame::Mark& k = v.roof_frame.marks[static_cast<size_t>(m)];
        const ChartSeries& se = v.roof_chart.series[k.series];
        const ComputeModel& cm = *v.compute->m;
        const std::string name = k.point + 1 < cm.kernels.size() ? cm.kernels[k.point + 1].name : std::string();
        return name + " \xC2\xB7 " + se.name + " " + chart_number(se.x[k.point]) + " FLOP/byte \xC2\xB7 " + chart_number(se.y[k.point]) + " " + v.roof_chart.y.title;
    }

    // The plot drawn again, for `key`, on its thread.
    void plot_ask(TableView& v, const TabLooks& lk, u64 key) {
        v.plot_asked = key;
        auto j = std::make_shared<PlotJob>();
        j->src = v.src;
        if (v.src->kind() == NumTable::kKind) j->nums = static_cast<const NumTable*>(v.src.get());
        const u64 n = v.shown();
        const u64 r0 = std::min(v.plot_r0, n ? n - 1 : 0), r1 = std::min(v.plot_r1, n ? n - 1 : 0);
        j->first_place = r0 + 1;
        if (!n) {
            j->all = false;
        } else if (v.all) {
            j->r0 = r0, j->r1 = r1;
        } else {
            j->all = false;
            j->rows.assign(v.order.begin() + static_cast<std::ptrdiff_t>(r0), v.order.begin() + static_cast<std::ptrdiff_t>(r1) + 1);
        }
        j->x = v.plot_x, j->ys = v.plot_ys, j->counts = v.plot_counts, j->markers = v.plot_markers, j->cols = v.cols;
        j->w = v.cw, j->h = v.ch;
        job_looks(*j, lk);
        v.plotter.start(v.sh, [j, key](std::stop_token stop, TableDone& d) {
            d.kind = TableDone::kPlot;
            d.key = key;
            d.w = j->w, d.h = j->h, d.density = j->density;
            if ((part_source(j->src.get()) || j->src->orders_itself()) && (j->all ? j->r1 - j->r0 + 1 : j->rows.size()) > kPartPlotMost) {
                d.why = "Too many rows to plot: at most " + commas(kPartPlotMost) + " of a table this large";
            } else if (j->all || !j->rows.empty()) {
                j->src = every_cell(j->src, stop);
                plot_make(*j, stop, d.chart, d.rows, &d.frame, &d.rgba, &d.why);
                if (std::string t = cells_trouble(j->src); d.why.empty() && !t.empty()) d.why = std::move(t);
            } else {
                d.why = "No rows to plot";
            }
        });
    }

    // The ring drawn round the cursor's point (the theme's accent).
    u32 ring_for(const TabLooks& lk) {
        const float density = std::max(1.0f, lk.density);
        const Rgb a = lk.colours ? lk.colours->accent : Rgb{1, 1, 1};
        const u64 key = (lk.theme_gen << 16) ^ static_cast<u64>(density * 100);
        if (ring && key == ring_key) return ring;
        if (ring) gpu.image_drop(ring);
        ring_px = static_cast<int>(std::ceil(14 * density));
        RasterImage img(ring_px, ring_px);
        RasterPath p;
        const float r = static_cast<float>(ring_px) / 2;
        p.ellipse(r, r, r - 1.5f * density, r - 1.5f * density);
        const RasterLines o = raster_stroke(raster_flatten(p, 1, 0, 0), RasterStroke{2 * density});
        const float c[4] = {a.r, a.g, a.b, 1};
        img.fill(o, c);
        ring = gpu.image_add(img.pixels().data(), ring_px, ring_px);
        ring_key = key;
        return ring;
    }

    // The plot's picture over the tab's text, and the ring round the
    // pointer's mark, else the cursor's point.
    void plot_pictures(TableView& v, const TabLooks& lk, FrameDesc& fd) {
        if (!v.plot || !v.plot_image || !v.plot_error.empty() || fd.picture_count >= std::size(fd.pictures)) return;
        const int clip[4] = {v.x, v.y, v.x + v.w, v.y + v.h};
        auto draw = [&](u32 image, float x0, float y0, float x1, float y1) {
            if (fd.picture_count >= std::size(fd.pictures)) return;
            PictureDraw& d = fd.pictures[fd.picture_count++];
            d = PictureDraw{};
            d.image = image;
            d.rect[0] = x0, d.rect[1] = y0, d.rect[2] = x1, d.rect[3] = y1;
            std::copy(clip, clip + 4, d.clip);
            d.after = fd.popup_count;
            d.clear = true;
        };
        const float x0 = static_cast<float>(v.cx), y0 = static_cast<float>(v.cy);
        draw(v.plot_image, x0, y0, x0 + static_cast<float>(v.plot_iw), y0 + static_cast<float>(v.plot_ih));
        float px = 0, py = 0;
        bool at = false;
        if (v.pointer >= 0 && static_cast<size_t>(v.pointer) < v.frame.marks.size()) {
            const ChartFrame::Mark& k = v.frame.marks[static_cast<size_t>(v.pointer)];
            px = k.x, py = k.y, at = true;
        } else {
            at = cursor_point(v, &px, &py);
        }
        if (!at) return;
        const u32 r = ring_for(lk);
        const float half = static_cast<float>(ring_px) / 2;
        const float rx = x0 + px * v.plot_density, ry = y0 + py * v.plot_density;
        draw(r, rx - half, ry - half, rx + half, ry + half);
    }

    // Where the cursor's row is on the plot (points, in the chart's own
    // place): its value's bar, or its point of the cursor's column (else the
    // first plotted). False when it is not plotted, or not a number.
    bool cursor_point(const TableView& v, float* x, float* y) const {
        if (!v.plot_image || v.chart.series.empty() || !v.src || v.plot_ys.empty() || v.row >= v.shown()) return false;
        if (v.plot_counts) {
            const u64 row = v.source_row(v.row);
            std::string val(trimmed(v.src->cell(row, v.plot_ys[0])));
            if (!v.src->here(row)) return false;  // (another machine's, asked for now: its value once it has come, not an empty one's bar)
            if (val.empty()) val = "(empty)";
            for (const ChartFrame::Mark& k : v.frame.marks)
                if (k.point < v.chart.x.names.size() && v.chart.x.names[k.point] == val) return *x = k.x, *y = k.y, true;
            return false;
        }
        const u64 n = v.shown();
        const u64 r0 = std::min(v.plot_r0, n ? n - 1 : 0);
        if (v.row < r0) return false;
        const size_t p = static_cast<size_t>(v.row - r0);
        size_t k = 0;
        for (size_t i = 0; i < v.plot_ys.size(); ++i)
            if (v.plot_ys[i] == v.col) k = i;
        if (k >= v.chart.series.size()) return false;  // (another plot asked for since this one was drawn)
        const ChartSeries& se = v.chart.series[k];
        if (p >= se.x.size() || p >= se.y.size() || !std::isfinite(se.y[p]) || !std::isfinite(se.x[p])) return false;
        if (se.kind == ChartSeries::kBars) {
            for (const ChartFrame::Mark& m : v.frame.marks)
                if (m.series == k && m.point == p) return *x = m.x, *y = m.y, true;
            return false;
        }
        *x = v.frame.to_x(se.x[p]), *y = v.frame.to_y(se.y[p]);
        return v.frame.inside(*x, *y);
    }

    // What the pointer (or the cursor) is on, said: the mark's row and numbers.
    std::string reading(const TableView& v, i64 m) const {
        if (m < 0 || static_cast<size_t>(m) >= v.frame.marks.size()) return {};
        const ChartFrame::Mark& k = v.frame.marks[static_cast<size_t>(m)];
        const ChartSeries& se = v.chart.series[k.series];
        if (v.plot_counts) return (k.point < v.chart.x.names.size() ? v.chart.x.names[k.point] : std::string()) + ": " + commas(static_cast<u64>(se.y[k.point])) + " rows";
        std::string out = "row " + commas(v.plot_row(k.point) + 1);
        if (v.plot_x >= 0) out += " \xC2\xB7 " + v.chart.x.title + " " + (k.point < v.chart.x.names.size() ? v.chart.x.names[k.point] : figure(se.x[k.point]));
        out += " \xC2\xB7 " + (se.name.empty() ? v.chart.y.title : se.name) + " " + figure(se.y[k.point]);  // (the chart's own: another plot may be asked for since)
        return out;
    }

    void say(TableView& v, std::string text, bool bad = false) {
        if (v.message == text && v.message_bad == bad) return;
        v.message = std::move(text);
        v.message_bad = bad;
        ++v.gen;  // (drawn)
    }

    // A job on the view's worker (a newer one stops the one before): what
    // it makes goes back through the shared state.
    void job(TableView& v, const char* what, std::function<void(std::stop_token, TableDone&)> fn) {
        const u64 gen = ++v.job_gen;
        v.job_what = what;
        v.ordering = v.growing = false;
        v.after = {};
        v.worker.start(v.sh, [gen, fn = std::move(fn)](std::stop_token stop, TableDone& d) {
            d.gen = gen;
            fn(stop, d);
        });
        ++v.gen;
    }

    // The view's job, if there is one, stopped, and nothing after it.
    static void job_off(TableView& v) {
        v.worker.stop();
        ++v.job_gen;
        v.job_what.clear();
        v.ordering = v.growing = false;
        v.after = {};
    }

    // Something else asked of the rows on the worker: now, or once they are
    // in the order asked for before it (which it would have taken the place of).
    static void once_ordered(TableView& v, std::function<void()> then) {
        if (v.ordering) v.after = std::move(then);
        else then();
    }

    // A read on the view's reader (one at a time; a newer stops the one
    // before): a file, a database's table or a query's answer.
    void read(TableView& v, std::function<void(std::stop_token, TableDone&)> fn) {
        v.reader.stop();
        {
            std::lock_guard lock(v.sh->mu);
            v.sh->progress = 0;
        }
        v.reading = true;
        v.error.clear();
        v.reader.start(v.sh, [fn = std::move(fn)](std::stop_token stop, TableDone& d) mutable {
            d.kind = TableDone::kRead;
            fn(stop, d);
            if (!d.src && d.why.empty() && d.text.empty() && !stop.stop_requested()) d.why = "could not be read";
        });
        ++v.gen;
    }

    // Which part of its file the tab shows, as its view is kept: "" the whole
    // of it, or the list of its tables or members; else one of those by its
    // name. None: rows that are no part of a file (a query's answer, a
    // variable opened into).
    static std::optional<std::string> kept_part(const TableView& v) {
        if (!v.of_file || !v.src || !v.up.empty()) return std::nullopt;
        if (v.src == v.listing) return std::string();
        if (!v.db || v.table.empty() || !v.listing) return v.table;
        for (u64 r = 0; r < v.listing->rows(); ++r)
            if (v.listing->cell(r, 0) == v.table) return v.table;
        return std::nullopt;
    }

    // The sort, the filters and the hidden columns as they are now kept for
    // the file, once they have been changed by hand.
    void keep(TableView& v) {
        const std::optional<std::string> part = kept_part(v);
        if (!part) return;
        std::string now = table_kept_json(v.cols, {v.sort, v.filters, v.hidden});
        std::string& was = v.kept[*part];
        if (now == was) return;
        was = now;
        views.put(v.path, *part, std::move(now));
    }

    // And put as they were left, for rows just come: what fits them.
    void come_back(TableView& v) {
        const std::optional<std::string> part = kept_part(v);
        if (!part) return;
        std::string text, why;
        TableKept k;
        std::vector<std::string> lost;
        const bool any = views.get(v.path, *part, &text, &why) && table_kept_parse(*v.src, text, &k, &lost);
        if (!why.empty()) say(v, "The view kept of it could not be read: " + why, true);
        if (!any) return void(v.kept[*part].clear());
        v.sort = std::move(k.sort), v.filters = std::move(k.filters), v.hidden = std::move(k.hidden);
        v.kept[*part] = table_kept_json(v.cols, {v.sort, v.filters, v.hidden});
        if (v.col < v.hidden.size() && v.hidden[v.col]) v.col = step_col(v, v.col, 1);
        show_col(v);
        room_for_marks(v);
        if (!v.sort.empty() || !v.filters.empty()) reorder(v);
        if (!lost.empty()) {
            std::string said;
            for (const std::string& l : lost) said += (said.empty() ? "" : ", ") + l;
            say(v, "Left out of the view kept, no longer in the file: " + said);
        }
    }

    // A source on show from its first row (or `row`), as read: no order, filter or figures.
    void show(TableView& v, std::shared_ptr<TableSource> src, u64 row) {
        job_off(v);
        v.src = std::move(src);
        ++v.rows_gen;
        if (v.plot) plot_off(v);
        v.order.clear();
        v.all = v.in_order = true;
        v.filters.clear();
        v.sort.clear();
        v.stats.reset();
        v.info = v.visual = false;
        v.row = row, v.col = 0, v.top = 0, v.left = 0;
        widths(v);
        come_back(v);
        show_row(v);
        ++v.gen;
    }

    // A database's table read (all its rows, up to kSqlRowsMost), or what `sql` answers.
    void db_read(TableView& v, const std::string& table, const std::string& sql) {
        if (!v.db) return;
        if (v.src && v.src == v.listing) v.listing_row = v.row;
        std::shared_ptr<SqlDb> db = v.db;
        v.src.reset();
        v.table = table;
        read(v, [db, table, sql](std::stop_token stop, TableDone& d) {
            d.table = table;
            d.src = db->query(sql, kSqlRowsMost, stop, table, &d.cut, &d.why);
        });
    }

    // A database's answer, already here, as what `sql` gives.
    void answered(TableView& v, const std::string& sql, std::shared_ptr<TableSource> rows, bool cut, bool wrote) {
        if (v.src && v.src == v.listing) v.listing_row = v.row;
        v.src.reset();
        v.table = sql;
        read(v, [sql, rows = std::move(rows), cut, db = wrote ? v.db : nullptr](std::stop_token stop, TableDone& d) {
            std::string why;
            if (db) d.listing = db->objects(stop, &why);
            d.table = sql;
            d.src = rows;
            d.cut = cut;
        });
    }

    // Which part is on show: an array's slice said by its axes.
    static std::string member_place(const TableView& v) {
        const auto* t = array_on_show(v.src.get());
        if (!t) return v.member;
        return t->place() + (t->stored && t->numbers_change() ? " as stored" : "");
    }

    // Where the rows opened into have gone, from the top: "s.data{2}".
    static std::string trail(const TableView& v) {
        std::string out;
        for (const TableView::Up& u : v.up) out += (out.empty() || u.where.starts_with('{') || u.where.starts_with('(') ? "" : ".") + u.where;
        return out;
    }

    // A data file's part (an .npz's array, a sheet, a dataset), or slice
    // `page` of the array on show, read (datafile.hpp).
    void member_read(TableView& v, const std::string& member, u64 page) {
        if (v.src && v.src == v.listing) v.listing_row = v.row;
        say(v, {});  // (what was said of the slice before)
        const DataKind kind = v.data;
        std::shared_ptr<const std::string> bytes = v.data_bytes;
        const std::string full = v.path, python = v.engine_python(), name = v.name;
        const bool whole = v.listing == nullptr;  // (the file is the array: an .npy)
        v.src.reset();
        v.table = member;
        read(v, [kind, bytes, full, python, name, member, page, whole](std::stop_token stop, TableDone& d) {
            d.table = whole ? std::string() : member;
            d.page = page;
            if (kind == DataKind::kNpy || kind == DataKind::kNpz) {
                std::shared_ptr<const std::string> b = bytes;
                if (!whole) {
                    std::string one;
                    if (!npz_member(*bytes, member, &one, &d.why)) return;
                    b = std::make_shared<const std::string>(std::move(one));
                }
                std::unique_ptr<NpyTable> t = NpyTable::open(b, whole ? name : member, page, &d.why);
                if (!t) return;
                d.pages = t->pages(), d.page = t->page();
                d.src = std::move(t);
                return;
            }
            std::string machine, there = full;
            if (is_remote(full)) split_remote(full, &machine, &there);
            EngineRead r;
            if (!engine_member(kind, machine, there, python, member, page, kEngineRowsMost, stop, &r, &d.pages, &d.why)) return;
            d.page = std::min(page, d.pages - 1);
            d.total = r.total;
            d.src = std::move(r.src);
        });
    }

    // An array of a file of arrays, or slice `page` of the one on show: its
    // first cells read, the others as they are shown. (`keep`: the cursor stays where it is.)
    void array_read(TableView& v, const std::string& path, u64 page, bool keep) {
        if (v.src && v.src == v.listing) v.listing_row = v.row;
        say(v, {});
        const u64 row = keep ? v.row : 0;
        const u32 col = keep ? v.col : 0, left = keep ? v.left : 0;
        if (!keep) v.stored = false;
        std::shared_ptr<ArrayStore> store = v.store;
        std::shared_ptr<TableShared> sh = v.sh;
        const bool stored = v.stored;
        v.src.reset();
        v.table = path;
        read(v, [store, sh, path, page, stored, row, col, left](std::stop_token stop, TableDone& d) {
            d.table = path;
            const auto& nodes = store->nodes();
            const auto n = std::ranges::find(nodes, path, &ArrayNode::path);
            ArrayView view;
            if (n == nodes.end()) return void(d.why = "no " + path + " in it");
            if (!array_view(store, static_cast<size_t>(n - nodes.begin()), page, stored, &view, &d.why)) return;
            d.page = view.page, d.pages = view.pages, d.row = row, d.col = col, d.left = left, d.stored = stored;
            d.src = ArrayTable::open(std::move(view), [sh] {
                {
                    std::lock_guard lock(sh->mu);
                    sh->done.emplace_back();  // (more cells have come: drawn again)
                }
                post_wake(Wake::kTable);
            }, stop, &d.why);
        });
    }

    // The array on show, or the tree's row: its page (chunkadvice.hpp), how
    // much of it there is in the file asked first.
    void array_page_open(TableView& v) {
        size_t node = 0;
        if (const auto* t = array_on_show(v.src.get())) node = t->node;
        else if (const auto* tree = array_tree(v.src.get()); tree && v.row < v.shown()) node = tree->node(v.source_row(v.row));
        else return;
        say(v, "Measuring " + v.store->nodes()[node].path + "\xE2\x80\xA6");
        away(v, [store = v.store, node, name = v.name](std::stop_token stop) -> std::string {
            const ArrayNode& n = store->nodes()[node];
            ArrayStorage m = n.storage;
            std::string why, language, command;
            if (n.kind == ArrayNode::kArray) {
                if (!store->measure(node, stop, &m, &why)) return "picture-failed:" + why;
                command = store->rechunk(node, chunks_for(n, std::vector<bool>(n.shape.size(), true)), &language);
            }
            return "page:" + name + " " + n.path + "\n" + array_page(n, store->format(), m, command, language);
        });
    }

    // Something made on a thread of its own for the app to open ("picture:",
    // "page:", or "picture-failed:" and why), handed back as the reads are.
    void away(TableView& v, std::function<std::string(std::stop_token)> make) {
        v.pictured.start(v.sh, [make = std::move(make)](std::stop_token stop, TableDone& d) { d.why = make(stop); });
    }

    // P: the array on show as a picture, in the inspector (an .npy, an
    // .npz's array written out to the cache; a slice of a file of arrays'
    // the same, read for it; a MAT-file's variable written as an .npy where
    // the file is, by its engine).
    void picture(TableView& v) {
        if (const auto* t = array_on_show(v.src.get())) {
            const std::string dir = cache_dir() + "/arrays";
            if (std::string err; !fs_mkdirs(dir, &err)) return say(v, err, true);
            say(v, "Reading " + t->place() + "\xE2\x80\xA6");
            return away(v, [view = *t, row = v.shown() ? v.source_row(v.row) : 0, col = v.col, dir, name = v.name](std::stop_token stop) -> std::string {
                std::string npy, said, why, safe = name + view.place().substr(0, view.place().rfind(" ("));
                if (!array_picture(view, row, col, stop, &npy, &said, &why)) return "picture-failed:" + why;
                for (char& c : safe)
                    if (c == '/' || c == ' ' || c == ':') c = '_';
                if (!said.empty()) safe += "_part_" + std::to_string(row / kArrayPicture) + "_" + std::to_string(col / kArrayPicture);
                const std::string out = dir + "/" + safe + (view.stored ? "_stored" : "") + ".npy";
                if (!fs_write(out, npy, &why)) return "picture-failed:Could not write " + out + ": " + why;
                return "picture:" + out + (said.empty() ? "" : "\nThe picture is of " + said);
            });
        }
        if (v.members && v.src == v.listing) return say(v, "Open an array first (Enter)");
        if (v.data == DataKind::kNpy) return host.open_picture(v.path);
        if (v.data == DataKind::kNpz && v.data_bytes) {
            std::string safe = v.name + "-" + v.member;
            for (char& c : safe)
                if (c == '/' || c == ':') c = '_';
            const std::string dir = cache_dir() + "/arrays";
            say(v, "Reading " + v.member + "\xE2\x80\xA6");
            return away(v, [bytes = v.data_bytes, member = v.member, dir, out = dir + "/" + safe + ".npy"](std::stop_token stop) -> std::string {
                std::string one, why;
                if (!npz_member(*bytes, member, &one, &why)) return "picture-failed:" + why;
                if (stop.stop_requested()) return "picture-failed:stopped";
                if (!fs_mkdirs(dir, &why) || !fs_write(out, one, &why)) return "picture-failed:Could not write " + out + ": " + why;
                return "picture:" + out;
            });
        }
        if (v.data == DataKind::kMat73) {
            std::string host_name, there = v.path;
            if (is_remote(v.path)) split_remote(v.path, &host_name, &there);
            std::string safe = v.member;
            for (char& c : safe)
                if (c == '/') c = '_';
            // (There: in a folder of its own, which its Python makes, not a
            // name in a /tmp of everyone's.)
            const std::string out_there = (host_name.empty() ? cache_dir() + "/arrays/" : std::string("@tmp/")) + v.name + safe + ".npy";
            if (std::string err; host_name.empty() && !fs_mkdirs(cache_dir() + "/arrays", &err)) return say(v, err, true);

            say(v, "Writing " + v.member + " as an array\xE2\x80\xA6");
            return away(v, [host_name, there, python = v.engine_python(), member = v.member, out_there](std::stop_token stop) -> std::string {
                std::string why, made;
                if (!engine_member_npy(host_name, there, python, member, out_there, stop, &why, &made)) return "picture-failed:" + why;
                return "picture:" + (host_name.empty() ? made : remote_prefix(host_name) + made);
            });
        }
        say(v, "Not an array: nothing to show as a picture");
    }

    // Sorted by a column: up, then down, then not. `more`: after the
    // columns it is sorted by already, in its place among them; else by it alone.
    void sort_by(TableView& v, u32 col, bool more) {
        if (!v.src) return;
        const auto at = std::ranges::find(v.sort, col, &TableSortKey::col);
        if (more && at == v.sort.end() && !v.sort.empty() && !v.src->sorts_by_several())
            return say(v, "blit's agent there is too old to sort by more than one column", true);
        if (!more && (v.sort.size() != 1 || at == v.sort.end())) v.sort.assign(1, {col, true});
        else if (at == v.sort.end()) v.sort.push_back({col, true});
        else if (at->asc) at->asc = false;
        else v.sort.erase(at);
        room_for_marks(v);
        keep(v);
        reorder(v);
    }

    // (a name that just fitted beside its mark: beside an arrow with its place too)
    static void room_for_marks(TableView& v) {
        for (const TableSortKey& k : v.sort)
            if (TableColumn& c = v.cols[k.col]; v.sort.size() > 1 && c.width == width_of(c.name) + 2) ++c.width;
    }

    // How it is sorted by a column, for its header: an arrow, and its place
    // among several ("": not by it).
    static std::string sort_mark(const TableView& v, u32 col) {
        const auto at = std::ranges::find(v.sort, col, &TableSortKey::col);
        if (at == v.sort.end()) return {};
        return (at->asc ? "\xE2\x86\x91" : "\xE2\x86\x93") + (v.sort.size() > 1 ? std::to_string(at - v.sort.begin() + 1) : std::string());
    }

    // The rows shown grouped by the cursor's column (or a block's), each value
    // with how many rows have it and the sums of the columns of numbers on
    // show, in a table of its own, worked out on its reader's thread.
    void group(TableView& v) {
        if (!v.src || v.cols.empty()) return say(v, "There is no table to group", true);
        std::vector<u32> by, sum;
        const u32 c0 = v.visual ? std::min(v.col, v.vcol) : v.col, c1 = v.visual ? std::max(v.col, v.vcol) : v.col;
        for (u32 c = 0; c < v.cols.size(); ++c) {
            if (c < v.hidden.size() && v.hidden[c]) continue;
            if (c >= c0 && c <= c1) by.push_back(c);
            else if (v.cols[c].type != ColType::kText) sum.push_back(c);
        }
        v.visual = false;
        if (!by.empty()) once_ordered(v, [this, &v, by, sum] { group_by(v, by, sum); });
    }

    void group_by(TableView& v, const std::vector<u32>& by, const std::vector<u32>& sum) {
        std::string names;
        for (const u32 c : by) names += (names.empty() ? "" : ", ") + v.cols[c].name;
        host.open_rows(names + " in " + (v.table.empty() ? v.name : v.table), [held = v.src, all = v.all, order = v.all ? std::vector<u32>() : v.order, by, sum](std::stop_token stop, std::function<void()>, std::string* why) -> std::unique_ptr<TableSource> {
            std::string csv;
            if (held->orders_itself()) {
                if (!held->group_there(by, sum, &csv, why, stop)) return nullptr;
            } else {
                const std::shared_ptr<TableSource> src = every_cell(held, stop);
                TableGroups g;
                if (!table_group(*src, order, all, by, sum, &g, why, stop)) return nullptr;
                if (*why = cells_trouble(src); !why->empty()) return nullptr;
                csv = table_groups_csv(std::move(g));
            }
            return CsvSource::from_bytes(std::move(csv), "groups.csv", stop, {}, why, ',');
        });
    }

    // The rows shown made again: filtered, then sorted (the cursor kept on its row).
    void reorder(TableView& v) {
        if (!v.src) return;
        if (v.src->orders_itself()) {  // (another machine's, filtered and sorted there: its rows are those shown)
            std::shared_ptr<TableSource> src = v.src;
            const std::vector<TableFilter> filters = v.filters;
            const TableSort sort = v.sort;
            const i64 keep = v.shown() ? static_cast<i64>(src->number(std::min(v.row, v.shown() - 1))) : -1;
            job(v, filters.empty() ? "sorting" : "filtering", [src, filters, sort, keep](std::stop_token stop, TableDone& d) {
                d.kind = TableDone::kOrder;
                d.all = true;
                if (!src->reorder(filters, sort, keep, &d.keep, &d.why, stop)) d.keep = -1;
            });
            v.ordering = true;
            return;
        }
        v.at_end = v.follow && v.sort.empty() && at_last(v);
        if (v.base) v.src = v.base, v.passing.reset();
        if (v.filters.empty() && v.sort.empty()) {
            if (!v.all && v.row < v.order.size()) v.row = v.order[v.row];
            if (std::exchange(v.at_end, false) && v.src->rows()) v.row = v.src->rows() - 1;
            v.in_order = true;
            v.all = true;
            v.order.clear();
            job_off(v);
            ++v.gen;
            return;
        }
        if (v.src->rows() > kPartOrderMost && part_source(v.src.get())) {
            v.filters.clear(), v.sort.clear();
            return say(v, "Too many rows to sort or filter (" + commas(v.src->rows()) + "; at most " + commas(kPartOrderMost) + ")", true);
        }
        const std::shared_ptr<TableSource> held = v.src;
        const std::vector<TableFilter> filters = v.filters;
        const TableSort sort = v.sort;
        const i64 keep = v.shown() ? static_cast<i64>(v.source_row(std::min(v.row, v.shown() - 1))) : -1;
        job(v, filters.empty() ? "sorting" : "filtering", [held, filters, sort, keep](std::stop_token stop, TableDone& d) {
            const std::shared_ptr<TableSource> src = every_cell(held, stop);
            d.kind = TableDone::kOrder;
            if (filters.empty()) {
                d.order.resize(src->rows());
                for (u32 i = 0; i < d.order.size(); ++i) d.order[i] = i;
            } else {
                d.order = table_filter(*src, filters, stop);
            }
            d.all = false;
            if (!filters.empty() && held->by_neighbours()) {  // (cells that go by which rows pass: the source for those is the one on show)
                d.passing = std::make_shared<const std::vector<u32>>(d.order);
                d.src = held->among(d.passing);
            }
            table_sort(d.src ? *d.src : *src, d.order, sort, stop);
            if (keep >= 0)
                for (size_t i = 0; i < d.order.size(); ++i)
                    if (d.order[i] == static_cast<u32>(keep)) {
                        d.keep = static_cast<i64>(i);
                        break;
                    }
            troubled(src, d);
            d.reset = d.kind == TableDone::kTrouble;
        });
        v.ordering = true;
    }

    // The cursor on the last of the rows, which are in their source's order
    // (with none yet, too): what is followed.
    static bool at_last(const TableView& v) { return v.in_order && v.row + 1 >= v.shown(); }

    // The rows added since taken in: at the end, or where the sort and the
    // filters put them. Not while a job is at work on the rows (it would be
    // stopped, and rows that keep coming would never let one end) nor while a
    // block is being chosen, whose ends are places on show. Some rows are put
    // in place here at once, more of them on the worker.
    void grow(TableView& v) {
        constexpr u64 kAtOnce = 500;
        if (!v.given || !v.src || v.reading || v.visual || !v.job_what.empty() || v.base == v.given) return;
        const std::shared_ptr<TableSource> was = v.base ? v.base : v.src;
        const bool end = v.follow && at_last(v);
        v.base = v.given;
        bool anew = std::exchange(v.again, false);
        if (const u64 went = v.base->gone() - was->gone()) lose(v, std::min(went, was->rows()));
        const u64 had = was->rows() - std::min(was->rows(), v.base->gone() - was->gone());  // (of those before it, still there)
        v.src = v.passing && v.base->by_neighbours() ? v.base->among(v.passing) : v.base;
        if (had < 200) {  // (as many as widths() reads)
            const std::vector<bool> hidden = v.hidden;
            widths(v);
            for (size_t c = 0; c < v.hidden.size(); ++c) v.hidden[c] = c < hidden.size() ? hidden[c] : c < v.hidden_next.size() && v.hidden_next[c];
            anew = anew || !v.sort.empty();
        } else {
            for (u32 c = 0; anew && c < v.cols.size(); ++c)  // (their text is another: as wide as it asks for)
                if (v.base->keeps_width(c) && v.base->rows())
                    if (const u32 wide = width_of(v.base->shown(v.base->rows() - 1, c)); wide > v.full[c]) v.full[c] = std::min(wide, kFullMost), v.cols[c].width = std::min(wide, kWidthMost);
            for (const TableSortKey& k : v.sort) anew = anew || v.base->columns()[k.col].type != v.cols[k.col].type;
            more_columns(v);
        }
        ++v.grown_gen;
        ++v.gen;
        if (anew) ++v.rows_gen;
        if (v.sort.empty() && v.filters.empty()) {
            if (end && v.src->rows()) v.row = v.src->rows() - 1, show_row(v);
        } else if (anew || v.all) {
            reorder(v), v.growing = true, v.at_end = end;
        } else if (v.base->rows() - had > kAtOnce) {
            job(v, v.filters.empty() ? "sorting" : "filtering", [held = v.base, filters = v.filters, sort = v.sort, order = v.order, passing = v.passing, had](std::stop_token stop, TableDone& d) mutable {
                d.kind = TableDone::kOrder;
                d.all = false;
                d.order = std::move(order), d.passing = std::move(passing);
                d.src = extended(held, filters, sort, had, d.order, d.passing, stop);
            });
            v.ordering = v.growing = true, v.at_end = end;
        } else {
            std::vector<u32> order = std::exchange(v.order, {});
            const i64 on = v.row < order.size() ? static_cast<i64>(order[v.row]) : -1;
            v.src = extended(v.base, v.filters, v.sort, had, order, v.passing, {});
            grown(v, std::move(order), on, end);
            show_row(v);
        }
        if (v.info) count(v);
    }

    // `order` with the rows from `had` on put in, and the source they are then shown by.
    static std::shared_ptr<TableSource> extended(const std::shared_ptr<TableSource>& held, const std::vector<TableFilter>& filters, const TableSort& sort, u64 had,
                                                 std::vector<u32>& order, std::shared_ptr<const std::vector<u32>>& passing, const std::stop_token& stop) {
        if (!held->by_neighbours() || filters.empty()) {
            table_extend(*held, order, had, filters, sort, stop);
            return held;
        }
        auto now = std::make_shared<std::vector<u32>>(passing ? *passing : std::vector<u32>());
        table_extend(*held, *now, had, filters, {}, stop);
        passing = std::move(now);
        std::shared_ptr<TableSource> src = held->among(passing);
        table_extend(*src, order, had, filters, sort, stop);
        return src;
    }

    // The source's first rows gone: those shown from among them too, and the rest by their places now.
    static void lose(TableView& v, u64 went) {
        ++v.rows_gen;
        v.stats.reset();
        if (v.all) {
            v.row -= std::min(v.row, went), v.top -= std::min(v.top, went);
            return;
        }
        u64 row = v.row, top = v.top;
        for (u64 i = 0; i < v.order.size() && i < v.row; ++i)
            if (v.order[i] < went) --row, top -= i < v.top;
        v.row = row, v.top = std::min(top, row);
        const auto off = [went](std::vector<u32>& rows) {
            std::erase_if(rows, [went](u32 r) { return r < went; });
            for (u32& r : rows) r -= static_cast<u32>(went);
        };
        off(v.order);
        if (!v.passing) return;
        std::vector<u32> passing = *v.passing;
        off(passing);
        v.passing = std::make_shared<const std::vector<u32>>(std::move(passing));
    }

    // The columns the rows that have come brought, after those there, and
    // the kinds of the others now; each as wide as its last rows ask for.
    void more_columns(TableView& v) {
        const std::vector<TableColumn>& now = v.base->columns();
        const size_t had = v.cols.size();
        for (size_t c = 0; c < had && c < now.size(); ++c) v.cols[c].name = now[c].name, v.cols[c].type = now[c].type;
        for (size_t c = had; c < now.size(); ++c) {
            u32 wide = std::max(kWidthLeast, width_of(now[c].name) + 2);
            for (u64 r = v.base->rows() - std::min<u64>(v.base->rows(), 200); r < v.base->rows(); ++r) wide = std::max(wide, width_of(v.base->shown(r, static_cast<u32>(c))));
            v.cols.push_back(now[c]);
            v.cols.back().width = std::min(wide, kWidthMost);
            v.full.push_back(std::min(wide, kFullMost));
            v.hidden.push_back(c < v.hidden_next.size() && v.hidden_next[c]);
        }
    }

    // What a feature says of its rows now.
    void fed(TableView& v, TableFeed f) {
        v.name = f.title, v.path = f.path;
        v.again = v.again || f.again;
        v.given = std::move(f.rows);
        v.follow = f.follow;
        v.hidden_next = f.hidden;
        if (v.note != f.note) v.note = std::move(f.note), ++v.gen;
        grow(v);
        const bool left = f.hide || v.hidden_given.empty() || (v.hidden_given.size() <= v.hidden.size() && std::equal(v.hidden_given.begin(), v.hidden_given.end(), v.hidden.begin()));
        // (Those hidden or shown in the tab stay so; a column that is new is as the feature has it.)
        for (size_t c = 0; c < v.hidden.size() && c < f.hidden.size(); ++c)
            if (const bool to = f.hidden[c]; (left || c >= v.hidden_given.size()) && v.hidden[c] != to) v.hidden[c] = to, ++v.gen;
        if (left || f.hidden.size() > v.hidden_given.size()) v.hidden_given = v.hidden;
        if (!v.cols.empty() && v.hidden[v.col]) v.col = step_col(v, v.col, 1) == v.col ? step_col(v, v.col, -1) : step_col(v, v.col, 1);
        std::vector<TableFilter> filters;
        for (TableFilter& own : f.filters) filters.push_back(std::move(own));
        for (const TableFilter& t : v.filters)
            if (!t.kept) filters.push_back(t);
        if (!std::ranges::equal(filters, v.filters, [](const TableFilter& a, const TableFilter& b) { return a.col == b.col && a.text == b.text && a.kept == b.kept; })) {
            v.filters = std::move(filters);
            refilter(v);
        }
        if (f.to_end) {
            if (v.ordering) v.at_end = v.sort.empty();
            else if (v.in_order && v.shown()) v.row = v.shown() - 1, show_row(v), ++v.gen;
        }
    }

    // The rows in their new order for those added: the cursor on the row it
    // is on now (it may have moved since they were asked for), as far down
    // the window as it was.
    static void grown(TableView& v, std::vector<u32> order, i64 on, bool end) {
        const u64 down = v.row - std::min(v.top, v.row);
        v.all = false;
        if (v.in_order && on >= 0 && v.row < order.size() && order[v.row] == static_cast<u32>(on)) {  // (they are all after it)
            v.order = std::move(order);
        } else {
            v.order = std::move(order);
            const auto at = std::ranges::find(v.order, on, [](u32 r) { return static_cast<i64>(r); });
            v.row = at == v.order.end() ? 0 : static_cast<u64>(at - v.order.begin());
            // (no rows left above for want of room that there is below)
            v.top = std::min(v.row - std::min(down, v.row), v.shown() - std::min<u64>(v.shown(), v.data_rows()));
        }
        if (end && v.in_order && v.shown()) v.row = v.shown() - 1;
    }

    // A job whose rows could not all be read has no answer, but why.
    static void troubled(const std::shared_ptr<TableSource>& src, TableDone& d) {
        std::string why = cells_trouble(src);
        if (why.empty()) return;
        d.kind = TableDone::kTrouble;
        d.why = std::move(why);
    }

    void find(TableView& v, bool forward) {
        if (!v.src || v.search.empty()) return;
        if (v.ordering) return once_ordered(v, [this, &v, forward] { find(v, forward); });
        std::shared_ptr<TableSource> src = v.src;
        std::vector<u32> order = v.all ? std::vector<u32>() : v.order;
        const u64 count = v.shown(), from = v.row;
        const std::string needle = v.search;
        const i64 col = v.search_col;
        job(v, "finding", [=](std::stop_token stop, TableDone& d) {
            d.kind = TableDone::kFound;
            const std::shared_ptr<TableSource> all_of = every_cell(src, stop);
            d.found = src->orders_itself() ? src->find_there(from, needle, col, forward, stop) : table_find(*all_of, order, count, from, needle, col, forward, stop);
            if (d.found < 0) troubled(all_of, d);
        });
    }

    void count(TableView& v) {
        if (!v.src || v.col >= v.cols.size()) return;
        if (v.ordering) return once_ordered(v, [this, &v] { count(v); });
        std::shared_ptr<TableSource> src = v.src;
        std::vector<u32> order = v.order;
        const bool all = v.all;
        const u32 col = v.col;
        job(v, "counting", [=](std::stop_token stop, TableDone& d) {
            d.kind = TableDone::kStats;
            const std::shared_ptr<TableSource> all_of = every_cell(src, stop);
            d.stats = src->orders_itself() ? src->stats_there(col, stop) : table_stats(*all_of, order, all, col, stop);
            troubled(all_of, d);
        });
    }

    // Columns' widths: their names (and type mark), and their first rows.
    void widths(TableView& v) {
        v.cols = v.src->columns();
        v.hidden.assign(v.cols.size(), false);
        std::vector<std::string> cells;
        const bool parts = part_source(v.src.get()) != nullptr;  // (their widths are given: most cells are not here)
        const u64 n = parts ? 0 : std::min<u64>(v.src->rows(), 200);
        for (u32 c = 0; c < v.cols.size() && !parts; ++c) v.cols[c].width = std::max(kWidthLeast, width_of(v.cols[c].name) + 2);
        for (u64 r = 0; r < n; ++r) {
            v.src->row(r, cells);
            for (u32 c = 0; c < v.cols.size() && c < cells.size(); ++c) v.cols[c].width = std::max(v.cols[c].width, width_of(v.base ? v.src->shown(r, c) : cells[c]));
        }
        v.full.clear();
        for (TableColumn& c : v.cols) v.full.push_back(std::min(c.width, kFullMost)), c.width = std::clamp(c.width, kWidthLeast, kWidthMost);
        if (v.plot_wanted.size() >= 2) {
            v.plot_x = v.plot_wanted[0] < static_cast<i64>(v.cols.size()) ? v.plot_wanted[0] : -1;
            v.plot_ys.clear();
            for (size_t k = 1; k < v.plot_wanted.size(); ++k)
                if (v.plot_wanted[k] >= 0 && v.plot_wanted[k] < static_cast<i64>(v.cols.size())) v.plot_ys.push_back(static_cast<u32>(v.plot_wanted[k]));
            v.plot_counts = false;
            v.plot_r0 = 0, v.plot_r1 = ~0ull;
            v.plot = !v.plot_ys.empty();
            v.plot_asked = 0;
            v.pointer = -1;
            v.plot_wanted.clear();
        }
    }

    // The cursor's column on show, the columns before it scrolled away as needed.
    void show_col(TableView& v) {
        if (v.cols.empty()) return;
        v.col = std::min<u32>(v.col, static_cast<u32>(v.cols.size() - 1));
        if (v.left > v.col) v.left = v.col;
        const u32 room = v.grid_cols > v.gutter + (v.info ? kInfoCols : 0) ? v.grid_cols - v.gutter - (v.info ? kInfoCols : 0) : 1;
        u32 used = 0;  // (from the cursor's back, as many as there is room for)
        for (u32 c = v.col;; --c) {
            if (!v.hidden[c]) used += v.cols[c].width + kGap;
            if (used > room && c < v.col) {
                v.left = std::max(v.left, c + 1);
                break;
            }
            if (c <= v.left) break;
        }
    }

    void show_row(TableView& v) {
        const u64 n = v.shown();
        if (!n) {
            v.row = v.top = 0;
            return;
        }
        v.row = std::min(v.row, n - 1);
        const u64 vis = std::max<u32>(1, v.data_rows());
        if (v.row < v.top) v.top = v.row;
        if (v.row >= v.top + vis) v.top = v.row - vis + 1;
    }

    // The next column on show from c, by `by` (negative: to the left).
    u32 step_col(const TableView& v, u32 c, i64 by) {
        if (v.cols.empty()) return 0;
        while (by != 0) {
            u32 n = c;
            do {
                if (by > 0 && n + 1 < v.cols.size()) ++n;
                else if (by < 0 && n > 0) --n;
                else break;
            } while (v.hidden[n]);
            if (v.hidden[n] || n == c) break;
            c = n;
            by += by > 0 ? -1 : 1;
        }
        return c;
    }

    // A row's cells, for the columns on show (of a table read as it is shown, only those are asked for).
    static void cells_on_show(const TableView& v, u64 row, std::vector<std::string>& cells) {
        if (!v.base && !part_source(v.src.get())) return v.src->row(row, cells);
        cells.assign(v.cols.size(), std::string());
        for (const u32 c : v.col_of) cells[c] = v.src->shown(row, c);
    }

    std::string cell(const TableView& v, u64 r, u32 c) const { return v.src && r < v.shown() ? v.src->cell(v.source_row(r), c) : std::string(); }

    // The cells from (r0, c0) to (r1, c1), the hidden columns left out: as
    // TSV, or (md) a Markdown table under the columns' names.
    static std::string block(const TableView& v, u64 r0, u32 c0, u64 r1, u32 c1, bool md) {
        std::vector<u64> rows;
        for (u64 r = std::min(r0, r1); r <= std::max(r0, r1) && r < v.shown(); ++r) rows.push_back(v.source_row(r));
        bool all = true;
        return block_of(*v.src, v.cols, v.hidden, rows, std::min(c0, c1), std::max(c0, c1), md, {}, &all);
    }
    // (*all: false, and what there is so far, once a row could not be had or it was stopped.)
    static std::string block_of(const TableSource& src, const std::vector<TableColumn>& cols, const std::vector<bool>& hidden, const std::vector<u64>& rows, u32 c0, u32 c1, bool md,
                                const std::stop_token& stop, bool* all_there) {
        std::string out;
        auto line = [&](const std::vector<std::string>& cells) {
            if (md) {
                out += "|";
                for (const std::string& s : cells) out += " " + md_cell(s) + " |";
            } else {
                for (size_t i = 0; i < cells.size(); ++i) out += (i ? "\t" : "") + tsv_field(cells[i]);
            }
            out += "\n";
        };
        std::vector<std::string> names;
        for (u32 c = c0; c <= c1; ++c)
            if (!hidden[c]) names.push_back(cols[c].name);
        if (md) {
            line(names);
            out += "|";
            for (u32 c = c0; c <= c1; ++c)
                if (!hidden[c]) out += cols[c].type == ColType::kText ? " --- |" : " ---: |";
            out += "\n";
        }
        std::vector<std::string> all, cells;
        for (const u64 r : rows) {
            if (stop.stop_requested() || !src.row_waited(r, all, stop)) return *all_there = false, out;
            cells.clear();
            for (u32 c = c0; c <= c1; ++c)
                if (!hidden[c]) cells.push_back(c < all.size() ? all[c] : std::string());
            line(cells);
        }
        return out;
    }

    void copy(TableView& v, std::string text, const std::string& what) {
        if (!text.empty() && text.back() == '\n') text.pop_back();
        v.clip = text;
        host.copy(text);
        say(v, "Copied " + what);
    }

    // A block copied (as `md`, a Markdown table), its cells waited for on
    // the worker where they are not all here.
    void copy_block(TableView& v, u64 r0, u32 c0, u64 r1, u32 c1, bool md, const std::string& what) {
        if (v.cols.empty()) return say(v, "Nothing to copy: the table has no columns");
        const bool there = v.src->orders_itself();  // (its rows come as they are asked for)
        bool here = !part_source(v.src.get());
        for (u64 r = std::min(r0, r1); there && here && r <= std::max(r0, r1) && r < v.shown(); ++r) here = v.src->here(r);
        if (here) return copy(v, block(v, r0, c0, r1, c1, md), what);
        if (there && v.ordering) return say(v, "The rows are being put in order: they can be copied once they are");  // (they change places there)
        if (r0 > r1) std::swap(r0, r1);
        if (c0 > c1) std::swap(c0, c1);
        if (r0 >= v.shown()) return;
        r1 = std::min(r1, v.shown() - 1);
        if ((r1 - r0 + 1) > kPartCopyMost / (c1 - c0 + 1)) return say(v, "Too much to copy: at most " + commas(kPartCopyMost) + " cells", true);
        std::vector<u64> rows;
        for (u64 r = r0; r <= r1; ++r) rows.push_back(v.source_row(r));
        std::function<void(std::stop_token, TableDone&)> made = [held = v.src, cols = v.cols, hidden = v.hidden, rows = std::move(rows), c0, c1, md, what, there](std::stop_token stop, TableDone& d) {
            const std::shared_ptr<TableSource> src = every_cell(held, stop);
            d.kind = TableDone::kCopied;
            // (One cell on its own: only its column is read.)
            bool all = true;
            d.text = rows.size() == 1 && c0 == c1 && !md && !there ? src->cell(rows[0], c0) + "\n" : block_of(*src, cols, hidden, rows, c0, c1, md, stop, &all);
            d.table = what;
            if (!all) d.kind = TableDone::kTrouble, d.why = kRowsNotHere;
            troubled(src, d);
        };
        once_ordered(v, [this, &v, made = std::move(made)] { job(v, "copying", made); });
    }

    // "Save the rows shown as CSV…" (W): the rows that pass the filters, in
    // the order they are in on show, the columns not hidden, under their names.
    void save_shown(TableView& v) {
        if (!v.src || v.cols.empty()) return say(v, "There is no table to save", true);
        std::string name(path_base(v.path.empty() ? v.name : v.path));
        if (const size_t dot = name.find_last_of('.'); dot != std::string::npos && dot) name.resize(dot);
        if (!v.table.empty()) name += "-" + v.table;
        host.ask_save(v.doc, "Save the rows shown as (.csv, .tsv)", v.path, name + "-shown.csv", [this](TableView& t, std::shared_ptr<FileWrite> to) {
            once_ordered(t, [this, &t, to = std::move(to)] { save_to(t, to); });
            host.redraw();
        });
    }

    void save_to(TableView& v, const std::shared_ptr<FileWrite>& to) {
        if (!v.src || v.cols.empty()) return say(v, "There is no table to save", true);
        const u64 total = v.src->total();  // (the file's; what is left out is said)
        job(v, "saving", [held = v.src, cols = v.cols, hidden = v.hidden, all = v.all, order = v.all ? std::vector<u32>() : v.order, n = v.shown(), total, to](std::stop_token stop, TableDone& d) {
            constexpr size_t kSaveMost = size_t{2} << 30;
            const std::shared_ptr<TableSource> src = every_cell(held, stop);
            const bool tabs = to->path.ends_with(".tsv");
            std::string out;
            const auto line = [&](const auto& cell_of) {
                bool first = true;
                for (u32 c = 0; c < cols.size(); ++c) {
                    if (c < hidden.size() && hidden[c]) continue;
                    if (!first) out += tabs ? '\t' : ',';
                    first = false;
                    out += tabs ? tsv_field(cell_of(c)) : csv_field(cell_of(c));
                }
                out += '\n';
            };
            d.kind = TableDone::kSaved;
            line([&](u32 c) { return cols[c].name; });
            std::vector<std::string> cells;
            for (u64 r = 0; r < n; ++r) {
                if (stop.stop_requested()) return;
                if (!src->row_waited(all ? r : order[r], cells, stop)) return void(d.why = std::string("Not saved. ") + kRowsNotHere);
                line([&](u32 c) { return c < cells.size() ? cells[c] : std::string(); });
                if (out.size() > kSaveMost) return void(d.why = "Not saved: more than 2 GB of text. Filter the rows, or hide columns");
            }
            troubled(src, d);
            d.kind = TableDone::kSaved;
            if (!d.why.empty()) return void(d.why = "Not saved: " + d.why);
            std::string why;
            if (!to->put(std::move(out), &why)) return void(d.why = "Not saved: " + why);
            d.saved = to;
            d.text = "Saved " + std::string(path_base(to->path)) + ": " + commas(n) + (n == 1 && n == total ? " row" : n == total ? " rows" : " of " + commas(total) + " rows");
        });
    }

    // Enter: a database's table opens; a cell naming a place in a file goes
    // there; a long one opens to be read.
    void enter(TableView& v) {
        if (v.col >= v.cols.size()) return say(v, "The table has no columns");
        if (v.src && v.src->orders_itself() && v.row < v.shown() && !v.src->here(v.source_row(v.row))) return say(v, "The row is still being read");
        if (v.on_row) {
            if (v.row >= v.shown()) return;
            const u64 r = v.source_row(v.row), id = v.src->id(r);
            std::vector<std::string> cells;
            v.src->row(r, cells);
            v.opened = "row id " + std::to_string(id);
            return v.on_row(id, v.col, cells);
        }
        if (v.on_enter) {
            const std::string name = cell(v, v.row, 0);
            v.opened = "row " + name;
            return v.on_enter(name);
        }
        if (v.members && v.src == v.listing) {
            const std::string name = cell(v, v.row, 0);
            if (const auto* tree = array_tree(v.src.get()); tree && v.row < v.shown()) {
                const ArrayNode& at = v.store->nodes()[tree->node(v.source_row(v.row))];
                if (at.kind == ArrayNode::kGroup) return fold(v, *tree);
                if (at.kind == ArrayNode::kDimension) return say(v, at.name() + " is a dimension: a length with a name, and no values of its own");
                v.opened = "member " + at.path;
                return array_read(v, at.path, 0, false);
            }
            if (v.data == DataKind::kMat73 && cell(v, v.row, 1) == "group") return say(v, name + " is a group: its datasets are listed under it");
            v.opened = "member " + name;
            return member_read(v, name, 0);
        }
        if (v.src && v.row < v.shown()) {
            std::string where;
            if (std::shared_ptr<TableSource> into = v.src->open_row(v.source_row(v.row), &where)) {
                v.up.push_back({v.src, v.row, where});
                v.opened = "into " + trail(v);
                show(v, std::move(into), 0);
                host.redraw();
                return;
            }
        }
        if (v.db && v.src == v.listing) {
            const std::string name = cell(v, v.row, 0);
            v.opened = "table " + name;
            return db_read(v, name, "SELECT * FROM " + SqlDb::quoted(name));
        }
        const std::string c = cell(v, v.row, v.col);
        if (TextPlace p; !c.empty() && place_in_text(c, 0, &p) && p.line > 0) {
            v.opened = p.path + ":" + std::to_string(p.line);
            host.go_to(p.path, p.line, p.col);
            return;
        }
        if (c.find('\n') != std::string::npos || width_of(c) > v.cols[v.col].width) {
            v.opened = "text of " + v.cols[v.col].name;
            host.show_text(v.cols[v.col].name + ", row " + std::to_string(v.source_row(v.row) + 1), c);
            return;
        }
        say(v, "Nothing more in this cell");
    }

    // A group of a file of arrays folded or unfolded, the tree otherwise where it was.
    void fold(TableView& v, const ArrayTree& tree) {
        if (!v.all) return say(v, "Groups fold while the tree is in its own order: s and F put it back");
        std::shared_ptr<ArrayTree> now = tree.toggled(v.row);
        const u64 row = v.row, top = v.top;
        const u32 col = v.col, left = v.left;
        v.listing = now;
        show(v, std::move(now), row);
        v.top = std::min(top, row), v.col = col, v.left = left;
        show_row(v);
    }

    // The rows shown made again for other filters: what `i` counted was the old rows.
    void refilter(TableView& v) {
        keep(v);
        v.stats.reset();
        reorder(v);
        recount(v);
    }
    // The figures `i` shows, counted if they are not the cursor's column's
    // (once the rows are in their order, if they are being put in one).
    void recount(TableView& v) {
        if (v.info && (!v.stats || v.stats->col != v.col)) count(v);
    }

    static bool filtered(const TableView& v, u32 col) {
        return std::ranges::any_of(v.filters, [&](const TableFilter& f) { return f.col == col && !f.kept; });
    }

    // A filter as it is said: with its column's name, or of the whole row.
    static std::string filter_said(const TableView& v, const TableFilter& f) { return f.col == TableFilter::kRows ? f.text : v.cols[f.col].name + " " + f.text; }

    // What the column's cells are to be, or (kRows) the rows to have, asked.
    void filter_ask(TableView& v, u32 col, const std::string& typed) {
        const bool rows = col == TableFilter::kRows;
        host.ask_text(v.doc, rows ? "Only rows with (" + v.src->filter_hint() + ")" : "Filter " + v.cols[col].name + (filtered(v, col) ? " (empty: off; " : " (") + "> 3, ~ regex, == x, null, !null)",
                      [this, col](TableView& t, const std::string& s) { return filter_typed(t, col, s); }, typed);
    }

    // (the rows' filter there is, to be written again)
    void rows_filter_ask(TableView& v) {
        const auto now = std::ranges::find(v.filters, TableFilter::kRows, &TableFilter::col);
        filter_ask(v, TableFilter::kRows, now == v.filters.end() ? std::string() : now->text);
    }

    std::string filter_typed(TableView& v, u32 col, const std::string& typed) {
        const bool rows = col == TableFilter::kRows;
        if (!rows && col >= v.cols.size()) return {};  // (another table by now)
        if (typed.find_first_not_of(" \t") == std::string::npos && filtered(v, col)) {  // (nothing: the column's own taken off, the others kept)
            std::erase_if(v.filters, [&](const TableFilter& f) { return f.col == col && !f.kept; });
            refilter(v);
            say(v, rows ? "The rows' filter removed" : "Filter on " + v.cols[col].name + " removed");
            return host.redraw(), std::string();
        }
        TableFilter f;
        std::string why;
        if (typed.find_first_not_of(" \t") == std::string::npos) return say(v, "Filter: nothing to filter by", true), host.redraw(), std::string();
        if (!(rows ? v.src->filter_read(typed, &f, &why) : TableFilter::parse(col, typed, &f, &why))) return why;
        if (rows) std::erase_if(v.filters, [](const TableFilter& of) { return of.col == TableFilter::kRows; });  // (the one before it was in the line)
        v.filters.push_back(std::move(f));
        refilter(v);
        host.redraw();
        return {};
    }
};

TableTabs::TableTabs(Host& host, Renderer& gpu) : impl_(std::make_unique<Impl>(host, gpu)) {}
TableTabs::~TableTabs() = default;

bool TableTabs::is_table_path(std::string_view path) { return blit::is_table_path(path); }
bool TableTabs::is_db_path(std::string_view path) { return blit::is_db_path(path); }
bool TableTabs::is_report_path(std::string_view path) { return is_ncu_path(path); }
bool TableTabs::is_mat_path(std::string_view path) { return blit::is_mat_path(path); }

void TableTabs::answer(TableView& v, const std::string& sql, std::shared_ptr<TableSource> rows, bool cut, bool wrote) {
    if (!v.db || !v.listing) {
        v.pending_sql = sql, v.pending_rows = std::move(rows), v.pending_cut = cut;
        return;
    }
    v.compute_on = false;
    impl_->answered(v, sql, std::move(rows), cut, wrote);
    impl_->host.redraw();
}

void TableTabs::database_changed(TableView& v) {
    if (!v.db || !v.listing || v.reading) return;
    // (An answer on show stays as it was given.)
    std::string table;
    std::vector<std::string> cells;
    for (u64 r = 0; !v.table.empty() && r < v.listing->rows(); ++r)
        if (v.listing->row(r, cells); !cells.empty() && cells[0] == v.table) table = v.table;
    const bool list = v.src == v.listing;
    impl_->read(v, [db = v.db, now = v.src, table, list, name = v.table, row = v.row](std::stop_token stop, TableDone& d) {
        d.listing = db->objects(stop, &d.why);
        if (!d.listing) return;
        d.row = row;
        if (list) return void(d.src = d.listing);
        d.table = name;
        if (table.empty()) d.src = now;
        else d.src = db->query("SELECT * FROM " + SqlDb::quoted(table), kSqlRowsMost, stop, table, &d.cut, &d.why);
    });
}
void TableTabs::group(TableView& v) {
    impl_->group(v);
    impl_->host.redraw();
}

void TableTabs::save_shown(TableView& v) {
    impl_->save_shown(v);
    impl_->host.redraw();
}

bool TableTabs::has_arrays(const TableView& v) { return v.store != nullptr; }

bool TableTabs::array_details(TableView& v) {
    if (!v.store || !v.src) return false;
    impl_->array_page_open(v);
    impl_->host.redraw();
    return true;
}

bool TableTabs::is_data_path(std::string_view path) { return is_data_table_path(path); }

std::shared_ptr<TableView> TableTabs::open(const std::string& full, u64 doc, std::string* bytes) {
    auto v = std::make_shared<TableView>();
    v->doc = doc;
    v->gpu = &impl_->gpu;
    v->path = full;
    v->of_file = true;
    const size_t slash = full.find_last_of('/');
    v->name = slash == std::string::npos ? full : full.substr(slash + 1);
    std::shared_ptr<TableShared> sh = v->sh;
    std::string given;
    const bool have = bytes != nullptr;
    if (have) given = std::move(*bytes);
    DataKind kind = data_kind(full);
    if (kind == DataKind::kNone && is_mat_path(full)) {  // (MATLAB 7.3's MAT-files: HDF5)
        std::string head, why;
        if (have ? mat_is_hdf5(std::string_view(given).substr(0, std::min<size_t>(given.size(), 520)))
                 : !is_remote(full) && fs_read_range(full, 0, 520, 520, &head, &why, {}) && mat_is_hdf5(head))
            kind = DataKind::kMat73;
    }
    if (const DataKind data = kind; data != DataKind::kNone) {  // (NumPy, Parquet, a workbook, a file of arrays: datafile.hpp)
        v->data = data;
        std::function<std::string()> python_of;
        if (data != DataKind::kNpy && data != DataKind::kNpz) python_of = impl_->host.python_for(full);
        impl_->read(*v, [full, name = v->name, sh, have, data, given = std::move(given), python_of = std::move(python_of)](std::stop_token stop, TableDone& d) mutable {
            data_open(full, name, data, have, std::move(given), python_of, sh, stop, d);
        });
        return v;
    }
    if (is_report_path(full)) {  // (an Nsight Compute report: the Compute tab, its metrics as a table behind it)
        impl_->read(*v, [full, name = v->name, have, given = std::move(given)](std::stop_token stop, TableDone& d) mutable {
            if (!have && !fs_read_whole(full, &given, &d.why, kReportMost, stop)) return;
            d.compute = ncu_load(given, name, stop, &d.why);
            if (d.compute) d.src = compute_table(*d.compute);
        });
        return v;
    }
    const bool database = is_db_path(full), mat = is_mat_path(full);
    impl_->read(*v, [full, name = v->name, sh, have, database, mat, python_of = impl_->host.python_for(full), given = std::move(given)](std::stop_token stop, TableDone& d) mutable {
        if (!have && !database && !mat && !is_table_path(full) && fs_kind(full) == 2) {  // (a folder: arrays, whatever its name)
            d.data = DataKind::kArrays;
            return data_open(full, name, d.data, false, {}, python_of, sh, stop, d);
        }
        auto progress = [&](u64 done, u64 total) {
            std::lock_guard lock(sh->mu);
            sh->progress = total ? static_cast<double>(done) / static_cast<double>(total) : 0;
        };
        // Another machine's database: asked there by its agent (kQuery, agent 7),
        // only answers crossing; with an older agent, fetched whole as a CSV is.
        // A CSV or TSV there larger than is fetched: read there by its agent
        // (kTable), only the rows shown coming here.
        std::unique_ptr<SqlDb> there_db;
        if (!mat && !have && is_remote(full)) {
            std::string there;
            std::shared_ptr<Remote> r;
            for (int waited = 0; !r && waited < 30000 && !stop.stop_requested(); waited += 200) r = remote_for(full, &there, 200);
            if (!r) {
                if (!stop.stop_requested()) d.why = remote_error(full);
                return;
            }
            if (database && r->agent_level() >= 7) {
                there_db = SqlDb::on(std::move(r), there, &d.why);
                if (!there_db) return;
            } else if (!database && r->table_is_large(there)) {
                if (!r->reads_tables()) return void(d.why = "tables larger than 64 MB on another machine are not shown with an older agent there");
                std::string why;
                d.src = RemoteTable::open(std::move(r), there, [sh] {
                    {
                        std::lock_guard lock(sh->mu);
                        sh->done.emplace_back();  // (a block of rows has come: drawn again)
                    }
                    post_wake(Wake::kTable);
                }, &why, stop);
                if (!d.src) d.why = why;
                return;
            }
        }
        if (!have && is_remote(full) && !there_db) {  // (another machine's: fetched whole first)
            auto fetched = [&](u64 done, u64) {
                std::lock_guard lock(sh->mu);
                sh->fetched = done;
            };
            if (!fs_read_range(full, 0, ~0ull, database ? kRemoteDbMost : Remote::table_fetch_most(), &given, &d.why, stop, fetched)) {
                if (d.why.starts_with("the file is too big") && (database || mat)) d.why = mat ? "MAT-files larger than 64 MB on another machine are not shown yet" : "databases larger than 512 MB on another machine are not shown yet";
                return;
            }
        }
        if (mat) {  // a MAT-file: its variables, each opening (matfile.hpp)
            if (!have && !is_remote(full) && !fs_read(full, &given, kMatMost)) return void(d.why = "the file could not be read");
            if (given.size() >= kMatMost) return void(d.why = "MAT-files larger than 2 GB are not shown");
            auto file = std::make_shared<MatFile>();
            if (!mat_read(given, file.get(), &d.why)) return;
            given = {};
            d.src = mat_table(std::move(file));
            return;
        }
        if (database) {  // its list of tables first
            std::unique_ptr<SqlDb> db = there_db ? std::move(there_db) : have || is_remote(full) ? SqlDb::from_bytes(given, &d.why) : SqlDb::open_file(full, &d.why);
            given = {};
            if (!db) return;
            std::unique_ptr<SqlTable> objects = db->objects(stop, &d.why);
            if (objects && compute_is(*objects)) {  // (rocprof-compute's analysis: the Compute tab)
                std::string why;
                d.compute = compute_load(*db, stop, &why);
                if (!d.compute && !stop.stop_requested()) d.not_compute = why.empty() ? std::string("it could not be read") : why;  // (said; its tables shown)
            }
            d.src = std::move(objects);
            d.db = std::move(db);
        } else if (have || is_remote(full)) {
            d.src = CsvSource::from_bytes(std::move(given), name, stop, progress, &d.why);
        } else {
            d.src = CsvSource::open_file(full, stop, progress, &d.why);
        }
    });
    return v;
}

std::shared_ptr<TableView> TableTabs::open_source(const std::string& name, u64 doc, MakeSource make, std::function<void(const std::string&)> enter) {
    auto v = std::make_shared<TableView>();
    v->on_enter = std::move(enter);
    v->doc = doc;
    v->gpu = &impl_->gpu;
    v->path = v->name = name;
    std::shared_ptr<TableShared> sh = v->sh;
    impl_->read(*v, [sh, make = std::move(make)](std::stop_token stop, TableDone& d) {
        d.src = make(stop, [sh] {
            {
                std::lock_guard lock(sh->mu);
                sh->done.emplace_back();  // (rows have come: drawn again)
            }
            post_wake(Wake::kTable);
        }, &d.why);
    });
    return v;
}

std::shared_ptr<TableView> TableTabs::open_source(const std::string& name, std::shared_ptr<TableSource> src, u64 doc, std::function<void(const std::string&)> enter) {
    auto v = std::make_shared<TableView>();
    v->on_enter = std::move(enter);
    v->doc = doc;
    v->gpu = &impl_->gpu;
    v->name = name;
    impl_->read(*v, [src = std::move(src)](std::stop_token, TableDone& d) { d.src = src; });
    return v;
}

std::shared_ptr<TableView> TableTabs::open_rows(TableRows rows, u64 doc) {
    auto v = std::make_shared<TableView>();
    v->on_row = std::move(rows.enter);
    v->doc = doc;
    v->gpu = &impl_->gpu;
    v->name = std::move(rows.title);
    v->given = v->base = v->handed = std::make_shared<RowTable>(std::move(rows.columns), std::move(rows.rows));
    impl_->read(*v, [src = v->given, sort = std::move(rows.sort)](std::stop_token stop, TableDone& d) {
        d.src = src;
        if (sort.empty()) return;
        d.order.resize(src->rows());
        for (u32 i = 0; i < d.order.size(); ++i) d.order[i] = i;
        table_sort(*src, d.order, sort, stop);
        d.sort = sort;
    });
    return v;
}

void TableTabs::add_rows(TableView& v, std::vector<TableRow> more) {
    if (!v.handed || more.empty()) return;
    v.given = v.handed = v.handed->with(std::move(more));
    impl_->grow(v);
    impl_->host.redraw();
}

std::shared_ptr<TableView> TableTabs::open_feed(TableFeed feed, u64 doc) {
    auto v = std::make_shared<TableView>();
    v->on_row = std::move(feed.enter);
    v->doc = doc;
    v->gpu = &impl_->gpu;
    v->reading = false;
    v->given = v->base = feed.rows;
    impl_->show(*v, feed.rows, feed.rows->rows() ? std::min(feed.at, feed.rows->rows() - 1) : 0);
    impl_->fed(*v, std::move(feed));
    return v;
}

void TableTabs::feed(TableView& v, TableFeed feed) {
    impl_->fed(v, std::move(feed));
    impl_->host.redraw();
}

TableCursor TableTabs::cursor(const TableView& v) const {
    TableCursor c{.open = true, .key_waits = v.g, .busy = !v.job_what.empty() || v.reading || (v.given && v.base != v.given)};
    if (v.src && v.row < v.shown()) c.id = static_cast<i64>(v.src->id(v.source_row(v.row)));
    return c;
}

std::vector<u64> TableTabs::shown_ids(const TableView& v) {
    std::vector<u64> out;
    for (u64 r = 0; r < v.shown(); ++r) out.push_back(v.src->id(v.source_row(r)));
    return out;
}

void TableTabs::plot_when_read(TableView& v, i64 x, std::vector<u32> ys, bool markers) {
    v.plot_markers = markers;
    v.plot_wanted.assign(1, x);
    for (const u32 y : ys) v.plot_wanted.push_back(y);
}

bool TableTabs::plotted(const TableView& v, std::string* x, std::vector<std::string>* ys, bool* markers) {
    if (!v.plot || v.plot_counts || v.plot_x >= static_cast<i64>(v.cols.size())) return false;
    *x = v.plot_x < 0 ? std::string() : v.cols[static_cast<size_t>(v.plot_x)].name;
    ys->clear();
    for (const u32 y : v.plot_ys)
        if (y < v.cols.size()) ys->push_back(v.cols[y].name);
    *markers = v.plot_markers;
    return !ys->empty();
}

void TableTabs::sync(std::span<TableView* const> all) {
    Impl& m = *impl_;
    bool changed = false;
    if (const std::string why = m.views.trouble(); !why.empty()) m.host.saved("A table's view could not be kept: " + why, nullptr);
    for (TableView* const vp : all) {
        TableView& v = *vp;
        std::vector<TableDone> done;
        {
            std::lock_guard lock(v.sh->mu);
            done.swap(v.sh->done);
        }
        for (TableDone& d : done) {
            changed = true;
            ++v.gen;
            if (d.kind == TableDone::kNone) {  // (rows of another machine's table have come: drawn again; or a dataset written to be shown as a picture)
                if (d.why.starts_with("picture:")) {
                    const size_t nl = d.why.find('\n');  // (what it is of, where that is not all)
                    m.say(v, nl == std::string::npos ? std::string() : d.why.substr(nl + 1));
                    m.host.open_picture(d.why.substr(8, nl == std::string::npos ? nl : nl - 8));
                } else if (d.why.starts_with("page:")) {
                    const size_t nl = d.why.find('\n');
                    m.say(v, "");
                    m.host.show_page(d.why.substr(5, nl - 5), d.why.substr(nl + 1));
                } else if (std::string t = cells_trouble(v.src); d.why.empty() && !t.empty()) m.say(v, t, true);
                else if (d.why.starts_with("picture-failed:")) m.say(v, d.why.substr(15), true);
                continue;
            }
            if (d.kind == TableDone::kRead) {
                if (d.run != v.reader.run()) continue;  // (one since asked for in its place, or gone back from)
                v.reading = false;
                if (!d.text.empty()) {
                    m.host.text_instead(v.doc, d.text);
                    continue;
                }
                if (d.db) v.db = std::move(d.db);
                if (d.bytes) v.data_bytes = std::move(d.bytes);
                if (d.members && d.table.empty()) v.members = true;
                if (d.store) v.store = std::move(d.store);
                if (d.data != DataKind::kNone) v.data = d.data;
                if (d.listing) v.listing = std::move(d.listing);
                if (d.src && d.src == v.src && v.db) continue;  // (an answer on show, its database written to since: as it was)
                if (!d.src) {
                    if ((v.db || v.members) && v.listing) {  // (a table or query that failed: back to the list, saying why)
                        m.show(v, v.listing, v.listing_row);
                        v.table.clear();
                        m.say(v, d.why, true);
                    } else {
                        v.error = d.why;
                    }
                    continue;
                }
                std::shared_ptr<TableSource> src = std::move(d.src);
                if ((v.db || v.members) && d.table.empty()) v.listing = src;
                if (v.data != DataKind::kNone) {
                    v.member = d.table, v.page = d.page, v.pages = d.pages, v.data_total = d.total;
                    if (!d.table.empty() || !v.members) v.table = d.table;
                }
                m.show(v, src, std::min(d.row, src->rows() ? src->rows() - 1 : 0));
                if (v.given) v.base = src;
                if (!d.sort.empty()) v.sort = std::move(d.sort), v.order = std::move(d.order), v.all = v.in_order = false;
                if (d.col) v.col = d.col, v.left = d.left, m.show_col(v);
                v.stored = d.stored;
                if (d.compute) {
                    v.compute = std::make_unique<ComputeView>();
                    compute_start(*v.compute, d.compute);
                    v.compute_on = true;
                    m.host.retitle(v.doc, "Compute: " + (d.compute->workload.empty() ? v.name : d.compute->workload));
                } else if (!d.not_compute.empty()) {
                    m.say(v, "Not read as rocprof-compute's analysis: " + d.not_compute, true);
                }
                if (d.cut) m.say(v, "The first " + commas(kSqlRowsMost) + " rows");
                if (v.data_total > v.src->rows()) m.say(v, "The first " + commas(v.src->rows()) + " of " + commas(v.data_total) + " rows");
                if (v.db && !v.pending_sql.empty() && d.table.empty()) {  // (a query buffer's statement, asked while it was being read)
                    const std::string sql = std::move(v.pending_sql);
                    v.pending_sql.clear();
                    v.compute_on = false;
                    m.answered(v, sql, std::move(v.pending_rows), v.pending_cut, false);
                }
                continue;
            }
            if (d.kind == TableDone::kMem) {
                if (!v.compute || d.key != v.mem_asked) continue;
                v.mem_have = d.key;
                v.compute->mem_drawn = true;
                if (d.rgba.empty()) {
                    v.compute->mem_error = d.why.empty() ? std::string("Nothing to draw") : d.why;
                    continue;
                }
                v.compute->mem_error.clear();
                const u32 id = m.gpu.image_add(d.rgba.data(), d.w, d.h);
                if (v.mem_image) m.gpu.image_drop(v.mem_image);
                v.mem_image = id;
                v.mem_iw = d.w, v.mem_ih = d.h, v.mem_density = d.density;
                v.mem_hits = std::move(d.hits);
                const int ch = std::max(1, m.host.looks().font->cell_h());
                compute_mem_rows(*v.compute, static_cast<u32>(std::max(4, (d.h + ch - 1) / ch)));  // (as many rows as it is tall)
                continue;
            }
            if (d.kind == TableDone::kRoof) {
                if (!v.compute || d.key != v.roof_asked) continue;
                v.roof_have = d.key;
                v.roof_pointer = -1;
                v.compute->roof_drawn = true;
                if (d.rgba.empty()) {
                    v.compute->roof_error = d.why.empty() ? std::string("Nothing to draw") : d.why;
                    continue;
                }
                v.compute->roof_error.clear();
                const u32 id = m.gpu.image_add(d.rgba.data(), d.w, d.h);
                if (v.roof_image) m.gpu.image_drop(v.roof_image);
                v.roof_image = id;
                v.roof_iw = d.w, v.roof_ih = d.h, v.roof_density = d.density;
                v.roof_frame = std::move(d.frame);
                v.roof_chart = std::move(d.chart);
                continue;
            }
            if (d.kind == TableDone::kCompute && d.compute) {  // (read again: other workloads compared)
                if (!v.compute) continue;
                const bool hidden = v.compute->small_hidden;
                compute_start(*v.compute, d.compute);
                v.compute->small_hidden = hidden;
                compute_set_values(*v.compute, 0, d.compute->all, d.compute->base ? d.compute->base->all : nullptr);
                v.compute_on = true;
                m.host.retitle(v.doc, "Compute: " + (d.compute->workload.empty() ? v.name : d.compute->workload));
                continue;
            }
            if (d.kind == TableDone::kCompute) {
                if (!v.compute || d.kernel != v.compute->kernel) continue;  // (another chosen since)
                if (d.values) {
                    compute_set_values(*v.compute, d.kernel, std::move(d.values), std::move(d.base_values));
                } else {
                    v.compute->message = d.why.empty() ? "Its values could not be read" : d.why;
                }
                continue;
            }
            if (d.kind == TableDone::kPlot) {
                if (!v.plot || d.key != v.plot_asked) continue;  // (one since asked for, or none now)
                v.plot_have = d.key;
                v.pointer = -1;
                if (!d.why.empty() || d.rgba.empty()) {
                    v.plot_error = d.why.empty() ? std::string("Nothing to plot") : d.why;
                    if (v.plot_image) m.gpu.image_drop(v.plot_image);
                    v.plot_image = 0;
                    continue;
                }
                v.plot_error.clear();
                const u32 id = m.gpu.image_add(d.rgba.data(), d.w, d.h);
                if (v.plot_image) m.gpu.image_drop(v.plot_image);
                v.plot_image = id;
                v.frame = std::move(d.frame);
                v.chart = std::move(d.chart);
                v.plot_rows = std::move(d.rows);
                v.plot_from = std::min(v.plot_r0, v.shown() ? v.shown() - 1 : 0);
                v.plot_iw = d.w, v.plot_ih = d.h, v.plot_density = d.density;
                continue;
            }
            if (d.gen != v.job_gen) continue;  // (a job since asked for in its place)
            v.job_what.clear();
            v.ordering = false;
            const bool growing = std::exchange(v.growing, false);
            const std::function<void()> after = std::exchange(v.after, {});
            if (d.kind == TableDone::kOrder) {
                ++(growing ? v.grown_gen : v.rows_gen);
                const i64 on = v.shown() ? static_cast<i64>(v.source_row(std::min(v.row, v.shown() - 1))) : -1;
                if (d.src) v.src = std::move(d.src);
                else if (v.base) v.src = v.base;
                v.passing = std::move(d.passing);
                v.in_order = v.sort.empty();
                const bool end = std::exchange(v.at_end, false);
                if (growing) {
                    Impl::grown(v, std::move(d.order), on, end);
                } else {
                    v.order = std::move(d.order);
                    v.all = d.all;
                    v.row = end && v.shown() ? v.shown() - 1 : d.keep >= 0 ? static_cast<u64>(d.keep) : 0;
                    v.top = std::min(v.top, v.shown() - std::min<u64>(v.shown(), v.data_rows()));  // (no room left empty under the last row that there are rows above for)
                }
                if (!d.why.empty()) m.say(v, d.why, true);
                else if ((v.order.empty() && !v.all) || (v.src && v.src->orders_itself() && !v.src->rows() && !v.filters.empty())) m.say(v, "No row passes the filter");
                m.show_row(v);
            } else if (d.kind == TableDone::kFound) {
                if (d.found < 0) m.say(v, "Not found: " + v.search, true);
                else {
                    if (static_cast<u64>(d.found) <= v.row && v.search_fwd) m.say(v, "Searched from the top");
                    else if (static_cast<u64>(d.found) >= v.row && !v.search_fwd) m.say(v, "Searched from the bottom");
                    v.row = static_cast<u64>(d.found);
                    m.show_row(v);
                }
            } else if (d.kind == TableDone::kStats) {
                v.stats = std::move(d.stats);
            } else if (d.kind == TableDone::kCopied) {
                m.copy(v, std::move(d.text), d.table);
            } else if (d.kind == TableDone::kSaved) {
                m.say(v, d.why.empty() ? d.text : d.why, !d.why.empty());
                m.host.saved(d.why.empty() ? d.text : d.why, std::move(d.saved));
            } else if (d.kind == TableDone::kTrouble) {  // (the rows as they were)
                if (d.reset) v.all = v.in_order = true, v.order.clear(), v.sort.clear(), v.filters.clear(), v.stats.reset(), ++v.rows_gen;
                m.say(v, d.why, true);
            }
            if (after) after();
            else if (d.kind == TableDone::kOrder || d.kind == TableDone::kFound || d.kind == TableDone::kCopied || d.reset) m.recount(v);  // (a count that another job took the place of)
        }
        m.grow(v);
    }
    if (changed) m.host.redraw();
}

void TableTabs::layout(std::span<const Placed> on_show, FrameDesc& fd) {
    Impl& m = *impl_;
    const TabLooks lk = m.host.looks();
    Font& font = *lk.font;
    const int cw = font.cell_w(), ch = font.cell_h();
    if (m.device_gen != m.gpu.device_generation()) {  // (the GPU's device made again: every picture is of the one gone)
        m.device_gen = m.gpu.device_generation();
        m.ring = 0, m.ring_key = 0;
    }
    for (const Placed& p : on_show) {
        if (fd.popup_count >= std::size(fd.popups)) break;
        TableView& v = *p.view;
        if (v.device_gen != m.gpu.device_generation()) {  // (its charts drawn again, for the new device)
            v.device_gen = m.gpu.device_generation();
            v.mem_image = v.roof_image = v.plot_image = 0;
            v.mem_asked = v.roof_asked = v.plot_asked = 0;
        }
        m.grow(v);  // (rows that waited for a block to be let go of)
        if (p.w < cw * 12 || p.h < ch * 4) continue;
        const u32 cols = static_cast<u32>(p.w / cw), rows = static_cast<u32>(p.h / ch);
        v.x = p.x, v.y = p.y, v.w = p.w, v.h = p.h;
        v.pad_x = (p.w - static_cast<int>(cols) * cw) / 2;
        v.pad_y = (p.h - static_cast<int>(rows) * ch) / 2;
        const bool resized = cols != v.grid_cols || rows != v.grid_rows, first = !v.grid_rows;
        v.grid_cols = cols, v.grid_rows = rows;
        double progress = 0;
        u64 fetched = 0;
        bool working = false;
        {
            std::lock_guard lock(v.sh->mu);
            progress = v.sh->progress, fetched = v.sh->fetched, working = v.reader.running() || v.worker.running();
        }
        const u64 rows_n = v.shown();
        u64 most = v.src ? std::max<u64>(1, v.src->total()) : 1;
        if (v.base && v.base->rows()) most = std::max(most, v.base->number(v.base->rows() - 1) + 1);
        v.gutter = static_cast<u32>(commas(most).size()) + 2;  // (a cell either side of the numbers)
        if (first) v.top = std::min(v.top, rows_n - std::min<u64>(rows_n, v.data_rows()));  // (the cursor on the last row before it was known how many there is room for)
        if (resized) m.show_row(v), m.show_col(v);
        // The plot's place: under the rows (after a rule), left of the column's figures.
        const u32 plot_row = v.data_rows() + 2;
        const u32 text_right = v.info && cols > kInfoCols + v.gutter + 8 ? cols - kInfoCols : cols;
        if (v.plot && v.src) {
            v.cx = p.x + v.pad_x + cw, v.cy = p.y + v.pad_y + static_cast<int>(plot_row) * ch;
            v.cw = std::max(0, static_cast<int>(text_right) - 2) * cw;
            v.ch = rows > plot_row + 1 ? static_cast<int>(rows - 1 - plot_row) * ch : 0;
            u64 pk = kFnvStart;
            auto pmix = [&](u64 k) { pk = fnv1a_step(pk, k); };
            pmix(static_cast<u64>(v.cw)), pmix(static_cast<u64>(v.ch)), pmix(lk.theme_gen), pmix(static_cast<u64>(lk.density * 100)), pmix(font.generation());
            pmix(v.rows_gen), pmix(static_cast<u64>(v.plot_x + 1)), pmix(v.plot_counts), pmix(v.plot_r0), pmix(v.plot_r1);
            for (const u32 c : v.plot_ys) pmix(c);
            const u64 of = pk;
            pmix(v.grown_gen);
            pk |= 1;  // (never 0: none asked)
            // (For rows added alone, once the one under way is drawn: they may come faster than it is.)
            if (pk != v.plot_asked && (of != v.plot_of || !v.plot_asked || !v.plotter.running()) && v.cw >= cw * 16 && v.ch >= ch * 4) v.plot_of = of, m.plot_ask(v, lk, pk);
        }
        u64 key = kFnvStart;
        auto mix = [&](u64 k) { key = fnv1a_step(key, k); };
        mix(cols), mix(rows), mix(font.generation()), mix(lk.theme_gen), mix(v.gen), mix(v.row), mix(v.col), mix(v.top), mix(v.left);
        mix(static_cast<u64>(progress * 1000)), mix(fetched), mix(working), mix(v.visual), mix(v.vrow), mix(v.vcol), mix(v.info);
        mix(v.compute_on), mix(v.compute ? v.compute->vals_kernel : 0), mix(v.roof_have), mix(v.mem_have), mix(v.compute ? v.compute->mem_rows : 0), mix(static_cast<u64>(v.roof_pointer + 1)), mix(v.plot), mix(v.plot_have), mix(v.plot_image), mix(std::hash<std::string>{}(v.plot_error)), mix(static_cast<u64>(v.pointer + 1));
        if (key == v.key) {
            Popup& q = fd.popups[fd.popup_count++];
            q = Popup{};
            q.x = p.x, q.y = p.y, q.w = p.w, q.h = p.h, q.pad_x = v.pad_x, q.pad_y = v.pad_y;
            q.cols = v.box.cols, q.rows = v.box.rows, q.cells = v.box.cells.data();
            q.border_px = 0, q.bg = lk.theme->bg, q.palette = &v.palette[0][0];
            m.plot_pictures(v, lk, fd);
            if (v.compute && v.compute_on) m.roof_pictures(v, lk, fd), m.desc_popup(v, lk, fd);
            continue;
        }
        v.key = key;
        std::memcpy(v.palette, lk.theme->palette, sizeof v.palette);
        if (lk.colours) {
            const Rgb n = lk.colours->syntax_color("number");
            v.palette[kInkNumber][0] = n.r, v.palette[kInkNumber][1] = n.g, v.palette[kInkNumber][2] = n.b, v.palette[kInkNumber][3] = 1;
        }
        TextBox& box = v.box;
        box.resize(cols, rows);
        v.col_at.clear(), v.col_of.clear();
        auto put = [&](u32 r, u32 c, std::string_view s, u32 ink, u32 style = 0) { return box.put(font, r, c, s, ink, style); };

        if (!v.src) {
            const std::string what = !v.error.empty() ? v.name + ": " + v.error
                                     : !v.table.empty() ? "Reading " + v.table
                                     : fetched && v.reading ? "Fetching " + v.name + ": " + commas(fetched >> 10) + " KB"
                                               : "Reading " + v.name + (progress > 0 ? " " + std::to_string(static_cast<int>(progress * 100)) + "%" : std::string());
            put(rows / 2, cols > width_of(what) ? (cols - width_of(what)) / 2 : 0, fit(what, cols), v.error.empty() ? kInkMuted : kInkDiagnostic);
        } else if (v.compute && v.compute_on) {
            compute_layout(*v.compute, box, font, cols, rows, kInkNumber);
            m.mem_layout(v, lk);
            m.roof_layout(v, lk);
        } else {
            v.info_at = v.info && cols > kInfoCols + v.gutter + 8 ? cols - kInfoCols : cols;
            // The columns on show, from `left`.
            // (Too wide for the room: the text columns give way first, down
            // to 12 cells each, so a table's numbers, the point of it, are
            // read whole and its names are cut.)
            std::vector<u32> want(v.cols.size());
            u32 need = v.gutter, text = 0;
            const auto gives = [&](u32 c) { return v.cols[c].type == ColType::kText && want[c] > 12 && !(v.src && v.src->keeps_width(c)); };
            for (u32 c = v.left; c < v.cols.size(); ++c) {
                want[c] = v.cols[c].width;
                if (v.hidden[c]) continue;
                need += want[c] + kGap;
                if (gives(c)) text += want[c] - 12;
            }
            if (need > v.info_at && text && !array_tree(v.src.get())) {  // (a tree's names and shapes are its point: its last columns are gone to)
                const u32 over = std::min(need - v.info_at, text);
                for (u32 c = v.left; c < v.cols.size(); ++c)
                    if (!v.hidden[c] && gives(c))
                        want[c] -= static_cast<u32>((static_cast<u64>(want[c] - 12) * over + text - 1) / text);
            }
            // (Room to spare: to the columns that are cut.)
            if (need < v.info_at) {
                const auto lacks = [&](u32 c) { return !v.hidden[c] && c < v.full.size() && v.full[c] > want[c] ? v.full[c] - want[c] : 0; };
                u32 lack = 0;
                for (u32 c = v.left; c < v.cols.size(); ++c) lack += lacks(c);
                const u32 spare = std::min(lack, v.info_at - need);
                for (u32 c = v.left; c < v.cols.size(); ++c)
                    if (const u32 l = lacks(c)) want[c] += static_cast<u32>(static_cast<u64>(l) * spare / lack);
            }
            u32 at = v.gutter;
            for (u32 c = v.left; c < v.cols.size() && at < v.info_at; ++c) {
                if (v.hidden[c]) continue;
                const u32 wd = std::min(want[c], v.info_at - at);
                v.col_at.push_back({at, wd});
                v.col_of.push_back(c);
                at += want[c] + kGap;
            }
            // The header.
            for (size_t k = 0; k < v.col_of.size(); ++k) {
                const u32 c = v.col_of[k];
                const auto [cx, wd] = v.col_at[k];
                std::string label = v.cols[c].name;
                const std::string sorted = Impl::sort_mark(v, c);
                const std::string mark = " " + (sorted.empty() ? std::string(type_mark(v.cols[c].type)) : sorted);
                const u32 room = wd > width_of(mark) ? wd - width_of(mark) : 0;
                const u32 e = put(0, cx, fit(label, room), 0, Font::kBold);
                put(0, e, mark, sorted.empty() ? kInkMuted : kInkAccent);
            }
            // The rows.
            std::vector<std::string> cells;
            const u64 r0 = std::min(v.row, v.vrow), r1 = std::max(v.row, v.vrow);
            const u32 c0 = std::min(v.col, v.vcol), c1 = std::max(v.col, v.vcol);
            for (u32 i = 0; i < v.data_rows() && v.top + i < rows_n; ++i) {
                const u64 r = v.top + i;
                const u32 gr = 1 + i;
                const u64 sr = v.source_row(r);
                const std::string num = commas(v.src->number(sr) + 1);
                put(gr, v.gutter - 1 - std::min<u32>(v.gutter - 1, static_cast<u32>(num.size())), num, r == v.row ? kInkAccent : kInkMuted);
                m.cells_on_show(v, sr, cells);
                for (size_t k = 0; k < v.col_of.size(); ++k) {
                    const u32 c = v.col_of[k];
                    const auto [cx, wd] = v.col_at[k];
                    const std::string& s = c < cells.size() ? cells[c] : std::string();
                    const CellTone tone = v.src->tone(sr, c);
                    const bool null = null_cell(s);
                    const bool number = v.cols[c].type != ColType::kText && !null;
                    const std::string shown = fit(v.src->keeps_indent(c) ? std::string_view(s) : trimmed(s), wd);
                    const u32 sw = width_of(shown);
                    u32 ink = null || tone == CellTone::kQuiet ? kInkMuted : tone == CellTone::kBad ? kInkDiagnostic : tone == CellTone::kWarning ? kInkAccent : number ? kInkNumber : 0;
                    if (!v.inks.empty())
                        if (const auto it = v.inks.find(sr << 20 | c); it != v.inks.end()) ink = it->second;
                    put(gr, number && sw < wd ? cx + wd - sw : cx, shown, ink);
                    const bool lit = v.visual ? (r >= r0 && r <= r1 && c >= c0 && c <= c1) : (r == v.row && c == v.col);
                    if (lit)
                        for (u32 x = cx; x < cx + wd && x < cols; ++x) box.cells[static_cast<size_t>(gr) * cols + x] |= kCellSelected;
                }
            }
            if (!rows_n) put(2, v.gutter, v.filters.empty() ? "No rows" : "No row passes the filter", kInkMuted);
            // The plot's rule, and its words while there is no picture.
            if (v.plot) {
                const u32 rr = plot_row - 1;
                std::string rule;
                for (u32 x = 0; x < text_right; ++x) rule += "\xE2\x94\x80";
                put(rr, 0, rule, kInkMuted);
                const std::string what = !v.plot_error.empty()                                ? v.plot_error
                                         : v.cw < cw * 16 || v.ch < ch * 4                    ? std::string("No room for the plot")
                                         : !v.plot_image || v.plot_have != v.plot_asked ? std::string("Plotting\xE2\x80\xA6")
                                                                                              : std::string();
                if (!what.empty() && (!v.plot_image || !v.plot_error.empty()) && rows > plot_row + 1) {
                    const u32 mid = plot_row + (rows - 1 - plot_row) / 2;
                    put(mid, text_right > width_of(what) ? (text_right - width_of(what)) / 2 : 0, fit(what, text_right), v.plot_error.empty() ? kInkMuted : kInkDiagnostic);
                }
            }
            // The column's figures, at the right.
            if (v.info && v.info_at < cols && v.col < v.cols.size()) {
                const u32 ix = v.info_at + 1, iw = cols - ix - 1;
                for (u32 r = 0; r + 1 < rows; ++r) put(r, v.info_at, "\xE2\x94\x82", kInkMuted);
                u32 r = 0;
                auto line = [&](const std::string& a, const std::string& b = {}, u32 ink = 0) {
                    if (r + 1 >= rows) return;
                    const u32 e = put(r, ix, fit(a, iw), b.empty() ? ink : kInkMuted);
                    if (!b.empty()) put(r, std::max(e + 1, ix + 10), fit(b, iw > 10 ? iw - 10 : 1), ink);
                    ++r;
                };
                const TableColumn& tc = v.cols[v.col];
                line(fit(tc.name, iw), {}, 0);
                line(type_name(tc.type), {}, kInkMuted);
                if (!v.stats || v.stats->col != v.col) line(v.job_what == "counting" ? "Counting\xE2\x80\xA6" : "", {}, kInkMuted);
                else {
                    const TableStats& s = *v.stats;
                    ++r;
                    line("rows", commas(s.count));
                    line("empty", commas(s.nulls));
                    line("distinct", commas(s.distinct) + (s.distinct_more ? "+" : ""));
                    if (s.numeric && !s.bins.empty()) {
                        if (s.infinite) line("infinite", commas(s.infinite), kInkNumber);
                        line("least", figure(s.min), kInkNumber);
                        line("most", figure(s.max), kInkNumber);
                        line("mean", figure(s.mean), kInkNumber);
                        line("spread", figure(s.sd), kInkNumber);
                        ++r;
                        const u64 top = *std::ranges::max_element(s.bins);
                        const int bar = iw > 2 ? static_cast<int>(iw) - 2 : 1;
                        for (u64 b : s.bins) {
                            if (r + 1 >= rows) break;
                            put(r++, ix, bar_text(top ? static_cast<double>(b) / static_cast<double>(top) : 0, bar, ""), kInkAccent);
                        }
                    } else if (!s.numeric) {
                        line("shortest", s.shortest);
                        line("longest", s.longest);
                    }
                }
            }
            // The bottom row: where the cursor is, how the rows are ordered, what is under way.
            std::string where = (v.db ? (v.table.empty() ? std::string("tables") : v.table) + " \xC2\xB7 " : std::string()) +
                                (!v.up.empty() ? Impl::trail(v) + " \xC2\xB7 " : std::string()) +
                                (v.members ? (v.src == v.listing ? (v.store ? v.store->format() : std::string(v.data == DataKind::kNpz ? "arrays" : v.data == DataKind::kSheet ? "sheets" : "datasets")) : Impl::member_place(v)) + " \xC2\xB7 " : std::string()) +
                                (v.pages > 1 ? "slice " + std::to_string(v.page + 1) + " of " + commas(v.pages) + " \xC2\xB7 " : std::string()) + "row " + commas(rows_n ? v.row + 1 : 0) + " of " + commas(rows_n);
            if (v.src->total() != rows_n) where += " (" + commas(v.src->total()) + " in all)";
            if (!v.cols.empty()) where += " \xC2\xB7 col " + std::to_string(v.col + 1) + " of " + std::to_string(v.cols.size()) + " " + v.cols[v.col].name;
            for (size_t i = 0; i < v.sort.size(); ++i) where += (i ? ", " : " \xC2\xB7 sorted by ") + v.cols[v.sort[i].col].name + (v.sort[i].asc ? " \xE2\x86\x91" : " \xE2\x86\x93");
            for (const TableFilter& f : v.filters) where += " \xC2\xB7 " + Impl::filter_said(v, f);
            if (!v.note.empty()) where += " \xC2\xB7 " + v.note;
            const std::string lost = v.src->lost();
            if (!lost.empty()) where = lost;
            const u32 e = put(rows - 1, 1, fit(where, cols > 2 ? cols - 2 : 1), lost.empty() ? kInkMuted : kInkDiagnostic);
            std::string right = !lost.empty() ? std::string() : working && !v.job_what.empty() ? v.job_what + "\xE2\x80\xA6" : v.message;
            if (v.plot && v.pointer >= 0 && right.empty()) right = m.reading(v, v.pointer);
            if (v.visual) right = "block: y copies, gy as Markdown";
            // (Nothing to say: the cursor's own cell, where its column cuts it.)
            u32 ink = (working || v.visual) ? kInkAccent : v.message_bad ? kInkDiagnostic : kInkMuted;
            if (right.empty() && rows_n && e + 16 < cols)
                if (const auto k = std::ranges::find(v.col_of, v.col); k != v.col_of.end())
                    if (const std::string s = std::string(trimmed(m.cell(v, v.row, v.col))); width_of(s) > v.col_at[static_cast<size_t>(k - v.col_of.begin())].second) right = fit(s, cols - e - 4), ink = 0;
            v.foot = right;
            if (!right.empty() && e + 3 + width_of(right) < cols)
                put(rows - 1, cols - 1 - width_of(right), right, ink);
        }
        Popup& q = fd.popups[fd.popup_count++];
        q = Popup{};
        q.x = p.x, q.y = p.y, q.w = p.w, q.h = p.h, q.pad_x = v.pad_x, q.pad_y = v.pad_y;
        q.cols = box.cols, q.rows = box.rows, q.cells = box.cells.data();
        q.border_px = 0, q.bg = lk.theme->bg, q.palette = &v.palette[0][0];
        m.plot_pictures(v, lk, fd);
        if (v.compute && v.compute_on) m.roof_pictures(v, lk, fd), m.desc_popup(v, lk, fd);
    }
}

void TableTabs::cell_inks(TableView& v, std::span<const CellInk> inks) {
    v.inks.clear();
    for (const CellInk& c : inks)
        if (c.col < (1u << 20)) v.inks[c.row << 20 | c.col] = c.ink;
    ++v.gen;
    impl_->host.redraw();
}

bool TableTabs::hit(const TableView& v, int px, int py) { return px >= v.x && px < v.x + v.w && py >= v.y && py < v.y + v.h; }

TableTabs::Key TableTabs::key(TableView& v, const SDL_KeyboardEvent& k) {
    if (k.mod & (SDL_KMOD_ALT | SDL_KMOD_GUI)) return Key::kNotMine;
    Impl& m = *impl_;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0, ctrl = (k.mod & SDL_KMOD_CTRL) != 0;
    // The Compute tab's own keys (compute.hpp); `:` asks its database in SQL.
    if (v.compute && v.compute_on && v.src) {
        const ComputeAct a = compute_key(*v.compute, k);
        switch (a.kind) {
            case ComputeAct::kNotMine:
                if (k.key == SDLK_SEMICOLON && shift) break;
                return Key::kNotMine;
            case ComputeAct::kChoose: m.compute_values_ask(v); break;
            case ComputeAct::kTables: v.compute_on = false; break;
            case ComputeAct::kSource: m.host.go_to_recorded(v.path, a.text, a.line); break;
            case ComputeAct::kCompare: m.host.compute_compare(v.doc, v.path, v.compute->m); break;
            case ComputeAct::kCopy:
                v.clip = a.text;
                m.host.copy(a.text);
                v.compute->message = "Copied";
                break;
            default: break;
        }
        if (a.kind != ComputeAct::kNotMine) {
            ++v.gen;
            m.host.redraw();
            return Key::kTook;
        }
    }
    // A database: Backspace goes back to its list of tables (from a table
    // still being read, too), and from the list to the Compute tab; `:` asks it in SQL.
    // A row opened into a table: Backspace back to the one it was in, on its row.
    if (!v.up.empty() && k.key == SDLK_BACKSPACE && !ctrl) {
        TableView::Up u = std::move(v.up.back());
        v.up.pop_back();
        m.show(v, std::move(u.src), u.row);
        v.opened = v.up.empty() ? std::string("back to the top") : "back to " + Impl::trail(v);
        m.host.redraw();
        return Key::kTook;
    }
    if (v.compute && !v.compute_on && !v.db && k.key == SDLK_BACKSPACE && !ctrl) {  // (a report's metrics: back to the Compute tab)
        v.compute_on = true;
        ++v.gen;
        m.host.redraw();
        return Key::kTook;
    }
    if ((v.db || v.members) && v.listing && k.key == SDLK_BACKSPACE && !ctrl) {
        if (v.src == v.listing) {
            if (v.compute && !v.compute_on) {
                v.compute_on = true;
                ++v.gen;
                m.host.redraw();
            }
            return Key::kTook;
        }
        v.reader.stop();
        v.reading = false;
        v.table.clear();
        v.member.clear();
        v.page = 0, v.pages = 1, v.data_total = 0;
        m.show(v, v.listing, v.listing_row);
        m.host.redraw();
        return Key::kTook;
    }
    if (!v.src) return k.key == SDLK_ESCAPE ? Key::kNotMine : Key::kTook;
    if (v.db && k.key == SDLK_SEMICOLON && shift) {
        m.host.ask_text(v.doc, "SQL", [&m](TableView& t, const std::string& sql) {
            if (sql.find_first_not_of(" \t") == std::string::npos) return;
            t.compute_on = false;
            m.db_read(t, sql, sql);
            m.host.redraw();
        });
        return Key::kTook;
    }
    // An array of more than two dimensions: ] and [ step through the slices
    // of its leading axes (a count before them: that many); P shows it as a
    // picture (the inspector), where it is one.
    if (v.data != DataKind::kNone && (k.key == SDLK_RIGHTBRACKET || k.key == SDLK_LEFTBRACKET) && !shift && !ctrl && (v.src != v.listing || !v.members)) {
        const u64 by = v.count.empty() ? 1 : std::stoull(v.count);
        v.count.clear();
        if (v.pages <= 1) return m.say(v, "One slice: nothing to step through"), m.host.redraw(), Key::kTook;
        const u64 to = k.key == SDLK_RIGHTBRACKET ? std::min(v.pages - 1, v.page + by) : v.page >= by ? v.page - by : 0;
        if (to != v.page) v.store ? m.array_read(v, v.member, to, true) : m.member_read(v, v.member, to);
        else m.say(v, k.key == SDLK_RIGHTBRACKET ? "The last slice" : "The first slice");
        m.host.redraw();
        return Key::kTook;
    }
    if (v.db && k.key == SDLK_Q && shift && !ctrl) {  // Q: the database's query buffer (appsql.cpp)
        m.host.query_buffer(v.path);
        return Key::kTook;
    }
    if (v.data != DataKind::kNone && k.key == SDLK_P && shift && !ctrl) {
        m.picture(v);
        m.host.redraw();
        return Key::kTook;
    }
    // A file of arrays: c opens the page of the array on show or of the
    // tree's row (its chunks, what reading it costs, its attributes); r
    // shows a packed array's numbers as they are stored, and back.
    if (v.store && k.key == SDLK_C && !shift && !ctrl) {
        m.array_page_open(v);
        m.host.redraw();
        return Key::kTook;
    }
    if (const auto* t = v.store && k.key == SDLK_R && !shift && !ctrl ? array_on_show(v.src.get()) : nullptr) {
        if (!t->numbers_change()) m.say(v, "Its numbers are shown as they are stored: it has no scale, offset or missing value");
        else {
            v.stored = !v.stored;
            m.array_read(v, v.member, v.page, true);
        }
        m.host.redraw();
        return Key::kTook;
    }
    const u64 n = v.shown();
    const u64 page = std::max<u32>(1, v.data_rows());
    const u64 cnt = v.count.empty() ? 1 : std::stoull(v.count);
    const bool counted = !v.count.empty();
    auto done = [&] {
        v.count.clear();
        v.g = false;
        m.show_row(v);
        m.show_col(v);
        ++v.gen;
        m.host.redraw();
        return Key::kTook;
    };
    auto down = [&](u64 by) { v.row = n ? std::min(n - 1, v.row + by) : 0; };
    auto up = [&](u64 by) { v.row = v.row > by ? v.row - by : 0; };
    if (ctrl) {
        switch (k.key) {
            case SDLK_D: down(page / 2); v.top = std::min(v.top + page / 2, n > page ? n - page : 0); return done();
            case SDLK_U: up(page / 2); v.top = v.top > page / 2 ? v.top - page / 2 : 0; return done();
            case SDLK_F: down(page); return done();
            case SDLK_B: up(page); return done();
            case SDLK_V:
                v.visual = !v.visual;
                v.vrow = v.row, v.vcol = v.col;
                return done();
            default: return Key::kNotMine;
        }
    }
    if (k.key == SDLK_ESCAPE) {
        if (v.count.empty() && !v.g && !v.visual && !v.info && v.message.empty()) {
            if (!v.plot) return Key::kNotMine;
            m.plot_off(v);  // (last: the plot)
            return done();
        }
        v.visual = v.info = false;
        v.message.clear();
        return done();
    }
    v.message.clear();
    // A table without columns (an empty file, an array of shape (3, 0)): only its rows are moved through.
    if (v.cols.empty() && (k.key != SDLK_0 || v.count.empty())) {
        static constexpr SDL_Keycode kOfColumns[] = {SDLK_H, SDLK_L, SDLK_B, SDLK_W, SDLK_LEFT, SDLK_RIGHT, SDLK_0, SDLK_HOME, SDLK_END, SDLK_SLASH, SDLK_N, SDLK_S, SDLK_F,
                                                     SDLK_I, SDLK_D, SDLK_COMMA, SDLK_PERIOD, SDLK_MINUS, SDLK_EQUALS, SDLK_Y, SDLK_P, SDLK_RETURN, SDLK_KP_ENTER};
        if (std::ranges::find(kOfColumns, k.key) != std::end(kOfColumns) || (shift && (k.key == SDLK_4 || k.key == SDLK_6))) return m.say(v, "The table has no columns"), done();
    }
    // The second key of g's: gg, g/, gf, gy, gd, gb.
    if (v.g) {
        v.g = false;
        if (k.key == SDLK_B && !shift) {
            m.group(v);
            return done();
        }
        if (k.key == SDLK_D && !shift) {
            const std::string c = n ? m.cell(v, v.row, v.col) : std::string();
            if (c.empty() || !m.host.source_of(v.doc, c)) return m.say(v, "Nothing to go to from this cell", true), done();
            v.opened = "source of " + c;
            return done();
        }
        if (k.key == SDLK_G && !shift) {
            v.row = counted ? std::min(n ? n - 1 : 0, cnt - 1) : 0;
            return done();
        }
        if (k.key == SDLK_SLASH && !shift) {
            m.host.ask_text(v.doc, "Find in " + v.cols[v.col].name, [&m, col = v.col](TableView& t, const std::string& s) {
                t.search = s, t.search_col = col, t.search_fwd = true;
                m.find(t, true);
                m.host.redraw();
            });
            return done();
        }
        if (k.key == SDLK_F && !shift) {  // (f, of the whole row)
            m.rows_filter_ask(v);
            return done();
        }
        if (k.key == SDLK_Y && !shift) {
            if (v.visual) m.copy_block(v, v.vrow, v.vcol, v.row, v.col, true, "the block as a Markdown table");
            else m.copy_block(v, v.row, 0, v.row, static_cast<u32>(v.cols.size() - 1), true, "the row as a Markdown table");
            v.visual = false;
            return done();
        }
        return done();
    }
    if (k.key >= SDLK_0 && k.key <= SDLK_9 && !shift && (k.key != SDLK_0 || !v.count.empty())) {
        if (v.count.size() < 12) v.count += static_cast<char>('0' + (k.key - SDLK_0));
        ++v.gen;
        return Key::kTook;
    }
    switch (k.key) {
        case SDLK_J: case SDLK_DOWN: if (!shift) down(cnt); return done();
        case SDLK_K: case SDLK_UP: if (!shift) up(cnt); return done();
        case SDLK_H: case SDLK_LEFT: case SDLK_B:
            if (shift) return done();
            v.col = m.step_col(v, v.col, -static_cast<i64>(cnt));
            return done();
        case SDLK_L: case SDLK_RIGHT: case SDLK_W:
            if (shift && k.key == SDLK_W) return m.save_shown(v), done();
            if (shift) return done();
            v.col = m.step_col(v, v.col, static_cast<i64>(cnt));
            return done();
        case SDLK_0: case SDLK_HOME:
            v.col = m.step_col(v, 0, 0);
            if (v.hidden[v.col]) v.col = m.step_col(v, v.col, 1);
            return done();
        case SDLK_END:
            v.col = m.step_col(v, static_cast<u32>(v.cols.size() - 1), v.hidden.back() ? -1 : 0);
            return done();
        case SDLK_4:
            if (shift) v.col = m.step_col(v, static_cast<u32>(v.cols.size() - 1), v.hidden.back() ? -1 : 0);  // ($)
            return done();
        case SDLK_6:
            if (shift) v.col = v.hidden[0] ? m.step_col(v, 0, 1) : 0;  // (^)
            return done();
        case SDLK_G:
            if (!shift) {
                v.g = true;
                ++v.gen;
                return Key::kTook;
            }
            v.row = counted ? std::min(n ? n - 1 : 0, cnt - 1) : (n ? n - 1 : 0);
            return done();
        case SDLK_PAGEDOWN: down(page); return done();
        case SDLK_PAGEUP: up(page); return done();
        case SDLK_SLASH:
            if (shift) return done();
            m.host.ask_text(v.doc, "Find in the table", [&m](TableView& t, const std::string& s) {
                t.search = s, t.search_col = -1, t.search_fwd = true;
                m.find(t, true);
                m.host.redraw();
            });
            return done();
        case SDLK_N:
            if (v.search.empty()) return m.say(v, "Nothing to find again: / first", true), done();
            v.search_fwd = !shift;
            m.find(v, !shift);
            return done();
        case SDLK_S:
            m.sort_by(v, v.col, shift);
            return done();
        case SDLK_F:
            if (shift) {
                std::erase_if(v.filters, [](const TableFilter& f) { return !f.kept; });
                m.refilter(v);
                m.say(v, "Filters cleared");
                return done();
            }
            if (v.src->whole_rows()) m.rows_filter_ask(v);
            else m.filter_ask(v, v.col, {});
            return done();
        case SDLK_I:
            if (shift) return done();
            v.info = !v.info;
            m.recount(v);
            return done();
        case SDLK_COMMA: case SDLK_PERIOD:
            if (!shift) return done();
            {
                // (From what it has on show, where room to spare made that more.)
                u32& w = v.cols[v.col].width;
                if (const auto at = std::ranges::find(v.col_of, v.col); at != v.col_of.end()) w = std::max(w, v.col_at[static_cast<size_t>(at - v.col_of.begin())].second);
                w = std::clamp<u32>(k.key == SDLK_PERIOD ? w + 2 : w - std::min<u32>(2, w), kWidthLeast, 200);
            }
            if (v.col < v.full.size()) v.full[v.col] = v.cols[v.col].width;
            ++v.gen;
            return done();
        case SDLK_MINUS:
            if (shift) return done();
            if (std::ranges::count(v.hidden, false) <= 1) return m.say(v, "The last column on show stays", true), done();
            v.hidden[v.col] = true;
            m.keep(v);
            v.col = m.step_col(v, v.col, 1) == v.col ? m.step_col(v, v.col, -1) : m.step_col(v, v.col, 1);
            m.say(v, "Hidden: = shows them all");
            return done();
        case SDLK_EQUALS:
            if (shift) return done();
            v.hidden.assign(v.cols.size(), false);
            m.keep(v);
            return done();
        case SDLK_Y:
            if (v.visual) m.copy_block(v, v.vrow, v.vcol, v.row, v.col, false, "the block");
            else if (shift) m.copy_block(v, v.row, 0, v.row, static_cast<u32>(v.cols.size() - 1), false, "the row");
            else if (part_source(v.src.get()) || v.src->orders_itself()) m.copy_block(v, v.row, v.col, v.row, v.col, false, "the cell");
            else {
                v.clip = m.cell(v, v.row, v.col);
                m.host.copy(v.clip);
                m.say(v, "Copied the cell");
            }
            v.visual = false;
            return done();
        case SDLK_P:
            if (shift) break;
            m.plot_toggle(v);
            return done();
        case SDLK_RETURN: case SDLK_KP_ENTER:
            if (n) m.enter(v);
            if (!v.src) return m.host.redraw(), Key::kTook;  // (a database's table being read)
            return done();
        default: break;
    }
    // (Other letters are nobody's here: not typed into the empty text behind the tab.)
    if ((k.key >= SDLK_A && k.key <= SDLK_Z) || k.key == SDLK_SPACE) return Key::kTook;
    return Key::kNotMine;
}

void TableTabs::wheel(TableView& v, const SDL_MouseWheelEvent& e, SDL_Keymod mod, float py) {
    if (!v.src) return;
    Impl& m = *impl_;
    if (v.compute && v.compute_on) {
        const TabLooks lk = m.host.looks();
        const int ch = lk.font->cell_h();
        const int gy = (static_cast<int>(py) - v.y - v.pad_y) / std::max(1, ch);
        compute_wheel(*v.compute, static_cast<u32>(std::max(0, gy)), v.wheel.turn(-e.y * m.host.scroll_lines()));
        ++v.gen;
        m.host.redraw();
        return;
    }
    const float lines = m.host.scroll_lines();
    const bool across = (mod & SDL_KMOD_SHIFT) || std::fabs(e.x) > std::fabs(e.y);
    if (across) {
        const float by = (mod & SDL_KMOD_SHIFT) ? -e.y : e.x;
        const i64 steps = v.wheel_across.turn(by);
        if (steps) {
            v.left = m.step_col(v, v.left, steps);
            v.col = std::max(v.col, v.left);
        }
    } else {
        const i64 by = v.wheel.turn(-e.y * lines);
        const u64 n = v.shown(), vis = std::max<u32>(1, v.data_rows());
        const u64 most = n > vis ? n - vis : 0;
        v.top = by < 0 ? (v.top > static_cast<u64>(-by) ? v.top - static_cast<u64>(-by) : 0) : std::min(most, v.top + static_cast<u64>(by));
        v.row = std::clamp(v.row, v.top, v.top + vis - 1);
    }
    ++v.gen;
    m.host.redraw();
}

bool TableTabs::mouse_motion(TableView& v, float px, float py) {
    if (v.compute && v.compute_on && v.roof_image) {
        i64 at = -1;
        const float x = (px - static_cast<float>(v.rx)) / v.roof_density, y = (py - static_cast<float>(v.ry)) / v.roof_density;
        if (x >= 0 && y >= 0 && x * v.roof_density < static_cast<float>(v.roof_iw) && y * v.roof_density < static_cast<float>(v.roof_ih)) at = v.roof_frame.nearest(x, y, kPlotReach);
        if (at == v.roof_pointer) return false;
        v.roof_pointer = at;
        v.compute->message = impl_->roof_reading(v, at);
        ++v.gen;
        impl_->host.redraw();
        return true;
    }
    if (!v.plot) return false;
    i64 at = -1;
    if (v.plot_image && v.plot_error.empty() && v.plot_density > 0) {
        const float x = (px - static_cast<float>(v.cx)) / v.plot_density, y = (py - static_cast<float>(v.cy)) / v.plot_density;
        if (x >= 0 && y >= 0 && x * v.plot_density < static_cast<float>(v.plot_iw) && y * v.plot_density < static_cast<float>(v.plot_ih)) at = v.frame.nearest(x, y, kPlotReach);
    }
    if (at == v.pointer) return false;
    v.pointer = at;
    impl_->host.redraw();
    return true;
}

void TableTabs::mouse_down(TableView& v, const SDL_MouseButtonEvent& b, float px, float py) {
    if (!v.src || b.button != SDL_BUTTON_LEFT) return;
    Impl& m = *impl_;
    if (v.compute && v.compute_on) {
        const TabLooks lk = m.host.looks();
        const int gy = (static_cast<int>(py) - v.y - v.pad_y) / std::max(1, lk.font->cell_h());
        const u32 was = v.compute->kernel;
        if (gy >= 0) compute_click(*v.compute, static_cast<u32>(gy), b.clicks);
        if (v.mem_image && px >= static_cast<float>(v.mx) && py >= static_cast<float>(v.my) && px < static_cast<float>(v.mx + v.mem_iw) && py < static_cast<float>(v.my + v.mem_ih)) {
            const float x = (px - static_cast<float>(v.mx)) / v.mem_density, y = (py - static_cast<float>(v.my)) / v.mem_density;
            for (size_t i = 0; i < v.mem_hits.size(); ++i) {
                const MemBox& h = v.mem_hits[i];
                if (h.w > 0 && x >= h.x && x < h.x + h.w && y >= h.y && y < h.y + h.h) v.compute->mem_item = static_cast<i32>(i);
            }
        }
        if (v.roof_image) {  // (a point on the roofline: its kernel chosen)
            mouse_motion(v, px, py);
            if (v.roof_pointer >= 0) v.compute->kernel = v.roof_frame.marks[static_cast<size_t>(v.roof_pointer)].point + 1;
        }
        if (v.compute->kernel != was) m.compute_values_ask(v);
        ++v.gen;
        m.host.redraw();
        return;
    }
    // On a plot: a point's row is the cursor's (a count's bar: the first row with its value).
    if (v.plot && py >= static_cast<float>(v.cy)) {
        mouse_motion(v, px, py);
        if (v.pointer >= 0 && !v.plot_counts) {
            const ChartFrame::Mark& k = v.frame.marks[static_cast<size_t>(v.pointer)];
            const u64 n = v.shown();
            const u64 r = std::min(v.plot_r0, n ? n - 1 : 0) + k.point;
            if (r < n) {
                v.row = r;
                if (k.series < v.plot_ys.size()) v.col = v.plot_ys[k.series];
                m.show_row(v), m.show_col(v);
            }
        }
        ++v.gen;
        m.host.redraw();
        return;
    }
    const TabLooks lk = m.host.looks();
    const int cw = lk.font->cell_w(), ch = lk.font->cell_h();
    const int gx = (static_cast<int>(px) - v.x - v.pad_x) / cw, gy = (static_cast<int>(py) - v.y - v.pad_y) / ch;
    if (gx < 0 || gy < 0) return;
    for (size_t k = 0; k < v.col_at.size(); ++k) {
        const auto [cx, wd] = v.col_at[k];
        if (static_cast<u32>(gx) < cx || static_cast<u32>(gx) >= cx + wd + kGap) continue;
        const u32 c = v.col_of[k];
        if (gy == 0) {  // the header: sorted by it (then the other way, then not); with Shift, after what it is sorted by
            v.col = c;
            m.sort_by(v, c, (SDL_GetModState() & SDL_KMOD_SHIFT) != 0);
        } else if (static_cast<u32>(gy) <= v.data_rows() && v.top + static_cast<u64>(gy) - 1 < v.shown()) {
            v.col = c;
            v.row = v.top + static_cast<u64>(gy) - 1;
            if (b.clicks == 2) m.enter(v);
        }
        break;
    }
    ++v.gen;
    m.host.redraw();
}

void TableTabs::compute_reload(TableView& v, i64 shown, i64 base) { impl_->compute_reload(v, shown, base); }
void TableTabs::compute_baseline(TableView& v, const std::string& path) { impl_->compute_baseline(v, path); }

bool TableTabs::busy(std::span<TableView* const> all) const {
    for (TableView* const v : all) {
        std::lock_guard lock(v->sh->mu);
        for (const TableThread* t : {&v->reader, &v->worker, &v->plotter, &v->values, &v->roofer, &v->memer, &v->pictured})
            if (t->running()) return true;
        if (!v->sh->done.empty()) return true;
        if (v->src && v->src->fetching()) return true;  // (rows of another machine's table on their way)
    }
    return false;
}

// One line: the file, its rows and columns, how they are ordered, the
// cursor, the columns on show (with their type marks) and the rows on show
// (their numbers in the file, and their cells on show joined by commas).
std::string TableTabs::dump(const TableView& v) const {
    if (!v.src) return v.name + (v.error.empty() ? " reading" : ": " + v.error);
    if (v.compute && v.compute_on) return compute_dump(*v.compute, {});
    std::string out = v.name + " " + std::to_string(v.src->total()) + " rows " + std::to_string(v.cols.size()) + " cols";
    if (v.shown() != v.src->total()) out += " (" + std::to_string(v.shown()) + " shown)";
    if (array_on_show(v.src.get())) out += " " + Impl::member_place(v);
    else if (const std::string k = v.src->kind(); !k.empty()) out += " " + k;
    out += " | cursor " + std::to_string(v.row + 1) + "," + std::to_string(v.col + 1);
    for (size_t i = 0; i < v.sort.size(); ++i) out += (i ? ", " : " | sorted ") + v.cols[v.sort[i].col].name + (v.sort[i].asc ? " up" : " down");
    for (const TableFilter& f : v.filters) out += " | filter " + Impl::filter_said(v, f);
    out += " | cols";
    for (const u32 c : v.col_of) out += " " + v.cols[c].name + type_mark(v.cols[c].type);
    out += " | rows";
    std::vector<std::string> cells;
    for (u32 i = 0; i < v.data_rows() && v.top + i < v.shown() && i < 5; ++i) {
        const u64 sr = v.source_row(v.top + i);
        Impl::cells_on_show(v, sr, cells);
        out += " " + std::to_string(v.src->number(sr) + 1) + ":";
        for (size_t k = 0; k < v.col_of.size(); ++k) out += (k ? "," : "") + one_line(v.col_of[k] < cells.size() ? cells[v.col_of[k]] : std::string());
    }
    if (const std::string lost = v.src->lost(); !lost.empty()) out += " | " + lost;
    else if (!v.message.empty()) out += " | " + v.message;
    return out;
}

std::string TableTabs::dump_more(const TableView* v, std::string_view what) const {
    if (!v) return "no table tab";
    if (v->compute && v->compute_on && what == "roof") {
        if (!v->compute->m->has_roof) return "no roofline";
        if (!v->roof_image || v->roof_have != v->roof_asked) return v->compute->roof_error.empty() ? "roofline: drawing" : "roofline: " + v->compute->roof_error;
        const ChartFrame& f = v->roof_frame;
        std::string out = "roofline x " + chart_number(f.x0) + ".." + chart_number(f.x1) + " y " + chart_number(f.y0) + ".." + chart_number(f.y1) + " |";
        for (const ChartRule& r : v->roof_chart.rules) out += " " + r.name + ",";
        if (out.back() == ',') out.pop_back();
        out += " | levels";
        for (const ChartSeries& se : v->roof_chart.series) out += " " + se.name;
        out += " | marks " + std::to_string(f.marks.size());
        for (size_t i = 0; i < f.marks.size(); ++i)
            if (v->compute->kernel > 0 && f.marks[i].point + 1 == v->compute->kernel) out += " | " + impl_->roof_reading(*v, static_cast<i64>(i));
        if (v->roof_pointer >= 0) out += " | pointer " + impl_->roof_reading(*v, v->roof_pointer);
        if (!f.marks.empty() && v->roof_density > 0) {  // (the first mark, in the window's points: for a test's pointer)
            const ChartFrame::Mark& k = f.marks.front();
            out += " | first mark at " + std::to_string(static_cast<int>(std::lround(static_cast<float>(v->rx) / v->roof_density + k.x))) + "," + std::to_string(static_cast<int>(std::lround(static_cast<float>(v->ry) / v->roof_density + k.y)));
        }
        return out;
    }
    if (v->compute && v->compute_on && (what == "desc" || what == "blocks" || what == "block" || what == "notes" || what == "kernels" || what == "chart" || what == "chart items")) return compute_dump(*v->compute, what);
    if (what == "clip") return "copied: " + one_line(v->clip);
    if (what == "widths") {  // (each column on show, and what the bottom row says at its right)
        std::string out;
        for (size_t k = 0; k < v->col_of.size(); ++k) out += v->cols[v->col_of[k]].name + " " + std::to_string(v->col_at[k].second) + ", ";
        return out + "| " + v->foot;
    }
    if (what == "opened") return "opened: " + (v->opened.empty() ? std::string("nothing") : v->opened);
    if (what == "inks") {  // each cell with an ink of its own: row,column (the source's, from 1) and the ink's role
        std::vector<std::pair<u64, u32>> keys;
        for (const auto& [k, ink] : v->inks) keys.emplace_back(k, ink);
        std::ranges::sort(keys);
        std::string out = "inks";
        for (const auto& [k, ink] : keys) {
            const char* role = ink == kInkAdded ? "added" : ink == kInkDiagnostic ? "error" : ink == kInkMuted ? "muted" : ink == kInkAccent ? "accent" : "other";
            out += " " + std::to_string((k >> 20) + 1) + "," + std::to_string((k & ((1u << 20) - 1)) + 1) + ":" + role;
        }
        return out;
    }
    if (what == "db") return !v->db ? std::string("no database") : v->db->remote() ? std::string("database: asked there") : std::string("database: here");
    if (what == "plot") {
        if (!v->plot) return "no plot";
        if (!v->plot_error.empty()) return "plot: " + v->plot_error;
        if (!v->plot_image || v->plot_have != v->plot_asked) return "plot: drawing";
        static const char* const kKinds[] = {"line", "steps", "area", "markers", "bars"};
        const Chart& c = v->chart;
        const ChartFrame& f = v->frame;
        std::string out = "plot " + std::string(c.series.empty() ? "nothing" : kKinds[c.series[0].kind]);
        out += " | x " + c.x.title + " " + chart_number(f.x0) + ".." + chart_number(f.x1);
        if (!c.x.names.empty()) {
            out += " names";
            for (size_t i = 0; i < c.x.names.size() && i < 6; ++i) out += " " + c.x.names[i];
        }
        out += " | y";
        for (const ChartSeries& se : c.series) out += " " + (se.name.empty() ? c.y.title : se.name);
        out += " " + chart_number(f.y0) + ".." + chart_number(f.y1);
        size_t points = 0;
        for (const ChartSeries& se : c.series) points += se.y.size();
        if (std::ranges::all_of(c.series, [](const ChartSeries& se) { return se.y.shared(); })) out += " | in place";
        out += " | points " + std::to_string(points) + " marks " + std::to_string(f.marks.size());
        float x = 0, y = 0;
        if (impl_->cursor_point(*v, &x, &y)) {
            const i64 k = f.nearest(x, y, 0.5f);
            out += " | cursor " + (k >= 0 ? impl_->reading(*v, k) : std::string("on the plot"));
        }
        if (v->pointer >= 0) out += " | pointer " + impl_->reading(*v, v->pointer);
        if (!f.marks.empty() && v->plot_density > 0) {  // (the last mark, in the window's points: for a test's pointer)
            const ChartFrame::Mark& k = f.marks.back();
            out += " | last mark at " + std::to_string(static_cast<int>(std::lround(static_cast<float>(v->cx) / v->plot_density + k.x))) + "," +
                   std::to_string(static_cast<int>(std::lround(static_cast<float>(v->cy) / v->plot_density + k.y)));
        }
        return out;
    }
    if (what == "info") {
        if (!v->stats) return "no figures";
        const TableStats& s = *v->stats;
        std::string out = v->cols[s.col].name + ": rows " + std::to_string(s.count) + " empty " + std::to_string(s.nulls) + " distinct " + std::to_string(s.distinct) + (s.distinct_more ? "+" : "");
        if (s.numeric && !s.bins.empty()) {
            out += " least " + figure(s.min) + " most " + figure(s.max) + " mean " + figure(s.mean) + " spread " + figure(s.sd) + " bins";
            for (const u64 b : s.bins) out += " " + std::to_string(b);
        } else if (!s.numeric) {
            out += " shortest " + s.shortest + " longest " + s.longest;
        }
        return out;
    }
    return "no such dump: " + std::string(what);
}

}  // namespace blit
