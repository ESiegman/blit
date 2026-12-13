#pragma once
// Spelling (appspell.cpp, spell.hpp): the words of the text in front
// checked as it is drawn, the wrong ones underlined, Option+Enter on one: a
// feature of its own, through AppCore.
#include <memory>
#include <string>

#include "appcore.hpp"

namespace blit {

struct FrameDesc;

class SpellFeature {
public:
    explicit SpellFeature(AppCore& core) : core_(core) {}
    void marks(FrameDesc& fd);
    void take();
    int wait_ms() const;
    bool fix();
    std::string not_checked();  // why nothing checks spelling here ("": it is checked, or not known yet)
    std::string dump();

private:
    AppCore& core_;
    std::shared_ptr<struct SpellWork> work_;
    std::shared_ptr<struct SpellUi> spell_;
};

}  // namespace blit
