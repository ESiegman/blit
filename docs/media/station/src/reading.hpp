#pragma once
#include <optional>
#include <string_view>

// What the board sends once a second.
struct Reading {
    double celsius = 0;
    double humidity = 0;  // percent
    int light = 0;        // lux
};

// A line such as "temp:21.5 hum:41.0 light:310", or nothing if it is not one.
std::optional<Reading> parse(std::string_view line);

// The temperature at which this air's water starts to condense.
double dew_point(const Reading& reading);
