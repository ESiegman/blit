#pragma once
// "Find the pack for this chip…" (apppacks.cpp): a feature of its own,
// through the parts of AppCore it takes.
#include "boardaccess.hpp"
#include "buildaccess.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

struct PackRef;

class PacksFeature {
public:
    PacksFeature(Status& status, Workspace& workspace, BuildAccess& build, BoardAccess& board)
        : status_(status), workspace_(workspace), build_(build), board_(board) {}
    void find();
    void done();
    bool busy() const;

private:
    struct PackJob;
    void index(const std::string& chip);
    void list(const std::string& chip);
    std::string index_url() const;
    void take(const PackRef& ref, const std::string& chip, const std::string& root, const std::string& config);
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    BoardAccess& board_;
    std::shared_ptr<PackJob> job_;
};

}  // namespace blit
