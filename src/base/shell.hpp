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
// A line's words as sh splits them: quotes and backslashes taken off, and
// nothing expanded ($VAR and * stay as they are). An unclosed quote goes to
// the end. (sh_join of them: the same words, in a command for sh.)
std::vector<std::string> sh_split(std::string_view line);
// The folder a command line typed for sh is run in, in a project: its
// program's own, when that is named by its full path; else the project's,
// from which a program named by a path ("build/app") is found.
std::string sh_run_folder(std::string_view line, const std::string& project);

}  // namespace blit
