#pragma once
// When a card is to be asked again: FSRS-6, the published "free spaced
// repetition scheduler" (github.com/open-spaced-repetition), with its
// default weights, its steps for a card being learned (a minute, ten
// minutes) or learned again (ten minutes), and no random days added. What
// is kept of a card is how long it is remembered (the days until it is
// with a chance of 90%: its stability) and how hard it is (1 to 10).
// Pure functions; tests/cardschedule_test.cpp has the examples of the
// method's own program.
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

// A time by the clock on the wall, in seconds from the start of 1970 there:
// a day is what the user sees as one, wherever and in whatever season.
using CardTime = i64;
constexpr CardTime kCardDay = 86400;
// The day a time is in, as a number.
constexpr i64 card_day_of(CardTime t) { return t >= 0 ? t / kCardDay : (t - kCardDay + 1) / kCardDay; }
CardTime card_now();
std::string card_time_text(CardTime t);              // "2026-12-24 09:15:03"
bool card_time_read(std::string_view s, CardTime* t);  // (false: it is no time)

enum class CardGrade : u8 { kAgain = 1, kHard, kGood, kEasy };
const char* card_grade_name(CardGrade g);  // "again", "hard", "good", "easy"

struct CardState {
    enum Step : u8 { kNew, kLearning, kReview, kRelearning };
    Step step = kNew;
    u8 nth = 0;  // which of its steps a card being learned is at
    double stability = 0, difficulty = 0;
    CardTime last = 0, due = 0;
    bool learning() const { return step == kLearning || step == kRelearning; }
};
// A card after a review at `now`.
CardState card_graded(const CardState& was, CardGrade grade, CardTime now);
// The chance it is still remembered at `now` (1: just seen).
double card_remembered(const CardState& c, CardTime now);
// How long until it is due, as a grade's key says it: "10 min", "3 days", "4 months".
std::string card_wait_text(CardTime wait);

}  // namespace blit
