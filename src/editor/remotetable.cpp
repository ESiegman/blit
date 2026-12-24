// A table on another machine, read there by its agent (remotetable.hpp).
#include "remotetable.hpp"

#include <algorithm>

#include "protocol.hpp"
#include "remote.hpp"

namespace blit {

using blit_wire::Reader;
using blit_wire::Writer;

std::unique_ptr<RemoteTable> RemoteTable::open(std::shared_ptr<Remote> r, const std::string& there, std::function<void()> told, std::string* why, const std::stop_token& stop) {
    if (r->agent_level() < 9) return *why = "blit's agent on " + r->host() + " is too old to read a table there", nullptr;
    std::unique_ptr<RemoteTable> t(new RemoteTable());
    t->remote_ = std::move(r);
    t->told_ = std::move(told);
    Writer w;
    w.str(there);
    std::string a;
    if (!t->call(blit_wire::kTableOpen, w.b, &a, stop)) return *why = "no connection to " + t->remote_->host(), nullptr;
    Reader rd(a.data(), a.size());
    if (!rd.u8()) {
        *why = rd.str();
        return nullptr;
    }
    rd.str();
    t->id_ = rd.u32();
    t->total_ = t->rows_ = rd.u64();
    t->kind_ = rd.str();
    for (u32 n = rd.u32(); n > 0 && rd.ok && t->cols_.size() < 100'000; --n) {
        TableColumn c;
        c.name = rd.str();
        c.type = static_cast<ColType>(rd.u8());
        c.width = rd.u32();
        t->cols_.push_back(std::move(c));
    }
    if (!rd.ok) return *why = "blit's agent on " + t->remote_->host() + " answered what cannot be read", nullptr;
    // (Its first rows now: the tab works out its columns' widths from them.)
    Block b;
    if (t->fetch(0, 0, &b, stop)) {
        std::lock_guard lock(t->mu_);
        t->keep(0, std::move(b));
    }
    RemoteTable* raw = t.get();
    t->fetcher_ = std::jthread([raw](std::stop_token closing) { raw->fetch_loop(closing); });
    return t;
}

RemoteTable::~RemoteTable() {
    fetcher_.request_stop();
    wanted_cv_.notify_all();
    if (fetcher_.joinable()) fetcher_.join();
    Writer w;
    w.u32(id_);
    remote_->table_close(w.b);
}

bool RemoteTable::call(u8 what, const std::string& body, std::string* answer, const std::stop_token& stop) const {
    return remote_->table(what, body, answer, stop);
}

bool RemoteTable::fetch(u64 block, u64 gen, Block* out, const std::stop_token& stop) const {
    Writer w;
    w.u32(id_).u64(block * kBlock).u32(static_cast<u32>(kBlock));
    std::string a;
    if (!call(blit_wire::kTableRows, w.b, &a, stop)) return false;
    {
        std::lock_guard lock(mu_);
        if (gen != gen_) return false;  // (ordered again meanwhile)
    }
    Reader r(a.data(), a.size());
    for (u32 n = r.u32(); n > 0 && r.ok; --n) {
        out->numbers.push_back(r.u64());
        std::vector<std::string>& cells = out->rows.emplace_back();
        for (u32 k = r.u32(); k > 0 && r.ok; --k) cells.push_back(r.str());
    }
    return r.ok;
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
        if (ok && told_) told_();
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
    w.u32(id_).u32(static_cast<u32>(filters.size()));
    for (const TableFilter& f : filters) w.u32(f.col).str(f.text);
    w.i64(col).u8(asc).i64(keep_row);
    std::string a;
    if (!call(blit_wire::kTableOrder, w.b, &a, stop)) return *why = "no connection to " + remote_->host(), false;
    Reader r(a.data(), a.size());
    const bool ok = r.u8() != 0;
    *why = r.str();
    const u64 n = r.u64();
    *kept = r.i64();
    if (!ok || !r.ok) return false;
    std::lock_guard lock(mu_);
    ++gen_;
    rows_ = n;
    blocks_.clear();
    wanted_.clear();
    return true;
}

i64 RemoteTable::find_there(u64 from, std::string_view needle, i64 col, bool forward, const std::stop_token& stop) const {
    Writer w;
    w.u32(id_).u64(from).str(std::string(needle)).i64(col).u8(forward);
    std::string a;
    if (!call(blit_wire::kTableFind, w.b, &a, stop)) return -1;
    Reader r(a.data(), a.size());
    const i64 found = r.i64();
    return r.ok ? found : -1;
}

TableStats RemoteTable::stats_there(u32 col, const std::stop_token& stop) const {
    Writer w;
    w.u32(id_).u32(col);
    std::string a;
    TableStats s;
    s.col = col;
    if (!call(blit_wire::kTableStats, w.b, &a, stop)) return s;
    Reader r(a.data(), a.size());
    table_stats_decode(r.str(), &s);
    return s;
}

bool RemoteTable::fetching() const {
    std::lock_guard lock(mu_);
    return busy_ || !wanted_.empty();
}

}  // namespace blit
