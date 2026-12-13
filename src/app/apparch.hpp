#pragma once
// "Show the files that change together", "Show the dependency structure
// matrix" and "Check the architecture against its sketch" (apparch.cpp): a
// feature of its own, through AppCore.
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "appcore.hpp"

namespace blit {

class ArchFeature {
public:
    explicit ArchFeature(AppCore& core) : core_(core) {}
    std::string note(const std::string& path);
    void report(const std::string& name, const std::string& text);
    void coupling_show();
    void dsm_show();
    void reflexion_show();
    void link(const std::string& link);
    void hotspots_show();
    void docs_check();
    void adr_go();
    void adr_cited();

    u64 gen() const { return gen_; }  // (counts up as what it shows of the history changes)

private:
    struct ArchUi;
    ArchUi& ui();
    void history(std::function<void()> then);
    void hotspots_draw(const std::string& root, const std::vector<struct ArchFile>& files, const std::map<std::string, u32>& churn);
    AppCore& core_;
    std::shared_ptr<ArchUi> arch_;
    u64 gen_ = 0;
};

}  // namespace blit
