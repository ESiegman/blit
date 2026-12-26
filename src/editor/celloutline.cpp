// A script's cells as an outline (celloutline.hpp).
#include "celloutline.hpp"

#include <algorithm>

#include "mdcontents.hpp"
#include "notebook.hpp"
#include "strutil.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

// The title a cell's head line gives it ("# %% Load [markdown] tags="x"": Load).
std::string head_title(std::string_view head) {
    head = str_trim(head.substr(std::min(head.find("%%") + 2, head.size())));
    std::string out;
    for (const std::string_view word : str_words(head)) {
        if (word.find('=') != std::string_view::npos || word.starts_with('{')) break;  // (its metadata)
        if (word == "[markdown]" || word == "[md]" || word == "[raw]" || word == "[code]") continue;
        out += (out.empty() ? "" : " ") + std::string(word);
    }
    return out;
}

}  // namespace

std::vector<CellEntry> cell_outline(std::string_view script) {
    const std::vector<CellLines> cells = notebook_cell_lines(script);
    if (cells.empty() || (cells.size() == 1 && cells[0].head == cells[0].first)) return {};
    const std::vector<std::string_view> lines = str_split(script, '\n');
    std::vector<CellEntry> out;
    std::vector<int> under;  // (the headings' levels it is under)
    for (size_t i = 0; i < cells.size(); ++i) {
        const CellLines& c = cells[i];
        const bool headed = c.head != c.first;
        const bool markdown = headed && (lines[c.head].find("[markdown]") != std::string_view::npos || lines[c.head].find("[md]") != std::string_view::npos);
        std::string name = headed ? head_title(lines[c.head]) : std::string();
        if (markdown) {
            std::string text;
            for (u64 l = c.first; l < c.end; ++l) {
                std::string_view s = lines[l];
                if (s.starts_with('#')) s.remove_prefix(s.starts_with("# ") ? 2 : 1);
                text.append(s).append("\n");
            }
            bool any = false;
            for (const MdHeading& h : md_headings(text)) {
                if (h.nested) continue;
                while (!under.empty() && under.back() >= h.level) under.pop_back();
                out.push_back({h.title, static_cast<u32>(under.size()), c.first + h.line});
                under.push_back(h.level);
                any = true;
            }
            if (any) continue;
        }
        for (u64 l = c.first; l < c.end && name.empty(); ++l) {
            name = str_trim(lines[l]);
            if (markdown) name = str_trim(std::string_view(name).substr(std::min(name.find_first_not_of('#'), name.size())));
        }
        if (utf8_count(name) > 80) name = std::string(utf8_head(name, 79)) + "\xE2\x80\xA6";
        out.push_back({"Cell " + std::to_string(i + 1) + (name.empty() ? " (empty)" : ": " + name), static_cast<u32>(under.size()), std::min<u64>(c.first, lines.size() - 1)});
    }
    return out;
}

}  // namespace blit
