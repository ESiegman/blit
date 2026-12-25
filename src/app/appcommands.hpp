// The command list (every command and its keys) and how each area adds its
// own commands to it: App::Commands, App::CommandReg and BLIT_COMMANDS.
//
// Each area's commands are in that area's file, in a block of their own at
// its end:
//
//     BLIT_COMMANDS(Splits, 610) {
//         cmds.own("Close the other splits", {}, [this] { split_only(); });
//         cmds.sent("Split to the right", {key(SDLK_BACKSLASH, kP)});
//     }
//
// The block is a member of App (App::commands_add), so what a command runs
// is written as App's own code is: [this] { save_as(); }, cfg_, notify. The
// command list (App::commands_create, appcommands.cpp) runs every area's
// block, in the order of their numbers (then their names): the command
// search lists them so when nothing is typed. What each command does is a
// line of commanddocs.txt, which docs/commands.md's list is made from. A block is only in a file of
// App's own, one that includes app.hpp (a feature of its own, through
// AppCore, does not: its commands are in appcommands_*.cpp).
#pragma once

#include <SDL3/SDL.h>

#include <algorithm>
#include <functional>
#include <initializer_list>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "app.hpp"
#include "keymods.hpp"

namespace blit {

// Modifiers as the command list knows them: the editor's own (Cmd on a
// Mac, Ctrl elsewhere), Shift, Alt (Option), and Ctrl where it is not the
// editor's own.
enum : u8 { kP = 1, kS = 2, kA = 4, kC = 8 };

struct Chord {
    SDL_Keycode key = 0;
    u8 mods = 0;
};

// Where Cmd is the editor's own key, Ctrl is free for keys of its own;
// elsewhere Ctrl is the editor's (a chord written with Ctrl is that key),
// and the keys of a Mac's Cmd+G go to F3.
inline constexpr bool kMac = kPrimaryMod == SDL_KMOD_GUI;
// Whose keys the blocks below give: this system's, but while the manual's
// list is made, which has a Mac's and the others' both (appreference.cpp).
// A block whose keys differ asks mac_keys(), not kMac or #if.
inline bool g_mac_keys = kMac;
inline bool mac_keys() { return g_mac_keys; }
inline u8 ctl() { return mac_keys() ? kC : kP; }
inline Chord key(SDL_Keycode k, u8 m = 0) { return Chord{k, mac_keys() || !(m & kC) ? m : static_cast<u8>((m & ~kC) | kP)}; }
// Where Vim's modes may have a command's Ctrl key (kCtrlShared, and
// docs/commands.md's "Keys without Cmd"), the keys it has there too.
inline std::vector<Chord> also(std::vector<Chord> keys, std::initializer_list<Chord> more) {
    if (!mac_keys()) keys.insert(keys.end(), more);
    return keys;
}

// Names commands had before, and theirs now (CommandReg::renamed): a
// script's blit.run, a plugin's menu key or a mapping that names one the old
// way still finds it.
inline std::vector<std::pair<std::string_view, std::string_view>>& commands_renamed() {
    static std::vector<std::pair<std::string_view, std::string_view>> list;
    return list;
}

struct App::Commands {
    struct Command {
        std::string title;
        std::vector<Chord> keys;
        bool here = false;              // its keys are handled by command_key
        std::function<void()> run;      // none: its first chord is sent through on_key
        bool waves = false;             // the wave tab's: listed only while one is in front
        bool term = false;              // a terminal's: listed only while one is in front (its keys are the terminal's own: termtabs.cpp)
        bool cells = false;             // a "# %%" cell's: listed only for a notebook or a file of a language with cells (Python, Julia, R, MATLAB)
        u32 needs = 0;                  // what it needs to be offered (App::CommandNeed: set where it is added, and the three above)
        bool main = false;              // what the kind of project or tab it needs is opened for (flashing a board): early in the command search's order there
        std::function<int()> state{};    // one that turns something on or off: whether it is on (the command search says)
        std::vector<Chord> builtin{};    // the keys blit gives it (`keys` are init.lua's blit.keys where it set them)
        bool dev = false;               // a Debug build's alone (left out of the manual)
        bool steps = false;             // it starts, stops or steps a debug session: its keys are its in a terminal too while one is under way
        bool user = false;              // its keys are init.lua's: command_key runs it by them, whoever handled them before
    };
    std::vector<Command> all;
    bool rebound = false;  // init.lua's blit.keys changed some
    std::unordered_map<std::string_view, u32> by_title;  // (each title's place in `all`, made once the list is)
    // What an area said of a command another area adds (CommandReg::need,
    // CommandReg::state), by its name: given to it once every area has
    // added its own. A name here that is no command is a test's failure
    // (command_needs_check), so renaming one cannot quietly drop it.
    std::vector<std::pair<std::string, u32>> needs_later;
    std::vector<std::pair<std::string, std::function<int()>>> states_later;
    // The side panel's tabs a command shows (the panel's own numbers are one
    // more: its first tab, Files, has a command of its own).
    enum : int { kNone = -1, kProblems, kGit, kProfile, kDebug, kBuild };
    static void show_tab(App& a, int tab, bool toggle);
    static void find_next(App& a, bool forward);
    static bool git_ready(App& a);

    // Each area's block (BLIT_COMMANDS), as the files that have one add it
    // when blit starts: its number, its name, and what runs it.
    struct Area {
        int order;
        const char* name;
        void (*add)(App&, CommandReg&);
    };
    static std::vector<Area>& areas() {
        static std::vector<Area> list;  // (a function's own: made when first asked for, whatever file asks first)
        return list;
    }
};

// What an area adds its commands through: cmds in its BLIT_COMMANDS block.
// Each way of adding one gives the command back, so what it needs, or
// whether what it turns on is on, can be said where it is added:
//     cmds.own("Show the schematic", {}, [this] { hdl().schematic(); }).needs |= kNeedFpga;
struct App::CommandReg {
    App& app;
    Commands& list;
    using Command = Commands::Command;

    // One made whole (the wave tab's, for one).
    Command& push(Command cmd) {
        list.all.push_back(std::move(cmd));
        return list.all.back();
    }
    // Keys handled elsewhere: run by sending them.
    Command& sent(std::string title, std::vector<Chord> keys) { return push({std::move(title), std::move(keys), false, nullptr}); }
    // Keys handled here (or none at all), and what they do.
    Command& own(std::string title, std::vector<Chord> keys, std::function<void()> run) { return push({std::move(title), std::move(keys), true, std::move(run)}); }
    // One that the kind of project or tab it needs is opened for (Command::main).
    Command& own_main(std::string title, std::vector<Chord> keys, std::function<void()> run, u32 needs) {
        Command& cmd = own(std::move(title), std::move(keys), std::move(run));
        cmd.needs |= needs;
        cmd.main = true;
        return cmd;
    }
    // A "# %%" cell's.
    Command& in_cells(std::string title, std::vector<Chord> keys, std::function<void()> run) {
        Command& cmd = own(std::move(title), std::move(keys), std::move(run));
        cmd.cells = true;
        return cmd;
    }
    // One that a note's cells have too (appnoterun.hpp).
    Command& in_run_cells(std::string title, std::vector<Chord> keys, std::function<void()> run) {
        Command& cmd = own(std::move(title), std::move(keys), std::move(run));
        cmd.needs |= App::kNeedRunCells;
        return cmd;
    }
    // A terminal's. (Their keys are the terminal's own, there: not the editor's anywhere else.)
    Command& in_term(std::string title, std::vector<Chord> keys, std::function<void()> run) {
        Command& cmd = push({std::move(title), std::move(keys), false, std::move(run)});
        cmd.term = true;
        return cmd;
    }
    // A side panel tab, shown (or, its key again, left).
    Command& tab(std::string title, std::vector<Chord> keys, int which) {
        return own(std::move(title), std::move(keys), [a = &app, which] { Commands::show_tab(*a, which, true); });
    }
    // A git action, as the Git tab has it: the Git tab shows how it goes.
    Command& git_action(std::string title, std::string_view action);
    // One that asks for a name first, in the box that finds things.
    Command& git_named(std::string title, std::string prompt, std::string_view action);
    // A name the command `now` had before (put beside it).
    void renamed(std::string_view was, std::string_view now) {
        auto& r = commands_renamed();
        if (std::ranges::find(r, std::pair{was, now}) == r.end()) r.emplace_back(was, now);
    }
    // What a command another area adds needs, or whether what it turns on
    // is on: for a command added here, say it where it is added instead.
    void need(std::string title, u32 bits) { list.needs_later.emplace_back(std::move(title), bits); }
    void state(std::string title, std::function<int()> on) { list.states_later.emplace_back(std::move(title), std::move(on)); }
};

// An area's block, added to the list's as blit starts (BLIT_COMMANDS).
template <class Area>
struct CommandArea {
    CommandArea(int order, const char* name) {
        App::Commands::areas().push_back({order, name, [](App& a, App::CommandReg& r) { a.commands_add<Area>(r); }});
    }
};

// An area's commands: BLIT_COMMANDS(Name, order) { cmds.own(...); ... }, at
// the end of its file (and in namespace blit). The order places it among the
// others (100 to 9900, spaced so that one can go between: appcommands.cpp's
// commands_create lists them).
#define BLIT_COMMANDS(Name, order)                                     \
    namespace {                                                        \
    struct Name##Area;                                                 \
    }                                                                  \
    template <>                                                        \
    void App::commands_add<Name##Area>(App::CommandReg&);              \
    namespace {                                                        \
    const CommandArea<Name##Area> Name##_area{order, #Name};           \
    }                                                                  \
    template <>                                                        \
    void App::commands_add<Name##Area>(App::CommandReg & cmds)

}  // namespace blit
