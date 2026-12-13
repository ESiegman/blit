#pragma once
// A regular expression tried against text with Python's own `re` (what the
// program will run, not an imitation): each match and its groups, as byte
// offsets into the text, on a page.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct PyReGroup {
    std::string name;            // "" when it has none
    long start = -1, end = -1;   // bytes; -1: the group took no part
};
struct PyReMatch {
    long start = 0, end = 0;
    std::vector<PyReGroup> groups;  // 1..n
};
struct PyReRun {
    std::string error;  // the pattern did not compile: Python's message
    long error_at = -1; // (where in the pattern)
    std::vector<PyReMatch> matches;
    bool more = false;  // stopped at the most asked for
};

// The Python that reads the pattern and the text from the files named by
// argv[1] and argv[2] and prints each match ("m START END", then "g NAME
// START END" for each group; "e POS MESSAGE" when it will not compile).
std::string regex_script(size_t most = 2000);
PyReRun regex_parse(std::string_view out);
// The page: the pattern, the count, each match with its line (from
// `first_line`, linked into `path` when there is one) and groups.
std::string regex_markdown(const PyReRun& r, std::string_view pattern, std::string_view text, const std::string& path, u32 first_line);

}  // namespace blit
