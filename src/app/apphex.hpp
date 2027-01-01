#pragma once
// A tab that lists a struct's fields over bytes (App's: apphex.cpp,
// apppipe.cpp): what it is a list of, for its byte order to be swapped there.
#include <string>

#include "common.hpp"
#include "hexrows.hpp"

namespace blit {

struct StructTab {
    u64 hex = 0;  // the hex view whose bytes they are (0: a selection's own, below)
    StructLayout layout;
    std::string bytes;
};

}  // namespace blit
