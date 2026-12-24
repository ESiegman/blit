#pragma once
// "Build a pipeline step by step" (apppipeline.cpp): the shell pipeline at
// the cursor with each step's output beside it, followed as it is typed: a
// feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "layoutaccess.hpp"
#include "lspaccess.hpp"
#include "panelhost.hpp"
#include "pipepage.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class Engine;
struct EngineExit;
struct Doc;

class PipelineFeature {
public:
    PipelineFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, LayoutAccess& layout, LspAccess& lsp);
    ~PipelineFeature();
    void open();       // the page beside the text in front (a new shell tab, where that is no shell text)
    void run_step();   // the step that waits run, or the chosen one run again
    void run_all();    // every step from the first (those that may write wait again)
    void stop();       // the step running stopped
    void show_output();  // the chosen step's whole output in a tab
    bool key(const SDL_KeyboardEvent& k);  // (its page's)
    void tick();
    int wait_ms() const;  // until tick has something to do (-1: nothing)
    bool busy() const { return running_ || !ending_.empty() || due_ns_; }
    std::string dump();   // (the tests: the page's text)

private:
    // A run going on, or one called off whose end has not come.
    struct Run;
    void look(bool now);  // the pipeline at the cursor read again
    void next();          // the next step that is due started
    void start(size_t step, bool told);
    void ended(const std::shared_ptr<Run>& r, const EngineExit& x);
    void look_at(const std::shared_ptr<Run>& r);
    void launch(const std::shared_ptr<Run>& r, std::vector<std::string> argv, u32 limit_ms);
    void drop(size_t from);  // the results from a step on, and their files
    void call_off();
    void place(const Doc& d);  // where its steps run
    void clear();         // the page closed: its files removed
    void fill();
    void fill_soon();
    size_t chosen() const;  // the step the page's cursor is on, where it has the keyboard, else the text's
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    LayoutAccess& layout_;
    LspAccess& lsp_;
    u64 view_ = 0, doc_ = 0;        // the page's tab, the text's
    u64 revision_ = ~0ull, at_ = 0;  // the text as it was last read
    u64 due_ns_ = 0;                // (typed in: read once it pauses)
    u64 fill_ns_ = 0;               // (the page is to be made again then)
    PipeChain chain_;
    size_t step_ = 0;               // the step the cursor is in
    std::vector<PipeResult> results_;
    std::vector<std::string> gone_;  // files to remove with the next run
    PipePage page_;
    PipePlace place_;
    std::string host_, cwd_;
    std::vector<std::string> opened_;  // files shown in tabs of their own: kept while the page is
    std::shared_ptr<Run> running_;
    std::vector<std::shared_ptr<Run>> ending_;
    u64 files_ = 0;
};

}  // namespace blit
