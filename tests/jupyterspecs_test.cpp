// The Jupyter kernels there are (src/editor/jupyterspecs.hpp): the answers
// of two Pythons read as one list, and the kernel for a note's language.
#include <cstdio>
#include <string>

#include "jupyterspecs.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string one(const JupyterSpecs& s, const char* kernel) {
    const JupyterSpec* const k = jupyter_spec_for(s, kernel);
    return k ? k->name + " by " + k->python : "none";
}

int main() {
    const JupyterSpecs s = jupyter_specs_read(
        "project\n{\"python\": \"/p/.venv/bin/python\", \"specs\": {\"python3\": [\"Python 3\", \"python\"]}}\n"
        "jupyter\n{\"python\": \"/opt/my jupyter/bin/python\", \"specs\": {\"python3\": [\"Python 3\", \"python\"], \"julia-1.9\": [\"Julia 1.9\", \"julia\"], \"julia-1.11\": [\"Julia 1.11\", \"julia\"], "
        "\"julia-1.10\": [\"Julia 1.10\", \"julia\"], \"ir\": [\"R\", \"R\"], \"xcpp17\": [\"C++17\", \"C++17\"], \"deno\": [\"Deno\", \"typescript\"]}}\n",
        ".venv/bin/python");
    check("each once", std::to_string(s.all.size()), "7");
    check("the project's", one(s, "python"), "python3 by .venv/bin/python");
    check("the newest", one(s, "julia"), "julia-1.11 by '/opt/my jupyter/bin/python'");
    check("R", one(s, "r"), "ir by '/opt/my jupyter/bin/python'");
    check("C++", one(s, "cpp"), "xcpp17 by '/opt/my jupyter/bin/python'");
    check("none", one(s, "haskell"), "none");
    check("why", jupyter_spec_missing(s, "haskell"), "no kernel for haskell: Jupyter has none installed (IHaskell is one)");
    const JupyterSpecs none = jupyter_specs_read("project\n{\"python\": \"/usr/bin/python3\", \"specs\": null}\n", "python3");
    check("no Jupyter", jupyter_spec_missing(none, "julia"), "no kernel for julia: it takes a Jupyter one, and neither the project's Python nor a jupyter on the PATH has jupyter_client");
    check("nothing said", std::to_string(jupyter_specs_read("", "python3").client), "0");
    std::printf(failed ? "%d FAILED\n" : "all passed\n", failed);
    return failed ? 1 : 0;
}
