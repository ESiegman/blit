#pragma once
// "Edit the folder as text" (appdired.cpp, over dired.hpp): a folder's entries
// a line each in a tab, saving it doing what the edit asks (renames, moves,
// the Trash, new files and folders), once asked: a feature of its own, through
// the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "refactoraccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct DirEdit;

class DiredFeature {
public:
    DiredFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, RefactorAccess& refactors,
                 LayoutAccess& layout, InputAccess& input, SessionAccess& session)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), refactors_(refactors), layout_(layout),
          input_(input), session_(session) {}
    void here();                               // the folder of the file in front (or the one worked in)
    void open(const std::string& dir);         // a folder's tab (the one on it brought to the front)
    void read(Doc& d);                         // the folder read again: its text takes the tab's place
    bool apply(Doc& d);                        // saving its tab: what the edit asks, asked about and done
    bool key(const SDL_KeyboardEvent& k);      // Enter on a line: the file or folder opened
    void forget(const Doc& d);                 // (the tab going)
    bool busy() const { return busy_.load() > 0; }  // folders being read or changed
    bool applying(const Doc& d) const;         // its tab saved, and what that asked still being done
    void when_applied(const Doc& d, std::function<void()> then);  // once that is done, and only if it is (closing its tab, quitting)

private:
    void apply_now(const std::shared_ptr<DirEdit>& held, u64 id, FileTx todo, size_t total);
    BufferAccess& docs_;

    PanelHost& panels_;

    TaskRunner& tasks_;

    Status& status_;

    Workspace& workspace_;

    RefactorAccess& refactors_;

    LayoutAccess& layout_;

    InputAccess& input_;

    SessionAccess& session_;
    std::atomic<int> busy_{0};
    std::map<u64, std::function<void()>> then_;  // (by the tab's document)
};

}  // namespace blit
