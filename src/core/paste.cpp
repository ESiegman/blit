#include "paste.hpp"

#include <algorithm>
#include <vector>

namespace blit {

namespace {

// The lines of a text, each with its line break (the last may have none).
std::vector<std::string_view> lines_of(std::string_view text) {
    std::vector<std::string_view> out;
    for (size_t i = 0; i < text.size();) {
        const size_t e = text.find('\n', i);
        const size_t end = e == std::string_view::npos ? text.size() : e + 1;
        out.push_back(text.substr(i, end - i));
        i = end;
    }
    return out;
}

bool blank(std::string_view line) {
    return std::ranges::all_of(line, [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; });
}

// The columns a line's leading white space takes, and its bytes.
u32 lead_cols(std::string_view line, u32 tab_width, size_t* bytes) {
    u32 col = 0;
    size_t i = 0;
    for (; i < line.size() && (line[i] == ' ' || line[i] == '\t'); ++i) col = line[i] == '\t' ? (col / tab_width + 1) * tab_width : col + 1;
    if (bytes) *bytes = i;
    return col;
}

}  // namespace

std::string paste_reindent(std::string_view text, std::string_view indent, u32 tab_width) {
    tab_width = std::max<u32>(1, tab_width);
    const std::vector<std::string_view> lines = lines_of(text);
    bool tabs = indent.find('\t') != std::string_view::npos;
    const u32 want = lead_cols(indent, tab_width, nullptr);
    i64 by = 0;
    bool found = false;
    for (const std::string_view l : lines)
        if (!blank(l)) {
            by = static_cast<i64>(want) - static_cast<i64>(lead_cols(l, tab_width, nullptr));
            found = true;
            break;
        }
    if (!found) return std::string(text);
    if (indent.empty())  // (no indentation to go by: the text's own kind)
        tabs = std::ranges::any_of(lines, [&](std::string_view l) {
            size_t bytes = 0;
            (void)lead_cols(l, tab_width, &bytes);
            return !blank(l) && l.substr(0, bytes).find('\t') != std::string_view::npos;
        });
    std::string out;
    out.reserve(text.size() + lines.size() * 4);
    for (const std::string_view l : lines) {
        if (blank(l)) {
            const size_t nl = l.find_first_of("\r\n");
            out += nl == std::string_view::npos ? std::string_view() : l.substr(nl);
            continue;
        }
        size_t bytes = 0;
        const u32 cols = static_cast<u32>(std::max<i64>(0, static_cast<i64>(lead_cols(l, tab_width, &bytes)) + by));
        if (tabs) out.append(cols / tab_width, '\t').append(cols % tab_width, ' ');
        else out.append(cols, ' ');
        out += l.substr(bytes);
    }
    return out;
}

std::string paste_reindent_at(std::string_view text, std::string_view line, size_t col, u32 tab_width) {
    if (text.find('\n') == std::string_view::npos) return std::string(text);
    const std::string_view indent = line.substr(0, std::min(line.find_first_not_of(" \t"), line.size()));
    std::string moved = paste_reindent(text, indent, tab_width);
    moved.erase(0, std::min(moved.find_first_not_of(" \t"), moved.size()));
    if (col < indent.size()) moved.insert(0, indent.substr(col));
    return moved;
}

bool paste_strip_prompts(std::string* text, bool python) {
    const std::vector<std::string_view> lines = lines_of(*text);
    auto prompt = [&](std::string_view l, bool py) -> size_t {  // its length, 0: none
        if (py) {
            if (l.starts_with(">>> ") || l.starts_with("... ")) return 4;
            if (l.starts_with(">>>") || l.starts_with("...")) {
                const std::string_view rest = l.substr(3);
                if (rest.empty() || rest[0] == '\n' || rest[0] == '\r') return 3;
            }
            return 0;
        }
        return l.starts_with("$ ") ? 2 : 0;
    };
    for (const bool py : {true, false}) {
        if (py && !python) continue;
        size_t with = 0;
        bool all = true, first = true;
        for (const std::string_view l : lines) {
            if (blank(l) && !(py && prompt(l, true))) continue;
            if (!prompt(l, py)) {
                all = false;
                break;
            }
            // (Python's first line is ">>> ": "..." alone is the inside of a block, or an Ellipsis.)
            if (py && first && !l.starts_with(">>>")) {
                all = false;
                break;
            }
            first = false;
            ++with;
        }
        if (!all || with == 0 || (!py && with < 2)) continue;
        std::string out;
        out.reserve(text->size());
        for (const std::string_view l : lines) out += l.substr(prompt(l, py));
        *text = std::move(out);
        return true;
    }
    return false;
}

}  // namespace blit
