#pragma once
// "Add a library to the project…" (appfwlibs.cpp): a feature of its own,
// through AppCore.
#include "appcore.hpp"

namespace blit {

class FwLibsFeature {
public:
    explicit FwLibsFeature(AppCore& core) : core_(core) {}
    bool system_task(BuildTask* build, BuildTask* compile_db);
    void add(const std::string& query = {});

private:
    void search_run(const std::string& query);
    void found(const std::string& system, const std::string& query, const std::string& out, bool ok);
    void install_run(const std::string& system, const struct FwLib& lib);
    AppCore& core_;
};

}  // namespace blit
