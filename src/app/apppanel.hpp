// The side panel's tabs (the panel itself: apppanel.cpp), and how each area
// adds its own: App::PanelTab, App::PanelDraw and BLIT_PANEL.
//
// Each tab is in its area's file, in a block of its own at its end:
//
//     BLIT_PANEL(Git, 300) {
//         tab.icon = 0xE725;  // (a branch, in a Nerd Font)
//         tab.mark = "G";
//         tab.key = [this](const SDL_KeyboardEvent& k) { return git().panel_key(k); };
//         tab.draw = [this](PanelDraw& d) { git().panel_draw(d.box, d.focus); };
//     }
//
// The block is a member of App (App::panel_add), so its hooks are written as
// App's own code is: [this] { ... }, cfg_, git(). The panel (App::panel_create,
// apppanel.cpp) runs every area's block when it is made, in the order of
// their numbers (then their names): its tab bar shows them so, and a tab's
// number (App::panel_tab(), as AppCore and blit.layout know it) is its place
// there. The Name is the tab's: as its tab shows it and a session keeps it.
// A plugin's tab (blit.panel) is not one of these: it comes after them all.
#pragma once

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "app.hpp"

namespace blit {

struct TextBox;
struct FileIcon;
enum class UiIcon : u8;

// What a tab draws its rows with (App::panel_layout makes it, each time the
// panel's cells are made again).
struct App::PanelDraw {
    TextBox& box;
    Font& font;
    u32 cols, rows;
    bool focus;     // the panel has the keyboard
    bool ui_names;  // names in the UI typeface (the studio frame): put them with name_at and words_at
    const std::string& open_file;  // the file in front (its full path)
    // A name, cut to `fits` columns; words, giving the column after them; a
    // UI icon (the studio frame's); a file's icon.
    std::function<void(u32 r, u32 c, const std::string& text, u32 fits, Ink in)> name_at;
    std::function<u32(u32 r, u32 c, std::string_view text, Ink in, u32 fits)> words_at;
    std::function<void(u32 r, u32 c, UiIcon which, Ink in)> icon_at;
    std::function<void(u32 r, u32 c, const FileIcon& ic)> icon;
};

// One of the side panel's tabs: how it is named, and what it does. Every hook
// may be left out.
struct App::PanelTab {
    std::string name;    // its tab's name, and a session's (BLIT_PANEL's Name)
    u32 icon = 0;        // what its tab shrinks to when the names do not all fit: its icon in a Nerd Font,
    const char* mark = "?";  // else this
    bool program = false;    // it offers the program the build made: drawn again as that changes
    std::function<void()> shown;  // made the tab shown
    std::function<void()> frame;  // before each frame, while it is shown (whether or not it is drawn again)
    // Keys while the panel has the keyboard: key_first before the panel's own
    // (Esc, Ctrl+Tab, j and k), key after them. True: used. (A key no hook
    // used still keeps plain keys from the text: shortcuts go on to the editor.)
    std::function<bool(const SDL_KeyboardEvent&)> key_first, key;
    // Text typed while the panel has the keyboard: what it says is the panel's
    // answer. (Without one, the text goes to a name being typed, if one is.)
    std::function<bool(std::string_view)> text;
    // A click on its rows (row 0 is the tab bar: the panel's own), and the
    // wheel over them (the rows to go by; up is more).
    std::function<bool(int row, int col, const SDL_MouseButtonEvent&)> click;
    std::function<void(float dy)> wheel;
    std::function<void(PanelDraw&)> draw;
    // What it shows: drawn again when any of these changes.
    std::function<std::array<u64, 2>()> gen;
    std::function<void(float (&out)[32][4])> palette;  // a tab that shows values: the palette their inks are in (App::value_palette)
    // Drawn over the panel, after it (in pixels: under the tab bar).
    std::function<void(int x, int y, int w, int h, bool focus)> paint;

    std::array<u64, 2> drawn{};  // (gen, as last drawn)
};

// Each area's tab (BLIT_PANEL), as the files that have one add it when blit
// starts: its number, its name, and what makes it.
struct App::PanelArea {
    int order;
    const char* name;
    void (*add)(App&, PanelTab&);
    static std::vector<PanelArea>& all() {
        static std::vector<PanelArea> list;  // (a function's own: made when first asked for, whatever file asks first)
        return list;
    }
    // In the tab bar's order: by their numbers, then their names.
    static std::vector<PanelArea> sorted() {
        std::vector<PanelArea> list = all();
        std::ranges::stable_sort(list, [](const PanelArea& a, const PanelArea& b) { return a.order != b.order ? a.order < b.order : std::string_view(a.name) < b.name; });
        return list;
    }
};

template <class Area>
struct PanelAreaReg {
    PanelAreaReg(int order, const char* name) {
        App::PanelArea::all().push_back({order, name, [](App& a, App::PanelTab& t) { a.panel_add<Area>(t); }});
    }
};

// An area's tab: BLIT_PANEL(Name, order) { tab.icon = ...; tab.draw = ...; },
// at the end of its file (and in namespace blit). The order places it among
// the others (100 to 900 today; a tab's number is its place, so a new one
// goes after those AppCore names by number: Files 0 to Targets 7).
#define BLIT_PANEL(Name, order)                                         \
    namespace {                                                         \
    struct Name##Panel;                                                 \
    }                                                                   \
    template <>                                                         \
    void App::panel_add<Name##Panel>(App::PanelTab&);                   \
    namespace {                                                         \
    const PanelAreaReg<Name##Panel> Name##_panel{order, #Name};         \
    }                                                                   \
    template <>                                                         \
    void App::panel_add<Name##Panel>(App::PanelTab & tab)

}  // namespace blit
