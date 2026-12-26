#pragma once
// A CSV or TSV file on another machine too large to fetch (more than 64
// MB), read as a table by blit's agent there (kTable, protocol.hpp): the
// agent indexes it, and filters, sorts, finds and counts it, and only the
// rows drawn come here, a block at a time, kept while they are near
// (blocktable.hpp). A wait ends as soon as it is stopped, and letting go of
// the table waits for nothing.
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "blocktable.hpp"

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
    bool open(std::string* answer, const std::stop_token& stop);  // (kTableOpen's; false: no connection, or stopped)
    void opened(u32 id, u64 rows, u32 cols);
    // `rest`: what is asked, after the table's number (`some`: whether
    // the rows asked for are there, so that none is an agent's answer that has
    // no such table). False:
    // stopped, no answer, or lost() says why there will not be one.
    bool ask(u8 what, std::string_view rest, std::string* answer, const std::stop_token& stop, const std::function<bool()>& some = {});
    void ordered(std::string rest, u64 rows);  // (kTableOrder's, as it was done: for the table opened again)
    void close();                              // (sent, and not waited for)
    // Why it cannot be read any more ("": it can): it was opened again, and
    // is not the table it was.
    std::string lost() const;

private:
    bool again(u32 was, const std::stop_token& stop);  // (opened again, if `was` is still the number it has)
    bool open_again(const std::stop_token& stop);
    void close_one(u32 id);
    std::shared_ptr<Remote> remote_;
    std::string there_;
    mutable std::mutex mu_;
    std::condition_variable_any opened_;  // (it has been opened again, or not)
    bool opening_ = false;                // (mu_) one thread is opening it again; the others wait, each until it is stopped
    u32 id_ = 0;                          // (mu_) 0: none
    u64 rows_ = 0, order_rows_ = 0;       // (mu_) all of them; those the last order left
    u32 cols_ = 0;                        // (mu_)
    std::string order_, lost_;            // (mu_)
};

class RemoteTable final : public BlockTable {
public:
    // The file at `there` (its path on that machine) opened by the agent
    // (agent 9); null, and why, if it cannot be.
    static std::unique_ptr<RemoteTable> open(std::shared_ptr<Remote> r, const std::string& there, std::function<void()> told, std::string* why, const std::stop_token& stop);
    ~RemoteTable() override;  // closed there

    std::string kind() const override { return kind_; }
    i64 find_there(u64 from, std::string_view needle, i64 col, bool forward, const std::stop_token& stop) const override;
    TableStats stats_there(u32 col, const std::stop_token& stop) const override;
    bool group_there(const std::vector<u32>& by, const std::vector<u32>& sum, std::string* csv, std::string* why, const std::stop_token& stop) const override;
    bool sorts_by_several() const override;
    std::string lost() const override { return link_.lost(); }

private:
    RemoteTable(std::shared_ptr<Remote> r, const std::string& there, std::function<void()> told) : BlockTable(std::move(told)), link_(std::move(r), there) {}
    bool ask_rows(u64 start, u64 count, Block* out, const std::function<bool()>& some, const std::stop_token& stop) const override;
    bool ask_order(const std::vector<TableFilter>& filters, const TableSort& sort, i64 keep, i64* kept, u64* rows, std::string* why, const std::stop_token& stop) override;

    mutable TableLink link_;
    std::string kind_;
};

}  // namespace blit
