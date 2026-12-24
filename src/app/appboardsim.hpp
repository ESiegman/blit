#pragma once
// "Run a board script…" and "Make a Renode board from the devicetree"
// (appboardsim.cpp, over boardsim.hpp and simboard.hpp): a feature of its
// own, through the parts of AppCore it takes.
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct BoardSimAsk;  // (boardsim.hpp)
struct DtSource;     // (dtfind.hpp)

class BoardSimFeature {
public:
    BoardSimFeature(BufferAccess& docs, BuildAccess& build, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace)
        : docs_(docs), build_(build), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace) {}
    void run();
    void make();
    void saved(const std::string& path);  // (a script saved: read, what is wrong in it a problem)

private:
    bool here(std::string* root);
    void start(const std::string& root, const BoardSimAsk& ask);
    void write(const std::string& root, const DtSource& s);
    BufferAccess& docs_;
    BuildAccess& build_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    u64 problems_ = 0;
};

}  // namespace blit
