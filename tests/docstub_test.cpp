// Documentation comments from signatures (src/editor/docstub.cpp).
#include <cstdio>
#include <string>

#include "../src/editor/docstub.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
}

static std::string sig(const DocSig& s) {
    std::string out = s.name + "(";
    for (const std::string& p : s.params) out += p + ",";
    out += ")";
    for (const std::string& o : s.outputs) out += " " + o;
    return out + (s.returns ? " returns" : "") + (s.raises ? " raises" : "");
}

int main() {
    DocSig s;
    check("C", docstub_c("static int add(int a, const char *b[], void (*cb)(int), unsigned) {", &s) ? sig(s) : "no", "add(a,b,cb,) returns");
    check("C void", docstub_c("void reset(void);", &s) ? sig(s) : "no", "reset()");
    check("C++ template and qualified", docstub_c("template <typename T> std::vector<T> Box::take(std::map<int, T> m, size_t n = 4) const {", &s) ? sig(s) : "no", "take(m,n,) returns");
    check("C++ trailing return", docstub_c("auto f(int x) -> void {", &s) ? sig(s) : "no", "f(x,)");
    check("no function", docstub_c("int x = 3;", &s) ? "yes" : "no", "no");
    check("Python", docstub_python("def area(self, w: float, h=2, *args, **kw) -> float:", "", &s) ? sig(s) : "no", "area(w,h,*args,**kw,) returns");
    check("Python, a body that returns and raises", docstub_python("async def go(a):", "if a:\n    raise ValueError(a)\nreturn a + 1\n", &s) ? sig(s) : "no", "go(a,) returns raises");
    check("Python -> None", docstub_python("def f(x) -> None:", "return x\n", &s) ? sig(s) : "no", "f(x,)");
    check("MATLAB", docstub_matlab("function [y, err] = smooth(x, n)", &s) ? sig(s) : "no", "smooth(x,n,) y err returns");
    check("MATLAB, one output", docstub_matlab("function y = sq(x)", &s) ? sig(s) : "no", "sq(x,) y returns");
    docstub_c("int add(int a, int b) {", &s);
    check("Doxygen", docstub_text("c", s, ""), "/**\n * @brief ${1:Summary.}\n *\n * @param a ${2:}\n * @param b ${3:}\n * @return ${4:}\n */$0");
    docstub_python("def f(a) -> int:", "", &s);
    check("Google", docstub_text("python", s, "google"), "\"\"\"${1:Summary.}\n\nArgs:\n    a: ${2:Description.}\n\nReturns:\n    ${3:Description.}\n\"\"\"$0");
    check("NumPy", docstub_text("python", s, "numpy"), "\"\"\"${1:Summary.}\n\nParameters\n----------\na : ${2:type}\n    ${3:Description.}\n\nReturns\n-------\n${4:type}\n    ${5:Description.}\n\"\"\"$0");
    check("Sphinx", docstub_text("python", s, "sphinx"), "\"\"\"${1:Summary.}\n\n:param a: ${2:}\n:return: ${3:}\n\"\"\"$0");
    docstub_matlab("function y = sq(x)", &s);
    check("MATLAB help", docstub_text("matlab", s, ""), "%SQ ${1:One line: what it does.}\n%   y = SQ(X) ${2:More about it.}\n%\n%   Inputs:\n%     x - ${3:}\n%\n%   Outputs:\n%     y - ${4:}$0");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("docstub: all passed\n");
    return failed ? 1 : 0;
}
