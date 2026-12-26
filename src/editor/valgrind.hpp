#pragma once
// Valgrind's report read (apppytools.cpp runs it, the Problems tab lists
// it): each error, where in the project it was, and its stacks.
#include <string>
#include <string_view>
#include <vector>

#include "buildscan.hpp"

namespace blit {

// Its tools blit runs a program under, the usual one first.
struct ValgrindTool {
    const char* name;   // --tool='s
    const char* finds;  // in a few words
    const char* flags;  // ("" none of its own)
};
inline constexpr ValgrindTool kValgrindTools[] = {
    {"memcheck", "invalid accesses, uninitialised values, leaks", "--leak-check=full --track-origins=yes"},
    {"helgrind", "data races, lock order, misused pthreads calls", ""},
    {"drd", "data races, misused pthreads calls; less memory", ""},
};
// The sh line that runs a program (`args`: words for sh as they are) under
// one, its report written to `xml` (which only its owner may read).
std::string valgrind_command(const ValgrindTool& tool, const std::string& xml, const std::string& program, const std::string& args);

// Valgrind's XML (--xml=yes): each error's kind, what it says, and its
// stack, as problems: at the stack's first frame in a file of the
// project's (else its first with a file), the rest of the stack its notes.
// What the error is about follows there, each under a note with no place
// that says what it is: where the memory was freed, where it was
// allocated, a race's other access, where a lock was first seen.
std::vector<BuildProblem> valgrind_problems(std::string_view xml, const std::string& root);

}  // namespace blit
