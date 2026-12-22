#pragma once
// Why something opened: what brought up the side panel's tab, the right
// strip's tool window, the bottom panel or a tab, and when; and "Why did
// this open?"'s words for it, with the setting that stops it where there is
// one. src/app/appcmduse.cpp notes the causes as things come on show.
#include <string>

#include "common.hpp"

namespace blit {

enum class OpenBy : u8 {
    kUnknown,
    kCommand,  // what: the command, key: the chord pressed, how: "from the command search"
    kAfter,    // what a command started has opened it since: what: the command
    kKey,      // key: a key of the place that had the keyboard
    kClick,    // a click
    kScript,   // what: "plugin foo", "init.lua", what it was doing in how
    kBuild,    // what: what a build or a run came to
    kDebug,    // what: what the debugger did
    kSession,  // brought back as it was left
    kStart,    // as blit started
    kWork,     // something in the background: what
};

struct OpenCause {
    OpenBy by = OpenBy::kUnknown;
    std::string what, key, how;
    std::string setting;  // the setting that turns it off, as init.lua writes it ("blit.opt.layout.debug = false"; "": none)
    i64 at = 0;           // when (ms since 1970)
};

// "The side panel's Debug tab opened 2 minutes ago because the debugger
// started. blit.opt.layout.debug = false stops that."
std::string open_why(const std::string& thing, const OpenCause& c, i64 now);

}  // namespace blit
