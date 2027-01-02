#pragma once
// "Check the packages for known vulnerabilities" (appvulns.cpp): a feature
// of its own, through the parts of AppCore it takes.
#include <functional>
#include <string>
#include <vector>

#include "accepted.hpp"
#include "buildscan.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "pythonaccess.hpp"
#include "vulnscan.hpp"
#include "workspace.hpp"

namespace blit {

class VulnsFeature {
public:
    VulnsFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, PythonAccess& python)
        : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), python_(python) {}
    void scan();            // known-vulnerable packages
    // Whether a problem is one of its advisories; that one accepted with a
    // reason and an end date (accepted.hpp), `then` called once it is.
    bool has(const BuildProblem& p) const;
    void accept(const BuildProblem& p, std::function<void()> then);
    // The page of the last check, less what is accepted now, and its title.
    std::string page() const;
    static constexpr const char* kPage = "Vulnerable packages";

private:
    void scan(const std::string& root, const std::string& python);  // (the project's Python, "": none known)
    struct Found {
        VulnHit hit;
        BuildProblem problem;  // (as Problems has it)
    };
    const Found* found(const BuildProblem& p) const;
    static AcceptedFinding finding(const VulnHit& h);
    void tell();  // what was found, less what is accepted, in Problems

    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    PythonAccess& python_;
    u64 problems_ = 0;  // (appvulns.cpp's rows)
    // The last check: of which folder, by which tool, over which files; all
    // it found, accepted or not; the packages pip-audit looked at.
    std::string root_, tool_;
    std::vector<std::string> sources_, looked_;
    std::vector<Found> found_;
};

}  // namespace blit
