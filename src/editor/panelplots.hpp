#pragma once
// The plots in plugins' panels (blit.panel's rows with a plot): each made a
// picture on a worker, in the place it has in its panel, and kept until
// what it plots, its size or the theme changes. While one is made again the
// old one stays on show, so that a panel drawn afresh every second does not
// blink. (appplugin.cpp draws the panels, and says where the pictures go.)
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "chart.hpp"
#include "jobqueue.hpp"
#include "numplot.hpp"

namespace blit {

class Renderer;

class PanelPlots {
public:
    // The plot of a row (from 0) of a panel, w by h pixels: its picture (0:
    // none yet), as large as it is, and why there is none (a plot of
    // nothing, a place too small).
    struct Shown {
        u32 image = 0;
        int w = 0, h = 0;
        std::string why;
    };
    Shown at(Renderer& gpu, const std::string& panel, u32 row, const std::shared_ptr<const NumPlot>& what, int w, int h, const ChartLooks& looks);
    // Why a row's has no picture, as it was last made ("": it has one, or it is still to be made).
    std::string why(const std::string& panel, u32 row) const;
    // Whether its picture is there to show.
    bool made(const std::string& panel, u32 row) const;
    // What has been made put on the GPU, in the place of what was there
    // (Wake::kPanelPlots).
    void take(Renderer& gpu);
    // The pictures of rows that no longer have a plot taken off the GPU.
    void sweep(Renderer& gpu, const std::function<bool(const std::string& panel, u32 row)>& has);
    // Whether one is still being made; how many pictures there are.
    bool busy();
    size_t count() const { return pics_.size(); }

private:
    using Place = std::pair<std::string, u32>;
    struct Pic {
        std::shared_ptr<const NumPlot> what;  // (what was asked for last)
        int w = 0, h = 0;
        ChartLooks looks;
        u64 asked = 0;
        Shown shown;
        u32 device = 0;  // (the GPU's the picture is on)
    };
    struct Ask {
        u64 serial = 0;
        std::shared_ptr<const NumPlot> what;
        int w = 0, h = 0;
        ChartLooks looks;
    };
    struct Done {
        u64 serial = 0;
        int w = 0, h = 0;
        std::vector<u8> rgba;
        std::string why;
    };
    void work(const CancelToken& t);
    std::map<Place, Pic> pics_;
    u64 serial_ = 0;
    std::mutex mu_;
    std::map<Place, Ask> asks_;  // (the last for each place)
    std::vector<std::pair<Place, Done>> done_;
    bool working_ = false;
    JobLane lane_{"panel:plots"};  // (last: closed before what its jobs use goes)
};

}  // namespace blit
