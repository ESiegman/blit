#include "pdfpassage.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <optional>

namespace blit {

namespace {

constexpr size_t kWords = 6;        // words of its start, and of its end, a link has
constexpr size_t kMostStart = 90;   // bytes of them, at most
constexpr size_t kKnown = 16;       // a start this long (without spaces) is looked for on other pages too
constexpr int kFar = 100;           // pages either side

bool space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
bool cont(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }
bool alnum(char c) { return std::isalnum(static_cast<unsigned char>(c)) || static_cast<unsigned char>(c) >= 0x80; }

// What the letters of more than one character, and what is a space or
// nothing, are written as: null for any other.
const char* plain(std::string_view s, size_t* len) {
    static constexpr struct {
        std::string_view is;
        const char* as;
    } kAs[] = {{"\xC2\xA0", " "}, {"\xC2\xAD", ""}, {"\xE2\x80\x8B", ""}, {"\xE2\x80\xAF", " "}, {"\xEF\xBB\xBF", ""},
               {"\xEF\xAC\x80", "ff"}, {"\xEF\xAC\x81", "fi"}, {"\xEF\xAC\x82", "fl"}, {"\xEF\xAC\x83", "ffi"}, {"\xEF\xAC\x84", "ffl"}, {"\xEF\xAC\x85", "st"}, {"\xEF\xAC\x86", "st"}};
    if (s.empty() || static_cast<unsigned char>(s[0]) < 0x80) return nullptr;
    for (const auto& a : kAs)
        if (s.starts_with(a.is)) return *len = a.is.size(), a.as;
    return nullptr;
}

// Its text on one line: a space where there were any, a soft hyphen gone,
// a word cut at a line's end by a hyphen put together with it kept.
// Paragraphs (a blank line between) are kept apart by a line end.
std::string one_line(std::string_view text) {
    std::string out;
    bool gap = false, line = false;
    int blank = 0;
    for (size_t i = 0; i < text.size();) {
        size_t len = 1;
        const char* as = plain(text.substr(i), &len);
        const std::string_view piece = as ? std::string_view(as) : text.substr(i, 1);
        const bool nl = !as && text[i] == '\n';
        i += len;
        if (piece.empty()) continue;
        if (piece.size() == 1 && space(piece[0])) {
            gap = true, line |= nl, blank += nl;
            continue;
        }
        if (static_cast<unsigned char>(piece[0]) < 0x20 || piece[0] == 0x7F) continue;
        if (gap && !out.empty()) {
            const bool cut = line && blank < 2 && out.size() > 1 && out.back() == '-' && alnum(out[out.size() - 2]) && alnum(piece[0]);
            if (!cut) out += blank >= 2 ? '\n' : ' ';
        }
        gap = line = false, blank = 0;
        out += piece;
    }
    return out;
}

std::string first_words(const std::string& s) {
    size_t at = 0, words = 0;
    for (; at < s.size(); ++at)
        if (space(s[at]) && ++words == kWords) break;
    if (at > kMostStart) {
        const size_t sp = s.find_last_of(" \n", kMostStart);
        at = sp != std::string::npos && sp > 0 ? sp : kMostStart;
        while (at > 0 && at < s.size() && cont(s[at])) --at;
    }
    return s.substr(0, at);
}

std::string last_words(const std::string& s) {
    size_t at = s.size(), words = 0;
    while (at > 0 && !(space(s[at - 1]) && ++words == kWords)) --at;
    if (s.size() - at > kMostStart) {
        const size_t sp = s.find_first_of(" \n", s.size() - kMostStart);
        at = sp != std::string::npos && sp + 1 < s.size() ? sp + 1 : s.size() - kMostStart;
        while (at < s.size() && cont(s[at])) ++at;
    }
    return s.substr(at);
}

std::string percent(std::string_view s, std::string_view also) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    for (const char c : s) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u >= 0x80 || std::isalnum(u) || c == '-' || c == '.' || c == '_' || also.find(c) != std::string_view::npos) out += c;
        else out += '%', out += kHex[u >> 4], out += kHex[u & 15];
    }
    return out;
}

std::string unpercent(std::string_view s) {
    auto hex = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && hex(s[i + 1]) >= 0 && hex(s[i + 2]) >= 0) out += static_cast<char>(hex(s[i + 1]) * 16 + hex(s[i + 2])), i += 2;
        else out += s[i];
    }
    return out;
}

bool number(std::string_view s, u32* out) {
    if (s.empty() || s.size() > 9 || !std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; })) return false;
    *out = static_cast<u32>(std::strtoul(std::string(s).c_str(), nullptr, 10));
    return true;
}

// Text as Markdown says it: what would be a mark of its own with a
// backslash before it (blit's notes: # a tag, $ math, [[ a link).
std::string said(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        const bool starts = i == 0 || s[i - 1] == ' ';
        bool mark = std::string_view("\\`*[]<$~|=").find(c) != std::string_view::npos && !(c == '=' && !(i + 1 < s.size() && s[i + 1] == '=')) && !(c == '~' && !(i + 1 < s.size() && s[i + 1] == '~'));
        if (c == '_') mark = i == 0 || i + 1 == s.size() || !alnum(s[i - 1]) || !alnum(s[i + 1]);
        if (c == '#') mark = starts;
        if (c == '&') mark = i + 1 < s.size() && (std::isalpha(static_cast<unsigned char>(s[i + 1])) || s[i + 1] == '#');
        if (i == 0 && (c == '>' || c == '-' || c == '+' || c == ':')) mark = true;
        // ("4. " or "4) " at the start is a list's)
        if ((c == '.' || c == ')') && i > 0 && i <= 9 && (i + 1 == s.size() || s[i + 1] == ' ') && std::ranges::all_of(s.substr(0, i), [](char d) { return d >= '0' && d <= '9'; })) mark = true;
        if (mark) out += '\\';
        out += c;
    }
    return out;
}

std::string_view leaf(std::string_view path) { return path.substr(path.find_last_of('/') + 1); }

bool is_pdf(std::string_view path) {
    if (path.size() < 5) return false;
    const std::string_view e = path.substr(path.size() - 4);
    return e[0] == '.' && (e[1] | 32) == 'p' && (e[2] | 32) == 'd' && (e[3] | 32) == 'f' && path[path.size() - 5] != '/';
}

}  // namespace

std::string pdf_passage_key(std::string_view text, std::vector<u32>* from) {
    std::string out;
    out.reserve(text.size());
    if (from) from->clear();
    for (size_t i = 0; i < text.size();) {
        size_t len = 1;
        const char* as = plain(text.substr(i), &len);
        for (const char c : as ? std::string_view(as) : text.substr(i, 1)) {
            if (space(c)) continue;
            out += c;
            if (from) from->push_back(static_cast<u32>(i));
        }
        i += len;
    }
    return out;
}

PdfPassage pdf_passage_of(int page, std::string_view first, size_t from, int page2, std::string_view last, size_t to) {
    PdfPassage p;
    p.page = page, p.page2 = std::max(page, page2);
    from = std::min(from, first.size()), to = std::min(to, last.size());
    const bool one = page2 <= page;
    if (one) to = std::max(to, from);
    p.at = static_cast<u32>(pdf_passage_key(first.substr(0, from)).size());
    p.to = static_cast<u32>(pdf_passage_key(last.substr(0, to)).size());
    auto flat = [](std::string_view s) {
        std::string l = one_line(s);
        std::ranges::replace(l, '\n', ' ');
        return l;
    };
    const std::string all = flat(one ? first.substr(from, to - from) : first.substr(from));
    p.start = first_words(all);
    if (!one) p.end = last_words(flat(last.substr(0, to)));
    else if (p.start.size() < all.size()) p.end = last_words(all);
    if (one && p.start.size() + p.end.size() >= all.size() && all.size() <= 2 * kMostStart) p.start = all, p.end.clear();
    return p;
}

PdfPlace pdf_passage_find(const PdfPassage& p, int pages, const std::function<std::string_view(int)>& text) {
    PdfPlace out;
    const std::string start = pdf_passage_key(p.start), end = pdf_passage_key(p.end);
    if (start.empty() || pages <= 0) return out;
    // Where `what` is in `key` from `least` on, nearest to `near`.
    auto nearest = [](const std::string& key, const std::string& what, size_t least, size_t near) -> std::optional<size_t> {
        std::optional<size_t> best;
        auto far = [&](size_t at) { return at > near ? at - near : near - at; };
        for (size_t at = key.find(what, least); at != std::string::npos; at = key.find(what, at + 1)) {
            if (!best || far(at) < far(*best)) best = at;
            else if (at > near) break;
        }
        return best;
    };
    const int far = start.size() + end.size() >= kKnown ? kFar : 0;
    for (int d = 0; d <= far; ++d)
        for (const int page : {p.page + d, p.page - d}) {
            if (page < 0 || page >= pages || (d == 0 && page != p.page) || (d == 0 && out.page >= 0)) continue;
            std::vector<u32> from;
            const std::string_view t = text(page);
            const std::string key = pdf_passage_key(t, &from);
            const std::optional<size_t> at = nearest(key, start, 0, p.at);
            if (!at) continue;
            const auto byte_after = [](std::string_view of, const std::vector<u32>& bytes, size_t last) {
                size_t b = bytes[last] + 1;
                while (b < of.size() && cont(of[b])) ++b;
                return static_cast<u32>(b);
            };
            out = {page, page, from[*at], byte_after(t, from, *at + start.size() - 1)};
            if (end.empty()) return out;
            // Its end: on the page it was on (as far from this one as it was),
            // or, the text having run on, on the next.
            const int same = page + std::max(0, p.page2 - p.page);
            for (const int last : {same, same + 1, same - 1}) {
                if (last < page || last >= pages) continue;
                std::vector<u32> from2;
                const std::string_view t2 = text(last);
                const std::string key2 = pdf_passage_key(t2, &from2);
                const size_t shift = last == page && *at > p.at ? *at - p.at : 0, back = last == page && p.at > *at ? p.at - *at : 0;
                const size_t near = p.to + shift >= end.size() + back ? p.to + shift - end.size() - back : 0;
                const size_t least = last == page ? (*at + start.size() > end.size() ? std::max(*at, *at + start.size() - end.size()) : *at) : 0;
                if (const std::optional<size_t> e = nearest(key2, end, least, last == same ? near : 0)) {
                    out.page2 = last, out.to = byte_after(t2, from2, *e + end.size() - 1);
                    break;
                }
            }
            return out;
        }
    return out;
}

std::string pdf_link(std::string_view path, const PdfPassage& p) {
    std::string out = percent(path, "/~:@+,=!") + "#page=" + std::to_string(p.page + 1);
    if (p.start.empty()) return out;
    out += "&text=" + percent(p.start, "");
    if (!p.end.empty()) out += "," + percent(p.end, "");
    if (p.page2 > p.page) out += "&to=" + std::to_string(p.page2 + 1);
    return out + "&at=" + std::to_string(p.at) + "-" + std::to_string(p.to);
}

bool pdf_link_read(std::string_view link, std::string* path, PdfPassage* p) {
    const size_t hash = link.find('#');
    if (hash == std::string_view::npos) return false;
    std::string file = unpercent(link.substr(0, hash));
    if (!is_pdf(file)) return false;
    // (https://.../x.pdf is the web's, file:///x.pdf this machine's; ssh:// a file of another's)
    if (const size_t scheme = file.find("://"); scheme != std::string::npos && file.find('/') > scheme) {
        if (file.starts_with("file:///")) file.erase(0, 7);
        else if (!file.starts_with("ssh://")) return false;
    }
    PdfPassage got;
    bool page = false;
    for (std::string_view rest = link.substr(hash + 1); !rest.empty();) {
        const size_t amp = rest.find('&');
        const std::string_view part = rest.substr(0, amp);
        rest = amp == std::string_view::npos ? std::string_view{} : rest.substr(amp + 1);
        const size_t eq = part.find('=');
        if (eq == std::string_view::npos) continue;
        const std::string_view key = part.substr(0, eq), value = part.substr(eq + 1);
        u32 n = 0;
        if (key == "page" && number(value, &n) && n > 0) {
            got.page = static_cast<int>(n) - 1, page = true;
        } else if (key == "to" && number(value, &n) && n > 0) {
            got.page2 = static_cast<int>(n) - 1;
        } else if (key == "text") {
            const size_t comma = value.find(',');
            got.start = unpercent(value.substr(0, comma));
            if (comma != std::string_view::npos) got.end = unpercent(value.substr(comma + 1));
        } else if (key == "at") {
            const size_t dash = value.find('-');
            if (number(value.substr(0, dash), &n)) got.at = n;
            if (dash != std::string_view::npos && number(value.substr(dash + 1), &n)) got.to = n;
        }
    }
    if (!page) return false;
    got.page2 = std::max(got.page, got.page2);
    if (path) *path = std::move(file);
    if (p) *p = std::move(got);
    return true;
}

std::string pdf_link_from(std::string_view link, std::string_view dir) {
    const std::string_view file = link.substr(0, link.find('#'));
    if (dir.empty() || file.starts_with('/') || file.starts_with("~/") || file.find("://") != std::string_view::npos) return std::string(link);
    return percent(dir, "/~:@+,=!") + (dir.ends_with('/') ? "" : "/") + std::string(link);
}

std::string pdf_passage_words(const PdfPassage& p) {
    // (Its longer end, as whole words: the first of its start and the last
    // of its end may be cut.)
    const bool all = p.end.empty();
    std::vector<std::string> words;
    std::string w;
    for (const char c : p.start + " ") {
        if (!space(c)) w += c == '"' ? ' ' : c;
        else if (!w.empty()) words.push_back(std::move(w)), w.clear();
    }
    if (!words.empty()) words.erase(words.begin());
    if (all && !words.empty()) words.pop_back();
    if (words.size() < 3) return {};
    std::string out;
    for (const std::string& one : words) out += (out.empty() ? "" : " ") + one;
    return out;
}

std::string pdf_passage_entry(std::string_view text, std::string_view path, const PdfPassage& p) {
    const std::string flat = one_line(text);
    if (flat.empty()) return {};
    std::string out;
    for (size_t at = 0; at <= flat.size();) {
        const size_t nl = std::min(flat.find('\n', at), flat.size());
        out += "> " + said(std::string_view(flat).substr(at, nl - at)) + "\n>\n";
        at = nl + 1;
    }
    std::string name(leaf(path));
    if (is_pdf(name)) name.resize(name.size() - 4);
    out += "> [" + said(name) + (p.page2 > p.page ? ", pages " + std::to_string(p.page + 1) + "-" + std::to_string(p.page2 + 1) : ", page " + std::to_string(p.page + 1)) + "](" + pdf_link(path, p) + ")\n";
    return out;
}

std::string pdf_passage_note(std::string_view path) {
    std::string name(leaf(path));
    if (is_pdf(name)) name.resize(name.size() - 4);
    // (What a note's name cannot have in it: note_new_file.)
    for (char& c : name)
        if (std::string_view("[]|#\\:").find(c) != std::string_view::npos || static_cast<unsigned char>(c) < 0x20 || c == 0x7F) c = ' ';
    while (name.starts_with('.') || name.starts_with(' ')) name.erase(0, 1);
    while (name.ends_with(' ')) name.pop_back();
    return (name.empty() ? std::string("PDF") : name) + ".md";
}

}  // namespace blit
