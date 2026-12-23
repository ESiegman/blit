#pragma once
// What a board's chip ran, recorded by its own trace unit (appitrace.cpp):
// a feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "testaccess.hpp"
#include "workspace.hpp"

namespace blit {

class ItraceFeature {
public:
    ItraceFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DebugAccess& debug, TestAccess& tests);
    ~ItraceFeature();
    void record();                      // "Record an instruction trace (or end it)"
    void show();                        // "Show the instruction trace"
    void timeline();                    // "Show the instruction trace's timeline"
    void coverage();                    // "Show the instruction trace's coverage"
    bool open(const std::string& path);  // a recording's file (.itrace)
    void stopped(bool stopped);         // (a board's stop; false: its session ended)
    bool key(const SDL_KeyboardEvent& k);
    std::string dump();                 // (the tests: the tab's lines, joined by |, or what is under way)

private:
    struct ItraceUi;
    using Names = std::map<std::string, u64>;
    void steps(std::vector<std::string> steps, Names names, std::function<void(std::string why, Names names)> then);
    void step();
    void take();
    void keep(Names names, std::string memory);
    void failed(const std::string& why);
    void load(const std::string& path, std::function<void()> then);
    void with_trace(std::function<void()> then);
    void fill();
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DebugAccess& debug_;
    TestAccess& tests_;
    std::unique_ptr<ItraceUi> ui_;
};

}  // namespace blit
