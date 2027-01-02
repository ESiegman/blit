#pragma once
// "Show what the build reads" and "Show what the constraints cover"
// (appdesigngraph.cpp): an HDL design's sources as a graph (srcgraph.hpp),
// and its constraints linked to its clocks and ports (constraints.hpp),
// each in a diagram tab: a feature of its own, through the parts of AppCore
// it takes.
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "diagrampage.hpp"
#include "hdlaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class DesignGraphFeature {
public:
    DesignGraphFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, HdlAccess& hdl_tools, BuildAccess& build)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), hdl_tools_(hdl_tools), build_(build) {}
    void sources();
    void constraints();
    void constrain_clock();  // (one nothing says the speed of, in its constraint file, unsaved)
    void saved(const std::string& path);  // (a file of either's saved: its tab made again)
    bool busy() const { return busy_ > 0; }

private:
    // One of the two: its tab, its problems' set, what it was asked with.
    struct Shown {
        u64 tab = 0, problems = 0;
        std::string script;  // (sources: the list or script in front when it was asked)
        u32 asked = 0;       // (an older answer is let go)
    };
    // What a worker needs of the open tabs, and the page it made of them.
    struct Made {
        DiagramPage page;
        std::string title;  // the problems'
        std::vector<struct BuildProblem> problems;
        std::string why;    // why there is none
    };
    using Texts = std::shared_ptr<const std::map<std::string, std::string>>;
    Texts open_texts();
    std::string front_path();
    void make_sources(bool again);
    void make_constraints(bool again);
    struct Cover;
    struct Covered;
    bool cover(Cover* k, std::string* why);
    static Covered covered(const Cover& k);
    void constrain(const std::shared_ptr<const Covered>& r, size_t clock, const struct FpgaBoard* board);
    void work(Shown* to, bool again, std::function<Made()> make);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    HdlAccess& hdl_tools_;
    BuildAccess& build_;
    Shown sources_, constraints_;
    int busy_ = 0;
};

}  // namespace blit
