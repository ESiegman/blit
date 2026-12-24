#pragma once
// A CSV or TSV file on another machine too large to fetch (more than 64
// MB), read as a table by blit's agent there (kTable, protocol.hpp): the
// agent indexes it, and filters, sorts, finds and counts it, and only the
// rows drawn come here, a block at a time, kept while they are near.
//
// Drawing asks for a row (row()) and is never held up: a row not yet here
// is empty until its block comes, when `told` is called (on the fetching
// thread) for the tab to be drawn again. row_waited waits for its row (a
// cell copied, or plotted). A wait ends as soon as it is stopped, and
// letting go of the table waits for nothing.
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "table.hpp"

namespace blit {

class Remote;

class RemoteTable final : public TableSource {
public:
    // The file at `there` (its path on that machine) opened by the agent
    // (agent 9); null, and why, if it cannot be.
    static std::unique_ptr<RemoteTable> open(std::shared_ptr<Remote> r, const std::string& there, std::function<void()> told, std::string* why, const std::stop_token& stop);
    ~RemoteTable() override;  // closed there

    const std::vector<TableColumn>& columns() const override { return cols_; }
    u64 rows() const override;
    void row(u64 r, std::vector<std::string>& out) const override;
    std::string cell(u64 r, u32 c) const override;
    std::string kind() const override { return kind_; }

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
    RemoteTable() = default;
    static constexpr u64 kBlock = 256;  // rows a fetch brings
    static constexpr size_t kBlocksKept = 64;
    struct Block {
        std::vector<std::vector<std::string>> rows;
        std::vector<u64> numbers;
        u64 used = 0;  // (when it was last asked for: the least lately used are let go of)
    };
    bool call(u8 what, const std::string& body, std::string* answer, const std::stop_token& stop) const;
    bool fetch(u64 block, u64 gen, Block* out, const std::stop_token& stop) const;  // (waits)
    const Block* have(u64 block) const;                 // (mu_ held) here, or null
    void keep(u64 block, Block b) const;                // (mu_ held)
    void fetch_loop(std::stop_token stop);

    std::shared_ptr<Remote> remote_;
    u32 id_ = 0;
    std::vector<TableColumn> cols_;
    std::string kind_;
    u64 total_ = 0;
    std::function<void()> told_;
    mutable std::mutex mu_;
    mutable std::condition_variable_any wanted_cv_;
    mutable std::map<u64, Block> blocks_;  // (mu_)
    mutable std::deque<u64> wanted_;       // (mu_) blocks to fetch, the latest asked for first
    mutable u64 used_ = 0;                 // (mu_)
    mutable bool busy_ = false;            // (mu_) a fetch on its way
    u64 rows_ = 0;                         // (mu_) those shown
    std::mutex order_mu_;  // (one reorder at a time, each sent after the one before was answered or let go of)
    u64 gen_ = 0;                          // (mu_) its order's: a block of an older one is dropped
    std::jthread fetcher_;                 // (last: stopped first)
};

}  // namespace blit
