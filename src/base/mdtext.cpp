// Text put into Markdown. See mdtext.hpp.
#include "mdtext.hpp"

#include <algorithm>
#include <cctype>

#include "uri.hpp"

namespace blit {

namespace {

bool alnum(char c) { return std::isalnum(static_cast<unsigned char>(c)) || static_cast<unsigned char>(c) >= 0x80; }
bool line_space(char c) { return c == '\n' || c == '\r' || c == '\t'; }

}  // namespace

std::string md_escape(std::string_view s, bool in_words) {
    std::string out;
    out.reserve(s.size() + s.size() / 8);
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i], next = i + 1 < s.size() ? s[i + 1] : '\0', last = i ? s[i - 1] : '\0';
        const bool starts = i == 0 || last == ' ' || line_space(last);
        bool mark = false;
        switch (c) {
            // (A "(" means something only after a "]", which is escaped; "\(" would begin math.)
            case '\\': case '`': case '*': case '[': case ']': case '<': case '|': case '$': mark = true; break;
            case '_': mark = in_words || !alnum(last) || !alnum(next); break;
            case '~': case '=': mark = next == c || last == c; break;           // (~~struck out~~, ==marked==)
            case '&': mark = alnum(next) || next == '#'; break;                 // (an entity)
            case '#': case '^': mark = starts; break;                           // (a heading, a tag; a block's name)
            case '@': mark = !alnum(last); break;                               // (a citation)
            case ':': mark = i == 0 || s.substr(i, 3) == "://"; break;          // (a definition; an address, else a link)
            case '>': case '-': case '+': mark = i == 0; break;                 // (a quote, a list, a rule)
            case '.':
            case ')':  // ("4. " or "4) " at the start is a list's; "www." an address)
                mark = (i > 0 && i <= 9 && (i + 1 == s.size() || next == ' ') && std::ranges::all_of(s.substr(0, i), [](char d) { return d >= '0' && d <= '9'; })) ||
                       (c == '.' && i >= 3 && s.substr(i - 3, 3) == "www" && (i == 3 || !alnum(s[i - 4])));
                break;
            default: break;
        }
        if (i == 0 && c == '[') {
            out += "&#91;";  // ("\[" at a line's start begins math)
            continue;
        }
        if (mark) out += '\\';
        out += line_space(c) ? ' ' : c;
    }
    return out;
}

std::string md_cell(std::string_view md) {
    std::string out;
    out.reserve(md.size());
    for (const char c : md) {
        if (c == '|') out += '\\';
        out += line_space(c) ? ' ' : c;
    }
    return out;
}

std::string md_code_span(std::string_view text) {
    if (text.empty()) return {};
    size_t most = 0, run = 0;
    for (const char c : text) most = std::max(most, run = c == '`' ? run + 1 : 0);
    const std::string fence(most + 1, '`');
    // (A backtick at an end would be the fence's; a space at both would be taken for the padding.)
    const char* pad = text.front() == '`' || text.back() == '`' || (text.front() == ' ' && text.back() == ' ') ? " " : "";
    std::string out = fence + pad;
    for (const char c : text) out += line_space(c) ? ' ' : c;
    return out + pad + fence;
}

std::string md_code_cell(std::string_view text) { return md_cell(md_code_span(text)); }

std::string md_link(std::string_view text, std::string_view to) {
    const bool whole = to.find_first_of(" \t()") == std::string_view::npos;
    return "[" + std::string(text) + "](" + (whole ? "" : "<") + std::string(to) + (whole ? ")" : ">)");
}

std::string md_path(std::string_view path) {
    // (What would end the address, the path or the cell it is in; a space may stand between < and >, and brackets in pairs.)
    int open = 0;
    bool paired = true;
    for (const char c : path) open += c == '(' ? 1 : c == ')' ? -1 : 0, paired = paired && open >= 0;
    paired = paired && open == 0;
    if (paired && path.find_first_of("%#?<>|\\\n\r\t") == std::string_view::npos) return std::string(path);
    return percent_escaped(path, paired ? "#?<>|\\" : "#?<>|\\()");
}

std::string md_line_link(std::string_view text, std::string_view path, u64 line) { return md_link(text, md_path(path) + (line ? "#L" + std::to_string(line) : "")); }

std::string md_file_link(std::string_view shown, std::string_view path, u64 line) {
    return md_line_link(md_escape(shown) + (line ? ":" + std::to_string(line) : ""), path, line);
}

}  // namespace blit
