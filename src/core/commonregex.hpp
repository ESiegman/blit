#pragma once
// Regular expressions as most tools write them, (a|b)+, for a highlight
// query's #match?, a log's filter and a task's settings. Written over as
// Vim's and run by its engine (agentcore/regex.hpp), blit's only one.
#include <memory>
#include <string_view>

namespace blit {

// Alternation, groups, sets, . * + ? {n} {n,m}, anchors, \b \B, \d \w \s
// and \n \t \r \f \x41. A search: it may match anywhere in the text; ^ and
// $ are the text's ends, not a line's, and "." takes a line break too. A
// \c (as in Vim) makes it ignore case. An escape it does not know (\1, \p)
// is no pattern, not the letter. Compile once, search many times, from any
// thread.
class Regex {
public:
    explicit Regex(std::string_view pattern);
    Regex(Regex&&) noexcept;
    ~Regex();
    bool ok() const;  // false: the pattern did not parse, and nothing matches
    bool search(std::string_view text) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

bool regex_match(std::string_view text, std::string_view pattern);

}  // namespace blit
