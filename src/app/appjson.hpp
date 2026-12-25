#pragma once
// JSON as a tree: "Show as a tree" opens a tab of a JSON file's tree, to
// fold, filter, copy from and see as a table (appjson.cpp): a feature of
// its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <unordered_map>

#include "bufferaccess.hpp"
#include "json.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class JsonTreeFeature {
public:
    JsonTreeFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, TaskRunner& tasks)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), tasks_(tasks) {}
    bool busy() const { return working_; }
    void tree_open();
    std::string at(const Doc& d) const;  // (the path of the line the cursor is on: the status bar's)
    const std::string& clip() const { return clip_; }
    bool key(const SDL_KeyboardEvent& k);
    void open_from(const std::string& key, const std::string& name, std::function<bool(std::stop_token, std::string*, std::string*)> read);

private:
    struct Read;
    void taken(Read& x);
    void fill(Doc& d, const std::string& keep);
    static std::string host_of(const std::string& path);
    void filter(u64 doc, const std::string& expr);
    void table(Doc& d, json::Value v, const std::string& path);
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    TaskRunner& tasks_;
    u32 working_ = 0;
    std::unordered_map<std::string, u64> tabs_;  // (each file's tab)
    std::string clip_;  // (what yp, yy copied last: the tests')
};

}  // namespace blit
