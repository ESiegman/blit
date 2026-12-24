// Python's type checkers (typecheck.hpp): the command of each, what the
// script that finds one says; and ty's lines read as problems
// (buildscan.hpp), beside mypy's.
#include <cstdio>
#include <string>

#include "buildscan.hpp"
#include "typecheck.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string command(const char* said) { return typecheck_command(typecheck_found(said), "/p q/bin/python"); }

int main() {
    check("ty", command("ty\t/v/bin/ty\t0\n"), "/v/bin/ty check --output-format concise --python '/p q/bin/python'");
    check("mypy, the whole folder", command("mypy\t/v/bin/mypy\t0\n"), "/v/bin/mypy --show-column-numbers --show-error-codes --no-pretty --python-executable '/p q/bin/python' .");
    check("mypy, the files its settings name", command("mypy\t/v/bin/mypy\t1\n"), "/v/bin/mypy --show-column-numbers --show-error-codes --no-pretty --python-executable '/p q/bin/python'");
    check("pyright", command("pyright\tpyright\t0\n"), "pyright --pythonpath '/p q/bin/python'");
    check("set up for one not installed", typecheck_found("mypy\t\t0\n").name + "|" + typecheck_found("mypy\t\t0\n").program, "mypy|");
    check("none", typecheck_found("").name + typecheck_found("a shell's greeting\n").name, "");

    BuildScan scan("/p");
    scan.feed("a.py:1:8: error[import-not-found] Cannot resolve imported module `nosuch`\n"
              "sub/b.py:3:12: warning[possibly-unresolved-reference] Name `x` used when possibly not defined\n"
              "Found 2 diagnostics\n"
              "c.py:4:3: error: Argument 1 to \"f\" has incompatible type \"str\"; expected \"int\"  [arg-type]\n");
    scan.finish();
    std::string got;
    for (const BuildProblem& p : scan.found()) got += p.path + ":" + std::to_string(p.line) + ":" + std::to_string(p.col) + " " + std::to_string(p.severity) + " " + p.message + " (" + p.code + ")\n";
    check("ty's lines, and mypy's", got,
          "/p/a.py:1:8 1 Cannot resolve imported module `nosuch` (import-not-found)\n"
          "/p/sub/b.py:3:12 2 Name `x` used when possibly not defined (possibly-unresolved-reference)\n"
          "/p/c.py:4:3 1 Argument 1 to \"f\" has incompatible type \"str\"; expected \"int\"  [arg-type] ()\n");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("typecheck: all passed\n");
    return failed != 0;
}
