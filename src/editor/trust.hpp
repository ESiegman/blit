#pragma once
// Folders trusted to run their own files: what blit would otherwise run
// from a folder by itself, as it is opened or worked in. A folder is
// trusted only by the user's own choice (Trust, in the box the message
// about it opens, or "Trust this folder"), remembered in blit's cache
// (`trusted-folders`), per folder and per machine (a folder there is its
// ssh://host path); a folder inside a trusted one is trusted. A folder blit
// makes (New project) is trusted as it is made. Where the folder came from
// does not matter: a clone, a ZIP or tarball unpacked, a share, another
// machine's folder (what runs there runs as the user's account there).
//
// Until it is trusted (trust.projects on, the default), these wait:
//   - .blit/init.lua and .blit/local.lua (Lua, which can do anything) and
//     .blit/env (shell, read for its language servers, debugger, kernels);
//   - .blit/run.json and .blit/tasks.json, and another editor's (.vscode's):
//     asked, what they run shown, as one is run (App::trusted_for);
//   - the scripts and models its wave tabs run (.blit/translators, and
//     those a view's lines name: appwavescript.cpp);
//   - the Python of its own .venv (venv's, pixi's, Poetry's, Hatch's,
//     uv's): PATH's python3 meanwhile, and no venv first on a terminal's PATH;
//   - its .gdbinit or .lldbinit, for the debugger;
//   - the compilers its compile_commands.json or build folder names, which
//     clangd would run to ask them (--query-driver);
//   - what its own .git/config and hooks would run: fsmonitor, a pager,
//     diff and merge drivers, filters, credential helpers, its ssh (git.hpp).
// Asked without stopping anything (App::trust_offer); "not now" is
// remembered until blit quits.
//
// A trusted folder's .blit/init.lua and .blit/env are trusted as they were
// when it was trusted: changed since (a pull, a checkout), they wait and ask
// again. Saving one in blit is the user's own change, and keeps it trusted.
#include <string>

namespace blit {

// Trusted: in trusted-folders, or inside a folder there.
bool folder_trusted(const std::string& root);
// Trusted from now on, its .blit/init.lua and .blit/env as they are now.
void folder_trust(const std::string& root);
// Whether its own files wait: trust.projects on, and not trusted.
bool folder_held_back(const std::string& root);
// Its .blit/init.lua and .blit/env, as they are now, as one hash ("" if it
// has neither); *env_text, if given, the .blit/env that was hashed.
std::string folder_scripts_hash(const std::string& dir, std::string* env_text = nullptr);
// Whether its .blit/init.lua and .blit/env may run: not held back, and each
// as it was when the folder was trusted (or approved since). *env_text, if
// given: the .blit/env that may run ("" if none may), as it was checked
// (run that, not the file read again).
bool folder_scripts_ok(const std::string& dir, std::string* env_text = nullptr);
// Its .blit/init.lua and .blit/env as they are now are the trusted ones (a
// trusted folder's, saved in blit).
void folder_scripts_approve(const std::string& dir);
// The git work tree a folder is in (the folder with .git), else "".
std::string folder_work_tree(const std::string& root);
// The folder trust is asked for and remembered by: the git work tree's,
// for a folder in one on this machine, else the folder itself.
std::string trust_top(const std::string& dir);
void trust_projects_set(bool on);  // (trust.projects, as the settings have it now)
// "Not now", for as long as blit runs: not asked again.
void folder_trust_later(const std::string& root);
bool folder_trust_asked(const std::string& root);

}  // namespace blit
