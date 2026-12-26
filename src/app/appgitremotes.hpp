#pragma once
// "Git: Remotes…" and "Git: Add a remote…" (appgitremotes.cpp): a feature
// of its own, through the parts of AppCore it takes.
#include <functional>
#include <string>
#include <vector>

#include "gitaccess.hpp"
#include "gitremotes.hpp"
#include "inputaccess.hpp"
#include "status.hpp"

namespace blit {

class GitRemotesFeature {
public:
    GitRemotesFeature(Status& status, GitAccess& repo, InputAccess& input) : status_(status), repo_(repo), input_(input) {}
    void list();
    // A new one's name and address asked for; then the Git tab's action
    // `then` ("push", "forcepush") done to it ("": it is offered to be fetched).
    void add(const std::string& then = {});

private:
    void read(std::function<void(const std::vector<GitRemote>&)> then);
    void ask_address(const std::string& prompt, const std::string& typed, std::function<void(const std::string&)> then);
    void change(RemoteChange what, const std::string& name, const std::string& to, const std::string& label, std::function<void()> done);
    void fetch(const std::string& name);
    void menu(const GitRemote& r, const std::vector<GitRemote>& all);
    void rename(const GitRemote& r, const std::vector<GitRemote>& all);
    Status& status_;
    GitAccess& repo_;
    InputAccess& input_;
};

}  // namespace blit
