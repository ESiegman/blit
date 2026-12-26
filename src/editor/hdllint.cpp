#include "hdllint.hpp"

#include <algorithm>
#include <string_view>
#include <utility>

namespace blit {

std::vector<BuildProblem> lint_gcc_lines(const std::string& out, const std::string& dir) {
    std::vector<BuildProblem> found;
    size_t at = 0;
    while (at < out.size()) {
        const size_t nl = std::min(out.find('\n', at), out.size());
        std::string_view l(out.data() + at, nl - at);
        at = nl + 1;
        BuildProblem b;
        b.severity = 2;
        // (The file is the line from its start, spaces in its path and all, but for what a tool puts before it.)
        const auto spaces = [&] { l.remove_prefix(std::min(l.find_first_not_of(" \t"), l.size())); };
        spaces();
        for (const std::string_view before : {"Fail: ", "In file included from ", "--> ", "> "})
            if (l.starts_with(before)) {
                l.remove_prefix(before.size());
                spaces();
                break;
            }
        // (a file of an HDL's, then :line:col)
        size_t c1 = std::string_view::npos;
        for (const std::string_view ext : {".sv:", ".svh:", ".v:", ".vh:", ".vhd:", ".vhdl:"})
            if (const size_t e = l.find(ext); e != std::string_view::npos && (c1 == std::string_view::npos || e + ext.size() - 1 < c1)) c1 = e + ext.size() - 1;
        if (c1 == std::string_view::npos) continue;
        // (Words before it all the same, "error: top.sv:3:5": after those.)
        const size_t said = l.substr(0, c1).rfind(": ");
        const size_t start = said == std::string_view::npos ? 0 : said + 2;
        size_t k = c1 + 1;
        u32 line = 0, col = 0;
        while (k < l.size() && l[k] >= '0' && l[k] <= '9') line = line * 10 + static_cast<u32>(l[k++] - '0');
        if (!line) continue;
        if (k < l.size() && l[k] == ':') {
            ++k;
            while (k < l.size() && l[k] >= '0' && l[k] <= '9') col = col * 10 + static_cast<u32>(l[k++] - '0');
        }
        std::string_view m = l.substr(std::min(k, l.size()));
        while (!m.empty() && (m.front() == ':' || m.front() == ' ')) m.remove_prefix(1);
        for (const auto& [word, sev] : {std::pair<std::string_view, u8>{"fatal error:", 1}, {"fatal:", 1}, {"error:", 1}, {"warning:", 2}, {"note:", 3}})
            if (m.starts_with(word)) {
                b.severity = sev;
                m.remove_prefix(word.size());
                break;
            }
        if (b.severity == 3) continue;  // (a note about the line before)
        while (!m.empty() && m.front() == ' ') m.remove_prefix(1);
        if (m.ends_with("]"))  // (slang's [-Wcode])
            if (const size_t open = m.rfind(" [-W"); open != std::string_view::npos) b.code = std::string(m.substr(open + 4, m.size() - open - 5)), m = m.substr(0, open);
        std::string path(l.substr(start, c1 - start));
        b.path = path.starts_with('/') ? path : dir + "/" + path;
        b.line = line, b.col = col;
        b.message = std::string(m);
        if (!b.message.empty()) found.push_back(std::move(b));
    }
    return found;
}

std::vector<BuildProblem> lint_lines(const std::string& out, const std::string& dir, bool verilator) {
    std::vector<BuildProblem> found;
    size_t at = 0;
    while (at < out.size()) {
        const size_t nl = std::min(out.find('\n', at), out.size());
        std::string_view l(out.data() + at, nl - at);
        at = nl + 1;
        BuildProblem b;
        if (verilator) {
            if (!l.starts_with("%Warning") && !l.starts_with("%Error")) continue;
            b.severity = l.starts_with("%Error") ? 1 : 2;
            const size_t colon = l.find(": ");
            if (colon == std::string_view::npos) continue;
            if (const size_t dash = l.find('-'); dash < colon) b.code = std::string(l.substr(dash + 1, colon - dash - 1));
            l.remove_prefix(colon + 2);
        } else {
            b.severity = 2;
        }
        // (file:line:col: message)
        const size_t c1 = l.find(':');
        if (c1 == std::string_view::npos || c1 == 0) continue;
        size_t k = c1 + 1;
        u32 line = 0, col = 0;
        while (k < l.size() && l[k] >= '0' && l[k] <= '9') line = line * 10 + static_cast<u32>(l[k++] - '0');
        if (!line || k >= l.size() || l[k] != ':') continue;
        ++k;
        while (k < l.size() && l[k] >= '0' && l[k] <= '9') col = col * 10 + static_cast<u32>(l[k++] - '0');
        while (k < l.size() && l[k] != ':') ++k;  // (verible's -col)
        if (k + 1 >= l.size()) continue;
        std::string path(l.substr(0, c1));
        b.path = path.starts_with('/') ? path : dir + "/" + path;
        b.line = line, b.col = col;
        std::string_view m = l.substr(k + 1);
        while (!m.empty() && m.front() == ' ') m.remove_prefix(1);
        if (!verilator && m.ends_with("]")) {  // (verible's rule, its code)
            if (const size_t open = m.rfind('['); open != std::string_view::npos) {
                b.code = std::string(m.substr(open + 1, m.size() - open - 2));
                m = m.substr(0, open);
                if (const size_t style = m.rfind(" [Style:"); style != std::string_view::npos) m = m.substr(0, style);
                while (!m.empty() && m.back() == ' ') m.remove_suffix(1);
            }
        }
        b.message = std::string(m);
        found.push_back(std::move(b));
    }
    return found;
}

}  // namespace blit
