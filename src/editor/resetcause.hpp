#pragma once
// Why a chip last reset, from the register it keeps the cause in. What each
// chip family calls it is data, not code: kBuiltIn in resetcause.cpp, JSON
// of the same form a project's own .blit/chip.json has (its rules are
// looked at first; chipdesc.hpp's are in it too), so another chip is another entry:
//
//   { "resets": [ {
//       "name": "My SoC",
//       "registers": ["SYS.RSTINFO@0xF0001000"],   // PERIPHERAL.REGISTER as its SVD names it, and where it is for a chip with no SVD
//       "flags": [ { "field": "WDT", "bits": "2", "cause": "the watchdog ran out", "implies": ["PIN"] }, ... ],
//       "codes": [ { "field": "CAUSE", "bits": "3:0", "values": { "1": "power came on" } } ],
//       "none": "what no flag set means", "cleared": "how the flags are cleared" } ] }
//
// "flags" are bits, one a cause, the most telling first (a field may give
// several names, "LPWRRSTF|LPWRSTF"); one that is set with another as a
// matter of course is in that other's "implies" ("*": all the others).
// "codes" are numbers, one a cause.
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "regsource.hpp"

namespace blit {

struct ResetFlag {
    std::vector<std::string> fields;  // (the names it goes by)
    i32 lsb = -1, width = 1;          // (its bits, where the rule says: a chip with no SVD)
    std::string cause;
    std::vector<std::string> implies;
};
struct ResetCode {
    std::vector<std::string> fields;
    i32 lsb = -1, width = 1;
    std::string of;  // ("the application core's": more than one code)
    std::map<u64, std::string> values;
};
struct ResetRule {
    std::string name;
    std::vector<std::string> registers;
    std::vector<ResetFlag> flags;
    std::vector<ResetCode> codes;
    std::string none, cleared;
};

// Rules read from JSON, added to `out`; false, with why, when it is not such a file.
bool reset_rules_read(const std::string& json, std::vector<ResetRule>* out, std::string* why);
// blit's own.
const std::vector<ResetRule>& reset_rules();

// A rule that fits the chip: its registers there, and where each flag and code is in them.
struct ResetPlace {
    std::string reg, field;
    u64 address = 0;
    u32 lsb = 0, width = 1;
    size_t rule_at = 0;  // (which of its flags or codes)
    bool code = false;
};
struct ResetPlan {
    const ResetRule* rule = nullptr;  // (null: none fits)
    std::vector<SvdRegister> registers;  // those to read, each with its peripheral's name before it
    std::vector<ResetPlace> places;
};
// The rule that finds the most of its flags and codes in the chip's
// registers, the first of those that find as many (`chip` null: no SVD,
// only a rule that says where its registers are).
ResetPlan reset_plan(const std::vector<ResetRule>& rules, const RegIndex* chip);

// What the registers' values say.
struct ResetLine {
    std::string text;
    u8 style = 0;  // (0 plain, 3 a cause that is set, 4 quiet)
};
struct ResetReport {
    std::string headline;  // "The independent watchdog ran out (IWDGRSTF)"
    std::vector<ResetLine> lines;
};
ResetReport reset_report(const ResetPlan& plan, const std::map<u64, std::string>& got);

}  // namespace blit
