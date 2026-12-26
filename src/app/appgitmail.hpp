#pragma once
// "Git: Send patches by mail…" (appgitmail.cpp): a feature of its own,
// through the parts of AppCore it takes.
#include <string>
#include <vector>

#include "gitaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

class GitMailFeature {
public:
    GitMailFeature(Status& status, GitAccess& repo, TaskRunner& tasks) : status_(status), repo_(repo), tasks_(tasks) {}
    void pick();  // a folder of patches asked for
    // These patches (paths as the repository's machine names them), saved in `dir`.
    void send(const std::string& root, const std::string& dir, std::vector<std::string> files);

private:
    void ask_to(std::vector<std::string> files, const std::string& typed);
    void said(const std::string& what, int level, const std::string& output);
    void look(std::vector<std::string> files, const std::string& to, const std::string& cc);
    void post(std::vector<std::string> files, const std::string& to, const std::string& cc);
    Status& status_;
    GitAccess& repo_;
    TaskRunner& tasks_;
    std::string root_, to_, cc_, dir_;  // (who the last ones of that repository went to, and the folder they were in)
};

}  // namespace blit
