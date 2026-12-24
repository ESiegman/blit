#pragma once
// A DataFrame in a notebook's kernel, as a table (the DataFrame grid):
// "Show the value at the cursor" on a frame (pandas', or what pandas makes
// one of: a Series, polars' and pyarrow's tables, a NumPy array) keeps it
// in the kernel's helper (kernel.cpp's Grid), and the table view asks it
// for its rows, a block at a time, as they come on show, and has it
// filter, sort, find and count there: a frame of any size, with only
// what is drawn crossing (here, or from another machine's kernel).
//
// As RemoteTable does (remotetable.hpp): drawing asks for a row and is
// never held up (a row not here yet is empty until its block comes, and
// `told` is called for the tab to be drawn again); row_waited, reorder,
// find_there and stats_there wait for the kernel (on the table's worker).
// A cell running in the kernel holds them up until it is done, or until
// they are stopped; the kernel ending, they fail, said. Letting go of the
// table waits for nothing.
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "kernel.hpp"
#include "table.hpp"

namespace blit {

class KernelTable final : public TableSource {
public:
    // The frame the kernel keeps as `grid`, with its columns (name, and
    // "int", "float" or "text") and rows, as its answer said.
    KernelTable(Kernel::Ask ask, u64 grid, std::vector<TableColumn> cols, u64 rows, std::function<void()> told, const std::stop_token& stop);
    ~KernelTable() override;  // let go of there

    const std::vector<TableColumn>& columns() const override { return cols_; }
    u64 rows() const override;
    void row(u64 r, std::vector<std::string>& out) const override;
    std::string cell(u64 r, u32 c) const override;
    std::string kind() const override { return "kernel"; }

    bool orders_itself() const override { return true; }
    bool here(u64 r) const override;
    bool row_waited(u64 r, std::vector<std::string>& out, const std::stop_token& stop) const override;
    bool reorder(const std::vector<TableFilter>& filters, i64 col, bool asc, i64 keep, i64* kept, std::string* why, const std::stop_token& stop) override;
    u64 number(u64 r) const override;
    u64 total() const override { return total_; }
    i64 find_there(u64 from, std::string_view needle, i64 col, bool forward, const std::stop_token& stop) const override;
    TableStats stats_there(u32 col, const std::stop_token& stop) const override;
    bool fetching() const override;

private:
    static constexpr u64 kBlock = 256;
    static constexpr size_t kBlocksKept = 64;
    static constexpr int kWaitMs = 120'000;  // (a cell may be running: what is asked waits for it)
    struct Block {
        std::vector<std::vector<std::string>> rows;
        std::vector<u64> numbers;
        u64 used = 0;
    };
    bool fetch(u64 block, u64 gen, Block* out, const std::stop_token& stop) const;
    const Block* have(u64 block) const;   // (mu_ held)
    void keep(u64 block, Block b) const;  // (mu_ held)
    void fetch_loop(std::stop_token stop);

    Kernel::Ask ask_;
    u64 grid_ = 0;
    std::vector<TableColumn> cols_;
    u64 total_ = 0;
    std::function<void()> told_;
    mutable std::mutex mu_;
    mutable std::condition_variable_any wanted_cv_;
    mutable std::map<u64, Block> blocks_;
    mutable std::deque<u64> wanted_;
    mutable u64 used_ = 0;
    mutable bool busy_ = false;
    u64 rows_ = 0;
    std::mutex order_mu_;  // (one reorder at a time, each sent after the one before was answered or let go of)
    u64 gen_ = 0;
    std::jthread fetcher_;
};

}  // namespace blit
