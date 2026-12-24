#pragma once
// "Git: Absorb staged fixes into their commits" (appgitabsorb.cpp): a
// feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "gitaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"

namespace blit {

class GitAbsorbFeature {
public:
    GitAbsorbFeature(BufferAccess& docs, PanelHost& panels, Status& status, GitAccess& repo) : docs_(docs), panels_(panels), status_(status), repo_(repo) {}
    void show();
    bool key(const SDL_KeyboardEvent& k);
    std::string dump();

private:
    struct Ui;
    void fill(int hunk);
    void apply();
    void apply_checked();  // (once what is staged has been looked at for secrets)
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    GitAccess& repo_;
    std::shared_ptr<Ui> ui_;
};

}  // namespace blit
