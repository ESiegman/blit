// TOML 1.0 read into a tree and written as JSON (toml.hpp).
#include "toml.hpp"

#include <algorithm>
#include <cctype>
#include <utility>
#include <vector>

#include "json.hpp"

namespace blit {

namespace {

struct Node {
    enum Kind : u8 { kTable, kArray, kString, kRaw } kind = kTable;
    bool made = false;    // (a table given by its own [header], or an inline one: not to be given again)
    bool closed = false;  // (an inline table or a plain array: not to be added to)
    std::string text;     // a string's text; a number's or a boolean's, as JSON has it
    std::string key;      // (one of a table's)
    std::vector<Node> members;
    std::vector<Node> items;

    Node* find(std::string_view name) {
        for (Node& m : members)
            if (m.key == name) return &m;
        return nullptr;
    }
};

void write(const Node& n, std::string* out) {
    switch (n.kind) {
        case Node::kString: json::quote(*out, n.text); break;
        case Node::kRaw: *out += n.text; break;
        case Node::kArray: {
            *out += '[';
            for (size_t i = 0; i < n.items.size(); ++i) {
                if (i) *out += ',';
                write(n.items[i], out);
            }
            *out += ']';
            break;
        }
        case Node::kTable: {
            *out += '{';
            bool first = true;
            for (const Node& m : n.members) {
                if (!std::exchange(first, false)) *out += ',';
                json::quote(*out, m.key);
                *out += ':';
                write(m, out);
            }
            *out += '}';
            break;
        }
    }
}

constexpr int kDeepest = 64;

struct Reader {
    std::string_view s;
    size_t i = 0;

    bool end() const { return i >= s.size(); }
    char at(size_t k = 0) const { return i + k < s.size() ? s[i + k] : '\0'; }
    void blanks() {
        while (at() == ' ' || at() == '\t') ++i;
    }
    void comment() {
        if (at() == '#')
            while (!end() && at() != '\n') ++i;
    }
    // Blanks, comments and line ends (between an array's values, and between statements).
    void space() {
        while (!end()) {
            blanks();
            comment();
            if (at() == '\r' && at(1) == '\n') ++i;
            if (at() != '\n') return;
            ++i;
        }
    }
    bool line_end() {
        blanks();
        comment();
        if (at() == '\r') ++i;
        if (end()) return true;
        if (at() != '\n') return false;
        ++i;
        return true;
    }

    static void utf8(u32 c, std::string* out) {
        if (c < 0x80) return out->push_back(static_cast<char>(c));
        if (c < 0x800) out->push_back(static_cast<char>(0xc0 | c >> 6));
        else if (c < 0x10000) out->push_back(static_cast<char>(0xe0 | c >> 12)), out->push_back(static_cast<char>(0x80 | (c >> 6 & 0x3f)));
        else out->push_back(static_cast<char>(0xf0 | c >> 18)), out->push_back(static_cast<char>(0x80 | (c >> 12 & 0x3f))), out->push_back(static_cast<char>(0x80 | (c >> 6 & 0x3f)));
        out->push_back(static_cast<char>(0x80 | (c & 0x3f)));
    }

    bool escape(std::string* out, bool lines) {
        ++i;  // the backslash
        const char c = at();
        ++i;
        switch (c) {
            case 'b': *out += '\b'; return true;
            case 't': *out += '\t'; return true;
            case 'n': *out += '\n'; return true;
            case 'f': *out += '\f'; return true;
            case 'r': *out += '\r'; return true;
            case 'e': *out += '\x1b'; return true;
            case '"': case '\\': *out += c; return true;
            case 'u': case 'U': {
                u32 v = 0;
                for (int k = c == 'u' ? 4 : 8; k > 0; --k, ++i) {
                    const char h = at();
                    if (!std::isxdigit(static_cast<unsigned char>(h))) return false;
                    v = v * 16 + static_cast<u32>(h <= '9' ? h - '0' : (h | 0x20) - 'a' + 10);
                }
                if (v > 0x10ffff || (v >= 0xd800 && v < 0xe000)) return false;
                utf8(v, out);
                return true;
            }
            default: break;
        }
        if (!lines) return false;
        // (A backslash at a line's end: what is blank after it goes, line ends too.)
        --i;
        size_t k = i;
        while (k < s.size() && (s[k] == ' ' || s[k] == '\t' || s[k] == '\r')) ++k;
        if (k >= s.size() || s[k] != '\n') return false;
        while (k < s.size() && std::isspace(static_cast<unsigned char>(s[k]))) ++k;
        i = k;
        return true;
    }

    bool string(std::string* out, bool one_line = false) {
        const char q = at();
        const bool lines = !one_line && at(1) == q && at(2) == q;
        i += lines ? 3 : 1;
        if (lines && at() == '\r' && at(1) == '\n') i += 2;
        else if (lines && at() == '\n') ++i;
        while (!end()) {
            const char c = at();
            if (c == q) {
                if (!lines) return ++i, true;
                size_t n = 0;
                while (at(n) == q) ++n;
                if (n >= 3) {  // (up to two of its own may stand before the three that end it)
                    out->append(std::min<size_t>(n, 5) - 3, q);
                    i += std::min<size_t>(n, 5);
                    return true;
                }
                out->append(n, q);
                i += n;
                continue;
            }
            if (c == '\\' && q == '"') {
                if (!escape(out, lines)) return false;
                continue;
            }
            if (c == '\n' && !lines) return false;
            *out += c;
            ++i;
        }
        return false;
    }

    bool key(std::vector<std::string>* path) {
        for (;;) {
            blanks();
            std::string part;
            if (at() == '"' || at() == '\'') {
                if (!string(&part, true)) return false;
            } else {
                while (std::isalnum(static_cast<unsigned char>(at())) || at() == '_' || at() == '-') part += s[i++];
                if (part.empty()) return false;
            }
            path->push_back(std::move(part));
            blanks();
            if (at() != '.') return true;
            ++i;
        }
    }

    // `path`'s table under `from` (the last of an array of tables), made where it is not there.
    static Node* table(Node* from, const std::vector<std::string>& path, size_t n) {
        for (size_t k = 0; k < n; ++k) {
            Node* next = from->find(path[k]);
            if (!next) {
                next = &from->members.emplace_back();
                next->key = path[k];
            }
            if (next->kind == Node::kArray && !next->closed && !next->items.empty()) next = &next->items.back();
            if (next->kind != Node::kTable || next->closed) return nullptr;
            from = next;
        }
        return from;
    }

    bool pair(Node* into, int depth) {
        std::vector<std::string> path;
        if (!key(&path) || at() != '=') return false;
        ++i;
        blanks();
        Node* t = table(into, path, path.size() - 1);
        if (!t || t->find(path.back())) return false;
        Node v;
        if (!value(&v, depth)) return false;
        v.key = std::move(path.back());
        t->members.push_back(std::move(v));
        return true;
    }

    bool value(Node* out, int depth) {
        if (depth > kDeepest) return false;
        const char c = at();
        if (c == '"' || c == '\'') {
            out->kind = Node::kString;
            return string(&out->text);
        }
        if (c == '[') {
            out->kind = Node::kArray;
            out->closed = true;
            for (++i;;) {
                space();
                if (at() == ']') return ++i, true;
                Node v;
                if (!value(&v, depth + 1)) return false;
                out->items.push_back(std::move(v));
                space();
                if (at() == ',') ++i;
                else if (at() != ']') return false;
            }
        }
        if (c == '{') {
            for (++i;;) {
                space();  // (1.0 has an inline table on one line, 1.1 over several)
                if (at() == '}') break;
                if (!pair(out, depth + 1)) return false;
                space();
                if (at() == ',') ++i;
                else if (at() != '}') return false;
            }
            ++i;
            out->made = out->closed = true;
            return true;
        }
        std::string t;
        while (!end() && (std::isalnum(static_cast<unsigned char>(at())) || at() == '+' || at() == '-' || at() == '.' || at() == ':' || at() == '_')) t += s[i++];
        if (t.size() == 10 && t[4] == '-' && at() == ' ' && std::isdigit(static_cast<unsigned char>(at(1)))) {  // (a date, a blank, a time)
            t += s[i++];
            while (!end() && (std::isalnum(static_cast<unsigned char>(at())) || at() == '+' || at() == '-' || at() == '.' || at() == ':')) t += s[i++];
        }
        if (t.empty()) return false;
        out->kind = Node::kRaw;
        if (t == "true" || t == "false") return out->text = t, true;
        std::string n = t;
        std::erase(n, '_');
        if (n.starts_with('+')) n.erase(0, 1);
        const std::string_view digits = std::string_view(n).substr(n.starts_with('-') ? 1 : 0);
        json::Doc d;
        if (!digits.empty() && std::isdigit(static_cast<unsigned char>(digits[0])) && (digits.size() == 1 || digits[0] != '0' || digits[1] == '.' || digits[1] == 'e' || digits[1] == 'E') &&
            digits.find_first_not_of("0123456789.eE+-") == std::string_view::npos && d.parse(n) && d.root().is_number())
            return out->text = n, true;
        if (!std::isdigit(static_cast<unsigned char>(digits.empty() ? 'x' : digits[0])) && digits != "inf" && digits != "nan") return false;  // (a bare word)
        out->kind = Node::kString;
        out->text = t;
        return true;
    }

    bool document(Node* root) {
        Node* into = root;
        for (space(); !end(); space()) {
            if (at() != '[') {
                if (!pair(into, 0) || !line_end()) return false;
                continue;
            }
            const bool list = at(1) == '[';
            i += list ? 2 : 1;
            std::vector<std::string> path;
            if (!key(&path) || at() != ']' || (list && at(1) != ']')) return false;
            i += list ? 2 : 1;
            if (!line_end()) return false;
            if (!list) {
                into = table(root, path, path.size());
                if (!into || std::exchange(into->made, true)) return false;
                continue;
            }
            Node* t = table(root, path, path.size() - 1);
            if (!t) return false;
            Node* a = t->find(path.back());
            if (!a) {
                a = &t->members.emplace_back();
                a->key = path.back();
                a->kind = Node::kArray;
            }
            if (a->kind != Node::kArray || a->closed) return false;
            a->items.emplace_back();
            into = &a->items.back();
            into->made = true;
        }
        return true;
    }
};

}  // namespace

bool toml_to_json(std::string_view text, std::string* json, size_t* line) {
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    Reader r{text};
    Node root;
    json->clear();
    if (!r.document(&root)) {
        if (line) *line = 1 + static_cast<size_t>(std::ranges::count(text.substr(0, std::min(r.i, text.size())), '\n'));
        return false;
    }
    write(root, json);
    return true;
}

}  // namespace blit
