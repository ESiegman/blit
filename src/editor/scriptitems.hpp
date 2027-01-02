#pragma once
// What a script adds to the window and is told (scriptaccess.hpp,
// scripthooks.hpp): a User event's fields, the command menu's keys, the
// toolbar's buttons, the status bar's items, a panel row's icons, the file
// tree's decorations, a right-click menu's items. Plain data: no Lua, no App.
#include <functional>
#include <string>
#include <utility>
#include <variant>

#include "common.hpp"

namespace blit {

// A field of a User event's data for init.lua's handlers (script_event):
// a string, a whole number, a number or true or false (kind 's', 'n', 'f',
// 'b').
struct ScriptField {
    std::string key, text;
    double num = 0;
    char kind = 's';
};

// A key of the command menu's from a plugin (blit.menu.add): the keys
// after the menu's own, its words, and what it does (a command by name,
// Vim's keys, a group, or a Lua function of the plugin's).
struct ScriptMenuKey {
    std::string keys, label, command, vim;
    bool group = false, fn = false;
    std::string where;  // the line that added it ("init.lua:12"; "": not known)
};

// What the plugins add to the window (appplugins.hpp): a toolbar button
// (blit.toolbar), a status item (blit.status), an icon a panel's row draws
// over its cells (two columns), what a plugin shows beside a file in the
// tree (blit.tree.decorate), a right-click menu's item (no label: a rule
// between the ones on either side) and what a plugin's item is told of
// where the menu was opened (a buffer, a line, a path).
struct ScriptButton {
    std::string icon, text, tip;
    u32 ink = 0;
    bool lit = false, enabled = true;
};
struct ScriptStatus {
    std::string id, text;
    u32 ink = 0, style = 0;
    bool left = false;
    int priority = 4;
    bool clickable = false;
};
struct ScriptIcon {
    u32 row, col;
    int icon;  // (UiIcon)
    u32 ink;
};
struct ScriptTreeDeco {
    std::string text, owner;
    u32 ink = 0, style = 0, name_ink = 0, name_style = 0;
    bool name = false;  // whether name_ink and name_style are the name's
};
struct ContextItem {
    std::string label, keys;
    std::function<void()> run;
    // Where it goes among the rest (actionrank.hpp): what it is counted by
    // ("": its label), what what is open gives it, and why.
    std::string key{};
    double fit = 0;
    std::string because{};
};
using ContextField = std::pair<std::string, std::variant<std::string, i64, bool>>;
// What a snippet's function (blit.snippet's body or fill) is given: where
// the snippet is, what is at its stops now, and the stop it fills in.
struct ScriptSnippetAsk {
    u64 doc = 0;
    std::string file, lang, selection;
    u64 line = 0, col = 0;  // from 0
    std::string text;       // what is at the stop
    std::vector<std::pair<u32, std::string>> stops;
};
// What a script's view of a debugged value gave (blit.debug.view's
// function): text, a table or a plot's columns and rows, or a tree as a
// Markdown list.
struct ScriptDebugView {
    std::string kind = "text", text, tree;
    std::vector<std::string> columns;
    std::vector<std::vector<std::string>> rows;
};

}  // namespace blit
