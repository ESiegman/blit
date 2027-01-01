#pragma once
// GCC and Clang as makers of IRs and syntax trees, for the adapters of what
// each writes (irgimple.cpp, irrtl.cpp and irgcctree.cpp; irllvm.cpp,
// irmlir.cpp and irclangast.cpp): which of a machine's compilers are one of
// them for a file's target, and GCC's names for its dumps. And the compilers
// in builds of your own (compiler.builds): what each folder has, and which of
// them compile a file, as ir.hpp's OwnCompilers. Only adapters and what asks
// for a file's compiler (appfilecompile.cpp) include this: the viewer knows no compiler.
#include <string>
#include <string_view>
#include <vector>

#include "ir.hpp"

namespace blit {

// Whether a compiler is GCC, by what its --version says.
bool is_gcc(std::string_view version);
// IrAdapter::compilers for each (ir.hpp).
std::vector<std::vector<std::string>> gcc_compilers(const std::vector<std::string>& command);
std::vector<std::vector<std::string>> clang_compilers(const std::vector<std::string>& command);
// Whether a file has the name GCC gives a pass's dump, by the kind of pass:
// sum.cpp.007t.gimple is a tree's ('t'), sum.cpp.274r.expand RTL's ('r').
bool gcc_dump_file(std::string_view name, char kind);

// ---------------------------------------------------------------- builds of your own

// What a build of LLVM or GCC has (or the folder one was installed in).
struct CompilerBuild {
    std::string dir;                     // its whole path
    std::string name;                    // what a heading calls it: its folder's name ("llvm"), a folder called a build with the one it is in ("gcc/build")
    bool llvm = false;                   // (else GCC)
    std::vector<std::string> cc, cxx;    // its C and C++ compilers, each with the options it takes to run from there (empty: not built)
    std::string bin;                     // where its other programs are ("": none)
    std::string target;                  // a GCC's, where it is not this machine's
    std::vector<std::string> backends;   // an LLVM's ("X86", "RISCV", "all"; none: it does not say)
};
// Each of the folders that is one, in their order; a relative folder is `root`'s. (Reads a few files: a worker's call, or a command's.)
std::vector<CompilerBuild> compiler_builds(const std::vector<std::string>& folders, const std::string& root);
// Those of them that compile for the target of a file's command, and which
// takes the place of its compiler: the first that is for the same target. A
// file that a cross GCC builds is not given to a Clang, which has not that
// compiler's headers, but it is there for what only Clang makes.
OwnCompilers own_compilers(const std::vector<CompilerBuild>& builds, const std::vector<std::string>& command);
// Every compiler they have, C++'s before C's, whatever it compiles for (to choose one by hand).
OwnCompilers every_own_compiler(const std::vector<CompilerBuild>& builds);
// A command made one of such a compiler: with all of its options where the
// two are of a kind, else those any compiler takes (portable_options).
std::vector<std::string> own_command(const OwnCompiler& own, const std::vector<std::string>& command);

}  // namespace blit
