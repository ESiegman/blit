// Why a constraint failed, as a tree of its parts (conceptfail.hpp), from
// what two compilers say. tests/concepts/shapes.cpp has the constraints; the
// recordings beside it are real, all it takes to say everything asked for:
// shapes.clang22 (Clang 22.1), shapes.gcc16 (GCC 16.1, nested lists) and
// shapes.gcc13 (GCC 13.3, a line each).
#include "conceptfail.hpp"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string dir = "tests/concepts";

static std::string file(const std::string& name) {
    std::ifstream f(dir + "/" + name);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

static std::string place(const ConceptPlace& p) { return std::to_string(p.line) + ":" + std::to_string(p.col); }

// A failure's parts a line each: + met, - failed, . not checked; `whys`: with what was said of each, and where.
static std::string tree(const ConceptFailure& f, bool whys = false) {
    std::string out;
    for (const ConceptPart& p : f.parts) {
        out += "\n" + std::string(static_cast<size_t>(p.depth) * 2, ' ') + (p.state == ConceptPart::kFailed ? "- " : p.state == ConceptPart::kMet ? "+ " : ". ") + p.text;
        if (whys) out += (p.why.empty() ? "" : " | " + p.why) + " @" + place(p.place);
    }
    return out;
}

// Its first lines.
static std::string top(const std::string& text, int n) {
    size_t at = 0;  // (the text starts with an empty one)
    for (; n > 0 && at != std::string::npos; --n) at = text.find('\n', at + 1);
    return text.substr(0, at);
}

static std::vector<ConceptFailure> read(const std::string& output, const std::string& source) {
    return concept_failures(output, [&](const std::string& path) { return path == "shapes.cpp" ? source : std::string(); });
}

static std::string replaced(std::string s, const std::string& a, const std::string& b) {
    for (size_t i = 0; (i = s.find(a, i)) != std::string::npos; i += b.size()) s.replace(i, a.size(), b);
    return s;
}

static std::string join(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : " ") + s;
    return out;
}

static void two_compilers() {
    const std::string source = file("shapes.cpp");
    const std::vector<ConceptFailure> clang = read(file("shapes.clang22"), source), gcc = read(file("shapes.gcc16"), source), old = read(file("shapes.gcc13"), source);
    auto lines = [](const std::vector<ConceptFailure>& all) {
        std::string out;
        for (const ConceptFailure& f : all) out += std::to_string(f.place.line) + " ";
        return out;
    };
    // (Not line 76's, which is of no constraint.)
    check("Clang's failures", lines(clang), "62 63 70 71 72 73 74 75 ");
    check("GCC 16's", lines(gcc), "62 63 70 71 72 73 74 75 ");
    check("GCC 13's", lines(old), "62 63 70 71 72 73 74 75 ");
    if (failed) return;

    // Clang stops at a requires-expression's first failure, GCC goes on.
    const std::string text = R"(
- template <class T> requires Shape<T> void draw(const T&)
  - Shape<T>
    + Small<T>
    - HasArea<T>
      - requires(const T& t)
        - { t.area() } -> Number
          - one of:
            - Same<T, int>
              - same<T, U>
              . same<U, T>
            - Same<T, float>
              - same<T, U>
              . same<U, T>
            - Same<T, double>
              - same<T, U>
              . same<U, T>
        )";
    check("a concept in a concept, by Clang", tree(clang[2]), text + ". typename T::unit\n        . t.scale(2)");
    check("by GCC 16", tree(gcc[2]), text + "+ typename T::unit\n        - t.scale(2)");
    check("the first of && failed: the second never looked at", tree(clang[3]), "\n- template <class T> requires Shape<T> void draw(const T&)\n  - Shape<T>\n    - Small<T>\n      - sizeof(T) <= 16\n    . HasArea<T>");
    check("the same by GCC 16", tree(gcc[3]), tree(clang[3]));
    check("a requirement of its own parts, by Clang", tree(clang[1], true), R"(
- static assertion failed @63:15
  - Quiet<Calm> | 'Calm' does not satisfy 'Quiet' @63:15
    - requires(T a) @45:17
      + { a.swap(a) } noexcept @46:5
      - requires sizeof(T) >= 4 && (sizeof(T) < 8 || Same<T, int>) @47:5
        + sizeof(T) >= 4 @47:14
        - one of: @47:33
          - sizeof(T) < 8 | 'sizeof(Calm) < 8' (16 < 8) evaluated to false @47:33
          - Same<T, int> | 'Same<Calm, int>' evaluated to false @47:50
            - same<T, U> | 'same<Calm, int>' evaluated to false @8:16
            . same<U, T> @8:30)");
    check("by GCC 16", tree(gcc[1], true), R"(
- static assertion failed @63:15
  - Quiet<Calm> @63:15
    - requires(T a) @45:17
      + { a.swap(a) } noexcept @46:5
      - requires sizeof(T) >= 4 && (sizeof(T) < 8 || Same<T, int>) @47:14
        + sizeof(T) >= 4 @47:14
        - one of: @47:47
          - sizeof(T) < 8 | false, with T = Calm @47:43
          - Same<T, int> | with T = Calm @47:50
            - same<T, U> | false, with T = Calm, U = int @8:16
            . same<U, T> @8:30)");
    check("a class's template, by Clang", top(tree(clang[4], true), 4), R"(
- template <Shape T> struct Canvas | with T = int @39:1
  - Shape | 'int' does not satisfy 'Shape' @39:11
    + Small<T> @24:17
    - HasArea<T> | 'int' does not satisfy 'HasArea' @24:29)");
    check("by GCC 16, which does not say where it is", tree(gcc[4], true), R"(
- template<class T>  requires  Shape<T> struct Canvas @72:15
  - Shape<T> | with T = int @24:9
    + Small<T> @24:17
    - HasArea<T> | with T = int @24:29
      - requires(const T& t) @14:19
        - { t.area() } -> Number | request for member 'area' in 't', which is of non-class type 'const int' @15:13
        - typename T::unit | 'int' is not a class, struct, or union type @16:14
        - t.scale(2) | request for member 'scale' in 't', which is of non-class type 'const int' @17:12)");
    check("a member's own requires", top(tree(gcc[5]), 2), "\n- void twice() requires Quiet<T>\n  - Quiet<T>");
    check("Concept auto", top(tree(gcc[6]), 3), "\n- void add(Number auto n)\n  - Number\n    - one of:");
    check("the same by Clang", tree(clang[6]), tree(gcc[6]));
    check("a fold is one part", tree(clang[7]), "\n- template <class... T> requires AllSame<int, T...> && (!Small<Big>) void all(T...)\n  - AllSame<int, T...>\n    - (Same<T, Rest> && ...)\n      - same<T, U>\n      . same<U, T>\n  . !Small<Big>");
    check("where the template was used", gcc[2].through.empty() ? "" : place(gcc[2].through[0]), "70:9");
    check("the error", clang[2].message, "no matching function for call to 'draw'");

    // GCC 13 says the same as 16 in another shape, but for where it puts a fold.
    for (size_t i = 0; i < gcc.size(); ++i) check("GCC 13's and 16's of line " + std::to_string(gcc[i].place.line), replaced(tree(old[i], true), "51:37", "51:34"), tree(gcc[i], true));
    // Outside a UTF-8 locale GCC's quotes and bullets are ASCII.
    const std::vector<ConceptFailure> plain = read(replaced(replaced(replaced(file("shapes.gcc16"), "\xE2\x80\x98", "'"), "\xE2\x80\x99", "'"), "\xE2\x80\xA2", "*"), source);
    check("in ASCII", plain.size() == gcc.size() ? tree(plain[2], true) : "", tree(gcc[2], true));
}

static void on_its_own() {
    check("nothing said", std::to_string(read("", "").size()), "0");
    check("an error of something else", std::to_string(read("a.cpp:1:2: error: expected ';'\na.cpp:1:1: note: to match this\n", "").size()), "0");
    // A definition whose file is not there: what the compiler says, as it says it.
    const std::vector<ConceptFailure> f = read("a.cpp:9:1: error: no matching function for call to 'f'\ngone.hpp:2:6: note: candidate template ignored: constraints not satisfied [with T = int]\ngone.hpp:1:20: note: because 'int' does not satisfy 'Big'\ngone.hpp:0:1: note: and 'x' evaluated to false\n", "");
    check("no source", f.size() == 1 ? tree(f[0], true) : std::to_string(f.size()), "\n-  | with T = int @2:6\n  - 'int' does not satisfy 'Big' | 'int' does not satisfy 'Big' @1:20\n    - 'x' evaluated to false | 'x' evaluated to false @0:1");
    // One that never ends, and brackets that never close.
    std::string deep = "template <class T> concept A = ";
    for (int i = 0; i < 5000; ++i) deep += "(";
    read("shapes.cpp:1:9: error: x\nshapes.cpp:1:32: note: because 'A' evaluated to false\n", deep);
    read("shapes.cpp:1:9: error: x\nshapes.cpp:1:2000: note: because 'A' evaluated to false\n", deep + "true" + std::string(5000, ')') + ";");
}

static void commands() {
    const std::vector<std::string> compile{"c++", "-c", "-O2", "-fmax-errors=1", "a.cpp"};
    check("asked of a Clang", join(concept_command(compile, "Homebrew clang version 22.1.8\nTarget: x")), "c++ -fsyntax-only -w -ferror-limit=0 -ftemplate-backtrace-limit=0 -fno-color-diagnostics -fno-caret-diagnostics -O2 a.cpp");
    check("asked of a GCC", join(concept_command(compile, "g++ (GCC) 16.1.0\nCopyright (C) 2026 Free Software Foundation, Inc.")), "c++ -fsyntax-only -w -fmax-errors=0 -fconcepts-diagnostics-depth=50 -fdiagnostics-color=never -fno-diagnostics-show-caret -O2 a.cpp");
    check("of one that is neither: only what each takes", join(concept_command(compile, "icc 2021")), "c++ -fsyntax-only -w -O2 a.cpp");
}

int main(int argc, char** argv) {
    if (argc > 1) dir = argv[1];
    two_compilers();
    on_its_own();
    commands();
    std::printf("%s: %d failed\n", failed ? "FAIL" : "ok", failed);
    return failed ? 1 : 0;
}
