// Numbers in a cell's code that a slider sets (src/editor/cellslider.cpp).
#include <cstdio>
#include <string>

#include "cellslider.hpp"

using namespace blit;

static int failed = 0;
static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::printf("FAILED %s\n  got  [%s]\n  want [%s]\n", what, got.c_str(), want.c_str());
}

// A line's slider in words: its name, number, range and step; "" for none.
static std::string said(const std::string& line) {
    const auto s = cell_slider(line);
    if (!s) return "";
    char b[200];
    std::snprintf(b, sizeof b, "%s|%s|%g..%g/%g", s->name.c_str(), line.substr(s->at, s->end - s->at).c_str(), s->low, s->high, s->step);
    return b;
}
static std::string put(const std::string& line, double part) {
    const auto s = cell_slider(line);
    return s ? slider_text(*s, slider_value(*s, part)) : "none";
}

int main() {
    check("whole numbers", said("n = 5  # @slider 0..10"), "n =|5|0..10/1");
    check("with a step", said("    gain=0.5 # @slider 0..1 step 0.05"), "gain=|0.5|0..1/0.05");
    check("a step of its own", said("x = 0.5  # @slider 0..1"), "x =|0.5|0..1/0.01");
    check("below nought", said("x = -2.5  # @slider -5..5"), "x =|-2.5|-5..5/0.1");
    check("matlab", said("k = 3;  % @slider 1..9"), "k =|3|1..9/1");
    check("c++", said("const int k = 3;  // @slider 1..9"), "const int k =|3|1..9/1");
    check("lua", said("local k = 3 -- @slider 1..9"), "local k =|3|1..9/1");
    check("r", said("k <- 3 # @slider 1..9"), "k <-|3|1..9/1");
    check("an annotation", said("n: int = 5  # @slider 0..10"), "n: int =|5|0..10/1");
    check("an argument", said("f(n=5,  # @slider 0..10"), "f(n=|5|0..10/1");
    check("exponents", said("lr = 1e-3  # @slider 1e-4..1e-2 step 1e-4"), "lr =|1e-3|0.0001..0.01/0.0001");
    check("Colab's", said("m = 20 #@param {type:\"slider\", min:0, max:100, step:5}"), "m =|20|0..100/5");
    check("Colab's, quoted", said("m = 20 # @param {\"type\":\"slider\",\"min\":10,\"max\":30}"), "m =|20|10..30/1");
    check("Colab's other kinds", said("m = 20 # @param {type:\"integer\"}"), "");
    check("a comparison", said("if n == 5:  # @slider 0..10"), "");
    check("no more than", said("n <= 5  # @slider 0..10"), "");
    check("added to", said("n += 5  # @slider 0..10"), "");
    check("no number", said("n = m  # @slider 0..10"), "");
    check("commented out", said("# n = 5  # @slider 0..10"), "");
    check("a sum", said("n = m + 5  # @slider 0..10"), "");
    check("no name", said("= 5  # @slider 0..10"), "");
    check("no comment", said("n = 5  @slider 0..10"), "");
    check("a range upside down", said("n = 5  # @slider 10..0"), "");
    check("a step of nought", said("n = 5  # @slider 0..10 step 0"), "");
    check("not a range", said("n = 5  # @slider ten"), "");
    check("another word", said("n = 5  # @sliders 0..10"), "");

    check("its middle", put("n = 5  # @slider 0..10", 0.3), "3");
    check("on a step", put("n = 5  # @slider 0..10 step 4", 0.55), "4");
    check("its end, off a step", put("n = 5  # @slider 0..10 step 4", 1), "10");
    check("before its start", put("n = 5  # @slider 2..10", -1), "2");
    check("decimals", put("x = 0.5  # @slider 0..1 step 0.05", 0.333), "0.35");
    check("a point stays", put("x = 5.0  # @slider 0..10 step 1", 0.3), "3.0");
    check("no minus nought", put("x = 1.0  # @slider -1..1 step 0.1", 0.499), "0.0");
    check("a small step", put("lr = 1e-3  # @slider 1e-4..1e-2 step 1e-4", 0.5), "0.0051");

    check("make one", slider_comment("n = 5", "#"), "  # @slider 0..10");
    check("make a larger one", slider_comment("n = 70;", "%"), "  % @slider 0..200");
    check("make a small one", slider_comment("x = 0.05", "#"), "  # @slider 0..0.1");
    check("make one below nought", slider_comment("x = -3.0", "//"), "  // @slider -10..10");
    check("make one of nought", slider_comment("x = 0.0", "#"), "  # @slider 0..1");
    check("not of a comment", slider_comment("# n = 5", "#"), "");
    check("not of no number", slider_comment("n = m", "#"), "");
    for (const char* l : {"n = 5", "x = 0.05", "x = -3.0", "x = 0.0", "y = 1e6"}) check(l, cell_slider(l + slider_comment(l, "#")) ? "one" : "none", "one");
    if (!failed) std::printf("cellslider: all passed\n");
    return failed != 0;
}
