#pragma once
// Tests' expected files that changed (golden files, snapshots:
// goldenfiles.hpp), for the Tests tab (apptest.cpp): what the tests made
// instead read, on a worker, and shown as one diff in a tab, each change,
// each file or all of them accepted or rejected there.
#include <SDL3/SDL_events.h>

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "goldenfiles.hpp"

namespace blit {

class BufferAccess;
class PanelHost;
class TaskRunner;
class Status;
class Workspace;
class SessionAccess;
struct Doc;

// A run of the tests made only to have their expected files written again
// (put back when it ends): what tells each of them to.
struct GoldenTrial {
    std::vector<std::string> env;      // "NAME=value", all of them
    std::vector<std::string> pytest;   // options for pytest
    std::vector<std::string> program;  // and for a test program run by itself
    std::string root, work;            // the project's folder, the run's own
    std::vector<GoldenFile> found;     // (the received files, shown with what the run makes)
};

class TestGolden {
public:
    TestGolden(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, SessionAccess& session)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), session_(session) {}

    // The received files under `root`, and the ways its tests have to write
    // their expected files (`help`: the command that prints pytest's options,
    // "" for no pytest; `code`: its sources looked through for a variable),
    // read on a worker, then `then`.
    void look(const std::string& root, const std::string& help, bool code, std::function<void(GoldenTrial)> then);
    // A trial's run has ended: what it wrote, shown.
    void took(const GoldenTrial& trial);
    void show(std::vector<GoldenFile> files);

    bool key(const SDL_KeyboardEvent& k);  // the tab's keys: y, n, Y, N, u, ] and [, Enter, r
    bool click(u64 off);                   // a click at a byte of its text: on a button
    void decide_here(bool accept);         // the change the cursor is on, or its file's
    void decide(i32 file, i32 change, bool accept);  // (change -1: all of the file's; file -1: all of them)
    void undo();
    bool idle() const { return !reading_; }
    u64 page() const { return page_; }
    std::string dump();
    std::function<void()> again;  // (r: the tests run again)

private:
    struct Was {  // (a file before a decision, to go back to)
        size_t file = 0;
        std::vector<GoldenChange> changes;
        std::string received;  // (the test's file's text, where it was taken away)
        bool gone = false;
    };
    // A file to be written as it is now decided: what it must still be, what
    // it becomes; the test's own file taken away, or put back.
    struct Step {
        size_t file = 0;
        std::vector<GoldenChange> changes;
        std::string path, received, was, now, received_text;
        bool was_there = false, there = false, take = false, give = false;
        std::string why;  // (it could not be)
    };
    bool here(bool say);
    void make(std::vector<Step> steps, bool undoing);
    void lay(i64 line);
    i64 next_asked(size_t row) const;
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    SessionAccess& session_;
    std::vector<GoldenFile> files_;
    std::vector<GoldenRow> rows_;
    std::vector<GoldenButton> buttons_;
    std::vector<std::vector<Was>> done_;
    u64 page_ = 0;
    u32 reading_ = 0;
};

}  // namespace blit
