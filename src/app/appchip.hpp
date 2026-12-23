#pragma once
// What a chip's interrupt controller, memory protection and DMA rings are
// set to, a tab each (appchip.cpp): a feature of its own, through the parts
// of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <string>

#include "debugaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

struct ChipAsk;    // (chipdesc.hpp)
struct ChipReads;
struct ChipText;   // (chipviews.hpp)

class ChipFeature {
public:
    ChipFeature(PanelHost& panels, Status& status, Workspace& workspace, DebugAccess& debug);
    ~ChipFeature();
    void interrupts_show();  // "Show the interrupt priorities"
    void protection_show();  // "Show the memory protection map"
    void rings_show();       // "Show the DMA rings"
    void stopped(bool stopped);  // (a board's stop; false: its session ended)
    void tick();                 // (once a turn of the loop: what the tabs lack read, and they filled anew)
    bool key(const SDL_KeyboardEvent& k);
    std::string dump(const std::string& what);  // (the tests: "irqs", "protection" or "rings")

private:
    enum View : u8 { kInterrupts, kProtection, kRings, kViews };
    struct ChipUi;
    void show(View v);
    void facts_ready();
    void read(const ChipAsk& ask);
    void read_words(const ChipAsk& ask);
    bool make(View v, const ChipReads& reads, ChipAsk* ask, const std::function<std::string()>& from, ChipText* out);
    void ring_add();
    void ring_name(size_t rule);
    void ring_find(size_t which);
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    DebugAccess& debug_;
    std::unique_ptr<ChipUi> ui_;
};

}  // namespace blit
