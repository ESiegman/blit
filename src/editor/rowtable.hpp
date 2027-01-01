#pragma once
// Rows a feature hands to the table tab: a title, typed columns, the rows,
// what they are sorted by as they open, and what Enter on one opens. Held in
// memory, no file written. What everyone who hands some over goes by:
//   - a column is numbers or text as whoever hands it over says. A cell of a
//     number column that is no number ("-", "<0.01") is shown as written,
//     sorted last, and passes no comparison with a number;
//   - an empty cell is a missing value: sorted last either way, `null` finds
//     it. It is never written as 0;
//   - a row has an ID its feature gives it and gets back with Enter. It stays
//     the row's through sorting, filtering and rows added, which its place in
//     the table does not. Rows are added at the end, never taken away;
//   - they are filtered as every table is (fieldfilter.hpp's language): what
//     is no filter is said under the line, and the rows stay as they were.
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "table.hpp"

namespace blit {

struct TableRow {
    u64 id = 0;
    std::vector<std::string> cells;
};

struct TableRows {
    std::string title;
    std::vector<TableColumn> columns;  // (their widths are the tab's to find)
    std::vector<TableRow> rows;
    TableSort sort;  // as it opens (none: in the order given)
    // Enter on a row: its ID, the cursor's column, its cells.
    std::function<void(u64 id, u32 col, const std::vector<std::string>& cells)> enter;
};

// Rows a feature goes on giving, from a source of its own (a log's,
// logrows.hpp), while their tab is open: each time the source as it is now.
// What the tab is sorted and filtered by, its columns as they were left and
// its cursor's row stay.
struct TableFeed {
    std::string title, path;  // (path: the file they are of: what is saved is offered beside it)
    // The same rows with others after them, and perhaps fewer at the front
    // (TableSource::gone) and more columns at the end; `again`: its cells
    // are others than before.
    std::shared_ptr<TableSource> rows;
    bool again = false;
    std::vector<TableFilter> filters;  // the feature's own (TableFilter::kept)
    std::vector<bool> hidden;          // the columns not on show, until one is hidden or shown in the tab (`hide`: whatever was)
    bool hide = false;
    std::string note;  // said on the bottom row, after the filters
    // While the cursor is on the last row and no column is sorted by, it
    // goes on to the last of those that come; to_end: to it now.
    bool follow = false, to_end = false;
    u64 at = 0;  // the row the cursor is on as it opens
    std::function<void(u64 id, u32 col, const std::vector<std::string>& cells)> enter;  // (as TableRows's, when it opens)
};

// Where such a tab is.
struct TableCursor {
    bool open = false;       // (it is a table's tab)
    i64 id = -1;             // the cursor's row's ID (-1: none)
    bool key_waits = false;  // what is typed next goes with what was (g)
    bool busy = false;       // something is being worked out
};

// The rows as the table tab reads them. One never changes, so a worker can
// sort it as rows come: with() gives another, which shares the rows it has.
class RowTable final : public TableSource {
public:
    RowTable(std::vector<TableColumn> columns, std::vector<TableRow> rows);
    std::shared_ptr<RowTable> with(std::vector<TableRow> more) const;
    const std::vector<TableColumn>& columns() const override { return cols_; }
    u64 rows() const override { return count_; }
    void row(u64 r, std::vector<std::string>& out) const override;
    std::string cell(u64 r, u32 c) const override;
    u64 id(u64 r) const override { return at(r).id; }

private:
    struct Part {
        u64 first = 0;
        std::shared_ptr<const std::vector<TableRow>> rows;
    };
    const TableRow& at(u64 r) const;
    std::vector<TableColumn> cols_;
    std::vector<Part> parts_;
    u64 count_ = 0;
};

}  // namespace blit
