// A table on another machine, read there by its agent (remotetable.hpp).
#include "remotetable.hpp"

#include <algorithm>
#include <utility>

#include "fieldfilter.hpp"
#include "protocol.hpp"
#include "remote.hpp"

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
    const u64 rows = rd.u64();
    t->kind_ = rd.str();
    const u32 across = rd.u32();
    t->link_.opened(id, rows, across);
    std::vector<TableColumn> cols;
    for (u32 n = across; n > 0 && rd.ok && cols.size() < 100'000; --n) {
        TableColumn c;
        c.name = rd.str();
        c.type = static_cast<ColType>(rd.u8());
        c.width = rd.u32();
        cols.push_back(std::move(c));
    }
    if (!rd.ok) return *why = "blit's agent on " + host + " answered what cannot be read", nullptr;
    t->begin(std::move(cols), rows, stop);
    return t;
}

RemoteTable::~RemoteTable() {
    end();
    link_.close();
}

bool RemoteTable::ask_rows(u64 start, u64 count, Block* out, const std::function<bool()>& some, const std::stop_token& stop) const {
    Writer w;
    w.u64(start).u32(static_cast<u32>(count));
    std::string a;
    if (!link_.ask(blit_wire::kTableRows, w.b, &a, stop, some)) return false;
    Reader r(a.data(), a.size());
    for (u32 n = r.u32(); n > 0 && r.ok; --n) {
        out->numbers.push_back(r.u64());
        std::vector<std::string>& cells = out->rows.emplace_back();
        for (u32 k = r.u32(); k > 0 && r.ok; --k) cells.push_back(r.str());
    }
    return r.ok;
}

bool RemoteTable::ask_order(const std::vector<TableFilter>& filters, const TableSort& sort, i64 keep, i64* kept, u64* rows, std::string* why, const std::stop_token& stop) {
    // (An agent from before the one filter language: one column at a time,
    // no !~, and patterns as Vim has them, of which \v is the nearest.)
    const bool old = !link_.remote().filters_rows();
    if (old && std::ranges::any_of(filters, [](const TableFilter& f) { return f.col == TableFilter::kRows || f.text.starts_with("!~"); }))
        return *why = "blit's agent on " + link_.remote().host() + " is too old for that filter: filter by one column at a time (f), without !~", false;
    Writer w;
    w.u32(static_cast<u32>(filters.size()));
    for (const TableFilter& f : filters) w.u32(f.col).str(old && f.text.starts_with('~') ? "~ \\v" + f.tree->tests()[0].value : f.text);
    w.i64(sort.empty() ? -1 : static_cast<i64>(sort[0].col)).u8(sort.empty() || sort[0].asc).i64(keep);
    w.u32(static_cast<u32>(sort.empty() ? 0 : sort.size() - 1));
    for (size_t i = 1; i < sort.size(); ++i) w.u32(sort[i].col).u8(sort[i].asc);
    std::string a;
    if (!link_.ask(blit_wire::kTableOrder, w.b, &a, stop)) {
        *why = link_.lost();
        if (why->empty()) *why = "no connection to " + link_.remote().host();
        return false;
    }
    Reader r(a.data(), a.size());
    const bool ok = r.u8() != 0;
    *why = r.str();
    *rows = r.u64();
    *kept = r.i64();
    if (!ok || !r.ok) return false;
    link_.ordered(std::move(w.b), *rows);
    return true;
}

bool RemoteTable::sorts_by_several() const { return link_.remote().groups_tables(); }

bool RemoteTable::group_there(const std::vector<u32>& by, const std::vector<u32>& sum, std::string* csv, std::string* why, const std::stop_token& stop) const {
    if (!link_.remote().groups_tables()) return *why = "blit's agent on " + link_.remote().host() + " is too old to group a table there", false;
    Writer w;
    for (const std::vector<u32>* of : {&by, &sum}) {
        w.u32(static_cast<u32>(of->size()));
        for (const u32 c : *of) w.u32(c);
    }
    std::string a;
    if (!link_.ask(blit_wire::kTableGroup, w.b, &a, stop)) {
        *why = link_.lost();
        if (why->empty()) *why = "no connection to " + link_.remote().host();
        return false;
    }
    Reader r(a.data(), a.size());
    const bool ok = r.u8() != 0;
    *why = r.str();
    *csv = r.str();
    if (!r.ok) *why = "blit's agent on " + link_.remote().host() + " answered what cannot be read";
    return ok && r.ok;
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

}  // namespace blit
