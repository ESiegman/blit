#pragma once
// Where things are on this machine: the home folder, "~" put in its place
// and read back, and the programs on PATH. One of each for all of blit (the
// agent has its own few). A path's own parts: strutil.hpp; whether a file is
// there, and when it changed: fsio.hpp.
#include <string>
#include <string_view>
#include <vector>

namespace blit {

// ---- the home folder

// $HOME, with no slash at its end ("" when there is none).
std::string home_dir();
// A path as it is shown: "~" for the home folder, "~/x" for what is in it;
// any other as it is (/home/ann2 is not in /home/ann), another machine's too.
std::string tilde_path(std::string_view path);
// The same for every path in a text (a message's).
std::string tilde_text(std::string_view text);
// What was typed or set, "~" and "~/x" made whole. (~ann, another user's, is
// as it is, and so is all of it with no home folder.)
std::string from_tilde(std::string_view path);
// A file's name as a list shows it: from the folder `root` if it is in it,
// else tilde_path's. (root: none, or "", is no folder.)
std::string short_path(std::string_view path, const std::string* root);

// ---- programs

// Whether it is a file that may be run.
bool is_program(const std::string& path);
// A search path's folders, in order ("" for an empty entry).
std::vector<std::string> search_path_dirs(std::string_view value);
// A program's full path: the first on PATH (or `path`) of that name that may
// be run, "" for none. Empty and relative entries of PATH, which would be the
// folder blit happens to be in, are not looked in. (With the folders package
// managers use added: Lsp::find_program.)
std::string program_on_path(std::string_view name);
std::string program_on_path(std::string_view name, std::string_view path);
// A path with its links followed (itself when it is not there).
std::string real_path(const std::string& path);
// Every copy of it there, each folder once by where it really is.
std::vector<std::string> find_on_path(const std::string& name, const std::string& path);
// PATH (or `path`: a project's), and after it the folders that package
// managers install into, which a program started from the Dock does not have
// on its PATH. ($BLIT_PROGRAM_DIRS, the tests', in place of those.)
std::string path_with_installs(const std::string& path = {});
// The same folders for a script that runs on any machine: sh lines, with no '
// in them, that put those that are there and not on its PATH at its end.
std::string sh_path_with_installs();

}  // namespace blit
