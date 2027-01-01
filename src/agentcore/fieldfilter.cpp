#include "fieldfilter.hpp"

#include <algorithm>
#include <cctype>
#include <utility>

#include "fuzzy.hpp"

namespace blit {

namespace {

constexpr int kMostNested = 200;

struct LevelWord {
    const char* word;
    int level;
};
constexpr LevelWord kLevels[] = {
    {"fatal", 0}, {"critical", 0}, {"crit", 0}, {"alert", 0}, {"emergency", 0}, {"emerg", 0}, {"panic", 0}, {"dpanic", 0}, {"fault", 0}, {"f", 0}, {"c", 0},
    {"error", 1}, {"err", 1}, {"eror", 1}, {"severe", 1}, {"e", 1}, {"warning", 2}, {"warn", 2}, {"wrn", 2}, {"w", 2}, {"notice", 3}, {"default", 3},
    {"information", 4}, {"informational", 4}, {"info", 4}, {"inf", 4}, {"i", 4}, {"debug", 5}, {"dbg", 5}, {"dbug", 5}, {"d", 5}, {"trace", 5}, {"trc", 5}, {"trce", 5},
    {"verbose", 5}, {"vrb", 5}, {"silly", 5}, {"config", 5}, {"fine", 5}, {"finer", 5}, {"finest", 5}, {"d1", 5}, {"d2", 5}, {"d3", 5}, {"d4", 5}, {"d5", 5}};

bool blank(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
// (str_trim's: the agent is built without blit_base's strutil.cpp.)
std::string_view trimmed(std::string_view s) {
    while (!s.empty() && blank(s.front())) s.remove_prefix(1);
    while (!s.empty() && blank(s.back())) s.remove_suffix(1);
    return s;
}
bool name_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || std::string_view("_.@$-/").find(c) != std::string_view::npos || static_cast<unsigned char>(c) >= 0x80; }
int hex_digit(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

// A number, one in hex (0x1f) too.
bool number(std::string_view s, CellNumber* out) {
    if (CellNumber::read(s, out)) return true;
    s = trimmed(s);
    if (!s.starts_with("0x") && !s.starts_with("0X")) return false;
    s.remove_prefix(2);
    if (s.empty() || s.size() > 16 || !std::ranges::all_of(s, [](char c) { return hex_digit(c) >= 0; })) return false;
    u64 v = 0;
    for (const char c : s) v = v << 4 | static_cast<u64>(hex_digit(c));
    return CellNumber::read(std::to_string(v), out);
}

}  // namespace

int filter_level(std::string_view w) {
    if (const size_t more = w.find_first_of("+-"); more != std::string_view::npos && more > 0) w = w.substr(0, more);  // (Go's slog: "INFO+2")
    const std::string l = small_letters(w);
    for (const LevelWord& k : kLevels)
        if (l == k.word) return k.level;
    return -1;
}

std::vector<std::string> filter_level_words(const FilterTest& t) {
    std::vector<std::string> out;
    for (const LevelWord& k : kLevels)
        if (t.holds_order(t.level - k.level)) out.emplace_back(k.word);
    return out;
}

// ---------------------------------------------------------------- a test

bool FilterTest::in(std::string_view text) const { return find_text(text, small, true) != std::string_view::npos; }

bool FilterTest::holds_order(int order) const {
    switch (op) {
        case kEq: return order == 0;
        case kLt: return order < 0;
        case kLe: return order <= 0;
        case kGt: return order > 0;
        case kGe: return order >= 0;
        default: return false;
    }
}

bool FilterTest::holds(std::string_view text) const {
    const auto same = [&] {
        const std::string_view s = trimmed(text);
        return s.size() == small.size() && find_text(s, small, true) == 0;
    };
    if (op == kText) return in(text);
    if (cell_null(text)) return op == kNull || (op == kEq && quoted && same());  // (what is empty is no number, and has no text)
    if (op == kHas) return true;
    if (op == kNull) return false;
    if (op == kMatch) return rx && rx->search(text);
    if (op == kContains) return in(text);
    if (level >= 0)
        if (const int l = filter_level(trimmed(text)); l >= 0) return holds_order(level - l);
    if (CellNumber n; numeric && number(text, &n)) return holds_order(n.compare(num));
    if (op == kEq) return same();
    return !numeric && holds_order(small_letters(trimmed(text)).compare(small));
}

bool filter_value(FilterTest* t, std::string* why) {
    t->small = small_letters(t->value);
    if (t->op == FilterTest::kMatch) {
        auto rx = std::make_shared<Regex>(t->value, Regex::kFilter);
        if (!rx->ok()) return *why = "not a regular expression: " + t->value, false;
        t->rx = std::move(rx);
    } else if (t->op != FilterTest::kText && t->op != FilterTest::kContains) {
        t->small = trimmed(t->small);
        t->numeric = number(t->value, &t->num);
        if (!t->numeric && !t->quoted && cell_null(t->value)) {
            if (t->op != FilterTest::kEq) return *why = t->value + " is neither more nor less than a number", false;
            t->op = FilterTest::kNull;
        } else if (small_letters(t->name) == "level") {
            t->level = filter_level(t->value);
        }
    }
    return true;
}

// ---------------------------------------------------------------- read

struct FilterReader {
    std::string_view s;
    FilterNames& names;
    FieldFilter& f;
    std::string* why;
    size_t at = 0;
    int deep = 0, open = 0;  // (open: the brackets it is in)
    using F = FieldFilter;
    using T = FilterTest;

    struct Compared {
        T::Op op = T::kEq;
        bool no = false;  // (!=, !~)
        size_t to = 0;    // where it ends
    };

    int fail(std::string w) { return *why = std::move(w), -1; }
    int add(F::Op op, int a, int b = -1) { return f.nodes_.push_back({op, a, b}), static_cast<int>(f.nodes_.size()) - 1; }
    int add(T t, bool no = false) {
        f.tests_.push_back(std::move(t));
        const int n = add(F::kTest, static_cast<int>(f.tests_.size()) - 1);
        return no ? add(F::kNot, n) : n;
    }
    size_t past_blanks(size_t i) const {
        while (i < s.size() && blank(s[i])) ++i;
        return i;
    }
    bool has(size_t i, std::string_view t) const { return s.substr(std::min(i, s.size())).starts_with(t); }
    bool sign(std::string_view t) {
        at = past_blanks(at);
        return has(at, t) && (at += t.size(), true);
    }
    // "and", "or", "not": a word of its own, in either case.
    bool word(std::string_view t) {
        at = past_blanks(at);
        const size_t e = at + t.size();
        if (e > s.size() || small_letters(s.substr(at, t.size())) != t) return false;
        if (e < s.size() && !blank(s[e]) && std::string_view("()\"!").find(s[e]) == std::string_view::npos) return false;
        if (has(e, "!=") || has(e, "!~")) return false;  // (a field of that name)
        return at = e, true;
    }

    int any() {
        int a = all();
        while (a >= 0 && (sign("||") || word("or"))) {
            const int b = all();
            a = b < 0 ? -1 : add(F::kOr, a, b);
        }
        return a;
    }
    int all() {
        int a = one();
        while (a >= 0) {
            if (!sign("&&") && !word("and")) {  // (side by side: both)
                const size_t was = at = past_blanks(at);
                if (at == s.size() || has(at, "||") || (s[at] == ')' && (open || !names.any_name())) || word("or")) {
                    at = was;
                    break;
                }
            }
            const int b = one();
            a = b < 0 ? -1 : add(F::kAnd, a, b);
        }
        return a;
    }
    int one() {
        if (++deep > kMostNested) return fail("Too many brackets and nots");
        const int n = inner();
        --deep;
        return n;
    }
    int inner() {
        at = past_blanks(at);
        if ((!has(at, "!=") && sign("!")) || word("not")) {
            const int a = one();
            return a < 0 ? -1 : add(F::kNot, a);
        }
        if (sign("(")) {
            ++open;
            const int a = any();
            --open;
            if (a < 0) return -1;
            return sign(")") ? a : fail("A ( with no )");
        }
        return test();
    }

    // Text in quotes. (raw: a pattern's, whose backslashes are its own.)
    std::string quoted(bool raw) {
        std::string out;
        for (++at; at < s.size() && s[at] != '"'; ++at) {
            char c = s[at];
            const char e = c == '\\' && at + 1 < s.size() ? s[at + 1] : '\0';
            if (e == '"' || e == '\\') {
                c = e, ++at;
            } else if (e && !raw && names.escapes()) {
                ++at;
                c = e == 'n' ? '\n' : e == 'r' ? '\r' : e == 't' ? '\t' : e;
                if (e == 'x' && at + 2 < s.size() && hex_digit(s[at + 1]) >= 0 && hex_digit(s[at + 2]) >= 0) c = static_cast<char>(hex_digit(s[at + 1]) << 4 | hex_digit(s[at + 2])), at += 2;
            }
            out += c;
        }
        if (at < s.size()) ++at;  // (left open at the end: closed there)
        return out;
    }

    // Up to a space, a && or ||, or the ) of a bracket the filter opened:
    // brackets of its own are in it, main() or ^(a|b)$, and a pattern's sets.
    std::string_view run(bool pattern) {
        const size_t from = at;
        int depth = 0;
        for (; at < s.size() && !blank(s[at]); ++at) {
            const char c = s[at];
            if (pattern && c == '\\' && at + 1 < s.size() && !blank(s[at + 1])) {
                ++at;
            } else if (pattern && c == '[') {
                size_t e = at + 1;
                if (e < s.size() && s[e] == '^') ++e;
                if (e < s.size() && s[e] == ']') ++e;
                while (e < s.size() && s[e] != ']' && !blank(s[e])) e += s[e] == '\\' ? 2 : 1;
                if (e < s.size() && s[e] == ']') at = e;
            } else if (c == '(') {
                ++depth;
            } else if (c == ')') {
                if (!depth && (open || !names.any_name())) break;
                depth -= depth > 0;
            } else if (!depth && (has(at, "&&") || has(at, "||"))) {
                break;
            }
        }
        return s.substr(from, at - from);
    }

    // What compares a name with what comes after it.
    bool compared(size_t i, std::string_view name, bool certain, Compared* out) const {
        static constexpr std::pair<std::string_view, Compared> kSigns[] = {
            {"==", {T::kEq, false}}, {"!=", {T::kEq, true}}, {"<=", {T::kLe, false}}, {">=", {T::kGe, false}}, {"!~", {T::kMatch, true}},
            {"=", {T::kEq, false}},  {"<", {T::kLt, false}}, {">", {T::kGt, false}},  {"~", {T::kMatch, false}}};
        static constexpr std::pair<std::string_view, Compared> kWords[] = {
            {"contains", {T::kContains, false}}, {"matches", {T::kMatch, false}}, {"eq", {T::kEq, false}}, {"is", {T::kEq, false}}, {"ne", {T::kEq, true}},
            {"le", {T::kLe, false}},             {"ge", {T::kGe, false}},         {"lt", {T::kLt, false}}, {"gt", {T::kGt, false}}};
        i = past_blanks(i);
        for (const auto& [sign, c] : kSigns)
            if (has(i, sign)) return *out = c, out->to = i + sign.size(), true;
        size_t e = i;
        while (e < s.size() && name_char(s[e])) ++e;
        const std::string w = small_letters(s.substr(i, e - i));
        for (const auto& [word, c] : kWords)
            if (w == word && (certain || (c.op == T::kContains && !name.empty()))) return *out = c, out->to = e, true;
        return false;
    }

    int text(T t) {
        if (t.value.empty()) return fail("Nothing in the quotes to look for");
        t.op = T::kText;
        return filter_value(&t, why) ? add(std::move(t)) : -1;
    }

    int test() {
        at = past_blanks(at);
        if (at == s.size()) return fail(f.tests_.empty() ? "Nothing to filter by" : "Something is to come at the end");
        const auto unexpected = [&] { return fail("Not expected here: " + std::string(s.substr(at, 24))); };
        if (has(at, "&&") || has(at, "||") || (s[at] == ')' && (open || !names.any_name()))) return unexpected();
        if (const size_t was = at; word("and") || word("or")) return at = was, unexpected();
        T t;
        Compared c;
        bool compares = false;
        if (s[at] == '"') {  // (a name in quotes, if it is compared with something)
            t.value = quoted(false), t.quoted = true;
            const bool certain = names.known(t.value);
            compares = !t.value.empty() && (certain || names.any_name()) && compared(at, {}, certain, &c);
            if (!compares) return text(std::move(t));
            t.name = std::exchange(t.value, {}), t.quoted = false;
        } else {
            size_t e = at;
            while (e < s.size() && name_char(s[e])) ++e;
            t.name = s.substr(at, e - at);
            compares = compared(e, t.name, e > at && names.known(t.name), &c);
            if (compares && t.name.empty()) {
                // ("<init>" is text; "> 3" asks of nothing.)
                const size_t v = past_blanks(c.to);
                if (v == s.size() || v > c.to || !names.any_name()) return fail(std::string(s.substr(at, c.to - at)) + " comes after a field's name");
                compares = false;
            }
        }
        if (!compares) {
            t.name.clear();
            t.value = run(false);
            if (t.value.empty()) return unexpected();
            t.small = small_letters(t.value);
            const int field = names.alone(&t, why);
            return field < 0 ? -1 : field ? add(std::move(t)) : text(std::move(t));
        }
        at = past_blanks(c.to);
        t.op = c.op;
        t.quoted = at < s.size() && s[at] == '"';
        if (t.quoted) t.value = quoted(t.op == T::kMatch);
        else t.value = run(t.op == T::kMatch);
        if (t.value.empty() && (!t.quoted || t.op != T::kEq)) return fail(t.name + (t.op == T::kContains ? " contains what?" : ": no value to compare with"));
        if (!filter_value(&t, why) || !names.field(&t, why)) return -1;
        return add(std::move(t), c.no);
    }
};

bool FieldFilter::read(std::string_view typed, FilterNames& names, FieldFilter* out, std::string* why) {
    FieldFilter f;
    if (!trimmed(typed).empty()) {
        FilterReader r{typed, names, f, why};
        f.root_ = r.any();
        if (f.root_ < 0) return false;
        r.at = r.past_blanks(r.at);
        if (r.at < typed.size()) return *why = "Not expected here: " + std::string(typed.substr(r.at, 24)), false;
    }
    return *out = std::move(f), true;
}

FieldFilter FieldFilter::of(FilterTest t, bool no) {
    FieldFilter f;
    f.tests_.push_back(std::move(t));
    f.nodes_.push_back({kTest, 0, -1});
    f.root_ = 0;
    if (no) f.nodes_.push_back({kNot, 0, -1}), f.root_ = 1;
    return f;
}

// ---------------------------------------------------------------- a line of text

bool filter_line_field(std::string_view line, std::string_view name, std::string_view* value) {
    if (name.empty()) return false;
    for (size_t i = line.find(name); i != std::string_view::npos; i = line.find(name, i + 1)) {
        if (i && (name_char(line[i - 1]) || line[i - 1] == '"')) continue;
        size_t k = i + name.size();
        while (k < line.size() && line[k] == ' ') ++k;
        if (k == line.size() || line[k] != '=' || (k + 1 < line.size() && (line[k + 1] == '=' || line[k + 1] == '~'))) continue;
        for (++k; k < line.size() && line[k] == ' ';) ++k;
        size_t e = k;
        if (k < line.size() && line[k] == '"') {
            e = line.find('"', ++k);
            if (e == std::string_view::npos) e = line.size();
        } else {
            while (e < line.size() && !blank(line[e]) && std::string_view(",;)]}").find(line[e]) == std::string_view::npos) ++e;
        }
        return *value = line.substr(k, e - k), true;
    }
    return false;
}

bool filter_line_holds(const FilterTest& t, std::string_view line) {
    if (t.op == FilterTest::kText || t.name == "text") return t.holds(line);
    std::string_view v;
    return filter_line_field(line, t.name, &v) ? t.holds(v) : t.holds_without();
}

}  // namespace blit
