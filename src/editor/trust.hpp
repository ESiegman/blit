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
//   - .blit/sim.json, .blit/cosim.json and .blit/hostlogic.json: asked the
//     same way, however what they say is started (App::trusted_to_run);
//   - the scripts and models its wave tabs run (.blit/translators, and
//     those a view's lines name: appwavescript.cpp);
//   - the Python of its own .venv (venv's, pixi's, Poetry's, Hatch's,
//     uv's): PATH's python3 meanwhile, and no venv first on a terminal's PATH;
//   - its .gdbinit or .lldbinit, for the debugger;
//   - the variables a terminal takes from its .env, its CMake preset and its
//     run configuration (TermsFeature::env);
//   - the compilers its compile_commands.json or build folder names, which
//     clangd would run to ask them (--query-driver);
//   - what its own .git/config and hooks would run: fsmonitor, a pager,
//     diff and merge drivers, filters, credential helpers, its ssh (git.hpp).
// Asked without stopping anything (App::trust_offer); "not now" is
// remembered until blit quits.
//
// A trusted folder's scripts (.blit/init.lua, .blit/local.lua and .blit/env)
// are trusted each as it was when the box that asked showed it: one changed
// or added since (a pull, a checkout), or not shown (another folder's than
// the one asked about), waits and asks. Saving one in blit is the user's own
// change, and keeps that one trusted.
//
// Folders are compared as the places they are: trust_key takes the ".." out
// of a path before it is looked up or remembered, so that "/p/proj/../other"
// is not in /p/proj.
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace blit {

// Trusted: in trusted-folders, or inside a folder there.
bool folder_trusted(const std::string& root);
// Trusted from now on (its scripts once they are approved, below).
void folder_trust(const std::string& root);
// The trusted folders that a folder is trusted by or has in it: itself,
// those it is inside, those inside it. And all of those not trusted any
// more, with what was approved of their scripts (false, and why: they still are).
std::vector<std::string> folder_trust_covers(const std::string& root);
bool folder_untrust(const std::string& root, std::string* why);
// A folder's path as trust knows it: with no "." or ".." in it (on this
// machine as the file system has it, past links), and no slash at its end.
std::string trust_key(const std::string& path);
// Whether its own files wait: trust.projects on, and not trusted.
bool folder_held_back(const std::string& root);
// Its scripts there are, as they are now: each (".blit/init.lua",
// ".blit/local.lua", ".blit/env"; of a folder on another machine the env
// alone, the Lua is not run) with a hash of its text. *env_text, if given,
// the .blit/env that was hashed.
using FolderScripts = std::map<std::string, std::string>;
FolderScripts folder_scripts(const std::string& dir, std::string* env_text = nullptr);
// Those of them that wait: all, in a folder held back; else each that is
// not as it was approved.
std::vector<std::string> folder_scripts_waiting(const std::string& dir);
// Whether a script was ever approved, as it is or as it was then: one that
// waits has changed since, else it is new to the user.
bool folder_script_known(const std::string& dir, const std::string& name);
// Whether none does. *env_text, if given: the .blit/env that may run (""
// if it may not), as it was checked (run that, not the file read again).
bool folder_scripts_ok(const std::string& dir, std::string* env_text = nullptr);
// These, as they were read, are the trusted ones from now on (a trusted
// folder's: shown in the box, saved in blit, or made by it).
void folder_scripts_approve(const std::string& dir, const FolderScripts& seen);
// The git work tree a folder is in (the folder with .git), else "".
std::string folder_work_tree(const std::string& root);
// The folder trust is asked for and remembered by: the git work tree's,
// for a folder in one on this machine, else the folder itself.
std::string trust_top(const std::string& dir);
void trust_projects_set(bool on);  // (trust.projects, as the settings have it now)
// "Not now", for as long as blit runs: not asked again.
void folder_trust_later(const std::string& root);
bool folder_trust_asked(const std::string& root);
// Whether a box that asks can show this text whole, and as it is: some
// forty rows of it, and no character that hides or turns round what is
// beside it. What cannot be is not trusted from that box.
bool trust_box_shows(std::string_view text);

}  // namespace blit
