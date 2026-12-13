#pragma once
// "Show the values beside the function (projection boxes)" (appproj.cpp): a
// feature of its own, through AppCore.
#include <memory>
#include <string>
#include <vector>

#include "appcore.hpp"
#include "frame.hpp"
#include "grid.hpp"

namespace blit {

class ProjFeature {
public:
    explicit ProjFeature(AppCore& core) : core_(core) {}
    void toggle();
    void tick();
    int wait_ms() const;
    void marks(FrameDesc& fd);
    std::string dump();

private:
    struct ProjUi;
    ProjUi& ui();
    void run();
    AppCore& core_;
    std::shared_ptr<ProjUi> proj_;
    std::vector<GridNote> notes_[kMaxViews];
};

}  // namespace blit
