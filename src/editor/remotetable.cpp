// A table on another machine, read there by its agent (remotetable.hpp).
#include "remotetable.hpp"

#include <algorithm>
#include <utility>

#include "protocol.hpp"
#include "remote.hpp"
#include "threadstart.hpp"

namespace blit {

using blit_wire::Reader;
using blit_wire::Writer;

bool TableLink::open(std::string* answer, const std::stop_token& stop) {
    Writer w;
    w.str(there_);
    return remote_->table(blit_wire::kTableOpen, w.b, answer, stop);
}

void TableLink::opened(u32 id, u64 rows, u32 cols) {
    std::lock_guard lock(mu_);
    id_ = id, rows_ = rows, cols_ = cols;
}

void TableLink::ordered(std::string rest, u64 rows) {
    std::lock_guard lock(mu_);
    order_ = std::move(rest), order_rows_ = rows;
}

std::string TableLink::lost() const {
    std::lock_guard lock(mu_);
    return lost_;
}

void TableLink::close_one(u32 id) {
    Writer w;
    w.u32(id);
    remote_->table_close(w.b);
}

void TableLink::close() {
    std::unique_lock lock(mu_);
    const u32 id = std::exchange(id_, 0);
    lock.unlock();
    if (id) close_one(id);
}

// Whether the agent answered that it has no such table: kTableGone, or what
// an older one says.
static bool table_gone(u8 what, const std::string& a, const std::function<bool()>& some) {
    if (a.size() == 1 && static_cast<u8>(a[0]) == blit_wire::kTableGone) return true;
    Reader r(a.data(), a.size());
    if (what == blit_wire::kTableRows) return some && r.u32() == 0 && r.ok && some();
    return what == blit_wire::kTableOrder && !r.u8() && r.str() == "the table is closed";
}

bool TableLink::ask(u8 what, std::string_view rest, std::string* answer, const std::stop_token& stop, const std::function<bool()>& some) {
    for (bool first = true;; first = false) {
        u32 id;
        {
            std::lock_guard lock(mu_);
            if (!lost_.empty()) return false;
            id = id_;
        }
        Writer w;
        w.u32(id).b += rest;
        answer->clear();
        if (!remote_->table(what, w.b, answer, stop) || answer->empty()) return false;
        if (!table_gone(what, *answer, some)) return true;
        if (!first || !again(id, stop)) return false;
    }
}

bool TableLink::again(u32 was, const std::stop_token& stop) {
    {
        std::unique_lock lock(mu_);
        if (!opened_.wait(lock, stop, [&] { return !opening_; })) return false;
        if (!lost_.empty()) return false;
        if (id_ != was) return true;  // (another thread has just opened it)
        opening_ = true;
    }
    const bool done = open_again(stop);
    {
        std::lock_guard lock(mu_);
        opening_ = false;
    }
    opened_.notify_all();
    return done;
}

bool TableLink::open_again(const std::stop_token& stop) {
    std::string order;
    u64 rows, order_rows;
    u32 cols;
    {
        std::lock_guard lock(mu_);
        order = order_, rows = rows_, order_rows = order_rows_, cols = cols_;
    }
    std::string a;
    if (!open(&a, stop) || a.empty()) return false;
    Reader r(a.data(), a.size());
    const bool ok = r.u8() != 0;
    const std::string why = r.str();
    if (!ok) {
        std::lock_guard lock(mu_);
        lost_ = "The table could not be opened again: " + why;
        return false;
    }
    const u32 id = r.u32();
    const u64 now = r.u64();
    r.str();
    const u32 now_cols = r.u32();
    if (!r.ok) return false;
    bool same = now == rows && now_cols == cols;
    if (same && !order.empty()) {
        Writer w;
        w.u32(id).b += order;
        if (!remote_->table(blit_wire::kTableOrder, w.b, &a, stop) || a.empty()) return close_one(id), false;  // (stopped, or the link went: opened again as the next is asked)
        Reader o(a.data(), a.size());
        const bool done = o.u8() != 0;
        o.str();
        same = done && o.u64() == order_rows && o.ok;
    }
    std::lock_guard lock(mu_);
    id_ = id;
    if (!same) lost_ = "The file has changed on " + remote_->host() + ": open it again";
    return same;
}

std::unique_ptr<RemoteTable> RemoteTable::open(std::shared_ptr<Remote> r, const std::string& there, std::function<void()> told, std::string* why, const std::stop_token& stop) {
    if (!r->reads_tables()) return *why = "blit's agent on " + r->host() + " is too old to read a table there", nullptr;
    std::unique_ptr<RemoteTable> t(new RemoteTable(std::move(r), there, std::move(told)));
    const std::string host = t->link_.remote().host();
    std::string a;
    if (!t->link_.open(&a, stop) || a.empty()) return *why = "no connection to " + host, nullptr;
    Reader rd(a.data(), a.size());
    if (!rd.u8()) {
        *why = rd.str();
        return nullptr;
    }
    rd.str();
    const u32 id = rd.u32();
    t->total_ = t->rows_ = rd.u64();
    t->kind_ = rd.str();
    const u32 cols = rd.u32();
    t->link_.opened(id, t->total_, cols);
    for (u32 n = cols; n > 0 && rd.ok && t->cols_.size() < 100'000; --n) {
        TableColumn c;
        c.name = rd.str();
        c.type = static_cast<ColType>(rd.u8());
        c.width = rd.u32();
        t->cols_.push_back(std::move(c));
    }
    if (!rd.ok) return *why = "blit's agent on " + host + " answered what cannot be read", nullptr;
    // (Its first rows now: the tab works out its columns' widths from them.)
    Block b;
    if (t->fetch(0, 0, &b, stop)) {
        std::lock_guard lock(t->mu_);
        t->keep(0, std::move(b));
    }
    RemoteTable* raw = t.get();
    t->fetcher_ = jthread_start([raw](std::stop_token closing) { raw->fetch_loop(closing); });
    return t;
}

RemoteTable::~RemoteTable() {
    fetcher_.request_stop();
    wanted_cv_.notify_all();
    if (fetcher_.joinable()) fetcher_.join();
    link_.close();
}

bool RemoteTable::fetch(u64 block, u64 gen, Block* out, const std::stop_token& stop) const {
    Writer w;
    w.u64(block * kBlock).u32(static_cast<u32>(kBlock));
    // (None may be the answer while it is ordered anew: fewer rows may be left.)
    const auto some = [&] {
        std::lock_guard lock(mu_);
        return !ordering_ && gen == gen_ && block * kBlock < rows_;
    };
    std::string a;
    if (!link_.ask(blit_wire::kTableRows, w.b, &a, stop, some)) return false;
    bool there;
    {
        std::lock_guard lock(mu_);
        if (gen != gen_) return false;  // (ordered again meanwhile)
        there = block * kBlock < rows_;
    }
    Reader r(a.data(), a.size());
    for (u32 n = r.u32(); n > 0 && r.ok; --n) {
        out->numbers.push_back(r.u64());
        std::vector<std::string>& cells = out->rows.emplace_back();
        for (u32 k = r.u32(); k > 0 && r.ok; --k) cells.push_back(r.str());
    }
    return r.ok && (!there || !out->rows.empty());  // (never an empty block kept: it would stay blank)
}

const RemoteTable::Block* RemoteTable::have(u64 block) const {
    const auto it = blocks_.find(block);
    if (it == blocks_.end()) return nullptr;
    it->second.used = ++used_;
    return &it->second;
}

void RemoteTable::keep(u64 block, Block b) const {
    b.used = ++used_;
    blocks_[block] = std::move(b);
    while (blocks_.size() > kBlocksKept) {
        auto oldest = blocks_.begin();
        for (auto it = blocks_.begin(); it != blocks_.end(); ++it)
            if (it->second.used < oldest->second.used) oldest = it;
        blocks_.erase(oldest);
    }
}

void RemoteTable::fetch_loop(std::stop_token stop) {
    while (!stop.stop_requested()) {
        u64 block, gen;
        {
            std::unique_lock lock(mu_);
            wanted_cv_.wait(lock, stop, [&] { return !wanted_.empty(); });
            if (stop.stop_requested()) return;
            block = wanted_.front();
            wanted_.pop_front();
            if (blocks_.contains(block)) continue;
            gen = gen_;
            busy_ = true;
        }
        Block b;
        const bool ok = fetch(block, gen, &b, stop);
        {
            std::lock_guard lock(mu_);
            busy_ = false;
            if (ok && gen == gen_) keep(block, std::move(b));
        }
        if ((ok || !link_.lost().empty()) && told_) told_();
    }
}

u64 RemoteTable::rows() const {
    std::lock_guard lock(mu_);
    return rows_;
}

void RemoteTable::row(u64 r, std::vector<std::string>& out) const {
    std::lock_guard lock(mu_);
    const u64 block = r / kBlock;
    if (const Block* b = have(block); b && r % kBlock < b->rows.size()) {
        out = b->rows[r % kBlock];
        return;
    }
    out.assign(cols_.size(), std::string());
    if (!link_.lost().empty()) return;  // (the tab says why)
    if (std::find(wanted_.begin(), wanted_.end(), block) == wanted_.end()) {
        wanted_.push_front(block);
        while (wanted_.size() > kBlocksKept) wanted_.pop_back();  // (those scrolled past long ago)
        wanted_cv_.notify_one();
    }
}

std::string RemoteTable::cell(u64 r, u32 c) const {
    std::vector<std::string> cells;
    row(r, cells);
    return c < cells.size() ? std::move(cells[c]) : std::string();
}

bool RemoteTable::here(u64 r) const {
    std::lock_guard lock(mu_);
    const auto it = blocks_.find(r / kBlock);
    return it != blocks_.end() && r % kBlock < it->second.rows.size();
}

bool RemoteTable::row_waited(u64 r, std::vector<std::string>& out, const std::stop_token& stop) const {
    const u64 block = r / kBlock, at = r % kBlock;
    u64 gen;
    {
        std::lock_guard lock(mu_);
        if (const Block* b = have(block); b && at < b->rows.size()) {
            out = b->rows[at];
            out.resize(cols_.size());
            return true;
        }
        gen = gen_;
    }
    Block b;
    if (!fetch(block, gen, &b, stop) || at >= b.rows.size()) return false;
    out = b.rows[at];
    out.resize(cols_.size());
    std::lock_guard lock(mu_);
    if (gen == gen_) keep(block, std::move(b));
    return true;
}

u64 RemoteTable::number(u64 r) const {
    std::lock_guard lock(mu_);
    if (const auto it = blocks_.find(r / kBlock); it != blocks_.end() && r % kBlock < it->second.numbers.size()) return it->second.numbers[r % kBlock];
    return r;
}

bool RemoteTable::reorder(const std::vector<TableFilter>& filters, i64 col, bool asc, i64 keep_row, i64* kept, std::string* why, const std::stop_token& stop) {
    std::lock_guard one(order_mu_);  // (this one is then the last to be done there)
    if (stop.stop_requested()) return *why = "stopped", false;
    Writer w;
    w.u32(static_cast<u32>(filters.size()));
    for (const TableFilter& f : filters) w.u32(f.col).str(f.text);
    w.i64(col).u8(asc).i64(keep_row);
    std::string a;
    const auto ordering = [&](bool on) {
        std::lock_guard held(mu_);
        ordering_ = on;
    };
    ordering(true);
    if (!link_.ask(blit_wire::kTableOrder, w.b, &a, stop)) {
        ordering(false);
        *why = link_.lost();
        if (why->empty()) *why = "no connection to " + link_.remote().host();
        return false;
    }
    Reader r(a.data(), a.size());
    const bool ok = r.u8() != 0;
    *why = r.str();
    const u64 n = r.u64();
    *kept = r.i64();
    if (!ok || !r.ok) return ordering(false), false;
    link_.ordered(std::move(w.b), n);
    std::lock_guard lock(mu_);
    ++gen_;
    ordering_ = false;
    rows_ = n;
    blocks_.clear();
    wanted_.clear();
    return true;
}

i64 RemoteTable::find_there(u64 from, std::string_view needle, i64 col, bool forward, const std::stop_token& stop) const {
    Writer w;
    w.u64(from).str(std::string(needle)).i64(col).u8(forward);
    std::string a;
    if (!link_.ask(blit_wire::kTableFind, w.b, &a, stop)) return -1;
    Reader r(a.data(), a.size());
    const i64 found = r.i64();
    return r.ok ? found : -1;
}

TableStats RemoteTable::stats_there(u32 col, const std::stop_token& stop) const {
    Writer w;
    w.u32(col);
    std::string a;
    TableStats s;
    s.col = col;
    if (!link_.ask(blit_wire::kTableStats, w.b, &a, stop)) return s;
    Reader r(a.data(), a.size());
    table_stats_decode(r.str(), &s);
    return s;
}

bool RemoteTable::fetching() const {
    std::lock_guard lock(mu_);
    return busy_ || !wanted_.empty();
}

}  // namespace blit
