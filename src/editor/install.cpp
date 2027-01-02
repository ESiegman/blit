#include "install.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include <unistd.h>

#include "amount.hpp"
#include "paths.hpp"
#include "shell.hpp"
#include "engine.hpp"
#include "espidf.hpp"
#include "matlab.hpp"
#include "missing.hpp"
#include "mltbx.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// A way to install a program: a manager and its packages ("{rocm}" in a
// name: ROCm's version there, as "10.1"; "{kernel}": the running kernel's,
// as uname -r says it). Only package managers: a program none of the
// machine's has is said so, and not fetched from anywhere else, but for one
// that no package manager has at all ("release": kReleases). The names
// were checked against each distribution's lists (repology.org, 2026-12):
// Arch, Debian 13, Ubuntu 24.04, Fedora 43, CentOS Stream 9 (yum, the same
// names as dnf), openSUSE Tumbleweed, Alpine, Homebrew and MacPorts. One the
// machine's lists don't have is passed over for the next way.
struct Way {
    const char* manager;  // "pacman", "apt", "dnf" (and yum), "zypper", "apk", "brew", "port", "uv", "npm", "venv" (blit's venv for a program's Python packages), "project" (the environment of the Python the key names: python_need) or "release"
    const char* packages; // space between several
};

struct Recipe {
    const char* key;            // the program; with other names it goes by after it ("pio platformio"): one row a program
    std::vector<Way> ways;      // tried in order: the first the machine has, whose packages are there
    // Whatever follows is written by its name (.about = "..."): given by its
    // place instead, it stops here and does not compile.
    struct ByName {
        explicit ByName() {}
    } by_name = ByName();
    const char* also = nullptr; // what it needs installed with it (another recipe's key)
    const char* title = nullptr;
    const char* about = nullptr;  // what it is and how big, for the managers that say no size
    const char* else_from = nullptr;  // where its makers have it, for a machine whose managers have not
};

// What its makers publish only as a file to download: that one version of
// it, checked against the SHA-256 written here before anything of it is
// used, unpacked into ~/.local/share/blit/NAME.
struct Release {
    const char* name;
    const char* url;     // a .tar.gz
    const char* sha256;
    const char* folder;  // the folder in it that is wanted
    const char* what;    // what and whose it is, how big
};
constexpr Release kReleases[] = {
    {"js-debug", "https://github.com/microsoft/vscode-js-debug/releases/download/v1.151.0/js-debug-dap-v1.151.0.tar.gz",
     "e106f4b93e28240a6d02587709c9b243b866f0fa4a2db3fc44d6e7f69bef27d4", "js-debug", "Microsoft's js-debug 1.151.0 (MIT, 1.3 MB)"},
};

// The package managers a machine is asked for.
constexpr const char* kManagers = "brew port pacman apt-get dnf yum zypper apk uv npm";

constexpr const char* kOssCad = "YosysHQ's OSS CAD Suite has it, for Linux and macOS (github.com/YosysHQ/oss-cad-suite-build)";

const std::vector<Recipe>& recipes() {
    static const std::vector<Recipe> r = {
        {"cmake", {{"pacman", "cmake"}, {"apt", "cmake"}, {"dnf", "cmake"}, {"zypper", "cmake"}, {"apk", "cmake"}, {"brew", "cmake"}, {"port", "cmake"}}},
        {"ctest", {{"pacman", "cmake"}, {"apt", "cmake"}, {"dnf", "cmake"}, {"zypper", "cmake"}, {"apk", "cmake"}, {"brew", "cmake"}, {"port", "cmake"}}},
        {"ninja", {{"pacman", "ninja"}, {"apt", "ninja-build"}, {"dnf", "ninja-build"}, {"zypper", "ninja"}, {"apk", "ninja-build ninja-is-really-ninja"}, {"brew", "ninja"}, {"port", "ninja"}}},
        {"meson", {{"pacman", "meson"}, {"apt", "meson"}, {"dnf", "meson"}, {"zypper", "meson"}, {"apk", "meson"}, {"brew", "meson"}, {"port", "meson"}, {"uv", "meson"}}},
        {"conan", {{"uv", "conan"}, {"dnf", "conan"}, {"brew", "conan"}}},
        {"make", {{"pacman", "make"}, {"apt", "make"}, {"dnf", "make"}, {"zypper", "make"}, {"apk", "make"}}},
        {"cc", {{"pacman", "gcc"}, {"apt", "build-essential"}, {"dnf", "gcc"}, {"zypper", "gcc"}, {"apk", "build-base"}}},
        {"gcc g++", {{"pacman", "gcc"}, {"apt", "g++"}, {"dnf", "gcc-c++"}, {"zypper", "gcc-c++"}, {"apk", "g++"}, {"brew", "gcc"}}},
        {"c++", {{"pacman", "gcc"}, {"apt", "g++"}, {"dnf", "gcc-c++"}, {"zypper", "gcc-c++"}, {"apk", "g++"}}},
        {"clang clang++", {{"pacman", "clang"}, {"apt", "clang"}, {"dnf", "clang"}, {"zypper", "clang"}, {"apk", "clang"}, {"brew", "llvm"}}},
        {"git", {{"pacman", "git"}, {"apt", "git"}, {"dnf", "git"}, {"zypper", "git"}, {"apk", "git"}, {"brew", "git"}, {"port", "git"}}},
        {"curl", {{"pacman", "curl"}, {"apt", "curl"}, {"dnf", "curl"}, {"zypper", "curl"}, {"apk", "curl"}, {"brew", "curl"}, {"port", "curl"}}},
        {"pkg-config", {{"pacman", "pkgconf"}, {"apt", "pkg-config"}, {"dnf", "pkgconf-pkg-config"}, {"zypper", "pkgconf-pkg-config"}, {"apk", "pkgconf"}, {"brew", "pkgconf"}, {"port", "pkgconf"}}},
        {"uv", {{"pacman", "uv"}, {"dnf", "uv"}, {"apk", "uv"}, {"brew", "uv"}, {"port", "uv"}}},
        {"python3", {{"pacman", "python"}, {"apt", "python3 python3-venv"}, {"dnf", "python3"}, {"zypper", "python3"}, {"apk", "python3"}, {"brew", "python"}}},
        {"pip3", {{"pacman", "python-pip"}, {"apt", "python3-pip"}, {"dnf", "python3-pip"}, {"zypper", "python3-pip"}, {"apk", "py3-pip"}, {"brew", "python"}}},
        {"go", {{"pacman", "go"}, {"apt", "golang-go"}, {"dnf", "golang"}, {"zypper", "go"}, {"apk", "go"}, {"brew", "go"}, {"port", "go"}}},
        {"java", {{"pacman", "jre-openjdk"}, {"apt", "default-jre"}, {"dnf", "java-25-openjdk"}, {"zypper", "java-25-openjdk"}, {"apk", "openjdk21-jre"}, {"brew", "openjdk"}}},
        {"lua", {{"pacman", "lua"}, {"apt", "lua5.4"}, {"dnf", "lua"}, {"zypper", "lua54"}, {"apk", "lua5.4"}, {"brew", "lua"}, {"port", "lua"}}},
        {"luajit", {{"pacman", "luajit"}, {"apt", "luajit"}, {"dnf", "luajit"}, {"apk", "luajit"}, {"brew", "luajit"}, {"port", "luajit"}}},
        {"nm", {{"pacman", "binutils"}, {"apt", "binutils"}, {"dnf", "binutils"}, {"zypper", "binutils"}, {"apk", "binutils"}}},
        {"bazel", {{"pacman", "bazel"}, {"apk", "bazel"}, {"brew", "bazel"}, {"port", "bazel"}}},
        {"spack", {{"zypper", "spack"}, {"brew", "spack"}}},
        {"synctex", {{"pacman", "texlive-bin"}, {"apt", "texlive-binaries"}, {"dnf", "texlive-synctex"}, {"brew", "texlive"}, {"port", "texlive-bin"}}},
        {"mpirun mpiexec", {{"pacman", "openmpi"}, {"apt", "openmpi-bin"}, {"apk", "openmpi"}, {"brew", "open-mpi"}}},
        {"mpicc", {{"pacman", "openmpi"}, {"apt", "libopenmpi-dev"}, {"apk", "openmpi-dev"}, {"brew", "open-mpi"}}},
        {"ngspice", {{"pacman", "ngspice"}, {"apt", "ngspice"}, {"dnf", "ngspice"}, {"zypper", "ngspice"}, {"apk", "ngspice"}, {"brew", "ngspice"}, {"port", "ngspice"}}},
        {"strace", {{"pacman", "strace"}, {"apt", "strace"}, {"dnf", "strace"}, {"zypper", "strace"}, {"apk", "strace"}, {"brew", "strace"}}},
        {"bpftrace", {{"pacman", "bpftrace"}, {"apt", "bpftrace"}, {"dnf", "bpftrace"}, {"zypper", "bpftrace"}, {"apk", "bpftrace"}}},
        {"mtools", {{"pacman", "mtools"}, {"apt", "mtools"}, {"dnf", "mtools"}, {"zypper", "mtools"}, {"apk", "mtools"}, {"brew", "mtools"}, {"port", "mtools"}}},
        {"psql", {{"pacman", "postgresql-libs"}, {"apt", "postgresql-client"}, {"dnf", "postgresql"}, {"zypper", "postgresql"}, {"apk", "postgresql-client"}, {"brew", "libpq"}, {"port", "postgresql18"}}},
        {"gdb", {{"pacman", "gdb"}, {"apt", "gdb"}, {"dnf", "gdb"}, {"zypper", "gdb"}, {"apk", "gdb"}, {"port", "gdb"}}},
        {"lldb", {{"pacman", "lldb"}, {"apt", "lldb"}, {"dnf", "lldb"}, {"zypper", "lldb"}, {"apk", "lldb"}, {"brew", "llvm"}}},
        {"lldb-dap", {{"pacman", "lldb"}, {"apt", "lldb"}, {"dnf", "lldb"}, {"zypper", "lldb"}, {"apk", "lldb"}, {"brew", "llvm"}}},
        {"llvm-objdump", {{"pacman", "llvm"}, {"apt", "llvm"}, {"dnf", "llvm"}, {"zypper", "llvm"}, {"apk", "llvm"}, {"brew", "llvm"}}},
        {"clang-format", {{"pacman", "clang"}, {"apt", "clang-format"}, {"dnf", "clang-tools-extra"}, {"zypper", "clang-tools"}, {"apk", "clang-extra-tools"}, {"brew", "clang-format"}}},
        {"clangd", {{"pacman", "clang"}, {"apt", "clangd"}, {"dnf", "clang-tools-extra"}, {"zypper", "clang-tools"}, {"apk", "clang-extra-tools"}, {"brew", "llvm"}}},
        {"cargo rustc", {{"pacman", "rust"}, {"apt", "cargo"}, {"dnf", "cargo"}, {"zypper", "cargo"}, {"apk", "cargo"}, {"brew", "rust"}, {"port", "cargo"}}},
        {"rust-analyzer", {{"pacman", "rust-analyzer"}, {"apt", "rust-analyzer"}, {"dnf", "rust-analyzer"}, {"apk", "rust-analyzer"}, {"brew", "rust-analyzer"}, {"port", "rust-analyzer"}}},
        {"cargo-nextest", {{"pacman", "cargo-nextest"}, {"apk", "cargo-nextest"}, {"brew", "cargo-nextest"}}},
        {"valgrind", {{"pacman", "valgrind"}, {"apt", "valgrind"}, {"dnf", "valgrind"}, {"zypper", "valgrind"}, {"apk", "valgrind"}, {"port", "valgrind"}}},
        {"heaptrack", {{"pacman", "heaptrack"}, {"apt", "heaptrack"}, {"dnf", "heaptrack"}, {"zypper", "heaptrack"}}},
        {"perf", {{"pacman", "perf"}, {"apt", "linux-perf"}, {"apt", "linux-tools-{kernel} linux-tools-common"}, {"dnf", "perf"}, {"zypper", "perf"}, {"apk", "perf"}}},
        {"hunspell", {{"pacman", "hunspell hunspell-en_us"}, {"apt", "hunspell hunspell-en-us"}, {"dnf", "hunspell hunspell-en-US"}, {"zypper", "hunspell myspell-en_US"},
                      {"apk", "hunspell hunspell-en"}, {"brew", "hunspell"}, {"port", "hunspell hunspell-en"}}},
        {"lua-language-server", {{"pacman", "lua-language-server"}, {"zypper", "lua-language-server"}, {"apk", "lua-language-server"}, {"brew", "lua-language-server"}, {"port", "lua-language-server"}}},
        {"marksman", {{"pacman", "marksman"}, {"brew", "marksman"}, {"port", "marksman"}}},
        {"taplo", {{"zypper", "taplo"}, {"apk", "taplo"}, {"brew", "taplo"}, {"port", "taplo"}}},
        {"yaml-language-server", {{"pacman", "yaml-language-server"}, {"apk", "yaml-language-server"}, {"brew", "yaml-language-server"}, {"port", "yaml-language-server"}}},
        {"bash-language-server", {{"pacman", "bash-language-server"}, {"brew", "bash-language-server"}, {"port", "bash-language-server"}}},
        // JavaScript and TypeScript: npm's own packages first (the newest;
        // a distribution's TypeScript can be older than its language server).
        {"node", {{"pacman", "nodejs"}, {"apt", "nodejs"}, {"dnf", "nodejs"}, {"zypper", "nodejs-default"}, {"apk", "nodejs"}, {"brew", "node"}}},
        {"npm", {{"pacman", "nodejs npm"}, {"apt", "nodejs npm"}, {"dnf", "nodejs npm"}, {"zypper", "nodejs-default npm-default"}, {"apk", "nodejs npm"}, {"brew", "node"}}},
        {"tsc", {{"npm", "typescript"}, {"brew", "typescript"}, {"pacman", "typescript"}}},
        {"vtsls", {{"npm", "@vtsls/language-server"}, {"brew", "vtsls"}}},
        {"quint", {{"npm", "@informalsystems/quint"}}},
        {"typescript-language-server", {{"npm", "typescript-language-server typescript@6"}}},
        {.key = "js-debug", .ways = {{"release", "js-debug"}}, .title = "js-debug, Node's debugger"},
        {"neocmakelsp", {{"zypper", "neocmakelsp"}, {"apk", "neocmakelsp"}, {"brew", "neocmakelsp"}, {"port", "neocmakelsp"}}},
        {"cmake-language-server", {{"uv", "cmake-language-server"}, {"brew", "cmake-language-server"}, {"port", "cmake-language-server"}}},
        {"pylsp", {{"uv", "python-lsp-server"}}},
        {"glsl_analyzer", {{"dnf", "glsl-analyzer"}}},
        {"basedpyright", {{"uv", "basedpyright"}, {"brew", "basedpyright"}}},
        {"basedpyright-langserver", {{"uv", "basedpyright"}, {"brew", "basedpyright"}}},
        {"pyright", {{"uv", "pyright"}, {"pacman", "pyright"}, {"brew", "pyright"}, {"port", "pyright"}}},
        {"pyright-langserver", {{"uv", "pyright"}, {"pacman", "pyright"}, {"brew", "pyright"}, {"port", "pyright"}}},
        {"ty", {{"uv", "ty"}, {"pacman", "ty"}, {"brew", "ty"}}},
        {"mypy", {{"uv", "mypy"}, {"pacman", "mypy"}, {"apt", "mypy"}, {"dnf", "python3-mypy"}, {"brew", "mypy"}}},
        {"ruff", {{"uv", "ruff"}, {"pacman", "ruff"}, {"dnf", "ruff"}, {"apk", "ruff"}, {"brew", "ruff"}}},
        {"esptool esptool.py espefuse espsecure", {{"uv", "esptool"}, {"pacman", "esptool"}, {"apt", "esptool"}, {"dnf", "esptool"}, {"apk", "esptool"}, {"brew", "esptool"}, {"port", "esptool"}}},
        // (Ubuntu's PlatformIO, 4.3.4, is too old for any Python it has: apt's is left out.)
        {.key = "arduino-cli", .ways = {{"pacman", "arduino-cli"}, {"brew", "arduino-cli"}, {"port", "arduino-cli"}, {"apt", "arduino-cli"}, {"apk", "arduino-cli"}}, .about = "about 10 MB; each board's core is fetched on its own"},
        {.key = "platformio pio", .ways = {{"uv", "platformio"}, {"pacman", "platformio-core"}, {"brew", "platformio"}, {"port", "platformio"}, {"apk", "platformio-core"}}, .title = "PlatformIO", .about = "0.4 MB and the packages it needs; it fetches each board's compiler itself, the first time it is built for"},
        {"mpremote", {{"uv", "mpremote"}, {"brew", "mpremote"}}},
        {"cppcheck", {{"pacman", "cppcheck"}, {"apt", "cppcheck"}, {"dnf", "cppcheck"}, {"zypper", "cppcheck"}, {"apk", "cppcheck"}, {"brew", "cppcheck"}, {"port", "cppcheck"}}},
        {"clang-tidy", {{"pacman", "clang"}, {"apt", "clang-tidy"}, {"dnf", "clang-tools-extra"}, {"zypper", "clang-tools"}, {"apk", "clang-extra-tools"}, {"brew", "llvm"}, {"uv", "clang-tidy"}}},
        {"semgrep", {{"uv", "semgrep"}, {"brew", "semgrep"}}},
        {"picotool", {{"apt", "picotool"}, {"zypper", "picotool"}, {"brew", "picotool"}}},
        {"openocd", {{"pacman", "openocd"}, {"apt", "openocd"}, {"dnf", "openocd"}, {"zypper", "openocd"}, {"apk", "openocd"}, {"brew", "open-ocd"}, {"port", "openocd"}}},
        {"probe-rs", {{"pacman", "probe-rs"}, {"brew", "probe-rs-tools"}}},
        {"dfu-util", {{"pacman", "dfu-util"}, {"apt", "dfu-util"}, {"dnf", "dfu-util"}, {"zypper", "dfu-util"}, {"apk", "dfu-util"}, {"brew", "dfu-util"}, {"port", "dfu-util"}}},
        {"avrdude", {{"pacman", "avrdude"}, {"apt", "avrdude"}, {"dnf", "avrdude"}, {"brew", "avrdude"}}},
        {"bossac", {{"apt", "bossa-cli"}, {"brew", "bossa"}}},
        {"teensy_loader_cli", {{"apt", "teensy-loader-cli"}, {"brew", "teensy_loader_cli"}}},
        {"mspdebug", {{"apt", "mspdebug"}, {"brew", "mspdebug"}}},
        {"simavr", {{"apt", "simavr"}}},
        {"west", {{"uv", "west"}, {"apt", "west"}}},
        {"arm-none-eabi-gcc", {{"pacman", "arm-none-eabi-gcc arm-none-eabi-newlib"}, {"apt", "gcc-arm-none-eabi"}, {"dnf", "arm-none-eabi-gcc-cs"}, {"apk", "gcc-arm-none-eabi"},
                               {"brew", "arm-none-eabi-gcc"}, {"port", "arm-none-eabi-gcc"}}},
        {"arm-none-eabi-g++", {{"pacman", "arm-none-eabi-gcc arm-none-eabi-newlib"}, {"apt", "gcc-arm-none-eabi"}, {"dnf", "arm-none-eabi-gcc-cs-c++"}, {"apk", "g++-arm-none-eabi"},
                               {"brew", "arm-none-eabi-gcc"}, {"port", "arm-none-eabi-gcc"}}},
        {"arm-none-eabi-gdb", {{"pacman", "arm-none-eabi-gdb"}, {"brew", "arm-none-eabi-gdb"}}},
        {"openFPGALoader", {{"pacman", "openfpgaloader"}, {"apt", "openfpgaloader"}, {"apk", "openfpgaloader"}, {"brew", "openfpgaloader"}}},
        {"yosys", {{"pacman", "yosys"}, {"apt", "yosys"}, {"dnf", "yosys"}, {"apk", "yosys"}, {"brew", "yosys"}}},
        // The open-source FPGA tools: place and route, and the bitstreams'
        // packers, a set for each maker's parts.
        {.key = "nextpnr-ice40", .ways = {{"apt", "nextpnr-ice40"}, {"apk", "nextpnr-ice40"}, {"brew", "nextpnr-ice40"}}, .else_from = kOssCad},
        {.key = "icepack", .ways = {{"apt", "fpga-icestorm"}, {"dnf", "icestorm"}, {"apk", "icestorm"}, {"brew", "icestorm"}}, .else_from = kOssCad},
        {.key = "iceprog", .ways = {{"apt", "fpga-icestorm"}, {"dnf", "icestorm"}, {"apk", "icestorm"}, {"brew", "icestorm"}}, .else_from = kOssCad},
        {.key = "nextpnr-ecp5", .ways = {{"apt", "nextpnr-ecp5"}, {"apk", "nextpnr-ecp5"}}, .else_from = kOssCad},
        {.key = "ecppack", .ways = {{"pacman", "prjtrellis"}, {"apt", "fpga-trellis"}, {"dnf", "trellis"}, {"apk", "prjtrellis"}, {"brew", "prjtrellis"}}, .else_from = kOssCad},
        {.key = "nextpnr-himbaechel", .ways = {{"apt", "nextpnr-himbaechel-gowin"}}, .else_from = kOssCad},
        {.key = "gowin_pack", .ways = {{"uv", "apycula"}, {"apt", "python3-apycula"}}, .else_from = kOssCad},
        {"tinyprog", {{"pacman", "tinyprog"}, {"uv", "tinyprog"}}},
        {"verilator", {{"pacman", "verilator"}, {"apt", "verilator"}, {"dnf", "verilator"}, {"zypper", "verilator"}, {"apk", "verilator"}, {"brew", "verilator"}, {"port", "verilator"}}},
        // SpinalHDL's build and its language server. (Veryl is in none of
        // these managers: its makers have verylup, or cargo install veryl.)
        {"sbt", {{"brew", "sbt"}}},
        {"mill", {{"brew", "mill"}}},
        {"metals", {{"brew", "metals"}}},
        // Profilers, fuzzers and the tools a command runs that it says are
        // missing (each its own toast's Install).
        {"py-spy", {{"uv", "py-spy"}, {"pacman", "py-spy"}, {"apk", "py-spy"}, {"brew", "py-spy"}}},
        {"coz", {{"apt", "coz-profiler"}}},
        {"afl-fuzz", {{"pacman", "afl++"}, {"apt", "afl++"}, {"dnf", "american-fuzzy-lop"}, {"brew", "afl++"}}},
        // The compilers of GPU code, and what reads it.
        {"glslc", {{"pacman", "shaderc"}, {"apt", "glslc"}, {"dnf", "glslc"}, {"zypper", "shaderc"}, {"apk", "shaderc"}, {"brew", "shaderc"}, {"port", "shaderc"}}},
        {"spirv-dis", {{"pacman", "spirv-tools"}, {"apt", "spirv-tools"}, {"dnf", "spirv-tools"}, {"zypper", "spirv-tools"}, {"apk", "spirv-tools"}, {"brew", "spirv-tools"}}},
        {"dxc", {{"pacman", "directx-shader-compiler"}, {"apt", "dxc"}}},
        {"slangc", {{"pacman", "shader-slang"}, {"apt", "slang-compiler"}}},
        {"naga", {{"brew", "naga-cli"}}},
        {"nvcc", {{"pacman", "cuda"}, {"apt", "nvidia-cuda-toolkit"}}},
        {"nvdisasm", {{"pacman", "cuda"}, {"apt", "nvidia-cuda-toolkit"}}},
        {"cuobjdump", {{"pacman", "cuda"}, {"apt", "nvidia-cuda-toolkit"}}},
        {"llvm-dis", {{"pacman", "llvm"}, {"apt", "llvm"}, {"dnf", "llvm"}, {"zypper", "llvm"}, {"apk", "llvm"}, {"brew", "llvm"}}},
        {"llvm-mca", {{"pacman", "llvm"}, {"apt", "llvm"}, {"dnf", "llvm"}, {"zypper", "llvm"}, {"apk", "llvm"}, {"brew", "llvm"}}},
        {"llvm-tblgen", {{"pacman", "llvm"}, {"apt", "llvm"}, {"dnf", "llvm-devel"}, {"zypper", "llvm-devel"}, {"brew", "llvm"}}},
        {"glslangValidator", {{"pacman", "glslang"}, {"apt", "glslang-tools"}, {"dnf", "glslang"}, {"zypper", "glslang-devel"}, {"apk", "glslang"}, {"brew", "glslang"}, {"port", "glslang"}}},
        {"spirv-cross", {{"pacman", "spirv-cross"}, {"apt", "spirv-cross"}, {"apk", "spirv-cross"}, {"brew", "spirv-cross"}, {"port", "spirv-cross"}}},
        {"qemu-system-arm", {{"pacman", "qemu-system-arm"}, {"apt", "qemu-system-arm"}, {"dnf", "qemu-system-arm"}, {"zypper", "qemu-arm"}, {"apk", "qemu-system-arm"}, {"brew", "qemu"}, {"port", "qemu"}}},
        {"pandoc", {{"pacman", "pandoc-cli"}, {"apt", "pandoc"}, {"dnf", "pandoc"}, {"apk", "pandoc-cli"}, {"brew", "pandoc"}, {"port", "pandoc"}}},
        {"asciidoctor", {{"pacman", "asciidoctor"}, {"apt", "asciidoctor"}, {"dnf", "rubygem-asciidoctor"}, {"brew", "asciidoctor"}}},
        {"ast-grep", {{"uv", "ast-grep-cli"}, {"pacman", "ast-grep"}, {"brew", "ast-grep"}}},
        {"actionlint", {{"pacman", "actionlint"}, {"apk", "actionlint"}, {"brew", "actionlint"}}},
        {"act", {{"brew", "act"}}},
        {"glab", {{"pacman", "glab"}, {"dnf", "glab"}, {"apk", "glab"}, {"brew", "glab"}}},
        {"imgtool", {{"uv", "imgtool"}}},
        {"fusesoc", {{"uv", "fusesoc"}}},
        {"candump", {{"pacman", "can-utils"}, {"apt", "can-utils"}, {"dnf", "can-utils"}, {"apk", "can-utils"}}},
        {"iverilog", {{"pacman", "iverilog"}, {"apt", "iverilog"}, {"dnf", "iverilog"}, {"zypper", "iverilog"}, {"apk", "iverilog"}, {"brew", "icarus-verilog"}, {"port", "iverilog"}}},
        // Python's, into the environment of the Python that runs them (its key
        // names it: python_need). One that works from anywhere has other ways
        // after it, for a project with no environment of its own.
        {"cython", {{"project", "cython"}, {"uv", "cython"}, {"pacman", "cython"}, {"apt", "cython3"}, {"dnf", "python3-cython"}, {"apk", "cython"}, {"brew", "cython"}}},
        {"pip-audit", {{"project", "pip-audit"}, {"uv", "pip-audit"}, {"brew", "pip-audit"}}},
        {"osv-scanner", {{"pacman", "osv-scanner"}, {"zypper", "osv-scanner"}, {"apk", "osv-scanner"}, {"brew", "osv-scanner"}, {"port", "osv-scanner"}}},
        {"mutmut", {{"project", "mutmut"}}},
        {"cocotb", {{"project", "cocotb"}}},
        {"python-can", {{"project", "python-can"}, {"apt", "python3-can"}}},
        {"spidev", {{"project", "spidev"}, {"apt", "python3-spidev"}}},
        {"pyftdi", {{"project", "pyftdi"}}},
        {.key = "pyvisa", .ways = {{"project", "pyvisa pyvisa-py"}, {"apt", "python3-pyvisa python3-pyvisa-py"}}, .title = "PyVISA"},
        {"memray", {{"project", "memray"}, {"uv", "memray"}}},
        {.key = "viztracer", .ways = {{"project", "viztracer"}}, .title = "VizTracer"},
        {"line_profiler", {{"project", "line_profiler"}}},
        {"vl-convert", {{"project", "vl-convert-python"}}},
        {"build", {{"project", "build"}}},
        {.key = "siliconcompiler", .ways = {{"project", "siliconcompiler"}, {"uv", "siliconcompiler"}}, .title = "SiliconCompiler"},
        {"labgrid-client", {{"uv", "labgrid"}}},
        {"jmp", {{"uv", "jumpstarter-cli"}}},
        // ROCm's: AMD's own repositories (apt, dnf, zypper) name them by
        // ROCm's version from 10 on (amdrocm-profiler10.1), as before by the tool.
        {"rocprofv3", {{"apt", "amdrocm-profiler-base{rocm}"}, {"apt", "rocprofiler-sdk"}, {"dnf", "amdrocm-profiler-base{rocm}"}, {"dnf", "rocprofiler-sdk"},
                       {"zypper", "amdrocm-profiler-base{rocm}"}, {"zypper", "rocprofiler-sdk"}, {"pacman", "rocprofiler-sdk"}}},
        {.key = "rocprof-compute", .ways = {{"apt", "amdrocm-profiler{rocm}"}, {"apt", "rocprofiler-compute"}, {"dnf", "amdrocm-profiler{rocm}"}, {"dnf", "rocprofiler-compute"},
                             {"zypper", "amdrocm-profiler{rocm}"}, {"zypper", "rocprofiler-compute"}}, .also = "rocprof-compute:python"},
        {.key = "rocprof-compute:python", .ways = {{"venv", "rocprof-compute"}}, .title = "rocprof-compute's Python packages"},
        // blit's PPK2 helper (appppk2.cpp): ppk2-api (GPL-2.0, run in the
        // helper's own process, never linked) and pyserial, pinned in the
        // requirements.txt blit writes beside the helper.
        {.key = "blit-ppk2:python", .ways = {{"venv", "blit-ppk2"}}, .title = "the PPK2 helper's Python packages"},
        // blit's BLE helper (appble.cpp): bleak (MIT), pinned likewise.
        {.key = "blit-ble:python", .ways = {{"venv", "blit-ble"}}, .title = "the BLE helper's Python package"},
    };
    return r;
}

// A key without the Python it is wanted in ("cython in /p/.venv/bin/python": "cython"), and that Python.
std::string_view without_python(std::string_view key) { return key.substr(0, key.find(kPythonNeedIn)); }
std::string_view python_of(std::string_view key) {
    const size_t at = key.find(kPythonNeedIn);
    return at == std::string_view::npos ? std::string_view() : key.substr(at + kPythonNeedIn.size());
}

const Recipe* recipe(std::string_view key) {
    key = without_python(key);
    for (const Recipe& r : recipes())
        for (const std::string_view name : str_words(r.key, " "))
            if (key == name) return &r;
    return nullptr;
}

std::vector<std::string> words(std::string_view s) { return str_owned(str_words(s, " ")); }

// Where installed programs are, which a PATH from a login may not have: the
// administrator's too, and ROCm's.
std::string install_path() {
    return "PATH=\"${PATH:-/usr/bin:/bin}:/usr/sbin:/sbin:/opt/rocm/bin\"; " + sh_path_with_installs();
}

// (its output and errors, as they came: `out`)
EngineSaid run_sh(const std::string& host, const std::string& script, const std::string& input, const std::function<void(std::string_view)>& on_line, const std::stop_token& stop,
                  u32 timeout_ms) {
    EngineSpec spec;
    spec.host = host;
    spec.argv = {"/bin/sh", "-c", script};
    spec.input = input;
    spec.timeout_ms = timeout_ms;
    return engine_say(std::move(spec), stop, {.together = true, .heard = [&](std::string_view line, Engine::Stream) {
        if (on_line) on_line(line);
    }});
}

std::string last_lines(const std::string& out, size_t n) {
    std::vector<std::string_view> lines;
    size_t at = 0;
    while (at < out.size()) {
        size_t end = out.find('\n', at);
        if (end == std::string::npos) end = out.size();
        if (end > at) lines.emplace_back(std::string_view(out).substr(at, end - at));
        at = end + 1;
    }
    std::string s;
    for (size_t i = lines.size() > n ? lines.size() - n : 0; i < lines.size(); ++i) s += (s.empty() ? "" : "\n") + std::string(lines[i]);
    return s;
}

std::string url_host(std::string_view url) {
    if (const size_t p = url.find("://"); p != std::string_view::npos) url.remove_prefix(p + 3);
    return std::string(url.substr(0, url.find('/')));
}

// What a way's step runs.
InstallStep step_of(const std::string& manager, const std::vector<std::string>& pkgs) {
    std::string list;
    for (const std::string& p : pkgs) list += " " + sh_quote(p);
    std::string shown;
    for (const std::string& p : pkgs) shown += " " + p;
    if (manager == "apt") return {"apt-get install" + shown, "export DEBIAN_FRONTEND=noninteractive; apt-get install -y" + list, true};
    if (manager == "pacman") return {"pacman -S" + shown, "pacman -S --needed --noconfirm" + list, true};
    if (manager == "dnf") return {"dnf install" + shown, "dnf install -y" + list, true};
    if (manager == "yum") return {"yum install" + shown, "yum install -y" + list, true};
    if (manager == "zypper") return {"zypper install" + shown, "zypper --non-interactive install" + list, true};
    if (manager == "apk") return {"apk add" + shown, "apk add" + list, true};
    if (manager == "port") return {"port install" + shown, "port -N install" + list, true};
    if (manager == "brew") return {"brew install" + shown, "brew install" + list, false};
    if (manager == "npm") return {"npm install -g" + shown, "npm install -g --no-fund --no-audit --prefix \"$HOME/.local\"" + list, false};  // (the user's own folder: npm's may be root's)
    std::string script;
    for (const std::string& p : pkgs) script += (script.empty() ? "" : " && ") + std::string("uv tool install ") + sh_quote(p);
    return {"uv tool install" + shown, script, false};  // (uv)
}

// blit's venv for a program's Python packages: its requirements.txt
// (beside it, in libexec, as ROCm puts it), into a venv made by uv with a
// Python its pins have wheels for, else by the newest python3.N there.
InstallStep venv_step(const std::string& program, const InstallHost& h) {
    const std::string v = install_venv(program);
    std::string s;
    if (program.starts_with("blit-")) {  // (blit's own helper: its requirements.txt where blit wrote it)
        s = "set -e; req=\"$HOME/.local/share/blit/" + program.substr(5) + "/requirements.txt\"; [ -f \"$req\" ] || { echo \"no $req\"; exit 1; }; echo \"Its packages: $req\"; ";
    } else {
        s = "set -e; p=$(command -v " + sh_quote(program) + ") || { echo " + sh_quote(program + " is not there to read its requirements.txt from") + "; exit 1; }; ";
        s += "d=$(dirname \"$(readlink -f \"$p\")\"); req=\"\"; ";
        s += "for f in \"$d/../libexec/rocprofiler-compute/requirements.txt\" \"$d/../libexec/" + program + "/requirements.txt\" \"$d/requirements.txt\"; do [ -f \"$f\" ] && { req=$f; break; }; done; ";
        s += "[ -n \"$req\" ] || { echo \"no requirements.txt beside $p\"; exit 1; }; echo \"Its packages: $req\"; ";
    }
    s += "v=" + v + "; ";
    if (h.has("uv")) {
        s += "uv venv --allow-existing --python 3.12 \"$v\"; uv pip install --python \"$v/bin/python\" -r \"$req\"";
    } else {
        s += "py=; for c in python3.13 python3.12 python3.11 python3.10 python3; do command -v $c >/dev/null 2>&1 && { py=$c; break; }; done; ";
        s += "[ -n \"$py\" ] || { echo 'no python3 there'; exit 1; }; \"$py\" -m venv \"$v\"; \"$v/bin/pip\" install -r \"$req\"";
    }
    return {"a venv of " + program + "'s requirements.txt", s, false};
}

// What a Python says of where it installs.
constexpr const char* kPythonAsk =
    "import importlib.util, os, sys, sysconfig\n"
    "print('blit-exe=' + sys.executable)\n"
    "print('blit-prefix=' + sys.prefix)\n"
    "if sys.prefix != getattr(sys, 'base_prefix', sys.prefix): print('blit-venv')\n"
    "if os.path.exists(os.path.join(sysconfig.get_path('stdlib'), 'EXTERNALLY-MANAGED')): print('blit-managed')\n"
    "if importlib.util.find_spec('pip'): print('blit-pip')\n";

InstallStep release_step(const Release& r) {
    std::string s = "set -e; d=\"$HOME/.local/share/blit/" + std::string(r.name) + "\"; mkdir -p \"${d%/*}\"; t=$(mktemp -d); trap 'rm -rf \"$t\"' EXIT; ";
    s += "curl -fsSL --retry 2 --connect-timeout 20 -o \"$t/it.tar.gz\" " + sh_quote(r.url) + "; ";
    s += "if command -v sha256sum >/dev/null 2>&1; then sum=$(sha256sum \"$t/it.tar.gz\"); else sum=$(shasum -a 256 \"$t/it.tar.gz\"); fi; ";
    s += "[ \"${sum%% *}\" = " + std::string(r.sha256) + " ] || { echo 'what came is not the file blit knows (its SHA-256 differs): not installed'; exit 1; }; ";
    s += "tar -xzf \"$t/it.tar.gz\" -C \"$t\"; rm -rf \"$d.new\"; mv \"$t/" + std::string(r.folder) + "\" \"$d.new\"; rm -rf \"$d\"; mv \"$d.new\" \"$d\"";
    return {"fetch " + std::string(r.url), s, false};
}

}  // namespace

bool InstallHost::has(std::string_view manager) const { return std::ranges::find(managers, manager) != managers.end(); }

InstallHost install_probe_read(std::string_view said) {
    InstallHost h;
    size_t at = 0;
    while (at < said.size()) {
        size_t end = said.find('\n', at);
        if (end == std::string_view::npos) end = said.size();
        const std::string_view line = said.substr(at, end - at);
        at = end + 1;
        const size_t eq = line.find('=');
        if (eq == std::string_view::npos) continue;
        const std::string_view k = line.substr(0, eq), v = line.substr(eq + 1);
        if (k == "os") h.os = v;
        else if (k == "id") h.id = v;
        else if (k == "like") h.like = v;
        else if (k == "name" && !v.empty() && v != "macOS ") h.name = v;
        else if (k == "root") h.root = v == "0";
        else if (k == "sudo") h.sudo = true;
        else if (k == "sudo_free") h.sudo_free = true;
        else if (k == "doas") h.doas = true;
        else if (k == "doas_free") h.doas_free = true;
        else if (k == "kernel") h.kernel = v;
        else if (k == "manager") h.managers.emplace_back(v == "apt-get" ? std::string_view("apt") : v);
        else if (k == "rocm" && h.rocm.empty()) h.rocm = v;
        else if (k == "pyvenv") h.pyvenv = true;
        else if (k == "home") h.home = v;
    }
    if (h.name.empty()) h.name = h.id.empty() ? h.os : h.id;
    return h;
}

bool install_probe(const std::string& host, InstallHost* out, std::string* why) {
    std::string s = install_path();
    s += "echo \"os=$(uname -s)\"; f=${BLIT_OS_RELEASE:-/etc/os-release}; ";
    s += "if [ -r \"$f\" ]; then ( . \"$f\"; echo \"id=$ID\"; echo \"like=$ID_LIKE\"; echo \"name=$PRETTY_NAME\" ); fi; ";
    s += "[ \"$(uname -s)\" = Darwin ] && echo \"name=macOS $(sw_vers -productVersion 2>/dev/null)\"; ";
    s += "echo \"root=$(id -u)\"; ";
    s += "if command -v sudo >/dev/null 2>&1; then echo sudo=1; sudo -n true 2>/dev/null && echo sudo_free=1; fi; ";
    s += "if command -v doas >/dev/null 2>&1; then echo doas=1; doas -n true 2>/dev/null && echo doas_free=1; fi; ";
    s += "for m in ${BLIT_INSTALL_MANAGERS:-" + std::string(kManagers) + "}; do command -v $m >/dev/null 2>&1 && echo \"manager=$m\"; done; ";  // (the tests: only their stand-ins)
    s += "echo \"kernel=$(uname -r)\"; ";
    s += "for v in /opt/rocm/.info/version /opt/rocm/core*/.info/version; do [ -r \"$v\" ] && echo \"rocm=$(head -n1 \"$v\")\"; done; ";
    s += "r=$(readlink -f /opt/rocm 2>/dev/null); case $r in */rocm-[0-9]*) echo \"rocm=${r##*/rocm-}\";; esac; ";
    s += "python3 -c 'import ensurepip, venv' >/dev/null 2>&1 && echo pyvenv=1; ";
    s += "echo \"home=$HOME\"; true";
    const EngineSaid r = run_sh(host, s, "", nullptr, {}, 30'000);
    if (r.exit.code != 0) {
        if (why) *why = !r.exit.error.empty() ? r.exit.error : "cannot ask " + machine_name(host) + " what it installs with" + (r.out.empty() ? "" : ": " + last_lines(r.out, 2));
        return false;
    }
    *out = install_probe_read(r.out);
    return true;
}

// A MATLAB product ("matlab:Robotics System Toolbox"): added to the MATLAB
// here by MathWorks' installer, mpm (mltbx.hpp).
// ESP-IDF, or its tools ("esp-idf:esp32s3"): Espressif's own (espidf.hpp).
bool install_known(std::string_view key) { return recipe(key) != nullptr || key.starts_with("esp-idf:") || (key.starts_with("matlab:") && key.size() > 7); }

std::string install_title(std::string_view key) {
    if (key.starts_with("matlab:")) return std::string(key.substr(7));
    if (IdfWanted w; idf_wanted(key, &w)) return idf_title(w);
    const Recipe* r = recipe(key);
    return r && r->title && without_python(key) == str_words(r->key, " ")[0] ? std::string(r->title) : std::string(without_python(key));
}

std::vector<std::string> install_names() {
    std::vector<std::string> out;
    for (const Recipe& r : recipes())
        for (const std::string_view name : str_words(r.key, " ")) out.emplace_back(name);
    return out;
}

bool install_ways(std::string_view key, const InstallHost& h) {
    if (!recipe(key)) return install_known(key);
    return std::ranges::any_of(recipe(key)->ways, [&](const Way& w) {
        const std::string_view m = w.manager;
        if (m == "venv" || m == "release") return true;
        if (m == "project") return !python_of(key).empty();
        return h.has(m) || (m == "dnf" && h.has("yum")) || (m == "npm" && key != "npm" && install_ways("npm", h));
    });
}

std::vector<std::string> install_managers_here() {
    const char* only = std::getenv("BLIT_INSTALL_MANAGERS");  // (the tests: only their stand-ins)
    std::vector<std::string> out;
    for (const std::string_view m : str_words(only ? only : kManagers, " "))
        if (!program_on_path(m, path_with_installs()).empty()) out.emplace_back(m == "apt-get" ? std::string_view("apt") : m);
    return out;
}

bool InstallPlan::root() const {
    return std::ranges::any_of(steps, [](const InstallStep& s) { return s.root; });
}

// ESP-IDF for a chip, or the tools of one that is there: Espressif's release
// and its own idf_tools.py, with a Python of the machine's (its package
// manager's, where there is none new enough, nor uv to have one).
static InstallPlan idf_plan(const std::string& host, const InstallHost& h, const std::string& key, const IdfWanted& w) {
    InstallPlan p;
    p.key = key, p.host = host, p.title = idf_title(w);
    if (h.os != "Linux" && h.os != "Darwin") return p.why = "blit installs ESP-IDF on Linux and macOS only (" + machine_name(host) + " is " + h.name + ")", p;
    const EngineSaid said = run_sh(host, install_path() + idf_ask_script(w), "", nullptr, {}, 30'000);
    if (said.exit.code != 0) return p.why = !said.exit.error.empty() ? said.exit.error : "cannot ask " + machine_name(host) + " what it has", p;
    const IdfAsked a = idf_asked(said.out);
    if (!a.python && !h.has("uv")) {
        InstallPlan py = install_plan(host, h, "python3");
        if (!py.ok()) return p.why = "ESP-IDF needs Python 3.10 or newer: " + py.why, p;
        p.froms = std::move(py.froms), p.steps = std::move(py.steps);
    }
    u64 bytes = 0;
    if (w.path.empty()) {
        p.froms.push_back(std::string(kIdfRelease) + " from " + url_host(kIdfUrl) + ", into ~/esp");
        p.steps.push_back({std::string("fetch ") + kIdfUrl, idf_fetch_script(), false});
        bytes = idf_release_tools_bytes(w.target);
    } else {
        bytes = idf_tools_bytes(a.json, h.os, a.arch, w.target, a.have);
    }
    const std::string packages = "its Python packages (about 60 MB)";
    if (w.path.empty() || bytes || a.json.empty() || !a.cmake || !a.ninja) {  // (else every tool is there: the Python packages alone)
        std::string tools = "its tools for " + idf_chip_words(w.target);
        if (bytes) tools += " (" + std::string(w.path.empty() ? "about " : "") + size_text(bytes) + ")";
        if (!a.cmake || !a.ninja) tools += std::string(", ") + (a.cmake ? "Ninja" : a.ninja ? "CMake (up to 80 MB)" : "CMake and Ninja (up to 80 MB)");
        p.froms.push_back(tools + " and " + packages + " from Espressif and PyPI" + (w.path.empty() ? "; unpacked, some GB on disk" : ""));
    } else {
        p.froms.push_back(packages + " from Espressif and PyPI");
    }
    const u64 all = (w.path.empty() ? kIdfBytes : 0) + bytes + (a.cmake ? 0 : 80'000'000) + 60'000'000;
    p.total = "about " + size_text(all, 0);
    p.steps.push_back({"idf_tools.py install --targets=" + (w.target.empty() ? std::string("all") : w.target) + ", install-python-env", idf_tools_script(w), false});
    p.programs.push_back("idf.py");
    return p;
}

// A Python package into the environment of the Python its key names, by that
// one's own pip, else by uv. False where it takes none, *why: it is not
// known, does not run, or is the system's own, which only the system's
// package manager installs into (PEP 668).
static bool project_plan(const InstallHost& h, const std::string& key, const std::vector<std::string>& packages, InstallPlan* p, std::string* why) {
    const std::string python(python_of(key));
    if (python.empty()) return *why = p->title + " goes into the Python environment of the project, and the project has none that blit knows", false;
    const EngineSaid said = run_sh(p->host, install_path() + sh_quote(python) + " -c " + sh_quote(kPythonAsk), "", nullptr, {}, 30'000);
    std::string exe, prefix;
    bool venv = false, managed = false, pip = false;
    for (const std::string_view line : str_words(said.out, "\n")) {
        if (line.starts_with("blit-exe=")) exe = line.substr(9);
        else if (line.starts_with("blit-prefix=")) prefix = line.substr(12);
        else if (line == "blit-venv") venv = true;
        else if (line == "blit-managed") managed = true;
        else if (line == "blit-pip") pip = true;
    }
    if (said.exit.code != 0 || exe.empty()) return *why = python + " could not say what it installs into" + (said.out.empty() ? std::string() : ": " + last_lines(said.out, 1)), false;
    if (managed && !venv)
        return *why = exe + " is the system's own Python, which takes packages from the system's package manager only: give the project an environment of its own (python3 -m venv .venv), then try again", false;
    if (!pip && !h.has("uv")) return *why = exe + " has no pip, and there is no uv on " + machine_name(p->host), false;
    std::string list, shown;
    for (const std::string& k : packages) list += " " + sh_quote(k), shown += (shown.empty() ? "" : " ") + k;
    if (!h.home.empty() && prefix.starts_with(h.home + "/")) prefix.replace(0, h.home.size(), "~");
    p->froms.push_back("PyPI's " + shown + ", into " + (venv ? "the project's environment, " : "") + prefix);
    if (pip) p->steps.push_back({"python -m pip install " + shown, sh_quote(exe) + " -m pip install --disable-pip-version-check" + list, false});
    else p->steps.push_back({"uv pip install " + shown, "uv pip install --python " + sh_quote(exe) + list, false});
    p->programs.push_back(p->key);
    return true;
}

InstallPlan install_plan(const std::string& host, const InstallHost& h, const std::string& key) {
    if (IdfWanted w; idf_wanted(key, &w)) return idf_plan(host, h, key, w);
    InstallPlan p;
    p.key = key, p.host = host, p.title = install_title(key);
    if (key.starts_with("matlab:")) {  // (a MATLAB product: into the MATLAB blit runs, by mpm)
        const std::string root = matlab_root();
        if (!host.empty()) return p.why = p.title + ": blit adds MATLAB's products to the MATLAB on this machine only", p;
        if (root.empty()) return p.why = p.title + ": no MATLAB found here to add it to", p;
        std::string release;
        for (const MatlabInstall& m : matlab_installs(std::getenv("PATH") ? std::getenv("PATH") : "", home_dir()))
            if (m.root == root) release = m.release;
        if (!release.starts_with("R20")) return p.why = p.title + ": which release " + root + " is was not found (its folder is named by it, as R2025b)", p;
        const bool writable = ::access(root.c_str(), W_OK) == 0;
        p.steps.push_back({"mpm install --release=" + release + " --products " + mpm_product(p.title), mpm_install_script(release, root, {p.title}), !writable});
        p.froms.push_back(mpm_product(p.title) + " for MATLAB " + release + " from MathWorks (mpm, into " + root + "; your license must include it)");
        return p;
    }
    const Recipe* r = recipe(key);
    if (!r) return p.why = "blit knows no way to install " + p.title, p;
    const std::string mm = h.rocm.substr(0, h.rocm.find('.', h.rocm.find('.') + 1));  // ("10.1.0": "10.1")

    const std::string other = r->else_from ? std::string(". ") + r->else_from : std::string();
    // The ways this machine has, their packages named.
    struct Cand {
        std::string manager;
        std::vector<std::string> pkgs;
    };
    std::vector<Cand> cands;
    std::string no_python;  // (why the Python it is for takes no package)
    for (const Way& w : r->ways) {
        const std::string m = w.manager;
        if (m == "venv") {
            if (!h.has("uv") && !h.pyvenv) {  // (Debian's python3 makes none without python3-venv)
                if (!h.has("apt")) return p.why = "neither uv nor a python3 that makes venvs is on " + machine_name(host), p;
                p.steps.push_back(step_of("apt", {"python3-venv"}));
                p.froms.push_back("python3-venv from its apt lists");
            }
            p.steps.push_back(venv_step(w.packages, h));
            const std::string what = std::string_view(w.packages) == "blit-ppk2" ? std::string("ppk2-api 0.9.2 (GPL-2.0, 16 KB) and pyserial 3.5 (91 KB) from PyPI")
                                     : std::string_view(w.packages) == "blit-ble" ? std::string("bleak 3.1.0 (MIT, 176 KB) and what it needs on this system (pyobjc on macOS, dbus-fast on Linux) from PyPI")
                                                                                : std::string("the packages of ") + w.packages + "'s requirements.txt from PyPI";
            p.froms.push_back(what + (h.has("uv") ? ", into a venv with uv's Python 3.12" : ", into a venv") + " (~/.local/share/blit/venvs/" + w.packages + ")");
            p.programs.push_back(w.packages);
            return p;
        }
        if (m == "project") {
            if (project_plan(h, key, words(w.packages), &p, &no_python)) return p;
            continue;
        }
        if (m == "release") {
            for (const Release& rel : kReleases)
                if (std::string_view(rel.name) == w.packages) {
                    p.steps.push_back(release_step(rel));
                    p.froms.push_back(std::string(rel.what) + " from " + url_host(rel.url) + ", into ~/.local/share/blit/" + rel.name);
                }
            p.programs.push_back(key);
            return p;
        }
        // (yum, where there is no dnf: the same packages, by their names)
        const std::string mgr = m == "dnf" && !h.has("dnf") && h.has("yum") ? std::string("yum") : m;
        if (!h.has(mgr)) continue;
        std::string pk = w.packages;
        if (const size_t at = pk.find("{rocm}"); at != std::string::npos) {
            if (mm.empty()) continue;
            pk.replace(at, 6, mm);
        }
        if (const size_t at = pk.find("{kernel}"); at != std::string::npos) {
            if (h.kernel.empty()) continue;
            pk.replace(at, 8, h.kernel);
        }
        cands.push_back({mgr, words(pk)});
    }
    if (cands.empty())
        for (const Way& w : r->ways) {  // (npm's, and no npm there: npm first, where a package manager has it)
            if (std::string_view(w.manager) != "npm") continue;
            InstallPlan first = install_plan(host, h, "npm");
            if (!first.why.empty()) break;
            first.key = p.key, first.title = p.title, first.programs = {key};
            first.steps.push_back(step_of("npm", words(w.packages)));
            first.froms.push_back(std::string(w.packages) + " from npm");
            return first;
        }
    if (cands.empty()) {  // (none of the package managers that have it is there: said, and nothing is installed)
        std::string ms;
        for (const Way& w : r->ways)
            if (std::string_view(w.manager) != "venv" && std::string_view(w.manager) != "project" && ms.find(w.manager) == std::string::npos) ms += (ms.empty() ? "" : ", ") + std::string(w.manager);
        if (ms.empty() && !no_python.empty()) return p.why = no_python, p;
        p.why = "blit knows no way to install " + p.title + " on " + machine_name(host) + " (" + h.name + "): it has none of " + ms + ", the package managers that have it" + other + (no_python.empty() ? "" : ". " + no_python);
        return p;
    }

    // Each one asked about there, all at once: "i size from" for those
    // found, nothing for the rest.
    // (In English: the fields are found by their names.)
    std::string s = install_path() + "LC_ALL=C; export LC_ALL; ";
    for (size_t i = 0; i < cands.size(); ++i) {
        const Cand& c = cands[i];
        std::string all = "ok=1; size=; from=; ";
        for (const std::string& pkg : c.pkgs) {
            const std::string q = sh_quote(pkg);
            if (c.manager == "apt")
                all += "z=$(apt-cache show --no-all-versions -- " + q + " 2>/dev/null | sed -n 's/^Size: //p' | head -n1); [ -n \"$z\" ] || ok=; "
                       "[ -n \"$from\" ] || from=$(apt-cache policy -- " + q + " 2>/dev/null | awk '/^ +[0-9-]+ +[a-z]+:\\/\\// {print $2; exit}'); ";
            else if (c.manager == "pacman")
                all += "o=$(pacman -Si -- " + q + " 2>/dev/null) || ok=; size=\"$size $(printf '%s\\n' \"$o\" | sed -n 's/^Download Size *: //p' | head -n1 | tr ' ' _)\"; "
                       "[ -n \"$from\" ] || from=$(printf '%s\\n' \"$o\" | sed -n 's/^Repository *: //p' | head -n1); ";
            else if (c.manager == "dnf" || c.manager == "yum")
                all += "o=$(" + c.manager + " info -q " + q + " 2>/dev/null) && [ -n \"$o\" ] || ok=; size=\"$size $(printf '%s\\n' \"$o\" | sed -n 's/^Size *: //p' | head -n1 | tr ' ' _)\"; "
                       "[ -n \"$from\" ] || from=$(printf '%s\\n' \"$o\" | sed -n 's/^\\(Repository\\|From repo\\) *: //p' | head -n1); ";
            else if (c.manager == "zypper")
                all += "o=$(zypper --non-interactive --quiet info -- " + q + " 2>/dev/null); printf '%s\\n' \"$o\" | grep -q '^Name *:' || ok=; "
                       "size=\"$size $(printf '%s\\n' \"$o\" | sed -n 's/^Installed Size *: //p' | head -n1 | tr ' ' _)\"; "
                       "[ -n \"$from\" ] || from=$(printf '%s\\n' \"$o\" | sed -n 's/^Repository *: //p' | head -n1); ";
            else if (c.manager == "apk")
                all += "[ -n \"$(apk search -e -- " + q + " 2>/dev/null)\" ] || ok=; from=\"Alpine's lists\"; ";
            else if (c.manager == "port")
                all += "port -q info --name -- " + q + " >/dev/null 2>&1 || ok=; from=MacPorts; ";
            else if (c.manager == "brew")
                all += "brew info --formula -- " + q + " >/dev/null 2>&1 || ok=; from=Homebrew; ";
            else
                all += c.manager == "npm" ? "from=npm; " : "from=PyPI; ";
        }
        if (c.manager == "apt") {  // (what apt would fetch, its dependencies with it: bytes, and how many)
            std::string list;
            for (const std::string& pkg : c.pkgs) list += " " + sh_quote(pkg);
            all += "[ -n \"$ok\" ] && size=$(apt-get --print-uris -qq install" + list + " 2>/dev/null | awk '{s+=$3; n++} END {print s\"_\"n}'); ";
        }
        s += "( " + all + "[ -n \"$ok\" ] && echo \"" + std::to_string(i) + "|$from|$size\" ); ";
    }
    s += "true";
    const EngineSaid ran = run_sh(host, s, "", nullptr, {}, 120'000);
    if (ran.exit.code != 0 && ran.out.empty()) {
        p.why = !ran.exit.error.empty() ? ran.exit.error : "cannot ask " + machine_name(host) + "'s package lists";
        return p;
    }
    size_t found = cands.size();
    std::string from, sizes;
    size_t at = 0;
    while (at < ran.out.size()) {
        size_t end = ran.out.find('\n', at);
        if (end == std::string::npos) end = ran.out.size();
        const std::string line = ran.out.substr(at, end - at);
        at = end + 1;
        const size_t b1 = line.find('|'), b2 = b1 == std::string::npos ? b1 : line.find('|', b1 + 1);
        if (b2 == std::string::npos) continue;
        const size_t i = std::strtoul(line.c_str(), nullptr, 10);
        if (i >= found) continue;
        found = i, from = line.substr(b1 + 1, b2 - b1 - 1), sizes = line.substr(b2 + 1);
    }
    if (found == cands.size()) {
        std::string tried;
        for (const Cand& c : cands) {
            std::string pk;
            for (const std::string& w : c.pkgs) pk += (pk.empty() ? "" : " ") + w;
            tried += (tried.empty() ? "" : ", ") + c.manager + " " + pk;
        }
        p.why = "no package of " + p.title + " is in " + machine_name(host) + "'s lists (" + tried + ")" + other + (no_python.empty() ? "" : ". " + no_python);
        return p;
    }
    const Cand& c = cands[found];
    // Where it comes from and how much: apt's sizes are bytes, the others' as they print them.
    std::string size;
    if (c.manager == "apt") {
        const std::string t = words(sizes).empty() ? std::string() : words(sizes)[0];
        const double bytes = std::strtod(t.c_str(), nullptr);
        const long n = t.find('_') == std::string::npos ? 0 : std::strtol(t.c_str() + t.find('_') + 1, nullptr, 10);
        if (bytes > 0) size = size_text(static_cast<u64>(bytes)) + (n > static_cast<long>(c.pkgs.size()) ? ", " + std::to_string(n) + " packages with what they need" : "");
    } else {
        for (std::string w : words(sizes)) {
            std::ranges::replace(w, '_', ' ');
            size += (size.empty() ? "" : " + ") + w;
        }
    }
    if (c.manager == "apt") from = url_host(from);
    std::string pk;
    for (const std::string& w : c.pkgs) pk += (pk.empty() ? "" : " ") + w;
    p.froms.push_back(pk + (from.empty() ? "" : " from " + from) + (!size.empty() ? " (" + size + ")" : r->about ? " (" + std::string(r->about) + ")" : ""));
    p.steps.push_back(step_of(c.manager, c.pkgs));
    p.programs.push_back(key);
    if (r->also) {  // (what it needs with it: a venv of its packages, say)
        const InstallPlan more = install_plan(host, h, r->also);
        for (const std::string& f : more.froms) p.froms.push_back(f);
        for (const InstallStep& st : more.steps) p.steps.push_back(st);
    }
    return p;
}

// A step run as root by sudo or doas (`by`, its words). Neither can be sent
// a signal by who blit runs as, so a Stop would end the shell that started it
// and leave the package manager going: beside the step, a shell of root's
// looks each second whether that one is still there, and once it is not,
// ends the step's process group (blit starts each program in one of its own).
static std::string as_root(const std::string& by, const std::string& script) {
    return by + " /bin/sh -c " + sh_quote("( while kill -0 \"$1\"; do sleep 1; done; kill -TERM 0 ) </dev/null >/dev/null 2>&1 & w=$!; ( " + script + " ); r=$?; kill $w; exit $r") + " sh $$; exit $?";
}

std::string install_run(const InstallPlan& p, const InstallHost& h, const std::function<void(std::string_view)>& on_line, const std::function<std::optional<std::string>()>& ask,
                        std::stop_token stop) {
    // (The password not left lying in memory, however this ends.)
    struct Secret {
        std::optional<std::string> text;
        ~Secret() {
            if (text) wipe(*text);
        }
        static void wipe(std::string& s) {
            volatile char* w = s.data();
            for (size_t i = 0; i < s.size(); ++i) w[i] = 0;
        }
    } password;
    bool asked = false;
    for (const InstallStep& st : p.steps) {
        if (stop.stop_requested()) return "Stopped";
        if (on_line) on_line("$ " + st.what);
        std::string script = install_path() + st.script, input;
        if (st.root && !h.root) {
            if (!h.sudo && h.doas_free) {
                script = as_root("doas -n", script);
            } else if (!h.sudo) {
                return st.what + " needs root on " + machine_name(p.host) + ", and " +
                       (h.doas ? std::string("doas there asks for its password on a terminal, which blit cannot answer") : "sudo is not there");
            } else if (h.sudo_free) {
                script = as_root("sudo -n", script);
            } else {
                if (!asked) password.text = ask ? ask() : std::nullopt, asked = true;
                if (stop.stop_requested()) return "Stopped";
                if (!password.text) return "Called off: no password for sudo";
                script = as_root("LC_ALL=C sudo -k -S -p ''", script);  // (its own words in English: read below)
                input = *password.text + "\n";
            }
        }
        const EngineSaid r = run_sh(p.host, script, input, on_line, stop, 0);
        Secret::wipe(input);
        if (stop.stop_requested()) return "Stopped";
        if (r.exit.code != 0) {
            std::string said = last_lines(r.out, 3);
            if (said.find("incorrect password") != std::string::npos || said.find("Sorry, try again") != std::string::npos) said = "sudo: the password was not right";
            return st.what + " failed on " + machine_name(p.host) + (r.exit.error.empty() ? "" : ": " + r.exit.error) + (said.empty() ? "" : ": " + said);
        }
    }
    Engine::forget(p.host);  // (asked for again: there now)
    installed_note();
    return {};
}

}  // namespace blit
