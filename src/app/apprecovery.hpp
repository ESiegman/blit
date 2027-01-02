#pragma once
// "Review the recovered text": what blit kept of tabs with changes not
// saved when it last ended without being asked (unsaved.hpp), against the
// files on disk: one diff in a tab, each change, each file or all of them
// accepted or discarded there (changepick.hpp). It comes up by itself only
// when a text brought back is not what is on disk (App::snap_restore).
//
// A text is either back in its file's tab already, not saved (the file is
// as it was: discarding a change takes it out of the tab, accepting one
// leaves it), or, where the file has changed since, or its tab has changes
// of its own, kept here (`held`: accepting a change puts it in the tab,
// discarding one leaves the tab as it is). Those kept here are written with
// the other unsaved text until each of their changes is decided
// (App::snap_save), so closing the tab, or blit, loses none. The whole of a
// text any of whose changes is discarded is kept for a while besides
// (discarded.hpp): "Bring back discarded text..." has it looked over again.
#include <SDL3/SDL_events.h>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "changepick.hpp"
#include "unsaved.hpp"

namespace blit {

class BufferAccess;
class FrameAccess;
class InputAccess;
class LayoutAccess;
class PanelHost;
class SessionAccess;
class Status;
class ViewAccess;
class Workspace;
struct DiscardedText;
struct Doc;

class RecoveryFeature {
public:
    RecoveryFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, SessionAccess& session, FrameAccess& frame, ViewAccess& views, LayoutAccess& layout, InputAccess& input)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), session_(session), frame_(frame), views_(views), layout_(layout), input_(input) {}

    // The tab of a file with its text in it, opened if it is not (null: it is
    // read only, still on its way from another machine, or no text).
    Doc* tab_of(const std::string& path, bool open);
    // A text put back in its tab, over `disk`; and one kept here, its file
    // or its tab being other than it was (`why`: said after its name).
    void put_back(const Doc& d, const UnsavedText& was, std::string disk);
    void hold(Doc& d, const UnsavedText& was, std::string text, const std::string& why);
    // The tab, if there is anything to look over (front: brought up; else a
    // message with a button that does).
    void appear(bool front);

    // Those kept here (their number, and what App::snap_save writes).
    struct Held {
        u64 id = 0;
        const UnsavedText* was = nullptr;
        const std::string* text = nullptr;
    };
    std::vector<Held> held() const;

    void review();                         // the commands: the tab,
    void bring_back();                     // the discarded texts to choose from, each shown as the choice comes to it,
    void decide_here(bool accept);         // the change the cursor is on, or its file's
    void decide(i32 file, i32 change, bool accept);  // (change -1: all of the file's; file -1: all of them)
    void undo();
    bool key(const SDL_KeyboardEvent& k);  // y, n, Y, N, u, ] and [, Enter, c
    bool click(u64 off);                   // a click at a byte of its text: on a button
    std::string dump();

    std::string folder;             // where discarded texts are kept ("": nowhere)
    std::function<void()> changed;  // (what is held has changed: the unsaved text written soon)

private:
    struct Item {
        u64 id = 0;
        u64 doc = 0;        // the tab the text is back in (0: held)
        UnsavedText was;
        std::string text;   // the whole text, as it was brought back
        std::string disk;   // what its tab had before it (not of a held one)
        i64 stamp = 0;      // the file's change time as this was read
        bool saved = true;  // (its tab without these changes is as on disk)
        std::string kept;   // the file it is kept in as discarded
        bool stored = false;  // (and was before this review)
    };
    struct Was {  // (a file before a decision, to go back to)
        u64 id = 0;
        std::vector<PickChange> changes;
    };
    bool here(bool say);
    bool read(size_t i, Doc& d);
    bool fresh();
    void lay(i64 line);
    void drop(size_t i);
    std::string expected(size_t i) const;
    std::string put(size_t i, std::vector<PickChange> changes, Doc* d);
    i64 stamp_of(const Doc& d) const;
    u64 tab_line(const PickRow& at) const;
    void compare(size_t i);
    void try_discarded(const DiscardedText& t, u64* tab);
    void go_to(const PickRow& at);

    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    SessionAccess& session_;
    FrameAccess& frame_;
    ViewAccess& views_;
    LayoutAccess& layout_;
    InputAccess& input_;
    std::vector<Item> items_;
    std::vector<PickFile> files_;  // (each item's changes)
    std::vector<PickRow> rows_;
    std::vector<PickButton> buttons_;
    std::vector<std::vector<Was>> done_;
    u64 page_ = 0;
    u64 beside_ = 0;  // (a file in two columns)
    u64 next_id_ = 0;
};

}  // namespace blit
