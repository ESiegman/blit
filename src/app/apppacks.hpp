#pragma once
// "Find the pack for this chip…" (apppacks.cpp): a feature of its own,
// through AppCore.
#include "appcore.hpp"

namespace blit {

struct PackRef;

class PacksFeature {
public:
    explicit PacksFeature(AppCore& core) : core_(core) {}
    void find();
    void done();
    bool busy() const;

private:
    struct PackJob;
    void index(const std::string& chip);
    void list(const std::string& chip);
    void take(const PackRef& ref, const std::string& chip, const std::string& root, const std::string& config);
    AppCore& core_;
    std::shared_ptr<PackJob> job_;
};

}  // namespace blit
