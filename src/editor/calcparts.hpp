#pragma once
// What the scratchpad (calcpage.hpp) knows of electronics beside units: the
// functions whose formula is too long for a line (a trace's impedance, the
// nearest standard value), and the presets, each a few lines of a page put
// in to be changed. A new one of either is a row.
#include <span>
#include <string>
#include <string_view>

#include "units.hpp"

namespace blit {

struct PartFunction {
    std::string_view name;
    std::string_view args;   // "w h t er", each what it is called
    std::string_view units;  // and measured in: "m m m 1", a 0 after one that may be 0 ("m0")
    std::string_view gives;  // the unit of its answer
    double (*work)(const double* a);  // in SI's units
};
std::span<const PartFunction> part_functions();

// The nearest value of a standard series (e6 to e192: a decade's steps) to a
// value more than 0, by ratio.
double series_nearest(int steps, double value);

struct CalcPreset {
    std::string_view group, name;
    std::string_view text;  // the lines
};
std::span<const CalcPreset> calc_presets();

}  // namespace blit
