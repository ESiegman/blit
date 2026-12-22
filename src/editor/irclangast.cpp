// Clang's syntax tree (ir.hpp's adapter): what clang -Xclang -ast-dump
// writes, a node a line behind its |- and `-. What the headers declare is
// left out, and the addresses: a node others name (a variable, by each use
// of it) has a number in place of its own. Clang writes a place only by what
// changed since the one before it (<col:5, line:9:1>), so every line is
// read for them, those left out too, and names where a token starts, so a
// node's last one is looked up in the source.
#include <algorithm>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "ir.hpp"
#include "syntaxtree.hpp"

namespace blit {
namespace {

constexpr u32 kNone = SourceCode::kNone;

bool digit(char c) { return c >= '0' && c <= '9'; }

// The places as they are written, each from the one before.
class Places {
public:
    Places(std::string_view source, const SourceCode& code) : source_(source), code_(code) {}
    // The place at `at` of a line, moved past; false: there is none there.
    // `offset`: where it is in the source (kNone: another file, or nowhere).
    bool read(std::string_view l, size_t* at, u32* offset) {
        *offset = kNone;
        std::string_view s = l.substr(std::min(*at, l.size()));
        if (s.starts_with("<invalid sloc>")) return *at += 14, true;
        size_t i = 0;
        u32 line = 0, col = 0;
        if (s.starts_with("col:")) {
            i = 4;
            if (!number(s, &i, &col)) return false;
        } else if (s.starts_with("line:")) {
            i = 5;
            if (!number(s, &i, &line) || i >= s.size() || s[i++] != ':' || !number(s, &i, &col)) return false;
            line_ = line;
        } else {
            // (A file's name, which can have a colon in it, then :LINE:COLUMN.)
            size_t end = 0;
            for (size_t colon = s.find(':'); colon != std::string_view::npos && !end; colon = s.find(':', colon + 1)) {
                i = colon + 1;
                if (number(s, &i, &line) && i < s.size() && s[i] == ':' && number(s, &++i, &col)) end = colon;
            }
            if (!end || s.substr(0, end).find_first_of("'\"") != std::string_view::npos) return false;
            here_ = same_source(s.substr(0, end), source_);
            line_ = line;
        }
        *at += i;
        if (here_) *offset = code_.offset(line_, col);
        return true;
    }

private:
    static bool number(std::string_view s, size_t* i, u32* v) {
        const size_t from = *i;
        for (*v = 0; *i < s.size() && digit(s[*i]) && *i < from + 9; ++*i) *v = *v * 10 + static_cast<u32>(s[*i] - '0');
        return *i > from;
    }
    std::string_view source_;
    const SourceCode& code_;
    bool here_ = false;
    u32 line_ = 0;
};

struct Read {
    u32 depth = 0;
    std::string_view kind, before, rest;  // (its line's words before its places, "prev 0x55", and after them)
    std::string_view id;             // its own address, where it is a node with a place
    u32 begin = kNone, end = kNone, name = kNone;
};

// A string or a type in a line, from its quote: past it. (Not looked in for addresses.)
size_t past_quoted(std::string_view l, size_t i) {
    const char q = l[i++];
    while (i < l.size() && l[i] != q) i += l[i] == '\\' && q == '"' ? 2 : 1;
    return std::min(i + 1, l.size());
}
size_t address_length(std::string_view l, size_t i) {
    if (l.compare(i, 2, "0x") != 0 || (i > 0 && l[i - 1] != ' ' && l[i - 1] != '(')) return 0;
    size_t n = 2;
    while (i + n < l.size() && (digit(l[i + n]) || (l[i + n] >= 'a' && l[i + n] <= 'f'))) ++n;
    return n > 4 && (i + n == l.size() || !(l[i + n] == '.' || l[i + n] == '_')) ? n : 0;
}
// Each address in a line's rest, and the text between them.
template <class Text, class Address>
void each_address(std::string_view l, Text text, Address address) {
    size_t from = 0;
    for (size_t i = 0; i < l.size();) {
        if (l[i] == '"' || l[i] == '\'') {
            i = past_quoted(l, i);
        } else if (const size_t n = address_length(l, i)) {
            text(l.substr(from, i - from));
            address(l.substr(i, n));
            from = i += n;
        } else {
            ++i;
        }
    }
    text(l.substr(std::min(from, l.size())));
}

size_t line_start(std::string_view text, u32 at) { return at ? text.rfind('\n', at - 1) + 1 : 0; }  // (npos + 1: 0)
bool in_directive(std::string_view text, u32 at) {
    const size_t first = text.find_first_not_of(" \t", line_start(text, at));
    return first < at && text[first] == '#';
}

IrShown clang_tree(std::string_view output, std::string_view source, std::string_view text, bool debug) {
    const SourceCode code(text);
    Places places(source, code);
    std::vector<Read> all;
    size_t top = 0;  // (where the declaration being read starts in `all`, and whether it is of this file)
    bool here = false;
    auto top_done = [&] {
        if (!here) all.resize(top);
        top = all.size();
        here = false;
    };
    for (size_t at = 0; at < output.size();) {
        const size_t nl = std::min(output.find('\n', at), output.size());
        std::string_view l = output.substr(at, nl - at);
        at = nl + 1;
        if (l.ends_with('\r')) l.remove_suffix(1);
        size_t i = 0;
        for (std::string_view two; two = l.substr(std::min(i, l.size()), 2), two == "| " || two == "|-" || two == "`-" || two == "  ";) i += 2;
        if (!i) continue;  // (the file's own node, which every other is under)
        Read r;
        r.depth = static_cast<u32>(i / 2 - 1);
        if (!r.depth) top_done();
        size_t to = std::min(l.find(' ', i), l.size());
        if (l.compare(i, 3, "<<<") == 0) to = l.size();  // (<<<NULL>>>, a part that is not there)
        r.kind = l.substr(i, to - i);
        i = std::min(to + 1, l.size());
        const size_t n = address_length(l, i);
        size_t more = i + n;  // (past the declarations it continues: parent 0x55 prev 0x66)
        for (const std::string_view w : {" parent ", " prev "})
            if (const size_t a = l.compare(more, w.size(), w) == 0 ? address_length(l, more + w.size()) : 0) more += w.size() + a;
        if (n && l.compare(more, 2, " <") == 0) {
            const std::string_view id = l.substr(i, n);
            size_t p = more + 2;
            if (places.read(l, &p, &r.begin)) {
                r.end = r.begin;
                if (l.compare(p, 2, ", ") == 0) places.read(l, &(p += 2), &r.end);
                if (p < l.size() && l[p] == '>') ++p;
                // (A declaration's name is a place of its own, after the two.)
                if (size_t q = p + 1; p < l.size() && l[p] == ' ' && places.read(l, &q, &r.name)) p = q;
                r.id = id;
                r.before = l.substr(i + n, more - i - n);
                i = p;
            }
        }
        r.rest = l.substr(std::min(i, l.size()));
        // (By its own places: a header's namespace has templates in it made with this file's lambdas.)
        if (!r.depth) here = r.begin != kNone || r.end != kNone || r.name != kNone;
        all.push_back(r);
    }
    top_done();

    // The nodes that others name, numbered in the order they come in.
    std::unordered_map<std::string_view, u32> ids;
    for (const Read& r : all)
        if (!r.id.empty()) ids.emplace(r.id, 0);
    for (const Read& r : all)
        for (const std::string_view part : {r.before, r.rest})
            each_address(part, [](std::string_view) {}, [&](std::string_view a) {
                if (const auto it = ids.find(a); it != ids.end()) it->second = 1;
            });
    u32 numbered = 0;
    for (const Read& r : all)
        if (const auto it = ids.find(r.id); it != ids.end() && it->second) it->second = ++numbered;

    std::vector<SyntaxNode> nodes;
    std::vector<std::pair<u32, u32>> above;  // (the piece of the source each depth above is within)
    for (const Read& r : all) {
        SyntaxNode n;
        n.depth = r.depth;
        n.text = std::string(r.kind);
        const auto own = ids.find(r.id);
        if (own != ids.end() && own->second) n.text += " #" + std::to_string(own->second);
        std::string rest;
        auto known = [&](std::string_view a) {
            const auto it = ids.find(a);
            return it == ids.end() ? 0u : it->second;
        };
        // (What it continues, where that is in this file too.)
        if (const size_t a = r.before.rfind("0x"); a != std::string_view::npos && known(r.before.substr(a))) rest = "prev #" + std::to_string(known(r.before.substr(a)));
        each_address(r.rest, [&rest](std::string_view t) {
            if (rest.ends_with(' ') && t.starts_with(' ')) t.remove_prefix(1);
            rest += t;
        }, [&](std::string_view a) {
            if (known(a)) rest += "#" + std::to_string(known(a));
        });
        const size_t from = rest.find_first_not_of(' ');
        if (from != std::string::npos) {
            // (A line that starts with the node it names, "Function 0x55 'f'", is not that node: a colon says so.)
            if (rest[from] == '#') n.text += ':';
            n.text += " " + rest.substr(from);
        }
        while (n.text.ends_with(' ')) n.text.pop_back();

        // Its piece of the source. A macro's text is placed where the macro is
        // defined: a node that starts in this file and ends in one goes on to its
        // statement's end, and one that lies outside its parent has its parent's.
        above.resize(std::min<size_t>(above.size(), r.depth));
        const std::pair<u32, u32> in = above.empty() ? std::pair{0u, static_cast<u32>(text.size())} : above.back();
        u32 begin = r.begin != kNone ? r.begin : !r.depth ? r.name : kNone;
        // (EXPORT int f(), with the macro defined in this file: from the line its name is on.)
        if (begin != kNone && r.name != kNone && r.name > begin && in_directive(text, begin)) begin = code.tokens()[code.token_from(static_cast<u32>(line_start(text, r.name)))].at;
        if (begin != kNone) {
            n.from = begin;
            n.to = r.end != kNone && r.end >= begin ? code.end_of(r.end) : std::min(code.statement_end(begin), in.second);
            if (n.from < in.first || n.to > in.second) n.from = n.to = kNone;
        }
        above.resize(r.depth, in);
        above.push_back(n.placed() ? std::pair{n.from, n.to} : in);
        nodes.push_back(std::move(n));
    }
    return syntax_tree_shown(nodes, code, debug);
}

// What the outline has of it: functions, types and variables.
u8 clang_symbol(std::string_view kind) {
    if (kind == "FunctionDecl" || kind == "ObjCMethodDecl" || kind == "CXXDeductionGuideDecl") return 12;
    if (kind == "CXXMethodDecl" || kind == "CXXConversionDecl") return 6;
    if (kind == "CXXConstructorDecl" || kind == "CXXDestructorDecl") return 9;
    if (kind == "NamespaceDecl") return 3;
    if (kind == "EnumDecl") return 10;
    return 0;
}

std::vector<std::vector<std::string>> clang_compilers(const std::vector<std::string>& command) {
    std::vector<std::string> c{!command.empty() && compiler_name(command[0]).cxx ? "clang++" : "clang"};
    if (const std::string target = compile_target(command); !target.empty()) c.push_back("--target=" + target);
    return {c};
}

}  // namespace

BLIT_IR(clang_ast, 300, {
    .lang = "clang-ast",
    .name = "Clang syntax tree",
    .forms = {"Clang syntax tree"},
    .maker = "clang",
    .is_file = [](std::string_view) { return false; },
    .read = [](std::string_view text, IrReader& out) { syntax_tree_read(text, out, clang_symbol); },
    .tree = clang_tree,
    .makes = [](std::string_view version) { return version.find("clang") != std::string_view::npos; },
    .compilers = clang_compilers,
    .command = [](std::vector<std::string> command, size_t) {
        const std::vector<std::string> with{"-fsyntax-only", "-fno-color-diagnostics", "-Xclang", "-ast-dump"};
        command.insert(command.begin() + 1, with.begin(), with.end());
        return command;
    },
})

}  // namespace blit
