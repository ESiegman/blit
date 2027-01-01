#pragma once
// A finding of the rule checks (rulecheck.hpp) accepted where it is: a
// comment before its line with the reason, then the words that each tool
// that found it reads. A rule accepted in a whole file or folder is a line
// of .blit/accepted.txt instead (accepted.hpp).
#include <string>
#include <string_view>

#include "rulecheck.hpp"

namespace blit {

// The lines that waive a finding, to go before its line of `text`: the
// reason (and its end date), then what its tools read ("": it can't be
// waived there, and why).
std::string rule_waive_comment(std::string_view text, const RuleHit& hit, std::string_view lang, std::string_view reason, std::string* why, const std::string& until = {});

}  // namespace blit
