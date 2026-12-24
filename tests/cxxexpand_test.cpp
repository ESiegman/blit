// C++ written out plainly (cxxexpand.hpp) from two compilers' syntax trees.
// The dumps in tests/ir/expand are real, of orders.cpp there: orders.cpp.ast
// is Clang 22's (-Xclang -ast-dump), orders.cpp.original GCC 16's
// (-fdump-tree-original-lineno-asmname). orders.clang.txt and orders.gcc.txt
// are what blit makes of them: each was compiled by its compiler again, and
// the program it makes ends with the same number as orders.cpp's (101).
#include "cxxexpand.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "ir.hpp"

using namespace blit;

// (The adapters and readers, which nothing else here names, linked from the library the tests' objects are in.)
namespace blit {
extern const IrAdded clang_ast_ir, gcc_tree_ir;
extern const CxxReaderAdded clang_cxx_reader, gcc_cxx_reader;
}
[[gnu::used]] static const IrAdded* const adapters[] = {&clang_ast_ir, &gcc_tree_ir};
[[gnu::used]] static const CxxReaderAdded* const readers[] = {&clang_cxx_reader, &gcc_cxx_reader};

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string dir = "tests/ir/expand";

static std::string file(const std::string& name) {
    std::ifstream f(dir + "/" + name);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

static std::string join(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : " ") + s;
    return out;
}

static const CxxReader& reader(const std::string& name) {
    return **std::ranges::find_if(cxx_readers(), [&](const CxxReader* r) { return r->name == name; });
}

static CxxExpansion expansion(const std::string& by, const std::string& dump) {
    const std::string source = file("orders.cpp");
    const SourceCode code(source);
    return CxxExpansion("orders.cpp", by, source, reader(by).read(dump, "orders.cpp", code));
}

static std::vector<std::string> lines(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream in(text);
    for (std::string l; std::getline(in, l);) out.push_back(l);
    return out;
}

// The first line that two texts differ in.
static void same_text(const std::string& what, const std::string& got, const std::string& want) {
    const std::vector<std::string> a = lines(got), b = lines(want);
    for (size_t i = 0; i < std::max(a.size(), b.size()); ++i)
        if (i >= a.size() || i >= b.size() || a[i] != b[i]) return check(what + ", line " + std::to_string(i + 1), i < a.size() ? a[i] : "(its end)", i < b.size() ? b[i] : "(its end)");
}

static void two_compilers() {
    for (const auto& [by, dump, want] : {std::tuple("Clang", "orders.cpp.ast", "orders.clang.txt"), std::tuple("GCC", "orders.cpp.original", "orders.gcc.txt")}) {
        CxxExpansion x = expansion(by, file(dump));
        check(std::string(by) + ": being checked", lines(x.text())[1], "// Being compiled, to check it.");
        x.compiled(true);
        same_text(by, x.text(), file(want));
        // Each line leads to the source's it is of.
        const std::vector<std::string> text = lines(x.text());
        check(std::string(by) + ": a source line for each", std::to_string(x.lines().size()), std::to_string(text.size()));
        auto source_line = [&](const std::string& with) {
            for (size_t i = 0; i < text.size() && i < x.lines().size(); ++i)
                if (text[i].contains(with)) return x.lines()[i];
            return 0u;
        };
        check(std::string(by) + ": the heading's", std::to_string(x.lines()[0]), "0");
        check(std::string(by) + ": a loop's iterator", std::to_string(source_line("__begin1 != __end1")), "27");
        check(std::string(by) + ": a lambda's class", std::to_string(source_line("struct __lambda_56_16")), "56");
        check(std::string(by) + ": its body", std::to_string(source_line("return step++")), "56");
        check(std::string(by) + ": a line as it was", std::to_string(source_line("struct Square")), "19");
    }
}

// The places of a text, by a piece of it.
static std::pair<u32, u32> at(const std::string& text, const std::string& piece) {
    const std::vector<std::string> all = lines(text);
    for (size_t i = 0; i < all.size(); ++i)
        if (const size_t c = all[i].find(piece); c != std::string::npos) return {static_cast<u32>(i + 1), static_cast<u32>(c + 1)};
    return {0, 0};
}

static void what_does_not_compile() {
    CxxExpansion x = expansion("Clang", file("orders.cpp.ast"));
    const std::string lambda = "auto add = __lambda_56_16{calls, step, 1 + step};";
    check("a lambda", x.text().contains(lambda) ? "written out" : "", "written out");
    // Its types' names tried another way, then left as it was: always in the end.
    int rounds = 0;
    while (x.text().contains("__lambda_56_16") && rounds < 10 && x.retreat({at(x.text(), "__lambda_56_16{")})) ++rounds;
    check("taken back in a few steps", rounds && rounds <= 4 ? "yes" : std::to_string(rounds), "yes");
    check("as it was in the source", x.text().contains("    auto add = [&calls, step, big = 1 + step](int n) mutable { ++calls; return step++ + big + n; };") ? "yes" : x.text(), "yes");
    check("the others stay", x.text().contains("struct __lambda_40_20") ? "yes" : "no", "yes");
    x.compiled(true);
    check("said in the heading", lines(x.text())[1], "// It compiles again, with 1 place left as in the source.");
    check("the count without it", x.counts(), "4 lambdas, 3 range loops, 11 conversions, 3 temporaries");
    x.compiled(false);
    check("nor compiled", lines(x.text())[1], "// It could not be compiled again, to check it.");
    // Every thing with an error, over and over: the source as it was.
    for (int i = 0; i < 20; ++i) {
        std::vector<std::pair<u32, u32>> all;
        const std::vector<std::string> text = lines(x.text());
        for (u32 l = 1; l <= text.size(); ++l)
            for (u32 c = 1; c <= text[l - 1].size(); ++c) all.push_back({l, c});
        if (!x.retreat(all)) break;
    }
    check("all of it back", x.text().ends_with(file("orders.cpp")) ? "yes" : x.text(), "yes");
    check("and nothing counted", x.counts(), "");
}

static void names() {
    check("a lambda's class, by its place", cxx_lambda_name(12, 5), "__lambda_12_5");
    check("a type", cxx_type_text("const char *"), "const char*");
    check("std::string", cxx_type_text("std::__cxx11::basic_string<char>"), "std::string");
    check("one with no name", cxx_type_text("(unnamed struct at a.cpp:1:1)"), "");
}

// Naming the temporaries of a statement before it must leave what happens in order.
static void order_kept() {
    using S = CxxStep;
    auto steps = [](std::vector<CxxStep> s) { return cxx_can_name(s) ? std::string("yes") : std::string("no"); };
    check("f(T())", steps({{~0u, 0, true, false, S::kCall}, {0, 0, false, false, S::kAny}, {0, 1, true, true, S::kAny}}), "yes");
    check("a() && f(T())", steps({{~0u, 0, false, false, S::kPerhaps}, {0, 0, true, false, S::kCall}, {0, 1, true, false, S::kCall}, {2, 1, true, true, S::kAny}}), "no");
    check("a() << T()", steps({{~0u, 0, true, false, S::kLeftFirst}, {0, 0, true, false, S::kCall}, {0, 1, true, true, S::kAny}}), "no");
    check("x << T()", steps({{~0u, 0, true, false, S::kLeftFirst}, {0, 0, false, false, S::kAny}, {0, 1, true, true, S::kAny}}), "yes");
}

static void commands() {
    const std::vector<std::string> compile{"c++", "-Iinc", "-Werror", "src/a.cpp"};
    check("asked of Clang", join(reader("Clang").command(compile)), "c++ -fsyntax-only -fno-color-diagnostics -Xclang -ast-dump -Iinc -Werror src/a.cpp");
    check("asked of GCC", join(reader("GCC").command(compile)), "c++ -S -fdump-tree-original-lineno-asmname=stdout -o /dev/null -Iinc -Werror src/a.cpp");
    check("its text checked, where its headers are found as before", join(cxx_check_command(reader("Clang"), compile, "/p/src/a.cpp", "/tmp/x.cpp")), "c++ -iquote /p/src -fsyntax-only -w " + join(reader("Clang").errors) + " -Iinc /tmp/x.cpp");
    auto places = [](const std::string& output) {
        std::string out;
        for (const auto& [l, c] : cxx_error_places(output, "/tmp/x.cpp")) out += std::to_string(l) + ":" + std::to_string(c) + " ";
        return out;
    };
    check("the errors in the text", places("/tmp/x.cpp:3:7: error: no\n   3 | x\n/tmp/x.cpp:4:1: note: here\n/tmp/x.cpp:9:2: fatal error: too many\n1 error generated.\n"), "3:7 9:2 ");
    check("one in a header", places("/usr/include/a.h:3:7: error: no\n"), "0:0 ");
    check("none", places("cc1plus: some warnings\n"), "");
}

// Dumps cut short, and one of another file: something is made of what there is.
static void broken() {
    for (const auto& [by, name] : {std::pair("Clang", "orders.cpp.ast"), std::pair("GCC", "orders.cpp.original")}) {
        const std::string dump = file(name);
        for (size_t n = 0; n < dump.size(); n += 1 + dump.size() / 97) {
            const CxxExpansion x = expansion(by, dump.substr(0, n));
            if (!x.text().starts_with("// orders.cpp")) check(std::string(by) + " cut at " + std::to_string(n), x.text().substr(0, 60), "a text");
        }
        const std::string other = "int x;\n";
        const SourceCode code(other);
        const CxxExpansion x("other.cpp", by, other, reader(by).read(dump, "other.cpp", code));
        check(std::string(by) + ": another file's", x.text().ends_with(other) ? "as it is" : x.text(), "as it is");
    }
}

int main(int argc, char** argv) {
    if (argc > 1) dir = argv[1];
    check("the readers", cxx_readers()[0]->name + " " + cxx_readers()[1]->name, "Clang GCC");
    two_compilers();
    what_does_not_compile();
    names();
    order_kept();
    commands();
    broken();
    std::printf("%s: %d failed\n", failed ? "FAIL" : "ok", failed);
    return failed ? 1 : 0;
}
