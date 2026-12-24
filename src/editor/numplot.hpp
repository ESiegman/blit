#pragma once
// A plot of numbers kept in buffers (numbuf.hpp), as a script gives one to
// blit.plot or to a panel's row: its columns, which of them runs along x,
// whether it is points; and the chart (chart.hpp) it makes, each series the
// buffer itself, so that a million samples are plotted from where they were
// put. The table's plots (tabletabs.cpp) and a panel's (panelplots.hpp) are
// both made here.
#include <string>
#include <vector>

#include "chart.hpp"
#include "numbuf.hpp"

namespace blit {

struct NumPlot {
    std::string title;
    std::vector<NumColumn> cols;  // (x first, where there is one)
    bool x = false;
    bool markers = false;  // points, never joined
};

// How a plot over an axis of numbers is drawn: a line where x never goes
// back, else (or asked for: markers) points.
ChartSeries::Kind num_plot_kind(bool markers, bool has_x, const ChartValues& xs);

// The series of columns `ys` over `x` (null: the rows' places, the first of
// them `first`), rows [from, from + n), added to the chart.
void num_series(const NumColumn* x, const std::vector<const NumColumn*>& ys, bool markers, u64 first, size_t from, size_t n, Chart* c);

// The whole of a script's plot as a chart: its axes named, its series named
// where there are more than one.
Chart num_chart(const NumPlot& p);

// What it plots, in a few words ("load, temp over time, 4096 points").
std::string num_plot_said(const NumPlot& p);

}  // namespace blit
