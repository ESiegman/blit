#include "reading.hpp"

#include <charconv>
#include <cmath>

namespace {

// The number after "name:", left in *out.
template <typename T>
bool field(std::string_view line, std::string_view name, T* out) {
    const size_t at = line.find(name);
    if (at == std::string_view::npos) return false;
    const char* from = line.data() + at + name.size();
    return std::from_chars(from, line.data() + line.size(), *out).ec == std::errc{};
}

}  // namespace

std::optional<Reading> parse(std::string_view line) {
    Reading r;
    if (!field(line, "temp:", &r.celsius)) return std::nullopt;
    if (!field(line, "hum:", &r.humidity)) return std::nullopt;
    if (!field(line, "light:", &r.light)) return std::nullopt;
    return r;
}

// Magnus's formula, good to 0.35 C between -45 and 60 C.
double dew_point(const Reading& reading) {
    const double a = 17.62, b = 243.12;
    const double gamma = std::log(reading.humidity / 100) + a * reading.celsius / (b + reading.celsius);
    return b * gamma / (a - gamma);
}
