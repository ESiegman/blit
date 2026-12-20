#pragma once
// "Show the files that change together", "Show the dependency structure
// matrix" and "Check the architecture against its sketch" (apparch.cpp): a
// feature of its own, through the parts of AppCore it takes.
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "gitaccess.hpp"
#include "hdlaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

class ArchFeature {
public:
    ArchFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, GitAccess& repo,
                HdlAccess& hdl_tools, LayoutAccess& layout, ViewAccess& views)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), repo_(repo), hdl_tools_(hdl_tools),
          layout_(layout), views_(views) {}
    std::string note(const std::string& path);
    void report(const std::string& name, const std::string& text);
    void coupling_show();
    void dsm_show();
    void reflexion_show();
    void link(const std::string& link);
    void hotspots_show();
    void docs_check();
    void adr_go();
    void adr_cited();

    u64 gen() const { return gen_; }  // (counts up as what it shows of the history changes)

private:
    struct ArchUi;
    ArchUi& ui();
    void history(std::function<void()> then);
    void hotspots_draw(const std::string& root, const std::vector<struct ArchFile>& files, const std::map<std::string, u32>& churn);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    GitAccess& repo_;
    HdlAccess& hdl_tools_;
    LayoutAccess& layout_;
    ViewAccess& views_;
    std::shared_ptr<ArchUi> arch_;
    u64 gen_ = 0;
};

}  // namespace blit
