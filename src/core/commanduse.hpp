#pragma once
// How often each command is run, and how: the counts kept in blit's
// state.db (command_use, and item_use for the rows of the right-click and
// fixes menus: blitstate.cpp), which actionrank.hpp orders them by, the report "Show the commands you use most" makes,
// and which commands "Repeat the last command" passes over
// (src/app/appcmduse.cpp counts, keeps and shows them).
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

class StateDb;

// What a command was run by: a key of its own; the command search (or
// Search everywhere); the command menu; the menu bar, a button or a click;
// a script or a plugin.
enum class RunBy : u8 { kKey, kSearch, kMenu, kButton, kScript };

struct CommandUse {
    std::string title;
    u64 runs = 0, by_key = 0, by_search = 0;
    i64 last = 0;    // when last run (ms since 1970)
    i64 picked = 0;  // when last run by the person other than by a key of its own
};

// How many of the last picked gain by it (actionrank.hpp).
inline constexpr size_t kCommandsLately = 5;

// How much a command is used, runs long ago counting less (half as much
// each two weeks), and those by its key a quarter: who knows the key does
// not look for the command.
double command_use_score(const CommandUse& u, i64 now);

class CommandUses {
public:
    void put(CommandUse u) { all_[u.title] = std::move(u); }
    void note(std::string_view title, RunBy by, i64 now);
    const CommandUse* find(std::string_view title) const;
    void clear() { all_.clear(); }
    size_t size() const { return all_.size(); }
    std::vector<CommandUse> all() const;  // (by title)

private:
    std::map<std::string, CommandUse, std::less<>> all_;
};

// Which of state.db's tables: the commands', or the menus' rows'.
enum class UseTable : u8 { kCommands, kItems };

// The rows of the table, a name a command had before given its
// name now; a run added to its row; all of both tables taken out.
void command_uses_load(StateDb& db, const std::function<std::string(const std::string&)>& name_now, CommandUses* out,
                       UseTable table = UseTable::kCommands);
bool command_use_keep(StateDb& db, std::string_view title, RunBy by, i64 now, std::string* why = nullptr, UseTable table = UseTable::kCommands);
bool command_uses_forget(StateDb& db, std::string* why = nullptr);

// The report: the most used, those run often but never with a key, and those
// run from the search although they have a key (keys_of: a command's keys,
// as shown; "" for none).
std::string command_use_report(const CommandUses& uses, const std::function<std::string(const std::string&)>& keys_of, i64 now);

// Whether "Repeat the last command" may run it again. Not itself, not what
// opens a box to find something in, not moving about (tabs, splits, places)
// nor the editing every key does (undo, the clipboard, saving): the command
// before those is the one meant.
bool command_repeats(std::string_view title);
// Whether a command's title, or a question, is about something that cannot
// be taken back (erase, flash, burn, delete ...): repeated, its questions are
// shown with their answers in them, and wait for Enter.
bool command_careful(std::string_view text);

}  // namespace blit
