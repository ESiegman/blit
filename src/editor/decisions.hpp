#pragma once
// A project's decision records (docs/adr/0007-use-dma.md): which one a text
// names (ADR-7), which one a file is, and what a record says of itself, its
// title and its state, in any of the usual ways to write one: a "Status"
// heading with the state under it (Nygard's), a "Status: accepted" line, or
// status: in its front matter (MADR's). Pure functions.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// The folders of a project they are kept in, looked in in this order.
inline constexpr const char* kDecisionFolders[] = {"docs/adr", "doc/adr", "adr", "docs/decisions", "docs/architecture/decisions", "decisions"};

// Every decision a line names ("ADR-7", "ADR 0007", "adr_7"), in order; and
// the one named at or around a byte of it (npos: the first), -1 none.
std::vector<int> decisions_named(std::string_view line);
int decision_named(std::string_view line, size_t col);
// The number a record's file has in its name (0007-use-dma.md, adr-7.md):
// -1 it is no record, a template among them.
int decision_number(std::string_view file);

struct Decision {
    enum State : u8 {
        kUnknown,  // it does not say
        kOpen,     // proposed, a draft: still to be decided
        kHolds,    // accepted
        kGone,     // rejected, deprecated, superseded
    };
    int number = -1;
    std::string title;   // its heading, its number left out
    std::string status;  // as written, links as their text: "Accepted", "Superseded by ADR-9"
    State state = kUnknown;
    u32 line = 0;        // the line that says it (from 0; none: the first)
};
Decision decision_read(std::string_view text, int number);
Decision::State decision_state(std::string_view status);

}  // namespace blit
