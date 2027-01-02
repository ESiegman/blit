// A table's view as it is kept (tablekept.hpp).
#include "tablekept.hpp"

#include <algorithm>

#include "json.hpp"

namespace blit {

namespace {

constexpr i64 kVersion = 1;

// A column by its name, and which of those of that name it is where there
// are several (from 0, written when it is not the first).
void write_col(json::Writer& j, const std::vector<TableColumn>& cols, u32 col) {
    j.member("col", cols[col].name);
    const auto nth = std::ranges::count(cols.begin(), cols.begin() + col, cols[col].name, &TableColumn::name);
    if (nth) j.member("nth", static_cast<i64>(nth));
}

bool read_col(const std::vector<TableColumn>& cols, json::Value v, u32* out) {
    i64 nth = v["nth"].integer();
    for (u32 c = 0; c < cols.size(); ++c)
        if (cols[c].name == v["col"].str() && nth-- == 0) return *out = c, true;
    return false;
}

}  // namespace

bool TableKept::plain() const {
    return sort.empty() && std::ranges::none_of(filters, [](const TableFilter& f) { return !f.kept; }) && std::ranges::find(hidden, true) == hidden.end();
}

std::string table_kept_json(const std::vector<TableColumn>& cols, const TableKept& k) {
    if (k.plain()) return {};
    json::Writer j;
    j.begin_object();
    j.member("version", kVersion);
    j.key("sort").begin_array();
    for (const TableSortKey& s : k.sort) {
        if (s.col >= cols.size()) continue;
        j.begin_object();
        write_col(j, cols, s.col);
        if (!s.asc) j.member("down", true);
        j.end_object();
    }
    j.end_array();
    j.key("filters").begin_array();
    for (const TableFilter& f : k.filters) {
        if (f.kept || (f.col != TableFilter::kRows && f.col >= cols.size())) continue;
        j.begin_object();
        if (f.col != TableFilter::kRows) write_col(j, cols, f.col);  // (none: of whole rows)
        j.member("is", f.text);
        j.end_object();
    }
    j.end_array();
    j.key("hidden").begin_array();
    for (u32 c = 0; c < cols.size() && c < k.hidden.size(); ++c) {
        if (!k.hidden[c]) continue;
        j.begin_object();
        write_col(j, cols, c);
        j.end_object();
    }
    j.end_array();
    j.end_object();
    return std::move(j.out);
}

bool table_kept_parse(const TableSource& src, std::string_view text, TableKept* out, std::vector<std::string>* lost) {
    *out = {};
    lost->clear();
    const std::vector<TableColumn>& cols = src.columns();
    out->hidden.assign(cols.size(), false);
    json::Doc doc;
    if (!doc.parse(std::string(text)) || !doc.root().is_object()) return false;
    const json::Value root = doc.root();
    if (const i64 version = root["version"].integer(); version < 1 || version > kVersion) return false;
    const auto leave = [&](std::string what) {
        if (std::ranges::find(*lost, what) == lost->end()) lost->push_back(std::move(what));
    };
    for (const json::Value s : root["sort"]) {
        u32 col = 0;
        if (!read_col(cols, s, &col)) leave(std::string(s["col"].str()));
        else if (std::ranges::find(out->sort, col, &TableSortKey::col) == out->sort.end() && (out->sort.empty() || src.sorts_by_several())) out->sort.push_back({col, !s["down"].boolean()});
    }
    for (const json::Value f : root["filters"]) {
        const std::string is(f["is"].str());
        const bool rows = !f["col"].exists();
        TableFilter made;
        std::string why;
        u32 col = 0;
        if (!rows && !read_col(cols, f, &col)) leave(std::string(f["col"].str()));
        else if (rows ? src.filter_read(is, &made, &why) : TableFilter::parse(col, is, &made, &why)) out->filters.push_back(std::move(made));
        else leave(rows ? is : std::string(f["col"].str()) + " " + is);
    }
    for (const json::Value h : root["hidden"]) {
        u32 col = 0;
        if (read_col(cols, h, &col)) out->hidden[col] = true;
        else leave(std::string(h["col"].str()));
    }
    if (!cols.empty() && std::ranges::find(out->hidden, false) == out->hidden.end()) out->hidden.assign(cols.size(), false);  // (those on show are gone: none is left hidden)
    return true;
}

}  // namespace blit
