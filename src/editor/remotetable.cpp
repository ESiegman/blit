// A table on another machine, read there by its agent (remotetable.hpp).
#include "remotetable.hpp"

#include <algorithm>
#include <thread>

#include "protocol.hpp"
#include "remote.hpp"

namespace blit {

using blit_wire::Reader;
using blit_wire::Writer;

bool TableLink::open(std::string* answer) {
    Writer w;
    w.str(there_);
    return remote_->table(blit_wire::kTableOpen, w.b, answer);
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

void TableLink::close() {
    Writer w;
    {
        std::lock_guard lock(mu_);
        w.u32(id_);
    }
    std::string a;
    remote_->table(blit_wire::kTableClose, w.b, &a);
}

// Whether the agent answered that it has no such table: kTableGone, or what
// an older one says.
static bool table_gone(u8 what, const std::string& a, bool some) {
    if (a.size() == 1 && static_cast<u8>(a[0]) == blit_wire::kTableGone) return true;
    Reader r(a.data(), a.size());
    if (what == blit_wire::kTableRows) return some && r.u32() == 0 && r.ok;
    return what == blit_wire::kTableOrder && !r.u8() && r.str() == "the table is closed";
}

bool TableLink::ask(u8 what, std::string_view rest, std::string* answer, bool some) {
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
        if (!remote_->table(what, w.b, answer) || answer->empty()) return false;
        if (!table_gone(what, *answer, some)) return true;
        if (!first || !again(id)) return false;
    }
}

bool TableLink::again(u32 was) {
    std::lock_guard one(again_mu_);
    std::string order;
    u64 rows, order_rows;
    u32 cols;
    {
        std::lock_guard lock(mu_);
        if (!lost_.empty()) return false;
        if (id_ != was) return true;  // (another thread has just opened it)
        order = order_, rows = rows_, order_rows = order_rows_, cols = cols_;
    }
    std::string a;
    if (!open(&a) || a.empty()) return false;
    auto lose = [&](const std::string& why) {
        std::lock_guard lock(mu_);
        return lost_ = why, false;
    };
    Reader r(a.data(), a.size());
    const bool ok = r.u8() != 0;
    const std::string why = r.str();
    if (!ok) return lose("The table could not be opened again: " + why);
    const u32 id = r.u32();
    const u64 now = r.u64();
    r.str();
    const u32 now_cols = r.u32();
    if (!r.ok) return false;
    const std::string changed = "The file has changed on " + remote_->host() + ": open it again";
    bool same = now == rows && now_cols == cols;
    if (same && !order.empty()) {
        Writer w;
        w.u32(id).b += order;
        if (!remote_->table(blit_wire::kTableOrder, w.b, &a) || a.empty()) return false;
        Reader o(a.data(), a.size());
        const bool done = o.u8() != 0;
        o.str();
        same = done && o.u64() == order_rows && o.ok;
    }
    std::lock_guard lock(mu_);
    id_ = id;
    if (!same) lost_ = changed;
    return same;
}

std::unique_ptr<RemoteTable> RemoteTable::open(std::shared_ptr<Remote> r, const std::string& there, std::function<void()> told, std::string* why) {
    if (r->agent_level() < 9) return *why = "blit's agent on " + r->host() + " is too old to read a table there", nullptr;
    std::unique_ptr<RemoteTable> t(new RemoteTable(std::move(r), there, std::move(told)));
    const std::string host = t->s_->link.remote().host();
    std::string a;
    if (!t->s_->link.open(&a) || a.empty()) return *why = "no connection to " + host, nullptr;
    Reader rd(a.data(), a.size());
    if (!rd.u8()) {
        *why = rd.str();
        return nullptr;
    }
    rd.str();
    const u32 id = rd.u32();
    t->s_->open = true;
    t->total_ = t->s_->rows = rd.u64();
    t->kind_ = rd.str();
    const u32 cols = rd.u32();
    t->s_->link.opened(id, t->total_, cols);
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
    if (t->s_->fetch(0, 0, &b)) {
        std::lock_guard lock(t->s_->mu);
        t->s_->keep(0, std::move(b));
    }
    std::thread([sh = t->s_] {
        sh->fetch_loop();
        sh->link.close();
    }).detach();
    t->fetching_ = true;
    return t;
}

RemoteTable::RemoteTable(std::shared_ptr<Remote> r, const std::string& there, std::function<void()> told) : s_(std::make_shared<Shared>(std::move(r), there)) {
    s_->told = std::move(told);
}

RemoteTable::~RemoteTable() {
    std::function<void()> told;  // (what it holds let go of outside the lock)
    {
        std::lock_guard lock(s_->told_mu);
        told.swap(s_->told);
    }
    s_->stop.request_stop();  // (wakes the thread that fetches: it closes the table)
    // (It could not be read once it was open: closed on a thread all the same.)
    if (!fetching_ && s_->open) std::thread([sh = s_] { sh->link.close(); }).detach();
}

bool RemoteTable::Shared::fetch(u64 block, u64 of_gen, Block* out) {
    Writer w;
    w.u64(block * kBlock).u32(static_cast<u32>(kBlock));
    bool some;
    {
        std::lock_guard lock(mu);
        some = block * kBlock < rows;
    }
    std::string a;
    if (!link.ask(blit_wire::kTableRows, w.b, &a, some)) return false;
    {
        std::lock_guard lock(mu);
        if (of_gen != gen) return false;  // (ordered again meanwhile)
    }
    Reader r(a.data(), a.size());
    for (u32 n = r.u32(); n > 0 && r.ok; --n) {
        out->numbers.push_back(r.u64());
        std::vector<std::string>& cells = out->rows.emplace_back();
        for (u32 k = r.u32(); k > 0 && r.ok; --k) cells.push_back(r.str());
    }
    return r.ok && (!some || !out->rows.empty());  // (never an empty block kept: it would stay blank)
}

const RemoteTable::Block* RemoteTable::Shared::have(u64 block) {
    const auto it = blocks.find(block);
    if (it == blocks.end()) return nullptr;
    it->second.used = ++used;
    return &it->second;
}

void RemoteTable::Shared::keep(u64 block, Block b) {
    b.used = ++used;
    blocks[block] = std::move(b);
    while (blocks.size() > kBlocksKept) {
        auto oldest = blocks.begin();
        for (auto it = blocks.begin(); it != blocks.end(); ++it)
            if (it->second.used < oldest->second.used) oldest = it;
        blocks.erase(oldest);
    }
}

void RemoteTable::Shared::fetch_loop() {
    const std::stop_token stopped = stop.get_token();
    while (!stopped.stop_requested()) {
        u64 block, of_gen;
        {
            std::unique_lock lock(mu);
            wanted_cv.wait(lock, stopped, [&] { return !wanted.empty(); });
            if (stopped.stop_requested()) return;
            block = wanted.front();
            wanted.pop_front();
            if (blocks.contains(block)) continue;
            of_gen = gen;
            busy = true;
        }
        Block b;
        const bool ok = fetch(block, of_gen, &b);
        {
            std::lock_guard lock(mu);
            busy = false;
            if (ok && of_gen == gen) keep(block, std::move(b));
        }
        std::lock_guard lock(told_mu);
        if ((ok || !link.lost().empty()) && told) told();
    }
}

u64 RemoteTable::rows() const {
    std::lock_guard lock(s_->mu);
    return s_->rows;
}

void RemoteTable::row(u64 r, std::vector<std::string>& out) const {
    std::lock_guard lock(s_->mu);
    const u64 block = r / kBlock;
    if (const Block* b = s_->have(block); b && r % kBlock < b->rows.size()) {
        out = b->rows[r % kBlock];
        return;
    }
    out.assign(cols_.size(), std::string());
    if (!s_->link.lost().empty()) return;  // (the tab says why)
    if (std::find(s_->wanted.begin(), s_->wanted.end(), block) == s_->wanted.end()) {
        s_->wanted.push_front(block);
        while (s_->wanted.size() > kBlocksKept) s_->wanted.pop_back();  // (those scrolled past long ago)
        s_->wanted_cv.notify_one();
    }
}

std::string RemoteTable::cell(u64 r, u32 c) const {
    const u64 block = r / kBlock;
    u64 gen;
    {
        std::lock_guard lock(s_->mu);
        if (const Block* b = s_->have(block); b && r % kBlock < b->rows.size()) return c < b->rows[r % kBlock].size() ? b->rows[r % kBlock][c] : std::string();
        gen = s_->gen;
    }
    Block b;
    if (!s_->fetch(block, gen, &b)) return {};
    std::string out = r % kBlock < b.rows.size() && c < b.rows[r % kBlock].size() ? b.rows[r % kBlock][c] : std::string();
    std::lock_guard lock(s_->mu);
    if (gen == s_->gen) s_->keep(block, std::move(b));
    return out;
}

u64 RemoteTable::number(u64 r) const {
    std::lock_guard lock(s_->mu);
    if (const auto it = s_->blocks.find(r / kBlock); it != s_->blocks.end() && r % kBlock < it->second.numbers.size()) return it->second.numbers[r % kBlock];
    return r;
}

bool RemoteTable::reorder(const std::vector<TableFilter>& filters, i64 col, bool asc, i64 keep_row, i64* kept, std::string* why) {
    Writer w;
    w.u32(static_cast<u32>(filters.size()));
    for (const TableFilter& f : filters) w.u32(f.col).str(f.text);
    w.i64(col).u8(asc).i64(keep_row);
    std::string a;
    if (!s_->link.ask(blit_wire::kTableOrder, w.b, &a)) {
        *why = s_->link.lost();
        if (why->empty()) *why = "no connection to " + s_->link.remote().host();
        return false;
    }
    Reader r(a.data(), a.size());
    const bool ok = r.u8() != 0;
    *why = r.str();
    const u64 n = r.u64();
    *kept = r.i64();
    if (!ok || !r.ok) return false;
    s_->link.ordered(std::move(w.b), n);
    std::lock_guard lock(s_->mu);
    ++s_->gen;
    s_->rows = n;
    s_->blocks.clear();
    s_->wanted.clear();
    return true;
}

i64 RemoteTable::find_there(u64 from, std::string_view needle, i64 col, bool forward) const {
    Writer w;
    w.u64(from).str(std::string(needle)).i64(col).u8(forward);
    std::string a;
    if (!s_->link.ask(blit_wire::kTableFind, w.b, &a)) return -1;
    Reader r(a.data(), a.size());
    const i64 found = r.i64();
    return r.ok ? found : -1;
}

TableStats RemoteTable::stats_there(u32 col) const {
    Writer w;
    w.u32(col);
    std::string a;
    TableStats s;
    s.col = col;
    if (!s_->link.ask(blit_wire::kTableStats, w.b, &a)) return s;
    Reader r(a.data(), a.size());
    table_stats_decode(r.str(), &s);
    return s;
}

bool RemoteTable::fetching() const {
    std::lock_guard lock(s_->mu);
    return s_->busy || !s_->wanted.empty();
}

}  // namespace blit
