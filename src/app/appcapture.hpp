#pragma once
// "Capture a frame" under a Metal capture preset, and the Capture tab
// (appcapture.cpp): a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class CaptureFeature {
public:
    explicit CaptureFeature(AppCore& core) : core_(core) {}
    bool busy() const;
    void frame();                        // a capture preset's "Capture a frame"
    void sync();
    void settle();  // (the tests: the capture waited for)

private:
    struct CaptureUi;
    AppCore& core_;
    std::shared_ptr<CaptureUi> captureui_;  // (made the first time)
};

}  // namespace blit
