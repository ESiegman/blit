#pragma once
// "Show utilization by module" and "Show utilization and timing by commit"
// (appfpgause.cpp): what each module of an FPGA design uses, as a tree and
// a treemap, and the builds' numbers over the project's commits, with the
// commit and the modules that made them worse: a feature of its own,
// through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <stop_token>
#include <string>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "gitaccess.hpp"
#include "hdlaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class FpgaUseFeature {
public:
    FpgaUseFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build, HdlAccess& hdl_tools, GitAccess& git)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), build_(build), hdl_tools_(hdl_tools), git_(git) {}
    void modules(const std::string& kind = {});  // (kind: "LUT", "FF"..., the one shown first)
    void compare_pick();
    void trend(const std::string& task = {});
    void done();
    void runs_kept(u64 count);  // (FpgaResultsFeature::runs_kept: the trend open is read again as it goes up)
    void sync();                // (the pictures drawn again in a new theme)
    bool busy() const;
    bool key(const SDL_KeyboardEvent& k);
    std::string dump();        // (for the tests: the modules' text, its lines joined by |; the treemap's boxes; the trend's text)
    std::string map_dump();
    std::string trend_dump();

private:
    struct Ui;
    struct Read;
    Ui& ui();
    void ask(std::function<std::function<void()>(std::stop_token)> job);
    void show(Read r);
    void compare(i64 run, const std::string& file, const std::string& called);
    void at_point(u32 point);
    void fill(i64 at);
    void paint();
    void paint_trend();
    void picture(u64* doc, const char* title);
    void to_source(u32 node);
    std::string project() const;
    std::string task_chosen();
    bool modules_key(const SDL_KeyboardEvent& k);
    bool trend_key(const SDL_KeyboardEvent& k);
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    HdlAccess& hdl_tools_;
    GitAccess& git_;
    std::shared_ptr<Ui> ui_;  // (made the first time)
};

}  // namespace blit
