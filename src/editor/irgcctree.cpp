// GCC's syntax tree (ir.hpp's adapter): what its front ends hand on for
// each function, before it is made into GIMPLE (-fdump-tree-original). GCC
// writes that tree as C-like text, with each node's place before it
// ([sum.cpp:9:5]), so it is read back into the nodes it was written from:
// a statement or an expression a node, its parts under it. (Its raw form, a
// node a line, has the lines of declarations and little else.) What cannot be
// read is a node of its own with its text as it is, and the rest goes on.
//
// GCC's place of a node is where a message about it would point: an
// operator, a call's bracket, a member's name. What is lit is the
// expression around that, found in the source, and its parts'. A GCC that
// writes no places (before the lineno option was one of this dump's) gives
// the tree without the link, and says so.
#include <algorithm>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "ir.hpp"
#include "strutil.hpp"
#include "syntaxtree.hpp"

namespace blit {
namespace {

constexpr u32 kNone = SourceCode::kNone;
constexpr size_t kShown = 90;  // (how much of a node's text a line has)
constexpr int kDeepest = 250;  // (nodes inside one another: what a thread's stack has room for, 512 KB on a Mac)

bool digit(char c) { return c >= '0' && c <= '9'; }
bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$' || static_cast<unsigned char>(c) >= 0x80; }
bool ident(char c) { return letter(c) || digit(c); }
bool space(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t'; }

// ---------------------------------------------------------------- the dump's text, into nodes

struct Mark {
    std::string_view file;
    u32 line = 0, col = 0;
};
struct Node {
    std::string kind, text;
    std::string name;              // a variable or a label: what it is called (`text` a name's too)
    std::vector<u32> kids;
    std::vector<Mark> marks;       // (at most one: its place)
    u32 from = kNone, to = kNone;
    u32 number = 0, refers = kNone;
    bool dead = false;
};

// A place at i ("[sum.cpp:9:5]"): its length (0: none).
size_t mark_length(std::string_view s, size_t i, Mark* m = nullptr) {
    if (i >= s.size() || s[i] != '[') return 0;
    size_t end = i + 1;
    while (end < s.size() && s[end] != ']' && s[end] != '[' && s[end] != '\n') ++end;
    if (end >= s.size() || s[end] != ']') return 0;
    size_t k = end;
    u32 v[2] = {0, 0};
    for (u32& n : v) {
        const size_t to = k;
        while (k > i + 1 && digit(s[k - 1])) --k;
        if (k == to || to - k > 9 || k <= i + 2 || s[k - 1] != ':') return 0;
        for (size_t d = k; d < to; ++d) n = n * 10 + static_cast<u32>(s[d] - '0');
        --k;
    }
    if (m) *m = {s.substr(i + 1, k - i - 1), v[1], v[0]};
    return end + 1 - i;
}

class Dump {
public:
    Dump(std::string_view s, std::vector<Node>& nodes) : s_(s), nodes_(nodes) {}
    std::vector<u32> statements() {
        std::vector<u32> out;
        for (skip(); i_ < s_.size(); skip()) add(out, statement());
        return out;
    }

private:
    char at(size_t k) const { return k < s_.size() ? s_[k] : '\0'; }
    bool has(std::string_view w) const { return s_.compare(std::min(i_, s_.size()), w.size(), w) == 0; }
    bool word(std::string_view w) const { return has(w) && !ident(at(i_ + w.size())); }
    void skip() {
        for (;;) {
            while (i_ < s_.size() && space(s_[i_])) ++i_;
            if (!has("// ")) return;  // (// predicted unlikely by...)
            i_ = std::min(s_.find('\n', i_), s_.size());
        }
    }
    std::vector<Mark> marks() {
        std::vector<Mark> out;
        Mark m;
        for (skip(); const size_t n = mark_length(s_, i_, &m); skip()) out.push_back(m), i_ += n;
        return out;
    }
    static void add(std::vector<u32>& to, u32 n) {
        if (n != kNone) to.push_back(n);
    }
    u32 make(std::string kind, std::string text = {}, std::vector<u32> kids = {}) {
        Node n;
        n.kind = std::move(kind);
        n.text = std::move(text);
        n.kids = std::move(kids);
        nodes_.push_back(std::move(n));
        return static_cast<u32>(nodes_.size() - 1);
    }
    // A piece of the dump as a line shows it: without the places, its spaces one each.
    std::string piece(size_t from, size_t to) const {
        std::string out;
        for (size_t k = from; k < to;) {
            if (const size_t n = mark_length(s_, k)) {
                k += n;
                while (k < to && space(s_[k])) ++k;
                continue;
            }
            if (space(s_[k])) {
                if (!out.empty() && out.back() != ' ') out += ' ';
            } else {
                out += s_[k];
            }
            if (out.size() > kShown) {
                while (!out.empty() && (static_cast<unsigned char>(out.back()) & 0xc0) == 0x80) out.pop_back();
                if (!out.empty()) out.pop_back();
                return out + "\xE2\x80\xA6";
            }
            ++k;
        }
        while (!out.empty() && (out.back() == ' ' || out.back() == ';')) out.pop_back();
        return out;
    }
    void put_marks(u32 n, std::vector<Mark> m) {
        if (n != kNone && !m.empty()) nodes_[n].marks.assign(1, m.front());
    }

    // Past what a bracket opens, to after the one that closes it (strings aside).
    size_t past(size_t k) const {
        int depth = 0;
        for (; k < s_.size(); ++k) {
            const char c = s_[k];
            if (c == '"' || c == '\'') {
                for (++k; k < s_.size() && s_[k] != c && s_[k] != '\n'; ++k) k += s_[k] == '\\';
            } else if (c == '(' || c == '[' || c == '{') {
                ++depth;
            } else if ((c == ')' || c == ']' || c == '}') && --depth <= 0) {
                return k + 1;
            }
        }
        return s_.size();
    }
    // Past a template's arguments, from its < ("operator<" is no template).
    size_t past_angles(size_t k) const {
        int depth = 0;
        for (; k < s_.size() && s_[k] != '\n' && s_[k] != ';'; ++k) {
            if (s_[k] == '(' || s_[k] == '{' || s_[k] == '[') k = past(k) - 1;
            else if (s_[k] == '<') ++depth;
            else if (s_[k] == '>' && --depth <= 0) return k + 1;
        }
        return std::string_view::npos;
    }
    // Where a name that starts at k ends: a::b<c>::d, h(int)::<lambda(int)>,
    // D.3001, operator<<, {anonymous}::x, .DEFERRED_INIT.
    size_t name_end(size_t k) const {
        const size_t from = k;
        if (at(k) == '.' && letter(at(k + 1))) ++k;
        for (;;) {
            if (at(k) == '~' && (k == from || at(k - 1) == ':')) ++k;
            const size_t word = k;
            while (ident(at(k))) ++k;
            if (s_.substr(word, k - word) == "operator") {
                size_t sign = 0;
                for (const std::string_view o : {"()", "[]", "<=>", "<<=", ">>=", "->*", "<<", ">>", "<=", ">=", "==", "!=", "&&", "||", "++", "--", "->", "+=", "-=", "*=", "/=", "%=", "^=", "&=", "|=", "\"\""})
                    if (!sign && s_.compare(k, o.size(), o) == 0) sign = o.size();
                if (!sign && k < s_.size() && std::string_view("+-*/%^&|~!=<>,").contains(s_[k])) sign = 1;
                k += sign;
                // (operator bool, operator new, operator""_s)
                if (at(k) == ' ' && !sign && letter(at(k + 1))) k = name_end(k + 1);
                else if (sign == 2 && at(k - 1) == '"') while (ident(at(k))) ++k;
                // (Its template arguments after a space: operator<< <char>.)
                if (at(k) == ' ' && at(k + 1) == '<' && at(k + 2) != ' ')
                    if (const size_t end = past_angles(k + 1); end != std::string_view::npos) k = end;
            }
            if (k > word && at(k) == '.' && digit(at(k + 1)))
                for (++k; digit(at(k));) ++k;
            size_t next = k;
            if (at(next) == '<' && (next > word || at(next - 1) == ':') && at(next + 1) != ' ') {
                next = past_angles(next);
                if (next == std::string_view::npos) return k;
                k = next;
            }
            // (A function's parameters are of a name only where the name goes on inside it.)
            if ((at(next) == '(' || at(next) == '{') && (at(next) == '(' ? next > from : next == word)) next = past(next);
            if (next > k && s_.compare(next, 8, " const::") == 0) next += 6;
            if (at(next) != ':' || at(next + 1) != ':') return k;
            k = next + 2;
        }
    }
    bool name_starts() const {
        const char c = at(i_);
        return letter(c) || (c == '.' && letter(at(i_ + 1))) || has("{anonymous}::") || has("<unnamed>::");
    }

    // ------------------------------------------------ statements

    // What closes a statement around this one: >>, >>>, a bracket.
    bool closes() const { return i_ >= s_.size() || has(">>") || has(">") || has(")") || has("}") || has("]"); }
    void semicolon() {
        skip();
        while (at(i_) == ';') ++i_, skip();
    }

    // A statement that is not read as one: to its end, whole.
    u32 other(size_t from) {
        i_ = from;
        while (i_ < s_.size() && s_[i_] != ';') {
            const char c = s_[i_];
            if (c == ')' || c == '}' || c == ']') break;
            if (has(">>") && i_ > from && at(i_ - 1) != ' ') break;
            if (has(">>>")) break;
            i_ = c == '(' || c == '[' || c == '{' || c == '"' ? std::max(c == '"' ? quoted(i_) : past(i_), i_ + 1) : i_ + 1;
        }
        if (i_ == from) ++i_;
        const std::string t = piece(from, i_);
        semicolon();
        return t.empty() ? kNone : make("other", t);
    }
    size_t quoted(size_t k) const {
        const char q = s_[k++];
        while (k < s_.size() && s_[k] != q) k += s_[k] == '\\' ? 2 : 1;
        return std::min(k + 1, s_.size());
    }

    u32 block() {
        ++i_;  // {
        std::vector<u32> kids;
        for (skip(); i_ < s_.size() && !has("}"); skip()) add(kids, statement());
        if (i_ < s_.size()) ++i_;
        // (A variable is listed at the block's start and declared again, with its
        // place, where the source declares it: the second says it all.)
        for (const u32 a : kids) {
            if (nodes_[a].kind != "variable" || !nodes_[a].marks.empty()) continue;
            for (const u32 b : kids) nodes_[a].dead |= b != a && declared_in(b, nodes_[a].name);
        }
        std::erase_if(kids, [this](u32 n) { return nodes_[n].dead; });
        return make("block", {}, std::move(kids));
    }
    bool declared_in(u32 n, const std::string& name) const {
        const Node& x = nodes_[n];
        if (x.kind == "variable" && !x.marks.empty() && x.name == name) return true;
        return std::ranges::any_of(x.kids, [&](u32 k) { return declared_in(k, name); });
    }

    // "static const struct Point * p = ...;": its type, its name and what it starts as.
    u32 declaration() {
        const size_t from = i_;
        size_t k = i_, name = 0, name_to = 0, words = 0;
        for (;;) {
            while (at(k) == ' ') ++k;
            const char c = at(k);
            if (c == '*' || c == '&') {
                if (!words) return kNone;
                while (at(k) == '*' || at(k) == '&') ++k;
            } else if (c == '(' && words && at(k + 1) == '*') {  // int (*f) (int)
                name = k + 2;
                while (at(name) == ' ' || at(name) == '*') ++name;
                name_to = name_end(name);
                k = past(k);
                while (at(k) == ' ') ++k;
                if (at(k) == '(') k = past(k);
                words = 2;
                while (at(k) == ' ') ++k;
                if (letter(at(k))) name = k, name_to = k = name_end(k);  // int (*<T56>) (int) f
                break;
            } else if (c == '[' && words && s_.compare(past(k), 2, " &") == 0) {  // int[3] & v
                k = past(k);
            } else if (letter(c) || c == '<' || (c == '.' && at(k - 1) == ' ') || (c == '{' && s_.compare(k, 11, "{anonymous}") == 0)) {
                const size_t end = c == '<' ? past_angles(k) : name_end(k);
                if (end == std::string_view::npos || end == k) return kNone;
                name = k, name_to = k = end;
                ++words;
            } else {
                break;
            }
        }
        const size_t type_to = name;
        while (at(k) == '[' && !mark_length(s_, k)) k = past(k);  // a[3]
        while (at(k) == ' ') ++k;
        if (at(k) == '[') k = past(k);  // [value-expr: ...]
        while (at(k) == ' ') ++k;
        const bool starts = at(k) == '=' && at(k + 1) == ' ';
        if (words < 2 || (!starts && at(k) != ';' && at(k) != ':')) return kNone;
        const std::string whole = piece(from, k);
        std::vector<u32> kids;
        if (starts) {
            i_ = k + 1;
            add(kids, expression());
        } else {
            i_ = k;
        }
        skip();
        if (at(i_) == ':') while (i_ < s_.size() && s_[i_] != ';') ++i_;
        if (at(i_) != ';' && !closes()) return i_ = from, kNone;
        semicolon();
        const bool type = whole.starts_with("typedef ");
        const u32 n = make(type ? "typedef" : "variable", {}, std::move(kids));
        nodes_[n].name = piece(name, name_to);
        nodes_[n].text = nodes_[n].name + " '" + std::string(str_trim(piece(from, type_to))) + piece(name_to, std::min(s_.find_first_of(" ;", name_to), s_.size())) + "'";
        return n;
    }

    u32 statement() {
        if (++deep_ > kDeepest) return --deep_, other(i_);
        std::vector<Mark> m = marks();
        const size_t from = i_;
        u32 n = kNone;
        if (has("{")) {
            n = block();
        } else if (has("<<cleanup_point") || has("<<< Unknown tree:")) {
            n = expression();
            semicolon();
        } else if (has("<") && at(i_ + 1) != '<' && past_angles(i_) != std::string_view::npos && at(past_angles(i_)) == ':') {  // <D.3004>:;
            const size_t end = past_angles(i_);
            n = make("label", piece(i_, end));
            nodes_[n].name = nodes_[n].text;
            i_ = end + 1;
            semicolon();
        } else if (word("goto")) {
            i_ += 4;
            skip();
            const size_t end = std::min(s_.find(';', i_), s_.size());
            n = make("goto", piece(i_, end));
            i_ = end;
            semicolon();
        } else if (word("return")) {
            i_ += 6;
            skip();
            std::vector<u32> kids;
            if (at(i_) != ';' && !closes()) add(kids, whole_expression());
            n = make("return", {}, std::move(kids));
            semicolon();
        } else if (word("case") || word("default")) {
            const size_t end = std::min(s_.find(":;", i_), s_.size());
            const bool fits = end < s_.find('\n', i_);
            if (fits) {
                n = make(word("case") ? "case" : "default", word("case") ? piece(i_ + 4, end).substr(piece(i_ + 4, end).starts_with(' ')) : std::string());
                i_ = end + 1;
                semicolon();
            }
        } else if (word("if")) {
            i_ += 2;
            std::vector<u32> kids;
            add(kids, in_brackets());
            for (const char* way : {"then", "else"}) {
                skip();
                if (way[0] == 'e' && !word("else")) break;
                if (way[0] == 'e') i_ += 4;
                std::vector<u32> does;
                add(does, statement());
                // (A block with a single way's statements in it is that way's own.)
                if (does.size() == 1 && nodes_[does[0]].kind == "block" && nodes_[does[0]].marks.empty()) does = nodes_[does[0]].kids;
                kids.push_back(make(way, {}, std::move(does)));
            }
            n = make("if", {}, std::move(kids));
        } else if (std::string_view w = structured(); !w.empty()) {
            i_ += w.size();
            skip();
            std::vector<u32> kids;
            if (at(i_) == '(') add(kids, in_brackets()), skip();
            if (at(i_) == '{') add(kids, statement());
            n = make(std::string(w), {}, std::move(kids));
        } else if (n = declaration(); n == kNone) {
            i_ = from;
            // (The expression's first node has the places before it.)
            pending_ = std::exchange(m, {});
            n = whole_expression();
            skip();
            if (n == kNone || (at(i_) != ';' && !closes() && s_.substr(from, i_ - from).find_last_of("\n") != i_ - from - 1 && !line_starts())) n = other(from);
            else semicolon();
        }
        if (i_ <= from) i_ = from + 1;
        put_marks(n, std::move(m));
        --deep_;
        return n;
    }
    // Only spaces before this on its line.
    bool line_starts() const {
        size_t k = i_;
        while (k > 0 && s_[k - 1] == ' ') --k;
        return k == 0 || s_[k - 1] == '\n';
    }
    std::string_view structured() const {
        for (const std::string_view w : {"while", "switch", "try", "finally", "catch", "do", "for"})
            if (word(w)) return w;
        return {};
    }
    u32 in_brackets() {
        skip();
        if (at(i_) != '(') return kNone;
        const size_t end = past(i_);
        ++i_;
        const u32 n = whole_expression();
        skip();
        i_ = at(i_) == ')' ? i_ + 1 : end;
        return n;
    }

    // ------------------------------------------------ expressions

    // One, or several with commas between.
    u32 whole_expression() {
        const size_t from = i_;
        std::vector<u32> kids;
        add(kids, expression());
        for (skip(); at(i_) == ',' && !kids.empty(); skip()) {
            ++i_;
            const u32 more = expression();
            if (more == kNone) break;
            kids.push_back(more);
        }
        if (kids.size() < 2) return kids.empty() ? kNone : kids[0];
        const std::string text = piece(from, i_);
        return make(",", text, std::move(kids));
    }

    static int strength(std::string_view op) {
        if (op == "=") return 1;
        if (op == "?") return 2;
        if (op == "||") return 3;
        if (op == "&&") return 4;
        if (op == "|") return 5;
        if (op == "^") return 6;
        if (op == "&") return 7;
        if (op == "==" || op == "!=") return 8;
        if (op == "<" || op == ">" || op == "<=" || op == ">=") return 9;
        if (op == "<<" || op == ">>") return 10;
        if (op == "+" || op == "-") return 11;
        return 12;  // (*, /, % and those of GCC's own: /[ex], r<<)
    }
    // The operator after a space here, with one after it too ("" none): `a < b`, not `a>`.
    std::string_view infix() const {
        if (!i_ || !space(at(i_ - 1))) return {};
        size_t k = i_;
        while (k < s_.size() && !space(s_[k]) && k - i_ < 8 && s_[k] != ';' && s_[k] != ',') ++k;
        const std::string_view op = s_.substr(i_, k - i_);
        if (op.empty() || !space(at(k)) || op.starts_with(">>>") || op == ":" || op == "{" || op == "}") return {};
        if (op.find_first_of("(){}\"'") != std::string_view::npos) return {};
        const size_t sign = op.find_first_of("+-*/%<>=!&|^?");
        return sign == 0 || (sign != std::string_view::npos && op.size() > 1) ? op : std::string_view{};
    }

    u32 expression(int least = 0) {
        if (++deep_ > kDeepest) return --deep_, kNone;
        std::vector<Mark> m = std::exchange(pending_, {});
        for (const Mark& x : marks()) m.push_back(x);
        const size_t from = i_;
        std::vector<u32> spine;  // (those that start here, the innermost first: whose the places before them are)
        u32 n = operand(&spine);
        for (skip(); n != kNone; skip()) {
            const std::string_view op = infix();
            if (op.empty() || strength(op) <= least || spine.size() >= static_cast<size_t>(kDeepest)) break;
            i_ += op.size();
            std::vector<u32> kids{n};
            if (op == "?") {
                add(kids, expression(1));
                skip();
                if (at(i_) == ':') ++i_;
                add(kids, expression(1));
            } else {
                add(kids, expression(op == "=" ? 0 : strength(op)));
            }
            n = make(op == "?" ? "?:" : std::string(op), piece(from, i_), std::move(kids));
            spine.push_back(n);
        }
        for (size_t k = 0; k < spine.size() && k < m.size(); ++k) nodes_[spine[spine.size() - 1 - k]].marks.assign(1, m[k]);
        // (A place before a name or a constant alone: a function's return of one.)
        if (spine.empty() && n != kNone && !m.empty() && nodes_[n].marks.empty()) nodes_[n].marks.assign(1, m.back());
        --deep_;
        return n;
    }

    // Whether the brackets at i_ hold a type: a cast's.
    bool cast_here(size_t end) const {
        const std::string_view t = str_trim(s_.substr(i_ + 1, end - i_ - 2));
        if (t.empty() || !(letter(t[0]) || t[0] == '<' || t[0] == '{')) return false;
        bool ended = false;  // (nothing but a qualifier follows a * or a &)
        for (size_t k = 0; k < t.size();) {
            if (t[k] == ' ') {
                ++k;
            } else if (letter(t[k]) || (t[k] == '.' && k > 0 && t[k - 1] == ' ' && k + 1 < t.size() && letter(t[k + 1]))) {  // (struct ._anon_0 &)
                Dump d(t, nodes_);
                const size_t to = std::max(d.name_end(k), k + 1);
                const std::string_view w = t.substr(k, to - k);
                if (ended && w != "const" && w != "volatile" && w != "restrict" && w != "__restrict__" && w != "__restrict") return false;
                k = to;
            } else if (t[k] == '*' || t[k] == '&') {
                ended = true;
                ++k;
            } else if (t[k] == '(' || t[k] == '[') {  // int (*) (int), T[3]
                if (t[k] == '(' && k + 1 < t.size() && t[k + 1] != '*' && t[k + 1] != '&' && !ended) return false;
                Dump d(t, nodes_);
                if (t[k] == '[' && mark_length(t, k)) return false;
                k = d.past(k);
                ended = true;
            } else if (t[k] == '<' || t[k] == '{') {
                Dump d(t, nodes_);
                const size_t to = t[k] == '<' ? d.past_angles(k) : d.past(k);
                if (to == std::string_view::npos) return false;
                k = to;
            } else {
                return false;
            }
        }
        size_t k = end;
        if (at(k) == ' ') ++k;
        else return letter(at(k)) || digit(at(k)) || at(k) == '&' || at(k) == '(' || at(k) == '"' || (at(k) == '[' && mark_length(s_, k));
        const char c = at(k), after = at(k + 1);
        if (letter(c) || digit(c) || c == '(' || c == '"' || c == '\'' || c == '{') return true;
        if (c == '[') return mark_length(s_, k) != 0;
        if (c == '<') return after != ' ' && after != '=';
        return std::string_view("&*-~!+ .").contains(c) && after != ' ' && after != '=' && !(c == '&' && after == '&');
    }

    // The words of a node GCC writes by its code: TARGET_EXPR <a, b>.
    static bool by_code(std::string_view w) {
        if (w.size() < 5 || !(w.ends_with("_EXPR") || w.ends_with("_REF") || w.ends_with("_CST") || w.ends_with("_COND") || w.ends_with("_SUM"))) return false;
        return std::ranges::all_of(w, [](char c) { return (c >= 'A' && c <= 'Z') || digit(c) || c == '_'; });
    }
    static std::string lower(std::string_view w) {
        std::string out(w);
        for (char& c : out)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c | 32);
        return out;
    }
    void list(std::vector<u32>& kids, char close) {
        for (skip(); i_ < s_.size() && at(i_) != close; skip()) {
            const size_t from = i_;
            // (An aggregate's: which member or element, .x= or [0 ... 3]=.)
            if (close == '}' && !mark_length(s_, i_)) {
                const size_t eq = s_.find('=', i_);
                if (at(i_) == '.' && letter(at(i_ + 1)) && eq == name_end(i_)) i_ = eq + 1;
                else if (at(i_) == '[' && at(past(i_)) == '=') i_ = past(i_) + 1;
            }
            const u32 n = at_block() ? statement() : expression();
            add(kids, n);
            skip();
            if (at(i_) == ',') ++i_;
            else if (at(i_) == ';') semicolon();
            else if (at(i_) != close) break;
            if (i_ <= from) break;
        }
    }
    bool at_block() {
        const size_t back = i_;
        marks();
        const bool yes = at(i_) == '{' && at(i_ + 1) == '\n';
        i_ = back;
        return yes;
    }

    u32 operand(std::vector<u32>* spine) {
        skip();
        const size_t from = i_;
        const char c = at(i_);
        u32 n = kNone;
        bool leaf = false;
        if (has("<<cleanup_point")) {
            i_ += 15;
            std::vector<u32> kids;
            // (One statement, or all those that make up an aggregate's start.)
            for (skip(); i_ < s_.size() && !has(">>") && !has("}") && !has(")"); skip()) add(kids, statement());
            if (!has(">>")) i_ = std::min(s_.find(">>", i_), s_.size());
            i_ = std::min(i_ + 2, s_.size());
            n = make("cleanup_point", {}, std::move(kids));
        } else if (has("<<< Unknown tree:")) {
            i_ += 17;
            skip();
            const size_t end = name_end(i_);
            const std::string kind(s_.substr(i_, end - i_));
            i_ = std::max(end, i_);
            std::vector<u32> kids;
            for (skip(); i_ < s_.size() && !has(">>>"); skip()) add(kids, statement());
            i_ = std::min(i_ + 3, s_.size());
            n = make(kind.empty() ? "other" : kind, {}, std::move(kids));
        } else if (c == '(') {
            const size_t end = past(i_);
            if (cast_here(end)) {
                i_ = end;
                std::vector<u32> kids;
                add(kids, expression(12));
                n = make("cast", piece(from, i_), std::move(kids));
                spine->push_back(n);
                return n;  // (what follows is of what is cast)
            }
            ++i_;
            n = whole_expression();
            skip();
            i_ = at(i_) == ')' ? i_ + 1 : end;
            if (n == kNone) n = make("other", piece(from, i_));
        } else if (c == '"') {
            i_ = quoted(i_);
            while (at(i_) == ' ' && at(i_ + 1) == '"') i_ = quoted(i_ + 1);
            n = make("string", piece(from, i_));
        } else if (c == '\'') {
            i_ = quoted(i_);
            n = make("constant", piece(from, i_));
        } else if (digit(c) || ((c == '-' || c == '.') && digit(at(i_ + 1)))) {
            for (++i_; ident(at(i_)) || at(i_) == '.' || ((at(i_) == '+' || at(i_) == '-') && (at(i_ - 1) == 'e' || at(i_ - 1) == 'p'));) ++i_;
            n = make("constant", piece(from, i_));
        } else if (c == '{') {
            ++i_;
            std::vector<u32> kids;
            list(kids, '}');
            i_ = past(from);
            n = make("constructor", piece(from, i_), std::move(kids));
        } else if (c && std::string_view("-~!&*+").contains(c)) {
            const size_t len = (c == '+' || c == '-' || c == '&') && at(i_ + 1) == c ? 2 : 1;
            if (len == 1 && (c == '+' || space(at(i_ + 1)))) return kNone;
            i_ += len;
            std::vector<u32> kids;
            add(kids, expression(12));
            n = make(std::string(s_.substr(from, len)), piece(from, i_), std::move(kids));
            spine->push_back(n);
            return n;
        } else if (c == '<' && at(i_ + 1) != '<' && past_angles(i_) != std::string_view::npos) {  // <retval>
            i_ = past_angles(i_);
            n = make("name", piece(from, i_));
            leaf = true;
        } else if (name_starts()) {
            size_t end = name_end(i_);
            const std::string_view name = s_.substr(i_, end - i_), bare = name.substr(0, name.find('<'));
            const bool code = by_code(bare);
            i_ = end;
            if (code && at(i_) == ' ' && at(i_ + 1) == '<') {
                i_ += 2;
                std::vector<u32> kids;
                list(kids, '>');
                const size_t close = at(i_) == '>' ? i_ : s_.find('>', i_);
                i_ = close == std::string_view::npos ? s_.size() : close + 1;
                n = make(lower(bare), piece(from, i_), std::move(kids));
                spine->push_back(n);
            } else if (code && at(i_) == '(') {  // VIEW_CONVERT_EXPR<int>(x)
                ++i_;
                std::vector<u32> kids;
                add(kids, whole_expression());
                skip();
                if (at(i_) == ')') ++i_;
                n = make(lower(bare), piece(from, i_), std::move(kids));
                spine->push_back(n);
            } else if (name == "MEM") {  // MEM <int> [(int *)p + 4B]
                if (at(i_) == ' ' && at(i_ + 1) == '<') i_ = std::min(past_angles(i_ + 1), s_.size());
                if (at(i_) == ' ') ++i_;
                std::vector<u32> kids;
                if (at(i_) == '[') {
                    const size_t close = past(i_);
                    ++i_;
                    add(kids, expression());
                    i_ = close;
                }
                n = make("mem", piece(from, i_), std::move(kids));
                spine->push_back(n);
            } else {
                n = make("name", std::string(name));
                leaf = true;
            }
        }
        if (n == kNone) return kNone;
        // What follows it: a call's arguments, an index, a member, ++.
        for (;;) {
            size_t k = i_;
            if (at(k) == ' ' && at(k + 1) == '(') ++k;
            if (at(k) == '(') {
                const size_t end = past(k);
                i_ = k + 1;
                std::vector<u32> kids;
                if (!leaf) kids.push_back(n);
                list(kids, ')');
                i_ = end;
                n = make("call", piece(from, i_), std::move(kids));
            } else if (at(k) == '[' && !mark_length(s_, k)) {
                const size_t end = past(k);
                i_ = k + 1;
                std::vector<u32> kids{n};
                add(kids, expression());
                i_ = end;
                n = make("index", piece(from, i_), std::move(kids));
            } else if ((at(k) == '.' && (letter(at(k + 1)) || at(k + 1) == '<')) || (at(k) == '-' && at(k + 1) == '>')) {
                i_ = k + (at(k) == '.' ? 1 : 2);
                i_ = std::max(at(i_) == '<' ? std::min(past_angles(i_), s_.size()) : name_end(i_), i_ + 1);
                n = make("member", piece(from, i_), {n});
            } else if ((at(k) == '+' && at(k + 1) == '+') || (at(k) == '-' && at(k + 1) == '-')) {
                i_ = k + 2;
                n = make(std::string(s_.substr(k, 2)), piece(from, i_), {n});
            } else {
                break;
            }
            leaf = false;
            spine->push_back(n);
        }
        return n;
    }

    std::string_view s_;
    std::vector<Node>& nodes_;
    size_t i_ = 0;
    int deep_ = 0;
    std::vector<Mark> pending_;  // (a statement's places that are its expression's)
};

// ---------------------------------------------------------------- each node's piece of the source

class Placer {
public:
    Placer(std::vector<Node>& nodes, const SourceCode& code, std::string_view source) : nodes_(nodes), code_(code), source_(source) {}

    // The place GCC gives a node, as the piece of the source around it, with its parts'.
    void place(u32 n) {
        Node& x = nodes_[n];
        for (const u32 k : x.kids) place(k);
        if (!x.marks.empty() && same_source(x.marks[0].file, source_)) {
            const u32 at = code_.offset(x.marks[0].line, x.marks[0].col), t = at == kNone ? kNone : code_.token_at(at);
            // (What only wraps another node is placed by whatever made it need one: the whole of a for.)
            const bool wraps = (x.kind == "cleanup_point" || x.kind == "expr_stmt") && std::ranges::any_of(x.kids, [this](u32 k) { return nodes_[k].from != kNone; });
            if (t != kNone && !wraps) around(t, &x.from, &x.to);
            if (t != kNone && x.kind == "variable") x.to = declarator_end(t);
            if (t != kNone && x.kind == "variable" && is(t + 1, {")"}) && is(t + 2, {"("}) && code_.tokens()[t + 1].match != kNone) x.from = code_.tokens()[code_.tokens()[t + 1].match].at;
            if (t != kNone && (x.kind == "case" || x.kind == "default")) x.to = up_to(t, ":");
        }
        for (const u32 k : x.kids) join(n, k);
        // (GCC points at what is returned: the word before it is the statement's too.)
        if (x.from != kNone && x.kind == "return")
            if (const u32 t = code_.token_from(x.from); t > 0 && code_.word(t - 1) == "return") x.from = code_.tokens()[t - 1].at;
        leaves(n);
    }
    // Names and constants have no place in GCC's tree: found in their parent's piece.
    void leaves(u32 n) {
        const Node& x = nodes_[n];
        u32 used = x.from;
        for (const u32 k : x.kids) {
            Node& leaf = nodes_[k];
            if (leaf.from != kNone) {
                used = std::max(used, leaf.to);
                continue;
            }
            if (x.from == kNone || (leaf.kind != "name" && leaf.kind != "constant" && leaf.kind != "string")) continue;
            for (u32 t = code_.token_from(used); t < code_.tokens().size() && code_.tokens()[t].to <= x.to; ++t) {
                if (code_.word(t) != leaf.text || std::ranges::any_of(x.kids, [&](u32 o) { return nodes_[o].from != kNone && nodes_[o].from <= code_.tokens()[t].at && code_.tokens()[t].at < nodes_[o].to; })) continue;
                leaf.from = code_.tokens()[t].at;
                used = leaf.to = code_.tokens()[t].to;
                break;
            }
        }
    }
    // Then the names still without one, by the first of that name in the
    // smallest piece around them; and what is only around such names.
    void settle(u32 n, u32 from, u32 to) {
        Node& x = nodes_[n];
        if (x.from != kNone) from = x.from, to = x.to;
        if (from == kNone) return;
        if (x.from == kNone && x.kind == "name")
            for (u32 t = code_.token_from(from); t < code_.tokens().size() && code_.tokens()[t].to <= to && x.from == kNone; ++t)
                if (code_.word(t) == x.text) x.from = code_.tokens()[t].at, x.to = code_.tokens()[t].to;
        if (x.from == kNone && x.kind == "constructor")
            for (u32 t = code_.token_from(from); t < code_.tokens().size() && code_.tokens()[t].to <= to; ++t) {
                if (code_.word(t) != "{" || code_.tokens()[t].match == kNone) continue;
                x.from = code_.tokens()[t].at, x.to = code_.tokens()[code_.tokens()[t].match].to;
                leaves(n);
                break;
            }
        const bool none = x.from == kNone;
        for (const u32 k : x.kids) {
            settle(k, from, to);
            if (none && x.kind != "then" && x.kind != "else") join(n, k);
        }
    }
    void join(u32 n, u32 kid) {
        Node& x = nodes_[n];
        const Node& k = nodes_[kid];
        if (k.from == kNone) return;
        x.from = x.from == kNone ? k.from : std::min(x.from, k.from);
        x.to = x.to == kNone ? k.to : std::max(x.to, k.to);
    }
    // A function's: from the line its name is on to the end of its body.
    void whole_function(u32 n, std::string_view name) {
        Node& x = nodes_[n];
        for (const u32 k : x.kids) join(n, k);
        if (x.from == kNone || name.empty()) return;
        u32 t = code_.token_from(x.from);
        while (t > 0 && !(code_.word(t - 1) == name && code_.word(t) == "(")) --t;
        if (!t) return;
        const u32 head = t - 1;
        for (t = after(t); t < code_.tokens().size() && code_.word(t) != "{"; ++t)
            if (code_.word(t) == ";" || code_.word(t) == "}") return;  // (a declaration, or a call)
        const u32 last = t < code_.tokens().size() ? code_.tokens()[t].match : kNone;
        if (last == kNone || code_.tokens()[last].to < x.to) return;
        const u32 line = code_.offset(code_.place(code_.tokens()[head].at).line, 1);
        x.from = std::min(x.from, code_.tokens()[code_.token_from(line)].at);
        x.to = code_.tokens()[last].to;
    }

private:
    u32 after(u32 bracket) const { return code_.tokens()[bracket].match == kNone ? bracket + 1 : code_.tokens()[bracket].match + 1; }
    bool is(u32 t, std::initializer_list<std::string_view> words) const { return std::ranges::find(words, code_.word(t)) != words.end(); }
    // Where what a declaration says of one name ends: its [3], (x), {x} and = x.
    u32 declarator_end(u32 t) const {
        const u32 to = code_.tokens()[t].to;
        if (is(t + 1, {")"}) && is(t + 2, {"("})) return up_to(t + 1, ",");  // int (*f)(int) = x
        return is(t + 1, {"=", "[", "(", "{"}) ? up_to(t, ",") : to;
    }
    // Where the tokens from t to the next of these, or the statement's end, end.
    u32 up_to(u32 t, std::string_view stop) const {
        u32 to = code_.tokens()[t].to;
        for (++t; t < code_.tokens().size() && code_.word(t) != stop && !is(t, {";", ")", "]", "}"}); ++t) {
            if (const u32 m = code_.tokens()[t].match; m != kNone && m > t) t = m;
            to = code_.tokens()[t].to;
        }
        return to;
    }
    bool ends_operand(u32 t) const {
        if (t >= code_.tokens().size()) return false;
        if (code_.tokens()[t].kind != SourceCode::kMark) return !is(t, {"return", "case", "else", "do", "goto", "throw"});
        return is(t, {")", "]", "}"});
    }
    // The first token of the operand that ends with one: p in p[i].x.
    u32 operand_start(u32 t) const {
        for (;;) {
            if (is(t, {")", "]", "}"}) && code_.tokens()[t].match != kNone) {
                t = code_.tokens()[t].match;
                if (t == 0 || code_.word(t) == "{" || !ends_operand(t - 1)) return t;
                --t;
            } else if (t > 1 && is(t - 1, {".", "->", "::"}) && ends_operand(t - 2)) {
                t -= 2;
            } else {
                return t;
            }
        }
    }
    // The last token of the operand that starts with one.
    u32 operand_end(u32 t) const {
        const u32 n = static_cast<u32>(code_.tokens().size());
        while (t + 1 < n && is(t, {"-", "+", "!", "~", "*", "&", "++", "--"})) ++t;
        if (t >= n) return n - 1;
        if (is(t, {"(", "[", "{"}) && code_.tokens()[t].match != kNone) t = code_.tokens()[t].match;
        for (;;) {
            if (t + 1 < n && is(t + 1, {"(", "["}) && code_.tokens()[t + 1].match != kNone) t = code_.tokens()[t + 1].match;
            else if (t + 2 < n && is(t + 1, {".", "->", "::"})) t += 2;
            else return t;
        }
    }
    void around(u32 t, u32* from, u32* to) const {
        const std::vector<SourceCode::Token>& all = code_.tokens();
        u32 a = t, b = t;
        if (all[t].kind != SourceCode::kMark) {
            a = operand_start(t);
            // (A macro's use, or a call in C, is placed at its name.)
            if (is(t + 1, {"("}) && all[t + 1].match != kNone && !is(t, {"if", "for", "while", "switch", "return", "catch", "sizeof"})) b = all[t + 1].match;
        } else if (all[t].match != kNone) {
            a = std::min(t, all[t].match), b = std::max(t, all[t].match);
            if (code_.word(a) != "{" && a > 0 && ends_operand(a - 1)) a = operand_start(a - 1);
            else if (code_.word(t) == "(" && b + 1 < all.size() && (all[b + 1].kind != SourceCode::kMark || is(b + 1, {"("}))) b = operand_end(b + 1);  // (a cast)
        } else if (!is(t, {";", ",", ":", "..."})) {
            const bool left = t > 0 && ends_operand(t - 1);
            if (left) a = operand_start(t - 1);
            if (!(left && is(t, {"++", "--"})) && t + 1 < all.size()) b = std::max(operand_end(t + 1), t);
        }
        *from = all[a].at, *to = all[b].to;
    }

    std::vector<Node>& nodes_;
    const SourceCode& code_;
    std::string_view source_;
};

// ---------------------------------------------------------------- the whole of it

// "int norm(const Point&) (null)": what is written, and its last name.
std::string_view function_name(std::string_view heading, std::string_view* last) {
    heading = str_trim(heading);
    if (const size_t with = heading.rfind(" ("); with != std::string_view::npos) heading = heading.substr(0, with);
    size_t open = std::string_view::npos;
    int angles = 0;
    for (size_t k = 0; k < heading.size(); ++k) {
        if (heading[k] == '<') ++angles;
        else if (heading[k] == '>') --angles;
        else if (heading[k] == '(' && angles <= 0 && k > 0 && ident(heading[k - 1])) {
            const size_t close = heading.find(')', k);
            if (close == std::string_view::npos || heading.compare(close + 1, 2, "::") != 0) {
                open = k;
                break;
            }
            k = close;
        }
    }
    std::string_view name = heading.substr(0, open);
    size_t from = name.size();
    while (from > 0 && ident(name[from - 1])) --from;
    *last = name.substr(from);
    return heading;
}

// Every use of a variable and every goto given the node of what it names, by the blocks it is in.
struct Names {
    std::vector<Node>& nodes;
    std::vector<std::unordered_map<std::string_view, u32>> blocks{{}};
    void labels(u32 n) {
        if (nodes[n].kind == "label") blocks[0].emplace(nodes[n].name, n);
        for (const u32 k : nodes[n].kids) labels(k);
    }
    void walk(u32 n) {
        const Node& x = nodes[n];
        const bool block = x.kind == "block";
        if (block) blocks.emplace_back();
        // (Known in its block from its start: GCC lists them there.)
        if (block) for (const u32 k : x.kids) variables(k);
        if (x.kind == "name" || x.kind == "goto")
            for (size_t b = blocks.size(); b-- > 0;)
                if (const auto it = blocks[b].find(x.text); it != blocks[b].end()) {
                    nodes[n].refers = it->second;
                    nodes[it->second].number = 1;
                    break;
                }
        for (const u32 k : x.kids) walk(k);
        if (block) blocks.pop_back();
    }
    void variables(u32 n) {
        const Node& x = nodes[n];
        if (x.kind == "variable") blocks.back().emplace(x.name, n);
        else if (x.kind == "cleanup_point") for (const u32 k : x.kids) variables(k);
    }
};

void write(const std::vector<Node>& nodes, u32 n, u32 depth, std::vector<SyntaxNode>& out) {
    const Node& x = nodes[n];
    std::string text = x.kind;
    if (x.number) text += " #" + std::to_string(x.number);
    if (!x.text.empty()) text += " " + x.text;
    if (x.refers != kNone) text += " #" + std::to_string(nodes[x.refers].number);
    out.push_back({depth, std::move(text), x.from, x.to});
    for (const u32 k : x.kids) write(nodes, k, depth + 1, out);
}
void number(std::vector<Node>& nodes, u32 n, u32* last) {
    if (nodes[n].number) nodes[n].number = ++*last;
    for (const u32 k : nodes[n].kids) number(nodes, k, last);
}

IrShown gcc_tree(std::string_view output, std::string_view source, std::string_view text, bool debug) {
    constexpr std::string_view kFunction = ";; Function ";
    const SourceCode code(text);
    std::vector<SyntaxNode> shown;
    bool placed = false;
    u32 numbers = 0;
    std::string clean;
    for (size_t at = output.starts_with(kFunction) ? 0 : output.find("\n;; Function "); at < output.size();) {
        at = output.find(kFunction, at);
        const size_t nl = std::min(output.find('\n', at), output.size());
        const size_t next = std::min(output.find("\n;; Function ", nl), output.size());
        std::string_view last, body = output.substr(nl, next - nl);
        const std::string_view name = function_name(output.substr(at + kFunction.size(), nl - at - kFunction.size()), &last);
        at = next;
        // Whose: one with a place in this file; with no places at all, one whose name the source has.
        bool any = false, here = false;
        Mark m;
        for (size_t k = 0; !here && (k = body.find('[', k)) != std::string_view::npos; ++k)
            if (mark_length(body, k, &m) && m.line) any = true, here = same_source(m.file, source);
        placed |= any;
        if (!any)
            for (u32 t = 0; !here && t + 1 < code.tokens().size(); ++t) here = !last.empty() && code.word(t) == last && code.word(t + 1) == "(";
        if (!here) continue;
        // (Its other lines of the dump's own, ";; enabled by -tree-original".)
        while (body.starts_with("\n;;") || body.starts_with("\n\n")) body.remove_prefix(std::max<size_t>(std::min(body.find('\n', 1), body.size()), 1));
        std::vector<Node> nodes(1);
        std::vector<u32> kids = Dump(body, nodes).statements();
        nodes[0].kind = "function";
        nodes[0].text = name == last ? std::string(name) : std::string(last) + (last.empty() ? "'" : " '") + std::string(name) + "'";
        nodes[0].kids = std::move(kids);
        Placer place(nodes, code, source);
        for (const u32 k : nodes[0].kids) place.place(k), place.settle(k, kNone, kNone);
        place.whole_function(0, last);
        Names names{nodes};
        names.labels(0);
        names.walk(0);
        number(nodes, 0, &numbers);
        write(nodes, 0, 0, shown);
    }
    if (!shown.empty() && !placed) shown.insert(shown.begin(), {0, "// This GCC does not write where its nodes are in the source: there is nothing to link them by. GCC 16 does.", kNone, kNone});
    return syntax_tree_shown(shown, code, debug);
}

std::vector<std::vector<std::string>> gcc_compilers(const std::vector<std::string>& command) {
    const std::string kind = !command.empty() && compiler_name(command[0]).cxx ? "g++" : "gcc";
    const std::string target = compile_target(command);
    if (target.empty()) return {{kind}};
    std::vector<std::vector<std::string>> out{{target + "-" + kind}};
    // (riscv64-unknown-linux-gnu is riscv64-linux-gnu to a distribution's packages.)
    if (const size_t vendor = target.find("-unknown-"); vendor != std::string::npos) out.push_back({target.substr(0, vendor) + target.substr(vendor + 8) + "-" + kind});
    return out;
}

}  // namespace

BLIT_IR(gcc_tree, 400, {
    .lang = "gcc-tree",
    .name = "GCC syntax tree",
    .forms = {"GCC syntax tree"},
    .maker = "gcc",
    .is_file = [](std::string_view) { return false; },
    .read = [](std::string_view text, IrReader& out) { syntax_tree_read(text, out, [](std::string_view kind) -> u8 { return kind == "function" ? 12 : 0; }); },
    .tree = gcc_tree,
    .makes = [](std::string_view version) { return version.find("Free Software Foundation") != std::string_view::npos; },
    .compilers = gcc_compilers,
    .command = [](std::vector<std::string> command, size_t) {
        const std::vector<std::string> with{"-S", "-fdump-tree-original-lineno=stdout", "-o", "/dev/null"};
        command.insert(command.begin() + 1, with.begin(), with.end());
        return command;
    },
})

}  // namespace blit
