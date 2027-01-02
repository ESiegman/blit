#pragma once
// RefactorAccess: a change to many files looked over before it is made
// (apprefactor.hpp): its preview tab, the short list that offers it, and
// what a move of files asks of the files that named them.
// One of the interfaces AppCore is made of (appcore.hpp): a feature that
// needs no more than these takes them, not the whole of AppCore. App lends
// it (App::Lent, appcore.cpp); calls are from the main thread.
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct LspWorkspaceEdit;

// A change to files not made yet, and what is said of it.
struct RefactorAsk {
    std::string title;  // the preview's tab ("Rename shared to common")
    std::string what;   // what undoing it calls it ("the rename")
    std::string done;   // said before how much changed, once it is made ("Renamed")
    std::string note;   // and after it (" (open files only)")
    std::shared_ptr<const LspWorkspaceEdit> edit;
    bool save = true;   // the open files it changes saved after (but for those with changes of their own)
    std::string moved_from, moved_to;  // the move it belongs to, if one: undone with it, as one
    std::function<void(bool made)> then = {};  // once it is made, or put aside
};

class RefactorAccess {
public:
    virtual ~RefactorAccess() = default;

    // All it would change as one diff in a tab, a checkbox for each file and
    // each change, the cursor on the first change of file `file` of it (none:
    // on the list of its files, or the one file's first change): what is
    // still ticked is made when asked, one undo taking it back.
    static constexpr size_t kNoFile = ~size_t{0};
    virtual void refactor_show(RefactorAsk ask, size_t file = kNoFile) = 0;

    // The list that offers it: `head` and how much it changes (Enter: all of
    // it made), then its files (Enter: the preview, at that file).
    virtual void refactor_offer(const std::string& prompt, const std::string& head, RefactorAsk ask) = 0;

    // Files or folders are about to be moved (from, to): the language
    // servers asked first what naming them should change; `then`, at once or
    // a moment later, moves them.
    virtual void files_moving(const std::vector<std::pair<std::string, std::string>>& moves, std::function<void()> then) = 0;

    // They were moved, and the move kept as a change to files: the
    // #includes, Python imports and links in documents that named them
    // looked for off the main thread, and the edits that make them right
    // (and those the language servers answered with) offered.
    virtual void files_moved(std::vector<std::pair<std::string, std::string>> moves) = 0;
};

}  // namespace blit
