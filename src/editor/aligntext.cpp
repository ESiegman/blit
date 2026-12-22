#include "aligntext.hpp"

#include <algorithm>

#include "utf8.hpp"

namespace blit {

namespace {

bool blank(char c) { return c == ' ' || c == '\t'; }

size_t blanks_end(std::string_view s, size_t at) {
    while (at < s.size() && blank(s[at])) ++at;
    return at;
}

// Where the blanks that end s[from, to) start.
size_t blanks_start(std::string_view s, size_t from, size_t to) {
    while (to > from && blank(s[to - 1])) --to;
    return to;
}

}  // namespace

u32 text_columns(std::string_view text, u32 tab_width, u32 from) {
    u32 col = from;
    const u8* p = reinterpret_cast<const u8*>(text.data());
    for (size_t i = 0; i < text.size();) {
        if (text[i] == '\t') {
            col += tab_width - col % tab_width;
            ++i;
            continue;
        }
        const Decoded d = decode_utf8(p + i, text.size() - i);
        col += cp_width(d.cp);
        i += std::max<size_t>(d.len, 1);
    }
    return col - from;
}

std::vector<std::pair<size_t, size_t>> align_marks(std::string_view line, std::string_view sign) {
    static constexpr std::string_view kOperator = "+-*/%&|^<>=!:~?.@";
    std::vector<std::pair<size_t, size_t>> out;
    if (sign.empty()) return out;
    const bool op = sign.size() == 1 && kOperator.contains(sign[0]);
    for (size_t from = 0;;) {
        size_t a = line.find(sign, from);
        if (a == std::string_view::npos) return out;
        size_t b = a + sign.size();
        if (op) {
            while (a > from && kOperator.contains(line[a - 1])) --a;
            while (b < line.size() && (line[b] == sign[0] || line[b] == '=' || line[b] == '>')) ++b;
        }
        out.emplace_back(a, b);
        from = b;
    }
}

std::vector<std::string> align_lines(const std::vector<AlignLine>& lines, bool every, bool sticks, u32 tab_width) {
    struct Work {
        std::string done;  // the line up to where it has been lined up
        size_t rest = 0;   // and where the rest of it starts
    };
    std::vector<Work> work(lines.size());
    for (size_t k = 0;; ++k) {
        // The lines with a k-th mark.
        std::vector<size_t> on;
        bool any = false;
        for (size_t i = 0; i < lines.size(); ++i) {
            if (k >= lines[i].marks.size() || (k > 0 && !every)) continue;
            any = true;
            if (k > 0 || blanks_end(lines[i].text, 0) < lines[i].marks[0].first) {
                on.push_back(i);
                continue;
            }
            // (Only its indentation before it: it stays where it is.)
            work[i].rest = lines[i].marks[0].second;
            work[i].done = lines[i].text.substr(0, work[i].rest);
        }
        if (!any) break;
        auto before = [&](size_t i) { return blanks_start(lines[i].text, work[i].rest, lines[i].marks[k].first); };
        const bool any_gap = std::ranges::any_of(on, [&](size_t i) { return before(i) < lines[i].marks[k].first; });
        const bool stick = sticks && !any_gap;
        u32 most = 0;
        std::vector<std::string> heads(on.size());
        std::vector<u32> widths(on.size());
        bool after_gap = false;
        for (size_t j = 0; j < on.size(); ++j) {
            const size_t i = on[j];
            const auto [a, b] = lines[i].marks[k];
            heads[j] = work[i].done + lines[i].text.substr(work[i].rest, before(i) - work[i].rest);
            if (stick) {
                heads[j] += lines[i].text.substr(a, b - a);
                after_gap = after_gap || blanks_end(lines[i].text, b) > b;
                widths[j] = text_columns(heads[j], tab_width);
            } else {
                widths[j] = text_columns(heads[j], tab_width) + text_columns(std::string_view(lines[i].text).substr(a, b - a), tab_width);
            }
            most = std::max(most, widths[j]);
        }
        for (size_t j = 0; j < on.size(); ++j) {
            const size_t i = on[j];
            const auto [a, b] = lines[i].marks[k];
            const size_t blanks = most - widths[j] + ((stick ? after_gap : any_gap) ? 1 : 0);
            if (stick) {
                work[i].rest = blanks_end(lines[i].text, b);
                // (Nothing after it: no blanks at the end of the line.)
                work[i].done = heads[j] + (work[i].rest < lines[i].text.size() ? std::string(blanks, ' ') : "");
            } else {
                work[i].done = heads[j] + std::string(blanks, ' ') + lines[i].text.substr(a, b - a);
                work[i].rest = b;
            }
        }
    }
    std::vector<std::string> out;
    for (size_t i = 0; i < lines.size(); ++i) out.push_back(work[i].done + lines[i].text.substr(work[i].rest));
    return out;
}

}  // namespace blit
