#pragma once
// Tcl as FPGA projects write it, in constraint files (XDC, SDC, PDC) and
// build scripts: a text's commands, each its words; and what a script comes
// to without a Tcl interpreter: `set` variables put in, `foreach` gone
// through, `[expr ...]`, `[file join ...]`, `[glob ...]` and the like worked
// out. What cannot be told is left as it is written, and said (TclRan::known).
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct TclCmd {
    // (a braced word without its braces; a quoted one without its quotes; a bracketed one with its brackets)
    std::vector<std::string> words;
    std::vector<u32> lines;     // each word's line (from 1)
    std::vector<bool> braced;   // it was in braces: nothing in it is put in
    std::vector<bool> spread;   // {*} before it
    u32 line = 0;               // the first word's
};

// The commands of a Tcl text (comments, continuations and ; taken as Tcl takes them).
std::vector<TclCmd> tcl_commands(std::string_view s);
// Where the command that starts at `at` ends: at its newline or its ; (past
// lines that go on with a backslash, and those in its braces, quotes and
// brackets), or at the } or ] that closes what it is in.
size_t tcl_command_end(std::string_view s, size_t at);
// A Tcl list's elements (braces taken off).
std::vector<std::string> tcl_words(std::string_view s);
// A list's element, in braces where it needs them.
std::string tcl_element(std::string_view s);
// led\[0\] as led[0].
std::string tcl_unescaped(std::string_view s);

// A command as a script comes to it.
struct TclRan {
    std::vector<std::string> words;
    u32 line = 0;
    bool known = true;   // (false: a variable or a command in it blit cannot work out)
    bool maybe = false;  // it is in an `if`: whether it is run is not known
};
struct TclIo {
    std::function<std::vector<std::string>(const std::string& pattern)> glob;  // the files a pattern names
    std::function<std::string(const std::string& name)> env;                   // $::env(NAME)
    std::string script;                                                        // [info script]
};
std::vector<TclRan> tcl_run(std::string_view text, const TclIo& io = {});

}  // namespace blit
