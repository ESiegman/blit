#pragma once
// A batch job's row in the Build tab's Jobs section: its number, its state,
// its name and the node it runs on (for several in one row, how many are in
// each state), each in a column of its own, and what the keys do there. (appslurm.cpp has the jobs; builds.cpp the tab.)
#include <string>
#include <vector>

#include "look.hpp"
#include "textbox.hpp"

namespace blit {

struct BuildJobRow {
    std::string key;  // what tells it from every other, as long as blit runs
    std::string id, state, name;
    std::string counts;    // several jobs in one row: "2 R 8 PD" ("": one job)
    std::string node;      // where it runs: "n4", "n1 +3"; "": it does not run
    std::string on;        // the machine its queue is on, where that is not the Build tab's folder's
    bool bad = false;      // it ended otherwise than well
    bool running = false;
    bool live = true;      // still in the queue
};
// What is asked of a row: its log opened, it cancelled, its node opened, or which of these chosen from a list.
enum class JobAsk : u8 { kLog, kCancel, kNode, kMenu };

// The heading a row is under: "Jobs", "Jobs on box".
std::string job_heading(const BuildJobRow& j);
// Row `i` of `all` drawn on the box's line `y` (from column 2); what it says there, as it fitted.
std::string job_row_draw(TextBox& box, Font& font, u32 y, const std::vector<BuildJobRow>& all, size_t i);
std::string job_row_text(const BuildJobRow& j);  // (the tests')
// The keys that do something for it, in words that fit in `cols` columns with
// the first on a line of its own.
std::vector<Hint> job_row_keys(const BuildJobRow& j, u32 cols, Font& font);

}  // namespace blit
