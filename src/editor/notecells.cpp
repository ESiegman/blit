// A Markdown file's cells as code (notecells.hpp).
#include "notecells.hpp"

#include <algorithm>

#include "notemd.hpp"

namespace blit {

namespace {

size_t line_start(std::string_view text, u32 line) {
    size_t at = 0;
    for (u32 i = 0; i < line; ++i) {
        const size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) return text.size();
        at = nl + 1;
    }
    return at;
}

}  // namespace

std::vector<LspCell> note_code_cells(std::string_view text, const std::function<std::string(const std::string& name)>& language) {
    std::vector<LspCell> out;
    for (const NoteCell& c : note_read(text).cells) {
        if (c.lang.empty() || c.output()) continue;
        std::string name = language(c.lang);
        if (!name.empty()) out.push_back({std::move(name), c.line + 1, note_cell_cuts(text, c)});
    }
    return out;
}

std::string cell_code(std::string_view text, const LspCell& cell) {
    std::string out;
    size_t at = line_start(text, cell.line);
    for (const u32 cut : cell.cut) {
        const size_t nl = text.find('\n', at), end = std::min(nl, text.size());
        out += text.substr(std::min<size_t>(at + cut, end), end - std::min<size_t>(at + cut, end));
        if (nl == std::string_view::npos) break;
        out += '\n';
        at = nl + 1;
    }
    return out;
}

bool cell_replaced(std::string_view text, const LspCell& cell, std::string_view code, CellChange* out) {
    if (cell.cut.empty()) return false;
    const size_t from = line_start(text, cell.line);
    size_t to = from;
    for (size_t i = 0; i < cell.cut.size() && to < text.size(); ++i) to = std::min(text.find('\n', to), text.size() - 1) + 1;
    const std::string_view was = text.substr(from, to - from);
    // (What is in front of the first line with code: an empty line of a quote or a list may have less.)
    std::string_view front;
    for (size_t i = 0, at = 0; i < cell.cut.size() && at < was.size(); ++i) {
        const size_t end = std::min(was.find('\n', at), was.size());
        if (cell.cut[i] > front.size() && end - at > cell.cut[i]) front = was.substr(at, cell.cut[i]);
        at = end + 1;
    }
    const bool blank = front.find_first_not_of(" \t") == std::string_view::npos;
    std::string now;
    while (!code.empty()) {
        const size_t nl = code.find('\n');
        const std::string_view line = code.substr(0, nl);
        std::string_view lead = front;
        if (line.empty() || line == "\r") lead = blank ? std::string_view() : front.substr(0, front.find_last_not_of(' ') + 1);
        now += lead;
        now += line;
        now += '\n';
        code = nl == std::string_view::npos ? std::string_view() : code.substr(nl + 1);
    }
    if (!was.ends_with('\n') && now.ends_with('\n')) now.pop_back();  // (a cell the text ends in)
    CodeChange c;
    if (!code_change(was, now, false, &c)) return false;
    size_t tail = 0;
    const size_t least = std::min(was.size(), now.size()) - c.from;
    while (tail < least && was[was.size() - 1 - tail] == now[now.size() - 1 - tail]) ++tail;
    tail = std::min(tail, now.size() - c.to);
    *out = {from + c.from, from + was.size() - tail, now.substr(c.from, now.size() - tail - c.from)};
    return true;
}

}  // namespace blit
