#pragma once
// The Plots tab: what Python processes and MATLAB runs blit starts draw, a
// figure at a time, with data tips and brushing: a feature of its own,
// through AppCore.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>
#include <vector>

#include "appcore.hpp"

namespace blit {

struct Doc;

// What a figure's axes draw (NAME.data: blit_mpl's, blit_session's), for
// the Plots tab's data tips and brushing.
struct PlotSeries {
    int axes = 0;
    std::string name;
    std::vector<double> x, y;
};

class PlotsFeature {
public:
    explicit PlotsFeature(AppCore& core) : core_(core) {}
    void start();
    void matlab_helpers();
    void take();  // (Wake::kPlots)
    bool key(const SDL_KeyboardEvent& k);
    void size();
    bool dump(std::string* out);
    bool mouse_down(const Doc* doc, const SDL_MouseButtonEvent& b, float px, float py);
    bool mouse_motion(float px, float py, bool held);
    bool mouse_up();
    bool wheel(const Doc* doc, float y, float mx, float my);
    std::string axes_dump();
    bool current(std::string* name, long* pid, std::string* path, std::string* title);  // the figure the Plots tab shows

private:
    struct Plots;
    void show(bool make);
    const std::vector<PlotSeries>& series(size_t fig);
    size_t brushed(std::vector<double>* xs, std::vector<double>* ys);
    AppCore& core_;
    std::shared_ptr<Plots> plots_;
};

}  // namespace blit
