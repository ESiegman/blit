// A Markdown file's cells as code (notecells.hpp).
#include "notecells.hpp"

#include <algorithm>

#include "codetext.hpp"
#include "noteblocks.hpp"
#include "notemd.hpp"
#include "strutil.hpp"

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

std::vector<std::string> owned_lines(std::string_view text) {
    std::vector<std::string> out;
    for (const std::string_view l : str_split(text, '\n')) out.emplace_back(l);
    return out;
}

}  // namespace

std::vector<LspCell> note_code_cells(std::string_view text, const std::function<std::string(const std::string& name)>& language) {
    std::vector<LspCell> out;
    for (const NoteCell& c : note_read(text).cells) {
        if (c.lang.empty() || c.output()) continue;
        std::string name = language(c.lang);
        if (name.empty()) continue;
        out.push_back({std::move(name), c.line + 1, note_cell_cuts(text, c)});
        const std::string code = note_cell_code(text, c);
        if (code.find("<<") == std::string::npos) continue;
        u32 line = 0;
        for (const std::string_view l : str_split(code, '\n')) {
            if (!note_code_reference(l).empty() || note_code_plain(l) != l) out.back().held.push_back(line);
            ++line;
        }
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

namespace {

// What stands for a held line.
std::string held_line(const CodeStyle& style, size_t n) {
    const std::string name = "blit-block-" + std::to_string(n) + "-";
    return *style.line ? std::string(style.line) + " " + name : *style.open ? std::string(style.open) + " " + name + " " + style.close : std::string();
}

}  // namespace

std::string cell_code_held(std::string_view text, const LspCell& cell) {
    const std::string code = cell_code(text, cell);
    if (cell.held.empty()) return code;
    const CodeStyle& style = code_style(cell.language);
    std::vector<std::string> lines = owned_lines(code);
    for (size_t n = 0; n < cell.held.size(); ++n)
        if (std::string& l = lines[cell.held[n]]; !held_line(style, n).empty()) l = l.substr(0, std::min(l.find_first_not_of(" \t"), l.size())) + held_line(style, n);
    std::string out;
    for (size_t k = 0; k < lines.size(); ++k) out += (k ? "\n" : "") + lines[k];
    return out;
}

bool cell_code_unheld(std::string_view text, const LspCell& cell, std::string* code) {
    if (cell.held.empty()) return true;
    const std::vector<std::string> was = owned_lines(cell_code(text, cell));
    size_t next = 0;
    std::string out;
    bool first = true;
    for (const std::string_view l : str_split(*code, '\n')) {
        const std::string_view said = str_trim(l);
        if (!first) out += '\n';
        first = false;
        if (next < cell.held.size() && said.find("blit-block-" + std::to_string(next) + "-") != std::string_view::npos) {
            out += l.substr(0, l.find_first_not_of(" \t"));
            out += str_trim(was[cell.held[next++]]);
        } else {
            out += l;
        }
    }
    if (next != cell.held.size() || out.find("blit-block-") != std::string::npos) return false;
    *code = std::move(out);
    return true;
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
