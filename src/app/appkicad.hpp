#pragma once
// "Show the schematic (KiCad)" and "Check the schematic against the CubeMX
// pins (KiCad)" (appkicad.cpp, over kicad.hpp): a feature of its own,
// through the parts of AppCore it takes.
#include <functional>
#include <string>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct KicadDesign;

// The schematic's drawing (an SVG file, where one was asked for and made),
// and what a page says of how the design was read when kicad-cli did not do it all.
struct KicadDrawn {
    std::string svg, why;
};

class KicadFeature {
public:
    KicadFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace) {}
    void show();   // the KiCad schematic drawn (kicad-cli), its parts and nets
    void check();  // its MCU's pins against the CubeMX project's
    bool busy() const { return busy_ > 0; }  // (kicad-cli running)
    // The project's root schematic (asked for where there are more; said where
    // there is none); a schematic's parts and nets, drawn too where `svg` says.
    void root(std::function<void(const std::string&)> then);
    void design(const std::string& sch, bool svg, std::function<void(const KicadDesign&, const KicadDrawn&)> then);

private:
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    u64 problems_ = 0;  // (its set in the Problems list)
    u32 busy_ = 0;
};

}  // namespace blit
