#pragma once
// Files moved or renamed: the #includes that named them, and those the
// moved files make themselves, changed to name what they named before.
// The languages whose files include others by path are a table (C and
// C++'s family, Verilog and SystemVerilog, assembly): one more is a row
// there. Reading only: what the edits are; whether a file is there, and
// the folders a file's includes are looked for in, are asked of the caller.
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

// Each move, by whole paths: a file, or a folder with all that is in it.
using FileMoves = std::vector<std::pair<std::string, std::string>>;

// Where a path is after the moves, and where it was before them (itself, when none moved it).
std::string moved_to(const FileMoves& moves, const std::string& path);
std::string moved_back(const FileMoves& moves, const std::string& path);
// A path with its "." and ".." and doubled slashes taken out (another machine's keeps its ssh://host).
std::string path_plain(const std::string& path);

// Whether files of this name include others in a way the table knows.
bool includes_others(std::string_view path);

// A file named by an #include (or an `include, an .include, a
// __has_include...): the name, and the bytes of the text it is in, its
// quotes or angle brackets with it. Those in comments are left out.
struct IncludeName {
    u64 start = 0, end = 0;
    std::string name;
    bool angled = false;
};
std::vector<IncludeName> include_names(std::string_view text, std::string_view path);

struct IncludeMove {
    const FileMoves& moves;
    std::string root;  // the project's folder
    std::function<bool(const std::string& path)> there;  // whether a file is there now
    std::function<std::vector<std::string>(const std::string& file)> dirs;  // the folders searched for what a file includes (by its path before the moves), in order
};

struct IncludeEdit {
    u64 start = 0, end = 0;  // (bytes of the text)
    std::string text;        // what goes there, quotes or brackets with it
    bool operator==(const IncludeEdit&) const = default;
};

// The edits to the text of the file now at `path`: each include that found
// a file before the moves and would not find that file now, named so that
// it does. It is named as it was where it can be: from the same folder of
// the search path, else another of the project's, else from its own folder.
// An include that no folder known explains is taken to name a moved file
// when that file's path ended so.
std::vector<IncludeEdit> include_move_edits(std::string_view text, const std::string& path, const IncludeMove& how);

}  // namespace blit
