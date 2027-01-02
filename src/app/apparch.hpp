#pragma once
// "Show the files that change together", "Show the dependency structure
// matrix" and "Check the architecture against its sketch" (apparch.cpp): a
// feature of its own, through the parts of AppCore it takes. And the
// architecture's rules, layers.toml, checked as one types
// (apparchrules.cpp).
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "gitaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

// Whether the project's rules name its layers (apparchrules.cpp).
bool rules_layers(const std::string& root);

class ArchFeature {
public:
    ArchFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, GitAccess& repo,
                LayoutAccess& layout, ViewAccess& views)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), repo_(repo), layout_(layout), views_(views) {}
    std::string note(const std::string& path);
    void report(const std::string& name, const std::string& text, u32 line = 0);  // (line, from 0: shown from there)
    void coupling_show();
    void dsm_show();
    void reflexion_show();
    void link(const std::string& link);
    void hotspots_show();
    void docs_check();
    void adr_go();
    void adr_cited();
    // The rules: their reports, and the baseline of what breaks them already.
    void rules_show();
    void baseline_save();
    void cuts_show(int cycle = -1);  // (the report from the modules' cycle of that number on)
    void shown_show();
    void tick();     // (once a turn of the loop: what was typed or written since is checked)
    int wait_ms();   // until a check is due (-1: none is)
    bool busy();
    void saved(const std::string& path);  // a file saved here
    void heard(const std::string& dir);   // a folder something was written in

    u64 gen() const { return gen_; }  // (counts up as what it shows of the history changes)

private:
    struct ArchUi;
    struct RulesUi;
    RulesUi& rules();
    void rules_look();
    void rules_problems(const struct ArchLooked& k);
    void rules_start();
    // The project's modules read, its rules' layers or its folders, and
    // `work` done with them off the window's thread; what it gives back is
    // run in the window, if the folder is still open.
    void read_modules(const std::string& root, std::function<std::function<void()>(const struct ArchModules& m, const std::vector<struct ArchFile>& files)> work);
    void modules_page(const char* name, std::function<std::pair<std::string, std::string>(const std::string& root, const struct ArchModules& m, const std::vector<struct ArchFile>& files)> page, int cycle = -1);
    void rules_reflexion(const std::string& root);
    ArchUi& ui();
    void history(std::function<void()> then);
    // The project's files read, and `work` done with them, off the window's
    // thread; what it gives back is run in the window, if the folder is still open.
    void read_files(const std::string& root, std::function<std::function<void()>(std::vector<struct ArchFile> files)> work, bool every_language = false);
    void reflexion_draw(const std::string& root, const std::string& sketch_path, const struct ArchSketch& s, const struct ArchReflexion& r, const struct ArchModules* rules);
    void hotspots_draw(const std::string& root, const std::vector<struct ArchFile>& files, const std::map<std::string, u32>& churn);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    GitAccess& repo_;
    LayoutAccess& layout_;
    ViewAccess& views_;
    std::shared_ptr<ArchUi> arch_;
    std::shared_ptr<RulesUi> rules_;
    u64 gen_ = 0;
};

}  // namespace blit
