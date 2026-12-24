#include "memmap.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <map>
#include <optional>
#include <set>

namespace blit {

namespace {

bool space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
bool ident(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == '$'; }

std::string_view trim(std::string_view s) {
    while (!s.empty() && space(s.front())) s.remove_prefix(1);
    while (!s.empty() && space(s.back())) s.remove_suffix(1);
    return s;
}

u64 add(u64 a, u64 b) { return a + b < a ? ~0ull : a + b; }

// ---------------------------------------------------------------- ld's expressions

// Read as ld reads them (C's operators, K and M after a number), and worked
// out where every name in them is known. `s` past what was read.
struct Expr {
    using Value = std::optional<u64>;
    const MemMap* map = nullptr;
    std::string_view s;
    int deep = 0;
    bool bad = false;

    void skip() {
        while (!s.empty() && space(s.front())) s.remove_prefix(1);
    }
    bool take(std::string_view op) {
        if (!s.starts_with(op)) return false;
        s.remove_prefix(op.size());
        return true;
    }

    Value named(std::string_view name) const {
        if (!map || deep > 12) return {};
        const MemItem* found = nullptr;
        for (const MemItem& it : map->items)
            if (it.kind == MemItem::kConst && it.name == name) found = &it;
        return found ? of(found->size.text) : Value{};
    }
    Value of(std::string_view text) const {
        Expr e{map, text, deep + 1};
        const Value v = e.whole();
        e.skip();
        return e.bad || !e.s.empty() ? Value{} : v;
    }
    Value whole() {
        const Value v = binary(0);
        const std::string_view was = s;
        skip();
        if (bad || !take("?")) return s = was, v;
        const Value a = whole();
        skip();
        if (!take(":")) return bad = true, Value{};
        const Value b = whole();
        return !v ? Value{} : *v ? a : b;
    }

    static int level(std::string_view op) {
        static constexpr std::string_view kLevels[] = {"||", "&&", "|", "&", "== !=", "<= >= < >", "<< >>", "+ -", "* / %"};
        for (int k = 0; k < static_cast<int>(std::size(kLevels)); ++k)
            for (size_t at = 0; at < kLevels[k].size();) {
                const size_t end = std::min(kLevels[k].find(' ', at), kLevels[k].size());
                if (kLevels[k].substr(at, end - at) == op) return k;
                at = end + 1;
            }
        return -1;
    }
    std::string_view op() const {
        const std::string_view two = s.substr(0, 2);
        if (two.size() == 2 && level(two) >= 0) return two;
        if (s.empty() || level(s.substr(0, 1)) < 0) return {};
        return s.substr(0, 1);
    }

    Value binary(int least) {
        Value a = unary();
        while (!bad) {
            const std::string_view was = s;
            skip();
            const std::string_view o = op();
            const int at = o.empty() ? -1 : level(o);
            if (at < least || (o.size() == 1 && s.size() > 1 && s[1] == '=')) {  // (+= is no operator of an expression's)
                s = was;
                return a;
            }
            s.remove_prefix(o.size());
            const Value b = binary(at + 1);
            if (!a || !b) a = {};
            else if (o == "+") *a += *b;
            else if (o == "-") *a -= *b;
            else if (o == "*") *a *= *b;
            else if (o == "/" || o == "%") a = *b == 0 ? Value{} : o == "/" ? *a / *b : *a % *b;
            else if (o == "<<") *a = *b > 63 ? 0 : *a << *b;
            else if (o == ">>") *a = *b > 63 ? 0 : *a >> *b;
            else if (o == "&") *a &= *b;
            else if (o == "|") *a |= *b;
            else if (o == "&&") a = *a && *b;
            else if (o == "||") a = *a || *b;
            else if (o == "==") a = *a == *b;
            else if (o == "!=") a = *a != *b;
            else if (o == "<") a = *a < *b;
            else if (o == ">") a = *a > *b;
            else if (o == "<=") a = *a <= *b;
            else a = *a >= *b;
        }
        return a;
    }

    Value unary() {
        skip();
        if (++deep > 60) return bad = true, Value{};
        struct Up {
            int& n;
            ~Up() { --n; }
        } up{deep};
        if (s.empty()) return bad = true, Value{};
        const char c = s.front();
        if (c == '-' || c == '~' || c == '!' || c == '+') {
            s.remove_prefix(1);
            const Value v = unary();
            if (!v) return v;
            return c == '-' ? 0 - *v : c == '~' ? ~*v : c == '!' ? static_cast<u64>(*v == 0) : *v;
        }
        if (c == '(') {
            s.remove_prefix(1);
            const Value v = whole();
            skip();
            if (!take(")")) bad = true;
            return v;
        }
        if (std::isdigit(static_cast<unsigned char>(c))) return number();
        if (!ident(c)) return bad = true, Value{};
        size_t n = 0;
        while (n < s.size() && ident(s[n])) ++n;
        const std::string_view name = s.substr(0, n);
        s.remove_prefix(n);
        const std::string_view was = s;
        skip();
        if (!s.starts_with('(')) return s = was, named(name);
        return call(name);
    }

    Value number() {
        size_t n = 0;
        unsigned base = 10;
        if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) base = 16, n = 2;
        else if (s.size() > 1 && s[0] == '0' && std::isdigit(static_cast<unsigned char>(s[1]))) base = 8, n = 1;
        const size_t digits = n;
        u64 v = 0;
        for (; n < s.size() && std::isxdigit(static_cast<unsigned char>(s[n])); ++n) {
            const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(s[n])));
            const unsigned d = static_cast<unsigned>(c <= '9' ? c - '0' : c - 'a' + 10);
            if (d >= base) break;
            v = v * base + d;
        }
        if (n == digits) return bad = true, Value{};
        if (n < s.size() && (s[n] == 'K' || s[n] == 'k')) v <<= 10, ++n;
        else if (n < s.size() && (s[n] == 'M' || s[n] == 'm')) v <<= 20, ++n;
        if (n < s.size() && ident(s[n])) return bad = true, Value{};  // (12G, 0x10q)
        s.remove_prefix(n);
        return v;
    }

    // A function's: those whose answer the map itself has.
    Value call(std::string_view name) {
        size_t depth = 0, n = 0;
        for (; n < s.size(); ++n) {
            if (s[n] == '(') ++depth;
            else if (s[n] == ')' && --depth == 0) break;
        }
        if (n == s.size()) return bad = true, Value{};
        const std::string_view in = trim(s.substr(1, n - 1));
        s.remove_prefix(n + 1);
        if (!map || deep > 12) return {};
        if (name == "ORIGIN" || name == "LENGTH" || name == "org" || name == "len") {
            const int r = memmap_region(*map, in);
            if (r < 0) return {};
            const MemItem& it = map->items[static_cast<size_t>(r)];
            return of(name == "ORIGIN" || name == "org" ? it.at.text : it.size.text);
        }
        if (name == "ABSOLUTE") return of(in);
        const size_t comma = in.find(',');
        if (comma == std::string_view::npos) return {};
        const Value a = of(in.substr(0, comma)), b = of(in.substr(comma + 1));
        if (!a || !b) return {};
        if (name == "MAX") return std::max(*a, *b);
        if (name == "MIN") return std::min(*a, *b);
        if (name == "ALIGN" && *b) return (*a + *b - 1) / *b * *b;
        return {};
    }
};

// ---------------------------------------------------------------- ld's text

// Where the } of the { at `open` is (comments and quotes stepped over), or npos.
size_t closing(std::string_view t, size_t open) {
    int depth = 0;
    for (size_t i = open; i < t.size(); ++i) {
        if (t[i] == '/' && i + 1 < t.size() && t[i + 1] == '*') {
            const size_t e = t.find("*/", i + 2);
            if (e == std::string_view::npos) return e;
            i = e + 1;
        } else if (t[i] == '"') {
            const size_t e = t.find('"', i + 1);
            if (e == std::string_view::npos) return e;
            i = e;
        } else if (t[i] == '{') {
            ++depth;
        } else if (t[i] == '}' && --depth == 0) {
            return i;
        }
    }
    return std::string_view::npos;
}

std::vector<std::string_view> lines_of(std::string_view t) {
    std::vector<std::string_view> out;
    for (size_t at = 0; at < t.size();) {
        const size_t nl = std::min(t.find('\n', at), t.size());
        out.push_back(t.substr(at, nl - at));
        at = nl + 1;
    }
    return out;
}

// Lines with what they are all indented by, and blank ones at either end, taken off.
std::string dedent(std::string_view t) {
    std::vector<std::string_view> ls = lines_of(t);
    for (std::string_view& l : ls)
        while (!l.empty() && space(l.back())) l.remove_suffix(1);
    while (!ls.empty() && ls.back().empty()) ls.pop_back();
    while (!ls.empty() && ls.front().empty()) ls.erase(ls.begin());
    size_t by = std::string_view::npos;
    for (size_t k = 0; k < ls.size(); ++k)
        if (!ls[k].empty()) by = std::min(by, ls[k].find_first_not_of(" \t"));
    std::string out;
    for (const std::string_view l : ls) out += (out.empty() ? "" : "\n") + std::string(l.empty() ? l : l.substr(by));
    return out;
}

std::string indent(std::string_view t, std::string_view by) {
    std::string out;
    for (const std::string_view l : lines_of(t)) out += (l.empty() ? std::string() : std::string(by) + std::string(l)) + "\n";
    return out;
}

// ---------------------------------------------------------------- a line of the map

struct Line {
    std::string_view s;
    std::string word() {
        s = trim(s);
        size_t n = 0;
        while (n < s.size() && !space(s[n])) ++n;
        std::string w(s.substr(0, n));
        s.remove_prefix(n);
        return w;
    }
    std::string peek() const {
        Line l{s};
        return l.word();
    }
    bool quoted(std::string* out) {
        s = trim(s);
        if (!s.starts_with('"')) return false;
        const size_t e = s.find('"', 1);
        if (e == std::string_view::npos) return false;
        *out = std::string(s.substr(1, e - 1));
        s.remove_prefix(e + 1);
        return true;
    }
    bool value(MemMapValue* out) {
        s = trim(s);
        const size_t n = ld_expression(s);
        if (!n) return false;
        out->text = std::string(trim(s.substr(0, n)));
        s.remove_prefix(n);
        return true;
    }
};

bool is_attrs(std::string_view w) { return !w.empty() && w.find_first_not_of("!rwxailRWXAIL") == std::string_view::npos; }

// What follows an item's name: its settings by their words; why not, or "".
std::string settings(Line& l, MemItem* it) {
    const bool section = it->kind == MemItem::kSection;
    if (it->kind == MemItem::kRegion && is_attrs(l.peek())) it->attrs = l.word();
    while (!trim(l.s).empty()) {
        if (l.quoted(&it->note)) continue;
        const std::string w = l.word();
        auto value = [&](MemMapValue* v) { return l.value(v) ? std::string() : w + " needs a number (0x20000000, 64K, ORIGIN(RAM) + 4K)"; };
        auto name = [&](std::string* v) { return (*v = l.word()).empty() ? w + " needs a region's name" : std::string(); };
        auto quoted = [&](std::string* v) { return l.quoted(v) ? std::string() : w + " needs ld's words in quotes"; };
        std::string why;
        if (w == "at") why = value(&it->at);
        else if (w == "size") why = value(&it->size);
        else if (section && w == "align") why = value(&it->align);
        else if (section && w == "in") why = name(&it->region);
        else if (section && w == "from") why = name(&it->load);
        else if (section && w == "keep") it->keep = true;
        else if (section && w == "reserve") it->reserve = true;
        else if (section && w == "noload") it->type = "NOLOAD";
        else if (section && w == "type") why = quoted(&it->type);
        else if (section && w == "head") why = quoted(&it->head);
        else if (section && w == "tail") why = quoted(&it->tail);
        else why = "\"" + w + "\" is not known here: " + (section ? "in, from, at, size, align, keep, noload, reserve" : "at, size") + " or a \"note\"";
        if (!why.empty()) return why;
    }
    if (section) return it->region.empty() ? it->name + " needs a region: in RAM" : std::string();
    if (it->at.text.empty()) return it->name + " needs an address: at 0x20000000";
    return it->size.text.empty() ? it->name + " needs a size: size 64K" : std::string();
}

std::string value_words(const char* key, const MemMapValue& v) { return v.text.empty() ? std::string() : std::string(" ") + key + " " + v.text; }

// The sections that only take room, whatever is linked.
bool takes_room(const MemItem& it) { return !it.has_body && (it.reserve || it.name == ".stack" || it.name == ".heap"); }

std::string clean(std::string_view name, bool upper) {
    std::string out;
    for (const char c : name) out += std::isalnum(static_cast<unsigned char>(c)) || c == '_' ? (upper ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c) : '_';
    const size_t from = out.find_first_not_of('_');
    return from == std::string::npos ? std::string() : out.substr(from);
}

constexpr std::string_view kGenerated = "Generated by blit from ";

// A section's lines that only move on: `. += N;`, `. = . + N;`; the room they
// take, if nothing else is in it.
bool room_only(const MemMap& m, const MemItem& it, u64* out) {
    if (it.body.find("*(") != std::string::npos || it.body.find("(.") != std::string::npos) return false;
    u64 sum = 0;
    bool any = false;
    for (size_t at = 0; at < it.body.size();) {
        const size_t end = std::min(it.body.find(';', at), it.body.size());
        const std::string_view st = trim(std::string_view(it.body).substr(at, end - at));
        at = end + 1;
        if (!st.starts_with('.') || (st.size() > 1 && ident(st[1]))) continue;
        std::string_view v = trim(st.substr(1));
        if (v.starts_with("+=")) v.remove_prefix(2);
        else if (v.starts_with('=') && trim(v.substr(1)).starts_with('.')) {
            v = trim(trim(v.substr(1)).substr(1));
            if (!v.starts_with('+')) continue;
            v.remove_prefix(1);
        } else continue;
        const Expr::Value n = Expr{&m, {}}.of(v);
        if (!n) return false;
        sum += *n, any = true;
    }
    *out = sum;
    return any;
}

}  // namespace

size_t ld_expression(std::string_view text) {
    Expr e{nullptr, text};
    (void)e.whole();
    return e.bad ? 0 : text.size() - e.s.size();
}

std::string mem_hex(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%08llX", static_cast<unsigned long long>(v));
    return b;
}

std::string mem_size(u64 v) {
    if (v && v % (1u << 20) == 0) return std::to_string(v >> 20) + "M";
    if (v && v % 1024 == 0) return std::to_string(v >> 10) + "K";
    if (v < 1024) return std::to_string(v);
    char b[24];
    std::snprintf(b, sizeof b, "0x%llX", static_cast<unsigned long long>(v));
    return b;
}

std::string mem_words(u64 v) {
    if (v < 1024) return std::to_string(v) + (v == 1 ? " byte" : " bytes");
    int k = 0;
    double n = static_cast<double>(v);
    for (; n >= 1024 && k < 4; ++k) n /= 1024;
    char b[32];
    std::snprintf(b, sizeof b, "%.1f", n);
    std::string s = b;
    if (s.ends_with(".0")) s.resize(s.size() - 2);
    return s + "KMGT"[k - 1];
}

const std::vector<MemTarget>& memmap_targets() {
    static const std::vector<MemTarget> rows = {
        {"riscv", "RISC-V soft core", "riscv",
         // (The global pointer, 2 KB into the small data: what the linker shortens accesses to.)
         {{".data",
           "*(.data .data.* .gnu.linkonce.d.*)\n. = ALIGN(8);\nPROVIDE(__global_pointer$ = . + 0x800);\n*(.sdata .sdata.* .gnu.linkonce.s.*)"}},
         "region ROM rx  at 0x00000000 size 32K \"block RAM, filled by the bitstream\"\n"
         "region RAM rwx at 0x80000000 size 32K \"block RAM\"\n"
         "device UART at 0x10000000 size 4K\n"
         "\n"
         "script ENTRY(_start)\n"
         "stack_size = 4K\n"
         "\n"
         "section .init in ROM keep\n"},
        {"arm", "Arm microcontroller", "arm",
         {{".ARM.exidx", "*(.ARM.exidx .ARM.exidx.* .gnu.linkonce.armexidx.*)"}},
         "region FLASH rx  at 0x08000000 size 512K\n"
         "region RAM   rwx at 0x20000000 size 128K\n"
         "device GPIOA at 0x40020000 size 1K\n"
         "\n"
         "script ENTRY(Reset_Handler)\n"
         "stack_size = 4K\n"
         "\n"
         "section .isr_vector in FLASH align 512 keep\n"
         "section .ARM.exidx in FLASH\n"},
        {"aarch64", "Arm, 64 bits (Cortex-A)", "aarch64", {},
         "region OCM rwx at 0xFFFC0000 size 256K \"on the chip\"\n"
         "region DDR rwx at 0x00000000 size 1024M\n"
         "device UART at 0xFF000000 size 4K\n"
         "\n"
         "script ENTRY(_start)\n"
         "stack_size = 16K\n"
         "\n"
         "section .init in OCM keep\n"},
        {"microblaze", "MicroBlaze", "microblaze", {},
         "region BRAM rwx at 0x00000000 size 64K \"block RAM, with the vectors at its start\"\n"
         "region DDR  rwx at 0x80000000 size 256M\n"
         "device UART at 0x40600000 size 64K\n"
         "\n"
         "script ENTRY(_start)\n"
         "stack_size = 4K\n"
         "\n"
         "section .vectors in BRAM at 0x00000000 keep\n"
         "section .init in BRAM keep\n"},
    };
    return rows;
}

const MemTarget* memmap_target(std::string_view name) {
    for (const MemTarget& t : memmap_targets())
        if (t.name == name) return &t;
    return nullptr;
}

std::string memmap_starter(const MemTarget& t, const std::string& title) {
    std::string out = "memmap \"" + title + "\"\ntarget " + std::string(t.name) + "\n\n" + std::string(t.starter);
    std::vector<std::string> in;  // (the program's region, then the data's)
    for (const MemItem& it : memmap_parse(t.starter).items)
        if (it.kind == MemItem::kRegion) in.push_back(it.name);
    for (const char* s : {".text", ".rodata", ".init_array"}) out += std::string("section ") + s + " in " + in[0] + "\n";
    return out + "section .data in " + in[1] + " from " + in[0] + "\nsection .bss in " + in[1] + "\nsection .stack in " + in[1] + " at ORIGIN(" + in[1] + ") + LENGTH(" + in[1] + ") - stack_size size stack_size\n";
}

int memmap_region(const MemMap& m, std::string_view name) {
    std::string at(name);
    for (int hop = 0; hop < 8; ++hop) {
        for (size_t k = 0; k < m.items.size(); ++k)
            if (m.items[k].kind == MemItem::kRegion && m.items[k].name == at) return static_cast<int>(k);
        std::string to;
        for (const MemItem& it : m.items) {  // (REGION_ALIAS("REGION_TEXT", FLASH))
            if (it.kind != MemItem::kScript) continue;
            for (size_t p = it.body.find("REGION_ALIAS"); p != std::string::npos; p = it.body.find("REGION_ALIAS", p + 1)) {
                const size_t open = it.body.find('(', p), comma = it.body.find(',', p), close = it.body.find(')', p);
                if (open == std::string::npos || comma == std::string::npos || close == std::string::npos || comma < open || close < comma) break;
                auto plain = [](std::string_view s) {
                    s = trim(s);
                    if (s.size() > 1 && s.front() == '"' && s.back() == '"') s = trim(s.substr(1, s.size() - 2));
                    return std::string(s);
                };
                if (plain(std::string_view(it.body).substr(open + 1, comma - open - 1)) == at) to = plain(std::string_view(it.body).substr(comma + 1, close - comma - 1));
            }
        }
        if (to.empty()) return -1;
        at = to;
    }
    return -1;
}

void memmap_evaluate(MemMap* m) {
    for (MemItem& it : m->items)
        for (MemMapValue* v : {&it.at, &it.size, &it.align}) {
            if (v->text.empty()) continue;
            const Expr::Value got = Expr{m, {}}.of(v->text);
            v->known = got.has_value();
            v->v = got.value_or(0);
        }
}

// ---------------------------------------------------------------- the map's text

MemMap memmap_parse(std::string_view text) {
    MemMap m;
    u32 no = 0;
    for (size_t at = 0; at < text.size();) {
        const size_t from = at;
        size_t nl = std::min(text.find('\n', at), text.size());
        std::string_view raw = text.substr(at, nl - at);
        at = nl + 1;
        const u32 first = ++no;
        const std::string_view all = trim(raw);
        if (all.empty()) continue;
        auto wrong = [&](std::string why) { m.problems.push_back({first, 1, std::move(why)}); };
        MemItem it;
        it.line = it.last = first;
        it.at_byte = static_cast<u32>(from), it.end_byte = static_cast<u32>(std::min(nl + 1, text.size()));
        if (all.front() == '#') {
            it.kind = MemItem::kComment, it.body = std::string(trim(all.substr(1)));
            m.items.push_back(std::move(it));
            continue;
        }
        Line l{all};
        const std::string word = l.word();
        // (What is before a comment, and before a { outside quotes: a block runs to its }.)
        const size_t base = from + static_cast<size_t>(l.s.data() - raw.data());
        std::string_view rest = l.s;
        size_t open = std::string_view::npos;
        if (word == "section" || word == "script") {
            const bool line_of_ld = word == "script" && !trim(rest).starts_with('{');
            bool in = false;
            for (size_t i = 0; i < rest.size() && !line_of_ld; ++i) {
                if (rest[i] == '"') in = !in;
                if (!in && rest[i] == '#') break;
                if (!in && rest[i] == '{') {
                    open = base + i;
                    break;
                }
            }
        }
        if (open != std::string_view::npos) {
            const size_t close = closing(text, open);
            if (close == std::string_view::npos) {
                wrong("the { has no }");
                break;
            }
            it.body = dedent(text.substr(open + 1, close - open - 1)), it.has_body = true;
            rest = text.substr(base, open - base);
            nl = std::min(text.find('\n', close), text.size());
            if (const std::string_view more = trim(text.substr(close + 1, nl - close - 1)); !more.empty() && more.front() != '#') wrong("after the }: \"" + std::string(more) + "\"");
            no += static_cast<u32>(std::count(text.begin() + static_cast<std::ptrdiff_t>(open), text.begin() + static_cast<std::ptrdiff_t>(close), '\n'));
            at = nl + 1;
            it.last = no, it.end_byte = static_cast<u32>(std::min(nl + 1, text.size()));
        } else if (word != "script") {
            bool in = false;
            for (size_t i = 0; i < rest.size(); ++i) {
                if (rest[i] == '"') in = !in;
                if (!in && rest[i] == '#') rest = rest.substr(0, i);
            }
        }
        l.s = trim(rest);
        if (word == "script") {
            it.kind = MemItem::kScript;
            if (!it.has_body) it.body = std::string(l.s);
            if (it.body.empty()) wrong("script needs a statement of ld's: script ENTRY(_start)");
            else m.items.push_back(std::move(it));
        } else if (word == "memmap") {
            if (!l.quoted(&m.title)) m.title = std::string(l.s);
        } else if (word == "target") {
            m.target = l.word();
            if (!memmap_target(m.target)) {
                std::string names;
                for (const MemTarget& t : memmap_targets()) names += (names.empty() ? "" : ", ") + std::string(t.name);
                wrong("no target \"" + m.target + "\": " + names);
            }
        } else if (word == "says") {
            m.says_own = true;
            if (l.s.empty()) continue;
            const std::string severity = l.word();
            std::string said;
            if ((severity != "1" && severity != "2") || !l.quoted(&said)) wrong("says 1 \"an error\", or says 2 \"a warning\"");
            else m.says.push_back({0, static_cast<u8>(severity[0] - '0'), std::move(said)});
        } else if (word == "linker" || word == "header" || word == "prefix") {
            std::string& to = word == "linker" ? m.linker : word == "header" ? m.header : m.prefix;
            if (!l.quoted(&to)) to = std::string(l.s);
            if (to.empty()) wrong(word + (word == "prefix" ? " needs a name" : " needs a file's name"));
        } else if (word == "region" || word == "device" || word == "section") {
            it.kind = word == "region" ? MemItem::kRegion : word == "device" ? MemItem::kDevice : MemItem::kSection;
            it.name = l.word();
            const std::string why = it.name.empty() ? word + " needs a name" : settings(l, &it);
            if (!why.empty()) wrong(why);
            else m.items.push_back(std::move(it));
        } else if (l.s.starts_with('=')) {
            it.kind = MemItem::kConst, it.name = word;
            l.s.remove_prefix(1);
            // (As ld ends one: with a ; or without.)
            std::string_view v = trim(l.s);
            if (v.ends_with(';')) v = trim(v.substr(0, v.size() - 1));
            if (ld_expression(v) != v.size()) wrong(word + " needs a number");
            else it.size.text = std::string(v), m.items.push_back(std::move(it));
        } else {
            wrong("\"" + word + "\" is not known: region, device, section, script, NAME = number, target, linker, header or prefix");
        }
    }
    memmap_evaluate(&m);
    return m;
}

std::string memmap_line(const MemItem& it) {
    auto note = [&] { return it.note.empty() ? std::string() : " \"" + it.note + "\""; };
    switch (it.kind) {
        case MemItem::kComment: return it.body.empty() ? "#\n" : "# " + it.body + "\n";
        case MemItem::kConst: return it.name + " = " + it.size.text + "\n";
        case MemItem::kScript:
            if (it.body.find('\n') == std::string::npos && !it.body.starts_with('{')) return "script " + it.body + "\n";
            return "script {\n" + indent(it.body, "    ") + "}\n";
        case MemItem::kRegion:
        case MemItem::kDevice:
            return (it.kind == MemItem::kRegion ? "region " : "device ") + it.name + (it.attrs.empty() ? "" : " " + it.attrs) + value_words("at", it.at) + value_words("size", it.size) + note() + "\n";
        default: break;
    }
    std::string s = "section " + it.name + " in " + it.region + (it.load.empty() ? "" : " from " + it.load) + value_words("at", it.at) + value_words("size", it.size) + value_words("align", it.align);
    if (it.type == "NOLOAD") s += " noload";
    else if (!it.type.empty()) s += " type \"" + it.type + "\"";
    if (it.keep) s += " keep";
    if (it.reserve) s += " reserve";
    if (!it.head.empty()) s += " head \"" + it.head + "\"";
    if (!it.tail.empty()) s += " tail \"" + it.tail + "\"";
    s += note();
    return s + (it.has_body ? " {\n" + indent(it.body, "    ") + "}\n" : "\n");
}

std::string memmap_text(const MemMap& m) {
    std::string out = "memmap" + (m.title.empty() ? std::string() : " \"" + m.title + "\"") + "\n";
    if (!m.target.empty()) out += "target " + m.target + "\n";
    if (!m.linker.empty()) out += "linker " + m.linker + "\n";
    if (!m.header.empty()) out += "header " + m.header + "\n";
    if (!m.prefix.empty()) out += "prefix " + m.prefix + "\n";
    if (m.says_own && m.says.empty()) out += "says\n";
    for (const MemProblem& s : m.says) out += "says " + std::to_string(s.severity) + " \"" + s.text + "\"\n";
    auto group = [](const MemItem& it) { return it.kind == MemItem::kDevice ? static_cast<int>(MemItem::kRegion) : it.kind == MemItem::kConst ? static_cast<int>(MemItem::kScript) : static_cast<int>(it.kind); };
    int last = -1;
    for (const MemItem& it : m.items) {  // (a blank line where the kind of line changes; a comment is with what follows it)
        if (last != MemItem::kComment && last != group(it)) out += "\n";
        last = group(it);
        out += memmap_line(it);
    }
    return out;
}

// ---------------------------------------------------------------- laid out

namespace {

constexpr u64 kWord = 8;  // what a section filled in by its name starts and ends on: enough for 32 and 64 bits

// Stretches in the order they lie, with what is between and over them.
// `lo`, `hi`: what they are in; `whole`: said to be free at the end (a region's).
std::vector<MemSpan> swept(std::vector<MemSpan> in, u64 lo, u64 hi, bool whole) {
    // (One whose place is not known stays after the one before it.)
    std::vector<std::pair<u64, MemSpan>> at;
    u64 key = lo;
    for (const MemSpan& s : in) at.emplace_back(key = s.placed ? s.lo : key, s);
    std::ranges::stable_sort(at, [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<MemSpan> out, before;
    u64 top = lo;      // where what is so far ends (or, not sure, the least it may end at)
    bool sure = true;
    const auto up_to = [&](u64 end) { out.push_back({MemSpan::kFree, -1, -1, false, false, false, 0, end - top}); };
    for (const auto& [k, s] : at) {
        if (s.placed) {
            if (s.lo > top) sure ? out.push_back({MemSpan::kFree, -1, -1, false, true, true, top, s.lo}) : up_to(s.lo);
            for (const MemSpan& b : before)
                if (s.sized && b.hi > s.lo && s.hi > b.lo) out.push_back({MemSpan::kOverlap, b.item, s.item, b.copy || s.copy, true, true, std::max(s.lo, b.lo), std::min(b.hi, s.hi)});
        }
        out.push_back(s);
        if (s.placed && s.sized) before.push_back(s);
        top = s.placed ? (sure ? std::max(top, s.hi) : s.hi) : add(top, s.hi - s.lo);
        sure = s.placed && s.sized;
    }
    if (!whole) return out;
    if (top > hi) out.push_back({MemSpan::kPast, sure && !before.empty() ? before.back().item : -1, -1, false, sure, true, sure ? hi : 0, sure ? top : top - hi});
    else if (!sure) up_to(hi);
    else if (top < hi) out.push_back({MemSpan::kFree, -1, -1, false, true, true, top, hi});
    return out;
}

}  // namespace

MemPlan memmap_plan(const MemMap& m) {
    MemPlan p;
    p.problems = m.problems;
    auto say = [&](const MemItem& it, u8 severity, std::string text) { p.problems.push_back({it.line, severity, std::move(text)}); };
    struct Fill {
        u64 at = 0;
        bool known = true;
        std::vector<MemSpan> in;
    };
    std::map<int, Fill> fill;
    std::vector<MemSpan> space;
    std::set<std::string> seen;
    for (size_t k = 0; k < m.items.size(); ++k) {
        const MemItem& it = m.items[k];
        if (it.kind > MemItem::kSection) continue;
        if (!seen.insert((it.kind == MemItem::kSection ? "s" : "r") + it.name).second && it.kind != MemItem::kSection) say(it, 1, it.name + " is there twice");
        for (const auto& [v, what] : {std::pair{&it.at, "address"}, std::pair{&it.size, "size"}, std::pair{&it.align, "alignment"}})
            if (!v->text.empty() && !v->known) say(it, 2, it.name + "'s " + what + " is not known: " + v->text);
        if (it.kind == MemItem::kSection) continue;
        const bool known = it.at.known && it.size.known;
        space.push_back({MemSpan::kItem, static_cast<int>(k), -1, false, it.at.known, known, it.at.v, add(it.at.v, it.size.v)});
        if (it.kind == MemItem::kRegion) fill[static_cast<int>(k)] = {it.at.v, it.at.known, {}};
    }
    for (size_t k = 0; k < m.items.size(); ++k) {
        const MemItem& it = m.items[k];
        if (it.kind != MemItem::kSection) continue;
        const int in = memmap_region(m, it.region), from = it.load.empty() ? -1 : memmap_region(m, it.load);
        if (in < 0) say(it, 1, it.name + ": there is no region " + it.region);
        if (from < 0 && !it.load.empty()) say(it, 1, it.name + ": there is no region " + it.load);
        if (takes_room(it) && it.size.text.empty()) say(it, 1, it.name + " needs a size: it only takes room");
        if (it.align.known && (!it.align.v || (it.align.v & (it.align.v - 1)))) say(it, 1, it.name + "'s alignment is no power of 2: " + it.align.text);
        const u64 word = it.has_body ? 1 : kWord, least = it.align.known && it.align.v ? it.align.v : word;
        u64 size = it.size.v;
        bool sized = it.size.known;
        if (!sized && it.has_body) sized = room_only(m, it, &size);
        size = add(size, word - 1) / word * word;
        auto put = [&](int r, bool copy) {
            Fill& f = fill[r];
            const bool fixed = !copy && !it.at.text.empty();
            MemSpan s{MemSpan::kItem, static_cast<int>(k), -1, copy, fixed ? it.at.known : f.known, sized, 0, 0};
            if (s.placed) s.lo = fixed ? it.at.v : add(f.at, least - 1) / least * least;
            s.hi = add(s.lo, size);
            const MemItem& reg = m.items[static_cast<size_t>(r)];
            if (fixed && s.placed && reg.at.known && reg.size.known && (s.lo < reg.at.v || s.lo >= add(reg.at.v, reg.size.v)))
                say(it, 1, it.name + " at " + mem_hex(s.lo) + " is outside " + reg.name + " (" + mem_hex(reg.at.v) + " to " + mem_hex(add(reg.at.v, reg.size.v) - 1) + ")");
            f.in.push_back(s);
            f.known = s.placed && s.sized, f.at = s.hi;
        };
        if (in >= 0) put(in, false);
        if (from >= 0 && from != in) put(from, true);
    }
    for (size_t k = 0; k < m.items.size(); ++k) {
        const MemItem& it = m.items[k];
        if (it.kind != MemItem::kRegion) continue;
        const Fill& f = fill[static_cast<int>(k)];
        MemPlan::Region r;
        r.item = static_cast<int>(k);
        r.sure = true;
        for (const MemSpan& s : f.in) {
            r.sure &= s.sized;
            if (s.sized) r.used = add(r.used, s.hi - s.lo);
        }
        const bool known = it.at.known && it.size.known;
        r.spans = known ? swept(f.in, it.at.v, add(it.at.v, it.size.v), true) : f.in;
        for (const MemSpan& s : r.spans) {
            const auto name = [&](int i) { return m.items[static_cast<size_t>(i)].name; };
            if (s.kind == MemSpan::kOverlap) say(m.items[static_cast<size_t>(s.other)], 1, name(s.item) + " and " + name(s.other) + " overlap in " + it.name + ": " + mem_size(s.hi - s.lo) + " from " + mem_hex(s.lo));
            else if (s.kind == MemSpan::kPast) say(s.item < 0 ? it : m.items[static_cast<size_t>(s.item)], 1, it.name + " is too small by " + mem_size(s.hi - s.lo));
        }
        p.regions.push_back(std::move(r));
    }
    p.space = swept(std::move(space), 0, 0, false);
    for (const MemSpan& s : p.space)
        if (s.kind == MemSpan::kOverlap)
            say(m.items[static_cast<size_t>(s.other)], 2, m.items[static_cast<size_t>(s.item)].name + " and " + m.items[static_cast<size_t>(s.other)].name + " overlap: " + mem_size(s.hi - s.lo) + " from " + mem_hex(s.lo));
    std::ranges::stable_sort(p.problems, [](const MemProblem& a, const MemProblem& b) { return a.line < b.line; });
    if (m.says_own) {
        p.problems = m.problems;
        p.problems.insert(p.problems.end(), m.says.begin(), m.says.end());
    }
    return p;
}

// ---------------------------------------------------------------- written

std::string memmap_body_align(const MemItem& it) { return !it.at.text.empty() ? std::string() : it.name == ".stack" ? "16" : std::to_string(kWord); }

std::string memmap_body(const MemMap& m, const MemItem& it) {
    const std::string sym = "__" + clean(it.name, false);
    std::string in;
    if (takes_room(it)) {
        if (it.name == ".heap") in = "PROVIDE(end = .);\nPROVIDE(_end = .);\n";
        return sym + "_start = .;\n" + in + ". += " + it.size.text + ";\n" + sym + "_end = .;";
    }
    auto has = [&](std::string_view name) { return std::ranges::any_of(m.items, [&](const MemItem& o) { return o.kind == MemItem::kSection && o.name == name; }); };
    if (const MemTarget* t = memmap_target(m.target))
        for (const MemTarget::Body& b : t->bodies)
            if (b.section == it.name) in = std::string(b.lines) + "\n";
    const std::string rodata = "*(.rodata .rodata.* .srodata .srodata.* .gnu.linkonce.r.*)\n";
    if (!in.empty()) {
    } else if (it.name == ".text") {
        in = "KEEP(*(.init))\n*(.text .text.* .gnu.linkonce.t.*)\nKEEP(*(.fini))\n" + (has(".rodata") ? std::string() : rodata);
    } else if (it.name == ".rodata") {
        in = rodata;
    } else if (it.name == ".data") {
        in = "*(.data .data.* .gnu.linkonce.d.*)\n*(.sdata .sdata.* .gnu.linkonce.s.*)\n";
    } else if (it.name == ".bss") {
        in = "*(.sbss .sbss.* .gnu.linkonce.sb.*)\n*(.bss .bss.* .gnu.linkonce.b.*)\n*(COMMON)\n";
    } else if (it.name == ".init_array") {  // (what C and C++ call before main and after it: libc walks each by these names)
        for (const char* a : {"preinit_array", "init_array", "fini_array"}) {
            const std::string n = a;
            in += "PROVIDE_HIDDEN(__" + n + "_start = .);\n" + (n == "preinit_array" ? "" : "KEEP(*(SORT_BY_INIT_PRIORITY(." + n + ".*)))\n") + "KEEP(*(." + n + "))\nPROVIDE_HIDDEN(__" + n + "_end = .);\n";
        }
        return in + ". = ALIGN(" + std::to_string(kWord) + ");";
    } else {
        const std::string pat = "*(" + it.name + " " + it.name + ".*)";
        in = (it.keep ? "KEEP(" + pat + ")" : pat) + "\n";
    }
    std::string out = sym + "_start = .;\n" + in + ". = ALIGN(" + std::to_string(kWord) + ");\n" + sym + "_end = .;";
    if (it.name == ".bss" && !has(".heap")) out += "\nPROVIDE(end = .);\nPROVIDE(_end = .);";
    return out;
}

namespace {

// Where a statement of ld's goes: before SECTIONS, in it, or after it.
enum Place : u8 { kTop, kInside, kBottom };
Place place_of(std::string_view st, bool before_first) {
    st = trim(st);
    size_t n = 0;
    while (n < st.size() && ident(st[n])) ++n;
    const std::string_view w = st.substr(0, n);
    static constexpr std::string_view kTops[] = {"OUTPUT_ARCH", "OUTPUT_FORMAT", "OUTPUT", "TARGET", "SEARCH_DIR", "STARTUP", "INPUT", "GROUP", "AS_NEEDED", "PHDRS", "VERSION",
                                                 "REGION_ALIAS", "EXTERN", "NOCROSSREFS", "NOCROSSREFS_TO", "FORCE_COMMON_ALLOCATION", "INHIBIT_COMMON_ALLOCATION", "LD_FEATURE"};
    if (std::ranges::find(kTops, w) != std::end(kTops)) return kTop;
    if (w == "INSERT") return kBottom;
    if (!before_first) return kInside;
    if (st.find('{') != std::string_view::npos && st.find(':') != std::string_view::npos) return kInside;  // (an output section)
    for (size_t i = 0; i < st.size(); ++i)  // (the place linked to: ".")
        if (st[i] == '.' && (i == 0 || !ident(st[i - 1])) && (i + 1 == st.size() || !ident(st[i + 1]))) return kInside;
    return kTop;
}

std::string literal(const MemMapValue& v, bool address) {
    if (!v.known) return v.text;
    const bool plain = std::isdigit(static_cast<unsigned char>(v.text[0])) && std::ranges::all_of(v.text, [](char c) { return std::isalnum(static_cast<unsigned char>(c)); });
    if (plain) return v.text;
    std::string note = v.text;
    for (size_t at = note.find("*/"); at != std::string::npos; at = note.find("*/", at)) note.replace(at, 2, "* /");
    return (address ? mem_hex(v.v) : mem_size(v.v)) + " /* " + note + " */";
}

std::string comment(std::string s) {
    for (size_t at = s.find("*/"); at != std::string::npos; at = s.find("*/", at)) s.replace(at, 2, "* /");
    return s;
}

}  // namespace

bool memmap_generated(std::string_view text) { return text.substr(0, 400).find(kGenerated) != std::string_view::npos; }

std::string memmap_ld(const MemMap& m, const std::string& from) {
    std::string top, inside, bottom;
    bool first = true;
    if (const MemTarget* t = memmap_target(m.target)) top += "OUTPUT_ARCH(" + std::string(t->arch) + ")\n";
    size_t wide = 0;
    for (const MemItem& it : m.items)
        if (it.kind == MemItem::kRegion) wide = std::max(wide, it.name.size() + (it.attrs.empty() ? 0 : it.attrs.size() + 3));
    std::string memory;
    for (const MemItem& it : m.items) {
        if (it.kind == MemItem::kRegion) {
            std::string head = it.name + (it.attrs.empty() ? "" : " (" + it.attrs + ")");
            head.resize(wide, ' ');
            memory += "  " + head + " : ORIGIN = " + literal(it.at, true) + ", LENGTH = " + literal(it.size, false) + (it.note.empty() ? "" : "  /* " + comment(it.note) + " */") + "\n";
        } else if (it.kind == MemItem::kConst || it.kind == MemItem::kScript) {
            const std::string st = it.kind == MemItem::kConst ? it.name + " = " + it.size.text + ";" : it.body;
            const Place p = place_of(st, first);
            if (p == kTop) top += st + "\n";
            else if (p == kBottom) bottom += st + "\n";
            else inside += (st.starts_with('#') ? st + "\n" : indent(st, "  "));  // (the preprocessor's lines start their lines)
        } else if (it.kind == MemItem::kSection) {
            inside += std::string(inside.empty() ? "" : "\n") + (it.note.empty() ? "" : "  /* " + comment(it.note) + " */\n");
            first = false;
            const std::string type = !it.type.empty() ? it.type : takes_room(it) ? "NOLOAD" : "";
            const std::string align = !it.align.text.empty() ? it.align.text : it.has_body || !it.head.empty() ? "" : memmap_body_align(it);
            inside += "  " + it.name + (it.at.text.empty() ? "" : " " + it.at.text) + (type.empty() ? "" : " (" + type + ")") + " :" + (align.empty() ? "" : " ALIGN(" + align + ")") + (it.head.empty() ? "" : " " + it.head) + "\n  {\n";
            inside += indent(it.has_body ? it.body : memmap_body(m, it), "    ");
            inside += "  } > " + it.region + (it.load.empty() ? "" : " AT> " + it.load) + (it.tail.empty() ? "" : " " + it.tail) + "\n";
            if (!it.has_body && !it.load.empty()) inside += "  __" + clean(it.name, false) + "_load = LOADADDR(" + it.name + ");\n";
            if (!it.size.text.empty() && !takes_room(it)) inside += "  ASSERT(SIZEOF(" + it.name + ") <= " + it.size.text + ", \"" + it.name + " is larger than its " + it.size.text + " in the memory map\")\n";
        }
    }
    std::string out = "/* " + std::string(kGenerated) + comment(from) + ": change that file and write this one again. */\n";
    if (!memory.empty()) out += "\nMEMORY\n{\n" + memory + "}\n";
    if (!top.empty()) out += "\n" + top;
    if (!inside.empty()) out += "\nSECTIONS\n{\n" + inside + "}\n";
    if (!bottom.empty()) out += "\n" + bottom;
    return out;
}

std::string memmap_header(const MemMap& m, const std::string& from, const std::string& name) {
    const std::string prefix = m.prefix.empty() ? "MEM_" : m.prefix;
    std::string guard = clean(name, true);
    if (guard.empty() || std::isdigit(static_cast<unsigned char>(guard[0]))) guard = "MEMMAP_" + guard;
    std::string out = "/* " + std::string(kGenerated) + comment(from) + ": change that file and write this one again. */\n#ifndef " + guard + "\n#define " + guard + "\n";
    std::set<std::string> said{guard};
    auto define = [&](const std::string& what, const std::string& v, const std::string& note) {
        if (!said.insert(what).second) return;
        out += "#define " + what + " " + v + (note.empty() ? "" : "  /* " + comment(note) + " */") + "\n";
    };
    for (const MemItem& it : m.items) {
        if (it.kind > MemItem::kDevice || !it.at.known || !it.size.known) continue;
        const std::string n = prefix + clean(it.name, true);
        out += "\n";
        define(n + "_ORIGIN", mem_hex(it.at.v), it.note);
        define(n + "_LENGTH", mem_hex(it.size.v), mem_size(it.size.v));
        define(n + "_END", mem_hex(it.at.v + it.size.v), "the first address past it");
    }
    std::string consts;
    std::swap(out, consts);
    for (const MemItem& it : m.items)
        if (it.kind == MemItem::kConst && it.size.known) define(prefix + clean(it.name, true), mem_hex(it.size.v), it.size.text == mem_hex(it.size.v) ? "" : it.size.text);
    out = consts + (out.empty() ? "" : "\n" + out);
    std::string externs;
    std::set<std::string> once;
    for (const MemItem& it : m.items) {
        if (it.kind != MemItem::kSection || it.has_body || it.name == ".init_array") continue;
        const std::string n = "__" + clean(it.name, false);
        if (once.insert(n).second) externs += "extern char " + n + "_start[], " + n + "_end[]" + (it.load.empty() ? "" : ", " + n + "_load[]") + ";\n";
    }
    if (!externs.empty()) out += "\n/* Where the linker put each section: their addresses are what counts. */\n#ifndef __ASSEMBLER__\n" + externs + "#endif\n";
    return out + "\n#endif\n";
}

// ---------------------------------------------------------------- edited

namespace {

// Where an item's first line ends: before its {, or its comment.
size_t head_end(std::string_view old, bool block, bool comment) {
    bool in = false;
    size_t i = 0;
    for (; i < old.size() && old[i] != '\n'; ++i) {
        if (old[i] == '"') in = !in;
        if (!in && ((block && old[i] == '{') || (comment && old[i] == '#'))) break;
    }
    return i;
}

// The one item a line typed is; why not, if it is none.
bool one_item(const std::string& line, MemItem* out, std::string* why) {
    const MemMap m = memmap_parse(line);
    if (!m.problems.empty()) return *why = m.problems[0].text, false;
    if (m.items.size() != 1) return *why = "One region, device, section or NAME = number", false;
    *out = m.items[0];
    return true;
}

}  // namespace

bool memmap_add(std::string_view text, const MemMap& m, int after, const std::string& line, TextChange* out, std::string* why) {
    MemItem it;
    if (!one_item(line, &it, why)) return false;
    const auto group = [](u8 kind) { return kind == MemItem::kDevice ? static_cast<u8>(MemItem::kRegion) : kind; };
    if (after < 0 || static_cast<size_t>(after) >= m.items.size() || group(m.items[static_cast<size_t>(after)].kind) != group(it.kind)) {
        after = -1;
        for (size_t k = 0; k < m.items.size(); ++k)
            if (group(m.items[k].kind) == group(it.kind)) after = static_cast<int>(k);
        if (after < 0 && !m.items.empty() && it.kind == MemItem::kSection) after = static_cast<int>(m.items.size()) - 1;
    }
    u64 at = 0;
    if (after >= 0) at = m.items[static_cast<size_t>(after)].end_byte;
    else  // (the first of its kind: after the lines that name the map)
        at = m.items.empty() ? text.size() : m.items[0].at_byte;
    *out = {at, at, (at && text[at - 1] != '\n' ? "\n" : "") + std::string(trim(line)) + "\n"};
    return true;
}

std::string memmap_head(std::string_view text, const MemItem& it) {
    const std::string_view old = text.substr(it.at_byte, it.end_byte - it.at_byte);
    return std::string(trim(old.substr(0, head_end(old, it.has_body && it.kind == MemItem::kSection, true))));
}

bool memmap_change(std::string_view text, const MemMap& m, int item, const std::string& line, TextChange* out, std::string* why) {
    if (item < 0 || static_cast<size_t>(item) >= m.items.size()) return *why = "There is nothing to change", false;
    const MemItem& was = m.items[static_cast<size_t>(item)];
    if (line.empty()) return *out = {was.at_byte, was.end_byte, ""}, true;  // (taken out)
    MemItem it;
    if (!one_item(line, &it, why)) return false;
    // (Only its first line, up to a {: its lines in { } are the text's.)
    const std::string_view old = text.substr(was.at_byte, was.end_byte - was.at_byte);
    const size_t end = head_end(old, was.has_body && was.kind == MemItem::kSection, line.find('#') == std::string::npos);
    const bool more = end < old.size() && old[end] != '\n';
    *out = {was.at_byte, was.at_byte + end, std::string(trim(line)) + (more ? " " : "")};
    return true;
}

bool memmap_move(std::string_view text, const MemMap& m, int item, int by, TextChange* out) {
    if (item < 0 || static_cast<size_t>(item) >= m.items.size()) return false;
    int to = item + by;
    while (to >= 0 && static_cast<size_t>(to) < m.items.size() && m.items[static_cast<size_t>(to)].kind != m.items[static_cast<size_t>(item)].kind) to += by;
    if (to < 0 || static_cast<size_t>(to) >= m.items.size()) return false;
    const MemItem &a = m.items[static_cast<size_t>(std::min(item, to))], &b = m.items[static_cast<size_t>(std::max(item, to))];
    std::string first(text.substr(a.at_byte, a.end_byte - a.at_byte)), second(text.substr(b.at_byte, b.end_byte - b.at_byte));
    if (!second.ends_with('\n')) second += '\n', first.pop_back();
    *out = {a.at_byte, b.end_byte, second + std::string(text.substr(a.end_byte, b.at_byte - a.end_byte)) + first};
    return true;
}

std::string memmap_new_region(const MemMap& m) {
    u64 top = 0x20000000;
    bool any = false;
    std::set<std::string> names;
    for (const MemItem& it : m.items) {
        names.insert(it.name);
        if (it.kind == MemItem::kRegion && it.at.known && it.size.known) top = any ? std::max(top, add(it.at.v, it.size.v)) : add(it.at.v, it.size.v), any = true;
    }
    std::string name = "RAM";
    for (int k = 2; names.contains(name); ++k) name = "RAM" + std::to_string(k);
    return "region " + name + " rwx at " + mem_hex(top) + " size 64K";
}

}  // namespace blit
