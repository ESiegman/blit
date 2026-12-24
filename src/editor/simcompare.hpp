#pragma once
// The same program on a simulator and on its board, compared: what each had
// in its registers and what its interrupts were at the points looked at
// (simcomparerun.hpp runs them), a record a side, and where the two differ.
// A record is a text file, so one of the board is compared with later runs
// of the simulator, the board put away. What is known to differ always is
// left out by name (compare_left_out), a register, a field of one or an
// interrupt. Knows no window, no simulator and no board: records in, text out.
//
//   .blit/simcompare.json:
//   { "simulator": "qemu", "board": "probe",
//     "points": ["main", "app.c:42", "UART0_Handler x3"],
//     "registers": ["core", "interrupts", "UART0", "TIM2.CR1", "MODE@0x40020000"],
//     "leave_out": ["TIM2.CNT", "RCC.CR.HSIRDY", "core.r3 at main"] }
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "chipviews.hpp"
#include "common.hpp"

namespace blit {

struct Svd;

// ---- what is compared

struct CompareConfig {
    // A side: "qemu", "qemu:MACHINE", "renode", "renode:FILE" (a .repl or
    // .resc), "probe" (the run configuration's board), "gdb:HOST:PORT" (a
    // server that runs), or a record's file. "": the first simulator that can.
    std::string simulator, board = "probe";
    std::string board_name;  // "board_config": the run configuration's name ("": the chosen one)
    std::string reset;       // the server's command that starts the board's program anew, halted ("-": none, as it runs)
    std::vector<std::string> points;     // (none: the debugger's breakpoints)
    std::vector<std::string> registers;  // (none: all that are safe to read)
    std::vector<std::string> leave_out;
    std::vector<std::string> devicetree;
    std::string program, svd;
    u32 within_ms = 10000;   // how long it may take from one point to the next
};
bool compare_config_read(std::string_view json, CompareConfig* out, std::string* why);
std::string compare_config_text(const CompareConfig& c);

// "UART0_Handler x3": a point, and how many of its arrivals are looked at.
struct ComparePointSaid {
    std::string name;
    u32 times = 1;
};
ComparePointSaid compare_point_said(std::string_view text);

// ---- a side's record

struct CompareValue {
    enum Kind : u8 { kCore, kInterrupt, kRegister } kind = kCore;
    std::string name;   // "r3", "UART0", "TIM2.CNT"
    u32 bits = 32;
    bool read = true;   // (false: it could not be)
    u64 value = 0;      // (an interrupt's: compare_interrupt)
    u64 moving = 0;     // the bits that changed while the program stood still
    std::string full() const;  // as it is named to be left out: "core.r3", "interrupt.UART0", "TIM2.CNT"
    bool operator==(const CompareValue&) const = default;
};
constexpr u64 kIrqEnabled = 1, kIrqPending = 2, kIrqActive = 4;
constexpr u64 compare_interrupt(bool enabled, bool pending, bool active, u64 priority) { return (enabled ? kIrqEnabled : 0) | (pending ? kIrqPending : 0) | (active ? kIrqActive : 0) | priority << 8; }

struct CompareStop {
    std::string point;
    u32 nth = 1;            // which of its arrivals
    u64 pc = 0;
    std::string place;      // "app.c:42"
    bool interrupts = false;  // they were read: one that is not among the values is off
    std::vector<CompareValue> values;
    bool operator==(const CompareStop&) const = default;
};
struct CompareRecord {
    std::string title, name;  // "QEMU 11.0.3 (lm3s6965evb)", "QEMU"
    std::string program;      // which it ran: its name and a sum of its bytes
    std::string when;
    std::vector<std::string> notes;
    std::vector<CompareStop> stops;  // as they came
    struct Missed {
        std::string point;
        u32 nth = 1;
        std::string why;
        bool operator==(const Missed&) const = default;
    };
    std::vector<Missed> missed;
    bool operator==(const CompareRecord&) const = default;
};
std::string compare_record_text(const CompareRecord& r);
bool compare_record_read(std::string_view text, CompareRecord* out, std::string* why);

// ---- the two of them

struct CompareRow {
    CompareValue a, b;
    u64 differ = 0;         // the bits that do, and are not left out
    u64 left_out = 0;       // those that do and are
    bool before = false;    // it differed just so at the point before
    std::string words;      // the fields that differ, on each side
};
struct CompareAt {
    std::string point, place;
    u32 nth = 1;
    bool a = false, b = false;  // which came there
    std::string why;            // and why the other did not
    std::vector<CompareRow> rows;
};
struct CompareResult {
    std::string a_title, b_title, a, b, a_program, b_program;
    std::vector<std::string> notes;
    std::vector<CompareAt> at;
    // Peripherals of which one side reads nothing but zeros at every point
    // (a simulator without a model of it): one line, not one a register.
    struct Silent {
        std::string peripheral;
        bool in_a = true;
        size_t registers = 0;  // of its that differ
        bool operator==(const Silent&) const = default;
    };
    std::vector<Silent> silent;
    std::string order;  // where the two came to the points in another order ("": they did not)
    size_t compared = 0, moving = 0, unread = 0, left_out = 0;  // values, each counted once, whatever the points
    size_t differ = 0;  // rows that do (silent peripherals' not among them), all points together
    bool same() const;
};
CompareResult compare_records(const CompareRecord& a, const CompareRecord& b, const std::vector<std::string>& leave_out, const Svd* svd);

// The bits of a value a list leaves out at a point: "TIM2.CNT",
// "RCC.CR.HSIRDY" (a field), "interrupt.UART0.pending", "TIM4.*", each also
// with " at POINT".
u64 compare_left_out(const std::vector<std::string>& leave_out, const CompareValue& v, const std::string& point, const Svd* svd);
// A list without what leaves this value out there; how many went.
size_t compare_put_back(std::vector<std::string>* leave_out, const CompareValue& v, const std::string& point, const Svd* svd);
// Whether a "registers" list has a register, by its peripheral's name and its own.
bool compare_wanted(const std::vector<std::string>& registers, std::string_view peripheral, std::string_view reg);

// The tab's text, and the terminal's. A line's row: {point, its row} (-1: the
// point's own line), {-2, which of `silent`}, {-1, 0} for none. `left`: what is
// left out is listed too; `whole`: the silent peripherals' registers and
// what differs as before, one by one.
struct CompareView {
    bool left = false, whole = false, keys = false;
};
void compare_text(ChipText* out, const CompareResult& r, const CompareView& view);

}  // namespace blit
