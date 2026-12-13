#pragma once
// What a screen reader is told: the thing that has the keyboard (the text
// of the file in front, its caret and selection; the box that finds things,
// as what is typed and the row chosen; a side panel's row), and the
// messages, as announcements. On Linux through AT-SPI (atspi.cpp: Orca
// asks the a11y bus, blit answers on a thread of its own); on macOS through
// one NSAccessibility element VoiceOver reads (macapp.m); elsewhere, nothing yet. It knows nothing of the App: the App hands it what has the
// keyboard as it changes (App::a11y_sync, appdesktop.cpp).
#include <functional>
#include <memory>
#include <string>

#include "common.hpp"

namespace blit {

struct A11yFocus {
    enum Kind : u8 { kText, kTerminal, kEntry, kListItem, kLabel };
    u64 id = 0;             // another thing with the keyboard: another number (a new object, which a reader announces)
    Kind kind = kText;
    std::string name;       // the file's name, "Command search", a row's words
    std::string description;
    u64 rev = 0;            // its text's revision: text() asked again only when it changes
    std::function<std::string()> text;  // its text (a file's, up to its first megabyte); called on the App's thread
    u64 caret = 0;          // where the caret is, in bytes of that text
    u64 sel0 = 0, sel1 = 0; // the selection, in bytes (equal: none)
    bool editable = false;
};

class A11y {
public:
    // A bridge to the screen reader, if one listens (on Linux, the a11y bus
    // with a screen reader turned on, or $AT_SPI_BUS_ADDRESS set, or
    // $BLIT_A11Y=1); nullptr otherwise, and blit pays nothing for it.
    static std::unique_ptr<A11y> start(const std::string& app_name, std::string* why = nullptr);
    virtual ~A11y() = default;
    // What has the keyboard now (the App calls this as often as it likes:
    // only what changed is said: focus, the caret, text put in or taken out).
    virtual void update(const A11yFocus& f) = 0;
    // A message, read out (urgent: an error's, read at once).
    virtual void announce(const std::string& text, bool urgent) = 0;
};

// (Tests.) Offsets in characters, as AT-SPI counts them, of byte offsets in UTF-8 text.
u64 a11y_chars(const std::string& text, u64 bytes);
u64 a11y_bytes(const std::string& text, u64 chars);

}  // namespace blit
