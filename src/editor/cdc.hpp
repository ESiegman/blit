#pragma once
// Clock and reset domains, and the crossings between them (the research
// notes' A8, after Cummings's synchronizer catalogue, SNUG 2008), from the
// design as yosys elaborates and flattens it (netlist.hpp): each flip-flop
// with its clock and its asynchronous reset; each flip-flop whose D input
// is reached, through logic, from one clocked by another clock, a crossing;
// and the synchronizer recognized at it, if any:
//   - two (or more) flip-flops in a row in the receiving domain, the first
//     fed straight from the other domain and feeding only the second (one
//     bit; a bus that way only if Gray-coded, as cdcsource.hpp tells it);
//   - a bus taken in under an enable that comes through such a synchronizer
//     (a handshake, or a mux that holds it);
// else flagged. Resets: each asynchronous reset, the domains that use it,
// and whether its release is synchronized there (a reset synchronizer:
// flip-flops reset by it, fed a constant, whose output resets the rest).
// From source, before synthesis; Vivado's report_cdc says the same after.
// What the project accepts (accepted.hpp) is looked up in one way for this
// report, the sources' own and Problems: cdc_accepted_by.
#include <string>
#include <utility>
#include <vector>

#include "accepted.hpp"
#include "cdcsource.hpp"
#include "common.hpp"
#include "netlist.hpp"

namespace blit {

// A problem by the names an entry may have it under: MODULE.SIGNAL from and
// to (a reset's `to`: the clock). Several where a flattened design's net has
// several and which one the sources call it by is not known.
using CdcNames = std::vector<std::pair<std::string, std::string>>;
AcceptedFinding cdc_finding(bool reset, const std::string& from, const std::string& to);
// The entry it is accepted by (null: none).
const Accepted* cdc_accepted_by(const AcceptedStore& store, bool reset, const CdcNames& names);

struct CdcDomain {
    std::string clock;  // its clock net's name
    u32 flops = 0;      // flip-flops (bits)
    std::vector<std::string> registers;  // their names, a few
};

struct CdcCrossing {
    std::string from_domain, to_domain;
    std::string from_reg, to_reg;  // the source register, the first register in the receiving domain
    u32 bits = 0;
    enum Kind : u8 { kTwoFlop, kGray, kEnable, kNone } kind = kNone;
    u32 stages = 0;      // (kTwoFlop, kGray: the flip-flops in a row)
    bool logic = false;  // logic between the domains (before the first flip-flop)
    std::string what;    // in words
    std::string file;    // the receiving register's place
    u32 line = 0;
    std::vector<CdcNames> problems;  // (kNone) what is to be accepted for it to be: one, or one for each field of a struct
};

struct CdcReset {
    std::string net;
    std::vector<std::string> domains;  // that use it asynchronously
    std::vector<std::string> synced;   // (of those) where its release goes through a reset synchronizer
    std::string what;
    bool flagged = false;
    struct Bare {
        std::string clock;
        std::vector<CdcNames> problems;  // (as a crossing's)
    };
    std::vector<Bare> bare;  // (flagged) the domains it is let go into as it is
};

struct CdcReport {
    std::vector<CdcDomain> domains;
    std::vector<CdcCrossing> crossings;
    std::vector<CdcReset> resets;
    std::string why;
};

// With the design's index and what its sources say (cdc_sources), a register
// goes by its name there and is Gray-coded where they say so; without them,
// by its names in the netlist alone.
CdcReport cdc_report(const Netlist& nl, const HdlIndex* ix = nullptr, const CdcSources* sources = nullptr);
// The entries a problem is accepted by, one for each part of it; none where a part is not.
std::vector<const Accepted*> cdc_accepted_by(const AcceptedStore& store, bool reset, const std::vector<CdcNames>& problems);

}  // namespace blit
