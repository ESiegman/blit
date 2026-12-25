#pragma once
// "Find the pack for this chip…" (apppacks.cpp): a feature of its own,
// through the parts of AppCore it takes.
#include "boardaccess.hpp"
#include "buildaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct PackRef;

class PacksFeature {
public:
    PacksFeature(Status& status, Workspace& workspace, BuildAccess& build, BoardAccess& board, TaskRunner& tasks)
        : status_(status), workspace_(workspace), build_(build), board_(board), tasks_(tasks) {}
    void find();
    bool busy() const { return busy_; }

private:
    struct PackJob;
    void index(const std::string& chip);
    void list(const std::string& chip);
    std::string index_url() const;
    void take(const PackRef& ref, const std::string& chip, const std::string& root, const std::string& config);
    void taken(const PackJob& j);
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    BoardAccess& board_;
    TaskRunner& tasks_;
    bool busy_ = false;  // (the index or a pack is being fetched)
};

}  // namespace blit
