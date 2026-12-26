#pragma once
// A program, a core file or a project's folder looked at before a debugger
// is started on it: whether a program reads what is typed to it, the
// program a core is of, the languages a folder's sources are in. The files
// are as they come (anyone's), so every size they give is checked before
// it is used.
#include <string>

#include "common.hpp"

namespace blit {

// Whether a program here (ELF or Mach-O, 64-bit) uses C's stdin, C++'s
// std::cin, scanf, getchar or gets of its libraries, by its symbols (on
// Linux, stdin and std::cin copied into it as its own). Only its headers
// and symbol table are read.
bool binary_reads_input(const std::string& path);

// The program a core file is of, as the core itself says (this machine's
// ELF cores): of the files it had mapped (its NT_FILE note), the one whose
// name its NT_PRPSINFO names (pr_fname, the first 15 characters), else the
// first. "" where it cannot be read.
std::string core_program(const std::string& core);

// Which of the languages with exceptions of their own a folder has sources
// in, however they are laid out: its folders gone through a few deep, the
// nearest first, but for hidden ones, what a build made and node_modules.
// Of a folder with more in it than is looked at (`most` names), C++ is
// taken to be there.
struct SourceKinds {
    bool cxx = false, ada = false;
};
SourceKinds source_kinds(const std::string& root, size_t most = 20000);

}  // namespace blit
