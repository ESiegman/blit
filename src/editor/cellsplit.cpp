#include "cellsplit.hpp"

#include <algorithm>
#include <cctype>
#include <optional>
#include <set>

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;

struct Tok {
    u32 from = 0, to = 0, line = 0;
    char kind = 0;  // 'a' a name, '0' a number, '"' a string or a character, '#' a directive, else its first character
};

bool name_start(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_' || c == '$' || static_cast<unsigned char>(c) >= 0x80; }
bool name_char(char c) { return name_start(c) || std::isdigit(static_cast<unsigned char>(c)); }

std::vector<Tok> tokens(std::string_view s) {
    std::vector<Tok> out;
    u32 line = 0;
    bool fresh = true;  // (nothing on this line yet)
    size_t at = 0;
    const auto pass = [&](size_t to) {
        to = std::min(to, s.size());
        for (; at < to; ++at) line += s[at] == '\n';
    };
    while (at < s.size()) {
        const char c = s[at];
        if (c == '\n') {
            ++line, ++at, fresh = true;
            continue;
        }
        if (std::isspace(static_cast<unsigned char>(c)) || (c == '\\' && at + 1 < s.size() && s[at + 1] == '\n')) {
            pass(at + (c == '\\' ? 2 : 1));
            continue;
        }
        if (s.substr(at).starts_with("//")) {
            pass(std::min(s.find('\n', at), s.size()));
            continue;
        }
        if (s.substr(at).starts_with("/*")) {
            const size_t end = s.find("*/", at + 2);
            pass(end == kNone ? s.size() : end + 2);
            continue;
        }
        Tok t;
        t.from = static_cast<u32>(at), t.line = line, t.kind = c;
        size_t to = at + 1;
        if (c == '#' && fresh) {  // to the end of its line, and those it goes on over
            while (to < s.size() && s[to] != '\n') {
                if (s.substr(to).starts_with("/*")) {
                    const size_t end = s.find("*/", to + 2);
                    to = end == kNone ? s.size() : end + 2;
                } else if (s.substr(to).starts_with("//")) {
                    to = std::min(s.find('\n', to), s.size());
                } else {
                    to += s[to] == '\\' && to + 1 < s.size() ? 2 : 1;
                }
            }
        } else if (name_start(c)) {
            while (to < s.size() && name_char(s[to])) ++to;
            t.kind = 'a';
            const std::string_view w = s.substr(at, to - at);
            if (to < s.size() && s[to] == '"' && (w == "R" || w == "LR" || w == "uR" || w == "UR" || w == "u8R")) {
                const size_t open = s.find('(', to);
                if (open != kNone && open - to < 20) {
                    const size_t end = s.find(")" + std::string(s.substr(to + 1, open - to - 1)) + "\"", open);
                    to = end == kNone ? s.size() : end + 1 + (open - to - 1) + 1;
                    t.kind = '"';
                }
            } else if (to < s.size() && (s[to] == '"' || s[to] == '\'') && (w == "L" || w == "u" || w == "U" || w == "u8")) {
                at = to;  // (what comes before a string: of no use here)
                continue;
            }
        } else if (std::isdigit(static_cast<unsigned char>(c)) || (c == '.' && to < s.size() && std::isdigit(static_cast<unsigned char>(s[to])))) {
            while (to < s.size() && (name_char(s[to]) || s[to] == '.' || (s[to] == '\'' && to + 1 < s.size() && name_char(s[to + 1])) ||
                                     ((s[to] == '+' || s[to] == '-') && (std::tolower(static_cast<unsigned char>(s[to - 1])) == 'e' || std::tolower(static_cast<unsigned char>(s[to - 1])) == 'p') &&
                                      !s.substr(at).starts_with("0x"))))
                ++to;
            t.kind = '0';
        } else if (c == '"' || c == '\'') {
            while (to < s.size() && s[to] != c && s[to] != '\n') to += s[to] == '\\' ? 2 : 1;
            to = std::min(to + 1, s.size()), t.kind = '"';
        } else if (s.substr(at).starts_with("::") || s.substr(at).starts_with("->") || s.substr(at).starts_with("&&") || s.substr(at).starts_with("||")) {
            ++to;
            t.kind = c == ':' ? 'q' : c == '-' ? '?' : c == '&' ? 'n' : 'o';  // ('?' an arrow, 'n' &&, 'o' ||)
        } else if ((c == '=' || c == '!' || c == '<' || c == '>') && to < s.size() && s[to] == '=') {
            ++to;
            t.kind = 'c';  // (compared)
        }
        fresh = false;
        pass(to);
        t.to = static_cast<u32>(at);
        out.push_back(t);
    }
    return out;
}

const std::set<std::string_view> kSaidBefore = {"static", "extern", "inline", "constexpr", "consteval", "constinit", "const", "volatile", "register", "thread_local", "_Thread_local", "virtual",
                                                "explicit", "mutable", "typename", "__inline", "__inline__", "_Noreturn", "__extension__", "restrict", "_Atomic", "friend"};
const std::set<std::string_view> kBuiltIn = {"void", "bool", "_Bool", "char", "short", "int", "long", "float", "double", "signed", "unsigned", "auto", "wchar_t", "char8_t", "char16_t", "char32_t",
                                             "_Complex", "__int128", "__auto_type"};
const std::set<std::string_view> kStatements = {"if", "for", "while", "do", "switch", "try", "return", "throw", "goto", "break", "continue", "case", "default", "delete", "new", "else", "catch",
                                                "co_await", "co_return", "co_yield", "sizeof", "this", "true", "false", "nullptr", "not", "static_cast", "reinterpret_cast", "const_cast",
                                                "dynamic_cast", "asm", "__asm__", "typeid"};

class Splitter {
public:
    Splitter(std::string_view code, bool cpp) : s_(code), cpp_(cpp), t_(tokens(code)) {}

    std::vector<CellItem> all() {
        size_t at = 0;
        while (at < t_.size()) at = std::max(item(at), at + 1);
        return std::move(out_);
    }

private:
    std::string_view word(size_t k) const { return k < t_.size() ? s_.substr(t_[k].from, t_[k].to - t_[k].from) : std::string_view(); }
    char kind(size_t k) const { return k < t_.size() ? t_[k].kind : 0; }
    bool name(size_t k) const { return kind(k) == 'a'; }

    // Past what opens at k: ( [ or {. Without its end: past everything.
    size_t past(size_t k) const {
        int depth = 0;
        for (; k < t_.size(); ++k) {
            const char c = t_[k].kind;
            if (c == '(' || c == '[' || c == '{') ++depth;
            else if ((c == ')' || c == ']' || c == '}') && --depth <= 0) return k + 1;
        }
        return k;
    }
    // Past <...>, if that is what it is: k itself, if not.
    size_t past_angles(size_t k) const {
        if (kind(k) != '<') return k;
        int depth = 0;
        for (size_t at = k; at < t_.size();) {
            const char c = t_[at].kind;
            if (c == '<') ++depth;
            else if (c == '>' && !--depth) return at + 1;
            else if (c == '(' || c == '[' || c == '{') {
                at = past(at);
                continue;
            } else if (c == ';' || c == ')' || c == ']' || c == '}' || c == 'o' || c == '"' || c == '#') return k;
            ++at;
        }
        return k;
    }
    size_t past_semicolon(size_t k) const {
        while (k < t_.size() && kind(k) != ';') {
            if (kind(k) == '}' || kind(k) == '#') return k;
            k = kind(k) == '(' || kind(k) == '[' || kind(k) == '{' ? past(k) : k + 1;
        }
        return std::min(k + 1, t_.size());
    }
    // Past one statement.
    size_t past_statement(size_t k) const {
        if (k >= t_.size() || kind(k) == '#') return k + 1;
        if (kind(k) == '{') return past(k);
        const std::string_view w = word(k);
        if (name(k) && kind(k + 1) == ':' && w != "default") return past_statement(k + 2);  // (a label)
        if (w == "if" || w == "for" || w == "while" || w == "switch") {
            size_t at = k + 1;
            if (word(at) == "constexpr" || word(at) == "co_await") ++at;
            if (kind(at) != '(') return past_semicolon(k);
            at = past_statement(past(at));
            if (w == "if" && word(at) == "else") return past_statement(at + 1);
            return at;
        }
        if (w == "do") {
            const size_t at = past_statement(k + 1);
            return word(at) == "while" ? past_semicolon(at) : at;
        }
        if (w == "try") {
            size_t at = past(k + 1);
            while (word(at) == "catch") at = past(past(at + 1));
            return at;
        }
        return past_semicolon(k);
    }

    void put(CellItem::Kind what, size_t from, size_t to, CellItem i = {}) {
        i.kind = what;
        i.from = t_[from].from, i.line = t_[from].line;
        i.to = t_[std::min(to, t_.size()) - 1].to;
        out_.push_back(std::move(i));
    }

    size_t item(size_t k) {
        const std::string_view w = word(k);
        if (kind(k) == ';') return k + 1;
        if (kind(k) == '#') return directive(k);
        if (name(k) && kStatements.contains(w)) {
            const size_t end = past_statement(k);
            return statement(k, end);
        }
        if (w == "template" || w == "namespace" || w == "using" || w == "static_assert" || w == "_Static_assert" || w == "concept" || w == "import" ||
            (w == "inline" && word(k + 1) == "namespace") || (w == "extern" && kind(k + 1) == '"'))
            return other(k);
        if (w == "typedef") {
            CellItem i;
            const size_t end = past_semicolon(k);
            // (Its name: the last before the end, or that in (*name)(...).)
            for (size_t at = k + 1; at + 1 < end; ++at) {
                if (kind(at) == '(' && kind(at + 1) == '*' && name(at + 2)) {
                    i.names = {std::string(word(at + 2))};
                    break;
                }
                if (kind(at) == '{') at = past(at) - 1;
                else if (name(at) && (kind(at + 1) == ';' || kind(at + 1) == '[' || kind(at + 1) == ',')) i.names.emplace_back(word(at));
            }
            if (word(k + 1) == "struct" || word(k + 1) == "union" || word(k + 1) == "enum")
                if (name(k + 2) && kind(k + 3) == '{') i.names.emplace_back(word(k + 2));
            if (word(k + 1) == "enum") enumerators(k + 1, end, &i.names);
            put(CellItem::kType, k, end, std::move(i));
            return end;
        }
        if (const std::optional<size_t> end = declaration(k)) return *end;
        return statement(k, past_statement(k));
    }

    // The names an enum gives its values.
    void enumerators(size_t k, size_t end, std::vector<std::string>* names) const {
        while (k < end && kind(k) != '{') ++k;
        for (++k; k < end && kind(k) != '}';) {
            if (name(k)) names->emplace_back(word(k));
            while (k < end && kind(k) != ',' && kind(k) != '}') k = kind(k) == '(' || kind(k) == '{' ? past(k) : k + 1;
            if (kind(k) == ',') ++k;
        }
    }

    size_t statement(size_t k, size_t end) {
        end = std::clamp(end, k + 1, t_.size());
        const char last = kind(end - 1);
        const bool value = end == t_.size() && last != ';' && last != '#' && !(name(k) && (word(k) == "if" || word(k) == "for" || word(k) == "while" || word(k) == "do" || word(k) == "switch" || word(k) == "try" ||
                                                                                               word(k) == "return" || word(k) == "throw" || word(k) == "goto" || word(k) == "delete")) &&
                           kind(k) != '{';
        // (Statements one after another are one item.)
        if (!value && !out_.empty() && out_.back().kind == CellItem::kStatement) out_.back().to = t_[end - 1].to;
        else put(value ? CellItem::kValue : CellItem::kStatement, k, end);
        return end;
    }

    static std::string_view directive_word(std::string_view line) {
        size_t at = 1;
        while (at < line.size() && (line[at] == ' ' || line[at] == '\t')) ++at;
        size_t to = at;
        while (to < line.size() && name_char(line[to])) ++to;
        return line.substr(at, to - at);
    }

    size_t directive(size_t k) {
        CellItem i;
        size_t end = k + 1;
        const std::string_view w = directive_word(word(k));
        const auto seen = [&](size_t at) {
            const std::string_view l = word(at), d = directive_word(l);
            i.include |= d == "include" || d == "import" || d == "include_next";
            if (d != "define") return;
            size_t from = static_cast<size_t>(d.data() + d.size() - l.data());
            while (from < l.size() && !name_char(l[from])) ++from;
            size_t to = from;
            while (to < l.size() && name_char(l[to])) ++to;
            i.names.emplace_back(l.substr(from, to - from));
        };
        if (w == "if" || w == "ifdef" || w == "ifndef") {  // (to its #endif)
            int depth = 1;
            while (end < t_.size() && depth) {
                if (kind(end) == '#') {
                    const std::string_view d = directive_word(word(end));
                    if (d.starts_with("if")) ++depth;
                    else if (d == "endif") --depth;
                    else seen(end);
                }
                ++end;
            }
        } else {
            seen(k);
        }
        put(CellItem::kDirective, k, end, std::move(i));
        return end;
    }

    size_t other(size_t k) {
        CellItem i;
        size_t at = k;
        while (word(at) == "template") {
            at = past_angles(at + 1);
            if (word(at) == "requires") {  // (to what it is of: past its words, joined by && and ||)
                ++at;
                for (;;) {
                    if (kind(at) == '(') at = past(at);
                    else if (word(at) == "requires") at = past(kind(at + 1) == '(' ? past(at + 1) : at + 1);
                    else {
                        while (name(at) && kind(at + 1) == 'q') at += 2;
                        at = past_angles(at + 1);
                        while (kind(at) == 'q') at = past_angles(at + 2);
                    }
                    if (kind(at) != 'n' && kind(at) != 'o') break;
                    ++at;
                }
            }
        }
        if (word(at) == "inline" && word(at + 1) == "namespace") ++at;
        if (word(at) == "namespace") {
            i.outside = word(at + 1) == "std";
            while (at < t_.size() && kind(at) != '{' && kind(at) != ';') ++at;
            at = kind(at) == '{' ? past(at) : at + 1;
        } else if (word(at) == "extern" && kind(at + 1) == '"' && kind(at + 2) == '{') {
            at = past(at + 2);
        } else {
            // A std:: template specialized for a type of the cell's.
            if (word(k) == "template" && (word(at) == "struct" || word(at) == "class") && word(at + 1) == "std" && kind(at + 2) == 'q') i.outside = true;
            if (word(at) == "using" && name(at + 1) && kind(at + 2) == '=') i.names.emplace_back(word(at + 1));
            // To the ; that ends it, or a function's }.
            if ((word(at) == "struct" || word(at) == "class" || word(at) == "union" || word(at) == "concept") && !i.outside && name(at + 1) && kind(at + 2) != '<' && kind(at + 2) != 'q') i.names.emplace_back(word(at + 1));
            if (word(k) == "template" && i.names.empty() && !i.outside)  // (a function's name: before its first parenthesis)
                for (size_t to = at; to < t_.size() && kind(to) != ';' && kind(to) != '{' && kind(to) != '='; to = kind(to) == '<' ? std::max(past_angles(to), to + 1) : to + 1)
                    if (name(to) && kind(to + 1) == '(' && kind(to - 1) != 'q' && word(to) != "decltype" && word(to) != "requires") {
                        i.names.emplace_back(word(to));
                        break;
                    }
            const bool type = word(at) == "struct" || word(at) == "class" || word(at) == "union" || word(at) == "using" || word(at) == "concept" || word(at) == "static_assert";
            bool given = false;  // (what is after an =: its braces end nothing)
            for (; at < t_.size() && kind(at) != ';'; ) {
                if (kind(at) == '=' && word(at - 1) != "operator") given = true;
                if (kind(at) == '{' && !type && !given) {
                    at = past(at);
                    if (kind(at) == ',' || kind(at) == '{') continue;  // (a constructor's: x{1}, y{2} {...})
                    put(CellItem::kOther, k, at, std::move(i));
                    return at;
                }
                at = kind(at) == '(' || kind(at) == '[' || kind(at) == '{' ? past(at) : at + 1;
            }
            ++at;
        }
        at = std::min(at, t_.size());
        put(CellItem::kOther, k, at, std::move(i));
        return at;
    }

    // Past what may stand after a declarator's name and its parameters.
    size_t past_function_words(size_t at) const {
        for (;;) {
            const std::string_view w = word(at);
            if (w == "const" || w == "volatile" || w == "override" || w == "final" || kind(at) == '&' || kind(at) == 'n') ++at;
            else if (w == "noexcept" || w == "throw" || w == "__attribute__") at = kind(at + 1) == '(' ? past(at + 1) : at + 1;
            else if (kind(at) == '[' && kind(at + 1) == '[') at = past(at);
            else if (kind(at) == '?') {  // -> its type
                ++at;
                while (at < t_.size() && kind(at) != '{' && kind(at) != ';' && kind(at) != '=') at = kind(at) == '<' && past_angles(at) != at ? past_angles(at) : kind(at) == '(' ? past(at) : at + 1;
            } else if (w == "requires") {
                while (at < t_.size() && kind(at) != '{' && kind(at) != ';') at = kind(at) == '(' ? past(at) : at + 1;
            } else return at;
        }
    }

    // A function's body at `at`, with what a constructor sets first: past
    // it, and where its { is.
    std::optional<size_t> body_at(size_t at, size_t* open) const {
        if (word(at) == "try") ++at;
        if (kind(at) == ':') {
            ++at;
            while (at < t_.size()) {
                while (name(at) || kind(at) == 'q') ++at;
                at = past_angles(at);
                if (kind(at) != '(' && kind(at) != '{') return std::nullopt;
                at = past(at);
                if (kind(at) != ',') break;
                ++at;
            }
        }
        if (kind(at) != '{') return std::nullopt;
        *open = at;
        at = past(at);
        while (word(at) == "catch") at = past(past(at + 1));
        return at;
    }

    // Past a name with what it is in: std::vector<int>::iterator, ::x. k: none is there.
    size_t past_name(size_t k) const {
        size_t at = kind(k) == 'q' ? k + 1 : k;
        for (;;) {
            if (!name(at) || kSaidBefore.contains(word(at)) || kBuiltIn.contains(word(at)) || kStatements.contains(word(at)) || word(at) == "operator") return k;
            at = past_angles(at + 1);
            if (kind(at) != 'q' || !name(at + 1) || word(at + 1) == "operator") return at;
            ++at;
        }
    }

    // One declarator, at `at`: past it and what it is given (to the , or ; after it).
    std::optional<size_t> declarator(size_t at, CellName* n, bool* function, size_t* open) const {
        const size_t from = at;
        while (kind(at) == '*' || kind(at) == '&' || kind(at) == 'n' || word(at) == "const" || word(at) == "volatile" || word(at) == "restrict" || word(at) == "__restrict") n->pointer |= kind(at++) == '*';
        n->from = t_[std::min(from, t_.size() - 1)].from;
        size_t named = at;
        if (kind(at) == '(' && (kind(at + 1) == '*' || kind(at + 1) == '&')) {  // (*f)(int), (*a)[3]
            const size_t shut = past(at);
            for (named = at + 1; named < shut && !name(named);) ++named;
            if (named >= shut) return std::nullopt;
            n->pointer = true;
            at = shut;
            if (kind(at) != '(' && kind(at) != '[') return std::nullopt;
            at = past(at);
        } else if (word(at) == "operator") {
            size_t to = at + 1;
            if (kind(to) == '(') to = past(to);
            while (to < t_.size() && kind(to) != '(' && kind(to) != ';' && kind(to) != '{') ++to;
            if (kind(to) != '(') return std::nullopt;
            at = to;
        } else {
            size_t to = past_name(at);
            if (to == at) return std::nullopt;
            named = to - 1;  // (of Foo::bar, bar)
            if (kind(to) == 'q' && word(to + 1) == "operator") {
                to += 2;
                if (kind(to) == '(') to = past(to);
                while (to < t_.size() && kind(to) != '(' && kind(to) != ';' && kind(to) != '{') ++to;
            }
            at = to;
        }
        n->name = std::string(word(named));
        n->name_from = t_[named].from, n->name_to = t_[named].to;
        while (kind(at) == '[') {
            if (kind(at + 1) == '[') break;  // (an attribute)
            n->open |= !n->dims && kind(at + 1) == ']';
            n->array = true, ++n->dims;
            at = past(at);
        }
        while (word(at) == "__attribute__" || (kind(at) == '[' && kind(at + 1) == '[')) at = past(kind(at) == '[' ? at : at + 1);
        if (kind(at) == '(' && !n->array) {
            const size_t shut = past(at), after = past_function_words(shut);
            if (const std::optional<size_t> end = body_at(after, open)) return *function = true, *end;
            if (kind(after) == '=' && (word(after + 1) == "default" || word(after + 1) == "delete")) return *function = true, after + 2;
            n->how = '(', n->init = t_[at].from, n->init_to = t_[shut - 1].to;
            at = after;
        } else if (kind(at) == '{') {
            n->how = '{', n->init = t_[at].from;
            at = past(at);
            n->init_to = t_[at - 1].to;
        } else if (kind(at) == '=') {
            n->how = '=';
            const size_t first = ++at;
            // To the ; or a , that another declarator follows.
            while (at < t_.size() && kind(at) != ';') {
                if (kind(at) == ',' && at > first) {
                    size_t next = at + 1;
                    while (kind(next) == '*' || kind(next) == '&') ++next;
                    if (name(next) && !kBuiltIn.contains(word(next)) &&
                        (kind(next + 1) == '=' || kind(next + 1) == ';' || kind(next + 1) == ',' || kind(next + 1) == '{' || kind(next + 1) == '(' || kind(next + 1) == '['))
                        break;
                }
                if (kind(at) == '#') return std::nullopt;
                at = kind(at) == '(' || kind(at) == '[' || kind(at) == '{' ? past(at) : at + 1;
            }
            if (at == first) return std::nullopt;
            n->init = t_[first].from, n->init_to = t_[at - 1].to;
        }
        if (kind(at) != ';' && kind(at) != ',') return std::nullopt;
        n->to = t_[at - 1].to;
        return at;
    }

    std::optional<size_t> declaration(size_t k) {
        size_t at = k;
        bool typed = false;
        size_t type = kNone, type_end = 0;  // a struct (enum...) with its body
        size_t tag = kNone;
        while (at < t_.size()) {
            const std::string_view w = word(at);
            if (kind(at) == '[' && kind(at + 1) == '[') {
                at = past(at);
            } else if (w == "alignas" || w == "_Alignas" || w == "__attribute__") {
                at = past(at + 1);
            } else if (!name(at) && kind(at) != 'q') {
                break;
            } else if (kSaidBefore.contains(w)) {
                ++at;
            } else if (kBuiltIn.contains(w)) {
                typed = true, ++at;
            } else if (!typed && (w == "decltype" || w == "typeof" || w == "__typeof__" || w == "typeof_unqual")) {
                typed = true, at = past(at + 1);
            } else if (!typed && (w == "struct" || w == "class" || w == "union" || w == "enum")) {
                typed = true, type = at++;
                if (w == "enum" && (word(at) == "class" || word(at) == "struct")) ++at;
                while (word(at) == "__attribute__" || word(at) == "alignas" || (kind(at) == '[' && kind(at + 1) == '[')) at = past(kind(at) == '[' ? at : at + 1);
                if (name(at)) tag = at, at = std::max(past_name(at), at + 1);
                if (word(at) == "final") ++at;
                size_t open = at;
                if (kind(open) == ':')
                    while (open < t_.size() && kind(open) != '{' && kind(open) != ';') ++open;
                if (kind(open) == '{') at = type_end = past(open);
            } else if (!typed) {
                const size_t to = past_name(at);
                if (to == at) return std::nullopt;
                // Foo::Foo(...) {: a constructor, or such, outside its class.
                if (at == k && kind(to) == '(') {
                    size_t open = 0;
                    if (!has_scope(at, to)) return std::nullopt;
                    if (const std::optional<size_t> end = body_at(past_function_words(past(to)), &open)) {
                        CellItem i;
                        i.decl = t_[k].from, i.body = t_[open].from;
                        put(CellItem::kFunction, k, *end, std::move(i));
                        return end;
                    }
                    return std::nullopt;
                }
                typed = true, at = to;
            } else {
                break;
            }
        }
        if (!typed || at >= t_.size()) return std::nullopt;
        CellItem type_item;
        if (type_end && word(type) == "enum") enumerators(type, type_end, &type_item.names);
        if (tag != kNone) type_item.names.emplace_back(word(tag));
        if (type_end && (kind(at) == ';' || at == t_.size())) {  // a type and nothing of it
            put(CellItem::kType, k, std::min(at + 1, t_.size()), std::move(type_item));
            return at + 1;
        }
        if (type != kNone && kind(at) == ';') {  // struct P;
            put(CellItem::kOther, k, at + 1);
            return at + 1;
        }
        // auto [a, b] = ...
        size_t bound = at;
        while (kind(bound) == '&' || kind(bound) == 'n') ++bound;
        if (cpp_ && kind(bound) == '[') {
            CellItem i;
            const size_t shut = past(bound);
            for (size_t n = bound + 1; n + 1 < shut; ++n)
                if (name(n)) i.names.emplace_back(word(n));
            if (i.names.empty() || (kind(shut) != '=' && kind(shut) != '{' && kind(shut) != '(')) return std::nullopt;
            const size_t end = past_semicolon(shut);
            i.decl = t_[bound].from;
            i.body = t_[shut].from;
            put(CellItem::kBinding, k, end, std::move(i));
            return end;
        }
        CellItem i;
        i.decl = t_[at].from;
        const u32 first_line = t_[at].line;
        size_t names = 0;
        for (;; ++names) {
            CellName n;
            bool function = false;
            size_t open = 0;
            const std::optional<size_t> to = declarator(at, &n, &function, &open);
            if (!to) return std::nullopt;
            if (function) {
                if (names) return std::nullopt;
                if (!n.name.empty()) i.names = {n.name};
                i.body = open ? t_[open].from : t_[*to - 1].to;
                put(CellItem::kFunction, k, *to, std::move(i));
                return to;
            }
            i.names.push_back(n.name);
            i.variables.push_back(std::move(n));
            at = *to;
            if (kind(at) == ';') break;
            ++at;
        }
        if (type_end) {
            // A type and variables of it: each an item, the type with a name.
            std::string said(s_.substr(t_[type].from, t_[type + 1].from - t_[type].from));
            while (!said.empty() && std::isspace(static_cast<unsigned char>(said.back()))) said.pop_back();
            i.start = std::string(s_.substr(t_[k].from, t_[type].from - t_[k].from)) + said + " " + (tag == kNone ? "" : std::string(word(tag))) + " ";
            put(CellItem::kType, type, type_end, std::move(type_item));
        }
        const bool prototype = std::ranges::all_of(i.variables, [&](const CellName& n) { return n.how == '(' && (!cpp_ || parameters(n)); });
        const u32 decl = i.decl;
        put(prototype ? CellItem::kPrototype : CellItem::kVariable, k, at + 1, std::move(i));
        if (type_end) out_.back().from = decl, out_.back().line = first_line;
        return at + 1;
    }

    // Whether the name [from, to) is one inside another: Foo::Foo.
    bool has_scope(size_t from, size_t to) const {
        for (size_t k = from + 1; k < to; ++k)
            if (kind(k) == 'q') return true;
        return false;
    }

    // Whether what a C++ name is given in ( ) is a function's parameters: it
    // is empty, or starts as a type does and names no value.
    bool parameters(const CellName& n) const {
        size_t k = 0;
        while (k < t_.size() && t_[k].from < n.init) ++k;
        const size_t shut = past(k) - 1;
        if (++k == shut) return true;
        if (kBuiltIn.contains(word(k))) return kind(k + 1) != '(' && kind(k + 1) != '{';
        if (word(k) == "const") return true;
        const size_t to = past_name(k);
        return to != k && (name(to) || ((kind(to) == '&' || kind(to) == '*') && (name(to + 1) ? kind(to + 2) == ',' || kind(to + 2) == ')' : kind(to + 1) == ',' || kind(to + 1) == ')')));
    }

    std::string_view s_;
    bool cpp_;
    std::vector<Tok> t_;
    std::vector<CellItem> out_;
};

}  // namespace

std::vector<CellItem> cell_split(std::string_view code, bool cpp) { return Splitter(code, cpp).all(); }

std::vector<std::string> cell_words(std::string_view code) {
    std::vector<std::string> out;
    for (const Tok& t : tokens(code)) {
        const std::string_view w = code.substr(t.from, t.to - t.from);
        if (t.kind == 'a') {
            out.emplace_back(w);
        } else if (t.kind == '#') {
            for (size_t at = 1; at < w.size();) {
                size_t to = at;
                while (to < w.size() && name_char(w[to])) ++to;
                if (to > at && name_start(w[at])) out.emplace_back(w.substr(at, to - at));
                at = to + 1;
            }
        }
    }
    return out;
}

}  // namespace blit
