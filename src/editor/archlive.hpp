#pragma once
// A project's dependencies kept while it is edited, for the rules checked
// as one types (archrules.hpp): every source read once, then only what was
// written since, or the text of an open file in place of its own. A file
// changed asks for its own dependencies alone; one made, taken away or
// renamed (or that defines other modules) for everyone's. No window and no
// thread of its own: apparchrules.cpp runs it off the main thread.
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "archmodel.hpp"
#include "archrules.hpp"

namespace blit {

// An open file with changes not saved: its text (null: its file's again).
struct ArchTyped {
    std::string path;  // relative
    std::shared_ptr<const std::string> text;
};

class ArchLive {
public:
    // What is in the folder now: `disk` looks for files written, made and
    // taken away since the last time (always, the first time); what is typed
    // is taken as well. True if any dependency may have changed.
    bool follow(const std::string& root, const ArchRules& rules, bool disk, const std::vector<ArchTyped>& typed);
    std::vector<std::string> files() const;
    std::vector<ArchDep> deps() const;
    size_t read() const { return read_; }  // files read by the last follow (the tests)

private:
    struct File {
        u64 stamp = 0;
        ArchFacts facts;
        std::vector<ArchDep> deps;
        std::shared_ptr<const std::string> typed;  // (its text while it has changes not saved)
    };
    bool text_of(const std::string& path, const File& f, std::string* text) const;
    std::string root_;
    std::vector<std::string> exclude_;
    std::map<std::string, File> files_;
    ArchResolver names_;
    size_t read_ = 0;
};

}  // namespace blit
