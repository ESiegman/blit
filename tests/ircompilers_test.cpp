// The compilers in builds of your own (ircompilers.hpp's second half): what a
// folder of compiler.builds has, which of them a file is given for its
// target, and the command made one of theirs. The builds are folders of empty
// files, laid out as the real ones are, in this test's own temporary folder.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "ircompilers.hpp"

using namespace blit;
namespace fs = std::filesystem;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string root;

static void put(const std::string& name, const std::string& text = {}) {
    const fs::path at = fs::path(root) / name;
    fs::create_directories(at.parent_path());
    std::ofstream(at) << text;
}

// Words with the folder of the builds written @.
static std::string said(const std::vector<std::string>& words) {
    std::string all = options_line(words);
    for (size_t at; (at = all.find(root)) != std::string::npos;) all.replace(at, root.size(), "@");
    return all;
}

// What each compiler a file is given is called, the one that takes its own's place marked.
static std::string given(const OwnCompilers& own) {
    std::string out;
    for (const OwnCompiler& o : own.all) out += (out.empty() ? "" : ", ") + own.called(o.words[0]) + (o.first ? "*" : "");
    return out;
}

// This machine's architecture, as the target of a cross compiler is told from it.
#if defined(__aarch64__)
static const std::string kOther = "x86_64", kOtherBackend = "X86", kHere = "AArch64";
#else
static const std::string kOther = "aarch64", kOtherBackend = "AArch64", kHere = "X86";
#endif

static void builds_read() {
    for (const char* p : {"clang", "clang++", "llc", "llvm-mca", "opt"}) put(std::string("llvm/bin/") + p);
    put("llvm/CMakeCache.txt", "CMAKE_BUILD_TYPE:STRING=Release\nLLVM_TARGETS_TO_BUILD:STRING=" + kHere + ";RISCV\nLLVM_EXPERIMENTAL_TARGETS_TO_BUILD:STRING=\n");
    put("tools/build/bin/llvm-mca");  // (an LLVM without Clang)
    put("gcc/build/gcc/xgcc");
    put("gcc/build/gcc/xg++");
    put("gcc/build/gcc/Makefile", "srcdir = ../../source/gcc\nhost=x86_64-pc-linux-gnu\ntarget=x86_64-pc-linux-gnu\ntarget_noncanonical:=x86_64-pc-linux-gnu\n");
    fs::create_directories(root + "/gcc/build/x86_64-pc-linux-gnu/libstdc++-v3/include");
    put("cross/gcc/xgcc");
    put("cross/gcc/xg++");
    put("cross/gcc/Makefile", "host=x86_64-pc-linux-gnu\ntarget=riscv64-unknown-linux-gnu\ntarget_noncanonical:=riscv64-unknown-linux-gnu\n");
    put("gcc-15/bin/g++-15");
    fs::create_directories(root + "/nothing");

    const std::vector<CompilerBuild> b = compiler_builds({root + "/llvm/", "tools/build", "gcc/build", "cross", "gcc-15", "nothing", "absent", "llvm"}, root);
    std::string names, cxx;
    for (const CompilerBuild& one : b) names += one.name + (one.llvm ? " (LLVM)" : "") + "; ";
    check("each folder that is a build, once, by its name", names, "llvm (LLVM); tools/build (LLVM); gcc/build; cross; gcc-15; ");
    if (b.size() != 5) return;
    check("LLVM's compilers", said(b[0].cc) + ", " + said(b[0].cxx), "@/llvm/bin/clang, @/llvm/bin/clang++");
    check("what it makes code for", options_line(b[0].backends), kHere + " RISCV");
    check("an LLVM without Clang", said(b[1].cxx) + "|" + said({b[1].bin}), "|@/tools/build/bin");
    check("a GCC as it is built: where the rest of it is, and its library's headers", said(b[2].cxx),
          "@/gcc/build/gcc/xg++ -B@/gcc/build/gcc/ -nostdinc++ -isystem @/gcc/build/x86_64-pc-linux-gnu/libstdc++-v3/include/x86_64-pc-linux-gnu "
          "-isystem @/gcc/build/x86_64-pc-linux-gnu/libstdc++-v3/include -isystem @/gcc/source/libstdc++-v3/libsupc++");
    check("its C compiler", said(b[2].cc), "@/gcc/build/gcc/xgcc -B@/gcc/build/gcc/");
    check("and the target of a cross one", b[2].target + "|" + b[3].target, "|riscv64-unknown-linux-gnu");
    check("one installed", said(b[4].cxx) + "|" + said(b[4].cc), "@/gcc-15/bin/g++-15|");
    check("no folder worked in: only whole paths", std::to_string(compiler_builds({"llvm", root + "/llvm"}, "").size()), "1");
}

static void compilers_given() {
    const std::vector<CompilerBuild> both = compiler_builds({"llvm", "gcc/build", "cross"}, root), gcc = compiler_builds({"gcc/build", "llvm"}, root);
    check("this machine's: the first named takes the compiler's place, the next is there too", given(own_compilers(both, {"g++", "-O2", "a.cpp"})), "llvm's clang++*, gcc/build's g++");
    check("in the setting's order", given(own_compilers(gcc, {"clang++", "-O2", "a.cpp"})), "gcc/build's g++*, llvm's clang++");
    check("C's for C", given(own_compilers(gcc, {"cc", "-O2", "a.c"})), "gcc/build's gcc*, llvm's clang");
    const OwnCompilers cross = own_compilers(both, {"riscv64-linux-gnu-g++", "-O2", "a.cpp"});
    check("a cross GCC's file: the GCC built for its target, Clang for what only it makes", given(cross), "llvm's clang++, cross's g++*");
    check("Clang told the target", cross.all.empty() ? "" : said(cross.all[0].words), "@/llvm/bin/clang++ --target=riscv64-linux-gnu");
    check("the command as its build has it is kept", said(cross.was), "riscv64-linux-gnu-g++ -O2 a.cpp");
    check("none built for its target: its own compiler stays", given(own_compilers(compiler_builds({"llvm", "gcc/build"}, root), {"riscv64-linux-gnu-g++", "a.cpp"})), "llvm's clang++");
    check("a target the LLVM was not built for", given(own_compilers(both, {kOther + "-linux-gnu-g++", "a.cpp"})), "");
    check("another's driver: none", given(own_compilers(both, {"nvcc", "a.cu"})), "");
    check("but the programs beside them, always", own_compilers(both, {}).tool("llvm-mca") == root + "/llvm/bin/llvm-mca" ? "found" : "not found", "found");
    check("one no build has", own_compilers(both, {}).tool("mlir-opt"), "");
    check("every one, to choose from", given(every_own_compiler(both)), "llvm's clang++, llvm's clang, gcc/build's g++, gcc/build's gcc, cross's g++, cross's gcc");
    check("one on the PATH, by its name", own_compilers(both, {"g++"}).called("/usr/bin/g++"), "g++");
    check("a program, by its build", own_compilers(both, {"g++"}).called(root + "/llvm/bin/opt"), "llvm's opt");
}

static void commands_made() {
    const OwnCompiler clang{{"/b/bin/clang++"}, "b", true}, gcc{{"/g/xg++", "-B/g/"}, "g", false}, far{{"/b/bin/clang++", "--target=riscv64-linux-gnu"}, "b", true};
    check("of its kind: every option", options_line(own_command(clang, {"clang++", "-O2", "-Xclang", "-x1", "a.cpp"})), "/b/bin/clang++ -O2 -Xclang -x1 a.cpp");
    check("GCC's as well", options_line(own_command(gcc, {"g++-14", "-O2", "-fno-tree-sra", "a.cpp"})), "/g/xg++ -B/g/ -O2 -fno-tree-sra a.cpp");
    check("a build of it that is not installed", options_line(own_command(gcc, {"/other/xg++", "-fno-tree-sra", "a.cpp"})), "/g/xg++ -B/g/ -fno-tree-sra a.cpp");
    const std::string other = options_line(own_command(clang, {"g++", "-DX=1", "-Iinclude", "-std=c++20", "-fno-tree-sra", "a.cpp"}));
    check("of the other: those both take", other.find("-DX=1") != std::string::npos && other.find("-std=c++20") != std::string::npos && other.find("-fno-tree-sra") == std::string::npos ? "portable" : other, "portable");
    check("the target its command says is not said twice", options_line(own_command(far, {"clang++", "--target=riscv64-linux-gnu", "a.cpp"})), "/b/bin/clang++ --target=riscv64-linux-gnu a.cpp");
}

static void headings() {
    FileCompile c;
    c.own = own_compilers(compiler_builds({"llvm"}, root), {"g++", "a.cpp"});
    const std::string clang = root + "/llvm/bin/clang++";
    check("a compiler of your own", c.note(clang), "llvm's clang++");
    check("the file's own, no options: nothing to say", c.note("g++"), "");
    c.extra = {"-O3", "-DX=1"};
    check("and the options set", c.note(clang) + " | " + c.note("g++"), "llvm's clang++, -O3 -DX=1 | -O3 -DX=1");
}

int main() {
    const char* tmp = std::getenv("TMPDIR");
    root = (fs::canonical(tmp && *tmp ? tmp : "/tmp") / ("blit-ownbuilds-" + std::to_string(std::hash<std::string>{}(fs::current_path().string())))).string();
    fs::remove_all(root);
    fs::create_directories(root);
    builds_read();
    compilers_given();
    commands_made();
    headings();
    fs::remove_all(root);
    if (failed) return std::printf("%d checks failed\n", failed), 1;
    std::printf("ok\n");
    return 0;
}
