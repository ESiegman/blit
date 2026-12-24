// The commands of bookmarks and of macros edited as text, and the side
// panel's Bookmarks tab (the drawer's too): appbookmarks.cpp, appmacros.cpp.
#include <SDL3/SDL.h>

#include "app.hpp"
#include "appbookmarks.hpp"
#include "appcommands.hpp"
#include "appmacros.hpp"
#include "apppanel.hpp"

namespace blit {

BLIT_COMMANDS(Bookmarks, 432) {
    cmds.own("Bookmark this line\xE2\x80\xA6", {}, [this] { bookmarks().here(); }).needs |= kNeedText;
    cmds.own("Remove the bookmark on this line", {}, [this] { bookmarks().remove_here(); }).needs |= kNeedText;
    cmds.own("Go to the next bookmark", {}, [this] { bookmarks().step(1); });
    cmds.own("Go to the previous bookmark", {}, [this] { bookmarks().step(-1); });
    cmds.own("Show Bookmarks", {}, [this] { panel_show_named("Bookmarks"); });
    cmds.own("Edit a macro\xE2\x80\xA6", {}, [this] { macros().pick(); });
}

// The side panel's Bookmarks tab, the drawer's too.
BLIT_PANEL(Bookmarks, 1100) {
    tab.icon = 0xF02E;  // (a ribbon)
    tab.mark = "K";
    tab.shown = [this] { bookmarks().shown(); };
    tab.gen = [this] { return std::array<u64, 2>{bookmarks().gen(), 0}; };
    tab.key = [this](const SDL_KeyboardEvent& k) { return bookmarks().key(k); };
    tab.click = [this](int row, int, const SDL_MouseButtonEvent& b) {
        bookmarks().click(row, b);
        return true;
    };
    tab.wheel = [this](float dy) { bookmarks().wheel(dy); };
    tab.draw = [this](PanelDraw& d) { bookmarks().draw(d.box, d.font, d.focus, d.name_at); };
}

}  // namespace blit
