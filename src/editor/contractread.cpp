// A file's functions, variables and what is said of them, for contracts.hpp:
// the code's annotations by the tables below, and the comments beside them.
#include <algorithm>
#include <cctype>
#include <utility>

#include "contractexpr.hpp"
#include "contractparts.hpp"
#include "strutil.hpp"
#include "threadcalls.hpp"

namespace blit {

namespace {

using Rule = ContractRule;
using Strings = std::vector<std::string>;

template <size_t N>
bool one_of(std::string_view w, const std::string_view (&list)[N]) {
    return std::ranges::find(list, w) != std::end(list);
}
bool name_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// ---------------------------------------------------------------- annotations

// Words written on a declaration, and the rule each is: Clang's thread
// annotations as its attributes, as the macros its documentation gives (a
// project's own prefix before them is passed over: ABSL_GUARDED_BY) and by
// their older names, Linux's, and the attributes of C, C++ and GCC.
struct Annotation {
    std::string_view name;
    Rule::What what;
    Rule::Column column = Rule::kThreads;
    Rule::From from = Rule::kAnnotation;
};
constexpr Annotation kAnnotations[] = {
    {"REQUIRES", Rule::kHolds}, {"REQUIRES_SHARED", Rule::kHoldsShared}, {"EXCLUSIVE_LOCKS_REQUIRED", Rule::kHolds}, {"SHARED_LOCKS_REQUIRED", Rule::kHoldsShared},
    {"requires_capability", Rule::kHolds}, {"requires_shared_capability", Rule::kHoldsShared}, {"exclusive_locks_required", Rule::kHolds}, {"shared_locks_required", Rule::kHoldsShared},
    {"EXCLUDES", Rule::kNotHolding}, {"LOCKS_EXCLUDED", Rule::kNotHolding}, {"locks_excluded", Rule::kNotHolding},
    {"ACQUIRE", Rule::kTakes}, {"ACQUIRE_SHARED", Rule::kTakesShared}, {"EXCLUSIVE_LOCK_FUNCTION", Rule::kTakes}, {"SHARED_LOCK_FUNCTION", Rule::kTakesShared},
    {"acquire_capability", Rule::kTakes}, {"acquire_shared_capability", Rule::kTakesShared}, {"exclusive_lock_function", Rule::kTakes}, {"shared_lock_function", Rule::kTakesShared},
    {"RELEASE", Rule::kLetsGo}, {"RELEASE_SHARED", Rule::kLetsGo}, {"RELEASE_GENERIC", Rule::kLetsGo}, {"UNLOCK_FUNCTION", Rule::kLetsGo},
    {"release_capability", Rule::kLetsGo}, {"release_shared_capability", Rule::kLetsGo}, {"release_generic_capability", Rule::kLetsGo}, {"unlock_function", Rule::kLetsGo},
    {"TRY_ACQUIRE", Rule::kMayTake}, {"TRY_ACQUIRE_SHARED", Rule::kMayTake}, {"EXCLUSIVE_TRYLOCK_FUNCTION", Rule::kMayTake}, {"SHARED_TRYLOCK_FUNCTION", Rule::kMayTake},
    {"try_acquire_capability", Rule::kMayTake}, {"try_acquire_shared_capability", Rule::kMayTake},
    {"ASSERT_CAPABILITY", Rule::kTakes}, {"ASSERT_SHARED_CAPABILITY", Rule::kTakesShared}, {"ASSERT_EXCLUSIVE_LOCK", Rule::kTakes}, {"ASSERT_SHARED_LOCK", Rule::kTakesShared},
    {"assert_capability", Rule::kTakes}, {"assert_shared_capability", Rule::kTakesShared},
    {"NO_THREAD_SAFETY_ANALYSIS", Rule::kUnchecked}, {"no_thread_safety_analysis", Rule::kUnchecked},
    {"SCOPED_CAPABILITY", Rule::kGuards}, {"SCOPED_LOCKABLE", Rule::kGuards}, {"scoped_lockable", Rule::kGuards},
    {"__must_hold", Rule::kHolds}, {"__must_hold_shared", Rule::kHoldsShared}, {"__acquires", Rule::kTakes}, {"__acquires_shared", Rule::kTakesShared}, {"__releases", Rule::kLetsGo}, {"__releases_shared", Rule::kLetsGo},
    {"nonnull", Rule::kCondition, Rule::kBefore, Rule::kAttribute}, {"__nonnull", Rule::kCondition, Rule::kBefore, Rule::kAttribute}, {"__nonnull__", Rule::kCondition, Rule::kBefore, Rule::kAttribute},
    {"returns_nonnull", Rule::kSaid, Rule::kAfter, Rule::kAttribute},
    {"nodiscard", Rule::kMustUse, Rule::kErrors, Rule::kAttribute}, {"warn_unused_result", Rule::kMustUse, Rule::kErrors, Rule::kAttribute}, {"__warn_unused_result__", Rule::kMustUse, Rule::kErrors, Rule::kAttribute}, {"__must_check", Rule::kMustUse, Rule::kErrors, Rule::kAttribute},
};
// The same on a variable: GUARDED_BY(mu_).
enum class Guard : u8 { kNone, kGuarded, kPointee, kBefore, kAfter };
constexpr std::pair<std::string_view, Guard> kGuarding[] = {
    {"GUARDED_BY", Guard::kGuarded}, {"guarded_by", Guard::kGuarded}, {"__guarded_by", Guard::kGuarded},
    {"PT_GUARDED_BY", Guard::kPointee}, {"pt_guarded_by", Guard::kPointee}, {"__pt_guarded_by", Guard::kPointee},
    {"ACQUIRED_BEFORE", Guard::kBefore}, {"acquired_before", Guard::kBefore}, {"ACQUIRED_AFTER", Guard::kAfter}, {"acquired_after", Guard::kAfter},
};

// The longest row whose name a word is, a macro's prefix aside.
bool names_it(std::string_view w, std::string_view row) {
    if (w == row) return true;
    return std::isupper(static_cast<unsigned char>(row[0])) && w.size() > row.size() + 1 && w.ends_with(row) && w[w.size() - row.size() - 1] == '_';
}
const Annotation* annotation(std::string_view w) {
    const Annotation* best = nullptr;
    for (const Annotation& a : kAnnotations)
        if (names_it(w, a.name) && (!best || a.name.size() > best->name.size())) best = &a;
    return best;
}
Guard guarding(std::string_view w) {
    std::string_view best;
    Guard g = Guard::kNone;
    for (const auto& [n, what] : kGuarding)
        if (names_it(w, n) && n.size() > best.size()) best = n, g = what;
    return g;
}

// What a function may begin with that says a rule of it.
struct Assertion {
    std::string_view name;
    Rule::What what = Rule::kCondition;
};
constexpr Assertion kAssertions[] = {
    {"assert"}, {"Expects"}, {"contract_assert"}, {"configASSERT"}, {"__ASSERT_NO_MSG"}, {"g_assert"}, {"SDL_assert"}, {"Q_ASSERT"}, {"DCHECK"}, {"CHECK"}, {"ABSL_DCHECK"}, {"ABSL_CHECK"},
    {"lockdep_assert_held", Rule::kHolds}, {"lockdep_assert_held_write", Rule::kHolds}, {"lockdep_assert_held_read", Rule::kHoldsShared},
    {"lockdep_assert_irqs_disabled", Rule::kHolds}, {"AssertHeld", Rule::kHolds}, {"AssertReaderHeld", Rule::kHoldsShared},
};
const Assertion* assertion(std::string_view w) {
    const auto it = std::ranges::find(kAssertions, w, &Assertion::name);
    return it == std::end(kAssertions) ? nullptr : &*it;
}

// ---------------------------------------------------------------- types

constexpr std::string_view kPlainWords[] = {"const", "volatile", "struct", "class", "union", "enum", "typename", "static", "extern", "inline", "mutable", "constexpr", "constinit", "thread_local", "_Thread_local",
                                            "register", "restrict", "__restrict", "signed", "unsigned", "auto", "virtual", "explicit"};
constexpr std::string_view kNotTypes[] = {"return", "if", "else", "for", "while", "do", "switch", "case", "default", "break", "continue", "goto", "delete", "new", "throw", "try", "catch", "using", "typedef",
                                          "namespace", "template", "public", "private", "protected", "friend", "operator", "sizeof", "co_await", "co_return", "co_yield", "this", "and", "or", "not", "static_assert", "_Static_assert"};

}  // namespace

// ---------------------------------------------------------------- words

bool CodeWords::op(size_t i, std::string_view o) const {
    if (i >= k.size() || k[i].kind != SigToken::kMark || !t.substr(k[i].a).starts_with(o)) return false;
    return true;
}

size_t CodeWords::closed(size_t i, size_t end) const {
    i64 deep = 0;
    for (; i < end; ++i) {
        const std::string_view x = w(i);
        if (x == "(" || x == "[" || x == "{") ++deep;
        else if ((x == ")" || x == "]" || x == "}") && --deep <= 0) return i + 1;
    }
    return end;
}

size_t CodeWords::angles(size_t i, size_t end) const {
    if (w(i) != "<") return i;
    i64 deep = 0;
    for (size_t j = i; j < end && j < i + 200; ++j) {
        const std::string_view x = w(j);
        if (x == "<") ++deep;
        else if (x == ">") {
            if (!--deep) return j + 1;
        } else if (x == "(" || x == "[") {
            j = closed(j, end) - 1;
        } else if (x == ";" || x == "{" || x == "}" || x == "||") {
            return i;
        }
    }
    return i;
}

std::vector<std::pair<size_t, size_t>> CodeWords::parts(size_t open, size_t end) const {
    std::vector<std::pair<size_t, size_t>> out;
    const size_t shut = closed(open, end);
    size_t from = open + 1;
    for (size_t j = open + 1; j < shut; ++j) {
        const std::string_view x = w(j);
        if (j + 1 == shut || x == ",") {
            if (j > from) out.emplace_back(from, j);
            from = j + 1;
        } else if (x == "(" || x == "[" || x == "{") {
            j = closed(j, shut) - 1;
        } else if (x == "<" && j > from && name(j - 1)) {
            const size_t e = angles(j, shut);
            if (e > j && (w(e) == "(" || w(e) == "{" || w(e) == "::")) j = e - 1;  // (make<A, B>(...), not a < b, c > d)
        }
    }
    return out;
}

std::string CodeWords::text(size_t from, size_t to) const {
    std::string out;
    for (size_t i = from; i < to && i < k.size(); ++i) {
        if (i > from && k[i].a > k[i - 1].b) out += ' ';
        out += w(i);
    }
    return out;
}

size_t CodeWords::declared(size_t i, size_t end, Strings* types, bool* refers) const {
    if (!name(i) || one_of(w(i), kNotTypes)) return kNoWord;
    size_t last = kNoWord;
    bool typed = false, refs = false;
    const auto type = [&](size_t j) {
        typed = true;
        if (!one_of(w(j), kPlainWords)) types->emplace_back(w(j));
    };
    while (i < end) {
        const std::string_view x = w(i);
        if (name(i)) {
            if ((x == "alignas" || x == "_Alignas" || x == "decltype" || x == "__attribute__") && w(i + 1) == "(") {
                i = closed(i + 1, end);
                typed = typed || x == "decltype";
                continue;
            }
            if (last != kNoWord && (guarding(x) != Guard::kNone || annotation(x))) break;
            if (last != kNoWord) type(last);
            last = i++;
            if (w(i) == "<") {
                const size_t e = angles(i, end);
                if (e == i) return kNoWord;
                type(last);
                last = kNoWord;
                for (size_t j = i; j < e; ++j)
                    if (name(j) && w(j + 1) != "::" && !one_of(w(j), kPlainWords)) types->emplace_back(w(j));
                i = e;
            }
        } else if (x == "::") {
            if (last != kNoWord && i + 1 < end) last = kNoWord;  // (a namespace's or a class's name)
            ++i;
        } else if (x == "*" || x == "&" || x == "&&") {
            if (last == kNoWord && !typed) return kNoWord;
            if (last != kNoWord) type(last);
            last = kNoWord;
            refs = true;
            ++i;
        } else if (x == "[" && w(i + 1) == "[") {
            i = closed(i, end);
        } else {
            break;
        }
    }
    const std::string_view x = w(i);
    const bool ends = i >= end || x == ";" || x == "=" || x == "(" || x == "{" || x == "[" || x == ":" || x == "," || x == ")" || name(i);
    if (last == kNoWord || !typed || !ends || one_of(w(last), kNotTypes) || one_of(w(last), kPlainWords)) return kNoWord;
    if (refers) *refers = refs;
    return last;
}

std::string code_place(const CodeWords& c, size_t from, size_t to) {
    std::string out;
    bool of_any = false;
    while (from < to && (c.w(from) == "&" || c.w(from) == "*" || c.w(from) == "(")) {
        if (c.w(from) == "(") {  // ((*p).x)
            const size_t e = c.closed(from, to);
            const std::string in = code_place(c, from + 1, e - 1);
            if (in.empty()) return {};
            out = in;
            from = e;
            break;
        }
        ++from;
    }
    for (size_t i = from; i < to; ++i) {
        const std::string_view x = c.w(i);
        if (c.name(i)) {
            if (!out.empty() && out.back() != '.') return {};
            if (c.w(i + 1) == "::" && i + 1 < to) {
                if (out.empty()) of_any = true;
                ++i;
                continue;
            }
            if (x == "this") {
                if (c.w(i + 1) == "->" || c.w(i + 1) == ".") ++i;
                continue;
            }
            out += x;
        } else if (x == "." || x == "->") {
            if (out.empty()) return {};
            out += '.';
        } else if (x == "[") {
            const size_t e = c.closed(i, to);
            for (size_t j = i; j < e; ++j) out += c.w(j);
            i = e - 1;
        } else if (x == "(" && c.w(i + 1) == ")") {
            if (out.ends_with(".get")) out.resize(out.size() - 4);  // (a smart pointer's own)
            else out += "()";
            ++i;
        } else if (x == "::") {
            continue;
        } else {
            return {};
        }
    }
    return out.ends_with('.') ? std::string() : of_any && !out.empty() ? "*." + out : out;
}
std::string code_place(std::string_view text) {
    const CodeWords c(text, {0, text.size()});
    return code_place(c, 0, c.size());
}

std::string_view last_part(std::string_view place) {
    i64 deep = 0;
    for (size_t i = place.size(); i-- > 0;) {
        const char c = place[i];
        if (c == ')' || c == ']') ++deep;
        else if (c == '(' || c == '[') --deep;
        else if (c == '.' && deep == 0) return place.substr(i + 1);
    }
    return place;
}

bool lock_name(std::string_view name) {
    std::string n = str_lower(last_part(name));
    while (n.ends_with("()")) n.resize(n.size() - 2);
    while (n.ends_with('_')) n.pop_back();
    if (n.find("block") != std::string::npos || n.find("clock") != std::string::npos || n.find("unlock") != std::string::npos) {
        return n.ends_with("_lock") || n.ends_with("mutex");
    }
    return n.find("mutex") != std::string::npos || n.find("lock") != std::string::npos || n.find("mtx") != std::string::npos || n == "mu" || n.ends_with("_mu") || n.ends_with("_sem") || n == "sem" || n == "cs" || n.ends_with("_cs");
}

u32 ContractFile::line_at(u64 at) const { return static_cast<u32>(std::ranges::upper_bound(line_starts, at) - line_starts.begin()); }
u32 ContractFile::col_at(u64 at) const { return static_cast<u32>(at - line_starts[line_at(at) - 1]) + 1; }

std::string ContractFile::cls_of(const Signature& s) const {
    if (s.scope.empty()) return {};
    for (const SigScope& c : sigs.scopes)
        if (c.name == s.scope) return c.is_class ? s.scope.substr(s.scope.rfind(':') + 1) : std::string();
    if (s.scope == s.around) return {};
    std::string last = s.scope.substr(s.scope.rfind(':') + 1);  // (Widget:: before its name: a class of a header's)
    return last.substr(0, last.find('<'));
}

// ---------------------------------------------------------------- comments, found

namespace {

struct Comment {
    u64 a = 0, b = 0;
    bool alone = false;  // no code before it on its line
    std::string text;    // without what makes it a comment, its lines kept
    u32 line = 0;
};

std::string comment_text(std::string_view c) {
    std::string out;
    if (c.starts_with("//")) {
        c.remove_prefix(2);
        while (!c.empty() && (c[0] == '/' || c[0] == '!' || c[0] == '<')) c.remove_prefix(1);
        out = c;
        return out;
    }
    c.remove_prefix(2);
    if (c.ends_with("*/")) c.remove_suffix(2);
    while (!c.empty() && (c[0] == '*' || c[0] == '!' || c[0] == '<')) c.remove_prefix(1);
    for (std::string_view l : str_split(c, '\n')) {
        std::string_view s = str_trim_left(l);
        while (s.starts_with('*')) s.remove_prefix(1);
        if (!out.empty() || &l != &c) out += out.empty() ? "" : "\n";
        out += s;
        if (out.empty()) out = " ";  // (its first line, with nothing on it, is a line all the same)
    }
    return out;
}

std::vector<Comment> comments(const ContractFile& f, const std::vector<SigToken>& code) {
    // Between the code's words: what is no word is space, a comment or a preprocessor line.
    std::vector<Comment> out;
    const std::string_view t = f.text;
    u64 from = 0;
    for (size_t n = 0; n <= code.size(); ++n) {
        const u64 to = n < code.size() ? code[n].a : t.size();
        for (u64 i = from; i + 1 < to;) {
            if (t[i] == '#') {  // (a preprocessor line: a comment at its end is about nothing here)
                while (i < to && t[i] != '\n') i += t[i] == '\\' && i + 1 < to ? 2 : 1;
                continue;
            }
            if (t[i] != '/' || (t[i + 1] != '/' && t[i + 1] != '*')) {
                ++i;
                continue;
            }
            u64 e = 0;
            if (t[i + 1] == '/') {
                e = std::min<u64>(t.find('\n', i), t.size());
            } else {
                const size_t s = t.find("*/", i + 2);
                e = s == std::string_view::npos ? t.size() : s + 2;
            }
            Comment c;
            c.a = i, c.b = e;
            c.line = f.line_at(i);
            c.alone = str_trim(t.substr(f.line_starts[c.line - 1], i - f.line_starts[c.line - 1])).empty();
            c.text = comment_text(t.substr(i, e - i));
            out.push_back(std::move(c));
            i = e;
        }
        if (n < code.size()) from = code[n].b;
    }
    return out;
}

// A comment's lines as sentences, each under the documentation command it is of.
void sentences(const std::string& text, u32 line, std::vector<CommentSentence>* out) {
    static constexpr std::string_view kTags[] = {"pre", "post", "throws", "throw", "exception", "retval", "return", "returns", "result", "param", "invariant", "note", "warning", "attention", "brief", "remark", "remarks", "details"};
    static constexpr std::string_view kHeads[] = {"context", "return", "returns", "requires", "precondition", "preconditions", "postcondition", "postconditions", "ensures", "effects", "throws", "expects", "locking", "thread safety", "note", "errors"};
    CommentSentence s;
    const auto ends = [&] {
        s.text = str_trim(s.text);
        if (!s.text.empty()) out->push_back(s);
        s.text.clear();
    };
    u32 at = line;
    for (std::string_view raw : str_split(text, '\n')) {
        std::string_view l = str_trim(raw);
        const u32 here = at++;
        if (l.empty()) {
            ends();
            s.tag.clear(), s.about.clear();
            continue;
        }
        if (l.starts_with("- ") || l.starts_with("* ")) {
            ends();
            l = str_trim_left(l.substr(2));
        }
        if ((l[0] == '@' || l[0] == '\\') && l.size() > 1) {
            size_t e = 1;
            while (e < l.size() && name_char(l[e])) ++e;
            const std::string tag = str_lower(l.substr(1, e - 1));
            const bool kernel = e < l.size() && l[e] == ':' && l[0] == '@';  // (@count: must be at least 1)
            if (kernel || one_of(tag, kTags)) {
                ends();
                s.about.clear();
                if (e < l.size() && l[e] == '[') e = std::min(l.find(']', e), l.size() - 1) + 1;
                std::string_view rest = str_trim_left(l.substr(std::min(e + (kernel ? 1 : 0), l.size())));
                s.tag = kernel ? "param" : tag == "throw" || tag == "exception" ? "throws" : tag == "returns" || tag == "result" ? "return" : tag;
                if (kernel) {
                    s.about = l.substr(1, e - 1);
                } else if (s.tag == "param" || s.tag == "throws" || s.tag == "retval") {
                    const size_t sp = std::min(rest.find_first_of(" \t"), rest.size());
                    s.about = rest.substr(0, sp);
                    rest = str_trim_left(rest.substr(sp));
                    if (rest.empty() && s.tag != "param") rest = s.about, s.about.clear();
                }
                l = rest;
                s.line = here;
            }
        } else if (const size_t colon = l.find(':'); colon != std::string_view::npos && colon < 16 && one_of(str_lower(l.substr(0, colon)), kHeads) && !l.substr(colon).starts_with("::")) {
            ends();
            const std::string head = str_lower(l.substr(0, colon));
            s.about.clear();
            s.tag = head.starts_with("precondition") || head == "requires" || head == "expects" ? "pre" : head.starts_with("postcondition") || head == "ensures" ? "post" : head.starts_with("return") ? "return" : head;
            l = str_trim_left(l.substr(colon + 1));
        }
        while (!l.empty()) {
            if (s.text.empty()) s.line = here;
            // To the sentence's end: a stop or a semicolon with a space after it (not "e.g. ").
            size_t e = 0;
            for (; e < l.size(); ++e) {
                if (l[e] == ';' && (e + 1 == l.size() || l[e + 1] == ' ')) break;
                if (l[e] != '.' || (e + 1 < l.size() && l[e + 1] != ' ')) continue;
                const std::string_view before = l.substr(0, e);
                if (before.ends_with("e.g") || before.ends_with("i.e") || before.ends_with("vs") || before.ends_with("etc")) continue;
                break;
            }
            s.text += (s.text.empty() ? "" : " ") + std::string(l.substr(0, e));
            if (e < l.size()) ends();
            l = str_trim_left(l.substr(std::min(e + 1, l.size())));
        }
    }
    ends();
}

// What is said beside a declaration: the comments right above `from`, and
// the one after `to` on its line.
class Beside {
public:
    Beside(const ContractFile& f, std::vector<Comment> all) : f_(f), all_(std::move(all)) {}

    std::vector<CommentSentence> of(u64 from, u64 to) const {
        std::vector<CommentSentence> out;
        // (Above.)
        size_t n = static_cast<size_t>(std::ranges::lower_bound(all_, from, {}, &Comment::a) - all_.begin());
        size_t first = n;
        u64 at = from;
        while (first > 0) {
            const Comment& c = all_[first - 1];
            if (c.b > at || (!c.alone && c.line != f_.line_at(from))) break;
            const std::string_view gap = std::string_view(f_.text).substr(c.b, at - c.b);
            if (!str_trim(gap).empty() || std::ranges::count(gap, '\n') > 1) break;
            at = c.a;
            --first;
        }
        std::string text;
        for (size_t i = first; i < n; ++i) {
            // (Lines kept in step with the file's, for where a sentence is.)
            if (i > first)
                for (u32 l = f_.line_at(all_[i - 1].b); l < all_[i].line; ++l) text += '\n';
            text += all_[i].text;
        }
        if (n > first) sentences(text, all_[first].line, &out);
        // (After it, and what goes on below in the same column.)
        n = static_cast<size_t>(std::ranges::lower_bound(all_, to, {}, &Comment::a) - all_.begin());
        if (n < all_.size() && all_[n].line == f_.line_at(to ? to - 1 : 0)) {
            const std::string_view gap = std::string_view(f_.text).substr(to, all_[n].a - to);
            if (gap.find_first_not_of(" \t;{,") == std::string_view::npos) {
                const u32 col = f_.col_at(all_[n].a);
                text = all_[n].text;
                for (size_t i = n + 1; i < all_.size() && all_[i].alone && all_[i].line == all_[i - 1].line + 1 && f_.col_at(all_[i].a) == col; ++i) text += "\n" + all_[i].text;
                sentences(text, all_[n].line, &out);
            }
        }
        return out;
    }

private:
    const ContractFile& f_;
    std::vector<Comment> all_;
};

// ---------------------------------------------------------------- a function's own words

class FunctionReader {
public:
    FunctionReader(ContractFile& f, const Signature& s, ContractFile::Said* out) : f_(f), s_(s), out_(out), c_(f.text, {s.all.a, s.brace ? s.body.b : s.all.b}) {}

    void run() {
        const u64 head = s_.brace ? s_.brace : s_.all.b;
        size_t i = 0;
        for (; i < c_.size() && c_.k[i].a < head; ++i) {
            if (c_.k[i].a >= s_.inside.a && c_.k[i].b <= s_.inside.b) continue;  // (its parameters: below)
            const std::string_view x = c_.w(i);
            const bool after = c_.k[i].a >= s_.inside.b;
            if (after && (x == "pre" || x == "post")) {
                size_t open = i + 1;
                while (c_.w(open) == "[" && open < c_.size()) open = c_.closed(open, c_.size());
                if (c_.w(open) != "(") continue;
                const size_t e = c_.closed(open, c_.size());
                Rule r;
                r.column = x == "pre" ? Rule::kBefore : Rule::kAfter;
                r.what = x == "pre" ? Rule::kCondition : Rule::kSaid;
                r.from = Rule::kContract;
                r.text = c_.text(open + 1, e - 1);
                if (x == "pre") r.args = {r.text};
                add(std::move(r), i);
                i = e - 1;
                continue;
            }
            if (!c_.name(i)) continue;
            if (const Annotation* const a = annotation(x)) i = annotated(*a, i);
        }
        parameters();
        if (s_.brace) begins(i);
        std::erase_if(out_->rules, [](const Rule& r) { return r.what == Rule::kGuards; });
    }

private:
    void add(Rule r, size_t at) {
        r.line = f_.line_at(c_.k[at].a);
        out_->rules.push_back(std::move(r));
    }

    // An annotation at i; its last word.
    size_t annotated(const Annotation& a, size_t i) {
        const bool given = c_.w(i + 1) == "(";
        const size_t e = given ? c_.closed(i + 1, c_.size()) : i + 1;
        const auto parts = given ? c_.parts(i + 1, e) : std::vector<std::pair<size_t, size_t>>();
        Rule r;
        r.column = a.column, r.what = a.what, r.from = a.from;
        if (a.what == Rule::kCondition) {  // (nonnull: these parameters, from 1, or every pointer)
            const auto pointer = [&](size_t n) { return std::string_view(f_.text).substr(s_.params[n].decl.a, s_.params[n].decl.b - s_.params[n].decl.a).find('*') != std::string_view::npos; };
            const bool method = !f_.cls_of(s_).empty();
            for (size_t n = 0; n < s_.params.size(); ++n) {
                const bool named = std::ranges::any_of(parts, [&](const auto& p) { return c_.text(p.first, p.second) == std::to_string(n + (method ? 2 : 1)); });
                if (s_.params[n].called.empty() || !(parts.empty() ? pointer(n) : named)) continue;
                r.text = s_.params[n].called + " != nullptr";
                r.args = {r.text};
                add(r, i);
            }
            return e - 1;
        }
        if (a.what == Rule::kMustUse) r.text = "the result must be used";
        else if (a.column == Rule::kAfter) r.text = "returns no null pointer";
        else {
            for (const auto& [p, q] : parts) {
                if (c_.w(p) == "!") {  // (REQUIRES(!mu_))
                    if (std::string l = code_place(c_, p + 1, q); !l.empty() && r.what == Rule::kHolds) {
                        Rule n = r;
                        n.what = Rule::kNotHolding, n.args = {l};
                        n.text = "not holding " + l;
                        add(std::move(n), i);
                    }
                    continue;
                }
                // (A macro of the same name with something else in it, or TRY_ACQUIRE's true.)
                const std::string l = code_place(c_, p, q);
                if (l.empty() || l == "true" || l == "false") continue;
                r.args.push_back(l);
            }
            if (r.args.empty()) {
                if (a.what == Rule::kUnchecked || a.what == Rule::kGuards) return add(std::move(r), i), e - 1;
                if (f_.cls_of(s_).empty() || !parts.empty()) return e - 1;
                r.args = {"this"};  // (a lock's own lock(): the lock is what it is called on)
            }
            std::string all;
            for (const std::string& l : r.args) all += (all.empty() ? "" : ", ") + l;
            r.text = words_for(r.what) + all;
        }
        add(std::move(r), i);
        return e - 1;
    }
    static std::string words_for(Rule::What w) {
        switch (w) {
            case Rule::kHolds: return "holds ";
            case Rule::kHoldsShared: return "holds, to read at least, ";
            case Rule::kNotHolding: return "not holding ";
            case Rule::kTakes: return "takes ";
            case Rule::kTakesShared: return "takes, to read, ";
            case Rule::kLetsGo: return "lets go of ";
            case Rule::kMayTake: return "takes, if it can, ";
            default: return {};
        }
    }

    // Parameters whose own type says they are not null.
    void parameters() {
        for (const SigParam& p : s_.params) {
            const std::string_view decl = std::string_view(f_.text).substr(p.decl.a, p.decl.b - p.decl.a);
            const bool gsl = decl.find("not_null") != std::string_view::npos;
            if (p.called.empty() || (!gsl && decl.find("_Nonnull") == std::string_view::npos)) continue;
            Rule r;
            r.column = Rule::kBefore, r.what = Rule::kCondition, r.from = Rule::kAttribute;
            r.text = p.called + " != nullptr";
            r.args = {r.text};
            r.line = f_.line_at(p.decl.a);
            out_->rules.push_back(std::move(r));
        }
    }

    // The assertions its body begins with, and its contract_asserts anywhere.
    void begins(size_t open) {
        if (c_.w(open) != "{") {
            while (open < c_.size() && c_.k[open].a < s_.brace) ++open;
            if (c_.w(open) != "{") return;
        }
        const size_t end = c_.size();
        size_t i = open + 1;
        for (;;) {
            size_t n = i;
            while (c_.name(n) && (c_.w(n + 1) == "." || c_.w(n + 1) == "->")) n += 2;  // (mu_.AssertHeld();)
            const Assertion* const a = c_.name(n) && c_.w(n + 1) == "(" ? assertion(c_.w(n)) : nullptr;
            if (!a) break;
            const size_t e = c_.closed(n + 1, end);
            if (c_.w(e) != ";") break;
            said(*a, i, n, e);
            i = e + 1;
        }
        for (; i < end; ++i) {
            if (c_.w(i) != "contract_assert" || c_.w(i + 1) != "(") continue;
            Rule r;
            r.column = Rule::kAfter, r.from = Rule::kContract;
            r.text = "asserts " + c_.text(i + 2, c_.closed(i + 1, end) - 1);
            add(std::move(r), i);
        }
    }
    void said(const Assertion& a, size_t i, size_t n, size_t e) {
        Rule r;
        r.what = a.what, r.from = a.name == "contract_assert" ? Rule::kContract : Rule::kAssertion;
        if (a.what == Rule::kCondition) {
            const auto parts = c_.parts(n + 1, e);
            if (parts.empty()) return;
            r.column = Rule::kBefore;
            size_t to = parts[0].second;
            // (assert(n > 0 && "a buffer with room"))
            if (to >= parts[0].first + 2 && c_.k[to - 1].kind == SigToken::kString && c_.w(to - 2) == "&&") to -= 2;
            r.text = c_.text(parts[0].first, to);
            r.args = {r.text};
            // Only what its parameters are is its callers' doing.
            bool ours = false;
            for (size_t j = parts[0].first; j < to; ++j)
                ours = ours || (c_.name(j) && std::ranges::any_of(s_.params, [&](const SigParam& p) { return p.called == c_.w(j); }));
            if (!ours) return;
        } else {
            std::string l = n > i ? code_place(c_, i, n - 1) : std::string();
            if (n == i) {
                const auto parts = c_.parts(n + 1, e);
                l = a.name == "lockdep_assert_irqs_disabled" ? std::string(kIrqLock) : parts.empty() ? std::string() : code_place(c_, parts[0].first, parts[0].second);
            }
            if (l.empty()) return;
            r.args = {l};
            r.text = l == kIrqLock ? "with interrupts off" : words_for(r.what) + l;
        }
        add(std::move(r), i);
    }

    ContractFile& f_;
    const Signature& s_;
    ContractFile::Said* out_;
    CodeWords c_;
};

// ---------------------------------------------------------------- outside the functions

class OutsideReader {
public:
    OutsideReader(ContractFile& f, const CodeWords& all, const Beside& beside) : f_(f), c_(all), beside_(beside) {}

    void run() {
        std::vector<std::pair<u64, u64>> skip;
        for (const Signature& s : f_.sigs.sigs) skip.emplace_back(s.all.a, s.all.b);
        std::ranges::sort(skip);
        size_t n = 0, from = 0;
        for (size_t i = 0; i < c_.size(); ++i) {
            while (n < skip.size() && skip[n].second <= c_.k[i].a) ++n;
            if (n < skip.size() && c_.k[i].a >= skip[n].first) {  // (a function: read on its own)
                while (i < c_.size() && c_.k[i].a < skip[n].second) ++i;
                from = i--;
                continue;
            }
            const std::string_view x = c_.w(i);
            if (x == "{" || x == "}" || (x == ":" && i > from && (c_.w(i - 1) == "public" || c_.w(i - 1) == "private" || c_.w(i - 1) == "protected"))) {
                if (x == "{" && !opens(from, i)) {  // (a value's: what it is of is before it)
                    i = c_.closed(i, c_.size()) - 1;
                    continue;
                }
                from = i + 1;
            } else if (x == "(" || x == "[") {
                i = c_.closed(i, c_.size()) - 1;
            } else if (x == ";") {
                statement(from, i);
                from = i + 1;
            }
        }
        defines();
    }

private:
    // Whether the brace at i opens a scope whose inside is read too; a class's bases, on the way.
    bool opens(size_t from, size_t i) {
        size_t cls = kNoWord;
        for (size_t j = from; j < i; ++j) {
            const std::string_view x = c_.w(j);
            if (x == "=") return false;
            if (x == "namespace" || x == "extern") return true;
            if (x == "enum") return false;
            if ((x == "class" || x == "struct" || x == "union") && (j == from || c_.w(j - 1) != "<")) {
                cls = j + 1;
                break;
            }
        }
        if (cls == kNoWord) return false;
        size_t name = kNoWord;
        bool guard = false;
        size_t j = cls;
        for (; j < i && c_.w(j) != ":"; ++j) {
            const std::string_view x = c_.w(j);
            if (x == "(" || x == "[") {
                for (size_t e = c_.closed(j, i); j + 1 < e; ++j) guard = guard || (c_.name(j) && is_guard(c_.w(j)));
                continue;
            }
            if (x == "<") {
                j = std::max(c_.angles(j, i), j + 1) - 1;
                continue;
            }
            if (!c_.name(j)) continue;
            guard = guard || is_guard(x);
            if (x != "final" && !is_guard(x) && c_.w(j + 1) != "(") name = j;
        }
        if (name == kNoWord) return true;
        const std::string called(c_.w(name));
        if (guard) f_.guards.insert(called);
        for (++j; j < i; ++j) {
            if (c_.w(j) == "<") j = std::max(c_.angles(j, i), j + 1) - 1;
            else if (c_.name(j) && c_.w(j + 1) != "::" && c_.w(j) != "public" && c_.w(j) != "private" && c_.w(j) != "protected" && c_.w(j) != "virtual") f_.bases[called].emplace_back(c_.w(j));
        }
        return true;
    }
    static bool is_guard(std::string_view w) {
        const Annotation* const a = annotation(w);
        return a && a->what == Rule::kGuards;
    }

    std::string cls_at(u64 at) const {
        const SigScope* best = nullptr;
        for (const SigScope& s : f_.sigs.scopes)
            if (s.inside.a <= at && at <= s.inside.b && (!best || s.inside.a > best->inside.a)) best = &s;
        if (!best || !best->is_class) return {};
        const std::string last = best->name.substr(best->name.rfind(':') + 1);
        return last.empty() ? typedefed(best->inside.b) : last.substr(0, last.find('<'));
    }
    // `typedef struct { ... } ring_t;`
    std::string typedefed(u64 shut) const {
        size_t i = static_cast<size_t>(std::ranges::lower_bound(c_.k, shut, {}, &SigToken::a) - c_.k.begin()) + 1;
        while (c_.w(i) == "*") ++i;
        return c_.name(i) ? std::string(c_.w(i)) : std::string();
    }

    void statement(size_t from, size_t to) {
        while (from < to && !c_.name(from)) ++from;
        ContractFile::Variable v;
        const size_t at = c_.declared(from, to, &v.types);
        if (at == kNoWord || c_.w(at + 1) == "(" || c_.w(from) == "typedef" || c_.w(from) == "using") return;
        v.cls = cls_at(c_.k[from].a);
        v.name = c_.w(at);
        v.line = f_.line_at(c_.k[at].a);
        size_t value = kNoWord;
        for (size_t i = at + 1; i < to; ++i) {
            if (c_.w(i) == "=" || c_.w(i) == "{") {
                value = i;
                break;
            }
            const Guard g = c_.name(i) && c_.w(i + 1) == "(" ? guarding(c_.w(i)) : Guard::kNone;
            if (g == Guard::kNone) continue;
            for (const auto& [a, b] : c_.parts(i + 1, to)) {
                std::string l = code_place(c_, a, b);
                if (l.empty()) continue;
                if (g == Guard::kBefore) v.before.push_back(std::move(l));
                else if (g == Guard::kAfter) v.after.push_back(std::move(l));
                else v.lock = std::move(l), v.pointee = g == Guard::kPointee;
            }
        }
        // (A constant with a number for its value.)
        const std::string_view first = c_.w(from);
        if (value != kNoWord && (first == "constexpr" || first == "const" || first == "static" || first == "inline") && c_.w(at + 1) == "=") {
            bool constant = false;
            for (size_t i = from; i < at; ++i) constant = constant || c_.w(i) == "constexpr" || c_.w(i) == "const";
            for (size_t i = from; i < at; ++i) constant = constant && c_.w(i) != "*";
            if (constant && value + 2 <= to) keep(v.name, c_.text(value + 1, to));
        }
        v.comment = beside_.of(c_.k[from].a, c_.k[std::min(to, c_.size() - 1)].b);
        const Strings types = v.types;
        const std::string cls = v.cls;
        const std::string lock = v.lock;
        const std::vector<CommentSentence> comment = v.comment;
        const u32 line = v.line;
        f_.variables.push_back(std::move(v));
        // `Lock a, b;`
        for (size_t i = at + 1; i < to; ++i) {
            const std::string_view x = c_.w(i);
            if (x == "(" || x == "[" || x == "{") i = c_.closed(i, to) - 1;
            else if (x == "<") i = std::max(c_.angles(i, to), i + 1) - 1;
            else if (x == ",") {
                while (c_.w(i + 1) == "*" || c_.w(i + 1) == "&") ++i;
                if (!c_.name(i + 1) || i + 1 >= to) continue;
                ContractFile::Variable o;
                o.cls = cls, o.name = c_.w(i + 1), o.types = types, o.line = line, o.lock = lock, o.comment = comment;
                f_.variables.push_back(std::move(o));
            }
        }
    }

    void keep(const std::string& name, std::string value) {
        static const ContractNames kNone;
        if (!contract_holds("(" + value + ") == (" + value + ")", kNone)) return;
        f_.constants[name] = std::move(value);
    }
    // #define MAX 16
    void defines() {
        const std::string_view t = f_.text;
        for (size_t at = t.find("#define "); at != std::string_view::npos; at = t.find("#define ", at + 1)) {
            const std::string_view l = t.substr(at + 8, std::min(t.find('\n', at), t.size()) - at - 8);
            size_t e = 0;
            while (e < l.size() && name_char(l[e])) ++e;
            if (e == 0 || e >= l.size() || l[e] == '(') continue;
            std::string_view v = l.substr(e);
            v = str_trim(v.substr(0, std::min(v.find("//"), v.find("/*"))));
            if (!v.empty() && v.size() < 60 && !v.ends_with('\\')) keep(std::string(l.substr(0, e)), std::string(v));
        }
    }

    ContractFile& f_;
    const CodeWords& c_;
    const Beside& beside_;
};

}  // namespace

std::shared_ptr<const ContractFile> contract_file(std::string path, std::string text) {
    auto f = std::make_shared<ContractFile>();
    f->path = std::move(path), f->text = std::move(text);
    f->line_starts = {0};
    for (size_t i = f->text.find('\n'); i != std::string::npos; i = f->text.find('\n', i + 1)) f->line_starts.push_back(i + 1);
    f->sigs = sig_read(f->text);
    std::erase_if(f->sigs.sigs, [](const Signature& s) { return guarding(s.name) != Guard::kNone; });  // (`int n GUARDED_BY(mu);` looks like one)
    const CodeWords all(f->text, {0, f->text.size()});
    std::vector<Comment> found = comments(*f, all.k);
    for (const Comment& c : found) {
        const size_t at = c.text.find("NOLINT");
        if (at == std::string::npos) continue;
        std::string_view rest = std::string_view(c.text).substr(at + 6);
        const bool next = rest.starts_with("NEXTLINE");
        if (next) rest.remove_prefix(8);
        if (rest.starts_with("(") && rest.substr(0, rest.find(')')).find("contract") == std::string_view::npos && !rest.starts_with("(*)")) continue;
        f->waived.insert(c.line + (next ? 1 : 0));
    }
    const Beside beside(*f, std::move(found));
    OutsideReader(*f, all, beside).run();
    f->said.resize(f->sigs.sigs.size());
    for (size_t i = 0; i < f->said.size(); ++i) {
        const Signature& s = f->sigs.sigs[i];
        FunctionReader(*f, s, &f->said[i]).run();
        f->said[i].comment = beside.of(s.all.a, s.brace ? s.brace + 1 : s.all.b);
    }
    return f;
}

// ---------------------------------------------------------------- comments, understood

namespace {

// A sentence as words, to look for phrases in: lower case, its hyphens and
// quotes gone ("thread-safe" is two words, "mustn't" is "mustnt"), each with
// what it was written as.
struct Phrase {
    Strings low, as;
    std::vector<bool> quoted, stops;  // written as code; a comma after it

    // (Words quoted in it are somebody else's.)
    explicit Phrase(std::string_view all) {
        std::string t;
        for (size_t i = 0; i < all.size(); ++i) {
            const size_t e = all[i] == '"' ? all.find('"', i + 1) : std::string_view::npos;
            if (e != std::string_view::npos && (i == 0 || !name_char(all[i - 1]))) i = e;
            else t += all[i];
        }
        for (size_t i = 0; i < t.size();) {
            if (std::isspace(static_cast<unsigned char>(t[i]))) {
                ++i;
                continue;
            }
            size_t e = i;
            while (e < t.size() && !std::isspace(static_cast<unsigned char>(t[e]))) ++e;
            std::string_view w = std::string_view(t).substr(i, e - i);
            i = e;
            bool code = false;
            while (!w.empty() && std::string_view("([{\"'`*#<&").find(w[0]) != std::string_view::npos) code = code || w[0] == '`', w.remove_prefix(1);
            while (!w.empty() && (std::string_view("]}\"'`*,:;.!?").find(w.back()) != std::string_view::npos || (w.back() == ')' && !w.ends_with("()")))) code = code || w.back() == '`', w.remove_suffix(1);
            if (w.empty()) continue;
            const bool stop = t[e - 1] == ',' || t[e - 1] == ':';
            size_t from = 0;
            while (from <= w.size()) {
                size_t h = w.find('-', from);
                if (h == std::string_view::npos || h == 0 || w.substr(h).starts_with("->") || w.find("->") != std::string_view::npos) h = w.size();
                std::string part(w.substr(from, h - from));
                if (!part.empty()) {
                    std::string l = str_lower(part);
                    std::erase(l, '\'');
                    low.push_back(std::move(l)), as.push_back(std::move(part)), quoted.push_back(code), stops.push_back(stop);
                }
                from = h + 1;
            }
        }
    }
    // Where words follow each other so ("must be called"); kNoWord: nowhere. "*" is any word.
    size_t find(std::string_view phrase, size_t from = 0) const {
        const std::vector<std::string_view> want = str_split(phrase, ' ');
        for (size_t i = from; i + want.size() <= low.size(); ++i) {
            bool all = true;
            for (size_t j = 0; all && j < want.size(); ++j) all = want[j] == "*" || low[i + j] == want[j];
            if (all) return i;
        }
        return kNoWord;
    }
    bool has(std::string_view phrase) const { return find(phrase) != kNoWord; }
    template <size_t N>
    bool any(const std::string_view (&phrases)[N]) const {
        return std::ranges::any_of(phrases, [&](std::string_view p) { return has(p); });
    }
};

constexpr std::string_view kDemands[] = {"must", "caller", "callers", "requires", "require", "required", "assumes", "expects", "needs", "should", "shall", "called with", "call with", "only call", "call only", "called while", "call while", "have to", "has to", "needed"};
constexpr std::string_view kNo[] = {"not", "never", "no", "without", "cannot", "cant", "dont", "doesnt", "mustnt", "shouldnt", "isnt", "unsafe", "neither", "nor"};

// "The caller must hold mu_", "called with the lock held", "must not hold mu_".
bool lock_rule(const Phrase& p, const CommentNames& names, Rule* r) {
    static constexpr std::string_view kHeld[] = {"hold", "holds", "holding", "held", "locked"};
    static constexpr std::string_view kUnheld[] = {"unlocked"};
    static constexpr std::string_view kIrq[] = {"interrupts disabled", "interrupts off", "interrupts masked", "irqs disabled", "irqs off", "disabled interrupts", "disable interrupts", "interrupts must be disabled", "interrupts are disabled"};
    const bool returns = p.has("returns with") || p.has("return with");
    if (!returns && !p.any(kDemands)) return false;
    // ("must hold a and not hold b": a.)
    const size_t but = p.find("and not") != kNoWord && !p.has("must not") ? p.find("and not") : p.as.size();
    const bool no = but == p.as.size() && (p.any(kNo) || p.any(kUnheld));
    if (p.any(kIrq)) {
        if (no) return false;
        r->what = Rule::kHolds, r->args = {std::string(kIrqLock)};
        return true;
    }
    if (!p.any(kHeld) && !p.any(kUnheld) && !p.has("called without")) return false;
    // The locks it names: what is written as code, or is a lock's name here.
    Strings locks;
    bool some = false;
    for (size_t i = 0; i < but; ++i) {
        std::string place = code_place(p.as[i]);
        // (cache_mutex_.w: to write.)
        if (place.ends_with(".w") || place.ends_with(".r")) place.resize(place.size() - 2);
        const std::string& l = p.low[i];
        const bool word = l == "lock" || l == "mutex" || l == "spinlock" || l == "semaphore";
        const bool code = !(word && i > 0 && (p.low[i - 1] == "this" || p.low[i - 1] == "the")) && (p.quoted[i] || p.as[i].find_first_of("_.>") != std::string::npos || p.as[i].ends_with("()") || std::any_of(p.as[i].begin() + 1, p.as[i].end(), [](char c) { return std::isupper(static_cast<unsigned char>(c)); }));
        // ("Hold lock" is one of that name; "the lock", "the queue's lock" and "the reader lock" are not.)
        static constexpr std::string_view kNames[] = {"hold", "holds", "holding", "with", "without", "requires", "acquire", "take", "and", "or"};
        const bool article = i > 0 && !one_of(p.low[i - 1], kNames);
        if (!place.empty() && l != "locked" && l != "unlocked" && l != "locks" && ((code && lock_name(place)) || (names.lock(place) && !(article && !code && word)))) {
            if (std::ranges::find(locks, place) == locks.end()) locks.push_back(std::move(place));
        } else if (word) {
            some = true;
        }
    }
    if (locks.empty()) {
        if (!some || no || p.has("or lock") || p.has("a reference")) return false;  // (which one isn't told: only that one is held can be looked for)
        locks = {""};
    }
    r->what = returns ? Rule::kTakes : no ? Rule::kNotHolding : p.has("shared") || p.has("for reading") || p.has("reader") ? Rule::kHoldsShared : Rule::kHolds;
    if (returns && no) return false;
    r->args = std::move(locks);
    return true;
}

std::string thread_called(std::string w) {
    static constexpr std::string_view kMain[] = {"main", "ui", "gui", "window", "windows"};
    return one_of(w, kMain) ? "main" : w;
}

// "Call only from the main thread", "not from an interrupt", "thread-safe".
bool thread_rule(const Phrase& p, const std::string& tag, Rule* r) {
    static constexpr std::string_view kCall[] = {"call", "called", "use", "used", "run", "runs", "invoke", "invoked", "access", "accessed", "safe", "only", "allowed"};
    static constexpr std::string_view kBetween[] = {"only", "it", "this", "them", "these", "directly", "always", "safely", "be", "to", "call", "either", "function", "method"};
    static constexpr std::string_view kInterrupt[] = {"interrupt", "interrupts", "isr", "isrs", "irq", "hardirq"};
    static constexpr std::string_view kSafe[] = {"thread safe", "threadsafe", "reentrant", "async signal safe", "interrupt safe", "isr safe"};
    static constexpr std::string_view kThread[] = {"thread", "threads", "task"};
    static constexpr std::string_view kNoName[] = {"same", "one", "single", "this", "that", "own", "its", "calling", "another", "other", "different", "each", "every", "new", "per", "current", "callers", "which", "whichever", "some", "whose", "right", "correct", "separate", "dedicated", "callback", "background"};
    static constexpr std::string_view kAny[] = {"any", "several", "multiple", "many"};
    static constexpr std::string_view kWhen[] = {"whenever", "once", "each time", "every time", "as soon as"};
    if (p.low.size() > 45) return false;  // (a story, not a rule)
    const bool no = p.any(kNo);
    if (p.any(kSafe)) {
        r->what = no ? Rule::kSaid : Rule::kAnyThread;
        return true;
    }
    if (tag == "context") {  // (Linux's: "Context: Process context. May sleep.")
        if (p.has("process context") || p.has("may sleep") || p.has("might sleep") || p.has("task context") || p.has("user context")) return r->what = Rule::kNoInterrupt, true;
        if (p.has("any context")) return r->what = Rule::kAnyThread, true;
    }
    if (p.any(kWhen)) return false;  // (when something else is called, a function it was given)
    // "called only from the main thread": where the words before `at` say a
    // call is made; kNoWord: they say something else.
    const auto called = [&](size_t at) -> size_t {
        while (at > 0 && (p.low[at - 1] == "the" || p.low[at - 1] == "a" || p.low[at - 1] == "an")) --at;
        if (at == 0) return kNoWord;
        const std::string& in = p.low[--at];
        if (in != "from" && in != "on" && in != "in" && in != "inside" && in != "within" && in != "by") return kNoWord;
        while (at > 1 && one_of(p.low[at - 1], kBetween)) {
            if (p.low[at - 1] == "only" || p.low[at - 1] == "call") break;
            --at;
        }
        if (at == 0 || !one_of(p.low[at - 1], kCall)) return kNoWord;
        const size_t verb = at - 1;
        // ("`done` is called on the main thread": not this function.)
        size_t v = verb;
        while (v > 0 && (p.low[v - 1] == "only" || p.low[v - 1] == "always")) --v;
        if (v > 0 && (p.low[v - 1] == "is" || p.low[v - 1] == "are" || p.low[v - 1] == "then" || p.low[v - 1] == "gets")) {
            static constexpr std::string_view kThis[] = {"it", "this", "these", "function", "method", "functions", "methods", "which"};
            if (v < 2 || !one_of(p.low[v - 2], kThis)) return kNoWord;
        }
        // ("the scripts run on the main thread".)
        static constexpr std::string_view kBefore[] = {"it", "this", "these", "function", "method", "functions", "methods", "which", "must", "may", "should", "shall", "can", "never", "not", "and", "be", "to"};
        if (v > 0 && p.low[verb].starts_with("run") && !one_of(p.low[v - 1], kBefore)) return kNoWord;
        return verb;
    };
    for (size_t i = 0; i < p.low.size(); ++i) {
        if (!one_of(p.low[i], kInterrupt)) continue;
        if (i > 0 && p.low[i - 1] == "any" ? called(i - 1) == kNoWord : called(i) == kNoWord) {
            if (!(i > 0 && (i + 1 < p.low.size() ? p.low[i + 1] == "context" : false) && p.has("only"))) continue;
        }
        if (no) return r->what = Rule::kNoInterrupt, true;
        if (p.has("only") || p.has("must")) return r->what = Rule::kOnThread, r->args = {"interrupt"}, true;
        if (p.has("safe") || p.has("may")) return r->what = Rule::kAnyThread, true;
        return false;
    }
    // The threads named: "the audio thread", "main or render thread".
    for (size_t i = 1; i < p.low.size(); ++i) {
        if (!one_of(p.low[i], kThread)) continue;
        size_t first = i - 1;
        Strings on;
        const bool any = one_of(p.low[first], kAny);
        for (;;) {
            if (one_of(p.low[first], kNoName) || p.low[first] == "the" || p.low[first] == "a" || p.low[first] == "an") break;
            on.push_back(thread_called(p.low[first]));
            size_t before = first;
            if (before > 0 && p.low[before - 1] == "the") --before;
            if (before < 2 || (p.low[before - 1] != "or" && p.low[before - 1] != "and")) break;
            first = before - 2;
        }
        const bool only = i + 1 < p.low.size() && p.low[i + 1] == "only" && (i + 2 == p.low.size() || p.stops[i + 1]);
        if (on.empty() || (!only && called(first) == kNoWord)) continue;
        if (any) return !no && !p.has("only") ? r->what = Rule::kAnyThread, true : false;
        std::ranges::reverse(on);
        r->what = no ? Rule::kNotOnThread : Rule::kOnThread;
        r->args = std::move(on);
        return true;
    }
    return false;
}

// "count must be at least 1", "`p` must not be null": the condition it says of a parameter ("" none).
std::string said_condition(const Phrase& p, const std::string& about, const CommentNames& names) {
    size_t must = kNoWord;
    for (const std::string_view m : {"must", "cannot", "cant", "may not", "shall", "should", "has to", "is never", "never"})
        if (const size_t at = p.find(m); at < must) must = at;
    std::string of = names.param(about) ? about : std::string();
    if (must == kNoWord) {
        if (of.empty()) return {};
        if (p.has("non null") || p.has("nonnull") || p.has("not null")) return of + " != nullptr";
        return {};
    }
    if (must > 0 && names.param(p.as[must - 1])) of = p.as[must - 1];
    else if (must > 1 && !p.stops[must - 1]) return {};  // (its subject is something else)
    if (of.empty()) return {};
    size_t i = must + 1;
    bool no = p.low[must] == "cannot" || p.low[must] == "cant" || p.low[must] == "never" || p.has("may not") || p.has("is never");
    static constexpr std::string_view kPassed[] = {"be", "not", "never", "a", "an", "to", "strictly", "always", "equal", "than", "the", "value"};
    for (; i < p.low.size() && one_of(p.low[i], kPassed); ++i) no = no || p.low[i] == "not" || p.low[i] == "never";
    const auto at = [&](size_t n) { return n < p.low.size() ? std::string_view(p.low[n]) : std::string_view(); };
    // (An "or" after it lets something else be right too; what comes after "if" or "unless" limits it.)
    for (const std::string_view w : {"or", "if", "unless", "when", "and", "until", "after", "before", "while"})
        if (p.find(w, i) != kNoWord) return {};
    // ("must be zero above its low bits": of a part of it.)
    for (const std::string_view w : {"above", "below", "in", "for", "at", "on"})
        if (at(i + 1) == w && at(i) != "at") return {};
    const std::string_view x = at(i);
    if (x == "null" || x == "nullptr") return no ? of + " != nullptr" : std::string();
    if (x == "nonnull" || (x == "non" && at(i + 1) == "null") || (x == "valid" && at(i + 1) == "pointer") || x == "point") return no ? std::string() : of + " != nullptr";
    if (x == "zero" || x == "0") return of + (no ? " != 0" : " == 0");
    if (x == "empty") return no ? "!" + of + ".empty()" : std::string();
    if (x == "nonzero" || (x == "non" && at(i + 1) == "zero")) return no ? std::string() : of + " != 0";
    if (x == "nonempty" || (x == "non" && at(i + 1) == "empty")) return no ? std::string() : "!" + of + ".empty()";
    if (x == "nonnegative" || (x == "non" && at(i + 1) == "negative")) return no ? std::string() : of + " >= 0";
    if (x == "negative") return no ? of + " >= 0" : of + " < 0";
    if (x == "positive") return no ? std::string() : of + " > 0";
    if (x == "power" && at(i + 1) == "of" && (at(i + 2) == "two" || at(i + 2) == "2")) return no ? std::string() : of + " > 0 && (" + of + " & (" + of + " - 1)) == 0";
    // A bound: a number, or a constant's name.
    const auto bound = [&](size_t n) -> std::string {
        while (at(n) == "than" || at(n) == "to" || at(n) == "or" || at(n) == "equal") ++n;
        if (n >= p.as.size() || n + 1 < p.as.size()) return {};
        const std::string& b = p.as[n];
        const bool number = !b.empty() && b.find_first_not_of("0123456789") == std::string::npos;
        return number || names.constant(b) ? b : at(n) == "zero" ? "0" : std::string();
    };
    struct Compare {
        std::string_view one, two, yes, opposite;
    };
    static constexpr Compare kCompare[] = {{"greater", "than", " > ", " <= "}, {"more", "than", " > ", " <= "}, {"larger", "than", " > ", " <= "}, {"above", "", " > ", " <= "}, {"less", "than", " < ", " >= "}, {"smaller", "than", " < ", " >= "},
                                           {"below", "", " < ", " >= "}, {"at", "least", " >= ", " < "}, {"at", "most", " <= ", " > "}, {"exceed", "", " > ", " <= "}, {">", "", " > ", " <= "}, {">=", "", " >= ", " < "}, {"<", "", " < ", " >= "}, {"<=", "", " <= ", " > "}, {"!=", "", " != ", " == "}};
    for (const Compare& c : kCompare)
        if (x == c.one && (c.two.empty() || at(i + 1) == c.two))
            if (const std::string b = bound(i + (c.two.empty() ? 1 : 2)); !b.empty()) return of + std::string(no ? c.opposite : c.yes) + b;
    return {};
}

}  // namespace

std::vector<ContractRule> comment_rules(const std::vector<CommentSentence>& said, const CommentNames& names) {
    std::vector<Rule> out;
    for (const CommentSentence& s : said) {
        const Phrase p(s.text);
        if (p.low.empty()) continue;
        Rule r;
        r.text = (s.tag == "context" ? "context: " : "") + s.text, r.line = s.line, r.from = Rule::kComment;
        const auto add = [&](Rule::Column column) {
            r.column = column;
            out.push_back(r);
        };
        if (lock_rule(p, names, &r) || thread_rule(p, s.tag, &r)) {
            add(Rule::kThreads);
            continue;
        }
        r.what = Rule::kSaid, r.args.clear();
        // Errors: what it throws, and what it returns when it fails.
        static constexpr std::string_view kFails[] = {"on error", "on failure", "if it fails", "on fail", "in case of error", "in case of failure", "upon failure", "upon error", "when it fails", "if an error", "or an error", "error code", "negative errno", "sets errno", "errno is set", "if not found", "if there is none", "if there is no", "on timeout"};
        const bool never = p.any(kNo);
        if (s.tag == "throws") {
            r.what = Rule::kThrows;
            r.text = "throws " + (s.about.empty() ? s.text : s.about + ": " + s.text);
            add(Rule::kErrors);
            continue;
        }
        if (std::ranges::count(s.text, '"') % 2 == 0 && (p.low[0] == "throws" || p.low[0] == "raises" || p.has("may throw") || p.has("can throw") || p.has("will throw") || p.has("and throws"))) {
            if (!never || p.low[0] == "throws") r.what = Rule::kThrows;
            if (p.low.size() > 1 && (p.low[1] == "nothing" || p.low[1] == "no")) r.what = Rule::kSaid;
            add(Rule::kErrors);
            continue;
        }
        if (s.tag == "retval") {
            r.text = "returns " + (s.about.empty() ? s.text : s.about + ": " + s.text);
            add(Rule::kErrors);
            continue;
        }
        if (p.has("must be checked") || p.has("must check the return") || p.has("must check the result") || p.has("must not be ignored") || p.has("dont ignore the")) {
            r.what = Rule::kMustUse;
            add(Rule::kErrors);
            continue;
        }
        if (s.tag == "return" || s.tag == "errors" || p.has("returns") || p.has("return") || p.has("sets errno")) {
            if (p.any(kFails) || s.tag == "errors") {
                if (s.tag == "return" && !p.low[0].starts_with("return")) r.text = "returns " + r.text;
                add(Rule::kErrors);
            }
            if (s.tag == "return" || p.low[0].starts_with("return")) continue;
        }
        // Preconditions.
        if (s.tag == "post" || s.tag == "invariant") {
            add(Rule::kAfter);
            continue;
        }
        const std::string condition = said_condition(p, s.about, names);
        if (!condition.empty()) {
            r.what = Rule::kCondition, r.args = {condition};
            if (s.tag == "param" && !p.low.empty()) r.text = condition;
            add(Rule::kBefore);
        } else if (s.tag == "pre") {
            std::string code = s.text;
            std::erase(code, '`');
            if (contract_condition(code, [&](std::string_view n) { return names.param(n) || names.constant(n); })) r.what = Rule::kCondition, r.args = {code}, r.text = code;
            add(Rule::kBefore);
        }
    }
    return out;
}

std::string comment_guard(const std::vector<CommentSentence>& said, const std::function<bool(std::string_view)>& lock) {
    for (const CommentSentence& s : said) {
        const Phrase p(s.text);
        for (const std::string_view by : {"guarded by", "protected by", "locked by", "synchronized by"}) {
            size_t i = p.find(by);
            if (i == kNoWord || (i > 0 && (p.low[i - 1] == "not" || p.low[i - 1] == "isnt"))) continue;
            i += 2;
            if (i < p.low.size() && p.low[i] == "the" && !p.quoted[std::min(i + 1, p.low.size() - 1)]) ++i;
            if (i >= p.as.size()) continue;
            const std::string place = code_place(p.as[i]);
            if (!place.empty() && lock(place)) return place;
        }
    }
    return {};
}

std::vector<std::string> comment_guards(const std::vector<CommentSentence>& said) {
    Strings out;
    for (const CommentSentence& s : said) {
        const Phrase p(s.text);
        for (const std::string_view verb : {"guards", "protects"}) {
            const size_t i = p.find(verb);
            if (i == kNoWord) continue;
            // (The names right after it: "guards head_, tail_ and count_".)
            for (size_t j = i + 1; j < p.as.size(); ++j) {
                std::string place = p.as[j].starts_with('*') ? std::string() : code_place(p.as[j]);  // (*impl_: what it points to)
                if (place.empty() || place.find('.') != std::string::npos) break;
                out.push_back(std::move(place));
                if (j + 1 < p.as.size() && p.low[j + 1] == "and") ++j;
                else if (!p.stops[j]) break;
            }
        }
    }
    return out;
}

}  // namespace blit
