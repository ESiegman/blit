#pragma once
// The Trace tab's view of a trace (docs/research/blit/native-gpu.md 4.2):
// where it is looking (a window of time, a time cursor, a line of the
// tracks), what is folded, hidden, found and marked, and the tab drawn as
// a grid of cells: a heading, a minimap of the whole trace with the window
// lit, a ruler, the tracks (a tree at the left; spans in colours by name,
// their edges to an eighth of a cell, a column too dense for one span as
// how busy it is; counters as strips; instants as diamonds), and a status
// line with the span at the cursor. Nothing here knows of windows or the
// app: apptrace.cpp puts the cells on the screen and sends the keys.
#include <map>
#include <memory>
#include <set>
#include <stop_token>
#include <string>
#include <vector>

#include "common.hpp"
#include "traceindex.hpp"
#include "tracereaders.hpp"

namespace blit {

struct Profile;

// One cell of the tab: its character, its ink, and its tone behind it.
struct TraceGridCell {
    std::string ch = " ";  // ("": the second cell of the wide character before it)
    u8 ink = 0;   // 0 the text's, 1 muted, 2 accent, 3 bold, 4 a marker's
    u8 tone = 0;  // 0 none; 1 to 6 a span's colour; 7 the cursor's or the span at it; 8 the selection's (the window on the minimap)
};

struct TraceGrid {
    u32 cols = 0, rows = 0;
    std::vector<TraceGridCell> cells;
    TraceGridCell& at(u32 row, u32 col) { return cells[static_cast<size_t>(row) * cols + col]; }
    u32 put(u32 row, u32 col, std::string_view text, u8 ink = 0, u32 most = ~0u);  // (clipped to `most` cells; the column after it)
    void mark(u32 row, u32 col, std::string_view ch, u8 ink);  // one character a cell wide (over half of a wide one: the other half blanked)
    std::string text(u32 row) const;  // (trailing blanks dropped)
};

// A line of the tracks: a group's heading, or one row of a track's spans.
struct TraceLine {
    u32 track = 0;
    u32 row = 0;
    u32 depth = 0;
    bool group = false;
};

struct TraceView {
    std::shared_ptr<const TraceIndex> ix;
    TraceAbout about;
    std::string path;       // as opened (another machine's with its prefix)
    double t0 = 0, t1 = 1;  // the window, ns from the trace's start
    double cursor = 0;      // the time cursor
    u32 line = 0, top = 0;  // the line chosen, and the first shown
    std::set<u32> folded, hidden;  // tracks
    std::string find;
    TraceFound found;       // the spans it found, and how many
    u64 hits = 0;
    double marks[26] = {};  // the lettered markers (m and a letter), as a wave tab's: their times,
    u32 marked = 0;         // which are set (bit k: 'a' + k),
    int last_mark = -1;     // and the last one set (M), -1 none
    double range0 = -1;     // a range's other end (v; the cursor the end that moves), -1 none
    bool details = false;   // K: the span's fields under the tracks
    std::vector<TraceLine> lines;
    // As last drawn: the tracks' area, in cells.
    u32 label = 0, lane_col = 0, lanes = 1, lane_row = 0, lane_rows = 0, mini_row = 0;
    // And the tracks as shapes, for a frontend that draws in pixels (the
    // grid has them in cells, for one that does not, and for the tests): a
    // span from c0 to c1 (columns of the lanes, fractions of one), its tone
    // (as the grid's; 7 the cursor's span) and name; a column busy with
    // spans too small to tell apart, or a counter's level (level 0 to 1);
    // an instant.
    struct Shape {
        enum Kind : u8 { kSpan, kBusy, kLevel, kInstant, kWindow } kind = kSpan;  // (kWindow: the minimap's part on show)
        u32 row = 0;
        float c0 = 0, c1 = 0, level = 0;
        u8 tone = 0;
        std::string name;
    };
    std::vector<Shape> shapes;

    void init();          // lines built, the whole trace in the window
    void build_lines();   // (after a fold or a hide)
    double length() const;  // the trace's, at least what a view of it can be of
    double least() const { return about.unit.empty() ? 50 : 10; }  // the shortest stretch shown
    void fit();
    bool whole() const;                          // all of it is in the window, as fit() shows it
    void show_window(double a, double b);        // the window put there, as far as it may be
    void set_mark(u32 letter, double ns) { marks[letter] = ns, marked |= 1u << letter, last_mark = static_cast<int>(letter); }  // (letter: from 0)
    void pan(double views);       // by a part of the window (the cursor goes with it)
    void zoom(double by);         // about the cursor (by < 1: in)
    void nudge(int cols);         // the cursor by columns
    void go_time(double ns);      // the cursor at a time (held inside the trace), in view
    void move_line(int by);
    bool step_span(bool forward);       // w, b
    bool step_same(bool forward);       // n, N: the next found, or of the same name as the span at the cursor
    bool follow();                      // f: the span its correlation id joins it to
    bool zoom_to_span();                // z (with a range: to the range)
    bool range(double* a, double* b) const;  // the range chosen, from its start to its end
    void fold();                        // Space
    void hide();                        // x
    void show_all();                    // X
    void set_find(const std::string& text);
    void select(u32 span);              // its line chosen (its group unfolded), the cursor at its start, in view
    void at_cell(u32 row, u32 col);     // a click: the line and the time there (the minimap: the window moved there)
    i64 focus() const;                  // the span at the cursor on the line chosen, -1 none
    double col_time(u32 col) const;     // (a column of the lanes: the time at its left edge)

    void render(TraceGrid& g, u32 cols, u32 rows);
    std::string status() const;         // the status line's text
    std::vector<std::string> span_details(u32 span) const;

private:
    void keep_in_view();
    void clamp_window();
    std::vector<u32> whole_rows_;  // (the minimap's columns: how many rows are busy,
    std::vector<float> whole_;     // and how busy the busiest is; made for whole_of_)
    const TraceIndex* whole_of_ = nullptr;
    std::map<u32, std::vector<u32>> held_;      // (the tracks under each group, made for held_of_;
    const TraceIndex* held_of_ = nullptr;
    struct GroupWindow {
        double t0 = 0, t1 = 0;
        u32 lanes = 0;
        bool operator==(const GroupWindow&) const = default;
    } group_window_;                            // and how busy those on show are, for this window)
    std::map<u32, std::vector<float>> group_busy_;
};

// How long (time_text), or a place on the trace's axis (moment_text): of
// another unit (TraceAbout's), "1,234 instructions".
std::string trace_time(double ns, std::string_view unit = {});
std::string trace_moment(double at, std::string_view unit = {});
std::string trace_short_name(std::string_view n);  // a kernel's or a function's name without its return type and arguments

// The range [a, b) of a trace as a profile, the Profile tab's: each span's
// own time in it, under the spans that hold it, under its track (without a
// sample, nothing ran in it; null: stopped). (traceprofile.cpp)
std::shared_ptr<Profile> trace_profile(const TraceIndex& ix, const TraceAbout& about, double a, double b, const std::stop_token& stop);

}  // namespace blit
