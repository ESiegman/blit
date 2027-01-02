#pragma once
// Long refactors followed (apprefactorsteps.cpp, over refactorsteps.hpp and
// refactorcount.hpp): the plans in the project's refactors/ folder, what is
// left of their steps counted as the code changes, the tab that shows it,
// a step's replacement looked over first, and a plan started from a name.
#include <SDL3/SDL_events.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "refactoraccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct RefactorStep;  // (refactorsteps.hpp)
struct RefactorLeft;

class RefactorStepsFeature {
public:
    RefactorStepsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, LayoutAccess& layout,
                         RefactorAccess& refactors)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), layout_(layout), refactors_(refactors) {}
    void show();
    void start();
    bool key(const SDL_KeyboardEvent& k);
    void tick();     // (once a turn of the loop: what was typed or written since is counted)
    int wait_ms();   // until a count is due (-1: none is)
    bool busy() const;
    void saved(const std::string& path);  // a file saved here
    void heard(const std::string& dir);   // a folder something was written in
    // The folders with files it counts, for App to watch (on Linux each is
    // watched by itself); whether they are others since this was last asked.
    const std::vector<std::string>& folders();
    bool folders_new();

private:
    struct Ui;
    struct Looked;
    Ui& ui();
    void look();
    void take(std::shared_ptr<const Looked> k);
    void note_finished(const Looked& k);
    void problems(const Looked& k);
    void fill();
    void list(size_t plan, size_t step);
    void replace(size_t plan, size_t step);
    void replace_show(const std::string& root, const RefactorStep& step, const RefactorLeft& left);
    void start_write(const std::string& root, const std::string& name, const std::string& text, size_t files);
    bool write(const std::string& path, const std::string& text);
    void set(size_t plan, const std::map<size_t, std::map<std::string, std::string>>& values);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    LayoutAccess& layout_;
    RefactorAccess& refactors_;
    std::shared_ptr<Ui> ui_;  // (made the first time)
};

}  // namespace blit
