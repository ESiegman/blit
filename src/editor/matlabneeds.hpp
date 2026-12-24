#pragma once
// What a MATLAB program needs, read from its text: the functions it calls,
// the MATLAB product each is of (a toolbox, bought and licensed on its own),
// and what of it GNU Octave has: in Octave itself, in one of its packages
// (pkg load signal), or not at all, with what to use in its place. And the
// ways of writing MATLAB has and Octave has not, or reads as something else.
//
// The table's names were each looked for in Octave 11.3 (exist, and what
// Octave itself says of a name it knows to be missing); another Octave is
// asked about the names of the program at hand (octave_ask, octave_answer).
//
// Nothing here runs anything: text in, what it needs out.
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A function of MATLAB's or a toolbox's.
struct MatlabKnown {
    std::string_view product;  // "MATLAB", "Signal Processing Toolbox"
    std::string_view package;  // in Octave: "core" itself, a package's name, "" nowhere
};
bool matlab_known(std::string_view name, MatlabKnown* out);
// What to write in place of a function Octave has not ("" nothing better known).
std::string_view octave_instead(std::string_view name);
// The name a product's licence goes by (license('test', ...)), "" not known.
std::string_view matlab_license_feature(std::string_view product);
std::vector<std::string> matlab_product_names();  // those whose licence's name is known

// A program's text, read: the names it calls or uses (each with its lines,
// from 1), those it makes itself (its functions, what it assigns to), and
// the ways of writing Octave has not.
struct MatlabCode {
    struct Way {
        u32 line = 0;
        std::string what, instead;
    };
    std::map<std::string, std::vector<u32>, std::less<>> uses;
    std::set<std::string, std::less<>> makes;
    std::vector<Way> ways;
};
MatlabCode matlab_code(std::string_view text);

// What a program lacks in Octave.
struct OctaveLack {
    std::string file;         // (a name's file, where a program has several)
    std::string name;         // the function; "" a way of writing
    std::vector<u32> lines;
    std::string product;      // MATLAB's product that has it
    std::string package;      // Octave's package that has it, not installed here ("" none has)
    std::string what;         // a way of writing: what differs
    std::string instead;
};

// The names of a program worth asking an Octave about: those it uses and
// neither makes itself nor finds in the project (`ours`).
std::vector<std::string> octave_names(const MatlabCode& code, const std::function<bool(const std::string&)>& ours);
// The statement that asks Octave about them, and its answer read: each name
// Octave has not ("" as the package), or whose package is not installed.
std::string octave_ask(const std::vector<std::string>& names);
bool octave_answer(std::string_view said, std::map<std::string, std::string, std::less<>>* missing);

// What the program lacks: by an Octave's answer, or (none asked: null) by the table.
std::vector<OctaveLack> octave_lacks(const MatlabCode& code, const std::string& file, const std::function<bool(const std::string&)>& ours,
                                     const std::map<std::string, std::string, std::less<>>* answer);
// A line that says it ("Octave lacks table (line 4) and contains (line 9)"), "" nothing lacking.
std::string octave_lacks_line(const std::vector<OctaveLack>& lacks);
// The report's part on it, as Markdown.
std::string octave_lacks_page(const std::vector<OctaveLack>& lacks);

}  // namespace blit
