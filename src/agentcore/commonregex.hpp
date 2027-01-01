#pragma once
// Regular expressions as most tools write them, (a|b)+, for a highlight
// query's #match?, a filter (fieldfilter.hpp) and a task's settings. Written over as
// Vim's and run by its engine (agentcore/regex.hpp), blit's only one.
#include <memory>
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

// Alternation, groups, sets, . * + ? {n} {n,m}, anchors, \b \B, \d \w \s
// and \n \t \r \f \x41. A search: it may match anywhere in the text; ^ and
// $ are the text's ends, not a line's, and "." takes a line break too. A
// \c (as in Vim) makes it ignore case. An escape it does not know (\1, \p)
// is no pattern, not the letter. Compile once, search many times, from any
// thread.
class Regex {
public:
    // kFilter: a pattern typed to filter by. A capital in it makes case
    // count, as in a search (else either does), \C makes it count too, and
    // \< \> are a word's start and end.
    enum For : u8 { kMatch, kFilter };
    explicit Regex(std::string_view pattern, For what = kMatch);
    Regex(Regex&&) noexcept;
    ~Regex();
    bool ok() const;  // false: the pattern did not parse, and nothing matches
    bool search(std::string_view text) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// A filter's pattern for another engine (Python's, Perl's, RE2): what
// Regex(pattern, kFilter) matches, its case rule said in the pattern.
std::string regex_filter_elsewhere(std::string_view pattern);

bool regex_match(std::string_view text, std::string_view pattern);

}  // namespace blit
