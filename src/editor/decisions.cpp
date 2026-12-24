#include "decisions.hpp"

#include <cctype>
#include <cstdlib>

#include "strutil.hpp"

namespace blit {

namespace {

bool digit(char c) { return c >= '0' && c <= '9'; }

struct Named {
    int number = -1;
    size_t from = 0, to = 0;
};

// The next one named from a byte on (-1: none).
Named named_from(std::string_view line, size_t i) {
    for (; i + 3 < line.size(); ++i) {
        if ((i > 0 && std::isalnum(static_cast<unsigned char>(line[i - 1]))) || str_lower(line.substr(i, 3)) != "adr") continue;
        size_t j = i + 3;
        if (line[j] == '-' || line[j] == ' ' || line[j] == '_') ++j;
        size_t k = j;
        while (k < line.size() && digit(line[k])) ++k;
        if (k == j || k - j > 6) continue;
        return {std::atoi(std::string(line.substr(j, k - j)).c_str()), i, k};
    }
    return {};
}

// What a status says without Markdown's marks: a link as its text, no * or _ round a word.
std::string plain(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '*' || s[i] == '`' || s[i] == '[') continue;
        if (s[i] == ']') {
            if (i + 1 < s.size() && s[i + 1] == '(')
                if (const size_t close = s.find(')', i); close != std::string_view::npos) i = close;
            continue;
        }
        out += s[i];
    }
    std::string_view t = str_trim(out);
    while (t.starts_with('_') || t.starts_with('"') || t.starts_with('\'')) t.remove_prefix(1);
    while (t.ends_with('_') || t.ends_with('"') || t.ends_with('\'') || t.ends_with('.')) t.remove_suffix(1);
    return std::string(t);
}

// "Status: accepted", "* **Status:** Accepted": what is after its colon ("" it is none).
std::string status_line(std::string_view line) {
    std::string_view s = str_trim(line);
    if (s.starts_with("* ") || s.starts_with("- ")) s = str_trim(s.substr(2));
    const std::string said = plain(s.substr(0, 400));
    const size_t colon = said.find(':');
    return colon != std::string::npos && str_lower(str_trim(std::string_view(said).substr(0, colon))) == "status" ? plain(std::string_view(said).substr(colon + 1)) : std::string();
}

// "7. Use DMA", "ADR-0007: Use DMA", "ADR 7 - Use DMA": "Use DMA".
std::string title_of(std::string_view heading, int number) {
    std::string_view s = str_trim(heading);
    size_t at = 0;
    if (const Named n = named_from(s, 0); n.number == number && n.from == 0) at = n.to;
    else
        while (at < s.size() && digit(s[at])) ++at;
    if (at && std::atoi(std::string(s.substr(s.find_first_of("0123456789"), 6)).c_str()) == number) {
        std::string_view rest = s.substr(at);
        const std::string_view trimmed = str_trim(rest.substr(std::min(rest.find_first_not_of(".:- "), rest.size())));
        if (rest.size() != trimmed.size() && !trimmed.empty()) s = trimmed;
    }
    return plain(s);
}

}  // namespace

std::vector<int> decisions_named(std::string_view line) {
    std::vector<int> out;
    for (Named n = named_from(line, 0); n.number >= 0; n = named_from(line, n.to)) out.push_back(n.number);
    return out;
}

int decision_named(std::string_view line, size_t col) {
    for (Named n = named_from(line, 0); n.number >= 0; n = named_from(line, n.to))
        if (col == std::string_view::npos || (col >= n.from && col <= n.to)) return n.number;
    return -1;
}

int decision_number(std::string_view file) {
    const std::string name = str_lower(file.substr(file.find_last_of('/') + 1));
    if (!name.ends_with(".md") || name.find("template") != std::string::npos) return -1;
    const size_t at = name.find_first_of("0123456789");
    return at == std::string::npos ? -1 : std::atoi(name.substr(at, 9).c_str());
}

Decision::State decision_state(std::string_view status) {
    const std::string s = str_lower(status);
    struct Word {
        const char* says;
        Decision::State state;
    };
    // (The first that is in it: "Accepted, superseded by ADR-9" is gone.)
    static constexpr Word kWords[] = {
        {"supersed", Decision::kGone}, {"replaced", Decision::kGone}, {"deprecat", Decision::kGone}, {"reject", Decision::kGone}, {"withdrawn", Decision::kGone}, {"obsolete", Decision::kGone},
        {"propos", Decision::kOpen},   {"draft", Decision::kOpen},    {"pending", Decision::kOpen},  {"review", Decision::kOpen}, {"discuss", Decision::kOpen}, {"open", Decision::kOpen},
        {"accept", Decision::kHolds},  {"approve", Decision::kHolds}, {"decided", Decision::kHolds}, {"adopted", Decision::kHolds}, {"implemented", Decision::kHolds}, {"active", Decision::kHolds},
    };
    for (const Word& w : kWords)
        if (s.find(w.says) != std::string::npos) return w.state;
    return Decision::kUnknown;
}

Decision decision_read(std::string_view text, int number) {
    Decision d;
    d.number = number;
    bool front = false, fence = false, under = false;  // (in the front matter; in a block of code; under the Status heading)
    u32 line = 0;
    for (size_t at = 0; at < text.size() && (d.title.empty() || d.status.empty()); ++line) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view l = str_trim(text.substr(at, nl - at));
        at = nl + 1;
        if (l == "---" && (line == 0 || front)) {
            front = line == 0;
            continue;
        }
        if (l.starts_with("```") || l.starts_with("~~~")) fence = !fence;
        if (fence || l.empty()) continue;
        if (!front && l.starts_with('#')) {
            const std::string_view name = str_trim(l.substr(std::min(l.find_first_not_of('#'), l.size())));
            under = str_lower(name) == "status";
            if (d.title.empty() && !under) d.title = title_of(name, number);
            continue;
        }
        if (!d.status.empty()) continue;
        d.status = under && status_line(l).empty() ? plain(l) : status_line(l);
        under = false;
        if (!d.status.empty()) d.line = line;
    }
    d.state = decision_state(d.status);
    return d;
}

}  // namespace blit
