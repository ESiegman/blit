// A table fetched a block of rows at a time (blocktable.hpp).
#include "blocktable.hpp"

#include <algorithm>

#include "threadstart.hpp"

namespace blit {

void BlockTable::begin(std::vector<TableColumn> cols, u64 rows, const std::stop_token& stop) {
    cols_ = std::move(cols);
    total_ = rows_ = rows;
    if (Block b; fetch(0, 0, &b, stop)) {
        std::lock_guard lock(mu_);
        keep(0, std::move(b));
    }
    fetcher_ = jthread_start([this](const std::stop_token& closing) { fetch_loop(closing); });
}

void BlockTable::end() {
    fetcher_.request_stop();
    wanted_cv_.notify_all();
    if (fetcher_.joinable()) fetcher_.join();
}

bool BlockTable::fetch(u64 block, u64 gen, Block* out, const std::stop_token& stop) const {
    // (None may be the answer while it is ordered anew: fewer rows may be left.)
    const auto some = [&] {
        std::lock_guard lock(mu_);
        return !ordering_ && gen == gen_ && block * kBlock < rows_;
    };
    if (!ask_rows(block * kBlock, kBlock, out, some, stop)) return false;
    std::lock_guard lock(mu_);
    if (gen != gen_) return false;  // (ordered again meanwhile)
    return !out->rows.empty() || block * kBlock >= rows_;  // (never an empty block kept: it would stay blank)
}

const BlockTable::Block* BlockTable::have(u64 block) const {
    const auto it = blocks_.find(block);
    if (it == blocks_.end()) return nullptr;
    it->second.used = ++used_;
    return &it->second;
}

void BlockTable::keep(u64 block, Block b) const {
    b.used = ++used_;
    blocks_[block] = std::move(b);
    while (blocks_.size() > kBlocksKept) blocks_.erase(std::ranges::min_element(blocks_, {}, [](const auto& kv) { return kv.second.used; }));
}

void BlockTable::fetch_loop(const std::stop_token& stop) {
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
        if ((ok || !lost().empty()) && told_) told_();
    }
}

u64 BlockTable::rows() const {
    std::lock_guard lock(mu_);
    return rows_;
}

void BlockTable::row(u64 r, std::vector<std::string>& out) const {
    std::lock_guard lock(mu_);
    const u64 block = r / kBlock;
    if (const Block* b = have(block); b && r % kBlock < b->rows.size()) {
        out = b->rows[r % kBlock];
        out.resize(cols_.size());
        return;
    }
    out.assign(cols_.size(), std::string());
    if (!lost().empty()) return;  // (the tab says why)
    if (std::ranges::find(wanted_, block) == wanted_.end()) {
        wanted_.push_front(block);
        while (wanted_.size() > kBlocksKept) wanted_.pop_back();  // (those scrolled past long ago)
        wanted_cv_.notify_one();
    }
}

std::string BlockTable::cell(u64 r, u32 c) const {
    std::vector<std::string> cells;
    row(r, cells);
    return c < cells.size() ? std::move(cells[c]) : std::string();
}

bool BlockTable::here(u64 r) const {
    std::lock_guard lock(mu_);
    const auto it = blocks_.find(r / kBlock);
    return it != blocks_.end() && r % kBlock < it->second.rows.size();
}

bool BlockTable::row_waited(u64 r, std::vector<std::string>& out, const std::stop_token& stop) const {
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

u64 BlockTable::number(u64 r) const {
    std::lock_guard lock(mu_);
    if (const auto it = blocks_.find(r / kBlock); it != blocks_.end() && r % kBlock < it->second.numbers.size()) return it->second.numbers[r % kBlock];
    return r;
}

bool BlockTable::reorder(const std::vector<TableFilter>& filters, const TableSort& sort, i64 keep_row, i64* kept, std::string* why, const std::stop_token& stop) {
    std::lock_guard one(order_mu_);  // (this one is then the last to be done there)
    if (stop.stop_requested()) return *why = "stopped", false;
    {
        std::lock_guard lock(mu_);
        ordering_ = true;
    }
    u64 left = 0;
    const bool ok = ask_order(filters, sort, keep_row, kept, &left, why, stop);
    std::lock_guard lock(mu_);
    ordering_ = false;
    if (!ok) return false;
    ++gen_;
    rows_ = left;
    blocks_.clear();
    wanted_.clear();
    return true;
}

bool BlockTable::fetching() const {
    std::lock_guard lock(mu_);
    return busy_ || !wanted_.empty();
}

}  // namespace blit
