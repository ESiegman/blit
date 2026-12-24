// What a use of a name does with it, read from its line, and the next use
// of a kind (usekind.hpp).
#include "usekind.hpp"

#include <algorithm>
#include <cctype>

namespace blit {

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 0x80; }

// Whether what is before a name is the type it is declared with: "int x",
// "Foo* x", "Foo& x", "vector<int> x", not a word an expression follows
// ("return x") nor an operator ("a * x", "a > x").
bool typed_before(std::string_view before) {
    const bool spaced = !before.empty() && (before.back() == ' ' || before.back() == '\t');
    while (!before.empty() && (before.back() == ' ' || before.back() == '\t')) before.remove_suffix(1);
    if (before.empty()) return false;
    size_t marks = before.size();
    while (marks > 0 && (before[marks - 1] == '*' || before[marks - 1] == '&')) --marks;
    if (marks < before.size()) {
        // (A pointer's or a reference's mark is against the type or against the name, not spaced on both sides.)
        if (marks == 0) return false;
        const bool apart = before[marks - 1] == ' ' || before[marks - 1] == '\t';
        if (apart == spaced) return false;
        before = before.substr(0, marks);
        while (!before.empty() && (before.back() == ' ' || before.back() == '\t')) before.remove_suffix(1);
        if (before.empty()) return false;
    } else if (!spaced) {
        return false;
    }
    if (before.back() == '>') return before.find('<') != std::string_view::npos && before.size() > 1 && before[before.size() - 2] != ' ' && before[before.size() - 2] != '-' && before[before.size() - 2] != '=';
    if (!word_char(before.back())) return false;
    size_t s = before.size();
    while (s > 0 && word_char(before[s - 1])) --s;
    const std::string_view word = before.substr(s);
    if (std::isdigit(static_cast<unsigned char>(word[0]))) return false;
    static constexpr std::string_view kNot[] = {"return",  "co_return", "co_yield", "co_await", "yield", "await", "throw", "raise", "case",  "in",  "of",   "is",     "as",     "not",
                                                "and",     "or",        "xor",      "if",       "elif",  "else",  "while", "do",    "until", "when", "new", "delete", "goto",   "sizeof",
                                                "typeof",  "assert",    "del",      "print",    "from",  "import", "with", "unless", "then", "match", "switch", "defer", "go",   "echo", "using"};
    return std::ranges::find(kNot, word) == std::end(kNot);
}

}  // namespace

NameUseKind use_kind(std::string_view line, size_t col, size_t end) {
    if (end > line.size() || col >= end) return NameUseKind::kRead;
    std::string_view after = line.substr(end), before = line.substr(0, col);
    const std::string_view spaced = before;
    while (!after.empty() && (after.front() == ' ' || after.front() == '\t')) after.remove_prefix(1);
    while (!before.empty() && (before.back() == ' ' || before.back() == '\t')) before.remove_suffix(1);
    if (after.starts_with("(")) return NameUseKind::kCall;
    // (A template's arguments before the call: name<int>(...).)
    if (after.starts_with("<")) {
        const size_t close = after.find('>');
        if (close != std::string_view::npos && after.substr(close + 1).starts_with("(") && after.substr(0, close).find_first_of(";=") == std::string_view::npos) return NameUseKind::kCall;
    }
    if (after.starts_with("++") || after.starts_with("--") || before.ends_with("++") || before.ends_with("--")) return NameUseKind::kWrite;
    static constexpr std::string_view kOps[] = {"+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>=", ":=", "**=", "//="};
    for (const std::string_view op : kOps)
        if (after.starts_with(op)) return NameUseKind::kWrite;
    if (after.starts_with("=") && !after.starts_with("==") && !after.starts_with("=>")) return NameUseKind::kWrite;
    // (A typed declaration with a value: "x: int = 3", "let x: T = ...".)
    if (after.starts_with(":") && !after.starts_with("::")) {
        const size_t eq = after.find('=');
        if (eq != std::string_view::npos && after.substr(eq).substr(0, 2) != "==" && after.substr(0, eq).find_first_of("(){};") == std::string_view::npos) return NameUseKind::kWrite;
    }
    if (typed_before(spaced) && (after.empty() || std::string_view(";,)[{:").find(after.front()) != std::string_view::npos)) return NameUseKind::kDeclare;
    return NameUseKind::kRead;
}

std::vector<NameUse> uses_of_name(std::vector<NameUse> uses, u64 cursor, const std::function<std::string(u64, u64)>& text) {
    const NameUse* at = nullptr;  // (the shortest there: a whole statement can be marked too)
    for (const NameUse& u : uses)
        if (cursor >= u.start && cursor <= u.end && (!at || u.end - u.start < at->end - at->start)) at = &u;
    if (!at) return uses;
    const u64 len = at->end - at->start;
    const std::string name = text(at->start, at->end);
    std::erase_if(uses, [&](const NameUse& u) { return u.end - u.start != len || text(u.start, u.end) != name; });
    return uses;
}

UseStep use_step(const std::vector<NameUse>& uses, u64 cursor, bool write, int by) {
    UseStep out;
    int here = -1, first = -1, last = -1, next = -1, prev = -1;
    std::vector<int> of;  // (those of the kind)
    for (size_t i = 0; i < uses.size(); ++i) {
        const NameUse& u = uses[i];
        if (write ? !u.write : !u.read) continue;
        const int k = static_cast<int>(i);
        of.push_back(k);
        if (first < 0) first = k;
        last = k;
        if (cursor >= u.start && cursor <= u.end) here = k;
        else if (u.start > cursor && next < 0) next = k;
        else if (u.end < cursor) prev = k;
    }
    out.count = static_cast<u32>(of.size());
    if (of.empty()) return out;
    out.at = by > 0 ? next : prev;
    if (out.at < 0) {
        out.at = by > 0 ? first : last;
        out.round = true;
    }
    out.only = out.at == here;
    out.number = static_cast<u32>(std::ranges::find(of, out.at) - of.begin()) + 1;
    return out;
}

}  // namespace blit
