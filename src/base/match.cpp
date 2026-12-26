#include "match.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>
#include <vector>

#include "common.hpp"

namespace blit {

// ---------------------------------------------------------------- Lua patterns
// A port of the matcher in Lua's lstrlib.c (captures and back-references
// included; %b and %f not).

namespace {

struct Lua {
    Lua(const char* text_end_, const char* pat_end_) : text_end(text_end_), pat_end(pat_end_) {}
    const char* text_end;
    const char* pat_end;
    int depth = 0;
    // The captures open and closed so far: where each starts, and its length
    // (kOpen: not closed yet; kPosition: "()", a place alone).
    static constexpr ptrdiff_t kOpen = -1, kPosition = -2;
    struct Capture {
        const char* at;
        ptrdiff_t len;
    } caps[kMaxLuaCaptures];  // (only those below level are ever read)
    int level = 0;
    // A pattern like ".-.-.-x" can take time exponential in the text, so the
    // work is capped; running out ends the search as no match.
    static constexpr long kBudget = 1 << 18;
    long steps = 0;
    bool unsupported = false;

    static bool in_class(int c, int cl) {
        bool r;
        switch (std::tolower(cl)) {
            case 'a': r = std::isalpha(c); break;
            case 'c': r = std::iscntrl(c); break;
            case 'd': r = std::isdigit(c); break;
            case 'g': r = std::isgraph(c); break;
            case 'l': r = std::islower(c); break;
            case 'p': r = std::ispunct(c); break;
            case 's': r = std::isspace(c); break;
            case 'u': r = std::isupper(c); break;
            case 'w': r = std::isalnum(c); break;
            case 'x': r = std::isxdigit(c); break;
            default: return cl == c;
        }
        return std::isupper(cl) ? !r : r;
    }

    // End of the single-character pattern item starting at p.
    const char* item_end(const char* p) {
        if (p >= pat_end) return p;
        const char c = *p++;
        if (c == '%') return p < pat_end ? p + 1 : p;
        if (c == '[') {
            if (p < pat_end && *p == '^') ++p;
            do {  // the first character after [ or [^ is always literal
                if (p >= pat_end) {  // no closing ]
                    unsupported = true;
                    return pat_end;
                }
                if (*p++ == '%' && p < pat_end) ++p;
            } while (p >= pat_end || *p != ']');
            return p + 1;
        }
        return p;
    }

    bool in_set(int c, const char* p, const char* ec) {  // p at '[', ec at ']'
        bool sig = true;
        if (*(p + 1) == '^') {
            sig = false;
            ++p;
        }
        while (++p < ec) {
            if (*p == '%') {
                ++p;
                if (in_class(c, static_cast<unsigned char>(*p))) return sig;
            } else if (*(p + 1) == '-' && p + 2 < ec) {
                p += 2;
                if (static_cast<unsigned char>(*(p - 2)) <= c && c <= static_cast<unsigned char>(*p)) return sig;
            } else if (static_cast<unsigned char>(*p) == c) {
                return sig;
            }
        }
        return !sig;
    }

    bool single(const char* s, const char* p, const char* ep) {
        if (s >= text_end) return false;
        const int c = static_cast<unsigned char>(*s);
        switch (*p) {
            case '.': return true;
            case '%': return in_class(c, static_cast<unsigned char>(*(p + 1)));
            case '[': return in_set(c, p, ep - 1);
            default: return static_cast<unsigned char>(*p) == c;
        }
    }

    // Matches the pattern from p against the text from s; returns where the
    // match ends, or null.
    const char* match(const char* s, const char* p) {
        if (unsupported || ++steps > kBudget) {
            unsupported = true;
            return nullptr;
        }
        if (++depth > 200) {
            --depth;
            return nullptr;
        }
        const char* result = nullptr;
        for (;;) {
            if (p >= pat_end) {
                result = s;
                break;
            }
            if (*p == '(') {
                const bool position = p + 1 < pat_end && *(p + 1) == ')';
                result = open_capture(s, position ? p + 2 : p + 1, position ? kPosition : kOpen);
                break;
            }
            if (*p == ')') {
                result = close_capture(s, p + 1);
                break;
            }
            if (*p == '$' && p + 1 == pat_end) {
                result = s == text_end ? s : nullptr;
                break;
            }
            if (*p == '%' && p + 1 < pat_end && (*(p + 1) == 'b' || *(p + 1) == 'f')) {
                unsupported = true;
                break;
            }
            if (*p == '%' && p + 1 >= pat_end) {  // a pattern cannot end in a lone %
                unsupported = true;
                break;
            }
            if (*p == '%' && *(p + 1) >= '0' && *(p + 1) <= '9') {  // %1: what capture 1 took, again
                const int l = *(p + 1) - '1';
                if (l < 0 || l >= level || caps[l].len == kOpen) {
                    unsupported = true;
                    break;
                }
                const ptrdiff_t len = caps[l].len == kPosition ? 0 : caps[l].len;
                if (text_end - s < len || std::memcmp(caps[l].at, s, static_cast<size_t>(len)) != 0) break;
                s += len;
                p += 2;
                continue;
            }
            const char* ep = item_end(p);
            if (unsupported) break;
            const char q = ep < pat_end ? *ep : '\0';
            if (q == '?') {
                if (single(s, p, ep)) {
                    if (const char* r = match(s + 1, ep + 1)) {
                        result = r;
                        break;
                    }
                }
                p = ep + 1;
                continue;
            }
            if (q == '+' || q == '*') {
                if (q == '+' && !single(s, p, ep)) break;
                const char* from = q == '+' ? s + 1 : s;
                ptrdiff_t n = 0;
                while (single(from + n, p, ep)) ++n;
                for (; n >= 0; --n)  // longest first
                    if (const char* r = match(from + n, ep + 1)) {
                        result = r;
                        break;
                    }
                break;
            }
            if (q == '-') {  // shortest first
                for (;;) {
                    if (const char* r = match(s, ep + 1)) {
                        result = r;
                        break;
                    }
                    if (!single(s, p, ep)) break;
                    ++s;
                }
                break;
            }
            if (!single(s, p, ep)) break;
            ++s;
            p = ep;
        }
        --depth;
        return result;
    }

    const char* open_capture(const char* s, const char* p, ptrdiff_t what) {
        if (level >= kMaxLuaCaptures) {
            unsupported = true;
            return nullptr;
        }
        caps[level] = {s, what};
        ++level;
        const char* r = match(s, p);
        if (!r) --level;  // (undone, for the next try)
        return r;
    }

    const char* close_capture(const char* s, const char* p) {
        int l = level - 1;
        while (l >= 0 && caps[l].len != kOpen) --l;
        if (l < 0) {  // a ) with no ( before it
            unsupported = true;
            return nullptr;
        }
        caps[l].len = s - caps[l].at;
        const char* r = match(s, p);
        if (!r) caps[l].len = kOpen;
        return r;
    }

    // Where the pattern first matches from `from` on (searching, unless it
    // starts with ^); null if nowhere.
    const char* find(const char* from, std::string_view pattern) {
        const char* p = pattern.data();
        const bool anchored = !pattern.empty() && *p == '^';
        if (anchored) ++p;
        for (const char* s = from;; ++s) {
            level = 0;
            if (match(s, p)) return s;
            if (anchored || unsupported || s >= text_end) return nullptr;
        }
    }
};

}  // namespace

bool lua_match(std::string_view text, std::string_view pattern) {
    Lua m{text.data() + text.size(), pattern.data() + pattern.size()};
    return m.find(text.data(), pattern) != nullptr;
}

int lua_find(std::string_view text, std::string_view pattern, std::string_view* caps) {
    Lua m{text.data() + text.size(), pattern.data() + pattern.size()};
    if (!m.find(text.data(), pattern)) return -1;
    for (int i = 0; i < m.level; ++i) {
        const Lua::Capture& c = m.caps[i];
        caps[i] = c.len < 0 ? std::string_view(c.at, 0) : std::string_view(c.at, static_cast<size_t>(c.len));
    }
    return m.level;
}

int lua_pattern_check(std::string_view pattern, std::string* why) {
    int count = 0, open = 0;
    for (size_t i = pattern.starts_with('^') ? 1 : 0; i < pattern.size(); ++i) {
        const char c = pattern[i];
        if (c == '%') {
            if (i + 1 >= pattern.size()) return *why = "it ends in a lone %", -1;
            const char e = pattern[++i];
            if (e == 'b' || e == 'f') return *why = "%b and %f are not supported", -1;
            if (e >= '0' && e <= '9' && (e == '0' || e - '0' > count)) return *why = std::string("%") + e + " names no capture before it", -1;
        } else if (c == '[') {
            size_t j = i + 1;
            if (j < pattern.size() && pattern[j] == '^') ++j;
            do {  // (as item_end: the first character in a set is itself, ] included)
                if (j >= pattern.size()) break;
                if (pattern[j++] == '%' && j < pattern.size()) ++j;
            } while (j < pattern.size() && pattern[j] != ']');
            if (j >= pattern.size()) return *why = "a [ is not closed", -1;
            i = j;
        } else if (c == '(') {
            if (++count > kMaxLuaCaptures) return *why = "it has more than " + std::to_string(kMaxLuaCaptures) + " captures", -1;
            if (i + 1 < pattern.size() && pattern[i + 1] == ')') ++i;
            else ++open;
        } else if (c == ')') {
            if (--open < 0) return *why = "a ) closes no (", -1;
        }
    }
    if (open) return *why = "a ( is not closed", -1;
    return count;
}

}  // namespace blit
