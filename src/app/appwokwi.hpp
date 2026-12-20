#pragma once
// "Simulate the board in Wokwi" and "Run a Wokwi scenario…" (appwokwi.cpp,
// over wokwi.hpp): a feature of its own, through the parts of AppCore it
// takes.
#include <string>

#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class WokwiFeature {
public:
    WokwiFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace)
        : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace) {}
    void run();
    void scenario();

private:
    bool ready(std::string* root);  // wokwi.toml and the token there
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
};

}  // namespace blit
