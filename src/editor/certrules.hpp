#pragma once
// The SEI CERT C and C++ coding standards: their rules, by the numbers the
// standards give them, each with what it asks in a few words of blit's own;
// and which checks of which programs find what one forbids. A program is a
// row of cert_tools(), its checks rows of a table (certrules.cpp): adding
// one is adding those.
#include "rulecheck.hpp"

namespace blit {

struct CertRule {
    const char* id;      // "ERR34-C", "MEM50-CPP"
    const char* asks;
    bool advice = false; // a recommendation, or a rule of an earlier edition: named where a check finds it
};
const std::vector<CertRule>& cert_rules();
const CertRule* cert_rule(std::string_view id);

// clang-tidy and cppcheck.
const std::vector<RuleTool>& cert_tools();

// The CERT rule a tool's check is of ("": none). checks: the name, or
// several with commas between, as clang-tidy gives a check with aliases;
// cpp: the file is C++, to which the C++ standard applies, and those of C's
// rules it takes over.
std::string cert_rule_of(const RuleTool& tool, std::string_view checks, std::string_view message, bool cpp);
// A file is C++ by its name (a .h: `header`).
bool cert_cpp_file(std::string_view path, bool header);

// The rules a tool looks for, in the languages asked for. (`listed`: the
// checks this version of it has, one a line, as it lists them; "": taken to
// have all.)
std::vector<std::string> cert_looked_for(const RuleTool& tool, std::string_view listed, bool c, bool cpp);

// The end of the page: the rules that were looked for and kept, and those no
// tool here can tell.
std::string cert_coverage(const std::vector<std::string>& looked_for, const std::vector<RuleHit>& hits, bool c, bool cpp);

}  // namespace blit
