#pragma once
// "Show the stack depth" (appstack.cpp): a feature of its own, through
// AppCore.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "appcore.hpp"

namespace blit {

class StackGraph;

class StackFeature {
public:
    explicit StackFeature(AppCore& core) : core_(core) {}
    std::shared_ptr<const StackGraph> graph() const;  // (the stack depths last worked out, if any)
    void show();
    void done();
    bool busy() const;
    bool key(const SDL_KeyboardEvent& k);
    std::string dump();

private:
    struct StackUi;
    void fill(i64 at);
    AppCore& core_;
    std::shared_ptr<StackUi> ui_;
};

}  // namespace blit
