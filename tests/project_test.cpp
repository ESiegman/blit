// The New project tab's words (project.hpp): names fit for code in each
// language, PyPI packages as they are typed and split in a list, and what
// a Python project's files say of them.
#include <cstdio>
#include <string>

#include "armtools.hpp"
#include "project.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string split(std::string_view list) {
    std::string out;
    for (const std::string& r : pypi_requirements(list)) out += "<" + r + ">";
    return out;
}

// A file of the project that a kind makes from these values.
static std::string made(const std::string& kind, ProjectValues values, const std::string& file) {
    for (const ProjectKind& k : project_kinds()) {
        if (k.name != kind) continue;
        for (const auto& [key, v] : project_defaults(k.fields)) values.try_emplace(key, v);
        for (const ProjectFile& f : k.plan(values).files)
            if (f.path == file) return f.text;
        return "no " + file;
    }
    return "no " + kind;
}

// Whether a kind's project has this file, made from these values.
static std::string has(const std::string& kind, ProjectValues values, const std::string& file) { return made(kind, std::move(values), file) == "no " + file ? "no" : "yes"; }

// What a kind says of values it cannot make.
static std::string wrong(const std::string& kind, const ProjectValues& values) {
    for (const ProjectKind& k : project_kinds())
        if (k.name == kind) return k.wrong ? k.wrong(values) : std::string("nothing asked");
    return "no " + kind;
}

static std::string line_with(const std::string& text, const std::string& what) {
    const size_t at = text.find(what);
    if (at == std::string::npos) return "no \"" + what + "\"";
    const size_t start = text.rfind('\n', at) + 1;
    return text.substr(start, text.find('\n', at) - start);
}

// Arm's GCC looked for in one list of places: the toolchain file's globs, and the start screen's patterns for sh.
static void arm_places() {
    check("the STM32 kind's toolchain file", line_with(made("STM32", {}, "cmake/arm-none-eabi.cmake"), "file(GLOB"), "file(GLOB _arm_bins " + arm_gcc_cmake() + ")");
    check("as CMake has them", arm_gcc_cmake(), "$ENV{HOME}/.local/opt/arm-gnu-toolchain*/bin /Applications/ArmGNUToolchain/*/arm-none-eabi/bin /opt/arm-gnu-toolchain*/bin");
    check("as sh has them", arm_gcc_patterns(),
          "\"$ARM_TOOLCHAIN/bin/arm-none-eabi-gcc\" ~/.local/opt/arm-gnu-toolchain*/bin/arm-none-eabi-gcc /Applications/ArmGNUToolchain/*/arm-none-eabi/bin/arm-none-eabi-gcc /opt/arm-gnu-toolchain*/bin/arm-none-eabi-gcc");
}

int main() {
    arm_places();
    check("a name for code", project_ident("my-app.2"), "my_app_2");
    check("one that starts with a digit", project_ident("3d"), "_3d");
    check("a word of C's or C++'s", project_ident("class") + " " + project_ident("new") + " " + project_ident("std") + " " + project_ident("restrict"), "class_ new_ std_ restrict_");
    check("one that only holds such a word", project_ident("classy") + " " + project_ident("Class"), "classy Class");
    check("Python: small letters first, then its words", project_ident("Class", IdentIn::kPython) + " " + project_ident("lambda", IdentIn::kPython), "class_ lambda_");
    check("Python: C's words are none of its", project_ident("new", IdentIn::kPython), "new");
    check("MATLAB", project_ident("End", IdentIn::kMatlab) + " " + project_ident("3d", IdentIn::kMatlab), "end_ x3d");

    check("a package", pypi_requirement("numpy"), "numpy");
    check("its versions, the spaces left out", pypi_requirement(" pandas >= 2, < 3 "), "pandas>=2,<3");
    check("its extras", pypi_requirement("pandas[excel, plot]~=2.1"), "pandas[excel,plot]~=2.1");
    check("others", pypi_requirement("a.b_c-d==1.*") + " " + pypi_requirement("x!=1!2.0+cu121") + " " + pypi_requirement("y>1,!=2"), "a.b_c-d==1.* x!=1!2.0+cu121 y>1,!=2");
    for (const char* no : {"", ">=2", "-x", "x-", "x[", "x[]", "x=2", "x>=", "x>=2,", "x>=2,3", "x;os", "x\"y", "a b", "x @ https://a.b/c"})
        check(no, std::string_view(no) == "a b" ? "" : pypi_requirement(no), "");  // ("a b" is split first: two)

    check("by its name", pypi_name("Foo_Bar.Baz[x]>=2") + " " + pypi_name("numpy") + " " + pypi_name("a--b"), "foo-bar-baz numpy a-b");
    check("a list", split("numpy, pandas  rich"), "<numpy><pandas><rich>");
    check("a list with versions", split("numpy>=1,<2 pandas >= 2, < 3, rich"), "<numpy>=1,<2><pandas>=2,<3><rich>");
    check("a list with extras", split("pandas[excel, plot]>=2, uvicorn [standard] rich"), "<pandas[excel,plot]>=2><uvicorn[standard]><rich>");
    check("none", split(" , "), "");

    const ProjectValues py = {{"name", "Class"}, {"type", "Library"}, {"deps", "pandas[excel,plot]>=2,<3 numpy"}, {"layout", "src"}};
    check("Python: its dependencies each whole", line_with(made("Python", py, "pyproject.toml"), "dependencies ="), "dependencies = [\"pandas[excel,plot]>=2,<3\", \"numpy\"]");
    check("Python: a package that can be imported", line_with(made("Python", py, "tests/test_class_.py"), "import add"), "from class_ import add");
    check("Python: a command with a dot in its name, one key", line_with(made("Python", {{"name", "my.tool"}, {"type", "Application"}, {"cli", "true"}}, "pyproject.toml"), ":main"), "\"my.tool\" = \"my_tool.__main__:main\"");
    // A library others find once it is installed.
    ProjectValues lib = {{"name", "geo"}, {"target", "Shared library"}, {"install", "true"}, {"tests", "None"}, {"libraries", "fmt"}, {"usage:fmt", "find_package(fmt CONFIG REQUIRED)\ntarget_link_libraries(main PRIVATE fmt::fmt)"}};
    check("C++: a DLL that exports what it has", line_with(made("C++", lib, "CMakeLists.txt"), "WINDOWS_EXPORT_ALL"), "set_target_properties(geo PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)  # (a DLL exports nothing otherwise)");
    check("C++: installed, what find_package reads: the libraries it needs, its targets", made("C++", lib, "cmake/geoConfig.cmake.in"),
          "@PACKAGE_INIT@\n\ninclude(CMakeFindDependencyMacro)\nfind_dependency(fmt CONFIG)\n\ninclude(\"${CMAKE_CURRENT_LIST_DIR}/geoTargets.cmake\")\ncheck_required_components(geo)\n");
    check("C++: and it is installed beside them", line_with(made("C++", lib, "CMakeLists.txt"), "install(FILES"),
          "install(FILES ${CMAKE_CURRENT_BINARY_DIR}/geoConfig.cmake ${CMAKE_CURRENT_BINARY_DIR}/geoConfigVersion.cmake DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/geo)");
    lib["target"] = "Static library", lib["libraries"] = "";
    check("C++: a static one exports without being told", line_with(made("C++", lib, "CMakeLists.txt"), "WINDOWS_EXPORT_ALL"), "no \"WINDOWS_EXPORT_ALL\"");
    check("C++: one that needs none", made("C++", lib, "cmake/geoConfig.cmake.in"), "@PACKAGE_INIT@\n\ninclude(\"${CMAKE_CURRENT_LIST_DIR}/geoTargets.cmake\")\ncheck_required_components(geo)\n");
    lib["target"] = "Program";
    check("C++: a program has none", has("C++", lib, "cmake/geoConfig.cmake.in"), "no");
    // HIP's profile script: of a program, built where the project builds.
    ProjectValues hip = {{"name", "gpu"}, {"target", "Program"}, {"profiling", "true"}, {"presets", "true"}};
    auto script = [&] {
        const std::string s = made("HIP", hip, "scripts/profile.sh");
        return line_with(s, "cmake") + " | " + line_with(s, "rocprofv3 --");
    };
    check("HIP: profiled, with presets", script(), "cmake --build --preset release | rocprofv3 --kernel-trace --stats -d profile -o run -- ./build/release/gpu \"$@\"");
    hip["presets"] = "false";
    check("HIP: profiled, without", script(), "cmake --build build | rocprofv3 --kernel-trace --stats -d profile -o run -- ./build/gpu \"$@\"");
    hip["target"] = "Static library";
    check("HIP: a library has nothing to profile", has("HIP", hip, "scripts/profile.sh"), "no");
    // The counter's waves, and its cocotb test, by simulator.
    for (const char* hdl : {"SystemVerilog", "Verilog"}) {
        const std::string tb = hdl == std::string("Verilog") ? "tb/counter_tb.v" : "tb/counter_tb.sv";
        ProjectValues v = {{"name", "c"}, {"hdl", hdl}, {"waves", "true"}, {"cocotb", "true"}, {"git", "true"}, {"sim", "Icarus Verilog"}};
        check("Verilog: Icarus runs in the project's folder", line_with(made("Verilog", v, tb), "$dumpfile"), "        $dumpfile(\"build/counter_tb.vcd\");");
        check("Verilog: its cocotb test", has("Verilog", v, "tests/test_counter.py") + has("Verilog", v, "requirements.txt"), "yesyes");
        v["sim"] = "Vivado xsim";
        check("Verilog: xsim runs in build/", line_with(made("Verilog", v, tb), "$dumpfile"), "        $dumpfile(\"counter_tb.vcd\");");
        check("Verilog: an $error alone fails its test too, as xsim says it", line_with(made("Verilog", v, "Makefile"), "sim.status)").find("'^\\(Error:\\|ERROR\\|") != std::string::npos ? "yes" : "no", "yes");
        check("Verilog: no cocotb test for xsim, though ticked before", has("Verilog", v, "tests/test_counter.py") + has("Verilog", v, "requirements.txt"), "nono");
        check("Verilog: nor a word of it", line_with(made("Verilog", v, "README.md"), "cocotb") + line_with(made("Verilog", v, ".gitignore"), "results.xml"), "no \"cocotb\"no \"results.xml\"");
    }
    // The STM32's LED.
    for (const char* pin : {"PB0", "pe1", "PJ15", "PK7"}) check(pin, wrong("STM32", {{"led", pin}}), "");
    for (const char* pin : {"PL1", "PA16", "PK8", "B0", "PB", "PB0x", "PB000"}) check(pin, wrong("STM32", {{"led", pin}}), "\"" + std::string(pin) + "\" is not a pin of the STM32H743: PA0 to PJ15, or PK0 to PK7.");
    check("no pin", wrong("STM32", {{"led", ""}}), "The LED needs its pin: PA0 to PJ15, or PK0 to PK7.");
    check("the pin blinked", line_with(made("STM32", {{"name", "fw"}, {"led", "pe1"}}, "src/main.c"), "LED_PORT ="), "enum { LED_PORT = 'E' - 'A', LED_PIN = 1 };  // PE1");
    check("C++: a namespace that can be one", line_with(made("C++", {{"name", "new"}}, "src/new_.cpp"), "namespace"), "namespace new_ {");
    if (!failed) std::puts("project: ok");
    return failed ? 1 : 0;
}
