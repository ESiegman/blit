#pragma once
// The project's TODO, FIXME, XXX, HACK and BUG comments, from `git grep`
// (or grep -r) output ("path:line:text"): each with its kind, who it names
// ("TODO(ada):"), and its words; one that is not in a comment (a string, a
// name like TODO_LIST) left out. One may say how far it is with a last word,
// "TODO: split this state:doing", which the project board (kanban.hpp)
// writes.
#include <optional>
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
    bool page = false;  // in an HTML comment (in Markdown, the only kind there is)
    std::string text;  // what follows it, its state left out
    std::string state;  // "doing" of its last word, state:doing ("" none)
    u32 state_from = 0, state_to = 0;  // that word's bytes in the line, the space before it with it; none: where it would go
};
// The command (run in the folder): git grep where it is a repository, else grep -r.
std::string todo_command(bool git);
std::vector<TodoItem> todo_read(std::string_view out);
// The one a line of code has (its path and its line left for the caller).
std::optional<TodoItem> todo_on(std::string_view line);
// Those of a whole text.
std::vector<TodoItem> todo_in(const std::string& path, std::string_view text);

// The word that says how far something is, "state:doing", in a comment or
// in a task's line: "doing" ("" it is not one). Letters, digits and dashes.
std::string_view state_word(std::string_view word);

}  // namespace blit
