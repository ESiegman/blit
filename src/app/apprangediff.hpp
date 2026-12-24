#pragma once
// "Git: Compare two versions of the branch, commit by commit"
// (apprangediff.cpp): a feature of its own, through the parts of AppCore it
// takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "gitaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"

namespace blit {

class RangeDiffFeature {
public:
    RangeDiffFeature(BufferAccess& docs, PanelHost& panels, Status& status, GitAccess& repo) : docs_(docs), panels_(panels), status_(status), repo_(repo) {}
    void pick();
    bool key(const SDL_KeyboardEvent& k);
    std::string dump();

private:
    struct Ui;
    void compare(const std::string& was, const std::string& now, const std::string& said);
    void fill(i64 line);
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    GitAccess& repo_;
    std::shared_ptr<Ui> ui_;
};

}  // namespace blit
