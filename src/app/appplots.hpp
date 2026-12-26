#pragma once
// The Plots tab: what Python processes and MATLAB runs blit starts draw, a
// figure at a time, with data tips and brushing: a feature of its own,
// through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "matlabaccess.hpp"
#include "panelhost.hpp"
#include "plotfiles.hpp"
#include "status.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

struct Doc;

class PlotsFeature {
public:
    PlotsFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, MatlabAccess& matlab, FrameAccess& frame,
                 LayoutAccess& layout, InputAccess& input, ViewAccess& views)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), matlab_(matlab), frame_(frame), layout_(layout), input_(input),
          views_(views) {}
    void start();
    void matlab_helpers();
    void take();  // (Wake::kPlots)
    void browse();  // the figure shown, live in the browser (a Plotly, Bokeh or Altair plot's page)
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
    void open_page(const std::string& path);
    const std::vector<PlotSeries>& series(size_t fig);
    void ask_figure(size_t fig, const std::string& line);
    bool dragging();
    size_t brushed(std::vector<double>* xs, std::vector<double>* ys);
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    MatlabAccess& matlab_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    InputAccess& input_;
    ViewAccess& views_;
    std::shared_ptr<Plots> plots_;
};

}  // namespace blit
