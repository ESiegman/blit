#pragma once
// A CSV or TSV file on another machine too large to fetch (more than 64
// MB), read as a table by blit's agent there (kTable, protocol.hpp): the
// agent indexes it, and filters, sorts, finds and counts it, and only the
// rows drawn come here, a block at a time, kept while they are near.
//
// Drawing asks for a row (row()) and is never held up: a row not yet here
// is empty until its block comes, when `told` is called (on the fetching
// thread) for the tab to be drawn again. cell() waits for its row (a cell
// copied, or plotted).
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
    static std::unique_ptr<RemoteTable> open(std::shared_ptr<Remote> r, const std::string& there, std::function<void()> told, std::string* why);
    ~RemoteTable() override;  // closed there

    const std::vector<TableColumn>& columns() const override { return cols_; }
    u64 rows() const override;
    void row(u64 r, std::vector<std::string>& out) const override;
    std::string cell(u64 r, u32 c) const override;
    std::string kind() const override { return kind_; }

    bool orders_itself() const override { return true; }
    bool reorder(const std::vector<TableFilter>& filters, i64 col, bool asc, i64 keep, i64* kept, std::string* why) override;
    u64 number(u64 r) const override;
    u64 total() const override { return total_; }
    i64 find_there(u64 from, std::string_view needle, i64 col, bool forward) const override;
    TableStats stats_there(u32 col) const override;
    bool fetching() const override;

private:
    explicit RemoteTable(std::shared_ptr<Remote> r, std::function<void()> told);
    static constexpr u64 kBlock = 256;  // rows a fetch brings
    static constexpr size_t kBlocksKept = 64;
    struct Block {
        std::vector<std::vector<std::string>> rows;
        std::vector<u64> numbers;
        u64 used = 0;  // (when it was last asked for: the least lately used are let go of)
    };
    // What the table and the thread that fetches its rows share. That thread
    // is not waited for as the table goes (its answer may be a slow link's):
    // it holds this, and closes the table there as its last act.
    struct Shared {
        std::shared_ptr<Remote> remote;
        u32 id = 0;
        std::stop_source stop;
        std::mutex told_mu;          // (held as told is called: none is once the table has gone)
        std::function<void()> told;  // (told_mu)
        std::mutex mu;
        std::condition_variable_any wanted_cv;
        std::map<u64, Block> blocks;  // (mu)
        std::deque<u64> wanted;       // (mu) blocks to fetch, the latest asked for first
        u64 used = 0;                 // (mu)
        bool busy = false;            // (mu) a fetch on its way
        u64 rows = 0;                 // (mu) those shown
        u64 gen = 0;                  // (mu) its order's: a block of an older one is dropped

        bool call(u8 what, const std::string& body, std::string* answer);
        bool fetch(u64 block, u64 of_gen, Block* out);  // (waits)
        const Block* have(u64 block);                   // (mu held) here, or null
        void keep(u64 block, Block b);                  // (mu held)
        void fetch_loop();
        void close();
    };

    std::shared_ptr<Shared> s_;
    std::vector<TableColumn> cols_;
    std::string kind_;
    u64 total_ = 0;
    bool fetching_ = false;  // (its thread has begun)
};

}  // namespace blit
