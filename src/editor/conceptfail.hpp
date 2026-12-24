#pragma once
// Why a constraint failed, as a tree of its parts. A compiler says why a
// template cannot be used as a list of notes, each at a place inside a
// concept's definition; what those definitions are made of (&&, ||, a
// requires-expression's requirements) is in the source. So the notes are
// put on the parts of the source they are at, a concept's own parts under
// the place that names it, and what no note is of is known from that: met,
// or not looked at since something before it had failed already.
//
// Both ways compilers write their notes are read: Clang's ("because 'int'
// does not satisfy 'Shape'", "and ..."), and GCC's ("required for the
// satisfaction of 'Shape<T>' [with T = int]", the innermost first), as lines
// each with its place, or as a list with bullets and the places under them.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct ConceptPlace {
    std::string path;       // as the compiler wrote it ("": none)
    u32 line = 0, col = 0;  // from 1
    bool operator==(const ConceptPlace&) const = default;
};
struct ConceptPart {
    enum State : u8 { kFailed, kMet, kNotChecked };
    u32 depth = 0;
    State state = kFailed;
    std::string text;       // as the source has it: "HasArea<T>", "{ t.area() } -> Number"; "one of:" over the sides of a ||
    std::string why;        // what the compiler said of it ("": nothing)
    ConceptPlace place;
};
// An error, and each template that could not be used for its constraints.
struct ConceptFailure {
    ConceptPlace place;
    std::string message;
    std::vector<ConceptPlace> through;  // the uses it came from ("required from here")
    std::vector<ConceptPart> parts;     // parents before their parts; those of depth 0 are the templates
};
// `source`: a file's text, by a path as the compiler wrote it ("": not there).
std::vector<ConceptFailure> concept_failures(std::string_view output, const std::function<std::string(const std::string&)>& source);

// The compile command made into one that says all of that for every error,
// whichever compiler it is of (`version`: what its --version says).
std::vector<std::string> concept_command(std::vector<std::string> compile, std::string_view version);

}  // namespace blit
