#include "notesaid.hpp"

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>

#include "strutil.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;
// A text longer than this is saved without its middle.
constexpr size_t kMostLines = 1000, kMostBytes = 64u << 10;

// A text's lines, each [start, end) without its line break; one after the
// last line break, as an editor has it.
std::vector<std::pair<size_t, size_t>> lines_of(std::string_view text) {
    std::vector<std::pair<size_t, size_t>> out;
    for (size_t at = 0;;) {
        const size_t nl = text.find('\n', at);
        size_t end = nl == kNone ? text.size() : nl;
        if (end > at && text[end - 1] == '\r') --end;
        out.emplace_back(at, end);
        if (nl == kNone) return out;
        at = nl + 1;
    }
}

// A terminal's text as plain text: no escapes, no other control
// characters, no byte that is not UTF-8.
std::string plain(std::string_view text) {
    std::string all, out;
    for (const MdRun& r : nb_ansi(text, kMdText)) all += r.text;
    out.reserve(all.size());
    for (size_t at = 0; at < all.size();) {
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(all.data()) + at, all.size() - at);
        if (d.cp == 0xFFFD) out += "\xEF\xBF\xBD";
        else if (d.cp >= 0x20 ? d.cp != 0x7f : d.cp == '\n' || d.cp == '\t') out.append(all, at, d.len);
        at += d.len;
    }
    return out;
}

// No blank lines at its end, no spaces a note's text would lose, and its
// middle gone if it is too long.
std::string to_keep(std::string_view text) {
    while (!text.empty() && (text.back() == '\n' || text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
    const std::vector<std::pair<size_t, size_t>> lines = lines_of(text);
    if (lines.size() <= kMostLines && text.size() <= kMostBytes) return std::string(text);
    size_t head = 0, tail = lines.size(), bytes = 0;
    for (bool first = true; head < tail && head + (lines.size() - tail) < kMostLines; first = !first) {
        const auto& [a, b] = first ? lines[head] : lines[tail - 1];
        if ((bytes += b - a + 1) > kMostBytes) break;
        if (first) ++head;
        else --tail;
    }
    if (!head && tail == lines.size()) {  // (a line longer than all there is room for: its start)
        size_t cut = kMostBytes;
        while (cut && is_cont(static_cast<u8>(text[cut]))) --cut;
        return std::string(text.substr(0, cut)) + "\n\xE2\x80\xA6 (" + std::to_string(text.size() - cut) + " bytes left out)";
    }
    std::string out;
    if (head) out = std::string(text.substr(0, lines[head - 1].second)) + "\n";
    out += "\xE2\x80\xA6 " + std::to_string(tail - head) + (tail - head == 1 ? " line left out" : " lines left out");
    if (tail < lines.size()) out += "\n" + std::string(text.substr(lines[tail].first));
    return out;
}

// "Cell In[7], line 2" and "<cell 7>", said of the note's own cells.
std::string by_place(const std::string& text, const std::function<u32(i64)>& nth) {
    std::string out;
    size_t at = 0;
    while (at < text.size()) {
        size_t best = kNone, from = 0;
        for (const std::string_view open : {std::string_view("Cell In["), std::string_view("Input In ["), std::string_view("\"<cell ")})
            if (const size_t f = text.find(open, at); f < best) best = f, from = f + open.size();
        if (best == kNone) break;
        size_t end = from;
        i64 n = 0;
        while (end < text.size() && end < from + 18 && text[end] >= '0' && text[end] <= '9') n = n * 10 + (text[end++] - '0');
        const u32 now = end > from ? nth(n) : 0;
        out.append(text, at, from - at);
        if (now) out += std::to_string(now);
        else out.append(text, from, end - from);
        at = end;
    }
    return out + text.substr(std::min(at, text.size()));
}

// An error's text without the rule IPython draws over it, and its next line
// ("NameError      Traceback (most recent call last)") not spread out to the
// rule's width: a note is as wide as it is shown.
std::string error_text(std::string text) {
    const size_t rule = text.find_first_not_of('-');
    if (rule == std::string::npos || rule < 20 || text[rule] != '\n') return text;
    text.erase(0, rule + 1);
    const size_t gap = text.find("   "), end = text.find('\n');
    if (gap < end) text.replace(gap, text.find_first_not_of(' ', gap) - gap, "  ");
    return text;
}

// A table's cell (Markdown already: its bars have their backslash) on one line.
std::string table_cell(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        // (In a cell "80\." starts no list: 80. And a comma means nothing anywhere.)
        if (c == '\\' && i + 1 < s.size() && (s[i + 1] == ',' || s[i + 1] == '.' || s[i + 1] == '-' || s[i + 1] == '+')) continue;
        if (c == '|' && !out.ends_with('\\')) out += "\\|";
        else if (c == '\n') out += "<br>";
        else out += c;
    }
    return out;
}

std::string table_text(const NbPart& p) {
    std::string out;
    for (size_t r = 0; r < p.cells.size(); ++r) {
        out += "|";
        for (const std::string& c : p.cells[r]) out += " " + table_cell(c) + " |";
        out += "\n";
        if (r) continue;
        out += "|";
        for (size_t c = 0; c < p.cells[0].size(); ++c) {
            const int align = c < p.align.size() ? p.align[c] : -1;
            out += align == 1 ? " ---: |" : align == 0 ? " :---: |" : " --- |";
        }
        out += "\n";
    }
    if (p.more) out += "\n\xE2\x80\xA6 " + std::to_string(p.more) + (p.more == 1 ? " row more" : " rows more") + "\n";
    return out;
}

}  // namespace

std::vector<NoteSaid> note_said(const std::vector<NbOutput>& outputs, const std::function<u32(i64 count)>& nth) {
    std::vector<NoteSaid> out;
    const auto text = [&](NoteSaid::Kind kind, std::string_view s) {
        std::string kept = plain(s);
        if (kind == NoteSaid::kError) kept = error_text(std::move(kept));
        kept = to_keep(kept);
        if (str_trim(kept).empty()) return;
        kept = by_place(kept, nth);
        // (Text after text is one: what was printed, then the value.)
        if (kind == NoteSaid::kText && !out.empty() && out.back().kind == kind) out.back().text = to_keep(out.back().text + "\n" + kept);
        else out.push_back({kind, std::move(kept), 0, 0, 0});
    };
    for (const NbOutput& o : outputs)
        for (const NbPart& p : o.parts) switch (p.kind) {
                // (What is written to stderr is text too, a warning or a bar;
                // an error is what a traceback has, or a cell's status.)
                case NbPart::kText: text(p.error ? NoteSaid::kError : NoteSaid::kText, p.text); break;
                case NbPart::kPicture: out.push_back({NoteSaid::kPicture, p.src.substr(p.src.rfind('/') + 1), p.want_w, 0, 0}); break;
                case NbPart::kTable: text(NoteSaid::kMarkdown, table_text(p)); break;
                case NbPart::kMarkdown: text(NoteSaid::kMarkdown, p.text); break;
            }
    return out;
}

}  // namespace blit
