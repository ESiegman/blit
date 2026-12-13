#pragma once
// A CubeMX project (.ioc) shown as its pins and clocks, its package drawn,
// and CubeMX's code generated (appioc.cpp): a feature of its own, through
// AppCore.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "appcore.hpp"

namespace blit {

class IocFeature {
public:
    explicit IocFeature(AppCore& core) : core_(core) {}
    void show();
    bool open(const std::string& path);
    void done();
    bool busy() const;
    bool key(const SDL_KeyboardEvent& k);
    std::string dump(const std::string& what);

private:
    struct IocUi;
    void find_mcu();
    void fill(i64 at);
    void paint();
    void save();
    void fetch();
    void generate();
    AppCore& core_;
    std::shared_ptr<IocUi> iocui_;
};

}  // namespace blit
