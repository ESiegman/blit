// D2's text read into its maps (d2.hpp).
#include <algorithm>
#include <cctype>

#include "d2.hpp"

namespace blit {

namespace {

constexpr int kDeepest = 100;

std::string trimmed(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

class Parser {
public:
    explicit Parser(std::string_view s) : s_(s) {}
    bool map(D2Map* out, bool inner, u32 opened);
    std::string why;
    u32 at = 1;

private:
    bool fail(const std::string& w, u32 line = 0) {
        why = w, at = line ? line : line_;
        return false;
    }
    char peek(size_t k = 0) const { return i_ + k < s_.size() ? s_[i_ + k] : '\0'; }
    bool done() const { return i_ >= s_.size(); }
    bool next(std::string_view t) const { return s_.substr(i_).starts_with(t); }
    void step(size_t n = 1) {
        for (; n > 0 && i_ < s_.size(); --n) line_ += s_[i_++] == '\n';
    }
    void blanks() {
        while (peek() == ' ' || peek() == '\t' || peek() == '\r' || (peek() == '\\' && peek(1) == '\n')) step(peek() == '\\' ? 2 : 1);
    }
    bool between();  // spaces, line ends, ; and comments
    // Where a # starts a comment: at a word's start, or after a space.
    bool comment() const { return peek() == '#' && (i_ == 0 || std::isspace(static_cast<unsigned char>(s_[i_ - 1])) || std::string_view(";{}[").find(s_[i_ - 1]) != std::string_view::npos); }
    // An arrow here ("->", "<--", "<->", "--"): its length, else 0.
    size_t arrow(std::string* kind) const;
    bool quoted(std::string* out);
    bool word(D2Word* w);
    bool path(D2Path* p);
    bool connection(D2Entry* e, D2Path first);
    bool block(D2Value* v);
    bool list(D2Value* v);
    bool value(D2Value* v);
    bool entry(D2Entry* e);

    std::string_view s_;
    size_t i_ = 0;
    u32 line_ = 1;
    int depth_ = 0;
    bool group_ = false;  // (in a connection's ( ): a ) ends a name there)
};

bool Parser::between() {
    for (;;) {
        const char c = peek();
        if (done()) return true;
        if (std::isspace(static_cast<unsigned char>(c)) || c == ';') {
            step();
        } else if (c == '#') {
            while (!done() && peek() != '\n') step();
        } else if (next("\"\"\"")) {
            const u32 from = line_;
            const size_t e = s_.find("\"\"\"", i_ + 3);
            if (e == std::string_view::npos) return fail("a \"\"\" is wanted at the comment's end", from);
            step(e + 3 - i_);
        } else {
            return true;
        }
    }
}

size_t Parser::arrow(std::string* kind) const {
    size_t n = 0;
    const bool left = peek() == '<';
    if (left) ++n;
    size_t dashes = 0;
    while (peek(n) == '-') ++n, ++dashes;
    const bool right = peek(n) == '>';
    if (right) ++n;
    if (dashes == 0 || n < 2) return 0;
    *kind = left && right ? "<->" : left ? "<-" : right ? "->" : "--";
    return n;
}

bool Parser::quoted(std::string* out) {
    const char q = peek();
    const u32 from = line_;
    step();
    while (!done() && peek() != '\n') {
        if (peek() == q) {
            if (q == '\'' && peek(1) == q) {  // ('' in '...': one)
                *out += q, step(2);
                continue;
            }
            return step(), true;
        }
        if (peek() == '\\' && q == '"' && i_ + 1 < s_.size()) {
            const char c = peek(1);
            *out += c == 'n' ? '\n' : c == 't' ? '\t' : c;
            step(2);
            continue;
        }
        *out += peek(), step();
    }
    return fail(std::string("a ") + q + " is wanted at the end of this text", from);
}

// One part of a key: in quotes, or up to what ends it.
bool Parser::word(D2Word* w) {
    blanks();
    if (peek() == '"' || peek() == '\'') return w->quoted = true, quoted(&w->text);
    std::string t, kind;
    while (!done()) {
        const char c = peek();
        if (c == '\n' || c == ';' || c == ':' || c == '{' || c == '}' || c == '.' || (c == ')' && group_) || comment()) break;
        if ((c == '-' || c == '<') && arrow(&kind)) break;
        if (c == '\\' && i_ + 1 < s_.size()) {
            if (peek(1) == '\n') step(2);
            else t += peek(1) == 'n' ? '\n' : peek(1), step(2);
            continue;
        }
        t += c, step();
    }
    w->text = trimmed(t);
    return true;
}

bool Parser::path(D2Path* p) {
    for (;;) {
        D2Word w;
        if (!word(&w)) return false;
        if (w.text.empty() && !w.quoted) return fail(p->empty() ? "a name is wanted here" : "a name is wanted after the .");
        p->push_back(std::move(w));
        blanks();
        if (peek() != '.') return true;
        step();
    }
}

// a -> b -> c, from its first arrow on.
bool Parser::connection(D2Entry* e, D2Path first) {
    e->ends.push_back(std::move(first));
    std::string kind;
    for (;;) {
        blanks();
        const size_t n = arrow(&kind);
        if (!n) return true;
        step(n);
        D2Path to;
        blanks();
        if (done() || std::string_view("\n;:{}").find(peek()) != std::string_view::npos) return fail("something is wanted at the arrow's end");
        if (!path(&to)) return false;
        e->arrows.push_back(kind);
        e->ends.push_back(std::move(to));
        if (e->ends.size() > 500) return fail("too many in one chain");
    }
}

// |md ... |, with more marks after the | where the text has a | in it.
bool Parser::block(D2Value* v) {
    const u32 from = line_;
    std::string open;
    step();
    while (!done() && !std::isalnum(static_cast<unsigned char>(peek())) && !std::isspace(static_cast<unsigned char>(peek()))) open += peek(), step();
    std::string close(open.rbegin(), open.rend());
    for (char& c : close) c = c == '(' ? ')' : c == '[' ? ']' : c == '{' ? '}' : c == '<' ? '>' : c;
    close += '|';
    while (!done() && !std::isspace(static_cast<unsigned char>(peek()))) v->language += peek(), step();
    const size_t e = s_.find(close, i_);
    if (e == std::string_view::npos) return fail("a " + close + " is wanted at the end of this text", from);
    std::string text(s_.substr(i_, e - i_));
    step(e + close.size() - i_);
    // Its lines, without what they are all set in by.
    std::vector<std::string> lines(1);
    for (const char c : text) {
        if (c == '\n') lines.emplace_back();
        else if (c != '\r') lines.back() += c;
    }
    size_t in = std::string::npos;
    lines[0] = trimmed(lines[0]);
    for (size_t k = 1; k < lines.size(); ++k)
        if (const size_t w = lines[k].find_first_not_of(" \t"); w != std::string::npos) in = std::min(in, w);
    for (size_t k = 0; k < lines.size(); ++k) {
        std::string l = k == 0 || in == std::string::npos ? lines[k] : lines[k].substr(std::min(in, lines[k].size()));
        while (!l.empty() && (l.back() == ' ' || l.back() == '\t')) l.pop_back();
        if (v->text.empty() && l.empty()) continue;
        v->text += (v->text.empty() ? "" : "\n") + l;
    }
    while (v->text.ends_with('\n')) v->text.pop_back();
    v->kind = D2Value::kBlock;
    return true;
}

bool Parser::list(D2Value* v) {
    const u32 from = line_;
    step();
    v->kind = D2Value::kList;
    for (;;) {
        if (!between()) return false;
        if (done()) return fail("a ] is wanted for this", from);
        if (peek() == ']') return step(), true;
        std::string t;
        if (peek() == '"' || peek() == '\'') {
            if (!quoted(&t)) return false;
        } else if (peek() == '{' || peek() == '[' || peek() == '|') {
            return fail("only words are read in a [ ]");
        } else {
            while (!done() && std::string_view("\n;]").find(peek()) == std::string_view::npos && !comment()) t += peek(), step();
        }
        v->list.push_back(trimmed(t));
    }
}

bool Parser::value(D2Value* v) {
    blanks();
    const char c = peek();
    if (c == '|') {
        if (!block(v)) return false;
    } else if (c == '[') {
        if (!list(v)) return false;
    } else if (c == '"' || c == '\'') {
        v->kind = D2Value::kText, v->quoted = true;
        if (!quoted(&v->text)) return false;
    } else if (c != '{') {
        std::string t;
        while (!done() && peek() != '\n' && peek() != ';' && peek() != '}' && !comment()) {
            if (next("${")) {  // (a variable: its } not the map's)
                const size_t e = s_.find('}', i_);
                if (e == std::string_view::npos) return fail("a } is wanted after ${");
                t += s_.substr(i_, e + 1 - i_), step(e + 1 - i_);
                continue;
            }
            if (peek() == '{') break;
            if (peek() == '\\' && i_ + 1 < s_.size()) {
                if (peek(1) == '\n') step(2);
                else t += peek(1) == 'n' ? '\n' : peek(1), step(2);
                continue;
            }
            t += peek(), step();
        }
        v->text = trimmed(t);
        v->kind = v->text == "null" ? D2Value::kNull : v->text.empty() ? D2Value::kNone : D2Value::kText;
    }
    blanks();
    if (peek() == '{') {
        const u32 from = line_;
        step();
        v->map = std::make_shared<D2Map>();
        if (!map(v->map.get(), true, from)) return false;
    }
    return true;
}

bool Parser::entry(D2Entry* e) {
    e->line = line_;
    if (next("...")) {  // (another file, or a variable's map, spread here)
        step(3);
        while (!done() && peek() != '\n' && peek() != ';') {
            const bool shut = peek() == '}' && e->spread.find('{') == std::string::npos;
            if (shut || (peek() == '}' && e->spread.ends_with('}'))) break;
            e->spread += peek(), step();
        }
        e->spread = trimmed(e->spread);
        return true;
    }
    std::string kind;
    if (peek() != '(') {
        D2Path first;
        while (peek() != '(') {
            D2Word w;
            if (!word(&w)) return false;
            if (w.text.empty() && !w.quoted) return fail(first.empty() ? "a name is wanted here" : "a name is wanted after the .");
            first.push_back(std::move(w));
            blanks();
            if (peek() != '.') break;
            step(), blanks();
        }
        if (peek() == '(') e->path = std::move(first);
        else if (arrow(&kind)) {
            if (!connection(e, std::move(first))) return false;
        } else e->path = std::move(first);
    }
    if (peek() == '(' && e->ends.empty()) {
        const u32 from = line_;
        step();
        D2Path first;
        group_ = true;
        if (!path(&first) || !connection(e, std::move(first))) return false;
        group_ = false;
        blanks();
        if (peek() != ')' || e->arrows.empty()) return fail("a connection is wanted in ( ): (a -> b)[0]", from);
        step();
        if (peek() == '[') {
            step();
            while (!done() && peek() != ']' && peek() != '\n') e->index += peek(), step();
            if (peek() != ']') return fail("a ] is wanted");
            step();
        }
        if (peek() == '.') {
            step();
            if (!path(&e->after)) return false;
        }
    }
    blanks();
    if (peek() == ':') return step(), value(&e->value);
    if (peek() == '{') return value(&e->value);
    if (!done() && std::string_view("\n;}").find(peek()) == std::string_view::npos && !comment()) return fail("a : is wanted before \"" + trimmed(std::string(s_.substr(i_, std::min<size_t>(s_.find('\n', i_) - i_, 20)))) + "\"");
    return true;
}

bool Parser::map(D2Map* out, bool inner, u32 opened) {
    if (++depth_ > kDeepest) return fail("too many { } in one another");
    for (;;) {
        if (!between()) return false;
        if (done()) {
            if (inner) return fail("a } is wanted for this", opened);
            break;
        }
        if (peek() == '}') {
            if (!inner) return fail("a } with nothing to end");
            step();
            break;
        }
        D2Entry e;
        if (!entry(&e)) return false;
        out->entries.push_back(std::move(e));
    }
    --depth_;
    return true;
}

}  // namespace

bool d2_parse(std::string_view source, D2Map* out, std::string* why, u32* line) {
    Parser p(source);
    if (p.map(out, false, 1)) return true;
    *why = p.why, *line = p.at;
    return false;
}

}  // namespace blit
