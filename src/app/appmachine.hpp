#pragma once
// The Machine tab: this machine's (or a host's) CPU, memory, swap, free
// space and busiest processes, and each GPU's, looked at once a second
// while it is on show: a feature of its own, through AppCore.
#include <SDL3/SDL_events.h>

#include "appcore.hpp"

namespace blit {

class Font;
class UiPaint;
struct FrameDesc;
struct Theme;

class MachineFeature {
public:
    explicit MachineFeature(AppCore& core) : core_(core) {}
    void choose();
    bool busy() const;
    void done();
    void fill(Doc& d);
    void marks(FrameDesc& fd, UiPaint& ui, const Theme& theme, const Font& font, float scale);  // (each frame) the Machine tab's meters and strips, painted over their cells
    bool key(const SDL_KeyboardEvent& k);
    void shown();
    std::string dump(const std::string& arg);
    void wait(u64 n, bool more = false);

private:
    struct MachineUi;
    void open(const std::string& host);
    AppCore& core_;
    std::shared_ptr<MachineUi> state_;
    std::string killed_;  // (the tests: the last K's pid and signal)
};

}  // namespace blit
