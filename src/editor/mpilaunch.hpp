#pragma once
// The programs that start an MPI program's ranks (Open MPI's mpirun, MPICH's
// and Intel MPI's mpiexec, Slurm's srun): which one a command starts them
// with, how each is asked to say whose a line is and to give every rank an
// environment, and the command written again so. Each is a row of
// mpi_launchers(); nothing else in blit names one. And blit's recorder of
// where the ranks wait (mpirun/blit_mpiwait.c), as it is made there.
// Pure: text in, text out; src/app/appmpi.cpp runs them.
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct MpiLauncher {
    const char* id;
    const char* name;
    const char* says;  // in what `--version` prints
    // The options that have it name each line's rank, a word each; and those
    // that do so as they may already be in a command (blit's are left out then).
    std::vector<std::string_view> label;
    std::vector<std::string_view> own_labels;
    // NAME=VALUE for every rank, as options (all of them at once).
    std::vector<std::string> (*env)(std::span<const std::pair<std::string, std::string>>);
    // The signal it gives its ranks time after, or hands on to them: the
    // recorder then writes what it has.
    const char* stop;
};
std::span<const MpiLauncher> mpi_launchers();

// Where a command names its launcher: the word's place in the text, its name
// as it is typed ("" : it names none). Words before it (NAME=value, `time`,
// another command and its &&) stay as they are.
struct MpiCommand {
    std::string launcher;
    size_t at = 0, end = 0;
    bool found() const { return !launcher.empty(); }
};
MpiCommand mpi_command(std::string_view command);
// How many ranks it asks for (-np 8, -n 8, --ntasks=8; 0: not said).
u32 mpi_ranks_asked(std::string_view command);

// Asked of the machine first, in the folder: which launcher it is, and the
// compiler wrapper that goes with it.
struct MpiFound {
    const MpiLauncher* launcher = nullptr;
    std::string version;  // its own first line
    std::string cc;       // mpicc ("": there is none)
    std::string system;   // uname -s
};
std::string mpi_probe(std::string_view launcher);
MpiFound mpi_found(std::string_view out);

// The recorder: its source, and the script that makes it in `dir` (given the
// source on its input; made again only when that, or the compiler, changed)
// and empties the folder its records go to. It prints the library's path.
std::string_view mpi_recorder_source();
std::string mpi_recorder_script(const std::string& dir, const MpiFound& found);
std::string mpi_records_dir(const std::string& dir);

// A command run by a shell that writes its process id into `dir` first, and
// the script that asks what that shell started to stop (the launcher's own signal).
std::string mpi_run_script(const std::string& command, const std::string& dir);
std::string mpi_stop_script(const std::string& dir, const MpiLauncher& l);

// The command as it is to be run: each line said to be its rank's, and, with
// a `recorder` (its library), every rank recorded into mpi_records_dir(dir).
std::string mpi_command_for(std::string_view command, const MpiCommand& at, const MpiFound& found, const std::string& recorder = {}, const std::string& dir = {});

}  // namespace blit
