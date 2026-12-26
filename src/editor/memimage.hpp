#pragma once
// blit --memory-image ELF FILE: a program made into the text file an HDL
// design's memory starts with ($readmemh's: a word a line), run in a
// terminal, a script, or before a simulation (svconfig.hpp's "images").
#include <optional>
#include <string>
#include <vector>

#include "common.hpp"

namespace blit {

struct MemImageAsk {
    std::string elf, to;
    u32 bits = 32;            // of a word
    std::optional<u64> base;  // the address the memory starts at (none: told from the program)
    u64 words = 0;            // how many it has (0: as many as the program takes)
};
// What its command line asks for (what follows --memory-image); false, and why.
bool mem_image_args(const std::vector<std::string>& args, MemImageAsk* out, std::string* why);
// The file's text for an ELF's bytes, and a line about it; false, and why.
bool mem_image_text(const MemImageAsk& ask, std::string elf, std::string* text, std::string* said, std::string* why);

int memory_image_main(int argc, char** argv);

}  // namespace blit
