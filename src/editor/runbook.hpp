#pragma once
// A runbook: a Markdown checklist worked through a step at a time. What is
// done is a run of it, a note of its own copied from the runbook with its
// boxes empty, and all that is known of the run is in that note: a step's
// box, and under the step a line for each time it was tried. So a run
// stopped anywhere, by whatever, goes on from its first empty box. Pure:
// text in, text out (apprunbook.cpp runs, asks and saves).
//
//     ---
//     runbook: Deploy.md
//     started: 2026-12-24 18:30
//     by: Eren
//     ---
//     - [x] Stop the service
//       ```sh
//       systemctl stop api
//       ```
//       - done 2026-12-24 18:32 (3 s) by Eren
//     - [ ] Look at the dashboard
//       - failed 2026-12-24 18:35 by Eren: two hosts still red
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct RunbookRecord {
    enum Kind : u8 { kBegun, kDone, kFailed, kSkipped } kind = kDone;
    std::string when;  // "2026-12-24 18:32"
    std::string took;  // "3 s", "" not said
    std::string who;
    std::string said;  // what came out, or why: in one line, Markdown
    u32 line = 0;
};

struct RunbookStep {
    std::string text;
    u32 line = 0, end = 0;  // its lines and those under it, up to the next step or heading: [line, end)
    u32 own = 0;            // the line after those that are the item's own: where a line about it goes
    u32 indent = 0, mark = 0;  // (the columns before its bullet; the byte between its brackets)
    u32 number = 0;         // which step it is, from 1 (0: a heading over others)
    bool ticked = false;
    bool group = false;     // its steps are those under it, and it is done once they are
    std::vector<RunbookRecord> records;
    std::vector<std::pair<u32, u32>> cells;  // the code in it that can be run, by its lines
    // Begun, and nothing says how it ended.
    bool begun() const { return !ticked && !records.empty() && records.back().kind == RunbookRecord::kBegun; }
};

struct Runbook {
    static constexpr size_t kNone = ~size_t{0};
    std::string of, started, finished;  // a run's: its runbook's file, when ("" it is no run)
    std::vector<RunbookStep> steps;     // (in order, the groups among them)
    u32 count = 0, done = 0, skipped = 0;
    bool run() const { return !started.empty(); }
    size_t next() const;                // the first that is still to be done (kNone: none is)
    const RunbookStep* step(size_t k) const { return k < steps.size() ? &steps[k] : nullptr; }
};
Runbook runbook_read(std::string_view text);

// A run begun: the runbook's text with its boxes, records and saved outputs
// cleared, and in its front matter what it is a run of, since when, by whom.
std::string runbook_begin(std::string_view text, std::string_view of, std::string_view when, std::string_view who);

// A run with a record put under a step (in place of one that only says it
// was begun); done or skipped ticks it, and what it was the last of. The run
// is finished with its last step, and not any more if there is one again.
std::string runbook_put(std::string_view text, size_t step, const RunbookRecord& r);

// "Deploy.md", at "2026-12-24 18:30": the run's file, "Deploy run
// 2026-12-24 18.30.md"; and whether a file's name is one of a run of it.
std::string runbook_file(std::string_view runbook, std::string_view when);
bool runbook_file_of(std::string_view name, std::string_view runbook);

// The last thing a program said, for a record: its last line with anything
// in it, as code ("" none).
std::string runbook_said(std::string_view output);

}  // namespace blit
