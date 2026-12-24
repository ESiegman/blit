#include "cxxshape.hpp"

#include <algorithm>
#include <initializer_list>
#include <string_view>

namespace blit {
namespace {

constexpr int kDeepest = 200;  // (statements inside one another: what a worker's stack has room for)

bool any_of(std::string_view w, std::initializer_list<std::string_view> list) { return std::ranges::find(list, w) != list.end(); }

}  // namespace

CxxShape::CxxShape(const SourceCode& code) : code_(code), directive_(code.tokens().size()) {
    const std::vector<SourceCode::Token>& all = code.tokens();
    for (u32 t = 0; t < all.size(); ++t) {
        if (code.word(t) != "#") continue;
        const std::string_view text = code.text();
        const size_t line = all[t].at ? text.rfind('\n', all[t].at - 1) + 1 : 0;  // (npos + 1: 0)
        if (text.find_first_not_of(" \t", line) != all[t].at) continue;
        size_t end = std::min(text.find('\n', all[t].at), text.size());
        while (end < text.size() && end > 0 && (text[end - 1] == '\\' || (text[end - 1] == '\r' && end > 1 && text[end - 2] == '\\'))) end = std::min(text.find('\n', end + 1), text.size());
        while (t < all.size() && all[t].at < end) directive_[t++] = true;
        --t;
    }
    scope(first(0), static_cast<u32>(all.size()), false);
}

u32 CxxShape::next(u32 token) const {
    ++token;
    while (token < directive_.size() && directive_[token]) ++token;
    return token;
}

// The bracket that closes one, `end` where none does.
u32 CxxShape::match(u32 t, u32 end) const {
    const u32 m = code_.tokens()[t].match;
    return m == kNone || m <= t || m >= end ? end : m;
}

// Past what a < of template arguments opens (kNone: it is no such bracket).
u32 CxxShape::angles(u32 t, u32 end) const {
    int depth = 0;
    for (; t < end; t = next(t)) {
        const std::string_view w = code_.word(t);
        if (w == "<") ++depth;
        else if (w == ">") --depth;
        else if (w == ">>") depth -= 2;
        else if (w == "(" || w == "[" || w == "{") t = match(t, end);
        else if (w == ";" || w == ")" || w == "]" || w == "}") return kNone;
        if (depth <= 0) return next(t);
        if (t >= end) break;
    }
    return kNone;
}

void CxxShape::scope(u32 t, u32 end, bool in_class) {
    if (++deep_ > kDeepest) return void(--deep_);
    while (t < end) {
        if (is(t, ";") || is(t, "}")) {
            t = next(t);
        } else if (in_class && any_of(code_.word(t), {"public", "protected", "private"}) && is(next(t), ":")) {
            t = next(next(t));
        } else {
            const size_t k = declarations_.size();
            if (!in_class) declarations_.push_back({t, end, false});
            const u32 to = std::max(declaration(t, end), next(t));
            if (!in_class) declarations_[k].to = to;
            t = to;
        }
    }
    --deep_;
}

// A declaration outside functions: past it. (A namespace's holds others.)
u32 CxxShape::declaration(u32 t, u32 end) {
    bool space = false, type = false, call = false, value = false, inits = false;
    for (u32 last = kNone; t < end;) {
        const std::string_view w = code_.word(t);
        const u32 before = last;
        last = t;
        if (w == ";") return next(t);
        if (w == "}") return t;
        if (w == "template" && is(next(t), "<")) {
            const u32 past = angles(next(t), end);
            t = past == kNone ? next(t) : past;
        } else if (w == "requires" && is(next(t), "(")) {
            t = next(match(next(t), end));
        } else if (w == "(") {
            const u32 m = match(t, end);
            if (!value && before != kNone && !any_of(code_.word(before), {"alignas", "decltype", "explicit", "__attribute__", "__declspec", "noexcept", "requires"})) call = true;
            scan(next(t), m);
            t = next(last = m);
        } else if (w == "[") {
            t = value ? lambda(t, end) : next(match(t, end));
        } else if (w == "{") {
            const u32 m = match(t, end);
            if (space) return scope(next(t), m, false), next(m);
            if (type && !call && !value) {
                scope(next(t), m, true);
            } else if (value || !call || (inits && before != kNone && (code_.tokens()[before].kind == SourceCode::kWord || is(before, ">")))) {
                scan(next(t), m);
            } else {
                block(t, m);
                if (!is(next(m), "catch")) return next(m);
            }
            t = next(last = m);
        } else {
            if (w == "namespace" || (w == "extern" && next(t) < end && code_.tokens()[next(t)].kind == SourceCode::kString && is(next(next(t)), "{"))) space = true;
            else if (w == "class" || w == "struct" || w == "union") type = true, call = false;
            else if (w == "=" && !(before != kNone && is(before, "operator"))) value = true;
            else if (w == ":" && call) inits = true;
            t = next(t);
        }
    }
    return end;
}

void CxxShape::block(u32 open, u32 close) {
    for (u32 t = next(open); t < close;) t = std::max(statement(t, close, true), next(t));
}

u32 CxxShape::statement(u32 t, u32 end, bool direct) {
    if (t >= end) return end;
    if (++deep_ > kDeepest) return --deep_, end;
    const size_t at = statements_.size();
    statements_.push_back({t, end, direct});
    const std::string_view w = code_.word(t);
    u32 to = next(t);
    if (w == "{") {
        const u32 m = match(t, end);
        block(t, m);
        to = next(m);
    } else if (w == "if" || w == "while" || w == "switch" || w == "for") {
        while (to < end && any_of(code_.word(to), {"constexpr", "consteval", "co_await", "!"})) to = next(to);
        if (is(to, "(")) {
            const u32 m = match(to, end);
            scan(next(to), m);
            to = next(m);
        }
        to = statement(to, end, false);
        if (w == "if" && to < end && is(to, "else")) to = statement(next(to), end, false);
    } else if (w == "do") {
        to = simple(statement(to, end, false), end);
    } else if (w == "try") {
        to = statement(to, end, false);
        while (to < end && is(to, "catch")) {
            to = next(to);
            if (is(to, "(")) to = next(match(to, end));
            to = statement(to, end, false);
        }
    } else if (w == "case" || w == "default") {
        while (to < end && !any_of(code_.word(to), {":", ";", "{", "}"})) to = is(to, "(") ? next(match(to, end)) : next(to);
        if (is(to, ":")) to = next(to);
    } else if (code_.tokens()[t].kind == SourceCode::kWord && is(to, ":")) {
        to = next(to);
    } else if (w != ";") {
        to = simple(t, end);
    }
    statements_[at].to = std::min(to, end);
    --deep_;
    return to;
}

// An expression's or a declaration's statement: past its semicolon.
u32 CxxShape::simple(u32 t, u32 end) {
    bool type = false, value = false;
    while (t < end) {
        const std::string_view w = code_.word(t);
        if (w == ";") return next(t);
        if (w == "}") return t;
        if (w == "(" || w == "{") {
            const u32 m = match(t, end);
            if (w == "{" && type && !value) scope(next(t), m, true);
            else scan(next(t), m);
            value |= w == "(";
            t = next(m);
        } else if (w == "[") {
            t = lambda(t, end);
        } else {
            type |= w == "struct" || w == "class" || w == "union";
            value |= w == "=";
            t = next(t);
        }
    }
    return end;
}

void CxxShape::scan(u32 t, u32 end) {
    while (t < end) t = is(t, "[") ? lambda(t, end) : next(t);
}

// The lambda a [ starts, its body's statements read: past it (past the [, where it starts none).
u32 CxxShape::lambda(u32 t, u32 end) {
    if (t > 0) {
        const SourceCode::Token& before = code_.tokens()[t - 1];
        const std::string_view w = code_.word(t - 1);
        if (w == ")" || w == "]" || before.kind == SourceCode::kNumber || before.kind == SourceCode::kString || is(next(t), "[")) return next(t);
        if (before.kind == SourceCode::kWord && !any_of(w, {"return", "co_return", "co_yield", "co_await", "throw", "case", "else", "do", "and", "or", "not"})) return next(t);
    }
    Lambda l;
    l.open = t;
    l.close = match(t, end);
    if (l.close >= end) return next(t);
    u32 k = next(l.close);
    if (k < end && is(k, "<")) {
        const u32 past = angles(k, end);
        if (past == kNone) return next(t);
        l.types = k, l.types_end = past - 1;
        k = past;
    }
    if (k < end && is(k, "(")) l.params = k, l.params_end = match(k, end), k = next(l.params_end);
    while (k < end && !is(k, "{")) {
        if (any_of(code_.word(k), {";", ")", "]", "}", "=", ":", "?", "+", "."})) return next(t);
        k = is(k, "(") || is(k, "[") ? next(match(k, end)) : next(k);
    }
    if (k >= end) return next(t);
    l.body = k, l.body_end = match(k, end);
    if (l.body_end >= end) return next(t);
    lambdas_.push_back(l);
    scan(next(t), l.close);  // (its captures can start with one of their own)
    if (l.params != kNone) scan(next(l.params), l.params_end);
    block(l.body, l.body_end);
    return next(l.body_end);
}

const CxxShape::Statement* CxxShape::statement_at(u32 token, bool direct) const {
    const Statement* best = nullptr;
    for (const Statement& s : statements_)
        if (s.from <= token && token < s.to && (s.direct || !direct) && (!best || s.to - s.from <= best->to - best->from)) best = &s;
    return best;
}

u32 CxxShape::declaration_at(u32 token) const {
    u32 at = kNone;
    for (const Statement& d : declarations_)
        if (d.from <= token && token < d.to) at = d.from;  // (the innermost comes last)
    return at;
}

const CxxShape::Lambda* CxxShape::lambda_at(u32 open) const {
    const auto it = std::ranges::find(lambdas_, open, &Lambda::open);
    return it == lambdas_.end() ? nullptr : &*it;
}

const CxxShape::Lambda* CxxShape::lambda_of_body(u32 close) const {
    const auto it = std::ranges::find(lambdas_, close, &Lambda::body_end);
    return it == lambdas_.end() ? nullptr : &*it;
}

}  // namespace blit
