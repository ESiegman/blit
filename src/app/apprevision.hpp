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

// A question: what is asked, which revisions answer it, the one it starts on
// ("": the first row), and who hears the answer.
struct RevisionAsk {
    std::string prompt;
    RevisionWants wants;
    std::string start;
    bool typed = true;  // what is typed and no row has is an answer too
    bool hash = false;  // the answer is the commit's whole hash, and one there is
    std::string none;   // said when there is nothing to choose ("": the list opens all the same)
    std::function<void(const std::string& rev)> chose;
};

class RevisionChooser {
public:
    RevisionChooser(Status& status, InputAccess& input, GitAccess& repo) : status_(status), input_(input), repo_(repo) {}
    // `narrowed`: what History is narrowed to, as the commits listed are ("": nothing).
    void open(RevisionAsk ask, const RevisionsKnown& known, const std::string& root, const std::string& narrowed);

private:
    struct Box;
    std::string filter(const std::shared_ptr<Box>& box, const std::string& typed);
    void show(const std::shared_ptr<Box>& box, const std::string& rev);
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
