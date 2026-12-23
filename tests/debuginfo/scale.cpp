#include "shapes.hpp"

static int factor = 3;
int table[64] = {1};

int scale(int by, const shop::Point& at) {
    const int wide = by * factor + at.x;
    table[by & 63] = wide;
    return shop::larger(wide, static_cast<int>(at.y));
}
