#pragma once
// Tables, knowing nothing of the window: a source of rows (a CSV or TSV
// file, and later a query's answer), and what is done with them on a
// worker: sorting, filtering, searching, each column's figures. The table
// tab (tabletabs.hpp) draws one and asks these.
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

enum class ColType : u8 {
    kText,
    kInt,    // every cell a whole number (or empty)
    kFloat,  // every cell a number (or empty)
};

struct TableColumn {
    std::string name;
    ColType type = ColType::kText;
    u32 width = 0;  // in cells, from its name and its first rows (capped)
};

struct TableFilter;
struct TableStats;
struct CellNumber;

// What a cell is drawn as, where its source says more of it than its text.
enum class CellTone : u8 { kPlain, kBad, kWarning, kQuiet };

// What rows are sorted by: the first column, then the next among the rows
// the ones before it leave equal. None: the source's own order.
struct TableSortKey {
    u32 col = 0;
    bool asc = true;
    bool operator==(const TableSortKey&) const = default;
};
using TableSort = std::vector<TableSortKey>;

// Where a table's rows come from.
class TableSource {
public:
    virtual ~TableSource() = default;
    virtual const std::vector<TableColumn>& columns() const = 0;
    virtual u64 rows() const = 0;  // (its header not counted)
    // Row r's cells as text (unquoted), one for each column (missing ones empty).
    virtual void row(u64 r, std::vector<std::string>& out) const = 0;
    virtual std::string cell(u64 r, u32 c) const;
    virtual std::string kind() const { return {}; }  // (the tests': a CSV's separator)
    // A source whose rows are elsewhere (another machine's, its agent's:
    // remotetable.hpp) orders, filters, finds and counts them there. Its
    // rows are then those shown, in their order (rows() how many), and
    // number(r) the file's row r of them is; total() the file's rows.
    // Drawing asks for rows with row() and cell(), which never wait: one
    // not here yet is empty until it comes. What needs it (a copy, a plot)
    // asks with row_waited, on a thread of its own, and until it is stopped.
    virtual bool orders_itself() const { return false; }
    virtual bool here(u64 /*r*/) const { return true; }
    virtual bool row_waited(u64 r, std::vector<std::string>& out, const std::stop_token& /*stop*/) const { return row(r, out), true; }
    virtual bool reorder(const std::vector<TableFilter>&, const TableSort&, i64 /*keep*/, i64* /*kept*/, std::string* why, const std::stop_token& /*stop*/) {
        return *why = "not here", false;
    }
    virtual u64 number(u64 r) const { return r; }
    virtual u64 total() const { return rows(); }
    virtual i64 find_there(u64 /*from*/, std::string_view /*needle*/, i64 /*col*/, bool /*forward*/, const std::stop_token& /*stop*/) const { return -1; }
    virtual TableStats stats_there(u32 col, const std::stop_token& stop) const;
    // Its rows as they are shown there, grouped as table_group's, as CSV
    // (table_groups_csv). False, and why, if they cannot be.
    virtual bool group_there(const std::vector<u32>& /*by*/, const std::vector<u32>& /*sum*/, std::string* /*csv*/, std::string* why, const std::stop_token& /*stop*/) const {
        return *why = "not here", false;
    }
    virtual bool sorts_by_several() const { return true; }  // (an agent from before it cannot)
    virtual bool fetching() const { return false; }  // rows asked for that have not come yet (the tests wait for them)
    virtual std::string lost() const { return {}; }   // why its rows cannot be read any more ("": they can)
    // A row that opens into a table of its own (a MAT-file's variable, a
    // struct's field: matfile.hpp), and what to call where it went ("s"),
    // for Enter; null for one that does not. Backspace comes back.
    virtual std::shared_ptr<TableSource> open_row(u64 /*r*/, std::string* /*where*/) const { return nullptr; }

    // For a feature's rows that go on coming (rowtable.hpp): a row's ID, which
    // the feature gets back; how many rows there were before its first.
    virtual u64 id(u64 r) const { return r; }
    virtual u64 gone() const { return 0; }
    // A cell as it is drawn, where that is not its text as it is saved,
    // copied and plotted ("+250 ms" for 0.25).
    virtual std::string shown(u64 r, u32 c) const { return cell(r, c); }
    virtual CellTone tone(u64 /*r*/, u32 /*c*/) const { return CellTone::kPlain; }
    virtual bool keeps_width(u32 /*c*/) const { return false; }  // (a column not cut where there is too little room for all)
    virtual bool keeps_indent(u32 /*c*/) const { return false; }  // (a text column shown with the spaces its cells start with)
    // What a column is sorted by: its cells' text, their numbers, or (text
    // on show) a time in nanoseconds, or another number: number_of's.
    enum class By : u8 { kText, kNumber, kTime };
    virtual By by(u32 c) const { return columns()[c].type == ColType::kText ? By::kText : By::kNumber; }
    virtual bool number_of(u64 r, u32 c, CellNumber* out) const;  // (false: it is none)
    // The filter of whole rows, as its language has the names: f asks for
    // this one where whole_rows() says so.
    virtual bool whole_rows() const { return false; }
    virtual std::string filter_hint() const;
    virtual bool filter_read(std::string_view typed, TableFilter* out, std::string* why) const;
    // The rows from `from` up to `to` that pass every filter, put after those in `out`.
    virtual void passing(const std::vector<TableFilter>& filters, u64 from, u64 to, std::vector<u32>* out, const std::stop_token& stop) const;
    // Cells that go by the row before among those that pass the filters (a
    // log's time since): the source for these rows, in its own order.
    virtual bool by_neighbours() const { return false; }
    virtual std::shared_ptr<TableSource> among(std::shared_ptr<const std::vector<u32>> /*rows*/) const { return nullptr; }
};

// Comma or tab separated values (RFC 4180: quoted fields may hold the
// separator, line breaks and "" for a quote), the first row the columns'
// names. Indexed once: where each row starts, a quoted line break not
// ending one. A file in UTF-16 or Latin-1 (encoding.hpp) is read as UTF-8.
class CsvSource final : public TableSource {
public:
    ~CsvSource() override;
    // A file here (mapped), or bytes fetched from another machine. The
    // separator from the name (.tsv: a tab) or else the first line (the one
    // of , \t ; | found most outside quotes). Null with *why when it cannot
    // be read; stopped, null with *why empty. progress(done, total) now and
    // then, on the calling thread.
    static std::unique_ptr<CsvSource> open_file(const std::string& path, std::stop_token stop, const std::function<void(u64, u64)>& progress, std::string* why);
    // (`sep`: the separator, where what wrote the bytes says it; 0: found as above.)
    static std::unique_ptr<CsvSource> from_bytes(std::string bytes, std::string_view name, std::stop_token stop, const std::function<void(u64, u64)>& progress, std::string* why, char sep = 0);

    const std::vector<TableColumn>& columns() const override { return cols_; }
    u64 rows() const override { return starts_.empty() ? 0 : starts_.size() - 1; }
    void row(u64 r, std::vector<std::string>& out) const override;
    std::string cell(u64 r, u32 c) const override;
    char separator() const { return sep_; }
    std::string kind() const override { return sep_ == '\t' ? "tab" : std::string("'") + sep_ + "'"; }

private:
    CsvSource() = default;
    bool index(std::string_view name, std::stop_token stop, const std::function<void(u64, u64)>& progress, std::string* why, char sep = 0);
    void unmap();
    void to_utf8();
    std::string_view line(u64 r) const;  // (data row r, its line break and a CR before it left off)

    std::string owned_;
    const char* map_ = nullptr;  // (a mapped file's, else owned_'s)
    size_t size_ = 0;
    bool mapped_ = false;
    char sep_ = ',';
    std::vector<TableColumn> cols_;
    std::vector<u64> starts_;  // where each data row starts, and the end
};

// A cell's number, whole ones to the last digit: a double holds them only up
// to 2^53, so what it had to round off is kept beside it (64-bit IDs, hashes
// and addresses are then told apart, and put in order).
struct CellNumber {
    double v = 0;
    i64 rest = 0;  // (what is added to v for the number itself)
    static bool read(std::string_view s, CellNumber* out);  // false: not a number, or NaN
    int compare(const CellNumber& o) const { return v != o.v ? (v < o.v ? -1 : 1) : rest != o.rest ? (rest < o.rest ? -1 : 1) : 0; }
};

// Whether a cell is empty: nothing in it, null, or NaN however it is written.
bool cell_null(std::string_view s);

class FieldFilter;

// A filter (fieldfilter.hpp's language). On one column, from what was typed
// after `f`: "> 3", "<= 1e-3", "~ regex", "== x" (or "== \"x y\""), "!= x",
// "null", "!null", bare text being "== text"; all that is typed is then the
// value. Or on whole rows (kRows), the columns by their names: "n > 3 and
// not city = Rome", a word alone being looked for in every column.
struct TableFilter {
    static constexpr u32 kRows = ~0u;
    u32 col = 0;       // (kRows: of whole rows)
    std::string text;  // (as typed: shown on the bottom row)
    std::shared_ptr<const FieldFilter> tree;  // (its tests' field: a column)
    bool kept = false;  // (its feature's own, a log's levels: not one to clear, or to write again)
    static bool parse(u32 col, std::string_view typed, TableFilter* out, std::string* why);
    // One of whole rows. False, and why: no filter, or no such column.
    static bool parse_rows(const std::vector<TableColumn>& columns, std::string_view typed, TableFilter* out, std::string* why);
    bool pass(std::string_view cell) const;                   // (one column's)
    bool pass_row(const std::vector<std::string>& cells) const;  // (either kind)
};

// What a column holds, for `i`: counts, and of a number column its range,
// mean, spread and a histogram of 16 bins.
struct TableStats {
    u32 col = 0;
    u64 count = 0, nulls = 0, distinct = 0;
    bool distinct_more = false;  // (counted up to a limit: more than distinct)
    bool numeric = false;
    u64 infinite = 0;  // (a number column's cells that are inf or -inf: in no figure below)
    double min = 0, max = 0, mean = 0, sd = 0;
    std::string shortest, longest;  // (a text column's)
    std::vector<u64> bins;
};

// The source's rows that pass every filter, in order.
std::vector<u32> table_filter(const TableSource& src, const std::vector<TableFilter>& filters, std::stop_token stop);
// `rows` sorted by `keys` (numbers as numbers, empty cells last), stably.
void table_sort(const TableSource& src, std::vector<u32>& rows, const TableSort& keys, std::stop_token stop);
// `rows` as they are in that order, with the source's rows from `from` on
// put in: those that pass, each where it belongs. What is there is not
// sorted again.
void table_extend(const TableSource& src, std::vector<u32>& rows, u64 from, const std::vector<TableFilter>& filters, const TableSort& keys, std::stop_token stop);
// The next row (in `rows`' order, or the source's when it is empty) after
// `from` (before it, going back) with a cell holding `needle` (any column,
// or column col), wrapping round; -1 for none. Smart case: a capital in it
// makes it exact.
i64 table_find(const TableSource& src, const std::vector<u32>& rows, u64 count, u64 from, std::string_view needle, i64 col, bool forward, std::stop_token stop);
// Column col's figures over `rows` (every row, with `all`).
TableStats table_stats(const TableSource& src, const std::vector<u32>& rows, bool all, u32 col, std::stop_token stop);

// Rows counted by what they hold: a group for each set of values found in
// some columns, with how many rows have it and the sum of each of some
// others over them (whole numbers to the last digit while they fit 64 bits).
struct TableGroups {
    std::vector<std::string> by, sums;  // the columns' names
    struct Group {
        std::vector<std::string> values;  // (as the cells have them, spaces round them left off; an empty cell's "")
        u64 rows = 0;
        std::vector<std::string> sums;  // ("": no number among them)
    };
    std::vector<Group> groups;
};
constexpr size_t kTableGroupsMost = 250'000;
std::string table_groups_too_many();  // (why not: more values than that)
// `rows` (every row, with `all`) grouped by the columns `by`, the columns `sum`
// added up. False: stopped, or *why.
bool table_group(const TableSource& src, const std::vector<u32>& rows, bool all, const std::vector<u32>& by, const std::vector<u32>& sum, TableGroups* out, std::string* why, std::stop_token stop);
// Them as a CSV: the values, "rows", and "sum of X" for each summed; most
// rows first, then in the values' order (numbers as numbers, empty last).
std::string table_groups_csv(TableGroups g);

// As kTable sends a column's figures (protocol.hpp), and back.
std::string table_stats_encode(const TableStats& s);
bool table_stats_decode(std::string_view bytes, TableStats* out);

bool is_table_path(std::string_view path);  // .csv, .tsv
bool cell_number(std::string_view s, double* out);  // the whole of it a number (spaces round it allowed)

}  // namespace blit
