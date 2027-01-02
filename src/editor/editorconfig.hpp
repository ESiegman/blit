#pragma once
// .editorconfig (editorconfig.org's specification, 0.17): the properties a
// file's sections give it, read from the .editorconfig files in its folder
// and those above it, up to one that says `root = true`; the nearest file's
// last section to name a property wins. Globs: `*` (not past a /), `**`,
// `?`, `[abc]`, `[!abc]`, `{a,b}` and `{1..9}`; a section with no / in it
// matches the file's name at any depth, one with a / is from that file's
// folder.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct EditorConfig {
    // -1: not given. indent_size 0 with tabs: "tab" (as wide as a tab).
    int indent_tabs = -1;              // indent_style: 1 tab, 0 space
    int indent_size = -1;
    int tab_width = -1;
    int crlf = -1;                     // end_of_line: 1 crlf, 0 lf (cr is taken as lf)
    int trim_trailing = -1;            // trim_trailing_whitespace
    int final_newline = -1;            // insert_final_newline
    int max_line_length = -1;          // 0: "off", lines as long as they like
    // Where each that was given came from: "PATH:LINE", by property name.
    std::vector<std::pair<std::string, std::string>> from;
    bool any() const { return !from.empty(); }
};

// A setting of blit's that a file's .editorconfig wins over, for that file:
// the value it has there, in words, and where that is said (the file's
// place from the edited file's folder, ".editorconfig:3" or
// "../.editorconfig:3").
struct EditorConfigWin {
    std::string key, value, where;
};
std::vector<EditorConfigWin> editorconfig_wins(const EditorConfig& ec, std::string_view path);

// The properties of the file at `path` (here; from the working directory where it
// is not a whole one), read now.
EditorConfig editorconfig_for(const std::string& path);

// (Parts, for the tests.) Whether `name` (relative to the .editorconfig's
// folder, / between its folders) is matched by a section's glob.
bool editorconfig_glob(std::string_view glob, std::string_view name);
// A .editorconfig's text applied to a file `rel` from its folder (its own
// path `file`, for where): over what `ec` has; true if it says root = true.
bool editorconfig_apply(std::string_view text, const std::string& file, std::string_view rel, EditorConfig* ec);

}  // namespace blit
