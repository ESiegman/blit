// A DataFrame in a notebook's kernel, as a table (kerneltable.hpp).
#include "kerneltable.hpp"

#include <cmath>
#include <cstdio>

#include "json.hpp"

namespace blit {

KernelTable::KernelTable(Kernel::Ask ask, u64 grid, std::vector<TableColumn> cols, u64 rows, std::function<void()> told, const std::stop_token& stop)
    : BlockTable(std::move(told)), ask_(std::move(ask)), grid_(grid) {
    begin(std::move(cols), rows, stop);
}

KernelTable::~KernelTable() {
    end();
    std::string a;
    ask_("\"op\":\"table_close\",\"of\":" + std::to_string(grid_), &a, 0, {});
}

std::string KernelTable::of() const { return "\"of\":" + std::to_string(grid_) + ",\"order\":" + std::to_string(order_); }

bool KernelTable::ask_rows(u64 start, u64 count, Block* out, const std::function<bool()>& /*some*/, const std::stop_token& stop) const {
    std::string a;
    if (!ask_("\"op\":\"table_rows\"," + of() + ",\"start\":" + std::to_string(start) + ",\"count\":" + std::to_string(count), &a, kWaitMs, stop)) return false;
    json::Doc doc;
    if (!doc.parse(std::move(a)) || !doc.root()["ok"].boolean()) return false;
    for (const json::Value n : doc.root()["numbers"]) out->numbers.push_back(static_cast<u64>(n.integer()));
    for (const json::Value r : doc.root()["rows"]) {
        std::vector<std::string>& cells = out->rows.emplace_back();
        for (const json::Value c : r) cells.emplace_back(c.str());
    }
    return true;
}

bool KernelTable::ask_order(const std::vector<TableFilter>& filters, i64 col, bool asc, i64 keep, i64* kept, u64* rows, std::string* why, const std::stop_token& stop) {
    static const char* const ops[] = {"gt", "ge", "lt", "le", "eq", "ne", "match", "null", "notnull"};
    const u64 order = ++asked_;
    std::string q = "\"op\":\"table_order\",\"of\":" + std::to_string(grid_) + ",\"order\":" + std::to_string(order) + ",\"was\":" + std::to_string(order_) + ",\"col\":" + std::to_string(col) + ",\"asc\":" + (asc ? "true" : "false") +
                    ",\"keep\":" + std::to_string(keep) + ",\"filters\":[";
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
    *rows = static_cast<u64>(v["rows"].integer());
    order_ = order;
    return true;
}

i64 KernelTable::find_there(u64 from, std::string_view needle, i64 col, bool forward, const std::stop_token& stop) const {
    std::string q = "\"op\":\"table_find\"," + of() + ",\"from\":" + std::to_string(from) + ",\"col\":" + std::to_string(col) +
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
    if (!ask_("\"op\":\"table_stats\"," + of() + ",\"col\":" + std::to_string(col), &a, kWaitMs, stop)) return s;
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

}  // namespace blit
