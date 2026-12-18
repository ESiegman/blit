#pragma once
// Embedded tools around a board (appemb.cpp, embcheck.hpp): a serial port's
// binary frames and send macros (.blit/serial.json, blit.serial.decoder);
// DWT's cycle count; an STM32H7's DMA buffers checked against its RAMs, its
// data cache and its MPU regions; the clock tree; the GPIO pins at each
// stop; the udev rules and groups on Linux; CubeMX's USER CODE blocks; a
// linker script's outline, definitions and regions: a feature of its own,
// through AppCore.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>

#include "appcore.hpp"
#include "frame.hpp"

namespace blit {

class EmbFeature {
public:
    explicit EmbFeature(AppCore& core) : core_(core) {}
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
    bool key(const SDL_KeyboardEvent& k);  // (r in the GPIO and clock tree tabs: read again)
    void perms_check();     // "Check the probe and serial port permissions"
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
    void macro_send(Doc& d, const std::string& name);
    void cycles_stopped();  // (a board's stop: the count read)
    void cycles_zero(std::function<void(bool, std::string)> done);  // (the counter started from zero)
    void cycles_measure_begin();
    void cycles_measure_end();
    void cycles_measure_stop();
    void cubemx_edited(Doc& d, u64 start);  // (an edit: outside the blocks, warned of once)
    AppCore& core_;
    std::shared_ptr<EmbUi> embui_;  // (made the first time)
};

}  // namespace blit
