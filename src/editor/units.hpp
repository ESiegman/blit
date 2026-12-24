#pragma once
// Units and what they measure: a unit as it is typed ("mV", "K/W",
// "nV/rtHz", "mil^2") read into its dimension and its size in SI's units, a
// quantity written in the unit that suits it ("4.7 kΩ"), and in words what
// a dimension is ("a voltage"). The scratchpad's (calcpage.hpp).
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// The powers of metre, kilogram, second, ampere, kelvin, mole, candela and
// bit, each in twelfths (so that nV/rtHz, and square and cube roots, have one).
inline constexpr int kUnitPower = 12;
struct UnitDim {
    std::array<i32, 8> power{};
    bool plain() const { return *this == UnitDim{}; }  // (a number with no unit)
    bool operator==(const UnitDim&) const = default;
};
UnitDim unit_times(const UnitDim& a, const UnitDim& b, int by = 1);  // a * b^by
// a^p; none where a power would not be a whole number of twelfths.
std::optional<UnitDim> unit_power(const UnitDim& a, double p);

// A unit as it was written.
struct UnitSaid {
    UnitDim dim;
    double scale = 1;    // one of it, in SI's units
    double offset = 0;   // (°C and °F by themselves: what 0 of it is, in kelvin)
    std::string text;    // as it is shown: "µV", "Ω", "V/µs"
    bool si = true;      // SI's, so another prefix says the same as well (not a mil's, an hour's)
    double value(double shown) const { return shown * scale + offset; }
    double shown(double value) const { return (value - offset) / scale; }
};
// One unit's word ("mV", "ohm", "mil", "mm2"); none if it is not one.
std::optional<UnitSaid> unit_word(std::string_view word);
// The longest unit that starts at `at`: words with * · / between them, each
// with a power (^2, ^-1, ², ³), W/(m*K); `end`: past it. A part with blanks
// before it is one only where `taken` says it is no name of the text's own.
std::optional<UnitSaid> unit_read(std::string_view s, size_t at, size_t* end, bool (*taken)(std::string_view name, const void* of) = nullptr, const void* of = nullptr);

// What suits a value of that dimension: V, Ω, Hz, m², K/W, V/µs, its prefix
// chosen so that it is 1 to 1000 (none for a plain number).
UnitSaid unit_for(const UnitDim& dim, double value);
// The unit of that dimension with no prefix ("V"), for the words of an error.
std::string unit_plain(const UnitDim& dim);
// "a voltage", "a plain number", "a value in K/W".
std::string unit_what(const UnitDim& dim);

// A byte that a name or a unit's word may have in it (UTF-8's too, but not
// × · ÷ − ² ³), and the word that starts at `at`.
std::string_view unit_name_at(std::string_view s, size_t at);

}  // namespace blit
