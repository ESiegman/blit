#pragma once
// The Recent Runs feed (appruns.cpp): every build, flash, simulation,
// benchmark and test run from blit, kept in the project's state.db (on this
// machine, wherever the project is) with its commit (runfeed.hpp), listed
// newest first in the side panel's Runs tab; an entry opens its output (its
// tab while it is open, else the output kept) or is run again; "What changed
// since the last commit" sets the commit checked out against the one
// recorded before it (or one chosen): its numbers and the tasks whose
// outcome changed.
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "frameaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

struct SDL_KeyboardEvent;
struct SDL_MouseButtonEvent;

namespace blit {

struct BuildRunOver;
struct FeedRun;
struct TextBox;

class RunsFeature {
public:
    RunsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, FrameAccess& frame);
    ~RunsFeature();

    // A run has ended (Builds' run_over): kept, on a worker, and the list read again.
    void over(const BuildRunOver& o);
    // The list read again from the project's state.db (the tab shown, a command).
    void refresh();
    // Its i-th row's run opened: its tab, else its output as kept.
    void open(size_t i);
    // The same command run again, in its folder (Shift+R).
    void again(size_t i);
    // "What changed": the commit checked out against `base` (empty: the one recorded before it).
    void digest(const std::string& base = {});
    // "What changed since a commit…": the commits kept, to choose from.
    void digest_pick();

    // The side panel's Runs tab.
    u64 gen() const { return gen_; }
    void panel_draw(TextBox& box, bool focused);
    bool panel_key(const SDL_KeyboardEvent& k);
    void panel_click(int row, int col, const SDL_MouseButtonEvent& b);

    // (Tests and scripts: the rows shown, as words; whether none of its work is under way.)
    std::string dump();
    bool idle() const { return pending_ == 0; }

private:
    std::string root();
    std::vector<size_t> shown();
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    FrameAccess& frame_;
    std::shared_ptr<std::vector<FeedRun>> runs_;  // (newest first)
    std::map<i64, u64> tabs_;                     // a run kept: its output's tab, while blit runs
    std::string listed_;                          // the folder runs_ is of
    std::string kind_;                            // the kind shown ("": all)
    u32 sel_ = 0, top_ = 0, body_ = 0, list_y_ = 2;
    u64 gen_ = 1, log_view_ = 0;
    bool loading_ = false;
    u32 pending_ = 0;  // (its jobs not back yet)
};

}  // namespace blit
