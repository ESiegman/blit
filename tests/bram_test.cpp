// The block RAM tools (bram.hpp): each one's command lines, what it is
// given, an .mmi read, and what its failures mean.
#include <cstdio>
#include <string>

#include "bram.hpp"
#include "memtext.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string commands(const char* tool) {
    BramFiles f{"b/top.x", "from.mem", "to.mem", "new.x", "b/top.bit", "out dir/top.bit", "soc/cpu", {"--compress"}, {"/opt/one", "/opt/two"}};
    std::string out;
    for (const std::string& c : bram_tool(tool)->commands(f)) out += c + "|";
    return out;
}

// An .mmi as Vivado writes one for a processor (UG1580, "MMI File Syntax"),
// and for an XPM memory.
static const char* const kMmi = R"(<?xml version="1.0" encoding="UTF-8"?>
<MemInfo Version="1" Minor="5">
  <Processor Endianness="Little" InstPath="soc/cpu_0">
    <AddressSpace Name="ram" Begin="4096" End="12287">
      <BusBlock>
        <BitLane MemType="RAMB32" Placement="X0Y2"><DataWidth MSB="15" LSB="0"/><AddressRange Begin="0" End="2047"/><Parity ON="false" NumBits="0"/></BitLane>
        <BitLane MemType="RAMB32" Placement="X0Y3"><DataWidth MSB="31" LSB="16"/><AddressRange Begin="0" End="2047"/><Parity ON="false" NumBits="0"/></BitLane>
      </BusBlock>
    </AddressSpace>
  </Processor>
  <MemoryArray InstPath="soc/rom" MemoryPrimitive="block">
    <MemoryLayout Name="rom" CoreMemory_Width="64" MemoryType="RAM_SP">
      <BRAM MemType="RAMB36" Placement="X0Y5"><DataWidth_PortA MSB="63" LSB="0"/><AddressRange Begin="0" End="511"/></BRAM>
    </MemoryLayout>
  </MemoryArray>
  <Config><Option Name="Part" Val="xc7a35tcpg236-1"/></Config>
</MemInfo>)";

static std::string planned(const BramPlan& p) { return !p.why.empty() ? "no: " + p.why : p.said + (p.same ? " (same)" : ""); }

int main() {
    check("icebram's commands", commands("icebram"), "/opt/one -v from.mem to.mem < b/top.x > new.x|/opt/two --compress new.x 'out dir/top.bit'|");
    check("ecpbram's", commands("ecpbram"), "/opt/one -v -i b/top.x -o new.x -f from.mem -t to.mem|/opt/two --compress new.x 'out dir/top.bit'|");
    check("updatemem's", commands("updatemem"), "/opt/one -force -meminfo b/top.x -data to.mem -bit b/top.bit -proc soc/cpu --compress -out 'out dir/top.bit'|");
    check("which takes a design", std::string(bram_tool_for("a/top.asc")->name) + " " + std::string(bram_tool_for("top.config")->name) + " " + std::string(bram_tool_for("t.mmi")->name) + (bram_tool_for("top.dcp") ? "!" : ""), "icebram ecpbram updatemem");

    std::string got;
    const std::vector<MmiMemory> all = mmi_memories(kMmi);
    for (const MmiMemory& m : all) got += m.instance + (m.processor ? " processor " : " memory ") + std::to_string(m.bits) + " " + std::to_string(m.begin) + "+" + std::to_string(m.bytes) + "|";
    check("an .mmi's memories", got, "soc/cpu_0 processor 32 4096+8192|soc/rom memory 64 0+4096|");
    check("(none in another file)", std::to_string(mmi_memories("<project/>").size()), "0");

    const BramTool& ice = *bram_tool("icebram");
    const BramTool& update = *bram_tool("updatemem");
    BramPlan p = bram_plan(ice, "fw.hex", "1 2", "seed.hex", "aabb ccdd // two\n", nullptr, {}, 0);
    check("words for a memory placed with others, both filled up to a block", planned(p) + " " + std::to_string(p.from.size()) + " " + std::to_string(p.to.size()) + " " + p.from.substr(0, 15) + p.to.substr(0, 15),
          "4 B of 512 B, from 0x00000000 1280 1280 aabb\nccdd\n0000\n0001\n0002\n0000\n");
    check("the same words", planned(bram_plan(ice, "fw.hex", "aabb ccdd", "seed.hex", "aabb ccdd", nullptr, {}, 0)), "4 B of 512 B, from 0x00000000 (same)");
    check("words too wide", planned(bram_plan(ice, "fw.hex", "11223344", "seed.hex", "aabb", nullptr, {}, 0)), "no: fw.hex's words have 32 bits, and the memory's 16");
    check("a width that is not the memory's", planned(bram_plan(ice, "fw.hex", "1", "seed.hex", "aabb", nullptr, {}, 32)), "no: board.memory.width is 32, and seed.hex's words have 16 bits");
    check("no program", planned(bram_plan(ice, "fw.bin", "\x01\x02", "seed.hex", "aabb", nullptr, {}, 0)).substr(0, 44), "no: fw.bin is neither an ELF nor a memory's ");
    std::string many;
    for (int i = 0; i < 257; ++i) many += "1\n";
    check("too many words", planned(bram_plan(ice, "fw.hex", many, "seed.hex", "aa", nullptr, {}, 0)), "no: fw.hex has 257 words, and the memory 256");
    p = bram_plan(update, "fw.mem", "1 2", {}, {}, &all[0], {}, 0);
    check("a processor's memory, from its address", planned(p) + " " + p.to.substr(0, 28), "8 B of 8.0 KB, from 0x00001000 @00001000\n00000001\n00000002\n");
    p = bram_plan(update, "fw.mem", "1 2", {}, {}, &all[1], {}, 0);
    check("a memory's, from 0", planned(p) + " " + p.to.substr(0, 27), "16 B of 4.0 KB, from 0x00000000 @00000000\n0000000000000001\n");

    check("not placed with it", bram_explained("No memory instances were replaced.\n", "seed.hex").substr(0, 66), "the design's block RAM does not hold what seed.hex says it was pla");
    check("alike", bram_explained("Conflicting from pattern for bit slice from_hexfile[511:256][3]!\n", "seed.hex").substr(0, 28), "parts of seed.hex are alike,");
    check("another failure", bram_explained("Can't parse line 3", "seed.hex"), "");
    const std::string config = ".device LFE5U-25F\n.tile X\nword: A 01\n\n.bram_init 3\n000 1ff 0a0\n010\n\n.bram_init 4\n001\n";
    check("Trellis's: the same contents, laid out otherwise", trellis_bram_same(config, ".device LFE5U-25F\n.bram_init 4\n001\n\n.bram_init 3\n000 1ff\n0a0 010\n") ? "same" : "changed", "same");
    check("(and others)", trellis_bram_same(config, ".bram_init 3\n000 1ff 0a1 010\n.bram_init 4\n001\n") ? "same" : "changed", "changed");
    if (!failed) std::printf("bram: all passed\n");
    return failed ? 1 : 0;
}
