#pragma once
// Interrupt latency (docs/hdl.md, "Interrupt latency"): in a simulation's
// dump, the cycles from each interrupt's request to its handler's first
// instruction, and in those cycles how long each bus was waited for, and
// who else was asking for one meanwhile; over many runs, how the latencies
// are spread, and which were the longest.
//
// A project's .blit/interrupts.json says which signal asks for each
// interrupt and which function handles it:
//
//   { "interrupts": [ { "name": "timer", "request": "tb.irq_timer",
//                       "handler": "timer_isr", "most": 40 } ],
//     "buses": [ { "name": "cpu", "request": "cpu_req", "done": "cpu_gnt" },
//                { "name": "dma", "request": "dma_req", "done": "dma_gnt", "other": true } ],
//     "core": { "clock": "tb.clk", "retired": "wb_valid", "pc": "wb_pc" },
//     "runs": "build/runs" }
//
// All but "interrupts" may be left out: the core is found by the signals
// that cores have by convention (coretrace.hpp), the buses by their
// handshakes (kBuses, irqlatency.cpp: a row each), and a dump chosen. An
// "other" bus is not the core's: nothing waits for it here, but it may be
// what the core's waited beside.
// Knows no window, core or bus outside that table.
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "coretrace.hpp"
#include "wave.hpp"

namespace blit {

struct IrqSpec {
    struct Interrupt {
        std::string name, request;
        std::string handler;  // a function, or an address ("": where the core says it enters one)
        u64 most = 0;         // more cycles than this are too many (0: not said)
        u32 line = 0;
    };
    struct Bus {
        std::string name, request, done;
        bool other = false;  // not the core's: it only asks beside it
    };
    std::vector<Interrupt> interrupts;
    std::vector<Bus> buses;
    InsnWatchText core;  // (retired empty: found by its signals)
    std::string runs;    // a folder of dumps, or a dump, from the project
};
inline constexpr std::string_view kIrqFile = ".blit/interrupts.json";
bool irq_spec_read(const std::string& text, IrqSpec* out, std::string* why);
// One to begin with: the requests a dump has by their names, and the
// program's functions that look like their handlers.
std::string irq_spec_guess(const Wave* w, const std::vector<std::string>& functions);

// What a program says (null members: there is none).
struct IrqProgram {
    std::function<bool(const std::string& name, u64* addr)> address;
    std::function<std::string(u64 addr)> function;  // "memcpy+0x10"
};

struct IrqWait {
    u64 cycles = 0;    // the bus was asked for and had not answered
    u64 others = 0;    // of those, how many while another bus asked too
    u32 beside = 0;    // (which that was, the most often)
    bool operator==(const IrqWait&) const = default;
};
struct IrqHit {
    u32 run = 0;
    u32 interrupt = 0;         // IrqSpec::interrupts'
    u64 at = 0, first = 0;     // the dump's times: the request, the handler's first instruction
    u64 cycles = 0;
    u64 taken = 0;             // the cycles until the core entered any handler (0: it does not say, or that is the handler)
    u64 last = 0;              // and until the interrupted code's last instruction (0: none more ended; where the core says when it enters one)
    std::string during;        // what was interrupted
    std::vector<IrqWait> waits;  // each bus's (IrqRun::buses)
};
struct IrqRun {
    std::string path;
    std::string why;    // it could not be measured
    std::string clock, core;
    std::vector<std::string> buses;
    std::vector<IrqHit> hits;
    std::vector<u64> requests, unserved;  // each interrupt's: how often it was asked for; never handled before the run ended
    u64 cycles = 0;
};
// One dump measured (its lock held, shared); stop: asked now and then.
IrqRun irq_measure(const Wave& w, const IrqSpec& spec, const IrqProgram& program, const std::function<bool()>& stop = {});

// The runs together, an interrupt at a time.
struct IrqSpread {
    u64 count = 0, least = 0, median = 0, most = 0, p99 = 0, over = 0;  // (over: IrqSpec::Interrupt::most)
    double mean = 0;
};
IrqSpread irq_spread(std::vector<u64> cycles, u64 most);
struct IrqBus {
    std::string name;
    u64 waited = 0;           // how many of the interrupts waited for it
    u64 cycles = 0, worst = 0;  // in all, and the most in one
    u64 others = 0;           // of `cycles`, while another bus asked too
    std::map<std::string, u64> beside;  // by which that was
};
struct IrqTotal {
    IrqSpread all, quiet, waited, contended;  // no bus waited for; waited for; and while another asked too
    std::vector<std::pair<std::pair<u64, u64>, u64>> bars;  // (from, to), how many
    std::vector<IrqBus> buses;            // the most waited for first
    std::vector<const IrqHit*> longest;   // the slowest first
    u64 requests = 0, unserved = 0, runs = 0;
};
IrqTotal irq_total(const std::vector<IrqRun>& runs, u32 interrupt, u64 most, size_t longest = 10);

}  // namespace blit
