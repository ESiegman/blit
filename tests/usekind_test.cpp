// What a use of a name does with it, read from its line, in C++ and in
// Python, and the next read or write from a place (src/editor/usekind.*).
#include <cstdio>
#include <string>
#include <vector>

#include "../src/editor/usekind.hpp"

using namespace blit;

static int failed = 0;
static void check(const char* what, bool ok) {
    if (ok) return;
    std::printf("FAILED: %s\n", what);
    ++failed;
}

// The use between [ and ] of a line.
static void kind(const std::string& marked, UseKind want) {
    const size_t a = marked.find('['), b = marked.find(']', a);
    const std::string line = marked.substr(0, a) + marked.substr(a + 1, b - a - 1) + marked.substr(b + 1);
    const UseKind got = use_kind(line, a, b - 1);
    if (got == want) return;
    std::printf("FAILED: %s: %d, not %d\n", marked.c_str(), static_cast<int>(got), static_cast<int>(want));
    ++failed;
}

int main() {
    // Writes.
    for (const char* s : {"int {x} = 1;", "    {x} += 2;", "{x}++;", "--{x};", "x = {y} = 3;", "{x} <<= 1;", "{x}: int = 3", "let {x}: T = y;", "for (int {i} = 0; i < n; ++i)", "{x} := f()"}) {
        std::string t = s;
        t[t.find('{')] = '[', t[t.find('}')] = ']';
        kind(t, UseKind::kWrite);
    }
    // Reads: compared, passed, returned, multiplied, the right side.
    for (const char* s : {"if ({x} == 1)", "y = {x};", "return {x};", "f({x}, 1);", "a * {x};", "a > {x};", "a & {x};", "{x}.push_back(1);", "co_return {x};", "case {x}:", "print({x})", "for a in {x}:",
                          "p->{x};", "{x} => 1", "g(&{x});", "assert {x}", "a = *{x};"}) {
        std::string t = s;
        t[t.find('{')] = '[', t[t.find('}')] = ']';
        kind(t, UseKind::kRead);
    }
    for (const char* s : {"{f}(1);", "{f}<int>(1);", "return {f} (x);"}) {
        std::string t = s;
        t[t.find('{')] = '[', t[t.find('}')] = ']';
        kind(t, UseKind::kCall);
    }
    // Declared, with no value.
    for (const char* s : {"int {x};", "void f(int {x}, int y);", "Foo* {p};", "Foo *{p};", "const Foo& {p})", "std::vector<int> {v};", "unsigned {a}[4];", "Widget {w}{1};"}) {
        std::string t = s;
        t[t.find('{')] = '[', t[t.find('}')] = ']';
        kind(t, UseKind::kDeclare);
    }
    check("past the line's end: a read", use_kind("ab", 1, 9) == UseKind::kRead);

    // int n; n = 1; f(n); n = 2; g(n);  (declared, W, R, W, R)
    const std::vector<NameUse> uses = {{4, 5, false, false}, {10, 11, true, false}, {20, 21, false, true}, {30, 31, true, false}, {40, 41, false, true}};
    auto step = [&](u64 at, bool write, int by) { return use_step(uses, at, write, by); };
    UseStep s = step(4, true, 1);
    check("from its declaration, the first write", s.at == 1 && s.number == 1 && s.count == 2 && !s.round && !s.only);
    s = step(10, true, 1);
    check("the next write, not the one it is on", s.at == 3 && s.number == 2);
    s = step(11, true, 1);
    check("nor the one it is just after", s.at == 3);
    s = step(30, true, 1);
    check("round the end", s.at == 1 && s.round && !s.only);
    s = step(10, true, -1);
    check("back, round the start", s.at == 3 && s.round);
    s = step(30, false, -1);
    check("the read before", s.at == 2 && s.number == 1 && !s.round);
    s = use_step({{4, 5, true, false}, {9, 10, false, true}}, 4, true, 1);
    check("the only write, and the cursor is on it", s.at == 0 && s.only);
    s = use_step({{4, 5, true, false}, {9, 10, false, true}}, 9, true, 1);
    check("the only write, elsewhere: gone to", s.at == 0 && !s.only && s.round);
    s = use_step({{4, 5, false, true}}, 4, true, 1);
    check("no write", s.at == -1 && s.count == 0);
    if (!failed) std::printf("usekind: ok\n");
    return failed != 0;
}
