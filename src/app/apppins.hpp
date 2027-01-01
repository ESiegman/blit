#pragma once
// "Go to the port's declaration in the RTL", "Show the pins" and "Read the
// part's pins from Vivado" (apppins.cpp): a feature of its own, through the
// parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "hdlaccess.hpp"
#include "inputaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

struct CompletionItem;
struct HdlIndex;
struct HdlModule;
struct HdlPlace;
struct PinCell;
class TaskRunner;

class PinsFeature {
public:
    PinsFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build, HdlAccess& hdl_tools,
                TaskRunner& tasks, InputAccess& input)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), build_(build), hdl_tools_(hdl_tools), tasks_(tasks),
          input_(input) {}
    void show();
    void saved(const std::string& path);  // (a constraint file opened or saved: the checks again)
    bool xdc_port_info(u64 off, std::vector<std::string>* lines, HdlPlace* at);
    bool xdc_goto_port(bool say);
    void xdc_items(std::vector<CompletionItem>* out);
    bool key(const SDL_KeyboardEvent& k);
    bool mouse_up();  // (a port's row dragged onto a ball or a board's element)
    void from_vivado();
    bool busy() const;
    std::string pintab_dump();

private:
    struct PinsUi;
    bool prepare(std::string* why);
    const HdlModule* xdc_top(std::shared_ptr<const HdlIndex>* keep);
    void read_all();
    void fill(i64 line);
    bool ball_here(u32* row, u32* col);
    void info();
    bool is_tab(const Doc& d) const;
    void assign_here(std::string pin, std::string port = {}, bool asked = false);  // (by value: the package it names is read again inside; port: the one chosen; asked: put there even if another is on it)
    void assign_at(const std::string& pin);
    const PinCell* cell_at(u64 off);
    void fetch(const std::string& part);  // a 7-series part's pins from prjxray-db
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    HdlAccess& hdl_tools_;
    TaskRunner& tasks_;
    InputAccess& input_;
    std::shared_ptr<PinsUi> pinsui_;
};

}  // namespace blit
