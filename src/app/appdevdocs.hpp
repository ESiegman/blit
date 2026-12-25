#pragma once
// "Download a DevDocs set…" (appdevdocs.cpp): a feature of its own, through
// the parts of AppCore it takes.
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct DevDocs;
class DocNames;

class DevDocsFeature {
public:
    DevDocsFeature(PanelHost& panels, Status& status, Workspace& workspace, TaskRunner& tasks) : panels_(panels), status_(status), workspace_(workspace), tasks_(tasks) {}
    void choose();
    // A set's page (false: no such set): at once, or once the set's pages
    // have been looked through on a worker, the first time.
    bool open(const std::string& slug, const std::string& path, const std::string& title = {});
    bool lookup(const std::vector<std::string>& slugs, const std::string& name);
    // (Worker's calls, for "Search the documentation".) The sets downloaded
    // and when each was; and their entries, added.
    static std::string names_stamp();
    static void names(DocNames* to);
    bool busy() const;  // (a fetch of DevDocs' under way, or ended and not yet taken; a set's pages being looked through)

private:
    void fetch(const std::string& script, std::function<void(const std::string& out, const std::string& why)> then);
    void choose_of(const std::string& out, const std::string& why);  // (DevDocs' list of its sets)
    void downloaded(const std::string& slug, const std::string& why);
    DevDocs& sets();  // (the sets downloaded, read the first time)
    void show(const std::string& slug, const std::string& path, const std::string& title);
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    TaskRunner& tasks_;
    std::shared_ptr<DevDocs> sets_;
};

}  // namespace blit
