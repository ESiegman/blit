// The install recipes (install.hpp): one row a program, the names it goes
// by, which ways are a machine's, and a Python package's key. Nothing is
// run or installed. (The plans and steps: tests/drive/install.py.)
#include <cstdio>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "install.hpp"
#include "missing.hpp"
#include "toolchains.hpp"

using namespace blit;

static int failures = 0;

static void check(std::string_view what, std::string_view got, std::string_view want) {
    if (got == want) return;
    ++failures;
    std::printf("FAIL %.*s\n  got:  %.*s\n  want: %.*s\n", static_cast<int>(what.size()), what.data(), static_cast<int>(got.size()), got.data(), static_cast<int>(want.size()), want.data());
}

static void check(std::string_view what, bool got) { check(what, got ? "true" : "false", "true"); }

int main() {
    // ---- one row a program: a second one would never be reached
    std::set<std::string> once;
    std::string twice;
    for (const std::string& name : install_names())
        if (!once.insert(name).second) twice += name + " ";
    check("no name in two rows", twice, "");
    check("the names are read", once.size() > 100);

    // ---- what was hidden by a doubled row
    InstallHost apt, pacman, brew, none;
    apt.managers = {"apt"}, pacman.managers = {"pacman"}, brew.managers = {"brew"};
    check("slangc from apt", install_ways("slangc", apt));
    check("slangc from pacman", install_ways("slangc", pacman));
    check("slangc not from Homebrew", !install_ways("slangc", brew));
    for (const char* name : {"pio", "platformio", "esptool", "esptool.py", "glslc", "dxc"}) check(name, install_known(name));
    check("PlatformIO by either name", install_ways("pio", brew) == install_ways("platformio", brew));

    // ---- Python's packages, in the Python that needs them
    check("the key", python_need("cocotb", "/p/.venv/bin/python"), "cocotb in /p/.venv/bin/python");
    check("no Python known", python_need("cocotb", ""), "cocotb");
    for (const char* name : {"cython", "mutmut", "pip-audit", "cocotb", "python-can"}) {
        const std::string key = python_need(name, "/p/.venv/bin/python");
        check(std::string(name) + " is known", install_known(key) && install_known(name));
        check(std::string(name) + "'s title is the word its message has", install_title(key), name);
        check(std::string(name) + " needs no package manager", install_ways(key, none));
        check(std::string(name) + "'s message", toast_says_missing(python_not_installed(name, "/p/.venv/bin/python", ""), install_title(key), ""));
    }
    check("mutmut with no Python of the project's", !install_ways("mutmut", apt));
    check("python-can from apt with none", install_ways("python-can", apt));

    // ---- what Python says of a module that is not there
    check("lacks it", python_lacks("Traceback\nModuleNotFoundError: No module named 'can'\n", "can"));
    check("lacks it, from -m", python_lacks("/usr/bin/python3: No module named can.logger\n", "can"));
    check("another", !python_lacks("ModuleNotFoundError: No module named 'canopen'\n", "can"));
    check("nothing said", !python_lacks("", "can"));

    // ---- what a program of blit's said is not there
    check("said", said_not_installed("valgrind is not installed (it runs on Linux)\n"), "valgrind");
    check("with its Python", said_not_installed("blit: line_profiler is not installed in /p/.venv/bin/python\r\n"), "line_profiler in /p/.venv/bin/python");
    check("the last one", said_not_installed("a is not installed\nmutmut is not installed\nexit\n"), "mutmut");
    check("about somewhere else", said_not_installed("x is not installed in the project's environment"), "");
    check("not a program", said_not_installed("'x' is not installed"), "");
    check("nothing", said_not_installed("all is well"), "");
    check("a message in its own words", toast_says_missing(python_not_installed("Cython", "", ""), "cython", ""));
    check("only that machine's", !toast_says_missing(not_installed("cython", "lab"), "cython", ""));

    // ---- a program of blit's run with the project's Python where that has the module
    check("none: the PATH's", python_argv({"python3", "-c", "x"}, "", "can").front(), "python3");
    const std::vector<std::string> run = python_argv({"python3", "-m", "can.logger"}, "/p/bin/python", "can");
    check("the project's, and what it is given", run.size() == 6 && run[0] == "/bin/sh" && run[3] == "/p/bin/python" && run[5] == "can.logger");

    // ---- the toolchains' names it has a way for
    std::string without;
    for (const ToolAsked& t : toolchain_tools())
        if (!install_known(t.name)) without += std::string(t.name) + " ";
    check("a way for every toolchain program", without, "");

    std::printf("%s: %d failure(s)\n", failures ? "FAILED" : "ok", failures);
    return failures ? 1 : 0;
}
