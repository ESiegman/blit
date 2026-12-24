#pragma once
// "Download a DevDocs set…" (appdevdocs.cpp): a feature of its own, through
// the parts of AppCore it takes.
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

struct DevDocs;
class DocNames;

class DevDocsFeature {
public:
    DevDocsFeature(PanelHost& panels, Status& status, Workspace& workspace) : panels_(panels), status_(status), workspace_(workspace) {}
    ~DevDocsFeature();
    void choose();
    void done();
    bool open(const std::string& slug, const std::string& path, const std::string& title = {});
    bool lookup(const std::vector<std::string>& slugs, const std::string& name);
    // (Worker's calls, for "Search the documentation".) The sets downloaded
    // and when each was; and their entries, added.
    static std::string names_stamp();
    static void names(DocNames* to);
    bool busy() const;  // (a fetch of DevDocs' under way, or ended and not yet taken)

private:
    void fetch(const std::string& what, const std::string& slug, const std::string& script);
    DevDocs& sets();  // (the sets downloaded, read the first time)
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    std::shared_ptr<DevDocs> sets_;
};

}  // namespace blit
