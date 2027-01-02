#pragma once
// The command menu (appleader.cpp): a key (editor.leader, \ unless set) that
// opens a card of every command by mnemonic, a group of more keys or what a
// key does under each, typed or clicked; and what can follow Vim's own
// prefixes (g, z, [, ], Ctrl-W, gr, the operators) once they have waited a
// moment. A feature of its own, through the parts of AppCore it takes.
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <SDL3/SDL_events.h>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "scriptaccess.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

struct FrameDesc;
struct KeyConflict;  // (commandcheck.hpp)

class LeaderFeature {
public:
    LeaderFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, ScriptAccess& scripts, FrameAccess& frame,
                  LayoutAccess& layout, InputAccess& input);
    ~LeaderFeature();
    LeaderFeature(const LeaderFeature&) = delete;
    LeaderFeature& operator=(const LeaderFeature&) = delete;

    // Every command that has a key in the menu: the keys after the menu's
    // own, its words, the command it runs (none: a group, Vim's keys, or a
    // function of blit's), in the order the tree is written (the menu bar's).
    struct CommandLeaf {
        std::string keys, label, command;
        bool group = false;
    };
    static std::vector<CommandLeaf> command_tree();
    // The groups the Notes window has not, by their first keys: building,
    // debugging, profiling, boards (a command in another group too is there).
    static constexpr std::string_view kNotInNotes = "rdhpWTC";
    // The menu is the Notes window's from now on: a key each at its top for
    // a new note, a link, today's note, finding and the tasks (said once,
    // before it is first asked for).
    static void for_notes();

    // Whether the menu is open; opened (or shut) whatever the mode (its
    // chord, the toolbar's button, the menu bar); text typed (the menu's
    // key opening it, or a key while it is open); a key with no text (Esc,
    // Backspace up a level, a page of a long group; a chord shuts it: true
    // if the chord was its own); the open tabs to pick from.
    bool open() const;
    void toggle();
    bool text(const char* text);
    bool key(const SDL_KeyboardEvent& k);
    void buffers();

    // The card drawn (or the hints after a prefix of Vim's that has
    // waited); how long until such a prefix's hints are due (-1: none
    // waits); the mouse on the card (a click outside shuts it).
    void layout(int w, int h, FrameDesc& fd);
    int wait_ms() const;
    bool mouse_down(const SDL_MouseButtonEvent& b);
    bool mouse_motion(const SDL_MouseMotionEvent& m);

    // For the tests and the screenshots: keys after the menu's key; what
    // it shows (or where its card was drawn); a click on a key's row ("":
    // the heading's first cap); every command it names that does not
    // exist and every one it leaves out. For the keys' report: the
    // plugins' keys over blit's own, and the mappings its key shadows.
    void press(const std::string& keys);
    std::string dump(bool want_box = false);
    bool click(const std::string& key);
    std::string check();
    std::vector<KeyConflict> conflicts();

private:
    struct Ui;
    bool ready();
    void begin();
    void end();
    void take(const std::string& key);
    Ui& menu();

    BufferAccess& docs_;

    PanelHost& panels_;

    Status& status_;

    Workspace& workspace_;

    ScriptAccess& scripts_;

    FrameAccess& frame_;

    LayoutAccess& layout_;

    InputAccess& input_;
    std::unique_ptr<Ui> menu_;
};

}  // namespace blit
