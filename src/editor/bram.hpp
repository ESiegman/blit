#pragma once
// The program in an FPGA's block RAM replaced inside its finished
// bitstream, with no synthesis, place or route: the tools that can, each a
// row of a table (its files, its programs, its command lines, what its
// failures mean): icestorm's icebram, Project Trellis's ecpbram (both find
// the memory by what the design was placed with) and AMD's updatemem (told
// where it is by an .mmi). Another FPGA's is another row. bram_plan() is
// pure: files' texts in, the tool's input files and commands out;
// bram_replace() reads the files, runs the commands on the project's
// machine and looks at what they did (a worker's call; appbram.cpp's).
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "build.hpp"

namespace blit {

// What a tool's command lines are made of, each a path from the folder.
struct BramFiles {
    std::string design, from, to, changed, bitstream, made;
    std::string instance;
    std::vector<std::string> pack;
    std::vector<std::string> programs;  // by their paths, as BramTool's
};
struct BramTool {
    std::string_view name;      // board.memory.tool's
    std::string_view design;    // the kind of file it takes (its extension)
    std::string_view made;      // and the bitstream's it makes
    std::string_view programs[2];
    bool finds;     // it looks for what the design was placed with; else it is told where the memory is
    u32 block;      // a memory it finds has a multiple of so many words
    bool beside_vivado;  // its program is where Vivado's is
    std::vector<std::string> (*commands)(const BramFiles&);  // one after another
    // Whether the first command changed the memory, by the design before and
    // after (null: the tool says so itself).
    bool (*changed)(std::string_view before, std::string_view after);
};
const std::vector<BramTool>& bram_tools();
const BramTool* bram_tool(std::string_view name);
// The one that takes a design's file, by its name.
const BramTool* bram_tool_for(std::string_view design);

// A memory an .mmi describes.
struct MmiMemory {
    std::string instance;
    bool processor = false;  // a processor's address space (updatemem takes its ELF as it is); else a memory (words from 0)
    u32 bits = 0;            // of a word (0: not said)
    u64 begin = 0, bytes = 0;  // (bytes 0: not said)
};
std::vector<MmiMemory> mmi_memories(std::string_view xml);

// What a tool's words mean, for its failure ("" nothing known): `placed` the
// file the design was placed with, "" none.
std::string bram_explained(std::string_view output, const std::string& placed);
// Whether two of Trellis's textual configurations have the same block RAM
// contents (ecpbram ends well when it has found nothing to replace).
bool trellis_bram_same(std::string_view before, std::string_view after);

// The program into words for a memory, what the tool is given, and in words
// what was done.
struct BramPlan {
    std::string why;
    std::string from, to;     // the files' texts (from: "" for a tool told where the memory is; to: "" the ELF as it is)
    std::string said;         // "1.2 KB of 8.0 KB, from 0x00000000"
    bool same = false;        // the program is what the design was placed with
};
// program, placed: the files' bytes, by their names. memory: an .mmi's (null for a tool that finds it).
BramPlan bram_plan(const BramTool& tool, const std::string& program_name, std::string program, const std::string& placed_name, std::string_view placed, const MmiMemory* memory, std::optional<u64> base,
                   u32 width);

// The whole of it, in a project's folder (here or on another machine) for a
// run configuration's board. `elf`: the program where the board names none.
struct BramDone {
    std::string why, output;  // (output: the tool's, with a failure)
    std::string made;         // the bitstream, from the folder
    std::string said;
    std::vector<std::string> choices;  // the .mmi's memories, where which is to be asked
};
BramDone bram_replace(const std::string& root, const Board& board, const std::string& elf, std::stop_token stop);

}  // namespace blit
