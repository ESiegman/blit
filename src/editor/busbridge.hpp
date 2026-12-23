#pragma once
// The bridges that read and write a design's registers with no CPU
// running: JTAG on one side, the design's bus on the other. A kind is a
// row of a table (kKinds, busbridge.cpp) and the way it is spoken to: Tcl
// in Vivado's session (the JTAG to AXI Master), LiteX's server over TCP
// (Etherbone, whatever cable the server has: JTAG, a UART, PCIe), or a
// command of the project's own for any other. Each has the same thing asked
// of it, words of 32 bits read and written in order, and this makes what is
// sent and reads what comes back; and it makes a register's read or write
// into those words. Knows no window, no process and no socket: text in,
// text out (the app's side is appbusregs.cpp).
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "regspace.hpp"

namespace blit {

enum class BridgeWay : u8 { kTcl, kTcp, kCommand };
struct BridgeKind {
    std::string_view name;   // as .blit/registers.json has it
    std::string_view title;  // as it is offered
    BridgeWay way;
    int port = 0;            // (its server's own)
    std::string_view server; // a server's command to start from ("": it needs none)
};
std::span<const BridgeKind> bridge_kinds();
const BridgeKind* bridge_kind(std::string_view name);

// One word on the bus. Asked in order, and answered so: a read's value put
// in, or why the bus refused it.
struct BusWord {
    u64 address = 0;  // (a multiple of 4)
    u32 value = 0;
    bool write = false;
    std::string why = {};
};

// ---------------------------------------------------------------- each way

// Vivado's: the Tcl that runs these through the JTAG to AXI Master `core`
// ("": the design's first), and its answer read into them. False, and why,
// where the bridge failed (a word the bus answered with an error is not).
std::string axi_master_tcl(std::string_view core, std::span<const BusWord> words);
bool axi_master_read(std::string_view text, std::vector<BusWord>* words, std::string* why);

// LiteX's server: the packets that ask for these; and its answers read as
// they come (whatever it says first is passed over), into the reads in
// their order.
std::string etherbone_ask(std::span<const BusWord> words);
class EtherboneAnswer {
public:
    explicit EtherboneAnswer(std::vector<BusWord> words) : words_(std::move(words)) { skip(); }
    void feed(std::string_view bytes);
    bool done() const { return at_ == words_.size(); }
    const std::vector<BusWord>& words() const { return words_; }

private:
    void skip();  // (to the next read)
    std::vector<BusWord> words_;
    size_t at_ = 0;
    std::string had_;
};

// A command of the project's own, `{addr}` and `{value}` in it put in as
// 0x and hex; "" and why where the bridge has none for it. A read's answer:
// the last number it printed.
std::string bridge_command(const BusBridge& b, const BusWord& w, std::string* why);
bool bridge_command_read(std::string_view out, u32* value);

// ---------------------------------------------------------------- a register in words

// The words it is in, and its value from them (false: not all are there).
std::vector<BusWord> reg_bus_reads(const SvdRegister& r);
bool reg_from_bus(const SvdRegister& r, const std::map<u64, u32>& held, u64* value);
// Whether writing it writes other registers too, in the same word: that
// word is then read first and theirs written back as they are, which is
// refused, and why, where that would change one of them.
bool reg_bus_shares(const SvdPeripheral& p, const SvdRegister& r);
bool reg_bus_writes(const SvdPeripheral& p, const SvdRegister& r, u64 value, const std::map<u64, u32>& held, std::vector<BusWord>* out, std::string* why);

}  // namespace blit
