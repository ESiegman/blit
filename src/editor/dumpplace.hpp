#pragma once
// Where in its flash a board's firmware keeps the dump of its last crash
// (dumpflash.hpp), of what the project says the flash holds
// (flashlayout.hpp). Pure.
#include <string>
#include <vector>

#include "flashlayout.hpp"

namespace blit {

struct DumpPlace {
    std::string name;       // the partition's
    std::string source;     // what says so: "ESP-IDF's build"
    u64 at = 0, size = 0;   // as the tool that reads it takes it: from the flash's start (in_flash), else where the processor sees it
    std::string why;        // why it cannot be read ("" it can)
};

// The partitions kept for a dump: those whose name, or what they are for,
// says "coredump" ("coredump-partition", "data, coredump", "Core dump").
// in_flash: the tool counts from the flash's start (an ESP32's esptool);
// otherwise it reads memory, which a flash of its own beside the chip is
// not in.
std::vector<DumpPlace> dump_places(const std::vector<FlashLayout>& layouts, bool in_flash);

}  // namespace blit
