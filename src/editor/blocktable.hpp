#pragma once
// A table whose rows are elsewhere and come here a block at a time: a frame
// in a notebook's kernel (kerneltable.hpp), a file another machine's agent
// reads (remotetable.hpp). What is kept here, what is asked for next and
// the thread that fetches it are the same for both; each says how a block
// is asked for, and how its rows are ordered there.
//
// Drawing asks for a row (row()) and is never held up: a row not yet here
// is empty until its block comes, when `told` is called (on the fetching
// thread) for the tab to be drawn again. row_waited waits for its row (a
// cell copied, or plotted) and reorder for its answer, each until it is
// stopped.
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "table.hpp"

namespace blit {

class BlockTable : public TableSource {
public:
    const std::vector<TableColumn>& columns() const final { return cols_; }
    u64 rows() const final;
    void row(u64 r, std::vector<std::string>& out) const final;
    std::string cell(u64 r, u32 c) const final;

    bool orders_itself() const final { return true; }
    bool here(u64 r) const final;
    bool row_waited(u64 r, std::vector<std::string>& out, const std::stop_token& stop) const final;
    bool reorder(const std::vector<TableFilter>& filters, const TableSort& sort, i64 keep, i64* kept, std::string* why, const std::stop_token& stop) final;
    u64 number(u64 r) const final;
    u64 total() const final { return total_; }
    bool fetching() const final;

protected:
    static constexpr u64 kBlock = 256;  // rows a fetch brings
    struct Block {
        std::vector<std::vector<std::string>> rows;
        std::vector<u64> numbers;
        u64 used = 0;  // (when it was last asked for: the least lately used are let go of)
    };

    explicit BlockTable(std::function<void()> told) : told_(std::move(told)) {}
    // The table has these columns and rows: its first block fetched now (the
    // tab works out its columns' widths from it), the others as they are
    // asked for, on a thread.
    void begin(std::vector<TableColumn> cols, u64 rows, const std::stop_token& stop);
    // That thread stopped and waited for: the first thing the destructor of
    // what is built on this does, since the thread asks it for blocks.
    void end();

    // `count` rows from `start` on, as they are ordered there (waits). False:
    // no answer, or stopped. `some`: whether there are rows at `start`, so
    // that an answer of none is a mistake.
    virtual bool ask_rows(u64 start, u64 count, Block* out, const std::function<bool()>& some, const std::stop_token& stop) const = 0;
    // The rows filtered and ordered there, as reorder's; *rows: how many are left.
    virtual bool ask_order(const std::vector<TableFilter>& filters, const TableSort& sort, i64 keep, i64* kept, u64* rows, std::string* why, const std::stop_token& stop) = 0;

private:
    static constexpr size_t kBlocksKept = 64;
    bool fetch(u64 block, u64 gen, Block* out, const std::stop_token& stop) const;  // (waits)
    const Block* have(u64 block) const;   // (mu_ held) here, or null
    void keep(u64 block, Block b) const;  // (mu_ held)
    void fetch_loop(const std::stop_token& stop);

    std::vector<TableColumn> cols_;
    u64 total_ = 0;
    std::function<void()> told_;
    mutable std::mutex mu_;
    mutable std::condition_variable_any wanted_cv_;
    mutable std::map<u64, Block> blocks_;  // (mu_)
    mutable std::deque<u64> wanted_;       // (mu_) blocks to fetch, the latest asked for first
    mutable u64 used_ = 0;                 // (mu_)
    bool busy_ = false;                    // (mu_) a fetch on its way
    u64 rows_ = 0;                         // (mu_) those shown
    std::mutex order_mu_;                  // (one reorder at a time, each sent after the one before was answered or let go of)
    bool ordering_ = false;                // (mu_) a reorder on its way
    u64 gen_ = 0;                          // (mu_) its order's: a block of an older one is dropped
    std::jthread fetcher_;
};

}  // namespace blit
