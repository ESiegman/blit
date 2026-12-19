#pragma once
// "Download a DevDocs set…" (appdevdocs.cpp): a feature of its own, through
// AppCore.
#include "appcore.hpp"

namespace blit {

struct DevDocs;

class DevDocsFeature {
public:
    explicit DevDocsFeature(AppCore& core) : core_(core) {}
    ~DevDocsFeature();
    void choose();
    void done();
    bool open(const std::string& slug, const std::string& path, const std::string& title = {});
    bool lookup(const std::vector<std::string>& slugs, const std::string& name);
    void entries(std::vector<std::string>* items, std::vector<std::pair<std::string, std::string>>* where);
    bool busy() const;  // (a fetch of DevDocs' under way, or ended and not yet taken)

private:
    void fetch(const std::string& what, const std::string& slug, const std::string& script);
    DevDocs& sets();  // (the sets downloaded, read the first time)
    AppCore& core_;
    std::shared_ptr<DevDocs> sets_;
};

}  // namespace blit
