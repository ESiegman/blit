#pragma once
// Folders trusted to run what other tools' project files say (.vscode's
// tasks.json and launch.json: vscode.hpp): asked once a folder, with what
// would run shown, and remembered (blit's cache, `trusted-folders`), per
// folder and per machine (a folder there is its ssh://host path). A folder
// inside a trusted one is trusted.
#include <string>

namespace blit {

bool folder_trusted(const std::string& root);
void folder_trust(const std::string& root);

}  // namespace blit
