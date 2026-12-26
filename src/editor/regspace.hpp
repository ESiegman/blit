#pragma once
// A system's registers in one address space, whatever described them: the
// project's register maps (SystemRDL, IP-XACT, CMSIS-SVD, LiteX's csr.json
// and csr.csv: a row each of kFormats, regspace.cpp), each where it is on
// the bus, as one Svd that the rest of blit's register views read
// (svd.hpp). `.blit/registers.json` says where each map is, and which
// bridge reaches the bus with no CPU running (busbridge.hpp); without it
// every map of the project is taken at its own addresses. What a bus
// carried is said by the registers and fields it touched, for any bus
// whose decoder gives a BusAccess (wavedecode.cpp). Knows no window: text
// in, data out.
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "svd.hpp"

namespace blit {

// ---------------------------------------------------------------- a map read

// A register map's file read: its registers at its own addresses, and the
// line each is named on, and that its description starts on (from 1; 0: not
// known, reg_line finds it).
struct RegFile {
    struct Lines {
        u32 name = 0, from = 0;
    };
    Svd svd;
    std::vector<std::vector<Lines>> lines;  // [peripheral][register]
};
// Whether a file is a register map, by its name and how it starts (4 KB of
// it are enough); one read, whichever kind it is: false and why.
bool reg_file_is(std::string_view path, std::string_view head);
// Whether such a file, whole, has registers at all: Vivado writes an
// IP-XACT component beside each core it makes, most with none.
bool reg_file_has(std::string_view path, std::string_view text);
bool reg_file_read(std::string_view path, std::string_view text, RegFile* out, std::string* why);
// The endings such files have, to look for them by.
extern const std::initializer_list<std::string_view> kRegFileEnds;

// ---------------------------------------------------------------- .blit/registers.json

// Where a map is: `base`, added to its own addresses; `name`, what its
// registers go by (an instance: timer0 and timer1 of one timer.rdl).
struct RegMapUse {
    std::string file, name;
    u64 base = 0;
};
// The bridge that reaches the bus (busbridge.hpp has the kinds).
struct BusBridge {
    std::string kind;                 // "" none said
    std::string host = "localhost";   // a server's
    int port = 0;                     // (0: its kind's own)
    std::string server;               // the command that starts it
    std::string core;                 // which of a design's bridges, where it has several ("hw_axi_2")
    std::string read, write;          // the commands of kind "command": {addr}, {value}
};
struct RegConfig {
    std::vector<RegMapUse> maps;  // (none: every map in the project, at its own addresses)
    BusBridge bridge;
};
bool reg_config_read(std::string text, RegConfig* out, std::string* why);
std::string reg_config_text(const RegConfig& c);  // (as a file to be edited)

// ---------------------------------------------------------------- the space

struct RegMapText {
    std::string path, text;
};

class RegSpace {
public:
    // The maps read and put where `config` has them (its files' names are
    // the paths' ends, "rtl/timer.rdl").
    RegSpace(const std::vector<RegMapText>& files, RegConfig config);

    const std::shared_ptr<const Svd>& svd() const { return svd_; }
    const RegConfig& config() const { return config_; }
    // What could not be read or placed, a line each.
    const std::vector<std::string>& notes() const { return notes_; }
    bool empty() const { return svd_->peripherals.empty(); }

    struct At {
        const SvdPeripheral* peripheral = nullptr;
        const SvdRegister* reg = nullptr;
        explicit operator bool() const { return reg != nullptr; }
    };
    // The register that has the byte at an address.
    At at(u64 address) const;
    // Every register with a byte of these `n`, by address, once each.
    std::vector<At> among(u64 address, u64 n) const;
    // "timer0.ctrl", in any case; a peripheral by its name.
    At named(std::string_view full) const;
    const SvdPeripheral* peripheral(std::string_view name) const;
    // Where an address on a peripheral's own port is in the system: the same
    // if it is in the peripheral, else taken as an offset in it (a port is
    // given only the low bits, or another base, in a testbench).
    u64 on_port(const SvdPeripheral& p, u64 address) const;

    // The file a register is described in, and its line there (0: not known).
    struct Place {
        std::string file;
        u32 line = 0, from = 0;
    };
    Place place(const SvdRegister& r) const;
    // The registers a line of one of the maps' files is in the description of
    // (each instance's, of a map used twice); `text`, the file's.
    std::vector<At> on_line(std::string_view file, u32 line, std::string_view text) const;

private:
    struct Entry {
        u64 begin = 0, end = 0;
        At at;
    };
    RegConfig config_;
    std::shared_ptr<const Svd> svd_;
    std::vector<Entry> by_address_;
    std::map<const SvdRegister*, Place> places_;
    std::vector<std::string> notes_;
};
// The line a register's own description starts on in its file's text, for
// the kinds whose reader does not say (0: not found).
u32 reg_line(std::string_view text, std::string_view peripheral, std::string_view reg);

std::string reg_full(const RegSpace::At& a);  // "timer0.ctrl"
// "RW", "RO", "WO", "W1C", "RC"...: a register's access, or one of its fields'.
std::string reg_access(const SvdRegister& r, const SvdField* f = nullptr);

// ---------------------------------------------------------------- a bus's transfers in words

// One transfer (a burst's beat): the bus's bytes, lane 0 at `address`.
struct BusAccess {
    static constexpr i32 kIdle = -1, kUnknown = -2;  // (a byte not taken part in; one that is x)
    bool write = false;
    u64 address = 0;
    std::vector<i32> bytes;
};
// The registers and fields it touched: "timer0.ctrl = 0x00000003  en=1
// mode=one-shot"; "" where no register is there. A write says the fields
// whose bytes it wrote that changed since what was last seen on the bus
// (`seen`, kept from one access to the next), or are not zero; a read
// those that are not zero. `port`: the peripheral whose own port the bus is
// (null: the system's addresses).
std::string bus_words(const RegSpace& space, const SvdPeripheral* port, const BusAccess& a, std::map<const SvdRegister*, u64>* seen);
// The register such text starts with ("W timer0.ctrl = ...", "timer0.ctrl"), "" for none.
std::string bus_words_register(std::string_view text);

}  // namespace blit
