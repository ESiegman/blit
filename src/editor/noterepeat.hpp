#pragma once
// The day a task that repeats is due again: every:week counts from the day
// it was due, after:week from the day it was done. Days of the calendar
// are counted, never hours, so no change of the clocks moves one; and a
// month too short for the day takes its last, with the day meant kept for
// the months after (every:month@31).
#include <string>
#include <string_view>

#include "common.hpp"
#include "notemd.hpp"

namespace blit {

struct NoteNext {
    std::string day;  // "" none (past the year 9999)
    u32 on = 0;       // the day of the month to keep with the rule: `day` is not on it, and the rule does not say it yet (0: nothing to keep)
};
// The next day for a task due on `due` ("": it has none, and is counted
// from today) that is done today: the first of its days after both. The
// ones missed are passed over, not left to be done one by one.
NoteNext note_repeat_next(const NoteRepeat& rule, std::string_view due, std::string_view today);

// A rule in words: "every 2 weeks", "every Mon, Thu", "every month on day
// 31", "3 days after it is done".
std::string note_repeat_text(const NoteRepeat& rule);

}  // namespace blit
