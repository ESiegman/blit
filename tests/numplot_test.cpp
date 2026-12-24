// A script's plot as a chart (src/editor/numplot.hpp): which way its series
// are drawn, its axes, series over even places, over a buffer, of different
// lengths, and a part of them; and a panel's plot said in words.
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

#include "numplot.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static NumColumn column(const char* name, std::initializer_list<double> values) {
    NumBuf b(NumType::kF64, values.size());
    size_t i = 0;
    for (const double v : values) num_put(b.write(), NumType::kF64, i++, v);
    return {name, b.span()};
}

static std::string said(const Chart& c) {
    static const char* const kKinds[] = {"line", "step", "area", "markers", "bars"};
    std::string out = "x=" + c.x.title + " y=" + c.y.title;
    for (const ChartSeries& s : c.series) {
        out += " | " + s.name + " " + kKinds[s.kind];
        char b[64];
        for (size_t i = 0; i < std::min(s.x.size(), s.y.size()); ++i) std::snprintf(b, sizeof b, " %g,%g", s.x[i], s.y[i]), out += b;
    }
    return out;
}

int main() {
    NumPlot one;
    one.cols = {column("load", {3, 1, 2})};
    check("one: its name is the y axis's, over its places", said(num_chart(one)), "x= y=load |  line 1,3 2,1 3,2");
    check("in words", num_plot_said(one), "load, 3 points");

    NumPlot two;
    two.x = true;
    NumColumn t;
    t.name = "s", t.even = true, t.start = 10, t.step = 0.5;
    two.cols = {t, column("a", {1, 2, 3}), column("b", {4})};
    check("two over even places, one of them shorter", said(num_chart(two)), "x=s y= | a line 10,1 10.5,2 11,3 | b line 10,4");
    check("in words", num_plot_said(two), "a, b over s, 3 points");

    NumPlot back;
    back.x = true;
    back.cols = {column("x", {1, 3, 2}), column("y", {1, 1, 1})};
    check("an x that goes back: points", said(num_chart(back)), "x=x y=y |  markers 1,1 3,1 2,1");
    back.cols[0] = column("x", {1, NAN, 2});
    check("one that is no number goes nowhere", said(num_chart(back)).substr(0, 14), "x=x y=y |  lin");
    back.markers = true;
    check("points asked for", said(num_chart(back)).substr(0, 14), "x=x y=y |  mar");

    Chart part;
    const NumColumn a = column("a", {1, 2, 3, 4});
    num_series(&t, {&a}, false, 1, 2, 2, &part);
    check("a part of the rows (a table's block): x and y from the same ones", said(part), "x= y= | a line 11,3 11.5,4");
    part = {};
    num_series(nullptr, {&a}, false, 3, 2, 2, &part);
    check("over their places among all", said(part), "x= y= | a line 3,3 4,4");

    NumPlot none;
    none.cols = {column("n", {})};
    check("nothing in it", said(num_chart(none)), "x= y=n |  line");
    check("in words", num_plot_said(none), "n, 0 points");

    std::printf(failed ? "%d failed\n" : "numplot: all passed\n", failed);
    return failed ? 1 : 0;
}
