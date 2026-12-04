#pragma once
// A Cortex-M's SWO trace (M18): the ITM's and DWT's packets, as the TPIU
// sends them out of the SWO pin with its formatter off (OpenOCD's `tpiu
// configure -protocol uart -formatter off -output :PORT` hands them over
// a TCP port as they come). The packets are the ARMv7-M Architecture
// Reference Manual's (Appendix D4, "Debug ITM and DWT Packet Protocol"):
//
//   - synchronization: 47 or more 0 bits, then a 1 (five 0x00, then 0x80);
//   - overflow: 0x70;
//   - a local timestamp: 0xC0 | TC << 4 and up to four bytes of 7 bits
//     each (bit 7: one more follows), or 0x10 to 0x60 alone (a delta of
//     1 to 6); global timestamps (0x94, 0xB4) and extensions (bits 3:2 of
//     the header 10) and their bytes, passed over;
//   - a source packet: bits 1:0 its size (1, 2 or 4 bytes), bit 2 a
//     hardware (DWT) source, bits 7:3 its address. A software one is a
//     stimulus port's write (ITM_STIM0..31: printf's characters on port
//     0, little-endian); a hardware one by its discriminator: 0 an event
//     counter wrapping, 1 an exception trace (bits 8:0 its number, bits
//     13:12 1 entered, 2 exited, 3 returned to), 2 a periodic PC sample
//     (4 bytes; 1 byte of 0: the core asleep), 8 to 23 a data trace.
//
// SwoStats keeps what the hardware packets say: each exception's entries
// (and the time inside, where local timestamps come), the PC samples by
// address; and swo_report writes them out, the PCs by function.
#include <functional>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "common.hpp"

namespace blit {

struct ItmEvent {
    enum Kind : u8 { kStim, kException, kPc, kSleep, kOverflow, kCounter, kData };
    Kind kind = kStim;
    u8 port = 0;      // kStim: the stimulus port; kData: the comparator; kException: what happened (1 entered, 2 exited, 3 returned to)
    u8 size = 0;      // kStim, kData: its bytes
    u32 value = 0;    // kStim, kData: what was written; kException: the exception's number; kPc: the PC; kCounter: which counters wrapped
    u64 time = 0;     // the local timestamps' sum before it (0 where none have come)
};

class ItmDecoder {
public:
    void feed(const u8* p, size_t n, std::vector<ItmEvent>* out);
    bool timestamps() const { return timed_; }  // (local timestamps have come)
    u64 synced() const { return syncs_; }

private:
    enum State : u8 { kHeader, kSource, kTime, kSkip };
    State state_ = kHeader;
    u8 header_ = 0, need_ = 0, got_ = 0;
    u32 value_ = 0;
    u64 time_ = 0, delta_ = 0;
    u32 zeros_ = 0;
    u64 syncs_ = 0;
    bool timed_ = false;
};

// An exception's name: "HardFault", "SysTick", "IRQ 37".
std::string swo_exception_name(u32 number);

struct SwoStats {
    struct Exc {
        u64 entries = 0;
        u64 cycles = 0;     // inside it (local timestamps' units), where timestamps came
        u64 entered_at = 0;
        bool inside = false;
    };
    std::map<u32, Exc> exceptions;
    std::unordered_map<u32, u64> pcs;
    u64 samples = 0, asleep = 0, overflows = 0, events = 0;
    bool timed = false;
    void take(const ItmEvent& e);
};

// The trace as text: the exceptions by entries, then where the PC samples
// fell, by function (`function_of`: a PC's function, "" for none known:
// then its address), the most first; at most `most` functions.
std::string swo_report(const SwoStats& s, const std::function<std::string(u32)>& function_of, size_t most = 40);

// The stimulus ports' writes as text: port 0's characters as they are,
// another port's lines after "[N] "; what is not yet a whole line kept in
// `pending` (by port).
void swo_text(const ItmEvent& e, std::map<u8, std::string>* pending, std::string* out);

}  // namespace blit
