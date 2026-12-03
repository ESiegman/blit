#pragma once
// Another editor's project files, as STM32CubeIDE's VS Code extension,
// ESP-IDF's and PlatformIO's write them: .vscode/tasks.json (each a task of
// the Build tab's, under "VS Code") and .vscode/launch.json (each a run
// configuration F5 debugs). JSON with comments and trailing commas, as VS
// Code reads it; ${workspaceFolder}, ${workspaceFolderBasename},
// ${userHome}, ${env:NAME} and ${pathSeparator} filled in (${file} and the
// rest of the file in front's are the Build tab's own, at run time), the
// platform's own part ("osx", "linux") over the rest.
//
// They are not the user's own files: none of them is run before the folder
// is trusted (trust.hpp), each marked `foreign`.
#include <string>
#include <string_view>
#include <vector>

#include "build.hpp"

namespace blit {

// JSON with comments (// and /* */) and trailing commas, as plain JSON.
std::string jsonc_plain(std::string_view text);

// The folder's .vscode/tasks.json and launch.json read; `problem` says what
// is wrong with either, if anything is.
std::vector<BuildTask> read_vscode(const std::string& root, std::string* problem);

}  // namespace blit
