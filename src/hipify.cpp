#include "hipify.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace blit {

namespace {

// "  NAME: 12" (a section's row, or a count): its name and number.
bool row_of(std::string_view line, std::string* name, u64* n) {
    if (!line.starts_with("  ")) return false;
    const size_t colon = line.rfind(": ");
    if (colon == std::string_view::npos || colon < 3) return false;
    const std::string_view num = line.substr(colon + 2);
    if (num.empty() || num.find_first_not_of("0123456789.") != std::string_view::npos) return false;
    *name = std::string(line.substr(2, colon - 2));
    *n = std::strtoull(std::string(num).c_str(), nullptr, 10);
    return true;
}

}  // namespace

HipifyStats read_hipify_stats(std::string_view text) {
    HipifyStats s, total;
    bool have_total = false, in_total = false;
    HipifyStats* into = &s;
    HipifyStats::File* file = nullptr;
    std::string by;  // the section under way ("" for a file's counts)
    bool converted = true;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (const size_t h = line.find("[HIPIFY] info: "); h != std::string_view::npos) {
            line.remove_prefix(h + 15);
            by.clear();
            file = nullptr;
            if (line.starts_with("file '") && line.ends_with("' statistics:")) {
                in_total = false;
                into = &s;
                into->files.push_back({std::string(line.substr(6, line.size() - 6 - 13))});
                file = &into->files.back();
            } else if (line.starts_with("TOTAL statistics:")) {
                in_total = have_total = true;
                into = &total;
                into->files.push_back({});
                file = &into->files.back();
            } else if ((line.starts_with("CONVERTED refs by ") || line.starts_with("UNCONVERTED refs by ")) && line.ends_with(":")) {
                converted = line.starts_with("CONVERTED");
                const size_t b = line.find(" by ") + 4;
                by = std::string(line.substr(b, line.size() - b - 1));
            }
            continue;
        }
        std::string name;
        u64 n = 0;
        if (!row_of(line, &name, &n)) {
            if (!line.starts_with("  ")) by.clear(), file = nullptr;
            continue;
        }
        if (file && by.empty()) {
            if (name == "CONVERTED refs count") file->converted = n;
            else if (name == "UNCONVERTED refs count") file->unconverted = n;
            else if (name == "CHANGED lines of code") file->lines_changed = n;
            else if (name == "TOTAL lines of code") file->lines_total = n;
            continue;
        }
        if (by.empty()) continue;
        auto it = std::ranges::find_if(into->rows, [&](const HipifyStats::Row& r) { return r.by == by && r.name == name; });
        if (it == into->rows.end()) into->rows.push_back({by, name}), it = into->rows.end() - 1;
        (converted ? it->converted : it->unconverted) += n;
    }
    (void)in_total;
    if (have_total) s.rows = std::move(total.rows);  // (the total's own, not the files' added up again)
    return s;
}

std::string hipify_stats_text(const HipifyStats& s) {
    std::string out;
    char b[512];
    u64 conv = 0, not_conv = 0;
    for (const HipifyStats::File& f : s.files) conv += f.converted, not_conv += f.unconverted;
    // (Files that say none where the rows by API say some: the rows' count,
    // one "by" section's, so as not to say 0 over a body that says 15.)
    if (!conv && !not_conv && !s.rows.empty()) {
        const std::string by = s.rows.front().by;
        for (const HipifyStats::Row& r : s.rows)
            if (r.by == by) conv += r.converted, not_conv += r.unconverted;
    }
    auto pct = [](u64 a, u64 all) {
        if (!all) return std::string("none to convert");  // (not 100% of nothing)
        char p[32];
        std::snprintf(p, sizeof p, "%.1f%%", 100.0 * static_cast<double>(a) / static_cast<double>(all));
        return std::string(p);
    };
    std::snprintf(b, sizeof b, "HIPIFY: %llu references converted, %llu not (%s) in %zu %s\n", static_cast<unsigned long long>(conv), static_cast<unsigned long long>(not_conv),
                  pct(conv, conv + not_conv).c_str(), s.files.size(), s.files.size() == 1 ? "file" : "files");
    out += b;
    for (const HipifyStats::File& f : s.files) {
        std::snprintf(b, sizeof b, "  %s: %llu converted, %llu not (%s); %llu of %llu lines changed\n", f.name.c_str(), static_cast<unsigned long long>(f.converted),
                      static_cast<unsigned long long>(f.unconverted), pct(f.converted, f.converted + f.unconverted).c_str(), static_cast<unsigned long long>(f.lines_changed),
                      static_cast<unsigned long long>(f.lines_total));
        out += b;
    }
    size_t wide = 4;
    for (const HipifyStats::Row& r : s.rows) wide = std::max(wide, r.name.size());
    wide = std::min<size_t>(wide, 48);
    static constexpr const char* kBy[][2] = {{"API", "By API"}, {"type", "By kind"}, {"names", "By name"}};
    for (const auto& [key, title] : kBy) {
        std::vector<const HipifyStats::Row*> rows;
        for (const HipifyStats::Row& r : s.rows)
            if (r.by == key) rows.push_back(&r);
        if (rows.empty()) continue;
        // (Those not converted first, then by how many.)
        std::ranges::stable_sort(rows, [](const HipifyStats::Row* a, const HipifyStats::Row* c) {
            return a->unconverted != c->unconverted ? a->unconverted > c->unconverted : a->converted > c->converted;
        });
        std::snprintf(b, sizeof b, "\n%-*s  %9s  %13s\n", static_cast<int>(wide + 2), title, "converted", "not converted");
        out += b;
        for (const HipifyStats::Row* r : rows) {
            std::snprintf(b, sizeof b, "  %-*s  %9llu  %13s\n", static_cast<int>(wide), r->name.c_str(), static_cast<unsigned long long>(r->converted),
                          r->unconverted ? std::to_string(r->unconverted).c_str() : "");
            out += b;
        }
    }
    return out;
}

}  // namespace blit
