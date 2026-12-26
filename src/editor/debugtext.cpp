#include "debugtext.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <utility>

#include "custominsn.hpp"
#include "missing.hpp"
#include "strutil.hpp"
#include "utf16units.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

std::string trimmed(std::string_view s) { return std::string(str_trim(s, " \t")); }

}  // namespace

std::string server_said(std::string_view errors) {
    std::string last;
    for (size_t at = 0; at < errors.size();) {
        const size_t nl = std::min(errors.find('\n', at), errors.size());
        std::string_view line = errors.substr(at, nl - at);
        at = nl + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
        if (line.starts_with("Error") || line.starts_with("error") || line.starts_with("ERROR") || line.find(" ERROR ") != std::string_view::npos) last = line;
    }
    return last.empty() ? std::string() : " (" + last + ")";
}

std::string display_name(std::string_view name) {
    std::string s(name);
    for (const std::string_view ns : {"std::__1::", "std::__cxx11::", "std::__ndk1::"})
        for (size_t at; (at = s.find(ns)) != std::string::npos;) s.replace(at, ns.size(), "std::");
    for (size_t at; (at = s.find("[abi:")) != std::string::npos;) {
        const size_t end = s.find(']', at);
        if (end == std::string::npos) break;
        s.erase(at, end - at + 1);
    }
    // (", std::allocator<T>>" after T: the default, left out.)
    for (size_t at = 0; (at = s.find(", std::allocator<", at)) != std::string::npos;) {
        size_t i = at + 17;
        int depth = 1;
        while (i < s.size() && depth) depth += s[i] == '<' ? 1 : s[i] == '>' ? -1 : 0, ++i;
        if (depth) break;
        s.erase(at, i - at);
    }
    return s;
}

std::string why_not(std::string_view m) {
    std::string_view line;
    // (debugpy's is Python's traceback: its last line says what it was, "NameError: name 'x' is not defined".)
    if (m.starts_with("Traceback (most recent call last):")) {
        while (!m.empty() && (m.back() == '\n' || m.back() == '\r' || m.back() == ' ')) m.remove_suffix(1);
        if (const size_t nl = m.rfind('\n'); nl != std::string_view::npos) m.remove_prefix(nl + 1);
    }
    for (size_t at = 0; at <= m.size();) {
        const size_t nl = std::min(m.find('\n', at), m.size());
        const std::string_view l = m.substr(at, nl - at);
        if (const size_t e = l.find("error: "); e != std::string_view::npos) {
            line = l.substr(e + 7);
            break;
        }
        if (line.empty()) line = l;
        at = nl + 1;
    }
    if (line.starts_with('<'))
        if (const size_t close = line.find('>'); close != std::string_view::npos)
            if (const size_t sp = line.find(": ", close); sp != std::string_view::npos) line = line.substr(sp + 2);
    while (!line.empty() && (line.back() == ' ' || line.back() == '\r')) line.remove_suffix(1);
    std::string out = line.empty() ? std::string("not available") : std::string(line);
    // (lldb's hint, on a later line, is what says why: "perhaps because it
    // was optimized out". Kept, in short where it is that.)
    if (const size_t h = m.find("Hint: "); h != std::string_view::npos) {
        std::string_view hint = m.substr(h + 6);
        hint = hint.substr(0, std::min(hint.find('\n'), hint.size()));
        if (hint.find("optimized out") != std::string_view::npos || hint.find("optimised out") != std::string_view::npos) out += " (optimized out: a Debug build has it)";
        else if (!hint.empty()) out += " (" + std::string(hint) + ")";
    } else if (m.find("DW_OP_entry_value") != std::string_view::npos || m.find("variable not available") != std::string_view::npos) {
        out = "optimized out";
    }
    return out;
}

u64 address_of(std::string_view s) {
    while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
    u64 base = 10;
    if (s.starts_with("0x") || s.starts_with("0X")) s.remove_prefix(2), base = 16;
    u64 v = 0;
    for (const char c : s) {
        const int d = c >= '0' && c <= '9' ? c - '0' : base == 16 && c >= 'a' && c <= 'f' ? c - 'a' + 10 : base == 16 && c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) break;
        v = v * base + static_cast<u64>(d);
    }
    return v;
}

std::string value_in(const std::string& v, u8 fmt) {
    if (fmt == 0 || v.empty()) return v;
    const size_t end = std::min(v.find(' '), v.size());
    std::string_view head(v.data(), end);
    const bool neg = head.starts_with('-');
    if (neg) head.remove_prefix(1);
    u64 x = 0;
    if (head.size() > 2 && (head.starts_with("0x") || head.starts_with("0X"))) {
        if (head.size() > 18) return v;
        for (const char c : head.substr(2)) {
            if (!std::isxdigit(static_cast<unsigned char>(c))) return v;
            x = x * 16 + static_cast<u64>(std::isdigit(static_cast<unsigned char>(c)) ? c - '0' : std::tolower(static_cast<unsigned char>(c)) - 'a' + 10);
        }
    } else {
        if (head.empty() || head.size() > 20) return v;
        for (const char c : head) {
            if (!std::isdigit(static_cast<unsigned char>(c))) return v;
            const u64 next = x * 10 + static_cast<u64>(c - '0');
            if (next / 10 != x) return v;  // (too large)
            x = next;
        }
    }
    u32 bits = 0;  // (a negative one's width)
    if (neg && x) {
        bits = x <= 0x80000000ull ? 32 : 64;
        x = static_cast<u64>(-static_cast<i64>(x));
        if (bits == 32) x &= 0xFFFFFFFFull;
    }
    std::string out;
    if (fmt == 1) {
        char buf[24];
        std::snprintf(buf, sizeof buf, "0x%llx", static_cast<unsigned long long>(x));
        out = buf;
    } else {
        u32 n = bits;
        if (!n) {
            n = 1;
            while (n < 64 && (x >> n)) ++n;
            n = (n + 3) / 4 * 4;
        }
        out = "0b";
        for (u32 i = n; i-- > 0;) {
            out += (x >> i) & 1 ? '1' : '0';
            if (i && i % 4 == 0) out += '_';
        }
    }
    return out + v.substr(end);
}

// A type without the const (volatile, restrict) at its end: "Item * const" is "Item *".
static std::string_view unqualified(std::string_view t) {
    for (bool more = true; more;) {
        more = false;
        while (t.ends_with(' ')) t.remove_suffix(1);
        for (const std::string_view w : {"__restrict", "restrict", "volatile", "const"})
            if (t.ends_with(w) && t.size() > w.size())
                if (const char before = t[t.size() - w.size() - 1]; before == ' ' || before == '*' || before == '&') t.remove_suffix(w.size()), more = true;
    }
    return t;
}

bool pointer_type(std::string_view t) { return unqualified(t).ends_with('*'); }

u64 pointer_value(std::string_view v) {
    while (!v.empty() && v.front() == ' ') v.remove_prefix(1);
    if (v.starts_with("(")) {  // (a cast before it: to its own ')', a function pointer's type having some inside)
        size_t close = 0;
        for (int deep = 0; close < v.size(); ++close)
            if (v[close] == '(') ++deep;
            else if (v[close] == ')' && --deep == 0) break;
        if (close + 1 >= v.size() || v[close + 1] != ' ' || !(pointer_type(v.substr(1, close - 1)) || v.substr(0, close).find("(*") != std::string_view::npos)) return 0;
        v.remove_prefix(close + 2);
    }
    if (!v.starts_with("0x") || v.size() < 3) return 0;
    return address_of(v);
}

std::string plain_type(std::string t) {
    for (const std::string_view w : {"const ", "volatile ", "struct ", "class ", "union ", "enum "})
        for (size_t at; (at = t.find(w)) != std::string::npos && (at == 0 || t[at - 1] == ' ' || t[at - 1] == '<' || t[at - 1] == ',');) t.erase(at, w.size());
    // (Then from its end, a const after a * as well as one before it: "ring *const *".)
    std::string_view v = unqualified(t);
    while (v.ends_with('*') || v.ends_with('&')) v = unqualified(v.substr(0, v.size() - 1));
    return std::string(str_trim(v, " \t"));
}

u64 memory_named(std::string_view result, std::string_view reference) {
    u64 a = pointer_value(result);
    if (!a) a = address_of(reference);
    if (!a) a = address_of(result);
    if (const size_t x = result.find("0x"); !a && x != std::string_view::npos) a = address_of(result.substr(x));
    return a;
}

bool gdb_breakpoint_said(std::string_view s) {
    if (!s.starts_with("Breakpoint ")) return false;
    s.remove_prefix(11);
    size_t n = 0;
    while (n < s.size() && std::isdigit(static_cast<unsigned char>(s[n]))) ++n;
    return n > 0 && (s.substr(n).starts_with(" at 0x") || s.substr(n).starts_with(" ("));
}

std::vector<DebugSignal> read_signals(std::string_view text, bool gdb) {
    std::vector<DebugSignal> out;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        if (!line.starts_with("SIG") && !line.starts_with("EXC_")) continue;
        std::vector<std::string_view> words;
        size_t k = 0;
        while (k < line.size() && words.size() < 4) {
            while (k < line.size() && (line[k] == ' ' || line[k] == '\t')) ++k;
            const size_t from = k;
            while (k < line.size() && line[k] != ' ' && line[k] != '\t') ++k;
            if (k > from) words.push_back(line.substr(from, k - from));
        }
        if (words.size() < 4) continue;
        auto yes = [](std::string_view w) { return w == "Yes" || w == "true"; };
        DebugSignal s;
        s.name = std::string(words[0]);
        while (k < line.size() && (line[k] == ' ' || line[k] == '\t')) ++k;
        s.what = std::string(line.substr(k));
        if (gdb) s.stop = yes(words[1]), s.print = yes(words[2]), s.pass = yes(words[3]);
        else s.pass = yes(words[1]), s.stop = yes(words[2]), s.print = yes(words[3]);
        out.push_back(std::move(s));
    }
    return out;
}

bool cond_failure(std::string_view text, std::string* cond, std::string* why, i64* id) {
    size_t at = text.rfind("error evaluating condition");
    bool lldb = at != std::string_view::npos;
    if (!lldb) at = text.rfind("Error in testing condition");
    if (at == std::string_view::npos) at = text.rfind("Error in testing breakpoint condition");
    if (at == std::string_view::npos) return false;
    const size_t eol = std::min(text.find('\n', at), text.size());
    const std::string_view head = text.substr(at, eol - at);
    cond->clear(), why->clear();
    *id = 0;
    if (const size_t k = head.find("breakpoint "); k != std::string_view::npos) *id = std::atoll(std::string(head.substr(k + 11)).c_str());
    else if (const size_t c = head.find("condition "); c != std::string_view::npos) *id = std::atoll(std::string(head.substr(c + 10)).c_str());
    if (const size_t q = head.find('"'); q != std::string_view::npos && head.rfind('"') > q) *cond = std::string(head.substr(q + 1, head.rfind('"') - q - 1));
    for (size_t p = eol + 1; p < text.size();) {
        const size_t e = std::min(text.find('\n', p), text.size());
        std::string_view line = text.substr(p, e - p);
        p = e + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
        if (line.empty() || line.starts_with("Couldn't parse")) continue;
        if (lldb && !line.starts_with("error:")) continue;
        if (line.starts_with("error: ")) line.remove_prefix(7);
        if (line.starts_with("<user expression")) {  // ("<user expression 0>:1:1: ")
            const size_t c = line.find(": ");
            if (c != std::string_view::npos) line.remove_prefix(c + 2);
        }
        *why = std::string(line);
        break;
    }
    if (why->empty()) *why = "the debugger could not evaluate it";
    return true;
}

std::string adapter_name(const std::string& line) {
    size_t at = 0;
    while (at < line.size()) {
        at = line.find_first_not_of(' ', at);
        if (at == std::string::npos) break;
        const size_t end = std::min(line.find(' ', at), line.size());
        std::string w = line.substr(at, end - at);
        at = end;
        std::erase(w, '"'), std::erase(w, '\'');
        if (w.empty() || w == "exec" || w == "env" || w.find('=') != std::string::npos) continue;
        return std::string(path_base(w));
    }
    return "its own";
}

std::map<i64, i64> gdb_thread_ids(std::string_view text) {
    std::map<i64, i64> out;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        size_t k = 0;
        while (k < line.size() && (line[k] == ' ' || line[k] == '*')) ++k;
        const i64 num = std::atoll(std::string(line.substr(k, 12)).c_str());
        const size_t lwp = line.find("(LWP ");
        if (num > 0 && lwp != std::string_view::npos) out[num] = std::atoll(std::string(line.substr(lwp + 5, 12)).c_str());
    }
    return out;
}

bool register_value(std::string_view s, u64* v) {
    while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
    const bool minus = s.starts_with('-');
    if (minus) s.remove_prefix(1);
    if (s.empty() || !std::isdigit(static_cast<unsigned char>(s.front()))) return false;
    const u64 n = address_of(s);
    *v = minus ? ~n + 1 : n;
    return true;
}

std::string expr_at(std::string_view line, size_t at) {
    auto word = [&](size_t i) {
        const auto b = static_cast<unsigned char>(line[i]);
        return std::isalnum(b) || b == '_' || b >= 0x80;
    };
    size_t end = std::min(at, line.size());
    while (end < line.size() && word(end)) ++end;
    size_t start = std::min(at, line.size());
    while (start > 0 && word(start - 1)) --start;
    if (start == end || std::isdigit(static_cast<unsigned char>(line[start]))) return {};
    for (;;) {  // (back over ".name" and "->name")
        size_t k = start;
        if (k >= 1 && line[k - 1] == '.') k -= 1;
        else if (k >= 2 && line[k - 2] == '-' && line[k - 1] == '>') k -= 2;
        else break;
        size_t n = k;
        while (n > 0 && word(n - 1)) --n;
        if (n == k) break;
        start = n;
    }
    return std::string(line.substr(start, end - start));
}

namespace {

// A line of C or C++ with what its strings and characters hold made
// spaces (their quotes left), its comments too: what is in them is no code.
std::string code_of(std::string_view line) {
    std::string out(line);
    auto blank = [&](size_t from, size_t to) {
        for (size_t k = from; k < std::min(to, out.size()); ++k) out[k] = ' ';
    };
    for (size_t i = 0; i < line.size();) {
        const char c = line[i];
        if (line.substr(i).starts_with("//")) {
            out.resize(i);
            break;
        }
        if (line.substr(i).starts_with("/*")) {
            const size_t end = line.find("*/", i + 2), to = end == std::string_view::npos ? line.size() : end + 2;
            blank(i, to);
            i = to;
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(c)) || c == '_' || std::isalpha(static_cast<unsigned char>(c))) {
            const size_t s = i;
            const bool number = std::isdigit(static_cast<unsigned char>(c)) != 0;
            while (i < line.size() && (std::isalnum(static_cast<unsigned char>(line[i])) || line[i] == '_' || (number && line[i] == '\'' && i + 1 < line.size() && std::isalnum(static_cast<unsigned char>(line[i + 1]))))) {
                if (line[i] == '\'') out[i] = '_';  // (1'000: no character begins there)
                ++i;
            }
            // (R"tag(...)tag": to its own end, whatever quotes are in it.)
            if (!number && line[i - 1] == 'R' && i - s <= 3 && i < line.size() && line[i] == '"') {
                const size_t open = line.find('(', i);
                if (open == std::string_view::npos) continue;
                const std::string close = ")" + std::string(line.substr(i + 1, open - i - 1)) + "\"";
                const size_t end = line.find(close, open);
                blank(i + 1, end == std::string_view::npos ? line.size() : end + close.size() - 1);
                i = end == std::string_view::npos ? line.size() : end + close.size();
            }
            continue;
        }
        if (c == '"' || c == '\'') {
            size_t end = i + 1;
            while (end < line.size() && line[end] != c) end += line[end] == '\\' ? 2 : 1;
            blank(i + 1, end);
            i = end + 1;
            continue;
        }
        ++i;
    }
    return out;
}

}  // namespace

std::vector<std::string> line_operands(std::string_view written) {
    const std::string code = code_of(written);
    const std::string_view line = code;
    // (The first = that assigns: not ==, !=, <=, >=; a compound one reads what it writes too.)
    size_t eq = std::string_view::npos;
    bool compound = false;
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] != '=') continue;
        const char before = i ? line[i - 1] : ' ', after = i + 1 < line.size() ? line[i + 1] : ' ';
        if (after == '=' || before == '=' || before == '!') {
            ++i;
            continue;
        }
        if ((before == '<' || before == '>') && !(i >= 2 && line[i - 2] == before)) continue;  // (<= and >=, not <<= and >>=)
        compound = std::string_view("+-*/%&|^<>").find(before) != std::string_view::npos;
        eq = i;
        break;
    }
    std::string_view rhs = eq == std::string_view::npos ? line : line.substr(eq + 1);
    std::string lhs;
    if (compound) {  // (its own name, the left side's last word and members)
        std::string_view l = line.substr(0, eq - 1);
        while (!l.empty() && (l.back() == ' ' || l.back() == '<' || l.back() == '>')) l.remove_suffix(1);
        size_t s = l.size();
        while (s > 0 && (std::isalnum(static_cast<unsigned char>(l[s - 1])) || l[s - 1] == '_' || l[s - 1] == '.' || l[s - 1] == '>' || l[s - 1] == '-' || l[s - 1] == ']' || l[s - 1] == '[')) --s;
        lhs = std::string(l.substr(s));
    }
    static const std::set<std::string_view> kWords = {
        "return", "sizeof", "alignof", "int", "unsigned", "signed", "char", "short", "long", "float", "double", "bool", "void", "const", "static",
        "volatile", "auto", "struct", "class", "enum", "union", "if", "else", "for", "while", "do", "switch", "case", "break", "continue", "true",
        "false", "nullptr", "NULL", "new", "delete", "this", "u8", "u16", "u32", "u64", "i8", "i16", "i32", "i64", "size_t", "uint8_t", "uint16_t",
        "uint32_t", "uint64_t", "int8_t", "int16_t", "int32_t", "int64_t", "static_cast", "reinterpret_cast", "const_cast", "std"};
    std::vector<std::string> out;
    if (!lhs.empty()) out.push_back(lhs);
    for (size_t i = 0; i < rhs.size();) {
        const unsigned char c = static_cast<unsigned char>(rhs[i]);
        if (std::isdigit(c)) {  // (a number, its suffix and all)
            while (i < rhs.size() && (std::isalnum(static_cast<unsigned char>(rhs[i])) || rhs[i] == '.' || rhs[i] == '_')) ++i;
            continue;
        }
        if (c == '"' || c == '\'') {  // (a string or a character)
            i = std::min(rhs.find(static_cast<char>(c), i + 1), rhs.size() - 1) + 1;
            continue;
        }
        if (!std::isalpha(c) && c != '_') {
            ++i;
            continue;
        }
        const size_t s = i;
        auto word = [&] {
            while (i < rhs.size() && (std::isalnum(static_cast<unsigned char>(rhs[i])) || rhs[i] == '_')) ++i;
        };
        word();
        const std::string first(rhs.substr(s, i - s));
        // (Its members and elements: . -> and [index].)
        while (i < rhs.size()) {
            if (rhs[i] == '.' && i + 1 < rhs.size() && (std::isalpha(static_cast<unsigned char>(rhs[i + 1])) || rhs[i + 1] == '_')) {
                ++i, word();
            } else if (rhs.substr(i).starts_with("->")) {
                i += 2, word();
            } else if (rhs[i] == '[') {
                int depth = 0;
                while (i < rhs.size()) {
                    depth += rhs[i] == '[' ? 1 : rhs[i] == ']' ? -1 : 0;
                    ++i;
                    if (depth == 0) break;
                }
            } else {
                break;
            }
        }
        size_t after = i;
        while (after < rhs.size() && rhs[after] == ' ') ++after;
        if (after < rhs.size() && (rhs[after] == '(' || (rhs[after] == ':' && after + 1 < rhs.size() && rhs[after + 1] == ':'))) {
            if (rhs[after] == ':') i = after + 2;  // (a namespace's or class's name: what follows is)
            continue;                              // (a call's name)
        }
        std::string name(rhs.substr(s, i - s));
        // (A keyword is none, but for this->size_: a member of this object's.
        // And what a literal starts with, L"...", is no name.)
        if (kWords.contains(first) && (first != "this" || !(name.starts_with("this->") || name.starts_with("this.")))) continue;
        if (i < rhs.size() && (rhs[i] == '"' || rhs[i] == '\'')) continue;
        std::erase(name, ' ');
        if (std::ranges::find(out, name) == out.end()) out.push_back(std::move(name));
    }
    return out;
}

RrProgram rr_program(std::string_view ps, const std::function<bool(const std::string&)>& is_file) {
    RrProgram r;
    bool first = true;
    for (size_t nl = ps.find('\n'); nl != std::string_view::npos && nl + 1 < ps.size(); nl = ps.find('\n', nl + 1)) {
        const std::string_view row = ps.substr(nl + 1, std::min(ps.find('\n', nl + 1), ps.size()) - nl - 1);
        size_t at = 0;
        for (int tab = 0; tab < 3 && at != std::string_view::npos; ++tab) at = row.find('\t', tab ? at + 1 : 0);
        if (at == std::string_view::npos) continue;
        // (The words are not quoted: the program is as many of them as name a file, else the first.)
        const std::string_view words = row.substr(at + 1);
        std::string cmd(words.substr(0, words.find(' ')));
        for (size_t end = words.size(); end != std::string_view::npos && end > cmd.size(); end = words.rfind(' ', end - 1))
            if (std::string all(words.substr(0, end)); is_file(all)) {
                cmd = std::move(all);
                break;
            }
        const std::string_view name = path_base(cmd);
        const bool runner = name == "ctest" || name == "sh" || name == "bash" || name == "dash" || name == "env";
        if (r.program.empty() || (runner && first)) r.program = cmd;
        if (!runner) {
            if (!first) r.pid = std::string(row.substr(0, row.find('\t')));
            r.program = cmd;
            break;
        }
        first = false;
    }
    return r;
}

bool listen_address(std::string_view typed, std::string* host, i64* port) {
    const std::string t = trimmed(typed);
    *host = "localhost", *port = 5678;
    if (t.empty()) return true;
    std::string_view name = t, number;
    if (t.starts_with('[')) {  // ([::1]:5678: an IPv6 address, its colons its own)
        const size_t shut = t.find(']');
        if (shut == std::string::npos || shut < 2) return false;
        name = std::string_view(t).substr(1, shut - 1), number = std::string_view(t).substr(shut + 1);
        if (number.empty()) return *host = name, true;
        if (!number.starts_with(':')) return false;
        number.remove_prefix(1);
    } else if (const size_t colon = t.rfind(':'); colon == std::string::npos) {
        name = {}, number = t;  // (a port alone)
    } else {
        name = std::string_view(t).substr(0, colon), number = std::string_view(t).substr(colon + 1);
        if (name.ends_with(':')) return *host = t, true;  // (::1, bare: an address, no port)
    }
    if (number.empty() || number.size() > 5 || !std::ranges::all_of(number, [](char c) { return c >= '0' && c <= '9'; })) return false;
    *port = std::atoll(std::string(number).c_str());
    if (!name.empty()) *host = name;
    return *port > 0 && *port <= 65535;
}

std::string pyspy_why(std::string_view out, std::string_view host) {
    std::string_view why = out;
    while (!why.empty() && (why.back() == '\n' || why.back() == ' ')) why.remove_suffix(1);
    if (const size_t nl = why.rfind('\n'); nl != std::string_view::npos) why.remove_prefix(nl + 1);
    if (why.find("not found") != std::string_view::npos && why.find("py-spy") != std::string_view::npos) return not_installed("py-spy", host);
    return why.empty() ? std::string("py-spy said nothing") : std::string(why);
}

bool stop_is_pause(std::string_view reason, std::string_view text) {
    if (reason == "pause") return true;
    if (reason == "breakpoint" || reason.ends_with(" breakpoint")) return false;
    if (reason != "signal" && reason != "exception") return true;
    return text.empty() || text.find("SIGSTOP") != std::string_view::npos || text.find("SIGINT") != std::string_view::npos || str_lower(text).find("interrupt") != std::string::npos;
}

void OutputLines::take(std::string_view text, std::vector<std::string>* lines) {
    auto end = [&] {
        lines->push_back(std::move(partial));
        partial.clear();
    };
    for (const char ch : text) {
        if (esc.take(ch) != EscapeScan::kText) continue;
        if (cr && ch != '\n' && ch != '\r') partial.clear();
        cr = ch == '\r';
        if (cr) continue;
        if (ch == '\n') {
            end();
            continue;
        }
        partial += ch;
        if (partial.size() >= kLongest) end();
    }
}

std::string completions_share(const std::vector<std::string>& all) {
    std::string common = all.empty() ? std::string() : all[0];
    for (const std::string& c : all)
        while (!c.starts_with(common)) common.pop_back();
    // (Not half a character: é and è share a byte.)
    if (!all.empty())
        while (!common.empty() && common.size() < all[0].size() && is_cont(static_cast<u8>(all[0][common.size()]))) common.pop_back();
    return common;
}

std::vector<std::string> completions_of(const std::string& typed, const json::Value& targets, bool commands) {
    // The word being typed, which a completion takes the place of (where the debugger says no other place).
    size_t word = typed.size();
    while (word > 0 && (std::isalnum(static_cast<unsigned char>(typed[word - 1])) || typed[word - 1] == '_')) --word;
    std::vector<std::string> all;
    for (const json::Value t : targets) {
        const std::string label(t["label"].str());
        if (!commands && label.find(" -- ") != std::string::npos && label.ends_with(".")) continue;  // (not an expression)
        std::string text(t["text"].exists() ? t["text"].str() : t["label"].str());
        if (const size_t d = text.find(" -- "); d != std::string::npos) text.resize(d);
        std::string whole;
        if (t["start"].exists()) {
            // (Its start is counted from 1, as blit asked; debugpy counts
            // from 0 all the same. blit asks at the end of what is typed,
            // so a range counted from 0 ends just there and one counted
            // from 1 never does: that settles it, even for a length of 0
            // (Tab straight after a dot). Else what a completion takes the
            // place of is the start of it ("desc" of "describe"): where
            // that is so only counted from 0, it is counted from 0. They
            // are DAP's columns, UTF-16's units.)
            const size_t all_units = utf16_units(typed);
            const size_t start = static_cast<size_t>(std::max<i64>(0, t["start"].integer())), length = static_cast<size_t>(std::max<i64>(0, t["length"].integer()));
            auto range = [&](size_t from) { return std::pair(utf16_bytes(typed, from), utf16_bytes(typed, std::min(from, all_units) + std::min(length, all_units))); };
            auto begins = [&](size_t from) {
                const auto [b, e] = range(from);
                return from <= all_units && text.starts_with(std::string_view(typed).substr(b, e - b));
            };
            size_t from = start ? start - 1 : 0;
            if (start > 0 && (start + length == all_units || (!begins(from) && begins(start)))) from = start;
            const auto [b, e] = range(from);
            whole = typed.substr(0, b) + text + typed.substr(e);
        } else {
            whole = text.starts_with(typed.substr(word)) ? typed.substr(0, word) + text : typed + text;
        }
        if (std::ranges::find(all, whole) == all.end()) all.push_back(std::move(whole));
    }
    return all;
}

std::vector<DisasmIns> disasm_read(const json::Value& all) {
    std::vector<DisasmIns> out;
    std::string file;
    for (const json::Value x : all) {
        DisasmIns i;
        i.addr = address_of(x["address"].str());
        i.symbol = std::string(x["symbol"].str());
        const std::string_view named = x["location"]["path"].str();
        if (!named.empty()) file = std::string(named);
        i.path = file;
        i.line = x["line"].integer(-1);
        i.text = trimmed(x["instruction"].str());
        // ("8b85c502", "0x8b85c502" or "8b 85 c5 02".)
        std::string_view hex = x["instructionBytes"].str();
        if (hex.starts_with("0x")) hex.remove_prefix(2);
        int high = -1;
        for (const char c : hex) {
            const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (d < 0) continue;
            if (high >= 0) i.bytes += static_cast<char>(high << 4 | d);
            high = high < 0 ? d : -1;
        }
        out.push_back(std::move(i));
    }
    return out;
}

bool disasm_custom(std::vector<DisasmIns>* ins, const InsnBook& book, u16 machine, bool little) {
    bool any = false;
    std::vector<DisasmIns>& all = *ins;
    for (size_t i = 0; i < all.size(); ++i) {
        // (One it went through in halves is put together.)
        std::string bytes = all[i].bytes;
        for (size_t k = i + 1; k < all.size() && bytes.size() < 8 && !all[k].bytes.empty() && all[k].addr == all[i].addr + bytes.size(); ++k) bytes += all[k].bytes;
        u64 word = 0;
        const CustomInsn* c = bytes.empty() ? nullptr : book.find(machine, little, bytes, &word);
        if (!c) continue;
        const u64 end = all[i].addr + c->is.bits / 8;
        size_t k = i + 1;
        while (k < all.size() && all[k].addr > all[i].addr && all[k].addr < end) ++k;
        all.erase(all.begin() + static_cast<std::ptrdiff_t>(i) + 1, all.begin() + static_cast<std::ptrdiff_t>(k));
        any = any || !all[i].custom;
        all[i].bytes = bytes.substr(0, c->is.bits / 8), all[i].text = c->text(word, all[i].addr), all[i].custom = true;
    }
    return any;
}
}  // namespace blit
