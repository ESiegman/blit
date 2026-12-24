#pragma once
// The code checked against sets of rules (apprulecheck.cpp): the project's
// own and shared ones, and the CERT C and C++ standards; and their findings
// waived. A feature of its own, through the parts of AppCore it takes.
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class RuleCheckFeature {
public:
    RuleCheckFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, SessionAccess& session);
    ~RuleCheckFeature();

    void check_rules();           // the rule files of the project and the shared ones
    void check_cert(bool whole);  // CERT C and C++: the project, or the file in front
    void waive();                 // the finding picked in Problems, or at the cursor
    bool busy() const;            // (the tests: a check has not told its findings yet)

private:
    struct Check;  // one of the two: its last run and what it found
    struct Ask;    // a run on its way

    std::string project(const char* what);  // the folder to check ("": there is none, and the user was told)
    void run(std::shared_ptr<Ask> ask);
    void read(std::shared_ptr<Ask> ask);
    void tell(Check& c);                    // its findings, less the waived ones, in Problems
    void tell_waivers(const std::string& root);  // the waivers' own problems

    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    SessionAccess& session_;
    std::unique_ptr<Check> rules_, cert_;
    u64 waiver_problems_ = 0;
};

}  // namespace blit
