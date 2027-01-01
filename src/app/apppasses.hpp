#pragma once
// "Step through the compiler's passes" (apppasses.cpp): a list of the passes
// a file goes through, and beside it the IR after the one chosen with what
// that pass changed, or any two of them compared. Whose passes they are only
// their recorder knows (irpasses.hpp). A feature of its own, through the
// parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <list>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "inputaccess.hpp"
#include "ir.hpp"
#include "irpasses.hpp"
#include "layoutaccess.hpp"
#include "lspaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

class PassesFeature {
public:
    // How a file's compile command is asked for (AsmFeature::compile_command).
    using Compile = std::function<void(const std::string& path, std::function<void(FileCompile)> then)>;

    PassesFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, LspAccess& code, LayoutAccess& layout, InputAccess& input)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), code_(code), layout_(layout), input_(input) {}
    // The front file's passes: a source file's as its compiler runs them, an
    // IR file's as its tool does (which, asked), those in a recording.
    // (`which`: the recorder, by how its name starts, in place of asking.)
    void open(Compile compile, const std::string& which = {});
    void step(int by);  // the next pass that changed something, or the one before
    void against();     // the step the IR is compared with chosen: any of them
    void find();        // the passes that added or removed a line, by a text in it
    void function();    // the passes of one function, or of the whole file
    void removed();     // the lines a pass removed shown in the IR, or not
    // The file whose passes are in front ("": none are).
    std::string file_in_front() { return front() ? front()->path : std::string(); }
    bool key(const SDL_KeyboardEvent& k);
    void sync();  // each frame: the IR of the step the list's cursor is on
    // (The tests: whether one is being made; what the list and the IR show.)
    bool busy() const;
    std::string dump(const std::string& arg);

private:
    static constexpr u32 kBefore = ~0u;  // (compared with the step before, whichever is chosen)
    struct Stepper {
        u64 source = 0, list = 0, ir = 0;  // the file's tab, and its two
        std::string path;                  // the file's
        const PassRecorder* by = nullptr;
        Compile compile;            // (a source file's; an IR file's, for the options set for it and its tool)
        std::string tool;           // (an IR file's: the command)
        std::string whose;          // whose passes, for the heading: the compiler, the build
        u32 line = 0;               // the source's line it was asked on (its function is what is shown first)
        std::shared_ptr<const PassRecord> record, had;  // (had: the one before, where the last try made none)
        u32 unit = ~0u, step = 0, from = kBefore;
        u32 shown = ~0u;            // the step the IR tab has
        std::vector<u32> rows;      // the step of each of the list's rows
        std::vector<u32> hunks;     // the changes in the IR tab, by line
        bool with_removed = true;
        bool asking = false, again = false;
    };
    Stepper* front();
    Stepper* front_said();  // (none: said)
    Stepper* of(u64 list);
    void start(Doc& d, const PassRecorder& by, Compile compile, std::string tool);
    void tabs(Stepper& s);
    void record(Stepper& s);
    void compiled(Stepper& s, FileCompile c);
    void run(Stepper& s, const std::string& host, std::vector<std::string> argv, std::string dir);
    void made(Stepper& s, std::shared_ptr<const PassRecord> r);
    void failed(Stepper& s, const std::string& why);
    void list_fill(Stepper& s);
    void go(Stepper& s, u32 step, const PassHit* hit = nullptr);
    void show(Stepper& s, const PassHit* hit = nullptr);
    void hunk(Stepper& s, int by);
    std::string unit_name(const Stepper& s, u32 unit) const;

    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    LspAccess& code_;
    LayoutAccess& layout_;
    InputAccess& input_;
    std::list<Stepper> all_;
    std::string last_;  // the recorder chosen last, by its name
    char bracket_ = 0;  // (] or [ typed: c or p next)
};

}  // namespace blit
