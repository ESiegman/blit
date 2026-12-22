// The outline filtered by kind and by visibility (symbolfilter.hpp).
#include "symbolfilter.hpp"

#include <algorithm>
#include <cctype>
#include <span>

namespace blit {

SymbolGroup symbol_group(u8 kind) {
    switch (kind) {
        case 5:             // class
        case 10:            // enum
        case 11:            // interface
        case 23:            // struct
        case 26: return kGroupTypes;  // type parameter
        case 6:             // method
        case 9:             // constructor
        case 12:            // function
        case 25: return kGroupFunctions;  // operator
        case 7:             // property
        case 8:             // field
        case 13:            // variable
        case 14:            // constant
        case 22: return kGroupVariables;  // enum member
        default: return kGroupOther;      // namespaces, modules, headings, events
    }
}

std::string filter_words(const SymbolFilter& f) {
    std::string out;
    auto add = [&](const char* w) { out += (out.empty() ? "" : ", ") + std::string(w); };
    if (f.groups != kGroupAll) {
        if (f.groups & kGroupTypes) add("types");
        if (f.groups & kGroupFunctions) add("functions");
        if (f.groups & kGroupVariables) add("variables");
        if (f.groups & kGroupOther) add("other kinds");
        if (!f.groups) add("no kind");
    }
    if (f.vis != kVisAll) {
        if (f.vis & kVisPublic) add("public");
        if (f.vis & kVisProtected) add("protected");
        if (f.vis & kVisPrivate) add("private");
        if (!f.vis) add("no visibility");
    }
    return out;
}

namespace {

// How a language says it. A language is a row here, not code of its own.
struct Word {
    std::string_view word;
    u8 vis;
};
enum Names : u8 { kNoNames, kUnderscores, kCapitals, kLibraryUnderscore };
struct Rules {
    std::string_view langs;           // the grammars' names, a space around each
    std::span<const Word> modifiers;  // words before the name
    u8 member, top;                   // a member's, and what is in no type, with none of them
    bool sections;                    // "private:" (or a line of "private" alone) holds for what follows it
    Names names;                      // the name itself says
    bool file_static;                 // C's: static outside a type, or in an unnamed namespace, is the file's own
};

constexpr Word kAccess[] = {{"public", kVisPublic}, {"protected", kVisProtected}, {"private", kVisPrivate}};
// (A package's or a module's own is not for everyone who uses it: between the two.)
constexpr Word kManaged[] = {{"public", kVisPublic}, {"open", kVisPublic}, {"protected", kVisProtected}, {"internal", kVisProtected}, {"private", kVisPrivate}, {"fileprivate", kVisPrivate}, {"file", kVisPrivate}};
constexpr Word kRust[] = {{"pub", kVisPublic}};
constexpr Word kSv[] = {{"local", kVisPrivate}, {"protected", kVisProtected}};

constexpr Rules kRules[] = {
    {" cpp cuda hip metal hlsl slang ", {}, kVisPublic, kVisPublic, true, kNoNames, true},
    {" c glsl ", {}, kVisPublic, kVisPublic, false, kNoNames, true},
    {" ruby ", {}, kVisPublic, kVisPublic, true, kNoNames, false},
    {" python ", {}, kVisPublic, kVisPublic, false, kUnderscores, false},
    {" go ", {}, kVisPrivate, kVisPrivate, false, kCapitals, false},
    {" dart ", {}, kVisPublic, kVisPublic, false, kLibraryUnderscore, false},
    {" java ", kAccess, kVisProtected, kVisProtected, false, kNoNames, false},
    {" c_sharp csharp ", kManaged, kVisPrivate, kVisProtected, false, kNoNames, false},
    {" swift ", kManaged, kVisProtected, kVisProtected, false, kNoNames, false},
    {" kotlin scala php ", kManaged, kVisPublic, kVisPublic, false, kNoNames, false},
    {" typescript tsx javascript jsx ", kAccess, kVisPublic, kVisPublic, false, kLibraryUnderscore, false},
    {" rust ", kRust, kVisPrivate, kVisPrivate, false, kNoNames, false},
    {" verilog systemverilog ", kSv, kVisPublic, kVisPublic, false, kNoNames, false},
};

const Rules* rules_of(std::string_view lang) {
    if (lang.empty()) return nullptr;
    const std::string key = " " + std::string(lang) + " ";
    for (const Rules& r : kRules)
        if (r.langs.find(key) != std::string_view::npos) return &r;
    return nullptr;
}

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 0x80; }
bool type_kind(u8 k) { return k == 5 || k == 10 || k == 11 || k == 23; }

// The text's words and marks, with comments and strings passed over. (`#`
// starts a comment where `hash`: Ruby's.)
struct Scan {
    std::string_view t;
    size_t at, end;
    bool hash = false;

    // The next one: a word whole, or one character. Empty at the end.
    std::string_view next(size_t* where) {
        while (at < end) {
            const char c = t[at];
            if (c == '/' && at + 1 < end && t[at + 1] == '/') {
                skip_line();
            } else if (c == '/' && at + 1 < end && t[at + 1] == '*') {
                const size_t close = t.find("*/", at + 2);
                at = close == std::string_view::npos ? end : close + 2;
            } else if (hash && c == '#') {
                skip_line();
            } else if (c == '"' || c == '`' || c == '\'') {
                skip_string(c);
            } else if (std::isspace(static_cast<unsigned char>(c))) {
                ++at;
            } else {
                *where = at;
                size_t e = at + 1;
                if (word_char(c)) {
                    while (e < end && (word_char(t[e]) || (t[e] == '\'' && std::isdigit(static_cast<unsigned char>(c)) && e + 1 < end && word_char(t[e + 1])))) ++e;  // (1'000 is one number)
                    if (e < end && t[e] == '"' && t[e - 1] == 'R' && e - at <= 3) {  // (R"x( ... )x")
                        const size_t open = t.find('(', e);
                        if (open != std::string_view::npos && open - e < 20) {
                            const std::string close = ")" + std::string(t.substr(e + 1, open - e - 1)) + "\"";
                            const size_t stop = t.find(close, open);
                            at = stop == std::string_view::npos ? end : stop + close.size();
                            continue;
                        }
                    }
                }
                at = std::min(e, end);
                return t.substr(*where, at - *where);
            }
        }
        return {};
    }
    void skip_line() {
        const size_t nl = t.find('\n', at);
        at = nl == std::string_view::npos ? end : nl + 1;
    }
    void skip_string(char q) {
        for (++at; at < end && t[at] != q; ++at) {
            if (t[at] == '\\') ++at;
            else if (t[at] == '\n' && q != '`') break;  // (one never closed, or a lifetime's quote: the line's end ends it)
        }
        ++at;
    }
};

// What each stretch of a type's body is, by where it starts: C++'s
// "private:" and Ruby's "private" on a line of its own.
std::vector<std::pair<size_t, u8>> sections(std::string_view text, size_t name, size_t end, bool ruby) {
    std::vector<std::pair<size_t, u8>> out;
    Scan s{text, name, std::min(end, text.size()), ruby};
    size_t where = 0;
    int depth = ruby ? 1 : 0;
    std::string_view tok = s.next(&where);
    std::string_view before;
    while (!tok.empty()) {
        if (!ruby && tok == ";" && depth == 0) break;  // (declared only)
        if (!ruby && tok == "{") ++depth;
        else if (!ruby && tok == "}") {
            if (--depth <= 0) break;
        }
        const std::string_view was = std::exchange(before, tok);
        const size_t from = where;
        u8 vis = 0;
        if (depth == 1)
            for (const Word& w : kAccess)
                if (tok == w.word) vis = w.vis;
        if (depth == 1 && (tok == "signals" || tok == "Q_SIGNALS")) vis = kVisPublic;  // (Qt's)
        tok = s.next(&where);
        if (!vis) continue;
        if (ruby) {
            // (Alone on its line; "private :name" or "private def" is for that one.)
            const size_t nl = text.find('\n', from);
            const size_t ls = from ? text.rfind('\n', from - 1) + 1 : 0;
            if (text.find_first_not_of(" \t", ls) == from && (tok.empty() || nl == std::string_view::npos || where > nl)) out.emplace_back(from, vis);
            continue;
        }
        if (was != "{" && was != "}" && was != ";" && was != ":" && was != ")") continue;  // (") Q_OBJECT-like macros' end)
        if (tok == "slots" || tok == "Q_SLOTS") tok = s.next(&where);
        if (tok == ":" && where + 1 < text.size() && text[where + 1] != ':') out.emplace_back(where, vis);
    }
    return out;
}

// The words written before a symbol's name in its own declaration.
std::vector<std::string_view> words_before(std::string_view text, size_t from, size_t name) {
    std::vector<std::string_view> out;
    Scan s{text, from, std::min(name, text.size())};
    size_t where = 0;
    for (std::string_view tok = s.next(&where); !tok.empty(); tok = s.next(&where)) {
        if (tok == ";" || tok == "{" || tok == "}") out.clear();  // (another on the same line)
        else if (word_char(tok[0])) out.push_back(tok);
    }
    return out;
}

// A symbol's name without its arguments or its template's ("draw(int)" is "draw").
std::string_view bare(std::string_view name) {
    const size_t cut = name.find_first_of("(<");
    return cut == 0 || name.starts_with("operator") ? name : name.substr(0, cut);
}

}  // namespace

bool visibility_known(std::string_view lang) { return rules_of(lang) != nullptr; }

std::vector<u8> symbol_visibility(std::string_view lang, std::string_view text, const std::vector<LspSymbol>& syms) {
    const Rules* r = rules_of(lang);
    if (!r) return {};
    std::vector<u8> out(syms.size(), kVisUnknown);
    const bool ruby = r->langs == " ruby ";
    // The start of each symbol's first line (its declaration may be over several).
    std::vector<size_t> line_at{0};
    for (size_t i = 0; i < text.size(); ++i)
        if (text[i] == '\n') line_at.push_back(i + 1);
    auto line_start = [&](u64 line) { return line < line_at.size() ? line_at[line] : text.size(); };
    std::vector<size_t> up;  // the symbols the one looked at is inside
    std::vector<std::vector<std::pair<size_t, u8>>> parts(syms.size());
    for (size_t i = 0; i < syms.size(); ++i) {
        const LspSymbol& y = syms[i];
        while (!up.empty() && syms[up.back()].depth >= y.depth) up.pop_back();
        const size_t in = up.empty() ? ~size_t{0} : up.back();
        up.push_back(i);
        const size_t name = std::min<u64>(y.offset, text.size());
        const bool member = in != ~size_t{0} && type_kind(syms[in].kind);
        const bool ranged = y.last_line >= y.first_line && y.last_line > 0;
        const std::vector<std::string_view> words = words_before(text, line_start(std::min<u64>(ranged ? y.first_line : y.line, y.line)), name);
        auto has = [&](std::string_view w) { return std::ranges::find(words, w) != words.end(); };
        if (r->sections && type_kind(y.kind)) {
            parts[i] = sections(text, name, ranged ? line_start(y.last_line + 1) : text.size(), ruby);
            // (Before the first: a class's are its own, a struct's and a union's everyone's.)
            const bool open = ruby || has("struct") || has("union") || has("enum") || (!has("class") && y.kind != 5);
            parts[i].insert(parts[i].begin(), {0, static_cast<u8>(open ? kVisPublic : kVisPrivate)});
        }
        u8 vis = member ? r->member : r->top;
        if (member && syms[in].kind == 10 && r->names == kNoNames) {
            vis = kVisPublic;  // (an enum's values are the enum's)
        } else if (member && r->sections) {
            for (const auto& [at, v] : parts[in])
                if (at <= name) vis = v;
        } else if (!r->modifiers.empty()) {
            if (member && syms[in].kind == 11 && r->member != kVisPublic) vis = kVisPublic;  // (an interface's members)
            for (const Word& w : r->modifiers)
                if (has(w.word)) {
                    vis = w.vis;
                    break;
                }
        }
        const std::string_view called = bare(y.name);
        if (r->file_static && !member) {
            const bool unnamed = in != ~size_t{0} && syms[in].kind == 3 && (syms[in].name.empty() || syms[in].name.find("anonymous") != std::string::npos);
            const bool inner = in != ~size_t{0} && syms[in].kind == 3 && out[in] == kVisPrivate;
            if (has("static") || unnamed || inner) vis = kVisPrivate;
            if (y.kind == 3 && (y.name.empty() || y.name.find("anonymous") != std::string::npos)) vis = kVisPrivate;
            if (called.find("::") != std::string_view::npos) vis = kVisUnknown;  // (a member, defined here: its class says, below)
        }
        switch (r->names) {
            case kNoNames: break;
            case kUnderscores:
                if (called.starts_with("__") && !called.ends_with("__")) vis = kVisPrivate;
                else if (called.starts_with("_") && !called.starts_with("__")) vis = member ? kVisProtected : kVisPrivate;
                break;
            case kCapitals: {
                // (A method's name comes after its receiver's: "(*T).Name".)
                const std::string_view all = y.name;
                const size_t dot = all.rfind('.');
                const std::string_view last = dot == std::string_view::npos ? called : all.substr(dot + 1);
                if (!last.empty()) vis = static_cast<u8>(std::isupper(static_cast<unsigned char>(last[0])) ? kVisPublic : static_cast<unsigned char>(last[0]) >= 0x80 ? kVisUnknown : kVisPrivate);
                break;
            }
            case kLibraryUnderscore:
                if (called.starts_with("#") || (called.starts_with("_") && r->modifiers.empty())) vis = kVisPrivate;
                break;
        }
        out[i] = vis;
    }
    // Members defined outside their class ("Widget::draw"): as the class says, where it is in this file.
    if (r->file_static)
        for (size_t i = 0; i < syms.size(); ++i) {
            const std::string_view called = bare(syms[i].name);
            const size_t cut = called.rfind("::");
            if (out[i] != kVisUnknown || cut == std::string_view::npos) continue;
            std::string_view cls = called.substr(0, cut);
            if (const size_t c = cls.rfind("::"); c != std::string_view::npos) cls = cls.substr(c + 2);
            for (size_t k = 0; k < syms.size() && out[i] == kVisUnknown; ++k) {
                if (!type_kind(syms[k].kind) || bare(syms[k].name) != cls) continue;
                for (size_t m = k + 1; m < syms.size() && syms[m].depth > syms[k].depth; ++m)
                    if (syms[m].depth == syms[k].depth + 1 && bare(syms[m].name) == called.substr(cut + 2)) {
                        out[i] = out[m];
                        break;
                    }
            }
        }
    return out;
}

std::vector<u8> symbols_kept(const SymbolFilter& f, const std::vector<LspSymbol>& syms, const std::vector<u8>& vis) {
    std::vector<u8> out(syms.size(), 2);
    if (!f.on()) return out;
    for (size_t i = 0; i < syms.size(); ++i) {
        const u8 v = i < vis.size() ? vis[i] : static_cast<u8>(kVisUnknown);
        out[i] = (symbol_group(syms[i].kind) & f.groups) && (v == kVisUnknown || (v & f.vis)) ? 2 : 0;
    }
    // From the end: each kept (or holding) one's parent holds.
    u32 want = 0;  // (a symbol less deep than this holds something kept)
    for (size_t i = syms.size(); i-- > 0;) {
        const u32 d = syms[i].depth;
        if (d < want) {
            if (!out[i]) out[i] = 1;
            want = d;
        } else if (out[i] == 2) {
            want = d;
        }
    }
    return out;
}

std::vector<std::pair<u64, u64>> kept_lines(const std::vector<LspSymbol>& syms, const std::vector<u8>& kept, u64 lines) {
    std::vector<u8> of(lines, 0);
    for (size_t i = 0; i < syms.size() && i < kept.size(); ++i) {
        const LspSymbol& y = syms[i];
        u64 first = y.first_line, last = y.last_line;
        if (last < first || last == 0) {  // (its range not said: to the next that is not inside it)
            first = y.line;
            last = lines ? lines - 1 : 0;
            for (size_t k = i + 1; k < syms.size(); ++k)
                if (syms[k].depth <= y.depth) {
                    last = std::max<u64>(first, syms[k].line ? syms[k].line - 1 : 0);
                    break;
                }
        }
        for (u64 l = first; l <= last && l < lines; ++l) of[l] = kept[i] == 2;
    }
    for (size_t i = 0; i < syms.size() && i < kept.size(); ++i)  // (its name's line is a kept one's, whatever else is on it)
        if (kept[i] == 2 && syms[i].line < lines) of[syms[i].line] = 1;
    std::vector<std::pair<u64, u64>> out;
    for (u64 l = 0; l < lines; ++l) {
        if (!of[l]) continue;
        if (!out.empty() && out.back().second == l) ++out.back().second;
        else out.emplace_back(l, l + 1);
    }
    return out;
}

}  // namespace blit
