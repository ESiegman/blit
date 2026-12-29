#include <print>
#include <vector>

#include "summary.hpp"

int main() {
    const char* lines[] = {
        "temp:18.2 hum:61.0 light:120",
        "temp:21.5 hum:52.5 light:310",
        "temp:24.1 hum:44.0 light:560",
        "temp:19.7 hum:58.0 light:80",
    };
    std::vector<Reading> day;
    for (const char* line : lines)
        if (const auto reading = parse(line)) day.push_back(*reading);

    const Summary s = summarize(day);
    std::println("{} readings", day.size());
    std::println("low {:.1f}  high {:.1f}  mean {:.1f}", s.lowest, s.highest, s.mean);
}
