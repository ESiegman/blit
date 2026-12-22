// LLVM IR (ir.hpp's adapter): a .ll file, or what Clang makes of a file with
// -S -emit-llvm. The sigils say what each name is: @ a global or a function,
// % a function's value or block (outside one, a type), ! metadata, # a set
// of attributes, $ a comdat, ^ a module summary's entry.
#include <algorithm>
#include <charconv>
#include <optional>
#include <unordered_map>
#include <unordered_set>

#include "ir.hpp"
#include "ircompilers.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

bool digit(char c) { return c >= '0' && c <= '9'; }
bool alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool word_char(char c) { return alpha(c) || digit(c) || c == '.'; }
bool name_char(char c) { return word_char(c) || c == '$' || c == '-' || c == '\\'; }
std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

// The end of a quoted string that starts at `at` (a quote inside is \22).
size_t quoted_end(std::string_view l, size_t at) {
    const size_t q = l.find('"', at + 1);
    return q == std::string_view::npos ? l.size() : q + 1;
}

// The end of the name after a sigil at `at` (at + 1: there is none).
size_t sigil_end(std::string_view l, size_t at) {
    size_t i = at + 1;
    if (i < l.size() && l[i] == '"' && l[at] != '!') return quoted_end(l, i);
    if (l[at] == '#' || l[at] == '^') {
        while (i < l.size() && digit(l[i])) ++i;
        return i;
    }
    if (i < l.size() && digit(l[i])) {  // (%7, !12: a number, and what follows is not its)
        while (i < l.size() && digit(l[i])) ++i;
        if (l[at] != '%' && l[at] != '@') return i;
        if (i >= l.size() || !name_char(l[i])) return i;
    }
    while (i < l.size() && name_char(l[i])) ++i;
    return i;
}

IrInk word_ink(std::string_view w) {
    static const std::unordered_set<std::string_view> types{"void", "half", "bfloat", "float", "double", "fp128", "x86_fp80", "ppc_fp128", "x86_amx", "x86_mmx", "label", "metadata", "token", "ptr", "opaque", "target", "vscale"};
    static const std::unordered_set<std::string_view> constants{"true", "false", "null", "none", "undef", "poison", "zeroinitializer"};
    if (types.contains(w)) return IrInk::kType;
    if (w.size() > 1 && w[0] == 'i' && std::ranges::all_of(w.substr(1), digit)) return IrInk::kType;
    if (constants.contains(w)) return IrInk::kConstant;
    if (w == "to" || w == "x" || w == "unwind" || w == "type") return IrInk::kKeyword;
    return IrInk::kAttribute;
}

// A name as people read it: without the quotes of one that has odd characters.
std::string_view plain_name(std::string_view name) { return name.size() > 1 && name.front() == '"' && name.back() == '"' ? name.substr(1, name.size() - 2) : name; }

// When the way to a block a line names ("label %7", the % at `at`, the name's
// end at `end`) is taken: by a branch's condition, a switch's value, or what
// an invoke says of it.
std::string_view way_when(std::string_view l, size_t at, size_t end) {
    const std::string_view before = trim(l.substr(0, at - 6)), t = trim(l);
    if (before.ends_with("unwind")) return "unwind";
    if (t.starts_with("switch ")) return "default";
    if (t.starts_with("br i1 ")) return l.substr(end).starts_with(", label ") ? "true" : "false";
    // ("    i32 3, label %case": a row of a switch's.)
    if (const size_t type = before.find(' '); before.ends_with(',') && before.starts_with('i') && type != std::string_view::npos && std::ranges::all_of(before.substr(1, type - 1), digit)) return before.substr(type + 1, before.size() - type - 2);
    return {};
}

struct Line {
    size_t at = 0;            // where it starts in the text
    std::string_view s;
    bool in_function = false;
    size_t params = 0;        // a define's: where its parameters' bracket opens (0: not one)
};

// One line's words and names: each in its colour and noted.
void read_words(const Line& ln, IrReader& out, bool first_is_keyword, u32* unnamed) {
    const std::string_view l = ln.s;
    size_t i = 0;
    bool opcode = first_is_keyword;
    int depth = 0;  // (in a define's brackets)
    while (i < l.size()) {
        const char c = l[i];
        const size_t from = i;
        if (c == ' ' || c == '\t') {
            ++i;
        } else if (c == ';') {  // a comment, to the end of the line: the blocks "; preds = %4, %9" names are uses
            out.ink(ln.at + i, ln.at + l.size(), IrInk::kComment);
            if (ln.in_function && l.substr(i).starts_with("; preds = "))
                for (i = l.find('%', i); i != std::string_view::npos && i < l.size(); i = l.find('%', i)) {
                    const size_t end = sigil_end(l, i);
                    out.use(l.substr(i, end - i), ln.at + i, end - i);
                    i = end;
                }
            return;
        } else if (c == '"' || (c == 'c' && i + 1 < l.size() && l[i + 1] == '"') || (c == '!' && i + 1 < l.size() && l[i + 1] == '"')) {
            i = quoted_end(l, c == '"' ? i : i + 1);
            out.ink(ln.at + from, ln.at + i, IrInk::kString);
        } else if (c == '@' || c == '%' || c == '$' || c == '!' || c == '#' || c == '^') {
            const size_t end = sigil_end(l, i);
            i = std::max(end, i + 1);
            if (end == from + 1) {
                if (c == '#' && end < l.size() && alpha(l[end])) {  // (#dbg_value: a debug record)
                    while (i < l.size() && word_char(l[i])) ++i;
                    out.ink(ln.at + from, ln.at + i, IrInk::kComment);
                }
                continue;
            }
            const std::string_view name = l.substr(from, end - from);
            // (A node's kind: !DILocation(...), and what it is attached as: !dbg !7.)
            if (c == '!' && !digit(name[1])) {
                const bool node = end < l.size() && l[end] == '(';
                out.ink(ln.at + from, ln.at + end, node ? IrInk::kType : IrInk::kAttribute);
                if (from == 0) out.define(name, ln.at, name.size());
                continue;
            }
            const bool assigned = l.substr(end).starts_with(" = ") && trim(l.substr(0, from)).empty();
            bool def = assigned || (c == '#' && l.starts_with("attributes ") && from == 11);
            if (ln.params) {
                if (c == '@' && from < ln.params) def = true;  // (the function itself: read in the scope around it)
                if (c == '%' && from > ln.params) {
                    // (A parameter's name is the last word of it: %struct.P before it, or in sret(...), is a type.)
                    const std::string_view after = l.substr(end);
                    const size_t before = l.find_last_not_of(' ', from - 1);
                    def = depth == 1 && (after.starts_with(",") || after.starts_with(")")) && l[before] != '(' && l[before] != ',';
                    if (def && digit(name[1])) ++*unnamed;
                }
            }
            const bool type = c == '%' && !def && (!ln.in_function || name.starts_with("%struct.") || name.starts_with("%class.") || name.starts_with("%union.") || name.starts_with("%\"struct.") || name.starts_with("%\"class.") || name.starts_with("%\"union."));
            const bool called = c == '@' && (end < l.size() && l[end] == '(');
            const bool way = ln.in_function && c == '%' && l.substr(0, from).ends_with("label ");
            if (way) out.way(name, way_when(l, from, end));
            // (The compiler's own intrinsics are instructions in all but how they are written.)
            if (ln.in_function && called && !name.starts_with("@llvm.")) out.call(plain_name(name.substr(1)), ln.at + from);
            else if (ln.in_function && c == '%' && !type && end < l.size() && l[end] == '(') out.call({}, ln.at + from);
            out.ink(ln.at + from, ln.at + end, c == '!' || c == '#' || c == '$' || c == '^' ? IrInk::kAttribute : type || (c == '%' && !ln.in_function && !ln.params) ? IrInk::kType : called ? IrInk::kFunction : c == '@' ? IrInk::kGlobal
                                               : way ? IrInk::kLabel : IrInk::kValue);
            if (def && c == '@' && ln.params) out.define(name, ln.at + from, name.size(), 1);
            else if (def) out.define(name, ln.at + from, name.size());
            else out.use(name, ln.at + from, name.size());
        } else if (digit(c) || (c == '-' && i + 1 < l.size() && digit(l[i + 1]))) {
            ++i;
            while (i < l.size() && (word_char(l[i]) || ((l[i] == '+' || l[i] == '-') && l[i - 1] == 'e'))) ++i;
            out.ink(ln.at + from, ln.at + i, IrInk::kNumber);
        } else if (alpha(c)) {
            while (i < l.size() && word_char(l[i])) ++i;
            const std::string_view w = l.substr(from, i - from);
            // (An instruction's name; tail and its like go before a call's.)
            IrInk ink = word_ink(w);
            if (opcode) ink = IrInk::kKeyword, opcode = w == "tail" || w == "musttail" || w == "notail";
            // (A field of a metadata node: "line: 7".)
            else if (i < l.size() && l[i] == ':') ink = IrInk::kPlain;
            else if (!ln.in_function && (w == "global" || w == "constant" || w == "alias" || w == "ifunc" || w == "comdat")) ink = IrInk::kKeyword;
            if (ink != IrInk::kPlain) out.ink(ln.at + from, ln.at + i, ink);
        } else {
            if (ln.params && from >= ln.params) depth += c == '(' ? 1 : c == ')' ? -1 : 0;
            ++i;
        }
    }
}

// Where a function's name starts in a define or a declare ("": it has none).
size_t function_name(std::string_view l) {
    for (size_t i = 0; i < l.size(); ++i) {
        if (l[i] == '"') i = quoted_end(l, i) - 1;
        else if (l[i] == '@') return i;
    }
    return std::string_view::npos;
}

// The label a line starts with ("for.body:", "7:", "\"a b\":"): its length without the colon.
size_t label_length(std::string_view l) {
    if (l.empty()) return 0;
    size_t i = 0;
    if (l[0] == '"') i = quoted_end(l, 0);
    else
        while (i < l.size() && name_char(l[i])) ++i;
    return i && i < l.size() && l[i] == ':' ? i : 0;
}

void llvm_read(std::string_view text, IrReader& out) {
    size_t row = 0, at = 0;
    bool in = false;          // in a function
    size_t head_row = 0, head_at = 0, name_at = 0;
    std::string name;
    u32 unnamed = 0;          // its parameters with no name of their own (%0, %1...)
    bool first = false;       // its first line is still to come
    size_t block = 0;         // the row of the block's label the lines are in (0: none)
    size_t run = 0;           // the row metadata's (or attributes') lines started at
    char run_of = 0;
    auto run_end = [&](size_t next) {
        if (run_of && next - run > 2) out.fold(run, next - 1);
        run_of = 0;
    };
    size_t last_written = 0;  // the last row with something in it
    while (at < text.size()) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        Line ln{at, text.substr(at, nl - at), in, 0};
        const std::string_view l = ln.s;
        const char kind = !in && !l.empty() && (l[0] == '!' || l.starts_with("attributes #")) ? l[0] : 0;
        if (kind != run_of) {
            run_end(row);
            run = row, run_of = kind;
        }
        if (!in && l.starts_with("define ")) {
            const size_t n = function_name(l);
            if (n != std::string_view::npos) {
                const size_t end = sigil_end(l, n);
                ln.params = end;
                name = std::string(plain_name(l.substr(n + 1, end - n - 1)));
                name_at = at + n;
                out.function(name, at, name_at);
                head_row = row, head_at = at;
                unnamed = 0;
                out.open();
                in = first = true;
                block = 0;
                read_words(ln, out, true, &unnamed);
            }
        } else if (in && l.starts_with("}")) {
            if (block) out.fold(block, last_written);
            out.define_unwritten("%" + std::to_string(unnamed), head_at);
            out.close();
            if (row > head_row + 1) out.fold(head_row, row - 1);
            out.symbol(name, 12, head_at, at + 1, name_at);
            out.function_end(at);
            in = false;
        } else if (in) {
            const size_t label = label_length(l);
            if (first && !label && !trim(l).empty()) {
                // The first block, with no label: named by the number after the parameters'.
                out.define_unwritten("%" + std::to_string(unnamed), at);
                out.block("%" + std::to_string(unnamed), std::to_string(unnamed), at);
                first = false;
            }
            if (label) {
                first = false;
                if (block) out.fold(block, last_written);
                block = row;
                out.ink(at, at + label + 1, IrInk::kLabel);
                out.define("%" + std::string(l.substr(0, label)), at, label);
                out.block("%" + std::string(l.substr(0, label)), plain_name(l.substr(0, label)), at);
                ln.at += label + 1;
                ln.s.remove_prefix(label + 1);
                read_words(ln, out, false, &unnamed);
            } else {
                read_words(ln, out, l.starts_with("  ") && !l.starts_with("    "), &unnamed);
            }
        } else {
            if (l.starts_with("declare ")) {
                const size_t n = function_name(l);
                if (n != std::string_view::npos) {
                    const size_t end = sigil_end(l, n);
                    read_words({at, l.substr(0, n), false, 0}, out, true, &unnamed);
                    out.ink(at + n, at + end, IrInk::kFunction);
                    out.define(l.substr(n, end - n), at + n, end - n);
                    ln.at += end, ln.s.remove_prefix(end);
                }
                read_words(ln, out, false, &unnamed);
            } else {
                const size_t eq = l.empty() ? 0 : sigil_end(l, 0);
                if (!l.empty() && (l[0] == '@' || l[0] == '%') && l.substr(std::min(eq, l.size())).starts_with(" = ")) {
                    out.symbol(plain_name(l.substr(1, eq - 1)), l[0] == '@' ? 13 : 23, at, at + l.size(), at);
                }
                read_words(ln, out, true, &unnamed);
            }
        }
        if (!trim(l).empty()) last_written = row;
        at = nl + 1;
        ++row;
    }
    run_end(row);
    if (in) {  // (a function cut short)
        if (block) out.fold(block, last_written);
        out.fold(head_row, last_written);
        out.symbol(name, 12, head_at, text.size(), name_at);
    }
}

// ---------------------------------------------------------------- Clang's output beside the file

u32 number(std::string_view s) {
    u32 n = 0;
    std::from_chars(s.data(), s.data() + s.size(), n);
    return n;
}

// A field of a metadata node: "line: 7" is 7, "scope: !12" 12, as text without its !.
std::string_view field(std::string_view node, std::string_view name) {
    for (size_t at = node.find(name); at != std::string_view::npos; at = node.find(name, at + 1)) {
        if (at < 2 || (node[at - 1] != '(' && node[at - 1] != ' ')) continue;
        std::string_view v = node.substr(at + name.size());
        if (v.starts_with("!")) v.remove_prefix(1);
        if (v.starts_with("\"")) return v.substr(1, v.find('"', 1) - 1);
        return v.substr(0, v.find_first_of(",)"));
    }
    return {};
}

struct DebugNode {
    enum : u8 { kOther, kFile, kPlace, kScope } kind = kOther;
    u32 line = 0, scope = ~0u, file = ~0u, inlined = ~0u;  // (~0: it names none)
    bool ours = false;  // (a file: the one compiled)
    std::string path;   // (a file's)
};
using DebugNodes = std::unordered_map<u32, DebugNode>;

DebugNodes debug_nodes(std::string_view text, std::string_view source) {
    DebugNodes nodes;
    for (size_t at = text.starts_with('!') ? 0 : text.find("\n!"); at < text.size(); at = text.find("\n!", at)) {
        if (text[at] == '\n') ++at;
        std::string_view l = text.substr(at, text.find('\n', at) - at);
        const size_t eq = l.find(" = ");
        if (eq == std::string_view::npos || l.size() < 2 || !digit(l[1])) continue;
        const u32 id = number(l.substr(1));
        l.remove_prefix(eq + 3);
        if (l.starts_with("distinct ")) l.remove_prefix(9);
        if (!l.starts_with("!DI")) continue;
        DebugNode n;
        if (l.starts_with("!DIFile(")) {
            n.kind = DebugNode::kFile;
            const std::string_view name = field(l, "filename: "), dir = field(l, "directory: ");
            n.ours = same_source(name, source) || (!name.starts_with('/') && !dir.empty() && same_source(std::string(dir) + "/" + std::string(name), source));
            n.path = n.ours ? std::string(source) : name.starts_with('/') || dir.empty() ? std::string(name) : std::string(dir) + "/" + std::string(name);
        } else if (l.starts_with("!DILocation(")) {
            n.kind = DebugNode::kPlace;
        } else if (l.starts_with("!DISubprogram(") || l.starts_with("!DILexicalBlock")) {
            n.kind = DebugNode::kScope;
        }
        auto node = [&](std::string_view name) {
            const std::string_view v = field(l, name);
            return v.empty() || !digit(v[0]) ? ~0u : number(v);
        };
        if (n.kind >= DebugNode::kPlace) n.line = number(field(l, "line: ")), n.scope = node("scope: "), n.file = node("file: "), n.inlined = node("inlinedAt: ");
        nodes.emplace(id, n);
    }
    return nodes;
}

// The line of the file compiled that a place is of: its own, or, inlined
// from another file (a header), the line it was inlined at. And every place
// on the way out, its calls' too, told to `places`.
u32 source_line(const DebugNodes& nodes, u32 id, LinePlaces* places) {
    std::optional<u32> ours;
    for (int hops = 0; hops < 64; ++hops) {
        const auto n = nodes.find(id);
        if (n == nodes.end()) break;
        u32 file = n->second.file;
        for (u32 scope = n->second.scope, up = 0; file == ~0u && up < 64; ++up) {
            const auto s = nodes.find(scope);
            if (s == nodes.end()) break;
            file = s->second.file, scope = s->second.scope;
        }
        if (const auto f = nodes.find(file); f != nodes.end()) {
            if (f->second.ours && !ours) ours = n->second.line;
            places->add(places->file(f->second.path), n->second.line);
        }
        if (n->second.kind != DebugNode::kPlace || n->second.inlined == ~0u) break;
        id = n->second.inlined;
    }
    return ours.value_or(0);
}

// Every numbered node a line names (not those in its strings).
template <class Each>
void nodes_named(std::string_view l, Each&& each) {
    for (size_t i = 0; i + 1 < l.size(); ++i) {
        if (l[i] == '"') i = quoted_end(l, i) - 1;
        else if (l[i] == '!' && digit(l[i + 1])) each(number(l.substr(i + 1)));
    }
}

IrShown llvm_show(std::string_view text, std::string_view source, bool debug) {
    const DebugNodes nodes = debug_nodes(text, source);
    // Without the debug information: its records and its calls, what it is
    // attached to each instruction as, its nodes, and the nodes only it led to.
    std::unordered_map<u32, std::string_view> lists;  // (the other numbered nodes)
    std::unordered_set<u32> kept;
    auto debug_line = [](std::string_view t) {
        return t.starts_with("#dbg_") || (t.find("@llvm.dbg.") != std::string_view::npos && (t.starts_with("call ") || t.starts_with("tail call ") || t.starts_with("declare "))) || t.starts_with("!llvm.dbg.");
    };
    auto each_line = [&](auto&& each) {
        for (size_t at = 0; at < text.size();) {
            const size_t nl = std::min(text.find('\n', at), text.size());
            std::string_view l = text.substr(at, nl - at);
            if (l.ends_with('\r')) l.remove_suffix(1);
            each(l);
            at = nl + 1;
        }
    };
    if (!debug) {
        std::vector<u32> next;
        each_line([&](std::string_view l) {
            if (l.size() > 1 && l[0] == '!' && digit(l[1])) {
                if (const size_t eq = l.find(" = "); eq != std::string_view::npos && !nodes.contains(number(l.substr(1)))) lists.emplace(number(l.substr(1)), l.substr(eq + 3));
            } else if (!debug_line(trim(l))) {
                nodes_named(l, [&](u32 id) { next.push_back(id); });
            }
        });
        while (!next.empty()) {
            const u32 id = next.back();
            next.pop_back();
            const auto it = lists.find(id);
            if (it == lists.end() || !kept.insert(id).second) continue;
            nodes_named(it->second, [&](u32 in) { next.push_back(in); });
        }
    }
    IrShown v;
    bool blank = true;
    each_line([&](std::string_view l) {
        std::string_view t = trim(l);
        const size_t dbg = l.starts_with('!') ? std::string_view::npos : l.rfind("!dbg !");
        const u32 place = dbg != std::string_view::npos ? number(l.substr(dbg + 6)) : ~0u;
        std::string cut;
        if (!debug) {
            if (debug_line(t)) return;
            if (dbg != std::string_view::npos) {
                // (", !dbg !7", or a define's " !dbg !7 {".)
                size_t from = dbg, to = dbg + 6;
                while (to < l.size() && digit(l[to])) ++to;
                while (from > 0 && l[from - 1] == ' ') --from;
                if (from > 0 && l[from - 1] == ',') --from;
                cut = std::string(l.substr(0, from)) + std::string(l.substr(to));
                l = cut;
            } else if (l.size() > 1 && l[0] == '!' && digit(l[1])) {
                if (!kept.contains(number(l.substr(1)))) return;
                // (A loop's node names the places it starts and ends: those are gone.)
                cut = std::string(l);
                for (size_t i = cut.find('{'); i < cut.size(); ++i) {
                    if (cut[i] == '"') i = quoted_end(cut, i) - 1;
                    if (i + 1 >= cut.size() || cut[i] != '!' || !digit(cut[i + 1]) || !nodes.contains(number(std::string_view(cut).substr(i + 1)))) continue;
                    size_t to = i + 1;
                    while (to < cut.size() && digit(cut[to])) ++to;
                    if (cut.compare(to, 2, ", ") == 0) to += 2;
                    else if (i >= 2 && cut.compare(i - 2, 2, ", ") == 0) i -= 2;
                    cut.erase(i, to - i);
                    --i;
                }
                l = cut;
            }
        }
        if (t.empty() && blank) return;
        blank = t.empty();
        v.text += l;
        v.text += '\n';
        v.line.push_back(place == ~0u ? 0 : source_line(nodes, place, &v.places));
        v.places.line_done();
    });
    while (!v.text.empty() && v.text.back() == '\n') {
        v.text.pop_back();
        if (!v.text.empty() && v.text.back() == '\n') v.line.pop_back(), v.places.ends.pop_back();
    }
    return v;
}

// ---------------------------------------------------------------- Clang

std::vector<std::string> llvm_command(std::vector<std::string> command, size_t form) {
    // (Names kept, %sum and not %7, where the compiler was built to drop them.)
    std::vector<std::string> with{"-S", "-emit-llvm", "-g", "-fno-discard-value-names"};
    if (form == 1) with.insert(with.end(), {"-Xclang", "-disable-llvm-passes"});
    with.insert(with.end(), {"-o", "-"});
    command.insert(command.begin() + 1, with.begin(), with.end());
    return command;
}

}  // namespace

BLIT_IR(llvm, 100, {
    .lang = "llvm-ir",
    .name = "LLVM IR",
    .forms = {"LLVM IR", "LLVM IR, before its passes"},
    .maker = "clang",
    .is_file = [](std::string_view name) { return name.ends_with(".ll"); },
    .read = llvm_read,
    .show = llvm_show,
    .makes = [](std::string_view version) { return version.find("clang") != std::string_view::npos; },
    .compilers = clang_compilers,
    .command = llvm_command,
})

}  // namespace blit
