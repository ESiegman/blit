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

// What a program confined is held to besides, or let do.
struct ConfineAlso {
    // Nothing outside this machine reached: no network (a Mac's leaves it
    // this machine's own, 127.0.0.1; Linux's none), no socket of another
    // program's (Docker's, ssh's agent) on a Mac, no board on USB. Against
    // what a script does without a thought, not one that means to get out.
    bool offline = false;
    // On Linux, a file's mode and times set as ever, which else does nothing
    // there: for a build, whose linker makes its program one to run. (The
    // system cannot tell there whose file it is: a file outside keeps its
    // text, not its mode.)
    bool modes = false;
};

// `argv` started confined to `folders` (each there already): what to start
// instead. `blit`: this program's path. `temporary`: on a Mac, how the names
// begin of what it may write in the user's temporary folder too, for a
// program that asks the system for that folder, whatever $TMPDIR says.
std::vector<std::string> confined_argv(const std::string& blit, const std::vector<std::string>& folders, const std::vector<std::string>& argv,
                                       const std::vector<std::string>& temporary = {}, ConfineAlso also = {});

// blit --confined [offline] [modes] FOLDER... -- PROGRAM ARGS...: what that starts on Linux.
// Returns only if it could not, which it has said, with the exit status.
int confined_main(int argc, char** argv);

}  // namespace blit
