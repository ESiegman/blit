#pragma once
// The Compute tab: a GPU's kernels and their metrics. A rocprof-compute
// analysis database (`rocprof-compute analyze --output-format db`, its
// tables prefixed compute_) shown as rocprof-compute's report is, in blit;
// or an Nsight Compute report (ncureport.hpp makes its model). A heading (the workload, the GPU and
// its arch, its partition modes, ROCm's and the tool's versions), the kernel
// list with each one's share of the GPU time, and every block of metrics drawn
// from metric_definition as it is grouped there (table_name, then
// sub_table_name), so a metric AMD adds appears unchanged; a value column
// named "Percent of Peak" drawn with a bar. The chosen kernel's values (the
// first row: all kernels, the workload's own) are read on a thread of the
// table tab's (tabletabs.cpp), which owns the database and lays this out
// in its place; a report's are in its model, read with it.
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <cmath>

#include "common.hpp"
#include "memchart.hpp"

struct SDL_KeyboardEvent;

namespace blit {

struct Chart;
class Font;
class SqlDb;
class SqlTable;
struct TextBox;

struct ComputeKernel {
    i64 uuid = -1;          // (-1: all kernels, the workload's values)
    std::string name;       // its short name, else its name
    std::string full;       // as the database names it
    u64 dispatches = 0;
    double total = 0, mean = 0, least = 0, most = 0;  // ns
    // Its roofline point: GFLOP/s, and FLOPs per byte at each of kRoofLevels (NaN: none).
    double perf = NAN;
    double ai[5] = {NAN, NAN, NAN, NAN, NAN};
    i32 base = -1;          // the same kernel in the baseline (its base->kernels), matched by name; -1: none
};

// The memory levels a kernel's roofline points are at (kernel_roofline_data's
// columns, as rocprof-compute names them on the plot).
inline constexpr u32 kComputeRoofRows = 22;  // (the roofline's picture: rows of the tab)
inline constexpr const char* kRoofLevels[5] = {"HBM", "L2", "L1", "LDS", "L0"};

// The roofline's ceilings, measured by its benchmark (workload's
// roofline_bench_extdata): bandwidths in GB/s, peaks in GFLOP/s (GOP/s).
struct ComputeRoof {
    struct Bw {
        std::string level;  // "HBM", "MALL", "L2", "L1", "LDS"
        double gbs = 0;
    };
    std::vector<Bw> bws;            // (slowest first)
    std::vector<std::string> types; // the data types with a peak: "FP32", "FP16", "I8", ...
    std::unordered_map<std::string, double> peaks;  // as named there: "FP32Flops", "MFMAF16Flops", "MFMAI8Ops"
    std::string matrix = "MFMA";    // (or "WMMA")
    double peak(const std::string& type, bool matrix_ops) const;  // NaN: none
    // Or plots as the file itself describes them (Nsight Compute's), one on
    // show at a time in the data types' place.
    struct Ceiling {
        std::string name;
        double peak = 0, gbs = 0;  // GFLOP/s, and the memory's GB/s that leads up to it
    };
    struct Point {
        u32 kernel = 0;  // (in ComputeModel::kernels)
        std::string name;
        double x = 0, y = 0;  // FLOP/byte, GFLOP/s
    };
    struct Plot {
        std::string name;
        std::vector<Ceiling> ceilings;
        std::vector<Point> points;
    };
    std::vector<Plot> plots;
};

struct ComputeMetric {
    i64 uuid = 0;
    std::string id, name, desc, unit;  // id: "2.1.3"
    double scale = 1;                  // (its values are in thousands, millions of what was counted: its unit's)
};

// A block's table (a sub_table_name of a table_name): its metrics in the
// report's order.
struct ComputeTable {
    std::string block_no, block, sub;  // ("2", "System Speed-of-Light", "Speed-of-Light")
    std::vector<u32> metrics;          // (in ComputeModel::metrics)
};

// What a tool's rules say of a kernel, under the block it is about.
struct ComputeNote {
    enum Kind : u8 { kPlain, kGood, kWarning, kWrong, kAdvice } kind = kPlain;
    std::string block_no, title;
    std::vector<std::string> text;  // (its paragraphs; one that begins with spaces is laid out already)
    std::string file;               // the place in the source it is about, where Enter goes ("" none)
    u32 line = 0;
};

// Each metric's values, as named, in the order the database has them.
struct ComputeValues {
    std::unordered_map<i64, std::vector<std::pair<std::string, double>>> of;
    std::unordered_map<i64, std::string> said;  // (a metric whose value is text)
    std::vector<ComputeNote> notes;
};

struct ComputeModel {
    std::string workload, gpu, arch, partition, rocm, tool, schema;
    std::string tool_name = "rocprof-compute", runtime = "ROCm";  // (whose versions tool and rocm are)
    bool schema_unknown = false;  // (a major version this reader was not written for)
    i64 workload_id = 0;
    u32 workloads = 1;
    std::vector<ComputeKernel> kernels;  // [0]: all kernels
    double total = 0;                    // ns, every kernel's
    u64 dispatches = 0;
    std::vector<ComputeMetric> metrics;
    std::vector<ComputeTable> tables;
    std::shared_ptr<const ComputeValues> all;  // the workload's values
    std::vector<std::shared_ptr<const ComputeValues>> each;  // every kernel's, by its place in `kernels` (a report's; empty: asked of the database)
    ComputeRoof roof;
    bool has_roof = false;  // (ceilings or points: block roof_no drawn)
    std::string roof_no = "4";
    std::shared_ptr<const MemLayout> mem;  // block 3's layout (null: block 3 as a table)
    std::string mem_note;                  // (why a layout there was not read)
    std::unordered_map<std::string, u32> by_id;  // a metric_id's metric
    // Several workloads (`analyze -p A -p B`): this is the last, compared
    // with the baseline, the first, as rocprof-compute compares them.
    std::shared_ptr<const ComputeModel> base;
    std::vector<std::string> workload_names;  // each, in the database's order
    u32 shown_row = 0, base_row = 0;          // (in workload_names)
    u32 base_only = 0;                        // kernels only in the baseline
};

// A report's model against another's, the baseline: kernels matched by name.
std::shared_ptr<const ComputeModel> compute_against(const ComputeModel& m, std::shared_ptr<const ComputeModel> base);

// A report's metrics as a table: a row for each kernel's value of each.
std::shared_ptr<SqlTable> compute_table(const ComputeModel& m);

// The roofline for one data type, one level of points (-1: all), as the chart renderer draws it.
void compute_roof_chart(const ComputeModel& m, u32 type, i32 level, Chart* out);

// How many data types (or plots) the roofline has, and the name of one.
u32 compute_roof_types(const ComputeModel& m);
std::string compute_roof_type(const ComputeModel& m, u32 type);

// Whether a database's list of tables (SqlDb::objects) is an analysis
// database's.
bool compute_is(const SqlTable& objects);
// Its heading, kernels, metrics and the workload's values. Null with *why
// when it fails, or stopped (*why empty). With several workloads, `shown`
// (by its row: -1 the last) compared with `base` (0 the first; -1 none).
std::unique_ptr<ComputeModel> compute_load(SqlDb& db, std::stop_token stop, std::string* why, i64 shown = -1, i64 base = 0);
// A kernel's values (uuid -1: the workload's).
std::shared_ptr<const ComputeValues> compute_values(SqlDb& db, const ComputeModel& m, i64 kernel, std::stop_token stop, std::string* why);
// The baseline's kernel to read with kernel k (in m.kernels) compared: its
// uuid (-1: the workload's), or -2 for none (no baseline, or no such kernel there).
i64 compute_base_kernel(const ComputeModel& m, u32 k);

// What the tab shows, and where it is in it.
struct ComputeView {
    std::shared_ptr<const ComputeModel> m;
    std::shared_ptr<const ComputeValues> vals;  // the chosen kernel's (while its own are read: the last)
    std::shared_ptr<const ComputeValues> base_vals;  // (compared) the baseline's of the same kernel
    bool small_hidden = false;                  // (compared) metrics changed less than small_pct left out
    double small_pct = 2.0;                     // (a change smaller is muted)
    u32 kernel = 0, vals_kernel = 0;            // the chosen (in m->kernels), and whose vals are
    u32 ktop = 0;                               // the kernel list's first row on show
    bool blocks = false;                        // the keyboard's: the blocks (else the kernel list)
    bool desc = false;                          // the cursor's metric's description shown
    bool g = false;
    // The blocks as lines: a block's title, a table's title, its columns' names, a metric, a gap.
    struct Line {
        enum Kind : u8 { kBlock, kSub, kHead, kRow, kGap, kRoofTitle, kRoof, kMemTitle, kMem, kNoteTitle, kNote } kind = kGap;
        u32 table = 0, metric = 0;  // (a note's: which of the kernel's, and which of its lines)
    };
    std::vector<Line> lines;
    std::vector<std::vector<std::string>> note_lines;  // each note's text, wrapped to note_cols
    u32 note_cols = 0;
    u32 btop = 0, cur = 0;  // the first line on show, and the cursor's (a metric's, or the roofline's title)
    // The roofline (block 4): its data type, the level of points shown (-1: all).
    u32 roof_type = 0;
    i32 roof_level = -1;
    bool on_roof() const { return cur < lines.size() && lines[cur].kind == Line::kRoofTitle; }
    // The memory chart (block 3): the item chosen on it, the rows its picture takes.
    i32 mem_item = 0;
    u32 mem_rows = 16;
    bool mem_drawn = false;
    std::string mem_error;
    bool on_mem() const { return cur < lines.size() && lines[cur].kind == Line::kMemTitle; }
    i64 mem_line() const;  // its picture's first line (-1: none)
    bool roof_drawn = false;  // (its picture on show: set by the table tab)
    std::string roof_error;
    i64 roof_line() const;    // its picture's first line (-1: none)
    // As last laid out (rows of the box).
    u32 list_r0 = 0, list_n = 0, blocks_r0 = 0, blocks_n = 0, cols = 0;
    std::string message;
};

void compute_start(ComputeView& v, std::shared_ptr<const ComputeModel> m);
// A kernel's values read (and the baseline's of it, compared).
void compute_set_values(ComputeView& v, u32 kernel, std::shared_ptr<const ComputeValues> vals, std::shared_ptr<const ComputeValues> base);
// The memory chart's picture `rows` tall (the lines made again, the cursor where it was).
void compute_mem_rows(ComputeView& v, u32 rows);
// The memory chart's metrics as it shows them, for the chosen kernel.
std::unordered_map<std::string, MemValue> compute_mem_values(const ComputeView& v);
// The tab's cells, in a box of cols by rows.
void compute_layout(ComputeView& v, TextBox& box, Font& font, u32 cols, u32 rows, u32 ink_number);
// The description box's lines (empty: none), laid out by the table tab over the rest.
std::vector<std::string> compute_desc(const ComputeView& v, u32 width);

struct ComputeAct {
    enum Kind : u8 { kNotMine, kTook, kChoose, kTables, kCopy, kCompare, kSource } kind = kNotMine;  // (kCompare: "Compare with a workload…")
    std::string text;  // kCopy's; kSource's file
    u32 line = 0;      // (and its line)
};
ComputeAct compute_key(ComputeView& v, const SDL_KeyboardEvent& k);
ComputeAct compute_click(ComputeView& v, u32 row, u32 clicks);
void compute_wheel(ComputeView& v, u32 row, i64 lines);
// (The tests: the tab as they see it; "block", the cursor's table whole;
// "desc", the description shown; "blocks", each block with its metrics' count.)
std::string compute_dump(const ComputeView& v, std::string_view what);

}  // namespace blit
