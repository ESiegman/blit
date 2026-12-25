#pragma once
// Runbooks (apprunbook.cpp, over runbook.hpp): a Markdown checklist worked
// through a step at a time. A run is a note of its own beside the runbook,
// where each step's code is run (appnoterun.hpp) or what is done by hand is
// said, with who, when and what came out written under it. Saved after
// each step and before each run, so that a run stopped by anything goes on
// at its step. Nothing is run but the step asked for.
#include <map>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "frame.hpp"
#include "grid.hpp"
#include "runbook.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class Font;
class NoteRunFeature;
class NotesFeature;

class RunbookFeature {
public:
    RunbookFeature(NotesFeature& notes, NoteRunFeature& cells, BufferAccess& docs, Status& status, TaskRunner& tasks, Workspace& workspace, SessionAccess& session)
        : notes_(notes), cells_(cells), docs_(docs), status_(status), tasks_(tasks), workspace_(workspace), session_(session) {}

    void start();      // "Start or continue the runbook": a run of the checklist in front, one not finished offered first; in a run, to its step
    void step();       // "Do the runbook's next step": its code run, or what came out asked
    void skip();       // "Skip the runbook's step…", with why
    void went_wrong(); // "Mark the runbook's step as failed…", with what went wrong: it stays the next one

    void marks(FrameDesc& fd, Font& font);  // (each frame) a run's next step, said after its line
    bool busy() const { return asking_ > 0 || !running_.empty(); }  // (the tests)

private:
    // What a run's step is when it is asked about: found again in the text as it is by then.
    struct At {
        u64 doc = 0;
        std::string text;
        u32 number = 0, count = 0;
    };
    Doc* front(bool run);
    void on_worker(const std::string& path, std::function<std::function<void()>(std::stop_token)> work);
    void with_who(const std::string& path, std::function<void(const std::string& who)> then);
    void begin(u64 doc, const std::string& path);
    bool next(Doc& d, At* at, RunbookStep* step);
    void run(const At& at);
    void record(const At& at, RunbookRecord::Kind kind, const std::string& said, const std::string& took = {});
    void ask_record(RunbookRecord::Kind kind, const std::string& what);
    void show(Doc& d, u32 line);

    NotesFeature& notes_;
    NoteRunFeature& cells_;
    BufferAccess& docs_;
    Status& status_;
    TaskRunner& tasks_;
    Workspace& workspace_;
    SessionAccess& session_;
    std::map<u64, u32> running_;               // by the run's tab: the step whose code runs
    std::map<std::string, std::string> who_;   // by machine, as git has it there
    u32 asking_ = 0;
    struct Mark {
        u64 rev = ~0ull, line = 0;
        u32 col = 0, font = ~0u;
        bool on = false, running = false;
        std::vector<u32> cells;
    };
    std::map<u64, Mark> marks_;
    std::vector<GridNote> notes_on_[kMaxViews];
};

}  // namespace blit
