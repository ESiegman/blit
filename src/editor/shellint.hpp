#pragma once
// Shell integration: what a terminal tab's login shell is started with so
// that it marks its prompts, what is typed, each command's output and how
// it ended (OSC 133, read by term.hpp), and says the folder it is in (OSC
// 7), without touching the user's own files. zsh is started with ZDOTDIR
// at a folder of blit's whose .zshenv puts it back and reads the user's;
// bash with --init-file, a file that reads the user's startup files as a
// login shell would; fish with blit's folder first in XDG_DATA_DIRS, whose
// vendor_conf.d file takes it out again. Another shell is started as it
// always was, with no marks (and none guessed at).
//
// The files (src/editor/shell/, built in) are written by the command itself, the
// first time, into a folder named for what is in them: here in blit's
// cache, on another machine in ~/.cache/blit/shell, so that the agent
// needs nothing new.
#include <string>
#include <vector>

namespace blit {

// The argv that starts the user's login shell ("${SHELL:-/bin/sh}" -l)
// with the integration, after `prelude` (sh code: LANG and the like). The
// files go under `dir`, a path here; empty: on another machine, under
// "${XDG_CACHE_HOME:-$HOME/.cache}/blit/shell" there.
std::vector<std::string> shell_integration_argv(const std::string& prelude, const std::string& dir);
// The same files' contents, by name (zsh/.zshenv, blit.bash, fish/...): for the tests.
std::string shell_integration_file(const std::string& name);

}  // namespace blit
