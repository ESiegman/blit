#include "nativekernel.hpp"

#include <csignal>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <set>

#include "compat.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

#if BLIT_HAS_EMBED
constexpr char kHost[] = {
#embed "cells/blit_cellhost.c" suffix(, )
    0};
constexpr char kShowCpp[] = {
#embed "cells/blit_cellshow.hpp" suffix(, )
    0};
constexpr char kShowC[] = {
#embed "cells/blit_cellshow.h" suffix(, )
    0};
#else
constexpr char kHost[] = {
#include "embed/blit_cellhost.c.inc"
    0};
constexpr char kShowCpp[] = {
#include "embed/blit_cellshow.hpp.inc"
    0};
constexpr char kShowC[] = {
#include "embed/blit_cellshow.h.inc"
    0};
#endif

std::string text_of(std::string_view code, const CellItem& i) { return std::string(code.substr(i.from, i.to - i.from)); }

// Code as it stands from a place in a cell: the compiler told where it is
// from, and its first line at the column it has there.
std::string placed(u64 cell, std::string_view code, const CellItem& i, std::string_view text) {
    const size_t nl = code.rfind('\n', i.from ? i.from - 1 : 0);
    const size_t start = !i.from || nl == std::string_view::npos ? 0 : nl + 1;
    std::string out = "\n#line " + std::to_string(i.line + 1) + " \"Cell In[" + std::to_string(cell) + "]\"\n";
    if (i.from > start) out.append(i.from - start, ' ');
    return out + std::string(text) + "\n";
}
std::string placed(u64 cell, std::string_view code, const CellItem& i) { return placed(cell, code, i, text_of(code, i)); }

constexpr const char* kOwn = "\n#line 1 \"blit\"\n";

// A word at the top of a declaration (`static`), blanked out: [0, end) of it.
bool blank_word(std::string* text, std::string_view word, size_t end) {
    const auto part = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    bool any = false;
    for (size_t at = 0; (at = text->find(word, at)) != std::string::npos && at < end; at += word.size()) {
        if ((at && part((*text)[at - 1])) || (at + word.size() < text->size() && part((*text)[at + word.size()]))) continue;
        text->replace(at, word.size(), word.size(), ' ');
        any = true;
    }
    return any;
}
bool has_word(std::string_view text, std::string_view word) {
    std::string t(text);
    return blank_word(&t, word, t.size());
}

std::string layer(u64 n) { return "blit_c" + std::to_string(n); }

// Without the namespaces and the numbers the cells' names are given.
std::string own_names(std::string_view s) {
    std::string out;
    for (size_t at = 0; at < s.size();) {
        size_t to = at + 6;
        while (to < s.size() && std::isdigit(static_cast<unsigned char>(s[to]))) ++to;
        if (s.substr(at).starts_with("blit_c") && to > at + 6 && s.substr(to).starts_with("::")) at = to + 2;
        else if (s.substr(at).starts_with("blit_c") && to > at + 6 && s.substr(to).starts_with("_")) at = to + 1;  // (C's, in what a linker says)
        else out += s[at++];
    }
    return out;
}

// A type as one would write it: std::string, std::vector<int>.
std::string plain_types(std::string s) {
    const auto without = [&](std::string_view what, std::string_view with) {
        for (size_t at = 0; (at = s.find(what, at)) != std::string::npos; at += with.size()) s.replace(at, what.size(), with);
    };
    without("std::__cxx11::", "std::"), without("std::__1::", "std::");
    for (const std::string_view of : {", std::char_traits<", ", std::allocator<", ", std::less<", ", std::hash<", ", std::equal_to<", ", std::default_delete<"})
        for (size_t at = 0; (at = s.find(of, at)) != std::string::npos;) {
            size_t to = at + of.size();
            for (int depth = 1; to < s.size() && depth; ++to) depth += s[to] == '<' ? 1 : s[to] == '>' ? -1 : 0;
            s.erase(at, to - at);
        }
    without("std::basic_string<char>", "std::string"), without("std::basic_string<char >", "std::string");
    without(" >", ">");
    return s;
}

// main() by another name, which has to say its "return 0;".
std::string main_of(u64 own, std::string text) {
    const size_t end = text.rfind('}');
    if (end != std::string::npos) text.insert(end, " return 0; ");
    return "\n#define main blit_main" + std::to_string(own) + "\n" + text + "\n#undef main\n";
}

// "struct { ... }" given a name.
void name_type(std::string* text, const std::string& name) {
    size_t at = text->find('{');
    if (const size_t base = text->find(':'); base < at) at = base;  // (enum : int {)
    if (at != std::string::npos) text->insert(at, " " + name + " ");
}

}  // namespace

std::string NativeTalk::command() const {
    const std::string cc = cpp_ ? "CXX" : "CC", flags = cpp_ ? "CXXFLAGS" : "CFLAGS";
    std::string out = "cc=$" + cc + "; if [ -z \"$cc\" ]; then for c in " + (cpp_ ? "c++ g++ clang++" : "cc gcc clang") +
                      "; do command -v $c >/dev/null 2>&1 && cc=$c && break; done; fi; "
                      "[ -n \"$cc\" ] || { echo '" + (cpp_ ? "c++" : "cc") + ": command not found' >&2; exit 127; }; "
                      "d=$(mktemp -d \"${TMPDIR:-/tmp}/blit-cells.XXXXXX\") || exit 1; "
                      "printf %s " + sh_quote(kHost) + " >\"$d/host." + (cpp_ ? "cpp" : "c") + "\"; ";
    if (cpp_) out += "printf %s " + sh_quote(kShowCpp) + " >\"$d/blit_cellshow.hpp\"; ";
    else out += "printf %s " + sh_quote(kShowC) + " >\"$d/blit_cellshow.h\"; ";
    // The latest of the language it knows; clang's limit of { in { raised.
    out += "case $(uname) in Darwin) so='-dynamiclib -Wl,-undefined,dynamic_lookup'; ld=;; *) so=-shared; ld=-ldl;; esac; "
           "ok=; for s in " + std::string(cpp_ ? "gnu++23 gnu++2b gnu++20 gnu++2a gnu++17" : "gnu17 gnu11") + "; do for f in -fbracket-depth=4096 ''; do "
           "if $cc -std=$s $f \"$d/host." + (cpp_ ? "cpp" : "c") + "\" -o \"$d/host\" -rdynamic $ld >\"$d/log\" 2>&1; then ok=1; break 2; fi; done; done; "
           "[ -n \"$ok\" ] || { cat \"$d/log\" >&2; rm -rf \"$d\"; exit 1; }; "
           "export BLIT_CELL_COMPILE=\"$cc -std=$s $f \\$" + flags + " -fPIC $so -fdiagnostics-color=never -iquote . -I '$d' \\\"\\$1\\\" -o \\\"\\$2\\\" \\$LDFLAGS \\$LDLIBS -lm -pthread\"; "
           "v=$($cc --version 2>/dev/null | head -n 1); "
           "exec \"$d/host\" \"$d\" " + token_ + (cpp_ ? " cpp " : " c ") + "\"${v:-$cc}\"";
    return out;
}

// The namespaces shut, and what is loaded and called: `does` in the last.
std::string NativeTalk::closed(const std::vector<Piece>& all, u64 own, const std::string& before, const std::string& does) {
    std::vector<u64> layers;
    for (const Piece& p : all)
        if (!p.item.include && (layers.empty() || layers.back() != p.layer)) layers.push_back(p.layer);
    if (own && (layers.empty() || layers.back() != own)) layers.push_back(own);
    std::string out = std::string(layers.size(), '}') + "\nextern \"C\" int blit_cell_run() { " + before;
    for (const u64 l : layers) out += "::" + layer(l);
    return out + does + " }\n";
}

// The pieces of a C++ file: each cell's in its namespace, inside that of
// the one before it, all left open ("}" for each is the caller's).
std::string NativeTalk::layered(const std::vector<Piece>& all, u64 own) {
    std::string out;
    std::vector<u64> layers;
    std::map<std::string, u64> latest;  // (a name, and the layer it is found in)
    std::string used;                   // (the cells' "using namespace")
    int outsides = 0;
    const auto path = [&](u64 to) {
        std::string s;
        for (const u64 l : layers) {
            s += "::" + layer(l);
            if (l == to) break;
        }
        return s;
    };
    const auto open = [&](u64 l) {
        if (!layers.empty() && layers.back() == l) return;
        layers.push_back(l);
        out += std::string(kOwn) + "namespace " + layer(l) + " {";
    };
    for (const Piece& p : all) {
        if (p.item.include) continue;
        open(p.layer);
        if (!p.item.outside) {
            out += p.text;
            for (const std::string& n : p.item.names)
                if (p.item.kind != CellItem::kDirective) latest[n] = p.layer;
            if (p.item.kind == CellItem::kOther && p.text.find("using") != std::string::npos && p.item.names.empty()) used += p.text;
            continue;
        }
        // What stands in no namespace finds the cells' names it has.
        const std::string names = "blit_out" + std::to_string(++outsides);
        std::set<std::string> said;
        out += std::string(kOwn) + std::string(layers.size(), '}') + "namespace " + names + " {" + used + kOwn;
        for (const std::string& w : cell_words(p.source))
            if (const auto it = latest.find(w); it != latest.end() && said.insert(w).second) out += "using " + path(it->second) + "::" + w + ";";
        out += "} using namespace " + names + ";" + p.text + kOwn;
        for (const u64 l : layers) out += "namespace " + layer(l) + " { ";
    }
    if (own) open(own);
    out += std::string(kOwn);
    return out;
}

std::string NativeTalk::cpp_source(u64 cell, std::string_view code, const std::vector<CellItem>& items) {
    // A cell's #includes, and the directives before them, stand outside the
    // namespaces, before the rest of it.
    size_t top = 0;
    for (size_t k = 0; k < items.size(); ++k)
        if (items[k].include) top = k + 1;
    const u64 own = ++layer_;
    next_ = kept_;
    std::string rest;
    bool main = false;
    std::vector<Piece> mine;
    size_t last_made = 0;  // (past the last item that is no statement: those after it run once all is loaded)
    for (size_t k = 0; k < items.size(); ++k)
        if (items[k].kind != CellItem::kStatement && items[k].kind != CellItem::kValue) last_made = k + 1;
    int parts = 0;
    bool shows = false;
    for (size_t k = 0; k < items.size(); ++k) {
        CellItem i = items[k];
        Piece p;
        p.cell = cell, p.layer = own;
        std::string text = text_of(code, i);
        p.source = text;
        switch (i.kind) {
            case CellItem::kStatement:
                if (k >= last_made) rest += placed(cell, code, i);
                else mine.push_back({cell, own, i, std::string(kOwn) + "static const int blit_part" + std::to_string(++parts) + " = ([] {" + placed(cell, code, i) + kOwn + "}(), 0);\n", "part"});
                continue;
            case CellItem::kValue:
                shows = true;
                rest += "::blit_cells::Shower{}, (" + placed(cell, code, i) + ");\n";
                continue;
            case CellItem::kDirective:
                i.include = k < top;
                p.text = placed(cell, code, i);
                break;
            case CellItem::kVariable:
            case CellItem::kFunction:
            case CellItem::kPrototype: {
                if (i.kind == CellItem::kFunction && i.names == std::vector<std::string>{"main"}) {  // (a program's own: called once the rest has run)
                    main = true;
                    p.text = main_of(own, placed(cell, code, i, text));
                    p.item = std::move(i);
                    mine.push_back(std::move(p));
                    continue;
                }
                const size_t before = i.decl - std::min(i.decl, i.from);
                const bool outside_class = i.kind == CellItem::kFunction && i.names.empty();
                if (i.kind != CellItem::kVariable || !has_word(std::string_view(text).substr(0, before), "extern")) {
                    blank_word(&text, "static", before);
                    if (!has_word(std::string_view(text).substr(0, before), "inline") && !outside_class) p.text = std::string(kOwn) + "inline";
                }
                std::string start = i.start;
                if (!start.empty() && start.ends_with("  ")) start += layer(own) + "_type" + std::to_string(k - 1) + " ";
                blank_word(&start, "static", start.size());
                p.text += (start.empty() ? "" : "\n" + start) + placed(cell, code, i, text);
                break;
            }
            case CellItem::kBinding: {
                // What it takes apart is a variable; its names, in each file, are of that.
                const std::string whole = "blit_whole" + std::to_string(k);
                std::string before(code.substr(i.from, i.decl - i.from));
                blank_word(&before, "static", before.size());
                p.text = std::string(kOwn) + "inline" + placed(cell, code, i, before + whole + " " + std::string(code.substr(i.body, i.to - i.body))) + kOwn + "[[maybe_unused]] static auto& " +
                         std::string(code.substr(i.decl, i.body - i.decl)).substr(code.substr(i.decl, i.body - i.decl).find('[')) + " = " + whole + ";\n";
                break;
            }
            case CellItem::kType:
                if (i.names.empty() && !text.starts_with("typedef") && !text.ends_with(';')) name_type(&text, layer(own) + "_type" + std::to_string(k));
                if (!text.ends_with(';')) text += ";";
                p.text = placed(cell, code, i, text);
                break;
            case CellItem::kOther: p.text = placed(cell, code, i); break;
        }
        p.item = std::move(i);
        next_.push_back(p);
        mine.push_back(std::move(p));
    }
    std::string out = shows ? "#define BLIT_CELL_SHOW 1\n#include \"blit_cellshow.hpp\"\n" : "#include \"blit_cellshow.hpp\"\n";
    std::vector<Piece> all = kept_;
    all.insert(all.end(), mine.begin(), mine.end());
    for (const Piece& p : all)
        if (p.item.include) out += p.text;
    out += layered(all, own) + "static int blit_rest() {\n[&] {" + rest + kOwn + "}();\n";
    out += main ? "const int status = ::blit_cells::program(&blit_main" + std::to_string(own) + ");\n" : std::string("const int status = 0;\n");
    out += "#if defined(_GLIBCXX_IOSTREAM) || defined(_LIBCPP_IOSTREAM)\nstd::cout.flush();\n#endif\nreturn status;\n}\n";
    return out + closed(all, own, "return ", "::blit_rest();");
}

std::string NativeTalk::c_source(u64 cell, std::string_view code, const std::vector<CellItem>& items) {
    const u64 own = ++layer_;
    next_.clear();
    next_stale_ = stale_;
    // What of the earlier cells a name of this one takes the place of; and
    // what was made with a type (a macro) that is another now.
    std::set<std::string> gone;             // (defined again)
    std::map<std::string, std::string> by;  // (another now: whatever has it in it goes too; the name it goes by)
    std::map<std::string, std::string> had;
    for (const Piece& p : kept_)
        for (const std::string& n : p.item.names) had[n] = p.source;
    for (const CellItem& i : items)
        for (const std::string& n : i.names) {
            if (i.kind == CellItem::kStatement) continue;
            gone.insert(n);
            next_stale_.erase(n);
            if (const auto was = had.find(n); was != had.end() && (i.kind == CellItem::kType || i.kind == CellItem::kDirective) && was->second != text_of(code, i)) by[n] = n;
        }
    for (const Piece& p : kept_) {
        if (std::ranges::any_of(p.item.names, [&](const std::string& n) { return gone.contains(n); })) continue;
        std::string with;
        if (!by.empty())
            for (const std::string& w : cell_words(p.source))
                if (const auto it = by.find(w); it != by.end()) with = it->second;
        if (with.empty()) {
            next_.push_back(p);
            continue;
        }
        for (const std::string& n : p.item.names) next_stale_[n] = with, by[n] = with;
    }
    std::string defs, body;  // what stands at the top; what runs
    bool main = false;
    const auto alias = [&](const std::string& n) { return "\n#pragma redefine_extname " + n + " " + layer(own) + "_" + n + "\n"; };
    for (size_t k = 0; k < items.size(); ++k) {
        const CellItem& i = items[k];
        Piece p;
        p.cell = cell, p.layer = own, p.item = i;
        std::string text = text_of(code, i);
        p.source = text;
        switch (i.kind) {
            case CellItem::kStatement: body += placed(cell, code, i); continue;
            case CellItem::kValue: {
                // (It may give nothing: a call to a void function.)
                const std::string it = "(" + placed(cell, code, i) + ")";
                body += "\n{\nenum { blit_nothing = __builtin_types_compatible_p(__typeof__" + it + ", void) };\n__auto_type blit_v = __builtin_choose_expr(blit_nothing, ((void)" + it + ", 0), " + it +
                        kOwn + ");\nif (!blit_nothing) blit_show(blit_v);\n}\n";
                continue;
            }
            case CellItem::kDirective:
            case CellItem::kPrototype:
            case CellItem::kOther:
            case CellItem::kBinding: p.text = placed(cell, code, i); defs += p.text; break;
            case CellItem::kType:
                if (i.names.empty() && !text.starts_with("typedef") && !text.ends_with(';')) name_type(&text, layer(own) + "_type" + std::to_string(k));
                if (!text.ends_with(';')) text += ";";
                p.text = placed(cell, code, i, text);
                defs += p.text;
                break;
            case CellItem::kFunction: {
                const size_t before = i.decl - i.from;
                blank_word(&text, "static", before), blank_word(&text, "inline", before);
                std::string names;
                if (!i.names.empty() && i.names[0] == "main") {  // (a program's own: called once the rest has run)
                    main = true;
                    defs += main_of(own, placed(cell, code, i, text));
                    continue;
                }
                for (const std::string& n : i.names) names += alias(n);
                p.text = names + placed(cell, code, i, text.substr(0, i.body - i.from) + ";");
                defs += p.text + placed(cell, code, i, text);  // (GCC gives a definition the name only if it was declared before)
                break;
            }
            case CellItem::kVariable: {
                std::string of = i.start.empty() ? std::string(code.substr(i.from, i.decl - i.from)) : i.start;
                if (!i.start.empty() && i.start.ends_with("  ")) of += layer(own) + "_type" + std::to_string(k - 1) + " ";
                for (const char* w : {"static", "register", "extern", "inline"}) blank_word(&of, w, of.size());
                const bool only_named = i.start.empty() && has_word(code.substr(i.from, i.decl - i.from), "extern") && std::ranges::none_of(i.variables, [](const CellName& n) { return n.how != 0; });
                if (only_named) {
                    p.text = placed(cell, code, i);
                    defs += p.text;
                    break;
                }
                for (const CellName& n : i.variables) {
                    const std::string decl(code.substr(n.from, (n.how ? std::min(n.to, n.init) : n.to) - n.from));
                    std::string shape = decl;  // (without what is given it, and its =)
                    if (n.how == '=')
                        if (const size_t eq = shape.rfind('='); eq != std::string::npos) shape.resize(eq);
                    const std::string given(code.substr(n.init, n.init_to - n.init));
                    const std::string before = shape.substr(0, n.name_from - n.from), after = shape.substr(n.name_to - n.from);
                    CellItem at = i;
                    at.from = n.from;
                    at.line = i.line + static_cast<u32>(std::ranges::count(code.substr(i.from, n.from - i.from), '\n'));
                    std::string type = of;
                    if (!n.pointer) blank_word(&type, "const", type.size());  // (a constant is given its value as the others are, once it can be worked out)
                    const std::string names = alias(n.name);
                    if (n.open) {
                        // int a[] = {1, 2}: as many as it is given, which are constants.
                        defs += names + placed(cell, code, at, of + shape + " = " + given + ";");
                        const std::string all = given.starts_with('{') ? given : "{" + given + "}";
                        p.text += names + placed(cell, code, at, "extern __typeof__((" + of + before + after + ")" + all + ") " + n.name + ";");
                        continue;
                    }
                    defs += names + placed(cell, code, at, type + shape + ";");
                    p.text += names + placed(cell, code, at, "extern " + type + shape + ";");
                    if (n.how) body += "\n{ void* const blit_to = (void*)&" + n.name + "; {" + placed(cell, code, at, type + shape + "= " + given + ";") + "__builtin_memcpy(blit_to, (const void*)&" + n.name + ", sizeof " + n.name + "); }\n}\n";
                }
                break;
            }
        }
        next_.push_back(std::move(p));
    }
    std::string out;
    for (const Piece& p : next_)
        if (p.layer != own) out += p.text;
    out += defs + kOwn + "#include \"blit_cellshow.h\"\nint blit_cell_run(void) {\n" + body + kOwn;
    if (main)
        out += "return _Generic(&blit_main" + std::to_string(own) + ", int (*)(int, char**): ((int (*)(int, char**))(void*)blit_main" + std::to_string(own) +
               ")(1, (char*[]){(char*)\"cell\", 0}), default: ((int (*)(void))(void*)blit_main" + std::to_string(own) + ")());\n";
    else
        out += "return 0;\n";
    return out + "}\n";
}

std::string NativeTalk::source(u64 cell, std::string_view code) {
    const std::vector<CellItem> items = cell_split(code, cpp_);
    running_ = true;
    return cpp_ ? cpp_source(cell, code, items) : c_source(cell, code, items);
}

// Those for later: each made as if the ones before it had ended well,
// without which it is not sent.
std::vector<std::pair<std::string, u64>> NativeTalk::bodies(const std::vector<Later>& cells) const {
    std::vector<std::pair<std::string, u64>> out;
    NativeTalk then(*this);
    for (const Later& c : cells) {
        if (then.running_) then.kept_ = then.next_, then.stale_ = then.next_stale_;
        std::string s = then.source(c.cell, c.code);
        out.emplace_back(std::move(s), then.layer_);
    }
    return out;
}

// One that another blit sent, or that was sent with none: it is made
// again, for what it leaves the cells after it.
void NativeTalk::sent_before(u64 cell, std::string_view code, u64 more) {
    layer_ = more - std::min<u64>(more, 1);
    (void)source(cell, code);
}

// What a compiler says, in the cells' own words: without the namespaces and
// names they are given, and without warnings of cells that ran before.
std::string NativeTalk::plain(u64 cell, std::string_view said) {
    std::string out;
    bool other = false;       // (a warning of another cell, or an error said before: to the next message)
    std::string_view within;  // (GCC's "In function 'f':", said once something is said of it)
    std::set<std::string_view> errors;
    for (const std::string_view line : str_split(said, '\n')) {
        const auto has = [&](std::string_view w) { return line.find(w) != std::string_view::npos; };
        if (line.starts_with("In file included from ") || line.starts_with("                 from ") || has("each undeclared identifier is reported only once") || has(" At global scope:") || has("'blit_cell_run'") || has("'int blit_rest()'") ||
            (line.ends_with(" generated.") && std::isdigit(static_cast<unsigned char>(line[0]))))
            continue;
        const bool ours = line.starts_with("Cell In[");
        if (ours || line.starts_with("blit:")) {
            if (!has(", line ") && ours) {
                within = line.ends_with(": In lambda function:") ? std::string_view() : line;  // (the cell's own statements are in one)
                other = true;
                continue;
            }
            const bool here = ours && std::strtoull(std::string(line.substr(8, 20)).c_str(), nullptr, 10) == cell;
            if (has(": error: ")) other = !errors.insert(line).second || (!ours && errors.size() > 1);  // (what blit wrote is wrong once something of the cell's is)
            else if (!has(": note: ")) other = !here || !has(": warning: ");
            if (!other && !within.empty()) out.append(std::exchange(within, {})), out += '\n';
        }
        if (!other) out.append(line), out += '\n';
    }
    while (out.ends_with('\n')) out.pop_back();
    return own_names(out);
}

std::string NativeTalk::warned(u64 cell, std::string text) {
    std::string out = plain(cell, text);
    return out.empty() ? out : out + "\n";
}

void NativeTalk::ended(Said* s) {
    if (s->kind == Said::kReady) {  // ("g++ (Ubuntu 15.2.0-4ubuntu4) 15.2.0": who built it left out)
        const size_t from = s->text.find(" ("), to = s->text.find(')', from == std::string::npos ? 0 : from);
        if (from != std::string::npos && to != std::string::npos) s->text.erase(from, to + 1 - from);
        return;
    }
    if (s->kind == Said::kVariables) {
        s->text = plain_types(own_names(s->text));
        return;
    }
    running_ = false;
    s->error = plain_types(plain(s->cell, s->error));
    if (s->status == 1000) {
        s->status = 0;
        s->error = "it ended its program with exit(): what it made is gone, the cells before it are as they were";
        return;
    }
    if (!s->status) {
        kept_ = std::move(next_);
        stale_ = std::move(next_stale_);
        return;
    }
    if (!cpp_)
        for (const auto& [name, with] : next_stale_)
            if (s->error.find("'" + name + "'") != std::string::npos || s->error.find("\xE2\x80\x98" + name + "\xE2\x80\x99") != std::string::npos)
                s->error += "\n" + name + " was made with the " + with + " there was before: run its cell again";
    if (s->error.empty() && s->status == 128 + SIGINT) s->error = "interrupted";
    if (s->error.empty() && s->status > 128 && s->status < 160)
        if (const char* const how = ::strsignal(s->status - 128)) s->error = std::string(how) + ": what the cell made is gone, the cells before it are as they were";
}

std::string NativeTalk::look_source() const {
    std::string out, body;
    std::set<std::string> seen;
    for (size_t k = kept_.size(); k-- > 0;) {  // (the latest of each name)
        const CellItem& i = kept_[k].item;
        if (i.kind != CellItem::kVariable && i.kind != CellItem::kBinding) {
            seen.insert(i.names.begin(), i.names.end());
            continue;
        }
        for (size_t v = i.names.size(); v-- > 0;) {
            const std::string& n = i.names[v];
            if (!seen.insert(n).second) continue;
            if (cpp_) {
                body.insert(0, "::blit_cells::variable(\"" + n + "\", " + n + ");\n");
                continue;
            }
            if (v >= i.variables.size()) continue;
            const CellName& var = i.variables[v];
            const std::string& s = kept_[k].source;
            std::string type = i.start.empty() ? s.substr(0, i.decl - i.from) : i.start;
            for (const char* w : {"static", "register", "extern", "inline"}) blank_word(&type, w, type.size());
            const u32 end = (var.how ? std::min(var.init, var.to) : var.to) - i.from;
            type += s.substr(var.from - i.from, var.name_from - var.from) + s.substr(var.name_to - i.from, end - (var.name_to - i.from));
            if (var.how == '=' && type.find('=') != std::string::npos) type.resize(type.rfind('='));
            std::string said;
            for (const char c : type)
                if (!std::isspace(static_cast<unsigned char>(c))) said += c;
                else if (!said.empty() && said.back() != ' ') said += ' ';
            while (said.ends_with(' ')) said.pop_back();
            std::string one = "fputs(" + std::string("\"") + n + "\\x1f\" ";
            std::string quoted;
            for (const char c : said) quoted += c == '"' || c == '\\' ? std::string("\\") + c : std::string(1, c);
            one += "\"" + quoted + "\" \"\\x1f\", stdout);\n";
            if (var.array && var.dims == 1 && s.substr(var.from - i.from, var.name_from - var.from).find('(') == std::string::npos)
                one += "{ const unsigned long n = sizeof " + n + " / sizeof " + n + "[0]; printf(\"%lu\\x1f{\", n); for (unsigned long k = 0; k < n && k < 100; ++k) { if (k) fputs(\", \", stdout); blit_say(" + n +
                       "[k]); } fputs(n > 100 ? \", ...}\" : \"}\", stdout); }\n";
            else if (var.array)
                one += "printf(\"%lu\\x1f\", (unsigned long)(sizeof " + n + " / sizeof " + n + "[0]));\n";
            else
                one += "fputs(\"\\x1f\", stdout); blit_say(" + n + ");\n";
            body.insert(0, one + "putchar(0x1d);\n");
        }
    }
    if (cpp_) {
        out = "#define BLIT_CELL_SHOW 1\n#include \"blit_cellshow.hpp\"\n";
        for (const Piece& p : kept_)
            if (p.item.include) out += p.text;
        out += layered(kept_, 0) + "static void blit_look() {\n" + body + "}\n";
        return out + closed(kept_, 0, "", "::blit_look(); return 0;");
    }
    for (const Piece& p : kept_) out += p.text;
    return out + kOwn + "#include \"blit_cellshow.h\"\nint blit_cell_run(void) {\n" + body + "return 0;\n}\n";
}

std::string NativeTalk::variables(u64 id) { return asked({Asked::kVars, id}, look_source()); }

}  // namespace blit
