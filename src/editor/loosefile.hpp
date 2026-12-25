#pragma once
// A source file with no project around it: the command that builds and runs
// it alone, and the one that only compiles it. C, C++ and Python, by its
// extension (a row of loosefile.cpp's table each). A compile_flags.txt in the
// folder, which clangd reads, gives the compiler's flags; a script that names
// its own dependencies (PEP 723) is run by uv. Pure: what is in those files
// is given, nothing is run or read here.
#include <string>
#include <string_view>
#include <vector>

namespace blit {

// Whether blit runs a file of this name alone.
bool loose_file(std::string_view path);

struct LooseAround {
    std::string flags;     // compile_flags.txt's text ("": none)
    std::string python;    // the folder's own Python (".venv/bin/python"; "": python3)
    std::string head;      // a script's first lines
    std::string made_in;   // the folder a compiled program is put in, made if it is not there
};
// A line for sh, run in the folder: the file compiled if it has to be, then
// run if that went well. "": not a file of these.
std::string loose_run(const std::string& path, const LooseAround& around);

// The words that compile it and make nothing of it but its problems; none for
// a file no compiler takes.
std::vector<std::string> loose_compile(const std::string& path, std::string_view flags);

// PEP 723's block ("# /// script") in a script's first lines.
bool script_names_needs(std::string_view head);

}  // namespace blit
