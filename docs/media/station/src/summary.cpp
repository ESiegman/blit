#include "summary.hpp"

#include <algorithm>

Summary summarize(std::span<const Reading> day) {
    Summary s;
    if (day.empty()) return s;
    s.lowest = s.highest = day.front().celsius;
    s.dew = dew_point(day.front());
    double total = 0;
    for (const Reading& r : day) {
        s.lowest = std::min(s.lowest, r.celsius);
        s.highest = std::max(s.highest, r.celsius);
        s.dew = std::max(s.dew, dew_point(r));
        total += r.celsius;
    }
    s.mean = total / day.size();
    return s;
}
