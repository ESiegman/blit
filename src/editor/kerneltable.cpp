// A DataFrame in a notebook's kernel, as a table (kerneltable.hpp).
#include "kerneltable.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "json.hpp"
#include "threadstart.hpp"

namespace blit {

KernelTable::KernelTable(Kernel::Ask ask, u64 grid, std::vector<TableColumn> cols, u64 rows, std::function<void()> told, const std::stop_token& stop)
    : ask_(std::move(ask)), grid_(grid), cols_(std::move(cols)), total_(rows), told_(std::move(told)), rows_(rows) {
    // (Its first rows now: the tab works out its columns' widths from them.)
    Block b;
    if (fetch(0, 0, &b, stop)) {
        std::lock_guard lock(mu_);
        keep(0, std::move(b));
    }
    fetcher_ = jthread_start([this](std::stop_token closing) { fetch_loop(closing); });
}

KernelTable::~KernelTable() {
    fetcher_.request_stop();
    wanted_cv_.notify_all();
    if (fetcher_.joinable()) fetcher_.join();
    std::string a;
    ask_("\"op\":\"table_close\",\"of\":" + std::to_string(grid_), &a, 0, {});
}

bool KernelTable::fetch(u64 block, u64 gen, Block* out, const std::stop_token& stop) const {
    std::string a;
    if (!ask_("\"op\":\"table_rows\",\"of\":" + std::to_string(grid_) + ",\"start\":" + std::to_string(block * kBlock) + ",\"count\":" + std::to_string(kBlock), &a, kWaitMs, stop))
        return false;
    {
        std::lock_guard lock(mu_);
        if (gen != gen_) return false;  // (ordered again meanwhile)
    }
    json::Doc doc;
    if (!doc.parse(std::move(a)) || !doc.root()["ok"].boolean()) return false;
    for (const json::Value n : doc.root()["numbers"]) out->numbers.push_back(static_cast<u64>(n.integer()));
    for (const json::Value r : doc.root()["rows"]) {
        std::vector<std::string>& cells = out->rows.emplace_back();
        for (const json::Value c : r) cells.emplace_back(c.str());
    }
    return true;
}

const KernelTable::Block* KernelTable::have(u64 block) const {
    const auto it = blocks_.find(block);
    if (it == blocks_.end()) return nullptr;
    it->second.used = ++used_;
    return &it->second;
}

void KernelTable::keep(u64 block, Block b) const {
    b.used = ++used_;
    blocks_[block] = std::move(b);
    while (blocks_.size() > kBlocksKept) {
        auto oldest = blocks_.begin();
        for (auto it = blocks_.begin(); it != blocks_.end(); ++it)
            if (it->second.used < oldest->second.used) oldest = it;
        blocks_.erase(oldest);
    }
}

void KernelTable::fetch_loop(std::stop_token stop) {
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

u64 KernelTable::rows() const {
    std::lock_guard lock(mu_);
    return rows_;
}

void KernelTable::row(u64 r, std::vector<std::string>& out) const {
    std::lock_guard lock(mu_);
    const u64 block = r / kBlock;
    if (const Block* b = have(block); b && r % kBlock < b->rows.size()) {
        out = b->rows[r % kBlock];
        out.resize(cols_.size());
        return;
    }
    out.assign(cols_.size(), std::string());
    if (std::find(wanted_.begin(), wanted_.end(), block) == wanted_.end()) {
        wanted_.push_front(block);
        while (wanted_.size() > kBlocksKept) wanted_.pop_back();
        wanted_cv_.notify_one();
    }
}

std::string KernelTable::cell(u64 r, u32 c) const {
    std::vector<std::string> cells;
    row(r, cells);
    return c < cells.size() ? std::move(cells[c]) : std::string();
}

bool KernelTable::here(u64 r) const {
    std::lock_guard lock(mu_);
    const auto it = blocks_.find(r / kBlock);
    return it != blocks_.end() && r % kBlock < it->second.rows.size();
}

bool KernelTable::row_waited(u64 r, std::vector<std::string>& out, const std::stop_token& stop) const {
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

u64 KernelTable::number(u64 r) const {
    std::lock_guard lock(mu_);
    if (const auto it = blocks_.find(r / kBlock); it != blocks_.end() && r % kBlock < it->second.numbers.size()) return it->second.numbers[r % kBlock];
    return r;
}

bool KernelTable::reorder(const std::vector<TableFilter>& filters, i64 col, bool asc, i64 keep_row, i64* kept, std::string* why, const std::stop_token& stop) {
    std::lock_guard one(order_mu_);  // (this one is then the last to be done there)
    if (stop.stop_requested()) return *why = "stopped", false;
    static const char* const ops[] = {"gt", "ge", "lt", "le", "eq", "ne", "match", "null", "notnull"};
    std::string q = "\"op\":\"table_order\",\"of\":" + std::to_string(grid_) + ",\"col\":" + std::to_string(col) + ",\"asc\":" + (asc ? "true" : "false") +
                    ",\"keep\":" + std::to_string(keep_row) + ",\"filters\":[";
    for (size_t i = 0; i < filters.size(); ++i) {
        const TableFilter& f = filters[i];
        q += (i ? ",{" : "{") + std::string("\"col\":") + std::to_string(f.col) + ",\"op\":\"" + ops[f.op] + "\",\"numeric\":" + (f.numeric ? "true" : "false") + ",\"num\":";
        char num[40];
        std::snprintf(num, sizeof num, "%.17g", f.num.v);
        q += std::isfinite(f.num.v) ? num : f.num.v > 0 ? "1e999" : "-1e999";  // (Python reads those as the infinities; a whole number's last digits are in value)
        q += ",\"value\":";
        json::quote(q, f.value);
        q += "}";
    }
    q += "]";
    std::string a;
    if (!ask_(q, &a, kWaitMs, stop)) return *why = "the kernel did not answer (it has stopped, or is still running a cell)", false;
    json::Doc doc;
    if (!doc.parse(std::move(a))) return *why = "the kernel answered what cannot be read", false;
    const json::Value v = doc.root();
    if (!v["ok"].boolean()) return *why = std::string(v["error"].str()), false;
    *kept = v["kept"].integer(-1);
    std::lock_guard lock(mu_);
    ++gen_;
    rows_ = static_cast<u64>(v["rows"].integer());
    blocks_.clear();
    wanted_.clear();
    return true;
}

i64 KernelTable::find_there(u64 from, std::string_view needle, i64 col, bool forward, const std::stop_token& stop) const {
    std::string q = "\"op\":\"table_find\",\"of\":" + std::to_string(grid_) + ",\"from\":" + std::to_string(from) + ",\"col\":" + std::to_string(col) +
                    ",\"forward\":" + (forward ? "true" : "false") + ",\"needle\":";
    json::quote(q, needle);
    std::string a;
    if (!ask_(q, &a, kWaitMs, stop)) return -1;
    json::Doc doc;
    if (!doc.parse(std::move(a))) return -1;
    return doc.root()["found"].integer(-1);
}

TableStats KernelTable::stats_there(u32 col, const std::stop_token& stop) const {
    TableStats s;
    s.col = col;
    std::string a;
    if (!ask_("\"op\":\"table_stats\",\"of\":" + std::to_string(grid_) + ",\"col\":" + std::to_string(col), &a, kWaitMs, stop)) return s;
    json::Doc doc;
    if (!doc.parse(std::move(a))) return s;
    const json::Value v = doc.root()["stats"];
    s.count = static_cast<u64>(v["count"].integer());
    s.nulls = static_cast<u64>(v["nulls"].integer());
    s.distinct = static_cast<u64>(v["distinct"].integer());
    s.distinct_more = v["distinct_more"].boolean();
    s.numeric = v["numeric"].boolean();
    s.min = v["min"].number(), s.max = v["max"].number(), s.mean = v["mean"].number(), s.sd = v["sd"].number();
    s.shortest = std::string(v["shortest"].str()), s.longest = std::string(v["longest"].str());
    for (const json::Value b : v["bins"]) s.bins.push_back(static_cast<u64>(b.integer()));
    return s;
}

bool KernelTable::fetching() const {
    std::lock_guard lock(mu_);
    return busy_ || !wanted_.empty();
}

}  // namespace blit
