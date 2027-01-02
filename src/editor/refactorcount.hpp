#pragma once
// What is left of every refactor's steps (refactorsteps.hpp), kept while
// the project is edited: each step's files searched once, then only those
// written since, or the text of an open file in place of its own, and a
// step whose searches were changed. No window and no thread of its own:
// apprefactorsteps.cpp runs it off the main thread.
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "finder.hpp"
#include "refactorsteps.hpp"

namespace blit {

// An open file with changes not saved: its text (null: its file's again).
struct RefactorTyped {
    std::string path;  // from the project's folder
    std::shared_ptr<const std::string> text;
};

// What a step's new text (RefactorStep::to) changes in a file's text: each
// place it counts there, in order, as bytes of it. None without a new text.
struct RefactorReplace {
    u64 start = 0, end = 0;
    std::string text;
};
std::vector<RefactorReplace> refactor_replaced(const RefactorStep& s, std::string_view text);

class RefactorCount {
public:
    // What is in the folder now: `disk` looks for files written, made and
    // taken away since the last time (always, the first time); what is typed
    // is taken as well. A pattern that cannot be read is a mistake of its plan.
    void follow(const std::string& root, const FinderOptions& walk, std::vector<RefactorLongPlan>* plans, bool disk, const std::vector<RefactorTyped>& typed);
    // Each plan's steps' as follow() was last given them.
    std::vector<std::vector<RefactorLeft>> left() const;
    std::vector<std::string> files() const;
    // The folders of the files its steps cover, and those they are in ("":
    // the project's own), at most kFoldersMost of them.
    static constexpr size_t kFoldersMost = 4000;
    std::vector<std::string> folders() const;
    size_t read() const { return read_; }  // files read by the last follow (the tests)

private:
    struct File {
        i64 stamp = 0;
        i64 size = 0;
        std::shared_ptr<const std::string> typed;
    };
    struct Search {
        std::string what;
        u32 len = 0;
        std::unique_ptr<TextPattern> find;
    };
    struct Step {
        RefactorStep step;
        std::vector<Search> searches, lacks;
        std::string wrong;
        std::map<std::string, std::vector<RefactorPlace>> files;  // each one it covers, with what is left there
        bool used = false;
    };
    static std::shared_ptr<Step> made(const RefactorStep& s);
    static bool covers(const RefactorStep& s, const std::string& path);
    static std::vector<RefactorPlace> places(const Step& s, const std::string& path, const std::string& text);
    std::string root_;
    std::map<std::string, File> files_;
    std::map<std::string, std::shared_ptr<Step>> steps_;       // by what they count
    std::vector<std::vector<std::shared_ptr<Step>>> plans_;    // as the plans have them
    size_t read_ = 0;
};

}  // namespace blit
