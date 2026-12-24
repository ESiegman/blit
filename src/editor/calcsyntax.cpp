// The scratchpad's pages in colour (calcpage.hpp): read by blit itself, as
// they have no grammar: comments, numbers and their units, functions, and
// the names given, which the outline lists.
#include "calcpage.hpp"
#include "syntax.hpp"
#include "units.hpp"

namespace blit {

namespace {

enum Style : u8 { kPlain, kComment, kNumber, kUnit, kFunction, kKeyword, kName };

bool digit(char c) { return c >= '0' && c <= '9'; }

struct Colours {
    TextRead out;
    void put(size_t from, size_t to, Style s) {
        if (from == to) return;
        // (What is plain between two is said by a mark of its own.)
        if (!out.off.empty() && out.off.back() == from) out.off.pop_back(), out.style.pop_back();
        out.off.push_back(static_cast<u32>(from));
        out.style.push_back(s);
        out.off.push_back(static_cast<u32>(to));
        out.style.push_back(kPlain);
    }
};

void line_read(std::string_view line, size_t base, Colours* to) {
    const size_t end = calc_comment(line);
    size_t i = 0;
    bool after_number = false, first = true;
    while (i < end) {
        if (line[i] == ' ' || line[i] == '\t') {
            ++i;
            continue;
        }
        if (digit(line[i])) {
            const size_t from = i;
            const bool hex = line[i] == '0' && i + 1 < end && (line[i + 1] | 0x20) == 'x';
            i += hex ? 2 : 0;
            while (i < end && (digit(line[i]) || line[i] == '.' || line[i] == '_' || line[i] == '\'' || (hex && std::isxdigit(static_cast<u8>(line[i]))))) ++i;
            if (!hex && i + 1 < end && (line[i] | 0x20) == 'e' && (digit(line[i + 1]) || ((line[i + 1] == '-' || line[i + 1] == '+') && i + 2 < end && digit(line[i + 2]))))
                for (i += 2; i < end && digit(line[i]);) ++i;
            to->put(base + from, base + i, kNumber);
            after_number = true, first = false;
            continue;
        }
        const std::string_view w = unit_name_at(line.substr(0, end), i);
        if (w.empty()) {
            ++i;
            after_number = first = false;
            continue;
        }
        size_t next = i + w.size(), unit = 0;
        while (next < end && line[next] == ' ') ++next;
        if (first && next < end && line[next] == '=') {
            to->put(base + i, base + i + w.size(), kName);
            to->out.shape.scopes.push_back({std::string(w), 13, 0, base, base + line.size(), base + i});
            i += w.size();
        } else if (w == "to" || (w == "in" && next < end)) {
            to->put(base + i, base + i + w.size(), kKeyword);
            i += w.size();
            after_number = true;  // (a unit comes next)
            first = false;
            continue;
        } else if (after_number && unit_read(line.substr(0, end), i, &unit)) {
            to->put(base + i, base + unit, kUnit);
            i = unit;
        } else {
            if (i + w.size() < end && line[i + w.size()] == '(') to->put(base + i, base + i + w.size(), kFunction);
            i += w.size();
        }
        after_number = first = false;
    }
    if (end < line.size()) to->put(base + end, base + line.size(), kComment);
}

const bool added = [] {
    TextReader r;
    r.lang = "calc";
    r.name = "Scratchpad";
    r.styles = {"comment", "number", "type", "function", "keyword", "variable"};
    r.is_file = [](std::string_view file) { return calc_file(file); };
    r.read = [](std::string_view text) {
        Colours c;
        for (size_t at = 0; at < text.size();) {
            const size_t e = std::min(text.find('\n', at), text.size());
            line_read(text.substr(at, e - at), at, &c);
            at = e + 1;
        }
        return std::move(c.out);
    };
    text_reader_add(std::move(r));
    return true;
}();

}  // namespace

}  // namespace blit
