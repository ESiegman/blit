// What a compiler made of each loop (src/editor/loopreport.hpp), from the
// reports GCC and Clang gave of tests/speed/loops.c, kept as they were
// printed (tests/speed/make.sh): for x86-64, RISC-V and AArch64.
//   blit_loopreport_test DIR                      the tests
//   blit_loopreport_test --command NAME WORDS...  the command a reporter makes of a compile command, for sh
//   blit_loopreport_test --read NAME FILE         what it reads in a report
#include "loopreport.hpp"

#include <cstdio>
#include <string>

#include "fsio.hpp"
#include "inflate.hpp"
#include "ir.hpp"
#include "shell.hpp"

using namespace blit;

// (LLVM's IR, which nothing here names, linked from the library the tests' objects are in.)
namespace blit {
extern const IrAdded llvm_ir;
}
[[gnu::used]] static const IrAdded* const adapter = &llvm_ir;

namespace {

int failed = 0;
std::string dir;

void check(const std::string& what, bool ok, const std::string& got = {}) {
    if (ok) return;
    std::printf("FAIL: %s\n%s\n", what.c_str(), got.c_str());
    ++failed;
}
void same(const std::string& what, const std::string& got, const std::string& want) { check(what, got == want, "got:\n" + got + "want:\n" + want); }

std::string file(const std::string& path) {
    std::string b, out, why;
    check("read " + path, fs_read_whole(path, &b, &why, u64{64} << 20, {}), why);
    if (!is_gzip(b)) return b;
    check("unpack " + path, gunzip(b, &out, u64{64} << 20, &why), why);
    return out;
}
const LoopReporter* called(std::string_view name) {
    for (const LoopReporter& r : loop_reporters())
        if (r.name == name) return &r;
    return nullptr;
}
std::string lines(const std::vector<SourceLoop>& loops) {
    std::string out;
    for (const SourceLoop& l : loops) out += std::to_string(l.line) + (loop_marked(l) ? " * " : "   ") + loop_words(l) + "\n";
    return out;
}
std::string of(const char* reporter, const std::string& name) { return lines(called(reporter)->read(file(dir + "/" + name))); }

void reports() {
    const std::string gcc =
        "3 * 8 at a time, then 4, up to 3 left one by one, 2 unaligned accesses\n"
        "7 * 8 at a time, 2 unaligned accesses\n"
        "12   8 at a time\n"
        "16 * 8 at a time, then 4, the last one alone\n"
        "21 * not vectorized: unsupported use in stmt\n"
        "26 * 8 at a time, up to 7 left one by one\n"
        "31 * not vectorized\n";
    same("GCC, x86-64", of("GCC", "gcc-x86.txt.gz"), gcc);
    same("GCC's record", lines(remark_loops(parse_remarks(file(dir + "/loops.c.opt-record.json.gz"), ~size_t{0}, true))), gcc);
    // (Its vectors take a length: nothing is left over but where a loop ends early.)
    same("GCC, RISC-V", of("GCC", "gcc-riscv.txt.gz"),
         "3   4 or more at a time\n"
         "7   4 or more at a time\n"
         "12   4 or more at a time\n"
         "16   4 or more at a time\n"
         "21 * not vectorized: unsupported use in stmt\n"
         "26 * 4 at a time, up to 3 left one by one\n"
         "31 * not vectorized\n");
    const std::string no =
        "21 * not vectorized: value that could not be identified as reduction is used outside the loop\n"
        "26 * not vectorized: auto-vectorization of loops with potentially faulting load is not supported\n"
        "31 * not vectorized: call instruction cannot be vectorized\n";
    same("Clang, x86-64", of("Clang", "clang-x86.txt.gz"),
         "3 * 8 at a time, then 4, up to 3 left one by one, 2 unaligned accesses\n"
         "7 * 8 at a time, 2 unaligned accesses\n"
         "12   8 at a time\n"
         "16 * 8 at a time, then 4, the last one alone\n" + no);
    same("Clang, AArch64 with SVE", of("Clang", "clang-arm.txt.gz"),
         "3 * 4 or more at a time, the rest one by one\n"
         "7   4 or more at a time\n"
         "12   4 or more at a time\n"
         "16 * 4 or more at a time, the rest one by one\n" + no);
}

void reporters() {
    const auto name = [](std::string_view version) {
        const LoopReporter* const r = loop_reporter(version);
        return r ? r->name : std::string("none");
    };
    same("GCC's version", name("g++-16 (GCC) 16.2.0\nCopyright (C) 2026 Free Software Foundation, Inc."), "GCC");
    same("Clang's version", name("Ubuntu clang version 22.1.8"), "Clang");
    same("Apple's", name("Apple clang version 17.0.0 (clang-1700.0.13.3)"), "Clang");
    same("another's", name("Microsoft (R) C/C++ Optimizing Compiler Version 19.44"), "none");
    same("a build that optimises", loop_level({"cc", "-O0", "-O2", "-c", "a.c"}), "");
    same("one that does not", loop_level({"cc", "-O2", "-O0", "-c", "a.c"}), "-O3");
    same("one that says nothing", loop_level({"cc", "-c", "a.c"}), "-O3");
    same("a space in a file's name", called("GCC")->command({"gcc", "-c", "a b.c"}).back(), "a b.c");
}

SourceLoop loop(u32 line, u32 col, bool vectorized) {
    SourceLoop l;
    l.line = line, l.col = col, l.vectorized = vectorized, l.slow = vectorized ? 0 : 1;
    return l;
}

void outer() {
    const std::string text =
        "void f(int n, float *a) {\n"
        "    for (int i = 0; i < n; ++i)      // for (a comment's own)\n"
        "        for (int j = 0; j < n; ++j) a[j] += 1;\n"
        "    for (int i = 0; i < n; ++i) {\n"
        "        if (a[i] > 0) { a[i] = 0; } else a[i] = 1;\n"
        "        int k = 0;\n"
        "        do { a[k] *= 2; } while (++k < n);\n"
        "    }\n"
        "    while (n--) a[n] = 0;\n"
        "}\n";
    std::vector<SourceLoop> all{loop(2, 23, false), loop(3, 27, true), loop(4, 23, false), loop(7, 34, false), loop(9, 12, false)};
    drop_outer_loops(text, &all);
    std::string left;
    for (const SourceLoop& l : all) left += std::to_string(l.line) + " ";
    same("the loops around others", left, "3 7 9 ");
    // One that is vectorized itself (its inner loop unrolled) stays.
    all = {loop(2, 23, true), loop(3, 27, false)};
    drop_outer_loops(text, &all);
    check("a vectorized one around another", all.size() == 2);
    all = {loop(200, 1, false), loop(9, 12, false)};
    drop_outer_loops("for (;;) {{{", &all);
    check("a text that is not the one compiled", all.size() == 2);
}

// Loops of one place in several copies, by the worst; a report cut short.
void odd() {
    const std::string gcc = file(dir + "/gcc-x86.txt.gz");
    for (const size_t n : {size_t{0}, gcc.size() / 3, gcc.size() / 2, gcc.size() - 7}) called("GCC")->read(gcc.substr(0, n));
    const std::string clang = file(dir + "/clang-x86.txt.gz");
    for (size_t n = 0; n < clang.size(); n += clang.size() / 23) called("Clang")->read(clang.substr(0, n));
    same("copies",
         lines(called("GCC")->read("a.c:4:9: optimized: loop vectorized using 32 byte vectors and unroll factor 8\n"
                                   "a.c:4:9: missed: couldn't vectorize loop\n"
                                   "a.c:5:3: missed: not vectorized: complicated access pattern.\n")),
         "4 * 8 at a time; not vectorized in 1 of its 2 copies: complicated access pattern\n");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return std::fprintf(stderr, "usage: blit_loopreport_test DIR\n"), 2;
    dir = argv[1];
    if (argc > 3 && (dir == "--command" || dir == "--read")) {
        const LoopReporter* const r = called(argv[2]);
        if (!r) return 2;
        if (dir == "--read") return std::fputs(lines(r->read(file(argv[3]))).c_str(), stdout), 0;
        for (const std::string& w : r->command({argv + 3, argv + argc})) std::printf("%s ", sh_quote(w).c_str());
        return std::puts(""), 0;
    }
    reports();
    reporters();
    outer();
    odd();
    if (failed) return 1;
    std::puts("loopreport: ok");
    return 0;
}
