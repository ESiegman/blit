#pragma once
// A workspace as blit keeps it: a named set of folders (the root first,
// then those added beside it), the settings it makes over overrides.conf,
// and the perspective (a layout by name) last put in place. The files are
// in blit's state folder (App: appworkspaces.cpp), under workspaces/: a
// named one in NAME/, a folder's own (one with no name) in .folders/HASH/,
// each with its `workspace` file and its perspectives as NAME.perspective.
// Pure functions, tested by tests/workspacefile_test.cpp.
#include <string>
#include <string_view>
#include <vector>

#include "config.hpp"

namespace blit {

struct WorkspaceFile {
    struct Setting {
        std::string key;
        ConfigValue value;
    };
    std::vector<std::string> folders;  // the root first
    std::vector<Setting> settings;     // in order of their keys
    std::string perspective;           // the last one put in place ("" none)
};

// The `workspace` file: a first line, then a line each of
// "folder\tPATH", "perspective\tNAME", "set\tKEY = VALUE" (the value as
// Lua writes it). Lines it does not know are skipped (a later blit's).
std::string workspace_format(const WorkspaceFile& w);
bool workspace_parse(std::string_view text, WorkspaceFile* out, std::string* why);
// Its settings: key set to v (v null: taken out), kept in order of their keys.
void workspace_setting(WorkspaceFile* w, std::string_view key, const ConfigValue* v);

// A workspace's or a perspective's name: a word or a few, no slash, not
// starting with a dot, at most 60 bytes.
bool workspace_name_ok(std::string_view name);
// A folder's hash, as its own workspace's folder (and the layouts of
// before, in blit's cache) is named: 16 hex digits.
std::string folder_hash(std::string_view folder);

// workspaces/last: the named workspace each root folder was last worked
// in as, a "FOLDER\tNAME" line each.
std::string workspace_last_of(std::string_view text, std::string_view folder);
std::string workspace_last_set(std::string_view text, std::string_view folder, std::string_view name);  // name "": the line taken out

}  // namespace blit
