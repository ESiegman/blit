// The terminals' split, as App keeps it: which pane it is, and the pane
// itself while it is hidden (appterm.cpp) or before it is called up in the
// drawer (appdrawer.cpp).
#pragma once
#include <memory>
#include <string>

#include "app.hpp"

namespace blit {

// The split along the bottom where Ctrl+` shows the terminals and the
// build's output runs (below). Hidden, it is out of the arrangement but
// whole, here: its terminals keep running, and it comes back as it was.
struct App::TermDock {
    u64 id = 0;      // its pane (0: none made yet)
    u64 below = 0;   // the pane it is below, to go back below
    u64 back = 0;    // the pane the keyboard came from, to give it back to
    u64 term = 0;    // the terminal it last had the keyboard on
    std::unique_ptr<Pane> away;  // while hidden
    float room = 0.3f;           // its share of the height
    static void enter(App& a, bool fresh, const std::string& dir_given = {});
};

}  // namespace blit
