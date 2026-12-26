#include "regextest.hpp"

#include <algorithm>
#include <cstdlib>

namespace blit {

std::string regex_script(size_t most) {
    // (newline='': each \r\n stays two bytes, as they are where the matches are looked up)
    return "import re, sys\n"
           "pat = open(sys.argv[1], encoding='utf-8', newline='').read()\n"
           "s = open(sys.argv[2], encoding='utf-8', errors='surrogateescape', newline='').read()\n"
           "try:\n"
           "    rx = re.compile(pat)\n"
           "except re.error as e:\n"
           "    print('e', -1 if e.pos is None else len(pat[:e.pos].encode('utf-8')), e.msg)\n"
           "    sys.exit(0)\n"
           "off = None\n"
           "if not s.isascii():\n"
           "    off = [0]\n"
           "    for c in s:\n"
           "        off.append(off[-1] + len(c.encode('utf-8', 'surrogateescape')))\n"
           "b = (lambda i: i) if off is None else (lambda i: -1 if i < 0 else off[i])\n"
           "names = {v: k for k, v in rx.groupindex.items()}\n"
           "n = 0\n"
           "for m in rx.finditer(s):\n"
           "    if n == " + std::to_string(most) + ":\n"
           "        print('more')\n"
           "        break\n"
           "    n += 1\n"
           "    print('m', b(m.start()), b(m.end()))\n"
           "    for g in range(1, rx.groups + 1):\n"
           "        print('g', names.get(g, '-'), b(m.start(g)), b(m.end(g)))\n";
}

PyReRun regex_parse(std::string_view out) {
    PyReRun r;
    size_t at = 0;
    while (at < out.size()) {
        size_t nl = out.find('\n', at);
        if (nl == std::string_view::npos) nl = out.size();
        std::string l(out.substr(at, nl - at));
        at = nl + 1;
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (l == "more") {
            r.more = true;
        } else if (l.starts_with("e ")) {
            char* end = nullptr;
            r.error_at = std::strtol(l.c_str() + 2, &end, 10);
            r.error = end && *end == ' ' ? std::string(end + 1) : l.substr(2);
        } else if (l.starts_with("m ")) {
            PyReMatch m;
            char* end = nullptr;
            m.start = std::strtol(l.c_str() + 2, &end, 10);
            m.end = std::strtol(end, nullptr, 10);
            r.matches.push_back(std::move(m));
        } else if (l.starts_with("g ") && !r.matches.empty()) {
            const size_t sp = l.find(' ', 2);
            if (sp == std::string::npos) continue;
            PyReGroup g;
            g.name = l.substr(2, sp - 2);
            if (g.name == "-") g.name.clear();
            char* end = nullptr;
            g.start = std::strtol(l.c_str() + sp + 1, &end, 10);
            g.end = std::strtol(end, nullptr, 10);
            r.matches.back().groups.push_back(std::move(g));
        }
    }
    return r;
}

// The text shown in a cell: newlines and tabs said, long ones cut.
std::string regex_cell(std::string_view s) {
    std::string t;
    for (char c : s) {
        if (c == '\n') t += "\\n";
        else if (c == '\t') t += "\\t";
        else if (c == '\r') t += "\\r";
        else if (c == '|') t += "\\|";
        else t += c;
        if (t.size() > 120) {
            t += "\xE2\x80\xA6";
            break;
        }
    }
    return t.empty() ? std::string("*(empty)*") : "`` " + t + " ``";
}

std::string regex_escaped(std::string_view s) {
    std::string t;
    for (char c : s) {
        if (std::string_view("\\`*_[]<>|#").find(c) != std::string_view::npos) t += '\\';
        t += c;
    }
    return t;
}

std::string regex_matches_table(const PyReRun& r, std::string_view text, const std::string& path, u32 first_line) {
    std::string md;
    size_t ng = 0;
    for (const PyReMatch& m : r.matches) ng = std::max(ng, m.groups.size());
    md += "| line | match |";
    std::string sep = "|---|---|";
    if (!r.matches.empty())
        for (size_t g = 0; g < ng; ++g) {
            const std::string& name = r.matches.front().groups[g].name;
            md += " " + std::to_string(g + 1) + (name.empty() ? std::string() : " " + name) + " |";
            sep += "---|";
        }
    md += "\n" + sep + "\n";
    u32 line = first_line;
    size_t counted = 0;
    for (const PyReMatch& m : r.matches) {
        if (m.start < 0 || static_cast<size_t>(m.end) > text.size()) continue;
        for (; counted < static_cast<size_t>(m.start); ++counted) line += text[counted] == '\n';
        const std::string at = std::to_string(line);
        md += "| " + (path.empty() ? at : "[" + at + "](" + path + "#L" + at + ")") + " | " + regex_cell(text.substr(static_cast<size_t>(m.start), static_cast<size_t>(m.end - m.start))) + " |";
        for (size_t g = 0; g < ng; ++g) {
            if (g >= m.groups.size() || m.groups[g].start < 0) md += " \xE2\x80\x94 |";
            else md += " " + regex_cell(text.substr(static_cast<size_t>(m.groups[g].start), static_cast<size_t>(m.groups[g].end - m.groups[g].start))) + " |";
        }
        md += "\n";
    }
    return md;
}

std::string regex_markdown(const PyReRun& r, std::string_view pattern, std::string_view text, const std::string& path, u32 first_line, bool cut) {
    std::string md = "# Regular expression\n\n`` " + std::string(pattern) + " `` (Python's re)\n\n";
    if (!r.error.empty()) {
        md += "It does not compile: **" + regex_escaped(r.error) + "**";
        if (r.error_at >= 0 && static_cast<size_t>(r.error_at) <= pattern.size())
            md += ", at " + std::to_string(r.error_at + 1) + ":\n\n```\n" + std::string(pattern) + "\n" + std::string(static_cast<size_t>(r.error_at), ' ') + "^\n```\n";
        else
            md += ".\n";
        return md;
    }
    const size_t n = r.matches.size();
    md += (n == 0 ? std::string("No match") : std::to_string(n) + (r.more ? "+" : "") + (n == 1 ? " match" : " matches")) + " in " + std::to_string(text.size()) + " bytes" +
          (path.empty() ? std::string() : " of " + path.substr(path.rfind('/') + 1)) + ".\n\n";
    if (cut) md += "Only its first " + std::to_string(kRegexText >> 20) + " MB: what is after them was not tried.\n\n";
    if (n == 0) return md;
    return md + regex_matches_table(r, text, path, first_line);
}

}  // namespace blit
