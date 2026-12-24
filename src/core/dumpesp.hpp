#pragma once
// ESP-IDF's core dump (components/espcoredump), as it is in the flash's
// "coredump" partition and as a log has it (base64 between "CORE DUMP
// START" and "CORE DUMP END"): the rows of dump_formats() and what the
// flash's reader (dumpflash.hpp) asks of its header. ESP-IDF v4.1 to v6
// write it as an ELF core with a header before it and a checksum after it;
// before that, and with CONFIG_ESP_COREDUMP_DATA_FORMAT_BIN, as each task's
// TCB and stack. A new chip is a row of esp_dump_chips(), a new version of
// the header a row of kVersions.
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "elf.hpp"

namespace blit {

struct DumpImage;

struct EspDumpChip {
    u16 id = 0;             // its number in an image's header (esp_chip_id_t)
    std::string_view name;  // as ESP-IDF's targets are named
    u8 xtensa = 0;          // Zephyr's number for its Xtensa core (xtensa_regs); 0: RISC-V
    bool loops = false;     // (Xtensa) its exception frame holds the loop registers
};
const std::vector<EspDumpChip>& esp_dump_chips();

struct EspDumpHeader {
    u32 size = 0;    // all of it, the header and the checksum with it
    u32 header = 0;  // the header's bytes
    u32 check = 0;   // the checksum's: 4 (CRC-32) or 32 (SHA-256)
    bool elf = false;
    u32 tasks = 0, tcb = 0, segments = 0;  // (not an ELF's: how many tasks, a TCB's bytes, how many pieces of memory)
    const EspDumpChip* chip = nullptr;
    std::string why;  // it is one, but not one that can be read
};
// Whether the bytes begin with its header.
bool esp_dump_header(std::string_view bytes, EspDumpHeader* h);

bool is_esp_dump(std::string_view bytes);
std::shared_ptr<DumpImage> esp_dump_read(std::string_view bytes, const Elf* elf, std::string* why);
bool is_esp_dump_log(std::string_view text);
std::shared_ptr<DumpImage> esp_dump_read_log(std::string_view text, const Elf* elf, std::string* why);

}  // namespace blit
