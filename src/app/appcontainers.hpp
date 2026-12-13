#pragma once
// "Show the containers" (appcontainers.cpp): a tab of a machine's
// containers, images and compose projects, to start, stop, inspect and
// shell into, a feature of its own, through AppCore.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>
#include <vector>

#include "appcore.hpp"

namespace blit {

class ContainersFeature {
public:
    explicit ContainersFeature(AppCore& core) : core_(core) {}
    bool busy() const;
    void open();
    void done();
    bool key(const SDL_KeyboardEvent& k);
    void shown();
    std::string dump();

private:
    struct ContainersUi;
    void list(Doc& d);
    void watch(Doc& d);  // (its engine's events and stats, once the first list has said which)
    void fill(Doc& d);
    void act(Doc& d, std::vector<std::string> args, const std::string& said);
    void inspect(Doc& d, const std::string& what, const std::string& name);
    AppCore& core_;
    std::shared_ptr<ContainersUi> ui_;
};

}  // namespace blit
