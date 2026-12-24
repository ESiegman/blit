#pragma once
// The architecture's reports as Markdown (apparch.cpp and apparchrules.cpp
// show them): what the rules of layers.toml say and what breaks them, what
// to cut to break the cycles, and what each module shows to the others.
#include <map>
#include <string>
#include <vector>

#include "archnames.hpp"
#include "archrules.hpp"

namespace blit {

// A text with nothing in it read as Markdown; a link to a line of a file of the project.
std::string arch_md(const std::string& s);
std::string arch_line_link(const std::string& root, const std::string& rel, u32 line);

struct ArchLooked {
    std::string rules_path;  // "" none: there are no rules
    std::string baseline_path;
    bool has_baseline = false;
    ArchRules rules;
    std::vector<ArchMistake> mistakes;
    ArchVerdict verdict;
    std::vector<std::string> files;
};
std::string arch_rules_page(const std::string& root, const ArchLooked& k);

// `what`: what the first ones are cycles of ("layers", "folders"). names:
// what each dependency to cut is there for, by its two files.
struct ArchCutNames {
    std::map<std::pair<std::string, std::string>, std::vector<std::string>> used;
    std::map<std::string, bool> named;  // whether a file's names can be read
};
std::string arch_cuts_page(const std::string& root, const std::string& what, const std::vector<ArchCycle>& modules, const std::vector<ArchCycle>& files, const ArchCutNames& names);

// rules: null for modules that are folders.
std::string arch_shown_page(const std::string& root, const std::vector<ArchShown>& shown, const ArchRules* rules);

}  // namespace blit
