#pragma once
// Folders trusted to run what other tools' project files say (.vscode's
// tasks.json and launch.json: vscode.hpp): asked once a folder, with what
// would run shown, and remembered (blit's cache, `trusted-folders`), per
// folder and per machine (a folder there is its ssh://host path). A folder
// inside a trusted one is trusted.
//
// blit's own project files (.blit/init.lua and .blit/local.lua, .blit/env,
// .blit/run.json and .blit/tasks.json) are the user's own in a folder they
// made, and are trusted there; in a folder that came from elsewhere (a git
// work tree with a remote: cloned) they wait until the folder is trusted,
// asked without stopping anything (App::trust_offer), and "not now" is
// remembered until blit quits.
#include <string>

namespace blit {

bool folder_trusted(const std::string& root);
void folder_trust(const std::string& root);
// The git work tree a folder is in (the folder with .git), else "".
std::string folder_work_tree(const std::string& root);
// A git work tree with a remote: its files came from someone else.
bool folder_from_elsewhere(const std::string& root);
// Whether its own project files wait (trust.projects on, from elsewhere,
// not trusted). Another machine's folders do not: what runs there is theirs.
bool folder_held_back(const std::string& root);
void trust_projects_set(bool on);  // (trust.projects, as the settings have it now)
// "Not now", for as long as blit runs: not asked again.
void folder_trust_later(const std::string& root);
bool folder_trust_asked(const std::string& root);

}  // namespace blit
