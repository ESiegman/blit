// A DataFrame in a notebook's kernel, as a table (kerneltable.hpp).
#include "kerneltable.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "fieldfilter.hpp"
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

namespace {

// A filter's tree as the kernel's side reads it (kerneldatapy.cpp's and
// kerneldatar.cpp's passes): a test, {"col", "op", "value"...}, or {"op":
// "and", "or" or "not", "of": [...]}.
void put_filter(const FieldFilter& f, int at, std::string* q) {
    const FieldFilter::Node& n = f.nodes()[static_cast<size_t>(at)];
    const auto test = [&](const FieldFilter::Node& of) { return of.op == FieldFilter::kTest ? &f.tests()[static_cast<size_t>(of.a)] : nullptr; };
    const FilterTest* t = test(n);
    bool no = false;
    if (n.op == FieldFilter::kNot)  // (!= and !null: in one, as a kernel kept from an older blit knows them)
        if (const FilterTest* of = test(f.nodes()[static_cast<size_t>(n.a)]); of && of->level < 0 && (of->op == FilterTest::kEq || of->op == FilterTest::kNull)) t = of, no = true;
    if (!t) {
        *q += std::string("{\"op\":\"") + (n.op == FieldFilter::kAnd ? "and" : n.op == FieldFilter::kOr ? "or" : "not") + "\",\"of\":[";
        put_filter(f, n.a, q);
        if (n.b >= 0) *q += ",", put_filter(f, n.b, q);
        *q += "]}";
        return;
    }
    static constexpr const char* kOps[] = {"text", "notnull", "null", "eq", "lt", "le", "gt", "ge", "match", "has"};  // (FilterTest::Op's)
    const bool level = t->level >= 0;
    *q += "{\"col\":" + std::to_string(t->field) + ",\"op\":\"" + (level ? "in" : no ? t->op == FilterTest::kEq ? "ne" : "notnull" : kOps[t->op]) + "\",\"numeric\":" + (t->numeric ? "true" : "false") + ",\"num\":";
    char num[40];
    std::snprintf(num, sizeof num, "%.17g", t->num.v);
    *q += std::isfinite(t->num.v) ? num : t->num.v > 0 ? "1e999" : "-1e999";  // (Python reads those as the infinities; a whole number's last digits are in value)
    *q += ",\"value\":";
    json::quote(*q, t->op == FilterTest::kMatch ? regex_filter_elsewhere(t->value) : t->value);
    if (t->quoted) *q += ",\"literal\":true";
    if (level) {
        *q += ",\"values\":[";
        const std::vector<std::string> words = filter_level_words(*t);
        for (size_t i = 0; i < words.size(); ++i) *q += (i ? ",\"" : "\"") + words[i] + "\"";
        *q += "]";
    }
    *q += "}";
}

}  // namespace

bool KernelTable::ask_order(const std::vector<TableFilter>& filters, const TableSort& sort, i64 keep, i64* kept, u64* rows, std::string* why, const std::stop_token& stop) {
    const u64 order = ++asked_;
    std::string q = "\"op\":\"table_order\",\"of\":" + std::to_string(grid_) + ",\"order\":" + std::to_string(order) + ",\"was\":" + std::to_string(order_) + ",\"keep\":" + std::to_string(keep) + ",\"sort\":[";
    for (size_t i = 0; i < sort.size(); ++i) q += (i ? ",[" : "[") + std::to_string(sort[i].col) + (sort[i].asc ? ",true]" : ",false]");
    // (The first alone too: a kernel kept from an older blit knows no other.)
    q += "],\"col\":" + std::to_string(sort.empty() ? -1 : static_cast<i64>(sort[0].col)) + ",\"asc\":" + (sort.empty() || sort[0].asc ? "true" : "false") + ",\"filters\":[";
    for (size_t i = 0; i < filters.size(); ++i) q += i ? "," : "", put_filter(*filters[i].tree, filters[i].tree->root(), &q);
    q += "]";
    std::string a;
    if (!ask_(q, &a, kWaitMs, stop)) return *why = "the kernel did not answer (it has stopped, or is still running a cell)", false;
    json::Doc doc;
    if (!doc.parse(std::move(a))) return *why = "the kernel answered what cannot be read", false;
    const json::Value v = doc.root();
    if (!v["ok"].boolean()) {
        *why = std::string(v["error"].str());
        if (why->starts_with("KeyError") && std::ranges::any_of(filters, [](const TableFilter& f) { return f.col == TableFilter::kRows; })) *why = "the kernel was started by an older blit: restart it to filter by several columns";
        return false;
    }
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

bool KernelTable::group_there(const std::vector<u32>& by, const std::vector<u32>& sum, std::string* csv, std::string* why, const std::stop_token& stop) const {
    std::string q = "\"op\":\"table_group\"," + of() + ",\"most\":" + std::to_string(kTableGroupsMost);
    TableGroups g;
    const auto say = [&](const char* name, const std::vector<u32>& of, std::vector<std::string>* names) {
        q += std::string(",\"") + name + "\":[";
        for (size_t i = 0; i < of.size(); ++i) {
            q += (i ? "," : "") + std::to_string(of[i]);
            names->push_back(of[i] < columns().size() ? columns()[of[i]].name : std::string());
        }
        q += "]";
    };
    say("by", by, &g.by), say("sum", sum, &g.sums);
    std::string a;
    if (!ask_(q, &a, kWaitMs, stop)) return *why = "the kernel did not answer (it has stopped, or is still running a cell)", false;
    json::Doc doc;
    if (!doc.parse(std::move(a))) return *why = "the kernel answered what cannot be read", false;
    const json::Value v = doc.root();
    if (!v["ok"].boolean()) return *why = std::string(v["error"].str()), false;
    if (v["many"].boolean()) return *why = table_groups_too_many(), false;
    if (!v["groups"].is_array()) return *why = "the kernel was started by an older blit: restart it to group its rows", false;
    for (const json::Value one : v["groups"]) {  // [the values, how many rows, the sums]
        TableGroups::Group& to = g.groups.emplace_back();
        int part = 0;
        for (const json::Value p : one) {
            if (part == 1) to.rows = static_cast<u64>(p.integer());
            else
                for (const json::Value s : p) (part ? to.sums : to.values).emplace_back(s.str());
            ++part;
        }
        if (to.values.size() != by.size() || to.sums.size() != sum.size()) return *why = "the kernel answered what cannot be read", false;
    }
    return *csv = table_groups_csv(std::move(g)), true;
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
