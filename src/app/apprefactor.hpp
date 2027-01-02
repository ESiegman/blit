#pragma once
// The preview of a change to many files (apprefactor.cpp, over
// refactorplan.hpp): a rename, a code action, Replace in files, the
// #includes of what was moved (headermove.hpp), as one diff with a checkbox
// for each file and each change: a feature of its own, through the parts of
// AppCore it takes.
#include <SDL3/SDL_events.h>

#include <atomic>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "lspaccess.hpp"
#include "panelhost.hpp"
#include "pythonaccess.hpp"
#include "refactoraccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class RefactorFeature {
public:
    RefactorFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, LspAccess& code,
                    PythonAccess& python, LayoutAccess& layout, InputAccess& input, SessionAccess& session)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), code_(code), python_(python), layout_(layout),
          input_(input), session_(session) {}
    void show(RefactorAsk ask, size_t file);
    void offer(const std::string& prompt, const std::string& head, RefactorAsk ask);
    void files_moved(std::vector<std::pair<std::string, std::string>> moves);

    bool key(const SDL_KeyboardEvent& k);  // a preview's keys: x, a, ] and [, } and {, Enter, Cmd+Enter
    bool click(u64 off);                   // a click at a byte of its text: on a checkbox, ticked or not
    void toggle();                         // what the cursor is on ticked, or no longer
    void toggle_all();
    void make();                           // what is ticked made, the tab closed
    void forget(const Doc& d);             // (the tab going: put aside)
    bool busy() const { return busy_.load() > 0; }  // includes and imports being looked for

private:
    bool make_edit(const RefactorAsk& ask, const LspWorkspaceEdit& e);  // (false: nothing was changed, and that is said)
    bool text_now(const std::string& path, std::string* text, std::string* why);
    void lay(Doc& d, i64 line);
    void toggle_at(Doc& d, u64 line);
    Doc* here(bool say);  // (the preview in front, if one is)

    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    LspAccess& code_;
    PythonAccess& python_;
    LayoutAccess& layout_;
    InputAccess& input_;
    SessionAccess& session_;
    std::atomic<int> busy_{0};
};

}  // namespace blit
