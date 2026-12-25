#include "fuzzy.hpp"

#include "finder.hpp"  // (FindScope::matches: a filter's glob)

#include <algorithm>
#include <cstring>

#include "utf8.hpp"

namespace blit {

namespace {

inline u8 low(u8 c) { return static_cast<u8>(c - 'A') < 26 ? static_cast<u8>(c + 32) : c; }
inline bool is_lower(u8 c) { return static_cast<u8>(c - 'a') < 26; }
inline bool is_upper(u8 c) { return static_cast<u8>(c - 'A') < 26; }
inline bool is_digit(u8 c) { return static_cast<u8>(c - '0') < 10; }

// The numbers are fzf's: a matched letter is worth 16, a gap costs 3 to open
// and 1 for each letter more, and where a letter stands earns a bonus.
constexpr int kMatch = 16, kGapStart = -3, kGapMore = -1;
constexpr int kAfterSlash = 9, kAfterMark = 8, kHump = 7, kInRun = 4;
constexpr int kFirstTimes = 2;  // the first letter's bonus counts double
constexpr int kInName = 40;     // a term found in the file's name alone

// What a letter earns for where it stands: at the start of the text or
// after a slash, after another mark that parts words, or at a hump (a
// capital after a small letter, a digit after a letter).
inline int place_bonus(u8 before, u8 c) {
    if (before == 0 || before == '/') return kAfterSlash;
    if (before == '_' || before == '-' || before == '.' || before == ' ') return kAfterMark;
    if ((is_lower(before) && is_upper(c)) || (!is_digit(before) && is_digit(c))) return kHump;
    return 0;
}

// How common each byte is in prose and in code, roughly: its place in this
// list, the commonest first. A byte that is not in it (a capital, most
// marks) is rarer than all that are.
constexpr std::string_view kByCommonness = " etaoinsrlcdupmhfgbyvw.,()_;=k\"x0-1/:2*q{}j<>z'&[]+!3456789|#%\\?@^`~$";
struct Rarity {
    u8 rank[256];
    constexpr Rarity() : rank{} {
        for (u8& r : rank) r = 255;
        for (size_t i = 0; i < kByCommonness.size(); ++i) rank[static_cast<u8>(kByCommonness[i])] = static_cast<u8>(i);
    }
};
constexpr Rarity kRarity;

inline bool in_word(u8 c) { return is_lower(low(c)) || is_digit(c) || c == '_' || c >= 0x80; }

constexpr std::string_view kExtSign = "ext:";

// What comes after "ext:", as a filter keeps it (in lower case, no dots in
// front, no empty ones); false if it is no list of extensions.
bool extensions(std::string_view s, std::string* out) {
    out->clear();
    for (size_t at = 0; at <= s.size();) {
        const size_t comma = std::min(s.find(',', at), s.size());
        std::string_view one = s.substr(at, comma - at);
        while (one.starts_with('.')) one.remove_prefix(1);
        for (const char c : one)
            if (!in_word(static_cast<u8>(c)) && c != '+' && c != '-' && c != '.') return false;
        if (!one.empty()) {
            if (!out->empty()) *out += ',';
            for (const char c : one) *out += static_cast<char>(low(static_cast<u8>(c)));
        }
        at = comma + 1;
    }
    return true;
}

FuzzyTerm word_term(std::string_view w, FuzzyTerm::Kind kind = FuzzyTerm::kWord) {
    FuzzyTerm t;
    t.kind = kind;
    t.text = std::string(w);
    for (const char c : t.text) t.exact_case = t.exact_case || is_upper(static_cast<u8>(c));
    return t;
}

// One word typed, read: a term, or none (a filter with nothing in it yet).
bool read_term(std::string_view w, FuzzyTerm* out) {
    const size_t signs = w.find_first_not_of('\\');
    if (signs != std::string_view::npos && signs > 0) {  // a sign after a backslash is no sign
        const std::string_view rest = w.substr(signs);
        if (rest[0] == '!' || rest[0] == '@' || rest[0] == '#' || rest.starts_with(kExtSign)) w.remove_prefix(1);
        *out = word_term(w);
        return true;
    }
    const bool leaves_out = w.starts_with('!');
    const std::string_view what = leaves_out ? w.substr(1) : w;
    if (std::string list; what.starts_with(kExtSign) && extensions(what.substr(kExtSign.size()), &list)) {
        out->kind = leaves_out ? FuzzyTerm::kNotExt : FuzzyTerm::kExt;
        out->exact_case = out->word = false;
        out->text = std::move(list);
        return !out->text.empty();
    }
    *out = word_term(what, leaves_out ? FuzzyTerm::kNot : FuzzyTerm::kWord);
    return !what.empty();
}

template <class F>
void each_word(std::string_view typed, F&& f) {
    for (size_t i = 0; i < typed.size();) {
        while (i < typed.size() && typed[i] == ' ') ++i;
        size_t e = i;
        while (e < typed.size() && typed[e] != ' ') ++e;
        if (e > i) f(typed.substr(i, e - i));
        i = e;
    }
}

template <class F>
bool any_extension(std::string_view list, F&& f) {
    for (size_t at = 0; at < list.size();) {
        const size_t comma = std::min(list.find(',', at), list.size());
        if (f(list.substr(at, comma - at))) return true;
        at = comma + 1;
    }
    return false;
}

// Does a path's file have one of the extensions ("ext:gz" and "ext:tar.gz"
// both take a.tar.gz)? A name that is all extension (.gitignore) has none.
bool path_has(std::string_view path, std::string_view list) {
    const std::string_view name = path.substr(path.rfind('/') + 1);  // (npos + 1: all of it)
    return any_extension(list, [&](std::string_view ext) {
        if (name.size() < ext.size() + 2 || name[name.size() - ext.size() - 1] != '.') return false;
        return find_text(name, ext, true, name.size() - ext.size()) != std::string_view::npos;
    });
}

// Does a text name a file with one of them: "src/a.cpp:12  said here"?
bool text_has(std::string_view text, std::string_view list) {
    return any_extension(list, [&](std::string_view ext) {
        for (size_t at = 0; (at = find_text(text, ext, true, at)) != std::string_view::npos; ++at) {
            const size_t end = at + ext.size();
            if (at < 2 || text[at - 1] != '.' || text[at - 2] == ' ' || text[at - 2] == '/') continue;
            if (end < text.size() && (in_word(static_cast<u8>(text[end])) || (text[end] == '.' && end + 1 < text.size() && in_word(static_cast<u8>(text[end + 1]))))) continue;
            return true;
        }
        return false;
    });
}

// Does a filter let a path in?
bool lets_path(const FuzzyTerm& t, std::string_view path) {
    if (t.kind != FuzzyTerm::kNot) return path_has(path, t.text) == (t.kind == FuzzyTerm::kExt);
    if (!t.text.ends_with('/') && t.text.find('*') == std::string::npos) return find_text(path, t.text, !t.exact_case) == std::string_view::npos;
    if (t.exact_case) return !FindScope::matches(t.text, path);
    std::string lower(path);
    for (char& c : lower) c = static_cast<char>(low(static_cast<u8>(c)));
    return !FindScope::matches(t.text, lower);
}

bool lets_text(const FuzzyTerm& t, std::string_view text) {
    if (t.kind == FuzzyTerm::kNot) return find_text(text, t.text, !t.exact_case) == std::string_view::npos;
    return text_has(text, t.text) == (t.kind == FuzzyTerm::kExt);
}

// Is what comes after a "!" a path or a glob, and not code ("!ready",
// "!*p", "!(a/b)")?
bool like_path(std::string_view s) {
    for (const char c : s)
        if (!in_word(static_cast<u8>(c)) && std::string_view("/.*?-+").find(c) == std::string_view::npos) return false;
    if (s.find('/') != std::string_view::npos) return s.find_first_not_of("/*.") != std::string_view::npos;
    const size_t star = s.find('*');
    return star != std::string_view::npos && s.size() > 1 && (star > 0 || (s[1] == '.' && s.size() > 2));
}

}  // namespace

bool fuzzy_word_starts(const FuzzyTerm& term, std::string_view text) {
    const size_t m = term.text.size(), n = text.size();
    if (m == 0 || term.filter()) return true;
    if (m > n) return false;
    const u8* p = reinterpret_cast<const u8*>(term.text.data());
    const u8* t = reinterpret_cast<const u8*>(text.data());
    auto same = [&](size_t ti, size_t pi) { return (term.exact_case ? t[ti] : low(t[ti])) == p[pi]; };
    auto starts = [&](size_t ti) { return place_bonus(ti ? t[ti - 1] : 0, t[ti]) > 0 || (ti && t[ti - 1] == '('); };
    for (size_t i = 0; i + m <= n; ++i) {  // whole
        size_t k = 0;
        while (k < m && same(i + k, k)) ++k;
        if (k == m) return true;
    }
    // Where each letter can be: the first at a word's start; each after it
    // just after one of the letter before's places, or at a word's start
    // past the first of them.
    std::vector<u8> here(n, 0), next(n, 0);
    size_t first = n;
    for (size_t i = 0; i < n; ++i)
        if (same(i, 0) && starts(i)) here[i] = 1, first = std::min(first, i);
    for (size_t k = 1; k < m && first < n; ++k) {
        size_t now = n;
        for (size_t i = first + 1; i < n; ++i) {
            next[i] = same(i, k) && (here[i - 1] || starts(i));
            if (next[i]) now = std::min(now, i);
        }
        std::fill(here.begin(), here.end(), 0);
        here.swap(next);
        first = now;
    }
    return first < n;
}

std::vector<FuzzyTerm> fuzzy_terms(std::string_view typed) {
    std::vector<FuzzyTerm> out;
    each_word(typed, [&](std::string_view w) {
        if (FuzzyTerm t; read_term(w, &t)) out.push_back(std::move(t));
    });
    return out;
}

std::vector<FuzzyTerm> plain_terms(std::string_view typed) {
    std::vector<FuzzyTerm> out;
    each_word(typed, [&](std::string_view w) { out.push_back(word_term(w)); });
    return out;
}

std::string fuzzy_words(std::string_view typed) {
    std::string out;
    for (const FuzzyTerm& t : fuzzy_terms(typed))
        if (!t.filter()) out += (out.empty() ? "" : " ") + t.text;
    return out;
}

RowFilter row_filter(std::string_view typed) {
    RowFilter f;
    std::string low_case(typed);
    for (char& c : low_case) c = static_cast<char>(low(static_cast<u8>(c)));
    // (With no sign in it, as it was typed: a space at its end is looked for too.)
    if (low_case.find_first_of("!\\") == std::string::npos && low_case.find(kExtSign) == std::string::npos) {
        if (low_case.find_first_not_of(' ') != std::string::npos) f.words = std::move(low_case);
        return f;
    }
    f.words = fuzzy_words(low_case);
    for (FuzzyTerm& t : fuzzy_terms(low_case))
        if (t.filter()) f.filters.push_back(std::move(t));
    return f;
}

bool RowFilter::has_words(std::initializer_list<std::string_view> texts) const {
    return words.empty() || std::ranges::any_of(texts, [&](std::string_view t) { return find_text(t, words, true) != std::string_view::npos; });
}

bool RowFilter::lets(std::initializer_list<std::string_view> texts) const {
    return std::ranges::all_of(filters, [&](const FuzzyTerm& f) {
        auto in = [&](std::string_view t) { return lets_text(f, t); };
        return f.kind == FuzzyTerm::kExt ? std::ranges::any_of(texts, in) : std::ranges::all_of(texts, in);
    });
}

TextAsked text_asked(std::string_view typed) {
    TextAsked out;
    // (What is left keeps its own spaces: a word taken out takes those after it.)
    for (size_t i = 0; i < typed.size();) {
        const size_t from = i;
        while (i < typed.size() && typed[i] == ' ') ++i;
        const size_t at = i;
        while (i < typed.size() && typed[i] != ' ') ++i;
        const std::string_view w = typed.substr(at, i - at);
        const size_t signs = std::min(w.find_first_not_of('\\'), w.size());
        const std::string_view sign = w.substr(signs), what = sign.starts_with('!') ? sign.substr(1) : sign;
        std::string list;
        if (w == "!" && i == typed.size() && from > 0) continue;  // (a filter begun after the words: not looked for yet)
        const bool ext = what.starts_with(kExtSign) && extensions(what.substr(kExtSign.size()), &list);
        if (!ext && !(sign.starts_with('!') && like_path(what))) {
            out.text += typed.substr(from, i - from);
        } else if (signs > 0) {  // (one backslash is the way to look for it as it stands)
            out.text += typed.substr(from, at - from);
            out.text += w.substr(1);
        } else if (FuzzyTerm t; read_term(w, &t)) {
            out.filters.push_back(std::move(t));
        }
    }
    if (!out.filters.empty())  // (and no space is left where one was, at either end)
        while (out.text.starts_with(' ')) out.text.erase(0, 1);
    return out;
}

bool fuzzy_narrows(std::span<const FuzzyTerm> was, std::span<const FuzzyTerm> now) {
    if (was.size() > now.size()) return false;
    for (size_t i = 0; i < was.size(); ++i)
        if (was[i].filter() || now[i].filter() ? was[i] != now[i] : !now[i].text.starts_with(was[i].text)) return false;
    return true;
}

std::string filters_said(std::span<const FuzzyTerm> terms) {
    std::string only, without;
    for (const FuzzyTerm& t : terms) {
        if (!t.filter()) continue;
        std::string& to = t.kind == FuzzyTerm::kExt ? only : without;
        auto add = [&](std::string_view dot, std::string_view s) {
            if (!to.empty()) to += ", ";
            to.append(dot).append(s);
        };
        if (t.kind == FuzzyTerm::kNot) add("", t.text);
        else (void)any_extension(t.text, [&](std::string_view e) { return add(".", e), false; });
    }
    if (!only.empty()) only = "only " + only;
    if (!without.empty()) without = "without " + without;
    return only + (only.empty() || without.empty() ? "" : ", ") + without;
}

int fuzzy_score(const FuzzyTerm& term, std::string_view text, std::vector<u32>* at) {
    const size_t m = term.text.size(), n = text.size();
    if (m == 0) return 0;
    if (term.filter()) return lets_text(term, text) ? 0 : -1;
    if (m > n) return -1;
    const u8* p = reinterpret_cast<const u8*>(term.text.data());
    const u8* t = reinterpret_cast<const u8*>(text.data());
    const bool exact = term.exact_case;
    auto same = [&](size_t ti, size_t pi) { return (exact ? t[ti] : low(t[ti])) == p[pi]; };

    // Forward: the first place by which all the letters have been found,
    // each taken as early as it comes.
    size_t pi = 0, first = 0, end = 0;
    for (size_t i = 0; i < n; ++i) {
        if (!same(i, pi)) continue;
        if (pi == 0) first = i;
        if (++pi == m) {
            end = i + 1;
            break;
        }
    }
    if (pi < m) return -1;
    // Backward from there: the latest place they can start and still end
    // there, which is the closest fit.
    size_t tight = first;
    pi = m;
    for (size_t i = end; i-- > first;) {
        if (same(i, pi - 1) && --pi == 0) {
            tight = i;
            break;
        }
    }
    // The score of the letters taken as early as they come from `start`.
    auto score_from = [&](size_t start, std::vector<u32>* where) {
        int score = 0, run = 0, run_bonus = 0;
        bool gap = false;
        size_t k = 0;
        for (size_t i = start; i < end && k < m; ++i) {
            if (same(i, k)) {
                int bonus = place_bonus(i ? t[i - 1] : 0, t[i]);
                if (run == 0) {
                    run_bonus = bonus;
                } else {
                    // Letters in a run share the bonus of the letter the run began with.
                    if (bonus >= kAfterMark && bonus > run_bonus) run_bonus = bonus;
                    bonus = std::max({bonus, run_bonus, kInRun});
                }
                score += kMatch + (k == 0 ? bonus * kFirstTimes : bonus);
                if (where) where->push_back(static_cast<u32>(i));
                gap = false;
                ++run;
                ++k;
            } else {
                score += gap ? kGapMore : kGapStart;
                gap = true;
                run = 0;
                run_bonus = 0;
            }
        }
        return score;
    };
    // Two ways to lay the letters on the text: from the first place the
    // first letter is (which is where a name starts, if it starts with it),
    // and the closest fit. The better one counts.
    const int close = score_from(tight, nullptr);
    const int early = tight == first ? close : score_from(first, nullptr);
    if (at) score_from(early > close ? first : tight, at);
    return std::max(early, close);
}

int fuzzy_path_score(std::span<const FuzzyTerm> terms, std::string_view path, std::vector<u32>* at) {
    const size_t slash = path.rfind('/');
    const size_t name = slash == std::string_view::npos ? 0 : slash + 1;
    int total = 0;
    bool words = false;
    for (const FuzzyTerm& term : terms) {
        if (term.filter()) {
            if (!lets_path(term, path)) return -1;
            continue;
        }
        words = true;
        int best = -1;
        // In the file's name alone, if it is all there (and no folder was typed).
        if (name > 0 && term.text.find('/') == std::string::npos) {
            const size_t mark = at ? at->size() : 0;
            const int s = fuzzy_score(term, path.substr(name), at);
            if (s >= 0) {
                best = s + kInName;
                if (at)
                    for (size_t i = mark; i < at->size(); ++i) (*at)[i] += static_cast<u32>(name);
            }
        }
        if (best < 0) {
            best = fuzzy_score(term, path, at);
            if (best < 0) return -1;
            if (name == 0) best += kInName;  // (a file at the top is all name)
        }
        total += best;
    }
    // Of equals, the one nearer the top and the shorter.
    // (With filters alone, all are as good as each other.)
    return (words ? total : kInName) - static_cast<int>(std::min<size_t>(path.size(), 240) / 16);
}

bool word_starts(std::string_view s, size_t at) {
    return at < s.size() && word_class(decode_utf8(reinterpret_cast<const u8*>(s.data()) + at, s.size() - at).cp) >= 2;
}

bool word_ends(std::string_view s, size_t end) {
    if (end == 0) return false;
    size_t at = end - 1;
    while (at > 0 && end - at < 4 && is_cont(static_cast<u8>(s[at]))) --at;
    return word_starts(s.substr(0, end), at);
}

size_t find_term(std::string_view hay, const FuzzyTerm& term, size_t from) {
    if (!term.word) return find_text(hay, term.text, !term.exact_case, from);
    // A whole word: the next place it is that has no word's character just before or just after it.
    for (size_t at = from;;) {
        const size_t hit = find_text(hay, term.text, !term.exact_case, at);
        if (hit == std::string_view::npos) return hit;
        const size_t end = hit + term.text.size();
        const bool starts = !word_ends(hay, hit) || !word_starts(term.text, 0);
        const bool ends = !word_starts(hay, end) || !word_ends(term.text, term.text.size());
        if (starts && ends) return hit;
        at = hit + 1;
    }
}

size_t find_text(std::string_view hay, std::string_view needle, bool any_case, size_t from, size_t until) {
    const size_t m = needle.size();
    if (m == 0 || hay.size() < m) return std::string_view::npos;
    const size_t end = std::min(until, hay.size() - m + 1);  // past the last place it could start
    if (from >= end) return std::string_view::npos;
    // The text is passed over by looking for one byte of the needle, with
    // memchr, and the needle is compared only where that byte is. The byte
    // looked for is the needle's rarest (an "x" rather than an "e"): the
    // fewer places it is, the fewer comparisons and the longer memchr runs.
    auto rank = [&](u8 b) { return kRarity.rank[any_case ? low(b) : b]; };
    size_t k = 0;
    for (size_t i = 1; i < m; ++i)
        if (rank(static_cast<u8>(needle[i])) > rank(static_cast<u8>(needle[k]))) k = i;
    const u8 nk = static_cast<u8>(needle[k]);
    const char c = static_cast<char>(any_case ? low(nk) : nk);
    // (A letter of a needle that takes either case may be either in the text.)
    const char other = any_case && is_lower(static_cast<u8>(c)) ? static_cast<char>(c - 32) : c;
    const char* const base = hay.data();
    const char* const first = base + from + k;  // the first place that byte could be,
    const char* const last = base + end - 1 + k;  // and the last
    auto same = [&](const char* at) {
        if (!any_case) return std::memcmp(at, needle.data(), m) == 0;
        for (size_t i = 0; i < m; ++i)
            if (low(static_cast<u8>(at[i])) != low(static_cast<u8>(needle[i]))) return false;
        return true;
    };
    // The two cases are looked for separately, each from where it was last
    // found, so that a rare one is not searched for again and again.
    const char* a = static_cast<const char*>(std::memchr(first, c, static_cast<size_t>(last - first) + 1));
    const char* b = other != c ? static_cast<const char*>(std::memchr(first, other, static_cast<size_t>(last - first) + 1)) : nullptr;
    while (a || b) {
        const bool lower = a && (!b || a < b);
        const char* const p = lower ? a : b;
        if (same(p - k)) return static_cast<size_t>(p - k - base);
        const char* const next = p + 1;
        const char* found = next > last ? nullptr : static_cast<const char*>(std::memchr(next, lower ? c : other, static_cast<size_t>(last - next) + 1));
        (lower ? a : b) = found;
    }
    return std::string_view::npos;
}

}  // namespace blit
