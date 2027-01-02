#pragma once
// Clock-domain and reset crossings read from a design's sources alone, in
// any language rtlmodel.hpp has a reader for: no synthesis, no simulator,
// no vendor's tool. The design is put together from its tops down, each
// instance's ports the signals it is given; each register then has the
// clock its process runs on, wherever in the design that comes from, and
// what it is fed is followed back through logic to the registers it comes
// from. A crossing is a register fed from another clock's. It is safe as:
//   - flip-flops in a row (two registers, or one shifted), the first fed
//     straight and read by the next alone: for one bit, or for a bus that
//     is Gray-coded (by its name, or made as b ^ (b >> 1));
//   - a value taken in under an enable that comes through such flip-flops
//     from the same clock (a handshake, a mux that holds it);
//   - a memory written on one clock and read on the other, where something
//     is synchronized to say what has been written (a FIFO's pointers).
// The rest is a problem, as are an asynchronous reset let go on another
// clock than its registers', one input let go into clocks that have
// nothing to do with each other, and a register fed from one that an
// asynchronous reset of its own can change between clock edges.
//
// Two clocks are related (nothing crosses between them) where both come
// from one: divided, gated or inverted from it, or from the same instance
// of a module the design has no source of (a PLL). Where something cannot
// be told (such a module's outputs, a signal nothing drives), nothing is
// said of it. cdc.hpp says the same of the design as yosys elaborates it.
#include <functional>
#include <map>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

#include "hdlindex.hpp"
#include "rtlmodel.hpp"

namespace blit {

struct CdcSourceFile {
    std::string path;  // as the index names it
    std::shared_ptr<const RtlFile> rtl;
};

// Whether a bus that crosses changes one bit at a time, for both registers'
// own names and for how the first is made, b ^ (b >> 1), asked only where
// neither name says it. What Problems and both reports (cdc.hpp) go by.
enum class CdcGray : u8 { kNo, kNamed, kMade };
CdcGray cdc_gray(const std::string& from, const std::string& to, const std::function<bool()>& made);

struct CdcFound {
    bool reset = false;    // a reset let go into a clock; else a register fed from another
    bool flagged = false;  // (else recognized as safe)
    CdcGray gray = CdcGray::kNo;
    std::string from, to;  // MODULE.SIGNAL each, as a waiver names them (accepted.hpp); a reset's `to`: the clock
    std::string from_clock, to_clock;
    std::string what;      // why it is safe, or is not, in a few words
    std::string message;   // (flagged) as Problems says it
    HdlPlace at;           // where the receiving register is given it
};

// What is said beside a signal's declaration: "8 bits" and "clk_a" (either
// empty where it cannot be told). A clock's domain is "clock", and an
// asynchronous reset's "async reset", with where it comes from.
struct CdcSignal {
    std::string width, domain;
};

struct CdcSources {
    std::vector<CdcFound> found;  // the flagged first, by file and line; each once, however many instances
    std::map<std::string, std::map<std::string, CdcSignal>> signals;  // by module and name
    // Each module's parameters' values, once for every different set of them
    // its instances have; and the packages' constants'.
    std::map<std::string, std::vector<std::map<std::string, u64>>> params;
    std::map<std::string, u64> constants;
    std::vector<std::string> clocks;  // that registers run on, by name
    bool cut = false;  // more instances than are looked at: the rest of the design is not in it
};

// A clock of the design under `top`: one its registers run on, however many
// names it has on its way to them, with where it comes from.
struct CdcClock {
    std::string name;            // from the top down: "clk", "u_div.clk_out"
    std::string module, signal;  // the module that declares it, its name there
    HdlPlace at;                 // where
    enum From : u8 {
        kPort,     // an input of the top
        kDivided,  // a register's output
        kLogic,    // gates (a gated clock, a mux of several)
        kBox,      // an instance the design has no source of (a PLL, a clock buffer, an oscillator)
        kNowhere,  // nothing drives it
    } from = kPort;
    std::vector<std::string> of;  // what it is made from: the clock of that register, the signals of those gates, the inputs the instance is given
    std::string box, box_module;  // (kBox) the instance, its module
    std::vector<std::string> also;  // its other names, along the way (from the top down)
    size_t registers = 0;         // how many registers run on it
};
std::vector<CdcClock> cdc_clocks(const HdlIndex& ix, const std::vector<CdcSourceFile>& files, const std::string& top, std::stop_token stop = {});

CdcSources cdc_sources(const HdlIndex& ix, const std::vector<CdcSourceFile>& files, std::stop_token stop = {});

}  // namespace blit
