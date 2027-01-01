#pragma once
// What is wrong with a keymap and with the command list itself, beyond two
// things on one key: names that are no command (with the nearest that is),
// names a command had before, keys that cannot be read or can never come,
// the same chord given twice, titles two commands have. Text in, lines out:
// src/app/appcommands.cpp gathers what is asked for and shows the lines in
// the "Key conflicts" tab and as problems; the tests hold blit's own list to the same.
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "buildscan.hpp"
#include "common.hpp"

namespace blit {

struct MapKey;

// A line of the "Key conflicts" report, and where it was made.
struct KeyConflict {
    std::string who;     // said before it: "init.lua:12: ", "init.lua:12 (plugin tools): " ("": its text says whose it is)
    std::string text;
    std::string where;   // the line that made it: "init.lua:12" ("": not known, or blit's own)
    bool meant = false;  // as good as always done on purpose: a mapping over a key of Vim's or a command's
    std::string other_where, other;  // the line of the one it is in conflict with, and what is said of that
    std::string line() const { return who + text; }
};

// Conflicts as problems at the lines that made them, in their order, each once; those with no
// line are left out, and the ones that are meant unless `meant`. file: the
// path of a file as a script's errors name it ("": none).
std::vector<BuildProblem> key_problems(std::span<const KeyConflict> conflicts, bool meant, const std::function<std::string(const std::string&)>& file);

// One thing a script asked for by a command's name or a chord: a key given
// (blit.keys), a menu's or a button's command, blit.run's.
struct CommandAsk {
    std::string how;                  // "blit.keys", "blit.menu.add", "blit.run"
    std::string title;                // the command named
    std::vector<std::string> chords;  // blit.keys': as written
    std::string error;                // a chord that could not be read: why
    std::string owner;                // the plugin ("": init.lua)
    std::string where;                // "init.lua:12" ("": not known)
};

struct CommandNames {
    std::vector<std::string> titles;                             // every command there is, the plugins' too
    std::vector<std::pair<std::string, std::string>> renamed;    // a name before, the name now
};

// The command whose name is nearest one that is none ("" when none is near):
// the same but for case and punctuation, then a few letters off, then the
// one with the same words in it.
std::string command_nearest(std::string_view title, std::span<const std::string> titles);

// "no command is called X (the nearest: Y)", "X is called Y now"; "" for a command's own name.
std::string command_name_wrong(std::string_view title, const CommandNames& names);

// Why a chord can never come as it is written ("": it can). `mac`: on a Mac.
std::string chord_never(std::string_view notation, bool mac);
// The same key however it is written ("<c-s-Y>", "<S-C-y>"), and <D-> as
// Ctrl where there is no Cmd; "" when it cannot be read.
std::string chord_same(std::string_view notation, bool mac);

struct CommandFindings {
    std::vector<KeyConflict> names;    // names that are no command, or an old one
    std::vector<KeyConflict> chords;   // chords that cannot be read, or never come
    std::vector<KeyConflict> twice;    // one chord given twice
    std::vector<KeyConflict> shadowed; // chords given that something else has first somewhere
};
// Everything wrong with what scripts asked for. shadow: whose a chord is
// before the command's in some place ("Vim's in Normal mode"; "": nobody's).
CommandFindings command_asks_check(std::span<const CommandAsk> asks, const CommandNames& names, bool mac, const std::function<std::string(const std::string&)>& shadow);

// blit's own list: titles two commands have, empty ones, ones with a space
// at an end or two together, "..." for an ellipsis, a name kept as an old
// one that is a command's now, or whose new name is itself an old one or
// none. A line each; "" when it is clean.
std::string command_table_check(const CommandNames& names);

}  // namespace blit
