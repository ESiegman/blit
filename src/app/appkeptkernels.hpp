#pragma once
// Kernels that go on without blit (kernelkeep.hpp): a file whose kernel is
// still running, here or on its machine, has it back as it is opened; as
// blit quits they are left; and a tab lists them all, wherever they were
// left, with ways to join one and to end one.
#include <SDL3/SDL_events.h>

#include <memory>
#include <set>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "kernelkeep.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class NotebookFeature;
class NoteRunFeature;

class KeptKernelsFeature {
public:
    KeptKernelsFeature(BufferAccess& docs, PanelHost& panels, Status& status, TaskRunner& tasks, Workspace& workspace, LayoutAccess& layout, NotebookFeature& notebooks,
                       NoteRunFeature& notes)
        : docs_(docs), panels_(panels), status_(status), tasks_(tasks), workspace_(workspace), layout_(layout), notebooks_(notebooks), notes_(notes) {}
    void open();
    bool key(const SDL_KeyboardEvent& k);
    void tick();     // the files opened since: their kernels looked for
    void started();  // (blit has: whether any are at work with no file open here, said)
    void stay();     // blit quits: those to be kept go on, the others end
    bool settled() const;  // (the tests: nothing is being looked for)

private:
    struct Ui;
    struct Row;
    void look();
    void fill();
    void go(const Row& r);
    void found(const std::vector<u64>& files, const std::vector<KernelKept>& all);
    std::vector<std::string> hosts() const;
    u64 tab_of(const KernelKept& k, const std::string& host) const;
    Ui& ui();
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    TaskRunner& tasks_;
    Workspace& workspace_;
    LayoutAccess& layout_;
    NotebookFeature& notebooks_;
    NoteRunFeature& notes_;
    std::set<u64> seen_;      // (the tabs whose kernels have been looked for)
    std::shared_ptr<Ui> ui_;  // (made the first time)
};

}  // namespace blit
