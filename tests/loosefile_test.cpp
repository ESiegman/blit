// One source file built and run alone (loosefile.hpp): the line for sh by the
// file's kind, the folder's own flags and Python, names that need quoting;
// what only compiles it.
#include <cstdio>
#include <string>

#include "loosefile.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    LooseAround a;
    a.made_in = "/state/loose";
    check("C++: compiled and run", loose_run("/p/hello.cpp", a), "mkdir -p /state/loose/cpp && ${CXX:-c++} -std=gnu++20 -Wall -g -o /state/loose/cpp/hello /p/hello.cpp && /state/loose/cpp/hello");
    check("C: its own compiler, and the maths library", loose_run("/p/hello.c", a), "mkdir -p /state/loose/c && ${CC:-cc} -Wall -g -o /state/loose/c/hello /p/hello.c -lm && /state/loose/c/hello");
    check("Python: run", loose_run("/p/hello.py", a), "python3 /p/hello.py");
    check("a name the shell would split", loose_run("/my p/a b.py", a), "python3 '/my p/a b.py'");
    check("another kind", loose_run("/p/hello.rs", a), "");
    check("a name that is only an extension", loose_run("/p/.py", a), "");
    check("no extension", loose_run("/p.c/hello", a), "");
    a.flags = "-std=c++23\n\n  -Iinclude\n-DNAME=two words\n";
    check("compile_flags.txt's flags, in place of blit's", loose_run("/p/x.cc", a),
          "mkdir -p /state/loose/cc && ${CXX:-c++} -std=c++23 -Iinclude '-DNAME=two words' -g -o /state/loose/cc/x /p/x.cc && /state/loose/cc/x");
    a.python = ".venv/bin/python";
    check("the folder's own Python", loose_run("/p/hello.py", a), ".venv/bin/python /p/hello.py");
    a.head = "#!/usr/bin/env python3\n# /// script\n# dependencies = [\"rich\"]\n# ///\n";
    check("a script that names its needs", loose_run("/p/hello.py", a), "uv run --script /p/hello.py");

    const auto words = [](const std::vector<std::string>& v) {
        std::string s;
        for (const std::string& w : v) s += (s.empty() ? "" : "|") + w;
        return s;
    };
    check("compiled only", words(loose_compile("/p/a b.cpp", "")), "c++|-std=gnu++20|-Wall|-c|/p/a b.cpp");
    check("with the folder's flags", words(loose_compile("/p/a.c", "-O2\n")), "cc|-O2|-c|/p/a.c");
    check("a script is not compiled", words(loose_compile("/p/a.py", "")), "");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("loosefile: all passed\n");
    return failed ? 1 : 0;
}
