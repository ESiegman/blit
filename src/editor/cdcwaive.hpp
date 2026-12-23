#pragma once
// The clock-domain problems a project accepts, each with its reason
// (.blit/cdc-waivers.txt, a line each, so they are read and reviewed as
// the sources are):
//
//   crossing cfg.mode_a -> filter.mode_b: written once, before clk_b runs
//   reset top.rst_n in clk_b: the board's supervisor releases it in step
//
// Names are MODULE.SIGNAL, as the problem says them, not lines, so that a
// waiver holds while the source around it changes; a * in one stands for
// any run of characters. A line with no reason waives nothing.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct CdcWaiver {
    bool reset = false;  // (a reset's: `from` the reset, `to` the clock)
    std::string from, to, reason;
    u32 line = 0;        // from 1
};

struct CdcWaivers {
    std::vector<CdcWaiver> list;
    // Lines that are none, each its number (from 1) and why.
    std::vector<std::pair<u32, std::string>> wrong;

    // The waiver for a problem (null: none), its index in `list`.
    const CdcWaiver* find(bool reset, std::string_view from, std::string_view to) const;
};

CdcWaivers cdc_waivers(std::string_view text);

// The file's text with one added (begun with what it is, where it was empty).
std::string cdc_waiver_added(std::string_view text, const CdcWaiver& w);

}  // namespace blit
