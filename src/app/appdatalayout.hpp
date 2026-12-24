#pragma once
// "Plan the struct's data layout" and "Convert the struct to another
// layout…" (appdatalayout.cpp): how many cache lines the loops that go
// through a struct's arrays bring in, for each way it could be laid out
// (layoutplan.hpp), and the code changed to one of them, looked over first.
// A feature of its own, through the parts of AppCore it takes.
#include <functional>
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "refactoraccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

class ClangFeature;
struct LayoutPlanned;  // a struct, its loops and each layout's change

class DataLayoutFeature {
public:
    DataLayoutFeature(BufferAccess& docs, PanelHost& panels, ViewAccess& views, Status& status, Workspace& workspace, TaskRunner& tasks, RefactorAccess& refactors, ClangFeature& compile);

    // The struct at the cursor of the file in front: the page that sets its
    // layouts side by side; the list of them, and the one chosen as a change
    // to look over.
    void show();
    void convert();
    bool busy() const { return asking_; }

private:
    using Planned = std::shared_ptr<const LayoutPlanned>;
    void plan(std::function<void(const Planned&)> then);
    void failed(const std::string& why);
    void page(const LayoutPlanned& p);
    void choose(const Planned& p);
    void change(const LayoutPlanned& p, size_t to);

    BufferAccess& docs_;
    PanelHost& panels_;
    ViewAccess& views_;
    Status& status_;
    Workspace& workspace_;
    TaskRunner& tasks_;
    RefactorAccess& refactors_;
    ClangFeature& compile_;
    bool asking_ = false;
};

}  // namespace blit
