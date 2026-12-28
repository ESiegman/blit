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
//
// The scope: the values read, each as a number, plotted as they come
// (rolling), or captured around a trigger (a value's edge across a level,
// with samples before it and after), once (single) or again each time
// (normal); streamplot.hpp's VCD, which a wave tab follows, draws them.
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "loopback.hpp"

namespace blit {

struct LiveField;

// A variable's type, as decoded from `ptype/o`.
struct LiveType {
    enum Kind : u8 { kBytes, kSigned, kUnsigned, kFloat, kBool, kChar, kPointer, kEnum };
    Kind kind = kBytes;
    u32 elem = 0;   // an element's size (bytes); 0: the whole is one
    u32 count = 1;  // elements (an array's), 1 else
    u32 dims = 0;   // an array's dimensions ("[4][2]": two)
    // (`char` alone: signed on x86, not on Arm or RISC-V, and a compiler's
    // flag turns it: ptype doesn't say, so the debugger is asked, live_char_ask.)
    bool plain_char = false;
    bool char_unsigned = false;
    std::vector<std::pair<i64, std::string>> names;  // an enum's
    std::string shown;  // the type in words ("unsigned int", "enum mode", "float [3]")
    std::vector<LiveField> fields;  // a struct's or a union's members (kBytes), where gdb said where each is
};
// A member: where it is from the start of the outermost struct (as gdb counts).
struct LiveField {
    std::string name;  // ("" for an unnamed struct's or union's)
    u32 at = 0, size = 0;
    u32 bit = 0, bits = 0;  // a bit field's (bits: 0 for any other)
    LiveType type;
};
// `ptype/o`'s answer ("type = ...") and the size sizeof gave.
LiveType live_type(std::string_view ptype, u32 size);
// What to ask gdb of EXPR, a plain char or an array of them: its answer is
// "true" (or 1) where the target's char is signed.
std::string live_char_ask(const std::string& expr, const LiveType& t);
// The bytes (little-endian) as the type says: in decimal, or in hex
// (`hex`); an array's elements in braces, an enum's name and number, a struct's
// members by name.
std::string live_format(const LiveType& t, std::string_view bytes, bool hex);

// A scalar's or an array's elements as numbers (a struct's: none).
std::vector<double> live_numbers(const LiveType& t, std::string_view bytes);

// The scope's trigger: rolling (none), or an edge of a value (`channel`:
// the n-th number plotted) across `level`, with `pre` samples kept before
// it and `post` taken from it; once, or each time.
struct LiveTrigger {
    enum Mode : u8 { kRoll, kNormal, kSingle };
    enum Edge : u8 { kRising, kFalling, kEither };
    Mode mode = kRoll;
    Edge edge = kRising;
    std::string expr;  // (what `channel` is: the expression typed)
    u32 channel = 0;
    double level = 0;
    u32 pre = 50, post = 200;
};
// "EXPR rises|falls|crosses LEVEL [pre N] [post N] [single|normal]"; ""
// rolls. False, why said, when it is not that.
bool live_trigger_parse(std::string_view text, LiveTrigger* out, std::string* why);
std::string live_trigger_words(const LiveTrigger& t);

struct LiveSample {
    u64 ns = 0;
    std::vector<double> v;  // (one a channel; NaN where it was not read)
};
// Samples taken in, a capture made around each trigger: armed (the
// samples before it kept, at most `pre`), triggered (taking `post`),
// then done (single: held until armed again; normal: armed again at once).
class LiveScope {
public:
    explicit LiveScope(LiveTrigger t) : t_(std::move(t)) {}
    enum State : u8 { kArmed, kTriggered, kDone };
    // True when a capture has been made (capture(), trigger_at()).
    bool take(const LiveSample& s);
    const std::vector<LiveSample>& capture() const { return capture_; }
    size_t trigger_at() const { return trigger_at_; }  // (the capture's sample that met the trigger)
    State state() const { return state_; }
    u64 captures() const { return captures_; }
    void arm();
    const LiveTrigger& trigger() const { return t_; }

private:
    LiveTrigger t_;
    State state_ = kArmed;
    std::vector<LiveSample> before_, capture_, taking_;
    size_t trigger_at_ = 0;
    u64 captures_ = 0;
    double last_ = 0;
    bool have_last_ = false;
};

// Spans to read: each variable's (address, size) gathered into reads of
// at most `most` bytes, those within `gap` bytes of each other as one.
// (`width`: the bits of each access, 8, 16 or 32: a register is read whole.)
struct LiveSpan {
    u64 addr = 0;
    u32 len = 0;
    u32 width = 8;
    bool operator==(const LiveSpan&) const = default;
};
std::vector<LiveSpan> live_spans(std::vector<LiveSpan> vars, u32 gap = 32, u32 most = 1024);

// The reads' answers parsed: OpenOCD's `read_memory ADDR 8 N` (N numbers,
// "0x3 0x0 ..."), QEMU's `xp /Nxb ADDR` ("0000000020000000: 0x03 0x00
// ..." lines); of 16 or 32 bits each (`width`), little-endian in the bytes.
// False (why said) when it is not that: an error's words.
bool live_tcl_bytes(std::string_view answer, u32 n, std::string* out, std::string* why, u32 width = 8);
// A read put to OpenOCD's Tcl port, two commands: the read, its answer
// beginning with "blit: " (which live_tcl_bytes takes off), and one that
// answers nothing. The first keeps OpenOCD's log quiet, the second puts its
// level back: OpenOCD prints what each command answers in its log too, and
// while the program runs gdb is sent the log, as if the program had said it
// (0.12's command_run_line; gdb_server.c's gdb_log_callback). Its pipe to
// gdb does not wait (server.c's socket_nonblock): once it is full, 8 KB on a
// Mac, OpenOCD drops gdb, and the session is over (seen on an STM32H743
// whose FreeRTOS tasks were read live).
std::string live_tcl_ask(u64 addr, u32 width, u32 count);
// A command whose answer is not wanted, put to it so that neither it nor
// what it logs is sent to gdb. It answers nothing.
std::string live_tcl_quiet(std::string_view command);
// Those lines taken out of what the session printed; `within`: a piece
// ended inside one, whose rest the next begins with.
void live_tcl_unsaid(std::string* words, bool* within);
bool live_xp_bytes(std::string_view answer, u64 addr, u32 n, std::string* out, std::string* why, u32 width = 8);

// Why a chip's memory cannot be read while its program runs, "" when it can
// be: OpenOCD reads an Xtensa core's (an ESP32's, -S2's or -S3's) by having
// the core itself load each word, which it does while it is stopped alone.
// (An ESP32-C3's or -C6's is RISC-V, whose debug module reads the bus.)
std::string live_halted_only(std::string_view chip);

class LiveLink;
// Something else read through the same connection while the board runs (the
// RTOS's objects, apprtos.cpp): `run` called on the reader's thread every
// `every_ms`, reading what it needs, one thing leading to the next; true
// when it has news for the main thread, which is then woken.
struct LiveJob {
    std::string name;
    u32 every_ms = 250;
    std::function<bool(LiveLink& link)> run;
};

// Whose registers are read beside the debugger: each has a list of its own.
enum class LiveFor : u8 { kSource, kUnits, kCount };  // (those the sources in view name; the chip's units' tabs)

// The board's registers as last read beside the debugger while it runs.
struct LiveRegs {
    bool session = false;  // (a board is being debugged; `running`: and it runs)
    bool running = false;
    std::string how;       // the second connection ("OpenOCD's Tcl port"), "" where there is none
    std::string why_not;   // and why
    std::string halted;    // why it reads only while the program is stopped, "" when it reads as it runs too (live_halted_only)
    bool beside() const { return !how.empty() && halted.empty(); }  // (read while the program runs)
    u64 gen = 0;           // changes when what follows does
    std::map<u64, std::string> bytes;  // (by the address of the span asked for)
    std::string why;       // why they could not be read, "" when they were
};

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
    // is made again at the next read. In accesses of `width` bits (n a
    // multiple of it): a peripheral's register is read whole, once.
    bool read(u64 addr, u32 n, std::string* out, std::string* why, int ms = 1000, u32 width = 8);
    // Bytes put there, in accesses of `width` bits, while the board runs
    // (OpenOCD's port alone: QEMU's has no such command).
    bool write(u64 addr, std::string_view bytes, std::string* why, int ms = 1000, u32 width = 8);
    const std::string& kind() const { return kind_; }
    // A board whose memory is read at a stop only: no read is sent but
    // while `halted` says it is stopped, `why` is said instead. (Each would
    // be refused, with a line of its own in the debugger's output.)
    void only_halted(const std::atomic<bool>* halted, std::string why) { halted_ = halted, halted_why_ = std::move(why); }

private:
    bool connect(std::string* why);
    bool ask(const std::string& request, std::string* answer, std::string* why, int ms);
    void drop();
    std::string kind_;
    LoopbackEnd end_;
    LoopbackDial dial_;
    LoopbackConn conn_;
    std::string buf_;
    const std::atomic<bool>* halted_ = nullptr;
    std::string halted_why_;
};

}  // namespace blit
