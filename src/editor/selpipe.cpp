// What "Pipe the selection to…" reads from the text selected (selpipe.hpp):
// its numbers as columns, its hex bytes, a struct laid over them.
#include "selpipe.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <limits>
#include <unordered_map>

#include "csv.hpp"
#include "hexrows.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

std::string_view unquote(std::string_view s) {
    s = trim(s);
    if (s.size() >= 2 && (s.front() == '"' || s.front() == '\'') && s.back() == s.front()) s = trim(s.substr(1, s.size() - 2));
    return s;
}

// Past a cell in double quotes that starts at `at` ("" in it is one quote);
// `at` itself if none starts there, or it is not closed.
size_t past_quoted(std::string_view line, size_t at) {
    if (at >= line.size() || line[at] != '"') return at;
    for (size_t i = at + 1; i < line.size(); ++i) {
        if (line[i] != '"') continue;
        if (i + 1 >= line.size() || line[i + 1] != '"') return i + 1;
        ++i;
    }
    return at;
}

// The first `delim` after the cell that starts at `at`; npos if it is the last.
size_t cell_end(std::string_view line, size_t at, char delim) {
    size_t q = at;
    while (q < line.size() && line[q] == ' ') ++q;
    const size_t past = past_quoted(line, q);
    return line.find(delim, past > q ? past : at);
}

// A cell's words, for a column's name.
std::string cell_name(std::string_view cell) {
    std::string name(unquote(cell));
    if (trim(cell).starts_with('"'))
        for (size_t at = 0; (at = name.find("\"\"", at)) != std::string::npos; ++at) name.erase(at, 1);
    return name;
}

// Whether a cell's commas can only be thousands' ("1,234", "12,345,678.9"),
// or could not be ("1,5", "0,125").
bool thousands(std::string_view s) {
    if (s.starts_with('-') || s.starts_with('+')) s.remove_prefix(1);
    const size_t dot = std::min(s.find('.'), s.size());
    size_t digits = 0, groups = 0;
    for (size_t i = 0; i < dot; ++i) {
        if (s[i] == ',') {
            if (groups ? digits != 3 : digits < 1 || digits > 3 || s[0] == '0') return false;
            ++groups, digits = 0;
        } else {
            ++digits;
        }
    }
    return groups > 0 && digits == 3;
}

// A number written with commas, where they are not what is between the cells.
bool comma_number(std::string_view cell, bool decimal, double* out) {
    std::string s(unquote(cell));
    if (s.find(',') == std::string::npos) return false;
    if (decimal) {
        if (std::ranges::count(s, ',') != 1 || s.find('.') != std::string::npos) return false;
        s[s.find(',')] = '.';
    } else {
        if (!thousands(s)) return false;
        std::erase(s, ',');
    }
    return pipe_number(s, out);
}

std::vector<std::string_view> cells_of(std::string_view line, char delim) {
    std::vector<std::string_view> out;
    if (delim == ' ') {
        size_t i = 0;
        while (i < line.size()) {
            while (i < line.size() && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r')) ++i;
            const size_t from = i;
            i = past_quoted(line, i);
            while (i < line.size() && line[i] != ' ' && line[i] != '\t' && line[i] != '\r') ++i;
            if (i > from) out.push_back(line.substr(from, i - from));
        }
        return out;
    }
    for (size_t at = 0;;) {
        const size_t e = cell_end(line, at, delim);
        out.push_back(line.substr(at, e == std::string_view::npos ? std::string_view::npos : e - at));
        if (e == std::string_view::npos) break;
        at = e + 1;
    }
    return out;
}

int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

}  // namespace

bool pipe_number(std::string_view cell, double* out) {
    std::string_view s = unquote(cell);
    if (s.empty()) return false;
    bool neg = false;
    std::string_view body = s;
    if (body.front() == '+' || body.front() == '-') neg = body.front() == '-', body.remove_prefix(1);
    if (body.size() > 2 && body[0] == '0' && (body[1] == 'x' || body[1] == 'X')) {
        u64 v = 0;
        const auto [p, ec] = std::from_chars(body.data() + 2, body.data() + body.size(), v, 16);
        if (ec != std::errc() || p != body.data() + body.size()) return false;
        *out = neg ? -static_cast<double>(v) : static_cast<double>(v);
        return true;
    }
    if (body.empty() || !(std::isdigit(static_cast<unsigned char>(body.front())) || body.front() == '.')) return false;  // (no nan, no inf)
    double v = 0;
    const auto [p, ec] = std::from_chars(body.data(), body.data() + body.size(), v);
    if (ec != std::errc() || p != body.data() + body.size()) return false;
    *out = neg ? -v : v;
    return true;
}

bool pipe_numbers(std::string_view text, PipeNumbers* out, std::string* why, const std::stop_token& stop) {
    *out = {};
    std::vector<std::string_view> lines;
    for (const std::string_view l : str_split(text, '\n'))
        if (!trim(l).empty()) lines.push_back(trim(l));
    if (lines.empty()) {
        if (why) *why = "the selection is empty";
        return false;
    }
    // The delimiter most lines have (at least half of them), else spaces.
    // (Of two that as many have, the comma last: it is in the numbers then, "1,5;2,5".)
    char delim = ' ';
    size_t best = 0;
    for (const char d : {'\t', ';', ','}) {
        const size_t n = static_cast<size_t>(std::ranges::count_if(lines, [d](std::string_view l) { return cell_end(l, 0, d) != std::string_view::npos; }));
        if (n > best && n * 2 >= lines.size()) best = n, delim = d;
    }
    // Commas in the cells, then: decimal ones, unless every number apart by tabs has them where thousands go.
    bool decimal = delim == ';';
    if (delim == '\t')
        for (const std::string_view l : lines) {
            for (const std::string_view c : cells_of(l, delim))
                if (double v = 0; comma_number(c, true, &v) && !thousands(unquote(c))) decimal = true;
            if (decimal) break;
        }
    const double nan = std::numeric_limits<double>::quiet_NaN();
    std::vector<std::string> header;
    std::unordered_map<std::string, size_t> keys;
    bool named = false;
    auto column = [&](const std::string& key, const std::string& name) {
        const auto [it, fresh] = keys.try_emplace(key, keys.size());
        if (fresh) out->names.push_back(name);
        return it->second;
    };
    constexpr size_t kMostCells = 64u << 20;
    for (size_t read = 0; const std::string_view line : lines) {
        if (++read % 4096 == 0 && stop.stop_requested()) {
            if (why) *why = "stopped";
            return false;
        }
        const std::vector<std::string_view> cells = cells_of(line, delim);
        std::vector<std::pair<size_t, double>> got;
        for (size_t k = 0; k < cells.size(); ++k) {
            double v = 0;
            if (pipe_number(cells[k], &v) || (delim != ',' && comma_number(cells[k], decimal, &v))) {
                const std::string name = k < header.size() && !header[k].empty() ? header[k] : "column " + std::to_string(k + 1);
                got.emplace_back(column("#" + std::to_string(k), name), v);
                continue;
            }
            const std::string_view c = unquote(cells[k]);
            const size_t eq = c.find_first_of("=:");
            if (eq == std::string_view::npos || eq == 0) continue;
            const std::string name(trim(c.substr(0, eq)));
            if (double nv = 0; !pipe_number(name, &nv) && pipe_number(c.substr(eq + 1), &v)) {
                got.emplace_back(column("=" + name, name), v);
                named = true;
            }
        }
        if (got.empty()) {
            if (out->rows.empty()) {  // (words before the numbers: the columns' names)
                header.clear();
                for (const std::string_view c : cells) header.push_back(cell_name(c));
            }
            continue;
        }
        std::vector<double> row(keys.size(), nan);
        for (const auto& [col, v] : got) row[col] = v;
        out->rows.push_back(std::move(row));
    }
    if (out->rows.empty()) {
        if (why) *why = "no numbers in the selection";
        return false;
    }
    if (out->names.size() > kMostCells / out->rows.size()) {
        if (why) *why = std::to_string(out->rows.size()) + " rows of " + std::to_string(out->names.size()) + " differently named numbers are too many to plot";
        return false;
    }
    for (std::vector<double>& r : out->rows) r.resize(keys.size(), nan);  // (those before a column's first number)
    if (out->rows.size() == 1 && out->names.size() > 1 && header.empty() && !named) {  // (one line of them: a column)
        PipeNumbers col;
        col.names = {"value"};
        for (const double v : out->rows[0]) col.rows.push_back({v});
        *out = std::move(col);
    }
    return true;
}

std::string pipe_numbers_csv(const PipeNumbers& n) {
    std::string out;
    for (size_t i = 0; i < n.names.size(); ++i) {
        if (i) out += ',';
        std::string name = n.names[i];
        std::ranges::replace(name, '\n', ' ');
        out += csv_field(name);
    }
    out += '\n';
    for (const std::vector<double>& r : n.rows) {
        for (size_t i = 0; i < r.size(); ++i) {
            if (i) out += ',';
            if (std::isnan(r[i])) continue;
            char b[40];
            const auto [end, ec] = std::to_chars(b, b + sizeof b, r[i]);  // (the shortest that reads back the same)
            if (ec == std::errc()) out.append(b, end);
        }
        out += '\n';
    }
    return out;
}

bool pipe_hex_bytes(std::string_view text, std::string* bytes, std::string* why) {
    bytes->clear();
    // A hex view's rows (an offset, the bytes, "|" and what they read as).
    if (text.find('|') != std::string_view::npos) {
        std::string rows(text);
        while (!rows.empty() && (rows.back() == '\n' || rows.back() == '\r')) rows.pop_back();
        if (hex_parse(rows, bytes, why) && !bytes->empty()) return true;
        bytes->clear();
    }
    // A C array's: what is between its braces.
    if (const size_t open = text.find('{'); open != std::string_view::npos) {
        const size_t close = text.rfind('}');
        text = text.substr(open + 1, close == std::string_view::npos || close < open ? std::string_view::npos : close - open - 1);
    }
    std::string word;
    auto take = [&]() {
        if (word.empty()) return true;
        const std::string orig = word;
        std::string w = word;
        word.clear();
        bool prefixed = false;
        if (w.size() > 2 && w[0] == '0' && (w[1] == 'x' || w[1] == 'X')) w.erase(0, 2), prefixed = true;
        else if (w.size() > 2 && w[0] == '\\' && (w[1] == 'x' || w[1] == 'X')) w.erase(0, 2), prefixed = true;
        else if (w.size() > 1 && (w.back() == 'h' || w.back() == 'H')) w.pop_back(), prefixed = true;
        for (const char c : w)
            if (hexval(c) < 0) {
                if (why) *why = "\"" + orig + "\" is not hex";
                return false;
            }
        if (w.empty()) {
            if (why) *why = "a 0x with no digits";
            return false;
        }
        if (w.size() % 2) {
            if (!prefixed && w.size() > 1) {
                if (why) *why = "\"" + orig + "\" has an odd number of hex digits";
                return false;
            }
            w.insert(w.begin(), '0');
        }
        for (size_t i = 0; i < w.size(); i += 2) *bytes += static_cast<char>(hexval(w[i]) * 16 + hexval(w[i + 1]));
        return true;
    };
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ',' || c == ';' || c == '[' || c == ']' || c == '(' || c == ')' || c == '{' || c == '}') {
            if (!take()) return false;
            continue;
        }
        if (c == '\\' && !word.empty() && i + 1 < text.size() && (text[i + 1] == 'x' || text[i + 1] == 'X')) {  // ("\xde\xad": a byte each)
            if (!take()) return false;
        }
        word += c;
    }
    if (!take()) return false;
    if (bytes->empty()) {
        if (why) *why = "no hex bytes in the selection";
        return false;
    }
    return true;
}

std::string pipe_struct_text(const StructLayout& s, std::string_view bytes) {
    std::string text;
    char head[200];
    std::snprintf(head, sizeof head, "%s (%s) over %zu bytes selected\n", s.name.empty() ? "struct" : ("struct " + s.name).c_str(), s.said().c_str(), bytes.size());
    text += head;
    size_t name_w = 4, type_w = 4;
    for (const StructField& f : s.fields) name_w = std::max(name_w, f.name.size()), type_w = std::max(type_w, f.type.size());
    for (const StructField& f : s.fields) {
        const u64 len = static_cast<u64>(f.size) * f.count;
        std::snprintf(head, sizeof head, "+0x%04llx  %-*s  %-*s  ", static_cast<unsigned long long>(f.offset), static_cast<int>(type_w), f.type.c_str(), static_cast<int>(name_w), f.name.c_str());
        std::string line = head;
        if (f.offset + len > bytes.size()) line += "(past the end of the bytes)";
        else line += struct_value(f, reinterpret_cast<const u8*>(bytes.data()) + f.offset, s.big_endian);
        text += line + "\n";
    }
    if (s.size < bytes.size()) text += "(" + std::to_string(bytes.size() - s.size) + " bytes after it)\n";
    return text;
}

}  // namespace blit
