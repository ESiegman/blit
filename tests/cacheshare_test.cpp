// Fields that threads share a cache line on (src/editor/cacheshare.hpp):
// tests/speed/share.cpp and pipe.c, with the debug information GCC and Clang
// gave them (tests/speed/make.sh), for lines of 64 and of 128 bytes.
//   blit_cacheshare_test DIR
//   blit_cacheshare_test --read SOURCE OBJECT LINE
#include "cacheshare.hpp"

#include <cstdio>
#include <string>

#include "binfile.hpp"
#include "debuginfo.hpp"
#include "fsio.hpp"

using namespace blit;

namespace {

int failed = 0;
std::string dir;

void check(const std::string& what, bool ok, const std::string& got = {}) {
    if (ok) return;
    std::printf("FAIL: %s\n%s\n", what.c_str(), got.c_str());
    ++failed;
}
void same(const std::string& what, const std::string& got, const std::string& want) { check(what, got == want, "got:\n" + got + "\nwant:\n" + want); }

std::string file(const std::string& path) {
    std::string b, why;
    check("read " + path, fs_read_whole(path, &b, &why, u64{64} << 20, {}), why);
    return b;
}
std::vector<ShareRecord> records(const std::string& object, const std::string& source) {
    std::string why;
    BinInput in;
    in.path = object, in.bytes = std::make_shared<const std::string>(file(object));
    const std::shared_ptr<const BinFile> f = bin_read(std::move(in), &why);
    check("read " + object, f != nullptr, why);
    const auto info = f ? DebugInfo::read(f, {}, &why) : nullptr;
    check(object + "'s debug information", info != nullptr, why);
    return info ? share_records(*info, source) : std::vector<ShareRecord>();
}
std::string lines(const std::vector<ShareRecord>& r, const std::vector<const ShareFile*>& files, u32 line) {
    std::string out;
    for (const FieldShare& s : cache_shares(r, files, line)) out += r[s.record].name + "." + r[s.record].fields[s.field].name + ":" + std::to_string(r[s.record].fields[s.field].line) + " " + s.words + "\n";
    return out;
}

void whole_files() {
    const ShareFile cpp = share_read(file(dir + "/share.cpp")), c = share_read(file(dir + "/pipe.c"));
    for (const char* const by : {"gcc", "clang"}) {
        const std::string of = std::string(" (") + by + ")";
        const std::vector<ShareRecord> r = records(dir + "/share-" + by + ".o", "share.cpp"), p = records(dir + "/pipe-" + by + ".o", "pipe.c");
        const auto want = [](const std::string& n) {
            return "Ring.head:9 shares a " + n + "-byte line with tail and slots, which push() writes\n"
                   "Ring.tail:10 shares a " + n + "-byte line with head, which pop() writes\n"
                   "Ring.slots:11 shares a " + n + "-byte line with head, which pop() writes\n" +
                   (n == "64" ? "" : "Padded.head:32 shares a 128-byte line with tail, which put_all() writes\nPadded.tail:33 shares a 128-byte line with head, which take_all() writes\n") +
                   "Counts.hits:38 its elements share " + n + "-byte lines, and each thread that runs count() writes its own\n"
                   "Slot.done:42 the next Slot in its array is on the same " + n + "-byte line, and each thread that runs work() writes its own\n";
        };
        same("share.cpp, 64" + of, lines(r, {&cpp}, 64), want("64"));
        same("share.cpp, 128" + of, lines(r, {&cpp}, 128), want("128"));
        same("pipe.c, 64" + of, lines(p, {&c}, 64),
             "pipe_t.written:4 shares a 64-byte line with taken, which reader() writes\n"
             "pipe_t.taken:5 shares a 64-byte line with written and data, which writer() writes\n"
             "pipe_t.data:6 shares a 64-byte line with taken, which reader() writes\n"
             "tally.sum:12 its elements share 64-byte lines, and each thread that runs the code at line 43 writes its own\n");
    }
}

// A struct of these fields, eight bytes each, one after another.
ShareRecord record(const std::string& name, std::initializer_list<const char*> fields, const char* type = "std::atomic<long>") {
    ShareRecord r;
    r.name = name, r.names = {name}, r.align = 8;
    for (const char* const f : fields) {
        r.fields.push_back({f, type, r.size, 8, 0, static_cast<u32>(r.fields.size() + 1)});
        r.size += 8;
    }
    return r;
}
std::string of(const std::vector<ShareRecord>& r, std::initializer_list<std::string_view> texts, u32 line = 64) {
    std::vector<ShareFile> files;
    for (const std::string_view t : texts) files.push_back(share_read(t));
    std::vector<const ShareFile*> at;
    for (const ShareFile& f : files) at.push_back(&f);
    std::string out;
    for (const FieldShare& s : cache_shares(r, at, line)) out += r[s.record].fields[s.field].name + ": " + s.words + "\n";
    return out;
}

void ways_to_start() {
    const std::vector<ShareRecord> r{record("Shared", {"a", "b"}, "long")};
    const std::string both = "a: shares a 64-byte line with b, which two() writes\nb: shares a 64-byte line with a, which one() writes\n";
    const std::string work = "void one(Shared* s) { for (;;) s->a++; }\nvoid two(Shared* s) { for (;;) s->b += 2; }\n";
    const auto starts = [&](const std::string& what, const std::string& text) { same(what, of(r, {work + text}), both); };
    starts("std::jthread", "void go(Shared* s) { std::jthread x{one, s}; std::jthread y(two, s); }");
    starts("a list of threads", "void go(Shared* s) { std::vector<std::thread> all; all.emplace_back(one, s); all.push_back(std::thread(two, s)); }");
    starts("a member assigned", "struct Go { std::thread x_, y_; Shared* s; void go() { x_ = std::thread(one, s); y_ = std::thread([this] { two(s); }); } };");
    starts("std::async", "void go(Shared* s) { auto x = std::async(std::launch::async, one, s); auto y = std::async(two, s); }");
    starts("POSIX", "void go(Shared* s) { pthread_t x, y; pthread_create(&x, NULL, one, s); pthread_create(&y, NULL, &two, s); }");
    starts("C11", "void go(Shared* s) { thrd_t x, y; thrd_create(&x, one, s); thrd_create(&y, two, s); }");
    starts("FreeRTOS", "void go(Shared* s) { xTaskCreate(one, \"one\", 256, s, 1, NULL); xTaskCreatePinnedToCore(two, \"two\", 256, s, 1, NULL, 1); }");
    starts("Zephyr", "K_THREAD_DEFINE(x, 512, one, &shared, NULL, NULL, 5, 0, 0);\nK_THREAD_DEFINE(y, 512, two, &shared, NULL, NULL, 5, 0, 0);\n");
    starts("Windows", "void go(Shared* s) { CreateThread(NULL, 0, one, s, 0, NULL); CreateThread(NULL, 0, two, s, 0, NULL); }");
    starts("the starter beside it", "void go(Shared* s) { std::thread x(one, s); two(s); x.join(); }");
    same("after they end", of(r, {work + "void go(Shared* s) { std::thread x(one, s); x.join(); two(s); }"}), "");
    same("before they start", of(r, {work + "void go(Shared* s) { two(s); std::thread x(one, s); }"}), "");
    same("in another file", of(r, {work, "void go(Shared* s) { std::thread x(one, s), y(two, s); }"}), both);
    same("OpenMP", of({record("Shared", {"a", "b"}, "long")}, {"void f(Shared* all, int n) {\n#pragma omp parallel num_threads(4)\n{ int me = omp_get_thread_num(); for (int i = 0; i < n; ++i) all[me].a += i; }\n}\n"}),
         "a: the next Shared in its array is on the same 64-byte line, and each thread that runs the code at line 3 writes its own\n");
}

void ways_to_use() {
    const std::vector<ShareRecord> r{record("Shared", {"a", "b"})};
    const std::string start = "void go(Shared* s) { std::thread x(one, s), y(two, s); }\n";
    const std::string both = "a: shares a 64-byte line with b, which two() writes\nb: shares a 64-byte line with a, which one() writes\n";
    const auto uses = [&](const std::string& what, const std::string& one, const std::string& two, const std::string& want) {
        same(what, of(r, {"void one(Shared* s) { for (int i = 0;; ++i) { " + one + " } }\nvoid two(Shared* s) { for (int i = 0;; ++i) { " + two + " } }\n" + start}), want);
    };
    uses("atomics", "s->a.fetch_add(1);", "s->b.store(i);", both);
    uses("C's atomics", "atomic_fetch_add(&s->a, 1);", "__atomic_store_n(&s->b, i, 0);", both);
    uses("through a cast", "((Shared *)p)->a = i;", "(*s).b--;", both);
    uses("through a reference", "auto& t = *s; t.a |= i;", "Shared& t = *s; ++t.b;", both);
    uses("only read", "x += s->a;", "y += s->b;", "");
    uses("one reads what the other has no use for", "s->a = i;", "x += s->b;", "a: shares a 64-byte line with b, which two() reads\nb: shares a 64-byte line with a, which one() writes\n");
    uses("both use both", "s->a = i; s->b = i;", "s->a = i; s->b = i;", "");
    uses("the same one", "s->a = i;", "x += s->a;", "");
    uses("one lock", "pthread_mutex_lock(&s->m); s->a = i; pthread_mutex_unlock(&s->m);", "std::lock_guard<std::mutex> held(s->m); s->b = i;", "");
    uses("a lock let go", "s->m.lock(); s->m.unlock(); s->a = i;", "std::scoped_lock held(s->m); s->b = i;", both);
    uses("a flag set to one thing", "s->a = true;", "s->b = i;", "a: shares a 64-byte line with b, which two() writes\nb: shares a 64-byte line with a, which one() sets\n");
    uses("another struct's", "s->a = i;", "Other* t = f(); t->b = i;", "");
    uses("of something not declared here", "s->a = i;", "other->b = i;", "");
    // (A name two structs have, of something whose type is not seen: neither's.)
    same("which struct's is not known", of({r[0], record("Other", {"a", "b"})}, {"void one(Shared* s) { for (;;) x->a++; }\nvoid two(Shared* s) { for (;;) x->b++; }\n" + start}), "");
    // Once is not worth a word; what a loop calls is over and over.
    const std::string once = "void one(Shared* s) { s->a = 7 + s->a; }\nvoid two(Shared* s) { s->b = 7 + s->b; }\n";
    same("only once", of(r, {once + start}), "");
    same("called in a loop", of(r, {once + "void work(Shared* s) { for (;;) one(s); }\nvoid rest(Shared* s) { while (more()) two(s); }\nvoid go(Shared* s) { std::thread x(work, s), y(rest, s); }\n"}), both);
    // A plain field that both use: something not seen keeps them apart. An array's elements may be used at once.
    ShareRecord queue = record("Shared", {"a", "b", "slots"}, "long");
    const std::string hand = "void one(Shared* s) { for (int i = 0;; ++i) { s->a = i; s->slots[i] = i; } }\nvoid two(Shared* s) { for (int i = 0;; ++i) { s->b = i; x += s->slots[i]; } }\n" + start;
    same("handed over", of({queue}, {hand}), both);
    queue.fields[2].type = "long[4]", queue.fields[2].size = 32, queue.fields[2].each = 8;
    same("an array's slots", of({queue}, {hand}),
         "a: shares a 64-byte line with b, which two() writes\nb: shares a 64-byte line with a and slots, which one() writes\nslots: shares a 64-byte line with b, which two() writes\n");
    // Set up before, and in the class's own functions.
    same("a constructor", of(r, {"struct Shared { Shared() { a = 1; } void work() { for (;;) ++b; } };\nvoid go(Shared* s) { std::thread x(&Shared::work, s); }"}), "");
    // Where no thread is seen, only what is made to be shared.
    const std::string alone = "void Shared::push() { a.fetch_add(1); }\nvoid Shared::pop() { b.fetch_add(1); }\n";
    same("no threads", of(r, {alone}), "a: shares a 64-byte line with b, which pop() writes, if they run in different threads\nb: shares a 64-byte line with a, which push() writes, if they run in different threads\n");
    same("no threads, plain", of({record("Shared", {"a", "b"}, "long")}, {alone}), "");
    // Far enough apart, or not.
    const std::vector<ShareRecord> far{record("Shared", {"a", "c", "d", "e", "f", "g", "h", "i", "b"})};
    same("64 bytes apart", of(far, {alone}), "");
    check("64 bytes apart, a line of 128", !of(far, {alone}, 128).empty());
    // Broken text says nothing, and ends.
    for (const char* const t : {"void f(", "void f() { std::thread x(", "void f() { for (", "void f() { a[", "void f() { x.emplace_back([", "}}}", "void f() { do", "#pragma omp parallel\n{"}) of(r, {t});
}

void on_a_line() {
    const auto can = [](u64 a, u64 as, u64 b, u64 bs, u64 align, u32 line) { return on_one_line({"a", "", a, as, 0, 0}, {"b", "", b, bs, 0, 0}, align, line); };
    check("side by side", can(0, 4, 4, 4, 4, 64) && can(4, 4, 0, 4, 4, 64));
    check("each on its own", !can(0, 4, 64, 4, 64, 64));
    check("on one of 128", can(0, 4, 64, 4, 64, 128) && !can(0, 4, 128, 4, 128, 128));
    check("over a line's end, aligned", !can(60, 4, 64, 4, 64, 64));
    check("the same, wherever it starts", can(60, 4, 64, 4, 8, 64));
    check("60 bytes on", can(0, 4, 60, 4, 4, 64) && !can(0, 4, 64, 4, 4, 64) && !can(0, 8, 64, 8, 8, 64));
    check("bits of one byte", can(0, 1, 0, 1, 4, 64));
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return std::fprintf(stderr, "usage: blit_cacheshare_test DIR\n"), 2;
    dir = argv[1];
    if (argc > 4 && dir == "--read") {
        const ShareFile f = share_read(file(argv[2]));
        const auto r = records(argv[3], argv[2]);
        for (const ShareRecord& x : r) {
            std::printf("%s (%llu, align %llu, line %u)", x.name.c_str(), static_cast<unsigned long long>(x.size), static_cast<unsigned long long>(x.align), x.line);
            for (const std::string& n : x.names) std::printf(" %s", n.c_str());
            for (const ShareField& y : x.fields) std::printf("\n  %llu+%llu/%llu %s: %s :%u", static_cast<unsigned long long>(y.at), static_cast<unsigned long long>(y.size), static_cast<unsigned long long>(y.each), y.name.c_str(), y.type.c_str(), y.line);
            std::puts("");
        }
        for (const ShareStart& s : f.starts) std::printf("starts %s::%s unit %zd%s\n", s.what.scope.c_str(), s.what.name.c_str(), static_cast<ssize_t>(s.unit), s.many ? " many" : "");
        for (const ShareUnit& u : f.units) {
            std::printf("%s::%s:%u%s%s%s\n  ", u.scope.c_str(), u.name.c_str(), u.line, u.body ? " body" : "", u.setup ? " setup" : "", u.starts ? " starts" : "");
            for (const ShareUse& x : u.uses) {
                std::printf("%s%s%s%s%s(", x.write ? "!" : "", x.loop ? "@" : "", x.mine ? "m" : "", x.of_mine ? "o" : "", x.field.c_str());
                for (const std::string& t : x.types) std::printf("%s ", t.c_str());
                std::printf(")%s%s ", x.put.c_str(), x.under.empty() ? "" : ("[" + x.under[0] + "]").c_str());
            }
            std::printf("\n  calls");
            for (const ShareCall& c : u.calls) std::printf(" %s", c.name.c_str());
            std::puts("");
        }
        std::fputs(lines(r, {&f}, static_cast<u32>(std::stoul(argv[4]))).c_str(), stdout);
        return 0;
    }
    whole_files();
    ways_to_start();
    ways_to_use();
    on_a_line();
    if (failed) return 1;
    std::puts("cacheshare: ok");
    return 0;
}
