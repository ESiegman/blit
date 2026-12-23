#pragma once
// A bare-metal project for a processor in an FPGA design, made from its
// hardware handoff (handoff.hpp) with the code softcore.hpp has for it: the
// linker script, the startup code, the drivers, the board's own calls, the
// Makefile, and the run configurations that program the FPGA, load the
// program and debug it. What the hardware says is in the project's hw
// folder, which is blit's; the rest is the user's, written once.
//
// A newer handoff writes hw again: what was changed there by hand is kept,
// and the new text put beside it; the memory map (the user's too) has only
// what the hardware changed changed. What went away, moved or came is said,
// and where the program still names what went away. Pure: text in, text out.
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "handoff.hpp"

namespace blit {

struct SoftFile {
    enum Owner : u8 {
        kBlits,  // written again by each handoff
        kYours,  // written once
        kMap,    // the memory map: the user's, but for what the hardware says
        kMade,   // made from the map (its linker script and header): always as it says
    };
    std::string path;  // from the project's folder ("hw/platform.h")
    std::string text;
    Owner owner = kBlits;
};

struct SoftProject {
    std::string name;    // the program's
    std::string core;    // the processor's name in the design
    std::vector<SoftFile> files;
    std::string bitstream;  // where the design's bitstream is put, from the project's folder ("" it has none)
    // The run configurations of .blit/run.json, and the tasks of .blit/tasks.json: each its name and its JSON.
    std::vector<std::pair<std::string, std::string>> configs, tasks;
    std::vector<std::string> notes;
    const SoftFile* file(std::string_view path) const;
};

struct SoftAsk {
    std::string name = "app";  // the program's
    std::string folder;        // the project's folder, from the folder open in blit ("sw", "" it is that)
    std::string source;        // the handoff, from the project's folder ("../design.xsa")
    std::string core;          // the processor it is for ("" the first blit has code for)
    std::string board;         // openFPGALoader's name for the board ("" by its cable)
};
bool softproj_make(const Handoff& h, const SoftAsk& ask, SoftProject* out, std::string* why);

inline constexpr std::string_view kSoftManifest = "hw/handoff.json", kSoftMap = "memory.memmap";
// What the project says it was made from (its hw/handoff.json): false if it is none.
bool softproj_ask(std::string_view manifest, SoftAsk* out);

struct SoftUpdate {
    std::vector<std::pair<std::string, std::string>> write;  // each file to write, and its text
    std::vector<std::string> remove;   // blit's own, no longer made and not changed by hand
    std::vector<std::string> kept;     // changed by hand: the new text is in `write`, as FILE.new
    std::vector<std::string> changes;  // what the hardware changed, a line each
    std::vector<std::string> notes;    // what is left to the user, a line each
    std::vector<std::string> gone;     // the names platform.h no longer has
};
// The project as it is there (`read`: a file of it, false if there is none)
// made what the handoff now says.
SoftUpdate softproj_update(const SoftProject& now, const std::function<bool(const std::string& path, std::string* text)>& read);

// Where a source names one of `gone`: its line and the name, in order.
std::vector<std::pair<u32, std::string>> softproj_uses(std::string_view source, const std::vector<std::string>& gone);

// A name of the design's as platform.h has it ("axi_gpio_0": "AXI_GPIO_0").
std::string soft_macro(std::string_view name);

}  // namespace blit
