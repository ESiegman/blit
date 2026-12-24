#pragma once
// Findings of the rule checks (rulecheck.hpp) that a project accepts, each
// with its reason: on a line, by the comment the tool that found it knows;
// or a rule in a file or folder, by a line of .blit/rule-waivers.txt, which
// is read and reviewed as the sources are:
//
//   ERR33-C src/log.c: a log line that cannot be written has nowhere to be said
//   no-malloc tools/**: runs on the desk, not on the board
//
// A path is from the project's folder; a * in it stands for any run of
// characters in a name, ** for any number of folders. One with no reason
// waives nothing.
#include <string>
#include <string_view>
#include <vector>

#include "rulecheck.hpp"

namespace blit {

struct RuleWaiver {
    std::string rule, path, reason;
    u32 line = 0;  // from 1
};
struct RuleWaivers {
    std::vector<RuleWaiver> list;
    std::vector<std::pair<u32, std::string>> wrong;  // lines that are none: the number (from 1) and why

    // The waiver for a rule in a file, a path from the project's folder (null: none).
    const RuleWaiver* find(std::string_view rule, std::string_view path) const;
};
RuleWaivers rule_waivers(std::string_view text);
// The file's text with one added (begun with what it is, where it was empty).
std::string rule_waiver_added(std::string_view text, const RuleWaiver& w);

// The lines that waive a finding where it is, to go before its line of
// `text`: the reason, then what its tools read ("": it can't be waived
// there, and why).
std::string rule_waive_comment(std::string_view text, const RuleHit& hit, std::string_view lang, std::string_view reason, std::string* why);

}  // namespace blit
