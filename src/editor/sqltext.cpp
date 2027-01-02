#include "sqltext.hpp"

#include <algorithm>
#include <map>
#include <utility>

#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kHead = "-- blit: query ";
constexpr std::string_view kAs = "-- blit: as ";

bool space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
bool digit(char c) { return c >= '0' && c <= '9'; }
bool word_start(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || static_cast<u8>(c) >= 0x80; }
bool word_char(char c) { return word_start(c) || digit(c) || c == '$'; }
char low(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

bool same(std::string_view a, std::string_view b) { return std::ranges::equal(a, b, {}, low, low); }

bool any_of(std::string_view w, std::span<const std::string_view> list) {
    return std::ranges::any_of(list, [&](std::string_view x) { return same(w, x); });
}

// The end of what starts at `i` and ends at a `close`, two of them being one of it.
size_t quoted_end(std::string_view s, size_t i, char close, bool backslash) {
    for (++i; i < s.size(); ++i) {
        if (backslash && s[i] == '\\') {
            ++i;
            continue;
        }
        if (s[i] != close) continue;
        if (close != ']' && i + 1 < s.size() && s[i + 1] == close) {
            ++i;
            continue;
        }
        return i + 1;
    }
    return s.size();
}

// A statement's tokens but for its comments, with their words at hand.
struct Read {
    std::string_view s;
    std::vector<SqlToken> t;
    explicit Read(std::string_view text) : s(text), t(sql_tokens(text)) {
        std::erase_if(t, [](const SqlToken& x) { return x.kind == SqlToken::kComment; });
    }
    size_t size() const { return t.size(); }
    std::string_view text(size_t i) const { return i < t.size() ? s.substr(t[i].a, t[i].b - t[i].a) : std::string_view(); }
    bool is(size_t i, std::string_view w) const { return i < t.size() && t[i].kind != SqlToken::kString && t[i].kind != SqlToken::kQuoted && same(text(i), w); }
    bool word(size_t i) const { return i < t.size() && t[i].kind == SqlToken::kWord; }
    bool named(size_t i) const { return i < t.size() && (t[i].kind == SqlToken::kWord || t[i].kind == SqlToken::kQuoted); }
    // A name, its quotes gone.
    std::string name(size_t i) const {
        const std::string_view w = text(i);
        if (i >= t.size() || t[i].kind != SqlToken::kQuoted || w.size() < 2) return std::string(w);
        const char close = w[0] == '[' ? ']' : w[0];
        std::string out;
        const size_t end = w.back() == close ? w.size() - 1 : w.size();
        for (size_t k = 1; k < end; ++k) {
            out += w[k];
            if (close != ']' && w[k] == close && k + 1 < end) ++k;
        }
        return out;
    }
};

constexpr std::string_view kWriting[] = {"insert", "update", "delete", "merge", "replace", "create", "drop", "alter", "truncate", "grant", "revoke", "comment",
                                         "reindex", "vacuum", "analyze", "analyse", "cluster", "refresh", "copy", "call", "do", "lock", "notify", "import", "security",
                                         "reassign", "checkpoint", "attach", "detach", "prepare", "execute", "load", "discard"};
constexpr std::string_view kChanging[] = {"insert", "update", "delete", "merge"};

// Words that are not a table's alias after its name.
constexpr std::string_view kNoAlias[] = {"where", "on", "join", "left", "right", "inner", "outer", "full", "cross", "natural", "order", "group", "having", "limit",
                                         "union", "except", "intersect", "set", "values", "using", "returning", "window", "fetch", "offset", "for", "default",
                                         "select", "tablesample", "indexed", "not", "when", "from", "with", "as", "add", "drop", "rename", "alter", "cascade", "restrict",
                                         "is", "and", "or", "in", "into", "overriding"};

// Names that are SQL's own words: in quotes when they are a table's or a column's.
constexpr std::string_view kReserved[] = {"all", "and", "any", "array", "as", "asc", "between", "both", "by", "case", "cast", "check", "collate", "column", "commit", "constraint",
                                          "create", "cross", "current_date", "current_time", "current_timestamp", "current_user", "default", "deferrable", "delete", "desc",
                                          "distinct", "do", "drop", "else", "end", "escape", "except", "exists", "false", "fetch", "for", "foreign", "from", "full", "grant",
                                          "group", "having", "in", "index", "inner", "insert", "intersect", "into", "is", "isnull", "join", "leading", "left", "like", "limit",
                                          "natural", "not", "notnull", "null", "offset", "on", "only", "or", "order", "outer", "primary", "references", "returning", "right",
                                          "select", "session_user", "set", "some", "table", "then", "to", "trailing", "transaction", "true", "union", "unique", "update",
                                          "user", "using", "values", "when", "where", "window", "with"};

constexpr std::string_view kStarts[] = {"SELECT", "INSERT INTO", "UPDATE", "DELETE FROM", "WITH", "CREATE TABLE", "CREATE VIEW", "CREATE INDEX", "ALTER TABLE", "DROP TABLE",
                                        "DROP VIEW", "EXPLAIN", "VALUES", "BEGIN", "COMMIT", "ROLLBACK"};
constexpr std::string_view kWords[] = {"SELECT", "FROM", "WHERE", "GROUP BY", "ORDER BY", "HAVING", "LIMIT", "OFFSET", "JOIN", "LEFT JOIN", "RIGHT JOIN", "INNER JOIN", "FULL JOIN",
                                       "CROSS JOIN", "NATURAL JOIN", "ON", "USING", "AS", "AND", "OR", "NOT", "IN", "IS NULL", "IS NOT NULL", "NULL", "LIKE", "BETWEEN", "EXISTS", "CASE",
                                       "WHEN", "THEN", "ELSE", "END", "DISTINCT", "ALL", "UNION", "UNION ALL", "INTERSECT", "EXCEPT", "ASC", "DESC", "NULLS FIRST", "NULLS LAST", "INTO",
                                       "VALUES", "SET", "RETURNING", "ON CONFLICT", "DO NOTHING", "DO UPDATE SET", "WITH", "RECURSIVE", "OVER", "PARTITION BY", "ROWS BETWEEN",
                                       "PRIMARY KEY", "FOREIGN KEY", "REFERENCES", "UNIQUE", "CHECK", "DEFAULT", "NOT NULL", "IF EXISTS", "IF NOT EXISTS", "CASCADE", "CAST", "COLLATE",
                                       "ESCAPE", "TRUE", "FALSE", "INTEGER", "TEXT", "REAL", "NUMERIC", "BOOLEAN", "DATE", "TIMESTAMP"};

}  // namespace

// ---------------------------------------------------------------- its words

std::vector<SqlToken> sql_tokens(std::string_view s) {
    std::vector<SqlToken> out;
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        if (space(c)) {
            ++i;
            continue;
        }
        const size_t a = i;
        SqlToken::Kind kind = SqlToken::kPunct;
        const char before = a > 0 ? s[a - 1] : ' ';
        if (c == '-' && i + 1 < s.size() && s[i + 1] == '-') {
            kind = SqlToken::kComment;
            while (i < s.size() && s[i] != '\n') ++i;
        } else if (c == '/' && i + 1 < s.size() && s[i + 1] == '*') {
            kind = SqlToken::kComment;
            const size_t end = s.find("*/", i + 2);
            i = end == std::string_view::npos ? s.size() : end + 2;
        } else if (c == '\'') {
            kind = SqlToken::kString;
            i = quoted_end(s, i, '\'', false);
        } else if ((c == 'e' || c == 'E') && i + 1 < s.size() && s[i + 1] == '\'') {  // (PostgreSQL's: \' in it is a quote)
            kind = SqlToken::kString;
            i = quoted_end(s, i + 1, '\'', true);
        } else if (c == '"' || c == '`' || (c == '[' && !word_char(before) && before != ']' && before != ')')) {  // (else an array's place: a[1])
            kind = SqlToken::kQuoted;
            i = quoted_end(s, i, c == '[' ? ']' : c, false);
        } else if (c == '$') {  // $$ ... $$, $tag$ ... $tag$, or $1
            size_t e = i + 1;
            while (e < s.size() && word_char(s[e]) && s[e] != '$') ++e;
            if (e < s.size() && s[e] == '$' && (e == i + 1 || !digit(s[i + 1]))) {
                const size_t end = s.find(s.substr(i, e + 1 - i), e + 1);
                kind = SqlToken::kString;
                i = end == std::string_view::npos ? s.size() : end + (e + 1 - i);
            } else {
                i = std::max(e, i + 1);
            }
        } else if (word_start(c)) {
            kind = SqlToken::kWord;
            while (i < s.size() && word_char(s[i])) ++i;
        } else if (digit(c) || (c == '.' && i + 1 < s.size() && digit(s[i + 1]) && !word_char(before) && before != '"')) {
            kind = SqlToken::kNumber;
            while (i < s.size() && (word_char(s[i]) || s[i] == '.' || ((s[i] == '+' || s[i] == '-') && low(s[i - 1]) == 'e' && s[a] != '0'))) ++i;
        } else {
            ++i;
        }
        out.push_back({kind, a, i});
    }
    return out;
}

std::vector<SqlStatement> sql_statements(std::string_view text) {
    const Read r(text);
    std::vector<SqlStatement> out;
    size_t part = 0;
    for (size_t i = 0; i < r.size();) {
        if (r.is(i, ";")) {  // (an empty one)
            part = r.t[i].b;
            ++i;
            continue;
        }
        // (A trigger's body, SQLite's, and a function's BEGIN ATOMIC,
        // PostgreSQL's: statements of their own up to its END.)
        const bool create = r.is(i, "create");
        bool trigger = false;
        size_t depth = 0, e = i;
        for (; e < r.size(); ++e) {
            if (create && r.word(e)) {
                if (e <= i + 3 && r.is(e, "trigger")) trigger = true;
                if (r.is(e, "begin") && (depth == 0 && (trigger || r.is(e + 1, "atomic")))) ++depth;
                else if (depth > 0 && r.is(e, "case")) ++depth;
                else if (depth > 0 && r.is(e, "end")) --depth;
            }
            if (depth == 0 && r.is(e, ";")) break;
        }
        SqlStatement s;
        s.from = r.t[i].a;
        s.to = r.t[e - 1].b;
        s.part_from = part;
        s.part_to = e < r.size() ? r.t[e].b : text.size();
        part = s.part_to;
        out.push_back(s);
        i = e < r.size() ? e + 1 : e;
    }
    return out;
}

i64 sql_statement_index(std::string_view text, const std::vector<SqlStatement>& all, size_t at) {
    if (all.empty()) return -1;
    at = std::min(at, text.size());
    const size_t bol = at > 0 ? text.rfind('\n', at - 1) : std::string_view::npos;
    const size_t start = bol == std::string_view::npos ? 0 : bol + 1;
    const size_t eol = std::min(text.find('\n', at), text.size());
    if (text.substr(start, eol - start).find_first_not_of(" \t\r") == std::string_view::npos) {  // (a blank line: from the end of what is before it)
        const size_t last = at > 0 ? text.find_last_not_of(" \t\r\n", at - 1) : std::string_view::npos;
        at = last == std::string_view::npos ? 0 : last;
    }
    size_t k = 0;
    while (k + 1 < all.size() && at >= all[k].part_to) ++k;
    // (after a statement's ; on its line, with only a comment or blanks between: that statement)
    if (k > 0 && at <= all[k].from && text.substr(all[k].part_from, std::max(at, all[k].part_from) - all[k].part_from).find('\n') == std::string_view::npos) --k;
    return static_cast<i64>(k);
}

std::string sql_shown(std::string_view s) {
    std::string out;
    size_t at = 0;
    for (const SqlToken& t : sql_tokens(s)) {
        if (t.kind != SqlToken::kComment) continue;
        out += s.substr(at, t.a - at);
        out += ' ';
        at = t.b + (t.b < s.size() && s[t.b] == '\n' ? 1 : 0);
    }
    out += s.substr(at);
    return out;
}

// ---------------------------------------------------------------- what one is

std::string sql_first_word(std::string_view s) {
    const Read r(s);
    size_t i = 0;
    while (r.is(i, "(")) ++i;
    return str_lower(r.text(i));
}

bool sql_writes(std::string_view s) {
    const Read r(s);
    if (r.size() == 0) return false;
    const std::string first = str_lower(r.text(0));
    if (any_of(first, kWriting)) return true;
    // (What would lift the read only a statement is run under, and a WITH or
    // an EXPLAIN ANALYZE of something that writes.)
    const bool inside = first == "with" || first == "explain";
    bool analyze = first != "explain";
    for (size_t i = 0; i < r.size(); ++i) {
        const std::string w = str_lower(r.text(i));
        if (w.find("read_only") != std::string::npos) return true;
        if (w == "read" && r.is(i + 1, "write")) return true;
        if (w == "analyze" || w == "analyse") analyze = true;
        if (inside && analyze && r.word(i) && any_of(w, kChanging) && !r.is(i - 1, ".") && !r.is(i - 1, "for") && !r.is(i - 1, "key")) return true;
    }
    return false;
}

bool sql_every_row(std::string_view s) {
    const Read r(s);
    if (!r.is(0, "update") && !r.is(0, "delete")) return false;
    int depth = 0;
    for (size_t i = 0; i < r.size(); ++i) {
        if (r.is(i, "(")) ++depth;
        if (r.is(i, ")")) --depth;
        if (depth == 0 && r.is(i, "where")) return false;
    }
    return true;
}

bool sql_left_open(std::string_view text, const std::vector<SqlStatement>& all) {
    bool open = false;
    for (const SqlStatement& s : all) {
        const Read r(text.substr(s.from, s.to - s.from));
        if (r.is(0, "begin") || (r.is(0, "start") && r.is(1, "transaction"))) open = true;
        else if (r.is(0, "commit") || r.is(0, "end") || (r.is(0, "rollback") && !r.is(1, "to") && !r.is(2, "to"))) open = false;
    }
    return open;
}

std::vector<std::string> sql_tables_named(std::string_view s) {
    static constexpr std::string_view kBefore[] = {"from", "join", "into", "update", "table", "using", "describe", "desc", "summarize", "pivot", "unpivot", "pivot_wider", "pivot_longer"};
    static constexpr std::string_view kEnds[] = {"where", "group", "order", "having", "limit", "offset", "qualify", "window", "union", "except", "intersect", "select", "set", "on", "using",
                                                 "returning", "values", "sample", "tablesample", "for"};
    const Read r(s);
    std::vector<std::string> own, out;
    for (size_t i = 0; i < r.size(); ++i) {  // (WITH a AS (...), b (x, y) AS (...))
        if (!r.named(i) || !(r.is(i - 1, "with") || r.is(i - 1, "recursive") || r.is(i - 1, ","))) continue;
        size_t k = i + 1;
        if (r.is(k, "("))
            while (k < r.size() && !r.is(k++, ")")) {}
        if (!r.is(k, "as")) continue;
        while (r.is(++k, "not") || r.is(k, "materialized")) {}
        if (r.is(k, "(")) own.push_back(r.name(i));
    }
    auto take = [&](size_t i) {
        while (r.is(i, "only") || r.is(i, "if") || r.is(i, "not") || r.is(i, "exists") || r.is(i, "lateral")) ++i;
        if (!r.named(i) || r.is(i + 1, ".") || r.is(i, "select")) return;
        if (r.is(i + 1, "(") && !r.is(i - 1, "into")) return;  // (a function's rows)
        const std::string name = r.name(i);
        if (std::ranges::any_of(own, [&](const std::string& o) { return same(o, name); }) || std::ranges::find(out, name) != out.end()) return;
        out.push_back(name);
    };
    int depth = 0;
    std::vector<int> lists;  // (the depths of the FROMs that are open: a comma there starts another table)
    for (size_t i = 0; i < r.size(); ++i) {
        if (r.is(i, "(")) {
            // (FROM (a JOIN b): a table may follow the parenthesis too.)
            if (!lists.empty() && lists.back() == depth && (r.is(i - 1, "from") || r.is(i - 1, "join") || r.is(i - 1, ",")) && !r.is(i + 1, "select")) lists.push_back(depth + 1), take(i + 1);
            ++depth;
        } else if (r.is(i, ")")) {
            --depth;
            while (!lists.empty() && lists.back() > depth) lists.pop_back();
        } else if (r.is(i, ",") && !lists.empty() && lists.back() == depth) {
            take(i + 1);
        } else if (r.word(i) && any_of(r.text(i), kBefore) && !r.is(i - 1, ".") && !(r.is(i, "from") && r.is(i - 1, "distinct")) && !(r.is(i, "using") && r.is(i + 1, "("))) {
            if (r.is(i, "from") || r.is(i, "using")) {
                while (!lists.empty() && lists.back() >= depth) lists.pop_back();
                lists.push_back(depth);
            }
            take(i + 1);
        } else if (r.word(i) && any_of(r.text(i), kEnds) && !lists.empty() && lists.back() == depth && !r.is(i, "on") && !r.is(i, "using")) {
            lists.pop_back();
        }
    }
    return out;
}

bool sql_result_name(std::string_view text, std::string* name, std::string* why) {
    name->clear();
    auto line = [&] {
        const size_t n = text.find('\n');
        std::string_view l = text.substr(0, n);
        text.remove_prefix(n == std::string_view::npos ? text.size() : n + 1);
        while (!l.empty() && space(l.back())) l.remove_suffix(1);
        return l;
    };
    std::string_view l = line();
    if (l.starts_with("%%")) l = line();
    if (!l.starts_with(kAs)) return true;
    l.remove_prefix(kAs.size());
    while (!l.empty() && space(l.front())) l.remove_prefix(1);
    if (l.empty() || digit(l[0]) || !std::ranges::all_of(l, [](char c) { return word_char(c) && c != '$' && static_cast<u8>(c) < 0x80; }))
        return *why = "\"" + std::string(l) + "\" is no name to keep the rows as: letters, digits and _", false;
    *name = l;
    return true;
}

std::string sql_header(std::string_view text) {
    std::string_view head = text.substr(0, text.find('\n'));
    if (!head.starts_with(kHead)) return {};
    head.remove_prefix(kHead.size());
    while (!head.empty() && (head.back() == ' ' || head.back() == '\r')) head.remove_suffix(1);
    while (!head.empty() && head.front() == ' ') head.remove_prefix(1);
    return std::string(head);
}

size_t sql_cell_start(std::string_view code) {
    size_t at = 0;
    while (at < code.size() && space(code[at])) ++at;
    if (!code.substr(at).starts_with("%%")) return 0;
    const size_t n = code.find('\n', at);
    return n == std::string_view::npos ? code.size() : n + 1;
}

std::string sql_cell_database(std::string_view code) {
    code.remove_prefix(sql_cell_start(code));
    if (const size_t n = code.find('\n'); code.starts_with(kAs) && n != std::string_view::npos) code.remove_prefix(n + 1);
    return sql_header(code);
}

std::string sql_header_line(std::string_view address) { return std::string(kHead) + std::string(address); }

std::string sql_name(std::string_view name, const SqlDialect& d) {
    bool plain = !name.empty() && word_start(name[0]) && !any_of(name, kReserved);
    for (const char c : name) plain = plain && word_char(c) && c != '$' && !(d.folds_lower && c >= 'A' && c <= 'Z');
    if (plain) return std::string(name);
    std::string q = "\"";
    for (const char c : name) q += c == '"' ? std::string("\"\"") : std::string(1, c);
    return q + "\"";
}

// ---------------------------------------------------------------- completion

namespace {

// One SELECT (or UPDATE, INSERT...): what is directly in it, and the one it is in.
struct Scope {
    i64 parent = -1;
    size_t first = 0, last = 0;  // its tokens: [first, last)
};

struct Source {
    std::string alias, table, schema;
    std::vector<SqlColumn> columns;
    std::string name() const { return alias.empty() ? table : alias; }
};

struct Statement {
    Read r;
    const SqlSchema& schema;
    std::vector<Scope> scopes{{-1, 0, 0}};
    std::vector<size_t> scope;    // each token's
    std::vector<bool> direct;     // not in parentheses of the scope's
    std::vector<size_t> match;    // a (: its ) (or the end); a ): its (
    std::map<size_t, std::vector<Source>> known;  // (a scope's sources, once read)
    int deep = 0;

    Statement(std::string_view text, const SqlSchema& s) : r(text), schema(s) {
        scope.resize(r.size()), direct.resize(r.size()), match.assign(r.size(), r.size());
        struct Open {
            size_t at, scope;
            int inner;
        };
        std::vector<Open> open;
        size_t now = 0;
        int inner = 0;
        for (size_t i = 0; i < r.size(); ++i) {
            if (r.is(i, ")") && !open.empty()) {
                match[i] = open.back().at, match[open.back().at] = i;
                if (now != open.back().scope) scopes[now].last = i;
                now = open.back().scope, inner = open.back().inner;
                open.pop_back();
            }
            scope[i] = now, direct[i] = inner == 0;
            if (r.is(i, "(")) {
                open.push_back({i, now, inner});
                if (r.is(i + 1, "select") || r.is(i + 1, "with") || r.is(i + 1, "values")) {
                    scopes.push_back({static_cast<i64>(now), i + 1, r.size()});
                    now = scopes.size() - 1, inner = 0;
                } else {
                    ++inner;
                }
            }
        }
        scopes[0].last = r.size();
    }

    // The scope of a place in the text, and the ( it is in, if not a scope's own (size(): none).
    size_t scope_at(size_t place, size_t* paren) const {
        *paren = r.size();
        size_t found = 0, best = 0;
        for (size_t i = 0; i < r.size() && r.t[i].b <= place; ++i)
            if (r.is(i, "(") && (match[i] == r.size() || r.t[match[i]].a >= place) && i >= best) best = i, *paren = i;
        if (*paren == r.size()) return 0;
        for (size_t s = 1; s < scopes.size(); ++s)
            if (scopes[s].first == *paren + 1) return *paren = r.size(), s;
        found = scope[*paren];
        return found;
    }

    // What a subquery gives, by its scope: its select list's names.
    std::vector<SqlColumn> gives(size_t s) {
        std::vector<SqlColumn> out;
        if (++deep > 12) return --deep, out;
        const Scope sc = scopes[s];
        size_t i = sc.first;
        while (i < sc.last && !(scope[i] == s && direct[i] && r.is(i, "select"))) ++i;
        ++i;
        if (r.is(i, "distinct") || r.is(i, "all")) ++i;
        size_t start = i;
        for (; i <= sc.last; ++i) {
            const bool end = i == sc.last || (scope[i] == s && direct[i] && (r.is(i, "from") || r.is(i, "union") || r.is(i, "except") || r.is(i, "intersect") || r.is(i, "where")));
            if (!end && !(scope[i] == s && direct[i] && r.is(i, ","))) continue;
            if (i > start) {
                const size_t last = i - 1;
                if (r.is(last, "*") && (last == start || r.is(last - 1, "."))) {
                    const std::string of = last > start + 1 ? r.name(last - 2) : std::string();
                    for (const Source& x : sources(s))
                        if (of.empty() || same(x.name(), of)) out.insert(out.end(), x.columns.begin(), x.columns.end());
                } else if (r.named(last) && (last == start || r.is(last - 1, ".") || r.is(last - 1, "as") || r.is(last - 1, ")") || r.named(last - 1) || r.t[last - 1].kind == SqlToken::kNumber)) {
                    std::string type;
                    if (last == start || r.is(last - 1, "."))
                        for (const Source& x : sources(s))
                            for (const SqlColumn& c : x.columns)
                                if (type.empty() && same(c.name, r.name(last))) type = c.type;
                    out.push_back({r.name(last), type});
                }
            }
            if (end) break;
            start = i + 1;
        }
        --deep;
        return out;
    }

    // The names a WITH gives, seen from scope s.
    struct Cte {
        std::string name;
        std::vector<SqlColumn> columns;
    };
    std::vector<Cte> ctes(size_t s, bool columns) {
        std::vector<Cte> out;
        for (i64 at = static_cast<i64>(s); at >= 0; at = scopes[static_cast<size_t>(at)].parent) {
            const Scope& sc = scopes[static_cast<size_t>(at)];
            size_t i = sc.first;
            if (!r.is(i, "with")) continue;
            ++i;
            if (r.is(i, "recursive")) ++i;
            while (i < sc.last && r.named(i)) {
                Cte c;
                c.name = r.name(i++);
                if (r.is(i, "(")) {
                    for (size_t k = i + 1; k < match[i]; ++k)
                        if (r.named(k)) c.columns.push_back({r.name(k), {}});
                    i = std::min(match[i] + 1, r.size());
                }
                while (r.is(i, "as") || r.is(i, "not") || r.is(i, "materialized")) ++i;
                if (!r.is(i, "(")) break;
                if (columns && c.columns.empty())
                    for (size_t k = 1; k < scopes.size(); ++k)
                        if (scopes[k].first == i + 1) c.columns = gives(k);
                i = std::min(match[i] + 1, r.size());
                out.push_back(std::move(c));
                if (!r.is(i, ",")) break;
                ++i;
            }
        }
        return out;
    }

    const SqlTableInfo* find(std::string_view schema_name, std::string_view table) const {
        const SqlTableInfo* found = nullptr;
        for (const SqlTableInfo& t : schema.tables)
            if (same(t.name, table) && (schema_name.empty() || same(t.schema, schema_name)) && (!found || (t.bare && !found->bare))) found = &t;
        return found;
    }

    // The tables a scope names (FROM, JOIN, UPDATE, INTO), with their columns.
    const std::vector<Source>& sources(size_t s) {
        if (const auto it = known.find(s); it != known.end()) return it->second;
        known[s];  // (one that names itself: nothing more)
        std::vector<Source> out;
        const Scope sc = scopes[s];
        for (size_t i = sc.first; i < sc.last; ++i) {
            if (scope[i] != s || !r.word(i)) continue;
            const bool from = r.is(i, "from") && direct[i] && !(i > 0 && r.is(i - 1, "distinct")), join = r.is(i, "join");
            const bool one = direct[i] && ((r.is(i, "update") && !(i > 0 && (r.is(i - 1, "for") || r.is(i - 1, "do")))) || r.is(i, "into") || (r.is(i, "table") && i > sc.first));
            const bool merge = r.is(i, "using") && direct[i] && (r.is(sc.first, "merge") || r.is(sc.first, "delete"));
            if (!from && !join && !one && !merge) continue;
            for (size_t k = i + 1; k < sc.last;) {
                while (r.is(k, "lateral") || r.is(k, "only") || r.is(k, "if") || r.is(k, "not") || r.is(k, "exists")) ++k;
                Source x;
                bool got = false;
                if (r.is(k, "(")) {
                    size_t sub = 0;
                    for (size_t q = 1; q < scopes.size(); ++q)
                        if (scopes[q].first == k + 1) sub = q;
                    if (!sub) {  // ((a JOIN b) ...)
                        ++k;
                        continue;
                    }
                    x.columns = gives(sub);
                    k = std::min(match[k] + 1, r.size());
                    got = true;
                } else if (r.named(k) && !(r.word(k) && any_of(r.text(k), kNoAlias))) {
                    x.table = r.name(k++);
                    while (r.is(k, ".") && r.named(k + 1)) x.schema = x.table, x.table = r.name(k + 1), k += 2;
                    if (r.is(k, "(")) k = one ? k : std::min(match[k] + 1, r.size());
                    bool with = false;
                    if (x.schema.empty() && deep < 12)
                        for (Cte& c : ctes(s, true))
                            if (!with && same(c.name, x.table)) x.columns = std::move(c.columns), with = true;
                    if (const SqlTableInfo* t = with ? nullptr : find(x.schema, x.table)) x.columns = t->columns;
                    got = true;
                }
                if (!got) break;
                const bool as = r.is(k, "as");
                if (as) ++k;
                if (k < sc.last && r.named(k) && (as || !r.word(k) || !any_of(r.text(k), kNoAlias))) x.alias = r.name(k++);
                out.push_back(std::move(x));
                if (!from || !r.is(k, ",")) break;
                ++k;
            }
        }
        return known[s] = std::move(out);
    }
};

int score(std::string_view label, std::string_view typed) {
    if (typed.empty()) return 0;
    const std::string l = str_lower(label), t = str_lower(typed);
    if (l.starts_with(t)) return 0;
    if (l.find("_" + t) != std::string::npos) return 1;
    return t.size() >= 2 && l.find(t) != std::string::npos ? 2 : -1;
}

}  // namespace

std::vector<SqlOffer> sql_offers(std::string_view text, size_t at, const SqlSchema& schema, const SqlDialect& dialect, bool asked, size_t* from) {
    at = std::min(at, text.size());
    *from = at;
    for (const SqlToken& t : sql_tokens(text)) {
        if (t.a >= at) break;
        // (In a string, a comment or a number: nothing. At the end of a
        // comment to the end of its line, still in it.)
        const bool closed = t.b < at || (t.b == at && t.kind == SqlToken::kComment && text.substr(t.a, 2) == "/*") || (t.b == at && t.kind == SqlToken::kPunct);
        if (closed) continue;
        if (t.kind != SqlToken::kWord) return {};
        *from = t.a;
    }
    const std::string typed(text.substr(*from, at - *from));
    // The statement it is in, the word being typed cut out of it.
    size_t a = 0, b = text.size();
    for (const SqlStatement& s : sql_statements(text)) {
        const bool ended = s.part_to > s.to && text[s.part_to - 1] == ';' && s.part_to <= *from;
        if (ended) {
            a = s.part_to;
            continue;
        }
        if (s.part_from <= *from) a = s.part_from, b = s.part_to;
        break;
    }
    if (a > *from) return {};
    size_t e = at;
    while (e < b && word_char(text[e])) ++e;
    std::string cut(text.substr(a, b - a));
    cut.replace(*from - a, e - *from, std::string(e - *from, ' '));
    if (!cut.empty() && cut.back() == ';') cut.pop_back();
    const size_t place = *from - a;

    Statement st(cut, schema);
    const Read& r = st.r;
    size_t c = 0;  // (the tokens before the cursor)
    while (c < r.size() && r.t[c].b <= place) ++c;
    size_t paren = 0;
    const size_t scope = st.scope_at(place, &paren);

    std::vector<SqlOffer> all;
    auto column = [&](const SqlColumn& x, const std::string& of, const std::string& before) {
        const std::string name = sql_name(x.name, dialect);
        all.push_back({SqlOffer::kColumn, before.empty() ? x.name : before + "." + x.name, before.empty() ? name : sql_name(before, dialect) + "." + name,
                       x.type.empty() ? of : of.empty() ? x.type : x.type + " \xC2\xB7 " + of});
    };
    auto finish = [&] {
        std::vector<std::pair<int, size_t>> order;
        std::map<std::pair<int, std::string>, bool> seen;
        for (size_t i = 0; i < all.size(); ++i) {
            const bool word = all[i].kind == SqlOffer::kKeyword;
            std::string_view label = all[i].label;
            if (all[i].kind == SqlOffer::kColumn)
                if (const size_t dot = label.rfind('.'); dot != std::string_view::npos) label.remove_prefix(dot + 1);
            const int s = score(label, typed);
            if (s < 0 || (word && (s != 0 || (typed.size() < 2 && !asked)))) continue;
            if (!seen.emplace(std::pair{static_cast<int>(all[i].kind), all[i].insert}, true).second) continue;
            order.push_back({s, i});
        }
        std::ranges::stable_sort(order, {}, [](const auto& x) { return x.first; });
        std::vector<SqlOffer> out;
        for (const auto& [s, i] : order)
            if (out.size() < 300) out.push_back(std::move(all[i]));
        // (Typed whole already, and nothing else goes with it.)
        if (!asked && out.size() == 1 && same(out[0].insert, typed)) out.clear();
        return out;
    };
    auto words = [&](std::span<const std::string_view> list) {
        const bool small = !typed.empty() && typed[0] >= 'a' && typed[0] <= 'z';
        for (const std::string_view w : list) all.push_back({SqlOffer::kKeyword, small ? str_lower(w) : std::string(w), small ? str_lower(w) : std::string(w), {}});
    };
    auto tables = [&](std::string_view of_schema) {
        std::vector<std::string> schemas;
        for (const SqlTableInfo& t : schema.tables) {
            if (!of_schema.empty() && !same(t.schema, of_schema)) continue;
            const bool with = of_schema.empty() && !t.bare;
            const std::string name = sql_name(t.name, dialect);
            all.push_back({SqlOffer::kTable, with ? t.schema + "." + t.name : t.name, with ? sql_name(t.schema, dialect) + "." + name : name, t.kind});
            if (of_schema.empty() && !t.schema.empty() && std::ranges::find(schemas, t.schema) == schemas.end()) schemas.push_back(t.schema);
        }
        for (const std::string& s : schemas) all.push_back({SqlOffer::kSchema, s, sql_name(s, dialect), "schema"});
    };
    // The sources seen from the cursor's scope, the nearest first.
    std::vector<Source> seen;
    for (i64 s = static_cast<i64>(scope); s >= 0; s = st.scopes[static_cast<size_t>(s)].parent)
        for (const Source& x : st.sources(static_cast<size_t>(s))) seen.push_back(x);

    // a.| : what a is.
    if (c > 0 && r.is(c - 1, ".")) {
        if (c < 2 || !r.named(c - 2)) return {};
        const std::string of = r.name(c - 2), schema_of = c >= 4 && r.is(c - 3, ".") && r.named(c - 4) ? r.name(c - 4) : std::string();
        const auto it = std::ranges::find_if(seen, [&](const Source& x) { return same(x.name(), of); });
        if (it != seen.end() && schema_of.empty()) {
            for (const SqlColumn& x : it->columns) column(x, {}, {});
        } else if (const SqlTableInfo* t = st.find(schema_of, of)) {
            for (const SqlColumn& x : t->columns) column(x, {}, {});
        }
        if (schema_of.empty()) tables(of);
        asked = true;  // (the dot asks)
        return finish();
    }
    if (typed.empty() && !asked) return {};

    // INSERT INTO t (| , REFERENCES t (| , CREATE INDEX i ON t (| : t's columns.
    if (paren < r.size() && paren > 0) {
        size_t k = paren;
        std::string table, of_schema;
        if (r.named(k - 1)) {
            table = r.name(--k);
            if (k > 1 && r.is(k - 1, ".") && r.named(k - 2)) of_schema = r.name(k - 2), k -= 2;
            if (k > 0 && (r.is(k - 1, "into") || r.is(k - 1, "references") || r.is(k - 1, "on")))
                if (const SqlTableInfo* t = st.find(of_schema, table)) {
                    for (const SqlColumn& x : t->columns) column(x, {}, {});
                    return finish();
                }
        }
    }

    // The clause the cursor is in: the last word before it that starts one.
    static constexpr std::string_view kTableWords[] = {"from", "join", "update", "into", "table", "references", "truncate", "view"};
    static constexpr std::string_view kColumnWords[] = {"select", "where", "on", "having", "by", "set", "and", "or", "not", "when", "then", "else", "case", "returning", "distinct",
                                                        "in", "between", "like", "using", "limit", "values", "over"};
    size_t clause = r.size();
    for (size_t i = c; i-- > 0;) {
        if (r.is(i, ")") && st.match[i] < i) {
            i = st.match[i];
            continue;
        }
        if (paren < r.size() && i <= paren && !st.direct[i] && clause == r.size() && i == paren) continue;
        if (st.scope[i] != scope && !(scope != 0 && st.scopes[scope].first <= i)) break;
        if (r.word(i) && !(i > 0 && r.is(i - 1, ".")) && (any_of(r.text(i), kTableWords) || any_of(r.text(i), kColumnWords))) {
            clause = i;
            break;
        }
    }
    if (c > 0 && r.is(c - 1, "as") && !(paren < r.size() && paren > 0 && r.is(paren - 1, "cast"))) return {};  // (a name of one's own)
    if (clause == r.size()) {
        if (c == 0) words(kStarts), words(dialect.statements);
        else words(kWords), words(kStarts);
        return finish();
    }
    if (any_of(r.text(clause), kTableWords)) {
        const bool next = c == clause + 1 || r.is(c - 1, ",") || r.is(c - 1, "exists") || r.is(c - 1, "only") || r.is(c - 1, "lateral") || (r.is(c - 1, "(") && r.is(clause, "from"));
        if (next) {
            for (const auto& x : st.ctes(scope, false)) all.push_back({SqlOffer::kTable, x.name, sql_name(x.name, dialect), "WITH"});
            tables({});
            return finish();
        }
        words(kWords);
        return finish();
    }
    // Columns: of the tables named, the ones two of them have with their
    // table's name; of every table while none is named.
    std::map<std::string, int> times;
    for (const Source& x : seen)
        for (const SqlColumn& y : x.columns) ++times[str_lower(y.name)];
    for (const Source& x : seen)
        for (const SqlColumn& y : x.columns) column(y, x.name(), times[str_lower(y.name)] > 1 ? x.name() : std::string());
    if (seen.empty()) {
        std::map<std::string, std::string> of;
        for (const SqlTableInfo& t : schema.tables)
            for (const SqlColumn& x : t.columns) {
                std::string& s = of[x.name];
                if (s.size() < 40) s += (s.empty() ? "" : ", ") + t.name;
            }
        for (const auto& [name, where] : of) column({name, {}}, where, {});
    }
    for (const Source& x : seen)
        if (!x.name().empty()) all.push_back({SqlOffer::kAlias, x.name(), sql_name(x.name(), dialect), x.alias.empty() || x.table.empty() ? std::string() : x.table});
    if (!typed.empty() || asked)
        for (const std::string_view f : dialect.functions) all.push_back({SqlOffer::kFunction, std::string(f), std::string(f), "function"});
    words(kWords);
    return finish();
}

std::vector<SqlTableInfo> sql_tables_made(std::string_view text, const std::vector<SqlStatement>& all) {
    static constexpr std::string_view kNotColumns[] = {"constraint", "primary", "unique", "check", "foreign", "exclude", "like", "key"};
    static constexpr std::string_view kAfterType[] = {"primary", "not", "null", "unique", "check", "default", "collate", "references", "generated", "as", "constraint", "autoincrement", "on"};
    std::vector<SqlTableInfo> out;
    SqlSchema so_far;
    for (const SqlStatement& s : all) {
        Statement st(text.substr(s.from, s.to - s.from), so_far);
        const Read& r = st.r;
        if (!r.is(0, "create")) continue;
        size_t i = 1;
        while (r.word(i) && i < 6 && !r.is(i, "table") && !r.is(i, "view")) ++i;
        if (!r.is(i, "table") && !r.is(i, "view")) continue;
        SqlTableInfo t;
        t.kind = r.is(i, "view") ? "view" : "table";
        ++i;
        if (r.is(i, "if")) i += 3;
        if (!r.named(i)) continue;
        t.name = r.name(i++);
        if (r.is(i, ".") && r.named(i + 1)) t.schema = t.name, t.name = r.name(i + 1), t.bare = false, i += 2;
        if (r.is(i, "(") && !r.is(i + 1, "select")) {
            const size_t end = st.match[i];
            int depth = 0;
            for (size_t k = i + 1; k < end;) {
                if (r.named(k) && !(r.word(k) && any_of(r.text(k), kNotColumns))) {
                    SqlColumn c{r.name(k), {}};
                    size_t q = k + 1;
                    for (int in = 0; q < end && (in > 0 || (!r.is(q, ",") && !any_of(r.text(q), kAfterType))); ++q) {
                        if (r.is(q, "(")) ++in;
                        if (r.is(q, ")")) --in;
                    }
                    if (q > k + 1) c.type = std::string(r.s.substr(r.t[k + 1].a, r.t[q - 1].b - r.t[k + 1].a));
                    t.columns.push_back(std::move(c));
                }
                for (depth = 0; k < end; ++k) {
                    if (r.is(k, "(")) ++depth;
                    if (r.is(k, ")")) --depth;
                    if (depth == 0 && r.is(k, ",")) break;
                }
                ++k;
            }
        } else {
            t.columns = st.gives(0);
        }
        so_far.tables.push_back(t);
        out.push_back(std::move(t));
    }
    return out;
}

// ---------------------------------------------------------------- errors

size_t sql_token_end(std::string_view s, size_t at) {
    const Read r(s);
    for (size_t i = 0; i < r.size(); ++i) {
        if (at < r.t[i].a || at >= r.t[i].b) continue;
        while (r.named(i) && r.is(i + 1, ".") && r.named(i + 2)) i += 2;
        return r.t[i].b;
    }
    return std::min(at + 1, s.size());
}

std::pair<size_t, size_t> sql_error_place(std::string_view s, std::string_view message) {
    // "no such column: p.nme", "near "FORM": syntax error", "no such table: main.x"
    std::string name;
    if (const size_t near = message.find("near \""); near != std::string_view::npos) {
        const size_t from = near + 6, to = message.find("\": ", from);
        name = std::string(message.substr(from, to == std::string_view::npos ? to : to - from));
    } else if (const size_t colon = message.rfind(": "); colon != std::string_view::npos) {
        name = std::string(message.substr(colon + 2));
    }
    const Read r(s);
    if (message == "incomplete input" && r.size() > 0) return {r.t.back().a, r.t.back().b};
    if (const size_t named = message.rfind(" named "); name.empty() && named != std::string_view::npos) name = std::string(message.substr(named + 7));  // ("table t has no column named c")
    if (name.empty()) return {0, 0};
    for (size_t i = 0; i < r.size(); ++i) {  // (p.nme whole)
        std::string whole = r.name(i);
        size_t k = i;
        while (r.named(k) && r.is(k + 1, ".") && r.named(k + 2)) k += 2, whole += "." + r.name(k);
        if (k > i && same(whole, name)) return {r.t[i].a, r.t[k].b};
    }
    for (int part = 0; part < 2; ++part) {
        for (size_t i = 0; i < r.size(); ++i)
            if (same(r.text(i), name) || (r.t[i].kind == SqlToken::kQuoted && same(r.name(i), name))) return {r.t[i].a, r.t[i].b};
        const size_t dot = name.rfind('.');
        if (dot == std::string::npos) break;
        name = name.substr(dot + 1);
    }
    return {0, 0};
}

}  // namespace blit
