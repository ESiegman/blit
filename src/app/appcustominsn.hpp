#pragma once
// Custom instructions and the time interrupts take, a feature of its own
// through the parts of AppCore it takes, in two tabs: "Show the custom
// instructions" (appcustominsn.cpp) and "Show the interrupt latency"
// (appirqlatency.cpp).
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "hdlaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"
#include "writeaccess.hpp"

namespace blit {

class InsnFeature {
public:
    InsnFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, HdlAccess& hdl_tools, WriteAccess& writes);
    ~InsnFeature();
    void show();     // the project's custom instructions: what each is, its uses, its cycles
    void latency();  // the cycles from each interrupt's request to its handler
    void saved(const std::string& path);  // one of their files was: read again
    void tick();
    bool key(const SDL_KeyboardEvent& k);
    bool busy() const;
    std::string dump(bool latency) const;

private:
    struct Page;
    struct Book;
    struct Irqs;
    // A project's folder, or "" and why said.
    std::string project();
    // The program looked in: the one chosen, else the run configuration's
    // (one with a board first), else the one the folder's build made.
    std::string program();
    void choose_program(std::function<void()> then);
    // A place in a dump, gone to once its tab has read it.
    void go(const std::string& dump, u64 time);
    // One of the project's dumps, or another file, chosen.
    void choose_dump(const std::string& prompt, std::vector<std::string> first, std::function<void(size_t)> special, std::function<void(const std::string&)> picked);
    std::string wave_open();  // the dump of the waves in use ("": none)
    void put(u64 doc, const Page& page, i64 line);

    void load();
    void fill(i64 line = -1);
    void faults();
    bool write_header(bool asked);
    bool insn_key(const SDL_KeyboardEvent& k);

    void irq_load();
    void irq_next(u64 turn);
    void irq_fill(i64 line = -1);
    void irq_choose();
    bool irq_key(const SDL_KeyboardEvent& k);

    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    HdlAccess& hdl_tools_;
    WriteAccess& writes_;
    std::unique_ptr<Book> book_;
    std::unique_ptr<Irqs> irqs_;
    std::string program_;  // (chosen: "" none)
    std::string go_;
    u64 go_time_ = 0, go_until_ = 0;
};

}  // namespace blit
