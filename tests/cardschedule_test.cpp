// When a card is asked again (cardschedule.hpp): the examples of the
// published method's own program (py-fsrs 6.3.4, tests/test_basic.py), and
// more grades, late reviews among them, as that program answers them.
#include "cardschedule.hpp"

#include <cstdio>
#include <string>
#include <vector>

using namespace blit;

namespace {

int failures = 0;
void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failures;
    std::printf("FAILED %s\n  got:  %s\n  want: %s\n", what, got.c_str(), want.c_str());
}

CardTime at(const char* s) {
    CardTime t = 0;
    check("a time", card_time_read(s, &t) ? "read" : s, "read");
    return t;
}

// Graded ("3": good) each time it is due, or so many days late: the waits.
std::string waits(const char* grades, const std::vector<int>& late, CardState* c) {
    std::string out;
    CardTime t = at("2022-11-29 12:30:00");
    for (size_t i = 0; grades[i]; ++i) {
        t += (i < late.size() ? late[i] : 0) * kCardDay;
        *c = card_graded(*c, static_cast<CardGrade>(grades[i] - '0'), t);
        const CardTime wait = c->due - t;
        out += (out.empty() ? "" : " ") + (wait >= kCardDay ? std::to_string(wait / kCardDay) + "d" : std::to_string(wait) + "s");
        t = c->due;
    }
    return out;
}
std::string memory(const CardState& c) {
    char out[64] = "";
    std::snprintf(out, sizeof out, "%.6f %.6f", c.stability, c.difficulty);
    return out;
}

void published() {
    CardState c;
    check("test_review_card (0 days there: its minutes here)", waits("3333331133333", {}, &c), "600s 2d 11d 46d 163d 498d 600s 600s 2d 4d 7d 12d 21d");
    // test_memo_state: again, then good after 0, 1, 3, 8 and 21 days.
    c = {};
    CardTime t = at("2022-11-29 12:30:00");
    const char* const grades = "133333";
    const int days[] = {0, 0, 1, 3, 8, 21};
    for (int i = 0; i < 6; ++i) c = card_graded(c, static_cast<CardGrade>(grades[i] - '0'), t += days[i] * kCardDay);
    char got[64] = "";
    std::snprintf(got, sizeof got, "%.4f %.4f", c.stability, c.difficulty);
    check("test_memo_state (53.62691, 6.3574867)", got, "53.6269 6.3575");
    c = {};
    for (int i = 0; i < 10; ++i) c = card_graded(c, CardGrade::kEasy, t);
    check("test_repeated_correct_reviews", c.difficulty == 1.0 ? "1" : memory(c), "1");
    c = {};
    check("test_hard_learning_steps", waits("2", {}, &c), "330s");
    c = {};
    check("test_again_learning_steps", waits("1", {}, &c), "60s");
    c = {};
    const std::string easy = waits("4", {}, &c);
    check("test_easy_learning_steps", easy + (c.step == CardState::kReview ? " review" : ""), "8d review");
    c = {};
    check("test_retrievability: new", card_remembered(c, t) == 0 ? "0" : "not 0", "0");
}

void as_its_program() {
    CardState c;
    check("mixed", waits("3343211323", {0, 0, 3, 0, 10, 0, 0, 1, 0, 40}, &c), "600s 2d 32d 129d 325d 600s 600s 3d 4d 13d");
    check("mixed: its memory", memory(c), "12.882666 9.518963");
    c = {};
    check("hard, late", waits("2222433", {0, 0, 0, 5, 0, 0, 100}, &c), "330s 330s 330s 330s 7d 15d 61d");
    check("hard: its memory", memory(c), "61.195102 8.010385");
    c = {};
    check("easy, forgotten", waits("14313", {0, 0, 0, 30, 0}, &c), "60s 1d 3d 600s 1d");
    check("forgotten: its memory", memory(c), "1.055831 8.391054");
}

void times() {
    check("there and back", card_time_text(at("2026-12-24 09:15:03")) + "|" + card_time_text(at("2024-02-29 23:59:59")) + "|" + card_time_text(at("1969-12-31 00:00:01")), "2026-12-24 09:15:03|2024-02-29 23:59:59|1969-12-31 00:00:01");
    CardTime t = 0;
    for (const char* s : {"2026-02-30 09:15:03", "2026-12-24 24:00:00", "2026-12-24T09:15:03", "2026-12-24", ""}) check("no time", card_time_read(s, &t) ? s : "", "");
    // A day is the calendar's: asked at 11 in the evening and due in one, it is due all of the next.
    CardState c;
    c = card_graded(c, CardGrade::kGood, at("2026-12-24 23:00:00"));
    c = card_graded(c, CardGrade::kGood, at("2026-12-24 23:10:00"));
    check("a day", std::to_string(card_day_of(c.due) - card_day_of(c.last)), "2");
    check("remembered the same day", card_remembered(c, at("2026-12-24 23:50:00")) == 1.0 ? "1" : "", "1");
    check("a clock put back", card_remembered(c, at("2026-12-20 08:00:00")) == 1.0 ? "1" : "", "1");
    std::string said;
    for (const i64 w : {i64{60}, i64{330}, i64{600}, i64{7200}, kCardDay, 12 * kCardDay, 163 * kCardDay, 498 * kCardDay, 1000 * kCardDay}) said += card_wait_text(w) + ", ";
    check("waits in words", said, "1 min, 6 min, 10 min, 2 hours, 1 day, 12 days, 5 months, 16 months, 2.7 years, ");
}

}  // namespace

int main() {
    published();
    as_its_program();
    times();
    if (failures == 0) std::printf("cardschedule: ok\n");
    return failures != 0;
}
