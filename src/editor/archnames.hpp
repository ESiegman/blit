#pragma once
// What each module of a project shows to the others: the files of it that
// others include or import, the names those files declare (C and C++: at
// the top and in namespaces; Python: at the top, no _underscore, __all__
// if there is one), and which of them the others use. By reading the text,
// with no compiler. apparchrules.cpp shows it, and what an include to cut
// is there for.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "archmodel.hpp"
#include "common.hpp"

namespace blit {

struct ArchName {
    std::string name;
    const char* kind = "";  // "class", "function", "type", "variable", "macro", "module"
    u32 line = 0;           // (from 1)
    std::vector<std::string> also;  // names that come with it: a plain enum's
};
// The names a file declares for others (none for a language not read so:
// only C, C++, Python, and Verilog's modules).
std::vector<ArchName> arch_names(const std::string& path, const std::string& text);

struct ArchShownFile {
    std::string path;
    std::vector<std::string> users;  // the files of other modules that depend on it themselves, sorted
    std::vector<std::string> modules;  // theirs
    std::vector<ArchName> used, unused;  // its names, by whether any file of another module that reaches it has the word
};
struct ArchShown {
    std::string module;
    std::vector<ArchShownFile> files;  // the most used first
    size_t own = 0;                    // its files no other module depends on
};
// module_of: a file's module ("" for none: left out).
std::vector<ArchShown> arch_shown(const std::vector<ArchFile>& files, const std::vector<ArchDep>& deps, const std::function<std::string(const std::string&)>& module_of);

// The names of `to` that `from` uses, by their words (what cutting the dependency has to do without).
std::vector<std::string> arch_used(const ArchFile& from, const ArchFile& to);

}  // namespace blit
