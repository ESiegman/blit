#pragma once
// A folder's own language server settings, read from its .blit/init.lua or
// .blit/local.lua without running them as blit's scripts are: in a Lua of
// their own with only the base, string, table and math libraries, a few
// million instructions and a few megabytes at most. What the text assigns
// to blit.opt (by the walk blit's own scripts are read by, luavalues.hpp's
// opt_each: a table of fields to key.sub) is recorded; every other blit.* is a stub that does nothing.
// Only the settings under lsp. are kept: a folder added beside the first
// in a session (App's folder_lsp_servers, applsp.cpp) uses them for its
// own files.
#include <string>
#include <string_view>
#include <vector>

#include "config.hpp"

namespace blit {

// The lsp.* settings the text sets, each from `from` and its line. On an
// error (a syntax error, a call that fails, too long, too much memory),
// what was set before it, and *err says what went wrong.
std::vector<ConfigSetting> folder_lsp_settings(std::string_view lua_text, const std::string& from, std::string* err);

}  // namespace blit
