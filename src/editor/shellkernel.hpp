#pragma once
// A shell that runs a note's cells one after another (kernel.hpp starts it
// and reads it): what is written to it, and what it says read back. Pure.
//
// The shell is an interactive one (bash, zsh, or whatever sh is) with no
// terminal, because an interactive shell lives on after a syntax error, an
// unset ${x:?} and Ctrl+C. What tells blit that a cell is done is the
// shell's own prompt, set to a mark no output has by chance, with the
// number of the run and the cell's exit status: the shell prints it however
// the cell ended. A cell is a line, "eval" with the cell quoted, so that a
// quote or a bracket left open is that cell's mistake alone.
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

class ShellTalk {
public:
    // `token`: letters and digits, another for each shell started.
    explicit ShellTalk(std::string token) : token_(std::move(token)) {}

    struct Said {
        enum Kind : u8 { kReady, kStart, kText, kDone, kVariables } kind = kText;
        u64 cell = 0;      // (as run() and variables() were given it)
        int status = 0;    // kDone: the cell's exit status
        i64 pid = -1;      // kReady: the shell's process
        std::string text;  // kReady: "bash 5.2.21(1)-release"; kText: what the cell printed; kVariables: them, as CSV (name, type, shape, value)
        size_t count = 0;  // kVariables: how many
    };

    // The words that start `shell` ("bash", "zsh", "sh"; "" the first there
    // is of bash and sh), for sh.
    static std::string command(std::string_view shell);

    // What each thing asked of it starts with, and what it writes when that is done.
    static constexpr std::string_view kAsk = "{ __blit_n=";
    static constexpr std::string_view kEnds = "\x1e";  // (and that up to here)
    std::string done() const;

    // What is written to it first, a cell (its text), and what asks for its
    // variables: a line each. They may be written one after another without
    // waiting: it reads each once it has run the one before.
    std::string hello();
    std::string run(u64 cell, std::string_view code);
    std::string variables(u64 id);

    // What the lines last made ask of it, as a note ("N KIND ID;" each),
    // kept with them (kernelkeep.hpp): another ShellTalk of the same token
    // that is given the notes (recall), and then what the shell said, in
    // the order they were, reads it as this one would have. recalled():
    // that is all of it, and what is asked from here on has other numbers.
    std::string note() { return std::exchange(note_, {}); }
    void recall(std::string_view note);
    void recalled();
    // A cell's line for later, `after` that many others that are made so:
    // what the shell is given if nobody is there to run it.
    std::string later(u64 cell, std::string_view code, u64 after, std::string* note) const;

    // What it has printed, as it comes (cut anywhere). A character cut in
    // two waits for the rest of it.
    std::vector<Said> heard(std::string_view bytes);

private:
    struct Asked {
        enum Kind : u8 { kHello, kBefore, kCell, kVars } kind = kHello;
        u64 id = 0;
        bool started = false;
    };
    std::string set_line(Asked a);  // (its number, set in the shell at the start of the line that runs it)

    std::string cell_line(std::string_view code) const;
    std::string note_;  // (of what was made since it was last taken)

    std::string token_, text_;  // (heard, and not yet said: a mark may be starting in it)
    std::map<u64, Asked> asked_;  // by its number
    u64 last_ = 0;                // the number last given
    bool bash3_ = false;  // a Mac's bash, 3.2, which leaves $? at 0 after code it cannot read
    std::string end_;     // (its: the end of what the cell has printed)
    std::map<std::string, std::string> before_;  // the variables it began with
};

// What a shell's `set` prints ("name=value", the value quoted as that shell
// quotes it, over several lines if it has them), read: each variable with
// its value as `set` wrote it.
std::map<std::string, std::string> shell_set_read(std::string_view text);

// One of those values as it is without its quotes ('it'\''s', $'a\nb',
// "x"), or a list's words between brackets as they stand; *words: how many
// a list has (-1: it is not one).
std::string shell_value_read(std::string_view quoted, int* words);

}  // namespace blit
