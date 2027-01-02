#pragma once
// "Git: Build and test two versions in copies…" (appcomparerun.cpp, over
// comparerun.hpp and disposable.hpp): a commit against another, or against
// the files as they are, each built and tested in a copy of its own; and the
// copies that earlier ones left, shown again and taken away. A feature of its
// own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "gitaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct SidesAsk;
struct FeedRun;

class CompareRunFeature {
public:
    CompareRunFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, GitAccess& repo);
    ~CompareRunFeature();
    void pick();  // what to compare asked, then run
    void kept();  // the earlier ones listed: one shown
    void stop();
    bool key(const SDL_KeyboardEvent& k);
    std::string dump();

private:
    struct Data;
    struct Asked;
    bool free();  // (false: one goes on, and that is said)
    void named(const std::string& rev, std::function<void(const std::string& name, const std::string& commit)> then);
    void commands(const std::shared_ptr<Asked>& a);
    void begin(const std::shared_ptr<Asked>& a);
    void rerun(const FeedRun& r);
    void show(const std::string& id);
    void clean(const std::string& id);
    void open();  // (its tab)
    void fill();
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    GitAccess& repo_;
    std::unique_ptr<Data> d_;
};

}  // namespace blit
