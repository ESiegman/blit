// Cython's annotation (cython.hpp): the lines of the HTML cython -a writes,
// each with its score, and the page.
#include <cstdio>
#include <string>

#include "cython.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// As Cython 3.0 writes them (the lines, their code below each left out).
static const char* kHtml =
    "<!DOCTYPE html><html><body><p>Raw output: <a href=\"fib.c\">fib.c</a></p>\n"
    "<div class=\"cython\"><pre class=\"cython line score-0\">&#xA0;<span class=\"\">01</span>: <span class=\"c\"># cython: language_level=3</span></pre>\n"
    "<pre class=\"cython line score-19\" onclick=\"(function(s){s.display=s.display==='block'?'none':'block'})(this.nextElementSibling.style)\">+<span class=\"\">02</span>: <span class=\"k\">def</span> <span class=\"nf\">fib</span>(<span class=\"n\">n</span>):</pre>\n"
    "<pre class='cython code score-19 '>  __pyx_t_1 = ...</pre>\n"
    "<pre class=\"cython line score-0\">&#xA0;<span class=\"\">03</span>:     <span class=\"k\">cdef</span> <span class=\"kt\">int</span> <span class=\"nf\">i</span></pre>\n"
    "<pre class=\"cython line score-6\" onclick=\"\">+<span class=\"\">04</span>:     <span class=\"n\">a</span> <span class=\"o\">=</span> <span class=\"n\">x</span> <span class=\"o\">&lt;</span> <span class=\"mf\">1</span> <span class=\"ow\">and</span> &quot;s&quot;</pre>\n"
    "</div></body></html>\n";

int main() {
    const auto lines = cython_annotation(kHtml);
    std::string got;
    for (const CythonLine& l : lines) got += std::to_string(l.line) + "/" + std::to_string(l.score) + " [" + l.code + "] ";
    check("the lines", got, "1/0 [# cython: language_level=3] 2/19 [def fib(n):] 3/0 [    cdef int i] 4/6 [    a = x < 1 and \"s\"] ");
    const std::string md = cython_markdown(lines, "fib.pyx", "/p/fib.pyx");
    check("the page: how many", md.find("2 of 4 lines call into Python") != std::string::npos ? "yes" : md, "yes");
    check("the page: the worst first", md.substr(md.find("| [")), "| [2](/p/fib.pyx#L2) | 19 | `def fib(n):` |\n| [4](/p/fib.pyx#L4) | 6 | `a = x < 1 and \"s\"` |\n");
    const std::string c = cython_command("", "/p/my fib.pyx", "# distutils: language = c++\n", "/c/fib.c");
    check("the command's end, C++", c.substr(c.find("\"$@\"")), "\"$@\" -a --cplus -o '/c/fib.c' '/p/my fib.pyx'");
    const std::string plain_c = cython_command("/p/.venv/bin/python", "/p/fib.pyx", "", "/c/fib.c");
    check("the command's end, C", plain_c.substr(plain_c.find("\"$@\"")), "\"$@\" -a -o '/c/fib.c' '/p/fib.pyx'");
    check("no Python known: only the PATH's", c.substr(0, c.find(" >")), "if command -v cython");
    check("the project's: the cython beside it first", plain_c.substr(0, plain_c.find(';')), "if [ -x '/p/.venv/bin/cython' ]");
    if (failed) {
        std::printf("%d failed\n", failed);
        return 1;
    }
    std::printf("cython: all passed\n");
    return 0;
}
