// What Clang makes of C++ (cxxexpand.hpp's reader): read from its syntax
// tree, which has a node for everything the source leaves unsaid. Each cast
// that is not written has an ImplicitCastExpr, each temporary object a
// MaterializeTemporaryExpr, a range-based for the declarations it is short
// for, and a lambda its class.
#include <algorithm>
#include <initializer_list>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <vector>

#include "cxxexpand.hpp"
#include "cxxshape.hpp"
#include "irclangast.hpp"
#include "strutil.hpp"

namespace blit {
namespace {

constexpr u32 kNone = SourceCode::kNone;

bool any_of(std::string_view w, std::initializer_list<std::string_view> list) { return std::ranges::find(list, w) != list.end(); }
bool word_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }

// A node's 'type':'the same in full', and what its line says after that.
struct Typed {
    std::string_view as, full, after;
};
Typed typed(std::string_view rest) {
    Typed t;
    auto quoted = [&](size_t at) {
        const size_t end = rest.find('\'', at + 1);
        if (end == std::string_view::npos) return std::string_view();
        t.after = rest.substr(end + 1);
        return rest.substr(at + 1, end - at - 1);
    };
    const size_t at = rest.find('\'');
    if (at == std::string_view::npos) return t;
    t.as = t.full = quoted(at);
    if (t.after.starts_with(":'")) t.full = quoted(static_cast<size_t>(t.after.data() - rest.data()) + 1);
    return t;
}
// The cast's kind: <IntegralCast>, <DerivedToBase (Shape)>.
std::string_view cast_kind(std::string_view after) {
    const size_t at = after.find('<');
    if (at == std::string_view::npos) return {};
    return after.substr(at + 1, after.find_first_of(" >", at) - at - 1);
}
bool says(std::string_view text, std::string_view word) {
    for (size_t at = 0; (at = text.find(word, at)) != std::string_view::npos; at += word.size())
        if ((!at || text[at - 1] == ' ') && (at + word.size() == text.size() || text[at + word.size()] == ' ')) return true;
    return false;
}

class Reader {
public:
    Reader(std::string_view output, std::string_view source, const SourceCode& code) : source_(code.text()), code_(code), shape_(code), nodes_(clang_ast_read(output, source, code)) {
        for (u32 t = 0; t < code.tokens().size(); ++t) {
            // (Names that stand alone somewhere: one after :: or . is not known without what is before.)
            if (code.tokens()[t].kind == SourceCode::kWord && !(t && any_of(code.word(t - 1), {"::", ".", "->"}))) words_.insert(code.word(t));
        }
        // (Nor is one of std's that the source writes with its std::, whatever else it has by that name.)
        for (u32 t = 2; t < code.tokens().size(); ++t)
            if (code.word(t - 1) == "::" && code.word(t - 2) == "std") words_.erase(code.word(t));
        for (u32 t = 1; t + 2 < code.tokens().size(); ++t)
            if (code.word(t - 1) == "using" && code.word(t) == "std" && code.word(t + 1) == "::") words_.insert(code.word(t + 2));
        const size_t n = nodes_.size();
        parent_.assign(n, kNone), nth_.assign(n, 0), past_.assign(n, static_cast<u32>(n));
        std::vector<u32> above;
        for (u32 i = 0; i < n; ++i) {
            const u32 depth = std::min(nodes_[i].depth, static_cast<u32>(above.size()));
            for (size_t d = depth; d < above.size(); ++d) past_[above[d]] = i;
            above.resize(depth);
            if (depth) parent_[i] = above[depth - 1];
            above.push_back(i);
        }
        std::vector<u32> count(n, 0);
        for (u32 i = 0; i < n; ++i)
            if (parent_[i] != kNone) nth_[i] = count[parent_[i]]++;
        for (const ClangNode& r : nodes_) {
            if (r.name != kNone && r.kind.ends_with("Decl")) names_.insert(r.name);
            learn(typed(r.rest).full);
        }
    }

    CxxFacts read() {
        for (u32 i = 0; i < nodes_.size();) {
            if (skipped(i)) {
                i = past_[i];
                continue;
            }
            const std::string_view kind = nodes_[i].kind;
            if (kind == "ExprWithCleanups" || (kind == "MaterializeTemporaryExpr" && !in_cleanups(i))) full_expression(i);
            if (kind == "ImplicitCastExpr" || kind == "CXXConstructExpr") conversion(i);
            else if (kind == "CompoundAssignOperator") compound(i);
            else if (kind == "CXXForRangeStmt") loop(i);
            else if (kind == "LambdaExpr") lambda(i);
            else if (kind == "CXXThisExpr") self(i);
            else if (kind == "MemberExpr") pointer(i);
            ++i;
        }
        take_pointers();
        return std::move(facts_);
    }

private:
    std::vector<u32> kids(u32 i) const {
        std::vector<u32> out;
        for (u32 k = i + 1; k < past_[i]; k = past_[k]) out.push_back(k);
        return out;
    }
    u32 first(u32 i) const { return i + 1 < past_[i] ? i + 1 : kNone; }
    std::string_view kind(u32 i) const { return i == kNone ? std::string_view() : nodes_[i].kind; }

    // What is not of the source's own text: what Clang adds (default
    // arguments, a class's own functions, what a template was made into),
    // and what is not worked out when the program runs (sizeof, a concept).
    bool skipped(u32 i) const {
        const ClangNode& r = nodes_[i];
        const u32 up = parent_[i];
        if (any_of(r.kind, {"CXXDefaultArgExpr", "CXXDefaultInitExpr", "UnaryExprOrTypeTraitExpr", "CXXNoexceptExpr", "CXXTypeidExpr", "RequiresExpr", "ConceptDecl", "BindingDecl", "OpaqueValueExpr", "array_filler:",
                            "DefinitionData", "TemplateArgument", "TemplateTypeParmDecl", "NonTypeTemplateParmDecl", "TypeTraitExpr", "VarTemplateSpecializationDecl", "ConceptSpecializationExpr", "StaticAssertDecl"}) ||
            r.kind.ends_with("Attr") || r.kind.starts_with("<<<"))
            return true;
        if (r.kind.ends_with("Decl")) {
            const std::string_view said = r.rest.substr(0, r.rest.find('\''));
            if (says(said, "implicit") || (r.kind.starts_with("CXX") && says(typed(r.rest).after, "default"))) return true;
            if (r.kind == "ClassTemplateSpecializationDecl" && !says(r.rest, "explicit_specialization")) return true;
            // (A template's own text, and then each it was made into.)
            if (up != kNone && any_of(kind(up), {"FunctionTemplateDecl", "ClassTemplateDecl", "VarTemplateDecl"}))
                for (u32 k = up + 1; k < i; k = past_[k])
                    if (nodes_[k].kind == r.kind) return true;
        }
        if (up == kNone) return false;
        if (kind(up) == "LambdaExpr" && r.kind == "CXXRecordDecl") return true;
        if (any_of(kind(up), {"CoroutineBodyStmt", "CoawaitExpr", "CoyieldExpr", "CoreturnStmt", "CXXRewrittenBinaryOperator"}) && nth_[i]) return true;
        if (kind(up) == "CXXForRangeStmt" && nth_[i] > 1 && nth_[i] < 7) return true;
        return false;
    }

    // ------------------------------------------------ places and types

    // The piece of the source a node is of: none for one a macro's text has a part in.
    CxxSpan span(u32 i) const {
        const ClangNode& r = nodes_[i];
        if (r.away || r.begin == kNone || r.end == kNone || r.end < r.begin || in_directive(r.begin) || in_directive(r.end)) return {};
        return {r.begin, code_.end_of(r.end)};
    }
    bool in_directive(u32 at) const {
        const size_t line = at ? source_.rfind('\n', at - 1) + 1 : 0;  // (npos + 1: 0)
        const size_t start = source_.find_first_not_of(" \t", line);
        return start < at && source_[start] == '#';
    }
    // Clang leaves out a name's namespace where the header that wrote it was
    // inside that (basic_string<char>): the one it has elsewhere put before it.
    std::string qualified(std::string_view type) const {
        std::string out;
        for (size_t i = 0; i < type.size();) {
            size_t to = i;
            while (to < type.size() && word_char(type[to])) ++to;
            if (to == i) {
                out += type[i++];
                continue;
            }
            const std::string_view w = type.substr(i, to - i);
            const bool alone = !(i >= 2 && type.substr(i - 2, 2) == "::") && !words_.contains(w);
            if (const auto it = alone ? spaces_.find(w) : spaces_.end(); it != spaces_.end()) out += it->second;
            out += w;
            i = to;
        }
        return out;
    }
    // Each name with a :: before it in a type, and what is before it there
    // ("": more than one thing is; not what follows a class's arguments).
    void learn(std::string_view type) {
        for (size_t at = 0; at < type.size();) {
            size_t name = at, to = at;
            while (to < type.size() && (word_char(type[to]) || (to > at && type.substr(to, 2) == "::"))) {
                if (type[to] == ':') to += 2, name = to;
                else ++to;
            }
            if (name > at && to > name) {
                const auto [it, added] = spaces_.emplace(type.substr(name, to - name), type.substr(at, name - at));
                if (!added && it->second != type.substr(at, name - at) && !it->second.starts_with("std::")) it->second = {};
            }
            at = std::max(to, at + 1);
            if (type.substr(at, 2) == "::") at += 2;
            while (at && at < type.size() && type[at - 1] == ':' && word_char(type[at])) ++at;
        }
    }
    static bool inner_name(std::string_view w) {
        return any_of(w, {"value_type", "size_type", "difference_type", "reference", "const_reference", "pointer", "const_pointer", "iterator", "const_iterator", "type", "result_type", "mapped_type", "key_type", "element_type", "char_type", "string_type", "_Tp", "_Res", "_Ret"});
    }
    static bool inside(std::string_view type) {  // (whether it has such a name with no class before it)
        for (size_t i = 0, to = 0; i < type.size(); i = to + 1) {
            for (to = i; to < type.size() && word_char(type[to]);) ++to;
            if (to > i && inner_name(type.substr(i, to - i)) && !(i >= 2 && type.substr(i - 2, 2) == "::")) return true;
        }
        return false;
    }
    // Whether a type can be written by the names Clang gives it here: each
    // is one the source uses too, or std's.
    bool nameable(std::string_view type) const {
        static const std::set<std::string_view> kOwn{"const", "volatile", "unsigned", "signed", "char", "short", "int", "long", "bool", "float", "double", "void", "wchar_t", "char8_t", "char16_t", "char32_t", "__int128", "std", "auto"};
        for (size_t i = 0; i < type.size();) {
            if (!word_char(type[i])) {
                ++i;
                continue;
            }
            size_t to = i;
            while (to < type.size() && word_char(type[to])) ++to;
            const std::string_view w = type.substr(i, to - i);
            const bool inner = i >= 2 && type.substr(i - 2, 2) == "::";
            if (!inner && !(w[0] >= '0' && w[0] <= '9') && !kOwn.contains(w) && (!words_.contains(w) || inner_name(w))) return false;
            if (w == "typename" || w == "lambda" || w == "_Rep" || w.starts_with("__") || (inner && inner_name(w))) return false;
            i = to;
        }
        return true;
    }
    CxxType type(const Typed& t, std::string_view more = {}) const {
        // (In a template, a type that depends on what it is used with has only the name written.)
        CxxType out;
        const std::string full = cxx_type_text(qualified(t.full)), as = nameable(t.as) ? cxx_type_text(t.as) : std::string();
        if (!full.empty()) out.full = full + std::string(more);
        out.name = as.empty() ? out.full : as + std::string(more);
        // (One like `value_type` that says no more is known only inside its class.)
        if (out.full.contains("<dependent") || inside(t.full)) return {};
        return out;
    }
    // A variable's type: for a reference, which Clang does not say in full, by what it is given.
    CxxType declared(u32 var) const {
        const Typed t = typed(nodes_[var].rest);
        if (const CxxType as = type(t); as.known()) return as;
        u32 of = first(var);
        while (kind(of) == "ExprWithCleanups") of = first(of);
        if (of == kNone || !t.as.ends_with('&')) return {};
        return type(typed(nodes_[of].rest), t.as.ends_with("&&") ? "&&" : "&");
    }
    CxxType value_type(u32 i) const {  // an expression's type, a reference to it where it is not a value
        const Typed t = typed(nodes_[i].rest);
        return type(t, t.after.starts_with(" lvalue") ? "&" : t.after.starts_with(" xvalue") ? "&&" : "");
    }

    // ------------------------------------------------ conversions

    // The name of `Name name = ...`, or what a condition reads again: not a value written there.
    // (Nor is an operator alone, whose place what it is made into has: a < b by a <=> b.)
    bool is_name(CxxSpan at) const {
        const u32 t = code_.token_at(at.from);
        if (t != kNone && code_.tokens()[t].kind == SourceCode::kMark && code_.tokens()[t].to >= at.to) return true;
        return names_.contains(at.from) && at.to == code_.end_of(at.from);
    }

    // Whether a number written there means the same as the type it is made into (0 for an unsigned's 0).
    bool same_number(u32 i, std::string_view to) const {
        bool minus = false;
        if (kind(i) == "UnaryOperator" && says(nodes_[i].rest, "'-'")) minus = true, i = first(i);
        if (kind(i) != "IntegerLiteral") return false;
        const std::string_view after = typed(nodes_[i].rest).after;
        u64 v = 0;
        for (const char c : after.substr(std::min<size_t>(1, after.size()))) {
            if (c < '0' || c > '9' || v > (1ull << 40)) break;
            v = v * 10 + static_cast<u64>(c - '0');
        }
        if (to == "bool" || (minus && (to.starts_with("unsigned") || to == "char"))) return false;
        return v <= (to.find("char") != std::string_view::npos ? 127u : to.find("short") != std::string_view::npos ? 32767u : ~0u >> 1);
    }

    // What a node makes its kid into, where that is a conversion (false: nothing to write).
    struct Made {
        CxxType type;
        CxxFacts::How how = CxxFacts::How::kCast;
        u32 of = kNone;  // the node it is made of
    };
    bool made(u32 i, Made* m) const {
        const ClangNode& r = nodes_[i];
        const Typed t = typed(r.rest);
        const u32 kid = first(i);
        if (r.kind == "ImplicitCastExpr") {
            if (says(t.after, "part_of_explicit_cast") || kid == kNone) return false;
            const std::string_view how = cast_kind(t.after);
            if (how == "ConstructorConversion") {
                *m = {type(t), CxxFacts::How::kConstruct, kid};
                return true;
            }
            if (how == "UserDefinedConversion") {
                // (A lambda's to a pointer is written by the class it becomes: `pointer`.)
                u32 k = kid;
                while (any_of(kind(k), {"CXXBindTemporaryExpr", "ExprWithCleanups", "MaterializeTemporaryExpr"})) k = first(k);
                const u32 member = kind(k) == "CXXMemberCallExpr" ? first(k) : kNone, object = member == kNone ? kNone : first(member);
                if (object == kNone || typed(nodes_[object].rest).full.contains("(lambda at ")) return false;
                *m = {value_type(k), CxxFacts::How::kOperator, object};
                return true;
            }
            if (any_of(how, {"DerivedToBase", "UncheckedDerivedToBase"}) && kind(parent_[i]) == "MemberExpr") return false;
            if (how == "IntegralCast" && same_number(kid, t.full)) return false;
            if (!any_of(how, {"IntegralCast", "IntegralToFloating", "FloatingToIntegral", "FloatingCast", "IntegralToBoolean", "FloatingToBoolean", "PointerToBoolean", "MemberPointerToBoolean", "BooleanToSignedIntegral",
                              "BitCast", "DerivedToBase", "BaseToDerivedMemberPointer", "DerivedToBaseMemberPointer", "FloatingRealToComplex", "IntegralRealToComplex", "VectorSplat", "FixedPointToBoolean"}))
                return false;
            *m = {value_type(i), CxxFacts::How::kCast, kid};
            return true;
        }
        if (r.kind != "CXXConstructExpr" || says(t.after, "elidable")) return false;
        // A constructor nothing in the source names: its one argument is all
        // there is of it, or its { } a list. (Not a copy, a conversion of a
        // class to itself, nor a cast's, which says so itself.)
        const u32 up = parent_[i];
        const CxxSpan at = span(i);
        if (!at.known()) return false;
        u32 above = up;
        while (any_of(kind(above), {"CXXBindTemporaryExpr", "ExprWithCleanups", "MaterializeTemporaryExpr"}) || (kind(above) == "ImplicitCastExpr" && cast_kind(typed(nodes_[above].rest).after) == "NoOp")) above = parent_[above];
        if (kind(above) == "ImplicitCastExpr" || any_of(kind(above), {"CXXFunctionalCastExpr", "CXXStaticCastExpr", "CStyleCastExpr", "CXXNewExpr", "LambdaExpr"})) return false;
        if (source_[at.from] == '{') {
            if (kind(above).ends_with("Decl") || kind(above) == "CXXCtorInitializer") return false;
        } else if (kid == kNone || kind(kid) == "CXXDefaultArgExpr" || span(kid) != at) {
            return false;
        } else {
            auto bare = [&](std::string_view s) { return cxx_type_text(qualified(s.starts_with("const ") ? s.substr(6) : s)); };
            if (bare(typed(nodes_[kid].rest).full) == bare(t.full)) return false;
        }
        *m = {type(t), CxxFacts::How::kConstruct, kid};
        return true;
    }
    void conversion(u32 i) {
        Made m;
        if (!made(i, &m) || !m.type.known()) return;
        const CxxSpan at = m.how == CxxFacts::How::kOperator ? span(m.of) : span(i);
        if (!at.known() || is_name(at)) return;
        // (A macro's argument used twice has it twice.)
        if (!seen_.insert({at.from, at.to, m.type.full + static_cast<char>(m.how)}).second) return;
        facts_.conversions.push_back({at, m.type, m.how, i});
    }
    void compound(u32 i) {
        const Typed t = typed(nodes_[i].rest);
        const size_t sign = t.after.find('\''), end = sign == std::string_view::npos ? sign : t.after.find("='", sign);
        const std::vector<u32> k = kids(i);
        if (end == std::string_view::npos || k.size() != 2 || kind(k[0]) != "DeclRefExpr") return;
        const size_t result = t.after.find("ComputeResultTy=");
        if (result == std::string_view::npos) return;
        const Typed worked = typed(t.after.substr(result));
        CxxFacts::Compound c{span(i), span(k[0]), span(k[1]), std::string(t.after.substr(sign + 1, end - sign - 1)), type(worked), type(t), i};
        if (worked.full == t.full || !c.at.known() || !c.left.known() || !c.right.known() || !seen_.insert({c.at.from, c.at.to, "="}).second) return;
        facts_.compounds.push_back(std::move(c));
    }

    // ------------------------------------------------ temporaries

    bool in_cleanups(u32 i) const {  // (one that an ExprWithCleanups around it already told of)
        for (u32 up = parent_[i]; up != kNone; up = parent_[up]) {
            if (kind(up) == "ExprWithCleanups") return true;
            if (kind(up).ends_with("Stmt") || kind(up).ends_with("Decl") || kind(up) == "LambdaExpr") return false;
        }
        return false;
    }
    // The object a MaterializeTemporaryExpr is of, where it has a destructor and nothing in the source says T(...) for it.
    u32 object(u32 i) const {
        u32 k = first(i);
        while (kind(k) == "ImplicitCastExpr" && any_of(cast_kind(typed(nodes_[k].rest).after), {"NoOp", "ConstructorConversion", "UserDefinedConversion"})) k = first(k);
        if (kind(k) != "CXXBindTemporaryExpr" || kind(first(k)) == "CXXTemporaryObjectExpr" || kind(first(k)) == "LambdaExpr") return kNone;
        return typed(nodes_[k].rest).full.contains('[') ? kNone : k;
    }
    // Whether an expression is a statement of its own, or what a return gives.
    bool is_statement(u32 i) const {
        const CxxSpan at = span(i);
        if (!at.known()) return false;
        const u32 t = code_.token_at(at.from);
        const std::string_view up = kind(parent_[i]), before = t ? code_.word(t - 1) : std::string_view();
        if (t == kNone || code_.word(code_.token_from(at.to)) != ";") return false;
        if (up == "ReturnStmt" || up == "CompoundStmt" || up == "CaseStmt" || up == "DefaultStmt" || up == "LabelStmt") return true;
        return any_of(up, {"IfStmt", "WhileStmt", "DoStmt", "ForStmt", "CXXForRangeStmt"}) && any_of(before, {")", "else", "do"});
    }
    void full_expression(u32 i) {
        // Its parts as steps, a node each, and which of them are temporaries.
        std::vector<CxxStep> steps;
        std::vector<u32> found;
        std::vector<std::pair<u32, u32>> above;  // (nodes, and their steps)
        for (u32 k = i; k < past_[i];) {
            const ClangNode& r = nodes_[k];
            if (skipped(k) || (k != i && r.kind == "ExprWithCleanups")) {
                k = past_[k];
                continue;
            }
            while (!above.empty() && past_[above.back().first] <= k) above.pop_back();
            CxxStep s;
            if (!above.empty()) s.parent = above.back().second, s.nth = nth_[k];
            step(k, &s);
            const u32 of = r.kind == "MaterializeTemporaryExpr" ? object(k) : kNone;
            if (of != kNone && span(k).known()) found.push_back(k), s.temporary = !typed(r.rest).after.contains("extended by");
            above.push_back({k, static_cast<u32>(steps.size())});
            steps.push_back(s);
            ++k;
        }
        if (found.empty()) return;
        const bool name = is_statement(i) && cxx_can_name(steps);
        // (In the order they are made: one inside another before it.)
        std::ranges::sort(found, [&](u32 a, u32 b) { return past_[a] != past_[b] ? past_[a] < past_[b] : a > b; });
        for (const u32 k : found) {
            const Typed t = typed(nodes_[k].rest);
            CxxFacts::Temporary temp{span(k), type(typed(nodes_[object(k)].rest)), t.after.starts_with(" xvalue"), name ? CxxFacts::Life::kStatement : CxxFacts::Life::kInPlace, k};
            if (const size_t by = t.after.find("extended by"); by != std::string_view::npos) {
                if (t.after.contains("'__range")) {
                    // (The range itself is what its variable is declared with.)
                    const u32 up = kind(i) == "ExprWithCleanups" ? parent_[i] : parent_[k];
                    if (parent_[k] == up || parent_[k] == i) continue;
                    temp.life = CxxFacts::Life::kExtended;
                } else {
                    u32 var = parent_[k];
                    while (var != kNone && !kind(var).ends_with("Decl")) var = parent_[var];
                    const bool block = var != kNone && kind(parent_[var]) == "DeclStmt" && kind(parent_[parent_[var]]) == "CompoundStmt" && kids(parent_[var]).size() == 1;
                    temp.life = block && !says(typed(nodes_[var].rest).after, "static") && !says(typed(nodes_[var].rest).after, "constexpr") ? CxxFacts::Life::kExtended : CxxFacts::Life::kInPlace;
                }
            }
            if (seen_.insert({temp.at.from, temp.at.to, "temporary"}).second) facts_.temporaries.push_back(std::move(temp));
        }
    }
    void step(u32 i, CxxStep* s) const {
        const std::string_view k = kind(i), rest = nodes_[i].rest;
        auto sign = [&] {  // ('int' lvalue '+=')
            const std::string_view after = typed(rest).after;
            const size_t at = after.find('\'');
            return at == std::string_view::npos ? std::string_view() : after.substr(at + 1, after.find('\'', at + 1) - at - 1);
        };
        auto assigns = [](std::string_view w) { return w.ends_with('=') && !any_of(w, {"==", "!=", "<=", ">="}); };
        if (k == "CallExpr" || k == "CXXMemberCallExpr") {
            s->acts = true, s->order = CxxStep::kCall;
        } else if (k == "CXXOperatorCallExpr") {
            const std::string_view w = sign();
            s->acts = true;
            s->order = assigns(w) ? CxxStep::kRightFirst : any_of(w, {"<<", ">>", ",", "->*", "[]", "()"}) ? CxxStep::kLeftFirst : CxxStep::kAny;
        } else if (k == "BinaryOperator") {
            const std::string_view w = sign();
            s->acts = w == "=";
            s->order = w == "=" ? CxxStep::kRightFirst : any_of(w, {"&&", "||"}) ? CxxStep::kPerhaps : any_of(w, {",", "<<", ">>", ".*", "->*"}) ? CxxStep::kLeftFirst : CxxStep::kAny;
        } else if (k == "CompoundAssignOperator") {
            s->acts = true, s->order = CxxStep::kRightFirst;
        } else if (k == "UnaryOperator") {
            s->acts = sign() == "++" || sign() == "--";
        } else if (k == "CXXConstructExpr" || k == "CXXTemporaryObjectExpr") {
            s->acts = true, s->order = says(typed(rest).after, "list") ? CxxStep::kLeftFirst : CxxStep::kAny;
        } else if (k == "InitListExpr" || k == "ArraySubscriptExpr") {
            s->order = CxxStep::kLeftFirst;
        } else if (any_of(k, {"ConditionalOperator", "BinaryConditionalOperator", "LambdaExpr", "StmtExpr", "CoawaitExpr", "CoyieldExpr"})) {
            s->acts = true, s->order = CxxStep::kPerhaps;
        } else if (any_of(k, {"CXXNewExpr", "CXXDeleteExpr", "CXXThrowExpr"})) {
            s->acts = true;
        }
    }

    // ------------------------------------------------ range loops

    u32 variable(u32 statement) const {  // (a DeclStmt's)
        const u32 k = kind(statement) == "DeclStmt" ? first(statement) : kNone;
        return kind(k) == "VarDecl" || kind(k) == "DecompositionDecl" ? k : kNone;
    }
    void loop(u32 i) {
        const std::vector<u32> k = kids(i);
        const u32 at = nodes_[i].begin;
        if (k.size() != 8 || nodes_[i].away || at == kNone || in_directive(at) || !seen_.insert({at, 0, "for"}).second) return;
        const u32 range = variable(k[1]), begin = variable(k[2]), end = variable(k[3]), item = variable(k[6]);
        if (range == kNone || item == kNone) return;
        if (begin == kNone || end == kNone) return void(++facts_.dependent);
        if (nodes_[k[2]].rest.contains("co_await") || code_.word(shape_.next(code_.token_at(at))) == "co_await") return;
        CxxFacts::Loop l;
        l.at = at;
        l.range = declared(range);
        l.begin = declared(begin);
        l.end = declared(end);
        l.item = declared(item);
        l.begins = made_by(begin, "begin"), l.ends = made_by(end, "end");
        // What *__begin is made into on its way to the item.
        for (u32 n = first(item); n != kNone && any_of(kind(n), {"ExprWithCleanups", "MaterializeTemporaryExpr", "CXXBindTemporaryExpr", "ImplicitCastExpr", "CXXConstructExpr"}); n = first(n)) {
            Made m;
            if (!made(n, &m)) continue;
            l.converts = m.type, l.how = m.how;
            break;
        }
        facts_.loops.push_back(std::move(l));
    }
    // How a loop's begin or end is come by: %.end(), end(%), or the array's own.
    std::string made_by(u32 var, std::string_view name) const {
        for (u32 k = var + 1; k < past_[var]; ++k) {
            if (kind(k) == "MemberExpr" && (says(nodes_[k].rest, "." + std::string(name)))) return "%." + std::string(name) + "()";
            if (kind(k) == "CallExpr") return std::string(name) + "(%)";
            if (kind(k) == "IntegerLiteral") return "% + " + std::string(str_trim(typed(nodes_[k].rest).after));
        }
        return "%";
    }

    // ------------------------------------------------ lambdas

    u32 lambda_of(std::string_view type) const {  // (one in facts_, by its (lambda at sum.cpp:14:14))
        const size_t at = type.find("(lambda at ");
        if (at == std::string_view::npos) return kNone;
        const std::string name = cxx_type_text(type.substr(at, type.find(')', at) + 1 - at));
        const auto it = by_name_.find(name);
        return it == by_name_.end() ? kNone : it->second;
    }
    void lambda(u32 i) {
        const u32 at = nodes_[i].begin, t = at == kNone ? kNone : code_.token_at(at);
        const CxxShape::Lambda* const shape = nodes_[i].away || t == kNone ? nullptr : shape_.lambda_at(t);
        const std::vector<u32> k = kids(i);
        if (!shape || in_directive(at) || k.size() < 2 || kind(k[0]) != "CXXRecordDecl" || !seen_.insert({at, 0, "["}).second) return;
        CxxFacts::Lambda l;
        l.at = at, l.order = i;
        // The captures as they are written, then those a [=] or [&] adds: each a member of its class.
        std::vector<std::string> names;
        for (u32 c = shape->open + 1; c < shape->close;) {
            u32 to = c;
            while (to < shape->close && code_.word(to) != ",") to = code_.tokens()[to].match != kNone && code_.tokens()[to].match > to ? code_.tokens()[to].match + 1 : to + 1;
            for (u32 w = c; w < to; ++w)
                if (code_.tokens()[w].kind == SourceCode::kWord) {
                    names.emplace_back(code_.word(w));
                    break;
                }
            c = to + 1;
        }
        size_t n = 0;
        for (u32 m = k[0] + 1; m < past_[k[0]]; m = past_[m]) {
            const Typed as = typed(nodes_[m].rest);
            if (kind(m) == "FieldDecl") {
                CxxFacts::Capture c;
                const u32 from = n + 1 < k.size() - 1 ? k[n + 1] : kNone;
                c.name = n < names.size() ? names[n] : from == kNone ? std::string() : captured(from);
                c.type = type(as);
                // (`this` by reference: the member is the pointer.)
                c.ref = c.name == "this" ? as.full.ends_with('*') || as.full.ends_with("*const") : as.full.ends_with('&');
                if (c.type.full == "auto" || c.type.name.contains("auto")) c.type = {};
                l.captures.push_back(std::move(c));
                ++n;
            }
            u32 method = kind(m) == "CXXMethodDecl" ? m : kNone;
            if (kind(m) == "FunctionTemplateDecl")
                for (u32 f = m + 1; f < past_[m] && method == kNone; f = past_[f])
                    if (kind(f) == "CXXMethodDecl") method = f;
            if (method == kNone || !nodes_[method].rest.contains("operator()") || l.result.known()) continue;
            const Typed call = typed(nodes_[method].rest);
            l.is_constexpr = says(call.after, "constexpr") || says(nodes_[method].rest.substr(0, nodes_[method].rest.find('\'')), "constexpr");
            auto result = [](std::string_view s) {  // (what is before the parameters)
                int deep = 0;
                for (size_t c = 0; c < s.size(); ++c) {
                    if (s[c] == '<') ++deep;
                    else if (s[c] == '>') --deep;
                    else if (s[c] == '(' && !deep) return str_trim(s.substr(0, c));
                }
                return std::string_view();
            };
            Typed r = call;
            r.as = result(call.as), r.full = result(call.full);
            if (!r.full.empty()) l.result = type(r);
        }
        by_name_[class_of(at)] = static_cast<u32>(facts_.lambdas.size());
        by_node_[i] = static_cast<u32>(facts_.lambdas.size());
        facts_.lambdas.push_back(std::move(l));
    }
    std::string class_of(u32 at) const {
        const IrPlace p = code_.place(at);
        return cxx_lambda_name(p.line, p.col + 1);
    }
    std::string captured(u32 init) const {
        for (u32 k = init; k < past_[init]; ++k) {
            if (kind(k) == "CXXThisExpr") return "this";
            if (kind(k) != "DeclRefExpr") continue;
            // ('int' lvalue Var 0x55 'c' 'int')
            const std::string_view after = typed(nodes_[k].rest).after;
            const size_t at = after.find('\'');
            return at == std::string_view::npos ? std::string() : std::string(after.substr(at + 1, after.find('\'', at + 1) - at - 1));
        }
        return {};
    }
    void self(u32 i) {
        const ClangNode& r = nodes_[i];
        if (r.away || r.begin == kNone || in_directive(r.begin)) return;
        for (u32 up = parent_[i], from = i; up != kNone; from = up, up = parent_[up]) {
            // (In what a lambda captures it is the function's own, or the lambda's around that.)
            if (kind(up) != "LambdaExpr" || past_[from] != past_[up]) continue;
            const auto it = by_node_.find(up);
            if (it != by_node_.end() && seen_.insert({r.begin, 0, "this"}).second) facts_.lambdas[it->second].self.push_back({r.begin, says(r.rest, "implicit")});
            return;
        }
    }
    // f.operator void (*)(int) of a lambda, its call the pointer.
    void pointer(u32 i) {
        const u32 object = first(i), call = parent_[i];
        if (object == kNone || kind(call) != "CXXMemberCallExpr" || !nodes_[i].rest.contains("operator ")) return;
        // (The lambda itself there, which is read after this, or a variable of it.)
        u32 k = object;
        while (any_of(kind(k), {"ImplicitCastExpr", "MaterializeTemporaryExpr", "CXXBindTemporaryExpr", "ParenExpr"})) k = first(k);
        pointers_.push_back({kind(k) == "LambdaExpr" ? k : kNone, typed(nodes_[object].rest).full, type(typed(nodes_[call].rest))});
    }
    void take_pointers() {
        for (const Pointer& p : pointers_) {
            const auto it = by_node_.find(p.lambda);
            if (const u32 l = it != by_node_.end() ? it->second : lambda_of(p.type); l != kNone) facts_.lambdas[l].pointer = p.to;
        }
    }

    struct Pointer {
        u32 lambda = kNone;  // its node, where the pointer is taken from it at once
        std::string_view type;
        CxxType to;
    };
    std::string_view source_;
    const SourceCode& code_;
    CxxShape shape_;
    std::vector<ClangNode> nodes_;
    std::vector<u32> parent_, nth_, past_;  // (past_: the first node after one's kids)
    std::set<std::string_view> words_;
    std::unordered_map<std::string_view, std::string_view> spaces_;
    std::set<u32> names_;
    std::set<std::tuple<u32, u32, std::string>> seen_;
    std::unordered_map<std::string, u32> by_name_;
    std::unordered_map<u32, u32> by_node_;
    std::vector<Pointer> pointers_;
    CxxFacts facts_;
};

CxxFacts read(std::string_view output, std::string_view source, const SourceCode& code) {
    return Reader(output, source, code).read();
}

}  // namespace

BLIT_CXX_READER(clang, 100, {
    .name = "Clang",
    .ir = "clang-ast",
    .command = [](std::vector<std::string> command) {
        const std::vector<std::string> with{"-fsyntax-only", "-fno-color-diagnostics", "-Xclang", "-ast-dump"};
        command.insert(command.begin() + 1, with.begin(), with.end());
        return command;
    },
    .errors = {"-ferror-limit=0", "-fno-color-diagnostics"},
    .read = read,
})

}  // namespace blit
