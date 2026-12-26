#pragma once
// What the Problems tab and F8 leave out: the kinds less severe than one,
// every file's but the one in front, and the rules hidden by name (a lint
// rule, an error's number). It is kept with a folder's session as one line.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct ProblemFilter {
    static constexpr u8 kErrors = 1, kWarnings = 2, kAll = 4;  // (the language servers' numbers: 1 error, 2 warning, 3 information, 4 hint)
    u8 most = kAll;                   // the least severe kind shown
    bool here = false;                // only the file in front's
    std::vector<std::string> hidden;  // the rules left out, in the order they were hidden

    bool operator==(const ProblemFilter&) const = default;
    bool on() const { return most < kAll || here || !hidden.empty(); }
    bool shows(u8 severity, std::string_view code, bool in_front) const;
    // A rule hidden, or shown again if it was: true if it is hidden now.
    // (One that has no name, or could not be kept on a line: false.)
    bool toggle(std::string_view code);
    // The next of every kind, errors and warnings, errors only.
    void fewer() { most = most >= kAll ? kWarnings : most == kWarnings ? kErrors : kAll; }

    // "errors only, this file, 2 rules hidden" (a rule alone: "unused-includes hidden"); "" for all.
    std::string said() const;
    // As the session has it ("" when all is shown), and read back.
    std::string kept() const;
    static ProblemFilter read(std::string_view kept);
};

// What names a problem's rule: its code, or where it has none the option a
// compiler puts at its message's end ("unused variable 'x' [-Wunused-variable]";
// one made an error, "[-Werror=unused-variable]", is the same rule).
std::string problem_rule_of(std::string_view code, std::string_view message);

// A problem as it is copied: "src/a.c:3:7: unused variable 'x'", the line
// and column where they are known (from 1).
std::string problem_copied(std::string_view path, u32 line, u32 col, std::string_view message);

}  // namespace blit
