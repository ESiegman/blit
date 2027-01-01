#include "report.hpp"
#include "strutil.hpp"

#include <algorithm>
#include <cctype>

namespace blit {

namespace {

std::string trim(std::string_view s) { return std::string(str_trim(s, " \t\r")); }

bool all_of_chars(std::string_view s, std::string_view chars) {
    const std::string t = trim(s);
    return !t.empty() && t.find_first_not_of(chars) == std::string::npos;
}

// A line's cells between separators (| or ;), its ends left out.
std::vector<std::string> cells(std::string_view l, char sep) {
    std::vector<std::string> out;
    std::string t = trim(l);
    if (!t.empty() && t.front() == sep) t.erase(0, 1);
    if (!t.empty() && t.back() == sep) t.pop_back();
    size_t at = 0;
    while (at <= t.size()) {
        const size_t e = std::min(t.find(sep, at), t.size());
        out.push_back(trim(std::string_view(t).substr(at, e - at)));
        at = e + 1;
    }
    return out;
}

// Whether it is a number, as reports write them ("7680", "20,800", "3.5").
bool number(std::string_view s) {
    return !s.empty() && std::isdigit(static_cast<unsigned char>(s.front())) && s.find_first_not_of("0123456789.,") == std::string_view::npos;
}

// "35/ 7680     0%": what is used, what there is, and how much of it that
// is; false for any other value with a slash in it (a formula, a date, a unit).
bool used_of(std::string_view v, std::vector<std::string>* row) {
    const size_t sl = v.find('/');
    if (sl == std::string_view::npos) return false;
    const std::string used = trim(v.substr(0, sl)), rest = trim(v.substr(sl + 1));
    const size_t sp = rest.find_first_of(" \t");
    const std::string avail = rest.substr(0, sp);
    std::string pct = sp == std::string::npos ? std::string() : trim(std::string_view(rest).substr(sp));
    while (!pct.empty() && pct.back() == '%') pct.pop_back();
    if (!number(used) || !number(avail) || !(pct.empty() || number(pct))) return false;
    row->insert(row->end(), {used, avail, pct});
    return true;
}

// "Number of LUTs:  7 out of 20800 (0%)" as its four cells, else "".
bool out_of(const std::string& v, std::vector<std::string>* row) {
    const size_t o = v.find(" out of ");
    if (o == std::string::npos) return false;
    std::string used = trim(std::string_view(v).substr(0, o)), rest = trim(std::string_view(v).substr(o + 8));
    std::string avail = rest, pct;
    if (const size_t p = rest.find('('); p != std::string::npos) {
        avail = trim(std::string_view(rest).substr(0, p));
        pct = rest.substr(p + 1, rest.find(')', p) - p - 1);
        while (!pct.empty() && pct.back() == '%') pct.pop_back();
    }
    row->insert(row->end(), {used, avail, pct});
    return true;
}

}  // namespace

bool report_path(std::string_view path) {
    for (const std::string_view e : {".rpt", ".twr", ".mrp", ".summary", ".utilization", ".par", ".tws"})
        if (path.ends_with(e)) return true;
    return false;
}

Report report_read(std::string_view text) {
    Report r;
    std::vector<std::string> lines;
    for (size_t at = 0; at <= text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string l(text.substr(at, nl - at));
        if (!l.empty() && l.back() == '\r') l.pop_back();
        lines.push_back(std::move(l));
        at = nl + 1;
        if (nl == text.size()) break;
    }
    const u32 n = static_cast<u32>(lines.size());
    std::string section;  // (the latest heading)
    auto strip_info = [](const std::string& l) {  // (nextpnr's "Info: " before each line)
        return l.starts_with("Info: ") ? l.substr(6) : l;
    };
    auto add_section = [&](std::string title, u32 line, u32 depth) {
        section = title;
        r.sections.push_back({std::move(title), line, depth});
    };
    for (u32 i = 0; i < n; ++i) {
        const std::string& l = lines[i];
        const std::string t = trim(l);
        // Headings: "1. Slice Logic" / "1.1 ..." over dashes; "| Title" in a box of dashes; "=== name ===".
        if (i + 1 < n && !t.empty() && std::isdigit(static_cast<unsigned char>(t[0])) && all_of_chars(lines[i + 1], "-")) {
            size_t d = 0;
            while (d < t.size() && (std::isdigit(static_cast<unsigned char>(t[d])) || t[d] == '.')) ++d;
            if (d < t.size() && t[d] == ' ') {
                add_section(t, i, static_cast<u32>(std::count(t.begin(), t.begin() + static_cast<std::ptrdiff_t>(d), '.') - (t[d - 1] == '.' ? 1 : 0)));
                ++i;
                continue;
            }
        }
        if (i > 0 && i + 1 < n && t.starts_with("| ") && all_of_chars(lines[i - 1], "-") && trim(lines[i + 1]).starts_with("| -")) {
            add_section(trim(std::string_view(t).substr(2)), i, 0);
            ++i;
            continue;
        }
        // (a heading underlined: "Design Summary" over "--------------")
        if (i + 1 < n && !t.empty() && t.size() <= 80 && !t.starts_with("|") && !all_of_chars(t, "-=") && all_of_chars(lines[i + 1], "-=") &&
            trim(lines[i + 1]).size() + 2 >= t.size() && trim(lines[i + 1]).size() <= t.size() + 2) {
            add_section(t, i, 0);
            ++i;
            continue;
        }
        if (t.starts_with("=== ") && t.ends_with(" ===")) {
            add_section(t.substr(4, t.size() - 8), i, 0);
            continue;
        }
        // A boxed table: +---+ borders, | (or Quartus's ;) between cells.
        if ((t.starts_with("+-") || t.starts_with("+=")) && i + 1 < n && (trim(lines[i + 1]).starts_with("|") || trim(lines[i + 1]).starts_with(";"))) {
            const char sep = trim(lines[i + 1]).front();
            ReportTable tab;
            tab.name = section;
            tab.first = i;
            u32 j = i + 1, borders = 1;
            for (; j < n; ++j) {
                const std::string u = trim(lines[j]);
                if (u.starts_with("+")) {
                    ++borders;
                    continue;
                }
                if (u.empty() || u.front() != sep) break;
                std::vector<std::string> c = cells(u, sep);
                // (Titles have a border under them. A table with none under
                // its first row has no titles: Vivado's power summary.)
                if (tab.header.empty() && borders == 1 && tab.rows.empty() && j + 1 < n && trim(lines[j + 1]).starts_with("+")) tab.header = std::move(c);
                else tab.rows.push_back(std::move(c)), tab.lines.push_back(j);
            }
            tab.last = j - 1;
            if (tab.header.empty() && !tab.rows.empty()) {
                if (tab.rows.front().size() == 2) tab.header = {"name", "value"};
                else tab.header.resize(tab.rows.front().size());
            }
            if (!tab.header.empty()) r.tables.push_back(std::move(tab));
            i = j - 1;
            continue;
        }
        // Columns set out under a row of dashes: a header line, then "------  -----" (each column's extent).
        if (i + 1 < n && !t.empty() && !all_of_chars(t, "-") && all_of_chars(lines[i + 1], "- ") && trim(lines[i + 1]).find(' ') != std::string::npos) {
            const std::string& dash = lines[i + 1];
            std::vector<std::pair<size_t, size_t>> cols;
            for (size_t c = 0; c < dash.size();) {
                if (dash[c] != '-') {
                    ++c;
                    continue;
                }
                size_t e = c;
                while (e < dash.size() && dash[e] == '-') ++e;
                cols.push_back({c, e});
                c = e;
            }
            auto cut = [&](const std::string& row) {
                std::vector<std::string> out;
                for (size_t k = 0; k < cols.size(); ++k) {
                    const size_t a = cols[k].first, b = k + 1 < cols.size() ? cols[k + 1].first : std::string::npos;
                    out.push_back(a < row.size() ? trim(std::string_view(row).substr(a, b == std::string::npos ? std::string::npos : b - a)) : std::string());
                }
                return out;
            };
            ReportTable tab;
            tab.name = section;
            tab.first = i;
            tab.header = cut(l);
            // (a header of two lines: the one above, where it is set over the same columns)
            if (i > 0 && !trim(lines[i - 1]).empty() && !all_of_chars(lines[i - 1], "-|") && !trim(lines[i - 1]).starts_with("|")) {
                const std::vector<std::string> above = cut(lines[i - 1]);
                for (size_t k = 0; k < tab.header.size(); ++k)
                    if (!above[k].empty()) tab.header[k] = above[k] + " " + tab.header[k];
                tab.first = i - 1;
            }
            u32 j = i + 2;
            for (; j < n && !trim(lines[j]).empty(); ++j) tab.rows.push_back(cut(lines[j])), tab.lines.push_back(j);
            tab.last = j - 1;
            if (cols.size() >= 2 && !tab.rows.empty()) r.tables.push_back(std::move(tab));
            i = j - 1;
            continue;
        }
        // The heading block, "| Key : Value"; and blocks of "Key : Value" lines (Vivado's settings, a .mrp's summary, yosys's counts, nextpnr's utilisation).
        auto kv = [&](const std::string& raw, std::string* k, std::string* v) {
            std::string u = trim(strip_info(raw));
            if (u.starts_with("| ")) u = trim(std::string_view(u).substr(2));
            const size_t c = u.find(':');
            if (c == std::string::npos || c == 0 || c + 1 >= u.size()) return false;
            if (u.find("://") == c) return false;  // (an address)
            *k = trim(std::string_view(u).substr(0, c));
            *v = trim(std::string_view(u).substr(c + 1));
            // (a key is a few words, not a sentence; a value something after it)
            return !k->empty() && !v->empty() && k->size() <= 60 && std::ranges::count(*k, ' ') <= 8 && !k->ends_with('.');
        };
        std::string k, v;
        if (kv(l, &k, &v)) {
            ReportTable tab;
            tab.first = i;
            bool util = false;  // ("used/ total pct%": nextpnr's)
            u32 j = i;
            for (; j < n && kv(lines[j], &k, &v); ++j) {
                std::vector<std::string> row{k};
                if (out_of(v, &row) || used_of(v, &row)) {
                    util = true;
                } else {
                    row.push_back(v);
                }
                tab.rows.push_back(std::move(row));
                tab.lines.push_back(j);
            }
            tab.last = j - 1;
            if (tab.rows.size() >= 2) {
                tab.header = util ? std::vector<std::string>{"name", "used", "available", "%"} : std::vector<std::string>{"name", "value"};
                for (auto& row : tab.rows) row.resize(tab.header.size());
                // (named by its section, else by the line above it: "Device utilisation:", "Design Summary")
                std::string above = i > 0 ? trim(strip_info(lines[i - 1])) : std::string();
                if (above.ends_with(':')) above.pop_back();
                tab.name = !above.empty() && !all_of_chars(above, "-|") ? (section.empty() ? above : section + ": " + above) : section;
                if (tab.name.empty()) tab.name = "Summary";
                r.tables.push_back(std::move(tab));
            }
            i = j - 1;
            continue;
        }
        // yosys's cells under its counts: "     $_DFF_P_    4" (a name, a number) after "Number of cells:".
        if (!t.empty() && (t.starts_with("$") || t.starts_with("SB_") || t.starts_with("LUT") || t.starts_with("FD")) && i > 0) {
            ReportTable tab;
            tab.name = (section.empty() ? std::string() : section + ": ") + "cells";
            tab.first = i;
            tab.header = {"cell", "count"};
            u32 j = i;
            for (; j < n; ++j) {
                const std::string u = trim(lines[j]);
                const size_t sp = u.find_last_of(" \t");
                if (u.empty() || sp == std::string::npos || !std::isdigit(static_cast<unsigned char>(u.back()))) break;
                tab.rows.push_back({trim(std::string_view(u).substr(0, sp)), trim(std::string_view(u).substr(sp + 1))});
                tab.lines.push_back(j);
            }
            tab.last = j - 1;
            if (tab.rows.size() >= 2) {
                r.tables.push_back(std::move(tab));
                i = j - 1;
            }
        }
    }
    return r;
}

}  // namespace blit
