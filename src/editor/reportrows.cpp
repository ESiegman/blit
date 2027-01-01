#include "reportrows.hpp"

#include <string_view>

#include "strutil.hpp"

namespace blit {

namespace {

// How a report writes that there is no value.
bool missing(std::string_view s) { return s.empty() || s == "-" || s == "--" || s == "---" || s == "NA" || s == "N/A" || s == "n/a"; }

ColType type_of(const ReportTable& t, size_t col) {
    bool any = false, whole = true;
    for (const std::vector<std::string>& r : t.rows) {
        std::string_view s = col < r.size() ? str_trim(r[col], " \t") : std::string_view();
        if (missing(s)) continue;
        if (s.starts_with('<')) s.remove_prefix(1), whole = false;  // ("<0.01": too little to say)
        if (!cell_number(s, nullptr)) return ColType::kText;
        any = true;
        whole = whole && s.find_first_not_of("+-0123456789") == std::string_view::npos;
    }
    return !any ? ColType::kText : whole ? ColType::kInt : ColType::kFloat;
}

}  // namespace

TableRows rows_of(const ReportTable& t, std::string title) {
    TableRows out;
    out.title = std::move(title);
    for (size_t k = 0; k < t.header.size(); ++k) out.columns.push_back({t.header[k].empty() ? "column " + std::to_string(k + 1) : t.header[k], type_of(t, k), 0});
    out.rows.reserve(t.rows.size());
    for (const std::vector<std::string>& r : t.rows) out.rows.push_back({out.rows.size(), r});
    out.sort = rows_first_sort(out.columns);
    return out;
}

TableSort rows_first_sort(const std::vector<TableColumn>& columns) {
    static constexpr struct {
        std::string_view word;
        bool least;
    } kFirst[] = {{"wns", true}, {"slack", true}, {"%", false}, {"latency", false}, {"count", false}, {"fanout", false}, {"total", false}, {"used", false}};
    for (const auto& f : kFirst)
        for (u32 c = 0; c < columns.size(); ++c)
            if (columns[c].type != ColType::kText && str_lower(columns[c].name).find(f.word) != std::string::npos) return {{c, f.least}};
    return {};
}

}  // namespace blit
