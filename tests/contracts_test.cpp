// Contracts and thread rules (src/editor/contracts.hpp): tests/contracts'
// sources, whose lines that break a rule end in "BROKEN kind: words", and
// each way of writing a rule on its own.
//   blit_contracts_test DIR
//   blit_contracts_test --read FOLDER   (what is found in a project)
#include "contracts.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>

#include "contractexpr.hpp"
#include "contractparts.hpp"
#include "fsio.hpp"
#include "threadcalls.hpp"

using namespace blit;

namespace {

int failed = 0;

void check(const std::string& what, bool ok, const std::string& got = {}) {
    if (ok) return;
    std::printf("FAIL: %s\n%s\n", what.c_str(), got.c_str());
    ++failed;
}
void same(const std::string& what, const std::string& got, const std::string& want) { check(what, got == want, "got:\n" + got + "\nwant:\n" + want); }

const char* kind_of(ContractBreach::Kind k) {
    static constexpr const char* kKinds[] = {"condition", "lock", "thread", "error"};
    return kKinds[k];
}
ContractReport read(const std::vector<std::pair<std::string, std::string>>& files) {
    std::vector<std::shared_ptr<const ContractFile>> all;
    for (const auto& [path, text] : files) all.push_back(contract_file(path, text));
    return contracts_read(all);
}
// "3 lock: words" a line.
std::string broken(const ContractReport& r) {
    std::string out;
    for (const ContractBreach& b : r.breaches) out += std::to_string(b.line) + " " + kind_of(b.kind) + ": " + b.what + (b.unsure ? " (unsure)" : "") + "\n";
    return out;
}
std::string broken(const std::string& text) { return broken(read({{"a.cpp", text}})); }

const char* what_of(ContractRule::What w) {
    static constexpr const char* kWhat[] = {"said", "condition", "holds", "holds-shared", "not-holding", "takes", "takes-shared", "lets-go", "may-take", "on", "not-on", "no-interrupt", "any-thread", "throws", "must-use", "unchecked", "guards"};
    return kWhat[w];
}
// A function's rules: "holds(mu_)" each.
std::string rules(const std::string& text, const std::string& name) {
    std::string out;
    for (const ContractFunction& f : read({{"a.cpp", text}}).functions) {
        if (f.name != name) continue;
        for (const ContractRule& r : f.rules) {
            out += (out.empty() ? "" : " ") + std::string(what_of(r.what));
            if (r.args.empty()) continue;
            out += "(";
            for (size_t i = 0; i < r.args.size(); ++i) out += (i ? ", " : "") + r.args[i];
            out += ")";
        }
    }
    return out;
}

// The lines that say what is broken there, as broken() has them.
void planted(const std::string& dir, const std::vector<std::string>& names) {
    std::vector<std::pair<std::string, std::string>> files;
    std::string want;
    for (const std::string& n : names) {
        std::string text;
        check("read " + n, fs_read(dir + "/" + n, &text));
        u32 line = 0;
        for (size_t at = 0; at < text.size();) {
            const size_t e = std::min(text.find('\n', at), text.size());
            const std::string l = text.substr(at, e - at);
            ++line, at = e + 1;
            if (const size_t b = l.find("BROKEN "); b != std::string::npos) want += std::to_string(line) + " " + l.substr(b + 7) + "\n";
        }
        files.emplace_back(n, std::move(text));
    }
    same("what is planted in " + names.back(), broken(read(files)), want);
}

void conditions() {
    const ContractNames n0 = [](std::string_view n) -> std::optional<std::string> {
        if (n == "n") return "0";
        if (n == "s") return "\"\"";
        if (n == "p") return "&x";
        if (n == "m") return "kMax + 1";
        return std::nullopt;
    };
    const ContractNames constants = [](std::string_view n) -> std::optional<std::string> { return n == "kMax" ? std::optional<std::string>("0x10") : std::nullopt; };
    const auto is = [&](const char* c, const char* want) {
        const std::optional<bool> got = contract_holds(c, n0, constants);
        same(c, !got ? "unknown" : *got ? "true" : "false", want);
    };
    is("n > 0", "false"), is("n >= 0 && n < 4", "true"), is("n == 0 || other", "true"), is("n && other", "false"), is("other > 0", "unknown"), is("n > 0 || other", "unknown");
    is("!s.empty()", "false"), is("s.size() == 0", "true"), is("p != nullptr", "true"), is("p", "true"), is("p == q", "unknown"), is("m <= kMax", "false"), is("m == 17", "true");
    is("(n + 6) % 4 == 2", "true"), is("(size_t)n < 1", "true"), is("1.5 * 2 == 3.0", "true"), is("n ? false : true", "true"), is("1 << 4 == 16", "true"), is("n / 0 == 1", "unknown"), is("p->size > n", "unknown");
    is("n >", "unknown"), is("not n and true", "true"), is("9223372036854775807 + 1 > 0", "unknown"), is("std::isfinite(n)", "unknown");
    const auto known = [](std::string_view w) { return w == "n" || w == "p"; };
    check("a condition", contract_condition("n > 0 && p", known) && contract_condition("!p", known));
    check("no condition", !contract_condition("the file is open", known) && !contract_condition("n", known) && !contract_condition("n > other", known) && !contract_condition("n > ", known) && !contract_condition("", known));
}

void ways_to_say_it() {
    // C++26, on a definition, with attributes, a trailing return type and a constructor.
    same("contracts", rules("int f(int a, int b) pre(a > 0) pre [[audit]] (b != a) post(r: r >= 0) { return a; }", "f"), "condition(a > 0) condition(b != a) said");
    same("after a trailing type", rules("auto f(int a) -> int pre(a > 0);", "f"), "condition(a > 0)");
    same("override, then", rules("struct S { void f(int a) const noexcept override pre(a > 0); };", "f"), "condition(a > 0)");
    same("asserted inside", rules("void f(int a) { contract_assert(a > 0); int b = a; contract_assert(b < 9); }", "f"), "condition(a > 0) said");
    // Annotations: Clang's words, its attributes, a project's prefix, the older names, Linux's.
    const std::string mu = "std::mutex mu; std::mutex nu;\n";
    same("macros", rules(mu + "void f() REQUIRES(mu, nu) EXCLUDES(other);", "f"), "holds(mu, nu) not-holding(other)");
    same("not", rules(mu + "void f() REQUIRES(!mu);", "f"), "not-holding(mu)");
    same("attributes", rules(mu + "void f() __attribute__((requires_capability(mu), locks_excluded(nu)));", "f"), "holds(mu) not-holding(nu)");
    same("C++'s", rules(mu + "[[clang::requires_shared_capability(mu)]] void f();", "f"), "holds-shared(mu)");
    same("a prefix", rules(mu + "void f() ABSL_EXCLUSIVE_LOCKS_REQUIRED(mu);", "f"), "holds(mu)");
    same("Linux's", rules(mu + "void f(struct a *p) __must_hold(&p->lock);", "f"), "holds(p.lock)");
    same("taken and let go of", rules("struct L { void a() ACQUIRE(); void b() RELEASE(); bool c() TRY_ACQUIRE(true); };", "a") + rules("struct L { void b() RELEASE(); };", "b") + rules("struct M { bool c() TRY_ACQUIRE(true, mu); };", "c"), "takes(this)lets-go(this)may-take(mu)");
    same("attributes of C", rules("__attribute__((nonnull(2), warn_unused_result)) int f(char *a, char *b);", "f"), "condition(b != nullptr) must-use");
    same("a type's", rules("void f(gsl::not_null<int*> p, char *_Nonnull q);", "f"), "condition(p != nullptr) condition(q != nullptr)");
    same("assertions", rules("void f(int n, char *p) { assert(n > 0 && \"some\"); Expects(p != nullptr); g(); assert(n < 5); }", "f"), "condition(n > 0) condition(p != nullptr)");
    same("a lock asserted", rules("void f(struct a *p) { lockdep_assert_held(&p->lock); }", "f"), "holds(p.lock)");
    // Comments.
    const auto comment = [&](const char* c, const char* want) { same(c, rules(mu + "// " + c + "\nvoid f(int n, const char* p);", "f"), want); };
    comment("The caller must hold mu.", "holds(mu)");
    comment("Must be called with `mu` held.", "holds(mu)");
    comment("Requires mu to be locked", "holds(mu)");
    comment("Must be called with the lock held.", "holds()");
    comment("Callers must not hold mu.", "not-holding(mu)");
    comment("Must not be called with mu held", "not-holding(mu)");
    comment("Returns with mu held.", "takes(mu)");
    comment("Holds mu while it copies.", "");
    comment("The caller must hold a reference.", "");
    comment("Only call this from the main thread.", "on(main)");
    comment("Called on the audio thread", "on(audio)");
    comment("Must be called from the UI or render thread.", "on(main, render)");
    comment("Never call this on the main thread", "not-on(main)");
    comment("Main thread only.", "on(main)");
    comment("Thread-safe.", "any-thread");
    comment("Not thread-safe.", "said");
    comment("May be called from any thread.", "any-thread");
    comment("Starts the reader thread.", "");
    comment("Must not be called from an ISR.", "no-interrupt");
    comment("Don't call it in an interrupt: it blocks", "no-interrupt");
    comment("Safe to call from an interrupt.", "any-thread");
    comment("Must be called with interrupts disabled", "holds(interrupts off)");
    comment("p must not be null", "condition(p != nullptr)");
    comment("n must be greater than 4", "condition(n > 4)");
    comment("n must be at least 1; p must be non-null.", "condition(n >= 1) condition(p != nullptr)");
    comment("n must be positive.", "condition(n > 0)");
    comment("n must not exceed 8", "condition(n <= 8)");
    comment("n must be positive or -1", "");
    comment("n must be zero if p is null", "");
    comment("Returns -1 on error.", "said");
    comment("Throws std::bad_alloc if there is no room.", "throws");
    comment("Never throws.", "");
    comment("Adds n to the total.", "");
    comment("The result must be checked.", "must-use");
    same("documentation", rules("/**\n * Opens it.\n * @pre n < 10\n * @pre the file is open\n * \\param[in] p the name, must not be null\n * @throws io_error if it isn't there\n * @return the number\n * @retval -1 none\n * @post it is open\n */\nvoid f(int n, const char* p);", "f"),
         "condition(n < 10) said condition(p != nullptr) said throws said");
    same("after it", rules("std::mutex mu;\nvoid g();  // Caller must hold mu.\nvoid f();\n", "g") + "|" + rules("std::mutex mu;\nvoid g();  // Caller must hold mu.\nvoid f();\n", "f"), "holds(mu)|");
    same("a blank line between", rules("std::mutex mu;\n// Caller must hold mu.\n\nvoid f();\n", "f"), "");
    // Both sides of a function: one rule, whoever says it, and each side's own names.
    const ContractReport r = read({{"a.hpp", "std::mutex mu;\n// p must not be null. Caller must hold mu.\nvoid f(int* p) REQUIRES(mu);\n"}, {"a.cpp", "#include \"a.hpp\"\n// Caller must hold mu.\nvoid f(int* q) { *q = 1; }\nvoid g() { f(0); }\n"}});
    check("one function", r.functions.size() == 1 && r.functions[0].rules.size() == 2 && r.paths[r.functions[0].file] == "a.cpp" && r.functions[0].line == 3);
    same("called", broken(r), "4 condition: f() asks for p != nullptr, and p is 0 here\n4 lock: f() needs mu held, and it isn't here\n");
}

void locks() {
    const std::string s = "struct S { std::mutex mu; int n GUARDED_BY(mu); void need() REQUIRES(mu); void go(S* other, bool b); };\n";
    const auto body = [&](const char* what, const char* code, const char* want) { same(what, broken(s + "void S::go(S* other, bool b) {\n" + code + "\n}\n"), want); };
    body("none", "need();", "3 lock: S::need() needs mu held, and it isn't here\n");
    body("a guard", "std::lock_guard g(mu); need(); n = 1;", "");
    body("made with =", "auto g = std::unique_lock(mu); need();", "");
    body("deferred", "std::unique_lock g(mu, std::defer_lock); need(); g.lock(); need(); g.unlock(); n = 2;", "3 lock: S::need() needs mu held, and it isn't here\n3 lock: n is guarded by mu, which isn't held here\n");
    body("a guard's block", "{ std::lock_guard g(mu); } need();", "3 lock: S::need() needs mu held, and it isn't here\n");
    body("on one way", "if (b) mu.lock(); need();", "");
    body("let go and left", "mu.lock(); if (b) { mu.unlock(); return; } need(); mu.unlock();", "");
    body("tried", "if (!mu.try_lock()) return; need(); mu.unlock();", "");
    body("another's", "std::lock_guard g(mu); other->need();", "3 lock: S::need() needs other.mu held; mu is held here, not that (unsure)\n");
    body("another's own", "std::lock_guard g(other->mu); other->need(); other->n++;", "");
    body("another name", "S& it = *other; it.mu.lock(); other->need(); it.n = 1; other->mu.unlock();", "");
    body("a local", "S mine; mine.n = 1; mine.need();", "");
    body("a function handed on, under it", "std::lock_guard g(mu); each([&] { n = 1; });", "");
    body("a thread's", "std::lock_guard g(mu); std::thread t([this] { n = 1; });", "3 lock: n is guarded by mu, which isn't held here\n");
    body("a switch", "switch (n_) { case 1: mu.lock(); need(); mu.unlock(); break; case 2: need(); break; }", "3 lock: S::need() needs mu held, and it isn't here\n");
    body("a loop", "for (;;) { mu.lock(); need(); mu.unlock(); if (b) break; }", "");
    body("a member of a call's", "find()->need();", "");
    same("a constructor", broken("struct S { S() { n = 1; need(); } ~S() { n = 0; } std::mutex mu; int n GUARDED_BY(mu); void need() REQUIRES(mu); };"), "");
    same("by its name", broken("struct S { void f_locked() { need(); } std::mutex mu; void need() REQUIRES(mu); };"), "");
    same("not to be looked at", broken("struct S { void f() NO_THREAD_SAFETY_ANALYSIS { need(); } std::mutex mu; void need() REQUIRES(mu); };"), "");
    same("a function that locks", broken("std::mutex mu;\nvoid enter() { mu.lock(); }\nvoid leave() { mu.unlock(); }\nvoid need() REQUIRES(mu);\nvoid f() { enter(); need(); leave(); need(); }"), "5 lock: need() needs mu held, and it isn't here\n");
    same("held to read", broken("std::shared_mutex mu;\nint n GUARDED_BY(mu);\nvoid f() { std::shared_lock l(mu); int a = n; n = a + 1; }"), "3 lock: n is guarded by mu, which is held here only to read\n");
    same("an order", broken("std::mutex a ACQUIRED_BEFORE(b);\nstd::mutex b;\nvoid f() { std::scoped_lock l(a); std::scoped_lock k(b); }\nvoid g() { std::scoped_lock l(b); std::scoped_lock k(a); }"), "4 lock: a must be taken before b, which is already held here\n");
    same("what a pointer points to", broken("std::mutex mu;\nint* p PT_GUARDED_BY(mu);\nvoid f() { p = g(); *p = 1; }"), "3 lock: p's target is guarded by mu, which isn't held here\n");
    same("a project's own lock and guard", broken("class CAPABILITY(\"mutex\") Mu { public: void Lock() ACQUIRE(); void Unlock() RELEASE(); };\nclass SCOPED_CAPABILITY Hold { public: Hold(Mu* m) ACQUIRE(m); ~Hold() RELEASE(); };\nMu mu;\nint n GUARDED_BY(mu);\nvoid f() { Hold h(&mu); n = 1; }\nvoid g() { mu.Lock(); n = 1; mu.Unlock(); n = 2; }\n"),
         "6 lock: n is guarded by mu, which isn't held here\n");
    same("guards, said on the lock", broken("struct S { int n = 0; std::mutex mu;  // guards n\n void f() { n = 1; } };"), "2 lock: n is guarded by mu, which isn't held here\n");
    same("a parameter's", broken("struct R { spinlock_t lock; };\nvoid step(struct R *r) __must_hold(&r->lock);\nvoid f(struct R *q) { spin_lock(&q->lock); step(q); spin_unlock(&q->lock); step(q); }"), "3 lock: step() needs q.lock held, and it isn't here\n");
}

// What was wrongly said of real projects.
void nothing_broken() {
    const auto fine = [](const char* what, const std::string& code) { same(what, broken(code), ""); };
    const std::string s = "struct S { std::mutex mu; int n GUARDED_BY(mu); void need() REQUIRES(mu); };\n";
    fine("the lock itself, said to be guarded", "class S { void f() { mu_.lock(); }\n // State below is protected by mu_\n std::mutex mu_; };");
    fine("read unchecked", s + "int f(S* s) { return ABSL_TS_UNCHECKED_READ(s->n); }");
    fine("its address", s + "void f(S* s) { give(&s->n); }");
    fine("a lock given by a method", "class S { public: std::mutex* mu() { return &mu_; } void f() REQUIRES(mu()); std::mutex mu_; int n_ GUARDED_BY(mu_); };\nvoid g(S* s) { std::lock_guard l(*s->mu()); s->f(); s->n_ = 1; }");
    fine("locked through it", "class S { public: std::mutex* mu() { return &mu_; } void need() REQUIRES(mu()); void f() { mu()->lock(); n_ = 1; need(); mu()->unlock(); } std::mutex mu_; int n_ GUARDED_BY(mu()); };");
    fine("a constructor's member handed on", "struct R { std::mutex mu; };\nvoid ref(R* r) REQUIRES(r->mu);\nstruct Q { Q(R* r) : r_(r) { ref(r_); } R* r_; };");
    fine("a constructor's members' own", "struct Shard { std::mutex mu; int n GUARDED_BY(mu); };\nstruct L { L() { Shard& s = shards_[0]; s.n = 1; } Shard shards_[4]; };");
    fine("no lock at all", "struct S { WorkSerializer runs_; int n GUARDED_BY(runs_); void f() { n = 1; } };");
    same("two classes of one name", broken(read({{"a.h", "struct S { std::mutex mu; int n GUARDED_BY(mu); };"}, {"b.cpp", "struct S { int n; };\nvoid f(S* s) { s->n = 1; }"}})), "");
    same("a member is no variable outside", broken(read({{"a.cpp", "std::mutex mu;\nint write GUARDED_BY(mu);"}, {"b.cpp", "struct G { char* buf; };\nvoid f(G* g) { g->write = 1; }"}})), "");
    fine("one of two locks", "struct S { std::mutex lock;\n// Called while holding the client lock and possibly the producer lock.\nvoid go();\nvoid f() { std::lock_guard l(lock_of_client()); go(); } };");
    fine("given the scoped lock", "struct S { std::mutex mu; int n GUARDED_BY(mu); void f(std::unique_lock<std::mutex>& held) { n = 1; } };");
    fine("held, and another not", "struct S { std::mutex a_, b_;\n// Before calling go(), we must hold a_ and not hold b_.\nvoid go();\nvoid f() { std::lock_guard l(a_); go(); } };");
    fine("a part of a number", "// value must be zero above its low bits.\nvoid put(int value);\nvoid f() { put(2); }");
    same("a lock's own method", broken("class CAPABILITY(\"mutex\") Mutex { public: void Lock() ACQUIRE(); void Unlock() RELEASE();\n// Requires that this thread holds this `Mutex`.\nvoid Await(int n); };\nvoid f(Mutex* m) { m->Lock(); m->Await(1); m->Unlock(); m->Await(1); }"), "4 lock: Mutex::Await() needs m held, and it isn't here\n");
    same("made by a cast", broken(s + "void f(void* p) { S* s = static_cast<S*>(p); s->n = 1; }"), "2 lock: s.n is guarded by s.mu, which isn't held here (unsure)\n");
    fine("somebody else's thread", "// `done` is called on the main thread.\nvoid load(int done);\nvoid work() { load(1); }\nvoid go() { std::thread t(work); }");
    fine("something else's run", "// What it gives back then run on the main thread.\nvoid job();\nvoid work() { job(); }\nvoid go() { std::thread t(work); }");
    fine("whenever", "// Called on the audio thread whenever there is something.\nvoid on(int f);\nvoid work() { on(1); }\nvoid go() { std::thread t(work); }");
    fine("words quoted", "// Reads \"Call only from the main thread\".\nvoid rule();\nvoid work() { rule(); }\nvoid go() { std::thread t(work); }");
}

void calls() {
    same("overloads", broken("void f(int n) pre(n > 0);\nvoid f(const char* s);\nvoid g() { f(0); }"), "");
    same("by how many it is given", broken("void f(int n) pre(n > 0);\nvoid f(int n, int m);\nvoid g() { f(0); f(0, 0); }"), "3 condition: f() asks for n > 0, and n is 0 here\n");
    same("a value with no name", broken("void f(int n) pre(n > 0);\nvoid g(int k) { f(k); f(k - 1); f(sizeof(k)); }"), "");
    same("a large number", broken("void f(size_t n) pre(n > 0);\nvoid g() { f(-1); }"), "");
    same("a constructor's", broken("struct W { explicit W(int n) pre(n > 0); };\nvoid g() { W a(0); W b(1); auto c = W(0); }"), "2 condition: W::W() asks for n > 0, and n is 0 here\n");
    same("a base's", broken("struct A { void f(int n) pre(n > 0); };\nstruct B : public A {};\nvoid g(B* b, std::vector<B>& all) { b->f(0); for (auto& x : all) x.f(0); }"), "3 condition: A::f() asks for n > 0, and n is 0 here\n");
    same("a container's own", broken("struct Q { void clear() REQUIRES(mu); std::mutex mu; };\nvoid g(std::vector<Q>& all) { all.clear(); }"), "");
    const ContractReport r = read({{"a.cpp", "struct Q { void go() REQUIRES(mu); std::mutex mu; };\nvoid g() { find()->go(); }"}});
    check("what isn't seen is counted", r.unseen == 1 && r.breaches.empty() && r.read == 1);
    // Threads and errors.
    same("main itself", broken("// Main thread only.\nvoid draw();\nint main() { draw(); }"), "");
    same("one thread's in another's", broken("// Main thread only.\nvoid draw();\n// Called on the audio thread.\nvoid mix() { draw(); }"), "4 thread: draw() is only for the main thread, and this runs on the audio thread (mix is for the audio thread)\n");
    same("handed on", broken("// Main thread only.\nvoid draw();\nvoid work() { post([] { draw(); }); }\nvoid go() { std::thread t(work); }"), "");
    same("a task's", broken("// Must not be called from an interrupt.\nvoid block();\nvoid go() { attachInterrupt(2, [] { block(); }, RISING); }"), "3 thread: block() must not be called from an interrupt, and this runs in an interrupt (set as a handler at a.cpp:3)\n");
    same("caught", broken("/// @throws int always\nvoid f();\nvoid g() noexcept { try { f(); } catch (...) {} }\nvoid h() noexcept(false) { f(); }\nstruct S { ~S() { f(); } };"), "5 error: f() can throw, and S::~S() is noexcept: that would end the program\n");
    same("used", broken("[[nodiscard]] int f();\nvoid g() { int a = f(); (void)f(); if (f()) a = f(); f(); }"), "2 error: f()'s result must be used, and it is dropped here\n");
    same("waived", broken("[[nodiscard]] int f();\nvoid g() {\n  f();  // NOLINT(contracts)\n  // NOLINTNEXTLINE\n  f();\n  f();  // NOLINT(readability)\n}"), "6 error: f()'s result must be used, and it is dropped here\n");
    // What is no code at all is read to its end.
    for (const char* t : {"", "{", "void f() {", "void f( {", "void f() pre(", "struct S { int a GUARDED_BY(", "void f() { if (", "void f() { g([", "/* ", "// a must", "void f() { case: goto x; x: } }", "void f() REQUIRES(", "@pre", "\\", "void f() { [[ }"}) (void)broken(t);
}

void page(const std::string& dir) {
    std::vector<std::pair<std::string, std::string>> files;
    for (const char* n : {"queue.hpp", "queue.cpp", "uart.c"}) {
        std::string text;
        (void)fs_read(dir + "/" + n, &text);
        files.emplace_back(n, std::move(text));
    }
    const ContractReport r = read(files);
    const std::string all = contract_page(r, "/p", ""), one = contract_page(r, "/p", "uart.c");
    const auto has = [](const std::string& page, const char* what) { check(std::string("the page has ") + what, page.find(what) != std::string::npos, page); };
    has(all, "| Function | Preconditions | Postconditions | Errors | Threads |");
    has(all, "| **Queue::refill** [queue.cpp:40](</p/queue.cpp#L40>) | `count > 0` (contract); `count <= kMost` (contract) | `!empty_now()` (contract) | | |");
    has(all, "| **Queue::push\\_locked** [queue.cpp:13](</p/queue.cpp#L13>) | | | | holds mu\\_ (annotation) |");
    has(all, "Must be called from the main thread (comment)");
    has(all, "| **Queue::items\\_** [queue.hpp:28](</p/queue.hpp#L28>) | `mu_` | thread annotation |");
    has(all, "| **Log::lines\\_** [queue.hpp:51](</p/queue.hpp#L51>) | `mu_` | comment |");
    check("one file's", one.find("queue") == std::string::npos && one.find("ring\\_put") != std::string::npos, one);
    const std::vector<BuildProblem> p = contract_problems(r, "/p");
    check("problems", p.size() == r.breaches.size() && !p.empty() && p[0].path == "/p/queue.cpp" && p[0].code == "contract-lock" && p[0].severity == 2 && p[0].notes.size() == 1 && p[0].notes[0].path == "/p/queue.hpp" && p[0].notes[0].line == 28);
    has(contract_page(read({{"a.cpp", "int f();"}}), "/p", ""), "No function here says");
}

int project(const std::string& root) {
    std::vector<std::shared_ptr<const ContractFile>> all;
    const auto t0 = std::chrono::steady_clock::now();
    for (const std::string& p : files_under(root, {".c", ".h", ".cc", ".cpp", ".hpp", ".cxx", ".hh"}, 24, 100000)) {
        std::string text;
        if (fs_read(p, &text)) all.push_back(contract_file(p.substr(root.size() + 1), std::move(text)));
    }
    const auto t1 = std::chrono::steady_clock::now();
    const ContractReport r = contracts_read(all);
    const auto t2 = std::chrono::steady_clock::now();
    std::printf("%s", contract_page(r, root, "").c_str());
    std::printf("\n%zu files read in %.2f s, checked in %.2f s\n", all.size(), std::chrono::duration<double>(t1 - t0).count(), std::chrono::duration<double>(t2 - t1).count());
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--read") return project(argv[2]);
    if (argc != 2) return 2;
    conditions();
    ways_to_say_it();
    locks();
    nothing_broken();
    calls();
    planted(argv[1], {"queue.hpp", "queue.cpp"});
    planted(argv[1], {"uart.c"});
    page(argv[1]);
    check("tables", thread_start("xTaskCreate") && !thread_start("nothing") && lock_call("spin_lock") && lock_method("lock") && lock_type("mutex") && !lock_type("lock_guard"));
    std::printf(failed ? "%d failed\n" : "ok\n", failed);
    return failed != 0;
}
