// C++20 modules (cxxmodules.hpp): tests/cxxmodules is a project that
// clang 21 and CMake 4.2 build (an interface, its partition, an
// implementation unit, a module that imports it in its purview after a
// global module fragment, a main that imports both); its units read, the
// page, a compile database's sign of modules, clangd's version.
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "cxxmodules.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string slurp(const std::string& p) {
    std::ifstream f(p);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static std::string unit(const CxxUnit& u) {
    std::string s = (u.module.empty() ? std::string("-") : u.module) + (u.exported ? " (export)" : "");
    for (const auto& [m, line] : u.imports) s += " " + m + "@" + std::to_string(line);
    return s;
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/cxxmodules";
    std::vector<CxxUnit> units;
    for (const char* f : {"math.cppm", "math-ops.cppm", "math_impl.cpp", "text.cppm", "main.cpp"}) {
        CxxUnit u = cxx_module_unit(slurp(dir + "/src/" + f));
        u.path = "/p/src/" + std::string(f);
        units.push_back(std::move(u));
    }
    check("the interface, its partition imported", unit(units[0]), "math (export) math:ops@3");
    check("the partition", unit(units[1]), "math:ops (export)");
    check("the implementation unit", unit(units[2]), "math");
    check("after a global module fragment", unit(units[3]), "text (export) math@4");
    check("main: a commented import left out", unit(units[4]), "- text@1 math@2");
    check("header units and std", unit(cxx_module_unit("import <vector>;\nimport \"local.h\";\nexport import std;\nmodule;\nmodule :private;\n")), "- <vector>@1 \"local.h\"@2 std@3");
    check("a raw string's text is no import", unit(cxx_module_unit("export module a;\nauto s = R\"(\nimport x;\n\" /* )\";\nimport b;\n")), "a (export) b@5");
    check("a module's file", cxx_module_file(units, "math") + " " + cxx_module_file(units, "math:ops") + " [" + cxx_module_file(units, "nope") + "]", "/p/src/math.cppm /p/src/math-ops.cppm []");
    check("the extensions", std::string(cxx_module_ext("a.cppm") ? "y" : "n") + (cxx_module_ext("a.ixx") ? "y" : "n") + (cxx_module_ext("a.cpp") ? "y" : "n"), "yyn");
    const std::string md = cxx_modules_markdown(units, "/p");
    check("the page", md,
          "# C++ modules\n\n2 modules.\n\n## math\n\n- interface: [src/math.cppm](/p/src/math.cppm)\n- partition :ops: [src/math-ops.cppm](/p/src/math-ops.cppm)\n"
          "- implementation unit: [src/math\\_impl.cpp](/p/src/math_impl.cpp)\n\nImported by: [src/text.cppm:4](/p/src/text.cppm#L4), [src/main.cpp:2](/p/src/main.cpp#L2).\n\n"
          "## text\n\n- interface: [src/text.cppm](/p/src/text.cppm)\n\nImported by: [src/main.cpp:1](/p/src/main.cpp#L1).\n");
    std::vector<CxxUnit> loop = {cxx_module_unit("export module a;\nimport b;\n"), cxx_module_unit("export module b;\nimport a;\nimport c.d;\nimport std;\n")};
    loop[0].path = "/p/a.cppm", loop[1].path = "/p/b.cppm";
    const std::string lm = cxx_modules_markdown(loop, "/p");
    check("a cycle", lm.find("- a \xE2\x86\x92 b \xE2\x86\x92 a\n") != std::string::npos ? "yes" : lm, "yes");
    check("an import no unit declares", lm.find("- c.d at [b.cppm:3](/p/b.cppm#L3)") != std::string::npos ? "yes" : lm, "yes");
    check("import std said", lm.find("`import std;` needs C++23") != std::string::npos ? "yes" : lm, "yes");
    check("a compile database that builds modules (CMake's, clang's)", cxx_compdb_has_modules(R"({"command": "clang++ -std=c++20 @CMakeFiles/app.dir/src/main.cpp.o.modmap -o x"})") ? "yes" : "no", "yes");
    check("one that does not", cxx_compdb_has_modules(R"({"command": "c++ -c a.cpp", "file": "a.cpp"})") ? "yes" : "no", "no");
    check("clangd's version", std::to_string(clangd_major("Ubuntu clangd version 21.1.8 (6ubuntu1)\nFeatures: linux+grpc\n")) + " " + std::to_string(clangd_major("Homebrew clangd version 19.1.7\n")) + " " + std::to_string(clangd_major("nope")), "21 19 0");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("cxxmodules: all passed\n");
    return failed ? 1 : 0;
}
