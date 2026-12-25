#pragma once
// Words for sh: the one place blit quotes text for a shell, here or on
// another machine (commands run with sh -c, over ssh, in a terminal).
// (.github/ci/greps.py keeps a single quote's '\'' out of the other files.)
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace blit {

// A word in single quotes, whatever is in it: each ' in it closed, written
// out and opened again ('it'\''s').
std::string sh_quote(std::string_view s);
// What goes between the single quotes of sh_quote(s): for text put inside
// quotes a command already has.
std::string sh_quote_inside(std::string_view s);
// A word as sh reads it back: as it is when it is plain (letters, digits,
// and _ - . / : with the characters also_plain adds), else sh_quote's.
std::string sh_word(std::string_view s, std::string_view also_plain = {});
// Words, each as sh_word gives it, separated by spaces.
std::string sh_join(std::span<const std::string> words, std::string_view also_plain = {});
// The folder a command line typed for sh is run in, in a project: its
// program's own, when that is named by its full path; else the project's,
// from which a program named by a path ("build/app") is found.
std::string sh_run_folder(std::string_view line, const std::string& project);
// What a `/bin/sh -c` is given to run its "$1", which is sh's words, with the
// environment a terminal would have: by the user's login shell where that
// takes sh's words, and by /bin/sh where it does not (fish, csh, nu), once
// the login shell has read its own files. /bin/sh too for an account with no
// shell to log in to.
extern const std::string_view kLoginSh;
// A command line's words, as sh would split it (quotes, backslashes; nothing
// expanded): what sh_join wrote, read back. A ; or a > is a character like
// any other here: for a list of arguments, or a compiler's command. What is
// in a $( ) is one word with it.
// (windows: a command of a Windows machine's, where a backslash is a
// path's, but for one before a ", and a ' quotes nothing.)
std::vector<std::string> command_words(std::string_view cmd, bool windows = false);
// The words of a line that sh runs, with what stands between its commands
// (; && | ( > ...) as words of their own, unless words_only leaves those out.
std::vector<std::string> sh_words(std::string_view line, bool words_only = false);
// The same, each with where it is in the line.
struct ShWord {
    std::string text;        // its quotes and backslashes taken off
    size_t at = 0, end = 0;  // in the line, with them
    bool op = false;         // not a word: ; && | ( > ...
    bool first = false;      // a command's first word
};
std::vector<ShWord> sh_line(std::string_view line, bool ops = true);

}  // namespace blit
