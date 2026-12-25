#pragma once
// "Git: Review the changes in call order…" and "Git: Mark a function of the
// review as reviewed (on or off)…" (appcallorder.cpp): a feature of its own,
// through the parts of AppCore it takes.
#include <map>
#include <memory>
#include <set>
#include <stop_token>
#include <string>
#include <vector>

#include "common.hpp"
#include "debugaccess.hpp"
#include "gitaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct GrammarSource;
struct SyntaxOptions;

class CallOrderFeature {
public:
    CallOrderFeature(PanelHost& panels, Status& status, Workspace& workspace, GitAccess& repo, TaskRunner& tasks, DebugAccess& debug)
        : panels_(panels), status_(status), workspace_(workspace), repo_(repo), tasks_(tasks), debug_(debug) {}
    void pick();                       // "Git: Review the changes in call order…"
    void mark();                       // "Git: Mark a function of the review as reviewed (on or off)…"

private:
    struct Changed;
    void show(const std::string& rev);
    static Changed changed_functions(const std::string& root, const std::map<std::string, std::set<u32>>& changed, const SyntaxOptions& so, const std::vector<GrammarSource>& own,
                                     const std::stop_token& stop);
    void reach(const std::string& rev, const std::string& base, const std::string& root, const std::string& branch, std::shared_ptr<Changed> c);
    void report(const std::string& rev, const std::string& base, const std::string& root, const std::string& branch, const Changed& c, bool looked);
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    GitAccess& repo_;
    TaskRunner& tasks_;
    DebugAccess& debug_;
};

}  // namespace blit
