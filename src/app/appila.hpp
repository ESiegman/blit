#pragma once
// "Show the ILA" and "Show the VIO probes" (appila.cpp): a feature of its
// own, through AppCore.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "appcore.hpp"

namespace blit {

class IlaFeature {
public:
    explicit IlaFeature(AppCore& core) : core_(core) {}
    void show(bool vio = false);
    int wait_ms() const;
    void tick();
    bool key(const SDL_KeyboardEvent& k);
    bool busy() const;
    std::string dump();

private:
    struct IlaUi;
    void read(bool connect);
    void send_set(const std::string& tcl);  // (a change sent to Vivado, then the state read again)
    void capture(bool now);
    void program();
    void fill(i64 line);
    bool doc(const Doc& d) const;
    AppCore& core_;
    std::shared_ptr<IlaUi> ui_;
};

}  // namespace blit
