// The toolchains report (toolchains.hpp): versions read from what programs
// say, the pairs that disagree, PATH's faults and the programs and
// libraries its folders hide, a build folder's compilers; on folders of
// scripts made here.
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

#include "paths.hpp"
#include "scratch.hpp"
#include "toolchains.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static void check_has(const char* what, const std::string& text, const std::string& part) {
    if (text.find(part) != std::string::npos) return;
    std::printf("FAIL: %s\n    expected to find %s\n    in %s\n", what, part.c_str(), text.c_str());
    ++failed;
}

static std::string joined(const std::vector<std::string>& v) {
    std::string s;
    for (const std::string& x : v) s += (s.empty() ? "" : "|") + x;
    return s;
}

static void write(const std::string& path, const std::string& text, bool program) {
    if (FILE* f = std::fopen(path.c_str(), "w")) {
        std::fputs(text.c_str(), f);
        std::fclose(f);
    }
    ::chmod(path.c_str(), program ? 0755 : 0644);
}

static std::string shadows(const SearchPathSeen& s) {
    std::string out;
    for (const Shadowed& h : s.shadowed) out += (out.empty() ? "" : " ") + h.name + "=" + std::to_string(h.dirs.size());
    return out;
}

int main() {
    // ---- a search path's folders
    check("dirs", joined(search_path_dirs("/a::b:/c")), "/a||b|/c");
    check("dirs empty", joined(search_path_dirs("")), "");
    check("dirs trailing", joined(search_path_dirs("/a:")), "/a|");

    // ---- versions in what programs say
    check("apple clang", version_in("Apple clang version 17.0.0 (clang-1700.0.13.5)"), "17.0.0");
    check("gcc", version_in("g++-16 (Homebrew GCC 16.1.0) 16.1.0"), "16.1.0");
    check("ubuntu gcc", version_in("gcc (Ubuntu 13.2.0-23ubuntu4) 13.2.0"), "13.2.0");
    check("arm gcc", version_in("arm-none-eabi-gcc (Arm GNU Toolchain 12.3.Rel1 (Build arm-12.35)) 12.3.1 20230626"), "12.3.1");
    check("a release before its version", version_in("clang 12.3.Rel1 (x) 12.3.1"), "12.3.1");
    check("nothing but a bracket's", version_in("tool (built from 4.5.6)"), "4.5.6");
    check("python", version_in("Python 3.12.4"), "3.12.4");
    check("go", version_in("go version go1.23.1 darwin/arm64"), "1.23.1");
    check("node", version_in("v22.3.0"), "22.3.0");
    check("pip", version_in("pip 24.0 from /usr/lib/python3/dist-packages/pip (python 3.12)"), "24.0");
    check("java", version_in("openjdk version \"21.0.1\" 2023-10-17"), "21.0.1");
    check("x86_64 is no version", version_in("Target: x86_64-pc-linux-gnu"), "");
    check("none", version_in("no numbers here"), "");

    // ---- folders of programs made here
    std::string tmpl_name = scratch_name("blit-toolchains-XXXXXX");
    char* const tmpl = tmpl_name.data();
    const std::string t = ::mkdtemp(tmpl) ? tmpl : "/tmp/blit-toolchains";
    for (const char* d : {"/a", "/b", "/l1", "/l2", "/sys", "/proj", "/proj/build"}) ::mkdir((t + d).c_str(), 0755);
    write(t + "/a/cc", "#!/bin/sh\necho 'cc (GCC) 14.2.1 20240910'\n", true);
    write(t + "/b/cc", "#!/bin/sh\necho 'Apple clang version 17.0.0'\n", true);
    write(t + "/a/same", "#!/bin/sh\n", true);
    ::symlink((t + "/a/same").c_str(), (t + "/b/same").c_str());  // (one file: hides nothing)
    write(t + "/a/notes.txt", "", false);                         // (not a program)
    write(t + "/b/notes.txt", "", false);
    ::symlink((t + "/a").c_str(), (t + "/alink").c_str());        // (a folder already searched)

    // tool_run runs it and reads its first line's stream.
    check("tool_run", tool_run(t + "/a/cc", "--version"), "cc (GCC) 14.2.1 20240910\n");
    write(t + "/b/err", "#!/bin/sh\necho 'openjdk version \"21.0.1\"' >&2\n", true);
    check("tool_run stderr", tool_run(t + "/b/err", "-version"), "openjdk version \"21.0.1\"\n");
    ::unlink((t + "/b/err").c_str());

    const std::string path = t + "/a:" + t + "/alink::bin:" + t + "/gone:" + t + "/b:" + t + "/a";
    check("find_on_path", joined(find_on_path("cc", path)), t + "/a/cc|" + t + "/b/cc");
    const SearchPathSeen ps = path_seen(path);
    check("path faults", joined(ps.faults),
          "an empty entry: the current folder, whichever it is, is searched (a program in a repository you open could run in git's place)|"
          "bin: relative, so a different folder from each folder a program is started in|" + t + "/gone: not there|" + t + "/a: given twice");
    check("path shadows", shadows(ps), "cc=2");

    // tools_seen through a run that answers for them.
    const ToolRun fake = [&](const std::string& p, const std::string& arg) -> std::string {
        if (arg != "--version") return "";
        return p == t + "/a/cc" ? "cc (GCC) 14.2.1 20240910\nCopyright\n" : p == t + "/b/tidy" ? "LLVM (http://llvm.org/):\n  LLVM version 23.1.5\n" : "";
    };
    write(t + "/b/tidy", "#!/bin/sh\n", true);
    const std::vector<ToolSeen> tidy = tools_seen({{"tidy", "--version"}}, path, fake);
    check("version on its second line", tidy.empty() ? "" : tidy[0].said + " = " + tidy[0].version, "LLVM version 23.1.5 = 23.1.5");
    ::unlink((t + "/b/tidy").c_str());
    const std::vector<ToolSeen> seen = tools_seen({{"cc", "--version"}, {"nothere", "--version"}}, path, fake);
    check("seen count", std::to_string(seen.size()), "1");
    if (!seen.empty()) {
        check("seen said", seen[0].said, "cc (GCC) 14.2.1 20240910");
        check("seen version", seen[0].version, "14.2.1");
        check("seen copies", std::to_string(seen[0].paths.size()), "2");
    }

    // ---- the pairs that disagree
    const auto tool = [](const char* name, const char* said) {
        ToolSeen s;
        s.name = name;
        s.paths = {std::string("/usr/bin/") + name};
        s.said = said;
        s.version = version_in(said);
        return s;
    };
    std::vector<ToolSeen> tools = {
        tool("gcc", "Apple clang version 17.0.0 (clang-1700.0.13.5)"),
        tool("g++", "Apple clang version 17.0.0 (clang-1700.0.13.5)"),
        tool("cc", "Apple clang version 17.0.0"),
        tool("c++", "c++ (GCC) 14.2.1"),
        tool("clang", "Apple clang version 17.0.0"),
        tool("clang++", "Apple clang version 17.0.0"),
        tool("clangd", "Homebrew clangd version 21.1.2"),
        tool("python3", "Python 3.13.1"),
        tool("pip3", "pip 24.0 from /x/pip (python 3.12)"),
        tool("rustc", "rustc 1.83.0 (90b35a623 2024-11-26)"),
        tool("cargo", "cargo 1.83.1 (5ffbad3d5 2024-10-29)"),
    };
    BuildCompilers b;
    b.dir = "/p/build";
    b.c = "/usr/bin/cc";
    b.cxx = "/opt/homebrew/bin/g++-16";
    b.c_said = "Apple clang version 17.0.0";
    b.cxx_said = "g++-16 (Homebrew GCC 16.1.0) 16.1.0";
    BuildCompilers gone;
    gone.dir = "/p/old";
    gone.cxx = t + "/no-such-compiler";
    std::string all;
    for (const ToolMismatch& m : tool_mismatches(tools, {b, gone})) all += m.what + "\n";
    check_has("gcc is clang", all, "gcc (/usr/bin/gcc) is Apple clang 17.0.0, not GCC");
    check_has("cc and c++", all, "cc is Apple clang 17.0.0, c++ is GCC 14.2.1");
    check_has("clangd", all, "clang is Apple's 17.0.0 (its versions are not LLVM's), clangd 21.1.2");
    check_has("pip", all, "python3 3.13.1 (/usr/bin/python3), pip3 installs for Python 3.12");
    check_has("build", all, "/p/build: C is Apple clang 17.0.0 (/usr/bin/cc), C++ is GCC 16.1.0 (/opt/homebrew/bin/g++-16)");
    check_has("build gone", all, "/p/old: its C++ compiler " + t + "/no-such-compiler is not there any more");
    if (all.find("gcc 17.0.0 (/usr/bin/gcc), g++") != std::string::npos) check("gcc and g++ agree", all, "no gcc/g++ line");
    if (all.find("rustc") != std::string::npos) check("rustc and cargo agree on 1.83", all, "no rustc line");
    tools = {tool("clang", "clang version 19.1.7"), tool("clangd", "clangd version 19.1.2"), tool("clang-tidy", "LLVM version 18.1.8"),
             tool("gcc", "gcc (GCC) 14.2.1"), tool("g++", "g++ (GCC) 14.1.0")};
    all.clear();
    for (const ToolMismatch& m : tool_mismatches(tools, {})) all += m.what + "\n";
    check("llvm pairs", all, "gcc 14.2.1 (/usr/bin/gcc), g++ 14.1.0 (/usr/bin/g++)\nclang 19.1.7, clang-tidy 18.1.8 (/usr/bin/clang-tidy)\n");

    // ---- libraries one folder hides in another
    write(t + "/l1/libfoo.so.1", "one", false);
    write(t + "/sys/libfoo.so.1", "two", false);
    write(t + "/l1/libbar.dylib", "bar", false);
    ::symlink((t + "/l1/libbar.dylib").c_str(), (t + "/l2/libbar.dylib").c_str());
    write(t + "/l2/libbaz.so", "baz", false);
    write(t + "/l2/readme", "", false);
    const SearchPathSeen ls = libs_seen("LD_LIBRARY_PATH", t + "/l1:" + t + "/l2:" + t + "/nolib", {t + "/sys"});
    check("lib faults", joined(ls.faults), t + "/nolib: not there");
    check("lib shadows", shadows(ls), "libfoo.so.1=2");
    if (!ls.shadowed.empty()) check("lib order", joined(ls.shadowed[0].dirs), t + "/l1|" + t + "/sys");

    // ---- a build folder's compilers
    std::string c, cxx;
    cmake_cache_compilers("# comment\nCMAKE_CXX_COMPILER:STRING=/opt/homebrew/bin/g++-16\r\nCMAKE_C_COMPILER:FILEPATH=/usr/bin/cc\nCMAKE_C_COMPILER_AR:FILEPATH=/x\n", &c, &cxx);
    check("cache c", c, "/usr/bin/cc");
    check("cache cxx", cxx, "/opt/homebrew/bin/g++-16");
    write(t + "/proj/build/CMakeCache.txt", "CMAKE_C_COMPILER:FILEPATH=" + t + "/a/cc\nCMAKE_CXX_COMPILER:FILEPATH=" + t + "/b/cc\n", false);
    const std::vector<BuildCompilers> builds = builds_seen(t + "/proj", tool_run);
    check("builds", std::to_string(builds.size()), "1");
    if (!builds.empty()) {
        check("build dir", builds[0].dir, t + "/proj/build");
        check("build c said", builds[0].c_said, "cc (GCC) 14.2.1 20240910");
        check("build cxx said", builds[0].cxx_said, "Apple clang version 17.0.0");
    }

    // ---- the text
    ToolchainReport r;
    r.tools = seen;
    r.builds = builds;
    r.mismatches = tool_mismatches(r.tools, r.builds);
    r.paths = {ps, ls};
    const std::string text = toolchain_text(r, 12);
    check_has("text tool", text, "toolchains  cc  14.2.1  " + t + "/a/cc\n");
    {
        ToolchainReport q;
        q.tools = {ToolSeen{"java", {"/usr/bin/java"}, "Unable to locate a Java Runtime.", ""}, ToolSeen{"go", {"/x/go"}, "go version go1.23.1", "1.23.1"}};
        const std::string qt = toolchain_text(q, 12);
        check_has("no version: what it said", qt, "toolchains  java  ?       /usr/bin/java  (Unable to locate a Java Runtime.)\n");
        check_has("versions in a column", qt, "            go    1.23.1  /x/go\n");
    }
    {
        // ---- those asked for and not there, with whether blit can install each
        ToolchainReport q;
        q.tools = {ToolSeen{"cc", {"/x/cc"}, "cc 1.2.3", "1.2.3"}};
        const auto can = [](const std::string& name) { return name == "ninja"; };
        q.absent = tools_absent({{"cc", "--version"}, {"ninja", "--version"}, {"gdb", "--version"}}, q.tools, can);
        std::vector<size_t> at;
        const std::string qt = toolchain_text(q, 12, &at);
        check_has("absent", qt, "\nabsent      ninja  blit can install it\n            gdb    not on PATH; blit knows no way to install it here\n");
        check("their lines", at.size() == 2 ? std::to_string(at[0]) + " " + std::to_string(at[1]) : "", "1 2");
        check("none can, unasked", std::to_string(std::ranges::count_if(tools_absent({{"ninja", ""}}, {}, {}), &ToolAbsent::installs)), "0");
    }
    check_has("text hides", text, "                hides " + t + "/b/cc\n");
    check_has("text mismatch", text, "mismatches  " + t + "/proj/build: C is GCC 14.2.1");
    check_has("text path", text, "PATH        7 folders, 1 program in more than one (the first is used)\n");
    check_has("text fault", text, "            ! " + t + "/gone: not there\n");
    check_has("text shadow", text, "            cc: " + t + "/a, hides " + t + "/b\n");
    check_has("text libs", text, "LD_LIBRARY_PATH 3 folders, 1 library in more than one");
    check_has("empty", toolchain_text(ToolchainReport{}, 12), "mismatches  none found\n");

    // The real machine's, which must not fail whatever is installed.
    (void)toolchain_text(toolchain_report(t + "/proj"), 12);

    std::system(("rm -rf '" + t + "'").c_str());
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("toolchains: all passed\n");
    return failed ? 1 : 0;
}
