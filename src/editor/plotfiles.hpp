#pragma once
// A live figure's files read (blit_mpl and blit_session write them beside
// its picture; appplots.cpp draws and brushes it): its axes (NAME.axes)
// and the series they draw (NAME.data).
#include <string>
#include <string_view>
#include <vector>

namespace blit {

// One of a figure's axes: where it is in the picture, the data's limits,
// its scales (and whether it can be panned: linear or log both ways).
struct PlotAxes {
    int index = 0;
    double box[4] = {};  // left, top, right, bottom
    double lim[4] = {};  // x0, x1, y0, y1
    bool log_x = false, log_y = false, pans = true;
};

// What a figure's axes draw (NAME.data: blit_mpl's, blit_session's), for
// the Plots tab's data tips and brushing.
struct PlotSeries {
    int axes = 0;
    std::string name;
    std::vector<double> x, y;
};

// Whether an axes can be drawn with these limits (x0, x1, y0, y1): numbers
// with a width that is one too, above 0 where it is logarithmic. Zoomed out
// for long enough they are not, and matplotlib raises an error.
bool plot_limits_drawn(const PlotAxes& a, const double (&lim)[4]);

// NAME.axes: a line each, "I LEFT TOP RIGHT BOTTOM X0 X1 Y0 Y1 XSCALE YSCALE".
std::vector<PlotAxes> plot_axes_read(std::string_view text);

// NAME.data: "AXES<tab>NAME<tab>X,...<tab>Y,..." a line.
std::vector<PlotSeries> plot_series_read(std::string_view text);

}  // namespace blit
