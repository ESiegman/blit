#pragma once
// Embedded tools around a board (appemb.cpp, embcheck.hpp): a serial port's
// binary frames and send macros (.blit/serial.json, blit.serial.decoder);
// DWT's cycle count; an STM32H7's DMA buffers checked against its RAMs, its
// data cache and its MPU regions; the clock tree; the GPIO pins at each
// stop; the udev rules and groups on Linux; CubeMX's USER CODE blocks; a
// linker script's outline, definitions and regions: a feature of its own,
// through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>

#include "boardaccess.hpp"
#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "frame.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "lspaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "termaccess.hpp"
#include "workspace.hpp"

namespace blit {

struct DmaProblem;   // (embcheck.hpp)
struct SerialMacro;  // (.blit/serial.json's: its name, what it sends, its key, how often)

class PinListFeature;

class EmbFeature {
public:
    EmbFeature(PinListFeature& pins, BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DebugAccess& debug,
               BoardAccess& board, LspAccess& code, TermAccess& terms, FrameAccess& frame, LayoutAccess& layout, InputAccess& input)
        : pins_(pins), docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), debug_(debug), board_(board),
          code_(code), terms_(terms), frame_(frame), layout_(layout), input_(input) {}
    void frames_pick();  // "Decode the port's frames..."
    void frames_show();  // "Show the port's frames" (a table)
    void macro_pick();   // "Send a macro..."
    bool macro_key(const SDL_KeyboardEvent& k);  // a macro's key, in a serial tab
    void tick();  // (Lua decoders given what came; macros sent every so often; the DMA check's worker done)
    int wait_ms();
    void cycles_start();             // "Count cycles to the next stop (DWT)"
    void cycles_measure(int which);  // "Measure cycles over the selected lines" (0), "…from this line" (1), "…to this line" (2)
    void cycles_marks(FrameDesc& fd);  // (the count said after the second line)
    void dma_check();        // "Check the DMA buffers, caches and MPU (STM32H7)"
    void clock_tree_show();  // "Show the clock tree"
    void gpio_show();        // "Show the GPIO pins"
    void stopped(bool stopped);  // (a board's session stopped, or ended: the GPIO and clock tabs read again)
    void saved(const std::string& path);   // (a file saved: the GPIO tab's names may be from it)
    bool key(const SDL_KeyboardEvent& k);  // (the GPIO tab's keys, and r in the clock tree's: read again)
    void perms_check();     // "Check the probe and serial port permissions"
    void doc_closed(u64 doc);  // (its CubeMX blocks let go)
    u32 cubemx_gutter(const Doc& d, u64 line);  // a line in a USER CODE block of a generated file: its mark
    void cubemx_preview();  // "Preview CubeMX's generation" (into a folder of its own, then compared)
    bool ldscript_outline();     // a linker script's MEMORY regions and SECTIONS, as the outline
    bool ldscript_definition();  // its symbol, region or section at the cursor: where it is defined
    std::vector<std::string> ldscript_hover(u64 off);  // a region's origin, length and use (the newest map's): the hover's lines
    void ldscript_completions(std::vector<CompletionItem>* out);  // its own names, and ld's keywords and functions, first in the list
    std::string dump(const std::string& what);  // (the tests)

private:
    struct EmbUi;
    EmbUi& emb();
    void macro_send(Doc& d, const SerialMacro& m);
    Doc* serial_doc(u64 id);  // a serial tab, in a split or hidden with the dock (null: closed)
    void dma_checked(const std::vector<DmaProblem>& found, const std::string& why, bool assumed, size_t looked);
    void cycles_stopped();  // (a board's stop: the count read)
    void cycles_clock();
    void cycles_zero(std::function<void(bool, std::string)> done);  // (the counter started from zero)
    void cycles_measure_begin();
    void cycles_measure_end();
    void cycles_measure_stop();
    void cubemx_edited(Doc& d, u64 start);  // (an edit: outside the blocks, warned of once)
    PinListFeature& pins_;
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DebugAccess& debug_;
    BoardAccess& board_;
    LspAccess& code_;
    TermAccess& terms_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    InputAccess& input_;
    std::shared_ptr<EmbUi> embui_;  // (made the first time)
};

}  // namespace blit
