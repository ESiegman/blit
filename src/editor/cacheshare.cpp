#include "cacheshare.hpp"

#include <algorithm>
#include <cctype>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>
#include <utility>

#include "debuginfo.hpp"
#include "signatures.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kNone = ~size_t{0};

using Words = std::vector<std::string>;

bool has(const Words& all, std::string_view w) { return std::ranges::find(all, w) != all.end(); }
void add(Words* to, std::string_view w) {
    if (!has(*to, w)) to->emplace_back(w);
}
template <size_t N>
bool one_of(std::string_view w, const std::string_view (&list)[N]) {
    return std::ranges::find(list, w) != std::end(list);
}

// The last word of a type's or a function's name: "Ring" of "net::Ring<int>".
std::string_view last_word(std::string_view name) {
    u32 deep = 0;
    size_t from = 0, to = name.size();
    for (size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        if (c == '<') {
            if (!deep++) to = i;
        } else if (c == '>') {
            deep -= deep ? 1 : 0;
        } else if (c == ':' && !deep) {
            from = i + 1, to = name.size();
        }
    }
    return name.substr(from, to - from);
}

// ---------------------------------------------------------------- the code

// What starts a thread, and which of its arguments the thread runs. A new
// way of starting one is a row.
struct Starter {
    std::string_view name;
    u32 argument = 0;     // (counted from 0)
    bool declares = false;  // a type: `std::thread t(work, x)` too, and a list of them's emplace_back(work, x)
    bool many = false;    // starts several at once
};
constexpr Starter kStarts[] = {
    {"thread", 0, true, false},  {"jthread", 0, true, false}, {"async", 0, false, false},
    {"pthread_create", 2, false, false}, {"thrd_create", 1, false, false}, {"CreateThread", 2, false, false}, {"_beginthreadex", 2, false, false}, {"_beginthread", 0, false, false},
    {"kthread_run", 0, false, false}, {"kthread_create", 0, false, false}, {"SDL_CreateThread", 0, false, false}, {"g_thread_new", 1, false, false},
    {"xTaskCreate", 0, false, false}, {"xTaskCreateStatic", 0, false, false}, {"xTaskCreatePinnedToCore", 0, false, false},
    {"k_thread_create", 3, false, false}, {"K_THREAD_DEFINE", 2, false, false}, {"osThreadNew", 0, false, false}, {"tx_thread_create", 2, false, false},
    {"parallel_for", 1, false, true}, {"parallel_for_each", 1, false, true},
};
constexpr std::string_view kJoins[] = {"join", "pthread_join", "thrd_join", "WaitForMultipleObjects", "kthread_stop", "g_thread_join", "SDL_WaitThread", "k_thread_join"};

const Starter* starter(std::string_view w) {
    for (const Starter& s : kStarts)
        if (s.name == w) return &s;
    return nullptr;
}

// Words of a type that say nothing of which one it is.
constexpr std::string_view kPlainWords[] = {"const", "volatile", "std", "struct", "class", "union", "enum", "typename", "static", "extern", "inline", "mutable", "constexpr", "constinit", "thread_local",
                                            "register", "restrict", "__restrict", "alignas", "_Alignas", "signed", "unsigned", "auto", "decltype"};
// Words a statement starts with that declare nothing.
constexpr std::string_view kNotTypes[] = {"return", "if", "else", "for", "while", "do", "switch", "case", "default", "break", "continue", "goto", "delete", "new", "throw", "try", "catch", "using", "typedef",
                                          "namespace", "template", "public", "private", "protected", "friend", "operator", "sizeof", "co_await", "co_return", "co_yield", "this", "and", "or", "not"};

// What a method called on a field does to it.
constexpr std::string_view kWriting[] = {"store", "exchange", "compare_exchange_weak", "compare_exchange_strong", "test_and_set", "clear", "lock", "unlock", "try_lock", "lock_shared", "unlock_shared", "try_lock_shared",
                                         "acquire", "release", "try_acquire", "push_back", "emplace_back", "push_front", "emplace_front", "pop_back", "pop_front", "push", "pop", "emplace", "insert", "erase", "resize", "reset",
                                         "assign", "swap", "append", "count_down", "notify_one", "notify_all"};
bool writes_method(std::string_view m) { return one_of(m, kWriting) || m.starts_with("fetch_"); }

// Functions that take a place's address and only read it.
bool reads_place(std::string_view f) { return f.find("load") != std::string_view::npos || f.find("read") != std::string_view::npos || f.find("Load") != std::string_view::npos || f.find("Read") != std::string_view::npos; }
constexpr std::string_view kLockTypes[] = {"lock_guard", "unique_lock", "scoped_lock", "shared_lock", "MutexLock", "Guard", "LockGuard"};
bool locks_place(std::string_view f) {
    return (f.find("lock") != std::string_view::npos || f.find("Lock") != std::string_view::npos || f == "xSemaphoreTake" || f == "k_sem_take") && f.find("unlock") == std::string_view::npos && f.find("Unlock") == std::string_view::npos &&
           f.find("init") == std::string_view::npos && f.find("destroy") == std::string_view::npos;
}
bool unlocks_place(std::string_view f) { return f.find("unlock") != std::string_view::npos || f.find("Unlock") != std::string_view::npos || f == "xSemaphoreGive" || f == "k_sem_give"; }

// Whether a function makes or ends a thing: by the words its name is of
// ("ring_init", "resetStats").
bool sets_up(std::string_view name) {
    static constexpr std::string_view kSetUp[] = {"init", "initialize", "initialise", "create", "destroy", "make", "new", "free", "delete", "alloc", "setup", "teardown", "open", "close", "shutdown", "deinit", "construct", "destruct"};
    std::string word;
    const auto ends = [&] { return one_of(std::exchange(word, {}), kSetUp); };
    for (const char c : name) {
        const bool up = c >= 'A' && c <= 'Z';
        if ((c == '_' || up) && !word.empty() && ends()) return true;
        if (c != '_') word += up ? static_cast<char>(c + 32) : c;
    }
    return ends();
}

class Reader {
public:
    explicit Reader(std::string_view text) : t_(text) {}

    ShareFile run() {
        const SigFile file = sig_read(t_);
        std::vector<std::pair<u64, u64>> bodies;
        for (const Signature& s : file.sigs)
            if (s.defined && s.brace && s.body.b > s.brace) bodies.emplace_back(s.brace, s.body.b);
        // What is outside every function: the file's variables, its classes' members.
        std::ranges::sort(bodies);
        const std::vector<SigToken> all = sig_tokens(t_, {0, t_.size()});
        k_.clear();
        u64 past = 0;
        for (size_t i = 0, b = 0; i < all.size(); ++i) {
            while (b < bodies.size() && bodies[b].second <= all[i].a) ++b;
            if (all[i].a < past) continue;
            if (b < bodies.size() && all[i].a >= bodies[b].first) {
                past = bodies[b].second;
                k_.push_back({all[i].a, all[i].a, SigToken::kMark});  // (nothing: a function's place)
                continue;
            }
            k_.push_back(all[i]);
        }
        outside();
        for (const Signature& s : file.sigs) {
            if (!s.defined || !s.brace || s.body.b <= s.brace) continue;
            ShareUnit u;
            u.name = last_word(s.name), u.scope = last_word(s.scope);
            u.line = line_at(s.named.a);
            u.setup = u.name == u.scope || u.name.starts_with('~') || u.name == "operator=" || sets_up(u.name);
            locals_.clear();
            for (const SigParam& p : s.params) {
                Words w;
                for (const std::string& x : p.type)
                    if (is_name(x) && !one_of(x, kPlainWords)) add(&w, x);
                if (!p.called.empty()) locals_[p.called] = {std::move(w), false};
            }
            k_ = sig_tokens(t_, {s.brace, s.body.b});
            function(std::move(u), 0, k_.size());
        }
        return std::move(out_);
    }

private:
    struct Local {
        Words types;
        bool steps = false;  // a loop's own, so that it is another each time round
    };
    static bool is_name(std::string_view w) { return !w.empty() && (std::isalpha(static_cast<unsigned char>(w[0])) || w[0] == '_'); }

    std::string_view w(size_t i) const { return i < k_.size() ? t_.substr(k_[i].a, k_[i].b - k_[i].a) : std::string_view(); }
    bool name(size_t i) const { return i < k_.size() && k_[i].kind == SigToken::kName; }
    u32 line_at(u64 at) {
        if (at < line_from_) line_from_ = 0, line_ = 1;
        line_ += static_cast<u32>(std::count(t_.begin() + static_cast<i64>(line_from_), t_.begin() + static_cast<i64>(at), '\n'));
        line_from_ = at;
        return line_;
    }
    // Whether "++", "--", "+=" or "-=" is at i.
    bool steps(size_t i) const {
        const std::string_view x = w(i);
        return (x == "+" || x == "-") && i + 1 < k_.size() && k_[i].b == k_[i + 1].a && (w(i + 1) == x || w(i + 1) == "=");
    }
    // Past the bracket that closes the one at i; at most `end`.
    size_t closed(size_t i, size_t end) const {
        i64 deep = 0;
        for (; i < end; ++i) {
            const std::string_view x = w(i);
            if (x == "(" || x == "[" || x == "{") ++deep;
            else if ((x == ")" || x == "]" || x == "}") && --deep <= 0) return i + 1;
        }
        return end;
    }
    size_t opened(size_t i, size_t begin) const {  // the bracket that the one at i closes
        i64 deep = 0;
        for (;; --i) {
            const std::string_view x = w(i);
            if (x == ")" || x == "]" || x == "}") ++deep;
            else if ((x == "(" || x == "[" || x == "{") && --deep <= 0) return i;
            if (i <= begin) return begin;
        }
    }
    // Past a template's arguments that open at i (i itself: it opens none).
    size_t angles(size_t i, size_t end) const {
        i64 deep = 0;
        for (size_t j = i; j < end && j < i + 200; ++j) {
            const std::string_view x = w(j);
            if (x == "<") ++deep;
            else if (x == ">") {
                if (!--deep) return j + 1;
            } else if (x == ";" || x == "{" || x == "}" || x == "&&" || x == "||") return i;
        }
        return i;
    }
    // A declaration that starts at i: the name declared, and its type's
    // words; kNone where it is something else.
    size_t declared(size_t i, size_t end, Words* types) const {
        if (!name(i) || one_of(w(i), kNotTypes)) return kNone;
        size_t last = kNone;
        bool typed = false;
        while (i < end) {
            const std::string_view x = w(i);
            if (name(i)) {
                if ((x == "alignas" || x == "_Alignas" || x == "decltype" || x == "__attribute__") && w(i + 1) == "(") {
                    i = closed(i + 1, end);
                    typed = typed || x == "decltype";
                    continue;
                }
                if (last != kNone) {
                    typed = true;
                    if (!one_of(w(last), kPlainWords)) add(types, w(last));
                }
                last = i++;
                if (w(i) == "<") {
                    const size_t e = angles(i, end);
                    if (e == i) return kNone;
                    for (size_t j = i; j < e; ++j)
                        if (name(j) && !one_of(w(j), kPlainWords)) add(types, w(j));
                    i = e;
                }
            } else if (x == "::") {
                if (last != kNone && i + 1 < end) last = kNone;  // (a namespace's or a class's name)
                ++i;
            } else if (x == "*" || x == "&" || x == "&&") {
                if (last == kNone && !typed) return kNone;
                if (last != kNone) {
                    typed = true;
                    if (!one_of(w(last), kPlainWords)) add(types, w(last));
                }
                last = kNone;
                ++i;
            } else if (x == "[" && w(i + 1) == "[") {
                i = closed(i, end);
            } else if (x == "[" && last == kNone) {  // (auto [a, b])
                return kNone;
            } else {
                break;
            }
        }
        const std::string_view x = w(i);
        const bool ends = i >= end || x == ";" || x == "=" || x == "(" || x == "{" || x == "[" || x == ":" || x == ",";
        return last != kNone && typed && ends && !one_of(w(last), kNotTypes) ? last : kNone;
    }

    // The words of a stretch: the types of the names in it that are known here, the others as they are.
    void words_of(size_t from, size_t to, Words* out) const {
        for (size_t j = from; j < to; ++j) {
            if (!name(j) || one_of(w(j), kPlainWords)) continue;
            const auto it = locals_.find(w(j));
            if (it == locals_.end()) add(out, w(j));
            else
                for (const std::string& x : it->second.types) add(out, x);
        }
    }

    void outside() {
        ShareUnit file;
        for (size_t i = 0; i < k_.size(); ++i) {
            const std::string_view x = w(i);
            if (starter(x) && w(i + 1) == "(") i = started(i, i + 1, k_.size(), &file, false) - 1;
            const std::string_view before = i ? w(i - 1) : std::string_view(";");
            if (!before.empty() && before != ";" && before != "{" && before != "}" && before != ":") continue;
            Words types;
            size_t at = declared(i, k_.size(), &types);
            if (at == kNone || w(at + 1) == "(" || types.empty()) continue;
            const Words kept = types;
            out_.variables.emplace(w(at), std::move(types));
            // `Ring a, b;`
            for (size_t j = at + 1; j < k_.size() && w(j) != ";" && w(j) != "}"; ++j) {
                if (w(j) == "{" || w(j) == "(" || w(j) == "[") j = closed(j, k_.size()) - 1;
                else if (w(j) == ",") {
                    while (w(j + 1) == "*" || w(j + 1) == "&") ++j;
                    if (name(j + 1)) out_.variables.emplace(w(j + 1), kept);
                }
            }
        }
    }

    struct Held {
        std::string name;
        size_t until;  // the end of the block its guard is in
    };
    struct Loop {
        size_t from, to;
    };

    void function(ShareUnit u, size_t from, size_t to, bool looped = false) {
        const std::map<std::string, Local, std::less<>> before = locals_;
        std::vector<size_t> blocks;  // where each open one ends
        std::vector<Loop> loops;
        std::vector<Held> held;
        if (looped) loops.push_back({from, to});
        // Where its uses and calls while its threads run begin, and end.
        std::pair<size_t, size_t> first{kNone, kNone}, last{kNone, kNone};
        const auto running = [&] {
            if (first.first == kNone) first = {u.uses.size(), u.calls.size()};
            last = {kNone, kNone};
        };
        const auto start = [&](size_t i, size_t open) {
            running();
            return started(i, open, to, &u, std::ranges::any_of(loops, [&](const Loop& l) { return l.from <= i && i < l.to; }));
        };
        const std::set<std::string, std::less<>> stepped = std::exchange(stepped_, {});
        for (size_t i = from; i < to; ++i)
            if (name(i) && (steps(i + 1) || (i >= from + 2 && steps(i - 2) && w(i - 1) == w(i - 2)))) stepped_.emplace(w(i));
        size_t last_call = 0;
        for (size_t i = from; i < to; ++i) {
            const std::string_view x = w(i);
            while (!blocks.empty() && blocks.back() <= i) blocks.pop_back();
            std::erase_if(held, [&](const Held& h) { return h.until <= i; });
            if (x == "{") {
                blocks.push_back(closed(i, to));
                if (parallel(i)) {
                    running();
                    i = body(i + 1, blocks.back(), u, true) - 1;
                    last = {u.uses.size(), u.calls.size()};  // (it waits for them)
                    continue;
                }
            }
            const bool begins = i == from || w(i - 1) == ";" || w(i - 1) == "{" || w(i - 1) == "}" || w(i - 1) == ")" || w(i - 1) == ":" || w(i - 1) == "else" || w(i - 1) == "do";
            if (!name(i)) {
                // (A lambda that is given to no thread is read as part of the function.)
                continue;
            }
            if (x == "for" || x == "while" || x == "do") {
                size_t body_at = i + 1;
                if (x != "do") {
                    while (name(body_at)) ++body_at;
                    if (w(body_at) != "(") continue;
                    body_at = closed(body_at, to);
                }
                size_t end = body_at;
                while (end < to && w(end) != ";" && w(end) != "{") end = w(end) == "(" || w(end) == "[" ? closed(end, to) : end + 1;
                end = w(end) == "{" ? closed(end, to) : end + 1;
                if (x == "for") {
                    if (parallel(i)) {
                        running();
                        i = body(i + 1, end, u, true, i) - 1;
                        last = {u.uses.size(), u.calls.size()};
                        continue;
                    }
                    loop_names(i, body_at);
                }
                loops.push_back({i, end});
                continue;
            }
            const bool in_loop = std::ranges::any_of(loops, [&](const Loop& l) { return l.from <= i && i < l.to; });
            const size_t block = blocks.empty() ? to : blocks.back();
            if (begins || (w(i - 1) == "(" && i >= 2 && (w(i - 2) == "for" || w(i - 2) == "if" || w(i - 2) == "while"))) {
                Words types;
                const size_t at = declared(i, to, &types);
                if (at != kNone) {
                    const std::string called(w(at));
                    size_t open = at + 1;
                    // `std::thread t(work, &ring);`, `std::lock_guard g(m_);`
                    if (w(open) == "(" || w(open) == "{") {
                        const auto thread = std::ranges::find_if(types, [](const std::string& t) { const Starter* s = starter(t); return s && s->declares; });
                        if (thread != types.end() && types.front() == *thread) {
                            locals_[called] = {types, false};
                            for (; i < at && w(i) != *thread;) ++i;
                            size_t e = start(i, open);
                            // `std::thread a(work), b(rest);`
                            while (w(e) == "," && name(e + 1) && (w(e + 2) == "(" || w(e + 2) == "{")) {
                                locals_[std::string(w(e + 1))] = {types, false};
                                e = start(i, e + 2);
                            }
                            i = e - 1;
                            continue;
                        }
                        if (std::ranges::any_of(types, [](const std::string& t) { return one_of(t, kLockTypes); })) {
                            guarded_ = closed(open, to);
                            for (size_t j = open + 1, e = closed(open, to); j < e; ++j)
                                if (name(j) && (w(j + 1) == ")" || w(j + 1) == "}" || w(j + 1) == ",")) held.push_back({std::string(w(j)), block});
                        }
                    }
                    if (types.empty()) {  // auto: what it is made from
                        size_t e = open;
                        while (e < to && w(e) != ";" && w(e) != "{" && w(e) != ")") e = w(e) == "(" || w(e) == "[" ? closed(e, to) : e + 1;
                        words_of(open, e, &types);
                    }
                    const bool steps = locals_.contains(called) && locals_[called].steps && w(i - 1) == "(";
                    // (An element picked from an array by a number of this thread's own.)
                    if (w(open) == "=" || w(open) == "(" || w(open) == "{" || w(open) == ":")
                        for (size_t j = open; j < to && w(j) != ";"; ++j)
                            if (w(j) == "[" && j > open && picked(j)) mine_.insert(called);
                    locals_[called] = {std::move(types), steps};
                    i = at;
                    continue;
                }
            }
            // A member of something in brackets, or of what a call gives:
            // (*p).x, ((struct ring *)arg)->head, slots.back().n.
            Words base;
            const bool member = i > from && (w(i - 1) == "." || w(i - 1) == "->");
            if (member) {
                if (i < from + 3 || w(i - 2) != ")") continue;
                const size_t open = opened(i - 2, from);
                if (open == from || !name(open - 1) || one_of(w(open - 1), kNotTypes)) words_of(open + 1, i - 2, &base);
                else if (open >= from + 3 && (w(open - 2) == "." || w(open - 2) == "->") && name(open - 3)) words_of(open - 3, open - 2, &base);
            }
            if (const Starter* s = starter(x); s && i > from && !member) {
                size_t open = i + 1;
                if (w(open) == "<") open = angles(open, to);
                if (w(open) == "(" || (s->declares && w(open) == "{")) {
                    i = start(i, open) - 1;
                    continue;
                }
            }
            if (w(i + 1) == "::" || one_of(x, kNotTypes)) {
                if (x != "this") continue;
            }
            i = chain(i, from, to, &u, &held, block, in_loop, &last_call, member ? &base : nullptr) - 1;
            if (thread_list_ != kNone) {  // threads_.emplace_back(work, ...)
                const size_t at = std::exchange(thread_list_, kNone);
                i = start(at, at + 1) - 1;
            }
            if (std::exchange(joined_, false) && first.first != kNone && last.first == kNone) last = {u.uses.size(), u.calls.size()};
        }
        locals_ = before;
        stepped_ = stepped;
        if (first.first != kNone) {
            u.starts = true;
            const auto cut = [](auto& v, size_t a, size_t b, auto* rest) {
                b = std::min(b, v.size());
                if (rest) rest->assign(v.begin(), v.begin() + static_cast<i64>(a)), rest->insert(rest->end(), v.begin() + static_cast<i64>(b), v.end());
                v.erase(v.begin() + static_cast<i64>(b), v.end());
                v.erase(v.begin(), v.begin() + static_cast<i64>(std::min(a, b)));
            };
            cut(u.uses, first.first, last.first, static_cast<std::vector<ShareUse>*>(nullptr));
            cut(u.calls, first.second, last.second, &u.alone);
        }
        out_.units.push_back(std::move(u));
    }

    // Whether the statement at i is OpenMP's to give to several threads.
    bool parallel(size_t i) const {
        const u64 b = i ? k_[i - 1].b : k_[i].a, a = k_[i].a;
        for (std::string_view gap = b < a ? t_.substr(b, a - b) : std::string_view(); !gap.empty();) {
            const size_t at = gap.find("#pragma omp ");
            if (at == std::string_view::npos) return false;
            gap.remove_prefix(at);
            if (gap.substr(0, gap.find('\n')).find("parallel") != std::string_view::npos) return true;
            gap.remove_prefix(12);
        }
        return false;
    }
    // A thread's body written in place, as a unit of its own; what is after it.
    // (`loop`: the for statement it is the steps of, for OpenMP.)
    size_t body(size_t from, size_t to, const ShareUnit& in, bool many, size_t loop = kNone) {
        ShareUnit u;
        u.name = in.name, u.scope = in.scope, u.body = true;
        u.line = line_at(k_[from ? from - 1 : 0].a);
        ShareStart s;
        s.many = many;
        const auto kept = mine_;
        const auto locals = locals_;
        for (auto& [n, l] : locals_) l.steps = false;  // (what steps outside stays as it is for this thread)
        if (loop != kNone) loop_names(loop, closed(from, to));
        function(std::move(u), from, to, loop != kNone);
        mine_ = kept, locals_ = locals;
        s.unit = out_.units.size() - 1;
        out_.starts.push_back(std::move(s));
        return to;
    }

    // The names a for statement's header declares.
    void loop_names(size_t i, size_t to) {
        for (size_t j = i + 2; j < to; ++j) {
            if (w(j - 1) != "(" && w(j - 1) != ",") continue;
            Words types;
            if (const size_t at = declared(j, to, &types); at != kNone) locals_[std::string(w(at))] = {std::move(types), true};
        }
    }
    // Whether the [...] at i picks an element by a name that stays the same
    // while its thread runs: a parameter, a variable, a call like omp_get_thread_num().
    bool picked(size_t i) const {
        const size_t e = closed(i, k_.size());
        bool any = false;
        for (size_t j = i + 1; j + 1 < e; ++j) {
            // (Not a place in a queue: slots[head & mask], slots[ring->head].)
            if (w(j) == "&" || w(j) == "%" || w(j) == "->" || w(j) == ".") return false;
            if (!name(j) || w(j) == "size_t" || w(j) == "static_cast") continue;
            const auto it = locals_.find(w(j));
            if (stepped_.contains(w(j)) || (it != locals_.end() && it->second.steps)) return false;
            any = true;
        }
        return any;
    }

    // A thread's start at i, its arguments' bracket at `open`: what it runs. Past it.
    size_t started(size_t i, size_t open, size_t to, ShareUnit* u, bool in_loop) {
        const Starter* const s = starter(w(i));
        const size_t end = closed(open, to);
        std::vector<std::pair<size_t, size_t>> args;
        size_t from = open + 1;
        for (size_t j = open + 1; j < end; ++j) {
            if (w(j) == "(" || w(j) == "[" || w(j) == "{") {
                j = closed(j, end) - 1;
            } else if (w(j) == "," || j + 1 == end) {
                if (j > from) args.emplace_back(from, j);
                from = j + 1;
            }
        }
        size_t runs = s ? s->argument : 0;
        // (std::async's may be told first when to run it.)
        if (s && s->name == "async" && !args.empty())
            for (size_t j = args[0].first; j < args[0].second && name(j); j += 2)
                if (w(j) == "launch") runs = 1;
        ShareStart st;
        st.many = in_loop || (s && s->many);
        // A body in place, wherever it is among them.
        for (const auto& [a, b] : args)
            for (size_t j = a; j < b; ++j) {
                if (w(j) != "[" || (j > a && (name(j - 1) || w(j - 1) == "]" || w(j - 1) == ")"))) continue;
                size_t k = closed(j, b);
                if (w(k) == "(") k = closed(k, b);
                while (k < b && w(k) != "{") k = w(k) == "(" ? closed(k, b) : k + 1;
                if (w(k) != "{") continue;
                // (Its parameters: each thread's own.)
                body(k, closed(k, b), *u, st.many);
                return end;
            }
        if (runs >= args.size()) return end;
        const auto [a, b] = args[runs];
        for (size_t j = a; j < b; ++j) {
            if (!name(j) || w(j + 1) == "::" || w(j + 1) == "(" || w(j + 1) == "<" || one_of(w(j), kPlainWords)) continue;
            st.what.name = w(j);
            if (j >= a + 2 && w(j - 1) == "::") st.what.scope = w(j - 2);
            break;
        }
        for (const auto& [c, d] : args)
            for (size_t j = c; j < d; ++j)
                if (w(j) == "[" && j > c && name(j - 1)) words_of(j - 1, j, &st.what.given);
        if (!st.what.name.empty()) out_.starts.push_back(std::move(st));
        return end;
    }

    // A name and what follows it: `ring->slots[i & mask].full.store(true)`.
    size_t chain(size_t i, size_t from, size_t to, ShareUnit* u, std::vector<Held>* held, size_t block, bool in_loop, size_t* last_call, const Words* base) {
        struct Part {
            size_t at;
            bool points = false;  // "->" after it
            bool mine = false;
        };
        std::vector<Part> parts;
        size_t j = i, method = kNone, end = i + 1;
        const bool based = base;
        while (j < to && name(j)) {
            size_t k = j + 1;
            if (w(k) == "<" && w(angles(k, to)) == "(") k = angles(k, to);
            if (w(k) == "(") {
                method = j, end = k;
                break;
            }
            Part p{j, false, false};
            while (w(k) == "[" && k < to) p.mine = p.mine || picked(k), k = closed(k, to);
            end = k;
            if (w(k) == "." || w(k) == "->") p.points = w(k) == "->";
            parts.push_back(p);
            if (w(k) != "." && w(k) != "->") break;
            j = k + 1;
        }
        // What is between the parts' brackets is read on its own.
        std::vector<std::pair<size_t, size_t>> inside;
        for (const Part& p : parts)
            if (w(p.at + 1) == "[") {
                size_t e = p.at + 1;
                while (w(e) == "[" && e < to) e = closed(e, to);
                inside.emplace_back(p.at + 1, e);
            }
        // Before it: `++x`, `&x` for a call; `this->`; a bracket.
        size_t b = i;
        bool own = false;
        if (!parts.empty() && w(parts[0].at) == "this") own = true;
        const std::string_view front = b > from ? w(b - 1) : std::string_view();
        std::string put;
        bool write = false, locked = false, step = false;
        if (method == kNone) {
            const std::string_view x = w(end), y = w(end + 1);
            const bool touching = end + 1 < to && k_[end].b == k_[end + 1].a;
            if (x == "=") {
                write = true;
                size_t v = end + 1;
                if (w(v) == "-") ++v;
                if ((v < k_.size() && k_[v].kind != SigToken::kMark && (k_[v].kind == SigToken::kNumber || w(v) == "true" || w(v) == "false" || w(v) == "nullptr" || w(v) == "NULL")) && (w(v + 1) == ";" || w(v + 1) == ")" || w(v + 1) == ","))
                    put = w(v);
            } else if (touching && (y == "=" || (y == x && (x == "+" || x == "-"))) && x.size() == 1 && std::string_view("+-*/%&|^").find(x[0]) != std::string_view::npos) {
                write = step = true;
            } else if ((x == "<<" && y == "=" && touching) || (x == ">" && y == ">=" && touching)) {
                write = step = true;
            }
            if (b >= from + 2 && (front == "+" || front == "-") && w(b - 2) == front && k_[b - 2].b == k_[b - 1].a) write = step = true;
            if (front == "&" && b >= from + 2 && (w(b - 2) == "(" || w(b - 2) == "," || w(b - 2) == ")")) {
                // Given to a function: the last one opened before it.
                const std::string_view f = *last_call < k_.size() ? w(*last_call) : std::string_view();
                write = !f.empty() && !reads_place(f);
                step = write;
                const std::string lock(w(parts.back().at));
                if (locks_place(f)) locked = true;
                else if (unlocks_place(f)) std::erase_if(*held, [&](const Held& h) { return h.name == lock; });
            }
        } else {
            const std::string_view m = w(method);
            write = !parts.empty() && writes_method(m);
            step = write && m != "store";
            if (write && m == "store" && end + 1 < to && (k_[end + 1].kind == SigToken::kNumber || w(end + 1) == "true" || w(end + 1) == "false" || w(end + 1) == "nullptr")) put = w(end + 1);
            if (!parts.empty() && (m == "lock" || m == "lock_shared")) locked = true;
            if (!parts.empty() && (m == "unlock" || m == "unlock_shared")) std::erase_if(*held, [&](const Held& h) { return h.name == w(parts.back().at); });
            if (one_of(m, kJoins)) joined_ = true;
        }
        if (i < guarded_ && method == kNone) write = step = true;  // (a mutex)
        // Each part of it that may be a field. A write to the last is a write
        // to those it is inside of.
        for (size_t p = 0; p < parts.size(); ++p) {
            if (own && !p) continue;
            const std::string_view f = w(parts[p].at);
            const bool first = p == (own ? 1u : 0u);
            const auto local = locals_.find(f);
            if (first && !own && !based && local != locals_.end()) continue;
            ShareUse x;
            x.field = f;
            x.member = !first || based;
            x.mine = parts[p].mine;
            if (first && based) x.types = *base;
            if (!first) {
                const std::string of(w(parts[p - 1].at));
                x.of_mine = parts[p - 1].mine;
                if (const auto it = locals_.find(of); it != locals_.end() && p == 1 && !own) x.types = it->second.types, x.of_mine = x.of_mine || mine_.contains(of);
                else x.types = {of};
            }
            for (const Held& h : *held) add(&x.under, h.name);
            bool inner = true;
            for (size_t q = p; q + 1 < parts.size(); ++q) inner = inner && !parts[q].points;
            x.write = write && inner;
            x.loop = in_loop;
            if (x.write && !step) x.put = put;
            u->uses.push_back(std::move(x));
        }
        if (locked) held->push_back({std::string(w(parts.back().at)), block});
        for (const auto& [a, e] : inside) {
            size_t none = *last_call;
            for (size_t q = a + 1; q + 1 < e; ++q)
                if (name(q) && w(q - 1) != "." && w(q - 1) != "->" && !one_of(w(q), kNotTypes)) q = chain(q, a, e, u, held, block, in_loop, &none, nullptr) - 1;
        }
        if (method == kNone) return std::max(end, i + 1);
        // A call.
        ShareCall c;
        c.name = w(method);
        const bool on_own = own && parts.size() == 1;
        if (!parts.empty() && !on_own) {
            c.member = true;
            const std::string of(w(parts.back().at));
            if (const auto it = locals_.find(of); it != locals_.end() && parts.size() == 1) c.types = it->second.types;
            else c.types = {of};
        } else if (method >= 2 && w(method - 1) == "::" && name(method - 2)) {
            c.scope = w(method - 2);
        }
        for (size_t q = end + 1, e = closed(end, to); q < e; ++q)
            if (w(q) == "[" && name(q - 1) && picked(q)) words_of(q - 1, q, &c.given);
        // A list of threads that one is put in.
        if (c.member && (c.name == "emplace_back" || c.name == "push_back" || c.name == "emplace")) {
            Words types = c.types;
            for (const std::string& t : c.types)
                for (auto [it, e] = out_.variables.equal_range(t); it != e; ++it) types.insert(types.end(), it->second.begin(), it->second.end());
            const size_t open = end;
            std::string of(w(parts.back().at));
            for (char& ch : of) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            const bool named = of.find("thread") != std::string::npos || of.find("worker") != std::string::npos;  // (declared in another file)
            if ((named || has(types, "thread") || has(types, "jthread")) && w(open) == "(" && w(open + 1) != ")" && c.name != "push_back" && !starter(w(open + 1)) && !starter(w(open + 3))) {
                thread_list_ = method;
                return open;
            }
        }
        *last_call = method;
        c.loop = in_loop;
        u->calls.push_back(std::move(c));
        return end + 1;
    }

    std::string_view t_;
    std::vector<SigToken> k_;
    std::map<std::string, Local, std::less<>> locals_;
    std::set<std::string, std::less<>> mine_;     // locals that are one element of an array
    std::set<std::string, std::less<>> stepped_;  // names counted up or down in the function
    size_t guarded_ = 0;                          // up to where a lock's guard is being given it
    ShareFile out_;
    size_t thread_list_ = kNone;
    bool joined_ = false;
    u64 line_from_ = 0;
    u32 line_ = 1;
};

}  // namespace

ShareFile share_read(std::string_view text) { return Reader(text).run(); }

// ---------------------------------------------------------------- the structs

namespace {

bool same_file(std::string_view a, std::string_view b) {
    if (a.size() < b.size()) std::swap(a, b);
    return !b.empty() && a.ends_with(b) && (a.size() == b.size() || b.front() == '/' || a[a.size() - b.size() - 1] == '/');
}

// How many elements an array's type says: "int[4][2]" 4, "std::array<int, 4>" 4 (0: not one).
u64 elements(std::string_view type) {
    size_t at = std::string_view::npos;
    if (type.starts_with("std::array<") && type.ends_with('>')) at = type.rfind(", ") + 2;
    else if (type.ends_with(']')) {
        at = type.size();
        while (at && (type[at - 1] == ']' || type[at - 1] == '[' || (type[at - 1] >= '0' && type[at - 1] <= '9'))) --at;
        at = type.find('[', at);
        at += at == std::string_view::npos ? 0 : 1;
    }
    u64 n = 0;
    for (; at < type.size() && type[at] >= '0' && type[at] <= '9' && n < (u64{1} << 40); ++at) n = n * 10 + static_cast<u64>(type[at] - '0');
    return n;
}

}  // namespace

std::vector<std::string> share_command(std::vector<std::string> compile, std::string_view version, const std::string& object) {
    // How each compiler is asked for the types that nothing uses too.
    struct Whole {
        std::string_view says;  // in its --version
        std::vector<std::string> options;
    };
    static const Whole kWhole[] = {
        {"clang", {"-fno-eliminate-unused-debug-types", "-fstandalone-debug"}},
        {"Free Software Foundation", {"-fno-eliminate-unused-debug-types"}},
    };
    std::vector<std::string> out = std::move(compile);
    out.insert(out.end(), {"-w", "-g", "-O0"});
    for (const Whole& w : kWhole)
        if (version.find(w.says) != std::string_view::npos) {
            out.insert(out.end(), {"-fno-lto", "-gno-split-dwarf"});
            out.insert(out.end(), w.options.begin(), w.options.end());
            break;
        }
    out.insert(out.end(), {"-c", "-o", object});
    return out;
}

std::vector<ShareRecord> share_records(const DebugInfo& info, std::string_view path) {
    std::vector<ShareRecord> out;
    std::map<u64, size_t> by;  // (a type's entry: which it became)
    std::map<std::pair<std::string, u32>, size_t> seen;
    for (const DebugType& t : info.types()) {
        if ((t.kind != DebugType::kStruct && t.kind != DebugType::kClass) || t.declared || !t.size || !same_file(info.path(t.unit, t.file), path)) continue;
        const auto [it, fresh] = seen.try_emplace({t.name, t.line}, out.size());
        by[t.entry] = it->second;
        if (!fresh) continue;
        ShareRecord r;
        r.name = t.name, r.size = t.size, r.align = info.align_of(t), r.line = t.line;
        if (const std::string_view w = last_word(t.name); !w.empty() && w[0] != '(') r.names.emplace_back(w);
        const auto fields = [&](const auto& self, const DebugType& of, u64 at, u32 deep) -> void {
            for (const DebugMember& m : info.members(of)) {
                if (m.kind == DebugMember::kBase) {
                    add(&r.bases, last_word(m.type));
                    if (const DebugType* b = info.type_at(m.of); b && deep < 8) self(self, *b, at + m.at, deep + 1);
                } else if (m.kind == DebugMember::kMember && !m.name.empty() && m.size) {
                    // (A base's fields come with it from the members too: only its own are kept here.)
                    const u64 n = elements(m.type);
                    ShareField f{m.name, m.type, at + m.at, m.bits ? (m.bit + m.bits + 7) / 8 : m.size, n && m.size % n == 0 ? m.size / n : 0, 0};
                    if (same_file(info.path(of.unit, m.file ? m.file : of.file), path)) f.line = m.line;
                    if (std::ranges::none_of(r.fields, [&](const ShareField& o) { return o.at == f.at && o.name == f.name; })) r.fields.push_back(std::move(f));
                }
            }
        };
        fields(fields, t, 0, 0);
        std::ranges::stable_sort(r.fields, {}, &ShareField::at);
        out.push_back(std::move(r));
    }
    for (const DebugType& t : info.types()) {
        if (t.kind != DebugType::kTypedef || t.name.find('<') != std::string::npos) continue;
        const DebugType* const of = info.type_at(t.entry);
        if (const auto it = of ? by.find(of->entry) : by.end(); it != by.end()) add(&out[it->second].names, last_word(t.name));
    }
    return out;
}

bool on_one_line(const ShareField& a, const ShareField& b, u64 align, u32 line) {
    if (!line) return false;
    if (b.at < a.at) return on_one_line(b, a, align, line);
    const u64 last = a.at + std::max<u64>(1, a.size) - 1;
    if (b.at <= last) return true;
    // Wherever it starts, by as much as is not known: its first byte's place
    // in a line is a multiple of `align`, so the best that a's last byte can
    // be is this far into one.
    const u64 step = std::clamp<u64>(align, 1, line);
    return last % step + (b.at - last) < line;
}

// ---------------------------------------------------------------- both

namespace {

using UnitRef = std::pair<size_t, size_t>;  // its file, its place there

struct Group {  // threads that run the same code
    std::vector<UnitRef> roots;
    std::map<UnitRef, bool> run;  // the functions they run; whether over and over
    bool many = false;
    bool ours = false;       // not a thread seen started: whoever starts them, or calls what is left
    Words given;             // the types it is given an element of
};

struct Touch {  // what one group does to one field
    bool write = false, read = false;  // over and over
    bool ever = false, wrote = false;  // at all
    std::vector<std::string> writers, readers;  // the functions
    bool mine = false, of_mine = false;         // writes an element of its own; of a struct of its own
    std::vector<std::string> under;             // the locks it was ever held under
};

class Sharing {
public:
    Sharing(const std::vector<ShareRecord>& records, const std::vector<const ShareFile*>& files, u32 line) : records_(records), files_(files), line_(line) {
        for (const ShareFile* f : files)
            for (const auto& [name, type] : f->variables) variables_[name].push_back(&type);
        for (size_t f = 0; f < files.size(); ++f)
            for (size_t u = 0; u < files[f]->units.size(); ++u)
                if (!files[f]->units[u].body) units_[files[f]->units[u].name].push_back({f, u});
        for (size_t r = 0; r < records.size(); ++r) {
            for (size_t i = 0; i < records[r].fields.size(); ++i) fields_[records[r].fields[i].name].push_back({r, i});
            names_.insert(records[r].names.begin(), records[r].names.end());
        }
    }

    std::vector<FieldShare> run() {
        find_groups();
        std::vector<FieldShare> out;
        for (size_t g = 0; g < groups_.size(); ++g)
            for (const auto& [u, often] : groups_[g].run) touch(g, u, often);
        for (size_t r = 0; r < records_.size(); ++r) {
            const bool threads = std::ranges::any_of(touched_[r], [&](const auto& t) { return !groups_[t.first.second].ours; });
            if (!threads) apart(r);
            record(r, threads, &out);
        }
        return out;
    }

private:
    const ShareUnit& unit(const UnitRef& u) const { return files_[u.first]->units[u.second]; }

    // The words of a type with those of the variables among them looked up:
    // the file's own, else the other files' (a name that many of them have
    // says nothing).
    const std::set<std::string>& whole(const Words& words, size_t file) {
        std::string key = std::to_string(file);
        for (const std::string& w : words) key += ' ' + w;
        const auto [at, fresh] = wholes_.try_emplace(std::move(key));
        std::set<std::string>& out = at->second;
        if (fresh) {
            out.insert(words.begin(), words.end());
            std::vector<std::string> todo(words.begin(), words.end());
            for (u32 n = 0; !todo.empty() && n < 200; ++n) {
                const std::string x = std::move(todo.back());
                todo.pop_back();
                if (names_.contains(x)) continue;
                const auto take = [&](const Words& type) {
                    for (const std::string& t : type)
                        if (out.insert(t).second) todo.push_back(t);
                };
                const auto [own, end] = files_[file]->variables.equal_range(x);
                for (auto it = own; it != end; ++it) take(it->second);
                if (own != end) continue;
                if (const auto it = variables_.find(x); it != variables_.end() && it->second.size() <= 8)
                    for (const Words* const w : it->second) take(*w);
            }
        }
        return out;
    }

    std::vector<UnitRef> called(const ShareCall& c, size_t file, const ShareUnit* from) {
        const auto it = units_.find(c.name);
        if (it == units_.end()) return {};
        std::vector<UnitRef> out;
        const auto keep = [&](const auto& which) {
            for (const UnitRef& u : it->second)
                if (which(unit(u))) out.push_back(u);
        };
        if (!c.scope.empty()) {
            keep([&](const ShareUnit& u) { return u.scope == c.scope; });
            if (out.empty()) keep([](const ShareUnit& u) { return u.scope.empty(); });  // (a namespace's)
        } else if (c.member) {
            const std::set<std::string>& types = whole(c.types, file);
            keep([&](const ShareUnit& u) { return !u.scope.empty() && types.contains(u.scope); });
            if (out.empty()) keep([](const ShareUnit& u) { return !u.scope.empty(); });
            if (out.size() > 1 && !types.contains(unit(out[0]).scope)) out.clear();
        } else {
            if (from && !from->scope.empty()) keep([&](const ShareUnit& u) { return u.scope == from->scope; });
            if (out.empty()) keep([](const ShareUnit& u) { return u.scope.empty(); });
        }
        return out.size() > 8 ? std::vector<UnitRef>() : out;
    }
    // The functions one calls, and whether in a loop.
    const std::map<UnitRef, bool>& calls_of(const UnitRef& u) {
        const auto [it, fresh] = calls_.try_emplace(u);
        if (fresh)
            for (const ShareCall& c : unit(u).calls)
                for (const UnitRef& n : called(c, u.first, &unit(u))) it->second[n] |= c.loop;
        return it->second;
    }
    void reach(std::vector<std::pair<UnitRef, bool>> todo, std::map<UnitRef, bool>* seen) {
        while (!todo.empty()) {
            const auto [u, often] = todo.back();
            todo.pop_back();
            const auto [it, fresh] = seen->try_emplace(u, often);
            if (!fresh && (it->second || !often)) continue;
            it->second = often;
            for (const auto& [n, loop] : calls_of(u)) todo.emplace_back(n, often || loop);
        }
    }

    void find_groups() {
        Group ours;
        ours.ours = true;
        for (size_t f = 0; f < files_.size(); ++f)
            for (const ShareStart& s : files_[f]->starts) {
                std::vector<UnitRef> roots = s.unit != kNone ? std::vector<UnitRef>{{f, s.unit}} : called(s.what, f, nullptr);
                if (roots.empty()) continue;
                auto it = std::ranges::find(groups_, roots, &Group::roots);
                if (it == groups_.end()) {
                    groups_.emplace_back();
                    it = groups_.end() - 1;
                    it->roots = std::move(roots);
                    it->many = s.many;
                } else {
                    it->many = true;  // (started from two places)
                }
                for (const std::string& t : whole(s.what.given, f)) add(&it->given, t);
            }
        std::map<UnitRef, bool> threads, quiet;
        for (Group& g : groups_) {
            std::vector<std::pair<UnitRef, bool>> from;
            for (const UnitRef& u : g.roots) from.emplace_back(u, false);
            reach(std::move(from), &g.run);
            for (const auto& [u, often] : g.run)
                for (const ShareCall& c : unit(u).calls)
                    if (!c.given.empty())
                        for (const std::string& t : whole(c.given, u.first)) add(&g.given, t);
            threads.insert(g.run.begin(), g.run.end());
        }
        // What runs beside them: those that start them while they do, and
        // what nothing seen here calls but someone may.
        std::vector<std::pair<UnitRef, bool>> beside;
        for (size_t f = 0; f < files_.size(); ++f)
            for (size_t u = 0; u < files_[f]->units.size(); ++u) {
                const ShareUnit& x = files_[f]->units[u];
                if (x.starts && !threads.contains({f, u})) beside.push_back({{f, u}, false});
                std::vector<std::pair<UnitRef, bool>> todo;
                for (const ShareCall& c : x.alone)
                    for (const UnitRef& n : called(c, f, &x)) todo.emplace_back(n, false);
                reach(std::move(todo), &quiet);
            }
        reach(beside, &ours.run);
        for (size_t f = 0; f < files_.size(); ++f)
            for (size_t u = 0; u < files_[f]->units.size(); ++u)
                if (const UnitRef x{f, u}; !unit(x).body && !unit(x).setup && !threads.contains(x) && !quiet.contains(x)) ours.run.try_emplace(x, false);
        groups_.push_back(std::move(ours));
    }

    // The fields a use may be of.
    std::vector<std::pair<size_t, size_t>> meant(const ShareUse& x, size_t file, const ShareUnit& in) {
        std::vector<std::pair<size_t, size_t>> out;
        const auto it = fields_.find(x.field);
        if (it == fields_.end()) return out;
        static const std::set<std::string> kNoTypes;
        const std::set<std::string>& types = x.member ? whole(x.types, file) : kNoTypes;
        for (const auto& [r, f] : it->second) {
            const ShareRecord& rec = records_[r];
            const bool is = x.member ? std::ranges::any_of(rec.names, [&](const std::string& n) { return types.contains(n); }) : !in.scope.empty() && (has(rec.names, in.scope) || has(rec.bases, in.scope));
            if (is) out.emplace_back(r, f);
        }
        return out;
    }

    static std::string called_as(const ShareUnit& u) { return u.body ? "the code at line " + std::to_string(u.line) : u.name + "()"; }

    void touch(size_t g, const UnitRef& ref, bool often) {
        const ShareUnit& u = unit(ref);
        if (u.setup) return;
        for (const ShareUse& x : u.uses)
            for (const auto& [r, f] : meant(x, ref.first, u)) {
                if (x.write) {
                    std::pair<std::set<std::string>, bool>& p = puts_[{r, f}];
                    if (x.put.empty()) p.second = true;
                    else p.first.insert(x.put);
                }
                Touch& t = touched_[r][{f, g}];
                t.ever = true, t.wrote = t.wrote || x.write;
                for (const std::string& l : x.under) add(&t.under, l);
                // (Once: not worth a word. Of a function whose callers are not
                // seen, what is made to be shared is taken to be used often.)
                if (!often && !x.loop && (!groups_[g].ours || u.starts || !made_to_share(records_[r].fields[f].type))) continue;
                if (x.write) t.write = true, add(&t.writers, called_as(u));
                else t.read = true, add(&t.readers, called_as(u));
                if (x.write) t.mine = t.mine || x.mine, t.of_mine = t.of_mine || x.of_mine;
            }
    }

    // A struct no thread seen here uses: each function that writes a field
    // made to be shared may be another thread's.
    void apart(size_t r) {
        std::map<std::pair<size_t, size_t>, Touch> out;
        std::map<std::string, size_t> as;
        for (const auto& [key, t] : touched_[r]) {
            if (!made_to_share(records_[r].fields[key.first].type)) continue;
            for (const auto& [names, write] : {std::pair(&t.writers, true), std::pair(&t.readers, false)})
                for (const std::string& n : *names) {
                    Touch& o = out[{key.first, as.try_emplace(n, as.size()).first->second}];
                    (write ? o.write : o.read) = true;
                    add(write ? &o.writers : &o.readers, n);
                }
        }
        touched_[r] = std::move(out);
    }
    static bool made_to_share(std::string_view type) {
        for (const std::string_view w : {"atomic", "Atomic", "volatile"})
            if (type.find(w) != std::string_view::npos) return true;
        return false;
    }

    static std::string list(const std::vector<std::string>& all, size_t most) {
        std::string out;
        const size_t n = std::min(all.size(), most);
        for (size_t i = 0; i < n; ++i) out += (i ? i + 1 == all.size() ? " and " : ", " : "") + all[i];
        if (all.size() > n) out += " and " + std::to_string(all.size() - n) + " more";
        return out;
    }

    void record(size_t r, bool threads, std::vector<FieldShare>* out) {
        const ShareRecord& rec = records_[r];
        const size_t n = rec.fields.size();
        std::vector<std::vector<std::pair<size_t, const Touch*>>> by(n);
        for (const auto& [key, t] : touched_[r]) {
            // (A flag that is only ever set to one thing is written once.)
            const auto p = puts_.find({r, key.first});
            const bool once = p != puts_.end() && !p->second.second && p->second.first.size() <= 1;
            if (t.write || t.read) by[key.first].emplace_back(key.second, &t);
            if (once) flags_.insert({r, key.first});
        }
        // Plain fields that one thread writes and another uses: something
        // that is not seen keeps them apart, so they are not told of. (An
        // array's elements can be used by two threads at once: a queue's slots.)
        std::vector<bool> handed(n, false);
        for (const auto& [key, t] : touched_[r])
            if (t.wrote && threads && !rec.fields[key.first].each && !made_to_share(rec.fields[key.first].type))
                handed[key.first] = handed[key.first] || std::ranges::any_of(touched_[r], [&](const auto& o) { return o.first.first == key.first && o.first.second != key.second && o.second.ever; });
        const auto writes = [&](size_t f, const Touch& t) { return t.write && !flags_.contains({r, f}); };
        const auto uses = [&](size_t f, size_t g) -> const Touch* {
            for (const auto& [o, t] : by[f])
                if (o == g) return t;
            return nullptr;
        };
        // One thread writes a, another uses b and has no use for a.
        const auto harms = [&](size_t a, size_t b) {
            for (const auto& [g, t] : by[a]) {
                if (!writes(a, *t)) continue;
                const Touch* const also = uses(b, g);
                if (also && also->write) continue;
                for (const auto& [h, o] : by[b]) {
                    if (h == g) continue;
                    const Touch* const back = uses(a, h);
                    if (writes(b, *o) ? !back || !back->write : !back && threads && !groups_[h].ours) return true;
                }
            }
            return false;
        };
        // Fields under one lock: only who has it has the line.
        const auto guarded = [&](size_t a, size_t b) {
            for (const auto& [g, t] : by[a])
                for (const auto& [h, o] : by[b])
                    if (std::ranges::any_of(t->under, [&](const std::string& l) { return has(o->under, l); })) return true;
            return false;
        };
        std::vector<std::vector<size_t>> with(n);
        for (size_t a = 0; a < n; ++a)
            for (size_t b = a + 1; b < n; ++b)
                if (!by[a].empty() && !by[b].empty() && !handed[a] && !handed[b] && on_one_line(rec.fields[a], rec.fields[b], rec.align, line_) && (harms(a, b) || harms(b, a)) && !guarded(a, b)) with[a].push_back(b), with[b].push_back(a);
        const std::string line = std::to_string(line_) + "-byte line";
        for (size_t f = 0; f < n; ++f) {
            FieldShare s;
            s.record = r, s.field = f;
            if (!with[f].empty()) {
                std::vector<std::string> names, writers, readers, setters;
                for (const size_t o : with[f]) {
                    names.push_back(rec.fields[o].name);
                    for (const auto& [g, t] : by[o]) {
                        const Touch* const mine = uses(f, g);
                        if (writes(o, *t) && (!mine || !mine->write))
                            for (const std::string& w : t->writers) add(&writers, w);
                        else if (!mine)
                            for (const std::string& w : t->write ? t->writers : t->readers) add(t->write ? &setters : &readers, w);
                    }
                }
                s.with = with[f];
                const auto& [who, verb] = !writers.empty() ? std::pair(&writers, " write") : !setters.empty() ? std::pair(&setters, " set") : std::pair(&readers, " read");
                s.words = "shares a " + line + " with " + list(names, 3) + ", which " + list(*who, 2) + verb + (who->size() == 1 ? "s" : "");
                if (!threads) s.words += ", if they run in different threads";
                out->push_back(std::move(s));
                continue;
            }
            // Each thread its own element: of this array, or of an array of the whole struct.
            for (const auto& [g, t] : by[f]) {
                if (!threads || !groups_[g].many || !writes(f, *t)) continue;
                const std::string each = ", and each thread that runs " + list(t->writers, 2) + " writes its own";
                const ShareField& x = rec.fields[f];
                if (x.each && t->mine && (x.each % line_ || rec.align < line_ || x.at % line_)) {
                    s.words = "its elements share " + line + "s" + each;
                } else if (t->of_mine || std::ranges::any_of(rec.names, [&](const std::string& w) { return has(groups_[g].given, w); })) {
                    ShareField next = x;
                    next.at += rec.size;
                    bool near = on_one_line(x, next, rec.align, line_);
                    for (size_t o = 0; o < n && !near; ++o)
                        if (uses(o, g)) next = rec.fields[o], next.at += rec.size, near = on_one_line(x, next, rec.align, line_);
                    if (near) s.words = "the next " + (rec.names.empty() ? std::string("element") : rec.names[0]) + " in its array is on the same " + line + each;
                }
                if (s.words.empty()) continue;
                out->push_back(std::move(s));
                break;
            }
        }
    }

    const std::vector<ShareRecord>& records_;
    const std::vector<const ShareFile*>& files_;
    const u32 line_;
    std::map<std::string, std::vector<UnitRef>, std::less<>> units_;
    std::map<std::string, std::vector<std::pair<size_t, size_t>>, std::less<>> fields_;
    std::set<std::string> names_;
    std::unordered_map<std::string, std::vector<const Words*>> variables_;                      // every file's, by name
    std::unordered_map<std::string, std::set<std::string>> wholes_;                             // (whole()'s answers)
    std::map<UnitRef, std::map<UnitRef, bool>> calls_;
    std::vector<Group> groups_;
    std::map<size_t, std::map<std::pair<size_t, size_t>, Touch>> touched_;         // a record's: by field and group
    std::map<std::pair<size_t, size_t>, std::pair<std::set<std::string>, bool>> puts_;  // the constants written to a field; whether anything else is
    std::set<std::pair<size_t, size_t>> flags_;
};

}  // namespace

std::vector<FieldShare> cache_shares(const std::vector<ShareRecord>& records, const std::vector<const ShareFile*>& files, u32 line) {
    if (records.empty() || files.empty() || !line) return {};
    return Sharing(records, files, line).run();
}

}  // namespace blit
