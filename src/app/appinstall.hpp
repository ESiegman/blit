#pragma once
// Installing what a feature found missing, on the machine it was missing
// from (install.hpp): each program a warning names offered once, the steps
// run there on a thread: a feature of its own, through the parts of AppCore
// it takes.
#include <memory>

#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

class InstallFeature {
public:
    InstallFeature(Status& status, TaskRunner& tasks) : status_(status), tasks_(tasks) {}
    void sync();                                            // (each turn of the loop: new ones offered)
    void offer(const std::string& key, const std::string& host);
    void list();                                            // the command: every one offered, to choose
    std::string dump();                                     // (tests)
    bool idle() const;                                      // (tests) nothing being asked about or installed
    std::string plan_dump(const std::string& key, const std::string& host);  // (tests) the way there, asked now

private:
    struct InstallUi;
    void planned(const struct InstallPlan& p, const struct InstallHost& h);  // how it is installed is known: asked first
    void ran(const InstallPlan& p, const std::string& why, const std::string& log, bool stopped);
    void installing(const std::string& k, const std::string& text);  // said, with a Stop for the one of that key
    void stop(const std::string& k);
    Status& status_;
    TaskRunner& tasks_;
    std::shared_ptr<InstallUi> install_;
};

}  // namespace blit
