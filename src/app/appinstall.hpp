#pragma once
// Installing what a feature found missing, on the machine it was missing
// from (install.hpp): each program a warning names offered once, the steps
// run there on a thread: a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class InstallFeature {
public:
    explicit InstallFeature(AppCore& core) : core_(core) {}
    void sync();                                            // (each turn of the loop: new ones offered)
    void offer(const std::string& key, const std::string& host);
    void list();                                            // the command: every one offered, to choose
    void done();                                            // (Wake::kInstall: a plan or a run has ended)
    std::string dump();                                     // (tests)
    bool idle() const;                                      // (tests) nothing being asked about or installed
    std::string plan_dump(const std::string& key, const std::string& host);  // (tests) the way there, asked now

private:
    struct InstallUi;
    AppCore& core_;
    std::shared_ptr<InstallUi> install_;
};

}  // namespace blit
