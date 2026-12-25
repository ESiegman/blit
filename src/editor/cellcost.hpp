#pragma once
// What running a cell took, as it is said beside it and in a table: its
// time, the memory of its kernel (and of all that started) at most while it
// ran and once it was done, and what of that has changed since it last ran.
// Measured by the kernel's keeper (kernelkeep.hpp). Pure.
#include <string>
#include <vector>

#include "common.hpp"

namespace blit {

struct CellCost {
    double ms = -1;                       // (-1: not known)
    u64 before = 0, most = 0, after = 0;  // bytes, as it began, at most, once done (0: not known)
    i64 peak() const { return static_cast<i64>(most > before ? most - before : 0); }       // what it needed besides what was in use
    i64 kept() const { return before && after ? static_cast<i64>(after) - static_cast<i64>(before) : 0; }  // what it left in use
};
// A cell's last run, and the one before it.
struct CellCosts {
    CellCost now, was;
    void ran(const CellCost& c) { was = now, now = c; }
};

// "1.2 s (was 3.3 s) · +340 MB at its peak · +120 MB kept": what was before
// only where it was another, memory only from 1 MB on. "": not known.
std::string cell_cost_text(const CellCosts& c);

// Memory in use, as it is said: "340 MB".
std::string memory_said(u64 bytes);

// Those of a file's cells as a table's CSV: each one's line, its first line
// of code, its time, memory and what has changed of them.
struct CellCostRow {
    u64 line = 0;  // (from 1)
    std::string cell;
    CellCosts costs;
};
std::string cell_costs_csv(const std::vector<CellCostRow>& rows);

// A cell in a line of a list: its first line that is code.
std::string cell_said(const std::string& code);

// Which of `n` cells one that ran before is now, that was at `at`: the
// nearest to there that is the same (`same`), else the one that is there, if
// it could be (`could`); `n`: none.
template <class Same, class Could>
size_t nearest_cell(size_t n, size_t at, Same same, Could could) {
    size_t best = n;
    for (size_t k = 0; k < n; ++k)
        if (same(k) && (best == n || (k > at ? k - at : at - k) < (best > at ? best - at : at - best))) best = k;
    return best < n ? best : at < n && could(at) ? at : n;
}

}  // namespace blit
