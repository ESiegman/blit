#pragma once
// Valgrind's report read (apppytools.cpp runs it, the Problems tab lists
// it): each error, where in the project it was, and its stacks.
#include <string>
#include <string_view>
#include <vector>

#include "buildscan.hpp"

namespace blit {

// Valgrind's XML (--xml=yes): each error's kind, what it says, and its
// stack, as problems: at the stack's first frame in a file of the
// project's (else its first with a file), the rest of the stack its notes.
// What the error is about follows there, each under a note with no place
// that says what it is: where the memory was freed, where it was
// allocated, a race's other access.
std::vector<BuildProblem> valgrind_problems(std::string_view xml, const std::string& root);

}  // namespace blit
