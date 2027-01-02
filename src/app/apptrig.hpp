#pragma once
// "Trigger on one event after another…" (apptrig.cpp): a trigger sequence
// edited as rows, tried on a capture or a simulation, written out for an
// analyser and armed on it: a feature of its own, through the parts of
// AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "hdlaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"
#include "writeaccess.hpp"

namespace blit {

struct TrigAnalyser;
struct TrigSequence;

class TrigFeature {
public:
    TrigFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, HdlAccess& hdl_tools, WriteAccess& writes);
    ~TrigFeature();
    void show();  // the project's sequences listed, one opened or a new one made
    void tick();
    bool key(const SDL_KeyboardEvent& k);
    bool busy() const;
    std::string dump() const;

private:
    struct TrigUi;
    struct Tried;
    void open(const std::string& path);
    void make(const std::string& name);
    // The sequence changed, written, and tried again (false: not, and why said).
    bool change(const std::function<void(TrigSequence&)>& by, i64 state = -1, i64 row = -1);
    bool step(std::vector<std::string>* from, std::vector<std::string>* to, const char* none);  // (undo, redo)
    bool written(const std::string& text);
    void edit_row(size_t state, size_t row, bool add, const std::string& typed);
    void ask_state(i64 rename, const std::string& typed);
    void choose_dump();
    void try_on();
    void write_out(const TrigAnalyser& a);
    void arm(const TrigAnalyser* a);
    void arm_litescope();
    void fill(i64 line);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    HdlAccess& hdl_tools_;
    WriteAccess& writes_;
    std::unique_ptr<TrigUi> ui_;
};

}  // namespace blit
