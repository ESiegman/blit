#pragma once
// A DataFrame in a notebook's kernel, as a table (the DataFrame grid):
// "Show the value at the cursor" on a frame (pandas', or what pandas makes
// one of: a Series, polars' and pyarrow's tables, a NumPy array) keeps it
// in the kernel's helper (kernel.cpp's Grid), and the table view asks it
// for its rows, a block at a time, as they come on show, and has it
// filter, sort, find and count there: a frame of any size, with only
// what is drawn crossing (here, or from another machine's kernel).
//
// Its rows are kept and fetched as blocktable.hpp says. What waits for the
// kernel (on the table's worker) is held up by a cell running there until
// that is done, or until it is stopped; the kernel ending, it fails, said.
// Letting go of the table waits for nothing.
#include <functional>
#include <atomic>
#include <string>
#include <vector>

#include "blocktable.hpp"
#include "kernel.hpp"

namespace blit {

class KernelTable final : public BlockTable {
public:
    // The frame the kernel keeps as `grid`, with its columns (name, and
    // "int", "float" or "text") and rows, as its answer said.
    KernelTable(Kernel::Ask ask, u64 grid, std::vector<TableColumn> cols, u64 rows, std::function<void()> told, const std::stop_token& stop);
    ~KernelTable() override;  // let go of there

    std::string kind() const override { return "kernel"; }
    i64 find_there(u64 from, std::string_view needle, i64 col, bool forward, const std::stop_token& stop) const override;
    TableStats stats_there(u32 col, const std::stop_token& stop) const override;
    bool group_there(const std::vector<u32>& by, const std::vector<u32>& sum, std::string* csv, std::string* why, const std::stop_token& stop) const override;

private:
    static constexpr int kWaitMs = 120'000;  // (a cell may be running: what is asked waits for it)
    bool ask_rows(u64 start, u64 count, Block* out, const std::function<bool()>& some, const std::stop_token& stop) const override;
    bool ask_order(const std::vector<TableFilter>& filters, const TableSort& sort, i64 keep, i64* kept, u64* rows, std::string* why, const std::stop_token& stop) override;

    Kernel::Ask ask_;
    // The orders asked for are numbered: the last asked for, and the one shown
    // (0: the frame's own). The kernel still makes one given up on, once it
    // can; its rows are not this table's.
    u64 asked_ = 0;
    std::atomic<u64> order_ = 0;
    std::string of() const;  // ("of" and "order", of what is asked)
    u64 grid_ = 0;
};

}  // namespace blit
