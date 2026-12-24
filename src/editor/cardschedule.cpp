// FSRS-6 (cardschedule.hpp): the formulas and the default weights are the
// method's own, as py-fsrs 6.3.4 has them.
#include "cardschedule.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>

namespace blit {

namespace {

constexpr double kW[] = {0.212,  1.2931, 2.3065, 8.2956, 6.4133, 0.8334, 3.0194, 0.001,  1.8722, 0.1666, 0.796,
                         1.4835, 0.0614, 0.2629, 1.6483, 0.6014, 1.8729, 0.5425, 0.0912, 0.0658, 0.1542};
constexpr double kKept = 0.9;       // the chance a card is still remembered when it is due
constexpr double kLongest = 36500;  // days
constexpr double kLeastStable = 0.001;
constexpr CardTime kMinute = 60;
constexpr CardTime kLearn[] = {kMinute, 10 * kMinute}, kLearnAgain[] = {10 * kMinute};

// (0.9 at a stability's own number of days, by what the decay is.)
const double kFactor = std::pow(0.9, 1 / -kW[20]) - 1;

double number(CardGrade g) { return static_cast<double>(g); }
double hard_at_first(CardGrade g) { return kW[4] - std::exp(kW[5] * (number(g) - 1)) + 1; }
double in_range(double difficulty) { return std::clamp(difficulty, 1.0, 10.0); }

double next_difficulty(double d, CardGrade g) {
    const double by = -(kW[6] * (number(g) - 3));
    return in_range(kW[7] * hard_at_first(CardGrade::kEasy) + (1 - kW[7]) * (d + (10 - d) * by / 9));
}

// Asked again on the same day.
double stable_same_day(double s, CardGrade g) {
    const double by = std::exp(kW[17] * (number(g) - 3 + kW[18])) * std::pow(s, -kW[19]);
    return s * (g == CardGrade::kAgain ? by : std::max(by, 1.0));
}

double stable_next(double d, double s, double remembered, CardGrade g) {
    if (g == CardGrade::kAgain)
        return std::min(kW[11] * std::pow(d, -kW[12]) * (std::pow(s + 1, kW[13]) - 1) * std::exp((1 - remembered) * kW[14]), s / std::exp(kW[17] * kW[18]));
    return s * (1 + std::exp(kW[8]) * (11 - d) * std::pow(s, -kW[9]) * (std::exp((1 - remembered) * kW[10]) - 1) * (g == CardGrade::kHard ? kW[15] : 1) * (g == CardGrade::kEasy ? kW[16] : 1));
}

CardTime days_until(double s) {
    const double days = std::nearbyint(s / kFactor * (std::pow(kKept, 1 / -kW[20]) - 1));
    return static_cast<CardTime>(std::clamp(days, 1.0, kLongest)) * kCardDay;
}

i64 days_since(const CardState& c, CardTime now) { return std::max<i64>(card_day_of(now) - card_day_of(c.last), 0); }

}  // namespace

double card_remembered(const CardState& c, CardTime now) {
    return c.step == CardState::kNew ? 0 : std::pow(1 + kFactor * static_cast<double>(days_since(c, now)) / c.stability, -kW[20]);
}

CardState card_graded(const CardState& was, CardGrade grade, CardTime now) {
    CardState c = was;
    if (was.step == CardState::kNew) {
        c.step = CardState::kLearning;
        c.nth = 0;
        c.stability = kW[static_cast<size_t>(grade) - 1];
        c.difficulty = in_range(hard_at_first(grade));
    } else {
        c.stability = days_since(was, now) < 1 ? stable_same_day(was.stability, grade) : stable_next(was.difficulty, was.stability, card_remembered(was, now), grade);
        c.difficulty = next_difficulty(was.difficulty, grade);
    }
    c.stability = std::max(c.stability, kLeastStable);
    c.last = now;

    const bool first = c.step == CardState::kLearning;
    const CardTime* const steps = first ? kLearn : kLearnAgain;
    const size_t count = first ? std::size(kLearn) : std::size(kLearnAgain);
    if (grade == CardGrade::kAgain) {
        if (c.step == CardState::kReview) c.step = CardState::kRelearning;
        c.nth = 0;
        c.due = now + (c.step == CardState::kRelearning ? kLearnAgain[0] : steps[0]);
    } else if (c.learning() && grade == CardGrade::kHard) {  // (the same step again; the first: half way to the next)
        c.due = now + (c.nth ? steps[c.nth] : count > 1 ? (steps[0] + steps[1]) / 2 : steps[0] * 3 / 2);
    } else if (c.learning() && grade == CardGrade::kGood && c.nth + 1u < count) {
        c.due = now + steps[++c.nth];
    } else {
        c.step = CardState::kReview;
        c.nth = 0;
        c.due = now + days_until(c.stability);
    }
    return c;
}

const char* card_grade_name(CardGrade g) {
    switch (g) {
        case CardGrade::kAgain: return "again";
        case CardGrade::kHard: return "hard";
        case CardGrade::kGood: return "good";
        case CardGrade::kEasy: break;
    }
    return "easy";
}

CardTime card_now() {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    ::localtime_r(&now, &tm);
    const std::chrono::sys_days day(std::chrono::year_month_day(std::chrono::year(tm.tm_year + 1900), std::chrono::month(static_cast<unsigned>(tm.tm_mon + 1)), std::chrono::day(static_cast<unsigned>(tm.tm_mday))));
    return i64{day.time_since_epoch().count()} * kCardDay + tm.tm_hour * 3600 + tm.tm_min * 60 + std::min(tm.tm_sec, 59);
}

std::string card_time_text(CardTime t) {
    const std::chrono::year_month_day d{std::chrono::sys_days(std::chrono::days(card_day_of(t)))};
    const int s = static_cast<int>(t - card_day_of(t) * kCardDay);
    char out[64] = "";
    std::snprintf(out, sizeof out, "%04d-%02u-%02u %02d:%02d:%02d", static_cast<int>(d.year()), static_cast<unsigned>(d.month()), static_cast<unsigned>(d.day()), s / 3600, s / 60 % 60, s % 60);
    return out;
}

bool card_time_read(std::string_view s, CardTime* t) {
    constexpr std::string_view kForm = "0000-00-00 00:00:00";
    if (s.size() != kForm.size()) return false;
    for (size_t i = 0; i < s.size(); ++i)
        if (kForm[i] == '0' ? s[i] < '0' || s[i] > '9' : s[i] != kForm[i]) return false;
    const auto num = [&](size_t at, size_t n) {
        int v = 0;
        for (const char c : s.substr(at, n)) v = v * 10 + (c - '0');
        return v;
    };
    const std::chrono::year_month_day d(std::chrono::year(num(0, 4)), std::chrono::month(static_cast<unsigned>(num(5, 2))), std::chrono::day(static_cast<unsigned>(num(8, 2))));
    const int h = num(11, 2), m = num(14, 2), sec = num(17, 2);
    if (!d.ok() || h > 23 || m > 59 || sec > 59) return false;
    *t = i64{std::chrono::sys_days(d).time_since_epoch().count()} * kCardDay + h * 3600 + m * 60 + sec;
    return true;
}

std::string card_wait_text(CardTime wait) {
    const auto said = [](i64 n, const char* unit) { return std::to_string(n) + " " + unit + (n == 1 ? "" : "s"); };
    if (wait < 3600) return std::to_string(std::max<i64>((wait + 30) / 60, 1)) + " min";
    if (wait < kCardDay) return said((wait + 1800) / 3600, "hour");
    const i64 days = wait / kCardDay;
    if (days < 60) return said(days, "day");
    if (days < 700) return said((days * 2 + 30) / 61, "month");
    char out[32] = "";
    std::snprintf(out, sizeof out, "%.1f years", static_cast<double>(days) / 365.25);
    return out;
}

}  // namespace blit
