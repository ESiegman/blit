#pragma once
// Instruction traces: what a chip's trace unit recorded while it ran (a
// buffer of a few KB), decoded back into the instructions that ran, the
// lines of source they are of, the functions on a timeline, and the lines
// covered. A trace says only where the program went at the branches a
// reader of the program could not have foretold, so it is followed through
// the program itself: the ELF's code.
//
// What differs is kept apart, each a row in a table:
//   - the formats (it_formats): Arm's Micro Trace Buffer (itracemtb.cpp),
//     its ETM version 4 (itraceetm.cpp), RISC-V's Efficient Trace
//     (itraceriscv.cpp);
//   - the instruction sets (InsnSet, itraceinsn.cpp): how long an
//     instruction is, and where it may go: Thumb, RISC-V.
// The chips, and how each one's unit is set going, are data (itraceunit.hpp).
//
// Where a buffer's oldest part was written over, or a part of it is
// damaged, the decoder says at which byte it lost its place and why, and
// goes on from the next point the format can be picked up at.
//
// Nothing here knows of windows, the app or the debugger.
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

class AddrSource;
class Elf;
class TraceIndex;
struct TraceAbout;

// ---------------------------------------------------------------- the program

// What an instruction does to where the program goes on.
struct Insn {
    enum Kind : u8 {
        kPlain,     // to the next one
        kBranch,    // to its target, or the next one
        kJump,      // to its target
        kIndirect,  // somewhere only the running program knows
        kTrap,      // into a handler (ecall, svc)
        kLeave,     // out of a handler (mret)
        kBarrier,   // to the next one, but a trace may count it as a branch (Arm's ISB)
    };
    u8 size = 0;
    Kind kind = kPlain;
    bool call = false, ret = false;
    u8 covers = 0;   // (how many after it run on its condition alone, or not: Thumb's IT)
    u64 target = 0;  // (kBranch, kJump)
};

struct InsnSet {
    const char* name;
    u16 machine;  // (the ELF's e_machine)
    // The instruction at `at` in bytes (of the address pc; `flags`:
    // ItImage's); false when it is not all there.
    bool (*read)(std::string_view bytes, size_t at, u64 pc, u32 flags, Insn* out);
};
const InsnSet* insn_set(u16 machine);  // (null: none blit follows)

// The program's code, by address.
class ItImage {
public:
    enum : u32 { kWide = 1, kPushPop = 2 };  // (64-bit; RISC-V's Zcmp and Zcmt in place of the compressed doubles)
    ItImage() = default;
    explicit ItImage(const InsnSet* set, u32 flags = 0) : set_(set), flags_(flags) {}
    // An ELF's executable segments; false, and why, when it has none that
    // can be followed.
    bool take(std::shared_ptr<const Elf> elf, std::string* why);
    void add(u64 addr, std::string bytes);
    bool has(u64 addr) const { return find(addr) != nullptr; }
    std::optional<Insn> at(u64 pc) const;
    const InsnSet* set() const { return set_; }
    u64 sum() const;  // of its bytes and where they are: another build's differs

private:
    struct Part {
        u64 addr;
        std::string bytes;
    };
    const Part* find(u64 addr) const;
    const InsnSet* set_ = nullptr;
    u32 flags_ = 0;
    std::vector<Part> parts_;
    mutable size_t last_ = 0;  // (the part the last address was in: a trace stays in one)
};

// ---------------------------------------------------------------- what ran

// Instructions run one after the other, from `from` up to `to` (the
// address after the last), and how they were left.
struct ItRun {
    enum End : u8 { kOn, kTaken, kCall, kReturn, kOutOf };  // (on to what follows; a jump or a branch taken; a call; a return; out of a handler)
    u64 from = 0, to = 0;
    u32 count = 0;
    End end = kOn;
};
// Something that is no instruction, before run `run`.
struct ItMark {
    enum Kind : u8 { kLost, kOverflow, kException, kPause };  // (kLost: the decoder's place in the buffer; kPause: the unit's own, a filter's or a stop)
    Kind kind = kLost;
    size_t run = 0;
    u64 at = 0, to = 0;  // the bytes of the buffer passed over (kLost), or where it is said
    u32 number = 0;      // an exception's
    u64 pc = 0;          // and where the program goes on after it (0: not known)
    std::string text;    // why, or what
};

// A recording: the buffer's bytes, oldest first, and what its decoder has
// to know of the unit that wrote it.
struct ItRecording {
    std::string format;   // a row of it_formats()
    std::string chip;     // the unit's name, as its description says
    std::string program;  // the ELF's path
    u64 code = 0;         // its ItImage::sum() when it was recorded (0: not known)
    bool wrapped = false; // older bytes were written over: it starts somewhere in the middle
    std::map<std::string, u64> with;  // (each format's own: its widths and options)
    std::vector<std::map<std::string, u64>> either;  // (more of `with`, where the chip's manual does not settle it: that the program agrees with most is the one)
    std::string bytes;
};

struct ItTrace {
    std::vector<ItRun> runs;
    std::vector<ItMark> marks;
    u64 instructions = 0;
    std::string why;  // nothing could be read of it, and why

    void mark(ItMark::Kind kind, u64 at, u64 to, std::string text, u32 number = 0, u64 pc = 0) { marks.push_back({kind, runs.size(), at, to, number, pc, std::move(text)}); }
};

struct ItFormat {
    const char* id;
    const char* name;
    void (*decode)(const ItRecording& r, const ItImage& image, ItTrace* out);
};
const std::vector<ItFormat>& it_formats();
const ItFormat* it_format(std::string_view id);
void it_decode_mtb(const ItRecording& r, const ItImage& image, ItTrace* out);
void it_decode_etm4(const ItRecording& r, const ItImage& image, ItTrace* out);
void it_decode_etrace(const ItRecording& r, const ItImage& image, ItTrace* out);
ItTrace it_decode(const ItRecording& r, const ItImage& image);

// An option of a recording's (`with`), or what it is where it says nothing.
u64 it_with(const ItRecording& r, std::string_view name, u64 otherwise);
// CoreSight's frames taken apart (16 bytes, several sources' bytes with
// their numbers among them): one source's bytes, and for each the byte of
// the buffer it was at.
std::string it_unframe(std::string_view framed, u32 id, std::vector<u32>* at);

// ---------------------------------------------------------------- as a file

// blit's own file of a recording: a line "blit instruction trace 1", lines
// "name value", an empty line, then the buffer's bytes.
std::string it_write(const ItRecording& r);
bool it_read(std::string_view file, ItRecording* out, std::string* why);
bool looks_like_itrace(std::string_view head);

// ---------------------------------------------------------------- as it is shown

// A line of source run, or a mark; `depth`: calls inside calls, from the
// outermost known when it ran.
struct ItStep {
    u64 pc = 0;
    u64 at = 0;       // instructions run before it
    u32 count = 0;    // of this line, one after the other
    u32 depth = 0;
    u32 function = 0, path = 0;  // (of ItSteps::names; 0: not known)
    u32 line = 0;
    i64 mark = -1;    // (one of ItTrace::marks, and no line)
    bool enters = false;  // (the first of a function's: called, or come back to)
};
// A function on the timeline, from its call to its return, in instructions
// run before it. One that was interrupted for another thread is in pieces.
struct ItSpan {
    u64 from = 0, to = 0;
    u32 function = 0, path = 0, line = 0;  // (the first line of it that was run)
};
struct ItSteps {
    std::vector<std::string> names{""};
    std::vector<ItStep> steps;
    std::vector<ItSpan> spans;
    u64 instructions = 0;
};
ItSteps it_steps(const ItTrace& t, const ItImage& image, const AddrSource& source);

// The functions as spans, calls inside calls, along the instructions run
// (a trace has no clock: 1 is an instruction).
void it_timeline(const ItTrace& t, const ItSteps& s, TraceIndex* out, TraceAbout* about);
// The unit of its times, for TraceAbout.
inline constexpr const char* kInstructions = "instructions";
// The lines run, and in the files it ran in, the lines with code that did
// not (from the program's line table).
struct ItCovered {
    std::string path;
    std::vector<u32> hit, missed;  // from 1, in order
};
std::vector<ItCovered> it_coverage(const ItSteps& s, const AddrSource& source, const ItImage& image);
// "12,345 instructions in 31 functions, 2 places lost"
std::string it_hex(u64 v);  // "0x20400128"
std::string it_summary(const ItTrace& t, const ItSteps& s);
std::string it_mark_words(const ItMark& m, const ItRecording& r);

// The lines in the order they ran, as text (itracelist.cpp): a function's
// name where it is called or come back to, its lines under it, further in
// the deeper it was called, and each mark where it is. What a loop repeats
// is told once, with how often.
struct ItList {
    std::string text;
    std::vector<u32> off;    // from off[i] on, style[i]: 3 the accent, 4 quieter, 5 a place lost
    std::vector<u8> style;
    std::vector<i64> steps;  // each row's of ItSteps::steps (-1: none)
    std::vector<u32> lost;   // the rows that say a place was lost
};
// `source`: a line of a file, "" when it can't be read; `head`: said above.
ItList it_list(const ItRecording& r, const ItTrace& t, const ItSteps& s, const std::function<std::string(u32 path, u32 line)>& source, const std::vector<std::string>& head);

// A recording's file as a trace for the Trace tab: its program read, the
// buffer decoded.
bool read_itrace(std::string_view file, TraceIndex* out, TraceAbout* about, std::string* why, std::stop_token stop = {});

}  // namespace blit
