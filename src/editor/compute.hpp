#pragma once
// The Compute tab: a rocprof-compute analysis database (`rocprof-compute
// analyze --output-format db`, its tables prefixed compute_) shown as
// rocprof-compute's report is, in blit. A heading (the workload, the GPU and
// its arch, its partition modes, ROCm's and the tool's versions), the kernel
// list with each one's share of the GPU time, and every block of metrics drawn
// from metric_definition as it is grouped there (table_name, then
// sub_table_name), so a metric AMD adds appears unchanged; a value column
// named "Percent of Peak" drawn with a bar. The chosen kernel's values (the
// first row: all kernels, the workload's own) are read on a thread of the
// table tab's (tabletabs.cpp), which owns the database and lays this out
// in its place.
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
};

struct ComputeMetric {
    i64 uuid = 0;
    std::string id, name, desc, unit;  // id: "2.1.3"
};

// A block's table (a sub_table_name of a table_name): its metrics in the
// report's order.
struct ComputeTable {
    std::string block_no, block, sub;  // ("2", "System Speed-of-Light", "Speed-of-Light")
    std::vector<u32> metrics;          // (in ComputeModel::metrics)
};

// Each metric's values, as named, in the order the database has them.
struct ComputeValues {
    std::unordered_map<i64, std::vector<std::pair<std::string, double>>> of;
};

struct ComputeModel {
    std::string workload, gpu, arch, partition, rocm, tool, schema;
    bool schema_unknown = false;  // (a major version this reader was not written for)
    i64 workload_id = 0;
    u32 workloads = 1;
    std::vector<ComputeKernel> kernels;  // [0]: all kernels
    double total = 0;                    // ns, every kernel's
    u64 dispatches = 0;
    std::vector<ComputeMetric> metrics;
    std::vector<ComputeTable> tables;
    std::shared_ptr<const ComputeValues> all;  // the workload's values
    ComputeRoof roof;
    bool has_roof = false;  // (ceilings or points: block 4 drawn)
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

// The roofline for one data type, one level of points (-1: all), as the chart renderer draws it.
void compute_roof_chart(const ComputeModel& m, u32 type, i32 level, Chart* out);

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
        enum Kind : u8 { kBlock, kSub, kHead, kRow, kGap, kRoofTitle, kRoof, kMemTitle, kMem } kind = kGap;
        u32 table = 0, metric = 0;
    };
    std::vector<Line> lines;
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
    enum Kind : u8 { kNotMine, kTook, kChoose, kTables, kCopy, kCompare } kind = kNotMine;  // (kCompare: "Compare with a workload…")
    std::string text;  // kCopy's
};
ComputeAct compute_key(ComputeView& v, const SDL_KeyboardEvent& k);
ComputeAct compute_click(ComputeView& v, u32 row, u32 clicks);
void compute_wheel(ComputeView& v, u32 row, i64 lines);
// (The tests: the tab as they see it; "block", the cursor's table whole;
// "desc", the description shown; "blocks", each block with its metrics' count.)
std::string compute_dump(const ComputeView& v, std::string_view what);

}  // namespace blit
