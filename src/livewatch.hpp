#pragma once
// Live watch (milestone 18, the embedded design's E14): globals and
// statics read while the board runs, a tab of them updating by themselves
// (only while it is in front: the live views' rule).
//
// What a variable is comes from the debugger while it is stopped: its
// address (`(unsigned long long)&(EXPR)`), its size (`sizeof(EXPR)`) and
// its type as gdb's `ptype` writes it, typedefs resolved ("type =
// unsigned int", "type = enum mode {IDLE, RUN = 4}", "type = float [3]").
// From then on its bytes are read beside the debugger, through a second
// connection to the board's server, which gdb in all-stop mode cannot
// give while the board runs:
//
//   - OpenOCD: its Tcl server (`tcl_port`, rtt.hpp's tcl_command), whose
//     `read_memory ADDR WIDTH COUNT` answers a Tcl list of numbers
//     (OpenOCD 0.12 src/target/target.c, target_jim_read_memory); OpenOCD
//     serves gdb and this at once, and a Cortex-M's access port reads
//     memory while the core runs.
//   - QEMU: its QMP socket (`-qmp tcp:...`), `human-monitor-command` with
//     `xp /Nxb ADDR` (physical memory, the machine running or not;
//     qemu-doc "QEMU Monitor": xp), its answer JSON's "return".
//
// Reads are batched: addresses near each other become one read.
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "loopback.hpp"

namespace blit {

// A variable's type, as decoded from `ptype`.
struct LiveType {
    enum Kind : u8 { kBytes, kSigned, kUnsigned, kFloat, kBool, kChar, kPointer, kEnum };
    Kind kind = kBytes;
    u32 elem = 0;   // an element's size (bytes); 0: the whole is one
    u32 count = 1;  // elements (an array's), 1 else
    std::vector<std::pair<i64, std::string>> names;  // an enum's
    std::string shown;  // the type in words ("unsigned int", "enum mode", "float [3]")
};
// `ptype`'s answer ("type = ...") and the size sizeof gave.
LiveType live_type(std::string_view ptype, u32 size);
// The bytes (little-endian) as the type says: in decimal, or in hex
// (`hex`); an array's elements in braces, an enum's name and number.
std::string live_format(const LiveType& t, std::string_view bytes, bool hex);

// Spans to read: each variable's (address, size) gathered into reads of
// at most `most` bytes, those within `gap` bytes of each other as one.
struct LiveSpan {
    u64 addr = 0;
    u32 len = 0;
};
std::vector<LiveSpan> live_spans(std::vector<LiveSpan> vars, u32 gap = 32, u32 most = 1024);

// The reads' answers parsed: OpenOCD's `read_memory ADDR 8 N` (N numbers,
// "0x3 0x0 ..."), QEMU's `xp /Nxb ADDR` ("0000000020000000: 0x03 0x00
// ..." lines). False (why said) when it is not that: an error's words.
bool live_tcl_bytes(std::string_view answer, u32 n, std::string* out, std::string* why);
bool live_xp_bytes(std::string_view answer, u64 addr, u32 n, std::string* out, std::string* why);

// A request-answer link to a board's server: OpenOCD's Tcl port ("openocd")
// or QEMU's QMP ("qemu"), dialed (`dial`: empty is TCP here), each read
// waited for at most `ms`. Not thread-safe: one thread's.
class LiveLink {
public:
    LiveLink(std::string kind, LoopbackEnd end, LoopbackDial dial = {});
    ~LiveLink();
    LiveLink(const LiveLink&) = delete;
    LiveLink& operator=(const LiveLink&) = delete;
    // The bytes at addr; false (why) when it could not be had: the link
    // is made again at the next read.
    bool read(u64 addr, u32 n, std::string* out, std::string* why, int ms = 1000);
    const std::string& kind() const { return kind_; }

private:
    bool connect(std::string* why);
    bool ask(const std::string& request, std::string* answer, std::string* why, int ms);
    void drop();
    std::string kind_;
    LoopbackEnd end_;
    LoopbackDial dial_;
    LoopbackConn conn_;
    std::string buf_;
};

}  // namespace blit
