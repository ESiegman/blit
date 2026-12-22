#include "checkfail.hpp"

#include <regex.h>

#include <algorithm>
#include <cctype>

#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

std::vector<std::string> words_of(std::string_view s) {
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size();) {
        if (!word_char(s[i])) {
            ++i;
            continue;
        }
        size_t e = i;
        while (e < s.size() && word_char(s[e])) ++e;
        std::string w(s.substr(i, e - i));
        if (std::ranges::find(out, w) == out.end()) out.push_back(std::move(w));
        i = e;
    }
    return out;
}

// A pattern's plain text: escapes that stand for a kind of character
// (\t, \d, \m ...) a space, those that quote one that character, classes
// ([0-9]) and a FileCheck {{regex}} or [[variable]] a space.
std::string plain_of(std::string_view p) {
    std::string out;
    for (size_t i = 0; i < p.size(); ++i) {
        if (p[i] == '\\' && i + 1 < p.size()) {
            ++i;
            out += std::isalnum(static_cast<unsigned char>(p[i])) ? ' ' : p[i];
        } else if (p.substr(i).starts_with("{{")) {
            const size_t e = p.find("}}", i);
            if (e == std::string_view::npos) break;
            i = e + 1;
            out += ' ';
        } else if (p.substr(i).starts_with("[[")) {
            const size_t e = p.find("]]", i);
            if (e == std::string_view::npos) break;
            i = e + 1;
            out += ' ';
        } else if (p[i] == '[') {
            const size_t e = p.find(']', i + 2);
            if (e == std::string_view::npos) {
                out += ' ';
                continue;
            }
            i = e;
            out += ' ';
        } else {
            out += p[i];
        }
    }
    return out;
}

}  // namespace

std::string suite_builds_sh(const std::vector<std::string>& more, std::string_view then) {
    std::string own;
    for (const std::string& m : more)
        if (!m.empty()) own += " " + sh_word(m);
    // (Of a build folder's own, the topmost: GCC's has a config.status in each of its parts.)
    return std::string(R"sh(blit_builds() {
set +f; root=$(pwd -P)
{ find . -maxdepth 3 \( -name node_modules -o -name '.?*' -o -name CMakeFiles -o -name testsuite \) -prune -o -type f \( -name CMakeCache.txt -o -name config.status \) -print 2>/dev/null
for f in ../*/CMakeCache.txt ../*/*/CMakeCache.txt; do [ -f "$f" ] || continue
h=$(sed -n 's/^CMAKE_HOME_DIRECTORY:INTERNAL=//p' "$f" | head -1); [ -n "$h" ] && h=$(cd "$h" 2>/dev/null && pwd -P); case "$h/" in "$root"/*) echo "$f" ;; esac; done
for f in ../*/config.status ../*/*/config.status; do [ -f "$f" ] || continue
h=$(sed -n "s/^srcdir='\{0,1\}\([^']*\)'\{0,1\}\$/\1/p" "$f" | head -1); h=$(cd "${f%/*}" 2>/dev/null && cd "${h:-.}" 2>/dev/null && pwd -P); case "$h/" in "$root"/*) echo "$f" ;; esac; done
} | sed 's#/[^/]*$##' | while IFS= read -r d; do (cd "$d" 2>/dev/null && pwd -P); done
for d in)sh") + (own.empty() ? " ''" : own) + R"sh(; do [ -n "$d" ] && (cd "$d" 2>/dev/null && pwd -P); done
}
IFS='
'; set -f; set -- $(blit_builds | LC_ALL=C sort -u | awk '{ for (d in seen) if (index($0, d "/") == 1) next; seen[$0] = 1; print }'); set +f
)sh" + std::string(then);
}

int nearest_line(const std::vector<CheckLine>& output, std::string_view pattern) {
    const std::vector<std::string> want = words_of(plain_of(pattern));
    if (want.empty()) return -1;
    size_t all = 0;
    for (const std::string& w : want) all += 2 + std::min<size_t>(w.size(), 6);
    int best = -1;
    size_t score = 0, spare = 0;
    for (size_t i = 0; i < output.size(); ++i) {
        const std::vector<std::string> have = words_of(output[i].text);
        size_t s = 0;
        for (const std::string& w : want) {
            size_t of = 0;
            for (const std::string& h : have) {
                size_t same = 0;
                while (same < h.size() && same < w.size() && h[same] == w[same]) ++same;
                if (same == w.size() && same == h.size()) of = std::max(of, 2 + std::min<size_t>(w.size(), 6));
                else if (same >= 3 && same * 2 > std::max(w.size(), h.size())) of = std::max(of, std::min<size_t>(same, 6));  // (addiw for addi)
            }
            s += of;
        }
        const size_t over = have.size() > want.size() ? have.size() - want.size() : 0;
        if (s > score || (s == score && s && over < spare)) best = static_cast<int>(i), score = s, spare = over;
    }
    return score * 3 >= all ? best : -1;
}

int pattern_in(std::string_view pattern, std::string_view line) {
    std::string p;
    bool in = false;
    for (size_t i = 0; i < pattern.size(); ++i) {
        const char c = pattern[i];
        if (c == '\\' && i + 1 < pattern.size()) {
            const char n = pattern[++i];
            switch (n) {
                case 't': p += '\t'; break;
                case 'n': p += '\n'; break;
                case 'd': p += in ? "0-9" : "[0-9]"; break;
                case 's': p += in ? "[:space:]" : "[[:space:]]"; break;
                case 'w': p += in ? "[:alnum:]_" : "[[:alnum:]_]"; break;
                case 'S': p += "[^[:space:]]"; break;
                case 'D': p += "[^0-9]"; break;
                case 'W': p += "[^[:alnum:]_]"; break;
                case 'm': p += "\\<"; break;
                case 'M': p += "\\>"; break;
                case 'y': p += "\\b"; break;
                default:
                    if (std::isalnum(static_cast<unsigned char>(n))) return -1;
                    if (in) p += n;  // (a backslash in an ERE's class is itself)
                    else p += '\\', p += n;
            }
            continue;
        }
        if (!in && c == '(' && pattern.substr(i).starts_with("(?")) {
            const char k = i + 2 < pattern.size() ? pattern[i + 2] : 0;
            if (k == ':') {
                p += '(', i += 2;
                continue;
            }
            const size_t e = pattern.find(')', i);
            if (k == 'n' && e == i + 3) {
                i = e;
                continue;
            }
            return -1;
        }
        if (!in && c == '?' && !p.empty() && (p.back() == '*' || p.back() == '+' || p.back() == '}')) continue;  // (lazy: the same lines have it)
        if (c == '[' && !in) in = true;
        else if (c == ']' && in && !p.ends_with('[') && !p.ends_with("[^")) in = false;
        p += c;
    }
    regex_t re;
    int flags = REG_EXTENDED | REG_NOSUB;
#if defined(REG_ENHANCED)
    flags |= REG_ENHANCED;  // (a Mac's: \< and \b)
#endif
    if (regcomp(&re, p.c_str(), flags) != 0) return -1;
    const int r = regexec(&re, std::string(line).c_str(), 0, nullptr, 0);
    regfree(&re);
    return r == 0;
}

std::string check_line(const CheckFailure& c) {
    std::string want = c.expected.substr(0, c.expected.find('\n'));
    if (want.size() > 120) want = want.substr(0, 117) + "...";
    std::string out = c.check;
    if (!c.why.empty()) out += (out.empty() ? "" : ": ") + c.why;
    if (!want.empty() && !c.in_words) out += (out.empty() ? "" : ": ") + std::string(str_trim(want));
    if (c.runs.size() > 40) out += " (in " + std::to_string(std::ranges::count(c.runs, ',') + 1) + " runs)";
    else if (!c.runs.empty()) out += " (" + c.runs + ")";
    return out;
}

CheckPage check_page(const std::string& test, const CheckFailure& c, size_t which, size_t of) {
    CheckPage p;
    u32 lines = 0;
    auto put = [&](std::string_view s, u8 style) {
        p.off.push_back(static_cast<u32>(p.text.size())), p.style.push_back(style);
        p.text += s;
        lines += static_cast<u32>(std::ranges::count(s, '\n'));
    };
    const std::string_view file = c.path.empty() ? std::string_view(test) : path_base(c.path);
    put(c.check + (c.line ? " at " + std::string(file) + ":" + std::to_string(c.line) : " in " + std::string(file)), 3);
    if (of > 1) put(" \xC2\xB7 " + std::to_string(which + 1) + " of " + std::to_string(of) + " checks that failed", 4);
    put("\n", 0);
    if (!c.why.empty()) put(c.why + "\n", 6);
    if (!c.runs.empty()) put("With " + c.runs + "\n", 4);
    for (const std::string& n : c.notes) put(n + "\n", 4);
    put("\n", 0);
    // What it looked in. Its numbers, then a column that says of the lines
    // that matter which they are.
    u32 last = c.output.empty() ? 1 : c.output.back().number;
    last = std::max(last, c.actual);
    const size_t digits = std::max<size_t>(std::to_string(last).size(), 3);
    const std::string_view want_word = c.unwanted ? "not wanted" : "expected", have_word = "actual";
    const size_t col = c.unwanted ? 10 : 8;
    auto wanted = [&] {
        for (const std::string_view l : str_split(c.expected, '\n')) {
            put(std::string(digits + 2, ' ') + std::string(want_word) + std::string(col - want_word.size() + 2, ' '), 4);
            put(std::string(l) + "\n", 5);
        }
    };
    const bool there = c.actual && std::ranges::any_of(c.output, [&](const CheckLine& l) { return l.number == c.actual; });
    if (!there) {
        p.at = lines;
        if (!c.expected.empty()) wanted();
        put(std::string(digits + 2, ' ') + std::string(have_word) + std::string(col - have_word.size() + 2, ' '), 4);
        put(std::string(c.unwanted ? "it is there" : c.output.empty() ? "no output to show" : "nothing like it") + "\n\n", 6);
    }
    if (!c.output_name.empty()) put(c.output_name + "\n", 4);
    u32 before = c.output.empty() ? 0 : c.output.front().number - 1;
    if (before) put(std::string(digits + 2, ' ') + "\xE2\x80\xA6\n", 4);
    for (const CheckLine& l : c.output) {
        if (l.number != before + 1 && l.number != c.output.front().number) put(std::string(digits + 2, ' ') + "\xE2\x80\xA6\n", 4);  // (lines left out)
        before = l.number;
        const bool here = there && l.number == c.actual;
        if (here) {
            p.at = lines;
            if (!c.expected.empty()) wanted();
        }
        const std::string n = std::to_string(l.number);
        put(std::string(digits - std::min(digits, n.size()), ' ') + n + "  " + (here ? std::string(have_word) : std::string()) + std::string(col - (here ? have_word.size() : 0) + 2, ' '), 4);
        put(l.text + "\n", here ? 6 : 0);
    }
    if (c.partial) put(std::string(digits + 2, ' ') + "\xE2\x80\xA6\n", 4);
    return p;
}

}  // namespace blit
