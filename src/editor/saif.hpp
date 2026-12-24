#pragma once
// SAIF (Switching Activity Interchange Format, IEEE 1801's annex): how long
// each net of a simulated design was 0, 1, x and z, and how often it
// changed, which a power tool reads in place of a guess. Written from a
// dump's lanes over a stretch of its time, and one a simulator wrote read
// for the instances in it. Knows no window and no tool.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct Wave;

// An instance of a simulated design: its path as the SAIF file writes it
// ("tb/dut"), and its nets' names (a bus's once, without a bit).
struct SaifScope {
    std::string path;
    std::vector<std::string> nets;
};

struct SaifAsk {
    u64 from = 0, to = 0;  // the stretch of the dump's time
    // Names with characters other than letters, digits and _$[]. left out:
    // for a reader that stops at one (OpenSTA's).
    bool plain_names = false;
};

struct SaifText {
    std::string text;
    u64 nets = 0;      // (each bit of a bus one)
    u64 left_out = 0;  // nets left out for their names
    std::vector<SaifScope> scopes;
};

// False, and why: nothing in the dump over that stretch.
bool saif_write(const Wave& w, const SaifAsk& ask, SaifText* out, std::string* why);

// The instances of a SAIF file.
std::vector<SaifScope> saif_scopes(std::string_view text);

}  // namespace blit
