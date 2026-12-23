// BibTeX's files read, and an entry written as a reference (bibtex.hpp).
#include "bibtex.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <set>
#include <utility>

#include "markdown.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

bool space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
bool letter(char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; }
bool digit(char c) { return c >= '0' && c <= '9'; }

void utf8(u32 cp, std::string& out) {
    if (cp < 0x80) out += static_cast<char>(cp);
    else if (cp < 0x800) out += static_cast<char>(0xC0 | (cp >> 6)), out += static_cast<char>(0x80 | (cp & 63));
    else out += static_cast<char>(0xE0 | (cp >> 12)), out += static_cast<char>(0x80 | ((cp >> 6) & 63)), out += static_cast<char>(0x80 | (cp & 63));
}

// The letter an accent makes with a letter: what is not here is the letter
// with the accent's combining character after it.
u32 accented(char accent, char base) {
    struct Row {
        char accent;
        const char* letters;
        std::array<u16, 20> made;
    };
    static const Row kRows[] = {
        {'`', "AEIOUaeiouNn", {0xC0, 0xC8, 0xCC, 0xD2, 0xD9, 0xE0, 0xE8, 0xEC, 0xF2, 0xF9, 0x1F8, 0x1F9}},
        {'\'', "AEIOUYaeiouyCcNnSsZz", {0xC1, 0xC9, 0xCD, 0xD3, 0xDA, 0xDD, 0xE1, 0xE9, 0xED, 0xF3, 0xFA, 0xFD, 0x106, 0x107, 0x143, 0x144, 0x15A, 0x15B, 0x179, 0x17A}},
        {'^', "AEIOUaeiouCcGgSsWwYy", {0xC2, 0xCA, 0xCE, 0xD4, 0xDB, 0xE2, 0xEA, 0xEE, 0xF4, 0xFB, 0x108, 0x109, 0x11C, 0x11D, 0x15C, 0x15D, 0x174, 0x175, 0x176, 0x177}},
        {'"', "AEIOUYaeiouy", {0xC4, 0xCB, 0xCF, 0xD6, 0xDC, 0x178, 0xE4, 0xEB, 0xEF, 0xF6, 0xFC, 0xFF}},
        {'~', "ANOanoIiUu", {0xC3, 0xD1, 0xD5, 0xE3, 0xF1, 0xF5, 0x128, 0x129, 0x168, 0x169}},
        {'=', "AEIOUaeiou", {0x100, 0x112, 0x12A, 0x14C, 0x16A, 0x101, 0x113, 0x12B, 0x14D, 0x16B}},
        {'.', "CcEeGgIZzAa", {0x10A, 0x10B, 0x116, 0x117, 0x120, 0x121, 0x130, 0x17B, 0x17C, 0x226, 0x227}},
        {'u', "AaEeGgIiOoUu", {0x102, 0x103, 0x114, 0x115, 0x11E, 0x11F, 0x12C, 0x12D, 0x14E, 0x14F, 0x16C, 0x16D}},
        {'v', "CcDdEeNnRrSsTtZzAa", {0x10C, 0x10D, 0x10E, 0x10F, 0x11A, 0x11B, 0x147, 0x148, 0x158, 0x159, 0x160, 0x161, 0x164, 0x165, 0x17D, 0x17E, 0x1CD, 0x1CE}},
        {'H', "OoUu", {0x150, 0x151, 0x170, 0x171}},
        {'c', "CcSsTtGg", {0xC7, 0xE7, 0x15E, 0x15F, 0x162, 0x163, 0x122, 0x123}},
        {'k', "AaEeIiUu", {0x104, 0x105, 0x118, 0x119, 0x12E, 0x12F, 0x172, 0x173}},
        {'r', "AaUu", {0xC5, 0xE5, 0x16E, 0x16F}},
        {'d', "AaEeOoSsTt", {0x1EA0, 0x1EA1, 0x1EB8, 0x1EB9, 0x1ECC, 0x1ECD, 0x1E62, 0x1E63, 0x1E6C, 0x1E6D}},
    };
    for (const Row& r : kRows)
        if (r.accent == accent)
            for (size_t i = 0; r.letters[i]; ++i)
                if (r.letters[i] == base) return r.made[i];
    return 0;
}
u32 combining(char accent) {
    switch (accent) {
        case '`': return 0x300;
        case '\'': return 0x301;
        case '^': return 0x302;
        case '~': return 0x303;
        case '=': return 0x304;
        case 'u': return 0x306;
        case '.': return 0x307;
        case '"': return 0x308;
        case 'r': return 0x30A;
        case 'H': return 0x30B;
        case 'v': return 0x30C;
        case 'd': return 0x323;
        case 'c': return 0x327;
        case 'k': return 0x328;
        case 'b': return 0x331;
        default: return 0;
    }
}

// The text with its braces' depth known, cut at `word` (alone, between
// spaces, in any case) outside all of them.
std::vector<std::string> cut_at_word(std::string_view s, std::string_view word) {
    std::vector<std::string> out;
    int depth = 0;
    size_t from = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\') {
            ++i;
            continue;
        }
        if (s[i] == '{') ++depth;
        if (s[i] == '}') --depth;
        if (depth > 0 || !space(s[i])) continue;
        size_t k = i;
        while (k < s.size() && space(s[k])) ++k;
        if (str_lower(s.substr(k, word.size())) == word && k + word.size() < s.size() && space(s[k + word.size()])) {
            out.emplace_back(s.substr(from, i - from));
            from = k + word.size();
            i = from - 1;
        }
    }
    out.emplace_back(s.substr(from));
    return out;
}

std::vector<std::string> cut_at(std::string_view s, bool (*here)(char)) {
    std::vector<std::string> out;
    std::string at;
    int depth = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            at += s[i], at += s[++i];
            continue;
        }
        if (s[i] == '{') ++depth;
        if (s[i] == '}') --depth;
        if (depth <= 0 && here(s[i])) {
            out.push_back(std::move(at));
            at.clear();
        } else {
            at += s[i];
        }
    }
    out.push_back(std::move(at));
    return out;
}

std::string words_joined(const std::vector<std::string>& w, size_t from, size_t to) {
    std::string out;
    for (size_t i = from; i < to; ++i) out += (out.empty() ? "" : " ") + bib_plain(w[i]);
    return out;
}

// A word that starts with a small letter, outside braces, is of the "von".
bool small_word(std::string_view w) {
    for (size_t i = 0; i < w.size(); ++i) {
        if (w[i] == '{') return false;
        if (w[i] == '\\') {
            while (i + 1 < w.size() && !letter(w[i + 1])) ++i;
            continue;
        }
        if (letter(w[i])) return std::islower(static_cast<unsigned char>(w[i])) != 0;
    }
    return false;
}

std::vector<std::string> words_of(std::string_view s) {
    std::vector<std::string> out = cut_at(s, [](char c) { return space(c) || c == '~'; });
    std::erase_if(out, [](const std::string& w) { return w.empty(); });
    return out;
}

BibName name_read(std::string_view s) {
    BibName n;
    const std::vector<std::string> parts = cut_at(s, [](char c) { return c == ','; });
    if (parts.size() >= 2) {  // (von Last, First; or von Last, Jr, First)
        const std::vector<std::string> last = words_of(parts[0]);
        size_t k = 0;
        while (k + 1 < last.size() && small_word(last[k])) ++k;
        n.von = words_joined(last, 0, k), n.last = words_joined(last, k, last.size());
        if (parts.size() >= 3) n.jr = bib_plain(parts[1]);
        n.first = bib_plain(parts[parts.size() >= 3 ? 2 : 1]);
        return n;
    }
    const std::vector<std::string> w = words_of(s);  // (First von Last)
    if (w.empty()) return n;
    size_t von = w.size() - 1, last = w.size() - 1;
    for (size_t i = 0; i + 1 < w.size(); ++i)
        if (small_word(w[i])) {
            von = std::min(von, i);
            last = i + 1;
        }
    if (von == w.size() - 1) last = von;
    n.first = words_joined(w, 0, von), n.von = words_joined(w, von, last), n.last = words_joined(w, last, w.size());
    return n;
}

std::vector<BibName> names_read(std::string_view s, bool* others) {
    std::vector<BibName> out;
    for (const std::string& one : cut_at_word(s, "and")) {
        const std::string t(str_trim(one, " \t\r\n"));
        if (str_lower(t) == "others") *others = true;
        else if (!t.empty()) out.push_back(name_read(t));
    }
    return out;
}

struct Reader {
    std::string_view s;
    size_t i = 0;
    u32 line = 0;
    std::map<std::string, std::string> strings = {};  // (@string's, and the months')

    void step() {
        if (s[i] == '\n') ++line;
        ++i;
    }
    void gap() {
        while (i < s.size() && (space(s[i]) || s[i] == '%')) {
            if (s[i] == '%')
                while (i < s.size() && s[i] != '\n') ++i;
            else step();
        }
    }
    std::string word() {  // a type's, a field's or a string's name
        const size_t from = i;
        while (i < s.size() && !space(s[i]) && !std::string_view("{}(),=\"#%").contains(s[i])) ++i;
        return std::string(s.substr(from, i - from));
    }
    // A value: "...", {...}, a number or a name, joined by #.
    bool value(std::string* out, std::string* why) {
        for (;;) {
            gap();
            if (i >= s.size()) return *why = "the file ends in a value", false;
            if (s[i] == '{' || s[i] == '"') {
                const char open = s[i];
                step();
                int depth = 0;
                const size_t from = i;
                for (;; step()) {
                    if (i >= s.size()) return *why = open == '{' ? "a brace is not closed" : "a quote is not closed", false;
                    if (s[i] == '\\' && i + 1 < s.size()) {
                        step();
                        continue;
                    }
                    if (depth == 0 && s[i] == (open == '{' ? '}' : '"')) break;
                    if (s[i] == '{') ++depth;
                    if (s[i] == '}' && --depth < 0) return *why = "a brace closes nothing", false;
                }
                *out += s.substr(from, i - from);
                step();
            } else {
                const std::string w = word();
                if (w.empty()) return *why = "a value was expected", false;
                const auto it = strings.find(str_lower(w));
                *out += it != strings.end() ? it->second : w;
            }
            gap();
            if (i >= s.size() || s[i] != '#') return true;
            step();
        }
    }
};

const std::set<std::string_view> kInParts = {"author", "editor"};
const std::set<std::string_view> kAsIs = {"doi", "url", "eprint", "file", "crossref", "xdata"};

std::string first_field(const BibEntry& e, std::initializer_list<std::string_view> names) {
    for (const std::string_view n : names)
        if (const std::string_view v = e.field(n); !v.empty()) return std::string(v);
    return {};
}

// Text as Markdown that says it, its math left as math.
std::string md_said(std::string_view s) {
    std::string out;
    for (size_t at = 0; at < s.size();) {
        const size_t open = s.find('$', at);
        const size_t close = open == std::string_view::npos ? open : s.find('$', open + 1);
        if (close == std::string_view::npos) return out + md_escape(s.substr(at));
        out += md_escape(s.substr(at, open - at));
        out += s.substr(open, close + 1 - open);
        at = close + 1;
    }
    return out;
}
std::string italics(std::string_view s) { return s.empty() ? std::string() : "*" + md_said(s) + "*"; }

std::string pages_said(std::string_view p) {  // (12--19 and 12-19: with an en dash)
    std::string out;
    for (size_t i = 0; i < p.size(); ++i) {
        if (p[i] == '-') {
            while (i + 1 < p.size() && p[i + 1] == '-') ++i;
            out += "\xE2\x80\x93";
        } else {
            out += p[i];
        }
    }
    return out;
}

std::string names_said(const std::vector<BibName>& names, bool more, BibStyle style) {
    std::string out;
    const size_t most = style == BibStyle::kNumbers ? 6 : 20;
    const size_t shown = names.size() > most ? (style == BibStyle::kNumbers ? 1 : 19) : names.size();
    const bool others = more || shown < names.size();
    const char* const last = style == BibStyle::kNumbers ? "and " : "& ";
    for (size_t i = 0; i < shown; ++i) {
        const bool end = i + 1 == shown && !others;
        if (i) out += shown > 2 || others || style == BibStyle::kAuthorYear ? ", " : " ";
        if (i && end) out += last;
        out += style == BibStyle::kNumbers ? names[i].shown() : names[i].reversed();
    }
    return others ? out + (shown > 1 ? ", et al." : " et al.") : out;
}

std::string ordinal(std::string_view edition) {  // ("2": 2nd; "Second" as it is, in small letters)
    if (edition.empty() || !std::ranges::all_of(edition, digit)) return str_lower(edition);
    const int n = std::atoi(std::string(edition.substr(0, 6)).c_str()), tens = n % 100;
    return std::to_string(n) + (tens >= 11 && tens <= 13 ? "th" : n % 10 == 1 ? "st" : n % 10 == 2 ? "nd" : n % 10 == 3 ? "rd" : "th");
}

}  // namespace

std::string bib_plain(std::string_view t) {
    std::string out;
    const auto put_space = [&] {
        if (!out.empty() && out.back() != ' ') out += ' ';
    };
    for (size_t i = 0; i < t.size();) {
        const char c = t[i];
        if (c == '$') {  // (math: as it is, to its close)
            if (const size_t close = t.find('$', i + 1); close != std::string_view::npos) {
                out += t.substr(i, close + 1 - i);
                i = close + 1;
                continue;
            }
        }
        if (c == '{' || c == '}') {
            ++i;
            continue;
        }
        if (space(c)) {
            put_space();
            ++i;
            continue;
        }
        if (c == '~') {
            out += "\xC2\xA0";
            ++i;
            continue;
        }
        if (c == '-' && t.substr(i).starts_with("--")) {
            const bool em = t.substr(i).starts_with("---");
            out += em ? "\xE2\x80\x94" : "\xE2\x80\x93";
            i += em ? 3 : 2;
            continue;
        }
        if (t.substr(i).starts_with("``") || t.substr(i).starts_with("''")) {
            out += c == '`' ? "\xE2\x80\x9C" : "\xE2\x80\x9D";
            i += 2;
            continue;
        }
        if (c != '\\' || i + 1 >= t.size()) {
            out += c;
            ++i;
            continue;
        }
        ++i;
        const char d = t[i];
        std::string name(1, d);
        if (letter(d)) {
            size_t k = i;
            while (k < t.size() && letter(t[k])) ++k;
            name = std::string(t.substr(i, k - i));
            i = k;
        } else {
            ++i;
        }
        if (name.size() == 1 && combining(name[0])) {  // an accent, over the letter that follows it
            size_t k = i;
            while (k < t.size() && (space(t[k]) || t[k] == '{')) ++k;
            if (k + 1 < t.size() && t[k] == '\\' && (t[k + 1] == 'i' || t[k + 1] == 'j')) ++k;  // (\'{\i}: the letter without its dot, which the accent takes away)
            if (k < t.size() && letter(t[k])) {
                if (const u32 made = accented(name[0], t[k])) utf8(made, out);
                else out += t[k], utf8(combining(name[0]), out);
                i = k + 1;
                continue;
            }
            continue;
        }
        static const std::pair<std::string_view, std::string_view> kLetters[] = {
            {"ss", "\xC3\x9F"}, {"o", "\xC3\xB8"}, {"O", "\xC3\x98"}, {"l", "\xC5\x82"}, {"L", "\xC5\x81"}, {"ae", "\xC3\xA6"}, {"AE", "\xC3\x86"},
            {"oe", "\xC5\x93"}, {"OE", "\xC5\x92"}, {"aa", "\xC3\xA5"}, {"AA", "\xC3\x85"}, {"i", "\xC4\xB1"}, {"j", "\xC8\xB7"}, {"dh", "\xC3\xB0"},
            {"th", "\xC3\xBE"}, {"dj", "\xC4\x91"}, {"textendash", "\xE2\x80\x93"}, {"textemdash", "\xE2\x80\x94"}, {"textquoteright", "\xE2\x80\x99"},
            {"ldots", "\xE2\x80\xA6"}, {"dots", "\xE2\x80\xA6"}, {"textregistered", "\xC2\xAE"}, {"texttrademark", "\xE2\x84\xA2"}, {"copyright", "\xC2\xA9"},
            {"LaTeX", "LaTeX"}, {"TeX", "TeX"}, {"BibTeX", "BibTeX"}, {"textbackslash", "\\"}, {"textasciitilde", "~"}, {"S", "\xC2\xA7"}, {"P", "\xC2\xB6"}};
        const auto it = std::ranges::find(kLetters, std::string_view(name), &std::pair<std::string_view, std::string_view>::first);
        if (it != std::end(kLetters)) {
            out += it->second;
            while (i < t.size() && space(t[i])) ++i;  // (the space that ends the command's name)
        } else if (name == "\\" || name == " " || name == "\n" || name == ",") {
            put_space();
        } else if (name.size() == 1 && !letter(d) && d != '/' && d != '-' && d != '!') {
            out += d;  // (\& \% \_ \$ \# \{ \})
        } else {
            while (i < t.size() && space(t[i])) ++i;  // (\emph{x}, \textit{x}, {\em x}: x)
        }
    }
    return std::string(str_trim(out, " "));
}

std::string BibName::leading() const { return von.empty() ? last : von + " " + last; }

std::string BibName::initials() const {
    std::string out;
    bool start = true;
    for (size_t i = 0; i < first.size();) {
        const u8 c = static_cast<u8>(first[i]);
        const size_t n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        if (c == ' ' || c == '-' || c == '.' || c == 0xC2) {  // (0xC2: a space that does not break)
            if (c == '-' && !out.empty()) out += "-";
            start = true;
        } else if (start) {
            if (!out.empty() && out.back() != '-') out += " ";
            out += first.substr(i, n) + ".";
            start = false;
        }
        i += n;
    }
    return out;
}
std::string BibName::shown() const {
    std::string out = initials();
    out += (out.empty() ? "" : " ") + leading();
    return jr.empty() ? out : out + ", " + jr;
}
std::string BibName::reversed() const {
    std::string out = leading();
    if (const std::string i = initials(); !i.empty()) out += ", " + i;
    return jr.empty() ? out : out + ", " + jr;
}

std::string_view BibEntry::field(std::string_view name) const {
    const auto it = fields.find(name);
    return it == fields.end() ? std::string_view() : std::string_view(it->second);
}

std::string BibEntry::year() const {
    for (const std::string_view name : {"year", "date"}) {
        const std::string_view v = field(name);
        for (size_t i = 0; i + 4 <= v.size(); ++i)
            if (std::ranges::all_of(v.substr(i, 4), digit) && (i + 4 == v.size() || !digit(v[i + 4]))) return std::string(v.substr(i, 4));
        if (!v.empty()) return std::string(v);  // ("in press")
    }
    return {};
}

std::string BibEntry::url() const {
    if (std::string_view doi = field("doi"); !doi.empty()) return doi.starts_with("http") ? std::string(doi) : "https://doi.org/" + std::string(doi);
    if (const std::string_view u = field("url"); !u.empty()) return std::string(u);
    const std::string kind = str_lower(first_field(*this, {"eprinttype", "archiveprefix"}));
    if (const std::string_view e = field("eprint"); !e.empty() && kind == "arxiv") return "https://arxiv.org/abs/" + std::string(e);
    return {};
}

BibFile bib_read(std::string_view text) {
    BibFile out;
    Reader r{text};
    static const char* const kMonths[] = {"jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"};
    static const char* const kSaid[] = {"Jan.", "Feb.", "Mar.", "Apr.", "May", "Jun.", "Jul.", "Aug.", "Sep.", "Oct.", "Nov.", "Dec."};
    for (size_t m = 0; m < 12; ++m) r.strings[kMonths[m]] = kSaid[m];
    std::set<std::string> keys;
    std::vector<std::map<std::string, std::string, std::less<>>> raws;
    while (r.i < text.size()) {
        if (text[r.i] != '@') {
            r.step();
            continue;
        }
        const size_t at = r.i;
        const u32 line = r.line;
        r.step();
        r.gap();
        const std::string type = str_lower(r.word());
        r.gap();
        if (type.empty() || type == "comment" || r.i >= text.size() || (text[r.i] != '{' && text[r.i] != '(')) continue;  // (an address in a comment)
        const char close = text[r.i] == '{' ? '}' : ')';
        r.step();
        std::string why;
        const auto wrong = [&] {  // said, and gone on from after its @
            out.mistakes.push_back({line, why});
            r.i = at + 1, r.line = line;
        };
        if (type == "preamble") {
            if (std::string v; !r.value(&v, &why)) wrong();
            continue;
        }
        BibEntry e;
        e.type = type, e.line = line;
        if (type != "string") {
            r.gap();
            e.key = r.word();
            r.gap();
            if (e.key.empty()) {
                why = "an entry has no key";
                wrong();
                continue;
            }
        }
        std::map<std::string, std::string, std::less<>> raw;
        bool ok = true;
        for (;;) {
            r.gap();
            if (r.i < text.size() && text[r.i] == ',') {
                r.step();
                continue;
            }
            if (r.i >= text.size()) {
                why = (e.key.empty() ? "@" + type : e.key) + " is not closed", ok = false;
                break;
            }
            if (text[r.i] == close) {
                r.step();
                break;
            }
            const std::string name = str_lower(r.word());
            r.gap();
            if (name.empty() || r.i >= text.size() || text[r.i] != '=') {
                why = (e.key.empty() ? "@" + type : e.key) + ": " + (name.empty() ? "a field was expected" : "\"" + name + "\" has no value"), ok = false;
                break;
            }
            r.step();
            std::string v;
            if (!r.value(&v, &why)) {
                why = (e.key.empty() ? "@" + type : e.key) + ": " + why, ok = false;
                break;
            }
            if (type == "string") r.strings[name] = v;
            else raw.try_emplace(name, std::move(v));
        }
        if (!ok) {
            wrong();
            continue;
        }
        if (type == "string") continue;
        if (!keys.insert(e.key).second) {
            out.mistakes.push_back({line, e.key + " is here twice: the first is used"});
            continue;
        }
        raws.push_back(std::move(raw));
        out.entries.push_back(std::move(e));
    }
    // (What an entry has not, and the one it is in has: the book of a chapter.)
    const auto lent = raws;
    for (size_t k = 0; k < raws.size(); ++k) {
        const auto ref = raws[k].find("crossref");
        if (ref == raws[k].end()) continue;
        const auto it = std::ranges::find_if(out.entries, [&](const BibEntry& e) { return str_lower(e.key) == str_lower(str_trim(ref->second, " ")); });
        if (it == out.entries.end()) continue;
        for (const auto& [name, v] : lent[static_cast<size_t>(it - out.entries.begin())]) raws[k].try_emplace(name == "title" ? "booktitle" : name, v);
    }
    for (size_t k = 0; k < raws.size(); ++k) {
        BibEntry& e = out.entries[k];
        for (const auto& [name, v] : raws[k]) {
            if (name == "author") e.authors = names_read(v, &e.more_authors);
            else if (name == "editor") e.editors = names_read(v, &e.more_editors);
            if (kInParts.contains(name)) continue;
            std::string said = kAsIs.contains(name) ? std::string(str_trim(v, " \t\r\n{}")) : bib_plain(v);
            if (kAsIs.contains(name)) std::erase(said, '\\');  // (a DOI's \_)
            if (!said.empty()) e.fields[name] = std::move(said);
        }
    }
    return out;
}

bool bib_style(std::string_view name, BibStyle* out) {
    if (name == "numbers") return *out = BibStyle::kNumbers, true;
    if (name == "author-year") return *out = BibStyle::kAuthorYear, true;
    return false;
}

std::string bib_short_names(const BibEntry& e) {
    const std::vector<BibName>& n = e.authors.empty() ? e.editors : e.authors;
    const bool more = e.authors.empty() ? e.more_editors : e.more_authors;
    if (n.empty()) {
        const std::string t = first_field(e, {"shorttitle", "title", "organization", "key"});
        return t.empty() ? e.key : t;
    }
    if (n.size() == 1) return n[0].leading() + (more ? " et al." : "");
    if (n.size() == 2 && !more) return n[0].leading() + " & " + n[1].leading();
    return n[0].leading() + " et al.";
}

std::string bib_line(const BibEntry& e) {
    std::string out = bib_short_names(e);
    if (const std::string y = e.year(); !y.empty()) out += " " + y;
    const std::string_view title = e.field("title");
    return title.empty() || out.starts_with(title) ? out : out + ", " + std::string(title);
}

std::string bib_reference(const BibEntry& e, BibStyle style, char letter_of) {
    const std::string title = first_field(e, {"title"}), year = e.year();
    const std::string journal = first_field(e, {"journal", "journaltitle"}), book = first_field(e, {"booktitle", "maintitle"});
    const std::string volume = first_field(e, {"volume"}), number = first_field(e, {"number", "issue"}), pages = pages_said(first_field(e, {"pages"}));
    const std::string place = first_field(e, {"address", "location"});
    const std::string maker = first_field(e, {"publisher", "school", "institution", "organization", "howpublished"});
    const std::string edition = ordinal(first_field(e, {"edition"}));
    const bool part = !journal.empty() || !book.empty();  // (its title is a part's: the whole's is the one in italics)
    std::string who = names_said(e.authors, e.more_authors, style);
    const std::string eds = names_said(e.editors, e.more_editors, style);
    const bool many = e.editors.size() > 1 || e.more_editors;
    if (who.empty() && !eds.empty() && !part) who = eds + (style == BibStyle::kNumbers ? (many ? ", Eds." : ", Ed.") : (many ? " (Eds.)" : " (Ed.)"));
    std::string kind;
    if (e.type == "phdthesis") kind = "Ph.D. dissertation";
    else if (e.type == "mastersthesis") kind = "M.S. thesis";
    else if (e.type == "thesis") kind = first_field(e, {"type"}) == "mastersthesis" ? "M.S. thesis" : "Ph.D. dissertation";
    else if (e.type == "techreport" || e.type == "report") kind = first_field(e, {"type"}).empty() ? "Tech. Rep." : first_field(e, {"type"});
    std::string out;
    if (style == BibStyle::kNumbers) {
        // D. E. Knuth, "Literate programming," *Comput. J.*, vol. 27, no. 2, pp. 97-111, 1984.
        std::vector<std::string> bits;
        const auto add = [&](std::string s) {
            if (!s.empty()) bits.push_back(std::move(s));
        };
        add(md_said(who));
        const bool quoted = part || !kind.empty() || e.type == "misc" || e.type == "online" || e.type == "unpublished";
        if (!title.empty()) add(quoted ? "\xE2\x80\x9C" + md_said(title) + ",\xE2\x80\x9D" : italics(title));
        if (!journal.empty()) add(italics(journal));
        else if (!book.empty()) add("in " + italics(book));
        if (part && !eds.empty()) add(md_said(eds + (many ? ", Eds." : ", Ed.")));
        add(md_said(kind));
        if (!edition.empty()) add(md_said(edition) + " ed.");
        if (!volume.empty()) add("vol. " + md_said(volume));
        if (!number.empty()) add((kind.empty() ? "no. " : "") + md_said(number));
        if (journal.empty()) {
            if (!place.empty() && !maker.empty()) add(md_said(place) + ": " + md_said(maker));
            else add(md_said(place + maker));
        }
        if (!pages.empty()) add((pages.find("\xE2\x80\x93") != std::string::npos || pages.find(',') != std::string::npos ? "pp. " : "p. ") + md_said(pages));
        add(md_said(year));
        for (const std::string& b : bits) {
            if (!out.empty()) out += out.ends_with(",\xE2\x80\x9D") ? " " : ", ";
            out += b;
        }
        if (out.ends_with(",\xE2\x80\x9D")) out.replace(out.size() - 4, 4, ".\xE2\x80\x9D");
        else if (!out.ends_with('.')) out += ".";
    } else {
        // Knuth, D. E. (1984). Literate programming. *Comput. J.*, *27*(2), 97-111.
        const auto stop = [&] {
            if (!out.empty() && !out.ends_with('.') && !out.ends_with("\\.")) out += ".";
        };
        const std::string when = " (" + md_said(year.empty() ? "n.d." : year) + (letter_of ? std::string(1, letter_of) : "") + ")";
        std::string named = part ? md_said(title) : italics(title);
        std::string more;
        if (!edition.empty()) more = md_said(edition) + " ed.";
        if (!part && !volume.empty()) more += (more.empty() ? "" : ", ") + std::string("Vol. ") + md_said(volume);
        if (!kind.empty()) more += (more.empty() ? "" : ", ") + md_said(kind) + (number.empty() ? "" : " " + md_said(number));
        if (!more.empty()) named += " (" + more + ")";
        if (who.empty()) {
            out = named + when + ".";
        } else {
            out = md_said(who) + when + ".";
            if (!title.empty()) out += " " + named, stop();
        }
        if (!journal.empty()) {
            out += " " + italics(journal);
            if (!volume.empty()) out += ", *" + md_said(volume) + "*";
            if (!number.empty()) out += (volume.empty() ? ", (" : "(") + md_said(number) + ")";
            if (!pages.empty()) out += ", " + md_said(pages);
            stop();
        } else if (!book.empty()) {
            out += " In " + (eds.empty() ? "" : md_said(eds) + (many ? " (Eds.), " : " (Ed.), ")) + italics(book);
            if (!pages.empty()) out += " (pp. " + md_said(pages) + ")";
            stop();
        }
        if (journal.empty() && !maker.empty()) out += " " + md_said(maker), stop();
    }
    if (const std::string note = first_field(e, {"note"}); !note.empty()) out += " " + md_said(note) + (note.ends_with('.') ? "" : ".");
    if (const std::string u = e.url(); !u.empty() && u.find_first_of(" <>\n") == std::string::npos) out += " [" + md_said(u) + "](<" + u + ">)";
    return out;
}

}  // namespace blit
