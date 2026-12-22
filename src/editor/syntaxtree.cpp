#include "syntaxtree.hpp"

#include <algorithm>
#include <utility>

namespace blit {

// ---------------------------------------------------------------- the source

namespace {

bool digit(char c) { return c >= '0' && c <= '9'; }
bool word_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || digit(c) || c == '_' || c == '$' || static_cast<unsigned char>(c) >= 0x80; }

// Where a string or a character that starts at i ends (its line's end, where it is not closed).
size_t quoted_end(std::string_view s, size_t i) {
    const char q = s[i++];
    while (i < s.size() && s[i] != q && s[i] != '\n') i += s[i] == '\\' ? 2 : 1;
    return std::min(i < s.size() && s[i] == q ? i + 1 : i, s.size());
}
// R"x(...)x", from its quote.
size_t raw_end(std::string_view s, size_t i) {
    const size_t open = s.find('(', i);
    if (open == std::string_view::npos || open - i > 17) return quoted_end(s, i);
    const std::string close = ")" + std::string(s.substr(i + 1, open - i - 1)) + "\"";
    const size_t end = s.find(close, open);
    return end == std::string_view::npos ? s.size() : end + close.size();
}

constexpr std::string_view kMarks[] = {"<<=", ">>=", "...", "->*", "<=>", "->", "::", "++", "--", "<<", ">>", "<=", ">=", "==", "!=", "&&", "||", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", ".*"};

}  // namespace

SourceCode::SourceCode(std::string_view text) : text_(text), lines_{0} {
    for (size_t i = 0; i < text.size(); ++i)
        if (text[i] == '\n') lines_.push_back(static_cast<u32>(i + 1));
    std::vector<u32> open;
    for (size_t i = 0; i < text.size();) {
        const char c = text[i];
        const size_t from = i;
        Kind kind = kMark;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v' || c == '\\') {
            ++i;
            continue;
        }
        if (text.compare(i, 2, "//") == 0) {
            i = std::min(text.find('\n', i), text.size());
            continue;
        }
        if (text.compare(i, 2, "/*") == 0) {
            const size_t end = text.find("*/", i + 2);
            i = end == std::string_view::npos ? text.size() : end + 2;
            continue;
        }
        if (digit(c) || (c == '.' && i + 1 < text.size() && digit(text[i + 1]))) {
            kind = kNumber;
            for (++i; i < text.size(); ++i) {
                const bool exponent = (text[i] == '+' || text[i] == '-') && std::string_view("eEpP").contains(text[i - 1]) && !(text[from] == '0' && from + 1 < text.size() && (text[from + 1] | 32) == 'x' && (text[i - 1] | 32) == 'e');
                if (!word_char(text[i]) && text[i] != '.' && !exponent && !(text[i] == '\'' && i + 1 < text.size() && word_char(text[i + 1]))) break;
            }
        } else if (word_char(c)) {
            kind = kWord;
            while (i < text.size() && word_char(text[i])) ++i;
            // (A string's prefix is of the string: L"", u8'', R"()".)
            const std::string_view w = text.substr(from, i - from);
            if (i < text.size() && (text[i] == '"' || text[i] == '\'') && w.size() <= 3 && w.find_first_not_of("LuU8R") == std::string_view::npos) {
                kind = kString;
                i = w.ends_with('R') && text[i] == '"' ? raw_end(text, i) : quoted_end(text, i);
            }
        } else if (c == '"' || c == '\'') {
            kind = kString;
            i = quoted_end(text, i);
        } else {
            size_t n = 1;
            for (const std::string_view m : kMarks)
                if (n == 1 && text.compare(i, m.size(), m) == 0) n = m.size();
            i += n;
        }
        const u32 k = static_cast<u32>(tokens_.size());
        tokens_.push_back({static_cast<u32>(from), static_cast<u32>(i), kNone, kind});
        if (kind != kMark) continue;
        if (c == '(' || c == '[' || c == '{') {
            open.push_back(k);
        } else if (c == ')' || c == ']' || c == '}') {
            // (One with no opener is let be; an opener never closed, under one that is, too.)
            const char want = c == ')' ? '(' : c == ']' ? '[' : '{';
            size_t n = open.size();
            while (n > 0 && text[tokens_[open[n - 1]].at] != want) --n;
            if (!n || (c != '}' && n != open.size())) continue;
            tokens_[k].match = open[n - 1];
            tokens_[open[n - 1]].match = k;
            open.resize(n - 1);
        }
    }
}

u32 SourceCode::offset(u32 line, u32 col) const {
    if (!line || !col || line > lines_.size()) return kNone;
    const u32 at = lines_[line - 1] + col - 1, end = line < lines_.size() ? lines_[line] - 1 : static_cast<u32>(text_.size());
    return at <= end ? at : kNone;
}

IrPlace SourceCode::place(u32 offset) const {
    const auto it = std::ranges::upper_bound(lines_, offset) - 1;
    return {static_cast<u32>(it - lines_.begin()) + 1, offset - *it};
}

u32 SourceCode::token_from(u32 offset) const { return static_cast<u32>(std::ranges::lower_bound(tokens_, offset, {}, &Token::at) - tokens_.begin()); }

u32 SourceCode::token_at(u32 offset) const {
    const u32 k = token_from(offset);
    if (k < tokens_.size() && tokens_[k].at == offset) return k;
    return k > 0 && offset < tokens_[k - 1].to ? k - 1 : kNone;
}

u32 SourceCode::end_of(u32 offset) const {
    const u32 k = token_at(offset);
    if (k == kNone) return std::min(offset + 1, static_cast<u32>(text_.size()));
    if (word(k) == ">>") return offset + 1;  // (two templates' ends: this one's)
    return tokens_[k].to;
}

u32 SourceCode::statement_end(u32 offset) const {
    u32 end = end_of(offset);
    for (u32 k = token_from(offset); k < tokens_.size(); ++k) {
        const std::string_view w = word(k);
        if (w == ";" || w == ")" || w == "]" || w == "}") break;
        if (tokens_[k].match != kNone && tokens_[k].match > k) k = tokens_[k].match;
        end = tokens_[k].to;
        if (w == "{") break;
    }
    return end;
}

// ---------------------------------------------------------------- the tab's text

IrShown syntax_tree_shown(const std::vector<SyntaxNode>& nodes, const SourceCode& source, bool places) {
    IrShown v;
    std::vector<IrSpan> above;  // (the node at each depth above)
    for (const SyntaxNode& n : nodes) {
        IrSpan s;
        const size_t depth = std::min<size_t>(n.depth, above.size());
        if (n.placed()) s = {source.place(n.from), source.place(n.to), true};
        else if (depth) s = above[depth - 1], s.own = false;
        above.resize(depth);
        above.push_back(s);
        if (!v.line.empty()) v.text += '\n';
        v.text.append(depth * 2, ' ');
        v.text += n.text;
        if (places && s.own)
            v.text += " <" + std::to_string(s.from.line) + ":" + std::to_string(s.from.col + 1) + ", " + std::to_string(s.to.line) + ":" + std::to_string(s.to.col + 1) + ">";
        v.line.push_back(s.from.line);
        v.span.push_back(s);
    }
    return v;
}

void syntax_tree_read(std::string_view text, IrReader& out, u8 (*symbol)(std::string_view kind)) {
    struct Open {
        size_t row = 0, at = 0, name_at = 0, indent = 0;
        std::string_view name;
        u8 symbol = 0;
    };
    std::vector<Open> open;
    size_t row = 0, last_end = 0;
    auto close = [&](size_t indent) {
        while (!open.empty() && open.back().indent >= indent) {
            const Open& o = open.back();
            out.fold(o.row, row ? row - 1 : 0);
            if (o.symbol && !o.name.empty()) out.symbol(o.name, o.symbol, o.at, last_end, o.name_at);
            open.pop_back();
        }
    };
    for (size_t at = 0; at < text.size(); ++row) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view l = text.substr(at, nl - at);
        const size_t indent = std::min(l.find_first_not_of(' '), l.size());
        close(indent);
        size_t i = std::min(l.find(' ', indent), l.size());
        const std::string_view kind = l.substr(indent, i - indent);
        // (A line said rather than a node of the tree: a comment.)
        if (kind.starts_with("//")) {
            out.ink(at + indent, nl, IrInk::kComment);
            at = nl + 1;
            continue;
        }
        out.ink(at + indent, at + i, IrInk::kKeyword);
        Open o{row, at, at + indent, indent, {}, symbol(kind)};
        bool named = false, first = true;  // (its name is the last word before its type)
        while (i < l.size()) {
            const char c = l[i];
            size_t end = i + 1;
            if (c == ' ') {
                i = end;
                continue;
            }
            if (c == '#' && end < l.size() && digit(l[end])) {
                while (end < l.size() && digit(l[end])) ++end;
                const std::string_view key = l.substr(i, end - i);
                out.ink(at + i, at + end, IrInk::kLabel);
                if (first && !kind.ends_with(':')) out.define(key, at + i, key.size());
                else out.use(key, at + i, key.size());
            } else if (c == '\'') {
                // (A type can have a quote in it, 'char[' ']'; it ends where a space or the line's end follows.)
                do end = std::min(l.find('\'', end), l.size() - 1) + 1;
                while (end < l.size() && l[end] != ' ' && l[end] != ':' && l[end] != ']' && l[end] != ')' && l[end] != ',' && l[end] != '\'');
                out.ink(at + i, at + end, IrInk::kType);
                named = true;
            } else if (c == '"') {
                end = quoted_end(l, i);
                out.ink(at + i, at + end, IrInk::kString);
            } else if (digit(c)) {
                while (end < l.size() && (word_char(l[end]) || l[end] == '.')) ++end;
                out.ink(at + i, at + end, IrInk::kNumber);
            } else if (word_char(c) || c == '~') {
                while (end < l.size() && l[end] != ' ' && (word_char(l[end]) || l[end] == ':' || l[end] == '~')) ++end;
                if (l.substr(i, end - i).starts_with("operator")) end = std::min(l.find(' ', end), l.size());
                if (!named) o.name = l.substr(i, end - i), o.name_at = at + i;
            } else if (c == '<' && end < l.size() && (l[end] >= 'A' && l[end] <= 'Z') && l.find('>', end) != std::string_view::npos) {
                end = l.find('>', end) + 1;  // (<LValueToRValue>)
                out.ink(at + i, at + end, IrInk::kAttribute);
            }
            first = false;
            i = end;
        }
        open.push_back(o);
        last_end = nl;
        at = nl + 1;
    }
    close(0);
}

}  // namespace blit
