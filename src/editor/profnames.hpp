#pragma once
// A profile's function names as the profiler shows them (appprofile.cpp):
// short enough for a frame of the flame graph, tidied for its list, bare as
// a definition in the source says them.
#include <string>
#include <string_view>

namespace blit {

// Function names as short as can still be told apart in a frame: no
// parameters, no namespaces or classes in front (an operator keeps its
// class: "vector::operator[]"), no libc++'s "[abi:ne200100]".
std::string prof_short_name(std::string_view whole);

// A name as the list shows it: whole, but without what only says how
// the library was built (libc++'s std::__1:: and [abi:ne200100]) or what
// a container is always given (its default allocator).
std::string prof_tidy_name(std::string_view whole);

// The name without template arguments either: what a definition in the source says.
std::string prof_bare_name(std::string_view name);

}  // namespace blit
