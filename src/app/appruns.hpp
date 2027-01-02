#pragma once
// The Recent Runs feed (appruns.cpp): every build, flash, simulation,
// benchmark and test run from blit, and every sweep, MPI run, check and
// profile (finishedruns.hpp), kept in the project's state.db (on this
// machine, wherever the project is) with its commit (runfeed.hpp), listed
// newest first in the side panel's Runs tab, all or those a filter asks for
// (runfilter.hpp); an entry opens its output (its tab while it is open, else
// the output kept) or the files kept with it (runresults.hpp), is pinned, or
// is run again; "What changed
// since the last commit" sets the commit checked out against the one
// recorded before it (or one chosen): its numbers and the tasks whose
// outcome changed.
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "frameaccess.hpp"
#include "finishedruns.hpp"
#include "panelhost.hpp"
#include "runfilter.hpp"
#include "runresults.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

struct SDL_KeyboardEvent;
struct SDL_MouseButtonEvent;

namespace blit {

struct BuildRunOver;
struct Ink;
struct TextBox;

class RunsFeature {
public:
    RunsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, FrameAccess& frame);
    ~RunsFeature();

    // A run has ended (Builds' run_over): kept, on a worker, and the list read again.
    // (env, whose: the values its command may set, which are not kept, and the configuration they are of: runfeed.hpp.)
    void over(const BuildRunOver& o, const std::vector<std::string>& env, const std::string& whose);
    // The program a build that went well made: this machine's, else the one a
    // run configuration names ("": neither is known).
    std::string program_made();
    // The list read again from the project's state.db (the tab shown, a command).
    void refresh();
    // Its i-th row's run opened: its tab, else its output as kept.
    void open(size_t i);
    // The same command run again, in its folder (Shift+R).
    void again(size_t i);
    // The files kept with it (o): the one, or one of them chosen.
    void open_results(size_t i);
    // Pinned (p): it and its files stay, whatever comes after it. Or no more.
    void pin(size_t i);
    // Which are listed: by a filter typed (/), and of which kind (t).
    void filter_ask(const std::string& typed, const std::string& wrong = {});
    void filter_ask() { filter_ask(filter_.text()); }
    void kind_pick();
    // What of the results kept may be deleted, chosen (X).
    void clean_pick();
    // "What changed": the commit checked out against `base` (empty: the one recorded before it).
    void digest(const std::string& base = {});
    // "What changed since a commit…": the commits kept, to choose from.
    void digest_pick();

    // The side panel's Runs tab.
    u64 gen() const { return gen_; }
    // (ui_names: names are in the UI typeface. name_at: one at a row and a column, cut to so many.)
    void panel_draw(TextBox& box, bool focused, bool ui_names, const std::function<void(u32, u32, const std::string&, u32, Ink)>& name_at);
    bool panel_key(const SDL_KeyboardEvent& k);
    void panel_click(int row, int col, const SDL_MouseButtonEvent& b);

    // (Tests and scripts: the rows shown, as words, or "panel": what is said above and under them; whether none of its work is under way.)
    std::string dump(const std::string& what = {});
    bool idle() const { return pending_ == 0; }

private:
    std::string root();
    void began(const RunHandle& r);
    void ended(const RunHandle& r);
    // A run kept on a worker, its files with it, and the list read again.
    // (program: what a build made, "" nothing; doc: its output's tab, 0 none; told: RunUnderWay::kept.)
    void keep(FeedRun r, const std::string& proj, const std::string& program, u64 doc, std::vector<RunResult> results, bool head_read, std::function<void(const std::vector<RunFile>&)> told);
    void reshow(i64 chosen = 0);  // rows_ made again, the run `chosen` (its id) chosen still
    const FeedRun* row(size_t i) const { return i < rows_.size() ? &(*runs_)[rows_[i]] : nullptr; }
    void show_result(const FeedRun& r, const RunFile& f);
    void clean(ResultsClean which, u64 bytes);
    u64 limit();
    std::string heading() const;
    std::string use_words() const;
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
    std::vector<size_t> rows_;                    // those shown, in runs_
    std::string kind_;                            // the kind shown ("": all)
    RunFilter filter_;
    std::string head_;                            // the commit checked out as the list was read
    ResultsUse use_;
    bool warned_over_ = false;                    // (that what is pinned takes more than the limit: said once)
    u32 sel_ = 0, top_ = 0, body_ = 0, list_y_ = 2;
    u64 gen_ = 1, log_view_ = 0;
    bool loading_ = false;
    u32 pending_ = 0;  // (its jobs not back yet)
};

}  // namespace blit
