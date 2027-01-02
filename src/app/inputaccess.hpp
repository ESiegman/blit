#pragma once
// InputAccess: where the keys go: the keyboard given to a split, Vim (its
// engine, mode and keys), the box at the top's lists and finding in files,
// the command list and its keys, the clipboard, the jumps.
// One of the interfaces AppCore is made of (appcore.hpp): a feature that
// needs no more than these takes them, not the whole of AppCore. App lends
// it (App::Lent, appcore.cpp); calls are from the main thread.
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "actionrank.hpp"
#include "commanduse.hpp"
#include "common.hpp"

struct SDL_KeyboardEvent;
union SDL_Event;

namespace blit {

struct Pane;  // (a split: a token here, kept and given back)
struct FindBox;  // (findbox.hpp)
class Vim;       // (vim.hpp)
struct VimPattern;

// A mapping that starts with a key: its keys, whose it is, and the line that
// made it ("init.lua:12"; "": not known).
struct LedMap {
    std::string lhs, owner, where;
};

class InputAccess {
public:
    virtual ~InputAccess() = default;

    // A command run as the command search runs it, by its title; what ran it.
    virtual bool command_by_title(std::string_view title, RunBy by = RunBy::kButton) = 0;

    // The box at the top saying what it waits for (a list still to come), and
    // whether it is still open, waiting, under that prompt.
    virtual void find_wait(const std::string& what) = 0;
    virtual bool find_waiting(const std::string& prompt) = 0;

    // The cursor's place in the file in front kept in the jump list (before a
    // jump).
    virtual void jump_record() = 0;

    // Whether modal editing is in Normal mode with nothing pending (no count
    // or operator typed).
    virtual bool vim_idle() = 0;

    // The list just opened: Left and Right on a row given to `fn` (true: it
    // took them); its rows put anew, the row `at` chosen.
    virtual void find_on_side(std::function<bool(int, bool)> fn) = 0;
    virtual void find_set_rows(std::vector<std::string> items, size_t at) = 0;

    // The split with the keyboard, as a token a feature does not look into: kept
    // while it opens something elsewhere, and given back (keys_back: the split
    // focused, as a click on it would).
    virtual Pane* keys_split() = 0;

    virtual void keys_back(Pane* split) = 0;

    // What opens next opened in the first split of the text that does not float,
    // not the dock below it: when the keyboard is in the dock, or anyway (a
    // console's tab in front).
    virtual void keys_to_main(bool anyway) = 0;

    // Modal editing's selection in the file in front, if there is one.
    virtual bool vim_selected(u64* lo, u64* hi) = 0;

    // Whether the box at the top or the side panel has the keyboard.
    virtual bool keys_taken_elsewhere() = 0;

    // Whether modal editing's command line (:) is open.
    virtual bool vim_command_line() = 0;

    // Where the cursor is now remembered, to come back to.
    virtual void remember_place() = 0;

    // Whether modal editing takes no key itself now: not in Command, Insert,
    // Replace or Visual mode, waiting for no character and with nothing typed
    // pending.
    virtual bool vim_at_rest() = 0;

    // The keyboard given to the split a file or a view opened now goes to: the
    // one in front, unless that is the terminals' (then the one it was opened
    // from, above it).
    virtual void keys_to_open_target() = 0;

    // The row chosen in the box at the top taken, as Return takes it.
    virtual void find_accept() = 0;

    // The keyboard given to the split beside (the last that is neither the
    // dock nor floating, else a new one to the right, with an empty file).
    virtual void keys_to_split_beside() = 0;

    // The clipboard's text, set and read.
    virtual void clip_set(const std::string& text) = 0;
    virtual std::string clip_get() = 0;
    // A picture on it, as its file's bytes, and the first file here copied in
    // a file manager ("" none).
    virtual std::string clip_picture() = 0;
    virtual std::string clip_file() = 0;
    virtual void clip_put_picture(std::string png) = 0;  // (a PNG's bytes, in place of what was on it)
    virtual void clip_put(const std::string& text) = 0;  // (put there, not kept in its history: clip_set's)
    // Linux's PRIMARY selection, what is selected there. False: there is none
    // (another system, or editor.primary_selection is off).
    virtual bool primary_set(const std::string& text) = 0;
    virtual bool primary_get(std::string* text) = 0;

    // The box that opens files told that a folder there has been listed.
    virtual void find_listed() = 0;

    // Whether modal editing is in Normal mode with nothing half typed (no
    // character awaited, no command begun).
    virtual bool vim_normal_bare() = 0;

    // A list to choose from whose rows come later (find_set_items()), what is
    // typed filtering them (`typed` told it); the box at the top closed
    // (chosen: as a choice closes it).
    virtual void find_live_items(const std::string& prompt, std::function<void(const std::string&)> typed, std::function<void(int)> chose) = 0;
    virtual void find_close(bool chosen) = 0;

    // A key and its modifiers as the commands' keys are written.
    virtual std::string chord_text(u32 key, u16 mod) = 0;

    // The keys a command has now, as written ("Cmd+Option+B"; "": none).
    virtual std::string command_chord(std::string_view title) = 0;

    // Modal editing: Visual mode, where it is on in the tab in front, left as
    // Esc leaves it; whether a command line, a search or a command is half
    // typed (a character awaited, keys begun) or, or_inserting, text is being
    // inserted or replaced.
    virtual void vim_visual_end() = 0;
    virtual bool vim_half_typed(bool or_inserting) = 0;

    // The keyboard given to the first split of files (neither the terminals'
    // nor floating), where it is in one of those.
    virtual void keys_to_files() = 0;

    // For the command menu (appleader.hpp): whether nothing else waits on a
    // key (no find box, no panel with the keyboard, the start page gone);
    // whether modal editing takes the menu's key now (Normal mode, nothing
    // pending), and what it shows it waits on (showcmd, in the text in front,
    // not in Command mode); Vim's keys run on the file in front. The commands:
    // whether one is offered here, exists, how many there are and each one's
    // title, the table of what they need checked, those a chord is a key of;
    // init.lua's and the plugins' mappings (Normal or Visual, any buffer) that
    // start with a key: each one's keys as written and its owner ("":
    // init.lua).
    virtual bool keys_free() = 0;
    virtual bool vim_leader_ready() = 0;
    virtual std::string vim_showcmd() = 0;
    virtual void vim_keys(const std::string& keys) = 0;
    virtual bool command_offered(std::string_view title) = 0;
    virtual bool command_exists(std::string_view title) = 0;
    // Where a menu's items go, the likeliest first (action_order), and why:
    // empty where editor.likeliest_first is off (the order they are written
    // in). An item picked is counted by the same key (actionrank.hpp).
    virtual std::vector<ActionPlace> menu_places(const std::vector<ActionSeen>& items) = 0;
    virtual void menu_picked(const std::string& key) = 0;
    virtual size_t command_count() = 0;
    virtual std::string command_title(size_t id) = 0;
    virtual std::string command_needs_check() = 0;
    virtual std::vector<std::string> commands_with_key(const SDL_KeyboardEvent& k) = 0;
    virtual std::vector<LedMap> maps_led_by(const std::string& key) = 0;

    // blit's own box for Save as, and for opening (kFindOpen, kFindFolder);
    // whether the keys go to the view in front (no find box, no panel with
    // them).
    virtual void save_as_box() = 0;
    virtual void find_box(int mode) = 0;
    virtual bool keys_in_view() = 0;

    // A command's keys as the menus write them; the front file's language's
    // comment start (Vim's comment syntax: "" none), and what opens and
    // closes a comment that has an end (false: the language has none).
    virtual std::string command_keys_shown(std::string_view title, size_t which = 0) = 0;
    virtual std::string comment_left() = 0;
    virtual bool comment_block(std::string* open, std::string* close) = 0;

    // A command's first keys that work where the keyboard is; the command
    // menu.
    virtual std::string command_keys_now(std::string_view title) = 0;
    virtual bool leader_open() = 0;
    virtual void leader_toggle() = 0;

    // The cursor shown at once (no scrolling there); Vim's mode (Vim::Mode);
    // Vim's selection.
    virtual void cursor_jumped() = 0;
    virtual int vim_mode() = 0;

    // The box: its list's headings, its Option keys, what its rows are
    // matched with, and the typed taken as if typed; Search everywhere's
    // open and its rows made again; the files read again when it opens;
    // Search in files for a word.
    virtual void find_headings(std::vector<bool> heads) = 0;
    virtual void find_on_alt(std::function<bool(u32 key)> fn) = 0;  // (key: an SDL_Keycode)
    virtual void find_filter_by(std::function<std::string(const std::string&)> fn) = 0;
    virtual bool find_typed(const char* text) = 0;
    virtual std::string find_typed_text() = 0;
    // (The symbols "@" or "#" asked for in Go to file: App::find_sigil, find_none.)
    virtual char find_sigil() = 0;
    virtual bool find_none(const std::string& why) = 0;
    virtual bool find_everywhere_open() = 0;
    virtual void find_everywhere_rebuild() = 0;
    virtual void find_stale() = 0;
    virtual void find_in_files(const std::string& word) = 0;

    // The find box asking for any name (a file to write), the typed text set,
    // a tab picked.
    virtual void ask_any_name() = 0;
    virtual void find_on_tab(std::function<void(const std::string&)> tab) = 0;
    virtual void find_set_typed(const std::string& text) = 0;

    // An event handled as if it came (a click the tests make); whether a
    // command's keys are being sent.
    virtual void handle_event(const SDL_Event& e) = 0;
    virtual bool command_sending() = 0;

    // What finding in the file and Search in files ask (appfind.hpp): the
    // box's state; the box opened for a purpose (App::kFind*) with what is
    // typed in it; what is typed read again; whether its rows answer what is
    // typed (waiting up to wait_ms for them); a word said as the box says it
    // (Vim's bottom line, with its modes on); the editor's selection shown to
    // Vim's mouse.
    virtual FindBox& find_state() = 0;
    virtual void find_box_typed(int mode, const std::string& typed) = 0;
    virtual void find_query() = 0;
    virtual bool find_current(int wait_ms) = 0;
    virtual void find_say(const std::string& text) = 0;
    virtual void vim_mouse() = 0;

    // What snippets and Vim ask (appsnippet.hpp, appvim.hpp): Vim's engine
    // (App's: the editor and the scripts use it too), and what it asked for
    // carried out after keys (a save, a split, :ls ...); a level of
    // indentation in the file in front.
    virtual Vim& vim_engine() = 0;
    virtual void vim_after(u32 result) = 0;
    virtual std::string indent_unit() = 0;

    // The jumps as a state file keeps them, and taken from one; what the find
    // box lights in the file in front.
    virtual std::string jumps_text() = 0;
    virtual void jumps_take(std::string_view text) = 0;
    virtual const VimPattern* find_highlight() = 0;
};

}  // namespace blit
