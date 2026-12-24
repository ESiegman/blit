// What a C++ coroutine keeps in its frame (coroframe.hpp).
#include "coroframe.hpp"

#include <algorithm>
#include <map>
#include <unordered_map>

#include "addrsrc.hpp"
#include "cxxtext.hpp"
#include "debuginfo.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u32 kNone = SourceCode::kNone;

template <size_t N>
bool one_of(std::string_view w, const std::string_view (&list)[N]) {
    return std::ranges::find(list, w) != std::end(list);
}

constexpr std::string_view kControl[] = {"if", "for", "while", "switch", "catch", "constexpr"};
constexpr std::string_view kNoType[] = {"return", "co_return", "co_yield", "co_await", "throw", "delete", "new", "else", "case", "goto", "sizeof", "operator", "and", "or", "not", "do", "using", "struct", "class", "enum", "namespace"};

// The ( of the parameters of the function a { starts the body of (kNone:
// it is a block's, a class's, a list of values). `lambda`: it has none.
u32 parameters(const SourceCode& s, u32 brace, bool* lambda) {
    *lambda = false;
    const auto& t = s.tokens();
    for (u32 i = brace; i-- > 0;) {
        const std::string_view w = s.word(i);
        if (w == ")") {
            const u32 open = t[i].match;
            if (open == kNone || !open) return kNone;
            const std::string_view before = s.word(open - 1);
            if (before == "noexcept" || before == "decltype" || before == "requires") {
                i = open - 1;
                continue;
            }
            return one_of(before, kControl) ? kNone : open;
        }
        if (w == "]" && i + 1 == brace) return *lambda = true, kNone;
        // (What may stand between them: const, noexcept, -> and a type.)
        if (w == ">" || w == ">>" || w == "]") {
            u32 deep = 0;
            for (; i > 0; --i) {
                const std::string_view x = s.word(i);
                if (x == ">>") deep += 2;
                else if (x == ">" || x == "]") ++deep;
                else if ((x == "<" || x == "[") && --deep == 0) break;
                else if (x == ";" || x == "{" || x == "}") return kNone;
            }
            continue;
        }
        if (t[i].kind == SourceCode::kWord ? !one_of(w, kNoType) && w != "try" : w == "::" || w == ":" || w == "->" || w == "-" || w == "&" || w == "&&" || w == "*") continue;
        return kNone;
    }
    return kNone;
}

u32 line_of(const SourceCode& s, u32 token) { return token < s.tokens().size() ? static_cast<u32>(s.place(s.tokens()[token].at).line) : 0; }

// Where the statement at a token ends (its last token).
u32 statement_last(const SourceCode& s, u32 i) {
    const auto& t = s.tokens();
    for (; i < t.size(); ++i) {
        const std::string_view w = s.word(i);
        if (w == ";" || w == "}") return i;
        if ((w == "(" || w == "[" || w == "{") && t[i].match != kNone) {
            i = t[i].match;
            if (w == "{") return i;
        }
    }
    return t.empty() ? 0 : static_cast<u32>(t.size() - 1);
}

// The block a token is in: its first and last tokens. What a for or an if
// declares in its parentheses is in that statement.
std::pair<u32, u32> scope_of(const SourceCode& s, const CoroBody& b, u32 token) {
    const auto& t = s.tokens();
    for (u32 i = token; i-- > b.open;) {
        const std::string_view w = s.word(i);
        if ((w == ")" || w == "}" || w == "]") && t[i].match != kNone) {
            i = t[i].match;
            continue;
        }
        if (w == "{" && t[i].match != kNone) return {i, t[i].match};
        if (w == "(" && i && one_of(s.word(i - 1), kControl) && t[i].match != kNone) return {i, statement_last(s, t[i].match + 1)};
    }
    return {b.open, b.close};
}

bool declares(const SourceCode& s, u32 i) {
    const auto& t = s.tokens();
    if (!i || i + 1 >= t.size() || t[i].kind != SourceCode::kWord) return false;
    const std::string_view after = s.word(i + 1);
    if (after != "=" && after != ";" && after != "{" && after != "(" && after != "[" && after != ":" && after != "," && after != ")") return false;
    u32 p = i - 1;
    bool star = false;
    if (s.word(p) == ",") {
        // (Of "int a = 1, b = 2", b is one if a is.)
        while (p && s.word(p) == ",") {
            for (--p; p && s.word(p) != "," && !declares(s, p); --p) {
                const std::string_view w = s.word(p);
                if (w == ";" || w == "{" || w == "}" || w == "(") {
                    if (t[p].match == kNone || t[p].match > p) return false;
                }
                if ((w == ")" || w == "}" || w == "]") && t[p].match != kNone) p = t[p].match;
            }
            if (s.word(p) != ",") return p && t[p].kind == SourceCode::kWord;
        }
        return false;
    }
    for (; p && (s.word(p) == "*" || s.word(p) == "&" || s.word(p) == "&&" || s.word(p) == "const"); --p) star = true;
    if (s.word(p) == ">") return true;
    if (t[p].kind != SourceCode::kWord || one_of(s.word(p), kNoType)) return false;
    if (!star) return true;
    // ("a * b" is a product, "A * b" where a statement starts a declaration.)
    while (p > 1 && s.word(p - 1) == "::") p -= 2;
    static constexpr std::string_view kStarts[] = {";", "{", "}", "(", "const", "static", ",", ")"};
    return !p || one_of(s.word(p - 1), kStarts);
}

std::string on_line(u32 line) { return "on line " + std::to_string(line); }
std::string lines(const char* what, u32 line) { return std::string(what) + " " + on_line(line); }
const char* word_of(const CoroBody::Suspend& p) { return p.yields ? "co_yield" : "co_await"; }

// Where a name's variable is used after a suspension it lives across.
CoroWhy why_after(const SourceCode& s, const CoroBody& b, std::string_view name, u32 from, u32 scope_end) {
    CoroWhy out;
    std::vector<u32> uses;
    for (u32 i = from + 1; i < scope_end; ++i) {
        if (s.word(i) != name || s.word(i - 1) == "." || s.word(i - 1) == "->") continue;
        // (Another variable of its name, in a block inside: from there on it is that one's.)
        if (declares(s, i))
            if (const u32 end = scope_of(s, b, i).second; end < scope_end) {
                i = end;
                continue;
            }
        uses.push_back(i);
    }
    // (One that a co_await gives its value is not there yet while that waits.)
    const u32 made = [&] {
        const auto& t = s.tokens();
        u32 i = from + 1;
        if (from == b.open) return from;
        for (; i < scope_end; ++i) {
            const std::string_view w = s.word(i);
            if (w == ";" || w == "," || w == ")" || w == "}") break;
            if ((w == "(" || w == "[" || w == "{") && t[i].match != kNone) i = t[i].match;
        }
        return i;
    }();
    const CoroBody::Suspend* across = nullptr;
    for (const CoroBody::Suspend& p : b.suspends) {
        if (p.token <= made || p.token >= scope_end) continue;
        if (!across) across = &p;
        // (What the co_await itself is given is used before it suspends.)
        const u32 end = [&] {
            const auto& t = s.tokens();
            u32 i = p.token + 1;
            for (; i < scope_end; ++i) {
                const std::string_view w = s.word(i);
                if (w == ";" || w == ")" || w == "," || w == "}" || w == "]") break;
                if ((w == "(" || w == "[" || w == "{") && t[i].match != kNone) i = t[i].match;
            }
            return i;
        }();
        for (const u32 u : uses)
            if (u > end) return out.why = "used " + on_line(line_of(s, u)) + ", after the " + lines(word_of(p), p.line), out;
    }
    for (const CoroBody::Suspend& p : b.suspends)
        for (const CoroBody::Loop& l : b.loops)
            if (p.token > l.from && p.token < l.to && from < l.from && l.to <= scope_end)
                for (const u32 u : uses)
                    if (u > l.from && u < l.to) return out.why = "used " + on_line(line_of(s, u)) + " when the " + lines("loop", l.line) + " comes round, after the " + lines(word_of(p), p.line), out;
    out.needed = false;
    out.why = across ? "not named after the " + lines(word_of(*across), across->line) + ": there only to be destroyed, or for a debugger" : "never lives across a co_await: the compiler keeps every variable";
    return out;
}

// A name a compiler gave in the frame, taken apart.
struct Read {
    CoroItem::Kind kind = CoroItem::kVariable;
    std::string name;  // the source's ("": it has none)
    std::string why;   // ("": the source is to say)
    u32 suspend = kNone;  // which co_await it is of
    std::string scope;    // the block it is in, as the compiler numbers them ("": not said)
    bool typed = false;   // named only for its type
};

bool digits(std::string_view s) { return !s.empty() && s.find_first_not_of("0123456789") == std::string_view::npos; }
constexpr const char* kResume = "where to go on when it is resumed", *kDestroy = "what destroys it, wherever it has stopped";
constexpr const char* kIndex = "which suspension it has stopped at";
constexpr const char* kPromise = "the promise: what its caller and it talk through";

// The names of a range-based for's own, in both compilers.
bool range_for(std::string_view n, Read* r) {
    if (!n.starts_with("__")) return false;
    n.remove_prefix(2);
    if (n.starts_with("for_")) n.remove_prefix(4);
    const std::string_view what = n.substr(0, n.find_first_of("0123456789_ "));
    if (what == "range") r->why = "what a range-based for goes over";
    else if (what == "begin") r->why = "where a range-based for has got to";
    else if (what == "end") r->why = "where a range-based for stops";
    else return false;
    r->kind = CoroItem::kTemporary;
    return true;
}

Read read_gcc(std::string_view n) {
    Read r;
    static constexpr std::pair<std::string_view, const char*> kOwn[] = {
        {"_Coro_resume_fn", kResume}, {"_Coro_destroy_fn", kDestroy}, {"_Coro_resume_index", kIndex}, {"_Coro_frame_refcount", "who still uses the frame: it, and who made it"},
        {"_Coro_frame_needs_free", "whether its memory is its own to free"}, {"_Coro_initial_await_resume_called", "whether it has started: how an exception leaves it"},
        {"_Coro_self_handle", "the handle to itself that it gives what it waits on"}, {"_Coro_actor_continue", "which suspension it goes on to"},
    };
    if (n == "_Coro_promise") return r.kind = CoroItem::kPromise, r.why = kPromise, r;
    if (n == "__closure") return r.kind = CoroItem::kParameter, r.name = n, r.why = "the lambda: only its address is kept, so what it captured is gone once the lambda is", r;
    for (const auto& [name, why] : kOwn)
        if (n == name) return r.kind = CoroItem::kRuntime, r.why = why, r;
    if (n.starts_with("_Coro_")) return r.kind = CoroItem::kRuntime, r.why = "the compiler's own", r;
    // (What is in a block ends in how deep that is and its number.)
    std::string_view name = n;
    const size_t b = n.rfind('_'), a = b == std::string_view::npos || !b ? b : n.rfind('_', b - 1);
    if (a != std::string_view::npos && a && b != std::string_view::npos && digits(n.substr(b + 1)) && digits(n.substr(a + 1, b - a - 1))) name = n.substr(0, a), r.scope = n.substr(a + 1);
    if (range_for(name, &r)) return r;
    if (!r.scope.empty()) {
        if (name == "Is") return r.kind = CoroItem::kAwaiter, r.why = "what it waits on before it starts (initial_suspend)", r;
        if (name == "Fs") return r.kind = CoroItem::kAwaiter, r.why = "what it waits on at its end (final_suspend)", r;
        if ((name.starts_with("Aw") || name.starts_with("Yd")) && digits(name.substr(2))) return r.kind = CoroItem::kAwaiter, r.suspend = static_cast<u32>(std::stoul(std::string(name.substr(2)))), r;
        if (name.starts_with('T') && digits(name.substr(1))) return r.kind = CoroItem::kTemporary, r;
    }
    r.name = name;
    return r;
}

Read read_clang(std::string_view n) {
    Read r;
    if (n == "__resume_fn") return r.kind = CoroItem::kRuntime, r.why = kResume, r;
    if (n == "__destroy_fn") return r.kind = CoroItem::kRuntime, r.why = kDestroy, r;
    if (n == "__coro_index") return r.kind = CoroItem::kRuntime, r.why = kIndex, r;
    if (n == "__promise") return r.kind = CoroItem::kPromise, r.why = kPromise, r;
    if (range_for(n, &r)) return r;
    // (One it has no name for is called by its type and a number.)
    const size_t b = n.rfind('_');
    const std::string_view type = b == std::string_view::npos ? std::string_view() : n.substr(0, b);
    if (b == 0 && digits(n.substr(1))) return r.typed = true, r;
    if (b != std::string_view::npos && digits(n.substr(b + 1)))
        for (const std::string_view start : {"struct_", "class_", "union_", "enum_", "__int_", "__float", "__double", "PointerType", "UnknownType", "floating_type_", "coro_"})
            if (type.starts_with(start)) return r.typed = true, r;
    r.name = n;
    return r;
}

// How a compiler calls a coroutine's frame: the function's symbol and this.
struct FrameNames {
    std::string_view end;
    Read (*read)(std::string_view name);
};
constexpr FrameNames kFrames[] = {{".Frame", read_gcc}, {".coro_frame_ty", read_clang}};

// The size a coroutine asks for: a number in its first part, not long
// before it calls an operator new, that a frame of it can have.
u64 asked_size(const BinFile& f, const ObjectCode& code, std::string_view symbol, u64 least, u64 most) {
    for (const BinSymbol& s : f.symbols) {
        std::string_view n = s.name;
        if (f.prefix && n.starts_with(f.prefix)) n.remove_prefix(1);
        if (s.needed || n != symbol || s.section >= f.sections.size()) continue;
        const auto insns = code.code(s.section, s.addr, s.addr + s.size);
        for (size_t i = 0; i < insns.size(); ++i) {
            std::string_view to = insns[i].callee;
            if (f.prefix && to.starts_with(f.prefix)) to.remove_prefix(1);
            if (!to.starts_with("_Zn") && to.find("nwE") == std::string_view::npos && to.find("naE") == std::string_view::npos) continue;
            for (size_t k = i; k-- > 0 && i - k < 24;)
                for (const u64 v : ObjectCode::numbers(insns[k].text))
                    if (v >= least && v <= most) return v;
        }
    }
    return 0;
}

// Which of kFrames a type's name ends as, or is in one that does (never
// found in it: it is none).
std::string_view names_end(std::string_view name) {
    for (const FrameNames& k : kFrames)
        if (name.find(k.end) != std::string_view::npos) return k.end;
    return std::string_view("\n");
}

// A name as a person would write it.
std::string short_name(std::string_view name) {
    std::string s = short_type_names(name);
    for (constexpr std::string_view kIn = "__n4861::"; s.find(kIn) != std::string::npos;) s.erase(s.find(kIn), kIn.size());
    return s;
}

// A type's name as clang has it in the ones it calls by it.
std::string flattened(std::string_view name) {
    std::string out;
    for (const char c : name) out += (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ? c : '_';
    return out;
}

bool same_file(std::string_view a, std::string_view b) {
    const std::string_view &longer = a.size() > b.size() ? a : b, &shorter = a.size() > b.size() ? b : a;
    return !shorter.empty() && longer.ends_with(shorter) && (longer.size() == shorter.size() || shorter[0] == '/' || longer[longer.size() - shorter.size() - 1] == '/');
}

// What the body's own code says is at a place of the frame: a variable, or
// what one is worked out from.
struct Placed {
    std::string name, type;
    u32 line = 0;
    bool itself = false;
};

// Where that code has its frame and what is in it: a variable whose place is
// so far on from the register that has the frame is what is there. (An
// optimizer drops the names of what it moves, not these.)
std::map<u64, Placed> named_places(const DebugInfo& info, std::string_view symbol) {
    std::map<u64, Placed> out;
    const std::string whole = demangled(symbol);
    for (const DebugFunction& fn : info.functions()) {
        const std::string_view n = fn.name;
        if (!n.starts_with(whole) || n.find("resume", whole.size()) == std::string_view::npos) continue;
        const std::vector<DebugLocal> locals = info.locals(fn);
        std::vector<DebugLocal::Place> frame;
        for (const DebugLocal& l : locals)
            if (!l.depth && l.name == "__coro_frame") frame = l.places;
        for (const DebugLocal& l : locals) {
            if (l.depth || l.name == "__coro_frame" || l.name == "this" || l.kind == DebugLocal::kInlined) continue;
            for (const DebugLocal::Place& p : l.places)
                for (const DebugLocal::Place& in : frame)
                    if (p.base != ~0u && p.base == in.base && p.from > in.from && (p.always || in.always || (p.lo < in.hi && in.lo < p.hi)))
                        if (Placed& at = out[static_cast<u64>(p.from - in.from)]; at.name.empty() || (p.itself && !at.itself)) at = {l.name, l.type, l.line, p.itself};
        }
    }
    return out;
}

// What an awaiter named only for its type is of: the co_awaits that are
// given one by that type's name, else any.
void waited(CoroItem& x, const DebugType& type, const CoroBody* body) {
    std::string_view name = type.name;
    name = name.substr(0, name.find('<'));
    if (const size_t in = name.rfind("::"); in != std::string_view::npos) name.remove_prefix(in + 2);
    std::vector<const CoroBody::Suspend*> of;
    if (body)
        for (const CoroBody::Suspend& p : body->suspends) {
            const size_t end = std::min(p.text.find_first_of("({<"), p.text.size());
            const std::string_view called = std::string_view(p.text).substr(0, end);
            if (!p.yields && end < p.text.size() && (called == name || (called.ends_with(name) && called[called.size() - name.size() - 1] == ':'))) of.push_back(&p);
        }
    if (of.size() == 1) {
        x.line = of[0]->line, x.why = "what the " + lines(word_of(*of[0]), of[0]->line) + " waits on: " + of[0]->text;
    } else if (!of.empty()) {
        x.line = of[0]->line, x.why = "what one of the co_awaits on lines ";
        for (size_t i = 0; i < of.size(); ++i) x.why += (i ? i + 1 == of.size() ? " and " : ", " : "") + std::to_string(of[i]->line);
        x.why += " waits on";
    } else {
        x.why = "what a co_await waits on, or the start or the end";
    }
}

}  // namespace

const char* coro_kind(CoroItem::Kind k) {
    static constexpr const char* kWords[] = {"runtime", "promise", "parameter", "variable", "awaiter", "temporary", "padding"};
    return kWords[k];
}

std::vector<CoroBody> coro_bodies(const SourceCode& s) {
    const auto& t = s.tokens();
    std::map<u32, CoroBody> found;  // (by its {)
    for (u32 i = 0; i < t.size(); ++i) {
        const std::string_view w = s.word(i);
        if (t[i].kind != SourceCode::kWord || (w != "co_await" && w != "co_yield" && w != "co_return")) continue;
        // The function it is in: out from block to block.
        for (u32 k = i; k-- > 0;) {
            const std::string_view x = s.word(k);
            if ((x == ")" || x == "}" || x == "]") && t[k].match != kNone) {
                k = t[k].match;
                continue;
            }
            if (x != "{" || t[k].match == kNone) continue;
            bool lambda = false;
            const u32 params = parameters(s, k, &lambda);
            if (params == kNone && !lambda) continue;
            CoroBody& b = found[k];
            b.params = params, b.open = k, b.close = t[k].match;
            b.first_line = line_of(s, params == kNone ? k : params), b.last_line = line_of(s, b.close);
            if (w != "co_return") {
                CoroBody::Suspend p;
                p.token = i, p.line = line_of(s, i), p.yields = w == "co_yield";
                u32 end = i;
                for (u32 e = i + 1; e < b.close; end = e++) {
                    const std::string_view y = s.word(e);
                    if (y == ";" || y == ")" || y == "," || y == "}" || y == "]") break;
                    if ((y == "(" || y == "[" || y == "{") && t[e].match != kNone) e = t[e].match;
                }
                if (end > i) {
                    const std::string_view whole = s.text().substr(t[i + 1].at, t[end].to - t[i + 1].at);
                    for (const char c : whole) {
                        const bool space = c == ' ' || c == '\n' || c == '\t' || c == '\r';
                        if (!space || !p.text.ends_with(' ')) p.text += space ? ' ' : c;
                    }
                    if (p.text.size() > 48) {
                        size_t cut = 45;
                        while (cut && (static_cast<u8>(p.text[cut]) & 0xC0) == 0x80) --cut;  // (not inside a character)
                        p.text = p.text.substr(0, cut) + "...";
                    }
                }
                b.suspends.push_back(std::move(p));
            }
            break;
        }
    }
    std::vector<CoroBody> out;
    for (auto& [at, b] : found) {
        for (u32 i = b.open + 1; i < b.close; ++i) {
            const std::string_view w = s.word(i);
            if (w != "for" && w != "while" && w != "do") continue;
            u32 k = i + 1;
            if (w == "for" && s.word(k) == "co_await") ++k;
            if (w != "do") {
                if (s.word(k) != "(" || t[k].match == kNone) continue;
                k = t[k].match + 1;
                if (w == "while" && s.word(k) == ";") continue;  // (a do's)
            }
            b.loops.push_back({i, statement_last(s, k), line_of(s, i)});
        }
        // (The nearest one a suspension is in says it best.)
        std::ranges::stable_sort(b.loops, {}, [](const CoroBody::Loop& l) { return l.to - l.from; });
        out.push_back(std::move(b));
    }
    return out;
}

CoroWhy coro_why(const SourceCode& s, const CoroBody& b, std::string_view name, u32 nth) {
    const auto& t = s.tokens();
    CoroWhy out;
    if (name == "this") {
        out.why = "the object it was called on: only its address is kept, so that has to outlive it", out.line = b.first_line;
        return out;
    }
    struct Declared {
        u32 token;
        std::pair<u32, u32> scope;
    };
    std::vector<Declared> all;
    if (b.params != kNone)
        for (u32 i = b.params + 1; i < t[b.params].match; ++i)
            if (s.word(i) == name && (s.word(i + 1) == "," || s.word(i + 1) == ")" || s.word(i + 1) == "=" || s.word(i + 1) == "[")) all.push_back({i, {b.params, b.close}});
    const bool parameter = !all.empty();
    for (u32 i = b.open + 1; i < b.close; ++i)
        if (s.word(i) == name && declares(s, i)) all.push_back({i, scope_of(s, b, i)});
    std::ranges::stable_sort(all, {}, [](const Declared& d) { return d.scope.first; });
    if (nth >= all.size()) return out;
    const Declared& d = all[nth];
    out.line = line_of(s, d.token);
    if (parameter && !nth) {
        // Its type: a reference's thing is not copied, a pointer's neither.
        u32 k = d.token - 1;
        const bool by_reference = s.word(k) == "&" || s.word(k) == "&&";
        const CoroWhy after = why_after(s, b, name, b.open, b.close);
        out.why = by_reference ? "a parameter by reference: only its address is kept, so what it refers to has to outlive the coroutine" : "a parameter: copied in, as its caller may be gone when it is resumed";
        if (after.needed) out.why += "; " + after.why;
        out.needed = by_reference || after.needed;
        return out;
    }
    const u32 line = out.line;
    out = why_after(s, b, name, d.token, d.scope.second);
    out.line = line;
    return out;
}

std::vector<CoroFrame> coro_frames(const BinFile& f, const DebugInfo& info, const ObjectCode& code, std::string_view source, std::string_view path) {
    std::vector<CoroFrame> out;
    const SourceCode text(source);
    const std::vector<CoroBody> bodies = coro_bodies(text);
    struct Flat {
        const DebugType* type = nullptr;  // (null: several templates' are called so)
        std::string name;
    };
    std::unordered_map<std::string, Flat> flat;  // (made when one is asked for)
    const auto type_called = [&](std::string_view called) -> const Flat* {
        if (flat.empty())
            for (const DebugType& t : info.types()) {
                if (t.name.find(names_end(t.name)) != std::string::npos) continue;
                flat.try_emplace(flattened(t.name), Flat{&t, t.name});
                const size_t args = t.name.find('<');
                if (args == std::string::npos || !args || !t.name.ends_with('>')) continue;
                const auto [it, fresh] = flat.try_emplace(flattened(std::string_view(t.name).substr(0, args)), Flat{&t, t.name});
                if (!fresh && it->second.type != &t) it->second = {nullptr, t.name.substr(0, args)};
            }
        if (const size_t in = called.rfind("::"); in != std::string_view::npos) called.remove_prefix(in + 2);
        for (const std::string_view start : {"struct_", "class_", "union_", "enum_"})
            if (called.starts_with(start)) {
                const auto it = flat.find(std::string(called.substr(start.size())));
                return it == flat.end() ? nullptr : &it->second;
            }
        return nullptr;
    };
    std::vector<std::string> seen;
    for (const DebugType& t : info.types()) {
        const FrameNames* names = nullptr;
        for (const FrameNames& k : kFrames)
            if (t.name.ends_with(k.end)) names = &k;
        if (!names || t.declared || t.kind != DebugType::kStruct) continue;
        std::string_view symbol = std::string_view(t.name).substr(0, t.name.size() - names->end.size());
        if (const size_t scope = symbol.rfind("::"); scope != std::string_view::npos) symbol.remove_prefix(scope + 2);
        if (std::ranges::find(seen, symbol) != seen.end()) continue;
        seen.emplace_back(symbol);
        CoroFrame c;
        c.name = short_name(demangled(symbol)), c.path = info.path(t.unit, t.file), c.line = t.line;
        const std::vector<DebugMember> members = info.members(t);

        // Its body: GCC says the line of its last brace, clang of its name.
        const CoroBody* body = nullptr;
        if (same_file(c.path, path)) {
            const bool last = names->read == read_gcc;
            for (const CoroBody& b : bodies) {
                if (last ? b.last_line != t.line : b.last_line < t.line || b.first_line > t.line + 16) continue;
                // (The nearest after its name; of several on a line, a lambda's is the last to start.)
                const auto apart = [&](const CoroBody& x) { return x.first_line > t.line ? x.first_line - t.line : t.line - x.first_line; };
                const bool lambda = symbol.find("Ul") != std::string_view::npos;
                if (!body || (last ? lambda == (b.open > body->open) : apart(b) < apart(*body) || (apart(b) == apart(*body) && lambda))) body = &b;
            }
        }
        if (body) c.line = body->first_line, c.last_line = body->last_line, c.suspends = static_cast<u32>(body->suspends.size());

        const std::map<u64, Placed> places = names->read == read_clang ? named_places(info, symbol) : std::map<u64, Placed>{};
        std::map<std::string, u32> named;            // (how many of a name so far)
        std::map<std::string, u32> scopes;           // (a block's number to the suspension in it)
        std::vector<std::pair<size_t, std::string>> temporaries;
        std::vector<size_t> order;                   // (GCC's of one name by their blocks' numbers)
        std::vector<Read> reads;
        // (With none of the source's names left, those have gone.)
        bool optimized = true;
        for (const DebugMember& m : members) reads.push_back(m.kind == DebugMember::kHole ? Read{} : names->read(m.name));
        for (size_t i = 0; i < members.size(); ++i) order.push_back(i), optimized = optimized && (reads[i].name.empty() || reads[i].typed);
        const auto block = [&](size_t i) {
            const std::string& s = reads[i].scope;
            const size_t at = s.find('_');
            return at == std::string::npos ? 0ul : std::stoul(s.substr(at + 1));
        };
        std::ranges::stable_sort(order, {}, block);
        for (const size_t i : order) {
            const DebugMember& m = members[i];
            CoroItem x;
            x.at = m.at, x.size = m.size;
            if (m.kind == DebugMember::kHole) {
                x.kind = CoroItem::kPadding, x.why = "nothing: what is after it is aligned";
                c.items.push_back(std::move(x));
                continue;
            }
            Read& r = reads[i];
            x.kind = r.kind, x.name = r.name, x.why = r.why, x.type = m.type;
            if (x.kind == CoroItem::kRuntime && x.type.find(names->end) != std::string::npos) x.type = "void (*)(void*)";
            if (const size_t own = x.type.rfind("::"); own != std::string::npos && x.type.find(names->end) != std::string::npos) x.type = x.type.substr(own + 2);
            const DebugType* type = info.type_at(m.of);
            if (x.kind == CoroItem::kPromise && type) x.type = type->name;
            if (r.typed) {
                const std::string_view called = std::string_view(m.name).substr(0, m.name.rfind('_'));
                if (const Flat* const t2 = type_called(called)) type = t2->type, x.type = t2->name;
                else if (called.starts_with("PointerType")) x.type = "a pointer";
                else if (called.empty()) x.type = std::to_string(m.size) + " bytes";
                else if (called.starts_with("__int_")) x.type = "a number of " + std::string(called.substr(6)) + " bits";
                if (const auto it = places.find(m.at); it != places.end()) {
                    r.typed = false;
                    if (range_for(it->second.name, &r)) x.kind = r.kind, x.why = r.why;
                    else if (it->second.itself) x.name = it->second.name, x.type = it->second.type;
                    else x.kind = CoroItem::kTemporary, x.line = it->second.line, x.why = "what " + it->second.name + " is worked out from; the optimizer keeps this in its place";
                }
            } else if (m.name == "__coro_index") {
                x.type = "a number";
            }
            x.type = short_name(x.type);
            if (r.suspend != kNone) {
                scopes.try_emplace(r.scope, r.suspend);
                x.why = "what a co_await waits on";
                if (body && r.suspend < body->suspends.size()) {
                    const CoroBody::Suspend& p = body->suspends[r.suspend];
                    x.line = p.line, x.why = "what the " + lines(word_of(p), p.line) + " waits on: " + p.text;
                }
            } else if (r.typed) {
                // (Nothing else has its name: what it is for is not said.)
                const bool awaiter = type && std::ranges::any_of(info.methods(*type), [](const DebugMethod& w) { return w.name == "await_ready"; });
                const bool promise = m.at == 2ull * (f.code.wide ? 8 : 4);
                if (promise) x.kind = CoroItem::kPromise, x.why = kPromise;
                else if (awaiter) x.kind = CoroItem::kAwaiter, waited(x, *type, body);
                else x.kind = CoroItem::kTemporary, x.why = optimized ? "a variable or a temporary that lives across a co_await: the optimizer kept no name for it" : "a temporary that lives across a co_await";
            } else if (x.kind == CoroItem::kTemporary && x.why.empty()) {
                temporaries.emplace_back(c.items.size(), r.scope);
                x.why = "a temporary that lives across a co_await";
            } else if (x.why.empty() && !x.name.empty()) {
                if (body) {
                    const CoroWhy w = coro_why(text, *body, x.name, named[x.name]++);
                    x.why = w.why, x.line = w.line, x.needed = w.needed;
                    if (w.why.starts_with("a parameter") || x.name == "this") x.kind = CoroItem::kParameter;
                }
                if (x.why.empty()) x.why = "lives across a co_await, or the compiler keeps it anyway";
            }
            c.items.push_back(std::move(x));
        }
        for (const auto& [i, scope] : temporaries)
            if (const auto it = scopes.find(scope); it != scopes.end() && body && it->second < body->suspends.size()) {
                const CoroBody::Suspend& p = body->suspends[it->second];
                c.items[i].line = p.line, c.items[i].why = "a temporary of the " + lines(word_of(p), p.line) + ", there until that statement ends";
            }
        std::ranges::stable_sort(c.items, {}, &CoroItem::at);

        u64 end = 0;
        for (const CoroItem& x : c.items)
            if (x.kind != CoroItem::kPadding) end = std::max(end, x.at + x.size);
        c.size = asked_size(f, code, symbol, end, std::max(t.size, end));
        c.asked = c.size;
        if (!c.size) c.size = t.size;
        // (Clang's debug information may have it end later than it does.)
        while (!c.items.empty() && c.items.back().kind == CoroItem::kPadding && c.items.back().at >= c.size) c.items.pop_back();
        if (!c.items.empty() && c.items.back().kind == CoroItem::kPadding) c.items.back().size = c.size - c.items.back().at;
        out.push_back(std::move(c));
    }
    std::ranges::stable_sort(out, {}, &CoroFrame::line);
    return out;
}

}  // namespace blit
