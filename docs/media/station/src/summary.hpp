#pragma once
#include <span>

#include "reading.hpp"

struct Summary {
    double lowest = 0, highest = 0, mean = 0;
    double dew = 0;  // the highest dew point
};

Summary summarize(std::span<const Reading> day);
