#pragma once
// The flash layouts a project has (flashlayout.hpp), found where its build
// tools say them: a way to find them is a row of flash_finders(), tried in
// turn: what run.json's board says it holds, ESP-IDF's build (its
// flasher_args.json and partition table), a devicetree's or the nRF Connect
// SDK's partitions with the images beside them, and the commands of its
// Makefiles, scripts, Tcl and tasks that write files at offsets. A worker's
// call: files are read, here or on the project's machine.
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "build.hpp"
#include "flashlayout.hpp"
#include "regionuse.hpp"

namespace blit {

struct FlashAsk {
    std::string root;
    Board board;                        // the run configuration's (set: it has one)
    std::string elf;                    // its program, from the root or whole ("" none)
    std::vector<std::string> commands;  // the project's tasks'
    std::vector<RegionUse> regions;     // the linker's, as the newest map has them: checked against the partitions
};
struct FlashFinder {
    std::string_view name;
    void (*find)(const FlashAsk& ask, std::stop_token stop, std::vector<FlashLayout>* out);
};
const std::vector<FlashFinder>& flash_finders();

std::vector<FlashLayout> flash_layouts(const FlashAsk& ask, std::stop_token stop);

// The first thing that cannot work about them ("" none), and how many more there are.
std::string flash_refused(const std::vector<FlashLayout>& all);

}  // namespace blit
