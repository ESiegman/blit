#pragma once
// A program started so that it cannot change the user's files, whatever it
// runs: it, and all it starts, writes only in the folders it is given (and
// to /dev/null and the like). Reading is as ever, and so is the network.
// For code run without being asked for each time, as live values are.
//
// The system holds it to that, not the program's good will: Landlock on
// Linux (5.13 and later; blit confines itself, then becomes the program),
// sandbox-exec on a Mac. Neither needs any rights. Where the system cannot,
// the program is not run.
#include <string>
#include <vector>

namespace blit {

// `argv` started confined to `folders` (each there already): what to start
// instead. `blit`: this program's path. `temporary`: on a Mac, how the names
// begin of what it may write in the user's temporary folder too, for a
// program that asks the system for that folder, whatever $TMPDIR says.
std::vector<std::string> confined_argv(const std::string& blit, const std::vector<std::string>& folders, const std::vector<std::string>& argv,
                                       const std::vector<std::string>& temporary = {});

// blit --confined FOLDER... -- PROGRAM ARGS...: what that starts on Linux.
// Returns only if it could not, which it has said, with the exit status.
int confined_main(int argc, char** argv);

}  // namespace blit
