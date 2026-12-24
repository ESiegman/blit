#include "codetokens.hpp"

#include <cctype>

namespace blit {

namespace {

// Words of a type that say nothing of which one it is.
constexpr std::string_view kPlainWords[] = {"const", "volatile", "std", "struct", "class", "union", "enum", "typename", "static", "extern", "inline", "mutable", "constexpr", "constinit", "thread_local",
                                            "register", "restrict", "__restrict", "alignas", "_Alignas", "signed", "unsigned", "auto", "decltype"};
// Words a statement starts with that declare nothing.
constexpr std::string_view kNotTypes[] = {"return", "if", "else", "for", "while", "do", "switch", "case", "default", "break", "continue", "goto", "delete", "new", "throw", "try", "catch", "using", "typedef",
                                          "namespace", "template", "public", "private", "protected", "friend", "operator", "sizeof", "co_await", "co_return", "co_yield", "this", "and", "or", "not"};

void add(std::vector<std::string>* to, std::string_view w) {
    if (std::ranges::find(*to, w) == to->end()) to->emplace_back(w);
}

}  // namespace

bool code_name(std::string_view w) { return !w.empty() && (std::isalpha(static_cast<unsigned char>(w[0])) || w[0] == '_'); }
bool plain_word(std::string_view w) { return one_of(w, kPlainWords); }
bool not_type_word(std::string_view w) { return one_of(w, kNotTypes); }

std::string_view code_last_word(std::string_view name) {
    u32 deep = 0;
    size_t from = 0, to = name.size();
    for (size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        if (c == '<') {
            if (!deep++) to = i;
        } else if (c == '>') {
            deep -= deep ? 1 : 0;
        } else if (c == ':' && !deep) {
            from = i + 1, to = name.size();
        }
    }
    return name.substr(from, to - from);
}

bool CodeTokens::steps(size_t i) const {
    const std::string_view x = w(i);
    return (x == "+" || x == "-") && i + 1 < k_.size() && k_[i].b == k_[i + 1].a && (w(i + 1) == x || w(i + 1) == "=");
}

size_t CodeTokens::closed(size_t i, size_t end) const {
    i64 deep = 0;
    for (; i < end; ++i) {
        const std::string_view x = w(i);
        if (x == "(" || x == "[" || x == "{") ++deep;
        else if ((x == ")" || x == "]" || x == "}") && --deep <= 0) return i + 1;
    }
    return end;
}

size_t CodeTokens::opened(size_t i, size_t begin) const {
    i64 deep = 0;
    for (;; --i) {
        const std::string_view x = w(i);
        if (x == ")" || x == "]" || x == "}") ++deep;
        else if ((x == "(" || x == "[" || x == "{") && --deep <= 0) return i;
        if (i <= begin) return begin;
    }
}

size_t CodeTokens::angles(size_t i, size_t end) const {
    i64 deep = 0;
    for (size_t j = i; j < end && j < i + 200; ++j) {
        const std::string_view x = w(j);
        if (x == "<") ++deep;
        else if (x == ">") {
            if (!--deep) return j + 1;
        } else if (x == ";" || x == "{" || x == "}" || x == "&&" || x == "||") return i;
    }
    return i;
}

size_t CodeTokens::declared(size_t i, size_t end, std::vector<std::string>* types) const {
    if (!name(i) || not_type_word(w(i))) return kNone;
    size_t last = kNone;
    bool typed = false;
    while (i < end) {
        const std::string_view x = w(i);
        if (name(i)) {
            if ((x == "alignas" || x == "_Alignas" || x == "decltype" || x == "__attribute__") && w(i + 1) == "(") {
                i = closed(i + 1, end);
                typed = typed || x == "decltype";
                continue;
            }
            if (last != kNone) {
                typed = true;
                if (!plain_word(w(last))) add(types, w(last));
            }
            last = i++;
            if (w(i) == "<") {
                const size_t e = angles(i, end);
                if (e == i) return kNone;
                for (size_t j = i; j < e; ++j)
                    if (name(j) && !plain_word(w(j))) add(types, w(j));
                i = e;
            }
        } else if (x == "::") {
            if (last != kNone && i + 1 < end) last = kNone;  // (a namespace's or a class's name)
            ++i;
        } else if (x == "*" || x == "&" || x == "&&") {
            if (last == kNone && !typed) return kNone;
            if (last != kNone) {
                typed = true;
                if (!plain_word(w(last))) add(types, w(last));
            }
            last = kNone;
            ++i;
        } else if (x == "[" && w(i + 1) == "[") {
            i = closed(i, end);
        } else if (x == "[" && last == kNone) {  // (auto [a, b])
            return kNone;
        } else {
            break;
        }
    }
    const std::string_view x = w(i);
    const bool ends = i >= end || x == ";" || x == "=" || x == "(" || x == "{" || x == "[" || x == ":" || x == ",";
    return last != kNone && typed && ends && !not_type_word(w(last)) ? last : kNone;
}

}  // namespace blit
