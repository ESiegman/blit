#pragma once
// The project's TODO, FIXME, XXX, HACK and BUG comments, from `git grep`
// (or grep -r) output ("path:line:text"): each with its kind, who it names
// ("TODO(ada):"), and its words; one that is not in a comment (a string, a
// name like TODO_LIST) left out.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct TodoItem {
    std::string path;  // as the output gave it (relative to where it ran)
    u32 line = 0;      // from 1
    u32 col = 0;       // the keyword's byte, from 0
    std::string kind;  // "TODO", "FIXME", ...
    std::string who;   // "ada" for TODO(ada), "" none
    std::string text;  // what follows it
};
// The command (run in the folder): git grep where it is a repository, else grep -r.
std::string todo_command(bool git);
std::vector<TodoItem> todo_read(std::string_view out);

}  // namespace blit
