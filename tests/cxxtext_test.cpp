// C and C++ text (cxxtext.hpp): the standard library's types shortened, an
// overload's candidates, the compilers' fixes, commands made into a compile
// alone and a header's, #include lines, macros expanded a step at a time,
// Clang's record layouts with their holes, CMake's cache and generator
// expressions and a source added to a target, compiler caches' counts, nm's
// symbols and the linkers' undefined references.
#include <cstdio>
#include <string>

#include "cxxtext.hpp"
#include "json.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string joined(const std::vector<std::string>& w) {
    std::string out;
    for (const std::string& s : w) out += (out.empty() ? "" : " ") + s;
    return out;
}

static void types() {
    check("libstdc++'s string", short_type_names("'std::__cxx11::basic_string<char, std::char_traits<char>, std::allocator<char> >'"), "'std::string'");
    check("a vector of them", short_type_names("std::vector<std::__cxx11::basic_string<char>, std::allocator<std::__cxx11::basic_string<char> > >"), "std::vector<std::string>");
    check("libc++'s map",
          short_type_names("std::__1::map<std::__1::basic_string<char, std::__1::char_traits<char>, std::__1::allocator<char>>, int, std::__1::less<std::__1::basic_string<char>>, std::__1::allocator<std::__1::pair<const std::__1::basic_string<char>, int>>>"),
          "std::map<std::string, int>");
    check("unordered_map's hash and equal_to", short_type_names("std::unordered_map<int, double, std::hash<int>, std::equal_to<int>, std::allocator<std::pair<const int, double> > >"), "std::unordered_map<int, double>");
    check("unique_ptr's deleter", short_type_names("std::unique_ptr<Widget, std::default_delete<Widget> >"), "std::unique_ptr<Widget>");
    check("a deleter of one's own stays", short_type_names("std::unique_ptr<FILE, Closer>"), "std::unique_ptr<FILE, Closer>");
    check("streams", short_type_names("std::basic_ostream<char, std::char_traits<char> >& and std::basic_string<wchar_t>"), "std::ostream& and std::wstring");
    check("an operator's < left alone", short_type_names("bool operator<(const A&, const A&)"), "bool operator<(const A&, const A&)");
    check("a comparison in words left alone", short_type_names("if a < b and c > d"), "if a < b and c > d");
    check("in GCC's [with ...]", short_type_names("void f(T) [with T = std::vector<int, std::allocator<int> >]"), "void f(T) [with T = std::vector<int>]");
    check("std::stack's deque", short_type_names("std::stack<int, std::deque<int, std::allocator<int> > >"), "std::stack<int>");
    check("a function's name, libc++'s", short_symbol_name("std::__1::vector<geo::Point, std::__1::allocator<geo::Point>>::operator[][abi:ne200100](unsigned long)"), "std::vector<geo::Point>::operator[](unsigned long)");
    check("libstdc++'s string's", short_symbol_name("std::__cxx11::basic_string<char, std::char_traits<char>, std::allocator<char> >::_M_append(char const*, unsigned long)"), "std::string::_M_append(char const*, unsigned long)");
    check("one with GCC's tag, of a map", short_symbol_name("geo::names[abi:cxx11](std::map<int, std::__cxx11::basic_string<char, std::char_traits<char>, std::allocator<char> >, std::less<int>, std::allocator<std::pair<int const, std::__cxx11::basic_string<char, std::char_traits<char>, std::allocator<char> > > > > const&)"),
          "geo::names(std::map<int, std::string> const&)");
    check("the NDK's", short_symbol_name("std::__ndk1::vector<int, std::__ndk1::allocator<int>>::push_back(int&&)"), "std::vector<int>::push_back(int&&)");
    for (const char* same : {"std::ostream& geo::operator<< <int>(std::ostream&, geo::Box<int> const&)", "bool geo::operator<<int>(geo::Box<int> const&)", "a::B<C<int>>::operator->() const", "a::B::operator<=>(a::B const&) const", "(anonymous namespace)::run(int)::{lambda(int)#1}::operator()(int) const",
                             "<alloc::vec::Vec<T, A> as core::ops::Drop>::drop", "main.(*Body).step", "f<(a::B)1>(void (*)(int))"})
        check("another's as it is", short_symbol_name(same), same);
    check("instantiation", std::to_string(instantiation_note("required from here")) + std::to_string(instantiation_note("in instantiation of function template specialization 'f<int>' requested here")) +
                               std::to_string(instantiation_note("declared here")),
          "110");
}

static void candidates() {
    std::vector<BuildNote> gcc = {
        {"/p/a.cpp", 8, 9, "there are 2 candidates"},
        {"/p/a.cpp", 4, 6, "candidate 1: 'void take(int)'"},
        {"/p/a.cpp", 4, 11, "no known conversion for argument 1 from 'std::map<std::__cxx11::basic_string<char>, int>' to 'int'"},
        {"/p/a.cpp", 5, 6, "candidate 2: 'void take(int, int)'"},
        {"/p/a.cpp", 5, 6, "candidate expects 2 arguments, 1 provided"},
        {"/p/a.cpp", 6, 24, "candidate: 'template<class T> void k(T, T)'"},
        {"/p/a.cpp", 6, 24, "template argument deduction/substitution failed:"},
        {"/p/a.cpp", 7, 13, "deduced conflicting types for parameter 'T' ('int' and 'double')"},
    };
    std::string got;
    for (const OverloadCandidate& c : overload_candidates(gcc)) got += c.signature + " @" + std::to_string(c.line) + " : " + c.why + " | ";
    check("GCC's candidates", got,
          "void take(int) @4 : no known conversion for argument 1 from 'std::map<std::string, int>' to 'int' | void take(int, int) @5 : candidate expects 2 arguments, 1 provided | "
          "template<class T> void k(T, T) @6 : template argument deduction/substitution failed; deduced conflicting types for parameter 'T' ('int' and 'double') | ");
    std::vector<BuildNote> clang = {
        {"/p/a.cpp", 4, 6, "candidate function not viable: no known conversion from 'int *' to 'int' for 1st argument"},
        {"/p/a.cpp", 5, 6, "candidate function not viable: requires 2 arguments, but 1 was provided"},
    };
    got.clear();
    for (const OverloadCandidate& c : overload_candidates(clang, [](const std::string&, u32 line) { return line == 4 ? std::string("void take(int);") : std::string("void take(int, int) {"); }))
        got += c.signature + " : " + c.why + " | ";
    check("Clang's: the signature from its line", got, "void take(int) : no known conversion from 'int *' to 'int' for 1st argument | void take(int, int) : requires 2 arguments, but 1 was provided | ");
}

static void fixits() {
    BuildFix f;
    const bool ok = parse_fixit("fix-it:\"fx.cpp\":{6:1-6:1}:\"#include <string>\\n\"", &f);
    check("a fix-it", std::to_string(ok) + " " + f.path + " " + std::to_string(f.l0) + ":" + std::to_string(f.c0) + "-" +
                          std::to_string(f.l1) + ":" + std::to_string(f.c1) + " [" + f.text + "]",
          "1 fx.cpp 6:1-6:1 [#include <string>\n]");
    const bool ok2 = parse_fixit("fix-it:\"a \\\"b\\\".c\":{1:2-1:5}:\"x\\\\y\\101\"", &f);
    check("escapes", std::to_string(ok2) + " " + f.path + " [" + f.text + "]", "1 a \"b\".c [x\\yA]");
    check("not one", std::to_string(parse_fixit("fix-it:\"a.c\":{1:2}:\"x\"", &f)), "0");
}

static void commands() {
    check("compile only", joined(compile_only_command({"/usr/bin/c++", "-DX=1", "-Iinc", "-MD", "-MT", "obj.o", "-MF", "obj.o.d", "-o", "CMakeFiles/a.dir/a.cpp.o", "-c", "/p/a.cpp"}, {"-fdiagnostics-parseable-fixits"})),
          "/usr/bin/c++ -DX=1 -Iinc -c /p/a.cpp -fdiagnostics-parseable-fixits -o /dev/null");
    check("one with no -c given it", joined(compile_only_command({"cc", "-O2", "a.c"})), "cc -c -O2 a.c -o /dev/null");
    // (Make's and Bear's: the object last, or an option after the file.)
    check("flags after an object named last", joined(with_flags({"cc", "-c", "foo.c", "-o", "foo.o"}, {"-DNAME=1", "-DB"})), "cc -c foo.c -o foo.o -DNAME=1 -DB");
    check("and before a --", joined(with_flags({"cc", "-c", "-o", "foo.o", "--", "foo.c"}, {"-DNAME=1"})), "cc -c -o foo.o -DNAME=1 -- foo.c");
    check("compile only, an option and its value after the file", joined(compile_only_command({"cc", "-c", "foo.c", "-I", "inc", "-o", "foo.o"}, {"-DB"})), "cc -c foo.c -I inc -DB -o /dev/null");
    check("a header's from a source's", joined(header_command({"c++", "-Iinc", "-c", "/p/src/a.cpp", "-o", "a.o"}, "/p/src/a.cpp", "/p/inc/a.hpp")), "c++ -Iinc -x c++-header /p/inc/a.hpp");
    check("a C source's", joined(header_command({"cc", "-c", "a.c"}, "/p/a.c", "/p/a.h")), "cc -x c-header /p/a.h");
    check("include folders", joined(include_dirs({"c++", "-I", "inc", "-isystem/opt/x", "-iquote", "q", "-I/abs"}, "/p")), "/p/q /p/inc /abs /opt/x");
    check("a command as a line", command_line({"c++", "-DNAME=\"a b\"", "a.cpp"}), "c++ '-DNAME=\"a b\"' a.cpp");
}

static void includes() {
    std::string got;
    for (const IncludeLine& i : include_lines("#include <vector>\n  #  include \"a/b.h\" // x\n/* #include \"no.h\"\n*/\n#import <Foundation/Foundation.h>\n#define X <y>\n#include_next <z.h>\n"))
        got += (i.angled ? "<" : "\"") + i.name + "@" + std::to_string(i.line) + " ";
    check("include lines", got, "<vector@0 \"a/b.h@1 <Foundation/Foundation.h@4 <z.h@6 ");
    got.clear();
    for (const IncludeLine& i : include_lines("// all of src/*.cpp\n#include \"a.h\"\nconst char* s = \"/*\";\n#include \"b.h\"\nchar q = '\"'; /* x */ /* y\n#include \"no.h\"\n*/ #include \"c.h\" /* z */\n#include \"d.h\"\n"))
        got += i.name + "@" + std::to_string(i.line) + " ";
    check("include lines after a /* that starts no comment", got, "a.h@1 b.h@3 c.h@6 d.h@7 ");
}

// Lines given one after another, those that end in a comment marked.
static std::string blanked(std::vector<std::string> lines, bool vhdl = false) {
    std::string out;
    bool inside = false;
    for (std::string& l : lines) {
        blank_block_comments(&l, &inside, vhdl);
        out += l + (inside ? "+|" : "|");
    }
    return out;
}

static void comments() {
    check("comments blanked", blanked({"a /* b */ c /* d", "e", "f */ g"}), "a         c     +| +|     g|");
    check("not a comment's start", blanked({"a; // src/*", "s = \"/*\"; b", "s = \"\\\"/*\"; b", "c = '\"'; /*"}), "a; // src/*|s = \"/*\"; b|s = \"\\\"/*\"; b|c = '\"';   +|");
    check("a number's quote", blanked({"x = 8'hff; /* y */", "n = 1'000; /* y */"}), "x = 8'hff;        |n = 1'000;        |");
    check("/*/ is a start only", blanked({"/*/ a", "*/ b"}), "     +|   b|");
    check("VHDL", blanked({"a <= b; -- src/*", "c <= \"\\\"; /* d */", "e // f /* g"}, true), "a <= b; -- src/*|c <= \"\\\";        |e // f     +|");
}

static void macros() {
    const auto defs = read_defines("#define SQUARE(x) ((x) * (x))\n#define TWICE(x) (2 * SQUARE(x))\n#define N 3\n#define STR(a) #a\n#define CAT(a, b) a ## b\n#define LOG(fmt, ...) printf(fmt, __VA_ARGS__)\n#define LONG(a) \\\n  (a + 1)\n");
    check("definitions read", std::to_string(defs.size()) + " " + defs.at("LONG").body, "7 (a + 1)");
    bool changed = false;
    std::string s = "TWICE(N + 1)";
    s = expand_once(s, defs, &changed);
    check("one step", s + " " + std::to_string(changed), "(2 * SQUARE(N + 1)) 1");
    s = expand_once(s, defs, &changed);
    check("two", s, "(2 * ((N + 1) * (N + 1)))");
    s = expand_once(s, defs, &changed);
    check("three", s, "(2 * ((3 + 1) * (3 + 1)))");
    expand_once(s, defs, &changed);
    check("then nothing", std::to_string(changed), "0");
    check("# and ##", expand_once("STR(a \"b\") CAT(x, 1)", defs, &changed), "\"a \\\"b\\\"\" x1");
    check("variadic", expand_once("LOG(\"%d %d\", 1, 2)", defs, &changed), "printf(\"%d %d\", 1, 2)");
    check("a name in a string is not one", expand_once("\"N\" N2 N", defs, &changed), "\"N\" N2 3");
    std::string name;
    size_t b = 0, e = 0;
    const std::string line = "  int v = TWICE(f(1, 2)) + 1;";
    const bool at = macro_call_at(line, 12, &name, &b, &e);
    check("the call at the cursor", std::to_string(at) + " " + name + " " + line.substr(b, e - b), "1 TWICE TWICE(f(1, 2))");
    const std::string parted = "TWICE(1'000, u8'(', 0xff'ff) + 1";
    (void)macro_call_at(parted, 0, &name, &b, &e);
    check("a number's digits parted by '", parted.substr(b, e - b), "TWICE(1'000, u8'(', 0xff'ff)");
    const std::map<std::string, MacroDef> two = read_defines("#define ADD(a, b) (a + b + 1'000 + b)\n");
    check("and in what a macro is given, and its body", expand_once("1'0 ADD(1'000, x) ADD('a', 2)", two, &changed), "1'0 (1'000 + x + 1'000 + x) ('a' + 2 + 1'000 + 2)");
}

static const char* kLayout = R"(
*** Dumping AST Record Layout
         0 | struct In
         0 |   char x
         4 |   int y
           | [sizeof=8, align=4]

*** Dumping AST Record Layout
         0 | struct S
         0 |   char a
         4 |   int b
         8 |   char c
        12 |   struct In in
        12 |     char x
        16 |     int y
    20:0-2 |   unsigned int f1
    20:3-7 |   unsigned int f2
        24 |   double d
           | [sizeof=32, align=8]

*** Dumping AST Record Layout
         0 | struct Base
         0 |   (Base vtable pointer)
         8 |   int k
           | [sizeof=16, dsize=12, align=8,
           |  nvsize=12, nvalign=8]

*** Dumping AST Record Layout
         0 | struct E (empty)
           | [sizeof=1, dsize=1, align=1,
           |  nvsize=1, nvalign=1]

*** Dumping AST Record Layout
         0 | struct D
         0 |   struct Base (primary base)
         0 |     (Base vtable pointer)
         8 |     int k
         0 |   struct E (base) (empty)
        12 |   char c
        16 |   double d
        24 |   _Bool f
        25 |   char[3] buf
        32 |   int * p
           | [sizeof=40, dsize=40, align=8,
           |  nvsize=40, nvalign=8]
)";

static std::string rows_of(const RecordLayout& r) {
    std::string out = r.kind + " " + r.name + " " + std::to_string(r.size) + "/" + std::to_string(r.align) + ":";
    for (const LayoutRow& x : r.rows) {
        if (x.depth) continue;
        out += " " + std::to_string(x.offset) + (x.padding ? "+" + std::to_string(x.size) + " hole" : (x.bit_from >= 0 ? "." + std::to_string(x.bit_from) : "") + "+" + std::to_string(x.size) + " " + x.name);
    }
    return out + " pad " + std::to_string(r.padding());
}

static void layouts() {
    const std::vector<RecordLayout> l = read_record_layouts(kLayout);
    check("records", std::to_string(l.size()), "5");
    if (l.size() < 5) return;
    check("a C struct's holes", rows_of(l[1]), "struct S 32/8: 0+1 a 1+3 hole 4+4 b 8+1 c 9+3 hole 12+8 in 20.0+0 f1 20.3+0 f2 21+3 hole 24+8 d pad 9");
    check("a class with bases (one in the other's tail)", rows_of(l[4]), "struct D 40/8: 0+12  0+0  12+1 c 13+3 hole 16+8 d 24+1 f 25+3 buf 28+4 hole 32+8 p pad 7");
    check("an empty one's name", l[3].name, "E");
    const std::vector<RecordLayout> probe = read_record_layouts(
        "*** Dumping AST Record Layout\n         0 | struct __blit_layout_of0\n         0 |   typeof(const double) __blit_v\n           | [sizeof=8, dsize=8, align=8,\n           |  nvsize=8, nvalign=8]\n");
    const std::vector<RecordLayout> pointers = read_record_layouts(
        "*** Dumping AST Record Layout\n         0 | struct P\n         0 |   char (*)[4] a\n         8 |   int (&)[9] b\n        16 |   void (*[2])(int) c\n        32 |   char (*(*)[3])[4] d\n        40 |   char[3] e\n           | [sizeof=48, dsize=43, align=8,\n           |  nvsize=43, nvalign=8]\n");
    check("pointers and references to arrays", pointers.empty() ? std::string("none") : rows_of(pointers[0]), "struct P 48/8: 0+8 a 8+8 b 16+16 c 32+8 d 40+3 e 43+5 hole pad 5");
    check("a probe's type as written (typeof)", probe.empty() ? std::string("none") : rows_of(probe[0]), "struct __blit_layout_of0 8/8: 0+8 __blit_v pad 0");
}

static void cmake() {
    const auto cache = read_cmake_cache("# comment\n//Build type\nCMAKE_BUILD_TYPE:STRING=Debug\n//No help, variable specified on the command line.\nWITH_X:BOOL=ON\nCMAKE_CXX_COMPILER-ADVANCED:INTERNAL=1\n//CXX compiler\nCMAKE_CXX_COMPILER:FILEPATH=/usr/bin/c++\nCMAKE_HOME_DIRECTORY:INTERNAL=/p\n");
    std::string got;
    for (const CacheEntry& e : cache) got += e.name + "=" + e.value + ":" + e.type + (e.advanced ? " adv" : "") + (e.internal ? " int" : "") + " (" + e.help + ") | ";
    check("the cache", got, "CMAKE_BUILD_TYPE=Debug:STRING (Build type) | WITH_X=ON:BOOL (No help, variable specified on the command line.) | CMAKE_CXX_COMPILER=/usr/bin/c++:FILEPATH adv (CXX compiler) | CMAKE_HOME_DIRECTORY=/p:INTERNAL int () | ");
    std::string text = "A:BOOL=ON\r\nB:STRING=x\n";
    check("a value set", std::to_string(cmake_cache_set(&text, "B", "y z")) + text, "1A:BOOL=ON\r\nB:STRING=y z\n");
    GenexContext c;
    c.config = "Debug";
    c.platform = "Linux";
    c.property = [](std::string_view t, std::string_view p) -> std::optional<std::string> {
        if (t == "app" && p == "CXX_STANDARD") return std::string("20");
        return std::nullopt;
    };
    bool complete = true;
    const std::string flags = eval_genex("-O$<IF:$<CONFIG:Debug,RelWithDebInfo>,0,2> $<$<CONFIG:Release>:-DNDEBUG>$<$<BOOL:ON>:-g>", c, &complete);
    check("$<CONFIG>", flags + " " + std::to_string(complete), "-O0 -g 1");
    check("properties and strings", eval_genex("$<TARGET_PROPERTY:app,CXX_STANDARD> $<UPPER_CASE:$<PLATFORM_ID>> $<STREQUAL:a,a>$<AND:1,$<NOT:0>>", c, &complete), "20 LINUX 11");
    complete = true;
    const std::string file = eval_genex("$<TARGET_FILE:app>/x", c, &complete);
    check("what it cannot: left, and said", file + " " + std::to_string(complete), "$<TARGET_FILE:app>/x 0");
    check("a variable at the cursor", cmake_variable_at("  set(X ${PROJECT_SOURCE_DIR}/a)", 14) + " " + cmake_variable_at("if(WITH_X)", 5), "PROJECT_SOURCE_DIR WITH_X");
    std::string lists = "project(p)\nadd_executable(app\n    src/main.cpp\n    src/util.cpp\n)\nadd_library(core STATIC core.cpp) # one line\nadd_library(fmt::fmt ALIAS fmt)\n";
    std::string why;
    bool added = cmake_add_source(&lists, "app", "src/new.cpp", &why);
    check("on a line of its own", std::to_string(added) + "\n" + lists,
          "1\nproject(p)\nadd_executable(app\n    src/main.cpp\n    src/util.cpp\n    src/new.cpp\n)\nadd_library(core STATIC core.cpp) # one line\nadd_library(fmt::fmt ALIAS fmt)\n");
    added = cmake_add_source(&lists, "core", "extra.cpp", &why);
    check("on its line", std::to_string(added) + " " + lists.substr(lists.find("add_library(core"), lists.find("\n", lists.find("add_library(core")) - lists.find("add_library(core")), "1 add_library(core STATIC core.cpp extra.cpp) # one line");
    added = cmake_add_source(&lists, "core", "extra.cpp", &why);
    check("twice: said", std::to_string(added) + " " + why, "0 extra.cpp is already one of core's sources");
    added = cmake_add_source(&lists, "fmt::fmt", "x.cpp", &why);
    check("an alias", std::to_string(added) + " " + why, "0 fmt::fmt is an alias: it has no sources of its own");
    added = cmake_add_source(&lists, "nope", "x.cpp", &why);
    check("none", std::to_string(added) + " " + why, "0 No add_executable, add_library or target_sources for nope in this CMakeLists.txt");
    std::string away = "#[[ add_executable(app old.cpp)\n add_executable(app older.cpp) ]]\n#[=[ ]] ( ]=] add_executable(app main.cpp #[[ ) ]] [[a b.cpp]])\n";
    added = cmake_add_source(&away, "app", "new.cpp", &why);
    check("not in a bracket comment", std::to_string(added) + " " + away, "1 #[[ add_executable(app old.cpp)\n add_executable(app older.cpp) ]]\n#[=[ ]] ( ]=] add_executable(app main.cpp #[[ ) ]] [[a b.cpp]] new.cpp)\n");
    for (std::string open : {"add_executable(app \"main.cpp)\n", "add_executable(app main.cpp\n", "add_executable(app\n  main.cpp\n  #[[ x )"}) {
        const std::string was = open;
        added = cmake_add_source(&open, "app", "new.cpp", &why);
        check("a call with no end: said, and left", std::to_string(added) + " " + why + (open == was ? "" : " changed"), "0 The add_executable of app in this CMakeLists.txt has no closing parenthesis");
    }
    std::string ts = "add_executable(app main.cpp)\ntarget_sources(app PRIVATE\n  a.cpp\n  b.cpp)\n";
    added = cmake_add_source(&ts, "app", "c.cpp", &why);
    const auto targets = [](std::string_view s) {
        std::string all;
        for (const std::string& t : cmake_targets(s)) all += (all.empty() ? "" : " ") + t;
        return all;
    };
    check("the targets: programs first, none imported or in a comment",
          targets("project(p)\nadd_library(core core.c)\nadd_library(x::y ALIAS core)\nadd_library(h INTERFACE)\n# add_executable(no a.c)\nadd_executable(${PROJECT_NAME} main.c)\ntarget_sources(${PROJECT_NAME} PRIVATE b.c)\n"),
          "${PROJECT_NAME} core");
    check("CubeMX's, Zephyr's, ESP-IDF's component's",
          targets("add_executable(${CMAKE_PROJECT_NAME})\n") + "|" + targets("find_package(Zephyr)\nproject(z)\ntarget_sources(app PRIVATE src/main.c)\n") + "|" + targets("idf_component_register(SRCS \"main.c\"\n  INCLUDE_DIRS \".\")\n"),
          "${CMAKE_PROJECT_NAME}|app|${COMPONENT_LIB}");
    check("none: a function's, a loop's, a variable from elsewhere, an ESP-IDF project's",
          targets("function(tool name)\n  add_executable(${name} ${name}.c)\nendfunction()\nforeach(t a b)\n  add_executable(${t} ${t}.c)\nendforeach()\nadd_executable(${FROM_ELSEWHERE} m.c)\ninclude($ENV{IDF_PATH}/tools/cmake/project.cmake)\n"), "");
    check("a variable set here", targets("set(EXE blinky)\nadd_executable(${EXE} m.c)\n"), "${EXE}");
    const auto program = [](std::string_view s) {
        std::string project;
        const std::string exe = cmake_program(s, &project);
        return project + "|" + exe;
    };
    check("the program built: the project's name in it", program("project(demo LANGUAGES CXX)\nadd_executable(${PROJECT_NAME} main.cpp)\n"), "demo|demo");
    check("a name with a variable set here, quoted", program("cmake_minimum_required(VERSION 3.20)\nset(NAME \"tool\")\nproject(${NAME})\nadd_executable(\"${CMAKE_PROJECT_NAME}-cli\" WIN32 a.c)\n"), "tool|tool-cli");
    check("one not known here passed over, and what makes none", program("project(p)\n# add_executable(no a.c)\nadd_executable(${ELSEWHERE} a.c)\nadd_executable(x::y ALIAS z)\nadd_executable(real.bin a.c)\nadd_executable(second b.c)\n"), "p|real.bin");
    check("a library alone, and a loop's: none", program("add_library(l a.c)\nforeach(t a b)\nadd_executable(${t} a.c)\nendforeach()\n"), "|");
    check("target_sources, its ')' on the last line", std::to_string(added) + "\n" + ts, "1\nadd_executable(app main.cpp)\ntarget_sources(app PRIVATE\n  a.cpp\n  b.cpp\n  c.cpp\n)\n");
}

// A compile database's entry, and the options that only say what is written.
static void entries() {
    const auto words = [](const char* entry) {
        json::Doc doc;
        return doc.parse(entry) ? joined(db_entry_words(doc.root())) : std::string("not JSON");
    };
    check("its command, as sh reads it", words(R"({"directory":"/p","command":"cc -DP=\"a\\ b\" \"-DQ=\\\"x\\\"\" 'a b.c'"})"), "cc -DP=a\\ b -DQ=\"x\" a b.c");
    check("its arguments, as they are", words(R"({"directory":"/p","arguments":["cc","a\\b","\"c\""]})"), "cc a\\b \"c\"");
    check("a Windows folder's: backslashes stay", words(R"({"directory":"C:\\p","command":"C:\\bin\\cl.exe /c \"C:\\a b\\x.c\" -DS=\\\"y\\\""})"), "C:\\bin\\cl.exe /c C:\\a b\\x.c -DS=\"y\"");
    check("what is written taken out", joined(without_outputs({"cc", "-O2", "-MD", "-MF", "x.d", "-MTx.o", "-Wp,-MMD,y.d", "-fdiagnostics-color=always", "-c", "-o", "x.o", "-ofoo", "-Ma", "x.c"})), "cc -O2 -Ma x.c");
    check("-o at the very end", joined(without_outputs({"cc", "x.c", "-o"})), "cc x.c");
    const std::vector<std::string> w = {"cc", "-MF", "x.d", "-o", "x.o", "-MMD"};
    std::string got;
    for (size_t i = 0; i < w.size(); ++i) got += std::to_string(dependency_option(w, i)) + std::to_string(output_option(w, i)) + " ";
    check("how many words each has", got, "00 22 00 02 00 11 ");
}

static void tools() {
    CompilerCacheStats s = read_cache_stats("direct_cache_hit\t4\npreprocessed_cache_hit\t1\ncache_miss\t6\nfiles_in_cache\t9\n");
    check("ccache --print-stats", std::to_string(s.known) + " " + std::to_string(s.hits) + "/" + std::to_string(s.misses), "1 5/6");
    s = read_cache_stats("Cacheable calls:   10 / 12 (83.33%)\n  Hits:             4 / 10 (40.00%)\n    Direct:         4 /  4 (100.0%)\n  Misses:           6 / 10 (60.00%)\nLocal storage:\n  Hits:  9 / 9\n");
    check("ccache -s", std::to_string(s.hits) + "/" + std::to_string(s.misses), "4/6");
    s = read_cache_stats("Compile requests                     12\nCache hits                            7\nCache misses                          5\n");
    check("sccache", std::to_string(s.hits) + "/" + std::to_string(s.misses), "7/5");
    std::string got;
    for (const NmSymbol& n : read_nm_defined("libu.a:util.o:0000000000000000 T helper(int)\nlibu.a:util.o:                 U puts\nmain.o: 0000000000000010 0000000000000020 T main\n0000000000001000 D table\n"))
        got += n.file + "|" + n.kind + "|" + n.name + "|" + std::to_string(n.size) + " ";
    check("nm's defined symbols", got, "libu.a:util.o|T|helper(int)|0 main.o|T|main|32 |D|table|0 ");
    check("ld's undefined reference", undefined_symbol("undefined reference to `helper(int)'"), "helper(int)");
    check("lld's and Apple's", undefined_symbol("undefined symbol: helper(int)") + " " + undefined_symbol("undefined symbol: _helper (referenced from _main in a.o)"), "helper(int) helper");
}

// The record around the | in a text.
static std::string record_at(std::string text) {
    const size_t at = text.find('|');
    return enclosing_record(text.erase(at, 1), at);
}

static void records() {
    check("a struct's body", record_at("struct S { int a;| };"), "S");
    check("a class template: its name, not its parameter's", record_at("template <class T> class Vec {\n  T* p;|\n};"), "Vec");
    check("a parameter with a default, a pack, another kind of record", record_at("template <class T = int, class... Ts>\nstruct Vec { |"), "Vec");
    check("a template for a parameter", record_at("template <template <class> class C, class T> class Vec { |"), "Vec");
    check("a specialization", record_at("template <class T> struct Vec<T*> { |"), "Vec");
    check("bases that are templates of records", record_at("class D final : public Base<struct X> { |"), "D");
    check("attributes and an export macro", record_at("struct alignas(alignof(int)) [[nodiscard]] API S { |"), "S");
    check("GCC's attribute", record_at("struct __attribute__((packed)) S { |"), "S");
    check("a nested record defined outside", record_at("struct Outer::Inner { |"), "Inner");
    check("in a member function: the record it is in", record_at("struct S { struct R get(int n) { return |"), "S");
    check("in a function that gives one back: none", record_at("struct R get(int n) { return |"), "");
    check("a comment before the brace", record_at("struct S  // the class: ours\n{ |"), "S");
    check("past one that has ended", record_at("struct A { struct B { int x; }; int y;| };"), "A");
    check("an unnamed one: the one around it", record_at("struct A { union { int x;| }; };"), "A");
}

int main() {
    types();
    candidates();
    fixits();
    commands();
    entries();
    includes();
    comments();
    macros();
    layouts();
    records();
    cmake();
    tools();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("ok\n");
    return failed ? 1 : 0;
}
