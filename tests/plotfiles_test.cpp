// A live figure's files read (plotfiles.hpp): its axes, their boxes,
// limits and scales, and the series they draw.
#include <cstdio>
#include <string>

#include "plotfiles.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    std::string got;
    for (const PlotAxes& a : plot_axes_read("0 10 20 300 200 0 1 -5 5 linear log\nbad line\n1 0 0 1 1 0 1 0 1 symlog linear\n"))
        got += std::to_string(a.index) + " " + std::to_string(static_cast<int>(a.box[2])) + " " + std::to_string(static_cast<int>(a.lim[2])) + (a.log_x ? " logx" : "") +
               (a.log_y ? " logy" : "") + (a.pans ? " pans" : "") + "|";
    check("axes", got, "0 300 -5 logy pans|1 1 0|");
    got.clear();
    for (const PlotSeries& s : plot_series_read("0\tline\t1,2,3\t4,5,6\n1\tbad\t1,2\t3\n0\tdots\t\t\n"))
        got += std::to_string(s.axes) + " " + s.name + " " + std::to_string(s.x.size()) + " " + std::to_string(static_cast<int>(s.y[2])) + "|";
    check("series (each its x and y as many, none empty)", got, "0 line 3 6|");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("plotfiles: all passed\n");
    return failed ? 1 : 0;
}
