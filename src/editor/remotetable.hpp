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

// The table as the agent there has it: its number over the connection there
// is now. One opened over a connection that has gone since (the link dropped,
// the agent started anew) is opened again as the next thing is asked of it,
// with the filters and order it had, and that is asked again.
class TableLink {
public:
    TableLink(std::shared_ptr<Remote> r, std::string there) : remote_(std::move(r)), there_(std::move(there)) {}
    Remote& remote() const { return *remote_; }
    bool open(std::string* answer);  // (kTableOpen's; false: no connection)
    void opened(u32 id, u64 rows, u32 cols);
    // `rest`: what is asked, after the table's number (`some`: rows that are
    // there, so that none is an agent's answer that has no such table). False:
    // no answer, or lost() says why there will not be one.
    bool ask(u8 what, std::string_view rest, std::string* answer, bool some = false);
    void ordered(std::string rest, u64 rows);  // (kTableOrder's, as it was done: for the table opened again)
    void close();
    // Why it cannot be read any more ("": it can): it was opened again, and
    // is not the table it was.
    std::string lost() const;

private:
    bool again(u32 was);  // (opened again, if `was` is still the number it has)
    std::shared_ptr<Remote> remote_;
    std::string there_;
    std::mutex again_mu_;  // (held while it is opened again, before mu_)
    mutable std::mutex mu_;
    u32 id_ = 0;                          // (mu_)
    u64 rows_ = 0, order_rows_ = 0;       // (mu_) all of them; those the last order left
    u32 cols_ = 0;                        // (mu_)
    std::string order_, lost_;            // (mu_)
};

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
    std::string lost() const override { return s_->link.lost(); }

private:
    RemoteTable(std::shared_ptr<Remote> r, const std::string& there, std::function<void()> told);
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
        Shared(std::shared_ptr<Remote> r, const std::string& there) : link(std::move(r), there) {}
        TableLink link;
        bool open = false;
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

        bool fetch(u64 block, u64 of_gen, Block* out);  // (waits)
        const Block* have(u64 block);                   // (mu held) here, or null
        void keep(u64 block, Block b);                  // (mu held)
        void fetch_loop();
    };

    std::shared_ptr<Shared> s_;
    std::vector<TableColumn> cols_;
    std::string kind_;
    u64 total_ = 0;
    bool fetching_ = false;  // (its thread has begun)
};

}  // namespace blit
