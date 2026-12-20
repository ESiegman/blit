#pragma once
// "Compare two arrays…" (apparraycmp.cpp): a feature of its own, through
// the parts of AppCore it takes.
#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class ArrayCmpFeature {
public:
    ArrayCmpFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace) {}
    void compare_ask();

private:
    void compare_run(const std::string& a, const std::string& b, const std::string& tol);
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    std::string tol_;  // (the last tolerance typed)
};

}  // namespace blit
