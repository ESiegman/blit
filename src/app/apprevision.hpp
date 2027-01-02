#pragma once
// The one list that every Git question for a commit, a branch or a tag asks
// with (apprevision.cpp): asked for through GitAccess::git_choose.
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "gitaccess.hpp"
#include "revisions.hpp"
#include "status.hpp"

namespace blit {

class InputAccess;

class RevisionChooser {
public:
    RevisionChooser(Status& status, InputAccess& input, GitAccess& repo) : status_(status), input_(input), repo_(repo) {}
    // `narrowed`: what History is narrowed to, as the commits listed are ("": nothing).
    void open(RevisionAsk ask, const RevisionsKnown& known, const std::string& root, const std::string& narrowed);

private:
    struct Box;
    std::string filter(const std::shared_ptr<Box>& box, const std::string& typed);
    void show(const std::shared_ptr<Box>& box, const std::string& rev, const std::string& about = {});
    void look(const std::shared_ptr<Box>& box);
    void give(const Box& box);
    void answer(const std::shared_ptr<Box>& box, const std::string& rev, bool typed);

    Status& status_;
    InputAccess& input_;
    GitAccess& repo_;
    std::shared_ptr<Box> box_;       // the list open (null: none)
    std::string root_;               // the repository `used_` is of
    std::vector<std::string> used_;  // the revisions chosen there, the last first
};

}  // namespace blit
