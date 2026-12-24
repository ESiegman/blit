#pragma once
// Plotly's, Bokeh's and Altair's plots in blit: the Python module blit gives
// the processes it starts for them (blit_web, beside blit_mpl: appplots.cpp
// writes both), which draws each as a still picture and keeps it live as a
// page of its own, with nothing fetched from the network; and what blit
// reads of the pages it writes.
//
// One library is one class there (Plotly, Bokeh, Altair): the page it makes,
// how a picture is had of it, and what Jupyter keeps of it in a notebook. A
// fourth is another class and its name in the table of hooks.
#include <string>
#include <string_view>
#include <vector>

namespace blit {

// blit_web.py's text. (Run as a program, given a file of a cell's outputs,
// it takes the file away and says them again with each plot live, as
// {"outputs": [...], "notes": [why one could not be]}, after kWebPlotsMark.)
std::string_view web_plots_module();
inline constexpr std::string_view kWebPlotsMark = "\x1e" "blit_web ";

// The scripts a page of blit_web's reads from beside it (its library, kept
// once for every figure): "lib/HASH.js" each, as it names them.
std::vector<std::string> web_page_scripts(std::string_view page);

// Whether a cell's outputs (their JSON) hold a plot that blit_web makes a
// live page of: Plotly's, Vega's (Altair's) or Bokeh's kinds of data.
bool web_plots_in(std::string_view outputs);

}  // namespace blit
