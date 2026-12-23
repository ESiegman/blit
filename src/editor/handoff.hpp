#pragma once
// A hardware handoff: the file an FPGA tool exports a design with, for the
// software side. Whatever wrote it (a row each of handoff_kinds(): AMD's
// .xsa, LiteX's csr.json), it is read into one model: each processor in the
// design with the clock it runs at, the memories and the peripherals it can
// reach, their registers and their interrupts, and the files that go with it
// (the bitstream, a processor system's own setup). softproj.hpp makes a
// bare-metal project from one, and says what a newer one changes. Pure:
// bytes in, data out.
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "svd.hpp"

namespace blit {

struct HandoffMemory {
    std::string name;   // as the design names it ("axi_bram_ctrl_0", "main_ram")
    u64 base = 0, size = 0;
    bool writable = true;
    bool set_up = false;  // it is there only once the design's own setup has run (a processor system's DDR)
};

struct HandoffPeripheral {
    std::string name, type;  // the instance, and what it is one of ("axi_gpio_0", "axi_gpio")
    std::string version;
    u64 base = 0, size = 0;
    u64 hz = 0;     // the clock its registers count by (0: not said)
    int irq = -1;   // its number at the processor's interrupt controller (-1: none, or it is not connected)
    std::map<std::string, std::string> params;  // what it was configured with, as the design says it
    std::vector<SvdRegister> registers;         // (their addresses are the system's)
};

struct HandoffCore {
    std::string name, type;  // the instance ("microblaze_0"), and its kind (softcore.hpp's rows are by it)
    std::string version;
    u64 hz = 0;
    std::map<std::string, std::string> params;
    std::vector<HandoffMemory> memories;
    std::vector<HandoffPeripheral> peripherals;
    const HandoffPeripheral* peripheral(std::string_view name) const;
};

// A file that came with it, for the project's hw folder.
struct HandoffFile {
    enum Kind : u8 { kBitstream, kSetup };  // kSetup: the commands that set a processor system up (psinit.hpp)
    Kind kind = kBitstream;
    std::string name;   // ("design_1_wrapper.bit")
    std::string bytes;  // (empty: it is beside the handoff, at `beside`)
    std::string beside;
};

struct Handoff {
    std::string kind;   // a row of handoff_kinds()
    std::string design, part, board, tool;  // the design's name, the FPGA's part, its board's name, what wrote it
    std::vector<HandoffCore> cores;
    std::vector<HandoffFile> files;
    std::vector<std::string> notes;  // what was not understood, or is missing, a line each
    const HandoffFile* file(HandoffFile::Kind k) const;
};

struct HandoffKind {
    std::string_view name, label;
    std::string_view ends;  // the endings its files have, a space between
    // Whether a file with that ending is one, from how it starts (4 KB).
    bool (*is)(std::string_view head);
    // `near`: the paths of the files in the folder it is in and those under
    // it, from there (a bitstream that is not inside the handoff is found so).
    bool (*read)(std::string bytes, const std::vector<std::string>& near, Handoff* out, std::string* why);
};
const std::vector<HandoffKind>& handoff_kinds();
const HandoffKind* handoff_kind(std::string_view path, std::string_view head);
// One read, whichever kind it is: false and why.
bool handoff_read(std::string_view path, std::string bytes, const std::vector<std::string>& near, Handoff* out, std::string* why);

// The adapters (handoffxsa.cpp, handofflitex.cpp).
extern const HandoffKind kHandoffXsa, kHandoffLitex;
// AMD's .hwh alone, the XML in an .xsa that describes the design (the tests').
bool handoff_hwh(std::string_view xml, Handoff* out, std::string* why);

// It as a page of Markdown: its cores, their memories and their peripherals.
std::string handoff_page(const Handoff& h, const std::string& path);

}  // namespace blit
