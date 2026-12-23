#pragma once
// What the program's logpoints said, each line known by the logpoint that
// said it: kept as rows for the Log points tab, and the numbers in them as
// series for a plot. The debuggers print a logpoint's message among all else
// they print, so each message is sent with a mark in front (log_mark), which
// is taken off again as it comes back (log_take). The numbers are found by
// the message itself: what stands where its {expressions} are.
#include <deque>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "viewtext.hpp"

namespace blit {

// A logpoint's message as it is given to the debugger: its number in front.
std::string log_mark(u32 id, std::string_view message);

struct LogSaid {
    u32 id = 0;
    std::string text;
};
// What a debugger printed at once: the marks in it taken out (the messages
// themselves stay), and each marked message (to the next mark, or the end:
// a value may take several lines).
std::vector<LogSaid> log_take(std::string* output);

// A message's parts: its {expressions}, and the text before each and after
// the last (one more of those).
struct LogMessage {
    std::vector<std::string> between, exprs;
};
LogMessage log_message(std::string_view message);
// What a said line has in the place of each expression; false: it is not this message's.
bool log_values(const LogMessage& m, std::string_view said, std::vector<std::string>* out);
// A value as a number: "14", "-1.5", "0x1f", "65 'A'", "true", "(int) 3". False: it is none.
bool log_number(std::string_view value, double* out);

class LogBook {
public:
    static constexpr size_t kMost = 100'000;  // (the oldest are let go)
    struct Point {
        u32 id = 0;
        std::string path, message;
        u32 line = 0;  // from 1
        LogMessage parts;
        u64 hits = 0;
    };
    struct Hit {
        u32 id = 0;
        u64 n = 0;       // which it is of all there have been, from 1
        double at = 0;   // seconds since the first
        std::string text;
        std::vector<double> numbers;  // each expression's (NaN: no number)
    };
    // The logpoint on a line, by its number: the same as long as its place and message are.
    u32 point(const std::string& path, u32 line, const std::string& message);
    void add(const LogSaid& said, u64 now_ns);  // (of no logpoint known: left out)
    void clear();                               // the hits; the logpoints keep their numbers
    const std::deque<Hit>& hits() const { return hits_; }
    const Point* of(u32 id) const;
    u64 count() const { return count_; }  // (it changes with each one said; not less after clear())

    // The numbers to plot: which hit it was, and a column for each
    // expression that was a number at least once ("total", with its place
    // where two logpoints have the same). A logpoint's values stand in the
    // rows of the others' hits too, on the straight line between its own,
    // so that its curve is drawn through those alone.
    struct Column {
        std::string name;
        std::vector<double> values;
    };
    std::vector<Column> columns() const;

private:
    std::map<u32, Point> points_;
    std::deque<Hit> hits_;
    u64 count_ = 0, first_ns_ = 0;
};

// The tab: a row a hit, the newest `rows` of them (when, where, what it
// said), and each line's hit (-1: none). `root`: the folder paths are shown from.
void log_text(ViewText* out, std::vector<i64>* line_hit, const LogBook& book, const std::string& root, u32 only, size_t rows);

}  // namespace blit
