#pragma once
// How a file is compiled: the one answer for every view that compiles it
// (its assembly, IR, passes, loops, layouts, C++ written out...). Its command from
// the project's database, else the plain compiler's; the compiler in one of
// your own builds (compiler.builds) in place of its own; and the options set
// for it with "Change the compiler's options for the assembly…", kept here by
// its path while blit runs.
#include <string>
#include <vector>

#include "ir.hpp"

namespace blit {

class Workspace;

// The options set for a file, by its whole path (the main thread's).
const std::vector<std::string>& file_options(const std::string& path);
void file_options_set(const std::string& path, std::vector<std::string> words);

// What is known on the main thread before a file's command is looked for.
struct FileCompileAsk {
    std::string path, root;           // the file, the folder worked in
    std::vector<std::string> builds;  // compiler.builds (none for another machine's file: they are this one's)
    std::vector<std::string> extra;   // the options set for it
};
FileCompileAsk file_compile_ask(const std::string& path, Workspace& workspace);
// A file's compile (a worker's call: it reads the compile database).
FileCompile file_compile(const FileCompileAsk& ask);
// The same for a command found already (a header's: that of a source that includes it).
FileCompile file_compile(const FileCompileAsk& ask, std::vector<std::string> command, std::string dir);
// One of LLVM's other programs here (llc, llvm-mca): that of a build of your
// own, else the PATH's (or a versioned one's, the newest), else Homebrew's
// LLVM's, else ROCm's. "": none is there.
std::string llvm_program(const OwnCompilers& own, const std::string& name);

// The command that compiles a file, as its build has it: its words with its
// outputs left out, and the folder it is run in; false: it has none.
// (db_seen: only which database has it is asked; from: the build folder it is of.)
bool command_for(const std::string& file, const std::string& root, std::vector<std::string>* argv, std::string* dir, std::string* db_seen = nullptr, std::string* from = nullptr);
// The compile_commands.json clangd would find for a file: the one that has
// its command, and its text ("": none has); the one that would, whether it
// has the file or not; and whether one has it (1 yes, 0 one is there without
// it, *db which, -1 none is there).
std::string database_for(const std::string& file, const std::string& root, std::string* text);
std::string compile_database_path(const std::string& file, const std::string& root);
int compile_command_known(const std::string& file, const std::string& root, std::string* db);

}  // namespace blit
