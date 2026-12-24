// What GCC makes of C++ (cxxexpand.hpp's reader): read from the tree its
// front end hands on (-fdump-tree-original, irgcctree.cpp), where a loop is
// already its iterators, a lambda a function of its own, and each cast is
// there whether it was written or not. That tree has the types of numbers in
// full and those of classes by their last name only (struct vector), so a
// variable of one is written with `auto`, and what a constructor makes is
// told by the constructor's own name in the assembly.
#include <algorithm>
#include <initializer_list>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "addrsrc.hpp"
#include "cxxexpand.hpp"
#include "cxxshape.hpp"
#include "irgcctree.hpp"
#include "strutil.hpp"

namespace blit {
namespace {

constexpr u32 kNone = SourceCode::kNone;
constexpr size_t kText = 400;  // (how much of a node's text is kept: its cast's type, its callee)

bool any_of(std::string_view w, std::initializer_list<std::string_view> list) { return std::ranges::find(list, w) != list.end(); }
bool word_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }

// A type of the language's own as GCC writes it (long unsigned int, const
// int &, int[3] &), as code does; "" for one with a class in it.
std::string own_type(std::string_view s) {
    static constexpr std::pair<std::string_view, std::string_view> kNames[] = {
        {"long long unsigned int", "unsigned long long"}, {"long long int", "long long"}, {"long unsigned int", "unsigned long"}, {"long int", "long"}, {"short unsigned int", "unsigned short"}, {"short int", "short"},
        {"unsigned int", "unsigned int"}, {"unsigned char", "unsigned char"}, {"signed char", "signed char"}, {"long double", "long double"}, {"int", "int"}, {"char", "char"}, {"bool", "bool"}, {"float", "float"},
        {"double", "double"}, {"wchar_t", "wchar_t"}, {"char8_t", "char8_t"}, {"char16_t", "char16_t"}, {"char32_t", "char32_t"}, {"void", "void"}, {"__int128 unsigned", "unsigned __int128"}, {"__int128", "__int128"}};
    std::string out;
    if (s.starts_with("const ")) out = "const ", s.remove_prefix(6);
    const auto it = std::ranges::find_if(kNames, [&](const auto& n) { return s.starts_with(n.first) && (s.size() == n.first.size() || !word_char(s[n.first.size()])) && !s.substr(n.first.size()).starts_with(" unsigned"); });
    if (it == std::end(kNames)) return {};
    out += it->second;
    s.remove_prefix(it->first.size());
    // (An array's lengths come before the sign after it: int[3] &.)
    std::string lengths, signs;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '[') {
            const size_t end = s.find(']', i);
            if (end == std::string_view::npos || !signs.empty()) return {};
            lengths += s.substr(i, end + 1 - i);
            i = end;
        } else if (c == '*' || c == '&') {
            signs += c;
        } else if (s.substr(i).starts_with("const")) {
            signs += " const", i += 4;
        } else if (c != ' ') {
            return {};
        }
    }
    if (out.ends_with("void") && signs.empty()) return {};
    return lengths.empty() ? out + signs : signs.empty() ? out + lengths : out + " (" + signs + ")" + lengths;
}
CxxType known(std::string s) { return {s, s}; }

class Reader {
public:
    Reader(std::string_view output, std::string_view source, const SourceCode& code) : code_(code), shape_(code), functions_(gcc_tree_read(output, source, code, kText, &placed_)) {}

    CxxFacts read() {
        if (!placed_) {
            facts_.note = "This GCC does not say where in the source each part of its tree is, so nothing could be written out: GCC 16 and Clang do.";
            return std::move(facts_);
        }
        for (const GccFunction& f : functions_) {
            f_ = &f;
            const size_t n = f.nodes.size();
            parent_.assign(n, kNone), nth_.assign(n, 0);
            for (u32 i = 0; i < n; ++i)
                for (u32 k = 0; k < f.nodes[i].kids.size(); ++k) parent_[f.nodes[i].kids[k]] = i, nth_[f.nodes[i].kids[k]] = k;
            order_.clear();
            if (n) walk(0);
            // (What a template was made into has that one's types, not the source's.)
            const bool made = f.name.contains("[with ");
            lambda(made);
            for (const u32 i : order_) {
                const GccNode& x = node(i);
                if (x.kind == "variable" && x.name == "__for_range") loop(i, made);
                if (made) continue;
                if (x.kind == "cast" || x.kind == "!=") compound(i), cast(i);
                else if (x.kind == "aggr_init_expr") construct(i);
                else if (x.kind == "expr_stmt" || x.kind == "return") temporaries(i);
            }
        }
        for (const u32 at : templates_)
            if (!seen_.contains({at, 0, "for"})) ++facts_.dependent;
        selves();
        // (One made to be bound to a reference is there twice.)
        std::vector<CxxSpan> bound;
        for (const CxxFacts::Temporary& t : facts_.temporaries)
            if (t.life == CxxFacts::Life::kExtended) bound.push_back(t.at);
        std::erase_if(facts_.temporaries, [&](const CxxFacts::Temporary& t) { return t.life != CxxFacts::Life::kExtended && std::ranges::find(bound, t.at) != bound.end(); });
        if (!facts_.temporaries.empty() || !facts_.loops.empty()) facts_.note = "GCC's tree has classes by their last name only and does not say which have a destructor: `auto` stands for their types, and every temporary object is written.";
        return std::move(facts_);
    }

private:
    const GccNode& node(u32 i) const { return f_->nodes[i]; }
    std::string_view kind(u32 i) const { return i == kNone ? std::string_view() : std::string_view(node(i).kind); }
    void walk(u32 top) {  // (every node, those around others first)
        std::vector<u32> open{top};
        while (!open.empty()) {
            const u32 i = open.back();
            open.pop_back();
            if (node(i).dead) continue;
            order_.push_back(i);
            for (size_t k = node(i).kids.size(); k-- > 0;) open.push_back(node(i).kids[k]);
        }
    }
    // A node's piece of the source, where that is an expression: whole
    // brackets, both sides of a ?:, not what a call or a cast is given.
    CxxSpan span(u32 i) const {
        CxxSpan at{node(i).from, node(i).to};
        const std::vector<SourceCode::Token>& tokens = code_.tokens();
        const u32 first = at.known() ? code_.token_at(at.from) : kNone;
        if (first == kNone) return {};
        if (first && word(first) == "(" && (tokens[first - 1].kind == SourceCode::kWord ? !any_of(word(first - 1), {"return", "case", "else", "do"}) : any_of(word(first - 1), {">", ")", "]"}))) return {};
        // (A name with what is before its ::.)
        for (u32 t = first; t && word(t - 1) == "::"; at.from = tokens[t].at) t -= t > 1 && tokens[t - 2].kind == SourceCode::kWord && !any_of(word(t - 2), {"return", "case", "else"}) ? 2 : 1;
        int asked = 0;
        u32 last = first;
        for (u32 t = first; t < tokens.size() && tokens[t].at < at.to; ++t) {
            const std::string_view w = word(t);
            if (w == "?") ++asked;
            else if (w == ":" && --asked < 0) return {};
            if (tokens[t].match != kNone) {
                if (tokens[t].match < t || tokens[tokens[t].match].to > at.to) return {};
                t = tokens[t].match;
            }
            last = t;
        }
        if (asked || word(last).ends_with("_cast")) return {};
        // (A string's pieces, "a" "b", are one.)
        if (tokens[last].kind == SourceCode::kString)
            while (last + 1 < tokens.size() && tokens[last + 1].kind == SourceCode::kString) at.to = tokens[++last].to;
        return at;
    }
    std::string_view word(u32 t) const { return t == kNone ? std::string_view() : code_.word(t); }
    // The token GCC's place of a node is.
    u32 mark(u32 i) const { return node(i).marks.empty() ? kNone : code_.token_at(code_.offset(node(i).marks[0].line, node(i).marks[0].col)); }
    // That of an assignment, which its own conversion back may leave to what is in it.
    u32 assigned(u32 i) const {
        const u32 own = mark(i);
        return own == kNone && kind(i) == "cast" && !node(i).kids.empty() ? mark(node(i).kids[0]) : own;
    }
    // Whether the source declares every variable of that name as one of that
    // type: GCC writes the (int) of a const int it reads as it writes any other.
    bool declared(CxxSpan at, const std::string& to) const {
        const u32 name = code_.token_from(at.to) - 1;
        if (name >= code_.tokens().size() || code_.tokens()[name].kind != SourceCode::kWord) return false;
        for (u32 t = code_.token_at(at.from); t < name; ++t)
            if (code_.tokens()[t].kind != SourceCode::kWord && !any_of(word(t), {".", "->", "::"})) return false;
        bool some = false;
        for (u32 t = 1; t < code_.tokens().size(); ++t) {
            if (word(t) != word(name)) continue;
            u32 k = t - 1;
            while (k && any_of(word(k), {"&", "const"})) --k;
            if (code_.tokens()[k].kind != SourceCode::kWord || any_of(word(k), {"return", "case", "else", "co_return", "co_yield", "throw", "and", "or", "not"})) {
                // (A use, or one declared as a type that is not a word's: Items<int> n, int a, n = 2, [n = f()].)
                const std::string_view before = word(k), after = t + 1 < code_.tokens().size() ? word(t + 1) : std::string_view();
                if ((any_of(before, {">", "*", "&&"}) && any_of(after, {"=", ";", ",", ")", "{"})) || (any_of(before, {",", "["}) && any_of(after, {"=", ";", "{"}))) return false;
                continue;
            }
            std::string type;
            for (u32 a = k; code_.tokens()[a].kind == SourceCode::kWord; --a) {
                if (any_of(word(a), {"int", "long", "short", "char", "bool", "float", "double", "unsigned", "signed"})) type = std::string(word(a)) + (type.empty() ? "" : " ") + type;
                else if (type.empty()) return false;
                else break;
                if (!a) break;
            }
            if (type != to) return false;
            some = true;
        }
        return some;
    }
    // The type a cast is to: (long int) x.
    std::string_view target(u32 i) const {
        const std::string_view s = node(i).text;
        int deep = 0;
        for (size_t k = 0; s.starts_with('(') && k < s.size(); ++k)
            if (s[k] == '(' || s[k] == '<') ++deep;
            else if ((s[k] == ')' || s[k] == '>') && !--deep) return s.substr(1, k - 1);
        return {};
    }
    u32 bare(u32 i) const {  // (past the casts and addresses GCC puts around a name)
        while (any_of(kind(i), {"cast", "&", "*", "non_lvalue_expr"}) && !node(i).kids.empty()) i = node(i).kids[0];
        return i;
    }

    static bool assigns(std::string_view w) { return w.ends_with('=') && !any_of(w, {"==", "!=", "<=", ">="}); }
    // Whether the source itself makes the value: T(x), (T) x, static_cast<T>(x).
    bool written(u32 i) const {
        const u32 t = code_.token_at(node(i).from);
        if (t == kNone) return true;
        auto of_type = [](std::string_view w) { return w.ends_with("_cast") || any_of(w, {"int", "long", "short", "char", "bool", "float", "double", "unsigned", "signed", "sizeof"}); };
        if (of_type(word(t))) return true;
        if (!t) return false;
        if (word(t) == "{") return code_.tokens()[t - 1].kind == SourceCode::kWord ? word(t - 1) != "return" : word(t - 1) == ">";
        const std::string_view before = word(t - 1);
        if (before == ")") {
            // (After an if's or a loop's condition it is a statement's start.)
            const u32 open = code_.tokens()[t - 1].match;
            return open != kNone && open > 0 && !any_of(word(open - 1), {"if", "while", "for", "switch", "constexpr"});
        }
        if ((before != "(" && before != "{") || t < 2) return false;
        const std::string_view name = word(t - 2);
        if (name == ">" || name == ">>" || of_type(name)) return true;
        if (code_.tokens()[t - 2].kind != SourceCode::kWord || any_of(name, {"if", "while", "for", "switch", "return", "constexpr"})) return false;
        // A name before the bracket: the function it is given to, or a type's.
        for (u32 up = parent_[i]; up != kNone && !any_of(kind(up), {"expr_stmt", "block"}); up = parent_[up])
            if (kind(up) == "call" || kind(up) == "aggr_init_expr") return !callee(up).ends_with(name);
        return true;
    }
    std::string_view callee(u32 call) const {
        std::string_view s = node(call).text;
        if (kind(call) == "aggr_init_expr") s = node(call).kids.size() > 1 ? std::string_view(node(node(call).kids[1]).text) : std::string_view();
        return str_trim(s.substr(0, s.find(" (")));
    }
    // What GCC adds, which no piece of the source is of: a pointer's steps in
    // bytes, a loop's own iterators.
    bool own_work(u32 i) const {
        if (node(i).text.contains("__for_")) return true;
        for (u32 up = parent_[i]; up != kNone && any_of(kind(up), {"cast", "*", "+", "-", "<<"}); up = parent_[up])
            if (kind(up) == "cast" && (target(up) == "sizetype" || target(up) == "ssizetype")) return true;
        return false;
    }

    // ------------------------------------------------ conversions

    void cast(u32 i) {
        const GccNode& x = node(i);
        CxxSpan at = span(i);
        std::string to;
        if (x.kind == "!=") {
            // if (n): n != 0, the 0 not in the source.
            if (x.kids.size() != 2 || kind(x.kids[1]) != "constant" || node(x.kids[1]).from != kNone || !any_of(node(x.kids[1]).text, {"0", "0B", "0.0"}) || x.text.contains("_ZGV")) return;
            at = span(x.kids[0]);
            if (!at.known() || at != span(i)) return;
            for (u32 t = code_.token_at(at.from); t < code_.tokens().size() && code_.tokens()[t].at < at.to; ++t)
                if (any_of(word(t), {"!=", "==", "&&", "||", "<", ">", "!"})) return;
            to = "bool";
        } else {
            to = own_type(target(i));
            if (to.contains('&') || (to.contains('*') && !to.contains("void"))) return;
            // (char) (a + b), as GCC does it: in char all through, which C++ never does.
            if (any_of(to, {"char", "signed char", "unsigned char", "short", "unsigned short"}))
                for (u32 up = parent_[i]; up != kNone && any_of(kind(up), {"+", "-", "*", "&", "|", "^"}) && node(up).kids.size() == 2; up = parent_[up])
                    if (const CxxSpan whole = span(up); whole.known()) at = whole;
        }
        if (to.empty() || !at.known() || own_work(i) || x.kids.empty() || kind(x.kids[0]) == "constant") return;
        // (Not the whole of c += x, whose own conversion `compound` writes.)
        const u32 sign = assigned(i);
        if ((sign != kNone && word(sign).size() > 1 && assigns(word(sign))) || assigns(word(code_.token_from(at.to))) || written(i) || declared(at, to)) return;
        if (const u32 t = code_.token_at(at.from); t == kNone || (code_.tokens()[t].kind == SourceCode::kMark && code_.tokens()[t].to >= at.to)) return;
        if (!seen_.insert({at.from, at.to, to}).second) return;
        facts_.conversions.push_back({at, known(to), CxxFacts::How::kCast, order(i)});
    }
    u32 order(u32 i) const { return static_cast<u32>(std::ranges::find(order_, i) - order_.begin()); }

    // sum = (long int) ((long unsigned int) sum + x), for sum += x.
    void compound(u32 i) {
        const u32 sign = assigned(i);
        if (sign == kNone || !sign || own_work(i) || kind(i) != "cast") return;
        const std::string_view w = word(sign);
        if (w.size() < 2 || !assigns(w)) return;
        const u32 name = sign - 1;
        if (code_.tokens()[name].kind != SourceCode::kWord || (name && any_of(word(name - 1), {".", "->", "::", "*", "++", "--"}))) return;
        const std::string to = own_type(target(i));
        const u32 op = node(i).kids.empty() ? kNone : node(i).kids[0];
        if (to.empty() || op == kNone) return;
        for (const u32 k : node(op).kids) {
            if (kind(k) != "cast" || node(bare(k)).text != word(name)) continue;
            const std::string worked = own_type(target(k));
            const CxxSpan at = {code_.tokens()[name].at, node(i).to};
            const u32 right = shape_.next(sign);
            if (worked.empty() || right >= code_.tokens().size() || code_.tokens()[right].at >= at.to || !seen_.insert({at.from, at.to, "="}).second) return;
            facts_.compounds.push_back({at, {code_.tokens()[name].at, code_.tokens()[name].to}, {code_.tokens()[right].at, at.to}, std::string(w.substr(0, w.size() - 1)), known(worked), known(to), order(i)});
            return;
        }
    }

    // The class a constructor makes: _ZNSt...C1..., as it is in the assembly ("": it is not one, or GCC does not say).
    std::string made_class(u32 i) {
        const std::string_view name = callee(i);
        if (!name.starts_with("_Z")) return {};
        const auto [it, added] = classes_.try_emplace(std::string(name));
        if (added) {
            const std::string full = demangled(name);
            size_t last = std::string::npos;
            int deep = 0;
            for (size_t k = 0; k < full.size(); ++k) {
                if (full[k] == '<') ++deep;
                else if (full[k] == '>') --deep;
                else if (full[k] == '(' && !deep && !full.substr(k).starts_with("(anonymous")) break;
                else if (!deep && full.compare(k, 2, "::") == 0) last = k;
            }
            // (A constructor's name is its class's: a::B<int>::B.)
            std::string_view of = std::string_view(full).substr(0, last == std::string::npos ? 0 : last), own = std::string_view(full).substr(last == std::string::npos ? full.size() : last + 2);
            const size_t end = of.find('<') == std::string_view::npos ? of.size() : of.find('<');
            const size_t start = of.substr(0, end).rfind("::") == std::string_view::npos ? 0 : of.substr(0, end).rfind("::") + 2;
            if (!of.empty() && own.starts_with(of.substr(start, end - start))) it->second = cxx_type_text(of);
        }
        return it->second;
    }
    void construct(u32 i) {
        const std::vector<u32>& k = node(i).kids;
        const CxxSpan at = span(i);
        const std::string to = made_class(i);
        if (to.empty() || k.size() < 5 || !at.known() || own_work(i)) return;
        // (A count, the constructor, the object, a pointer to it, and then what it is given.)
        const u32 given = k[4];
        if (span(given) != at || written(i) || target(given).contains(" " + std::string(node(k[2]).name) + " ")) return;
        if (const std::string_view of = target(given); of.starts_with("struct ") || of.starts_with("const struct ")) {
            // (A copy.)
            const std::string last = to.substr(0, to.find('<'));
            const size_t colon = last.rfind("::");
            if (of.contains(" " + last.substr(colon == std::string::npos ? 0 : colon + 2))) return;
        }
        if (seen_.insert({at.from, at.to, to}).second) facts_.conversions.push_back({at, known(to), CxxFacts::How::kConstruct, order(i)});
    }

    // ------------------------------------------------ temporaries

    // The object a TARGET_EXPR makes, where it is a class's and used by its address.
    bool is_object(u32 i) const {
        if (kind(i) != "target_expr" || kind(parent_[i]) != "&" || node(i).kids.size() < 2 || kind(node(i).kids[1]) != "aggr_init_expr" || !span(i).known() || written(node(i).kids[1])) return false;
        // (What a default argument makes has the place of the call it is for.)
        for (u32 up = parent_[i]; up != kNone; up = parent_[up])
            if (any_of(kind(up), {"call", "aggr_init_expr"}) && span(up) == span(i)) return false;
        return true;
    }
    bool is_statement(u32 i) const {
        const CxxSpan at = span(i);
        const u32 t = at.known() ? code_.token_at(at.from) : kNone;
        const CxxShape::Statement* const st = t == kNone ? nullptr : shape_.statement_at(t, false);
        return st && st->from == t && word(code_.token_from(at.to)) == ";";
    }
    void temporaries(u32 top) {
        std::vector<CxxStep> steps;
        std::map<u32, u32> step_of;
        std::vector<u32> found, open{top};
        while (!open.empty()) {
            const u32 i = open.back();
            open.pop_back();
            if (i != top && any_of(kind(i), {"expr_stmt", "return", "block"})) continue;
            CxxStep s;
            if (i != top) s.parent = step_of.at(parent_[i]), s.nth = nth_[i];
            const std::string_view k = kind(i);
            s.acts = any_of(k, {"call", "aggr_init_expr", "=", "++", "--", "?:", "+=", "-="});
            s.order = k == "call" ? (callee(i).contains("operator<<") || callee(i).contains("operator>>") ? CxxStep::kLeftFirst : CxxStep::kAny)
                      : k == "="  ? CxxStep::kRightFirst
                      : any_of(k, {"&&", "||", "?:", "if"}) ? CxxStep::kPerhaps
                      : k == ","  ? CxxStep::kLeftFirst
                                  : CxxStep::kAny;
            if (is_object(i) && !own_work(i)) found.push_back(i), s.temporary = true;
            step_of[i] = static_cast<u32>(steps.size());
            steps.push_back(s);
            for (size_t c = node(i).kids.size(); c-- > 0;) open.push_back(node(i).kids[c]);
        }
        if (found.empty()) return extended(top);
        const bool name = is_statement(top) && cxx_can_name(steps);
        std::ranges::reverse(found);  // (one inside another before it)
        std::ranges::stable_sort(found, [&](u32 a, u32 b) { return span(a).to < span(b).to; });
        for (const u32 i : found) {
            const u32 up = parent_[parent_[i]];
            const std::string to = made_class(node(i).kids[1]);
            const u32 first = code_.token_at(node(i).from);
            if ((to.empty() && word(first) == "{") || shape_.lambda_at(first)) continue;
            // (GCC gives an object's address to a const T& with a cast, and to a T&& without; to its own member too.)
            const bool moved = kind(up) == "cast" ? !target(up).starts_with("const ") : !any_of(word(code_.token_from(span(i).to)), {".", "->"}) && word(shape_.next(code_.token_from(span(i).to))) != ".";
            if (seen_.insert({node(i).from, node(i).to, "temporary"}).second)
                facts_.temporaries.push_back({span(i), known(to), moved, name ? CxxFacts::Life::kStatement : CxxFacts::Life::kInPlace, order(i)});
        }
        extended(top);
    }
    // const string& r = t + "z": D.73575 = t + "z", and then r is that.
    void extended(u32 top) {
        for (const u32 i : order_) {
            if (kind(i) != "=" || node(i).kids.size() != 2 || !node(node(i).kids[0]).text.starts_with("D.") || kind(node(i).kids[1]) != "aggr_init_expr") continue;
            u32 up = parent_[i];
            while (up != kNone && up != top && kind(up) != "expr_stmt") up = parent_[up];
            const CxxSpan at = span(node(i).kids[1]);
            if (up != top || !at.known()) continue;
            const u32 t = code_.token_at(at.from), before = t == kNone || !t ? kNone : t - 1;
            const CxxShape::Statement* const st = t == kNone ? nullptr : shape_.statement_at(t, true);
            if (!st || (word(before) != "=" && word(before) != ":")) continue;
            const u32 first = st->from;
            // (A loop's range has a variable of its own: only what is inside it needs one.)
            if (word(first) == "for" || word(first) == "static" || word(first) == "constexpr") continue;
            bool one = true;  // (T a = ..., b = ...;)
            for (u32 k = first; k < st->to; ++k) {
                if (word(k) == ",") one = false;
                if (code_.tokens()[k].match != kNone && code_.tokens()[k].match > k) k = code_.tokens()[k].match;
            }
            if (!seen_.insert({at.from, at.to, "temporary"}).second) continue;
            const std::string to = made_class(node(i).kids[1]);
            facts_.temporaries.push_back({at, known(to), false, one ? CxxFacts::Life::kExtended : CxxFacts::Life::kInPlace, order(i)});
        }
    }

    // ------------------------------------------------ range loops

    void loop(u32 range, bool made) {
        // Its block has its variables; the first jump, to the condition, is at the `for`.
        const auto start = std::ranges::find(order_, range);
        u32 at = kNone, begin = kNone, end = kNone, item = kNone;
        std::string begins, ends;
        for (auto it = start; it != order_.end(); ++it) {
            const GccNode& x = node(*it);
            if (x.kind == "goto" && at == kNone && word(mark(*it)) == "for") at = mark(*it);
            else if (x.kind == "variable" && x.name == "__for_begin" && begin == kNone) begin = *it;
            else if (x.kind == "variable" && x.name == "__for_end" && end == kNone) end = *it;
            else if (x.kind == "variable" && !x.name.starts_with("__for") && at != kNone) item = *it;
            else if (x.kind == "call" && begins.empty() && callee(*it).ends_with("begin")) begins = how(*it, "begin");
            else if (x.kind == "call" && ends.empty() && callee(*it).ends_with("end")) ends = how(*it, "end");
            if (item != kNone) break;
        }
        if (at == kNone || begin == kNone || end == kNone) return;
        const u32 place = code_.tokens()[at].at;
        if (made) return void(templates_.insert(place));
        if (!seen_.insert({place, 0, "for"}).second) return;
        CxxFacts::Loop l;
        l.at = place;
        l.range = known(own_type(variable_type(range)));
        l.begin = known(own_type(variable_type(begin)));
        l.end = known(own_type(variable_type(end)));
        if (item != kNone) l.item = known(own_type(variable_type(item)));
        const std::string_view of = variable_type(range);
        if (begins.empty()) {
            // (An array: its end is told in bytes, its length by its type.)
            const size_t open = of.find('['), close = of.find(']');
            if (open == std::string_view::npos || close == std::string_view::npos) return;
            begins = "%", ends = "% + " + std::string(of.substr(open + 1, close - open - 1));
        }
        l.begins = begins, l.ends = ends.empty() ? "end(%)" : ends;
        facts_.loops.push_back(std::move(l));
    }
    // begin ((const struct vector *) __for_range): a member's, by its `this`.
    std::string how(u32 call, std::string_view name) const {
        for (const u32 k : node(call).kids)
            if (kind(k) == "cast" || kind(k) == "name") return (kind(k) == "cast" && target(k).ends_with('*')) || node(k).text == "__for_range" ? "%." + std::string(name) + "()" : std::string(name) + "(%)";
        return "%." + std::string(name) + "()";
    }
    std::string_view variable_type(u32 i) const {  // (a variable's text: x 'const int &')
        const std::string_view s = node(i).text;
        const size_t from = s.find('\''), to = s.rfind('\'');
        return from == std::string_view::npos || to <= from ? std::string_view() : s.substr(from + 1, to - from - 1);
    }

    // ------------------------------------------------ lambdas

    // A lambda's function: its block's place is its body's }, and what it captures variables with a value of its closure's.
    void lambda(bool made) {
        if (!f_->name.contains("<lambda(") || order_.empty()) return;
        // (Its conversion to a pointer to a function has the pointer's type for a name.)
        if (const size_t op = f_->name.rfind(">::operator "); op != std::string::npos && !made) {
            const std::string_view to = std::string_view(f_->name).substr(op + 12);
            const size_t end = to.rfind("()");
            for (const u32 i : order_)
                if (const u32 t = mark(i); t != kNone && shape_.lambda_at(t) && end != std::string_view::npos) {
                    pointers_[code_.tokens()[t].at] = known(cxx_type_text(to.substr(0, end)));
                    break;
                }
            return;
        }
        const u32 body = node(0).kids.empty() ? kNone : node(0).kids[0];
        const CxxShape::Lambda* const shape = kind(body) == "block" && mark(body) != kNone ? shape_.lambda_of_body(mark(body)) : nullptr;
        if (!shape) return;
        CxxFacts::Lambda l;
        l.at = code_.tokens()[shape->open].at;
        if (!seen_.insert({l.at, 0, "["}).second) return;
        l.order = l.at;
        l.is_constexpr = f_->name.starts_with("constexpr ");
        // As they are written, then those a [=] or [&] adds.
        bool all = false;
        std::vector<std::string> names;
        for (u32 c = shape->open + 1; c < shape->close;) {
            u32 to = c;
            while (to < shape->close && word(to) != ",") to = code_.tokens()[to].match != kNone && code_.tokens()[to].match > to ? code_.tokens()[to].match + 1 : to + 1;
            CxxFacts::Capture k;
            bool star = false;
            for (; c < to && code_.tokens()[c].kind != SourceCode::kWord; ++c) k.ref |= word(c) == "&", star |= word(c) == "*";
            if (c < to) {
                k.name = word(c);
                if (k.name == "this") k.ref = !star;
                names.push_back(k.name);
                l.captures.push_back(std::move(k));
            } else {
                all = true;
            }
            c = to + 1;
        }
        for (const u32 i : order_) {
            const GccNode& x = node(i);
            if (x.kind != "variable" || !x.captured) continue;
            auto it = std::ranges::find_if(l.captures, [&](const CxxFacts::Capture& c) { return c.name == x.name; });
            const std::string_view type = variable_type(i);
            if (it == l.captures.end()) {
                if (!all) continue;
                l.captures.push_back({x.name, {}, x.name == "this" || type.ends_with('&')});
                it = l.captures.end() - 1;
            }
            if (x.name != "this") it->type = known(own_type(type));
        }
        facts_.lambdas.push_back(std::move(l));
    }
    // The uses of `this` in lambdas: those written, by the source's words;
    // those left out, by the members GCC reads through it.
    void selves() {
        for (CxxFacts::Lambda& l : facts_.lambdas) {
            if (const auto it = pointers_.find(l.at); it != pointers_.end()) l.pointer = it->second;
            if (std::ranges::none_of(l.captures, [](const CxxFacts::Capture& c) { return c.name == "this"; })) continue;
            const CxxShape::Lambda* const shape = shape_.lambda_at(code_.token_at(l.at));
            for (u32 t = shape->body + 1; t < shape->body_end; ++t) {
                if (const CxxShape::Lambda* const inner = shape_.lambda_at(t); inner && inner->body_end != kNone) {
                    t = inner->body_end;
                    continue;
                }
                if (word(t) == "this") l.self.push_back({code_.tokens()[t].at, false});
                else if (members_.contains(code_.tokens()[t].at) && !any_of(word(t - 1), {".", "->", "::"})) l.self.push_back({code_.tokens()[t].at, true});
            }
        }
    }

public:
    // The places of members used with no object written: (this)->a, go ((struct W *) this).
    void members() {
        for (const GccFunction& f : functions_) {
            f_ = &f;
            for (u32 i = 0; i < f.nodes.size(); ++i) {
                const GccNode& x = node(i);
                if (x.dead || !any_of(x.kind, {"member", "call", "aggr_init_expr"})) continue;
                const u32 first = x.kind == "member" ? 0 : x.kind == "call" ? 1 : 4;
                for (u32 k = 0; k <= first && k < x.kids.size(); ++k) {
                    if (node(bare(x.kids[k])).text != "this") continue;
                    u32 at = mark(i);
                    if (at != kNone && at && word(at) == "(") --at;
                    if (at != kNone && code_.tokens()[at].kind == SourceCode::kWord) members_.insert(code_.tokens()[at].at);
                }
            }
        }
    }

private:
    const SourceCode& code_;
    CxxShape shape_;
    bool placed_ = false;
    std::vector<GccFunction> functions_;
    const GccFunction* f_ = nullptr;
    std::vector<u32> parent_, nth_, order_;
    std::set<std::tuple<u32, u32, std::string>> seen_;
    std::set<u32> templates_, members_;
    std::map<u32, CxxType> pointers_;
    std::map<std::string, std::string> classes_;
    CxxFacts facts_;
};

CxxFacts read(std::string_view output, std::string_view source, const SourceCode& code) {
    Reader r(output, source, code);
    r.members();
    return r.read();
}

}  // namespace

BLIT_CXX_READER(gcc, 200, {
    .name = "GCC",
    .ir = "gcc-tree",
    .command = [](std::vector<std::string> command) {
        // (With the names functions have in the assembly, which say a constructor's class in full.)
        const std::vector<std::string> with{"-S", "-fdump-tree-original-lineno-asmname=stdout", "-o", "/dev/null"};
        command.insert(command.begin() + 1, with.begin(), with.end());
        return command;
    },
    .errors = {"-fmax-errors=0", "-fdiagnostics-color=never"},
    .read = read,
})

}  // namespace blit
