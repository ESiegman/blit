#pragma once
// The trace units of chips (itrace.hpp): which chip has which, and how one
// is set going, stopped and its buffer found, each told as data (JSON) in a
// language of a few words, so that a chip is a table's entry and no code:
//
//   "[0x41006004] = 0x80000000 | order - 4"   a register written
//   "[TRACE + 0x20] |= 8"  "[...] &= ~2"      its bits set, cleared
//   "wait [TRACE + 0x10] & 1"                 read until it is not 0
//   "pointer = [TRACE + 8]"                   a name given a value
//
// Numbers and names are 64 bits, registers 32; the operators are C's, with
// C's precedence. A project's own units are the "traces" of its
// .blit/chip.json, read first (docs/embedded.md, "An instruction trace from
// the chip").
//
// Nothing here reaches the board: ItSequence says what to read and write,
// one at a time, and is told what was read.
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "itrace.hpp"

namespace blit {

struct ItUnit {
    std::string name;
    std::string format;  // a row of it_formats()
    // The chips that have it ("*" stands for any letters; case, "-" and "_" do
    // not matter), each with names for the steps (where its registers are).
    std::vector<std::pair<std::string, std::map<std::string, u64>>> chips;
    // Names that are a peripheral's address in the chip's SVD: a chip not
    // listed has the unit too when its SVD has them all.
    std::map<std::string, std::string> svd;
    std::map<std::string, u64> let;  // names for any chip
    std::vector<std::string> start, stop;
    // The buffer. In the program's RAM: an array of the program's own, one of
    // these names (the first it has), or what `let` says ("base", "size").
    // Else the unit's own, read a word at a time from this address, all of
    // it ("size"): words of ones at its end are none.
    std::vector<std::string> symbols;
    std::string fifo;
    u64 most = 0;        // (bytes the unit can use of it at most, 0: any)
    bool power = false;  // (a power of two, and at a multiple of itself)
    std::map<std::string, u64> with;                  // ItRecording::with
    std::vector<std::map<std::string, u64>> either;   // ItRecording::either
};

// A file's units ({"traces": [...]}; none when it has no such list), after `before`, which one may be
// `"like"`; what cannot be used is left out and said in *why.
std::vector<ItUnit> it_units(std::string_view json, const std::vector<ItUnit>& before, std::string* why);
const std::vector<ItUnit>& it_built_in();

// The unit of a chip that goes by any of these names (the run
// configuration's, the SVD's), with the names its steps use; the first in
// `units` that has it. None: null.
// `peripherals`: the addresses of those the chip's SVD has, by name.
const ItUnit* it_unit_of(const std::vector<ItUnit>& units, const std::vector<std::string>& chips,
                         const std::map<std::string, u64>& peripherals, std::map<std::string, u64>* names);

// Where in the program's RAM the unit may write: "base", "size", "limit"
// (the address after it) and "order" (size's logarithm) added to names;
// false, and what the program lacks, when it has no such place.
bool it_buffer(const ItUnit& u, const Elf& program, std::map<std::string, u64>* names, std::string* why);

// Steps run one after the other. ask() says what is to be done now; after a
// kRead, told() gives what was read.
class ItSequence {
public:
    static constexpr u32 kPatience = 50;   // (times a wait reads before it gives up)
    struct Act {
        enum Kind : u8 { kRead, kWrite, kDone, kFailed } kind = kDone;
        u64 addr = 0;
        u32 value = 0;
        std::string why;
    };
    ItSequence() = default;
    ItSequence(std::vector<std::string> steps, std::map<std::string, u64> names) : steps_(std::move(steps)), names_(std::move(names)) {}
    Act ask();
    void told(u32 value) { read_[asked_] = value; }
    // The names now: the given ones, and those the steps gave a value.
    // One given in "with NAME = ..." is under "with NAME".
    const std::map<std::string, u64>& names() const { return names_; }

private:
    std::vector<std::string> steps_;
    std::map<std::string, u64> names_;
    std::map<u64, u32> read_;  // (this step's)
    size_t at_ = 0;
    u64 asked_ = 0;
    u32 waited_ = 0;
};

// A sum on its own, for the tests and a file's numbers: its value; none,
// and *why, or *need, the register it wants read.
std::optional<u64> it_sum(std::string_view text, const std::map<std::string, u64>& names, const std::map<u64, u32>& read, std::optional<u64>* need, std::string* why);

// The recording made: the unit stopped, `names` as its steps left them
// ("pointer": the address written next; "wrapped"), `memory` the whole
// buffer; in the order it was written.
ItRecording it_recorded(const ItUnit& u, const std::map<std::string, u64>& names, std::string memory);

}  // namespace blit
