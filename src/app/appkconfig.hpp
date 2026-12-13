#pragma once
// "Configure the project (Kconfig)" (appkconfig.cpp): a feature of its own,
// through AppCore.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "appcore.hpp"

namespace blit {

struct KcValue;

class KconfigFeature {
public:
    explicit KconfigFeature(AppCore& core) : core_(core) {}
    void open();
    void done();
    bool key(const SDL_KeyboardEvent& k);
    std::string dump();

private:
    struct KcUi;
    void fill(i64 at);
    void set(u32 item, const KcValue& v);
    AppCore& core_;
    std::shared_ptr<KcUi> ui_;
};

}  // namespace blit
