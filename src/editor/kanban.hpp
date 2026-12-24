#pragma once
// The project board: a project's TODO comments and its notes' tasks as
// cards in columns by how far they are, beside its decision records. There
// is no file of the board's own: a card's column is what its own line says
// (a task's box, or a last word state:doing in the task or the comment), and
// moving it is an edit of that line and nothing else, so that two people's
// moves come together as any two edits of the text do. Pure functions:
// appkanban.cpp reads the files, draws the columns and makes the edits.
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "decisions.hpp"
#include "notetasks.hpp"
#include "todos.hpp"

namespace blit {

// A column by its state's word: "todo", "doing", "review" and "done", there
// always, and any other a card says ("blocked"). As a heading ("To do", "In
// lab" of in-lab), and one typed as its word ("In lab": "in-lab"; "" none in it).
inline constexpr const char *kKanbanTodo = "todo", *kKanbanDone = "done";
std::string kanban_name(std::string_view state);
std::string kanban_state(std::string_view typed);

struct KanbanCard {
    std::string path;   // its file, whole
    std::string shown;  // the file as the card has it: from the project, or a note's name
    std::string text;   // what it says, a link as the words it shows
    std::string state;  // its column's word
    u32 line = 0;       // from 0
    bool task = false;  // a task (`todo` is its own); else a comment
    NoteTodo todo;
    TodoItem comment;
    std::vector<int> named;  // the decisions it is about (their numbers)
};

struct KanbanDecision {
    std::string path;
    Decision is;
    u32 open = 0;  // the cards about it not done
};

struct KanbanColumn {
    std::string state;
    std::vector<size_t> cards;  // (places in the board's)
};

struct Kanban {
    std::vector<KanbanCard> cards;
    std::vector<KanbanDecision> decisions;  // by number
    std::vector<KanbanColumn> columns;
    const KanbanDecision* decision(int number) const;
};

// A comment as a card; `root`: the project's folder, which its path is from.
KanbanCard kanban_comment(const std::string& root, TodoItem item);
// The command (run in the folder) that lists the Markdown files with a task
// in them, a line each: git's where it is a repository, else grep's. Not
// .github's, whose templates have boxes for others to tick.
std::string kanban_files_command(bool git);
// The tasks of texts as cards: what each needs looked up in all of them,
// the decisions each is about found in its line, in the headings over it,
// or being the record it is written in.
struct KanbanText {
    std::string path, shown, text;
    std::string about;  // ("" all its tasks) only those about this project: kanban_about's name
    std::string root;   // (its folder, which a link in a task may go to)
};
std::vector<KanbanCard> kanban_tasks(const std::vector<KanbanText>& texts, std::string_view today, u32* others = nullptr);
// Whether a note is about a project by its name: a folder it is in, its own
// name or a tag of it says so ("blit" of projects/blit/ideas.md, #blit/ui).
// (A tag on a task's line is that task's alone.)
bool kanban_about(std::string_view note_path, const Note& note, std::string_view project);

// The cards in their columns: those due first, then what is broken (FIXME,
// BUG), then by their files. `filter`: words each card has (in its text, its
// file, who it names, its decisions), in either case.
void kanban_lay(Kanban* board, std::string_view filter);

// A card moved: its line as it is now replaced, [from, to) bytes of it.
struct KanbanMove {
    u32 line = 0, from = 0, to = 0;
    std::string put;
    std::string again;  // (a task that repeats, done: the day it is due again, and it is to be done anew)
    i32 streak = -1;
};
// None: the text no longer has it (it is to be read again).
std::optional<KanbanMove> kanban_move(std::string_view text, const KanbanCard& card, std::string_view state, std::string_view today);
// The line a card is on in a text as it is now (from 0; -1: it is not there).
i64 kanban_find(std::string_view text, const KanbanCard& card);

}  // namespace blit
